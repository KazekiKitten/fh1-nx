// FH1-nx: Title servers (LSP "Turn10.Horizon") enumerator override for Forza Live.

#include "guest_memory_nx.h"
#include "identity.h"
#include "live.h"
#include "live_tcp.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xenumerator.h>
#include <rex/system/xtypes.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

REXCVAR_DEFINE_STRING(live_lsp_services, "Turn10.Horizon", "Online",
                      "LSP title server service descriptor matched against Turn10.*");

using forza::GuestPtr;

namespace {

constexpr uint32_t kXLiveBaseApp = 0xFC;
constexpr uint32_t kTitleServerOpen = 0x58039;       // XTitleServerCreateEnumerator
constexpr uint32_t kMarketplaceAssetOpen = 0x58042;  // XMarketplaceCreateAssetEnumerator
constexpr uint32_t kTitleServerSize = 0xD0;          // X_TITLE_SERVER

void Store32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}

std::string Services() {
  if (const char* v = std::getenv("FORZA_LSP_SERVICES"); v && *v) return v;
  const std::string cvar = REXCVAR_GET(live_lsp_services);
  return cvar.empty() ? "Turn10.Horizon" : cvar;
}

}  // namespace

// DWORD XamCreateEnumeratorHandle(DWORD user_index, DWORD app_id, DWORD open_message,
//     DWORD close_message, DWORD extra_size, DWORD item_count, DWORD flags, HANDLE* handle)
extern "C" REX_FUNC(__imp__XamCreateEnumeratorHandle) {
  const uint32_t user_index = ctx.r3.u32, app_id = ctx.r4.u32, open = ctx.r5.u32,
                 close = ctx.r6.u32, extra_size = ctx.r7.u32, item_count = ctx.r8.u32,
                 flags = ctx.r9.u32, out_handle = ctx.r10.u32;
  const bool title_servers = open == kTitleServerOpen;
  if (app_id != kXLiveBaseApp || (!title_servers && open != kMarketplaceAssetOpen) ||
      !forza::LiveSignin()) {
    static forza::GuestFunc sdk = FORZA_SDK_ORIG(XamCreateEnumeratorHandle);
    if (sdk) sdk(ctx, base);
    return;
  }
  using namespace rex;
  using namespace rex::system;
  const uint32_t item_size = title_servers ? kTitleServerSize : extra_size;
  auto e = object_ref<XStaticUntypedEnumerator>(
      new XStaticUntypedEnumerator(REX_KERNEL_STATE(), item_count ? item_count : 1, item_size));
  X_STATUS status = e->Initialize(user_index, app_id, open, close, flags, extra_size, nullptr);
  if (XFAILED(status)) {
    ctx.r3.u64 = status;
    return;
  }
  uint32_t ip = 0;
  uint16_t port = 0;
  if (title_servers && forza::LiveServerHttp(ip, port)) {
    forza::tcp::NoteTitleServerIp(ip);
    uint8_t* item = e->AppendItem();
    std::memset(item, 0, kTitleServerSize);
    Store32(item, ip);
    const std::string services = Services();
    std::strncpy(reinterpret_cast<char*>(item + 8), services.c_str(), 199);
    REXLOG_INFO("FORZA_LIVE: title server {}.{}.{}.{} (HTTP port {}) for services \"{}\"",
                ip >> 24, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF, port, services);
  }
  if (out_handle) Store32(GuestPtr(base, out_handle), e->handle());
  ctx.r3.u64 = 0;
}
