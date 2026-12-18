# Optimization & Audit Plan — `veinte54` (2026-11-28)

## 0. Root Cause of "Zero Improvement" in Latest Playtest (`fh1nx_002.log`)

Before changing any code, the playtest artifacts were compared against the compiled output:

- **Staged on SD card** (`.local/sd/switch/fh1-nx/fh1nx.nro`): `99,104,965` bytes (`Nov 27 22:26`) — **`veinte52`**.
- **Built `veinte53`** (`out/nx-lto-novol/fh1nx.nro`): `99,121,349` bytes (`Nov 28 12:37`) — **never copied to `.local/sd/`**.
- Confirmed in `fh1nx_002.log`: still logged `packed: 373836 runs, 714 builds, 76800 draws, 111104620 words, 12782262 fallback ops` (absent `veinte53`'s `fast draws / cached inline shaders` format and float-constant-flood fix).

Accordingly, the next Switch test will combine **both `veinte53`** (float-constant flood fix, pre-decoded `DrawRecord`s, cached inline shaders, 4-way CRC32C, `hot_functions.ld` `.text.hot.*` & `readelf` fix) **and all `veinte54` items below**.

Also noted from `.local/sd/switch/fh1-nx/fh1nx.toml:240`: `pinyon_shift_fh1_env_map_rate = 1.0` overrides the `0.25` default (extra reflection cubemap passes/draws; left untouched in player config so user preference is respected, noted for testing).

---

## 1. Playtest Bottleneck Profile (`fh1nx_002.log` + `rex_profile.log`)

83 heavy intervals (`< 27.5 FPS`, avg `25.27 FPS`, handheld 460.8 MHz GPU / 1020 MHz CPU / 1331.2 MHz mem, total CPU `338.7% / 400%`):

| Thread | Avg CPU | Max CPU | Priority | Pref / Mask | Bottleneck Finding |
|---|---:|---:|---:|---|---|
| `Guest 8255AE10` (main) | **67.1%** | 86.8% | `0x2B` | `-1 / 0x7` (Cores 0–2) | **Preempts pinned `GPU Recorder` on Core 1!** |
| `GPU Recorder` | **61.9%** | 74.0% | `0x2C` | `1 / 0x2` (Core 1 only) | Blocked **1.6–1.9 ms/f** in `nwindowQueueBuffer` + `bqDequeueBuffer`; `RenderDk::Dibujar` `state` = 1.84 us/draw (22 `static const` `LDARB` guards/draw) |
| `GPU Commands` (decoder) | **50.1%** | 63.8% | `0x2C` | `0 / 0x5` (Cores 0, 2) | **`skip3 fast: 0 runs`** across **922,049** later-tile draws (>50% of DL runs!) |
| `Guest 825A6320` (render) | **48.2%** | 53.9% | `0x2E` | `-1 / 0xF` (Cores 0–3) | Overflows cleanly to Core 3 spare capacity |
| `Guest 82FB4AF8` (FMOD mix) | 22.8% | — | `0x2D` | `3 / 0x8` (Core 3) | Core 3 total ~47% busy (~53% spare) |
| `Guest 82BAF5C8` (FMOD aux) | 13.0% | — | `0x2F` | `3 / 0x8` (Core 3) | |
| `XMA Decoder` | 10.7% | — | `0x2B` | `3 / 0x8` (Core 3) | Calls `work_event_->Set()` even when worker is already awake |

Additional system observations:
- `svcSleepThread(yield)` spikes up to **551,521 yields/s** on polling loops, bouncing shared non-sharded atomic counters in `switch_perf.cpp` across all cores.
- Heap headroom at end of 45-min run: `~233 MB` free after image chunk 22 -> new static buffers must stay modest (`<= 16 MB`).

---

## 2. Selected `veinte54` Fixes & Optimizations

### Item 1 — `D3dListCompiler` Later-Tile `skip3_plan` (Fix `skip3 fast: 0 runs`)
- **Files:** `sdk-fh1nx/src/graphics/d3d_list_compiler.h`, `sdk-fh1nx/src/graphics/d3d_list_compiler.cpp`
- **Problem:** `D3dCensusSkippableRange(..., 3)` keeps `{0x0000..0x2010}`, `{0x2080..0x2090}`, `{0x21F9}`, `{0x2200..0x2210}` (`PA_SU_SC_MODE_CNTL`, `PA_CL_VTE_CNTL`, `RB_MODECONTROL`), `{0x2310..0x2330}`, and `{0x4800..0x4806}` (fetch 0). Because virtually every FH1 display list touches `PA_SU_SC_MODE_CNTL` (`0x2205`) or fetch 0 (`0x4800`), `skip3_pure_skippable` was `false` for 100% of lists (`0` runs vs `922,049` later-tile draws!). On Tile 1 & Tile 2, `D3dListExecute` paid a full-buffer CRC32C hash AND walked every op just to skip draws/constants.
- **Design:**
  - Replace `skip3_pure_skippable` with `skip3_eligible` + deduplicated `skip3_kept_regs` (`{uint32_t reg; uint32_t word_offset;}`).
  - A compiled list is `skip3_eligible` iff every op is:
    - non-predicated `kOpRegs` / `kOpRegsOne` touching no `< 0x2000` register, no `XE_GPU_REG_VGT_EVENT_INITIATOR` (`0x21F9`), no `XE_GPU_REG_RB_MODECONTROL` (`0x220B`), and no register `>= RegisterFile::kRegisterCount`;
    - non-predicated `kOpRegsMem` whose range is fully skippable under mode 3 (no external pointer dereference needed on skip3);
    - `kOpDraw` (skipped under mode 3);
    - `kOpShaderGuest` / `kOpShaderInline` (tracking final VS/PS op index);
    - `kOpPacket` with `PM4_NOP` only.
  - For any kept register in `kOpRegs`/`kOpRegsOne` (where `D3dCensusSkippableRange(reg, 1, 3)` is false), record only the **final** `(reg, word_offset)` across the list (since no draw/copy executes in between).
  - At runtime when `entry_skip_mode >= 3 && list.skip3_eligible && (RB_MODECONTROL & 7) != 6`:
    1. Validate `list.checks` only (zero full-buffer CRC32C hash!).
    2. For each kept reg, read live `Swap(words[word_offset])` and call `PacketWriteRegistersHost(reg, &val, 1)` (preserving exact side effects and shadow elision).
    3. Defer/apply final VS & PS shader loads in order and account tile/untile draw stats.
- **Safety:** Identical final register & shader state to full mode-3 op walk; rejects any list touching control/scratch (`< 0x2000`), events (`0x21F9`), `RB_MODECONTROL` (`0x220B`), bin packets, predicates, or non-NOP packets.

### Item 2 — Fix Core 1 Preemption (`Guest 8255AE10` vs Pinned `GPU Recorder`)
- **Files:** `sdk-fh1nx/src/system/xthread.cpp`, `FH1-nx/app/fh1_switch_defaults.toml`, `FH1-nx/.local/sd/switch/fh1-nx/fh1nx.toml`
- **Problem:** `Guest 8255AE10` (`prio 0x2B, mask 0x7`) can schedule onto Core 1 and preempt lower-priority `GPU Recorder` (`prio 0x2C, mask 0x2`), which cannot migrate off Core 1.
- **Design:** Extend `switch_guest_priority_entries` rule syntax in `xthread.cpp` with `:mask<hex>` and `:pref<0-3>` tokens (clamped to `RexSwitchProcessCoreMask()`, refusing Core 3 bit unless priority `> 0x2D` to protect audio/mixer). Set `switch_guest_priority_entries = "8255AE10:2B:mask5:pref2,825A6320:2E:all,82FB4AF8"` so:
  - Core 1 = dedicated `GPU Recorder` (`0x2C, mask 0x2`),
  - Core 2 (spill 0) = `Guest 8255AE10` (`0x2B, pref 2, mask 0x5`),
  - Core 0 (spill 2) = `GPU Commands` (`0x2C, pref 0, mask 0x5`),
  - Core 3 = audio + `Guest 825A6320` (`0x2E, mask 0xF`) overflow.

### Item 3 — Asynchronous Present (`switch_async_present`, Port 145 from `renut_nx_ultimate_base`)
- **Files:** `sdk-fh1nx/cmake/rexglue_switch.cmake`, `sdk-fh1nx/src/ui/switch_perf.cpp`, `FH1-nx/src/renderer/fh1_dk_nucleo.h`, `FH1-nx/src/renderer/fh1_dk_nucleo.cpp`
- **Problem:** `rex_profile.log` measured `nwindowQueueBuffer` (`1.0–1.1 ms/f`) + `bqDequeueBuffer` (`0.6–0.8 ms/f`) = **1.6–1.9 ms/frame** blocking `GPU Recorder` in synchronous compositor binder IPC. Verified via `nm` that `libdeko3d.a` calls both `nwindowQueueBuffer` and `nwindowDequeueBuffer`.
- **Design:** Wrap `nwindowDequeueBuffer` alongside `nwindowQueueBuffer`. With `switch_async_present = true` (default), a helper thread on Cores 0 & 2 (`prio 0x2C, mask 0x5, pref 2`) executes `__real_nwindowQueueBuffer` and immediately pre-dequeues the next buffer via `__real_nwindowDequeueBuffer`. `Presentacion::Destruir()` calls `RexSwitchPerfPresentQuiesce(ventana_)` after `EsperarInactiva()` and before `dkSwapchainDestroy` so dock/undock resize and exit cleanly cancel any pre-dequeued slot.

### Item 4 — Compiler & Linker Wins (`app/CMakeLists.txt`)
- **`-mno-outline-atomics`** (global compile & link options): Switch's Cortex-A57 lacks ARMv8.1 LSE; eliminates PLT/runtime-dispatch stubs on every atomic across `fh1nx_recomp`, `fh1nx`, and SDK libs with zero PGO CFG checksum impact.
- **PGO inliner params** under `FH1_PGO=use`: `--param=max-inline-insns-auto=64 --param=inline-unit-growth=12` (from `renut_nx_ultimate_base`).
- **`-fno-threadsafe-statics`** on single-threaded hot `RenderDk` TUs (`fh1_dk_dibujos.cpp`, `fh1_dk_destinos.cpp`, `fh1_dk_geometria.cpp`, `fh1_dk_texturas.cpp`, `fh1_dk_smaa.cpp`, `fh1_dk_copias.cpp`): eliminates **22+ `LDARB` atomic acquire-load guard checks per draw** in `RenderDk::Dibujar`. (Verified these TUs only run on the single recording thread; `fh1_dk_shaders.cpp` and `fh1_dk_nucleo.cpp` stay excluded because background shader compile / device locks are multi-threaded.)

### Item 5 — Per-Thread Small-Block C++ Allocator + Thread-Safe `_sbrk_r` (Ports 151/270/385 from `sleeping-dogs-nx`)
- **Files:** `FH1-nx/app/src/fh1_small_alloc.h`, `FH1-nx/app/src/fh1_small_alloc.cpp`, `FH1-nx/app/src/main.cpp`, `FH1-nx/app/CMakeLists.txt`
- **Design:**
  - Strong `_sbrk_r` under `__malloc_lock` fixes devkitA64/libsysbase's unlocked `sbrk` race (prevents spurious `std::bad_alloc`).
  - Lock-free per-thread slab/freelist front for `operator new`/`delete` `<= 512 B` (10 size classes, batch 32), compiled with `-fno-lto` so strong symbols reliably override libsysbase & libstdc++ under LTO.
  - Default `fh1_small_alloc_mb = 16` (modest 16 MB arena leaving ~217 MB Switch heap headroom; `0` disables). Enabled in `Fh1NxApp::OnPostSetup()`.

### Item 6 — SDK Threading Sync, Yield Backoff, XMA Idle-Wake & Perf Counter Sharding
- **Files:** `sdk-fh1nx/src/core/threading_posix.cpp`, `sdk-fh1nx/src/core/threading_switch.cpp`, `sdk-fh1nx/src/audio/xma_decoder.cpp`, `sdk-fh1nx/src/ui/switch_perf.cpp`
- **Changes:**
  - `thread_semaphore_wake_one = true` (Port 192): wake `min(release_count, waiters)` instead of thundering-herd `notify_all`.
  - `thread_mutant_release_lockfree = true` (Port 146): lock-free `Mutant::Release` when `cond_waiters_ == 0` with `__ATOMIC_SEQ_CST` count/waiter ordering.
  - `switch_yield_backoff = true` + `switch_yield_backoff_exempt` (Port 56 + Blur #60): after >16 yields within 20 us, sleep 100 us instead of burning a core on `svcSleepThread(0)` (fixes the **551,521 yields/s** spikes in `rex_profile.log`), while exempting frame-critical threads via `switch_yield_backoff_exempt` (default `"GPU Commands,GPU Recorder"`).
  - `audio_xma_kick_wake_idle_only = true` (`xma_decoder.cpp`): skip `work_event_->Set()` when the XMA worker is already awake and sweeping (with `seq_cst` worker-sleeping flag so zero wakes are lost).
  - **TLS-sharded `switch_perf.cpp` counters** (Port 150 / M-39): 8 cache-line-aligned shards indexed by `(armGetTls() >> 9) & 7` to eliminate cross-core cache-line bouncing on `svcSleepThread` / `nvGpuChannelKickoff` / `nwindowQueueBuffer`, plus `nvMapCreate` / `MapBufferEx` transient timeout retry (`switch_nv_map_retry_ms = 500`, Port 271).

### Item 7 — `RenderDk::Dibujar` Index-Buffer Deduplication
- **Files:** `FH1-nx/src/renderer/fh1_dk_render.h`, `FH1-nx/src/renderer/fh1_dk_dibujos.cpp`
- **Design:** Track `idx_dir` and `idx_fmt` in `RenderDk::Grabado` (`g_`), skipping redundant `dkCmdBufBindIdxBuffer` calls when consecutive indexed draws share the same GPU index buffer address and format (reset whenever `g_.valido == false` or `g_ = {}`).

---

## 3. Explicitly Deferred / Rejected (With Rationale)

| Candidate | Decision | Reason |
|---|---|---|
| CPU-cached `dkCmdBuf` command memory without Core 3 stage | **REJECTED** | Measured **slower** on Switch console in `renut_nx_ultimate_base` (`docs/off-by-default.md`); only wins with a dedicated Core 3 command stage. |
| 2 MB NRO `.text`/`.rodata` block remap (`switch_code_blocks.cpp`) | **DEFERRED** | Copies ~95 MB out of FH1's remaining ~233 MB heap; risky during 45-min sessions + MSAA/DR switches without first reclaiming image/texture headroom. |
| Codegen passes on `generated/*.cpp` (CG-13 `REX_FPCR_ONE_MODE`, `stack_forward.py`, `guest_cas.py`, `indirect_calls.py`, `vec_dcbz_zva.py`) | **DEFERRED to `veinte55`** | Modifies generated CFG checksums, invalidating current PGO `.gcda` profiles; user requested leaving out fresh PGO for now. |
| `banjo_xma_frame_cache` (16–24 MB) | **DEFERRED** | Core 3 is only ~47% busy (`XMA Decoder` 10.7%); spending 16–24 MB Switch heap + FFmpeg catch-up complexity on a non-bottleneck core has low ROI right now. |
| SDK OBJECT LTO on `rexcore`/`rexruntime`/`rexaudio`/`rexfilesystem` | **DEFERRED** | `rexruntime` is linked with `--whole-archive` and shares non-LTO `.gcda` objects with PGO; verify cleanly in a dedicated build pass so we don't risk symbol/wrap breakage in `veinte54`. |

---

## 4. Audit Log (Bugs Caught & Fixed During Item-by-Item Review)

1. **Item 1 (`d3d_list_compiler.cpp`):** Guarded 3-word `PM4_NOP` packets against `kMarkerMagic` / `kReplaceMagic` so D3D marker packets are never swallowed by `skip3_pure_skippable`. Verified `PM4_IM_LOAD` / `PM4_IM_LOAD_IMMEDIATE` already add both address/type and dword-count words to `list.checks`.
2. **Item 2 (`xthread.cpp`):** Caught that `custom_mask_applied` was omitted from `if (on_system_core || widened_explicit || custom_mask_applied) t_guest_kind = 0;` — without that fix, a later `ApplyGuestCoreLayoutAtWait` layout broadcast could overwrite `8255AE10`'s `mask5:pref2` back onto Core 1. Fixed.
3. **Item 3 (`switch_perf.cpp`):** Caught two issues during audit:
   - `nwindowSetSwapInterval` was called on the caller thread before waiting for `AsyncPresentMain`, which could race with `__real_nwindowDequeueBuffer(nw, ...)` on swap-interval change. Moved into `AsyncPresentMain` (and sync fallback) so all `NWindow` mutations are strictly serialized.
   - Guarded `AsyncPresentOn()` lazy initialization with `a.mutex`, named the helper thread `"AsyncPresent"` via `RexSwitchPerfSetThreadName`, and added its forward declaration inside `extern "C"`.
4. **Item 4 (`app/CMakeLists.txt`):** Audited every `static` local across the 5 `-fno-threadsafe-statics` renderer TUs (`fh1_dk_dibujos.cpp`, `fh1_dk_destinos.cpp`, `fh1_dk_geometria.cpp`, `fh1_dk_texturas.cpp`, `fh1_dk_smaa.cpp`) — 28+ `static const` CVAR caches in `fh1_dk_dibujos.cpp` alone, all strictly on the single `GPU Recorder` thread (~90,000 `ldarb` barriers/frame removed).
5. **Item 5 (`fh1_small_alloc.cpp`):** Made `Global& G()` an immortal placement-new singleton (preventing `thread_local Cache::~Cache()` from locking a destroyed mutex at exit), upgraded `SmallDelete` `g_begin` load to `memory_order_acquire`, added wraparound/underflow guards in `_sbrk_r`, and compiled with `-fno-lto` so strong `_sbrk_r` and `operator new`/`delete` win over `libsysbase.a`/`libstdc++.a` under LTO.
6. **Item 6 (`threading_posix.cpp`):** Used `std::atomic<std::thread::id> owner_` and wrote `owner_` before incrementing `count_` in `Mutant::post_execution()`, eliminating any theoretical data race on non-owner `Release()`. Hooked `t_yield_backoff_exempt` in both `PosixCondition<Thread>::set_name` and `set_current_thread_name` so host threads (`GPU Recorder`, `GPU Commands`) are reliably exempt.
7. **Item 7 (`fh1_dk_dibujos.cpp`):** Caught that `g_.valido = true` is set at line 3168 *before* index binding at line 3325, so index-buffer dedupe keys directly off `g_.idx_dir` / `g_.idx_fmt` (reset to `{0, UINT32_MAX}` in both `OlvidarEstado()` and `EmitirCieloPendiente()`).

