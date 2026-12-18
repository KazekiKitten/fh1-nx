// FH1-nx: Console ID and save certificate compatibility with Xenia / ReImagined.

#include "guest_memory_nx.h"

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <cstdint>
#include <cstring>

using forza::GuestPtr;

namespace {

constexpr uint8_t kConsoleId[5] = {0x93, 0x01, 0x64, 0xE6, 0x07};
constexpr char kConsoleIdHex[12] = {'2', '4', '5', '1', '4', '9', '1', '0', '0', '0', '0', '0'};
constexpr uint32_t kCertificateSize = 0x1A8;

}  // namespace

// NTSTATUS XeKeysGetConsoleID(XE_CONSOLE_ID* raw_bytes, char* hex_string)
extern "C" REX_FUNC(__imp__XeKeysGetConsoleID) {
  if (ctx.r3.u32) std::memcpy(GuestPtr(base, ctx.r3.u32), kConsoleId, sizeof(kConsoleId));
  if (ctx.r4.u32) std::memcpy(GuestPtr(base, ctx.r4.u32), kConsoleIdHex, sizeof(kConsoleIdHex));
  ctx.r3.u64 = 0;
}

// BOOL XeKeysConsolePrivateKeySign(const BYTE hash[20], XE_CONSOLE_SIGNATURE* output)
extern "C" REX_FUNC(__imp__XeKeysConsolePrivateKeySign) {
  const uint32_t hash = ctx.r3.u32, output = ctx.r4.u32;
  if (!hash || !output) {
    ctx.r3.u64 = 0;
    return;
  }
  uint8_t* cert = GuestPtr(base, output);
  std::memset(cert, 0, kCertificateSize);
  std::memcpy(cert + 0x02, kConsoleId, sizeof(kConsoleId));
  cert[0x1B] = 2;  // retail console_type
  const uint8_t manufacture_date[8] = {2, 0, 0, 5, 1, 1, 2, 2};
  std::memcpy(cert + 0x1C, manufacture_date, sizeof(manufacture_date));
  ctx.r3.u64 = 1;
}

// BOOL XeKeysConsoleSignatureVerification(...)
extern "C" REX_FUNC(__imp__XeKeysConsoleSignatureVerification) {
  (void)base;
  ctx.r3.u64 = ctx.r3.u32 ? 1 : 0;
}
