// FH1-nx: Xbox LIVE Gold sign-in, online/offline XUID routing, and gamertag overrides.

#include "guest_memory_nx.h"
#include "identity.h"
#include "live.h"

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/user_profile.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>

using forza::GuestPtr;

namespace {

constexpr uint32_t kSuccess = 0;
constexpr uint32_t kErrorNoSuchUser = 0x00000525;  // X_ERROR_NO_SUCH_USER
constexpr uint32_t kENoSuchUser = 0x80070525;      // X_E_NO_SUCH_USER
constexpr uint32_t kEInvalidArg = 0x80070057;      // X_E_INVALIDARG
constexpr uint32_t kSigninStateSignedInToLive = 2;
constexpr uint32_t kMembershipGold = 6;
constexpr uint32_t kInfoOnlineXuidOnly = 1;
constexpr uint32_t kInfoOfflineXuidOnly = 2;
constexpr uint32_t kXuidOffline = 1;

uint64_t RuntimeXuid() {
  const auto* kernel = rex::system::kernel_state();
  return kernel && kernel->user_profile() ? kernel->user_profile()->xuid() : 0;
}

uint64_t OfflineXuid() {
  const uint64_t x = forza::ProfileXuid();
  return x ? x : RuntimeXuid();
}

uint64_t OnlineXuid() { return forza::LiveSignin() ? forza::IdentityXuid() : 0; }

bool IsOurs(uint64_t xuid) {
  return xuid && (xuid == OfflineXuid() || xuid == RuntimeXuid() || xuid == OnlineXuid());
}

void StoreXuid(uint8_t* p, uint64_t xuid) {
  for (int i = 0; i < 8; ++i) p[i] = uint8_t(xuid >> (56 - 8 * i));
}

void Store32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}

void StoreName(uint8_t* p, uint32_t size, const std::string& name) {
  if (!size || name.empty()) return;
  uint32_t n = std::min<uint32_t>(uint32_t(name.size()), size - 1);
  std::memcpy(p, name.data(), n);
  p[n] = 0;
}

bool IsUser0(uint32_t user_index) { return user_index == 0 || (user_index & 0xFF) == 0xFF; }

}  // namespace

// DWORD XamUserGetSigninState(DWORD user_index)
extern "C" REX_FUNC(__imp__XamUserGetSigninState) {
  const uint32_t user_index = ctx.r3.u32;
  static forza::GuestFunc sdk = FORZA_SDK_ORIG(XamUserGetSigninState);
  if (sdk) sdk(ctx, base);
  if (user_index == 0 && ctx.r3.u32 != 0) {
    const bool live = forza::LiveSignin();
    forza::LiveNoteObservedSignin(live);
    if (live) {
      ctx.r3.u64 = kSigninStateSignedInToLive;
    }
  }
}

// DWORD XamUserGetSigninInfo(DWORD user_index, DWORD flags, X_USER_SIGNIN_INFO* info)
extern "C" REX_FUNC(__imp__XamUserGetSigninInfo) {
  const uint32_t user_index = ctx.r3.u32, flags = ctx.r4.u32, info = ctx.r5.u32;
  static forza::GuestFunc sdk = FORZA_SDK_ORIG(XamUserGetSigninInfo);
  if (sdk) sdk(ctx, base);
  if (ctx.r3.u32 != kSuccess || user_index != 0 || !info) return;
  uint8_t* p = GuestPtr(base, info);
  const uint64_t online = OnlineXuid();
  uint64_t xuid = OfflineXuid();
  if (online && !(flags & kInfoOfflineXuidOnly)) xuid = online;
  if (!online && (flags & kInfoOnlineXuidOnly)) xuid = 0;
  StoreXuid(p, xuid);
  const std::string tag = forza::IdentityGamertag();
  if (!tag.empty()) StoreName(p + 24, 16, tag);
  if (forza::LiveSignin()) {
    p[11] |= 1;  // XUSER_INFO_FLAG_LIVE_ENABLED
    Store32(p + 12, kSigninStateSignedInToLive);
  }
}

// DWORD XamUserGetXUID(DWORD user_index, DWORD type_mask, XUID* xuid)
extern "C" REX_FUNC(__imp__XamUserGetXUID) {
  const uint32_t user_index = ctx.r3.u32, type_mask = ctx.r4.u32, xuid = ctx.r5.u32;
  static forza::GuestFunc sdk = FORZA_SDK_ORIG(XamUserGetXUID);
  if (sdk) sdk(ctx, base);
  if (ctx.r3.u32 != kSuccess || user_index != 0 || !xuid) return;
  const uint64_t online = OnlineXuid();
  StoreXuid(GuestPtr(base, xuid),
            (online && (type_mask & ~kXuidOffline)) ? online : OfflineXuid());
}

// DWORD XamUserGetName(DWORD user_index, char* buffer, DWORD buffer_size)
extern "C" REX_FUNC(__imp__XamUserGetName) {
  const uint32_t user_index = ctx.r3.u32, buffer = ctx.r4.u32, size = ctx.r5.u32;
  static forza::GuestFunc sdk = FORZA_SDK_ORIG(XamUserGetName);
  if (sdk) sdk(ctx, base);
  if (ctx.r3.u32 == kSuccess && user_index == 0 && buffer) {
    const std::string tag = forza::IdentityGamertag();
    if (!tag.empty()) StoreName(GuestPtr(base, buffer), size, tag);
  }
}

// DWORD XamUserCheckPrivilege(DWORD user_index, DWORD privilege, BOOL* result)
extern "C" REX_FUNC(__imp__XamUserCheckPrivilege) {
  const uint32_t user_index = ctx.r3.u32, result = ctx.r5.u32;
  if (!IsUser0(user_index)) {
    if (result) std::memset(GuestPtr(base, result), 0, 4);
    ctx.r3.u64 = user_index < 4 ? kErrorNoSuchUser : 0x57;
    return;
  }
  if (result) Store32(GuestPtr(base, result), 1);
  ctx.r3.u64 = kSuccess;
}

// DWORD XamUserGetMembershipTier(DWORD user_index)
extern "C" REX_FUNC(__imp__XamUserGetMembershipTier) {
  (void)base;
  ctx.r3.u64 = IsUser0(ctx.r3.u32) ? kMembershipGold : kErrorNoSuchUser;
}

// DWORD XamUserGetMembershipTierFromXUID(XUID xuid)
extern "C" REX_FUNC(__imp__XamUserGetMembershipTierFromXUID) {
  (void)base;
  ctx.r3.u64 = kMembershipGold;
}

// DWORD XamUserGetIndexFromXUID(XUID xuid, DWORD flags, DWORD* index)
extern "C" REX_FUNC(__imp__XamUserGetIndexFromXUID) {
  const uint64_t xuid = ctx.r3.u64;
  const uint32_t index = ctx.r5.u32;
  if (!index) {
    ctx.r3.u64 = kEInvalidArg;
    return;
  }
  if (IsOurs(xuid)) {
    std::memset(GuestPtr(base, index), 0, 4);
    ctx.r3.u64 = kSuccess;
    return;
  }
  ctx.r3.u64 = kENoSuchUser;
}
