// FH1-nx: Switch (libnx) & POSIX socket, CSPRNG, Wi-Fi check, and low-priority thread helpers.
#pragma once

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace forza::sock {

using Handle = int;
inline constexpr Handle kInvalid = -1;
using PollFd = pollfd;
#if defined(__SWITCH__)
// Horizon OS BSD service ignores/may reject POLLPRI; POLLERR/POLLHUP are always reported.
inline constexpr short kPollExcept = 0;
#else
inline constexpr short kPollExcept = POLLPRI;
#endif

// Winsock error codes as Xbox 360 guest code expects them.
inline constexpr uint32_t kEWouldBlock = 10035;
inline constexpr uint32_t kENotSock = 10038;
inline constexpr uint32_t kEInval = 10022;
inline constexpr uint32_t kENotConn = 10057;

// Initializes libnx socket + nifm services once (no-op on POSIX host). Safe to call repeatedly.
// Returns true if host networking is ready.
bool Startup();

// Tears down libnx socket + nifm services if Startup() initialized them (called at app shutdown).
void Shutdown();

// True when the Switch has an active internet connection (or always true on POSIX host tests).
bool HasInternetConnection();

// Cryptographically secure random bytes (hardware SE randomGet on Switch, /dev/urandom on POSIX).
void FillRandomBytes(uint8_t* out, size_t len);
std::string RandomBytes(size_t len);
uint64_t RandomU64();

// Lowers the calling background thread's priority on Switch (core 3 / lowest game-safe priority 0x30)
// so online networking never competes with guest simulation or GPU threads.
void LowerBackgroundThreadPriority();

int Close(Handle s);
uint32_t MapError(int err);
uint32_t LastError();
bool SetNonblocking(Handle s, bool nonblocking);
bool BytesAvailable(Handle s, uint32_t& bytes);
int Poll(PollFd* fds, size_t count, int timeout_ms);
int64_t Send(Handle s, const void* data, size_t size);
int64_t Recv(Handle s, void* data, size_t size);
int64_t SendTo(Handle s, const void* data, size_t size, const sockaddr_in& to);
int64_t RecvFrom(Handle s, void* data, size_t size, sockaddr_in& from);

}  // namespace forza::sock
