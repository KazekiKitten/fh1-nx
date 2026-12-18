// FH1-nx: Switch (libnx) & POSIX socket, CSPRNG, Wi-Fi check, and low-priority thread helpers.

#include "platform_socket.h"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <random>

#if defined(__SWITCH__)
#include <switch.h>
#endif

namespace forza::sock {

namespace {
std::mutex g_init_mutex;
bool g_initialized = false;
bool g_ok = false;
#if defined(__SWITCH__)
bool g_nifm_ok = false;
#endif
}  // namespace

bool Startup() {
  std::lock_guard<std::mutex> lock(g_init_mutex);
  if (g_initialized) return g_ok;
  g_initialized = true;
#if defined(__SWITCH__)
  // Configure generous TCP/UDP buffers for concurrent Forza Live UDP + LSP HTTP traffic.
  // If logging already initialized sockets via socketInitializeDefault(), socketInitialize
  // returns an already-initialized result or succeeds cleanly; verify by testing a socket call.
  static const SocketInitConfig kSockCfg = {
      .tcp_tx_buf_size = 0x10000,
      .tcp_rx_buf_size = 0x10000,
      .tcp_tx_buf_max_size = 0x40000,
      .tcp_rx_buf_max_size = 0x40000,
      .udp_tx_buf_size = 0x8000,
      .udp_rx_buf_size = 0x10000,
      .sb_efficiency = 4,
      .num_bsd_sessions = 8,
      .bsd_service_type = BsdServiceType_User,
  };
  Result rc = socketInitialize(&kSockCfg);
  if (R_FAILED(rc)) {
    rc = socketInitializeDefault();
  }
  if (R_SUCCEEDED(rc)) {
    g_ok = true;
  } else {
    // Logging may have already initialized libnx sockets; probe with a dummy UDP socket.
    const int probe = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (probe >= 0) {
      ::close(probe);
      g_ok = true;
    } else {
      g_ok = false;
    }
  }
  if (R_SUCCEEDED(nifmInitialize(NifmServiceType_User))) {
    g_nifm_ok = true;
  }
#else
  g_ok = true;
#endif
  return g_ok;
}

void Shutdown() {
  std::lock_guard<std::mutex> lock(g_init_mutex);
  if (!g_initialized) return;
#if defined(__SWITCH__)
  if (g_nifm_ok) {
    nifmExit();
    g_nifm_ok = false;
  }
  // Note: socketExit() is intentionally left to process teardown so network logging stays alive.
#endif
  g_initialized = false;
  g_ok = false;
}

bool HasInternetConnection() {
#if defined(__SWITCH__)
  Startup();
  if (!g_nifm_ok) return g_ok;
  // Cache nifm status for 2 s so background/UI checks do not spam synchronous nifm IPC.
  static std::atomic<uint64_t> last_tick{0};
  static std::atomic<bool> last_connected{false};
  const uint64_t now = armGetSystemTick();
  const uint64_t prev = last_tick.load(std::memory_order_relaxed);
  if (prev != 0 && (now - prev) < armGetSystemTickFreq() * 2ULL) {
    return last_connected.load(std::memory_order_relaxed);
  }
  NifmInternetConnectionType conn_type{};
  u32 wifi_strength = 0;
  NifmInternetConnectionStatus status = NifmInternetConnectionStatus_ConnectingUnknown1;
  bool connected = false;
  if (R_SUCCEEDED(nifmGetInternetConnectionStatus(&conn_type, &wifi_strength, &status))) {
    connected = (status == NifmInternetConnectionStatus_Connected);
  }
  last_connected.store(connected, std::memory_order_relaxed);
  last_tick.store(now, std::memory_order_relaxed);
  return connected;
#else
  return true;
#endif
}

void FillRandomBytes(uint8_t* out, size_t len) {
  if (!out || len == 0) return;
#if defined(__SWITCH__)
  randomGet(out, len);
#else
  // Prefer /dev/urandom on POSIX; fall back to std::random_device.
  const int fd = ::open("/dev/urandom", O_RDONLY);
  if (fd >= 0) {
    size_t got = 0;
    while (got < len) {
      const ssize_t n = ::read(fd, out + got, len - got);
      if (n <= 0) break;
      got += size_t(n);
    }
    ::close(fd);
    if (got == len) return;
  }
  std::random_device rd;
  size_t i = 0;
  while (i < len) {
    const uint32_t v = rd();
    const size_t take = (len - i) < 4 ? (len - i) : 4;
    std::memcpy(out + i, &v, take);
    i += take;
  }
#endif
}

std::string RandomBytes(size_t len) {
  std::string out(len, '\0');
  if (len > 0) {
    FillRandomBytes(reinterpret_cast<uint8_t*>(out.data()), len);
  }
  return out;
}

uint64_t RandomU64() {
  uint64_t v = 0;
  FillRandomBytes(reinterpret_cast<uint8_t*>(&v), sizeof(v));
  return v;
}

void LowerBackgroundThreadPriority() {
#if defined(__SWITCH__)
  // Horizon OS priority: lower number = higher priority; 0x2B..0x2D are audio/game threads,
  // 0x30..0x3B are low-priority background threads. Keep networking strictly below gameplay.
  svcSetThreadPriority(CUR_THREAD_HANDLE, 0x33);
#endif
}

int Close(Handle s) { return ::close(s); }

uint32_t MapError(int err) {
  switch (err) {
    case 0:
      return 0;
    case EAGAIN:
#if defined(EWOULDBLOCK) && EWOULDBLOCK != EAGAIN
    case EWOULDBLOCK:
#endif
    case EINPROGRESS:
      return kEWouldBlock;
    case EALREADY:
      return 10037;
    case EBADF:
      return 10009;
    case EMSGSIZE:
      return 10040;
    case ENETUNREACH:
      return 10051;
    case ECONNABORTED:
      return 10053;
    case ECONNRESET:
      return 10054;
    case ENOBUFS:
    case ENOMEM:
      return 10055;
    case EISCONN:
      return 10056;
    case ENOTCONN:
      return kENotConn;
    case EPIPE:
      return 10058;
    case ETIMEDOUT:
      return 10060;
    case ECONNREFUSED:
      return 10061;
    case EHOSTUNREACH:
      return 10065;
    default:
      return kEInval;
  }
}

uint32_t LastError() { return MapError(errno); }

bool SetNonblocking(Handle s, bool nonblocking) {
  const int flags = fcntl(s, F_GETFL, 0);
  if (flags < 0) return false;
  const int next = nonblocking ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
  return fcntl(s, F_SETFL, next) == 0;
}

bool BytesAvailable(Handle s, uint32_t& bytes) {
  int value = 0;
  if (ioctl(s, FIONREAD, &value) != 0) return false;
  bytes = value > 0 ? uint32_t(value) : 0u;
  return true;
}

int Poll(PollFd* fds, size_t count, int timeout_ms) {
  return ::poll(fds, nfds_t(count), timeout_ms);
}

int64_t Send(Handle s, const void* data, size_t size) {
#if defined(__SWITCH__)
  // Horizon OS has no SIGPIPE signal and some BSD service versions reject MSG_NOSIGNAL.
  return ::send(s, data, size, 0);
#else
  return ::send(s, data, size, MSG_NOSIGNAL);
#endif
}

int64_t Recv(Handle s, void* data, size_t size) { return ::recv(s, data, size, 0); }

int64_t SendTo(Handle s, const void* data, size_t size, const sockaddr_in& to) {
  return ::sendto(s, data, size, 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
}

int64_t RecvFrom(Handle s, void* data, size_t size, sockaddr_in& from) {
  socklen_t from_len = sizeof(from);
  return ::recvfrom(s, data, size, 0, reinterpret_cast<sockaddr*>(&from), &from_len);
}

}  // namespace forza::sock
