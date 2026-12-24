// FH1-nx: Ported stability & visual fixes from ForzaHorizon1-ReImagined (FH1RE).
// Works for both Base Retail Disc (FH1_IS_TITLE_UPDATE_V4 == 0) and TU4 (FH1_IS_TITLE_UPDATE_V4 == 1).

#include "fh1_re_fixes.h"
#include "fh1_mem_invitado.h"
#include "fh1_tu4_addresses.h"
#include "live/guest_memory_nx.h"
#include "live/readback_wait.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <initializer_list>

REXCVAR_DEFINE_BOOL(fh1_fix_motion_blur_rect, true, "Display",
                    "Fix sharp zero-velocity motion-blur rectangle around the player car (FH1RE)");
REXCVAR_DEFINE_BOOL(fh1_fix_map_alpha, true, "Display",
                    "Fix opaque barn-find minimap ellipse caused by MAX blend op ignoring factors (FH1RE #111)");
REXCVAR_DEFINE_BOOL(fh1_fix_night_stars, true, "Display",
                    "Draw night sky stars in 2-tile (12-/16-car) and 1-pass scene modes (FH1RE #994)");

namespace {

uint32_t LoadBe32(const uint8_t* base, uint32_t address) {
  const uint8_t* p = forza::GuestPtr(base, address);
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

constexpr uint64_t ReplayMovieTextureRange(uint32_t scratch, uint32_t width, uint32_t height) {
  const uint32_t physical = scratch & 0x1FFFFFFFu;
  if (!physical || !width || !height || width > 1280 || height > 720) return 0;
  const uint32_t bytes = ((width + 31u) & ~31u) * ((height + 31u) & ~31u) * 4u;
  if (uint64_t(physical) + bytes > 0x20000000ull) return 0;
  return forza::readback_wait::Pack(physical, bytes);
}

#if FH1_IS_TITLE_UPDATE_V4
uint32_t CallGuest(const PPCContext& from, uint8_t* base, uint32_t sp, uint32_t function,
                   std::initializer_list<uint32_t> args) {
  auto* fn = rex::runtime::ResolveIndirectFunction(function);
  if (!fn) return 0;
  PPCContext call = from;
  call.r1.u64 = sp;
  uint64_t* regs[] = {&call.r3.u64, &call.r4.u64, &call.r5.u64, &call.r6.u64, &call.r7.u64};
  size_t i = 0;
  for (uint32_t v : args) {
    if (i < 5) *regs[i++] = v;
  }
  fn(call, base);
  return call.r3.u32;
}
#endif

}  // namespace

namespace fh1nx {

// ---- 1. Motion blur stencil threshold fix (FH1RE motion_blur_fix.cpp) ----
// Patches c253.w of PPMotionBlurDepthHorizonVel from 0x3F008100 (128.0019/255) to 0x3F000000 (0.5f)
// so stencil 128 (the ground box around the car) lands on the world side on UNORM8 fetches.
void PatchMotionBlurStencilThreshold() {
  if (!REXCVAR_GET(fh1_fix_motion_blur_rect)) return;
  auto* kernel = rex::system::kernel_state();
  if (!kernel || !kernel->memory()) return;
  auto* memory = kernel->memory();
  uint8_t* base = memory->virtual_membase();
  if (!base) return;

  static constexpr uint32_t kLiterals[16] = {
      0xBF800000u, 0x40A00000u, 0x3EFEFEFFu, 0x00000000u,  // c252, .y = blur scale (5.0)
      0x35800000u, 0x42AA0000u, 0x40800000u, 0x3F008100u,  // c253, .w = stencil threshold
      0x3F800000u, 0x3F800000u, 0xC1700000u, 0x417F0000u,  // c254
      0x437F0000u, 0x477F0000u, 0x49800000u, 0x3DCCCCCDu,  // c255
  };
  uint8_t pattern[sizeof(kLiterals)];
  for (size_t i = 0; i < 16; ++i) {
    const uint32_t v = kLiterals[i];
    pattern[i * 4 + 0] = uint8_t(v >> 24);
    pattern[i * 4 + 1] = uint8_t(v >> 16);
    pattern[i * 4 + 2] = uint8_t(v >> 8);
    pattern[i * 4 + 3] = uint8_t(v);
  }

  constexpr uint32_t kImageBase = 0x82000000u;
  constexpr uint32_t kImageEnd = 0x84000000u;
  constexpr uint32_t kPage = 0x1000u;
  int patched = 0;
  uint32_t run_start = 0;
  for (uint32_t page = kImageBase; page <= kImageEnd; page += kPage) {
    uint32_t protect = 0;
    auto* heap = page < kImageEnd ? memory->LookupHeap(page) : nullptr;
    const bool readable =
        heap && heap->QueryProtect(page, &protect) && (protect & rex::memory::kMemoryProtectRead);
    if (readable) {
      if (!run_start) run_start = page;
      continue;
    }
    if (!run_start) continue;
    const uint8_t* begin = fh1::Host(base, run_start);
    const uint8_t* end = fh1::Host(base, page);
    for (const uint8_t* p = begin; p + sizeof(pattern) <= end; p += 4) {
      if (std::memcmp(p, pattern, sizeof(pattern)) != 0) continue;
      const uint32_t addr = run_start + uint32_t(p - begin) + 7u * 4u;
      auto* h = memory->LookupHeap(addr);
      uint32_t old_protect = 0;
      if (h && h->QueryProtect(addr, &old_protect) &&
          h->Protect(addr & ~(kPage - 1u), kPage,
                     rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite)) {
        const uint8_t half[4] = {0x3F, 0x00, 0x00, 0x00};  // 0.5f
        std::memcpy(fh1::Host(base, addr), half, 4);
        h->Protect(addr & ~(kPage - 1u), kPage, old_protect);
        REXLOG_INFO("[fh1-re] motion blur: stencil threshold at {:08X} patched to 0.5", addr);
        ++patched;
      } else {
        REXLOG_WARN("[fh1-re] motion blur: stencil threshold at {:08X} not writable", addr);
      }
    }
    run_start = 0;
  }
  if (!patched) {
    REXLOG_WARN("[fh1-re] motion blur: velocity shader literals not found");
  }
}

}  // namespace fh1nx

// ---- 2. Barn-find minimap ellipse alpha fix (FH1RE #111) ----
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_MAP_RENDER_STATE sub_82497228
#define FH1_IMP_MAP_RENDER_STATE __imp__sub_82497228
constexpr uint32_t kMapEllipseCallerLr = 0x8247ADECu;
#else
#define FH1_MAP_RENDER_STATE sub_824679E0
#define FH1_IMP_MAP_RENDER_STATE __imp__sub_824679E0
constexpr uint32_t kMapEllipseCallerLr = 0x8244B72Cu;
#endif
extern "C" REX_FUNC(FH1_IMP_MAP_RENDER_STATE);
extern "C" REX_FUNC(FH1_MAP_RENDER_STATE) {
  const bool map_alpha = uint32_t(ctx.lr) == kMapEllipseCallerLr && ctx.r16.u32 == 1u &&
                         ctx.r4.u32 == 0x54u && ctx.r5.u32 <= 1u;
  const uint32_t states = ctx.r3.u32;
  const uint32_t alpha = ctx.r5.u32;
  FH1_IMP_MAP_RENDER_STATE(ctx, base);
  if (!map_alpha || !REXCVAR_GET(fh1_fix_map_alpha)) return;

  PPCContext call = ctx;
  call.r1.u64 = ctx.r1.u32 - 0x400u;
  call.r3.u64 = states;
  call.r4.u64 = 0x5Cu;           // native alpha blend operation
  call.r5.u64 = alpha ? 3u : 0u; // Xenos MAX (3) / ADD (0)
  FH1_IMP_MAP_RENDER_STATE(call, base);
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true, std::memory_order_relaxed)) {
    REXLOG_INFO("[fh1-re] map alpha: preserving destination alpha for barn-find ellipses (#111)");
  }
}

// ---- 3. Night sky stars in 2-tile (12-/16-car) & 1-pass scenes (FH1RE #994) ----
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_DRAW_STARS sub_8242A618
#define FH1_IMP_DRAW_STARS __imp__sub_8242A618
#else
#define FH1_DRAW_STARS sub_823FA680
#define FH1_IMP_DRAW_STARS __imp__sub_823FA680
#endif
extern "C" REX_FUNC(FH1_IMP_DRAW_STARS);
extern "C" REX_FUNC(FH1_DRAW_STARS) {
  if (REXCVAR_GET(fh1_fix_night_stars)) {
    const uint32_t pass = ctx.r6.u32;
    if (pass == 3u || pass == 5u) {
      ctx.r6.u64 = 4u;
    }
  }
  FH1_IMP_DRAW_STARS(ctx, base);
}

// ---- 4. Replay Movie per-frame scratch capture readback (FH1RE #880) ----
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_MOVIE_CAPTURE_START sub_82606930
#define FH1_IMP_MOVIE_CAPTURE_START __imp__sub_82606930
#define FH1_MOVIE_CAPTURE_END sub_826006E0
#define FH1_IMP_MOVIE_CAPTURE_END __imp__sub_826006E0
#define FH1_MOVIE_CAPTURE_FRAME sub_82600710
#define FH1_IMP_MOVIE_CAPTURE_FRAME __imp__sub_82600710
constexpr uint32_t kReplayMovieScratchBlock = 0x833D4728u + 28u;
#else
#define FH1_MOVIE_CAPTURE_START sub_8258FF58
#define FH1_IMP_MOVIE_CAPTURE_START __imp__sub_8258FF58
#define FH1_MOVIE_CAPTURE_END sub_8258A128
#define FH1_IMP_MOVIE_CAPTURE_END __imp__sub_8258A128
#define FH1_MOVIE_CAPTURE_FRAME sub_8258A158
#define FH1_IMP_MOVIE_CAPTURE_FRAME __imp__sub_8258A158
constexpr uint32_t kReplayMovieScratchBlock = 0x832E6B18u + 28u;
#endif
namespace {
std::atomic<uint64_t> g_replay_movie_range{0};
}  // namespace

extern "C" REX_FUNC(FH1_IMP_MOVIE_CAPTURE_START);
extern "C" REX_FUNC(FH1_MOVIE_CAPTURE_START) {
  const uint32_t width = ctx.r7.u32;
  const uint32_t height = ctx.r8.u32;
  FH1_IMP_MOVIE_CAPTURE_START(ctx, base);
  const uint64_t range =
      ReplayMovieTextureRange(LoadBe32(base, kReplayMovieScratchBlock), width, height);
  g_replay_movie_range.store(range, std::memory_order_relaxed);
  if (range) {
    forza::readback_wait::Request(forza::readback_wait::Owner::kReplayMovie, range);
    REXLOG_INFO("[fh1-re] replay movie: {}x{} capture readback active ({:08X}, {} bytes)", width,
                height, uint32_t(range >> 32), uint32_t(range));
  }
}

extern "C" REX_FUNC(FH1_IMP_MOVIE_CAPTURE_END);
extern "C" REX_FUNC(FH1_MOVIE_CAPTURE_END) {
  FH1_IMP_MOVIE_CAPTURE_END(ctx, base);
  if (g_replay_movie_range.exchange(0, std::memory_order_relaxed)) {
    forza::readback_wait::Request(forza::readback_wait::Owner::kReplayMovie, 0);
    REXLOG_INFO("[fh1-re] replay movie: capture readback ended");
  }
}

extern "C" REX_FUNC(FH1_IMP_MOVIE_CAPTURE_FRAME);
extern "C" REX_FUNC(FH1_MOVIE_CAPTURE_FRAME) {
  FH1_IMP_MOVIE_CAPTURE_FRAME(ctx, base);
}

// ---- 5. TU4 1000 Club missing smashableslookup.bin null-stream crash guard (FH1RE #543) ----
#if FH1_IS_TITLE_UPDATE_V4
extern "C" REX_FUNC(__imp__sub_824FEB18);
extern "C" REX_FUNC(sub_824FEB18) {
  constexpr uint32_t kFileManager = 0x8353B808u;
  constexpr uint32_t kOpenSlot = 120u;
  constexpr uint32_t kOpenForRead = 0x8000001Bu;
  constexpr uint32_t kStringFromChars = 0x82480600u;
  constexpr uint32_t kStringFree = 0x82441428u;
  constexpr uint32_t kRelease = 0x824CEAB0u;

  bool openable = false;
  const uint32_t manager = LoadBe32(base, kFileManager);
  if (manager) {
    const uint32_t vtable = LoadBe32(base, manager);
    const uint32_t open_fn = vtable ? LoadBe32(base, vtable + kOpenSlot) : 0;
    if (open_fn) {
      const uint32_t sp = ctx.r1.u32 - 0x200u;
      const uint32_t ref_addr = sp + 0x20u;
      const uint32_t str_addr = sp + 0x40u;
      CallGuest(ctx, base, sp, kStringFromChars, {str_addr, ctx.r3.u32});
      CallGuest(ctx, base, sp, open_fn, {ref_addr, manager, str_addr, kOpenForRead, 0});
      CallGuest(ctx, base, sp, kStringFree, {str_addr, 1u, 0});
      if (LoadBe32(base, ref_addr)) {
        openable = true;
        CallGuest(ctx, base, sp, kRelease, {ref_addr});
      }
    }
  }
  if (!openable) {
    REXLOG_WARN("[fh1-re] 1000 Club: '{}' missing from DLC packs; skipping smashables lookup (#543)",
                reinterpret_cast<const char*>(forza::GuestPtr(base, ctx.r3.u32)));
    return;
  }
  __imp__sub_824FEB18(ctx, base);
}
#endif
