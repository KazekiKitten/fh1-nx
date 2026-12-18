// FH1-nx: XamShowKeyboardUI & XamIsUIActive overrides backed by Nintendo Switch native swkbd.

#include "guest_memory_nx.h"
#include "switch_keyboard.h"

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xtypes.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

using rex::X_RESULT;

namespace {

constexpr uint32_t kNotifySystemUi = 0x00000009;  // XN_SYS_UI
constexpr uint32_t kVkbdPasswordFlag = 0x80000000u;

std::atomic<bool> g_kbd_busy{false};

std::string ReadGuestWide(uint8_t* base, uint32_t addr) {
  if (!addr) return {};
  return forza::kbd::DecodeUtf16Be(forza::GuestPtr(base, addr), 512);
}

}  // namespace

// DWORD XamShowKeyboardUI(DWORD user_index, DWORD flags, LPCWSTR default_text, LPCWSTR title,
//                         LPCWSTR description, LPWSTR buffer, DWORD buffer_length,
//                         XOVERLAPPED* overlapped)
extern "C" REX_FUNC(__imp__XamShowKeyboardUI) {
  static forza::GuestFunc sdk = FORZA_SDK_ORIG(XamShowKeyboardUI);
  const uint32_t flags = ctx.r4.u32;
  const uint32_t default_addr = ctx.r5.u32;
  const uint32_t title_addr = ctx.r6.u32;
  const uint32_t desc_addr = ctx.r7.u32;
  const uint32_t buffer = ctx.r8.u32;
  const uint32_t units = ctx.r9.u32;
  const uint32_t overlapped = ctx.r10.u32;

  auto* kernel = rex::system::kernel_state();
  if (!kernel || !buffer || !units || !overlapped || g_kbd_busy.exchange(true)) {
    if (sdk) {
      sdk(ctx, base);
    } else {
      ctx.r3.u64 = X_ERROR_INVALID_PARAMETER;
    }
    return;
  }

  forza::kbd::Options opt;
  opt.title = ReadGuestWide(base, title_addr);
  opt.sub_text = ReadGuestWide(base, desc_addr);
  if (opt.title.empty()) std::swap(opt.title, opt.sub_text);
  if (opt.title.empty()) opt.title = "Enter Text";
  opt.max_chars = units > 1 ? size_t(units - 1) : 1;
  opt.initial_text = forza::kbd::ClampUtf8ToUtf16Units(ReadGuestWide(base, default_addr), opt.max_chars);
  opt.password = (flags & kVkbdPasswordFlag) != 0;
  opt.allow_empty = true;

  REXLOG_INFO("Switch swkbd: title=\"{}\" desc=\"{}\" default=\"{}\" max={} flags={:#x}",
              opt.title, opt.sub_text, opt.initial_text, opt.max_chars, flags);

  auto run = [opt, base, buffer, units](uint32_t& extended_error, uint32_t& length) -> X_RESULT {
    std::string text;
    if (forza::kbd::ShowSwitchKeyboard(opt, text)) {
      forza::kbd::EncodeUtf16Be(text, forza::GuestPtr(base, buffer), units);
      extended_error = X_ERROR_SUCCESS;
    } else {
      extended_error = X_ERROR_CANCELLED;
    }
    length = 0;
    return X_ERROR_SUCCESS;
  };
  auto pre = [] {
    if (auto* ks = rex::system::kernel_state()) {
      ks->BroadcastNotification(kNotifySystemUi, 1);
    }
  };
  auto post = [] {
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    if (auto* ks = rex::system::kernel_state()) {
      ks->BroadcastNotification(kNotifySystemUi, 0);
    }
    g_kbd_busy.store(false, std::memory_order_release);
  };

  kernel->CompleteOverlappedDeferredEx(run, overlapped, pre, post);
  ctx.r3.u64 = X_ERROR_IO_PENDING;
}

// BOOL XamIsUIActive(): reports active while Switch swkbd or SDK dialogs are open.
extern "C" REX_FUNC(__imp__XamIsUIActive) {
  static forza::GuestFunc sdk = FORZA_SDK_ORIG(XamIsUIActive);
  if (sdk) sdk(ctx, base);
  if (forza::kbd::IsKeyboardActive() || g_kbd_busy.load(std::memory_order_acquire)) {
    ctx.r3.u64 = 1;
  }
}
