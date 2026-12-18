// FH1-nx: Thread-safe asynchronous Forza Live Server Browser worker (see server_browser.h).
// Uses a single joinable low-priority worker thread (never std::thread::detach()) and non-blocking
// chunked-poll TCP sockets over forza::sock so Shutdown() is always fast and safe on Switch.

#include "server_browser.h"

#include "identity.h"
#include "platform_socket.h"

#include <rex/logging.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace forza::server_browser {
namespace {

constexpr int kFetchTimeoutMs = 6000;
constexpr int kPingTimeoutMs = 4000;
constexpr int kPollSliceMs = 200;

int64_t NowSteadyMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

struct HttpGetResult {
  bool ok = false;
  int status = 0;
  int rtt_ms = -1;
  std::string body;
  std::string error;
};

class BrowserService {
 public:
  void EnsureFreshAsync(int64_t max_age_ms) {
    bool should_start = false;
    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      if (stop_.load(std::memory_order_acquire)) return;
      const int64_t now = NowSteadyMs();
      if (!refreshing_ && (last_refresh_ms_ == 0 || (now - last_refresh_ms_) >= max_age_ms)) {
        rerun_all_ = true;
        should_start = true;
      }
    }
    if (should_start) StartWorkerIfIdle();
  }

  void RefreshAsync(bool force) {
    bool should_start = false;
    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      if (stop_.load(std::memory_order_acquire)) return;
      if (refreshing_ && !force) return;
      rerun_all_ = true;
      should_start = true;
    }
    if (should_start) StartWorkerIfIdle();
  }

  void ProbeSingleAsync(const std::string& address) {
    const std::string norm = NormalizeAddress(address);
    if (norm.empty()) return;
    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      if (stop_.load(std::memory_order_acquire)) return;
      auto& st = statuses_[norm];
      st.probing = true;
      if (std::find(pending_singles_.begin(), pending_singles_.end(), norm) ==
          pending_singles_.end()) {
        pending_singles_.push_back(norm);
      }
    }
    StartWorkerIfIdle();
  }

  BrowserSnapshot Snapshot() {
    const std::vector<std::string> saved = ParseSavedList(forza::LiveSavedServersRaw());
    const std::string active = forza::LiveServerSpec();
    std::lock_guard<std::mutex> lock(state_mutex_);
    BrowserSnapshot snap;
    snap.refreshing = refreshing_;
    snap.list_revision = list_revision_;
    snap.list_error = list_error_;
    snap.last_refresh_ms = last_refresh_ms_;
    const std::vector<ServerEntry> merged = MergeEntries(listed_, saved, active);
    snap.servers.reserve(merged.size());
    for (const auto& entry : merged) {
      ServerRowData row;
      row.entry = entry;
      if (auto it = statuses_.find(entry.address); it != statuses_.end()) {
        row.status = it->second;
      }
      snap.servers.push_back(std::move(row));
    }
    return snap;
  }

  ServerStatus StatusOf(const std::string& address) {
    const std::string norm = NormalizeAddress(address);
    std::lock_guard<std::mutex> lock(state_mutex_);
    auto it = statuses_.find(norm);
    return it == statuses_.end() ? ServerStatus{} : it->second;
  }

  bool IsRefreshing() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return refreshing_;
  }

  uint32_t ListRevision() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return list_revision_;
  }

  std::string LastListError() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return list_error_;
  }

  std::string ActiveServerDisplayName() {
    const std::string raw = forza::LiveServerSpec();
    if (raw.empty()) return "OFFLINE";
    const std::string norm = NormalizeAddress(raw);
    if (norm.empty()) return raw;
    std::lock_guard<std::mutex> lock(state_mutex_);
    for (const auto& s : listed_) {
      if (NormalizeAddress(s.address) == norm) return s.name;
    }
    if (IsMainAddress(norm)) return "Forza Live (Main)";
    return norm;
  }

  void NotifySavedServersChanged() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    ++list_revision_;
  }

  void Shutdown() {
    stop_.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> lock(thread_mutex_);
    if (worker_.joinable()) {
      worker_.join();
    }
  }

 private:
  void StartWorkerIfIdle() {
    std::lock_guard<std::mutex> tlock(thread_mutex_);
    if (stop_.load(std::memory_order_acquire)) return;
    {
      std::lock_guard<std::mutex> slock(state_mutex_);
      if (worker_running_) return;
      worker_running_ = true;
    }
    if (worker_.joinable()) worker_.join();
    worker_ = std::thread([this] { WorkerLoop(); });
  }

  // Non-blocking TCP HTTP/1.1 GET over forza::sock with cooperative stop checks.
  HttpGetResult HttpGet(const HttpEndpoint& ep, const char* path, int timeout_ms,
                        size_t max_bytes) {
    HttpGetResult res;
    if (stop_.load(std::memory_order_acquire)) {
      res.error = "CANCELLED";
      return res;
    }
    if (!sock::Startup() || !sock::HasInternetConnection()) {
      res.error = "NO WI-FI";
      return res;
    }

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* ai = nullptr;
    if (::getaddrinfo(ep.host.c_str(), nullptr, &hints, &ai) != 0 || !ai) {
      res.error = "DNS FAILED";
      return res;
    }
    sockaddr_in addr = *reinterpret_cast<const sockaddr_in*>(ai->ai_addr);
    ::freeaddrinfo(ai);
    addr.sin_port = htons(ep.http_port);

    if (stop_.load(std::memory_order_acquire)) {
      res.error = "CANCELLED";
      return res;
    }

    const sock::Handle s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == sock::kInvalid) {
      res.error = "SOCKET ERROR";
      return res;
    }
    sock::SetNonblocking(s, true);

    const int64_t deadline = NowSteadyMs() + timeout_ms;
    auto wait_io = [&](short events) -> bool {
      while (!stop_.load(std::memory_order_acquire)) {
        const int64_t rem = deadline - NowSteadyMs();
        if (rem <= 0) {
          res.error = "TIMED OUT";
          return false;
        }
        sock::PollFd pfd{};
        pfd.fd = s;
        pfd.events = events;
        const int slice = int(std::min<int64_t>(rem, kPollSliceMs));
        const int pr = sock::Poll(&pfd, 1, slice);
        if (pr > 0) {
          if (pfd.revents & (POLLERR | POLLNVAL)) {
            res.error = "UNREACHABLE";
            return false;
          }
          if ((pfd.revents & POLLHUP) && !(events & POLLIN)) {
            res.error = "UNREACHABLE";
            return false;
          }
          return true;
        }
        if (pr < 0) {
          res.error = "SOCKET ERROR";
          return false;
        }
      }
      res.error = "CANCELLED";
      return false;
    };

    // 1. Connect
    const int rc = ::connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (rc != 0) {
      if (sock::LastError() != sock::kEWouldBlock) {
        sock::Close(s);
        res.error = "REFUSED";
        return res;
      }
      if (!wait_io(POLLOUT)) {
        sock::Close(s);
        return res;
      }
      int so_err = 0;
      socklen_t so_len = sizeof(so_err);
      if (::getsockopt(s, SOL_SOCKET, SO_ERROR, &so_err, &so_len) != 0 || so_err != 0) {
        sock::Close(s);
        res.error = "UNREACHABLE";
        return res;
      }
    }

    // 2. Build & send HTTP/1.1 request (start RTT timer right before sending request)
    std::string req = "GET ";
    req += path;
    req += " HTTP/1.1\r\nHost: ";
    req += ep.host + ":" + std::to_string(ep.http_port);
    req += "\r\nUser-Agent: fh1-nx-server-browser/1.0\r\nConnection: close\r\n\r\n";

    const auto req_start = std::chrono::steady_clock::now();
    size_t sent = 0;
    while (sent < req.size()) {
      if (!wait_io(POLLOUT)) {
        sock::Close(s);
        return res;
      }
      const int64_t n = sock::Send(s, req.data() + sent, req.size() - sent);
      if (n > 0) {
        sent += size_t(n);
      } else if (n < 0 && sock::LastError() == sock::kEWouldBlock) {
        continue;
      } else {
        sock::Close(s);
        res.error = "SEND FAILED";
        return res;
      }
    }

    // 3. Receive response
    std::string raw;
    raw.reserve(2048);
    char buf[4096];
    bool got_first_byte = false;
    while (raw.size() < max_bytes + 4096u) {
      if (!wait_io(POLLIN)) {
        if (!raw.empty() && raw.find("\r\n\r\n") != std::string::npos) break;
        sock::Close(s);
        return res;
      }
      const int64_t n = sock::Recv(s, buf, sizeof(buf));
      if (n > 0) {
        if (!got_first_byte) {
          got_first_byte = true;
          const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                      std::chrono::steady_clock::now() - req_start)
                                      .count();
          res.rtt_ms = int(std::max<int64_t>(1, elapsed_ms));
        }
        raw.append(buf, size_t(n));
      } else if (n == 0) {
        break;
      } else if (sock::LastError() == sock::kEWouldBlock) {
        continue;
      } else {
        break;
      }
    }
    sock::Close(s);

    if (raw.empty()) {
      res.error = "NO RESPONSE";
      return res;
    }
    if (!ParseHttpResponse(raw, res.status, res.body)) {
      res.error = "BAD HTTP";
      return res;
    }
    if (res.body.size() > max_bytes) {
      res.error = "RESPONSE TOO LARGE";
      return res;
    }
    res.ok = true;
    return res;
  }

  ServerStatus ProbeAddress(const std::string& address) {
    ServerStatus st;
    st.checked = true;
    st.probing = false;

    HttpEndpoint ep;
    if (!ParseEndpoint(address, ep)) {
      st.error = "INVALID ADDRESS";
      return st;
    }

    const HttpGetResult r = HttpGet(ep, kStatusPath, kPingTimeoutMs, kMaxStatusBytes);
    if (!r.ok) {
      st.error = r.error;
      return st;
    }
    if (r.status != 200) {
      st.error = "HTTP " + std::to_string(r.status);
      return st;
    }
    int players = -1;
    std::string parse_err;
    if (!ParseStatusJson(r.body, players, parse_err)) {
      st.error = parse_err;
      return st;
    }
    st.up = true;
    st.players = players;
    st.ping_ms = r.rtt_ms > 0 ? r.rtt_ms : 1;
    return st;
  }

  void RunFullRefresh() {
    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      refreshing_ = true;
      list_error_.clear();
    }

    if (!sock::Startup() || !sock::HasInternetConnection()) {
      std::lock_guard<std::mutex> lock(state_mutex_);
      list_error_ = "NO WI-FI";
      last_refresh_ms_ = NowSteadyMs();
      refreshing_ = false;
      return;
    }

    // 1. Fetch & Ed25519-verify /servers.json from the main server.
    HttpEndpoint main_ep;
    if (ParseEndpoint(kPublicServer, main_ep)) {
      const HttpGetResult list_res = HttpGet(main_ep, kListPath, kFetchTimeoutMs, kMaxListBytes);
      if (!stop_.load(std::memory_order_acquire)) {
        if (!list_res.ok) {
          std::lock_guard<std::mutex> lock(state_mutex_);
          list_error_ = "LIST: " + list_res.error;
        } else if (list_res.status != 200) {
          std::lock_guard<std::mutex> lock(state_mutex_);
          list_error_ = "LIST HTTP " + std::to_string(list_res.status);
        } else {
          std::vector<ServerEntry> verified_servers;
          std::string parse_err;
          const double now_unix = double(std::time(nullptr));
          if (ParseSignedServerList(list_res.body, kListPublicKeyHex, now_unix, verified_servers,
                                    parse_err)) {
            std::lock_guard<std::mutex> lock(state_mutex_);
            listed_ = std::move(verified_servers);
            list_error_.clear();
            ++list_revision_;
            REXLOG_INFO("FORZA_LIVE: server list verified ({} server(s))", listed_.size());
          } else {
            std::lock_guard<std::mutex> lock(state_mutex_);
            list_error_ = "LIST: " + parse_err;
            REXLOG_WARN("FORZA_LIVE: server list rejected: {}", parse_err);
          }
        }
      }
    }

    if (stop_.load(std::memory_order_acquire)) {
      std::lock_guard<std::mutex> lock(state_mutex_);
      refreshing_ = false;
      return;
    }

    // 2. Build merged address list and mark all entries as probing.
    std::vector<std::string> targets;
    {
      const std::vector<std::string> saved = ParseSavedList(forza::LiveSavedServersRaw());
      const std::string active = forza::LiveServerSpec();
      std::lock_guard<std::mutex> lock(state_mutex_);
      const auto merged = MergeEntries(listed_, saved, active);
      targets.reserve(merged.size());
      for (const auto& s : merged) {
        targets.push_back(s.address);
        statuses_[s.address].probing = true;
      }
    }

    // 3. Probe /status on every server sequentially (Switch BSD socket-friendly).
    for (const auto& addr : targets) {
      if (stop_.load(std::memory_order_acquire)) break;
      ServerStatus st = ProbeAddress(addr);
      if (stop_.load(std::memory_order_acquire)) break;
      std::lock_guard<std::mutex> lock(state_mutex_);
      statuses_[addr] = std::move(st);
    }

    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      last_refresh_ms_ = NowSteadyMs();
      refreshing_ = false;
    }
  }

  void WorkerLoop() {
    forza::sock::LowerBackgroundThreadPriority();
    for (;;) {
      bool do_all = false;
      std::string single_addr;
      {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (stop_.load(std::memory_order_acquire)) {
          worker_running_ = false;
          return;
        }
        if (rerun_all_) {
          rerun_all_ = false;
          do_all = true;
        } else if (!pending_singles_.empty()) {
          single_addr = std::move(pending_singles_.front());
          pending_singles_.erase(pending_singles_.begin());
        } else {
          worker_running_ = false;
          return;
        }
      }
      if (do_all) {
        RunFullRefresh();
      } else if (!single_addr.empty()) {
        ServerStatus st = ProbeAddress(single_addr);
        if (!stop_.load(std::memory_order_acquire)) {
          std::lock_guard<std::mutex> lock(state_mutex_);
          statuses_[single_addr] = std::move(st);
        }
      }
    }
  }

  std::mutex state_mutex_;
  std::mutex thread_mutex_;
  std::thread worker_;
  std::atomic<bool> stop_{false};

  bool worker_running_ = false;
  bool refreshing_ = false;
  bool rerun_all_ = false;
  uint32_t list_revision_ = 1;
  int64_t last_refresh_ms_ = 0;
  std::string list_error_;
  std::vector<ServerEntry> listed_;
  std::unordered_map<std::string, ServerStatus> statuses_;
  std::vector<std::string> pending_singles_;
};

BrowserService& Service() {
  static BrowserService s;
  return s;
}

}  // namespace

void EnsureFreshAsync(int64_t max_age_ms) { Service().EnsureFreshAsync(max_age_ms); }
void RefreshAsync(bool force) { Service().RefreshAsync(force); }
void ProbeSingleAsync(const std::string& address) { Service().ProbeSingleAsync(address); }
BrowserSnapshot Snapshot() { return Service().Snapshot(); }
ServerStatus StatusOf(const std::string& address) { return Service().StatusOf(address); }
bool IsRefreshing() { return Service().IsRefreshing(); }
uint32_t ListRevision() { return Service().ListRevision(); }
std::string LastListError() { return Service().LastListError(); }
std::string ActiveServerDisplayName() { return Service().ActiveServerDisplayName(); }

std::vector<std::string> SavedServers() { return ParseSavedList(forza::LiveSavedServersRaw()); }

bool BuildAddSavedServerCsv(const std::string& raw_input, std::string& out_normalized,
                            std::string& out_csv, std::string& out_error) {
  out_normalized.clear();
  out_csv.clear();
  out_error.clear();
  const std::string norm = NormalizeAddress(raw_input);
  if (norm.empty()) {
    out_error = "ENTER HOST OR HOST:PORT (E.G. 192.168.1.50:21200)";
    return false;
  }
  out_normalized = norm;
  std::vector<std::string> have = SavedServers();
  if (!IsMainAddress(norm) && std::find(have.begin(), have.end(), norm) == have.end()) {
    have.push_back(norm);
    if (have.size() > kMaxSavedServers) {
      have.erase(have.begin(), have.begin() + ptrdiff_t(have.size() - kMaxSavedServers));
    }
  }
  out_csv = FormatSavedList(have);
  return true;
}

std::string BuildRemoveSavedServerCsv(const std::string& address) {
  const std::string norm = NormalizeAddress(address);
  std::vector<std::string> have = SavedServers();
  have.erase(std::remove(have.begin(), have.end(), norm), have.end());
  return FormatSavedList(have);
}

void NotifySavedServersChanged() { Service().NotifySavedServersChanged(); }
void Shutdown() { Service().Shutdown(); }

}  // namespace forza::server_browser
