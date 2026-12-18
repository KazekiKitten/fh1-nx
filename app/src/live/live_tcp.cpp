// FH1-nx: Guest TCP sockets with Winsock semantics and Ed25519-signed LSP HTTP/1.1 requests.

#include "live_tcp.h"

#include "guest_memory_nx.h"
#include "live.h"
#include "live_auth.h"
#include "lsp_request_header.h"
#include "platform_socket.h"

#include <rex/logging.h>
#include <rex/system/xthread.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

using forza::GuestPtr;

namespace forza::tcp {

namespace {

constexpr uint32_t kHandleBase = 0x52540000;  // 'RT' + index
constexpr uint32_t kFionbio = 0x8004667E;
constexpr uint32_t kFionread = 0x4004667F;
constexpr size_t kMaxFdSet = 64;
constexpr size_t kMaxAsyncBuf = 256 * 1024;

constexpr uint32_t kSolSocket = 0xFFFF;
constexpr uint32_t kIpProtoTcp = 6;
constexpr uint32_t kSoSndBuf = 0x1001;
constexpr uint32_t kSoRcvBuf = 0x1002;
constexpr uint32_t kSoError = 0x1007;
constexpr uint32_t kSoType = 0x1008;
constexpr uint32_t kTcpNoDelay = 0x0001;

using sock::kEInval;
using sock::kENotConn;
using sock::kENotSock;

int32_t Fail(uint32_t error) {
  rex::system::XThread::SetLastError(error);
  return -1;
}

uint32_t Load32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | uint32_t(p[3]);
}

void Store32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}

struct SocketState {
  explicit SocketState(sock::Handle f) : fd(f) {}
  sock::Handle fd = sock::kInvalid;
  std::atomic<short> cached_revents{0};
  std::atomic<uint8_t> want_mask{0x7};  // bit 0 = POLLIN, bit 1 = POLLOUT, bit 2 = except
  std::atomic<bool> closed{false};
#if defined(__SWITCH__)
  // All bsd:u TCP I/O (connect, send, recv, poll, shutdown, close) runs exclusively on the
  // low-priority background PollerLoop thread so Guest 8255AE10 never stalls on synchronous
  // bsd:u IPC during high-ping relays or Forza Live reconnect storms (veinte60).
  std::mutex io_mutex;
  std::condition_variable io_cv;
  bool nonblocking = false;
  bool connect_requested = false;
  bool connect_initiated = false;
  bool connect_done = false;
  bool connected = false;
  uint32_t connect_ip = 0;
  uint16_t connect_port = 0;
  uint32_t pending_error = 0;
  bool rx_eof = false;
  bool tx_shutdown = false;
  bool tx_shutdown_sent = false;
  std::vector<uint8_t> rx_buf;
  size_t rx_head = 0;
  std::vector<uint8_t> tx_buf;
  size_t tx_head = 0;

  size_t RxAvailLocked() const { return rx_buf.size() - rx_head; }
  size_t TxAvailLocked() const { return tx_buf.size() - tx_head; }
  void CompactRxLocked() {
    if (rx_head == 0) return;
    if (rx_head >= rx_buf.size()) {
      rx_buf.clear();
      rx_head = 0;
    } else if (rx_head >= 4096) {
      const size_t rem = rx_buf.size() - rx_head;
      std::memmove(rx_buf.data(), rx_buf.data() + rx_head, rem);
      rx_buf.resize(rem);
      rx_head = 0;
    }
  }
  void CompactTxLocked() {
    if (tx_head == 0) return;
    if (tx_head >= tx_buf.size()) {
      tx_buf.clear();
      tx_head = 0;
    } else if (tx_head >= 4096) {
      const size_t rem = tx_buf.size() - tx_head;
      std::memmove(tx_buf.data(), tx_buf.data() + tx_head, rem);
      tx_buf.resize(rem);
      tx_head = 0;
    }
  }
#endif
};

std::mutex mutex;
std::unordered_map<uint32_t, std::shared_ptr<SocketState>> sockets;
std::unordered_set<uint32_t> known_title_ips;

struct Title {
  Title() : stream(forza::live_auth::RequestLines) {}
  std::mutex mutex;
  LspTitleStream stream;
};

std::unordered_map<uint32_t, std::shared_ptr<Title>> titles;
uint32_t next_handle = 1;
uint32_t last_logged_target_ip = 0;
uint16_t last_logged_target_port = 0;
int target_log_count = 0;

#if defined(__SWITCH__)
// Low-priority background TCP I/O worker: performs all connect(), poll(), send(), recv(),
// getsockopt(SO_ERROR), shutdown(), and close() syscalls off the main guest thread.
std::condition_variable poller_cv;
std::thread poller_thread;
bool poller_started = false;
bool poller_stop = false;
uint64_t poller_wake_seq = 0;
std::vector<sock::Handle> pending_close_fds;

void FlushPendingCloses() {
  std::vector<sock::Handle> to_close;
  {
    std::lock_guard<std::mutex> lock(mutex);
    to_close.swap(pending_close_fds);
  }
  for (sock::Handle fd : to_close) {
    if (fd != sock::kInvalid) {
      sock::Close(fd);
    }
  }
}

void PollerLoop() {
  forza::sock::LowerBackgroundThreadPriority();
  std::array<std::shared_ptr<SocketState>, kMaxFdSet> all_snap;
  std::array<std::shared_ptr<SocketState>, kMaxFdSet> poll_snap;
  std::array<sock::PollFd, kMaxFdSet> pfds;
  uint8_t rx_tmp[16384];
  uint64_t seen_wake = 0;

  for (;;) {
    FlushPendingCloses();

    size_t all_count = 0;
    {
      std::unique_lock<std::mutex> lock(mutex);
      poller_cv.wait(lock, [&] { return poller_stop || !sockets.empty() || !pending_close_fds.empty(); });
      if (poller_stop) break;
      seen_wake = poller_wake_seq;
      for (const auto& [handle, st] : sockets) {
        if (!st || st->closed.load(std::memory_order_acquire) || st->fd == sock::kInvalid) continue;
        if (all_count >= kMaxFdSet) break;
        all_snap[all_count++] = st;
      }
    }

    bool did_work = false;
    size_t poll_count = 0;

    // 1. Initiate any newly requested async connects and build the poll() set.
    for (size_t i = 0; i < all_count; ++i) {
      auto& st = all_snap[i];
      if (st->closed.load(std::memory_order_acquire)) continue;

      bool do_connect = false;
      uint32_t c_ip = 0;
      uint16_t c_port = 0;
      short ev = 0;
      {
        std::lock_guard<std::mutex> io_lock(st->io_mutex);
        if (st->connect_requested && !st->connect_initiated && !st->connect_done) {
          do_connect = true;
          c_ip = st->connect_ip;
          c_port = st->connect_port;
        }
      }
      if (do_connect) {
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(c_port);
        a.sin_addr.s_addr = htonl(c_ip);
        const int rc = ::connect(st->fd, reinterpret_cast<sockaddr*>(&a), sizeof(a));
        std::lock_guard<std::mutex> io_lock(st->io_mutex);
        if (rc == 0) {
          st->connect_initiated = true;
          st->connect_done = true;
          st->connected = true;
          st->pending_error = 0;
          st->io_cv.notify_all();
        } else {
          const uint32_t err = sock::LastError();
          if (err == sock::kEWouldBlock) {
            st->connect_initiated = true;
          } else {
            st->connect_initiated = true;
            st->connect_done = true;
            st->connected = false;
            st->pending_error = err;
            st->io_cv.notify_all();
            REXLOG_WARN("FORZA_LIVE: TCP connect to {}.{}.{}.{}:{} failed (wsa={})", c_ip >> 24,
                        (c_ip >> 16) & 0xFF, (c_ip >> 8) & 0xFF, c_ip & 0xFF, c_port, err);
          }
        }
        did_work = true;
      }

      {
        std::lock_guard<std::mutex> io_lock(st->io_mutex);
        if (!st->connect_initiated) continue;
        if (!st->connect_done) {
          ev = POLLOUT | sock::kPollExcept;
        } else if (st->connected) {
          ev = sock::kPollExcept;
          if (!st->rx_eof && st->RxAvailLocked() < kMaxAsyncBuf) {
            ev |= POLLIN;
          }
          if (st->TxAvailLocked() > 0) {
            ev |= POLLOUT;
          }
        }
      }
      if (ev != 0) {
        poll_snap[poll_count] = st;
        pfds[poll_count] = {st->fd, ev, 0};
        ++poll_count;
      }
    }

    // 2. Poll active non-blocking sockets and drain ready TX/RX/connect completions.
    if (poll_count > 0) {
      const int n = sock::Poll(pfds.data(), poll_count, 0);
      if (n > 0) {
        for (size_t i = 0; i < poll_count; ++i) {
          auto& st = poll_snap[i];
          const short rev = pfds[i].revents;
          if (!rev || st->closed.load(std::memory_order_acquire)) continue;
          did_work = true;

          // Complete in-progress connect().
          bool check_connect = false;
          {
            std::lock_guard<std::mutex> io_lock(st->io_mutex);
            check_connect = st->connect_initiated && !st->connect_done;
          }
          if (check_connect && (rev & (POLLOUT | POLLERR | POLLHUP))) {
            int so_err = 0;
            socklen_t len = sizeof(so_err);
            uint32_t mapped = 0;
            if (::getsockopt(st->fd, SOL_SOCKET, SO_ERROR, &so_err, &len) != 0) {
              mapped = sock::LastError();
            } else if (so_err != 0) {
              mapped = sock::MapError(so_err);
            }
            std::lock_guard<std::mutex> io_lock(st->io_mutex);
            st->connect_done = true;
            st->connected = (mapped == 0);
            st->pending_error = mapped;
            st->io_cv.notify_all();
            if (mapped != 0) {
              REXLOG_WARN("FORZA_LIVE: async TCP connect failed (wsa={})", mapped);
              continue;
            }
          }

          // Drain queued TX bytes into the kernel socket buffer.
          if (rev & POLLOUT) {
            for (int iter = 0; iter < 8; ++iter) {
              uint8_t chunk[8192];
              size_t to_send = 0;
              {
                std::lock_guard<std::mutex> io_lock(st->io_mutex);
                if (!st->connected || st->TxAvailLocked() == 0) break;
                to_send = std::min(sizeof(chunk), st->TxAvailLocked());
                std::memcpy(chunk, st->tx_buf.data() + st->tx_head, to_send);
              }
              const int64_t sent = sock::Send(st->fd, chunk, to_send);
              if (sent > 0) {
                std::lock_guard<std::mutex> io_lock(st->io_mutex);
                st->tx_head += size_t(sent);
                st->CompactTxLocked();
                if (size_t(sent) < to_send) break;
              } else {
                const uint32_t err = sock::LastError();
                if (err != sock::kEWouldBlock) {
                  std::lock_guard<std::mutex> io_lock(st->io_mutex);
                  if (!st->pending_error) st->pending_error = err;
                  st->tx_buf.clear();
                  st->tx_head = 0;
                  st->io_cv.notify_all();
                }
                break;
              }
            }
          }

          // Issue deferred shutdown(SHUT_WR) once TX buffer is fully drained.
          {
            bool do_shut = false;
            {
              std::lock_guard<std::mutex> io_lock(st->io_mutex);
              if (st->connected && st->tx_shutdown && !st->tx_shutdown_sent && st->TxAvailLocked() == 0) {
                st->tx_shutdown_sent = true;
                do_shut = true;
              }
            }
            if (do_shut) {
              ::shutdown(st->fd, SHUT_WR);
            }
          }

          // Drain available RX bytes from the kernel socket buffer into rx_buf.
          if (rev & (POLLIN | POLLHUP | POLLERR)) {
            for (int iter = 0; iter < 8; ++iter) {
              size_t room = 0;
              {
                std::lock_guard<std::mutex> io_lock(st->io_mutex);
                if (!st->connected || st->rx_eof || st->RxAvailLocked() >= kMaxAsyncBuf) break;
                room = std::min(sizeof(rx_tmp), kMaxAsyncBuf - st->RxAvailLocked());
              }
              const int64_t got = sock::Recv(st->fd, rx_tmp, room);
              if (got > 0) {
                std::lock_guard<std::mutex> io_lock(st->io_mutex);
                const size_t old_sz = st->rx_buf.size();
                st->rx_buf.resize(old_sz + size_t(got));
                std::memcpy(st->rx_buf.data() + old_sz, rx_tmp, size_t(got));
                st->io_cv.notify_all();
                if (size_t(got) < room) break;
              } else if (got == 0) {
                std::lock_guard<std::mutex> io_lock(st->io_mutex);
                st->rx_eof = true;
                st->io_cv.notify_all();
                break;
              } else {
                const uint32_t err = sock::LastError();
                if (err != sock::kEWouldBlock) {
                  std::lock_guard<std::mutex> io_lock(st->io_mutex);
                  if (!st->pending_error) st->pending_error = err;
                  st->rx_eof = true;
                  st->io_cv.notify_all();
                }
                break;
              }
            }
          }
        }
      }
    }

    for (size_t i = 0; i < all_count; ++i) all_snap[i].reset();
    for (size_t i = 0; i < poll_count; ++i) poll_snap[i].reset();

    FlushPendingCloses();

    std::unique_lock<std::mutex> lock(mutex);
    if (poller_stop) break;
    if (poller_wake_seq == seen_wake && pending_close_fds.empty()) {
      poller_cv.wait_for(lock, std::chrono::milliseconds(did_work ? 2 : 4),
                         [&] { return poller_stop || poller_wake_seq != seen_wake || !pending_close_fds.empty(); });
    }
  }
  FlushPendingCloses();
}

void EnsurePollerLocked() {
  if (poller_started || poller_stop) return;
  poller_started = true;
  poller_thread = std::thread(PollerLoop);
}

void WakePollerLocked() {
  ++poller_wake_seq;
  poller_cv.notify_one();
}

void WakePoller() {
  std::lock_guard<std::mutex> lock(mutex);
  WakePollerLocked();
}
#else
void EnsurePollerLocked() {}
void WakePollerLocked() {}
void WakePoller() {}
#endif

std::shared_ptr<Title> TitleOf(uint32_t handle) {
  std::lock_guard<std::mutex> lock(mutex);
  auto it = titles.find(handle);
  return it == titles.end() ? nullptr : it->second;
}

std::shared_ptr<SocketState> StateOf(uint32_t handle) {
  std::lock_guard<std::mutex> lock(mutex);
  auto it = sockets.find(handle);
  return it == sockets.end() ? nullptr : it->second;
}

#if defined(__SWITCH__)
struct AsyncBufSend {
  SocketState* st;
  uint32_t* error;
  int64_t operator()(const char* data, size_t size, bool& would_block) const {
    std::lock_guard<std::mutex> io_lock(st->io_mutex);
    if (st->pending_error) {
      *error = st->pending_error;
      return -1;
    }
    if (st->tx_shutdown) {
      *error = kENotConn;
      return -1;
    }
    const size_t avail = st->TxAvailLocked();
    if (avail >= kMaxAsyncBuf) {
      *error = sock::kEWouldBlock;
      would_block = true;
      return -1;
    }
    const size_t take = std::min(size, kMaxAsyncBuf - avail);
    const size_t old_sz = st->tx_buf.size();
    st->tx_buf.resize(old_sz + take);
    std::memcpy(st->tx_buf.data() + old_sz, data, take);
    return int64_t(take);
  }
};
#else
struct SocketSend {
  sock::Handle fd;
  uint32_t* error;
  int64_t operator()(const char* data, size_t size, bool& would_block) const {
    const int64_t n = sock::Send(fd, data, size);
    if (n < 0) {
      *error = sock::LastError();
      would_block = *error == sock::kEWouldBlock;
    }
    return n;
  }
};

bool TitleWaiting(const std::shared_ptr<Title>& title, sock::Handle fd) {
  if (!title) return false;
  std::lock_guard<std::mutex> lock(title->mutex);
  uint32_t error = 0;
  return title->stream.Flush(SocketSend{fd, &error}) == LspTitleStream::kWouldBlock;
}
#endif

sock::Handle Fd(uint32_t handle) {
  auto st = StateOf(handle);
  return st ? st->fd : sock::kInvalid;
}

size_t ReadSet(uint8_t* base, uint32_t set, uint32_t out[kMaxFdSet]) {
  if (!set) return 0;
  const uint32_t count = std::min<uint32_t>(Load32(GuestPtr(base, set)), uint32_t(kMaxFdSet));
  for (uint32_t i = 0; i < count; ++i) {
    out[i] = Load32(GuestPtr(base, set + 4 + 4 * i));
  }
  return count;
}

void WriteSet(uint8_t* base, uint32_t set, const uint32_t* handles, size_t count) {
  if (!set) return;
  Store32(GuestPtr(base, set), uint32_t(count));
  for (size_t i = 0; i < count; ++i) {
    Store32(GuestPtr(base, set + 4 + 4 * i), handles[i]);
  }
}

}  // namespace

void NoteTitleServerIp(uint32_t ip) {
  if (!ip) return;
  std::lock_guard<std::mutex> lock(mutex);
  known_title_ips.insert(ip);
}

void ResetTitleConnections() {
  std::vector<std::shared_ptr<SocketState>> active_states;
  {
    std::lock_guard<std::mutex> lock(mutex);
    active_states.reserve(titles.size());
    for (const auto& [handle, title] : titles) {
      auto it = sockets.find(handle);
      if (it != sockets.end() && it->second && it->second->fd != sock::kInvalid) {
        active_states.push_back(it->second);
      }
    }
    titles.clear();
    last_logged_target_ip = 0;
    last_logged_target_port = 0;
    target_log_count = 0;
    WakePollerLocked();
  }
  for (const auto& st : active_states) {
#if defined(__SWITCH__)
    {
      std::lock_guard<std::mutex> io_lock(st->io_mutex);
      st->rx_eof = true;
      st->tx_shutdown = true;
      st->pending_error = sock::kENotConn;
      st->io_cv.notify_all();
    }
#endif
    ::shutdown(st->fd, SHUT_RDWR);
  }
  if (!active_states.empty()) {
    REXLOG_INFO("FORZA_LIVE: reset {} active LSP title TCP connection(s) for server switch",
                active_states.size());
  }
}

void ShutdownPoller() {
#if defined(__SWITCH__)
  std::thread to_join;
  {
    std::lock_guard<std::mutex> lock(mutex);
    poller_stop = true;
    ++poller_wake_seq;
    poller_cv.notify_all();
    if (poller_thread.joinable()) {
      to_join = std::move(poller_thread);
    }
    poller_started = false;
  }
  if (to_join.joinable()) {
    to_join.join();
  }
#endif
}

bool IsOurs(uint32_t handle) {
  return (handle & 0xFFFF0000) == kHandleBase && Fd(handle) != sock::kInvalid;
}

uint32_t Socket() {
  if (!sock::Startup()) return uint32_t(Fail(sock::kENotConn));
  sock::Handle fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd == sock::kInvalid) return uint32_t(Fail(sock::LastError()));
  int one = 1;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
#if defined(__SWITCH__)
  // Always keep host fd non-blocking on Switch; guest blocking semantics (if ever used) are
  // handled by PollerLoop + io_cv without stalling bsd:u.
  sock::SetNonblocking(fd, true);
#endif
  std::lock_guard<std::mutex> lock(mutex);
  uint32_t handle = kHandleBase + (next_handle++ & 0xFFFF);
  sockets[handle] = std::make_shared<SocketState>(fd);
  EnsurePollerLocked();
  WakePollerLocked();
  return handle;
}

int32_t Connect(uint32_t handle, uint32_t ip, uint16_t port) {
  auto st = StateOf(handle);
  if (!st || st->fd == sock::kInvalid) return Fail(kENotSock);
  uint32_t server_ip = 0;
  uint16_t http_port = 0;
  const bool have_http = forza::LiveServerHttp(server_ip, http_port);
  bool known_title = false;
  {
    std::lock_guard<std::mutex> lock(mutex);
    if (have_http && server_ip) known_title_ips.insert(server_ip);
    known_title = known_title_ips.count(ip) != 0;
  }
  const uint32_t orig_ip = ip;
  const uint16_t orig_port = port;
  const bool is_title = (have_http && (ip == server_ip || (known_title && port == 80)));
  if (is_title) {
    const bool stale_redirect = (ip != server_ip);
    ip = server_ip;
    port = http_port;
    bool should_log = false;
    {
      std::lock_guard<std::mutex> lock(mutex);
      if (ip != last_logged_target_ip || port != last_logged_target_port) {
        last_logged_target_ip = ip;
        last_logged_target_port = port;
        target_log_count = 0;
      }
      if (stale_redirect || target_log_count < 5) {
        ++target_log_count;
        should_log = true;
      }
    }
    if (should_log) {
      if (stale_redirect) {
        REXLOG_INFO("FORZA_LIVE: redirecting cached title server {}.{}.{}.{}:{} -> {}.{}.{}.{}:{}",
                    orig_ip >> 24, (orig_ip >> 16) & 0xFF, (orig_ip >> 8) & 0xFF, orig_ip & 0xFF,
                    orig_port, ip >> 24, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF, port);
      } else {
        REXLOG_INFO("FORZA_LIVE: title server connection {}.{}.{}.{} (LSP port {}) -> HTTP port {}",
                    ip >> 24, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF, orig_port, port);
      }
    }
    if (forza::live_auth::Ready()) {
      std::lock_guard<std::mutex> lock(mutex);
      titles[handle] = std::make_shared<Title>();
    }
  } else if (!have_http && known_title && port == 80) {
    REXLOG_INFO("FORZA_LIVE: deferring title TCP connect to {}.{}.{}.{}:80 while server reconnects",
                orig_ip >> 24, (orig_ip >> 16) & 0xFF, (orig_ip >> 8) & 0xFF, orig_ip & 0xFF);
    return Fail(kENotConn);
  }

#if defined(__SWITCH__)
  bool nonblocking = false;
  {
    std::lock_guard<std::mutex> io_lock(st->io_mutex);
    st->connect_ip = ip;
    st->connect_port = port;
    st->connect_requested = true;
    st->connect_initiated = false;
    st->connect_done = false;
    st->connected = false;
    st->pending_error = 0;
    st->rx_eof = false;
    st->tx_shutdown = false;
    st->tx_shutdown_sent = false;
    st->rx_buf.clear();
    st->rx_head = 0;
    st->tx_buf.clear();
    st->tx_head = 0;
    nonblocking = st->nonblocking;
  }
  WakePoller();
  if (nonblocking) {
    return Fail(sock::kEWouldBlock);
  }
  std::unique_lock<std::mutex> io_lock(st->io_mutex);
  st->io_cv.wait_for(io_lock, std::chrono::seconds(4),
                     [&] { return st->connect_done || st->closed.load(std::memory_order_acquire); });
  if (st->connected) return 0;
  return Fail(st->pending_error ? st->pending_error : kENotConn);
#else
  const sock::Handle fd = st->fd;
  st->cached_revents.store(0, std::memory_order_release);
  st->want_mask.store(0x7, std::memory_order_relaxed);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(ip);
  if (connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0) {
    st->cached_revents.store(POLLOUT, std::memory_order_release);
    WakePoller();
    return 0;
  }
  const uint32_t err = sock::LastError();
  if (err == sock::kEWouldBlock) {
    WakePoller();
  } else {
    REXLOG_WARN("FORZA_LIVE: TCP connect to {}.{}.{}.{}:{} failed (wsa={})", ip >> 24,
                (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF, port, err);
  }
  return Fail(err);
#endif
}

int32_t Ioctl(uint32_t handle, uint32_t cmd, uint8_t* arg) {
  auto st = StateOf(handle);
  if (!st || st->fd == sock::kInvalid) return Fail(kENotSock);
#if defined(__SWITCH__)
  if (cmd == kFionbio) {
    std::lock_guard<std::mutex> io_lock(st->io_mutex);
    st->nonblocking = (Load32(arg) != 0);
    return 0;
  }
  if (cmd == kFionread) {
    std::lock_guard<std::mutex> io_lock(st->io_mutex);
    Store32(arg, uint32_t(st->RxAvailLocked()));
    return 0;
  }
  return Fail(kEInval);
#else
  sock::Handle fd = st->fd;
  if (cmd == kFionbio) {
    if (!sock::SetNonblocking(fd, Load32(arg) != 0)) return Fail(sock::LastError());
    return 0;
  }
  if (cmd == kFionread) {
    uint32_t available = 0;
    if (!sock::BytesAvailable(fd, available)) return Fail(sock::LastError());
    Store32(arg, available);
    return 0;
  }
  return Fail(kEInval);
#endif
}

int32_t GetSockOpt(uint32_t handle, uint32_t level, uint32_t name, uint8_t* optval,
                   uint8_t* optlen) {
  auto st = StateOf(handle);
  if (!st || st->fd == sock::kInvalid) return Fail(kENotSock);
  if (!optval || !optlen || Load32(optlen) < 4) return Fail(kEInval);
  uint32_t value = 0;
  if (level == kSolSocket && name == kSoError) {
#if defined(__SWITCH__)
    std::lock_guard<std::mutex> io_lock(st->io_mutex);
    value = st->pending_error;
    st->pending_error = 0;
#else
    int err = 0;
    socklen_t len = sizeof(err);
    if (::getsockopt(st->fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0) {
      return Fail(sock::LastError());
    }
    value = sock::MapError(err);
#endif
  } else if (level == kSolSocket && (name == kSoSndBuf || name == kSoRcvBuf)) {
#if defined(__SWITCH__)
    value = uint32_t(kMaxAsyncBuf);
#else
    int val = 0;
    socklen_t len = sizeof(val);
    const int opt = name == kSoSndBuf ? SO_SNDBUF : SO_RCVBUF;
    if (::getsockopt(st->fd, SOL_SOCKET, opt, &val, &len) == 0 && val > 0) {
      value = uint32_t(val);
    } else {
      value = 0x10000;
    }
#endif
  } else if (level == kSolSocket && name == kSoType) {
    value = 1;  // SOCK_STREAM
  } else if (level == kIpProtoTcp && name == kTcpNoDelay) {
    value = 1u;
  }
  Store32(optval, value);
  Store32(optlen, 4);
  return 0;
}

int32_t Send(uint32_t handle, const uint8_t* data, uint32_t size) {
  auto st = StateOf(handle);
  if (!st || st->fd == sock::kInvalid) return Fail(kENotSock);
#if defined(__SWITCH__)
  if (const auto title = TitleOf(handle)) {
    std::lock_guard<std::mutex> lock(title->mutex);
    uint32_t error = 0;
    const int64_t n = title->stream.Send(data, size, AsyncBufSend{st.get(), &error});
    if (n == LspTitleStream::kWouldBlock) {
      WakePoller();
      return Fail(sock::kEWouldBlock);
    }
    if (n == LspTitleStream::kError) return Fail(error ? error : kENotConn);
    WakePoller();
    return int32_t(n);
  }
  uint32_t err = 0;
  int64_t n = 0;
  {
    std::lock_guard<std::mutex> io_lock(st->io_mutex);
    if (st->pending_error) {
      err = st->pending_error;
      n = -1;
    } else if (st->tx_shutdown) {
      err = kENotConn;
      n = -1;
    } else if (st->TxAvailLocked() >= kMaxAsyncBuf) {
      err = sock::kEWouldBlock;
      n = -1;
    } else {
      const size_t take = std::min<size_t>(size, kMaxAsyncBuf - st->TxAvailLocked());
      const size_t old_sz = st->tx_buf.size();
      st->tx_buf.resize(old_sz + take);
      std::memcpy(st->tx_buf.data() + old_sz, data, take);
      n = int64_t(take);
    }
  }
  if (n < 0) {
    if (err == sock::kEWouldBlock) WakePoller();
    return Fail(err);
  }
  WakePoller();
  return int32_t(n);
#else
  const sock::Handle fd = st->fd;
  if (const auto title = TitleOf(handle)) {
    std::lock_guard<std::mutex> lock(title->mutex);
    uint32_t error = 0;
    const int64_t n = title->stream.Send(data, size, SocketSend{fd, &error});
    if (n == LspTitleStream::kWouldBlock) {
      st->cached_revents.fetch_and(short(~POLLOUT), std::memory_order_acq_rel);
      WakePoller();
      return Fail(sock::kEWouldBlock);
    }
    if (n == LspTitleStream::kError) return Fail(error ? error : kENotConn);
    return int32_t(n);
  }
  const int64_t n = sock::Send(fd, data, size);
  if (n < 0) {
    const uint32_t err = sock::LastError();
    if (err == sock::kEWouldBlock) {
      st->cached_revents.fetch_and(short(~POLLOUT), std::memory_order_acq_rel);
      WakePoller();
    }
    return Fail(err);
  }
  return int32_t(n);
#endif
}

int32_t Recv(uint32_t handle, uint8_t* data, uint32_t size) {
  auto st = StateOf(handle);
  if (!st || st->fd == sock::kInvalid) return Fail(kENotSock);
#if defined(__SWITCH__)
  if (size == 0) return 0;
  bool wake = false;
  int32_t ret = 0;
  {
    std::lock_guard<std::mutex> io_lock(st->io_mutex);
    const size_t avail = st->RxAvailLocked();
    if (avail > 0) {
      const bool was_full = (avail >= kMaxAsyncBuf);
      const size_t take = std::min<size_t>(avail, size);
      std::memcpy(data, st->rx_buf.data() + st->rx_head, take);
      st->rx_head += take;
      st->CompactRxLocked();
      wake = was_full;
      ret = int32_t(take);
    } else if (st->pending_error) {
      const uint32_t err = st->pending_error;
      st->pending_error = 0;
      ret = Fail(err);
    } else if (st->rx_eof) {
      ret = 0;
    } else {
      // Even if the guest did not call FIONBIO=1 yet, return WSAEWOULDBLOCK on Switch so
      // Guest 8255AE10 never blocks inside synchronous bsd:u recv() during relay latency spikes.
      ret = Fail(sock::kEWouldBlock);
    }
  }
  if (wake) WakePoller();
  return ret;
#else
  const sock::Handle fd = st->fd;
  TitleWaiting(TitleOf(handle), fd);
  const int64_t n = sock::Recv(fd, data, size);
  if (n < 0) {
    const uint32_t err = sock::LastError();
    if (err == sock::kEWouldBlock) {
      st->cached_revents.fetch_and(short(~POLLIN), std::memory_order_acq_rel);
      WakePoller();
    }
    return Fail(err);
  }
  if (uint32_t(n) < size) {
    st->cached_revents.fetch_and(short(~POLLIN), std::memory_order_acq_rel);
    WakePoller();
  }
  return int32_t(n);
#endif
}

int32_t Shutdown(uint32_t handle, uint32_t how) {
  auto st = StateOf(handle);
  if (!st || st->fd == sock::kInvalid) return Fail(kENotSock);
#if defined(__SWITCH__)
  {
    std::lock_guard<std::mutex> io_lock(st->io_mutex);
    if (how == 1 || how == 2) st->tx_shutdown = true;
    if (how == 0 || how == 2) st->rx_eof = true;
    st->io_cv.notify_all();
  }
  WakePoller();
  return 0;
#else
  if (shutdown(st->fd, int(how)) != 0) {
    const uint32_t error = sock::LastError();
    if (error != kENotConn) return Fail(error);
  }
  return 0;
#endif
}

int32_t Close(uint32_t handle) {
  std::shared_ptr<SocketState> st;
  {
    std::lock_guard<std::mutex> lock(mutex);
    auto it = sockets.find(handle);
    if (it == sockets.end()) return Fail(kENotSock);
    st = std::move(it->second);
    sockets.erase(it);
    titles.erase(handle);
    if (st) {
      st->closed.store(true, std::memory_order_release);
#if defined(__SWITCH__)
      if (st->fd != sock::kInvalid) {
        pending_close_fds.push_back(st->fd);
      }
#endif
    }
    WakePollerLocked();
  }
#if defined(__SWITCH__)
  if (st) {
    std::lock_guard<std::mutex> io_lock(st->io_mutex);
    st->io_cv.notify_all();
  }
#else
  if (st && st->fd != sock::kInvalid) {
    sock::Close(st->fd);
  }
#endif
  return 0;
}

bool AllOurs(uint8_t* base, uint32_t readfds, uint32_t writefds, uint32_t exceptfds) {
  uint32_t buf[kMaxFdSet];
  size_t total = 0;
  const uint32_t sets[3] = {readfds, writefds, exceptfds};
  std::lock_guard<std::mutex> lock(mutex);
  for (uint32_t set : sets) {
    const size_t n = ReadSet(base, set, buf);
    for (size_t i = 0; i < n; ++i) {
      const uint32_t h = buf[i];
      if ((h & 0xFFFF0000u) != kHandleBase || sockets.find(h) == sockets.end()) return false;
      ++total;
    }
  }
  return total != 0;
}

int32_t Select(uint8_t* base, uint32_t readfds, uint32_t writefds, uint32_t exceptfds,
               uint32_t timeout) {
  uint32_t sets[3][kMaxFdSet];
  const size_t set_counts[3] = {ReadSet(base, readfds, sets[0]), ReadSet(base, writefds, sets[1]),
                                ReadSet(base, exceptfds, sets[2])};
  struct Entry {
    uint32_t handle = 0;
    std::shared_ptr<SocketState> state;
    std::shared_ptr<Title> title;
    uint8_t mask = 0;  // bit 0 = read, bit 1 = write, bit 2 = except
    short base_events = 0;
  };
  std::array<Entry, kMaxFdSet> entries;
  size_t n_entries = 0;
  {
    std::lock_guard<std::mutex> lock(mutex);
    for (int s = 0; s < 3; ++s) {
      for (size_t j = 0; j < set_counts[s]; ++j) {
        const uint32_t h = sets[s][j];
        size_t idx = n_entries;
        for (size_t k = 0; k < n_entries; ++k) {
          if (entries[k].handle == h) {
            idx = k;
            break;
          }
        }
        if (idx == n_entries) {
          if (n_entries >= kMaxFdSet) break;
          auto it = sockets.find(h);
          if (it == sockets.end() || !it->second || it->second->fd == sock::kInvalid) {
            return Fail(kENotSock);
          }
          auto tit = titles.find(h);
          entries[n_entries].handle = h;
          entries[n_entries].state = it->second;
          entries[n_entries].title = (tit == titles.end()) ? nullptr : tit->second;
          entries[n_entries].mask = uint8_t(1u << s);
          ++n_entries;
        } else {
          entries[idx].mask |= uint8_t(1u << s);
        }
      }
    }
  }

  int wait_ms = -1;
  if (timeout) {
    const int64_t us = int64_t(int32_t(Load32(GuestPtr(base, timeout)))) * 1000000 +
                       int32_t(Load32(GuestPtr(base, timeout + 4)));
    wait_ms = int(std::max<int64_t>(0, (us + 999) / 1000));
  }

  uint32_t ready[3][kMaxFdSet];
  size_t ready_n[3] = {0, 0, 0};

#if defined(__SWITCH__)
  // Pure in-memory readiness check: zero bsd:u IPC on Guest 8255AE10.
  auto collect_ready = [&]() -> size_t {
    ready_n[0] = ready_n[1] = ready_n[2] = 0;
    for (size_t i = 0; i < n_entries; ++i) {
      auto& e = entries[i];
      // Flush any buffered signed Title header bytes into tx_buf in memory (zero syscalls).
      bool title_full = false;
      if (e.title) {
        std::lock_guard<std::mutex> tlock(e.title->mutex);
        uint32_t err = 0;
        title_full = (e.title->stream.Flush(AsyncBufSend{e.state.get(), &err}) ==
                      LspTitleStream::kWouldBlock);
      }
      std::lock_guard<std::mutex> io_lock(e.state->io_mutex);
      const bool readable =
          e.state->RxAvailLocked() > 0 || e.state->rx_eof || (e.state->connected && e.state->pending_error != 0);
      const bool writable =
          e.state->connect_done && e.state->connected && e.state->pending_error == 0 &&
          !e.state->tx_shutdown && !title_full && e.state->TxAvailLocked() < kMaxAsyncBuf;
      const bool excepted = e.state->pending_error != 0;
      if ((e.mask & 1u) && readable) ready[0][ready_n[0]++] = e.handle;
      if ((e.mask & 2u) && writable) ready[1][ready_n[1]++] = e.handle;
      if ((e.mask & 4u) && excepted) ready[2][ready_n[2]++] = e.handle;
    }
    return ready_n[0] + ready_n[1] + ready_n[2];
  };

  size_t total_ready = collect_ready();
  if (total_ready == 0 && wait_ms != 0) {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(wait_ms < 0 ? 5000 : std::min(wait_ms, 5000));
    while (total_ready == 0 && std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      total_ready = collect_ready();
    }
  }
  WriteSet(base, readfds, ready[0], ready_n[0]);
  WriteSet(base, writefds, ready[1], ready_n[1]);
  WriteSet(base, exceptfds, ready[2], ready_n[2]);
  return int32_t(total_ready);
#else
  std::array<sock::PollFd, kMaxFdSet> polls;
  for (size_t i = 0; i < n_entries; ++i) {
    short ev = 0;
    if (entries[i].mask & 1u) ev |= POLLIN;
    if (entries[i].mask & 2u) ev |= POLLOUT;
    if (entries[i].mask & 4u) ev |= sock::kPollExcept;
    entries[i].base_events = ev;
    polls[i] = {entries[i].state->fd, ev, 0};
  }
  const auto start = std::chrono::steady_clock::now();
  for (;;) {
    bool waiting = false;
    for (size_t i = 0; i < n_entries; ++i) {
      polls[i].revents = 0;
      polls[i].events = entries[i].base_events;
      if (entries[i].title && TitleWaiting(entries[i].title, entries[i].state->fd)) {
        waiting = true;
        polls[i].events |= POLLOUT;
      }
    }
    int left = -1;
    if (wait_ms >= 0) {
      const int64_t elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  std::chrono::steady_clock::now() - start)
                                  .count();
      left = int(std::max<int64_t>(0, wait_ms - elapsed));
    }
    const int slice = waiting ? (left < 0 ? 10 : std::min(10, left)) : left;
    const int n = sock::Poll(polls.data(), n_entries, slice);
    if (n < 0) return Fail(sock::LastError());
    ready_n[0] = ready_n[1] = ready_n[2] = 0;
    for (size_t i = 0; i < n_entries; ++i) {
      const short r = polls[i].revents;
      entries[i].state->cached_revents.store(r, std::memory_order_release);
      const uint8_t mask = entries[i].mask;
      const bool still = (r & POLLOUT) && entries[i].title && TitleWaiting(entries[i].title, entries[i].state->fd);
      if ((mask & 1u) && (r & (POLLIN | POLLHUP | POLLERR)) != 0) {
        ready[0][ready_n[0]++] = entries[i].handle;
      }
      if ((mask & 2u) && (r & POLLOUT) && !(r & POLLERR) && !still) {
        ready[1][ready_n[1]++] = entries[i].handle;
      }
      if ((mask & 4u) && (r & (sock::kPollExcept | POLLERR)) != 0) {
        ready[2][ready_n[2]++] = entries[i].handle;
      }
    }
    const bool any = (ready_n[0] | ready_n[1] | ready_n[2]) != 0;
    if (any || !waiting || left == 0) break;
  }
  WriteSet(base, readfds, ready[0], ready_n[0]);
  WriteSet(base, writefds, ready[1], ready_n[1]);
  WriteSet(base, exceptfds, ready[2], ready_n[2]);
  return int32_t(ready_n[0] + ready_n[1] + ready_n[2]);
#endif
}

}  // namespace forza::tcp
