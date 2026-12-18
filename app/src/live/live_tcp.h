// FH1-nx: Guest TCP sockets with Winsock semantics and signed HTTP/1.1 LSP requests.
#pragma once

#include <cstdint>

namespace forza::tcp {

bool IsOurs(uint32_t handle);
uint32_t Socket();
int32_t Connect(uint32_t handle, uint32_t ip, uint16_t port);
int32_t Ioctl(uint32_t handle, uint32_t cmd, uint8_t* arg);
int32_t Send(uint32_t handle, const uint8_t* data, uint32_t size);
int32_t Recv(uint32_t handle, uint8_t* data, uint32_t size);
int32_t Shutdown(uint32_t handle, uint32_t how);
int32_t Close(uint32_t handle);
int32_t GetSockOpt(uint32_t handle, uint32_t level, uint32_t name, uint8_t* optval,
                   uint8_t* optlen);
int32_t Select(uint8_t* base, uint32_t readfds, uint32_t writefds, uint32_t exceptfds,
               uint32_t timeout);
bool AllOurs(uint8_t* base, uint32_t readfds, uint32_t writefds, uint32_t exceptfds);
void NoteTitleServerIp(uint32_t ip);
void ResetTitleConnections();
void ShutdownPoller();

}  // namespace forza::tcp
