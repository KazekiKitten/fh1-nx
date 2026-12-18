// FH1-nx: Virtual System Link + Forza Live UDP relay / NAT hole-punching / volunteer relay
// and XNet/Winsock bridge (TCP LSP -> live_tcp.cpp, UDP/VDP -> VNet).

#include "gamertag_text.h"
#include "guest_memory_nx.h"
#include "identity.h"
#include "live.h"
#include "live_auth.h"
#include "live_connection.h"
#include "live_signin.h"
#include "live_tcp.h"
#include "platform_socket.h"
#include "server_browser.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/flags.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xevent.h>
#include <rex/system/xthread.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

using forza::GuestPtr;

namespace {

bool EnvFlag(const char* name) {
  const char* v = std::getenv(name);
  return v && *v && *v != '0';
}

bool NetTrace() {
  static const bool enabled =
      EnvFlag("FORZA_NETTRACE") && std::string(std::getenv("FORZA_NETTRACE")) != "packets";
  return enabled;
}

bool PacketTrace() {
  static const bool enabled = EnvFlag("FORZA_NETTRACE");
  return enabled;
}

// Dynamic check: zero overhead when offline, activates immediately if user enables Online in UI.
std::atomic<bool> g_vnet_started{false};
std::atomic<bool> g_shutting_down{false};
std::atomic<bool> g_skip_initial_connect_wait{false};
// -1 = unknown (not yet queried by guest), 0 = offline/local, 1 = SignedInToLive
std::atomic<int> g_observed_live_signin{-1};
// Latest measured Forza Live server UDP RTT in ms (>= 1), or -1 when offline/disconnected.
std::atomic<int32_t> g_live_ping_ms{-1};

bool NetOn() {
  if (g_shutting_down.load(std::memory_order_acquire)) return false;
  static const bool env_net = EnvFlag("FORZA_NET");
  return env_net || forza::LiveMode();
}

bool ShouldLog(std::atomic<uint64_t>& calls) {
  uint64_t n = calls.fetch_add(1, std::memory_order_relaxed);
  return n < 20 || n % 1000 == 0;
}

void Log(const char* name, std::atomic<uint64_t>& calls, const uint32_t (&in)[6], uint32_t result,
         const char* note, uint32_t lr = 0) {
  if (NetTrace() && ShouldLog(calls)) {
    REXLOG_INFO(
        "NETTRACE {}({:08X}, {:08X}, {:08X}, {:08X}, {:08X}, {:08X}) -> {:08X}{} [call {}] lr={:08X}",
        name, in[0], in[1], in[2], in[3], in[4], in[5], result, note, calls.load() - 1, lr);
  }
}

uint16_t Load16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
uint32_t Load32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | uint32_t(p[3]);
}
void Store16(uint8_t* p, uint16_t v) {
  p[0] = uint8_t(v >> 8);
  p[1] = uint8_t(v);
}
void Store32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}

void Traced(const char* name, forza::GuestFunc sdk, std::atomic<uint64_t>& calls, PPCContext& ctx,
            uint8_t* base) {
  const uint32_t in[6] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32};
  const uint32_t lr = uint32_t(ctx.lr);
  if (sdk) sdk(ctx, base);
  Log(name, calls, in, ctx.r3.u32, "", lr);
}

constexpr uint32_t kWsaEWouldBlock = 10035;
constexpr uint32_t kWsaENotSock = 10038;
constexpr uint32_t kWsaEMsgSize = 10040;
constexpr uint32_t kWsaEAddrInUse = 10048;
constexpr uint32_t kWsaENetUnreach = 10051;
constexpr uint32_t kWsaEInval = 10022;
constexpr uint32_t kWsaOperationAborted = 995;
constexpr uint32_t kWsaIoIncomplete = 996;
constexpr uint32_t kWsaIoPending = 997;
constexpr uint32_t kWsaENotConn = 10057;

constexpr uint32_t kStatusPending = 0x00000103;
constexpr uint32_t kStatusBufferOverflow = 0x80000005;
constexpr uint32_t kStatusCancelled = 0xC0000120;
constexpr uint32_t kFdRead = 0x01;
constexpr uint32_t kFdWrite = 0x02;

void LogPacket(const char* dir, uint32_t vip, uint16_t source_port, uint16_t port,
               const uint8_t* data, size_t size) {
  static std::atomic<uint64_t> count{0};
  uint64_t n = count.fetch_add(1, std::memory_order_relaxed);
  if (!PacketTrace() || (n >= 2000 && n % 500 != 0)) return;
  char hex[3 * 64 + 1] = {};
  for (size_t i = 0; i < std::min<size_t>(size, 64); ++i) {
    std::snprintf(hex + 3 * i, 4, "%02X ", data[i]);
  }
  REXLOG_INFO("FORZA_NET {} {} bytes {}:{} -> port {} vip {:08X} [{}] #{}", dir, size,
              (vip >> 16) == 0x004D ? "vip" : "ip", source_port, port, vip, hex, n);
}

constexpr uint32_t kHandleBase = 0x52450000;
constexpr uint32_t kMagic = 0x524E4554;  // 'RNET'
constexpr size_t kHeaderSize = 8;
constexpr uint16_t kHostPortFirst = 21300;
constexpr uint16_t kHostPortCount = 8;
constexpr uint32_t kSelfVip = 0x004D0001;
constexpr uint32_t kVipNet = 0x004D0000;
constexpr uint32_t kBroadcast = 0xFFFFFFFF;

constexpr uint32_t kLiveMagic = 0x524C5631;  // 'RLV1'
constexpr uint16_t kLiveVersion = 1;
constexpr uint16_t kLiveDefaultPort = 21200;

enum LiveType : uint8_t {
  kHello = 1,
  kWelcome,
  kError,
  kBroadcastMsg,
  kRelay,
  kForward,
  kPunch,
  kPunchAck,
  kData,
  kBye,
  kList,
  kPeers,
  kPresence,
  kInvite,
  kMatchPublish,
  kMatchSearch,
  kMatchResults,
  kWorldEvent,
  kChallenge,
  kStats,
  kStatsRows,
  kFriend,
  kChat,
  kRelayInfo = 27,
  kRelayBind,
  kRelayBound,
  kRelayPing,
  kRelayPong,
  kRelayChallenge,
};

constexpr uint32_t kLiveInaTag = 0xF0000000;

using Clock = std::chrono::steady_clock;

struct Datagram {
  uint32_t vip;
  uint16_t port;
  std::vector<uint8_t> data;
};

struct PendingRecv {
  uint32_t buffers = 0, count = 0;
  uint32_t from = 0, from_len = 0;
  uint32_t overlapped = 0;
};

struct GuestSocket {
  uint16_t port = 0;
  bool nonblocking = false;
  uint32_t connected_vip = 0;
  uint16_t connected_port = 0;
  std::deque<Datagram> queue;
  std::deque<PendingRecv> pending;
  uint32_t select_event = 0, select_mask = 0;
  std::unordered_map<uint32_t, uint32_t> options;
};

struct Endpoint {
  uint32_t ip = 0;
  uint16_t port = 0;
  bool operator==(const Endpoint& o) const { return ip == o.ip && port == o.port; }
  bool operator!=(const Endpoint& o) const { return !(*this == o); }
};

struct LivePeer {
  uint32_t vip = 0;
  Endpoint public_ep, local_ep;
  Endpoint direct;
  Clock::time_point punch_until{}, next_punch{}, punch_started{};
};

std::string IpString(uint32_t ip) {
  return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 0xFF) + "." +
         std::to_string((ip >> 8) & 0xFF) + "." + std::to_string(ip & 0xFF);
}

std::string PeerIpForLog(uint32_t ip) {
  const uint32_t a = ip >> 24, b = (ip >> 16) & 0xFF;
  const bool private_ip = a == 10 || a == 127 || (a == 172 && (b & 0xF0) == 16) ||
                          (a == 192 && b == 168) || (a == 100 && (b & 0xC0) == 64) ||
                          (a == 169 && b == 254);
  if (private_ip) return IpString(ip);
  return std::to_string(a) + "." + std::to_string(b) + ".x.x";
}

void WriteLanXnAddr(uint8_t* p, uint32_t ip, uint16_t port) {
  std::memset(p, 0, 36);
  Store32(p, ip);
  Store16(p + 8, port);
  const uint8_t mac[6] = {0x00, 0x22, 0x48, uint8_t(ip), uint8_t(port >> 8), uint8_t(port)};
  std::memcpy(p + 10, mac, 6);
}

void WriteLiveXnAddr(uint8_t* p, uint32_t id, uint16_t epoch, uint32_t public_ip) {
  std::memset(p, 0, 36);
  Store32(p, kLiveInaTag | id);
  Store32(p + 4, public_ip);
  Store16(p + 8, epoch);
  const uint8_t mac[6] = {0x02, uint8_t(id >> 16), uint8_t(id >> 8), uint8_t(id),
                          uint8_t(epoch >> 8), uint8_t(epoch)};
  std::memcpy(p + 10, mac, 6);
}

uint32_t Scatter(uint8_t* base, uint32_t buffers, uint32_t count, const std::vector<uint8_t>& data) {
  size_t done = 0;
  for (uint32_t i = 0; i < count && done < data.size(); ++i) {
    const uint8_t* b = GuestPtr(base, buffers + 8 * i);
    const size_t n = std::min<size_t>(Load32(b), data.size() - done);
    if (n) std::memcpy(GuestPtr(base, Load32(b + 4)), data.data() + done, n);
    done += n;
  }
  return uint32_t(done);
}

std::vector<uint8_t> Gather(uint8_t* base, uint32_t buffers, uint32_t count) {
  std::vector<uint8_t> data;
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t* b = GuestPtr(base, buffers + 8 * i);
    const uint8_t* p = GuestPtr(base, Load32(b + 4));
    data.insert(data.end(), p, p + Load32(b));
  }
  return data;
}

void WriteSockaddr(uint8_t* a, uint32_t ip, uint16_t port) {
  std::memset(a, 0, 16);
  Store16(a, 2);
  Store16(a + 2, port);
  Store32(a + 4, ip);
}

void SignalEvent(uint32_t handle) {
  if (!handle) return;
  auto* objs = REX_KERNEL_OBJECTS();
  if (!objs) return;
  if (auto ev = objs->LookupObject<rex::system::XEvent>(handle)) ev->Set(0, false);
}

class VNet {
 public:
  static VNet& Get() {
    static VNet net;
    return net;
  }

  bool Ready() const { return fd_ != forza::sock::kInvalid; }

  void Shutdown() {
    if (stop_.exchange(true)) return;
    Endpoint srv{};
    bool send_bye = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (live_ && live_id_ && server_.ip) {
        srv = server_;
        send_bye = true;
      }
      hello_sent_ = {};
      list_sent_ = {};
    }
    g_live_ping_ms.store(-1, std::memory_order_relaxed);
    if (send_bye && fd_ != forza::sock::kInvalid) {
      SendLive(srv, kBye, {});
    }
    if (fd_ != forza::sock::kInvalid) {
      forza::sock::Close(fd_);
      fd_ = forza::sock::kInvalid;
    }
    cv_.notify_all();
    if (live_thread_.joinable()) live_thread_.join();
    if (recv_thread_.joinable()) recv_thread_.join();
  }

  void ReconnectNow() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const bool now_live = forza::LiveMode();
      if (live_ && live_id_ && server_.ip) {
        SendLive(server_, kBye, {});
      }
      live_ = now_live;
      room_ = forza::LiveRoom();
      live_id_ = 0;
      live_epoch_ = 0;
      http_port_ = 0;
      server_ = {};
      public_ep_ = {};
      last_welcome_ = {};
      last_welcome_received_ = {};
      hello_sent_ = {};
      list_sent_ = {};
      signin_held_ = false;
      server_heard_.store(false);
      g_live_ping_ms.store(-1, std::memory_order_relaxed);
      refusal_code_ = 0;
      live_peers_.clear();
      live_id_by_vip_.clear();
      roster_.clear();
      roster_parts_.clear();
      roster_parts_seen_ = 0;
      vrelay_ = VolunteerRelay{};
      if (live_) {
        live_token_ = forza::sock::RandomU64();
        ParseServerSpecLocked();
      } else {
        server_host_.clear();
        forza::live_auth::SetServer("");
      }
      reconnect_gen_.fetch_add(1, std::memory_order_release);
    }
    forza::tcp::ResetTitleConnections();
    EnsureLiveThreadStarted();
    cv_.notify_all();
  }

  std::string ConnectionSummary() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!live_) return "OFFLINE";
    if (!forza::sock::HasInternetConnection()) return "NO WI-FI";
    if (refusal_code_) {
      return "REFUSED (ERR " + std::to_string(refusal_code_) + ")";
    }
    if (forza::live_connection::IsFresh(live_, live_id_, last_welcome_received_, Clock::now())) {
      return "CONNECTED (#" + std::to_string(live_id_) + ")";
    }
    if (server_.ip) return "CONNECTING...";
    return "RESOLVING...";
  }

  uint32_t CreateSocket() {
    std::lock_guard<std::mutex> lock(mutex_);
    uint32_t handle = kHandleBase + next_handle_++;
    sockets_[handle] = GuestSocket();
    return handle;
  }

  bool IsOurs(uint32_t handle) {
    std::lock_guard<std::mutex> lock(mutex_);
    return sockets_.count(handle) != 0;
  }

  void Close(uint32_t handle) {
    std::vector<uint32_t> events;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto it = sockets_.find(handle);
      if (it != sockets_.end()) {
        events = CancelRecvsLocked(it->second);
        sockets_.erase(it);
      }
      cv_.notify_all();
    }
    for (uint32_t e : events) SignalEvent(e);
  }

  bool LocalPort(uint32_t handle, uint16_t& port) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sockets_.find(handle);
    if (it == sockets_.end()) return false;
    port = it->second.port;
    return true;
  }

  void SetOption(uint32_t handle, uint32_t key, uint32_t value) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sockets_.find(handle);
    if (it != sockets_.end()) it->second.options[key] = value;
  }

  bool Option(uint32_t handle, uint32_t key, uint32_t& value) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sockets_.find(handle);
    if (it == sockets_.end()) return false;
    auto o = it->second.options.find(key);
    if (o == it->second.options.end()) return false;
    value = o->second;
    return true;
  }

  void SetBase(uint8_t* base) { base_.store(base, std::memory_order_relaxed); }

  uint32_t RecvOverlapped(uint32_t handle, const PendingRecv& r, uint32_t& bytes) {
    uint32_t event = 0, result = kWsaIoPending;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto it = sockets_.find(handle);
      if (it == sockets_.end()) return kWsaENotSock;
      GuestSocket& s = it->second;
      if (s.pending.empty() && !s.queue.empty()) {
        Datagram d = std::move(s.queue.front());
        s.queue.pop_front();
        result = CompleteRecvLocked(r, d, bytes, event) ? kWsaEMsgSize : 0;
      } else {
        uint8_t* ov = GuestPtr(base_.load(std::memory_order_relaxed), r.overlapped);
        Store32(ov + 4, 0);
        Store32(ov, kStatusPending);
        s.pending.push_back(r);
      }
    }
    SignalEvent(event);
    return result;
  }

  void CancelRecvs(uint32_t handle) {
    std::vector<uint32_t> events;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto it = sockets_.find(handle);
      if (it == sockets_.end()) return;
      events = CancelRecvsLocked(it->second);
    }
    for (uint32_t e : events) SignalEvent(e);
  }

  void WaitOverlapped(const uint8_t* ov) {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait_for(lock, std::chrono::milliseconds(100),
                 [&] { return Load32(ov) != kStatusPending || stop_.load(); });
  }

  uint32_t EventSelect(uint32_t handle, uint32_t event, uint32_t mask) {
    bool signal;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto it = sockets_.find(handle);
      if (it == sockets_.end()) return kWsaENotSock;
      GuestSocket& s = it->second;
      s.select_event = event;
      s.select_mask = event ? mask : 0;
      if (s.select_mask) s.nonblocking = true;
      signal = (s.select_mask & kFdWrite) || ((s.select_mask & kFdRead) && !s.queue.empty());
    }
    if (signal) SignalEvent(event);
    return 0;
  }

  uint32_t Bind(uint32_t handle, uint16_t port) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sockets_.find(handle);
    if (it == sockets_.end()) return kWsaENotSock;
    if (port == 0) port = next_ephemeral_++;
    for (auto& [h, s] : sockets_) {
      if (h != handle && s.port == port) return kWsaEAddrInUse;
    }
    it->second.port = port;
    return 0;
  }

  uint32_t SetNonblocking(uint32_t handle, bool nonblocking) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sockets_.find(handle);
    if (it == sockets_.end()) return kWsaENotSock;
    it->second.nonblocking = nonblocking;
    return 0;
  }

  uint32_t Connect(uint32_t handle, uint32_t vip, uint16_t port) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sockets_.find(handle);
    if (it == sockets_.end()) return kWsaENotSock;
    it->second.connected_vip = vip;
    it->second.connected_port = port;
    return 0;
  }

  bool Connected(uint32_t handle, uint32_t& vip, uint16_t& port) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sockets_.find(handle);
    if (it == sockets_.end() || !it->second.connected_vip) return false;
    vip = it->second.connected_vip;
    port = it->second.connected_port;
    return true;
  }

  uint32_t PendingBytes(uint32_t handle) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sockets_.find(handle);
    if (it == sockets_.end() || it->second.queue.empty()) return 0;
    return uint32_t(it->second.queue.front().data.size());
  }

  uint32_t SendTo(uint32_t handle, uint32_t vip, uint16_t port, const uint8_t* data, size_t size) {
    uint16_t source_port;
    bool live_now = false;
    uint32_t my_live_id = 0;
    Endpoint srv{};
    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto it = sockets_.find(handle);
      if (it == sockets_.end()) return kWsaENotSock;
      if (!it->second.port) it->second.port = next_ephemeral_++;
      source_port = it->second.port;
      live_now = live_;
      my_live_id = live_id_;
      srv = server_;
    }
    LogPacket("send", vip, source_port, port, data, size);
    if (vip == kSelfVip) {
      Deliver(kSelfVip, source_port, port, data, size);
      return 0;
    }
    if (vip == kBroadcast || (vip & 0xFF) == 0xFF) {
      if (!live_now || lan_) {
        std::vector<uint8_t> packet = LanPacket(source_port, port, data, size);
        for (uint16_t p = kHostPortFirst; p < kHostPortFirst + kHostPortCount; ++p) {
          if (p != host_port_) SendHost({INADDR_LOOPBACK, p}, packet);
          if (lan_) SendHost({INADDR_BROADCAST, p}, packet);
        }
      }
      if (live_now && my_live_id && srv.ip) {
        std::vector<uint8_t> body(4 + size);
        Store16(body.data(), source_port);
        Store16(body.data() + 2, port);
        std::memcpy(body.data() + 4, data, size);
        SendLive(srv, kBroadcastMsg, body);
      }
      return 0;
    }
    if (live_now) {
      uint32_t id = 0;
      Endpoint direct, relay = srv;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = live_id_by_vip_.find(vip);
        if (it != live_id_by_vip_.end()) {
          id = it->second;
          direct = live_peers_[id].direct;
          if (!direct.ip) StartPunchLocked(id);
          if (VolunteerRelayReachesLocked(id)) relay = vrelay_.ep;
        }
      }
      if (id) {
        if (direct.ip && !relay_only_) {
          std::vector<uint8_t> body(8 + size);
          Store32(body.data(), my_live_id);
          Store16(body.data() + 4, source_port);
          Store16(body.data() + 6, port);
          std::memcpy(body.data() + 8, data, size);
          SendLive(direct, kData, body);
        } else if (relay.ip) {
          std::vector<uint8_t> body(8 + size);
          Store32(body.data(), id);
          Store16(body.data() + 4, source_port);
          Store16(body.data() + 6, port);
          std::memcpy(body.data() + 8, data, size);
          SendLive(relay, kRelay, body);
        }
        return 0;
      }
    }
    Endpoint endpoint;
    if (!LanEndpointOf(vip, endpoint)) return kWsaENetUnreach;
    SendHost(endpoint, LanPacket(source_port, port, data, size));
    return 0;
  }

  uint32_t ReceiveFrom(uint32_t handle, Datagram& out) {
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
      auto it = sockets_.find(handle);
      if (it == sockets_.end() || stop_.load()) return kWsaENotSock;
      if (!it->second.queue.empty()) {
        out = std::move(it->second.queue.front());
        it->second.queue.pop_front();
        return 0;
      }
      if (it->second.nonblocking) return kWsaEWouldBlock;
      cv_.wait_for(lock, std::chrono::milliseconds(100));
    }
  }

  std::vector<uint32_t> WaitReadable(const std::vector<uint32_t>& handles, int64_t timeout_us) {
    std::unique_lock<std::mutex> lock(mutex_);
    auto deadline = Clock::now() + std::chrono::microseconds(timeout_us);
    for (;;) {
      std::vector<uint32_t> ready;
      for (uint32_t h : handles) {
        auto it = sockets_.find(h);
        if (it != sockets_.end() && !it->second.queue.empty()) ready.push_back(h);
      }
      if (!ready.empty() || timeout_us == 0 || stop_.load()) return ready;
      if (timeout_us < 0) {
        cv_.wait_for(lock, std::chrono::milliseconds(100));
      } else if (cv_.wait_until(lock, deadline) == std::cv_status::timeout) {
        timeout_us = 0;
      }
    }
  }

  void Resumed(double seconds) { resumed_.store(seconds); }

  void WriteSelfXnAddr(uint8_t* xna) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (live_id_) {
      WriteLiveXnAddr(xna, live_id_, live_epoch_, public_ep_.ip);
    } else {
      WriteLanXnAddr(xna, self_ip_, host_port_);
    }
  }

  bool LiveServerHttp(uint32_t& ip, uint16_t& port) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!live_ || !server_.ip || !http_port_) return false;
    ip = server_.ip;
    port = http_port_;
    return true;
  }

  bool LiveConnected() {
    std::lock_guard<std::mutex> lock(mutex_);
    return forza::live_connection::IsFresh(live_, live_id_, last_welcome_received_, Clock::now());
  }

  std::vector<forza::LiveFriend> Roster() {
    std::lock_guard<std::mutex> lock(mutex_);
    return roster_;
  }

  void SetPresence(uint32_t state, const uint8_t* session_info, const std::string& status,
                   const std::vector<uint8_t>& extra) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      presence_.assign(4 + 0x3C, 0);
      Store32(presence_.data(), state);
      if (session_info) std::memcpy(presence_.data() + 4, session_info, 0x3C);
      const std::string line = status.substr(0, 255);
      presence_.push_back(uint8_t(line.size()));
      presence_.insert(presence_.end(), line.begin(), line.end());
      presence_.insert(presence_.end(), extra.begin(),
                       extra.begin() + std::min<size_t>(extra.size(), 1024));
    }
    SendPresence();
  }

  void SendInvite(uint64_t xuid, const uint8_t* session_info) {
    Endpoint srv{};
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!live_ || !server_.ip) return;
      srv = server_;
    }
    std::vector<uint8_t> body(8 + 0x3C);
    Store32(body.data(), uint32_t(xuid >> 32));
    Store32(body.data() + 4, uint32_t(xuid));
    std::memcpy(body.data() + 8, session_info, 0x3C);
    SendLive(srv, kInvite, body);
  }

  bool SendMatch(LiveType type, const std::vector<uint8_t>& body) {
    std::vector<uint8_t> record;
    Endpoint srv{};
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (type == kMatchPublish && !body.empty()) {
        std::vector<uint8_t>& kept = body[0] <= 1 ? match_record_ : standby_record_;
        kept = body;
        if (!live_id_ || !server_.ip) return false;
        PatchHostLocked(kept);
        record = kept;
      } else if (!live_id_ || !server_.ip) {
        return false;
      } else if (signin_held_ && (type == kFriend || type == kChat)) {
        return false;
      }
      srv = server_;
    }
    SendLive(srv, type, record.empty() ? body : record);
    return true;
  }

  void PatchHostLocked(std::vector<uint8_t>& record) {
    constexpr size_t kHostAddress = 5 + 8;
    if (record.empty() || record[0] == 0 || record[0] == 3) return;
    if (record.size() < kHostAddress + 36) return;
    WriteLiveXnAddr(record.data() + kHostAddress, live_id_, live_epoch_, public_ep_.ip);
  }

  void ResendMatch() {
    std::vector<std::vector<uint8_t>> records;
    Endpoint srv{};
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!live_id_ || !server_.ip) return;
      srv = server_;
      for (auto* r : {&match_record_, &standby_record_}) {
        if (r->empty()) continue;
        PatchHostLocked(*r);
        records.push_back(*r);
      }
    }
    for (const auto& r : records) SendLive(srv, kMatchPublish, r);
  }

  uint32_t VipOfXnAddr(const uint8_t* xna) {
    const uint32_t ina = Load32(xna);
    if ((ina & 0xFF000000) == kLiveInaTag) {
      const uint32_t id = ina & 0x00FFFFFF;
      std::lock_guard<std::mutex> lock(mutex_);
      if (id == live_id_) return kSelfVip;
      return LivePeerLocked(id).vip;
    }
    return LanVipOf({ina, Load16(xna + 8)});
  }

  bool XnAddrOfVip(uint32_t vip, uint8_t* xna) {
    if (vip == kSelfVip) {
      WriteSelfXnAddr(xna);
      return true;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (auto it = live_id_by_vip_.find(vip); it != live_id_by_vip_.end()) {
      WriteLiveXnAddr(xna, it->second, live_epoch_, live_peers_[it->second].public_ep.ip);
      return true;
    }
    if (auto it = endpoint_by_vip_.find(vip); it != endpoint_by_vip_.end()) {
      WriteLanXnAddr(xna, it->second.ip, it->second.port);
      return true;
    }
    return false;
  }

 private:
  VNet() {
    g_vnet_started.store(true, std::memory_order_release);
    lan_ = EnvFlag("FORZA_NET_LAN");
    live_ = forza::LiveMode();
    relay_only_ = EnvFlag("FORZA_SERVER_RELAY");
    room_ = forza::LiveRoom();
    if (!forza::sock::Startup()) {
      REXLOG_WARN("FORZA_NET: socket service startup failed");
      return;
    }
    self_ip_ = INADDR_LOOPBACK;
    if (const char* ip = std::getenv("FORZA_NET_IP"); ip && *ip) {
      in_addr a{};
      if (inet_pton(AF_INET, ip, &a) == 1) self_ip_ = ntohl(a.s_addr);
    } else if (lan_ || live_) {
      self_ip_ = LanAddress();
    }
    fd_ = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd_ == forza::sock::kInvalid) {
      REXLOG_ERROR("FORZA_NET: UDP socket creation failed");
      return;
    }
    int one = 1;
    setsockopt(fd_, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&one), sizeof(one));
    const bool any = lan_ || live_;
    uint16_t first = kHostPortFirst, count = kHostPortCount;
    if (const char* port = std::getenv("FORZA_NET_PORT"); port && *port) {
      first = uint16_t(std::atoi(port));
      count = 1;
    }
    for (uint16_t p = first; p < first + count; ++p) {
      if (BindHost(any, p)) {
        host_port_ = p;
        break;
      }
    }
    if (!host_port_ && BindHost(any, 0)) {
      sockaddr_in a{};
      socklen_t len = sizeof(a);
      if (getsockname(fd_, reinterpret_cast<sockaddr*>(&a), &len) == 0) {
        host_port_ = ntohs(a.sin_port);
      }
    }
    if (!host_port_) {
      REXLOG_ERROR("FORZA_NET: no free host UDP port in {}-{}", first, first + count - 1);
      forza::sock::Close(fd_);
      fd_ = forza::sock::kInvalid;
      return;
    }
    REXLOG_INFO("FORZA_NET: virtual network on {} UDP {}{}", IpString(self_ip_), host_port_,
                lan_ ? " (LAN broadcast on)" : "");
    recv_thread_ = std::thread([this] { ReceiveLoop(); });
    if (live_) {
      live_token_ = forza::sock::RandomU64();
      {
        std::lock_guard<std::mutex> lock(mutex_);
        ParseServerSpecLocked();
      }
      EnsureLiveThreadStarted();
      // Wait briefly on initial startup so the game sees its Live address right away,
      // but never block long if Wi-Fi is off or if triggered from the UI thread.
      if (!g_skip_initial_connect_wait.exchange(false, std::memory_order_acq_rel) &&
          forza::sock::HasInternetConnection()) {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait_for(lock, std::chrono::milliseconds(1500),
                     [this] { return live_id_ != 0 || stop_.load(); });
      }
    }
  }

  void EnsureLiveThreadStarted() {
    std::lock_guard<std::mutex> lock(live_thread_mutex_);
    if (!live_thread_started_ && fd_ != forza::sock::kInvalid && !stop_.load()) {
      live_thread_started_ = true;
      live_thread_ = std::thread([this] { LiveLoop(); });
    }
  }

  bool BindHost(bool any, uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(any ? INADDR_ANY : INADDR_LOOPBACK);
    return bind(fd_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0;
  }

  static uint32_t LanAddress() {
    forza::sock::Handle s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == forza::sock::kInvalid) return INADDR_LOOPBACK;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(53);
    inet_pton(AF_INET, "192.0.2.1", &a.sin_addr);
    uint32_t ip = INADDR_LOOPBACK;
    if (connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0) {
      sockaddr_in local{};
      socklen_t len = sizeof(local);
      if (getsockname(s, reinterpret_cast<sockaddr*>(&local), &len) == 0) {
        ip = ntohl(local.sin_addr.s_addr);
      }
    }
    forza::sock::Close(s);
    return ip;
  }

  static std::vector<uint8_t> LanPacket(uint16_t source_port, uint16_t port, const uint8_t* data,
                                        size_t size) {
    std::vector<uint8_t> packet(kHeaderSize + size);
    Store32(packet.data(), kMagic);
    Store16(packet.data() + 4, source_port);
    Store16(packet.data() + 6, port);
    std::memcpy(packet.data() + kHeaderSize, data, size);
    return packet;
  }

  uint32_t LanVipOf(Endpoint endpoint) {
    if (endpoint.ip == self_ip_ && endpoint.port == host_port_) return kSelfVip;
    std::lock_guard<std::mutex> lock(mutex_);
    uint64_t key = uint64_t(endpoint.ip) << 16 | endpoint.port;
    auto it = vip_by_endpoint_.find(key);
    if (it != vip_by_endpoint_.end()) return it->second;
    uint32_t vip = kVipNet + next_vip_++;
    vip_by_endpoint_[key] = vip;
    endpoint_by_vip_[vip] = endpoint;
    REXLOG_INFO("FORZA_NET: peer {}:{} is 0.77.{}.{}", PeerIpForLog(endpoint.ip), endpoint.port,
                (vip >> 8) & 0xFF, vip & 0xFF);
    return vip;
  }

  bool LanEndpointOf(uint32_t vip, Endpoint& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = endpoint_by_vip_.find(vip);
    if (it == endpoint_by_vip_.end()) return false;
    out = it->second;
    return true;
  }

  LivePeer& LivePeerLocked(uint32_t id) {
    LivePeer& peer = live_peers_[id];
    if (!peer.vip) {
      peer.vip = kVipNet + next_vip_++;
      live_id_by_vip_[peer.vip] = id;
      REXLOG_INFO("FORZA_LIVE: player #{} is 0.77.{}.{}", id, (peer.vip >> 8) & 0xFF,
                  peer.vip & 0xFF);
    }
    return peer;
  }

  void StartPunchLocked(uint32_t id) {
    if (relay_only_) return;
    LivePeer& peer = LivePeerLocked(id);
    const auto now = Clock::now();
    if (peer.direct.ip || !peer.public_ep.ip) return;
    if (peer.punch_started != Clock::time_point{} &&
        now - peer.punch_started < std::chrono::seconds(30)) {
      return;
    }
    peer.punch_started = now;
    peer.punch_until = now + std::chrono::seconds(6);
    peer.next_punch = now;
  }

  bool VolunteerRelayReachesLocked(uint32_t id) const {
    return vrelay_.bound && Clock::now() < vrelay_.expires &&
           std::find(vrelay_.peers.begin(), vrelay_.peers.end(), id) != vrelay_.peers.end();
  }

  void OnRelayInfo(const uint8_t* p, size_t n) {
    if (n < 1) return;
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = Clock::now();
    if (p[0] == 0 && n >= 4) {
      const uint16_t version = Load16(p + 1);
      const size_t count = std::min<size_t>(p[3], (n - 4) / 7);
      probes_.clear();
      for (size_t i = 0; i < count; ++i) {
        const uint8_t* e = p + 4 + 7 * i;
        probes_.push_back({e[0], {Load32(e + 1), Load16(e + 5)}, {}, 0xFFFF, 0});
      }
      probe_version_ = version;
      probe_report_ = now + std::chrono::seconds(2);
      probe_reported_ = false;
      return;
    }
    if (p[0] != 2 || n < 8) return;
    const Endpoint ep{Load32(p + 1), Load16(p + 5)};
    const size_t ticket_size = p[7];
    if (!ep.ip) {
      if (vrelay_.ep.ip) {
        REXLOG_INFO("FORZA_LIVE: relay withdrawn; using server relay");
      }
      vrelay_ = VolunteerRelay{};
      return;
    }
    if (8 + ticket_size + 1 > n) return;
    std::vector<uint8_t> ticket(p + 8, p + 8 + ticket_size);
    const size_t count = std::min<size_t>(p[8 + ticket_size], (n - 9 - ticket_size) / 4);
    std::vector<uint32_t> peers;
    for (size_t i = 0; i < count; ++i) peers.push_back(Load32(p + 9 + ticket_size + 4 * i));
    if (ep != vrelay_.ep) {
      REXLOG_INFO("FORZA_LIVE: server offered relay {}:{} for {} player(s)", PeerIpForLog(ep.ip),
                  ep.port, peers.size());
      vrelay_ = VolunteerRelay{};
      vrelay_.ep = ep;
    }
    if (ticket != vrelay_.ticket) {
      vrelay_.ticket = std::move(ticket);
      vrelay_.next_bind = now;
    }
    vrelay_.peers = std::move(peers);
  }

  void RelayTick(Clock::time_point now) {
    std::vector<std::pair<Endpoint, std::vector<uint8_t>>> out;
    std::vector<uint8_t> report;
    Endpoint srv{};
    {
      std::lock_guard<std::mutex> lock(mutex_);
      srv = server_;
      if (vrelay_.ep.ip && vrelay_.bound && now >= vrelay_.expires) {
        REXLOG_INFO("FORZA_LIVE: relay ticket expired; falling back to server relay");
        vrelay_.bound = false;
      }
      if (vrelay_.ep.ip && vrelay_.bound && now - vrelay_.last_bound > std::chrono::seconds(7)) {
        REXLOG_INFO("FORZA_LIVE: relay timed out; falling back to server relay");
        vrelay_.bound = false;
      }
      if (vrelay_.ep.ip && !vrelay_.ticket.empty() && now >= vrelay_.next_bind) {
        vrelay_.next_bind = now + std::chrono::seconds(vrelay_.bound ? 3 : 1);
        std::vector<uint8_t> bind = vrelay_.ticket;
        bind.insert(bind.end(), vrelay_.cookie.begin(), vrelay_.cookie.end());
        out.push_back({vrelay_.ep, std::move(bind)});
      }
      for (RelayProbe& probe : probes_) {
        if (probe.sent_count < 2 && now >= probe.sent + std::chrono::milliseconds(500) &&
            probe.ms == 0xFFFF && !probe_reported_) {
          probe.sent = now;
          probe.sent_count++;
          std::vector<uint8_t> body(3);
          Store16(body.data(), probe_version_);
          body[2] = probe.index;
          out.push_back({probe.ep, body});
        }
      }
      if (!probes_.empty() && !probe_reported_ && now >= probe_report_) {
        probe_reported_ = true;
        report = {1, 0, 0, uint8_t(probes_.size())};
        Store16(report.data() + 1, probe_version_);
        for (const RelayProbe& probe : probes_) {
          report.push_back(probe.index);
          report.push_back(uint8_t(probe.ms >> 8));
          report.push_back(uint8_t(probe.ms));
        }
      }
    }
    for (auto& [to, body] : out) {
      SendLive(to, body.size() == 3 ? kRelayPing : kRelayBind, body);
    }
    if (!report.empty() && srv.ip) SendLive(srv, kRelayInfo, report);
  }

  std::string ServerNameLocked() const {
    return server_host_ + ":" + std::to_string(server_port_);
  }

  std::string ServerName() {
    std::lock_guard<std::mutex> lock(mutex_);
    return ServerNameLocked();
  }

  void ParseServerSpecLocked() {
    std::string spec = forza::LiveServerSpec();
    server_port_ = kLiveDefaultPort;
    if (auto colon = spec.rfind(':'); colon != std::string::npos) {
      int p = std::atoi(spec.c_str() + colon + 1);
      if (p > 0 && p <= 65535) server_port_ = uint16_t(p);
      spec.resize(colon);
    }
    server_host_ = spec;
    forza::live_auth::SetServer(server_host_);
  }

  bool ResolveServer() {
    std::string host;
    uint16_t port = kLiveDefaultPort;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      host = server_host_;
      port = server_port_;
    }
    if (host.empty()) return false;
    if (!forza::sock::HasInternetConnection()) return false;

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || !result) {
      REXLOG_WARN("FORZA_LIVE: cannot resolve server {}", host);
      return false;
    }
    uint32_t ip = ntohl(reinterpret_cast<sockaddr_in*>(result->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(result);
    forza::tcp::NoteTitleServerIp(ip);
    std::lock_guard<std::mutex> lock(mutex_);
    if (host != server_host_) return false;  // changed mid-resolve
    if (ip != server_.ip) {
      REXLOG_INFO("FORZA_LIVE: server {}:{} is {}", host, port, IpString(ip));
    }
    server_ = {ip, port};
    return true;
  }

  void SendLive(Endpoint to, LiveType type, const std::vector<uint8_t>& body) {
    if (!to.ip || fd_ == forza::sock::kInvalid) return;
    std::vector<uint8_t> packet(5 + body.size());
    Store32(packet.data(), kLiveMagic);
    packet[4] = type;
    if (!body.empty()) std::memcpy(packet.data() + 5, body.data(), body.size());
    SendHost(to, packet);
  }

  void SendHello() {
    Endpoint srv{};
    uint64_t token = 0;
    std::string room;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!live_ || !server_.ip) return;
      srv = server_;
      token = live_token_;
      room = room_;
    }
    const std::string name = forza::IdentityGamertag();
    std::vector<uint8_t> body(24);
    Store16(body.data(), kLiveVersion);
    Store32(body.data() + 2, uint32_t(token >> 32));
    Store32(body.data() + 6, uint32_t(token));
    const uint64_t xuid = forza::IdentityXuid();
    Store32(body.data() + 10, uint32_t(xuid >> 32));
    Store32(body.data() + 14, uint32_t(xuid));
    Store32(body.data() + 18, self_ip_);
    Store16(body.data() + 22, host_port_);
    body.push_back(uint8_t(room.size()));
    body.insert(body.end(), room.begin(), room.end());
    body.push_back(uint8_t(name.size()));
    body.insert(body.end(), name.begin(), name.end());
    // Features: 0x01 invites, 0x02 friends, 0x04 chat, 0x08 Co-op Festival world,
    // 0x10 standby match tracking, 0x40 volunteer relays.
    body.push_back(0x5F);
    const std::vector<uint8_t> tail = forza::live_auth::HelloTail(body);
    body.insert(body.end(), tail.begin(), tail.end());
    {
      std::lock_guard<std::mutex> lock(mutex_);
      hello_sent_ = Clock::now();
    }
    SendLive(srv, kHello, body);
  }

  void SendPresence() {
    std::vector<uint8_t> body;
    Endpoint srv{};
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!live_ || !live_id_ || !server_.ip || presence_.empty()) return;
      body = presence_;
      srv = server_;
    }
    SendLive(srv, kPresence, body);
  }

  void LiveLoop() {
    forza::sock::LowerBackgroundThreadPriority();
    Clock::time_point next_hello{}, next_resolve{}, next_list{}, next_match{};
    bool resolved = false;
    Clock::time_point first_hello{}, next_reresolve{};
    bool told_silent = false;
    Clock::time_point last_pass = Clock::now();
    uint32_t seen_gen = reconnect_gen_.load(std::memory_order_acquire);

    while (!stop_.load(std::memory_order_acquire)) {
      const auto now = Clock::now();
      const uint32_t gen = reconnect_gen_.load(std::memory_order_acquire);
      if (gen != seen_gen) {
        seen_gen = gen;
        resolved = false;
        told_silent = false;
        next_resolve = next_hello = next_list = now;
      }

      bool live_now = false;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        live_now = live_;
      }
      if (!live_now) {
        last_pass = now;
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait_for(lock, std::chrono::milliseconds(250),
                     [&] { return stop_.load() || reconnect_gen_.load() != seen_gen; });
        continue;
      }

      double away = resumed_.exchange(0);
      if (now - last_pass >= std::chrono::seconds(2)) {
        away += std::chrono::duration<double>(now - last_pass).count();
      }
      if (away > 0 && resolved) {
        REXLOG_INFO("FORZA_LIVE: back after {:.0f} s; re-signing in to {}", away, ServerName());
        next_hello = next_list = now;
        rejoining_ = true;
        std::lock_guard<std::mutex> lock(mutex_);
        last_welcome_ = now;
        hello_sent_ = {};
        list_sent_ = {};
        signin_held_ = true;
        g_live_ping_ms.store(-1, std::memory_order_relaxed);
      }
      if (!resolved && now >= next_resolve) {
        resolved = ResolveServer();
        next_resolve = now + std::chrono::seconds(resolved ? 10 : 5);
        if (resolved) {
          first_hello = now;
          next_reresolve = now + std::chrono::seconds(30);
        }
      }
      if (resolved) {
        bool welcomed;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          welcomed = live_id_ != 0;
        }
        if (!welcomed && now >= next_reresolve) {
          ResolveServer();
          next_reresolve = now + std::chrono::seconds(30);
        }
        if (!welcomed && !told_silent && !server_heard_ &&
            now - first_hello >= std::chrono::seconds(30)) {
          told_silent = true;
          Endpoint to;
          {
            std::lock_guard<std::mutex> lock(mutex_);
            to = server_;
          }
          REXLOG_WARN("FORZA_LIVE: {} ({}:{}) has not answered in 30 s; check Wi-Fi/firewall",
                      ServerName(), IpString(to.ip), to.port);
        }
      }
      if (resolved && now >= next_hello) {
        SendHello();
        SendPresence();
        ResendMatch();
        std::lock_guard<std::mutex> lock(mutex_);
        next_hello = now + std::chrono::seconds(live_id_ ? 5 : 1);
        if (live_id_ && now - last_welcome_ > std::chrono::seconds(20)) {
          REXLOG_WARN("FORZA_LIVE: lost server {}; reconnecting", ServerNameLocked());
          last_welcome_ = now;
        }
        if (!forza::live_connection::IsFresh(live_, live_id_, last_welcome_received_, now)) {
          g_live_ping_ms.store(-1, std::memory_order_relaxed);
        }
      }
      if (resolved && now >= next_list && forza::LiveSignin()) {
        bool signed_in;
        Endpoint srv{};
        {
          std::lock_guard<std::mutex> lock(mutex_);
          signed_in = forza::live_signin::MaySendSignedIn(live_id_, signin_held_,
                                                          last_welcome_received_, now);
          srv = server_;
        }
        if (signed_in && srv.ip) {
          next_list = now + std::chrono::seconds(3);
          {
            std::lock_guard<std::mutex> lock(mutex_);
            list_sent_ = Clock::now();
          }
          SendLive(srv, kList, {});
        }
      }
      if (resolved) {
        bool warn;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          warn = resign_.ShouldWarn(now);
        }
        if (warn) {
          REXLOG_WARN("FORZA_LIVE: {} asked to re-sign in and did not welcome back in {} s",
                      ServerName(), forza::live_signin::kResignGrace.count());
        }
      }
      std::vector<std::pair<Endpoint, std::vector<uint8_t>>> punches;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& [id, peer] : live_peers_) {
          if (peer.direct.ip || now >= peer.punch_until || now < peer.next_punch) continue;
          peer.next_punch = now + std::chrono::milliseconds(300);
          std::vector<uint8_t> body(10);
          Store32(body.data(), live_id_);
          Store32(body.data() + 4, id);
          Store16(body.data() + 8, live_epoch_);
          punches.push_back({peer.public_ep, body});
          if (peer.local_ep.ip && peer.local_ep != peer.public_ep) {
            punches.push_back({peer.local_ep, body});
          }
        }
      }
      for (auto& [to, body] : punches) SendLive(to, kPunch, body);
      if (resolved) RelayTick(now);
      int roster_changed;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        roster_changed = roster_changed_;
        roster_changed_ = 0;
      }
      if (roster_changed) forza::LiveRosterChanged(roster_changed == 2);
      if (resolved && now >= next_match) {
        next_match = now + std::chrono::seconds(1);
        forza::LiveMatchTick();
        forza::LiveFriendsTick();
      }
      last_pass = Clock::now();
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait_for(lock, std::chrono::milliseconds(100),
                   [&] { return stop_.load() || reconnect_gen_.load() != seen_gen; });
    }
  }

  void OnLive(Endpoint from, uint8_t type, const uint8_t* p, size_t n) {
    bool from_server = false, from_relay = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      from_server = from == server_;
      from_relay = !from_server && vrelay_.ep.ip && from == vrelay_.ep;
    }
    if (from_server) server_heard_ = true;
    if (from_relay && type == kError) {
      if (n < 3) return;
      std::lock_guard<std::mutex> lock(mutex_);
      if (vrelay_.bound) {
        const size_t size = std::min<size_t>(Load16(p + 1), n - 3);
        REXLOG_INFO("FORZA_LIVE: relay says {}: {}", p[0],
                    std::string(reinterpret_cast<const char*>(p + 3), size));
      }
      vrelay_.bound = false;
      vrelay_.next_bind = Clock::now() + std::chrono::seconds(p[0] == 1 ? 0 : 5);
      return;
    }
    switch (type) {
      case kRelayInfo:
        if (from_server) OnRelayInfo(p, n);
        return;
      case kRelayChallenge: {
        if (!from_relay || n != 16) return;
        std::vector<uint8_t> bind;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          if (vrelay_.ticket.empty()) return;
          vrelay_.cookie.assign(p, p + n);
          bind = vrelay_.ticket;
          bind.insert(bind.end(), p, p + n);
        }
        SendLive(from, kRelayBind, bind);
        return;
      }
      case kRelayBound: {
        if (!from_relay || n < 16) return;
        std::lock_guard<std::mutex> lock(mutex_);
        if (!vrelay_.bound) {
          REXLOG_INFO("FORZA_LIVE: relayed through {}:{} for {} player(s)", PeerIpForLog(from.ip),
                      from.port, vrelay_.peers.size());
        }
        vrelay_.bound = true;
        vrelay_.last_bound = Clock::now();
        vrelay_.expires = vrelay_.last_bound + std::chrono::seconds(Load32(p + 12));
        return;
      }
      case kRelayPong: {
        if (n < 3) return;
        std::lock_guard<std::mutex> lock(mutex_);
        for (RelayProbe& probe : probes_) {
          if (probe.ep == from && probe.index == p[2] && Load16(p) == probe_version_ &&
              probe.ms == 0xFFFF) {
            const auto ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - probe.sent)
                    .count();
            probe.ms = uint16_t(std::min<int64_t>(ms, 0xFFFE));
          }
        }
        return;
      }
      default:
        break;
    }

    switch (type) {
      case kWelcome: {
        if (!from_server || n < 14) return;
        const auto rx_now = Clock::now();
        const uint32_t id = Load32(p), public_ip = Load32(p + 6);
        const uint16_t epoch = Load16(p + 4), public_port = Load16(p + 10);
        const size_t motd_size = std::min<size_t>(Load16(p + 12), n - 14);
        const size_t auth_at = 14 + motd_size + 2;
        const bool hello_now = forza::live_auth::OnWelcome(n > auth_at ? p + auth_at : nullptr,
                                                           n > auth_at ? n - auth_at : 0);
        bool changed;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          if (hello_sent_ != Clock::time_point{}) {
            const int64_t rtt_ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(rx_now - hello_sent_).count();
            hello_sent_ = {};
            if (rtt_ms >= 0 && rtt_ms < 10000) {
              g_live_ping_ms.store(int32_t(std::max<int64_t>(1, rtt_ms)),
                                   std::memory_order_relaxed);
            }
          }
          if (n >= 14 + motd_size + 2) http_port_ = Load16(p + 14 + motd_size);
          changed = id != live_id_ || epoch != live_epoch_;
          live_id_ = id;
          live_epoch_ = epoch;
          public_ep_ = {public_ip, public_port};
          last_welcome_ = rx_now;
          last_welcome_received_ = rx_now;
          signin_held_ = hello_now;
          refusal_code_ = 0;
          resign_.Welcomed();
          cv_.notify_all();
        }
        if (rejoining_.exchange(false) || changed) {
          REXLOG_INFO("FORZA_LIVE: signed in to {} as {} (player #{}), public {}:{}{}{}",
                      ServerName(), forza::IdentityGamertag(), id, IpString(public_ip), public_port,
                      motd_size ? ": " : "",
                      std::string(reinterpret_cast<const char*>(p + 14), motd_size));
        }
        if (hello_now) SendHello();
        return;
      }
      case kError: {
        if (!from_server || n < 3) return;
        const uint8_t code = p[0];
        const std::string detail(reinterpret_cast<const char*>(p + 3),
                                 std::min<size_t>(Load16(p + 1), n - 3));
        bool log = false, last = false;
        std::string notice;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          log = server_errors_.Take(code, last);
          if (code == 1) {
            resign_.Asked(Clock::now());
            signin_held_ = true;
          }
          if (forza::live_signin::IsRefusal(code)) {
            refusal_code_ = code;
            hello_sent_ = {};
            list_sent_ = {};
            g_live_ping_ms.store(-1, std::memory_order_relaxed);
            if (!noticed_[code]) {
              noticed_[code] = true;
              notice = forza::live_signin::NoticeText(code);
            }
          }
        }
        if (log) {
          const std::string text = forza::live_signin::ErrorText(code, ServerName(), detail);
          const char* more = last ? " (further lines suppressed)" : "";
          if (code == 1) {
            REXLOG_INFO("FORZA_LIVE: {} (error 1){}", text, more);
          } else {
            REXLOG_WARN("FORZA_LIVE: server error {}: {}{}", code, text, more);
          }
        }
        if (!notice.empty()) forza::LiveOnlineNotice(notice);
        if (code == 1) SendHello();
        return;
      }
      case kForward: {
        if (!(from_server || from_relay) || n < 20) return;
        const uint32_t id = Load32(p);
        uint32_t vip;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          LivePeer& peer = LivePeerLocked(id);
          if (from_server) {
            peer.public_ep = {Load32(p + 4), Load16(p + 8)};
            peer.local_ep = {Load32(p + 10), Load16(p + 14)};
          }
          vip = peer.vip;
          if (!peer.direct.ip) StartPunchLocked(id);
        }
        Deliver(vip, Load16(p + 16), Load16(p + 18), p + 20, n - 20);
        return;
      }
      case kPunch:
      case kPunchAck: {
        if (n < 10) return;
        const uint32_t id = Load32(p);
        std::vector<uint8_t> ack;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          if (relay_only_ || Load32(p + 4) != live_id_ || Load16(p + 8) != live_epoch_) return;
          LivePeer& peer = LivePeerLocked(id);
          if (!peer.direct.ip) {
            REXLOG_INFO("FORZA_LIVE: direct path to player #{} via {}:{}", id,
                        PeerIpForLog(from.ip), from.port);
            peer.direct = from;
          }
          if (type == kPunch) {
            ack.resize(10);
            Store32(ack.data(), live_id_);
            Store32(ack.data() + 4, id);
            Store16(ack.data() + 8, live_epoch_);
          }
        }
        if (!ack.empty()) SendLive(from, kPunchAck, ack);
        return;
      }
      case kData: {
        if (n < 8) return;
        uint32_t vip;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          auto it = live_peers_.find(Load32(p));
          if (it == live_peers_.end()) return;
          LivePeer& peer = it->second;
          if (from != peer.direct && from != peer.public_ep && from != peer.local_ep) return;
          if (!peer.direct.ip) peer.direct = from;
          vip = peer.vip;
        }
        Deliver(vip, Load16(p + 4), Load16(p + 6), p + 8, n - 8);
        return;
      }
      case kInvite: {
        if (!from_server || n < 13) return;
        forza::LiveInvite invite;
        invite.inviter_xuid = uint64_t(Load32(p + 4)) << 32 | Load32(p + 8);
        const size_t name_size = p[12];
        if (13 + name_size + 0x3C > n) return;
        invite.inviter.assign(reinterpret_cast<const char*>(p + 13), name_size);
        std::memcpy(invite.session, p + 13 + name_size, 0x3C);
        forza::LiveInviteReceived(invite);
        return;
      }
      case kMatchResults:
        if (from_server) forza::LiveMatchResults(p, n);
        return;
      case kWorldEvent:
        if (from_server) forza::LiveWorldEvent(p, n);
        return;
      case kChallenge:
        if (from_server) forza::LiveChallenge(p, n);
        return;
      case kStatsRows:
        if (from_server) forza::LiveStatsRows(p, n);
        return;
      case kFriend:
        if (from_server) forza::LiveFriendMessage(p, n);
        return;
      case kChat:
        if (from_server) forza::LiveChatMessage(p, n);
        return;
      case kPeers: {
        if (!from_server || n < 6) return;
        const auto rx_now = Clock::now();
        const uint16_t total = Load16(p), first = Load16(p + 2), count = Load16(p + 4);
        size_t pos = 6;
        std::lock_guard<std::mutex> lock(mutex_);
        if (first == 0) {
          if (list_sent_ != Clock::time_point{}) {
            const int64_t rtt_ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(rx_now - list_sent_).count();
            list_sent_ = {};
            if (rtt_ms >= 0 && rtt_ms < 10000) {
              g_live_ping_ms.store(int32_t(std::max<int64_t>(1, rtt_ms)),
                                   std::memory_order_relaxed);
            }
          }
          roster_parts_.clear();
        }
        if (first != roster_parts_seen_ && first != 0) return;
        roster_parts_seen_ = first;
        for (uint16_t i = 0; i < count; ++i) {
          forza::LiveFriend f;
          if (pos + 13 > n) return;
          f.id = Load32(p + pos);
          f.xuid = uint64_t(Load32(p + pos + 4)) << 32 | Load32(p + pos + 8);
          const size_t name_size = p[pos + 12];
          pos += 13;
          if (pos + name_size + 4 + 0x3C + 1 > n) return;
          f.gamertag = forza::SanitizeGamertag(
              std::string_view(reinterpret_cast<const char*>(p + pos), name_size));
          pos += name_size;
          f.state = Load32(p + pos);
          std::memcpy(f.session, p + pos + 4, 0x3C);
          pos += 4 + 0x3C;
          const size_t status_size = std::min<size_t>(p[pos], n - pos - 1);
          f.status.assign(reinterpret_cast<const char*>(p + pos + 1), status_size);
          pos += 1 + status_size;
          if (pos + 2 > n) return;
          const size_t extra_size = std::min<size_t>(Load16(p + pos), n - pos - 2);
          f.extra.assign(p + pos + 2, p + pos + 2 + extra_size);
          pos += 2 + extra_size;
          roster_parts_seen_++;
          if (f.id != live_id_) roster_parts_.push_back(std::move(f));
        }
        if (roster_parts_seen_ >= total) {
          bool membership = roster_parts_.size() != roster_.size(), changed = membership;
          for (size_t i = 0; i < roster_parts_.size() && !membership; ++i) {
            const forza::LiveFriend &a = roster_parts_[i], &b = roster_[i];
            membership = a.id != b.id;
            changed = changed || membership || a.state != b.state || a.status != b.status ||
                      a.extra != b.extra ||
                      std::memcmp(a.session, b.session, sizeof(a.session)) != 0;
          }
          roster_ = roster_parts_;
          roster_parts_seen_ = 0;
          if (changed) roster_changed_ = membership ? 2 : std::max(roster_changed_, 1);
        }
        return;
      }
      default:
        return;
    }
  }

  void SendHost(Endpoint endpoint, const std::vector<uint8_t>& packet) {
    if (fd_ == forza::sock::kInvalid) return;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(endpoint.port);
    a.sin_addr.s_addr = htonl(endpoint.ip);
    forza::sock::SendTo(fd_, packet.data(), packet.size(), a);
  }

  void Deliver(uint32_t vip, uint16_t source_port, uint16_t port, const uint8_t* data,
               size_t size) {
    LogPacket("recv", vip, source_port, port, data, size);
    uint32_t events[2] = {0, 0};
    {
      std::lock_guard<std::mutex> lock(mutex_);
      for (auto& [handle, s] : sockets_) {
        if (s.port != port) continue;
        Datagram d{vip, source_port, std::vector<uint8_t>(data, data + size)};
        if (!s.pending.empty() && base_.load(std::memory_order_relaxed)) {
          const PendingRecv r = s.pending.front();
          s.pending.pop_front();
          uint32_t bytes;
          CompleteRecvLocked(r, d, bytes, events[0]);
        } else {
          if (s.queue.size() >= 256) s.queue.pop_front();
          s.queue.push_back(std::move(d));
          if (s.select_mask & kFdRead) events[1] = s.select_event;
        }
        cv_.notify_all();
        break;
      }
    }
    for (uint32_t e : events) SignalEvent(e);
  }

  uint32_t CompleteRecvLocked(const PendingRecv& r, const Datagram& d, uint32_t& bytes,
                              uint32_t& event) {
    uint8_t* base = base_.load(std::memory_order_relaxed);
    bytes = Scatter(base, r.buffers, r.count, d.data);
    if (r.from) WriteSockaddr(GuestPtr(base, r.from), d.vip, d.port);
    if (r.from_len) Store32(GuestPtr(base, r.from_len), 16);
    const uint32_t status = bytes < d.data.size() ? kStatusBufferOverflow : 0;
    uint8_t* ov = GuestPtr(base, r.overlapped);
    Store32(ov + 4, bytes);
    std::atomic_thread_fence(std::memory_order_release);
    Store32(ov, status);
    event = Load32(ov + 16);
    return status;
  }

  std::vector<uint32_t> CancelRecvsLocked(GuestSocket& s) {
    std::vector<uint32_t> events;
    uint8_t* base = base_.load(std::memory_order_relaxed);
    for (const PendingRecv& r : s.pending) {
      uint8_t* ov = GuestPtr(base, r.overlapped);
      Store32(ov + 4, 0);
      Store32(ov, kStatusCancelled);
      if (uint32_t e = Load32(ov + 16)) events.push_back(e);
    }
    s.pending.clear();
    cv_.notify_all();
    return events;
  }

  void ReceiveLoop() {
    forza::sock::LowerBackgroundThreadPriority();
    std::vector<uint8_t> buffer(65536);
    while (!stop_.load(std::memory_order_acquire)) {
      forza::sock::PollFd pfd{fd_, POLLIN, 0};
      const int pr = forza::sock::Poll(&pfd, 1, 50);
      if (pr <= 0) continue;
      if (stop_.load(std::memory_order_acquire)) break;
      sockaddr_in from{};
      const int64_t n = forza::sock::RecvFrom(fd_, buffer.data(), buffer.size(), from);
      if (n < 5) continue;
      Endpoint endpoint{ntohl(from.sin_addr.s_addr), ntohs(from.sin_port)};
      const uint32_t magic = Load32(buffer.data());
      if (magic == kLiveMagic) {
        OnLive(endpoint, buffer[4], buffer.data() + 5, size_t(n) - 5);
        continue;
      }
      if (n < int64_t(kHeaderSize) || magic != kMagic) continue;
      if (endpoint.port == host_port_ &&
          (endpoint.ip == self_ip_ || endpoint.ip == INADDR_LOOPBACK)) {
        continue;
      }
      uint32_t vip = LanVipOf(endpoint);
      Deliver(vip, Load16(buffer.data() + 4), Load16(buffer.data() + 6),
              buffer.data() + kHeaderSize, size_t(n) - kHeaderSize);
    }
  }

  forza::sock::Handle fd_ = forza::sock::kInvalid;
  bool lan_ = false;
  uint32_t self_ip_ = 0;
  uint16_t host_port_ = 0;
  std::atomic<bool> stop_{false};
  std::atomic<uint32_t> reconnect_gen_{0};
  std::mutex live_thread_mutex_;
  bool live_thread_started_ = false;
  std::thread recv_thread_;
  std::thread live_thread_;

  std::mutex mutex_;
  std::condition_variable cv_;
  std::atomic<uint8_t*> base_{nullptr};
  std::unordered_map<uint32_t, GuestSocket> sockets_;
  uint32_t next_handle_ = 1;
  uint16_t next_ephemeral_ = 49152;
  std::unordered_map<uint64_t, uint32_t> vip_by_endpoint_;
  std::unordered_map<uint32_t, Endpoint> endpoint_by_vip_;
  uint32_t next_vip_ = 2;

  bool live_ = false;
  bool relay_only_ = false;
  std::string room_;
  std::string server_host_;
  uint16_t server_port_ = kLiveDefaultPort;
  Endpoint server_;
  uint64_t live_token_ = 0;
  uint32_t live_id_ = 0;
  uint16_t live_epoch_ = 0;
  Endpoint public_ep_;
  uint16_t http_port_ = 0;
  uint8_t refusal_code_ = 0;
  Clock::time_point last_welcome_{};
  Clock::time_point last_welcome_received_{};
  Clock::time_point hello_sent_{};
  Clock::time_point list_sent_{};
  std::atomic<double> resumed_{0};
  std::atomic<bool> rejoining_{false};
  std::atomic<bool> server_heard_{false};
  bool signin_held_ = false;
  forza::live_signin::Resign resign_;
  forza::live_signin::ErrorLog server_errors_;
  bool noticed_[6] = {};
  std::unordered_map<uint32_t, LivePeer> live_peers_;
  std::unordered_map<uint32_t, uint32_t> live_id_by_vip_;

  struct VolunteerRelay {
    Endpoint ep;
    std::vector<uint8_t> ticket;
    std::vector<uint8_t> cookie;
    std::vector<uint32_t> peers;
    bool bound = false;
    Clock::time_point next_bind{}, expires{}, last_bound{};
  } vrelay_;

  struct RelayProbe {
    uint8_t index = 0;
    Endpoint ep;
    Clock::time_point sent{};
    uint16_t ms = 0xFFFF;
    int sent_count = 0;
  };
  std::vector<RelayProbe> probes_;
  uint16_t probe_version_ = 0;
  Clock::time_point probe_report_{};
  bool probe_reported_ = true;

  std::vector<uint8_t> presence_;
  std::vector<uint8_t> match_record_, standby_record_;
  std::vector<forza::LiveFriend> roster_, roster_parts_;
  uint16_t roster_parts_seen_ = 0;
  int roster_changed_ = 0;
};

bool Ours(uint32_t handle) {
  return NetOn() && (handle & 0xFFFF0000) == kHandleBase && VNet::Get().IsOurs(handle);
}

void SetError(uint32_t error) { rex::system::XThread::SetLastError(error); }

}  // namespace

namespace forza {

bool NetworkOn() { return NetOn(); }

bool LiveConnected() { return NetOn() && g_vnet_started.load() && VNet::Get().LiveConnected(); }

int32_t LiveServerPingMs() {
  if (g_shutting_down.load(std::memory_order_relaxed) ||
      !g_vnet_started.load(std::memory_order_relaxed)) {
    return -1;
  }
  return g_live_ping_ms.load(std::memory_order_relaxed);
}

bool LiveServerHttp(uint32_t& ip, uint16_t& port) {
  return NetOn() && VNet::Get().LiveServerHttp(ip, port);
}

std::string LiveConnectionSummary() {
  if (!LiveMode()) return "OFFLINE";
  if (!g_vnet_started.load(std::memory_order_acquire)) {
    return sock::HasInternetConnection() ? "READY" : "NO WI-FI";
  }
  return VNet::Get().ConnectionSummary();
}

void LiveNoteObservedSignin(bool live_signin) {
  g_observed_live_signin.store(live_signin ? 1 : 0, std::memory_order_relaxed);
}

void LiveNotifySigninChanged(bool force) {
  if (g_shutting_down.load(std::memory_order_acquire)) return;
  const int now_signin = LiveSignin() ? 1 : 0;
  const int prev_signin = g_observed_live_signin.exchange(now_signin, std::memory_order_acq_rel);
  if (!force && prev_signin == now_signin) return;
  if (auto* kernel = rex::system::kernel_state()) {
    // XN_SYS_SIGNINCHANGED (0x0000000A), data = user 0 bitmask (1).
    // Causes FH1 (sub_83153320) to immediately re-query XamUserGetSigninState, XamUserGetSigninInfo,
    // and XUserCheckPrivilege(XPRIVILEGE_MULTIPLAYER_SESSIONS) so Xbox LIVE Gold unlocks live.
    kernel->BroadcastNotification(0x0000000Au, 1u);
    REXLOG_INFO("FORZA_LIVE: broadcast XN_SYS_SIGNINCHANGED (live_signin={})", now_signin != 0);
  }
}

void LiveReconnectNow() {
  if (g_shutting_down.load(std::memory_order_acquire)) return;
  const bool started = g_vnet_started.load(std::memory_order_acquire);
  if (LiveMode()) {
    if (!started) {
      // First transition from offline -> online: construct VNet without blocking the UI thread
      // for 1500 ms and without double-connecting via an immediate ReconnectNow().
      g_skip_initial_connect_wait.store(true, std::memory_order_release);
      (void)VNet::Get();
    } else {
      VNet::Get().ReconnectNow();
    }
  } else if (started) {
    VNet::Get().ReconnectNow();
  }
  LiveNotifySigninChanged(false);
}

void LiveShutdown() {
  g_shutting_down.store(true, std::memory_order_release);
  server_browser::Shutdown();
  if (g_vnet_started.load(std::memory_order_acquire)) {
    VNet::Get().Shutdown();
  }
  forza::tcp::ShutdownPoller();
  sock::Shutdown();
}

std::vector<LiveFriend> LiveRoster() {
  if (!NetOn() || !g_vnet_started.load()) return {};
  return VNet::Get().Roster();
}

void LiveSetPresence(uint32_t state, const uint8_t* session_info, const std::string& status,
                     const std::vector<uint8_t>& extra) {
  if (NetOn()) VNet::Get().SetPresence(state, session_info, status, extra);
}

void LiveSelfXnAddr(uint8_t* xnaddr) {
  if (NetOn()) {
    VNet::Get().WriteSelfXnAddr(xnaddr);
  } else if (xnaddr) {
    std::memset(xnaddr, 0, 36);
  }
}

void LiveResumed(double seconds) {
  if (NetOn() && LiveMode() && g_vnet_started.load()) VNet::Get().Resumed(seconds);
}

void LiveSendInvite(uint64_t xuid, const uint8_t* session_info) {
  if (NetOn()) VNet::Get().SendInvite(xuid, session_info);
}

bool LiveSendMatch(bool search, const std::vector<uint8_t>& body) {
  return NetOn() && VNet::Get().SendMatch(search ? kMatchSearch : kMatchPublish, body);
}

void LiveSendChallenge(const std::vector<uint8_t>& body) {
  if (NetOn()) VNet::Get().SendMatch(kChallenge, body);
}

void LiveSendStats(const std::vector<uint8_t>& body) {
  if (NetOn()) VNet::Get().SendMatch(kStats, body);
}

bool LiveSendFriend(const std::vector<uint8_t>& body) {
  return NetOn() && VNet::Get().SendMatch(kFriend, body);
}

bool LiveSendChat(const std::vector<uint8_t>& body) {
  return NetOn() && VNet::Get().SendMatch(kChat, body);
}

}  // namespace forza

#define FORZA_NET_SDK(name) static forza::GuestFunc sdk = FORZA_SDK_ORIG(name)

#define FORZA_NET_TRACE(name)              \
  extern "C" REX_FUNC(__imp__##name) {     \
    FORZA_NET_SDK(name);                   \
    static std::atomic<uint64_t> calls{0}; \
    if (!NetTrace()) {                     \
      if (sdk) sdk(ctx, base);             \
      return;                              \
    }                                      \
    Traced(#name, sdk, calls, ctx, base);  \
  }

#define FORZA_NET_FUNC(name, cond, body)                                        \
  extern "C" REX_FUNC(__imp__##name) {                                          \
    FORZA_NET_SDK(name);                                                        \
    static std::atomic<uint64_t> calls{0};                                      \
    const uint32_t in[6] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32,                 \
                            ctx.r6.u32, ctx.r7.u32, ctx.r8.u32};                \
    const uint32_t lr = uint32_t(ctx.lr);                                       \
    if (cond) {                                                                 \
      body;                                                                     \
      Log(#name, calls, in, ctx.r3.u32, " (FORZA_NET)", lr);                    \
      return;                                                                   \
    }                                                                           \
    if (sdk) sdk(ctx, base);                                                    \
    Log(#name, calls, in, ctx.r3.u32, "", lr);                                  \
  }

// --- XNet ------------------------------------------------------------------

FORZA_NET_FUNC(NetDll_XNetGetEthernetLinkStatus, NetOn(), { ctx.r3.u64 = 0x0B; })

FORZA_NET_FUNC(NetDll_XNetGetTitleXnAddr, NetOn() && VNet::Get().Ready(), {
  if (ctx.r4.u32) VNet::Get().WriteSelfXnAddr(GuestPtr(base, ctx.r4.u32));
  ctx.r3.u64 = forza::LiveSignin() ? 0x86 : 0x06;
})

FORZA_NET_FUNC(NetDll_XNetXnAddrToInAddr, NetOn() && VNet::Get().Ready(), {
  Store32(GuestPtr(base, ctx.r6.u32), VNet::Get().VipOfXnAddr(GuestPtr(base, ctx.r4.u32)));
  ctx.r3.u64 = 0;
})

FORZA_NET_FUNC(NetDll_XNetInAddrToXnAddr, NetOn() && VNet::Get().Ready(), {
  uint8_t xna[36];
  if (VNet::Get().XnAddrOfVip(ctx.r4.u32, xna)) {
    if (ctx.r5.u32) std::memcpy(GuestPtr(base, ctx.r5.u32), xna, sizeof(xna));
    ctx.r3.u64 = 0;
  } else {
    ctx.r3.u64 = kWsaEInval;
  }
})

FORZA_NET_FUNC(NetDll_XNetCreateKey, NetOn(), {
  uint8_t* kid = GuestPtr(base, ctx.r4.u32);
  forza::sock::FillRandomBytes(kid, 8);
  kid[0] &= 0x0F;  // XNET_XNKID_SYSTEM_LINK
  if (ctx.r5.u32) {
    forza::sock::FillRandomBytes(GuestPtr(base, ctx.r5.u32), 16);
  }
  ctx.r3.u64 = 0;
})

FORZA_NET_FUNC(NetDll_XNetRegisterKey, NetOn(), ctx.r3.u64 = 0)
FORZA_NET_FUNC(NetDll_XNetUnregisterKey, NetOn(), ctx.r3.u64 = 0)
FORZA_NET_FUNC(NetDll_XNetUnregisterInAddr, NetOn(), ctx.r3.u64 = 0)
FORZA_NET_FUNC(NetDll_XNetConnect, NetOn(), ctx.r3.u64 = 0)
FORZA_NET_FUNC(NetDll_XNetGetConnectStatus, NetOn(), ctx.r3.u64 = 2)

namespace {
uint64_t MachineIdOf(const uint8_t* xna) {
  const uint32_t ina = Load32(xna);
  uint64_t xuid = 0;
  uint8_t self[36];
  VNet::Get().WriteSelfXnAddr(self);
  if (std::memcmp(self, xna, 16) == 0) {
    xuid = forza::IdentityXuid();
  } else if ((ina & 0xFF000000) == kLiveInaTag) {
    for (const auto& f : VNet::Get().Roster()) {
      if (f.id == (ina & 0x00FFFFFF)) xuid = f.xuid;
    }
  }
  if (xuid) return 0xFA00000000000000ull | (xuid & 0xFFFFFFFFull);
  return uint64_t(0xFA000000u | Load16(xna + 8)) << 32 | ina;
}
}  // namespace

FORZA_NET_FUNC(NetDll_XNetXnAddrToMachineId, NetOn(), {
  const uint64_t id = MachineIdOf(GuestPtr(base, ctx.r4.u32));
  Store32(GuestPtr(base, ctx.r5.u32), uint32_t(id >> 32));
  Store32(GuestPtr(base, ctx.r5.u32 + 4), uint32_t(id));
  ctx.r3.u64 = 0;
})

FORZA_NET_TRACE(NetDll_XNetStartup)
FORZA_NET_TRACE(NetDll_XNetCleanup)

FORZA_NET_FUNC(NetDll_XNetRandom, NetOn(), {
  if (ctx.r4.u32 && ctx.r5.u32) {
    forza::sock::FillRandomBytes(GuestPtr(base, ctx.r4.u32), ctx.r5.u32);
  }
  ctx.r3.u64 = 0;
})

FORZA_NET_FUNC(NetDll_XNetServerToInAddr, forza::LiveSignin() && ctx.r6.u32, {
  Store32(GuestPtr(base, ctx.r6.u32), ctx.r4.u32);
  ctx.r3.u64 = 0;
})

FORZA_NET_TRACE(NetDll_XNetQosServiceLookup)
FORZA_NET_TRACE(NetDll_XNetQosRelease)
FORZA_NET_TRACE(NetDll_XNetQosGetListenStats)

// --- Sockets ---------------------------------------------------------------

namespace {
bool Tcp(uint32_t handle) { return NetOn() && forza::tcp::IsOurs(handle); }
uint64_t TcpResult(int32_t result) { return uint64_t(int64_t(result)); }
}  // namespace

FORZA_NET_FUNC(NetDll_socket,
               NetOn() && ((ctx.r5.u32 == 2 && VNet::Get().Ready()) || ctx.r5.u32 == 1),
               { ctx.r3.u64 = ctx.r5.u32 == 1 ? forza::tcp::Socket() : VNet::Get().CreateSocket(); })

FORZA_NET_FUNC(NetDll_bind, Ours(ctx.r4.u32), {
  uint32_t error = VNet::Get().Bind(ctx.r4.u32, Load16(GuestPtr(base, ctx.r5.u32 + 2)));
  if (error) SetError(error);
  ctx.r3.u64 = error ? uint64_t(-1) : 0;
})

extern "C" REX_FUNC(__imp__NetDll_connect) {
  FORZA_NET_SDK(NetDll_connect);
  static std::atomic<uint64_t> calls{0};
  const uint32_t in[6] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32};
  const uint32_t lr = uint32_t(ctx.lr);
  uint8_t* a = GuestPtr(base, ctx.r5.u32);
  if (Tcp(ctx.r4.u32)) {
    ctx.r3.u64 = TcpResult(forza::tcp::Connect(ctx.r4.u32, Load32(a + 4), Load16(a + 2)));
    Log("NetDll_connect", calls, in, ctx.r3.u32, " (TCP)", lr);
    return;
  }
  if (Ours(ctx.r4.u32)) {
    VNet::Get().Connect(ctx.r4.u32, Load32(a + 4), Load16(a + 2));
    ctx.r3.u64 = 0;
    Log("NetDll_connect", calls, in, ctx.r3.u32, " (FORZA_NET)", lr);
    return;
  }
  uint32_t server_ip = 0;
  uint16_t http_port = 0;
  const uint16_t port = Load16(a + 2);
  const bool to_server = NetOn() && ctx.r5.u32 &&
                         VNet::Get().LiveServerHttp(server_ip, http_port) &&
                         Load32(a + 4) == server_ip;
  if (to_server) {
    REXLOG_INFO("FORZA_LIVE: title server connection (port {}) -> {}:{}", port,
                IpString(server_ip), http_port);
    Store16(a + 2, http_port);
  }
  if (sdk) sdk(ctx, base);
  if (to_server) Store16(a + 2, port);
  Log("NetDll_connect", calls, in, ctx.r3.u32, to_server ? " (title server)" : "", lr);
}

FORZA_NET_FUNC(NetDll_closesocket, Ours(ctx.r4.u32) || Tcp(ctx.r4.u32), {
  if (Tcp(ctx.r4.u32)) {
    ctx.r3.u64 = TcpResult(forza::tcp::Close(ctx.r4.u32));
  } else {
    VNet::Get().Close(ctx.r4.u32);
    ctx.r3.u64 = 0;
  }
})

namespace {
uint32_t OptionKey(uint32_t level, uint32_t name) { return level << 16 | (name & 0xFFFF); }

uint64_t SetSockOpt(PPCContext& ctx, uint8_t* base) {
  const uint32_t optval = ctx.r7.u32, optlen = ctx.r8.u32;
  if (Ours(ctx.r4.u32) && optval && optlen) {
    const uint8_t* v = GuestPtr(base, optval);
    VNet::Get().SetOption(ctx.r4.u32, OptionKey(ctx.r5.u32, ctx.r6.u32),
                          optlen >= 4 ? Load32(v) : v[0]);
  }
  return 0;
}

uint64_t GetSockOpt(PPCContext& ctx, uint8_t* base) {
  constexpr uint32_t kSolSocket = 0xFFFF, kSoSndBuf = 0x1001, kSoRcvBuf = 0x1002, kSoType = 0x1008;
  const uint32_t level = ctx.r5.u32, name = ctx.r6.u32, optval = ctx.r7.u32, optlen = ctx.r8.u32;
  uint32_t value = 0;
  if (!VNet::Get().Option(ctx.r4.u32, OptionKey(level, name), value) && level == kSolSocket) {
    if (name == kSoSndBuf || name == kSoRcvBuf) value = 0x10000;
    if (name == kSoType) value = 2;
  }
  if (!optval || !optlen || Load32(GuestPtr(base, optlen)) < 4) {
    SetError(kWsaEInval);
    return uint64_t(-1);
  }
  Store32(GuestPtr(base, optval), value);
  Store32(GuestPtr(base, optlen), 4);
  return 0;
}

uint64_t GetSockName(PPCContext& ctx, uint8_t* base) {
  uint16_t port = 0;
  VNet::Get().LocalPort(ctx.r4.u32, port);
  if (!port || !ctx.r5.u32) {
    SetError(kWsaEInval);
    return uint64_t(-1);
  }
  WriteSockaddr(GuestPtr(base, ctx.r5.u32), 0, port);
  if (ctx.r6.u32) Store32(GuestPtr(base, ctx.r6.u32), 16);
  return 0;
}

uint64_t GetPeerName(PPCContext& ctx, uint8_t* base) {
  uint32_t vip = 0;
  uint16_t port = 0;
  if (!VNet::Get().Connected(ctx.r4.u32, vip, port) || !ctx.r5.u32) {
    SetError(kWsaENotConn);
    return uint64_t(-1);
  }
  WriteSockaddr(GuestPtr(base, ctx.r5.u32), vip, port);
  if (ctx.r6.u32) Store32(GuestPtr(base, ctx.r6.u32), 16);
  return 0;
}
}  // namespace

FORZA_NET_FUNC(NetDll_setsockopt, Ours(ctx.r4.u32) || Tcp(ctx.r4.u32),
               ctx.r3.u64 = SetSockOpt(ctx, base))
FORZA_NET_FUNC(NetDll_getsockopt, Ours(ctx.r4.u32) || Tcp(ctx.r4.u32), {
  if (Tcp(ctx.r4.u32)) {
    uint8_t* optval = ctx.r7.u32 ? GuestPtr(base, ctx.r7.u32) : nullptr;
    uint8_t* optlen = ctx.r8.u32 ? GuestPtr(base, ctx.r8.u32) : nullptr;
    ctx.r3.u64 = TcpResult(
        forza::tcp::GetSockOpt(ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, optval, optlen));
  } else {
    ctx.r3.u64 = GetSockOpt(ctx, base);
  }
})
FORZA_NET_FUNC(NetDll_getsockname, Ours(ctx.r4.u32), ctx.r3.u64 = GetSockName(ctx, base))
FORZA_NET_FUNC(NetDll_getpeername, Ours(ctx.r4.u32), ctx.r3.u64 = GetPeerName(ctx, base))
FORZA_NET_FUNC(NetDll_shutdown, Ours(ctx.r4.u32) || Tcp(ctx.r4.u32), {
  ctx.r3.u64 = Tcp(ctx.r4.u32) ? TcpResult(forza::tcp::Shutdown(ctx.r4.u32, ctx.r5.u32)) : 0;
})

FORZA_NET_FUNC(NetDll_ioctlsocket, Ours(ctx.r4.u32) || Tcp(ctx.r4.u32), {
  const uint32_t cmd = ctx.r5.u32;
  uint8_t* arg = GuestPtr(base, ctx.r6.u32);
  if (Tcp(ctx.r4.u32)) {
    ctx.r3.u64 = TcpResult(forza::tcp::Ioctl(ctx.r4.u32, cmd, arg));
  } else if (cmd == 0x8004667E) {
    VNet::Get().SetNonblocking(ctx.r4.u32, Load32(arg) != 0);
    ctx.r3.u64 = 0;
  } else if (cmd == 0x4004667F) {
    Store32(arg, VNet::Get().PendingBytes(ctx.r4.u32));
    ctx.r3.u64 = 0;
  } else {
    SetError(kWsaEInval);
    ctx.r3.u64 = uint64_t(-1);
  }
})

FORZA_NET_FUNC(NetDll_sendto, Ours(ctx.r4.u32), {
  uint32_t vip = 0;
  uint16_t port = 0;
  if (ctx.r8.u32) {
    vip = Load32(GuestPtr(base, ctx.r8.u32 + 4));
    port = Load16(GuestPtr(base, ctx.r8.u32 + 2));
  } else {
    VNet::Get().Connected(ctx.r4.u32, vip, port);
  }
  uint32_t error = VNet::Get().SendTo(ctx.r4.u32, vip, port, GuestPtr(base, ctx.r5.u32), ctx.r6.u32);
  if (error) SetError(error);
  ctx.r3.u64 = error ? uint64_t(-1) : ctx.r6.u32;
})

FORZA_NET_FUNC(NetDll_send, Ours(ctx.r4.u32) || Tcp(ctx.r4.u32), {
  if (Tcp(ctx.r4.u32)) {
    ctx.r3.u64 = TcpResult(forza::tcp::Send(ctx.r4.u32, GuestPtr(base, ctx.r5.u32), ctx.r6.u32));
    return;
  }
  uint32_t vip = 0;
  uint16_t port = 0;
  VNet::Get().Connected(ctx.r4.u32, vip, port);
  uint32_t error = VNet::Get().SendTo(ctx.r4.u32, vip, port, GuestPtr(base, ctx.r5.u32), ctx.r6.u32);
  if (error) SetError(error);
  ctx.r3.u64 = error ? uint64_t(-1) : ctx.r6.u32;
})

namespace {
uint64_t Receive(PPCContext& ctx, uint8_t* base, uint32_t from, uint32_t from_len) {
  Datagram d;
  uint32_t error = VNet::Get().ReceiveFrom(ctx.r4.u32, d);
  if (error) {
    SetError(error);
    return uint64_t(-1);
  }
  size_t n = std::min<size_t>(d.data.size(), ctx.r6.u32);
  std::memcpy(GuestPtr(base, ctx.r5.u32), d.data.data(), n);
  if (from) {
    uint8_t* a = GuestPtr(base, from);
    std::memset(a, 0, 16);
    Store16(a, 2);
    Store16(a + 2, d.port);
    Store32(a + 4, d.vip);
    if (from_len) Store32(GuestPtr(base, from_len), 16);
  }
  if (n < d.data.size()) {
    SetError(kWsaEMsgSize);
    return uint64_t(-1);
  }
  return n;
}
}  // namespace

FORZA_NET_FUNC(NetDll_recvfrom, Ours(ctx.r4.u32),
               { ctx.r3.u64 = Receive(ctx, base, ctx.r8.u32, ctx.r9.u32); })

FORZA_NET_FUNC(NetDll_recv, Ours(ctx.r4.u32) || Tcp(ctx.r4.u32), {
  ctx.r3.u64 = Tcp(ctx.r4.u32)
                   ? TcpResult(forza::tcp::Recv(ctx.r4.u32, GuestPtr(base, ctx.r5.u32), ctx.r6.u32))
                   : Receive(ctx, base, 0, 0);
})

// --- Overlapped I/O ----------------------------------------------------------

namespace {
uint32_t StackArg(PPCContext& ctx, uint8_t* base, int n) {
  return Load32(GuestPtr(base, ctx.r1.u32 + 84 + 8 * n));
}

void WarnCompletionRoutine(uint32_t routine) {
  static std::atomic<bool> warned{false};
  if (routine && !warned.exchange(true)) {
    REXLOG_WARN("FORZA_NET: socket I/O completion routines are not supported ({:08X})", routine);
  }
}

uint64_t RecvBuffers(PPCContext& ctx, uint8_t* base, uint32_t from, uint32_t from_len,
                     uint32_t overlapped, uint32_t routine) {
  const uint32_t handle = ctx.r4.u32, buffers = ctx.r5.u32, count = ctx.r6.u32;
  const uint32_t received = ctx.r7.u32, flags = ctx.r8.u32;
  WarnCompletionRoutine(routine);
  if (flags) Store32(GuestPtr(base, flags), 0);
  uint32_t bytes = 0, error = 0;
  if (overlapped) {
    VNet::Get().SetBase(base);
    PendingRecv r;
    r.buffers = buffers;
    r.count = count;
    r.from = from;
    r.from_len = from_len;
    r.overlapped = overlapped;
    error = VNet::Get().RecvOverlapped(handle, r, bytes);
  } else {
    Datagram d;
    error = VNet::Get().ReceiveFrom(handle, d);
    if (!error) {
      bytes = Scatter(base, buffers, count, d.data);
      if (from) WriteSockaddr(GuestPtr(base, from), d.vip, d.port);
      if (from_len) Store32(GuestPtr(base, from_len), 16);
      if (bytes < d.data.size()) error = kWsaEMsgSize;
    }
  }
  if (received && (!error || error == kWsaEMsgSize)) Store32(GuestPtr(base, received), bytes);
  if (error) {
    SetError(error);
    return uint64_t(-1);
  }
  return 0;
}

uint64_t SendBuffers(PPCContext& ctx, uint8_t* base, uint32_t vip, uint16_t port,
                     uint32_t overlapped, uint32_t routine) {
  WarnCompletionRoutine(routine);
  const std::vector<uint8_t> data = Gather(base, ctx.r5.u32, ctx.r6.u32);
  const uint32_t error = VNet::Get().SendTo(ctx.r4.u32, vip, port, data.data(), data.size());
  if (error) {
    SetError(error);
    return uint64_t(-1);
  }
  const uint32_t size = uint32_t(data.size());
  if (ctx.r7.u32) Store32(GuestPtr(base, ctx.r7.u32), size);
  if (overlapped) {
    uint8_t* ov = GuestPtr(base, overlapped);
    Store32(ov + 4, size);
    Store32(ov, 0);
    SignalEvent(Load32(ov + 16));
  }
  return 0;
}

uint64_t WsaSendTo(PPCContext& ctx, uint8_t* base) {
  uint32_t vip = 0;
  uint16_t port = 0;
  if (ctx.r9.u32) {
    vip = Load32(GuestPtr(base, ctx.r9.u32 + 4));
    port = Load16(GuestPtr(base, ctx.r9.u32 + 2));
  } else {
    VNet::Get().Connected(ctx.r4.u32, vip, port);
  }
  return SendBuffers(ctx, base, vip, port, StackArg(ctx, base, 0), StackArg(ctx, base, 1));
}

uint64_t WsaSend(PPCContext& ctx, uint8_t* base) {
  uint32_t vip = 0;
  uint16_t port = 0;
  VNet::Get().Connected(ctx.r4.u32, vip, port);
  return SendBuffers(ctx, base, vip, port, ctx.r9.u32, ctx.r10.u32);
}

uint64_t WsaGetOverlappedResult(PPCContext& ctx, uint8_t* base) {
  const uint8_t* ov = GuestPtr(base, ctx.r5.u32);
  uint32_t status = Load32(ov);
  while (status == kStatusPending && ctx.r7.u32 && Ours(ctx.r4.u32)) {
    VNet::Get().WaitOverlapped(ov);
    status = Load32(ov);
  }
  std::atomic_thread_fence(std::memory_order_acquire);
  if (ctx.r6.u32) Store32(GuestPtr(base, ctx.r6.u32), Load32(ov + 4));
  if (ctx.r8.u32) Store32(GuestPtr(base, ctx.r8.u32), 0);
  uint32_t error = kWsaEInval;
  switch (status) {
    case 0:
      error = 0;
      break;
    case kStatusPending:
      error = kWsaIoIncomplete;
      break;
    case kStatusCancelled:
      error = kWsaOperationAborted;
      break;
    case kStatusBufferOverflow:
      error = kWsaEMsgSize;
      break;
  }
  if (error) SetError(error);
  return error ? 0 : 1;
}

uint64_t WsaEventSelect(PPCContext& ctx) {
  const uint32_t error = VNet::Get().EventSelect(ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  if (error) SetError(error);
  return error ? uint64_t(-1) : 0;
}
}  // namespace

FORZA_NET_FUNC(NetDll_WSARecvFrom, Ours(ctx.r4.u32),
               ctx.r3.u64 = RecvBuffers(ctx, base, ctx.r9.u32, ctx.r10.u32,
                                        StackArg(ctx, base, 0), StackArg(ctx, base, 1)))
FORZA_NET_FUNC(NetDll_WSARecv, Ours(ctx.r4.u32),
               ctx.r3.u64 = RecvBuffers(ctx, base, 0, 0, ctx.r9.u32, ctx.r10.u32))
FORZA_NET_FUNC(NetDll_WSASendTo, Ours(ctx.r4.u32), ctx.r3.u64 = WsaSendTo(ctx, base))
FORZA_NET_FUNC(NetDll_WSASend, Ours(ctx.r4.u32), ctx.r3.u64 = WsaSend(ctx, base))
FORZA_NET_FUNC(NetDll_WSAGetOverlappedResult, Ours(ctx.r4.u32) && ctx.r5.u32,
               ctx.r3.u64 = WsaGetOverlappedResult(ctx, base))
FORZA_NET_FUNC(NetDll_WSACancelOverlappedIO, Ours(ctx.r4.u32), {
  VNet::Get().CancelRecvs(ctx.r4.u32);
  ctx.r3.u64 = 0;
})
FORZA_NET_FUNC(NetDll_WSAEventSelect, Ours(ctx.r4.u32), ctx.r3.u64 = WsaEventSelect(ctx))

namespace {
std::vector<uint32_t> ReadSet(uint8_t* base, uint32_t set) {
  std::vector<uint32_t> handles;
  if (!set) return handles;
  uint32_t count = std::min<uint32_t>(Load32(GuestPtr(base, set)), 64);
  for (uint32_t i = 0; i < count; ++i) handles.push_back(Load32(GuestPtr(base, set + 4 + 4 * i)));
  return handles;
}

void WriteSet(uint8_t* base, uint32_t set, const std::vector<uint32_t>& handles) {
  if (!set) return;
  Store32(GuestPtr(base, set), uint32_t(handles.size()));
  for (size_t i = 0; i < handles.size(); ++i) Store32(GuestPtr(base, set + 4 + 4 * i), handles[i]);
}

bool AllOurs(uint8_t* base, uint32_t set) {
  for (uint32_t h : ReadSet(base, set)) {
    if (!Ours(h)) return false;
  }
  return true;
}
}  // namespace

FORZA_NET_FUNC(NetDll_select,
               NetOn() && (forza::tcp::AllOurs(base, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32) ||
                           (AllOurs(base, ctx.r5.u32) && AllOurs(base, ctx.r6.u32) &&
                            AllOurs(base, ctx.r7.u32) &&
                            !(ReadSet(base, ctx.r5.u32).empty() &&
                              ReadSet(base, ctx.r6.u32).empty() &&
                              ReadSet(base, ctx.r7.u32).empty()))),
               {
                 if (forza::tcp::AllOurs(base, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32)) {
                   ctx.r3.u64 = TcpResult(forza::tcp::Select(base, ctx.r5.u32, ctx.r6.u32,
                                                             ctx.r7.u32, ctx.r8.u32));
                   return;
                 }
                 int64_t timeout_us = -1;
                 if (ctx.r8.u32) {
                   timeout_us = int64_t(int32_t(Load32(GuestPtr(base, ctx.r8.u32)))) * 1000000 +
                                int32_t(Load32(GuestPtr(base, ctx.r8.u32 + 4)));
                 }
                 std::vector<uint32_t> writable = ReadSet(base, ctx.r6.u32);
                 if (!writable.empty()) timeout_us = 0;
                 std::vector<uint32_t> readable =
                     VNet::Get().WaitReadable(ReadSet(base, ctx.r5.u32), timeout_us);
                 WriteSet(base, ctx.r5.u32, readable);
                 WriteSet(base, ctx.r6.u32, writable);
                 WriteSet(base, ctx.r7.u32, {});
                 ctx.r3.u64 = readable.size() + writable.size();
               })

FORZA_NET_TRACE(NetDll_WSAStartup)
FORZA_NET_TRACE(NetDll_WSACleanup)
FORZA_NET_TRACE(NetDll_WSAGetLastError)
FORZA_NET_TRACE(NetDll___WSAFDIsSet)
FORZA_NET_TRACE(NetDll_listen)
FORZA_NET_TRACE(NetDll_accept)
FORZA_NET_TRACE(NetDll_inet_addr)
