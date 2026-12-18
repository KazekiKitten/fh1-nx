# Roadmap to Locked 30.0 FPS — `veinte48+` (Post-Waves 1–4 Full-Stack CPU Plan)

**Target:** Locked, smooth **30.0 FPS (`<= 33.33 ms/frame`)** in Forza Horizon 1 (`FH1-nx` + `sdk-fh1nx`) on Nintendo Switch at stock handheld clocks (**CPU 1020.0 MHz**, **GPU 460.8 MHz**, **RAM 1331.2 MHz**), including heavy **3,500–3,800+ draw** races.

**Hard Constraints:**
1. **Zero picture-quality compromise** (native geometry, lighting, shadows, post-FX, SMAA, and clean frame pacing preserved).
2. **Hold fresh PGO strictly for LAST** (Phase 6) — every codegen, native-hook, or hot-function edit invalidates instrumented PGO branch profiles, so all code and post-codegen passes must land and stabilize first.
3. **Bit-exact / host-tested safety** for every decoder, display-list, and native guest replacement before console runs.
4. **No code changes in this document** — this is the execution blueprint and verification gate specification.

---

## 1. Executive Diagnosis: Why Waves 1–4 Did Not Move FPS

Waves 1–4 succeeded on the GPU and Recorder side:
- **GPU frame time** dropped into **`24.9–30.0 ms`** across every draw bucket up to `3,790` draws (`12.3–20.3 ms` GPU idle per frame).
- **GPU Recorder (`RenderDk`)** dropped to **`6.04–7.43 us/draw`** (`12.4–23.0 ms/frame`, peaking at `28.0 ms` at `3,790` draws).
- **Background shader compiler (`uam`)** dropped to **`0.0%` CPU** (0 mid-race compiles with the precompiled `dksh` cache).

Yet on-device FPS stayed at **20.0–26.9 FPS (`37.2–50.2 ms/frame`)**. The logs (`/home/kaze/Port/logs/logs/fh1nx_001.log` and `/home/kaze/Port/logs/logs/rex/rex_profile.log`) prove conclusively that FH1 is **100% 4-core CPU-capacity and pipeline-serialization bound**.

### 1.1 Baseline Telemetry by Draw Bucket (174 Gameplay Windows, Stock Handheld Clocks)

| Draw Bucket | Windows | Mean FPS | Frame Time (`mean / p50 / p95`) | GPU Busy (Idle) | Decoder (`GPU Commands`) | Recorder (`GPU Recorder`) | `us/draw` |
|---|---:|---:|---:|---:|---:|---:|---:|
| `800–1,499` | 42 | **26.9** | `37.2 / 36.0 / 45.4 ms` | `24.9 ms` (`12.3`) | `13.7 ms` | `12.4 ms` | `7.43` |
| `1,500–1,999` | 58 | **25.4** | `39.4 / 38.6 / 50.4 ms` | `25.8 ms` (`13.2`) | `19.1 ms` | `16.1 ms` | `7.08` |
| `2,000–2,499` | 41 | **23.5** | `42.5 / 41.6 / 53.8 ms` | `26.6 ms` (`15.8`) | `22.4 ms` | `19.3 ms` | `6.98` |
| `2,500–3,499` | 31 | **22.8** | `43.9 / 43.6 / 56.7 ms` | `28.3 ms` (`15.8`) | `27.8 ms` | `23.0 ms` | `6.60` |
| `3,500+` (max `3,790`) | 2 | **20.0** | `50.2 / 49.0 / 63.1 ms` | `30.0 ms` (`20.3`) | **`35.4 ms`** | `28.0 ms` | `6.04` |

### 1.2 Two Smoking Guns Proving GPU Is Not Limiting FPS

1. **DR = 50% (`640x360`, `19:18:30`):** GPU busy plummeted to **`17.81 ms`** (`idle 24.93 ms`), Decoder spent `26.0 ms/frame` waiting on an empty ring, Recorder spent `26.9 ms/frame` waiting on an empty queue, fence wait was **`0.00 ms`**, yet frame time stayed **`42.9–49.7 ms` (20.1–23.3 FPS)**.
2. **Stationary vs. Active Driving 30 Seconds Apart (Native 720p, AA OFF, ~2,130 draws):**
   - `19:23:41` (stationary, 3 textures created): **29.9 FPS** (`33.4 ms`, limiter waited `12.6 ms`, `step_to_swap = 68.2 ms`), GPU **`29.97 ms`** (`idle 3.47 ms`).
   - `19:24:11` (active driving, 348 textures / 9 MB streamed): **21.5 FPS** (`46.6 ms`, limiter `0.0 ms`, `step_to_swap = 85.5 ms`), GPU **`28.20 ms`** (`1.8 ms` *faster*, `idle 18.32 ms`).

### 1.3 The Hard 4-Core CPU Budget Math

The Switch exposes **4 ARM Cortex-A57 cores** at `1020 MHz`:
- **Theoretical 30 FPS ceiling:** `4 cores * 33.33 ms = 133.3 CPU-ms/frame`.
- **Horizon OS tax** (`nvservices`, `audout`, display, kernel): `~13–18 CPU-ms/frame`.
- **Usable FH1 process ceiling at 30.0 FPS:** **`~115–120 CPU-ms/frame`**.
- **Measured FH1 CPU demand (slow driving windows `<= 24.5 FPS`, median `23.5 FPS = 42.6 ms`):**
  - **Typical heavy driving:** **`145.7 CPU-ms/frame`** (`342%` of `400%`).
  - **Worst 3,500+ draw race:** **`164.2 CPU-ms/frame`** (`358%` of `400%` at `21.8 FPS`).

**And a second lock enforces the frame time:** with `lead = 2` frames in flight (`step_gate`), `frame_ms ≈ step_to_swap_ms / 2`. Right now:
- `Main (22.9) + Game Render (20.6) + Decoder (22.9) + Recorder (20.1) = 86.5 ms ≈ measured step_to_swap_ms (85.5 ms)`.
- Because total CPU demand (`146–164 ms`) exceeds the 4-core ceiling (`115–120 ms`), **Core 3 is 98–99% full** (FMOD + XMA + spilled `0xF` workers) and **Cores 0–2 are 100% saturated**. `Guest 825A6320` (Game Render, priority `0x2D` — lowest of the big 4) gets preempted on Cores 0–2 and sleeps `22.0%` in `SleepIdle`, serializing the pipeline and pushing `step_to_swap_ms` to `73.5–94.8 ms` (`-> 36.8–47.4 ms/frame`).

**Therefore, hitting locked 30.0 FPS requires BOTH:**
1. **Cut total CPU demand by `35–48 CPU-ms/frame`** (from `146–164` down to **`<= 112 CPU-ms/frame`** in heavy races).
2. **Cut critical-path `step_to_swap_ms`** from `73.5–94.8 ms` down to **`<= 62.0 ms`** (`<= 31.0 ms/frame` at `lead = 2`, leaving `>= 2.3 ms` headroom before the `33.33 ms` vsync deadline).

---

## 2. Per-Thread Baseline vs. 30 FPS Target Budget

All baseline CPU-ms/frame figures are from the symbolized `rex_profile.log` slow-driving corpus (`159` gameplay windows, `6,290` guest stack samples + `2,422` GPU cmd/rec samples, `out/nx-lto-novol/fh1nx`):

| Thread | Affinity / Prio | Baseline (2.2k draws) | Baseline (3.7k draws) | Target (Heavy Race) | Delta Needed | Primary Owners (Phases) |
|---|---|---:|---:|---:|---:|---|
| `GPU Commands` (Decoder) | `0x5` / `0x2C` | `22.9 ms` | **`35.4 ms`** | **`<= 15.0 ms`** | `-8 to -20 ms` | Phase 1 (Tile-0 compiled DL + `CacheMosaico` 2.0 + fast path) |
| `Guest 8255AE10` (Main Sim/AI) | `0x7` / `0x2B` | `22.9 ms` | `23.5 ms` | **`<= 18.0 ms`** | `-5 ms` | Phase 2B (physics), Phase 5 (post-codegen), Phase 6 (PGO) |
| `Guest 825A6320` (Game Render) | `0x7` / `0x2D` | `20.6 ms` | `23.0 ms` | **`<= 14.0 ms`** | `-6.5 to -9 ms` | Phase 3A (D3D9 native/bypass), Phase 5, Phase 6 |
| `GPU Recorder` (`RenderDk`) | `0x2` / `0x2C` | `20.1 ms` | `28.0 ms` | **`<= 17.0 ms`** | `-3 to -11 ms` | Phase 3B (`<= 5.0 us/draw`), Phase 1C (zero-copy reg run) |
| `Guest 82FB4AF8` (FMOD Mixer) | `0x8` / `0x2D` | `12.7 ms` | `12.7 ms` | **`<= 7.5 ms`** | `-5.2 ms` | Phase 2A (`dsp_grafo` opt + native FMOD codecs/mix) |
| `Guest 82E4B478` (Asset Streamer) | `0xF` / `0x3B` | `8.9 ms` | `9.5 ms` | **`<= 6.0 ms`** | `-3.0 ms` | Phase 2B (`sub_82E47EA0` native + LZX tune), Phase 5 |
| `Guest 82C0C8C8` (Physics/Jobs x11) | `0xF` / `0x3B` | `7.5 ms` | `10.5 ms` | **`<= 6.5 ms`** | `-1 to -4 ms` | Phase 2B (physics + `sub_823E6F88`), Phase 5, Phase 6 |
| `Guest 82BAF5C8` (World/FMOD Audio) | `0xF` / `0x3B` | `7.3 ms` | `7.5 ms` | **`<= 5.5 ms`** | `-1.8 ms` | Phase 2A (FMOD opt + test Core 3 placement), Phase 5 |
| `XMA Decoder` | `0x8` / `0x2B` | `5.8 ms` | `5.8 ms` | **`<= 5.5 ms`** | `-0.3 ms` | Already native; keep on Core 3 (`0x2B`) |
| Presenter + Profiler + Other Guests | `0xF` / var | `17.0 ms` | `17.0 ms` | **`<= 12.0 ms`** | `-5.0 ms` | Phase 4 (clean release config: no stack sampler / SD log) |
| **Total Process CPU-ms / frame** | **4 cores** | **`145.7 ms`** | **`164.2 ms`** | **`<= 107.0 ms`** | **`-39 to -57 ms`** | **Comfortably under `115–120 ms` 4-core ceiling** |
| **Critical Path (`step_to_swap_ms`)** | `lead = 2` | **`85.5 ms`** | **`94.8 ms`** | **`<= 62.0 ms`** | **`-23 to -33 ms`** | **Unlocks locked `30.0 FPS` (`<= 33.33 ms/frame`)** |

---

## 3. Phased Execution Roadmap (Strictly Ordered — PGO Last)

```mermaid
flowchart LR
    P1["Phase 1: Decoder Overhaul\n(-10 to -16 ms)"] --> P2["Phase 2: Native Hotspots\n(Core 3 Audio + Streamer + Physics)\n(-12 to -18 ms)"]
    P2 --> P3["Phase 3: Game Render D3D9\n+ Recorder <= 5 us/draw\n(-8 to -14 ms)"]
    P3 --> P4["Phase 4: Wave 1-4 Fixes\n+ Scheduling & Config Clean\n(-3 to -6 ms + GPU margin)"]
    P4 --> P5["Phase 5: Post-Codegen Passes\n(Single Regen Before PGO)\n(-5 to -8 ms)"]
    P5 --> P6["Phase 6 (LAST): Fresh PGO\n+ Hot Layout + Final LTO\n(-5 to -10 ms)"]
```

---

### Phase 1 — Decoder Surgical Overhaul (`-10 to -16 CPU-ms/frame` at 2.5k–3.8k draws)

**Why First:** In heavy 3,500+ draw races, `GPU Commands` alone hits **`35.4 ms/frame`** — exceeding the entire `33.33 ms` 30 FPS budget on a single thread. It is also pure C++ host code (`sdk-fh1nx` + `FH1-nx` renderer) with zero guest codegen churn.

#### Profile Breakdown of `GPU Commands` (`1,292` samples)
- `PacketWriteRegistersFromMemFast` / `FromMem`: **`33.0%`** (`sdk-fh1nx/src/graphics/command_processor.cpp:1511`)
- `ExecuteIndirectBuffer`: **`18.0%`** (`sdk-fh1nx/src/graphics/command_processor.cpp:2348`)
- `ExecutePacketType0` (`5.0%`) + `ExecutePacketType3` (`4.6%`): **`9.6%`** (caused solely by `decode_timing_` turning off `linear_unified_eligible` for 1 s of every 10 s!)
- `HuellaLineaMosaico` + `HuellaCompletaMosaico`: **`8.7%`** (`src/renderer/fh1_dk_graphics.cpp:1051-1167`, `later-tile time = 4.18 ms` med / `6.20 ms` max)
- `RecordRegisterRun`: **`6.8%`** (`sdk-fh1nx/src/graphics/command_processor.cpp:1602`)
- `WriteRegisterRangeFromRing` (`3.8%`), `memcpy` (`2.7%`), `IdentificarShader` (`2.2%`, `src/renderer/fh1_dk_graphics.cpp:759`)

#### Deliverables

1. **1A. Tile-0 Compiled Display-List Replay (`gpu_record_thread`-Native, CRC32C-Guarded — NO Page Watch)**
   - **Files:** `sdk-fh1nx/src/graphics/d3d_list_compiler.cpp`, `sdk-fh1nx/src/graphics/command_processor.cpp`, `src/renderer/fh1_dk_graphics.cpp`
   - **Insight:** `CacheMosaico` already proved **64–77%** of FH1's geometry IBs are immutable across frames (`15.4M` replays, `9.97B` dwords skipped, `0` refusals, `99.3%` unchanged). `d3d_list_compiler.cpp` (`DL-2.1`) already parses IBs into compiled ops, but was shelved because (a) its page-watch (`gpu_d3d_list_watch`) corrupted guest memory and (b) `gpu_d3d_list_host_regs` explicitly states *"Not with `gpu_record_thread`"*.
   - **Design:**
     - Never enable page-watch (`gpu_d3d_list_watch = 0`).
     - Key compiled Tile-0 IBs by `(ib_ptr, ib_size)` in a fixed-size flat hash table (same style as `CacheMosaico`).
     - On 2nd execution of a Tile-0 IB, compile its PM4 packets once into a flat host-order op stream:
       - `OpHostRegRun`: pre-byte-swapped `uint32_t[]` values + register base + count + precomputed register-class flags (`tiene_const`, `tiene_estado`, `tiene_tex`, `tiene_vtx`), with redundant intra-list duplicate writes pruned.
       - `OpShaderBind`: pre-resolved `IdentificarShader` handle/index (bypassing per-run shader header hashing).
       - `OpDraw`: pre-parsed `DrawIndexType` / primitive / index-count / base-vertex payload.
       - `OpGenericFallback`: bail to normal PM4 decode for any exotic packet (`PM4_MEM_WRITE`, `PM4_EVENT_WRITE_EXT`, etc.).
     - Validate on every Tile-0 replay using a **single-pass ARM64 `__crc32cd` full-buffer hash** (or header+payload CRC32C) — guaranteed 100% memory-safe and ~10x faster than parsing, byte-swapping, and branching on 50,000+ type-0 packets!
     - Emit compiled ops directly into `record_batch_` (copying pre-swapped host words straight into `record_batch_->words` + shadow registers in one tight NEON `memcpy`, skipping `PacketWriteRegistersFromMemFast` + `ExecuteIndirectBuffer` + `IdentificarShader`).
   - **Mandatory Verification:** Run built-in `verify` mode (`gpu_d3d_list_compile = 1`) on host/console comparing every register, shader bind, and draw count against full PM4 decode (`0` mismatches required before enabling `= 2`).
   - **Expected Savings:** **`-8 to -13 ms/frame`** on `GPU Commands` in 2.5k–3.8k draw races.

2. **1B. `CacheMosaico` 2.0 (Slash `later-tile` from `4.2–6.2 ms` to `< 1.2 ms`)**
   - **File:** `src/renderer/fh1_dk_graphics.cpp:1051-1287`
   - **Findings:**
     - `HuellaLineaMosaico` runs **two** CRC instructions (`__crc32cd` + `__crc32d`) plus a 64-bit multiply fold on every 64-byte line. A single hardware CRC32C chain (`__crc32cd` across the 8 `uint64_t` lanes, optionally seeded with `size ^ base`) has full 32-bit collision resistance for memory-change detection at half the ALU cycles.
     - All buffers `<= 512 B` set `b.muestreado = false` and execute full `HuellaCompletaMosaico` on every single tile replay; buffers `> 512 B` still trigger full `HuellaCompletaMosaico` every 32nd check (`& 31`).
   - **Changes:**
     - Simplify `HuellaLineaMosaico` to single-chain `__crc32cd` (with optional 2-way interleaved accumulators `h0`, `h1` to hide the 2-cycle CRC latency on Cortex-A57).
     - Raise the periodic full-recheck cadence from `32 -> 64` (or `128` after `N` consecutive clean hits) and fast-path small `<= 512 B` buffers with inline unrolled `__crc32cd` without loop/call overhead.
   - **Expected Savings:** **`-2.5 to -4.0 ms/frame`** on `GPU Commands`.

3. **1C. Eliminate `decode_timing_` Slow-Path Penalty & Double Register Copies**
   - **File:** `sdk-fh1nx/src/graphics/command_processor.cpp` (`ExecuteIndirectBuffer`, `PacketWriteRegistersFromMemFast`, `RecordRegisterRun`)
   - **Changes:**
     - Stop forcing `linear_unified_eligible = false` during the 1-second-in-10 `decode_timing_` sampling window in normal runs (eliminates **`9.6%`** of Decoder CPU currently wasted in `ExecutePacketType0`/`ExecutePacketType3`).
     - In `RecordRegisterRun` + `PacketWriteRegistersFromMemFast`, fuse byte-swap directly into the `record_batch_->words` destination buffer when `record_batch_` is active, avoiding writing to `register_file` and then `memcpy`-ing a second time (also cuts redundant writes before Phase 3B removes the Recorder-side copy).
   - **Expected Savings:** **`-1.5 to -2.5 ms/frame`** on `GPU Commands`.

---

### Phase 2 — High-ROI Native Guest Replacements (`-12 to -18 CPU-ms/frame` across 5 threads)

**Why Second:** Pure C++ native hooks in `FH1-nx/app/src/` and `app/pinyon/src/guest_native/` do not require regenerating `generated/` (only touching hook tables if adding new hooks, or zero regen when optimizing existing native hooks). Every function below was selected from the symbolized `rex_profile.log` hot-list and can be **bit-exact verified against the translated PPC function on host** before shipping.

#### 2A. Core 3 Audio Turbo (`-5 to -7 CPU-ms/frame` — Unblocks Core 3 for `0xF` Workers!)

Core 3 is currently 98–99% full (`FMOD Mixer 12.7 ms` + `XMA Decoder 5.8 ms` + spilled `0xF` workers). Every millisecond saved on Core 3 immediately gives Cores 0–2 breathing room by absorbing `0xF` worker overflow (`82E4B478`, `82C0C8C8`, `82BAF5C8`).

1. **Optimize `fh1::dsp_grafo::DspReadRec` (`20.8%` of FMOD Mixer = `3.07%` of ALL guest CPU!)**
   - **File:** `app/src/fh1_dsp_grafo_nativo.h:71-72, 254-271`
   - **Root Cause:** Walks hundreds of inactive DSP nodes every 16 ms (`node -> conn -> inp`), executes an `Hp()` range-check branch (`addr >= 0xE0000000`) on every single `L32`/`E32`, does no `__builtin_prefetch` on linked `conn`/`inp` pointers, and unconditionally dirties `inp + 280` (`E32(base, inp + 280, tick)`) even on inactive nodes whose tick/state doesn't need dirtying.
   - **Changes:**
     - Fast-path `base + addr` loads/stores (guest heap DSP nodes live well below `0xE0000000`; validate once per node pointer or assert in debug, eliminating per-field `Hp()` branching).
     - Add `__builtin_prefetch` for `next_conn` and `inp` 1–2 iterations ahead in the connection walk.
     - Audit `inp + 280` write: skip redundant write-dirtying of cache lines when `L32(inp + 280) == tick` (avoids dirtying hundreds of cache lines on Core 3 every mix block!).
   - **Expected Savings:** **`-1.5 to -2.5 ms/frame`** on Core 3.

2. **Native FMOD Leaf DSP / Codec Hotspots (`47.1%` of Mixer is still translated PPC!)**
   - **`sub_8301CC08`** (`7.7%` of FMOD Mixer, 6,593 generated lines, **0 calls** — pure leaf bitstream decoder)
   - **`sub_82FAE0B8`** (`6.2%` of FMOD Mixer, 3,387 generated lines — channel matrix mix loop, ideal for NEON `vfmaq_f32`)
   - **`sub_8302A1B8`** (`5.4%` of FMOD Mixer, 2,661 generated lines, **0 calls** — pure leaf MPEG synthesis filterbank, ideal for NEON)
   - Follow-ups if still hot: `sub_82FCEAB0` (`3.0%`), `sub_82FC9120` (`2.7%`).
   - **Verification:** Capture real input/output buffers from a short gameplay session on PC/host and assert bit-exact (or `<= 1 ULP` for float mix) parity against the translated PPC reference.
   - **Expected Savings:** **`-3.0 to -4.0 ms/frame`** on Core 3.

3. **Test Moving `Guest 82BAF5C8` (World/FMOD Audio, `7.3 ms/frame`) to Core 3**
   - **Rationale:** `49.3%` of `82BAF5C8` is FMOD/XAudio2 (`sub_82FABDC8` 5.0%, `sub_82F85840` 4.6%, `sub_82BC6120` 4.5%, `sub_82F77608` 2.7%, `sub_82F736E0` 2.7%), and it currently runs on `mask 0xF` stealing Cores 0–2.
   - **Condition:** Only AFTER 2A.1 + 2A.2 drop `FMOD Mixer + XMA` from `18.5 ms` down to **`<= 13.0 ms`** (`<= 39%` of Core 3 at 30 FPS). Then pin `82BAF5C8` to Core 3 (`mask 0x8`) at priority `0x2E` (strictly below `XMA 0x2B` and `Mixer 0x2D`) and verify `audio: 0` underruns.

#### 2B. Asset Streamer & Physics/Job Worker Native Hotspots (`-6 to -10 CPU-ms/frame`)

1. **Native `sub_82E47EA0` (`14.4%` of `Guest 82E4B478` = `~1.3 ms/frame`)**
   - **Source:** `generated/default/pinyon_shift_recomp.49.cpp:29247-29373` (only **127 lines**!)
   - **What it does:** Doubly-linked list purge walk (`while (node != head) { if ((obj->b40==4 && obj->b41==4) || obj->b40==6) unlink + free; }`). Currently suffers `REX_LOOP_BARRIER()` on every single node plus unprefetched pointer chasing across guest RAM.
   - **Fix:** Clean ~40-line native hook with `__builtin_prefetch(base + next_node)` and direct `uint32_t` loads (calling guest free only on matching nodes).
   - **Expected Savings:** **`-1.0 to -1.2 ms/frame`** (and reduces `82E4B478` contention spikes during active driving like `19:24:11`).

2. **Tune Native LZX Decoder (`19.2%` of `Guest 82E4B478` = `~1.7 ms/frame`)**
   - **File:** `app/pinyon/src/guest_native/lzx_decoder.cpp:61, 215`
   - **Audit targets:** Branchless Huffman bit-buffer refill (`uint64_t` bit reservoir instead of 32-bit refill), fast 8-byte/16-byte overlapping match copy when `offset >= 8` (instead of byte-by-byte loop), and table sizing for L1 cache residency.
   - **Expected Savings:** **`-0.7 to -1.2 ms/frame`** during active world streaming.

3. **Physics & Vehicle Job Hotspots (`54.6%` of `Guest 82C0C8C8` + `22.2%` of Main `8255AE10`)**
   - Existing native physics (`app/src/fh1_fisica_nativo.cpp`) covers only 7 functions (`82D21DB0`, `82D2B168`, `82D2F070`, `82D1D4E8`, `82D2EC70`, `82D123D0`, `82D145B8`).
   - Next highest-ROI untouched physics/job functions (all show up on `82C0C8C8` AND several on `8255AE10`):
     - **`sub_82D04C00`** (`4.9%` of workers — only **95 lines**, 4 calls! Quickest win.)
     - **`sub_82D2D730`** (`4.2%` of workers + `1.4%` of Main = dual-thread win, 1,236 lines)
     - **`sub_82D2F348`** (`5.3%` of workers, 1,517 lines, 3 calls)
     - **`sub_82D36DF8`** (`3.8%` of workers), **`sub_82D2BD90`** (`2.5%`), **`sub_82D210F8`** (`2.1%`), **`sub_82D2B540`** (`2.1%`)
     - **`sub_823E6F88`** (**`8.1%`** of `82C0C8C8` alone — 2,864 lines D3D9/VMX job worker; inspect first to see if it's vertex skinning, texture swizzle, or display-list build!).
   - **Verification:** Add each to the existing host physics equivalence test suite (bit-exact or tight float tolerance against PPC).
   - **Expected Savings:** **`-3.5 to -6.5 ms/frame`** combined across `82C0C8C8` and `8255AE10` (plus slashing worker peak spikes from `103.7%` down to `< 55%`).

---

### Phase 3 — Game Render Thread (`825A6320`) & Recorder (`RenderDk`) Trims (`-8 to -14 CPU-ms/frame`)

**Why Third:** `Guest 825A6320` (`20.6–23.0 ms/frame`) and `GPU Recorder` (`20.1–28.0 ms/frame`) are the two remaining heavy stages on the critical `step_to_swap_ms` chain.

#### 3A. Game Render Thread (`825A6320`): Cut Xbox 360 `d3d9.lib` Overhead (`67.5%` = `~13.9 ms/frame`!)

**Key Discovery:** Two-thirds of `Guest 825A6320` is spent inside Microsoft's Xbox 360 `d3d9.lib` (`0x823E0000–0x82465FFF`) serializing D3D state/constants/draws into PM4 ring packets — only for `GPU Commands` to immediately deserialize them! Meanwhile, `pinyon_shift_d3d_draw = 2` (`scope = 1`) currently bypasses only **3.1–4.3%** of draws (`75–85` HUD draws out of `2,400`).

- **Top `825A6320` hotspots:**
  - `sub_82413240` (`3.0%`, 56-line virtual-call wrapper)
  - `sub_824365B0` (`2.5%`, 1,721 lines — D3D draw/state submit)
  - `sub_824400B0` (`2.0%`, 1,869 lines)
  - `sub_824168B0` (`1.7%`), `sub_82439B70` (`1.7%`), `sub_82450160` (`1.7%`), `sub_82417BC0` (`1.6%`), `sub_8243D340` (`1.5%`), `sub_82416A00` (`1.2%`), `sub_82417418` (`1.0%`), `sub_824386A0` (`1.0%`).
- **Action Plan (Two Complementary Paths):**
  1. **Native D3D9 Ring-Emission Hooks (like `nfsmw_d3d_registros_nativo.cpp` referenced in `docs/big-build-plan.md`):**
     - Disassemble/inspect the top 6 `d3d9.lib` functions (`sub_82413240`, `sub_824365B0`, `sub_824400B0`, `sub_824168B0`, `sub_82439B70`, `sub_82450160`) to identify `SetVertexShaderConstantF`, `SetPixelShaderConstantF`, `SetTexture`, `SetStreamSource`, `SetRenderState`, and `DrawIndexedVertices` ring-write paths.
     - Replace the hottest constant/state ring writers with tight native C++ loops using NEON `vrev32q_u8` + direct ring-pointer writes (matching Xbox 360 PM4 bytes bit-for-bit so the Decoder sees identical packets!).
  2. **Expand `pinyon_shift_d3d_draw` (`DL-1.2`) Scope Beyond HUD Draws:**
     - Audit why `scope = 1` skips 96% of draws and whether scene draws (or non-display-list dynamic draws) can safely use direct draw submission without breaking predicates/binning.
- **Expected Savings:** **`-4.5 to -8.0 ms/frame`** directly off `Guest 825A6320` (which directly cuts `step_to_swap_ms` ms-for-ms!).

#### 3B. GPU Recorder (`RenderDk`): From `7.00 us/draw` to `<= 5.0 us/draw` (`-4 to -7 ms/frame` at 2.5k–3.8k draws)

Current per-draw breakdown (`7.00 us/draw` total):
`state 1.81 us` + `const 1.57 us` + `tex 1.35 us` + `vtx 1.12 us` + `setup 1.08 us` + `idx 0.07 us`.

Hot Recorder functions (`1,130` samples):
- `RenderDk::Dibujar`: **`24.1%`** (`src/renderer/fh1_dk_dibujos.cpp:2023, 2092`)
- `AlmacenGeometria::Buscar` + `HuellaCrc32Par`: **`6.8%`** (`src/renderer/fh1_dk_geometria.h:137`)
- `memcpy`: **`6.5%`**
- `ExecuteRecordRegisterRun`: **`6.2%`** (`src/renderer/fh1_dk_graphics.cpp:587`)
- `ExecuteRecordBatch` + `ExecuteDrawRecord`: **`3.1%`**
- `HuellaBytesRapida`: **`2.4%`** (`src/renderer/fh1_nativo_xenos.h:150`)
- `EmpujarSucias` (`2.3%`, `fh1_dk_dibujos.cpp:499`) + `EmpujarDiferencias` (`2.0%`, `fh1_dk_dibujos.cpp:368`)
- `armDCacheFlush_L0`: **`1.4%`**

**Action Plan:**
1. **Zero-Copy Register Runs for Compiled Display Lists (`ExecuteRecordRegisterRun`, `6.2%` + `memcpy`, `6.5%`):**
   - For Phase 1A compiled display lists, pass a pointer to the immutable compiled `OpHostRegRun` block (or bulk-copy with precomputed dirty bitmask) instead of per-register `Tocar()` loops and double `memcpy`.
2. **Optimize `AlmacenGeometria::Buscar` & `HuellaCrc32Par` (`6.8%` + `2.4%`):**
   - Audit why geometry hash lookups still consume `9.2%` of Recorder: check if vertex/index buffers from static display lists are being re-hashed every draw instead of cached by `(guest_addr, size, frame_gen)` with quick-check or single-pass `__crc32cd`.
3. **Audit `armDCacheFlush_L0` (`1.4%`):**
   - Identify every call site triggering explicit CPU data-cache flushes on the Recorder thread; ensure persistent UBO/command rings use coherent/write-combined memory or coalesce flushes once per submit rather than per-draw/per-upload.
4. **Slim `RenderDk::Dibujar` Hot Path (`state 1.81 + const 1.57 + tex 1.35 + vtx 1.12 us/draw`):**
   - Split cold/rare state changes (stencil, MSAA, clip planes, alpha-to-coverage) behind a single coarse dirty bitmask (`estado_raro_sucio_`), keeping the common-case draw loop small enough to stay hot in Cortex-A57's 48 KB I-cache.
   - Replace per-slot constant diffing (`EmpujarDiferencias`) with 64-byte NEON `vceqq_u32` block comparisons when uploading large VS/PS constant ranges.
- **Expected Savings:** **`-4.0 to -7.0 ms/frame`** on `GPU Recorder` (`7.0 -> <= 5.0 us/draw`).

---

### Phase 4 — Wave 1–4 Bug Fixes, Pipeline Scheduling & Benchmark Config Cleanup (`-3 to -6 ms` CPU + GPU Headroom)

**Why Fourth:** Cleans up three specific regressions/misses caught in the Waves 1–4 log audit, strips profiler overhead from shipping/benchmark runs, and re-tunes thread priorities *after* total CPU drops under the 4-core ceiling.

1. **Fix `1.00x` Transfer Barrier Doubling (`18.6 -> 35.5/frame` regression when DR is OFF)**
   - **File:** `src/renderer/fh1_dk_destinos.cpp:2704`
   - **Bug:** `!(se_lee && !copias_3d && escala == 1.0f && !ms && destino_render->escala == 1.0f)` routes small readback resolves onto the 2D transfer engine (`AntesDeTransferir()` -> `DkBarrier_Full`) *only* at native `1.00x`, whereas at `0.85x` they run on the 3D engine with `0` transfer barriers!
   - **Fix:** Route those small resolves uniformly onto the 3D engine (or batch them without forcing `DkBarrier_Full` at `1.00x`), dropping native `1.00x` transfer barriers from `35.5 -> ~18.6/frame` and recovering GPU margin at native 720p.

2. **Fix DR-Fused SMAA Pass 2 Z-Mask Regression (`2.48 -> 2.68 ms` at `0.85x`)**
   - **File:** `src/renderer/fh1_dk_smaa.cpp:551`
   - **Bug:** `usar_fusion_dr` executes pass 2 at full `1280x720` with **`modo_z = 0`** (no Z-mask), shading all 921,600 pixels unconditionally instead of skipping non-edge pixels.
   - **Fix:** Either enable early-Z / stencil mask or split edge blend vs. fast non-edge copy/sharpen; if a `1280x720` depth mask cannot match the DR-resolution edge pass without a cheap blit, benchmark keeping DR SMAA masked at DR res vs. a lightweight sharpen+gamma pass and keep whichever is measurably faster with zero quality loss.

3. **Audit `frontal_perezoso` (`0.00 front buffers painted without a copy`) & Remaining Full-Frame Copies**
   - **File:** `src/renderer/fh1_dk_destinos.cpp:2646-2697`
   - **Check:** Logs show `1.00 swaps instead of copies` (working!) but `0.00 front buffers painted without a copy`. Inspect whether `borrar_color` is already catching the front resolve via swap (making `frontal_perezoso` redundant for that pass) and inspect the remaining 2–3 `1280x720` color/depth copies for multi-band swap eligibility.

4. **Clean Shipping / Benchmark Telemetry Overhead & Fix Misleading Log String**
   - **File:** `sdk-fh1nx/src/ui/switch_perf.cpp:1025` — fix the hardcoded `"active (1 ms)"` print string to print the actual `switch_profile_stacks_ms` value (`10 ms`).
   - **Benchmark/Release `fh1nx.toml`:** Ensure final 30 FPS validation runs with:
     - `switch_profile_stacks = false` (removes 100 Hz thread suspend/unwind syscalls)
     - `log_to_file = false` (Waves 1–4 run wrote `2.7 MB + 5.9 MB` to the Switch SD card during gameplay!)
     - `fh1_dk_perfil_gpu_s = 0` (removes per-draw GPU timestamp query overhead when not actively profiling)

5. **Re-Evaluate Pipeline Scheduling (`825A6320` + `SleepIdle` + `step_gate`)**
   - **File:** `app/pinyon/src/guest_native/title_waits.cpp:57` (`SleepIdle`, currently `22.0%` of `825A6320` wait time)
   - **Check:** Once Phases 1–3 bring total CPU under `~115 CPU-ms/frame`, re-profile `825A6320` wait latency and `step_to_swap_ms`. Verify `SleepIdle` uses event-driven wakeups (not coarse sleep quanta) so `825A6320` wakes immediately when `8255AE10` publishes the next render snapshot. Keep `lead = 2` (zero extra input latency).

---

### Phase 5 — Post-Codegen Compiler Passes (Single Regeneration Before Final PGO: `-5 to -8 CPU-ms/frame`)

**Why Fifth (Immediately Before PGO):** Every post-codegen pass modifies functions in `generated/`, which invalidates PGO profiles. Doing ALL codegen passes in **one single clean regeneration** immediately after Phases 1–4 locks the generated C++ permanently before the final PGO capture!

This phase specifically attacks the **flat profiles** of `Guest 8255AE10` (Main Sim/AI) and `Guest 825A6320` (Game Render), where no single function exceeds `5.8%`, so global compiler/codegen improvements multiply across thousands of functions simultaneously.

#### 5A. Ready-to-Wire Passes Already Present in `/home/kaze/Port/FH1-nx/tools/` (Not Yet in `tools/codegen_post.sh`)

Audit and wire (with compile-time rollback flags + PC/host verification):
1. **`tools/indirect_calls.py`** — guarded devirtualization of hot `bctrl` sites!
   - Directly hits **`sub_82C0A648`** (`5.8%` of Main `8255AE10` — an indirect-call dispatcher!) and **`sub_82413240`** (`3.0%` of Game Render `825A6320` — a 56-line virtual-call wrapper!).
2. **`tools/direct_calls.py`** — turns calls between unhooked guest functions into direct calls so GCC+LTO can inline hot small helpers across the flat Main/Render call graphs.
3. **`tools/guest_cas.py`** — replaces legacy atomic builtins that emit an unnecessary trailing `dmb ish` barrier on AArch64 (`RtlEnter/LeaveCriticalSection` and lock-free job queues in `82C0C8C8` / `82E4B478`).
4. **`tools/ro_constants_cfg.py`** — extends `ro_constants.py` across CFG labels (propagating `.rdata` float/vector constants inside loops).
5. **Evaluate `tools/inline_leaves.py`, `tools/r1_local.py`, `tools/r1_preserve.py`, `tools/lr_preserve.py`** — verify each against `tools/find_self_loops.py` and host tests; enable only those verified exact on FH1's 3 modules (`default`, `speech`, `xmedia`).

#### 5B. Unported `renut-nx` Vector & Scalar Passes (Audited in `docs/performance-round-2026-11-16.md:458-461`)

Exact FH1 site counts already audited across `generated/`:
- `vspltw` -> single NEON `vdupq_laneq_u32`: **`9,711` sites**
- `fmadds` / `fma_single` -> hardware AArch64 `fmadd` (single-rounding exact check): **`8,333` sites**
- `vmaddfp` -> NEON `vfmaq_f32`: **`6,927` sites**
- `lvlx` (`vec_lvlx_splat`) -> fast unaligned NEON load: **`2,452` sites**
- `vslw` (`vec_shift_whole`) -> NEON shift: **`529` sites**
- `dcbt` -> AArch64 `prfm pldl1keep`: **`501` sites**
- `vctsxs` / `vcfsx` (`vec_cvt_fixed`) -> NEON fixed-point convert: **`296 + 27` sites**
- `stack_forward` & `vec_dp_merge` (merges PPC dot-product sequences into fewer NEON instructions)

**Verification Gate for Phase 5:**
1. Run `tools/find_self_loops.py` on the built ELF (`0` unintended self-loops).
2. Run full host test suite (`tools/tests/`) + PC boot/driving sanity check.
3. Confirm zero physics divergence, zero audio glitches, and measurable `CPU-ms/frame` drop on Switch *before* moving to Phase 6.

---

### Phase 6 (STRICTLY LAST!) — Fresh Instrumented PGO Profile + Hot-Function Layout + Final LTO Build (`-5 to -10 CPU-ms/frame`)

**Why Strictly Last:** PGO maps execution counts to exact function CFG hashes and symbol names. Running PGO after Phases 1–5 are frozen ensures **100% profile match rate** on the final generated code, native hooks, Decoder, and Recorder!

#### Step-by-Step Execution Protocol
1. **Freeze Code:** Confirm zero further edits to `generated/`, `app/`, `src/`, or `sdk-fh1nx/`.
2. **Build Instrumented NRO (`-fprofile-generate`):**
   - Build the instrumented Switch binary with Phases 1–5 active.
3. **Capture Representative 15–20 Minute Gameplay Profile on Switch:**
   - **70% heavy races** (festival races with full AI packs, 2,500–3,800 draws, night/sunset + daytime, particle-heavy dirt & tarmac).
   - **20% high-speed open-world free roam** (heavy asset streaming, `82E4B478` + `lzx_decoder` + `82C0C8C8` physics workers active).
   - **10% menus / Horizon Outpost / map transitions** (so UI stays snappy without polluting race branch weights).
   - Ensure clean exit / flush so all `.gcda` / profile shards write completely.
4. **Merge & Validate Profile Coverage:**
   - Run `tools/pgo_merge.sh` and `tools/pgo_summary.py`.
   - Verify high function coverage across `Guest 8255AE10`, `Guest 825A6320`, `GPU Commands`, `GPU Recorder`, `FMOD Mixer`, and `82C0C8C8`.
5. **Generate Fresh Hot-Function Link Order:**
   - Run `tools/hot_order.py` (and `tools/hot_layout.py` if enabled) from the fresh profile so Cortex-A57's 48 KB L1 I-cache packs the hottest race functions contiguously (critical for flat profiles like Main and Render!).
6. **Build Final Shipping NRO (`out/nx-lto-novol` with LTO + Fresh PGO + Hot Order):**
   - Verify clean build with zero PGO mismatch warnings (`-Wcoverage-mismatch`).
7. **Final A/B Validation Run (Clean `fh1nx.toml`, Stock Handheld Clocks):**
   - Test with `switch_profile_stacks = false`, `log_to_file = false` (or minimal periodic FPS/frame-time summary), `fh1_dk_perfil_gpu_s = 0`.

---

## 4. Closed Dead Ends & Non-Goals (Do Not Re-Attempt)

To avoid wasting build/test cycles on proven dead ends:
1. **No more GPU fill-rate, resolution, or shader cuts while GPU is `< 30 ms`:** The `640x360` DR=50% test (`GPU 17.8 ms` -> still `20–23 FPS`) proved GPU cuts yield **0.0 FPS** until CPU demand drops under `115–120 CPU-ms/frame`.
2. **No `lead = 3` as a Band-Aid:** `lead = 3` adds `+33.3 ms` input latency and *cannot* fix a 4-core CPU budget deficit (`146–164 ms > 120 ms`). Stick to `lead = 2` and cut real CPU work.
3. **No page-watch in `d3d_list_compiler.cpp` (`gpu_d3d_list_watch = 1`):** Previously caused guest memory corruption. Always validate compiled Tile-0 display lists via ARM64 hardware CRC32C (`__crc32cd`).
4. **No raising `82E4B478` priority to `0x3A` or `825A6320` to `0x2C`:** Already tested in earlier rounds; reshuffling priorities on an overloaded 4-core CPU only trades stalls between threads.
5. **No `FMOD` Core 3 over-packing before Phase 2A cuts Mixer load:** Putting heavy threads on Core 3 at `>= 0x2D` causes audio crackles (`audio:` underruns). Only add `82BAF5C8` to Core 3 at `0x2E` *after* Mixer + XMA drop to `<= 13 ms`.
6. **No PGO runs mid-roadmap:** Never spend 2 hours capturing/merging PGO until Phases 1–5 are completely merged and verified.

---

## 5. Verification Protocol & Go/No-Go Acceptance Gates

Every phase must pass its acceptance gate before starting the next phase:

| Phase | Host / Offline Gate | On-Device Switch Gate (Stock Handheld Clocks) |
|---|---|---|
| **Phase 1** (Decoder) | `gpu_d3d_list_compile = 1` verify mode: **0** register/shader/draw mismatches; unit tests for `CacheMosaico` CRC32C. | `GPU Commands` drops to **`<= 16 ms`** at 2.5k draws and **`<= 20 ms`** at 3.5k+ draws; `later-tile <= 1.5 ms`; zero visual artifacts. |
| **Phase 2** (Native Hotspots) | Bit-exact / tolerance equivalence tests against translated PPC for every hooked function (`dsp_grafo`, FMOD codecs, `82E47EA0`, physics). | `FMOD Mixer <= 8 ms` (`audio: 0` underruns); `82E4B478 <= 6.5 ms`; `82C0C8C8` peak `< 60%`; total process CPU drops by **`>= 12 CPU-ms/frame`**. |
| **Phase 3** (Render + Recorder) | D3D9 native ring-output byte-exact test vs. PPC; Recorder draw correctness test. | `Guest 825A6320 <= 15 ms`; `GPU Recorder <= 5.2 us/draw` (`<= 19 ms` at 3.7k draws); `step_to_swap_ms <= 68 ms`. |
| **Phase 4** (Cleanup) | Frame capture / visual parity check on native `1.00x` & DR SMAA. | `1.00x` transfer barriers `35.5 -> <= 19/frame`; SMAA GPU time improved with zero visual regression; zero SD log/sampler overhead in release config. |
| **Phase 5** (Post-Codegen) | `tools/find_self_loops.py` = 0 errors; host tests + PC race sanity check pass. | Additional **`-5 to -8 CPU-ms/frame`** across Main/Render/Workers; zero regressions in physics/audio/rendering. |
| **Phase 6** (Final PGO) | `tools/pgo_summary.py` confirms full hot-function coverage; 0 `-Wcoverage-mismatch` warnings. | **Final Target Met:** **29.5–30.0 FPS** (`p50 <= 33.4 ms`, `p95 <= 35.0 ms`) in heavy 2,500–3,800 draw races at stock handheld clocks (`1020 / 460.8 / 1331.2 MHz`), `audio: 0`, zero visual compromise. |
