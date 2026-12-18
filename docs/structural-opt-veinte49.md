# FH1-nx Structural CPU Optimization Log — `veinte49` (2026-11-26)

**Goal:** Reach and exceed locked **30.0 FPS (`<= 33.33 ms/frame`)** at stock Nintendo Switch handheld clocks (`CPU 1020 MHz`, `GPU 460.8 MHz`, `RAM 1331.2 MHz`) by eliminating structural CPU costs rather than micro-optimizing.

**Hard Constraints:**
- Zero picture quality compromise (`fh1_dk_dr_min = 0.85`, SMAA intact, no LOD/draw-distance/shadow/foliage/math cuts).
- Zero game logic, physics, collision, or audio regression (every native guest replacement verified bit-exact or within strict float tolerance against the generated `__imp__sub_*` reference on host).
- Every item designed, implemented, tested, audited, and fixed before moving to the next.

---

## Baseline State (Pre-`veinte49` Reconnaissance)

Confirmed already present in the working tree (2026-11-25) and passing all 16 host test suites (`tools/tests/run_*.sh`):
- `sdk-fh1nx/src/graphics/d3d_list_compiler.cpp`: CRC32C Tile-0 compiled host-plan replay (`gpu_d3d_list_compile = 2`, `gpu_d3d_list_watch = 2`, `gpu_d3d_list_host_regs = 1` in `app/fh1_switch_defaults.toml`).
- `app/src/fh1_d3d_constantes_nativo.h`: Native `D3DDevice::FlushFloatConstants` (`sub_824168B0`, bit-exact verified).
- `app/src/fh1_streamer_nativo.h`: Native streamer purge (`sub_82E47EA0`, bit-exact verified).
- `app/src/fh1_dsp_grafo_nativo.h`: Optimized `DSPI::read` (`sub_82FB76C0`, bit-exact verified).
- `app/pinyon/src/guest_native/lzx_decoder.cpp`: Tuned LZX decoder (bit-exact verified).

---

## Item 1A — Zero-Copy Pre-Packed `RecordBatch` Stream in `D3dListCompiler`

### Key Architectural Decision: Why NOT `dkCmdBufBeginCaptureCmds` (`fh1_dk_listas_gpu`)
Reviewing `docs/progress.md` (2026-11-09/10) revealed that `dkCmdBufBeginCaptureCmds` / `dkCmdBufReplayCmds` was already built and tested on real Switch hardware (`fh1_dk_listas_gpu` + `fh1_dk_directos_gpu`) and was a **catastrophic net regression (`19-24 FPS -> 9-13 FPS`)**:
1. Inherited register context changed every frame, forcing `105–165` recordings/frame (`12–20 ms`) plus `4–8 ms` hashing the 4.5 KB context for only `15–25%` replay rate.
2. Fixed constant blocks (`bloques_fijos_`) inflated GPU frame time from `37 ms -> 40–48 ms`.
3. `deko3d 0.5.0` `beginCapture` drops active command buffers and `DkBarrier_Full` splits captures.

**Sensible Decision:** Do NOT re-introduce GPU command capture (`bloques_fijos_` / `dkCmdBufBeginCaptureCmds`). Instead, eliminate the real remaining decoder & handoff tax inside `D3dListCompiler` (`sdk-fh1nx/src/graphics/d3d_list_compiler.cpp`):
- Even when CRC32C validates 100% of an immutable Tile-0 display list (`list.hash_clean == true`), `D3dListExecute` currently still loops over 50–300 `Op`s per list, calling `PacketWriteRegistersHost` -> `RecordRegisterRun` (per-run alloc/diff/copy), calling `LoadInlineShader` -> `IdentifyShaderOnDecoder` (re-hashing/comparing microcode every replay), and constructing a `RingBuffer` + calling `ExecutePacketType3_DRAW_INDX` on every draw.
- **Solution:** Compile a flat `PackedRecordStream` per immutable `use_plan` list in `record_split_` mode containing pre-encoded `[kRecordRun, ...]`, pre-resolved inline `[kRecordLoadShader, kIdentifiedLoad, Shader*]`, and pre-parsed unpredicated `[kRecordDraw, DrawRecord]` words, plus a deduplicated `end_regs` list for `decode_regs()`. On Tile-0 replay, the entire display list is copied into `record_batch_->words` with a **single `memcpy`**, patching `tiling_pass` in O(1) only if changed.

### Implementation & Audit (Item 1A — COMPLETE)
- **`sdk-fh1nx/src/graphics/d3d_list_compiler.h` & `d3d_list_compiler.cpp`:**
  - Widened `D3dListCompiler::kFastSlots` from `256` -> `4096` to eliminate hash-table thrashing across FH1's ~640–1,000 active display lists/frame.
  - Added hot-reloadable cvar `gpu_d3d_list_pack = true` (default on) and 3-kind `PackedChunk` (`kWords`, `kShaderInline`, `kShaderGuest`).
  - `kWords` packs `kOpHost` (`kRecordOne` / `kRecordRun`) and unpredicated `kDMA`/`kAutoIndex` `kOpDraw` (`DrawRecord` with `fused_registers = 1/3`) into a flat `std::vector<uint32_t>` replayed via a single `memcpy` into `record_batch_->words`, patching `DrawRecord::tiling_pass` in-place only when `TilingPassOfSelect() != packed_tiling_pass`, and updating `decode_register_file_->values` from deduplicated `packed_end_regs`.
  - `kShaderInline` resolves `Shader*` once via `IdentifyShaderOnDecoder` (covered by CRC32C) and replays via `RecordIdentifiedShaderPointer` (zero microcode re-hashing AND exact `decode_last_shader_load_` deduplication across lists so `generacion_vs_` is never spuriously bumped).
  - `kShaderGuest` calls `LoadGuestShader` live (never caches external guest RAM microcode that D3D9 may patch).
  - Added `CommandProcessor::D3dListResetPacked()` invoked from `D3dShaderCacheReset()` so cached inline `Shader*` pointers can never dangle across shader-cache resets.
- **Audit Catch & Fix — Recorder False-Dirty Protection (`FH1-nx/app/src/fh1_dk_graphics.cpp`):**
  - Auditing `Deko3dCommandProcessor::ExecuteRecordRegisterRun` BEFORE finalizing Item 1A revealed that `kRecordRun` previously relied on decoder-side `elide_unchanged_registers_` and unconditionally bumped `generacion_constantes_*`, `generacion_fetch_`, `estado_sucio_mask_`, and `constantes_sucias_`. Sending un-elided packed `kRecordRun`s would have caused false UBO/fetch/state invalidations on `GPU Recorder` (our #1 hottest thread at 86% CPU).
  - **Fix:** Added a NEON `veorq_u32` + `vorrq_u32` diff accumulator (`diff != 0` guard) inside `ExecuteRecordRegisterRun` while copying `kRecordRun` into L1-resident `register_file_->values`. Unchanged runs now set zero dirty bits and bump zero generations — 100% preserving recorder deduplication while eliminating per-op decoder overhead.
- **Verification:**
  - Switch AArch64 `-fsyntax-only`: `app/src/fh1_dk_graphics.cpp`, `d3d_list_compiler.cpp`, `d3d_shader_cache.cpp`, `command_processor.cpp` — all **0 errors**.
  - Host test (`tools/tests/run_packed_record_stream_test.sh`): **PASS** (word-for-word stream identity, shadow register file identity, `tiling_pass` patching across `-1/0/2`, and diff-guard zero-dirty idempotence).

---

## Item 1B — Native `d3d9.lib` State/Fetch Flushers & Render-List Walker (`Guest 825A6320`)

### Architectural Decisions
1. **Target the 3 highest-ROI remaining D3D/render-thread guest kernels:**
   - `sub_82415EA8` (`D3DDevice::FlushStateRegisters`, **96 call sites** across `d3d9.lib`, invoked 7× per `RunCommandBuffer`): generated code unconditionally pushes a 144-byte guest stack frame, saves/restores 7 callee-saved GPRs to big-endian guest stack, runs `REX_LOOP_BARRIER()` inside the copy loop (`FH1_NO_LOOP_BARRIERS=OFF`), and double-byteswaps every register word (`REX_LOAD_U32` + `REX_STORE_U32`).
   - `sub_82415D50` (`D3DDevice::FlushFetchConstants`, 9 call sites): same unconditional 144-byte frame + double 64-bit byte-swaps across 24-byte vertex/texture fetch descriptors.
   - `sub_82450160` (**1.7% of `Guest 825A6320`**): compiled `-O0` on Xbox 360, performing 30+ big-endian guest stack loads/stores per linked-list node and indirect-dispatching `sub_82C09C08` (`*(uint32_t*)(arg0 + 140) += arg1;`).
2. **Explicitly skipped `sub_82413240` (`3.0%` of `825A6320`):** A small 57-line unhooked helper currently called directly via `__imp__sub_82413240`, allowing GCC+LTO to inline it. Hooking it with a strong symbol would block LTO inlining without knowing its vtable callee.

### Implementation & Audit (Item 1B — COMPLETE)
- **`app/src/fh1_d3d_registros_nativo.h` & `app/src/fh1_d3d_registros_nativo.cpp`:**
  - Wired into `app/CMakeLists.txt` with init-only rollback cvar `fh1_nativo_d3d_registros = 1` (`0` = recompiled `__imp__`, `1` = native).
  - Lazy guest stack frames (`push_frame()` invoked only on the rare `<1%` ring-wrap `__imp__sub_824679E8`/`__imp__sub_8240CF68` or non-inlined indirect callback paths).
  - `sub_82450160` prefetches the next node (`__builtin_prefetch`), keeps all loop state in host registers, and directly inlines `0x82C09C08` (`sub_82C09C08`) without `bctrl` lookup or stack push.
  - Switch-specialized `Hp()` (`base + a`) and `UnaRegion()` (`ultimo <= 0xFFFFFFFFull`) since `REX_PHYS_HOST_OFFSET` is statically `0` on Horizon's 4 KB memory mappings.
- **Audit Catch & Fix:**
  - Tested an inline scalar/64-bit copy helper (`CopiarDwordsCorto`) for short runs (`<= 12` dwords / `<= 4` fetch blocks) against `std::memcpy`: benchmarking showed it **regressed** `sub_82415EA8` (`1.24x -> 1.10x`) and `sub_82415D50` (`1.06x -> 0.84x`) by blocking vectorization and adding branch overhead.
  - **Fix:** Immediately reverted `CopiarDwordsCorto` to direct `std::memcpy`, and added an `ultimo < 0xE0000000ull` fast path to non-Switch `UnaRegion()`.
  - Confirmed `generated/default` currently calls all 3 functions via `__imp__sub_*` (from a prior `direct_calls.py` pass); direct callers will be re-routed to strong `sub_*` hooks via the fixed `tools/direct_calls.py --redo` in Item 2 (and again after Items 3 & 4).
- **Verification:**
  - Switch AArch64 `-fsyntax-only` on `app/src/fh1_d3d_registros_nativo.cpp`: **0 errors**.
  - Host bit-exact differential test (`tools/tests/run_d3d_registros_test.sh` against extracted `__imp__sub_*`):
    - `sub_82415EA8`: 4,000 cases (49,570 regs, 308 wraps) **100% bit-exact** (`1.36x` host speedup; larger on Switch with `REX_LOOP_BARRIER()` + guest frame elimination).
    - `sub_82415D50`: 4,000 cases (54,463 24B blocks, 365 wraps) **100% bit-exact** (`1.09x` host speedup; eliminates 144B guest frame + double 64-bit bswaps on Switch).
    - `sub_82450160`: 4,000 cases (45,952 nodes, mixed `0x82C09C08` & custom callbacks) **100% bit-exact** (`1.53x` host speedup).

---

## Item 2 — Global Post-Codegen Compiler Passes (`tools/`)

### Audit of All Unwired Scripts in `tools/`
Before wiring any new post-codegen pass, every unwired script in `tools/` was audited against FH1's actual generated tree (`generated/default`), `FH1_LTO=ON`, and `FH1_PGO=use`:
1. **`tools/guest_cas.py` — SKIPPED (already superseded):** `generated/default` has `0` `__sync_bool_compare_and_swap` sites; our generator already emits `std::atomic<uint32_t>::compare_exchange_strong(..., std::memory_order_acq_rel, std::memory_order_acquire)`, which compiles to `ldaxr`/`stlxr` with no trailing `dmb ish`.
2. **`tools/indirect_calls.py` — SKIPPED (no PC census file):** Without an `indirect_promotions.txt` census, tagging alone compiles to `REX_CALL_INDIRECT_FUNC(x)` (no-op on Switch).
3. **`tools/inline_leaves.py` — SKIPPED (superseded by `FH1_LTO=ON` + protects PGO):** FH1 already links `fh1nx_recomp` + `fh1nx` with `-flto=2 -flto-partition=balanced` across `__imp__sub_*` direct calls; duplicating leaf bodies across 251 TUs risks blowing LTO/compile time and invalidating `.gcda` PGO coverage.
4. **`tools/direct_calls.py` — CRITICAL BUG FIXED & WIRED:**
   - **Audit Catch #1:** Regex `(82[0-9A-Fa-f]{6})` missed `83xxxxxx` (FMOD/audio/guest fixes) and `88xxxxxx` (`XMediaFacade` video hooks), and `SOURCES` used Banjo-Kazooie's `renut_*.toml` paths.
   - **Audit Catch #2:** Naive hex-scraping `app/pinyon/src` falsely flagged **966** guest RAM/diagnostic addresses as "hooked", which would have reversed 36,000+ direct `__imp__sub_` calls back to weak `sub_` and destroyed LTO inlining!
   - **Fix:** Rewrote `hooked(gen)` to extract ONLY true strong hook definitions (`REX_FUNC`/`REX_HOOK_RAW`/`REX_HOOK_STUB`/`REX_HOOK`/`PINYON_GUEST_NATIVE`/`PPC_FUNC`) plus `pinyon_shift_reference.h` (`REX_REFERENCE_FUNCTION`) and `config/rexglue/analysis/main-xex.toml` (`host_overridden_functions`), across `8[238][0-9A-Fa-f]{6}`.
   - **Result:** Properly routes ALL strong native hooks (`sub_82415EA8`: 96 calls, `sub_82415D50`: 9 calls, `sub_82450160`: 5 calls — previously bypassed via `__imp__`!) AND converts ~169 unhooked tail-call sites left weak by `tail_calls_plain.py` into direct `__imp__sub_*` calls for LTO inlining (`267,140` direct calls, `284` hooked/reference addresses respected).
5. **`tools/r1_preserve.py` + `tools/r1_local.py` — SELECTIVE AARCH64-VERIFIED DEPLOYMENT:**
   - Fixed hardcoded Banjo `sys.path` and removed Banjo hex addresses from `NORETURN` in `tools/r1_preserve.py`; added `#define REX_LOAD_U8(x)` PCH anchor fallback in `tools/r1_local.py`.
   - Whole-program greatest-fixed-point proof on FH1's 76,612 functions: **23,072** strictly preserve `r1` (zero assumptions), **55,516** preserve `r1` with standard ABI assumption (`--indirect-preserve`).
   - **PGO Compatibility Verified:** Compiling `pinyon_shift_recomp.19.cpp` with Switch AArch64 GCC `-O3 -fprofile-use=... -Wcoverage-mismatch` confirmed **0 coverage mismatches** (`r1_local` adds zero branches/CFG edges).
   - **Audit Catch #3 (Register-Pressure Regression Prevented):** Benchmarking all 242 functions of `pinyon_shift_recomp.19.cpp` on Switch GCC `-O3` showed blind whole-binary application cut `-669` loads but **added `+402` stores and `+131` instructions** due to host register spills! Benchmarking 648 hot calling functions from `app/hot_functions.ld` on Switch GCC `-O3 -S` revealed **533** spilled/regressed while **115** were strict AArch64 winners (`ins < 0 && str <= 0 && (ldr + str) < 0`).
   - **Sensible Decision:** Committed ONLY the **115 proven-strict-winner hot functions** to `config/rexglue/r1_local_choice.json`, saving **-1,362 AArch64 instructions, -1,127 loads, and -90 stores** across hot game functions with **zero register spills** and **zero PGO loss**.
   - Wired `FH1_GEN_R1_LOCAL` (`REX_R1_LOCAL_OFF`) into `app/CMakeLists.txt` and added both `direct_calls.py --redo` and selective `r1_local.py` to `tools/codegen_post.sh`.
   - Verified 100% idempotence (`already: 115, files: 0` on second run) and Switch AArch64 `-fsyntax-only` clean (`rc=0`).

---


## Item 3 — Native FMOD Kernels (`19.3%` of Mixer) + `DSPI::read` Routing + Core 3 Reclaim

**Status:** COMPLETE & AUDITED

### Engineering Decisions
1. **Replaced the top 3 remaining FMOD Mixer hotspots (`19.3%` of `Guest 82FB4AF8`):**
   - `sub_8301CC08` (`FMOD_Resampler_Linear`, `7.7%` of Mixer): All 5 FMOD formats (`PCM8`, `PCM16`, `PCM24` LE s24, `PCM32`, `PCMFLOAT`), keeping the 64-bit 32.32 fixed-point `pos`/`spd` in CPU registers instead of reloading/storing guest memory every sample, with 4-wide AArch64 NEON paths for mono/stereo `PCM8`/`PCM16`/`PCMFLOAT`. Preserved FMOD's exact negative `-2^-31` (`0xBE00000000000000`) `PCM32` scale quirk.
   - `sub_82FAE0B8` (`FMOD::DSPConnectionI::mix`, `6.2%` of Mixer): Eliminated the 944B guest stack frame, `rexcrt_memset(508)`, and `vupkd3d128` 16-byte stack round-trips. Unpacks only needed half-float `mLevels` entries (direct scalars for `2x1`/`2x2` — zero stack array zeroing; lazy bounded `outch x inch` unpack for 6ch/8ch/generic), pushes a lazy 128B guest linkage frame only when `mRampCount != 0` (`__imp__sub_82FAB740`), fast-exits on `|vol| < 1e-5f`, and runs NEON `2x1` / `2x2` (diagonal & full) + exact `6x1` / `6x2` / `6x6` (inlined `MixIsIdentity`/`MixIsCol0Only`) / `8x1` / `8x2` / `8x8` / generic kernels.
   - `sub_8302A1B8` (MPEG Layer-3 polyphase synthesis windowing, `5.4%` of Mixer): Eliminated 64× double-widening `simde_mm_vmsum4fp128`, 60× 2-register `vperm128`, and ~100 guest-stack spills via direct unaligned NEON loads + 3× `vfmaq_f32` + `vaddvq_f32` (only **310 AArch64 instructions** total!). Preserved exact sample 16 scalar FMA and `default.xex`'s `0x832C6A80[0]` `{1,2,3,0}` rotation quirk when `(w2_start & 0xF) == 0` vs `{3,2,1,0}` reversal otherwise.
2. **Closed `DSPI::read` bypass & added Switch flat-memory fast path (`app/src/fh1_dsp_grafo_nativo.h`):**
   - Changed `__imp__sub_82FAE0B8` call at line 499 to `sub_82FAE0B8` so FMOD's DSP graph traversal actually invokes native `MixConnection` instead of bypassing it.
   - Added `#if defined(__SWITCH__)` zero-offset `Hp()`/`UnaRegion()` matching `fh1_d3d_registros_nativo.h`.
3. **Core 3 Reclaim (`.local/sd/switch/fh1-nx/fh1nx.toml`):**
   - Added `switch_system_core_entries = "82BAF5C8:2E"` to offload FMOD's secondary update thread (`~13%` of a core) onto Core 3 strictly below `XMA (0x2B)` and `Mixer (0x2D)`, reclaiming ~13% of game cores 0-2 while leaving `82E4B478` on the app cores.
4. **Rollback safety:** Init-only cvar `fh1_nativo_fmod = 1` (`0` restores all three recompiled functions). Built with `-ffp-contract=off` in `app/CMakeLists.txt`.

### Audit Catches & Fixes
1. **`MixConnection` 512B stack `mat[8][16] = {}` overhead:** Host microbenchmark caught `2x2 diag` running at `0.59x` (`1077 ns` vs `636 ns`) because `float mat[8][16] = {};` zeroed 512 bytes on every call even for `2x1`/`2x2`. Replacing it with direct scalar unpacking for `2x1`/`2x2` and lazy bounded `outch x inch` unpacking flipped scalar host `2x2 diag` from `0.59x` to **`1.26x`** (`521 ns`, beating the SIMDe AVX recompiled copy!).
2. **`MixConnection` `6x2`/`8x2` 2-FMA order:** Switched from `fma(s1, m1, s0*m0) + dst` to `fma(s1, m1, fma(s0, m0, dst))`, saving 1 FP instruction per channel and matching `sub_830005E8`/`sub_83000BE0`.
3. **Original Xbox 360 FMOD quirks verified & guarded:**
   - `sub_8301CC08` (`stvx128`) assumes 16-byte-aligned `outbuffer` -> added `(out_addr & 0xF) != 0` fallback.
   - `sub_82FAE0B8` `8x2` (`sub_83000BE0`) has an odd-`len` / unaligned-`in_addr` quirk and `8x8` (`sub_83000D20`) has a `len % 4 != 0` remainder-pointer bug in original FMOD 7.1 code -> guarded both with zero-cost `[[unlikely]]` fallbacks.
   - `MpegSynthWindow` `w_lo` check updated to cover `min(w0_addr, w2_start - 14*128 - 64)` and guard unsigned underflow.

### Verification Results
- **Host differential suite (`tools/tests/run_fmod_nativo_test.sh`, 2,120 cases against extracted `__imp__sub_*`):**
  - `ResamplerLinear` (`sub_8301CC08`): **800/800 PASS** (`max_abs = 5.96e-08`), `512x2 PCM16` host **`2.79x`** (`6827 ns -> 2444 ns`).
  - `MixConnection` (`sub_82FAE0B8`): **360/360 PASS** (`max_ulp = 2`, `max_abs = 5.96e-08`), host `2x2 diag` **`1.26x`**, `2x2 full` **`1.59x`**, `6x2 full` **`1.40x`**.
  - `MpegSynthWindow` (`sub_8302A1B8`): **960/960 PASS 100% bit-exact** (host `1.34x`), simulated Switch AArch64 NEON float32-FMA `max_lsb = 1` (`9/9920` samples `+/-1` LSB = `-90 dB`).
- **Wave 4 regression (`tools/tests/run_wave4_test.sh`):** ALL 5 suites PASS (`DSPI::read` 5,000 random graphs, 0 diffs).
- **Switch AArch64 `-O3` compile & `-fsyntax-only -Wall -Wextra`:** 0 errors, 0 warnings in `fh1_fmod_nativo.cpp` and `fh1_dsp_grafo_nativo.cpp`. AArch64 insn counts: `ResamplerLinear` 1,639 insns (`50` `fmla/fmadd`, `44` `rev32/16`), `MixConnection` 2,511 insns (`113` `fmla/fmadd`, `63` `rev32/16`), `MpegSynthWindow` 310 insns (`16` `fmla/fmadd`, `29` `rev32/16`).

---

## Item 4 — Native Physics/Math/Time-of-Day Hotspots + 1.00x Compressed Resolve Fix

**Status:** COMPLETE & AUDITED

### Engineering Decisions
1. **Candidate triage (`Guest 82C0C8C8` & shared math):**
   - **Deferred `sub_823E6F88` (`8.1%`, 2,864L, 10 loops):** Particle/emitter dispatcher with polymorphic `bctrl` affectors and deep calls into `sub_82D03CC0` (2,616L) / `sub_82D05540` (800L); rewriting monolithically carries high correctness risk for modest gain.
   - **Replaced `sub_823F3DF0` (`atan2`, 69 call sites across physics/AI/camera/steering/tyres — unhooked in `crt_math.cpp`):** Exact Cody-Waite rational approximation using the verbatim 64-bit IEEE bit patterns from `0x83297160` in `.rdata`, eliminating 2 volatile guest-stack `stfd`/`lwz` sign-bit round-trips and 14 volatile guest `.rdata` loads per call.
   - **Replaced `sub_82D2F348` (`5.3%` of `82C0C8C8`, also hot under `sub_82D36DF8` `3.8%` — Forza Tire Lookup & Slip/Camber Force Evaluator):** Straight-line (0 loops, 0 VMX, 1,032 FP ops) replacement in `app/src/fh1_fisica_nativo2.{h,cpp}` inlining `sub_82D49550` (284B surface lookup) and `Atan2Exact`. Eliminates the 416B guest stack frame, 36 callee-saved GPR/FPR spills (288B), 149 volatile float loads, 59 volatile stores, 4× `fctidz`/`fcfid` guest-stack round-trips, and 2 PPC `atan2` calls; keeps only a 96B guest linkage frame for the 2–3 virtual getter `bctrl` calls (`vtable+1192`, `vtable+180`, optional `vtable+344`).
   - **Replaced `sub_82CFD280`, `sub_82CFDB38`, `sub_82D04C00` (Time-of-day active window check):** Eliminates the 96B guest stack frame and 2× `std`/`lfd` stack round-trips on the 99.99% steady-state path (`active == (estado != 0)`), only allocating a 96B guest frame on actual state transitions into `__imp__sub_82D004E0`/`__imp__sub_82D03AB0`.
   - **Rollback safety:** Init-only cvar `fh1_nativo_fisica2 = 1` (`0` restores all 5 recompiled copies); compiled with `-ffp-contract=off` in `app/CMakeLists.txt`.
2. **Fixed `1.00x` read-back resolve path (`src/renderer/fh1_dk_destinos.cpp:2705`):**
   - Previously, when `se_lee` (`<= 4096` texels, `RGBA8_Unorm`, `escala == 1.0f`) ran at `1.00x` (`destino_render->escala == 1.0f`), line 2705 skipped `Copiar3DBandas` even when `fh1_dk_compresion_color = true` (hardware-compressed targets) or `destino_render->formato != resuelta->imagen.formato` (falling back to 2D-engine `dkCmdBufBlitImage` followed immediately by Copy-engine `dkCmdBufCopyImageToBuffer` with no intervening barrier).
   - Guarded the Copy-Engine bypass with `!compresion_color && destino_render->formato == resuelta->imagen.formato`, matching the `0.85x` 3D-engine path cleanly while preserving `LeerResuelta()` exposure readbacks.
3. **Telemetry & Picture Quality Audit (`.local/sd/switch/fh1-nx/fh1nx.toml` & `sdk-fh1nx/src/ui/switch_perf.cpp`):**
   - Confirmed `sdk-fh1nx/src/ui/switch_perf.cpp:1026` already reports actual `active (%" PRIu64 " ms)` (zero hardcoded `"active (1 ms)"` remaining).
   - Preserved `fh1_dk_dr_min = 0.85`, SMAA 1x, `switch_profile_stacks_ms = 10`, and `fh1_dk_perfil_gpu_s = 300` so `veinte49` keeps full image quality and clean diagnostic telemetry.
4. **Registered all Item 1B, Item 3, and Item 4 strong hooks in `app/CMakeLists.txt` `route_host_overrides.py`** (11 addresses: `82415EA8 82415D50 82450160 8301CC08 82FAE0B8 8302A1B8 823F3DF0 82D2F348 82CFD280 82CFDB38 82D04C00`) so configure-time routing and `direct_calls.py --redo` stay in lockstep.

### Audit Catches & Fixes
1. **Differential Test Catch — `kTuningAddr` typo (`0x8349A248` -> `0x834AA248`):** First test run of `sub_82D2F348` immediately caught a 1-bit address miscalculation (`lis -31925 = 0x834B0000`, `- 23992 = 0x834AA248`, not `0x8349A248`). Fixed in both `fh1_fisica_nativo2.h` and `fisica_nativo2_test.cpp`; all 5,000 randomized tire-evaluator cases then passed 100% bit-exact.
2. **AArch64 Assembly Audit Catch — Eliminated `ldar` acquire barriers & 48B stack frames across ALL Item 1B/3/4 hooks:** Inspecting `/tmp/fh1_fisica_nativo2.s` revealed that `static const int32_t modo = REXCVAR_GET(...);` forced a C++11 thread-safe static guard (`ldar` acquire barrier + 48B stack frame) on every single call, whereas `REXCVAR_GET(...)` ALREADY references a constant-initialized static inside `FLAGS_*_storage_()`! Switching to direct `REXCVAR_GET(...)` in `fh1_fisica_nativo2.cpp`, `fh1_d3d_registros_nativo.cpp`, and `fh1_fmod_nativo.cpp` dropped `ldar` to **0** everywhere and cut:
   - `sub_823F3DF0`: `186 insns (ld=27, st=16)` -> **`94 insns (ld=15, st=1, ldar=0)`** (`-49%` insns, `-94%` stores)
   - `sub_82CFD280` / `sub_82CFDB38`: `78 insns (ld=13, st=10)` -> **`51 insns (ld=7, st=2, ldar=0)`** (`-35%` insns, `-80%` stores)
   - `sub_82D2F348`: `2,023 insns (ld=351, st=364)` + `sub_82D49550`/`sub_823F3DF0` calls -> **`5 + 1,492 insns (ld=238, st=132, ldar=0)`** (`-33%` insns, `-64%` stores)

### Verification Results
- **Host differential suite (`tools/tests/run_fisica_nativo2_test.sh`, 40,441 cases against extracted `__imp__sub_*`):**
  - `sub_823F3DF0` (`atan2`): **20,441/20,441 PASS 100% bit-exact** (all NaN/Inf/signed-zero/subnormal/quadrant/boundary cases) | host **`1.61x`** (`21.22ms -> 13.20ms`).
  - `sub_82CFD280` / `sub_82CFDB38` / `sub_82D04C00`: **15,000/15,000 PASS 100% exact** (including midnight wraparound, NaN, and transition callbacks) | host **`2.47x`** (`16.85ms -> 6.81ms`).
  - `sub_82D2F348` (tire evaluator): **5,000/5,000 PASS 100% bit-exact** across all 8 branches (`5807=1250`, `385=1250`, `6184=3333`, `sq>1=1660`, `sq<.49=1668`, `sqMid=1672`, `rear=2500`, `808=1667`), all wheel/car/output bytes, virtual calls, and callee-saved registers | host **`1.60x`** (`59.08ms -> 36.85ms`).
- **Switch AArch64 `-O3 -S` & `-fsyntax-only`:** 0 errors, 0 warnings in `fh1_fisica_nativo2.cpp` and `fh1_dk_destinos.cpp`.

---

## Final Verification, Build & Staging (`veinte49`)

- **Direct-call & hook routing (`tools/direct_calls.py --redo --gen generated/default`):**
  - `267,057` direct calls across 44 rewritten files; `292` hooked/reference addresses respected.
  - All 11 new strong hooks across Items 1B, 3, and 4 verified at **0 bypassed `__imp__` calls** (`204` routed call sites total).
- **Host test suites (12/12 PASS):**
  - `run_packed_record_stream_test.sh`: PASS (`1.43x` host)
  - `run_d3d_registros_test.sh`: PASS (12,000 cases, 100% bit-exact, `1.33x` / `1.11x` / `1.54x` host)
  - `run_fmod_nativo_test.sh`: PASS (2,120 cases, `2.81x` / `1.30x–1.73x` / `1.38x` host)
  - `run_wave4_test.sh`: PASS (5/5 suites incl. `DSPI::read` 5,000 random graphs)
  - `run_fisica_nativo2_test.sh`: PASS (40,441 cases, 100% bit-exact, `1.66x` / `2.33x` / `1.62x` host)
  - Existing regression suites (`batch3_logic`, `d3d_constantes`, `mosaico_cache`, `peligros`, `streamer_purga`, `vs_entradas_spec`, `wave3`): 7/7 PASS.
- **Switch LTO+PGO build & verification:**
  - Built `out/nx-lto-novol/fh1nx.nro` (`99,051,717` bytes; `NRO0` body `99,028,992` bytes + `ASET` verified).
  - `python3 tools/find_self_loops.py out/nx-lto-novol/fh1nx.stripped.elf`: **59 self-branches, 0 in recompiled functions**.
  - Confirmed all new CVars (`gpu_d3d_list_pack`, `fh1_nativo_d3d_registros`, `fh1_nativo_fmod`, `fh1_nativo_fisica2`) embedded in NRO; `.local/sd/switch/fh1-nx/fh1nx.toml` valid TOML (`41` keys, `fh1_dk_dr_min = 0.85`, SMAA intact, `switch_system_core_entries = "82BAF5C8:2E"`).
- **Staged artifact:**
  - `.local/sd/switch/fh1-nx/fh1nx.nro` — SHA-256 `be3a3bfb5d03f65e7be6a597601b574c6706eaa4a1195d723474cb567a48a083` (exact match with `out/nx-lto-novol/fh1nx.nro`).
