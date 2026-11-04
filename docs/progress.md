# Progress

One entry per finished step, newest at the bottom. Each says what was done, what it measured, and what comes next.

## Step 0: survey, decision, generated code (2026-10-24)

**Survey.** Read the porting guide, the deko3d guides and devlog, nfsmw-nx's performance history, Pinyon Shift's
renderer research, frame contract and reverse-engineering findings, and the sibling ports' sources. What exists
locally and what had to come from upstream:

| Piece | Where | State |
|---|---|---|
| FH1 recompilation, PC and Android | `pinyon-shift/`, `sdk-pinyon/` (ShiftGlue `79d3e6fa`, the revision Pinyon Shift pins) | Sources only; the game had never been translated on this machine |
| Switch Horizon layer | `sa2-nx/sdk`, `nfsmw-nx/sdk` (ReXGlue 0.10 forks) | Present; sa2-nx's is a 208-file patch against ReXGlue 0.10.0 |
| deko3d renderer (Renut + plume's deko3d back end + uam + shader tools) | Not in any local tree: `reNut/thirdparty/plume` is an empty submodule and the local `sa2-nx` is 1.0.2.1 (Vulkan) | Upstream sa2-nx 1.0.3.1 has all of it (checked out for reference, not copied yet) |
| deko3d, uam | devkitPro (`/opt/devkitpro/libnx/lib/libdeko3d.a`, `tools/bin/uam`) | Installed |

**Decision.** A PM4 front end with a display-list compiler, drawn with deko3d ([architecture.md](architecture.md)).
The Direct3D-level route alone (Renut) does not fit FH1: 64-78 % of its drawn draws come from prebuilt display
lists, many loaded from asset files, which no Direct3D call describes.

**Feasibility.** The targets are not proven reachable ([feasibility.md](feasibility.md)). The GPU is measured first
(step 1), by replaying a dumped race frame on deko3d, before the renderer is built.

**Generated code.** ShiftGlue's `rexglue` built on Linux (clang 23, CMake 3.31). FH1-nx has its own manifest
(`config/rexglue/fh1_manifest.toml`, Pinyon Shift's analysis unchanged) reading `../game_root`, whose `default.xex` is
byte for byte the one Pinyon Shift verified.

Codegen result (i7-4790, 289 s, one process):

| Module | Generated C++ |
|---|---|
| `default.xex` | 263 MB |
| `SpeechFacade_default.xex` | 30 MB |
| `XMediaFacade_default.xex` | 42 MB |
| Total | 335 MB, 655 files |

- The three warnings are exactly the ones Pinyon Shift accepts (`tools/verify-codegen-log.py` against
  `accepted-codegen-warnings.json`): the 2.6 MB function `0x8241A370` over the file size limit, and two `bdz` at
  `0x82AD8138`/`0x82AD813C` that branch out of their function.
- **Known gap, to keep in mind for the renderer:** four cases (24, 36, 52 and 60 of 64) of the jump table at
  `0x829EB474` in `sub_829EB348` point past the function (`0x829EB780`, `0x829EB788`, `0x829EB798`, `0x829EB800`)
  and are generated as `REX_FATAL`. `sub_829EB348` is one of Direct3D's command-buffer fixup setters (Pinyon Shift,
  "display-list writers"). Pinyon Shift ships with the same manifest, so its routes never reach those fixup types; if
  FH1-nx ever aborts there, those four targets need function entries.
- 22,030 of 22,968 functions with a `__savegprlr` prologue keep their saved registers in host locals.
- Host tools for the shader chain, built or fetched into `.local/tools` and `out/host`: DXC 1.9.2607 (Linux release),
  SPIRV-Cross `vulkan-sdk-1.4.363.0`, uam 1.1.0 with SwitchWakerHD's seven patches (vendored from sa2-nx 1.0.3.1 into
  `thirdparty/uam`).

**Next:** step 1. The Linux PC build of the generated code with Pinyon Shift's host code (the reference renderer and
the frame dump), and in parallel the deko3d shader chain over FH1's shader corpus.

## Step 1, in progress (2026-10-24)

**1.1 Shader chain: done.** Details in [shaders.md](shaders.md). 3,864 unique containers. The first run translated
3,769 (all of which compiled with uam); the 95 others came down to five gaps in Renut's translator (a second normal
input, cube fetches in vertex shaders, more than 32 registers, Xenos loop constants, a second position interpolator),
now fixed (`patches/reblue-xenosrecomp-sa2-nx-1.0.3.1.patch`). After the fixes: **3,863 of 3,864 translate, and all
3,863 compile with uam**, with no warnings and no fp64. The one left is a memory-export shader, which FH1 never draws
with.

**1.2 GPU budget probe: done (2026-10-24, the user's console, handheld).** `tools/switch/probe` (`fh1probe.nro`)
draws each of the 133 pixel shaders the opening-drive frame loads over a full 1280x720 RGBA16F target, timed with GPU
timestamps ([console-testing.md](console-testing.md)).

- **Clocks:** the console was in configuration `0x00020003`; `0x92220008` was accepted and read back as CPU 1020.0,
  GPU 460.8, memory 1331.2 MHz. A homebrew NRO gets the target clocks.
- **The console's deko3d path works:** all 133 DKSH (compiled by the PC's uam) loaded and ran, no GPU fault, no
  timeout.
- **Cost of one full-screen pass:** trivial pass (one write a pixel) 0.284 ms. FH1's lit materials mostly 2.4-3.5 ms,
  the most expensive 6.8 ms, the most-loaded shader (288 loads) 0.94 ms, the cheapest 0.44 ms. Full table:
  [results/probe-2026-10-24.txt](results/probe-2026-10-24.txt).
- **What it does not say:** the frame's GPU time. Two errors pull opposite ways: the dummy textures (512x512 RGBA8,
  no mips, minified across the screen) make nearly every fetch miss the cache, which likely explains why so many
  shaders sit near 3 ms (pessimistic); and the zero loop constants and booleans skip loops and lighting branches
  (optimistic). A rough frame estimate from it (the scene covering the screen 1-2 times with lit materials, cheap
  depth-only shadow maps, a small reflection cube, a few full-screen post passes) is 15-30 ms. The replay (1.3, next)
  replaces the estimate with a measurement.

**PC reference build.** Pinyon Shift's host code with the generated code, Linux, system clang 23 (the pinned "sniper"
sysroot toolchain was not fetched): 17 minutes at 4 jobs, a 126 MB executable. To run it, `LD_LIBRARY_PATH` must list
`out/pc` before `out/pc/rexglue-artifacts`: the same `librexgpu-fh1.so` sits in both, and loading it from both gave
two copies of glslang's global tables and a crash while the Vulkan pipeline cache compiled its first shader. In that
order the game boots on the RX 5700 (RADV).

**1.3 Frame dump: done.** The opening drive (Pinyon Shift's `fh1-opening-sync` route, which runs from a fresh
profile, so no save is needed) dumped at frame 5700: `opening-5700.fh1frame`, 75 MB. Replayed on the PC build
(`--fh1_frame_replay`), it executes and its front buffer differs from the recorded one in 15,000 of 942,080 words
(1.6 %); the replayed front buffer is the reference image for the deko3d replay. What the frame holds
(`tools/fh1_frame_stats.py`):

| | |
|---|---|
| PM4 | 856,064 dwords (3.4 MB), indirect buffers already flattened |
| Draws | 3,190 (2,774 colour + depth, 416 depth only) and 101 resolve rectangles |
| Primitives | 1,934 indexed strips, 785 auto-indexed quad lists, 240 indexed lists, 123 point lists, 94 rectangle lists, 14 indexed quad lists |
| Tiling | 10,583 `SET_BIN_MASK_LO`: the scene is drawn in predicated tiles |
| Shader loads | 3,839 (3,617 from memory, 222 immediate); 123 distinct vertex and 134 distinct pixel programs |
| Memory read | 1,234 blocks, 64 MB |

**Shader identity.** The renderer sees microcode, not containers, so it has to find each loaded program's library
shader. In this frame:

- pixel: 133 of 134 programs are byte for byte in the library;
- vertex: none are, because Direct3D rewrites every vertex shader's fetch instructions for the bound declaration
  (constant index, prefetch count, format, swizzle, stride, offset: xenia's `VertexFetchInstruction` fields). With
  those fields ignored, 99 of 123 match; 10 more match once ALU instructions turned into the Xenos ALU no-op are
  allowed (the game prunes interpolator exports the pixel shader does not read, as Pinyon Shift found for car
  selection). The library shader draws the same picture for both;
- left: 7 programs that Direct3D loads as immediate microcode (its own clear and copy shaders, which have no
  container: sa2-nx wraps them into containers, "discovery"), and 7 vertex programs with a further rewrite, not
  yet identified.

**1.4 deko3d replay NRO: in progress.** Where it stands (2026-10-24, evening):

- nfsmw-nx's renderer (`deko3d-implementation` at `266f943`) vendored into `src/renderer/` (12,545 lines, its include
  closure). `fh1_dk_base.h` replaces `ProveedorDeko3d` as what `RenderDk` takes (the device and the compile worker, no
  ReXGlue UI); `FH1_REPLAY` compiles out the presenter (`fh1_dk_destinos.cpp`, `Presentar`).
- Replay shims for ReXGlue's headers in `tools/switch/replay/compat/rex/` (`cvar.h`, `logging.h`, and sa2-nx's
  Switch-aware `platform.h`); built as gnu++23 (`std::byteswap`). The patched uam is built for the Switch:
  `out/switch/uam/libuamlib.a`.
- Next: the shader path. `RenderDk` takes SPIR-V from nfsmw's library and one specialization constant (id 0); FH1's
  shaders are GLSL in the `BDKG` package (`tools/deko3d_shader_package.py`) by container hash, with sa2-nx's variant
  scheme: `#define SPIRV_CROSS_CONSTANT_ID_<id> <v>u` ahead of the text, ids 900-912 (blend skip, output trim, trim
  poison, alpha function + 1, tessellation kind + 1, VS outputs, PS zero inputs, early hoist, txq, early Z, 32 GPRs,
  light branch, null PS) and 1000-1255 (Xenos booleans), set as sa2-nx's `render/pipeline.cpp` sets them; then Renut's
  `SharedConstants` in place of nfsmw's constant layout.
- **Shader source: done.** `src/renderer/fh1_dk_shaders.{h,cpp}`: the `BDKG` package reader, the declared constants
  and the variant text, as plume makes it (same text, so the same DKSH as sa2-nx). The package is made with
  `tools/deko3d_shader_package.py` (now zstd from PATH, FH1-nx's paths): 3,863 shaders, 48 MB of GLSL in 3.9 MB at
  `out/switch/shaders/deko3d_glsl.bin`. Host test `tools/switch/replay/test/fh1_shaders_test.cpp`: every file is in
  the package with the same text and boolean mask; no shader defines a constant twice.
- **Shader identity: done for the library's shaders.** nfsmw's `ShadersNativos` finds a loaded program's container by
  its microcode; FH1's containers are its library now. `tools/fh1_shader_library.py` writes the containers the
  package has (3,863, 6.4 MB, `out/switch/shaders/fh1_shaders.nfsspv`, NFSSPV version 2: containers only). The
  container's XXH3 is the package key (XenosRecomp hashes the same bytes). Two FH1 differences in
  `fh1_nativo_shaders.cpp`: the 2008 layout (shader header at +24; the microcode at the header's offset and size,
  after the definitions' literals; elements from +36), and FH1's Direct3D rewrites the fetch's destination swizzle too
  (`kFetchConservaFh1`). Host test `fh1_identify_test.cpp` on the opening frame's distinct programs
  (`tools/fh1_frame_stats.py --export-loads`): **pixel 133/134, vertex 97/123**, every one found has GLSL. Left: the
  pixel one is Direct3D's 9-word immediate program; vertex, 2 with fetches outside the declared elements, 10 with
  pruned exports (ALU no-ops), 7 Direct3D immediate programs and 7 further rewrites (1.3's list).
  Pruned exports are matched now (`IgualSalvoNops`, FH1 vertex entries only): **vertex 107/123**. 19 groups of
  library containers share their masked microcode; 17 of them have one GLSL, 2 do not (a 21-word pixel pair, one
  reading its constants from the UBO and one with them as literals, not loaded by the opening frame; a 27-word
  vertex pair). Identification takes the first; with Direct3D writing a container's literals to the constant
  registers, either draws the same, but it stays on the list.
- **`RenderDk` on FH1's shader interface: done, compiles (devkitA64 syntax check); nothing run yet.**
  - Shaders: `ShaderDe` takes the GLSL from the package (`InfoDe`, by the container's hash) and makes the variant
    (`Variante`, then the vertex inputs), DKSH cache key the text's FNV-1a. Constants: all at their default except
    908 = 0 (texture queries; no size buffer yet). Compiles on the spot (the replay warms up before measuring).
  - Vertex input: `fh1_dk_entrada.{h,cpp}` (`ElementosFh1`): GLSL input n is the element whose Renut location is
    `vin[n]`. Direct3D patches each fetch's swizzle for the declaration (16-bit pairs `yxwz`, `D3DCOLOR` `zyxw`, 0 or
    1 for a missing component, measured on the opening frame), and the shader reads its input with the container's
    swizzle: the variant rebuilds the input (`RemapearEntradas`: the input renamed, a `#define` with the swizzle;
    `k_10_11_11` / `k_11_11_10` declared `uint` and decoded). Host test `fh1_entradas_test.cpp`: the 107 identified
    vertex programs, 307 inputs, all found; the 81 whose text changes compile with uam, and the packed decoders (no
    input of this frame needs them) compile in all 8 combinations.
  - `SharedConstants` in FH1-nx's layout (1,488 bytes, with the loop constants): booleans (registers 0x4900+),
    alpha test, Renut's framing (`CalcularEncuadre` now follows `ComputeViewportSlow`: screen space when the viewport
    transform is partly off, half-pixel centre from `PA_SU_VTX_CNTL`), the vertex index base (`tessellation[3]` =
    vmin), viewport size, resolution scale, FLT_MAX, loop constants (0x4908+). Pixel constants are 256 registers.
  - Textures by `texb`, per stage (vertex shaders that sample get theirs bound too); the sampler from the fetch
    constant the sampler word names.
  - Render targets: FH1's formats (opening frame: 2,025 draws to 7e3 `2_10_10_10_FLOAT`, 428 to its `AS_16_16_16_16`,
    94 8888, 74+3 `2_10_10_10`, 1 `32_FLOAT`) map to RGBA16F, RGBA8, RGB10A2, R32F (`FormatoDestinoColor`).
  - Removed from the draw: nfsmw's specialization bits, glow variants, shadow minimum, early-depth GLSL variant, NFS
    shadow bias. The sky deferral is dead code for FH1 (it keys on NFS hashes), to delete with the rest.
  - To check on hardware: that `gl_VertexID` includes the base vertex (indexed draws pass -vmin, hence
    `tessellation[3]` = vmin); D24FS8 depth kept as Z24S8 as nfsmw does (Z32F would be exact).
- **Next:**
  1. Rejected so far, in the order the frame needs them: shaders reading vertex data through the memory window (SSBO
     15: 526 shaders; `vertex_fetch_slots`, `bound_fetch`), point lists (123 draws; Renut's point sprite GS), and
     resolves and clears of FH1's formats (`Copiar` takes 8888 only; the frame resolves 7e3 into `2_10_10_10` 80
     times, depth 8, `32_FLOAT` 1), with Pinyon Shift's rules (EDRAM aliasing, the 20 resolve kinds, predicated
     tiles).
  2. The replay front end: walk the dump's PM4 into `PeticionDibujo` / `RegistrosCopia` (nfsmw's front end is tied to
     its runtime), and the NRO around it. Its rejection counts are the to-do list from then on.
- **The package is the GLSL before banjo-nx's passes** (`.local/shaders/deko3d2/out/glsl`, 39 MB in 3.8 MB): the
  packages made earlier in this step took `glsl_opt`, against the decision above that the passes wait for image
  comparison. Every host test passes on it (2,047 shaders declare a constant: 900-902 and the booleans).
- **Replay NRO: built, not run yet** (`tools/switch/replay`, `fh1replay.nro`, 3.2 MB; how to run it:
  [console-testing.md](console-testing.md)). `source/volcado.*` reads the FH1FRM01 dump; `source/anillo.*` runs its
  packets as nfsmw-nx's front end does (registers, constants, shader loads identified in the library, bin
  mask/select, draws, resolves, the swap) and hands draws and copies to `RenderDk`. Predicated tiling is drawn
  untiled with Pinyon Shift's rules (sdk-pinyon `CommandProcessor::PredicatedOut`, `IssueDraw`): the first tile's pass
  runs every object (except packets predicated on one later tile), later tiles' draws with a window offset are
  dropped, and `PeticionDibujo::alto_destilado` / `primer_mosaico` make `CalcularEncuadre` drop the window offset and
  extend the first tile's scissor to 720. Not yet: the resolve side of untiling (a later tile's band shifted down,
  the copy-down when tiling ends), comparing the front buffer with the PC's. The ReXGlue pieces are shims in
  `compat/rex/` (cvar, logging, platform, and `memory.h`: one 512 MB block, so the NRO needs a game's memory, not an
  applet's) and stubs in `source/apoyo.cpp`; the renderer is built from `src/renderer` minus the game-only files.
  Host test of the walker (`tools/switch/replay/test/fh1_anillo_test.cpp`, a renderer that only counts): on the
  opening frame, untiled, 1,288 draws reach the renderer (392 depth only, 635 in the first tile's pass), 1,425 later
  tiles' draws are dropped, 101 copies, 1 swap; tiled as the GPU draws it, 2,496 draws. Two runs give the same counts
  (the starting state is restored). **389 draws are lost to the 16 vertex programs identification does not find yet**
  (379 loads): with copies, the largest gap known before the console run.
- **Identification: vertex 122/123, pixel 134/134** on the opening frame (draws lost to an unknown shader: 389 → 21).
  - Renumbered exports: Direct3D renumbers a vertex shader's interpolator exports to the bound pixel shader's order
    (only the export register of ALU exports to interpolators differs). The GLSL links by semantic location, so the
    library program is the same picture (`ExportacionRenumerada`, beside the pruned-export rule): +12 programs.
  - Direct3D's own shaders (loaded immediate, no container anywhere): `tools/fh1_wrap_d3d_shaders.py` wraps them as
    sa2-nx's `wrap_raw_shader.py` does (no constant or definition table, stages linked by register), translated with
    the rest into `.local/shaders/wrapped_out`; the package and library tools now take several folders. Chosen with
    identification's own rules, or the game's renumbered vertex programs would have been wrapped too (and mislinked).
    Two fixes to sa2-nx's wrapper for this XenosRecomp: interpolator entries are `TEXCOORDr` in register r (its
    `register << 8` reads as POSITION0, an undeclared input), and the vertex side needs that table too (an export
    with none crashed XenosRecomp). `Leer` takes FH1 containers without a constant table. 3 programs: a position-only
    clear vertex shader (reads fetch 0 through the memory window, so it waits for SSBO 15), a 24-word vertex shader
    and a pass-through pixel shader.
  - Left: the 27-word vertex program one clamp bit from its container (21 draws).
- **Shader literals are in the registers.** banjo-nx's translator reads a `def` literal NAK cannot encode as an
  immediate from the shader's own constant register (`banjo_gpu_literals_cbuf`), which Renut's renderer fills itself.
  On the ring Direct3D does it: at every color draw of the opening frame the pixel shader's 6,168 literal vectors
  equal the register file (3,028 `LOAD_ALU_CONSTANT`). The replay passes the registers through, so nothing to add;
  it also settles the 2 library groups with one microcode and two GLSL (both read the same registers).
- **The vertex memory window (SSBO 15): done, compiles; not run.** 526 shaders read guest memory themselves (457 by
  literal fetch slot, `vfetchMemory`; 69 through bound descriptions, `vfetchBound`). Per draw, each fetch constant
  the shader names is copied raw into the upload ring (deduplicated within the slot; the shader swaps by the slot's
  endian bits), its slot word (`SharedConstants` 576+) is the copy's offset from the start of the block of every
  slot's ring, and SSBO 15 is bound over that block (`vertex_fetch_data` 0, `vertex_fetch_bytes` the block's size).
  `LeerUso` finds the literal slots (`g_UboShared.v[36..59]`). `vfetchBound`'s input index is the element's place
  in XenosRecomp's `vertexInputs`, which the GLSL does not carry, so the package adds it: `deko3d_shader_package.py`
  reads XenosRecomp's shader cache file (`--cache`) and writes `// fh1-bound=<input>:<usage>.<index>` into those
  shaders; `AtadosFh1` describes each from the patched fetch (format, sign, integer, and the swizzle as in the
  vertex input rebuild). XenosRecomp writes its cache file only when no shader fails, so the cache run leaves out the
  memory-export shader ([shaders.md](shaders.md), "Bound inputs"). Checked on the PC: all 69 shaders get their line,
  every bound index each reads is listed, and the opening frame's 9 such vertex programs get all 64 descriptions from
  their patched fetches (`fh1_entradas_test.cpp`). The copies and the binding run only on the console.

**First console run of the replay (2026-10-24, night).** Clocks at target; the dump, package and library loaded;
1,656 draws and 101 copies per run (as the PC walker test), 280 rejected; no shader failed (144 variants compiled
in run 0, 48 s, cached). CPU recording 77-84 ms. Then it froze in run 3: the screen stopped, no error reached the log.
GPU time read back: 0, 0, then 1 work (33 ms) by run 2: the GPU was behind or stuck from the start. Run 1 was the
per-draw profile run (`fh1_dk_perfil_gpu_s` fires 20 s after start, and run 0 took 48 s), which also draws its
variant tests.

Why nothing was logged: the renderer's `Registro` lines (fence waits, deko3d errors, `Fatal`) went to stdout, which
the replay's console shows only at `consoleUpdate` (between runs), and the presenter that routes them to the log is
compiled out. The fence wait in `EmpezarTrabajo` has no limit, so a GPU that never signals blocks for ever. Fixed
for the next run: `FijarRegistro` sends them to `log.txt`; `fh1_dk_cuelgue_s` (replay: 10 s) ends the wait with a
report; `fh1_dk_progreso_gpu` (replay: on) has the GPU write a timestamp after every draw, so the report names the
last draw it finished and the ones after it; `[replay] run N:` markers at each stage; `flags.txt` overrides flags.

**Second console run (2026-10-25).** The hang report worked: run 0 (CPU 624 ms with the DKSH cache) recorded the frame
as two works, because work 1's upload ring filled (a 196,608-byte texture upload did not fit, and `Reservar` moved on
to slot 2 in the middle of draw 1282's texture binding). The GPU finished every draw of work 1 (up to 1281) and none
of work 2, from its first draw on; the queue reported no fault. The draw's shaders have no loops. Work 2's pre-list
(that texture's upload, on the copy engine) runs before all of work 2's draws, so it is the first suspect. The
console hung as a whole (black screen, no HOME, hard reset), as when the GPU never finishes a job: Maxwell graphics
does not preempt in the middle of a draw or copy. The progress ring now also marks texture uploads (behind a full
barrier in the pre-list), work starts and copies, and the report lists work 2's uploads. Next run says which.
Fallback test, if needed: `fh1_dk_subida_mb=64` in `flags.txt` keeps the frame in one work.

**Third console run (2026-10-25).** The report names it: the last event the GPU finished is work 1's end; the first
command of work 2 is the frame's only cubemap upload (`0F464000`, 256x256 BC1, 6 faces, 1 level, 196,608 bytes: the
upload that did not fit in slot 1 and opened work 2), recorded in work 2's pre-list ahead of everything else, and
neither its own mark (behind a full barrier) nor anything after it is done. Every 2D upload of the frame (hundreds,
BC1 and others) finished. Work 1's fence did pass (work 4 read its marks back). deko3d's `dkCmdBufCopyBufferToImage`
path for a layered destination (`BlitCopyEngine`, one DMA per layer at `m_layerSize` steps) reads correctly; the
image is made as the 2D ones (flags 0, no custom tile size at this size). Not found by reading, so measured next: the
replay now first uploads synthetic textures alone (`source/prueba_cubos.cpp`, `fh1_replay_prueba_cubos`), each in
its own submission with a 2 s fence wait, logged before and after: 2D BC1, 2D RGBA8, cube RGBA8 in one copy, cube
BC1 one copy per face, cube BC1 in one copy (the frame's case).

**Fourth console run (2026-10-25): the upload test, inconclusive.** 2D BC1 and 2D RGBA8 finished; the RGBA8 cube
(one copy of 6 layers) passed its fence, but the queue was then in error, and the next case's submit stopped the
replay (`Fatal`). The cause is the test's: its source buffer was 1 MB, and an RGBA8 256x256 cube reads 1.5 MB, so
the copy engine read past the block. Worth keeping: a copy-engine fault does not stop a later fence on the 3D engine
and puts the queue in error, which the frame's hang never did (no error, a real stall). Fixed: 2 MB of source, and
each case checks the queue after its fence.

**Logs in English (2026-10-25).** Every message the renderer, the replay and the host tests print is English now
(log lines, rejection causes, memory block names, profile and hang reports, package and library errors); comments,
identifiers and flag descriptions are unchanged. The host tests give the same counts as before.

**Fifth console run (2026-10-25).** The upload test passed every case alone, the frame's exact one included (a
256x256 BC1 cube, one copy of 6 layers, behind a full barrier): the cube copy is not what hangs. The frame hung as
before, at the same place (work 2's start: nothing of its pre-list or its commands is done), and the console needed
a hard reset; the previous run, which ended on a queue error, went back to the menu by itself. What is left: work 2
is both the first use of slot 2 (its command, pre-list and upload regions) and the work opened in the middle of a
draw, inside a texture's upload, when slot 1's upload ring filled. Next run tells them apart with flags only
(`flags.txt`: `fh1_dk_subida_mb=64`, `fh1_replay_prueba_cubos=false`): the frame then fits one work, and slot 2
is first used by run 1's work, opened normally. A hang at run 1's start points at slot 2; no hang, at the
mid-draw switch.

**Sixth console run (2026-10-25): it is not the split.** With `fh1_dk_subida_mb=64` run 0 fits one work (work 1,
slot 1) and the GPU finishes it; run 1's work (work 2, slot 2, opened normally at the frame's start) hangs the same
way: nothing of it done, not even its start mark, no queue error, a hard reset. So the second work hangs whatever
it holds, and the cube and the mid-draw switch were only where work 2 happened to begin. A copy left running by
work 1 is ruled out: `DkBarrier_Full` (deko3d: Gpfifo `SetReference`, a whole-channel idle) comes before work 1's
fence whenever a transfer is pending, and that fence passed. Next run: the hang report dumps the stuck work's first
256 command words (pre-list and commands) for decoding, and `fh1_dk_esperar_cada_trabajo` waits for each work's
fence right after its submit, so the CPU records nothing while the GPU runs it (a hang anyway means the commands are
bad as submitted; no hang means a later recording overwrites something work 2 still uses).

**Investigation of the second-work hang (2026-10-25).** What was ruled out, from the sources (deko3d and libnx
cloned, nfsmw-nx's `266f943` re-cloned and diffed):
- Our `Nucleo` (slots, command and pre-list memory, fences) is upstream's but for the diagnostics, and the work start
  and end (`AsegurarTrabajo`, `InicioDeTrabajo`, `CerrarTrabajo`) are upstream's; the FH1 changes in
  `fh1_dk_destinos.cpp` are formats, the replay switches and the diagnostics.
- No GPU-side wait: the renderer never records a fence wait, and deko3d's queue only adds semaphore acquires for
  them (`Queue::waitFence`). `dkCmdBufPushData` is inline-to-memory, as in every work before.
- The GPFIFO ring cannot overflow (libnx kicks off at 0x800 entries and retries on Busy). The cube upload and every
  other pre-list item pass alone. A leftover copy-engine transfer is excluded (`DkBarrier_Full` before the fence).
- A black screen means the GPU is busy, not waiting: the system compositor draws with the same GPU, and a channel
  blocked on a semaphore is switched out. So some GPU operation between work 1's fence and work 2's first mark never
  completes.

The suspect that fits every run: deko3d's `Queue::signalFence` emits, after the semaphore release (what makes a
work "done" for the CPU), a `TiledCacheFlush`, against whatever targets are still bound; and work 2 opens with a
fragment barrier and `TiledCacheEnable 0`, against the same targets. Those are FH1's (RGBA16F, RGB10A2, R32F color at
1280x1280 with hardware color compression, D24S8 with ZCULL), where NFSMW's frames end on RGBA8. Next run:
`fh1_dk_desatar_al_cerrar` binds no targets before every work's fence (a candidate fix), `fh1_dk_progreso_gpu` now
also marks each step of a work's start and end (pre-list first command, after its closing barrier, after the start
timestamp, after the fragment barrier, after the tiled cache disable, after the descriptor binds, before the fence),
and the report dumps the stuck work's first command words, which `tools/decode_dk_commands.py` decodes with deko3d's
method tables.

**Seventh console run (2026-10-25): the stall is in work 2's pre-list.** With the step marks: work 1's end (before
its fence) done; work 2's pre-list first command done; its closing full barrier never passed, nor anything after.
Unbinding the targets before every fence (`fh1_dk_desatar_al_cerrar`) changed nothing, so the bound targets are not
it. The dumped pre-list (`tools/decode_dk_commands.py`): the step-1 report, three 32-byte inline-to-memory writes of
image descriptors (texture headers 179-181 of the pool at 0x5_0C930000, which the commands' `SetTexHeaderPool`
confirms), `SetReference` (the full barrier), invalidations, the step-2 report. Nothing FH1-specific, and work 1 ran
the same commands hundreds of times; the replay waited for work 1 before recording work 2, so no race either.

What differs is the GPU's page tables. Those three headers are for resolved textures run 1 created again: FH1
alternates sizes and formats at the same addresses every frame (1CA95000: 640x360 color, then 1024x1024 depth;
1DAC5000: 1280x720 color, then depth), so `ObtenerResuelta` destroys and creates images every frame. Depth and
compressed images use special memory kinds, and deko3d places them by remapping the block's compressed mapping
(`MemBlock::getGpuAddrForImage`: `nvAddressSpaceModify`) when the image is initialized, on the CPU, at once. In
every hang, images were created after work 1 had been submitted (the split runs: everything logged after the
split; the later runs: run 1's four resolved textures), and work 1, whose images all existed before the GPU ran,
never hung. NFSMW creates its targets up front. Next run: `fh1_dk_conservar_resueltas` keeps a displaced resolved
texture and takes it back when its size and format return, so after run 0 no image is created.

**Eighth console run (2026-10-25): not the image creation.** With `fh1_dk_conservar_resueltas` run 1 created no
image, and work 2 hung the same way. Its pre-list now held nothing but the step-1 report (done), deko3d's
`TiledCacheFlush` after every report, the closing `DkBarrier_Full` (Gpfifo `SetReference`, a wait for every engine
of the channel) with its invalidations, and the step-2 report (not done). So no content of ours: the GPU completes a
report, then cannot get past a full barrier. Every transfer the renderer records raises
`transferencia_sin_barrera_`, which only a full barrier clears, so work 1's end is barriered on paper. Next run
measures it: a forced full barrier right before work 1's fence (step 8; if it hung, work 1's fence would not pass),
and in work 2's pre-list a second report past the first's `TiledCacheFlush` (step 6) and a 3D-only wait for idle
(`DkBarrier_Primitives`, step 7) before the closing full barrier. Step 7 done and step 2 not means the 3D engine is
idle and another engine of the channel (copy, 2D) is what never finishes.

**Ninth console run (2026-10-25): an engine other than 3D never finishes, inside work 1.** The forced full barrier
right before work 1's fence never passed (step 9 before it done, step 8 after it not), so work 1 itself now hangs:
the 3D pipeline had finished (step 9 is a 3D report after every draw), and another engine of the channel was still
busy with something of work 1. Before, the fence only waited for the 3D pipeline, so work 1 looked done and the next
full barrier (work 2's pre-list) took the stall; this explains every run, the cube included. Suspect: the color
resolves that still go to the copy engine (`se_lee`: the small ones the game reads back, the first of every frame at
1464F000; `encoger`: the 2D engine). In NFSMW they copy RGBA8 to RGBA8; in FH1 the source is a compressed RGBA16F
target and the resolved texture RGBA8, and deko3d's copy engine path converts nothing (the line width comes from the
source's 8 bytes per texel, written into a 4-byte destination) nor reads compressed kinds (nfsmw already routes
compressed depth around it: "compressed depth must not go through the copy engine"). Next run: `fh1_dk_copias_3d`
sends those through `Copiar3D` too (the read-back then reads the RGBA8 texture on the copy engine, after the
barrier `AntesDeTransferir` already puts there), and every transfer gets a full barrier and an 'X' mark (site,
formats, size), so a transfer that still never ends is named.

**Tenth console run (2026-10-25): no transfer is stuck.** With `fh1_dk_copias_3d` and a full barrier plus an 'X' mark
after every copy or 2D engine transfer, every transfer of work 1 finished, and the full barrier right before work
1's fence still never passed, behind a step-9 report that was done. deko3d's report is `SetReportSemaphore` with
unit Crop (0xF002: the last 3D stage), so everything drawn before it had passed the ROP. Every full barrier inside
work 1 passed; only the one after the frame's last operations does not. Those are the last pass, into targets only
the end of the frame uses (1280x1280 RGB10A2 color and depth, created with hardware compression, which NFSMW only
uses for RGBA8). Next run: `fh1_dk_barrera_cada_evento` puts a full barrier before every draw and copy mark (the
first mark not done sits right behind what never finishes), and compression is off for color and depth targets
(`fh1_dk_compresion_color=false`, `fh1_dk_compresion_profundidad=false`): no hang means compression; a hang
names the draw or copy.

**Eleventh console run (2026-10-25): frozen before any report.** With a full barrier before every draw and copy
mark, `log.txt` ends at run 0's Swap, with no fence-wait line and no report: the recording thread itself blocked.
Each `DkBarrier_Full` starts a GPFIFO entry, so the work needed far more than the ring's 0x800 entries; libnx submits
what fits and retries the rest on Busy (`nvGpuChannelKickoff`) until the GPU frees room, which a stuck GPU never does.
The screen froze without going black and HOME did not answer. Compression off did not visibly help (the GPU still
stalled). Next run: a watchdog thread in the replay writes the hang report (`DestinosNativos::InformeDeCuelgue`, now
public) when a run takes more than 30 s, whatever the recording thread is blocked in.

**Twelfth console run (2026-10-25).** The watchdog fired at 30 s while run 0 was still compiling shaders (the GPU
had been sent nothing yet), so its report was empty; the run then reached its Swap and blocked submitting (the
per-event barriers overflow the GPFIFO ring). What all runs together say: every 3D report (unit Crop) and every
marked transfer finishes, and a full barrier after them does not, so a unit of the channel that works apart from the
pixel pipeline stays busy. ZCULL is the 3D unit that does; deko3d sizes its storage per depth target and never checks
it against the hardware's total, but libnx documents 2048 aliquots of 1024 px and FH1's largest depth target
(1280x1280) needs 1600, so a plain overflow is unlikely (the next log prints the console's real figures).

Change of approach, to get a run that completes: a baseline with every optional feature that touches GPU state off at
once (`flags.txt`): queue ZCULL (`fh1_replay_zcull`, new), color and depth compression, the per-draw profile,
background compiles, and nfsmw's NFS-tuned tricks (early Z, deferred sky, skipped repeated clears, resolves without
copy, swaps without clear, shadow minimum, lazy front buffer, useful-area clears, deferred color and depth clears,
skipped invisible draws, no-PS-without-color, alpha-only PS). A pass gives a working configuration to measure, and
the features come back one per run (only the guilty one hangs); a hang with all of them off puts the cause in the
core draw path. The watchdog now waits 90 s and re-arms after a report; the per-event barriers are off.

**Thirteenth console run (2026-10-25): the baseline hangs too.** With every optional feature off (ZCULL, compression,
profile, background compiles, all nfsmw tricks) run 0 hangs exactly as before: every event of work 1 done, including
step 9, and the full barrier before step 8 never passes (queue not in error). So the cause is in the core draw path,
not in a feature. The console's ZCULL figures match libnx (2048 aliquots of 1024 px; 1280x1280 needs 1600), and
ZCULL was off anyway. Next run: the same baseline plus `fh1_dk_barrera_cada_evento=true` (no rebuild). The twelfth
run already showed that with these barriers the recording blocks at submission, which can only happen when a
mid-frame barrier never passes (a working GPU drains the ring); the watchdog now re-arms, so this time it reports
which one. Each draw is followed by a full barrier and its 'D' mark, so the first 'D' or 'C' not done names the draw
or copy that leaves a unit busy.

**Fourteenth console run (2026-10-25): no report again.** With the per-event barriers `log.txt` ends at run 0's Swap
and the watchdog wrote nothing, not even its first line (the console froze as a whole, or the log never reached the
card). The watchdog cannot be relied on. New cvar `fh1_dk_dibujos_por_trabajo` (renderer): the work is closed and
submitted every N draws, at the draw's start (where a full upload ring already changes slot). With
`fh1_dk_esperar_cada_trabajo` each small work is waited for on the recording thread, whose fence timeout has always
reported, and the GPFIFO ring never fills. Next run: baseline + per-event barriers + 16 draws per work.

**Fifteenth console run (2026-10-25): the hang moves to the frame's first works.** With 16 draws per work and a full
barrier after every event, work 1 (the frame's first, opening FH1's 1040x1040 depth-only shadow pass: VS
534DC79C6F722810, quads, the 68 KB DKSH that takes 6 s to compile) never finishes; its pre-list does. The report hid
the rest: it printed around "the last event done", which is always the pre-list's mark (recorded at the close, run
first). Fixed: it now lists every event of the stuck work. Since a full barrier after the very first draws already
does not pass, the doubt is now the core itself, not a feature or one late draw. New approach: a core self-test
(`tools/switch/replay/source/prueba_nucleo.cpp`, cvar `fh1_replay_prueba_nucleo`, on by default) that runs before the
frame a ladder of minimal works with no FH1 data, each alone with a full barrier and a 2 s fence wait: barrier, report,
clears, the renderer's work start (fragment barrier + tiled cache off), a triangle, quads, depth-only 1040x1040,
26 varyings, a VS reading the binding-15 storage buffer in and far out of range, and the shadow pass's shape. The
first rung that does not finish names the broken piece; all passing puts the cause in FH1's draws' content.

**Sixteenth console run (2026-10-25): the core passes; the hang is FH1's shadow VS.** All 13 core rungs finished
(barrier, report, clears, the work start, triangle, quads, depth-only 1040x1040, 26 varyings, binding-15 storage
buffer in and out of range, the shadow pass's shape): deko3d, the queue, barriers and the renderer's work start work.
In the frame, with the fixed report: work 1's pre-list, start, the two 80x720 draws (VS 88FE32986A919375, quads) and
their copies and read-backs are all done; the first draw not done is draw 2, the first with VS 534DC79C6F722810 (FH1's
shadow-pass VS: 68 KB of DKSH, 6 s to compile on the console, straight-line code with no loops, 41 registers and no
scratch in the PC build), and every draw after it. Next run: rungs 14-16 draw that exact VS (the package's GLSL, variant
0 as the frame uses) on synthetic data (zero UBOs, pattern or zeroed storage buffer, quads into a depth-only
1040x1040). A hang there makes it the shader's compiled code itself; a pass puts it in the frame's state for that draw
(index buffer, real constants, textures). The compile log lines now also give registers and scratch per shader.

**Seventeenth console run (2026-10-25): the shadow VS runs alone.** Rungs 14-16 drew VS 534DC79C6F722810 (console
compile: 68,352 bytes, 41 registers, no scratch) on synthetic data, including the frame's draw 2 shape (depth-only
1040x1040, 112 quad vertices), and all finished; the frame then hung at draw 2 as before. The shader's code is not
the cause: the real draw's inputs are (its constants, its vertex window data, its PS C065B4B3493D6D8E and texture).
Next run: `fh1_dk_saltar_vs=534DC79C6F722810` (new cvar) skips that VS's draws and logs the first one's primitive,
count, vmin and nonzero shared constant words, so the frame goes on: it either completes (the frame's GPU time, and
the shadow draws are the only problem) or names the next draw that hangs (a pattern across the two).

**Eighteenth console run (2026-10-25): the draw is not the cause.** With `fh1_dk_saltar_vs=534DC79C6F722810`, draw 2
was not emitted at all, and its 'D' mark (after a full barrier) still never passed. Its logged inputs: quads, 112
vertices, vmin 0, pass 1040x1040, nonzero shared words for the booleans, fetch slots and bound fetches (all
plausible). So what hangs is between the last done event (draw 1's resolve read-back, X 15) and draw 2: the new
1040x1040 depth target's creation and first clear (`PrepararDestino`), the pass setup (`EmpezarPase`: restores,
`AntesDe3D`, target bind, pending clears) and the draw's state binds. Next run: steps 10-18, each after a full
barrier, through exactly those (`MarcarPasoBarrera`); the first one not done names the command.

**Nineteenth console run (2026-10-25): it is the draw's state binds.** Steps 10-17 for draw 2 are all done: the new
1040x1040 depth target's creation, first clear, the pass's restores, AntesDe3D, target bind and pending clears. Step
18 (after a full barrier, right before the draw call) is not. So one of `Dibujar`'s state commands for the shadow VS's
first draw leaves the GPU busy (draws 0 and 1 passed the same code). Next run: steps 19-27, a full barrier and a mark
after each group (AntesDe3D, code invalidation, shader bind, fixed state up to the scissor, vertex states, textures,
vertex buffers, the storage buffer window, the index buffer; the constants are between 27 and 18).

**Twentieth console run (2026-10-25): the cause.** Steps 19-27 for draw 2 all done; step 18 not: the hang is the
constants. `Dibujar`'s per-difference path (`fh1_dk_constantes_por_diferencias`, on by default) kept nfsmw's
512-byte shared block (`kBloqueCompartidas`), but FH1-nx's SharedConstants is 1488 bytes: the block was reserved at
512 and 1488 copied into it (overrunning the next reservation), bound with size 512 (the shaders read zeros past byte
512: tessellation kind, bound fetches, viewport size, loop constants), and the first push past byte 512 hung the GPU
with no fault (`dkCmdBufPushConstants` at an offset beyond the bound size). Draw 2 is the first draw of the work whose
differences reach past it (the shadow VS's bound fetch descriptions, words 239-371). Fixed: the block is
kUboBytesCompartidas rounded up to 256 (1536). Next run: normal settings (the baseline's feature flags dropped, debug
barriers off; the diagnostic set is kept as `replay/flags-diagnostic.txt`).

**Twenty-first console run (2026-10-25): the frame replays.** With the shared-constant block fixed and normal settings,
all 12 runs complete with no hang. Per run: 1,656 draws handed over, 101 copies, 280 draws rejected. GPU time per
frame from run 4 on: **45.0-45.2 ms** at 460.8 MHz (run 3: 32.0); CPU (ring walk) 57.7-74 ms; run 0 took 48 s, nearly
all of it on-the-spot shader compiles (no DKSH cache yet). By pass kind over all runs: scene 347.7 ms, copies 26.9,
320-wide 12.4, full-screen 3.0, reflection 2.9, clears 0.9, shadows 0.0 (not categorised as shadows: in "scene").
Rejections per run: causes 101, 103, 108, 102, 114, 4 (primitive types and render target formats not supported
yet): the 45 ms is missing those draws. Against the 33.3 ms of 30 fps the GPU is about 35 % over before
optimisation (step 5); the CPU figure is the replay's walker, not the game's ring thread.

**The missing draws (2026-10-25, built, not yet run).** The 280 rejections per frame were three gaps:
- **Point lists (cause 101, 121 a frame) and rectangle lists (cause 108, 73 a frame):** Renut draws both with host
  geometry shaders (`point_sprite_gs.hlsl`, `rectangle_list_gs.hlsl`), now ported to GLSL in
  `RenderDk::CrearShadersGeometria` and bound for those draws (deko3d geometry stage; the compile worker gained
  `CompilarGeometria`). Rectangles are not culled; the point state (PA_SU_POINT_SIZE, PA_SU_POINT_MINMAX) goes to the
  shared constants at 1312 as Renut fills it. Both shaders compile with the host uam.
- **Resolves from targets other than 8888 (causes 102, 103, 114; their clears were dropped with them):** the frame's
  resolves (`tools/` scratch histogram over the dump): 80 from the 7e3 float scene target into k_2_10_10_10 textures,
  8 depth, 10 from 8888, 1 from 32_FLOAT into k_32_FLOAT, 2 from 2_10_10_10. `Copiar` now takes every target format
  `FormatoDestinoColor` makes, and resolved textures are made as `FormatoResuelta` says (8888 variants RGBA8,
  2_10_10_10 RGB10A2, 32_FLOAT R32F); a format change is converted by the 3D copy or the 2D engine, never the copy
  engine.

**Twenty-second console run (2026-10-25): every draw drawn.** Rejections per frame 280 -> 6 (all cause 6, empty copy
rectangles: nothing to draw). No hang. GPU per frame **52.8-53.2 ms** (was 45; the frame now does its real work), CPU
(the walker) 83-110 ms, run 0 3.5 s (the DKSH cache on the card now covers the frame). By pass kind over the runs:
scene 196.4, "smaller" (targets under 320 wide) 233.0 (0.2 before: the newly drawn point and rectangle lists land
there, about 26 ms a frame), copies 26.0, 320 11.9, reflection 2.9, clears 1.5. The "smaller" share is suspicious
(sprites far larger than they should be, or a full-screen pass per rectangle). Next run: the per-draw GPU profile
(`fh1_dk_perfil_gpu_s=1`, flags only) to name the expensive draws.

**Twenty-third console run (2026-10-25): the per-draw profile.** 47.0 ms inside the draws (1,497 measured). The
"smaller" share of the run totals was a bookkeeping artefact (2.0 ms by draw). The cost: pass 7 (1280x1280 scene
target, 1280x720 viewport) is **19.9 ms in 11 draws** of 24 vertices (VS 58C427094E8808FD; PS 5EC4B991, 70DA6F24,
278E4E2A and others: 1.9-2.8 ms each), stencil-tested (RB_DEPTHCONTROL 08718233: stencil on, Z test on, Z write off),
reading the resolved depth: FH1's light passes, each shading the whole screen. Then pass 70 (482 draws, 7.5 ms), two
full-screen post draws (2.8 and 2.6 ms) and passes 69/73 (~2 ms each). Cause of the light passes' cost: every
FH1 pixel shader carries the alpha test's discard (the function read from the shared constants), so the GPU must
shade before it tests depth and stencil. Fix (as sa2-nx's render/pipeline.cpp): pixel shader variants with 903 =
the alpha function + 1 (uam folds the discard away when the test is off: checked on the PC, `KillsPixels` leaves
ps_5EC4B99138356238's SPH) and 909 = early Z for draws that test depth without writing depth or stencil. Every
pixel shader gets a new variant: run 0 compiles again once.

**Twenty-fourth console run (2026-10-25): no change, and why.** GPU and profile identical (pass 7 still 19.9 ms), and no
shader was compiled: the package is the GLSL before banjo-nx's passes, which does not declare 903 or 909, so the new
values were ignored. The package is now made with the `alpha` and `earlyz` passes applied (all 3,863 + 3 shaders
still compile with uam; docs/shaders.md, "Which GLSL"). Run 0 compiles every pixel shader variant again.

**Twenty-fifth console run (2026-10-25): under budget.** With the package's `alpha` and `earlyz` passes, GPU per frame
**29.2-30.7 ms** (44 ms in runs 4 and 10, the frames the per-draw profile measures), from 53. In the profile, 24.4 ms
inside the draws (was 47.1): the light passes (pass 7, 19.9 ms) left the top list; scene 12.5 ms (was 34.1). No
compile failures; run 0 took 15.5 s (every pixel shader variant compiled once, 64 on the spot logged). This is below
the 33.3 ms of 30 fps at stock clocks, with no tiling, ZCULL or compression work done yet. Not yet checked: that the
image is right (the replay does not save its front buffer yet; the PC's replay of the same dump is the reference).

**Image check, built (2026-10-25).** The replay saves the front buffer's resolved texture after the last run
(`replay/front.bin`: width, height, DkImageFormat, rows; `DestinosNativos::LeerResueltaEntera`), and
`tools/fh1_compare_front.py` compares it with the PC replay's (`.local/dumps/opening-5700.fh1frame.replay.bin`): it
detiles the PC's guest bytes, decodes k_2_10_10_10 and writes pc.png, console.png, diff.png and the mean difference.
The PC side decoded right only as little-endian words with red and blue swapped (the front buffer resolve's
copy_dest_swap): the opening drive's yellow Viper at dusk. The per-draw profile is off again for this run.

**Twenty-sixth console run (2026-10-25): the front buffer is black.** GPU 30.4-30.7 ms. `front.bin` (RGB10A2,
1280x720) holds 0xC0000000 in every texel: alpha 1, no color, not even the HUD. Cause: the frame's last pass draws
into EDRAM base 0 as k_2_10_10_10_AS_10_10_10_10 (format 10), and the last resolve (99 -> 0x1BDB1000, dest format 7,
swap) reads it as k_2_10_10_10 (format 2). `DestinoColor` keyed targets by the guest format, so the resolve got a new
target, cleared at creation. Targets are now keyed by the host format (the same for 0/1, 2/10 and 3/12): one image
per EDRAM base, pitch and storage.

**Twenty-seventh console run (2026-10-25): the HUD, without scene or text.** GPU 31.3-31.7 ms. The front buffer now
shows the HUD's minimap route, arrow and speedometer dial in the right colours (the swap check holds), but the 3D
scene is black and the HUD's text and digits are missing. The log's one texture warning is cause 422: a k_24_8
(depth) texture read from memory, which the texture path does not decode (only resolved depth is sampled). Next
run: every resolved texture of the frame is saved at the end (`replay/resolved/<address>.bin`;
`tools/fh1_compare_front.py --decode <folder>` makes PNGs) to see at which stage the scene goes black.

**Twenty-eighth console run (2026-10-25): the stages.** 72 resolved textures saved and decoded. The scene's first
resolved texture (1C4E1000) is right in its top 256 rows (the yellow Viper, the guardrail, the trees, drawn by deko3d)
and garbage below; the other full-screen stages show the same 256-row bands, and the bloom chain from 640x360 down
is black. Cause: the resolve side of untiling (listed as not done in 1.4). FH1 resolves its scene in three tiles of
256 rows, each later tile with a window offset that maps its rows to EDRAM row 0; the replay draws the scene untiled,
so (1) a later tile's resolve read the top band instead of its own rows, and (2) the first tile's resolve clear wiped
the whole target, later tiles' rows included. Fixed as Pinyon Shift's executor does (`Resolve`): the source rows are
the EDRAM rows plus the band (`BandaDeMosaico`: the negated window y offset), for color and depth; a resolve's clear
that does not cover the target's used rows is done at once on its rows only (`BorradoDeBanda`), as the Xenos clears
only the copied rectangle. Not done: Pinyon's copy-down of the last band when tiling ends (`EndUntiledTiling`).

**Twenty-ninth console run (2026-10-25): no change, and the real cause.** The images were identical to the previous
run. Reading the frame's resolves from the dump (rectangles from fetch constant 0's vertices, window offsets,
destinations): the scene is resolved three times a frame (after draws 1475, 2415 and 2988) as three pieces with
window offset 0, rows 0-256, 256-512 and 512-720, all to RB_COPY_DEST_BASE 1C4E1000 (1280x720, k_2_10_10_10). `Copiar`
moved the base to each piece's corner (GetResolveInfo's 32-texel base), so the pieces at rows 256 and 512 became
textures of their own and 1C4E1000 kept only its top piece; the rest of it was never written (the garbage). The final
1C4E1000 is resolve 98 (the whole post-processed frame), whose pass samples that incomplete scene. Fix: a piece whose
destination base holds a texture of the destination's size goes into that texture at its rows (`piezas_resueltas_`
counts them). The band and band-clear changes of the previous build stay (they are what the Xenos does).

**Thirtieth console run (2026-10-25): still the pieces.** 1C4E1000 unchanged, and the pieces' own textures (1C621000 =
1C4E1000 + 256 rows, 1C761000 = + 512 rows) still exist: the pieces still went elsewhere, or the run was not the new
build. Next run measures instead of inferring: `fh1_dk_volcar_copia=N` logs every copy of the first frame (target,
rows, band, the texture and position it goes to) and, after copy N of every frame, saves the copy's render target
and texture (`replay/resolved/copyN_target.bin`, `copyN_texture.bin`; the decode tool reads RGBA16F now). N = 67,
the first scene resolve's last piece.

**Thirty-first console run (2026-10-25): where the pieces go, measured.** The copy log: the scene's tiles are the
replay's copies 65, 70 and 75: target base 0 (format 3), rows 0-256, 256-512, 512-720 (bands 0, 256, 512: the
walker's state has the later tiles' window offsets), destinations 1C4E1000, **1C621000** and **1C761000**. So D3D
moves RB_COPY_DEST_BASE per tile, by the tiled offset of the tile's first row (checked: DesplazamientoMosaico2D(0,
256, 1280, 2) = 0x140000, (0, 512) = 0x280000), and the previous build's test (a texture at the destination base)
could not match. Fix: a destination with no texture of its own, at a whole 32-row tiled step inside a resolved
texture of the same width and height, goes into that texture at those rows. The snapshot is moved to copy 75 (the
last tile).

**Thirty-second console run (2026-10-25): the tiles land; the scene draw does not cover the screen.** The copy log
shows the three tiles going into 1C4E1000 at rows 0, 256 and 512 (the tile mapping works; the stray textures are
gone). The snapshot after copy 75: the render target (base 0, RGBA16F, 1280x1280) holds the last tile's clear colour
in rows 0-255 and black below, and 1C4E1000 holds, in its top 256 rows only, the car and the guardrail from roughly
screen row 415 on (shifted up), black below. So the untiled scene draws reach only 256 rows (the scissor not
extended) and are placed with an offset: the framing (`CalcularEncuadre`: window offset, the first tile's scissor
extension, the viewport) is wrong for this frame's tiling. Next run logs the first frame's framing once per pass:
first tile flag, window offset, scissor registers, viewport y scale and offset, and the viewport and scissor made.

**Thirty-third console run (2026-10-25): the framing is right; the resolves were not.** The per-pass log: the
scene's passes are framed over the whole screen (first tile, viewport and scissor 1280x720, window offset 0). The 6
"empty copy rectangle" rejections a frame are the scene's tiles: of each of the three scene resolves only one tile
survived (copy 65 = the first resolve's tile 0, 70 = the second's tile 1, 75 = the third's tile 2), because the
tiles' rectangles (already in screen rows) were moved by the window offset and cut by the window scissor of whichever
tile's predicated packets ran last. Fix (as the draws already do untiled): with `RegistrosCopia::alto_destilado` (the
walker sets it), a resolve's rectangle is used in screen rows with no window offset, no window scissor and no band,
and a tile whose destination maps into a whole texture goes to that texture's screen rows. `fh1_dk_volcar_copia`
stays on (9999: the copy log without a snapshot).

**Thirty-fourth console run (2026-10-25): the three scene resolves are the three tiles.** With the screen-rect
change, no copy was rejected and every piece of every group was copied, into 1C4E1000 and a new stray 1C8A1000. The
copy log shows why that was wrong: each group's destination register is a different tile's (1C4E1000, 1C621000,
1C761000): the frame's three "scene resolves" are its three tiles' passes, each carrying every tile's predicated
resolve packets, of which the Xenos runs only the current tile's. With the tile's window offset the other tiles'
rectangles came out empty, which is the hardware's selection; the previous build (65, 70, 75: tile 0, 1, 2) was
right. The walker no longer sets `RegistrosCopia::alto_destilado` (the code stays for later). Open question: at copy
75 the render target held the car in rows 0-255 and black below. Next run saves the target before copies 65, 70 and
75 (`fh1_dk_volcar_antes`): the untiled scene after the first tile's pass, and what is left of it at the later
tiles' resolves.

**Thirty-fifth console run (2026-10-25): the scene target is empty.** The target saved before copy 65 (the first
tile's resolve, right after the untiled scene pass: base 0, RGBA16F, 1280x1280) is 0.0 in every channel of every row;
before copies 70 and 75 it holds only tile 0's clear colour (0.52, 0.08, 0.32) in rows 0-255. So the scene's draws
leave nothing in their target. (The car seen in 1C4E1000's top band in run 32 was the previous run's resolve 98: the
texture is reused by the frame's last pass.) Every image check so far ran after the alpha (903) and early Z (909)
constants: the first suspect. Next run turns both off (`fh1_dk_alfa_constante=false`, new; `fh1_nativo_z_temprana=
false`) and saves the target before copy 65 again: a scene there convicts them; still empty clears them.

**Thirty-sixth console run (2026-10-25): not the speed constants.** With 903 and 909 off (GPU back to 50 ms) the
target before copy 65 is still 0.0 everywhere: the constants are cleared (they are on again). Next run saves the
color targets at the end of the scene's passes (`fh1_dk_volcar_pases`, new: 175 and 268 draw to base 0 as format 12,
191, 274 and 301 as format 3; the log's pass numbers), to see whether anything is drawn and where.

**Thirty-seventh console run (2026-10-25): nothing reaches the scene target.** The base-0 RGBA16F target is 0.0 in
every channel after passes 175, 191, 268 and 274 (301 did not trigger). From the dump: the frame clears its depth
(k_24_8_FLOAT) to 0 and the scene's 456 main draws test GEQUAL (RB_DEPTHCONTROL 087087E7: reversed Z, Z write, stencil
always), so the depth test is not what rejects them; the colour targets are bound (the pass log), so the masks do not
drop them either. Next (built from the edits, pending a build): the passes' depth target is saved with the colour
targets (`pass_depth`, Z24S8 read back as its 32-bit word; the decode tool shows it): depth that holds the scene puts
the fault in the colour output, empty depth in the geometry.

**Thirty-eighth console run (2026-10-25): the cause of the empty scene.** The scene's depth target (base 0x400,
k_24_8_FLOAT) is 0xFFFFFF00 at every texel after every scene pass: depth 1.0, the value `PrepararDestino` gives a new
target, never touched. FH1 uses reversed Z (cleared to 0, tested GEQUAL), and its scene depth is cleared by the
previous frame's last tile resolve; a replayed frame never ran that, so against 1.0 every scene draw failed the depth
test. New targets now start at 0 (colour, depth and stencil), as EDRAM the frame did not clear itself does in the PC
replay. The debug snapshots are off for this run.

**Thirty-ninth console run (2026-10-25): the scene is drawn, upside down.** With new targets zeroed, the scene renders:
1C4E1000 holds the whole opening drive (sky, trees, guardrail, the yellow Viper) but flipped vertically, the HUD the
right way up. (The "car at the top" of runs 32-34 was this flip.) GPU 31.5 ms. Cause: the shaders keep Direct3D's clip
space (+y up, built without a flip), and `CalcularEncuadre` made a positive-height viewport, which on deko3d's upper-left
origin puts +y at the bottom. Fix: the 3D path's rectangle is Direct3D's (top = offset - scale, height = 2 x scale,
negative for the usual negative YSCALE), which the emission already turns into a positive height and a NegativeY
viewport swizzle. Screen-space draws (the HUD) are unchanged. Facing follows: window-space winding is now Direct3D's,
which is what the cull state from PA_SU_SC_MODE_CNTL describes.

**Fortieth console run (2026-10-25): upright, but culling and the final passes.** With the flipped viewport, the
full-screen 8888 mask 1CE2D000 is right and upright (the car, road, guardrail and houses as on the PC), so the 3D draws
now land the right way up; but 1C4E1000 (the last write is resolve 98, the post-processed frame) still shows the
scene mirrored and from underneath (back faces), and the front buffer is black, HUD included: the facing under the
NegativeY viewport swizzle, or the post passes, are wrong. GPU 27.8-28.1 ms. Next run, flags only: the targets
before copies 65 (the HDR scene), 98 (the post-processed frame) and 100 (the frame with its HUD, to the front buffer).

**Forty-first console run (2026-10-25): the scene is right.** The target before copy 65 (the HDR scene) is the opening
drive, upright and framed as on the PC: sky and sun, mountains, pines, the guardrail, the road, the car. Before copy
98 (after the post passes) the image is upside down, and before copy 100 (with the HUD) upside down and garbled: the
flipped viewport is right for the scene's passes and wrong for the full-screen post passes, although XenosRecomp's
shaders all output Direct3D clip space (its screen-space path too: pixel y 0 to clip +1). Not understood yet; to
settle it in one run, `fh1_dk_voltear_y` (new): 0 never flips, 1 always (the previous build), 2 only in passes with a
depth target (the scene has one, the post passes do not). This run: 2.

**Forty-second console run (2026-10-25): mode 2.** Flipping only passes with depth: the scene (before 65) and the
post-processed frame (before 98) are upright and right; the last pass (before 100: HUD, motion blur, the final
composite) has the HUD upright and the scene upside down and blown out. The copy itself cannot flip (texelFetch at
gl_FragCoord). From the pass log, one register separates every pass measured: the scene's passes and the last pass
use Direct3D 9 pixel centres (PA_SU_VTX_CNTL.pix_center 0: the viewport at 0.5) and come out right flipped; the
bloom chain and the composite passes (350, 356: pix_center 1, the viewport at 0) come out right unflipped. Mode 3
(the default now): flip with pix_center 0 only. Why FH1's post passes differ is not understood yet.

**Forty-third console run and the PC ground truth (2026-10-25): FH1 keeps its stages upside down.** Mode 3 left the
last pass wrong too (its HUD now upside down, its scene part unchanged), so the PC replay was made to save the
intermediate textures: sdk-pinyon's frame replay has a new diagnostics cvar, `fh1_frame_replay_dump=<hex address>:
<bytes>,...`, which reads guest ranges back after the frame to `<dump>.replay.<ADDRESS>.bin` (rebuilt into
`out/pc`). Run without the replay script (which now requires a native shader store this seed lacks):

```sh
cd ~/Port/pinyon-shift   # state: tools/run-fh1-render-test.py prepare_isolated_state(.local/render-seeds/fresh, S)
python3 tools/pinyon.py launch --state-root ~/Port/FH1-nx/.local/replay/state --skip-shader-preparation \
    --timeout 240 --json --game-root ~/Port/game_root --build-directory ~/Port/FH1-nx/out/pc --hidden -- \
    --fh1_frame_replay=$DUMP --async_shader_compilation=false --gpu_record_thread=false \
    --fh1_frame_replay_dump=1C4E1000:3768320,1DAC5000:3768320,1CE2D000:3768320,1CA95000:983040
```

On the PC, 1C4E1000 (the post-processed scene, resolve 98; big-endian words, unlike the front buffer) and 1CE2D000
(the mask) are **upside down**: FH1 itself leaves them so and its last pass turns the picture over. So the unflipped
viewport (the original code) was right, and modes 1-3 made the stages look upright and the frame wrong.
`fh1_dk_voltear_y` defaults to 0 now. The PC reference also ran with Pinyon's disable_bloom, disable_motion_blur and
disable_depth_of_field on; the console replay runs those passes (likely the white wash and the car's ghosts in its
last pass), a difference to remove before comparing pixels.

**Forty-fourth console run (2026-10-25): the frame is upright; the stages compared.** Unflipped again: the last pass
(before copy 100) has the scene and the HUD where they belong (the car bottom centre, the minimap bottom left, the
speedometer bottom right), with the sky and trees blown out, the car ghosted and the lower right road black. GPU 31.5
ms. (Correction: Pinyon's disable_bloom / motion blur / depth of field are hooks in the game's CPU code at recording
time; both replays run the same recorded packets, so the comparison is like for like.) All 70 four-byte resolved
textures were dumped from the PC replay and compared (`tools/fh1_compare_stages.py`): the read-back 64x64, the 32x32
R32F and the 8x2 / 8x1 ends of the downsample chains match (0-1.3), 1DE5D000 nearly (4.6); the six 256x256 reflection
cube faces and their chains (40-60), the bloom chain (85-150), the shadow mask 1CE2D000 (117), 1DAC5000 (70), the
scene composite (62) and the front buffer (69) do not. Step 1.4's measurement stands (GPU 28-31.5 ms with every draw
drawn); the image work left is per effect, checkable stage by stage against the PC.

**Step 1.4 closed (2026-10-25).** The go / no-go answer: the opening drive's frame replays on the console with every
draw drawn at 28-31.5 ms of GPU time (under 33.3 ms) before any GPU optimisation; the image is upright with the scene
and HUD in place, and the effects that still differ from the PC (reflection cube, bloom, shadow mask, composite) are
listed above for step 3, checkable stage by stage with `tools/fh1_compare_stages.py`.

## Step 2, in progress (2026-10-25)

**2.1 The SDK: merged, not built.** ShiftGlue (`79d3e6fa`) merged with sa2-nx 1.0.3.1's Horizon layer in the worktree
`~/Port/sdk-fh1nx`, branch `fh1-nx-switch` (staged, not committed). 65 files conflicted (170 hunks); every resolution
and the rule behind it is in [sdk-merge.md](sdk-merge.md): the code generator is ShiftGlue's exactly, the platform
core (threads, clock, timers) sa2-nx's, independent additions both. Next: a host build of the merged SDK, then the
devkitA64 build.

**2.1 The SDK builds for Linux and the Switch (2026-10-25).** Committed on `fh1-nx-switch` (local): the merge, the merge
fixes, and the Switch fixes. The Linux Release build passes; the Switch build (devkitA64 GCC 16.1, `REXGLUE_SWITCH_NO_NVK`)
produces `librexruntime.a`, `librexgpu-fh1.a` and the third-party libraries. Commands and every fix: [sdk-merge.md]
(sdk-merge.md). Notable: `REX_PLATFORM_LINUX` is 1 on the Switch too, so ShiftGlue's newer Linux blocks need a Switch
exclusion (done where the build failed; others may show at run time). Next, 2.2: the title (generated code + Pinyon
Shift's host code) into an NRO.

**2.2 The title NRO builds (2026-10-25).** `tools/switch/build_title.sh` → `out/nx-title/fh1nx.nro` (118 MB; app/
CMakeLists.txt). In it:
- FH1's three generated trees (`generated/`, from ShiftGlue's generator; `tools/switch/fix_generated_pch.py` gives their
  `pinyon_shift_pch.h` the merged SDK's GCC `DEFINE_REX_FUNC`, equal to regenerating). The two facade modules
  (speech, xmedia) are linked in as single objects with their entry points renamed and registered as static modules
  (`app/src/fh1_static_modules.cpp`, sa2-nx's Data_DLL scheme).
- Pinyon Shift's host code, vendored in `app/pinyon` (commit `9331e453`, BSD-3; `app/pinyon/README.md`): the generated
  code calls 199 of its hooks directly, and those reach most of the host. All of it but the PC entry point, app object,
  crash reporters and x86 CPU guard. Switch changes are marked `FH1-nx:` (Horizon thread id; no SDL: the controller
  mapping assistant lists no controllers, the rally audio probe is off).
- `app/src/main.cpp`: FH1-nx's own `ReXApp` (Pinyon Shift's application object is PC-shaped): settings compiled in from
  `app/fh1_switch_defaults.toml` (the SDK's null renderer, logs to file, no asset pack build: the 6.8 GB pack would pass
  FAT32's 4 GB file limit), the player's `fh1nx.toml` written from `app/fh1_switch.toml`, `game_root/` next to the NRO.
- SDK fixes for the link: [sdk-merge.md](sdk-merge.md), "The title links".

Not yet run on the console. To try it: `sdmc:/switch/fh1-nx/fh1nx.nro` with the game in `sdmc:/switch/fh1-nx/game_root/`
(the contents of `~/Port/game_root`, 6.8 GB, loose files), started with a title override (hold R on an installed game)
or a 39-bit forwarder, not from the album. Expected: a black screen (null renderer) and the log in
`sdmc:/switch/fh1-nx/logs/`.

**2.2 First runs on the console (2026-10-25).** Run 1 stopped at start: sa2-nx's Switch plugin loader only accepted the
name `xenos` (now also `fh1`). Run 2 crashed on the first frame: libnx has no thread detach, so `std::thread::detach()`
threw ENOSYS in Pinyon Shift's stall watchdog; `platform::StartDetached` keeps the thread object on the Switch instead
(five sites, one in the SDK's perf code). **Run 3 runs: about two minutes, no crash, the audio plays clearly.**
From its log:
- The image and both facades load from `game_root/`; Pinyon Shift's 16 native replacements install and match; XAudio2 and
  FMOD start (audout buffers carry PCM).
- The null backend runs the guest's GPU packets: 600 swaps every ~28 s in the steady part (~21 swaps/s) with ~47
  shader loads per swap, a 3D scene being submitted (front end / attract), so the title's logic runs.
- CPU (rex_profile.log, 3 cores): ~130 % total; one guest worker (start 0x880692B8, one of the groups of four the title
  creates and finishes repeatedly) at 98 % of a core near the end: real work or a spin wait, to find with stack sampling.
- `simulation.step_gate` (Pinyon Shift's gate): 241 holds, 7 timeouts, 7.9 s held.
Step 2's exit criterion (boots with a null renderer, reaches the title's logic, plays audio) is met, pending a look at
the 21 swaps/s and the busy worker. Next: Step 3, the deko3d renderer in this NRO.

## Step 3: the deko3d renderer in the game

**3.1 The renderer replaces the null backend (2026-10-25).** `app/src/fh1_dk_graphics.{h,cpp}`: a GraphicsSystem whose
provider and presenter are nfsmw-nx's deko3d ones (`fh1_dk_presentador.cpp`, on the SDK's `ViNWindowSurface`) and
whose CommandProcessor subclasses the SDK's (ShiftGlue's, which already runs every CPU-visible packet, as Step 2 showed).
It hands the renderer what the replay's walker hands it:
- `LoadShader`: the microcode identified in the FH1 library once per distinct load (XXH3 of the guest bytes);
- `IssueDraw`: a `PeticionDibujo` from the register file, a later tile's draw dropped (untiled tiling, 720 px:
  the base class's `untile_select_all_` selects packets the way the replay's `PredicadoFuera` does);
- `IssueCopy` (and a draw in copy mode): `RegistrosCopia`; `IssueSwap`: `Presentar` with the SDK presenter;
- generations: bumped from the three register-write overrides, as the Vulkan backend tracks its dirty state.
Selected in `OnPreSetup` (`fh1_renderer = deko3d`, default; `null` gives Step 2's backend). The package and library
are read next to the NRO or from `replay/` beside it. `app/src/fh1_dk_apoyo.cpp` stands in for nfsmw-nx's deferred
report thread and 30 fps guard. Every 600 swaps the log has a `[fh1-dk]` line: draws, copies, skipped tiles, draws
without shaders, shaders not in the library. Not run yet.

**3.2 First pictures (2026-10-25).** The renderer draws on the console; the menus run at ~20-28 swaps/s. Fixed on the
way: `REX_HAS_FIDELITYFX_SDK` now public on `rexruntime` (a title saw a smaller `GuestOutputPaintFlow` than the SDK
wrote: the first paint overwrote the presenter's stack and jumped to 0). Captures (`fh1_capture_every`, decoded by
`tools/fh1_compare_front.py --decode`, which also applies the saved ramp) showed a blown-out scene with correct UI:
- **The resolve exponent bias** (`RB_COPY_DEST_INFO` bits 16-21) was ignored. FH1 resolves its 7e3 scene to
  `2_10_10_10` with -2 and its float bloom/luminance levels with -4 (Pinyon Shift's rendering findings), so the scene
  came out 4x too bright and clipped. `Copiar3D`'s color shader now multiplies by 2^bias on all four channels (the SDK's
  `fh1_native_resolve_memory.cs.hlsl`); a biased resolve always takes it and never the lazy front buffer; a shrinking
  blit cannot apply it (cause 32). The replay never showed this: its guest memory came from the PC dump.
- **The gamma ramp:** FH1 programs the PWL ramp (the front buffer is `2_10_10_10`); it is evaluated into the renderer's
  256-entry table (nearly identity: the shadows a little darker).
- **The text:** the opening's 27-word immediate vertex program is its container's with interpolator 0's export saturate
  cleared (bit 24); identification now ignores the ALU clamp bits (`IgualSalvoSaturacion`).
- Face buttons by letter (`input_xbox_layout = false`), as the player asked.

**3.3 The white picture: clear colours (2026-10-25).** The live title screen and its menus were white but for the
darkest edges, with the UI intact. Found with a title-screen PC dump (`.local/dumps/title-3000.fh1frame`, frame 3000 of
a fresh profile: "PRESS START", the blue Mustang) replayed on the console and compared stage by stage:
- the exposure value (`1FCA6000`, 32x32 `k_32_FLOAT`) was ~1e-17 on the console, 0.0666 on the PC: the game divides
  by it, so the exposure sat at its maximum;
- its source, `1C4E1000`, is on this screen not a drawn scene but three tile resolves-with-clear of a 4x MSAA 7e3
  target cleared to `RB_COLOR_CLEAR = C8521485` (no draws in the tiled section; `/tmp`-style walker in this entry's
  session: copies 0-11), then the post chain;
- the renderer (nfsmw-nx's) decoded every clear colour as 8_8_8_8 bytes: C8521485 became a purple (the band seen
  live), not the 7e3 grey 0.26 (0.065 after the -2 bias). `ColorDeBorrado` now decodes by the target's format, as the
  SDK's VulkanRenderTargetCache does (10-bit unorm, 7e3, halves, 32-bit floats; bytes for 8_8_8_8).
Two earlier guesses were partial: the resolve exponent bias (3.2) was real but not the cause; the live trace caught a
menu frame with no post chain. The replay with a PC reference frame is the faster tool: one console run, deterministic.

**3.4 The title screen is right (2026-10-26).** Found with the title-screen replay against the PC, stage by stage; four
renderer bugs, each hidden by the one before:
- **Repeated clears skipped across bands.** nfsmw-nx's `fh1_nativo_saltar_borrados_repetidos` skipped a clear of
  the same target to the same value with no draw between, keyed on the target alone: each tile's resolve clears its
  own band, so the second and third bands were never cleared (color and depth). `EstadoBorrado` keeps the rows and
  columns a clear covered; a repeat is skipped only inside them.
- **Resolve clears covered whole rows.** `BorradoDeBanda` cleared the copy rectangle's rows across the full width: the
  post chain's small resolve-and-clears (320x192...) wiped the scene's top tile. Now the rectangle only.
- **Exponent bias against exp_adjust.** FH1 resolves its scene with bias -2 and samples it with exp_adjust +2; the
  renderer applied the first and not the second (4x too dark through the exposure chain). A biased resolve now keeps
  its values before the bias in an RGBA16F / R32F image (`ImagenDk::sesgo`); a fetch whose exp_adjust does not undo
  it is reported (cause 33), exp_adjust on memory textures (cause 34) is not applied yet (the PC dumps show other
  pairings: exp_adjust in the shaders is the general fix, a package rebuild).
- **Direct3D's clear quad.** The 27-word immediate vertex program (interpolator 0's saturate cleared) is Direct3D's
  clear-by-draw, paired with the wrapped pass-through pixel shader: identified as its semantic-linked container
  (3.2's clamp tolerance, now removed) it painted the top tile 0. `fh1_wrap_d3d_shaders.py` wraps a vertex program that
  differs from the library only in ALU clamp bits; the package has 3,867 shaders.
- **Shader literals read from the constant registers.** Renut's XenosRecomp reads a `def` literal component with low
  mantissa bits set from the shader's own constant register (banjo_gpu_literals_cbuf), for the renderer to fill as
  Direct3D does at SetShader. Now the library keeps them (`EntradaShader::literales`, from the container's definition
  table), the front ends write them for each draw and restore the registers after (`PonerLiterales`), and the upload
  covers them (`constantes_bytes` was the constant table's highest register: the video's c253-c255, its Rec.709 and
  sRGB curve constants, were never uploaded and the title video came out white).
Earlier in 3.3: clear colours decoded by the target's format. The game's hang watchdog writes `fh1nx_hang.txt`.
Next: a GPU hang after the controller screen, entering the prologue race.

**3.5 The prologue hang (2026-10-26).** Not the GPU: the ring was idle and the main thread waited for ever in
`RtlEnterCriticalSection` on guest address 0x38. `sub_831190B0` opens an object through `sub_83133430`, which fails on
the Switch (0x80004001: the info its interface returns is under 48 bytes), so the handle at this+8 stays 0; the close,
`sub_83119200`, still passes it to `sub_831335F0`, which locks handle+0x38. `app/src/fh1_guest_fixes.cpp` overrides the
two: the close skips a null handle, and the failed open is logged with the interface's vtable and answer (why it fails
here and not on PC is still open). The generator calls `__imp__sub_X` directly, so `tools/switch/route_host_overrides.py`
routes those call sites through the weak names at configure time (what its host_overridden_functions list does).
Past it, the race ran at 0.1 frames/s, which looked like a freeze: the watchdog's "hang" reports were works still
being recorded. Every pixel shader variant the race needs is compiled on the spot the first time (0.1-1 s each;
79 in the first minute, the DKSH cache on the SD card went from 105 to 133 entries), and the diagnostic build's
per-draw GPU timestamps and the 20 s draw-by-draw profile added to it. The diagnostics are out of the defaults
(`fh1_dk_perfil_gpu_s = 0`); the cache makes later runs faster. Trees drew their cards' backgrounds: FH1's foliage
uses alpha to mask (RB_COLORCONTROL bit 4), which the renderer ignored; it is now an alpha test at 0.5
(`ControlColorEfectivo`, fh1_dk_dibujos.cpp), the PC build's fh1_stable_alpha_to_coverage threshold at one sample.

**3.6 Shaders compiled on the PC (2026-10-26).** `tools/dksh_precompile` (host build: `cmake -S tools/dksh_precompile
-B out/host/dksh_precompile -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C out/host/dksh_precompile`) compiles the
package with the host uam into the renderer's DKSH cache: every vertex shader, every pixel shader with alpha function
8, 7 and 5 (903 = no test, GEQUAL, GREATER: the first race used 8 and 7) and early Z off and on. 7,401 variants in
2 minutes on 8 jobs, 29 MB: `dksh_precompile out/switch/shaders/deko3d_glsl.bin out/switch/dksh/shadercache_dksh.bin`,
next to the NRO on the card. `--check <cache/fh1_dksh.bin from the console>` compares the console's entries with the
PC's bytes (not run yet). The renderer loads both files (the console's entries win) and saves only its own
(`cache_propia_`). A shader still missing (a vertex shader whose inputs the draw rebuilds, another alpha function)
compiles in the background and its draws are skipped until the next swap (cause 61) instead of stopping the ring.
After the first run with it (sa2-nx's shader notes, "Step 2: shaders for deko3d", read alongside): the compile worker
at nfsmw-nx's 0x3B never ran during the race (in this SDK the guest threads busy-wait at the default 0x2C; sa2-nx's
own guest threads sit at 0x3A-0x3B, so there it had time): one background compile in two minutes, 475,000 draws
skipped, the deer and the cars missing. It is at 0x2B now. A draw waiting for its shader no longer rebuilds the
variant's text (`esperando_compilacion_`). Each variant the console compiles is appended to
`cache/fh1_variants.txt` ("V|P hash id=value,... remaps"), which `dksh_precompile --list` compiles on the PC; the
cache and the list are written with fsync (a game closed with HOME kept neither). `fh1_dk_conservar_resueltas` is on.
The precompiled cache also has every pixel shader with constant 903 at 0 (the alpha function read at run time:
`fh1_dk_alfa_constante = false`), 9,728 entries, 36 MB: the guide's Traps has the alpha pass flattening SA2's
textures through the early depth test, a suspect for the race's lighting that one setting tests.
Reflections: the cubes made from resolved faces (nfsmw-nx's car environment) took RGBA8 faces only; FH1's faces are
biased resolves, kept as RGBA16F, so every cube was read from guest memory, which the faces never reach. Any format
the six faces share is taken now, and a cube whose faces do not make one logs them once.
The race's flat, washed-out lighting and wrong bloom (warnings in its logs, no reference frame yet):
- Gamma and signed fetches (dword 0 bits 2-9, by the x component) were read as unsigned: gamma now samples an sRGB
  image (RGBA8, BC1-3), signed an snorm one (cause 31 / 36 / 40 for what has no such format).
- 1D textures were empty (cause 30): now 2D a texel high, as xenia lays them out; the package has no sampler1D.
- k_16_16 and k_16_16_16_16 targets (signed fixed point, -32..32) were not drawn or resolved (causes 104/105,
  204/205): now float targets holding the shader's value, resolved to float textures with ImagenDk::sesgo -5 (the
  fetch's snorm reads value / 32; the game's exp_adjust +5 undoes it, otherwise cause 33).
The first race capture (swap1800): the road and hills in shadow except a sunlit patch in front of the car. FH1
resolves three 1024x1024 shadow cascades 4 MB apart (1CA95000, 1CE95000, 1D295000: the tiled offset of rows 1024 and
2048) and, by that layout, samples them as one 1024x3072 texture; the renderer kept each piece as a texture of its
own and the fetch found only the first. `ResueltaCompuesta` assembles a fetch larger than the texture at its base
from the pieces resolved at its row offsets (3D-engine copies, once per frame when a piece changed). Not confirmed
yet: a fetch whose size differs from its resolved texture and makes no composite is logged with its size and pitch,
and so is a texture from memory in an unsupported format (the race's one k_24_8).
Not that: no shadow fetch was larger than its texture (each cascade is fetched at its own base, 1024x1024), and the
next captures still had correct shadows only inside a box around the car. The same log had the bloom chain's fetches
at 64x32 and 96x64 sampling resolved textures made 40x32 and 80x64 (nfsmw-nx's narrower-than-pitch rule): resolved
textures are now made at the pitch. For the far cascades, a diagnostic build: every depth copy destination logged
once (rect, source target, band), and the second capture saves resolved depth textures too (`swap<N>_res/`).
Found with the depth copy log: FH1 resolves its far shadow cascades as the four 512x512 quarters of one 1024x1024
atlas at 1D6C5000 (rects 0,0 / 512,0 / 0,512 / 512,512, all with RB_COPY_DEST_BASE 1D6C5000), and the renderer moved
each copy's base to its rectangle's corner, so each quarter was a texture of its own (1D6D5000 = + tiled offset of
column 512, 1D8C5000, 1D8D5000) and the atlas held only the first: shadows only near the car. A depth copy now goes
to the texture at RB_COPY_DEST_BASE at its rectangle's own place, and a destination at a 32-row step inside another
depth texture of the same size goes into it (the scene depth's three 256-row tiles were three textures too).

**Review against the deko3d guides (2026-10-26, `~/Port/docs/Deko3d-docs`).** Checked against HowToDeko3d.md's WWHD
pitfalls and the renderer guide's traps:
- tile height bug (3): `ArreglarTamanoDeTesela` before every layout; y up and no negative viewport (2): as on the
  title screen; depth textures (D,D,D,1) (4): resolved depth is viewed RRRR; polygon offset (8): no clamp passed,
  Xenos offset x 2^24 and scale / 16 as the Vulkan path; clears and scissor (9), code memory (11), vertex buffers bound
  one per call (17), joined threads (18): in place.
- uam dynamic component index (12) and non-constant integer division (13): none of the 3,863 GLSL use the first, and
  uam's log has no division warning.
- compile worker priority (16): 0x3B starved here, now 0x2B (3.6).
- sRGB render targets (5): none used (k_8_8_8_8_GAMMA is stored as written; FH1's front buffer is 2_10_10_10).
- the alpha pass trap: testable with `fh1_dk_alfa_constante = false` (cache has the variants).
Against Renut's own renderer (reNut `render/format.cpp`): it reads gamma textures as UNORM (no sRGB) and keeps k_16_16
/ k_16_16_16_16 targets as SNORM; FH1-nx follows xenia and the hardware instead (sRGB; float with sesgo -5). The
translated shaders apply exp_adjust to vertex fetches only: a texture fetch's exp_adjust (fetch dword 3) is the
host's to apply, and the renderer does not (causes 33/34). Its textures are now logged (address, size, format,
exponent) to decide how: an HDR texture stored with an exponent would explain the race's missing warm light.

**Compared with reNut, masseffect-nx and sa2-nx (2026-10-26).** From the race frame's dump (opening-5700, a scan of
its register stream): FH1 uses no render target exponent bias (RB_COLOR_INFO bits 20-25: 0 on every draw) and no
k_16_16 targets in that frame; its environment cube's faces (1C879000.., resolved with bias -4) are sampled with
exp_adjust +4, which cancels; its 1280x720 scene (1C4E1000, bias -2) is sampled with +2 by 78 draws and with +1 by
50, which does not. Changes:
- `ResueltaEscalada`: a fetch whose exp_adjust does not undo its resolved float texture's bias samples a copy scaled
  by 2^(bias + exp_adjust), made once per resolve (cause 33 for what is left).
- k_16_16 / k_16_16_16_16 resolves: masseffect-nx's me_fixed16_spirv.h (from xenia's resolve.xesli) has the Xenos
  unpacking the fixed-point value, applying the bias and packing an unsigned fraction, saturated: they now go to
  UNORM16 textures written by the 3D copy with the bias as its scale (my sesgo -5 was wrong).
- Not taken: reNut reads gamma textures as UNORM and ignores exp_adjust; masseffect-nx decodes gamma and biased
  signs in its shaders (packed in the descriptor words) and also ignores exp_adjust. FH1's translated shaders have
  no sign decode, so the sRGB/snorm host formats stay.

**Review of `~/Port/docs` (sa2-nx's docs, 2026-10-26).** Applied: sa2-nx's `sa2_native_linear_fetch_not_resolved`
(enhancements.md): a fetch looks for a resolved texture only when it is tiled and not block-compressed (the Xenos
resolves into tiled color/16/32-bit/depth layouts only); a texture the CPU loaded where a resolve once wrote is read
from memory instead of the stale resolved image (sa2-nx: a HUD box lost its fill). The cube path follows the same
rule. In the race frame's dump nothing hits it (2 linear textures; no compressed fetch on a resolve address), so it
guards against stale resolves across frames, not a picture difference in that frame. Checked and not applicable:
the partial-resolve rule (`sa2_native_partial_resolve_inside`: FH1-nx's folds already require the texture's
declared size), memexport (no FH1 shader uses it), SharedConstants (every word FH1's GLSL reads is filled; the pixel
origin at 1344 stays 0, right for untiled drawing), reordered vertex fetches (0 unidentified loads in the logs).

**Pinyon Shift's "dark world" (docs/NATIVE_PORT_BACKLOG.md, NP-12.4).** On its Vulkan backend the world came out
too dark because the SPIR-V translator read a texture's exponent adjust from fetch word 4 (the LOD bias) instead of
word 3; the first divergence of its resolve dumps was the reflection cube's mip chain. In FH1-nx the word is right
(dword 3, bits 13-18) and the translated shaders do not apply it (the renderer pairs it with the resolve bias, 3.6).
Its other two findings: derivative-based cube fetches with explicit gradients picked other levels on Nvidia (FH1's
GLSL samples cubes with `texture` and `textureLod`, no gradients) and predicated jumps splitting pixel quads (a
hang on Nvidia; not seen). What it pointed at: FH1 resolves its environment cube's whole chain (256x256 to 1x1,
every face of every level, at dir_mips + the level's region + face x stride) and 158 cube fetches use `textureLod`
at a constant's blur level; the renderer built the cube from level 0's faces only. The cube of resolved faces now
takes every level whose six faces are resolved (`kNivelesCuboResuelto`, per-level face versions).

**Installer page (2026-10-26, docs/installer.md).** A page like nfsmw-nx's (`../fh1-nx-installer`): from the
player's ISO or folder it makes `fh1-nx.zip` with the NRO, `game_root/` and the two shader files, built in the
browser by the PC build's own chain: XenosRecomp, DXC (0d3ee6b5, the PC's 1.9.2607), SPIRV-Cross, zstd and LZX built
for WebAssembly (`tools/installer_wasm/`), and the GLSL scripts under Pyodide. Every step matches the PC build byte
for byte, and from the ISO in Node both files come out with the PC's SHA-256. The page refuses them otherwise.
Found on the way: colorado/bin.zip's directory holds 230,057 entries behind a 16-bit count of 33,449. Not yet tried
in a browser (none on this machine) and not published.

**Biased-signed textures (2026-10-26).** The shaders were checked complete first: the console logs show 0 draws
without a vertex or pixel shader and 0 programs outside the library over 1.25 million draws, and none of the shader
rejection causes. The lighting is the renderer's. A fetch with the biased sign (2: 2 x unorm - 1) was read as plain
unorm; in the race frame that is a 128x128 DXN normal map (x and y biased), so its normals leaned one way. It is now
uploaded as snorm with the top bit of each component flipped (for BC4/BC5, each block's endpoints), which keeps
every block's mode: checked on that texture's 32,768 texels, max error 0.0057 against the exact decode
(`SesgadaAConSigno`). Only when every component of the format is biased; otherwise cause 40 as before.

**The shadow clears (2026-10-26).** The biased-texture build changed nothing visible. Its swap1800 capture against
the PC replay of the race (opening-5700): the PC frame is lit warm with tree shadows; the console's road and hills
are in shade except a few streaks, and its sun mask (1CE2D000) says the same. The resolved cascades held depth only
in a few column strips and 0 elsewhere. From the dump: FH1 clears each cascade's 1040x1040 depth target (base 2D0,
1x) with one rectangle at pitch 520 in 4x MSAA (RB_SURFACE_INFO 08020208), which covers the same EDRAM, and its
scene depth (1280, base 000) with one at pitch 640. The renderer ignored MSAA and keyed targets by pitch, so the
clears went to targets of their own and the cascades were never cleared. A 4x MSAA depth-only draw whose depth base
has a 1x target of twice the pitch is now drawn into it with the pass scale at 2 (viewport and scissor doubled). Not
yet seen on the console.

**The cockpit view (2026-10-26).** The shadow-clear build brought the sun back (the race's capture: sunlight, car and
tree shadows; the GPS route green again). In the cockpit camera the windows showed a flat grey, only the interior and
the mirror drawn. The first suspect is that build's MSAA redirect, which took every 4x depth-only draw: it now takes
only the clear (a rectangle list, depth test always, depth written) and logs each redirect once. Also in that log: one
vertex shader not in the library (B1818FA8F2E71EAA, 192 dwords, 2 draws a frame from the cockpit camera on, likely
the driver's hands, whose 192-dword programs share its first dwords); a missing vertex shader's microcode is now
written to `captures/vs_<hash>.bin`.

**The driver's hands (2026-10-26).** The missing vertex shader of the cockpit camera (B1818FA8F2E71EAA, 192 dwords;
its microcode saved by the console to `captures/vs_<hash>.bin`) is the DriverHands effects' program (DiffNormSpec /
Wristband) with its six vertex fetches in another order: Direct3D sorts a declaration's fetches by stream offset (2,
3, 4, 6, 8), each keeping its destination register. `Identificar` compared fetches in place; it now also tries the
loaded fetches put back where the container has the one with the same kept dword 0 (`EnOrdenDelContenedor`).
`fh1_dk_entrada.cpp`'s Describir already found each element's fetch by register. Host test: the hands identified;
the opening frame still 123/123 vertex and 134/134 pixel. The cockpit's grey windows: not explained yet. The cockpit
dump (`cockpit-5620.fh1frame`) turned out to be a chase-camera frame (the dump's frame number runs ahead of the
scenario's), and the console's capture run caught no cockpit frame.

**The cockpit's grey windows, narrowed (2026-10-26).** With the hands fixed, the console's cockpit captures (swap4500,
swap5400) with their resolved textures: the scene before any post pass (1C4E1000) already has flat grey windows and
the scene depth (the depth copy at 1DAC5000) holds nothing there (the cleared value): the world outside is never
drawn into the main scene in the cockpit camera (the mirror, a pass of its own, has it). Not fog, not depth
precision, and no draw rejected (only cause 6, as in the chase camera). Next: a frame dump of the cockpit camera made
on the console: the title NRO now records one (Pinyon Shift's Fh1FrameDump, a CPU-memory mirror) when both stick
clicks are held, to `captures/frame_<swap>.fh1frame`, for the same register reading as the race frame's.

**The cockpit's grey windows: found (2026-10-26).** A cockpit frame dumped on the console (L3 + R3, frame 1418) and
replayed there came out grey with the normal flags and with every nfsmw-nx shortcut off: the cause is in the frame.
The depth pre-pass has the world in the windows (depths of 0.0002-0.002: the cockpit camera's near plane is close),
so only the main colour pass loses it. After the interior (stencil 3), the cockpit resets the depth with a rectangle
list (dctl 087005F7: depth always, written, 1.0 from a viewport z scale of 0): front stencil "not equal 3" (outside
the windows and interior), back stencil "always" (backface_enable, RB_STENCILREFMASK_BF ref 0). Rectangles are not
culled (either winding), and the renderer gave a back-facing one the back stencil: the reset covered the windows,
nearer than the world. On the Xenos points, lines and rectangles are not polygons and always front-facing (xenia's
IsPrimitivePolygonal): they now take the front stencil on both faces.

**The race frame against the PC, stage by stage, after the cockpit fix (2026-10-26).** Console replay of
opening-5700 compared with the PC replay's textures (`tools/fh1_compare_stages.py`): the front buffer 12.6 of 255
apart; the shadow cascades, the cube and the bloom levels equal; the sun mask 1CE2D000 91.6 apart, its blue and alpha
0 on the console (255 and ~75 on the PC). FH1 clears that mask (colour 2D0 and the stencil at pitch 1280) with one 4x
MSAA rectangle at pitch 640 that writes colour and stencil (dctl 00008701), and the post chain's target (colour and
depth, pitch 1280) with one at 640 too; the redirect took depth-only clears with depth written only, so these went to
targets of their own and the mask was never cleared. The redirect now takes any 4x MSAA rectangle list whose targets
all have a 1x twin of twice the pitch. The user's report this run: dark far shadows, black smears, black lines in the
road, blur and shadow stuck on screen; the cockpit camera's world is back (captures swap2700, swap4500).

**nfsmw renamed to fh1 (2026-10-26).** The renderer's files, namespaces, settings, macros and log tags from nfsmw-nx
are fh1 now (`src/renderer/fh1_*`, `fh1::nativo`, `fh1_*` settings; mentions of nfsmw-nx as the code's origin stay).
A player's `fh1nx.toml` with the old `nfsmw_*` keys is rewritten once at start (app/src/main.cpp,
MigrarNombresAntiguos; logged as "config: N setting(s) renamed"). The DKSH cache's small file is
`cache/fh1_dksh.bin` now (rebuilt on the first run; the big `shadercache_dksh.bin` is unchanged). Checked: both NROs
and `dksh_precompile` build; the host identification test gives the same results (opening frame 123/123 and
134/134, the driver's hands found). The repository is under git from this point (baseline commit before the rename).

**Player settings file (2026-10-26).** `app/fh1_switch.toml` (written as `fh1nx.toml` next to the NRO when there is
none) now lists the settings a player can change, commented out with their values: the FPS cap, anti-aliasing, the
colour filters, the button layout, the log and the captures. Found on the way: nfsmw-nx's settings code was compiled
in but never wired up. `VigilarAjustesEnVivo` was not called, so `fh1_antialiasing` and the colour filters were
never read (FXAA could not be turned on); it is called at the renderer's setup now. `AplicarAjustesGraficos` (video
mode, clocks, NFS: Most Wanted's resolution table) stays unused. `fh1_limite_fps` is FH1-nx's own now: "30"
(default), "60" or "unlimited", applied at each swap by `LimitarRitmo` (the ring thread waits for the frame's slot;
a slower frame keeps its time). Measured before: gameplay 18-23 FPS, menus about 50. Not offered: a higher docked
resolution. FH1 draws at 1280x720 only, and nfsmw-nx's 1080p went through its game's own mode table; here it would
take scaling every render target, copy and fetch, at 2.25x the pixels for 1.7x the docked GPU clock.

**Optimization: where the time goes (2026-10-26).** The user's play logs were taken overclocked (the profile says
CPU 2397, GPU 1152, memory 1600 MHz): 18-23 FPS in free roam even so. There the thread "GPU Commands" (the PM4 ring
walker and the renderer recording deko3d commands) used 84.5 % of a core at 2.4 GHz, the game's busiest threads
30-37 % each, and the GPU sat idle 20-50 ms a frame between works: the ring thread is the limit. The renderer costs
about 9.5 us a draw at 2.4 GHz (setup 1.3, textures 1.1, state 1.4, vertices 2.4-3.0, constants and draw 2.0) for
about 2,000 draws handed over a frame; the game also loads about 3,900 shaders a frame. At the target clocks the
race frame's replay takes 44 ms of CPU (the ring thread alone) and 41 ms of GPU, against 33.3. Its GPU split by
category is not trusted yet (copies 30.7 ms a frame: the category timestamps likely charge the draws after a copy
to it). Next: the replay with `fh1_dk_perfil_gpu_s = 1` (GPU time draw by draw) and `fh1_dk_informe_s = 0` (new:
the renderer's report every frame, with the CPU split per draw), and a play session at stock clocks with
`switch_profile_stacks` (where the ring thread's time goes, by function).

**Optimization: stock clocks measured (2026-10-26).** Free roam at CPU 1020 / GPU 460.8 / memory 1331 MHz:
- 19-28 FPS at first; then 4-9 FPS for about 170 s while the console compiled about 67 shader variants (the compile
  worker at 100 % of core 0, 2.5 s a shader; 613,269 draws skipped by cause 61, the user's invisible cars and stray
  blur), then about 10 FPS in a heavier area with the three cores full: the ring thread ("GPU Commands") 82 %, the
  game's threads about 1.8 cores (82FB4AF8 50 %, 8255AE10 47 %, 825A6320 40 %, ...), XMA 16 %.
- The game's busiest thread needs about 18 ms a frame at 2.4 GHz and 45 ms at 1 GHz: real work, which alone caps the
  game near 22 FPS at stock clocks. 30 FPS needs the translated code faster (porting guide 9.1-9.3), not only the
  renderer.
- The race frame's replay at stock clocks: renderer 12.8 us a draw (vertices 4.24, constants and draw 3.36, state
  2.23, setup 1.53, textures 1.35) for 1,501 draws, about 19 ms; the whole frame 43-64 ms of CPU (walking the PM4 and
  register writes are the rest). The geometry cache hashes about 6 MB of vertices a frame. GPU about 42 ms: 31.6 ms
  inside draws (the scene pass 7.2 ms in 482 draws; full-screen post passes about 10 ms, one of them, PS n2291, 3.35 ms
  alone), the rest copies, clears and barriers.
- The rename to fh1 had left the console's own DKSH cache (cache/nfsmw_dksh.bin, 216 entries) unread: fixed. The
  car shaders' variants are not in the PC-made shadercache_dksh.bin; the console's cache/fh1_variants.txt lists them
  for `dksh_precompile --list`. The installer's zip has no shadercache_dksh.bin at all: a new player compiles every
  variant on the console.
Plan, by expected gain: the variants into the precompiled cache (and a DKSH cache the installer can make); the code
generator's register-locals options (non_volatile_as_local, non_argument_as_local: supported by sdk-fh1nx's codegen,
off here), LTO and PGO, then native versions of the hottest game functions, from a stack-sampled profile; the
renderer's per-draw cost (the geometry hashing first); the post passes and copies on the GPU.

**CPU levers already measured by Pinyon Shift on FH1 (2026-10-26).** Before changing the code generator: Pinyon Shift
measured `non_volatile_as_local` globally on FH1 (NEXT_LEVEL_RESEARCH.md NL-1.4): correct but 20-27 % more cycles on
the render and simulation threads, `.text` 55.6 to 92.3 MB; off. The per-function form is on for 19 hot physics
functions (`register_locals_functions`, NN-5.1: -28 % instructions there). Clang PGO (DEVELOPMENT.md, NN-1.4,
RECOMP_OPTIMIZATION_SURVEY.md E2) and ThinLTO: no consistent runtime gain on the desktop or the Odin. FH1-nx's Switch
build is GCC (devkitA64), where sa2-nx's PGO gave about 15 %, so GCC PGO and LTO stay worth one console A/B each,
after natives of the hottest functions from a stack-sampled console profile (porting guide 9.3).

**The ring thread at stock clocks, by function (2026-10-26).** First stack-sampled console profile
(`switch_profile_stacks`, free roam, 1020 MHz; the run was the 7f5356d NRO, whose ELF a rebuild reproduced byte for
byte: builds are deterministic, and each tested build's ELF is kept in `.local/elf/` from now on). "GPU Commands":
register writes about 38 % (the SDK's WriteRegister 16 %, WriteRegistersFromMem 7.8 %, FH1-nx's WriteRegister 7.6 %,
IsKnownRegister 4.3 %), EmpujarDiferencias 9 %, Dibujar 7 %, XXH3 6 % (shader loads, geometry), the packet walk about
10 %. Shader constants (SET_CONSTANT, LOAD_ALU_CONSTANT: thousands of runs a frame) went register by register through
two virtual WriteRegisters each, since the base class's bulk path leaves constant runs to the backends; FH1-nx's
WriteRegistersFromMem now stores a run inside the constant range in one swap-copy (its Tocar already covers the run;
a constant write has no other effect). Game thread 82FB4AF8: sub_8300D580 17.5 % (a large float and vector routine),
sub_82FB76C0 8.4 %, sub_82F496F8 8.0 %, sub_8301CC08 7.2 %: candidates for `register_locals_functions` (NN-5.1) or
natives. The game threads' stacks do not walk (generated code is built with -fomit-frame-pointer): use pc self time.

**Ring thread round 2 (2026-10-26).** Shader constants pushed by marks (`PeticionDibujo::constantes_sucias`,
`EmpujarSucias`, `fh1_dk_constantes_sucias`): the command processor marks every vec4 constant it writes and the
renderer compares and pushes only those within what the draw's shaders read. Replay of the race frame at stock
clocks, A/B: 43.5 ms of CPU both ways (its walker marks only real changes, so it never rescanned much) and
byte-identical front buffers. Free roam at stock clocks (the console's 1 s intervals, CPU time from the kernel): the
ring thread from 57.9 to 41.5 ms a frame, EmpujarDiferencias from 12 % to about 5 %; with the new
shadercache_dksh.bin (9,837 entries), no draw waited for a compile (cause 61: 0). Then: LoadShader compares a reload
with the bytes its address held last time before hashing (XXH3 was about 15 % of the ring thread, ~2.7 MB a frame
from shader loads), the constant runs are swapped with NEON, and Tocar marks constants a word at a time.

**Checked against nfsmw-nx's performance history (docs/performance-history.md there).** Its race went 16.1 FPS
(first stock-clock measurement) -> 26.0 (GPU work 60 to 33 ms) -> 30.3 (ring thread per-draw cost, GPU at 460.8 MHz,
the game's Direct3D busy-waits replaced by real waits) -> about 34 (direct calls, LTO, PGO, function ordering) -> 35.4
(native front-end functions). FH1-nx: the GPU is at 460.8 MHz (the logs' clocks line); the ring thread is the round
in progress (57.9 -> 41.5 ms a frame so far); FH1's game threads show no spin in a host wait (their waits are a few
% of their samples; 825A6320 is spread over 0x8241-0x8245, the game's Direct3D layer at work); direct calls are on;
next after the volatile round: function ordering, then LTO and PGO (GCC), then natives of the hottest functions. Its
lessons stand here too: stock clocks only, check the log for what the config really ran, and watch frames over 33.3
and 50 ms, not only the mean.

**Guest memory without volatile (2026-10-26, porting guide 9.1).** sa2-nx's `pch_no_volatile.py`, `loop_barriers.py`
and `find_self_loops.py` (now in `tools/`, run by `tools/codegen_post.sh` after each codegen) and `REX_PLAIN_STACK`
for the generated code: guest loads, stores and stack accesses are no longer volatile (masseffect-nx measured
+15-20 % FPS), with a compiler barrier at 35,361 of 44,534 loop headers. The NRO went from 120.4 to 116.7 MB. The
self-loop check against the classic build found one new infinite loop: sub_82C0A468 polls an overlapped I/O status on
its own stack (96(r1) while it is 997, ERROR_IO_PENDING), which another thread writes, and loop_barriers.py did not
count stack loads as memory reads (sa2-nx has no REX_PLAIN_STACK). With REX_STACK_LOAD counted: 59 self-branches, 22
in recompiled functions, all of them in the classic build too (one of its 23, sub_830B7050, gone). Not yet run on the
console; `FH1_GUEST_VOLATILE=ON` is the A/B build.

**The visual breakage bisected (2026-10-27).** The no-volatile build drew exploded vertices and broken textures and
text (faster). Builds on the console: A (guest accesses without volatile, stack volatile) broken; B (guest volatile,
stack without) broken; C (everything volatile, the loop barriers and 3cb23b1 kept) broken, with the shader reload
cache on and off; D (C without the loop barriers) right, with 3cb23b1's NEON copy and word marks on and off. So the
loop barriers alone break FH1's picture, though they only force memory to be re-read: placed where intended (after
loop labels), cause not understood; without volatile they are required, so the no-volatile change is shelved. The
defaults are D's (FH1_GUEST_VOLATILE ON, FH1_PLAIN_STACK OFF, FH1_NO_LOOP_BARRIERS ON). In A and B the ring thread
took 14-17 ms a frame and the game threads about half their earlier time.
**Function ordering (nfsmw-nx's history step 6).** `tools/hot_order.py` (sa2-nx's) writes `app/hot_functions.ld`
(1,500 functions, 1,010 recompiled, from the A and B profiles), linked with `--section-ordering-file`
(`FH1_HOT_ORDER`, on). FH1's recompiled code is in `.text.__imp__sub_X` (sub_X is a weak alias): the tool now names
both. The hottest game functions now sit in the first 200 KB of .text (sub_8300D580 at 0xa420), _start at 0.
The loop-barrier breakage is not contraction: the broken C and the right D both have 7,641 vector fmla/fmls and
12,795 / 12,802 scalar fmadd-family instructions in recompiled functions (sa2-nx's check_switch_build.py check).
**~/Port/docs/optimising-functions.md read (2026-10-27).** Its method: localized copies of the profile's hot functions
(registers as C++ locals, plain guest memory without volatile, smart sync at calls), changed-only write-backs,
inlined small callees, hand-written natives against the copies, all checked by a verify mode and judged by the next
console profile. Its tools (sa2-nx's localize_native.py; the others are not on this machine) depend on sa2-nx's hook
and guard code and its codegen's shape; FH1's codegen already has the per-function `register_locals_functions`
(Pinyon Shift's NN-5.1, -28 % instructions on its 19 functions). Plan: function ordering (staged), LTO, PGO, then
`register_locals_functions` batches from the console profiles, judged profile by profile; a localized-copy port later
if that runs out.

**Hot functions specialised, round 1 (2026-10-27).** The hotorder build's console profile at stock clocks (free roam,
12-14 FPS, the three cores at 310 %): FMOD's mixer thread (sub_82FB4AF8) takes about 42 ms of CPU a frame, half a
core: the SFX reverb sub_8300D580 alone 19 % of it (a per-sample scalar loop over delay lines, about 600 PPC
instructions a sample; mapped with a `-g1` rebuild of its unit, byte-identical to the ELF), the DSP graph mix, the
matrix mix and the MPEG codec (radio and voice) most of the rest. The generated code keeps every PPC register in
`ctx` and stores it back around each guest access. `config/rexglue/analysis/fh1-nx-hot.toml` lists the 55 hottest
functions not yet specialised (pc self time over all game threads, 10 samples or more) for `register_locals_functions`,
`fixed_fp_mode_functions` and `single_precision_functions` (Pinyon Shift's NN-5.1). `tools/compare_functions.py`
compares them between two ELFs: FPCR writes fall to one per call everywhere, memory accesses fall in most, but many
bodies grow (GCC unrolls more once values live in registers), so static size does not decide; the next console
profile does, function by function (samples per frame against the hotorder profile). Same build: the geometry
cache's 64-byte line hash is CRC32 + CRC32C side by side instead of XXH3 (XXH3 was 11.7 % of the ring thread; about
50,000 lines a frame). ELF: `.local/elf/fh1nx-hotlocals1.elf`. Self-loops unchanged. Next: `FH1_LTO` (out/nx-lto).
**LTO build (2026-10-27).** `FH1_LTO=ON` in `out/nx-lto` (the same sources as hotlocals1, plus `-flto
-fno-fat-lto-objects` on fh1nx_recomp and the app, `-flto=2 -flto-partition=balanced` at the link,
`XXH_FORCE_MEMORY_ACCESS=0`): about 45 minutes from clean on 6 jobs, fits in 16 GB. NRO 132.3 MB (121.3 without);
hot ordering kept (sub_8300D580 at 0xa460). Self-loops: 24 against 23, the extra one the guest's own `b .` after a
call that does not return (sub_82C04248's), inlined into sub_82C3F7D8. ELF: `.local/elf/fh1nx-hotlocals1-lto.elf`.

**Console: the LTO build (2026-10-27).** The player ran B (hotlocals1 + LTO): no audio or picture problems, frame rate
felt the same; no profile came back. The last profile (hotorder): GPU 36.5-38 ms a frame with 30-42 ms of it idle
between works, so the CPU sets the pace; GPU copies 17-26 ms of it (about 92 copies a frame) for later. FMOD already
mixes in stereo (Pinyon Shift's fmod.init_stereo ran, result 0) with its native ParamEQ; the mix rate is 48 kHz at
SystemI+1188 (the constructor sub_82F90A00 stores it; no setter in the image), and the native output refuses other
rates, so a lower mix rate would need a resampler there: not done.

**Later-tile buffers replaced by their effect (2026-10-27, `fh1_saltar_buffers_mosaico`, on).** Pinyon Shift's
`gpu_replay_floor_probe` measured the idea on the Odin (decoder 9.26 -> 7.50 ms) but replays buffers whose draws are
kept, so its image is wrong, and it does not hash the memory LOAD_ALU_CONSTANT and IM_LOAD read. FH1-nx's version
(`Deko3dCommandProcessor::ExecuteIndirectBuffer`) acts only where the untiled path drops every draw anyway, a later
tile: a buffer whose packets are all state, constants, shader loads, bins, nested buffers and dropped draws is
captured once (registers written, as end values; shaders bound; bins; nested buffers; the memory its loads read) and,
met again with the same entry bins and the same bytes everywhere (XXH3), applied in one step. A resolve, a kept draw,
any other packet or a register below 0x2000 refuses the capture (4 refusals: that buffer is only decoded). The log's
`[fh1-dk] later-tile buffers:` line every 600 swaps counts replaced buffers and the dwords not decoded. Same build:
the watchdog's phase stamp reads the system tick instead of steady_clock::now (1.1 % of the ring thread).
ELF: `.local/elf/fh1nx-tileskip-lto.elf` (out/nx-lto/fh1nx-lto.nro).

**Ring thread round 3, and PGO set up (2026-10-27).** `src/renderer/fh1_hash_corto.h`: `HuellaCorta` (CRC32C + CRC32
side by side, splitmix-finalised) replaces XXH3 for the short in-memory keys (a draw's vertex-input key, the inputs'
remap key, a shader variant, a texture's fetch words; none is saved: the variant recipes in fh1_variants.txt carry the
constants, not the key), and `CacheDirecta`, a 512-slot direct-mapped pointer cache, sits in front of the hottest
`std::unordered_map` lookups (prime modulo and node chase, about 7 % of the ring thread): info_shaders_, cargados_,
the vertex-input entries, texturas_ and vistas_ (both forget a key on erase, texturas_ empties on eviction) and the
command processor's ultimos_cargados_, which is now emptied past 4,096 addresses (inline loads are keyed by their
ring position and grew without bound). PGO is sa2-nx's scheme (docs/building.md, section 4): `FH1_PGO=generate`
(out/nx-pgo-gen, no LTO: 332 objects in gcov_info, .bss +14.6 MB, NRO 157.4 MB) streams the counts through
`app/src/fh1_pgo.cpp` to pgo/fh1_pgo_<N>.stream next to the NRO; `tools/pgo_merge.sh` (gcov-tool merge-stream and
`tools/pgo_summary.py`) makes pgo/*.gcda; `FH1_PGO=use` in out/nx-lto. ELF: `.local/elf/fh1nx-pgo-gen.elf`.

**The PGO session's log, and every vertex shader on the PC (2026-10-27).** The instrumented session
(logs/fh1nx_001.log, pgo/fh1_pgo_1.stream, merged into pgo/: 332 .gcda) confirms the CPU sets the pace: the GPU idle
30-50 ms a frame between works, the ring never waiting for it. Points for later: clears measured at 26-37 ms of GPU a
frame (maybe timed across the idle gaps), the later-tile buffers 0 replaced all session (675 captured; the build
after it logs why: refusals by cause, changed, other bins), AMB_Red_Rock.fsb not found (0xc000000f), 177 XMA
"cannot resolve logical packet", the step gate's 9-14 timeouts an interval. fh1_variants.txt of that run: 191
variants, all vertex shaders, 11 not in the PC's cache; each one is a shader with the declaration the game drew it
with (the patched fetches' swizzle, 4 a packed 10_11_11 normal or tangent), which the PC cannot enumerate.
So the inputs are now rebuilt from a table (nfsmw-nx's g_InputRemap): `RemapearEntradas(glsl)` rewrites every vec4
input at locations 0-15 as `fh1_entrada(NAME_fh1, n)`, reading a 16-bit code per input (`PalabraEntrada`: remap XOR
identity, packed format, sign, fraction; 0 the identity) from words 372-379, after SharedConstants (g_UboShared
lengthened from 93 to 95 registers; kUboBytesCompartidas 1520, still one 1536-byte block). The draw's
EntradaVerticesDk carries the table (tabla_entradas, replacing clave_entradas) and copies it into the shared words;
packed elements are bound as one 32-bit float whose bits the shader decodes. One text per vertex shader for any
declaration: dksh_precompile applies it to all of them (and ignores the remap part of older lists), 9,728 variants
compile (1,828 VS, 2,039 PS; 440 s on 4 jobs, 39.5 MB), and the console's list adds none. Installed as
out/switch/dksh/shadercache_dksh.bin (the old one .prev); the console's own cache/fh1_dksh.bin VS entries no longer
match any text (dead weight). fh1_entradas_test updated, not run. The installer's wasm build of dksh_precompile
needs rebuilding to match. To check on the console: the picture (normals and tangents of packed meshes above all),
and that fh1_variants.txt gets no new V lines.

**PGO session and the first LTO+PGO build (2026-10-27).** One instrumented session (fh1_pgo_1.stream, 9.4 MB) merged
into 332 .gcda files (`pgo/`); `out/nx-lto` with `FH1_PGO=use` built (NRO 143.7 MB, 22 self-loops, ELF
`.local/elf/fh1nx-pgo-lto.elf`, staged as out/nx-lto/fh1nx-lto-pgo.nro). The instrumented run's log showed two
problems, fixed in this build (their functions keep no profile):
- **The GPU was never raised.** FH1-nx never called nfsmw-nx's `AplicarAjustesGraficos`, and its SDK calls had the
  old Spanish names (RexSwitchApmPedirGpuMhz ...; the SDK has RexSwitchApmRequestGpuMhz, RexSwitchApmApply,
  RexSwitchSaltyNxEnable, RexSwitchClocksReverseEnable, RexSwitchPerfIntervalSwap), so they were not even linked.
  Every profile so far ran at GPU 307.2 MHz except the hotorder one (460.8 with memory 1600: set by something
  outside the game). `fh1::ajustes::PedirPerfilGpu()` (from OnPostInitLogging) now asks for fh1_switch_gpu_mhz
  (460 by default; documented in fh1_switch.toml); the [apm] details still go to stderr only.
- **The later-tile skip never fired** (0 replaced, 675 captured, 128,816 refused or changed): its key held the entry
  bins, which differ in every tile, so tile 2 never met tile 1's capture. The key is now the buffer's address and
  size; a buffer with predicated packets still needs the same bins, and the end bins are restored only when the
  buffer sets them itself. The log line now gives the refusals by reason (packets, registers, kept draws or
  resolves), changed buffers and bins mismatches.
The instrumented run itself (an instrumented NRO at 307.2 MHz): 5-9 FPS, 2,000-2,900 draws a frame, GPU 54-65 ms with
30-57 ms idle; empty copy rectangles (cause 6) about 60 a second.

**First hand-written native: FMOD's SFX reverb, sub_8300D580 (2026-10-27).** The top function of the hotorder
profile (19 % of FMOD's mixer thread, about 8 ms of CPU a frame). Decoded from its listing: an 8-line FDN reverb
(input offset against denormals, the mono downmix sub_8300C100, latched delay lengths and parameters ramped over the
block, two one-pole low passes and a biquad, the pre-delay line, two allpasses, an 8-tap line, 8 filtered delay
lines, a VMX 4x4 rotation pair, per-channel output with a dry mix). `app/src/fh1_reverb_nativo.h` (the kernel, header
only) keeps S's per-frame fields and the [S+500]/[S+504] arrays in locals for the block; the buffers stay in guest
memory in the copy's order. Bit-exact by construction: each fmadds/fnmsubs uses the generated code's own form (float
fma or double fma rounded to float, which differ about once in 2^29), the vmaddfp go through simde as there, the
constant at 0x8227EBA8 is the generated code's folded value, FPCR.FZ off (fixed FP mode, required), the file built
with -ffp-contract=off. It declines (the copy runs) on an overlap of the cached ranges with any buffer, a misaligned
vector array or 6/8-channel input, more than 8 lines, or a range across 0xE0000000.
`app/src/fh1_reverb_nativo.cpp`: the strong sub_8300D580 (route_host_overrides.py routes its caller sub_82FBE8xx),
`fh1_nativo_reverb` (0 copy, 1 native by default, 2 check: copy then native on the same memory, every region compared,
the copy's result kept, "[reverb]" lines; a summary every 2000 calls).
`tools/reverb_test/run.sh`: a host test that extracts the two generated functions from generated/default, builds them
with the pch next to the kernel (g++ on the PC, stubs for the runtime's logger and census) and compares both on random
states (lengths, changed latches, 0-8 lines, 0-12 channels, masks, dry on/off, in-place output, biquad on/off; half
with decaying coefficients): 20,000 cases, 4.1 M frames, 97 % of output samples finite, 0 differences (two NaNs
count as equal: their sign follows operand order). Mutations (an unfused low pass, an off-by-one in the channel loop,
a dropped allpass write-back) fail within the first cases. Host time a frame: copy 443 ns, native 136 ns (x3.3).
Built into out/nx-lto (LTO + the existing PGO profile: the routed caller in recomp.40 and the new file have none).
To check on the console: one session with fh1_nativo_reverb = 2 (no "[reverb] check" lines; the summary's counts),
then the profile of a normal run (sub_8300D580's samples on the mixer thread).

**Hand-written natives, round 2: FMOD's mixing kernels (2026-10-27).** The rest of the hotorder profile's candidates,
judged by optimising-functions.md's rule (a cost a rewrite removes). Written (`app/src/fh1_mezcla_nativo.h`, hooks
in `fh1_mezcla_nativo.cpp`, setting `fh1_nativo_mezcla` 0/1/2 like the reverb's; shared helpers and the check mode in
`fh1_nativo_comun.h`):
- sub_82F496F8 (8.8 % of the mixer thread): a two-path IIR in blocks of 4 samples. The copy splats 8 scalars a block
  through its stack (32 volatile stores, 8 vector loads) and reloads 12 coefficient vectors; the native splats in
  registers and keeps the coefficients in NEON registers (declines if out/out2 could overwrite them).
- sub_83000278 / sub_83000350 (2.7 % each): mono-to-stereo and stereo-to-stereo gain mixes (VMX by 8 frames, then
  a double-fma tail with the caller's double gains).
- sub_82FCD580 (4.4 %): FMOD's biquad, mono / stereo / channel-by-channel loops, each with its own term order (five
  orders, the stereo rest differing between its channels), a shared anti-denormal offset at 0x832C1008. The 6- and
  8-channel loops with every channel on (unused by the stereo mixer) run the copy.
Guest accesses resolve the 0xE0000000 view's offset once a call when every range is on one side (`ConMemoria`);
lvx/stvx are one ld1/st1 and rev32 on arm64 (the first version's memcpy+bswap became scalar code with a stack round
trip: checked in the arm64 disassembly). Host tests (`tools/reverb_test/run.sh`, now two programs): 20,000 rounds,
0 differences in all five functions; host time a unit, copy -> native: IIR 10.2 -> 3.0 ns a sample, mixes 1.7 ->
1.2 ns a frame, biquad 26.8 -> 11.7 ns a frame. The test found one real decline gap (the biquad's output over S+36,
the channel mask the copy re-reads per channel), fixed. arm64 size of the IIR: 183 instructions against 844.
Left, with reasons: sub_82FB76C0 (10 %, FMOD's DSP graph walk: control flow and indirect calls, no compute loop);
sub_8302A1B8 (6.3 %, MPEG synthesis: already one VMX loop, the copy's vector loads cost what NEON's do); sub_8301CC08
(6.2 %, 2,900 instructions of bitstream decoding); the physics thread's sub_82D2F348 / sub_82D36DF8 / sub_82D2EC70 /
sub_82D21DB0 / sub_82D2D730 (5-7 % each: straight-line wheel maths with virtual calls, no loops, already specialised);
sub_82D2B168 (3 %, four 5-sample moving averages a call); the game thread's sub_82D123D0 (4 %, straight-line VMX
geometry): not worth an exact rewrite; the next profile says whether any stands out more.
Built into out/nx-lto with the reverb (LTO + the existing PGO profile): NRO 143.8 MB, staged as
out/nx-lto/fh1nx-nativos.nro, ELF `.local/elf/fh1nx-nativos-lto.elf`, 22 self-loops as before. LTO keeps the five
overrides as local symbols (sub_83000278 at 0x1ca4c0 against its copy __imp__sub_83000278 at 0xa107a0, and so on);
route_host_overrides rewrote the callers in recomp.106, .153 and .170.

**Vertex explosions on the console (2026-10-27, open).** Seen with fh1nx-nativos, with the reworked table build
(fh1nx-tabla2: `fh1_dk_tabla_entradas`, true = the table, now read once at the top of main() with selects; false = the
earlier per-layout variants, RemapearEntradasFijas, kept for this) in both settings, and with fh1nx-pgo-notable (no
table). Not the cause: the table, the tile skip, the FMOD natives, the GPU request (each off), the PC shader cache
(the new one holds the old one's 9,837 entries byte for byte). Logs: no shader or input errors, 0 geometry
disagreements. Next: the console's own cache/ (renamed away), then fh1nx-0954-tileskip (09:54, before the ring
thread round 3) against fh1nx-1102-pgogen (11:02, after it) to place the change.
Placed: fh1nx-0954-tileskip and fh1nx-1102-pgogen draw right; every build from 12:45 on explodes (the LTO+PGO-use
builds). Between them only the GPU request (ruled out at 0), the tile-skip key (ruled out off) and the PGO hooks, so
the suspect is the PGO-use compile itself. Check: the same sources with LTO and no profile, out/nx-lto-nopgo.
The player confirmed the LTO+PGO build in out/nx-lto as the cause. `out/nx-lto-nopgo` (the same sources, LTO, no
profile, configured with -DFH1_PGO=): NRO 132.4 MB, ELF `.local/elf/fh1nx-nopgo-lto.elf`, staged as the SD folder's
fh1nx.nro. PGO is shelved until it is narrowed to the part of the program it breaks (the profile on the recompiled
game, the renderer or the app alone).

**The installer ships the shader files (2026-10-27).** At the player's request the page now only reads the disc
for game_root: the NRO and the three shader files (deko3d_glsl.bin, fh1_shaders.nfsspv, shadercache_dksh.bin) are
published gzipped in its release/ and checked against the manifest; the in-browser chain (DXC, SPIRV-Cross, uam,
zstd, Pyodide) is removed from the page. `tools/installer_release.py <nro>` stages an NRO with its shader files
(docs/installer.md). Tested in Node with the page's package code (update mode, the four files byte-identical);
the nopgo build is staged in the installer's release/, not committed or pushed.

**Public (2026-10-27).** github.com/KazekiKitten/fh1-nx (main) with release v0.1.0 (pre-release: the LTO build
without PGO, its three shader files, the zip for sdmc:/switch/, SHA256SUMS); the SDK branch on
github.com/KazekiKitten/shiftglue-sdk (fh1-nx-switch); the installer page serves the same build and shader files.

**Diagnostic build, and the night picture narrowed (2026-10-27).** The decline log named the reverb's problem: FMOD
places the [S+500] and [S+504] arrays inside S (S+0x198 and S+0xF8; S 4081AD38), in bytes the function never uses
as fields (S+244 .. S+499 but for the two pointers), and S was one cached range S+4 .. S+1451, so every call was
declined (44,000 of 44,000). S is now two ranges, S+4 .. S+243 and S+500 .. S+1451; the host test puts the arrays
inside S in half its cases (S 8 bytes past a 16-byte boundary, as on the console): 20,000 cases, 0 differing, x2.9.
The mixing natives ran (2.9 M calls native, 0 declined; they now log a summary every 20,000 calls in every mode).
The later-tile skip replaced 15 buffers; its refusals by packet: WAIT_REG_MEM 0x3C 141,211, EVENT_WRITE_EXT 0x5A 6,948,
EVENT_WRITE 0x46 5,183, INVALIDATE_STATE 0x3B 2,824, EVENT_WRITE_ZPD 0x5B 172. Now taken: INVALIDATE_STATE (no
effect), EVENT_WRITE (a register write, captured as such), EVENT_WRITE_EXT (its 12 bytes of screen extents kept and
written again), WAIT_REG_MEM as a condition checked once when the buffer is replaced (false: the buffer is decoded and
waits; COHER_STATUS_HOST polls still refuse). L3 + R3 dumps a frame per press, up to 8 a session.
The night picture: the console replay of the user's night dump (frame 2077) against the PC replay (Pinyon Shift's
renderer, a normal sunset): the console's scene is flat and washed out before any post pass (no sun, no shadows,
a green bridge underside, a red sign); the sun mask 1CE2D000 is all black on the console and mostly lit on the PC.
The replay's log: `texture 1D6C5000 1024x1024 format 22: no resolved texture there` (the cascade atlas sampled before
its resolve, k_24_8 not readable from memory: an empty texture, cause 422); the game's log has the same line (logged
once per address). In-game captures at night show the same flat grey ground. Next: whether the game meets it every
frame (a count), and the sun mask pass's inputs.

**Why no-volatile and PGO break the picture: the leads (2026-10-28).** Not FP contraction: the translated code is
built with -ffp-contract=off (the differing fmadd counts are the guest's own fused instructions). Not the guest's
barriers: sync/lwsync/eieio are real fences on arm64 (REX_ARCH_ARM64; sub_829FC900's sync is a dmb in the ELF). Build
C (every access volatile, plus the loop barriers' asm memory clobbers) broke while D (the same without them) did not;
with every guest access volatile the clobbers change only timing and layout, as PGO and the no-volatile build mostly
do: a timing-dependent bug is the main suspect. Its symptoms (vertices, text and textures) are all CPU-written data
the renderer keeps across frames when a sampled hash says it is unchanged (the geometry cache, 1 line in 8; textures,
a sample with 1 recheck in 8 whole). Tests staged: the broken PGO NRO (fh1nx-pgo-broken.nro, from out/nx-lto) with
fh1nx-cachesoff.toml (fh1_dk_geometria_mb = 0, fh1_nativo_huellas_muestreo = 1, fh1_dk_geometria_muestreo = false);
an L3 + R3 dump from it, replayed on the PC and the console, says whether the guest data itself is wrong (the game's
code) or the renderer's use of it; out/nx-novol (guest accesses without volatile, loop barriers on, no LTO) for the
same dump test of the no-volatile breakage.

**The breakage is in the game's data (2026-10-28).** With the caches off (fh1_dk_geometria_mb = 0, full texture
hashes) both broken builds still exploded. Their L3 + R3 dumps (frame_866 from the no-volatile build, frame_911 from
the PGO build) replayed on the PC with Pinyon Shift's renderer explode the same way (shredded HUD text, giant
triangles), while the good builds' dumps (1548, 2206) replay clean: the vertex data and constants in guest memory are
already wrong, so the translated game code computes differently in those builds (deterministic: the HUD text box is
broken from the start). Bisection by generated file: `FH1_VOLATILE_LIST` (app/CMakeLists.txt) keeps volatile in the
listed files of a FH1_GUEST_VOLATILE=OFF build (they skip the shared PCH and include the header themselves);
`.local/bisect/round.sh <list>` builds out/nx-novol with it and stages fh1nx-bisect.nro; lists in .local/bisect
(all.txt: the 247 recomp files). Round 1: r1.txt, files 0-123 volatile.
The first bisection (volatile per file, out/nx-novol) was invalid: its rounds kept the loop barriers on everywhere,
and build C had already shown the barriers alone break the picture, so every round (6) came out broken. Redone on the
barriers: out/nx-title (build D: volatile, barriers compiled out) with `FH1_BARRIER_LIST` (app/CMakeLists.txt: the
listed files get -UREX_LOOP_BARRIER after the target's -DREX_LOOP_BARRIER()=, no shared PCH) and
`.local/bisect/barrier_round.sh <list>`; a broken round can only come from a listed file. Round b1: files 0-123.
Barrier bisection result (2026-10-28): b1 0-123 broken, b2 0-61 broken, b3 0-30 broken, b4 15-30 broken, b5 15-22
broken, b6 15-18 fine, b7 19-20 broken, b8 19 fine: the loop barriers of generated/default/pinyon_shift_recomp.20.cpp
alone break the picture (61 of its functions have barriers). Next: the same inside the file
(.local/bisect/fn_barriers.py turns the barriers of listed functions into REX_LOOP_BARRIER_ON(); fn_round.sh).
Function bisection (2026-10-28): f1 31 functions broken, f2 the first 16 fine, f3 17-24 broken, f4 four broken, f5
sub_82A7B3C4 alone broken. **The culprit is sub_82A7B3C4**: the game's bulk copy from an unaligned source (its memcpy,
sub_82A6DAD0, aligns the destination to 128 and copies whole 128-byte blocks with sub_82A7B0A0 for a 16-byte aligned
source and with sub_82A7B3C4 otherwise; under 256 bytes and the rest with sub_82A7D730). Its generated form is
22,000 arm64 instructions of 128-bit shuffles through ctx (lvx, vperm, stvlx as byte loops; v64/v65 and r30/r31
saved below r1); with the barriers GCC allocated it differently (d8/d9 saved: callee-saved FP registers in use), and
the copied data came out wrong. `app/src/fh1_copia_nativa.cpp`: a strong sub_82A7B3C4 that copies the same bytes
(memcpy over the host view; declines for a size not a multiple of 128, a destination not 16-byte aligned, overlap,
or a range across a host-offset boundary), routed (route_host_overrides 82A7B3C4), `fh1_nativo_copia` 0/1. Test: the
full no-volatile build with it (out/nx-novol, no volatile list, barriers on), fh1nx-novol-fix.nro.

**The no-volatile build with the native copy works (2026-10-28).** fh1nx-novol-fix.nro (out/nx-novol: guest memory
without volatile, loop barriers on, no LTO, sub_82A7B3C4 native): the player reports the picture fine. Its profile,
free roam at 10-14 FPS, CPU total ~310 % (three cores full), CPU per frame by thread: the ring thread 61 ms, 8255AE10
38, the physics workers (82C0C8C8, 11 threads) 33, FMOD 82FB4AF8 30, 825A6320 29, NativeDecode 82E4B478 13, XMA 10:
249 ms on three cores. Against the ring thread (unchanged code), the game threads cost about 30 % less than in the
fix1 session (8255AE10 0.85 -> 0.62 of the ring thread, physics 0.76 -> 0.54, FMOD 0.80 -> 0.49), but the frame rate
did not move: the cores stay full and the ring thread alone needs 61 ms a frame (flat: geometry hashing 1.7 %, the
draw 1.4 %, register writes, packet decode). Next: the same with LTO (out/nx-lto-novol), then the ring thread.
The night picture: frame_1979 (dusk on the PC replay) staged for the console replay.

**CPU plan reordered; ring thread round 4 started (2026-10-28).** New working list: [cpu-optimization.md](cpu-optimization.md)
(linked from plan.md). The FMOD natives changed nothing visible at stock clocks (FMOD is off the critical path; the
cores stay full). Replacing Direct3D's command stream was put first, then demoted: Pinyon Shift's
D3D_RENDERER_RESEARCH.md built it for FH1 (list compiler + replaced draw calls) and it failed its gates (decoder
-0.3 to -0.8 ms of 8-10, process CPU flat), because 65-80 % of FH1's draws come from prebuilt display lists. The
player chose the ring backend first. From the novol-fix profile and log: RenderDk 12.8-13 µs a draw (vertices
3.7-4.1, state 2.7, constants and draw 2.3, textures 1.9-2.1, setup 1.9) for 2,500-2,960 draws; the later-tile skip
replaced 8 buffers in 1,800 swaps while its captures cost about 5.6 % of the ring thread (MarcarEscritosCaptura,
EscanearBufferMosaico): 8,190 refused, by register SCRATCH_REG6 (0x057E, 3,425) and WAIT_UNTIL (0x05C8, 1,946), by
packet INTERRUPT (0x54) and EVENT_WRITE_ZPD (0x5B). Build ring1 (out/nx-novol, no LTO: 37 s for an app-only change;
ELF `.local/elf/fh1nx-ring1.elf`, staged fh1nx-ring1.nro, 22 self-loops in recompiled code as before):
- `fh1_mosaico_registros_sin_efecto` (on): captures accept WAIT_UNTIL (CommandProcessor::WriteRegister only stores
  it) and the scratch registers while SCRATCH_UMSK keeps them from being written back; the replay checks the mask
  again (`BufferMosaico::rasgunos`, new refusal count in the log line).
- `fh1_dk_geometria_fases` (8 = as before, 2-16): the geometry store's sampled recheck reads one phase in N; phase
  hashes kept as 32 bits so 16 fit in the entry's old 64 bytes. The log's geometry line names N.

**Replacing Direct3D (porting guide section 10), first on the Switch (2026-10-28).** SA2's steps (state records from
the Draw* hooks, then a native Direct3D layer) cover only immediate draws; in FH1, 64-77 % of the drawn draws come
from prebuilt display lists (Pinyon Shift DL-0.1), and Pinyon's replacement of FH1's immediate calls was net negative.
Its list compiler (DL-2.1/DL-3: decoder -0.3 to -0.8 ms of 8-10 on PC, Deck and Odin, process CPU flat) failed its
gates there, but our ring thread needs ~61 ms a frame, so its fixed costs weigh far less here. The compiler is already
in sdk-fh1nx (`d3d_list_compiler.cpp`, in the base CommandProcessor::ExecuteIndirectBuffer that
Deko3dCommandProcessor calls), and the census in app/pinyon: first measured by settings alone, the same NRO each run
(.local/sd/switch/fh1-nx): fh1nx-census.toml (`pinyon_shift_d3d_census`), fh1nx-lists-verify.toml
(`gpu_d3d_list_compile = 1`: every run compiled, modeled and compared), fh1nx-lists-on.toml (`= 2`), against a normal
profile run.
**LTO + PGO on the no-volatile sources (2026-10-28).** out/nx-lto-novol reconfigured with `FH1_PGO=use` and the
existing pgo/ profile (recorded on the volatile code: GCC keeps the counts of unchanged functions, mostly the app and
renderer, and drops the rest), with ring1's changes: 35 min, NRO 142.1 MB, ELF `.local/elf/fh1nx-ltopgo-novol.elf`,
staged fh1nx-ltopgo.nro. Self-loops 23 in recompiled code against the plain build's 22: sub_824F31F8's own guest
`b .` now inlined into sub_82C74E78, and sub_82C3F7D8's known LTO one. Test: does the picture hold with PGO now that
sub_82A7B3C4 is native. Next: the instrumented no-volatile NRO (out/nx-pgo-gen, `.local/build_pgo_gen.sh`) for a
fresh profile.

**LTO + PGO build measured, and the capture default (2026-10-28).** fh1nx-ltopgo.nro (no volatile, LTO, the 27 Oct
profile, ring round 4), free roam, 30 windows at 14.7 FPS on average, CPU total 315 %: CPU a frame, against the
no-LTO novol-fix build: the ring thread 61.2 -> 55.9 ms, 8255AE10 38.2 -> 34.6, physics 32.8 -> 27.7, FMOD 30.2 -> 29.7,
825A6320 28.6 -> 27.5, all threads 249 -> 225 ms (-10 %). Its fh1nx_hang.txt entries were the automatic captures:
app/fh1_switch_defaults.toml had fh1_capture_every = 900 and fh1_capture_resolved = true since the 26 Oct lighting
diagnosis, so every build since, v0.1.0 included, froze 4-5 s every 900 swaps writing about 100 textures to the SD
card. Both are off by default now (fh1nx.toml can turn them on).

**Ring thread clean-up from the LTO + PGO profile (2026-10-28).** The ring thread (55.9 ms a frame): drawing 14.6 %,
register writes ~14 %, PM4 decode ~17 %, geometry lookup 9.6 %, malloc/free 4.6 %, tile-skip scan 3.1 %, XXH3 +
memcmp + memmove ~7.5 %. malloc/free came almost all from the SDK's LoadGuestShader: inline recording still built a
std::function for each of ~3,900 shader loads a frame, whose captures do not fit its inline storage; it now calls the
load directly when there is no record thread (sdk-fh1nx fh1-nx-switch). The later-tile skip is off by default
(`fh1_saltar_buffers_mosaico`): 8-15 buffers replaced in thousands of swaps against ~4-5 % of the ring thread in its
scans, captures and lists. Automatic captures off by default (above). Not yet built: the next build is the one with
the fresh PGO profile (out/nx-pgo-gen, the other session's instrumented build, then FH1_PGO=use in out/nx-lto-novol).

**List compiler on the Switch (2026-10-28).** Verify (`gpu_d3d_list_compile = 1`, fh1nx.nro = the LTO + PGO build): six
windows, ~2.2 M list runs, ~6.5 M draws, ~1.8 G registers checked, 0 mismatches, 0 watch misses (EVENT_WRITE 0x46
unmodelled in some runs: they decode). On (`= 2`, watch and host plan on by default): crashed ~50 s in, at the menus
(4 lists compiled): the game's Direct3D sub_8245BBF0 on its render thread read guest 0x5F000001 (not committed), guest
lr 0x8245BC40, called from sub_82450440 / sub_824365B0. Something the CPU reads back differs when the compiled form
runs. Isolation by settings: fh1nx-lists-noplan.toml (host_regs 0), fh1nx-lists-nowatch.toml (watch 0, plan 0).

**Ring thread round 5 (2026-10-28), from the nowatch session's profile.** That session (list compiler on, no watch)
ran 14.5 FPS, ring 54.8 ms a frame (55.9 without the compiler): no gain. Its profile: the renderer ~28 ms a frame
(per draw: setup 1.2 us, textures 1.8, state 1.8, vertices 3.3, indices 0.1, constants and draw 2.0), packets,
registers and shader loads the rest. The player's toml still had `fh1_saltar_buffers_mosaico = true` (22,599
captures, 95 buffers replaced): off in the staged fh1nx.toml. Its build (15:53) predates the LoadGuestShader fix
(sdk c8f33f23, 16:12). Half of AlmacenGeometria::Consultar's samples sat on the first load of a 64-byte line: the
checks' lines are now prefetched (8 ahead; HuellaFase asks for its phase's lines, the first and the last before
hashing). The SDK's IM_LOAD shader cache counted every load uncacheable (3.77 M in 600 swaps, ~6,300 a frame):
Deko3dCommandProcessor gives no HashShaderMicrocode; it needs the page watch, which corrupted guest memory with the
list compiler (to find before either is turned on). SA2's direct state records (porting guide 10.1) do not fit FH1
as they are: its draws are mostly in display lists run several times and in predicated tiles, the two traps
docs/direct-renderer.md names. Build: out/nx-lto-novol (LTO + PGO, 27 min), ELF `.local/elf/fh1nx-prefetch.elf`,
staged as fh1nx.nro; the previous one is `.local/elf/fh1nx-1553-ltopgo.{nro,elf}`.

**Console: ring thread round 5 (2026-10-28).** fh1nx-prefetch + the toml with the tile skip off; 82 windows at
stock clocks: 15.8 FPS average (median 15.1, 6.6-27.6), ring 37.3 ms a frame (55.9 before), all threads 199.3 ms (225),
CPU 294 %. Per frame: 8255AE10 28.7, 825A6320 26.8, FMOD 82FB4AF8 26.0, physics 82C0C8C8 25.5, 82E4B478
(NativeDecode) 8.9, 82BAF5C8 8.7, XMA 7.6. Five windows overclocked (CPU 2397, GPU 1152, memory 1600): 23.9 FPS, ring
31.3 ms, all threads 130.9 ms; yields went from ~10,000 to ~33,000 a second there, CPU still ~300 %. The game is
throughput-bound across threads: the player sees the CPU clock as the only big lever. GPU 43-49 ms a frame in
free roam (copies ~95, clears ~96, ~110 transfer barriers a frame). Rejections: cause 6 (empty copy rectangle)
~70 a second, harmless; cause 12 3,509 in one burst at a load (23:54:23, "vertices outside memory"), none after.
Note: cause 12 is also "could not create a depth target" (fh1_dk_destinos.cpp:1170), to split.

**A part of the world draws black (2026-10-28, open).** The player found an area that renders entirely black and
dumped it twice with L3+R3: frames 12802 and 13029 (`.local/dumps/black-area-2026-10-28/`, with that session's log).
The log shows nothing at those times (no new rejection cause, no warning). The dumps hold the frame's packets and the
memory it read, not the rendered image: next, replay them (console fh1replay.nro, or the PC replay once allowed) and
compare the stages to find the draw or target that goes black.

**FMOD at 24 kHz (2026-10-28, `fh1_audio_mezcla_hz`, default 48000; the staged toml sets 24000 for the test).**
Audio was about 50 ms of CPU a frame at stock clocks (FMOD 82FB4AF8 26, its stream and decode threads the rest), a
fixed cost a second. FMOD's constructor sub_82F90A00 stores the mix rate (48000) at SystemI+1188, read by ~38 FMOD
functions (output format, DSP timing, effect coefficients); `app/src/fh1_frecuencia_mezcla.cpp` overrides it (routed
like the copy native) and writes 24000 after the original when the setting asks. Pinyon Shift's native output
(app/pinyon/src/guest_native/fmod_output.cpp, `FH1-nx:` marks) now accepts a 24 kHz ring: a 256-frame host block
takes 128 FMOD frames, each played as the midpoint from the frame before it and then itself (nothing read ahead of
the cursor), and the counts FMOD polls advance 128 a block; the guest XAudio2 path converts the rate itself. Expected:
FMOD's mixing about halved (its decoders unchanged). Also: out/nx-lto-novol had PINYON_SHIFT_DIR on the external
~/Port/pinyon-shift checkout, without the vendored copy's `FH1-nx:` Switch fixes (StartDetached instead of
std::thread::detach, host_platform, settings_menu and others); now on app/pinyon as the repository builds it.

**Shader names from the containers (2026-10-28, `tools/fh1_frame_draws.py`).** FH1's containers (the 175 loose
`media/shaders/**/*.fxobj`, the track archives' `.fxobj` and default.xex) carry Direct3D constant tables: the name,
register set and register of every constant and sampler. The tool reads them for every container, matches each
pixel shader a dump loads (pixel shaders load unpatched) and walks the draws with the register state: `--summary`
counts draws per container, `--grep NAME` prints each matching draw's samplers (fetch constant: format, size, address,
and whether the dump's memory there is all zero) and float constants by name. frame_12802 (the black area): 3,929
draws, 1,190 with default.xex's shaders, 588 car paint (`Cars/shaders_v16`), the rest Colorado track materials
(`H_DIFF_MASK_1` 361, `H_VBLND_AO` 258, ...), 170 not in the library. The track's `Light_MapSampler` (the `_LM`
materials) is all zero for 132 of 535 draws (frame 13029: 233 of 661), but the lightmaps with data are nearly empty
too (75 non-zero bytes of 8 KB) and the car's `psLightMapColour` is 0 in that daytime frame: night-light maps, not
the black area's cause. Next: the console replay of frame_12802 (staged: fh1replay.nro, rebuilt with today's
renderer, and replay/frame.fh1frame) for the image and its resolved stages, then the draws of the black region.

**Console: 24 kHz mixing (2026-10-28).** Build fh1nx-audio24 (also the first on the vendored app/pinyon), toml
`fh1_audio_mezcla_hz = 24000`: the log has "FMOD mixes at 24000 Hz" (twice: two FMOD systems) and the native output
took the 24 kHz ring (`rate 24000`, native mode). 37 windows at stock clocks: 17.6 FPS mean (median 15.8, 11.6-28.5),
1,785 draws a frame; FMOD 82FB4AF8 26.0 -> 14.5 ms a frame (-44 %), all threads 199.3 -> 178.0 ms a frame (other
areas than the previous session, so the FPS comparison is rough). Correction to the previous round's note: the
renderer's per-draw time did not halve; the 5.9 us came from that session's last windows, which were overclocked.
Median over all windows: 10.2 us a draw before, 10.3 now.

**Console replay of frame_12802 (2026-10-28):** all black, because 1,480 of 2,473 draws a run were rejected with
cause 61 (shader compiling in the background): the replay folder had no shadercache_dksh.bin, so it compiled on the
console (21 shaders in 12 runs). The cache is now staged in replay/ too; to run again.

**Console replay of frame_12802, with the DKSH cache (2026-10-28):** 2,473 draws, 6 rejections (empty copy
rectangles), the frame drawn right: no black area (the car comes out white, to look at separately). GPU 42.7 ms a run
at stock clocks, of which copies about 24 ms (283.5 ms over 12 runs). The replay starts from the dump's memory with
empty caches, so the in-game black comes from state the game's renderer carries across frames. One setting differs:
`fh1_dk_conservar_resueltas` (resolved textures kept and reused when they return to their address) is on in
fh1_switch_defaults.toml and off in the replay. The staged toml turns it off for the next in-game test at the black
spot. Results in `.local/dumps/black-area-2026-10-28/replay2/`.

**`fh1_dk_conservar_resueltas = false` in-game: pink and cyan blobs (2026-10-28); back on.** Pinyon Shift 0.6.1's #700
(fetched: tags v0.6.1-v0.7.1, the checkout stays on 0.6.0) documents FH1's screen-space shadow mask: 1280x720
`8_8_8_8`, resolved from EDRAM twice a frame; on lit geometry two channels are the shadow terms (full) and the other
two zero, the sky all FF, and the car shaders read the two zero channels: FF there blows panels out to cyan or pink.
Our replayed mask (frame_12802, 1CE2D000) has it right: RGBA bytes FF FF 00 00 on lit geometry, FF FF FF FF on sky.
So with resolved textures not kept, some draw samples a mask (or its alias) whose blue/alpha are not zero, a texture
created without the content it had; the same shape may be the night cyan. Pinyon's fix itself (its "shadows off"
fill of the mask) does not apply here. Next, its method: the first resolve that differs. L3 + R3 now also saves the
live front buffer and every resolved texture at the dumped frame's own swap (captures/frame_<N>.bin and
frame_<N>_res/, `captura_de_volcado_`), to compare with the replay of the same dump. Build fh1nx-capvolcado.

**Ring thread round 6 (2026-10-28, build fh1nx-regs).** From the prefetch session's command-thread profile (the
24 kHz session's rex_profile.log was lost when the logs folder was replaced): the generic register path
(CommandProcessor::WriteRegistersFromMem .part 4.5 %, the backend's 8.7 %, WriteRegister 1.8 %) updates the SDK's
state hash and epochs per changed register, which only the Vulkan backend reads. sdk-fh1nx: `track_register_state_`
(default true); the deko3d backend clears it, and side-effect-free register runs are then one swap-copy, WriteRegister
skips the hash. Also gpu_trace_bins_vblank read once a swap instead of once a type-3 packet (~140,000 a frame), and
`gpu_d3d_shader_cache = 0` in fh1_switch_defaults.toml (and the staged toml): it never cached anything with this
backend (no HashShaderMicrocode) and added a lookup to each of ~6,300 loads a frame.

**Console: ring thread round 6 (2026-10-29, fh1nx-regs; logs in .local/sessions/2026-10-29-regs).** 61 windows at
stock clocks: 18.3 FPS mean (median 17.1, 11.7-30.8), 1,643 draws a frame (median), all threads 172.7 ms a frame
(178.0 in the 24 kHz session), command thread 39.6 ms (42.9), FMOD 13.9, physics workers 20.3, main 27.4, Direct3D
thread 28.8. Per draw on the ring (medians): setup 1.46 us, textures 1.99, state 1.73, vertices 2.72, indices 0.11,
constants and draw 2.13 (10.3 total). Command thread profile: Dibujar 19.3 % (spread: the shared-constant and
constants-by-difference compares about 4.6 % together, the rest thin), Consultar 10.2 % (the hashing; the first-load
stall is gone; the direct-mapped lookup and its node about a quarter), ExecutePacket 8.7 % (its largest spot, 180
samples, the load of each packet's first word: the command stream written by the title's Direct3D on another core,
display lists frames ago), the backend's WriteRegistersFromMem 8.9 % (the first load of each constant run's source,
and a static-local guard per call).

**Ring thread round 7 (build fh1nx-pm4pf).** sdk-fh1nx: ExecutePacket prefetches the command stream 192 bytes ahead,
and ExecuteIndirectBuffer its buffer's first three lines. FH1-nx: the constant-run copy prefetches its source two
lines ahead; fh1_registros_rapidos is read once in SetupContext (a member) instead of through static locals.

**Console: ring thread round 7 (2026-10-29, fh1nx-pm4pf; logs in .local/sessions/2026-10-29-pm4pf).** 47 windows at
stock clocks: 17.1 FPS mean (median 15.7), 1,836 draws a frame (median), all threads 193.2 ms a frame. Not the same
kind of session as round 6's: every game thread is heavier (physics workers 27.7 against 20.3 ms, FMOD 17.9 against
13.9, main 30.8 against 27.4), more cars around. Command thread 39.1 ms for 1,836 draws = 21.3 us of thread time a
draw, against 39.6 ms for 1,643 = 24.1 us in round 6 (-12 %). From now on the player runs the same route each test
(the same save, the same road, about 3 minutes at stock clocks) so sessions compare directly.

**Ring thread round 8 (build fh1nx-geomint): stable geometry rechecked less often.** Round 7's profile: Consultar
10.0 % of the command thread, 1.9-2.5 MB hashed a frame in about 800-900 sampled checks; ExecutePacket's header-load
stall moved to the prefetch instruction itself (92 samples at the prfm, 32 at the load, against 180 at the load
before: likely TLB misses on command buffers spread over memory). `fh1_dk_geometria_intervalo_max` (default 1, the
behaviour so far): a stored range a check finds unchanged is taken without a check for its next frames, the interval
doubling with each unchanged check up to the setting; any change puts it back to every frame; an interval of 1 trusts
nothing (a new epoch in the same frame checks again). Textures do the same up to 32-39 frames. The staged toml sets
4 for the test; the log's geometry line counts the ranges taken without a check.

**Ring thread round 8 on the console (2026-10-29, fh1nx-geomint; logs in .local/sessions/2026-10-29-geomint).** 35
windows at stock clocks, the same kind of session as round 7 (physics workers 26.1 ms, FMOD 17.2): 16.6 FPS mean
(median 15.9), 1,894 draws a frame, all threads 190.0 ms (193.2), command thread 38.3 ms = 20.2 us a draw (21.3).
Geometry: 0.6-1.1 MB hashed a frame (1.9-2.5), 235-262 sampled checks (800-900), 1,138-1,329 stable ranges taken
without a check a frame; the vertices stage 2.72 -> 1.81 us a draw. The player saw no picture defect:
`fh1_dk_geometria_intervalo_max` defaults to 4 from the next build.

**Night lighting (shelved 2026-10-29, while the work is on performance).** The player reports the night lighting
looks wrong, much like the daytime lighting did before its fixes, and that it predates all of the performance work.
Already known from the 27th (above): the console replay of night-2077 against the PC replay (Pinyon Shift's
renderer) has the scene flat and washed out before any post pass (no sun, no shadows, a green bridge underside, a
red sign); the sun mask 1CE2D000 all black on the console and mostly lit on the PC; the cascade atlas 1D6C5000
(1024x1024, format 22, k_24_8) sampled before its resolve and not readable from memory, an empty texture (cause 422),
in the replay and in the game. Pinyon Shift's #700 (above) gives the mask's channel layout. Dumps:
`.local/dumps/night-2077.fh1frame` and `n-1979.fh1frame` with the PC replay's stages beside them. To pick up: the sun
mask pass's inputs at night, starting with the cascade atlas read before its resolve.

**Ring thread round 9 (build fh1nx-cargas).** From round 8's profile (Consultar now 5.5 %; Dibujar 21.1 %, memcmp
4.0 %, memmove 3.7 %, LoadShader 2.6 %; the leaf libc calls' callers from the code: LoadShader's compare of ~0.7 KB
against the last bytes at the address, ~6,300 loads a frame, and Dibujar's shared block).
- Shader loads (`fh1_cargas_por_bytes`, now 0-2, default 2): a pixel shader (they load unpatched) is compared by a
  sample, its first and last 16 words and a rotating eighth of the rest, the first 20,000 sampled compares checked
  against the whole (one disagreement turns sampling off, logged); vertex shaders keep a full compare (D3D prunes
  unread exports in their ALU instructions, which a sample would miss) but each address keeps its last 4 versions,
  so D3D alternating its fetch patches no longer hashes and copies the program. A log line every 600 swaps counts
  each path.
- The shared block's push by differences (`EmpujarCompartidas`) compares only the ranges Dibujar writes (about 70 of
  its 380 words), plus the fetch window's (96 + 64 words) when this draw or the previous one wrote them; a
  static_assert ties every written word to the ranges. It was Dibujar's largest loop.
- `fh1_dk_geometria_intervalo_max` defaults to 4.

**Ryujinx (2026-10-29).** The user installed firmware 22.5.0 and keys in ~/.config/Ryujinx and asked me to debug in
the emulator. FH1-nx failed there three ways, all from Ryujinx starting NROs without argv: the app took the SD root
as its folder (its toml and logs/ there), found no game_root and exited ("--game_data_root was not provided"; the
game_data_root setting is read before the toml, so a toml line cannot fix it), and the profiler thread then stopped
the emulator on strlen(NULL): RexSwitchEnsureLogDir made the parent of the default "sdmc:/switch/" log folder, the
bare device "sdmc:", whose newlib path translation is null. Not applied (2026-10-29: the user keeps the console build as it is; the emulator is not worth risking it): the
fixes would be REX_SWITCH_FALLBACK_EXE =
"/switch/fh1-nx/fh1nx.nro" on rexcore (GetExecutablePath, sa2-nx's existing fallback) and on rexglue_switch_startup
(switch_crash_hooks.c's log folder now uses it too), and RexSwitchEnsureLogDir never makes a bare device. The
emulated SD: ~/.config/Ryujinx/sdcard/switch/fh1-nx (game_root a link to ~/Port/game_root). Emulator runs are for
function only, never performance.

**Physics natives (build fh1nx-fisica5, 2026-11-02, not yet run on the console).** The player's request: the top physics
functions by hand, since crashes drop the FPS (physics workers 5.9 -> 45-90 ms a frame). `app/src/fh1_fisica_nativo.*`,
setting `fh1_nativo_fisica` (0 off, 1 on, 2 check every call). Five leaf functions, host test
(`tools/reverb_test/fisica_test.cpp`, 200,000 random cases each, comparing bytes with the generated copy): 0 differences.

| Function | What | Host speed-up |
|---|---|---|
| sub_82D21DB0 | tyre forces | x2.12 |
| sub_82D2B168 | wheels' moving averages | x2.57 |
| sub_82D2F070 | impulse between two bodies | x1.88 |
| sub_82D1D4E8 | separation along a frame | x1.65 |
| sub_82D2EC70 | a wheel's contact load | x1.40 |

- These five are about 10 % of the crash windows' physics + main time for the first four (5.8, 2.7, 0.9, 0.9) plus the
  contact load's own share, so even at x2 they cannot make physics 2-3x faster: the rest of its time is in larger
  functions with many calls (82D2F348, 82D36DF8, 82D2D730, 82D2B540), still recompiled. The console's profile decides
  whether to go on with those.
- The first four are checked on the console against the generated copy (their first 512 calls, then 1 in 4096; a
  difference turns that native off and logs "[fisica] ... DIFFERS"). The contact load is not: its virtual call would run
  twice, so only the PC test and the setting stand behind it.
- The contact load's one PC difference (1 in 20,000: +0 against -0 in the record's +48) was x86 GCC fusing fnmsubs
  differently in the two versions. Without host FMA (`-mno-fma`, now in run.sh for this test) there are none. In the
  console's previous build the generated copy is fnmsub + fcvt + fneg, which is what the same expression compiles to.
- `fh1_fisica_nativo.cpp` was missing from the `-ffp-contract=off` list, so the earlier fh1nx-fisica1 could fuse its
  vector multiply-adds on the console (the host test, built with the flag, would not see it): fixed.
- Build: out/nx-lto-novol, LTO + PGO, 29 min, 23 self-branches in translated code as before. ELF and NRO in `.local/elf/`,
  staged as fh1nx.nro (the previous one is `.local/elf/fh1nx-cargas.nro`).

**Why AI cars cost so much FPS (investigation, 2026-11-02; profiles of the 10-29 sessions, code reading; no new run).**
Windows at stock clocks, split in thirds by the physics workers' load (session fh1nx-pm4pf, 43 windows; fh1nx-geomint
agrees), in ms a frame:

| | low | mid | high |
|---|---|---|---|
| FPS | 18.6 | 16.4 | 13.8 |
| Physics workers 82C0C8C8 | 11.7 | 30.7 | 43.0 |
| FMOD 82FB4AF8 | 17.3 | 18.5 | 20.9 |
| XMA decoder | 8.7 | 10.1 | 11.2 |
| Command thread | 42.2 | 39.1 | 43.5 |
| Main 8255AE10 | 32.4 | 31.0 | 33.7 |
| Render 825A6320 | 28.9 | 28.4 | 30.2 |
| All threads | 181.7 | 198.3 | 226.4 |

The workers are 31 of the 45 ms of growth, FMOD and XMA another 6. Nothing is rendering-side. The three cores are full
(CPU about 310 %), so it is throughput. The log has no car count: "high" is physics load, not proven to be AI cars alone
(crashes raise it too).

From the code: `sub_82D4E2E0` (a world tick) clamps dt to 0.2 s and runs `sub_82D4DE30` at most twice. `sub_82D4CFF8` sorts
the cars by class (car +20504): class 0 into the list at world +80, others into +96. `sub_82D4DE30` runs the +96 list
on its own thread and queues the +80 list as a job (`sub_82D494B0`, `sub_82D47788` hands out the next car), then waits for
the job with no timeout (`sub_823E91C0`). Each car, `sub_82D3A528`: dt clamped to 0.1 s, steps = ceil(|dt| x rate / f2)
(rate: global 0x834AA248 +372 for class 1, +368 otherwise; f2 = 1.0 from `sub_82D46EF8`), and every step is the whole
model (`sub_82D3A438`, `sub_82D3A490`: the tyres, suspension, `sub_82D359D8`, `sub_82D2AE38`). `PhysicsSettings.ini` has
`CarPhysicsUpdateHz 359`. So the cost is per car and per second, not per frame: it does not shrink as the FPS falls, and
it comes off the top of what the cores have for everything else. There is no distance level of detail in this path; the
only skips are a virtual check at the top of `sub_82D3A528` (car +2768 vtable +1224, unless r6 = 1) and the cheap path
`sub_82D38A68` (car +2756 not 0 and +20520 set).

Not known yet: the values at +368 and +372 (which one is the 359), that AI cars are class 0, how many are active. The
`[fisica]` lines give the tyre calls a second in the session being tested (4 a car step). Lever to test next: f2 = 2 for
class 0 (half the steps, the player's car untouched), in `sub_82D46EF8`; the risk is stiff springs and collisions at the
longer step. Fewer cars is data (`AIOpenWorld.xml`, `numInitialTrafficCars`, densities) but changes the game.

**Console: fh1nx-fisica5 (2026-11-02, a race and free roam; logs in .local/sessions/2026-11-02-fisica5).** No native turned
itself off, 0 differences, and no physics misbehaviour reported. `sub_82D2F070` declined every call (4.2 M), so it never
ran: Resolver2F070 refuses real contacts, most likely because a body overlaps the car object. To fix.
Natives' self time, ms of CPU a second, against the 10-29 sessions (other routes, so rough): tyres 36 -> 5.9, averages
15 -> 1.8, contact load 17.5 -> 12.8, separation 4.9 -> 2.8; physics as a whole 521-580 -> 432, though this session
includes the race. Much better than the PC's x2 for the first two: on the console most of the translated cost is memory
accesses.

**This corrects yesterday's reading of AI cars.** Tyre calls: 2,542 a second in the race, 2,696 in free roam, so AI
cars do not each run the full model at 359 Hz (one car at 359 Hz with 4 tyres a step would be 1,436 alone; the calls a step
are not confirmed). Physics costs about the same in both (406 and 427 ms/s, 13-14 % of the CPU), but in the race most of it
is on the main thread (268 ms/s, the class-2 path `sub_82D39AE0` appears) and the workers fall to 123. So halving class 0's
steps saves at most about 100 ms/s (under 1 FPS) and nothing in a race.

The race (20 windows, 11.7 FPS) against free roam (16 windows, 16.1 FPS). The cores are full in both (3,085 ms/s):

| | Race ms/s | Race ms/frame | Roam ms/s | Roam ms/frame |
|---|---|---|---|---|
| Command thread | 887 | 76.0 | 725 | 45.1 |
| Main 8255AE10 | 558 | 47.8 | 511 | 31.8 |
| Render 825A6320 | 380 | 32.6 | 466 | 29.0 |
| Physics workers | 154 | 13.2 | 283 | 17.6 |
| FMOD 82FB4AF8 | 326 | 27.9 | 289 | 18.0 |
| XMA decoder | 223 | 19.2 | 136 | 8.4 |
| 82BAF5C8 | 170 | 14.6 | 139 | 8.6 |
| 82DBB740 | 130 | 11.1 | 101 | 6.3 |
| NativeDecode 82E4B478 | 58 | 4.9 | 178 | 11.0 |

Draws 3,700 against 2,350 a frame, geometry lookups 7,505 against 3,934, vertices referenced 81 against 22 MB a frame, GPU 54
against 45 ms. The race's loss is per-draw work: the command thread is about 20 us a draw in both. The audio threads (FMOD,
82BAF5C8, XMA, by their functions) are about 720 ms/s, 23 % of the CPU, at any frame rate, so they come off the top. The GPU
is the next wall: 54 ms alone caps a race near 18 FPS and 45 ms free roam near 22, whatever the CPU does. The report's
"clears 21-26 ms" of it is not trustworthy until checked: only the deferred clears go back to the pass's category.
Also: `sub_823F3138` is the game's memcpy, still translated (28 ms/s across threads). "image descriptor table full"
(cause 35) appeared once at 17:22:40, which drops a texture.

**Fixes from the fh1nx-fisica5 session (build fh1nx-fix1, 2026-11-02, not yet run on the console).**
- **The black world: image descriptors (probably the cause, to be confirmed in-game).** The table has 8,192 slots, and
  textures only leave it above the 512 MB limit, which the session never reaches before the slots run out: 8,314 live
  textures at 334 MB when it filled. `VistaDe` then returns slot 0, the empty texture. The black-area session's table
  filled at 23:58:00 and the player dumped the black area at 23:59:44; a fresh replay of that dump draws right because its
  table starts empty. The warning prints only once. `SoltarTexturasSiHaceFalta` now also releases textures idle for 120
  frames when the table passes 7/8 (down to 3/4, log line "released ... descriptors"), and the table is 16,384 slots.
- **sub_82D2F070 now runs.** Its record is inside the car (`sub_82D36DA8` passes O+5424 and O+5440), which the overlap
  check refused, every call. The native only reads both; the test now uses that layout: 0 differences.
- **sub_82D123D0, the box planes (new native):** 200,000 cases, 0 differences; x1.11 on the PC, first calls and 1 in 4096
  checked on the console.
- **sub_823F3138, the game's other memcpy:** a native copy, declining overlap and ranges across a host region.
- **The "clears" GPU figure stands.** Yesterday's note doubted it, but every clear outside a pass ends in `OlvidarEstado`, and
  the next draw marks its pass again. 21-26 ms a race frame is really inside clears, or a cost they absorb. The staged
  toml times one frame a minute (`fh1_dk_perfil_gpu_s = 60`), and sets `pinyon_shift_fh1_env_map_rate = 0.25`
  (fewer draws everywhere; Pinyon Shift measured no visible difference).
Not done: the command thread's per-draw cost and the rest of the audio and physics natives.

**Console: fh1nx-fix1 (2026-11-02; logs in .local/sessions/2026-11-02-fix1).** 6.5 minutes. The player saw no black world, but
this session never approached the old limit (2,321 textures of 8,192; no "released" line), so the fix is not proven yet:
the old table filled after about 10 minutes of driving. No native differed; box planes 10.4 M calls, 3,050 checked.
`pinyon_shift_fh1_env_map_rate = 0.25`: copies a frame 90 -> 45, clears 90 -> 41. At the same draw counts against
fh1nx-fisica5: 1,800-2,300 draws 15.4 -> 16.7 FPS, 2,300-2,800 13.3 -> 14.1, 2,800-3,400 11.9 -> 12.8, 3,400+ 10.4 -> 11.2;
GPU about 4 ms less. Real but small; the player saw no difference, fairly: nothing changes what the frame costs in draws.
The GPU profile answers the clears question the other way (the second correction): 36-43 ms of a heavy frame is inside
draws, the largest the main scene pass (16.6 ms, 1,234 draws), so the report's split (scene 5-7, clears 21-26) puts the
scene's time under the wrong names, probably because marks do not wait for the pipeline. Trust the profile, not that line.
About a third of a frame's draws are depth-only (957 of 2,867 with no pixel shader: the 1280-wide depth pre-pass, 424-928 draws a
pass, and the 1040-wide cascades, which the report calls "reflection"). The draw count sets the FPS.

**Shadows off for deko3d (build fh1nx-sombras).** `pinyon_shift_fh1_shadows = false` sets SkipShadowMapUnlessCockpit, as Pinyon
Shift's preset does: no shadow maps, depth pre-pass or mask. By day only (the headlights' pool needs them). Its mask-keeping
went through the Vulkan executor and guest memory; here `PrepararTextura` serves a 1x1 lit mask (FF FF 00 00) when
1CE2D000 has not been resolved for 2 frames, and shadows go off after the first real resolve so the channel swap is known.
The cockpit keeps its real mask. The env map rate 0.25 is now the default. Also found: `fh1_sombras_sin_vegetacion`
(true, inherited from nfsmw-nx) is the "trees have no shadow" bug: it is a deliberate saving, false restores them.

**The movies (build fh1nx-fmv, 2026-11-02, not yet run).** WMV3, 1280x720, about 8 Mbit/s, decoded by the game's own code in
XMediaFacade. Console at stock clocks: guest thread 880692B8 at 97-100 % of one core, 22-24 FPS, total CPU 160 % of 300, the GPU idle: one thread's limit,
which is why only the overclock helped. The facade had none of main-xex.toml's codegen settings. `xmedia-facade.toml` now
has them (cr, ctr and xer as locals, interior_resume off, direct calls, folded rodata, host register saves), with a register-locals
list of the decoder's top 55 functions (87 % of its samples). Only generated/xmedia was replaced (the old one is
.local/xmedia-before-fmv), so the main game keeps its PGO. Next if it falls short: natives of sub_881FDC38 (22 %), sub_88215BC0
(13 %) and the VMX leaves.

**Shadows stay on (2026-11-02, the player's choice).** `pinyon_shift_fh1_shadows` stays at its default (true); the lit-mask path in the
renderer is kept as the switch for anyone who prefers the frames. So the draw count is not coming down this way: FPS has to
come from four-core mode, a fresh PGO profile and the rest of the Renut-NX list.

**All shadows (2026-11-02, the player's choice).** `fh1_sombras_sin_vegetacion = false` in the defaults and the staged toml: alpha-tested
draws (trees, bushes, wire fences) go into the shadow maps again. Costs draws and GPU; not measured yet.

**nfsmw-nx's shadows (read 2026-11-02).** No trick FH1-nx lacks: 3x3 PCF collapsed to one sample, no vegetation in the maps, no load at the pass's start
(FH1-nx inherited these); its distance and LOD cuts are documented there as inert (`nfsmw_sombras_lod`, `_lod_h`, `_mundo_corte`), and `_corte` 150 removes little. Its
frame is simply smaller: about 1,820 draws in a race, 584 of them shadows, and no depth pre-pass, for 32-35 FPS; its heaviest place, about 3,000 draws, runs 21-22 FPS.
Measured here: FH1's depth-only passes cost little GPU (928 draws, 2.15 ms; a cascade 255 draws, 0.56 ms), so their cost is the CPU's, about 20 us a draw on the command thread.
Worth taking: its census of which emitter puts what in the map, and `nfsmw_video_nativo.cpp`, which replaces the XDK's recompiled WMV3 decoder with FFmpeg's for
the same symptom as ours (98 % of a core, 22 FPS). Found on the way: FH1's `renderscenarios.zip` sets, per scenario, CarLODThresholds, CarNonFocusLODMinMax,
CarLODTransDist, CarDrawDriver, CrowdDrawShadows, MotionBlur and DepthOfField: data levers for AI car draws and the motion blur option.

**Night lighting: the cause (2026-11-02, the player's dumps 9654 and 16843; `.local/dumps/night-2026-11-02`; not yet run).** The PC replay of the same frames: a dusk scene, the road dark, walls ordinary. The console's captured stages: double the brightness before any post pass, white walls and cyan patches. The stage that differs most is the light mask 1CE2D000: PC FF FF FF FF (other night dumps 245, 249, 240, 241); console FF 00 00 00 over most of the geometry. The frame's pass:
- #406 mode 5 (depth only), colour 2D0 and depth 2D0, pitch 640 4x, a rectangle writing depth and stencil, dctl 8777. On the Xenos they are the same EDRAM, so this resets the mask to FF.
- #410, #413 mode 4, write mask E, blend DstColor/Zero: projected lights (lightColourTint (0.59, 0.69, 1.19) and (0.99, 0.99, 0.79); shader ps_032DEA5937773AFF, `exp2(-beam * tint * falloff * 4)`), multiplying green, blue and alpha.
Colour and depth are separate images on the console, so #406 reset nothing: the mask kept last frame's value, each frame's lights multiplied it again, and any pixel a light had touched decayed to 0. The scene reads those channels as light: 0 is fully lit, which is the blown-out picture, and the partly decayed tints are the cyan. The fix: `fh1_dk_alias_mascara` (default on) sets a pending all-ones clear on the colour twin for such a draw. This replaces the old lead (the cascade atlas and "no sun"). The day's mask pass has its own colour clear (m4, dctl 8701), so this rule does not fire there. Not verified on the console; `fh1_dk_borrar` paths unchanged. The same alias exists at base 0 (scene clears), left alone. Possibly related, not checked: motion blur squares.

**The movies: FFmpeg (2026-11-02, written, not built).** The player's test of fh1nx-fmv stayed under 30 FPS, so codegen alone is not enough (no log of that run). `app/src/fh1_video_nativo.cpp` and `fh1_video_wmv3.*` port nfsmw-nx's approach: the same XDK library with its fields moved, mapped from the listings (sub_88155498 gathers a frame, sub_88185458 is the data function, sub_88152228 DecodeData, I sub_881F93B0 and P sub_88182300, profile 7). The movies have no B frames. A frame FFmpeg refuses goes to the game's decoder. `fh1_video_wmv3_comparar` compares the two on the console. Log lines: "[video] WMV3". Not run; the first check is that log's "FFmpeg ready" line and its frames/s.
The Switch's FFmpeg had WMV3 off: `config_masseffect_wmv3.h` was never included. `config_switch_aarch64.h` (in the SDK's FFmpeg checkout) now includes it, so libavcodec rebuilds. It is a local change in that submodule, to carry to the public SDK branch when publishing.

**Build fh1nx-noche (2026-11-02), staged, not yet run:** the night lighting fix and the FFmpeg movies, on top of fh1nx-fmv.

**The movies still miss 30 at stock clocks (2026-11-02, the player; that run's log came later and shows FFmpeg never ran, see fh1nx-noche below).** Written, not built: `fh1_video_cpu_boost`, the console's official boost mode (`appletSetCpuBoostMode(FastLoad)`: CPU 1785 MHz, GPU 76.8) while a movie plays, not an overclock. It needs a frame under 5 ms at the normal GPU clock and goes off at 27 ms under the boost. Also: this FFmpeg has no NEON for VC-1 (`vc1dsp_init_aarch64.c` only, no idct or mspel); newer FFmpeg does, which is the next step if the boost is not enough. `skip_loop_filter` is a last resort.

**Console: fh1nx-noche (2026-11-02; logs in .local/sessions/2026-11-02-noche).** The player reports the night fix working; tree shadows were not reported on. The movies were NOT on FFmpeg: no "[video]" line in the log, and thread 880692B8 at 98.7 % in the same functions. The facade is linked with `objcopy --localize-hidden`, so its `sub_` stayed local and fh1_video_nativo.cpp's overrides were never used; with no reference, the linker dropped them. My report of the build was wrong (it read the local `t sub_88182300`, at the same address as `__imp__`, as the hook). Fixed: `tools/switch/elf_unhide.py` gives the five functions and their `__imp__` default visibility before that objcopy (`--globalize-symbol` loses to `--localize-hidden`; tried). To check in the next ELF: `sub_88182300` at a different address from `__imp__sub_88182300`. So neither FFmpeg nor the boost has been measured.

**CPU boost held back (2026-11-02, the player):** `fh1_video_cpu_boost` defaults to false, so the next build (fh1nx-ffmpeg) measures FFmpeg alone. The goal is a locked 30 in the movies at stock clocks.

**Where things stand (2026-11-02, evening).**

Building: fh1nx-ffmpeg (FFmpeg movies with the decoder hooks linked, boost off); staged only if each `sub_` differs from its `__imp__`. Nothing below marked "not measured" has a console number yet.

| Item | State |
|---|---|
| Physics natives: tyres, moving averages, contact load, frame separation | On the console, 0 differences; self time down (rough, different routes) |
| Physics natives: two-body impulse (`sub_82D2F070`), box planes (`sub_82D123D0`) | Box planes on the console, 0 differences in 10.4 M calls. The impulse's fix is in; its calls not re-read from a log |
| Game memcpy `sub_823F3138` | In, not measured |
| Night lighting (`fh1_dk_alias_mascara`) | The player reports it working |
| Black world (16,384 descriptors, idle textures released) | No black world reported; the release code has not run (6,951 textures at most so far) |
| Reflection cubemap at a quarter of the rate | Default; about 1 FPS at equal draws, 4 ms of GPU |
| Tree shadows (`fh1_sombras_sin_vegetacion = false`) | On at the player's request; look and cost not reported |
| Shadows off by day (`pinyon_shift_fh1_shadows`) | Available, off: the player wants all shadows |
| Movie codegen settings for XMedia | In; alone it stayed under 30 |
| Movies through FFmpeg | Building, never run |
| Movie CPU boost (`fh1_video_cpu_boost`) | Written, off at the player's request until FFmpeg alone is measured; loading screens not written |

Goal now: a locked 30 in the movies at stock clocks. If FFmpeg misses it, this FFmpeg has no VC-1 NEON code (idct, motion compensation), which newer FFmpeg has. Then `docs/big-build-plan.md`; four-core mode first, and ask Chansey before publishing code from renut-nx.

Corrections made today, so the earlier entries are read rightly: AI cars do not each run full physics at 359 Hz (the race's loss is per-draw work); the report's "clears" GPU split is unreliable, the per-draw profile is what counts.

**Console: fh1nx-ffmpeg (2026-11-02; logs in .local/sessions/2026-11-02-ffmpeg).** The hooks are reached now (the "[video]" lines), but every movie says "FFmpeg not used", path '' and 0x0: `AnotarPelicula` sat in Pinyon Shift's file observer, which only its application object registers, and FH1-nx's main replaces that. So still no FFmpeg, still the game's decoder: 35-40 ms a frame in the longer movies, 22-26 FPS (45 ms before the XMedia codegen settings), 17-19 ms in a light one. The profile is 6, as in NFSMW. Fixed: fh1_video_nativo.cpp registers its own observer (nothing else uses it in this build).

**Console: fh1nx-ffmpeg2 (2026-11-02; logs in .local/sessions/2026-11-02-ffmpeg2).** The movies are on FFmpeg: 13-16 ms a frame, 30 frames/s, 0 refused (forza_intro 3,199 of 3,199), and the player reports a locked 30 with a right picture. No boost needed.

**Motion blur: the cause (the player's dumps 10397 and 10452, `.local/dumps/blur-2026-11-02`; written, not built).** The PC replay is sharp; the console's picture is smeared. Stage 1CA95000 (640x360 velocity, `invCurrentVPThenPrevVP`, ps_A5CFB3E6F560E782): PC 127, 127 everywhere (no motion), console red and orange bands. That shader fetches the depth resolve 1DAC5000 as 8_8_8_8 (fetch 2) and decodes the D24FS8 word by hand: 20e4 depth from three bytes, object id from the stencil byte. `PrepararTextura` gave any fetch of a depth resolve the depth in every channel, so depth became the id and each pixel took another object's matrix. A simulation of the shader on the captured depth (a scratch tool): the right bytes give velocity 0, id 0, as the PC; depth in every channel gives ids 1-6 and a velocity, then scaled up. Fix: `ResueltaBytesProfundidad` builds an RGBA8 image with the word once per resolve, sampled unfiltered (`fh1_dk_profundidad_como_bytes`). Depth's exact float value and stencil-as-texture are unverified on the console. Not explained yet: the PC's picture is also brighter and more golden in that frame.

## 2026-11-02: first CPU batch of the big build, written, not built

The list and the switches are in docs/big-build-plan.md. What the code alone showed:

- Scenario controls: vtable slot 0 returns the id. MotionBlur 4, CarDrawDriver 5, CarLODThresholds 7, CarFocusLOD 8, CarNonFocusLOD 9, CarLODTransDist 10, EnvMap 30, SkipShadow 35; the set bit is word +36 + 4 * (id / 32). Only 7 of the 35 XMLs set MotionBlur and the control's default is on, so the toggle covers every scenario, not just those recorded by EnvMap.
- `-mearly-ra=none`: fh1nx-ffmpeg2 has 24 lookups indexed by their own table, in sub_881ED974, sub_881EE1D0, sub_891F4634, sub_891F4E90. Those are the pattern renut-nx traced to GCC's pass; whether these 24 gave wrong results was not looked at.
- Before publishing: the XMA cache and the four-core code come from renut-nx, which has no top-level licence. The four-core code needs Chansey's answer first (the XMA cache was later removed).

## 2026-11-03: console test of fh1nx-lote1 (logs moved on when the next ones arrive)

Forwarder, four cores. Held in the hand, but the console reported docked (1920x1080 swapchain) and ran docked clocks, so the player lowered them by hand: gameplay at CPU 1020, GPU 460.8, memory 1331.2 after the first 50 s at 1785/768/1600. Why it reported docked is not known. All threads 180 ms of CPU a frame (193 in fh1nx-ffmpeg2), 18.4 FPS against 16.2 in the same FPS band, but this session's scenes had fewer draws. FPS by draws is mixed and thin (1000-1499: 18.1 against 20.6, 3 windows; 2000-2499: 15.1 against 13.6, 5 windows), so neither better nor worse is shown. CPU total rose to about 332 %: core 3 adds about 8 % of capacity, and its idle share is 3-6 %. XMA cache 2-5 % answered: removed. Car values in the log match the XMLs (lod 2 4 6, nonfocus 0 5, dist 15 25 50), so the offsets are right. The player reports the visual bugs gone.

## 2026-11-03: bulk register locals, fh1nx-locals (built, not tested)

300 candidates from the last three console sessions, built once, 157 kept: `fh1-nx-hot.toml` now lists 212. They cover 21.4 ms of CPU a frame, with the fast path a median 21 % shorter by static count. `compare_functions.py` counts the inlined `ieee_` copy as part of the function, so where it was inlined the old size was subtracted first. 126 got longer, 7 used more memory accesses, 10 did not change.

A fresh codegen moves nearly every function to another file (587 of 76,921 stayed) and the PGO profile is per file, so `tools/splice_functions.py` puts the new bodies in the existing tree instead; only those functions lose their profile until the fresh PGO. The tree before it is in `.local/generated-before-bulk`, the full generated one in `out/codegen_tmp/default`.


## 2026-11-03: console test of fh1nx-locals (logs in .local/sessions/2026-11-03-locals)

Clean handheld session: log says handheld, 1020/460.8/1331.2 throughout, four cores. 44 3D windows, 15.9 FPS mean (median 15.8), 1,712 draws, GPU 39.4 ms; fh1nx-noche had 17.7 FPS, 1,628 draws, GPU 38.7 ms. Not the same scene: tyre-force calls 3,445/s against 2,950, box planes 45,908/s against 34,143, probably more CPU cars (the log has no car count; a race was requested). Identical code costs the same: `MediasRuedas` 1.45 us a call (1.46 before), `sub_82D123D0` 0.725 us (0.72). So no slowdown per unit of work. Same physics load (buckets of physics CPU): FPS equal within noise (17.5-18 both), all threads 6-13 % more CPU a frame. A regression on draws and physics gives +3.4 +- 2.0 ms a frame against noche (few matched windows). So four-core plus the 157 locals gave no visible FPS gain, and no proven loss.
Cores 0-2 are still full (304 % of 300). Our threads use 34 % of core 3, and it reports 4-7 % idle, so about 60 % goes to something outside the profile; even the first report, during loading, gave 20 %. Unexplained; the sample is taken on core 3 itself every 100 ms.

## 2026-11-03: four-core comparison, first try (logs in .local/sessions/2026-11-03-core0 and -core1)

Not a comparison: both logs say `switch_system_core 1`, and in both FMOD's thread has mask 0x8. The run in `core0` did not get the 0; the loader reads the toml before the setting is used, so the console's file most likely still had 1 (not confirmed, the SD was not read). As a repeat of one setup on one road it is useful: 15.8 FPS (19 windows, median 14.9) and 15.5 (11 windows, median 15.0), so about 0.3 FPS between runs with this few windows. Core 3 reports 6-8 % idle in both once in play.

## 2026-11-03: four-core comparison, second try (logs in .local/sessions/2026-11-03-newest)

Again `switch_system_core 1` (FMOD on core 3): 16.2 FPS mean, median 16.6, 29 windows, like the other three four-core runs. The toml is read from the NRO's folder (`exe_dir/fh1nx.toml`) before the setting is used, and a 0 there would apply, so the console's file did not give a 0. One way that happens without a trace: toml++ rejects the whole file on any parse error, a duplicate key included (a second `switch_system_core` line), and the error went to a log that was not open yet. Written, not built: `rex::cvar::LastConfigError()` (sdk-fh1nx cvar.cpp/cvar.h) and an error line in rex_app.cpp once the log is open ("Config ... ignored, built-in defaults used: ... (line N)"), plus the config's full path at info. Syntax-checked. cvar.cpp lives in the SDK library (out/nx), so the next build rebuilds it first.

## 2026-11-03: four-core A/B (logs in .local/sessions/2026-11-03-sys0)

`switch_system_core 0` took this time (log: system core -1), same build, forwarder, handheld, stock clocks; 50 windows. FPS against draws, fitted per mode: core 3 left to the system 17.7 / 16.5 / 15.5 at 1,500 / 1,800 / 2,100 draws; the four four-core runs pooled (103 windows) 16.7 / 15.5 / 14.4. The regression on draws and physics CPU gives the four-core runs +1.4 to +6.3 ms a frame (+5.0 +- 1.9 for the longest). So four-core mode costs about 6 % FPS here; the player's "a little worse" after fh1nx-lote1 was this. With it off this build matches the older three-core builds (noche 18.0 / 16.3 / 14.9, fix1 18.2 / 16.8 / 15.6): the rest of lote1 plus the 157 locals give no visible gain either way. Why core 3 hurts is not known (core 3 reported 4-8 % idle with our audio threads on it; system services that the GPU and display wait on would be one guess). Default now `switch_system_core = 0` in app/fh1_switch_defaults.toml (next build); the player's toml already has 0.

## 2026-11-03: next build, written, not built
- `switch_system_core = 0` default (app/fh1_switch_defaults.toml).
- Settings file errors logged once the log is open (sdk-fh1nx cvar.cpp/cvar.h, rex_app.cpp).
- `fh1_fisica_ia_factor` (default 1.0, the game's): an override of sub_82D3A528 (one car's physics update) multiplies its f2 by the factor for class 0 cars, so steps = max(1, ceil(|dt| x 359 / f2)) drop by that factor and each covers that much more time. Routed in app/CMakeLists.txt. Every 30 s the log gives the cars and updates a second per class (class 0 vs the others), to confirm class 0 are the AI cars. Syntax-checked.
- Toml test sent to the player meanwhile, no build: `fh1_coches_ia_lod_min = 2`, `fh1_coches_lod_cerca = 8`, `fh1_coches_lod_lejos = 13`, `fh1_coches_lod_muy_lejos = 25`.
Current reading of the limit (sys0): CPU-limited; the GPU is busy 39-40 ms of a 58-60 ms frame and the ring never waits for it. Frame time is about 29 ms + 1.4 ms per 100 draws + the physics load.
- Review fixes: the AI factor applies only to sub_82D46EF8's call (lr 0x82D46F54); the settings error line also names rejected values (`invalid value for <key> (default kept)`).
- Later-tile time measured: `[fh1-dk] later-tile time: X ms of the ring thread per frame in N buffers (M dwords)` every 600 swaps, the time inside the outermost buffer entered with PaseDeMosaico() > 0, at any depth (nested ones included). The sys0 log has 1,311 later-tile draws a frame of ~2,050. The redesign of the skip waits on this number: it can save at most that.
Ranking from the last three sessions (177.6 ms a frame in all): the hottest guest functions are 1-3 ms a frame each (sub_82FB76C0 3.1, sub_82D2F348 1.8, sub_82D36DF8 1.7, sub_82D145B8 1.6, sub_82D2D730 1.5, sub_8302A1B8 1.5, sub_824400B0 1.4, sub_8301CC08 1.2, sub_82D210F8 1.1); the render thread's Direct3D functions 0.2-0.6 each. The ring thread: Dibujar 4.8, WriteRegistersFromMem 3.3 (already one swap-copy per run of constants), ExecutePacket 3.1, geometry lookup 2.3, memmove 2.2.
Built 2026-11-03 (45 min, SDK libs rebuilt first): fh1nx-fisica-ia, ELF and NRO in `.local/elf/fh1nx-fisica-ia.{elf,nro}`, staged as fh1nx.nro. route_host_overrides rewrote the three callers of sub_82D3A528; 23 self-branches in recompiled functions; 89,170 tbl, 0 indexed by a table register; the five video hooks linked.

## 2026-11-03: fh1nx-fisica-ia on the console (runs ceilA/ceilB, census lean on, AI car detail lowered, fh1_fisica_ia_factor 2)
- Class 0 is not "the AI cars": it holds every active car (7-12, 400-950 updates a second, the player's surely among them); the other classes hold 0-11 cars updated 0-30 times a second in all (parked or idle). So factor 2 halved the steps of every active car, the player's included.
- Physics: the physics threads 26 % of a core against 37 % in sys0, about -30 %; the tyre-force counter reached 200,000 once in run A (sys0's rate would have reached it about every minute).
- Later tiles: 9.7-12.9 ms of the ring thread a frame in run A (6-7 buffers, 129,000-169,000 dwords a frame), with the census's per-packet cost inside. The largest single lever measured so far; the skip's redesign is worth doing.
- FPS of run A (16.6 mean at 1,571 draws) is not comparable: the census lean costs the ring thread too.

## 2026-11-03: later-tile skip, written, not built (`gpu_skip_later_tiles`, default 2)
The ceiling test's skip (DL-1.1, `gpu_d3d_census_skip_visible`) generalised in sdk-fh1nx command_processor.cpp: `SkipMode()` gives the census mode in a census-visible buffer, else `gpu_skip_later_tiles` in a later tile (tiling pass > 0 and window y offset not 0, the backend's own test in IssueDraw), when the backend says it drops those draws (`DropsLaterTileDraws()`, Deko3dCommandProcessor: untiling on and no dump recording). 1: draw packets skipped (EDRAM copies still run) and shader loads deferred, the last of each type done before the next draw that runs (a normal load of that type cancels it, as before); 2: also ALU constant packets; 3: also register packets outside the control, render-target, window, copy and resolve ranges. Why it holds: a later tile replays the first tile's stream, so the registers and shaders it would leave are those the first tile left, and the renderer's dirty marks from the first tile's end are still pending. Events, waits, memory writes, nested buffers and copies run as before. The 600-swap line's "later-tile draws skipped" now counts both paths (untile_skipped_draws_). Measured by the later-tile time line (9.7-12.9 ms a frame in run A). Syntax-checked; the old buffer capture (`fh1_saltar_buffers_mosaico`) stays off.
Built 2026-11-03 20:36 (29 min): fh1nx-mosaico-skip, `.local/elf/fh1nx-mosaico-skip.{elf,nro}`, staged as fh1nx.nro with the toml (`gpu_skip_later_tiles = 2`, census lines removed). 23 self-branches in recompiled functions; 89,170 tbl, 0 indexed by a table register; video hooks linked.

## 2026-11-03: overclocked session (1785/768/1600, logs .local/sessions/2026-11-03-oc, build fh1nx-fisica-ia)
Dips to 17-22 FPS come with 3,000-4,200 draws: the ring thread at 88-99 % of its core and 3-16 % waiting, the GPU busy 31-36 ms and idle 15-25 ms a frame, the main and render threads waiting 35-60 %; at 1,500-2,000 draws it holds 28-31 (GPU ~27 ms). Cores 0-2 at 280-300 %. The ring thread in the dips, 44 ms a frame: Dibujar 6.1, AlmacenGeometria::Consultar 5.3 (~6,000 lookups a frame, the 64 MB store 57-63 MB full, ~9 evictions a frame), WriteRegistersFromMem 3.7 + 0.7, ExecutePacket 3.3, Type3 2.0, Type0 1.5, memmove 2.3, memcmp 1.7, EmpujarSucias 1.6; later tiles 6-9 ms a frame in the race.

## 2026-11-03: fh1nx-mosaico-skip on the console (overclocked, logs .local/sessions/2026-11-03-skip)
FPS by draws against the earlier overclocked session (not the same route): 2,000-2,500 draws 20.6 -> 26.7, 2,500-3,000 19.8 -> 22.9, 3,000-3,500 20.0 -> 20.5, 3,500+ 17.5 -> 18.6. Later-tile time 6-9 -> 3-7 ms a frame in the race. The player reported the cockpit's dashboard as broken; its capture (frame 784, replayed on the PC: `.local/dumps/cockpit-784`) has the gauges drawn on both, darker on the console, like the whole cabin. With fh1_dk_enlace_parcial, fh1_dk_subida_con_cache and fh1_dk_profundidad_como_bytes off the motion blur bug came back (profundidad_como_bytes); the player thinks the dashboard is that car's own look and dropped it. The three stay on.

## 2026-11-03: geometry store 128 MB + later-tile skip mode 3 (toml only, overclocked, logs .local/sessions/2026-11-03-geo128)
6 minutes, 30 windows; the player saw nothing wrong. The store held 103-118 of 128 MB with 0 evictions in most intervals (64 MB: 57-63 full, thousands an interval); stored 0.03 MB a frame against 0.2-0.25, hashed 1.3-1.45 MB against 1.5-2.0. Later-tile time 2.2-5.9 ms a frame (mode 2: 2.8-7.4). FPS by draws against the mode-2 session: 2,500-3,000 22.9 -> 24.4, 3,000-3,500 20.5 -> 22.2, 3,500+ 18.6 -> 20.1 (1 window). Ring thread in the dips 43.8 -> 38.4 ms a frame, Consultar 5.4 -> 4.1 ms. Short session, routes not identical.

## 2026-11-03: next build, written, not built
- Defaults: `gpu_skip_later_tiles` 3 (was 2). `fh1_dk_geometria_mb` stays 64 in the code and 128 only in the player's toml until a session of 30+ minutes at 128 runs without a crash: texture memory grows in 32 MB chunks all session (12 after 6 min, 18 after 17 min), and a failed block creation ends the process inside deko3d.
- Where Consultar and Dibujar spend (both overclocked sessions on fh1nx-mosaico-skip, ring thread, by source line): Consultar is memory waits, 70 % on three lines: the guest line loads it hashes (fh1_dk_geometria.cpp HuellaLinea, 30 %), the direct-mapped cache slot (21 %) and the entry it points to (19 %). Dibujar is spread: the texture fetch cache slot 5.9 %, the vertex window's 96-slot loop 7.6 %, the per-frame dedupe table 3.6 %.
- `fh1_dk_geometria_anticipar` (on): each draw asks for its vertex ranges' cache slots right after reading their fetch constants (`AnticiparSlot`) and for the entries those slots point to before the upload space is reserved (`AnticiparEntrada`), so both misses overlap the texture, shader and state work in between. Results unchanged.
- The vertex window's loop visits only the set bits of the 96 slot mask (same order).
Syntax-checked.
- Thread priorities (sdk-fh1nx xthread.cpp, off by default): `switch_guest_priority_entries` (hex entry points) run at `switch_guest_priority` (0x3A) instead of 0x3B, Horizon's only time-sliced priority (10 ms slices; nfsmw-nx platform-notes, sa2-nx `sa2_cpu_main_thread_priority`). For FH1: "8255AE10,825A6320", the main and render threads, which waited 35-60 % in the overclocked dips. `switch_audio_avoid_core` (-1 off): the Audio Worker and XMA Decoder (0x2B, above the GPU commands thread's 0x2C) kept off that core; 1 for FH1, where the GPU commands thread is pinned.
- Frame times: a `[deko3d] frame times:` line after each 10 s report: frames, over 35 ms, over 50 ms, the longest (time between frames on the ring thread). Decides whether relaxed vsync (sa2-nx) is worth investigating for FH1.
- After this build, in order: the GPU items (depth-only vertex shaders, renut-nx's deko3d shader optimisations), the translator items (dead register writes, generator options), then the fresh PGO.
- 2026-11-03: out/ cleaned (13 GB): removed nx-lto, nx-lto-nopgo, nx-title, nx-novol (old builds; their ELFs are in .local/elf), codegen_tmp (the bulk-locals trees; the pre-splice tree stays in .local/generated-before-bulk) and old logs. Kept nx-lto-novol (the release build), nx-pgo-gen (the instrumented build, for the fresh PGO), pc (the PC replay reference), host (uam, XenosRecomp), switch, release, wasm, installer_wasm, reverb_test.
Built 2026-11-03 22:25 (34 min): fh1nx-prioridad, `.local/elf/fh1nx-prioridad.{elf,nro}`, staged as fh1nx.nro. 23 self-branches in recompiled functions; 89,170 tbl, 0 indexed by a table register; video hooks linked.
- 2026-11-03, player report on fh1nx-prioridad: a car would not reverse and rewind did nothing; a false alarm (a manual-gearbox car needs reverse selected). Factor stays 2.0.

## 2026-11-03: priority A/B on fh1nx-prioridad (stock clocks, ~2.5 min each, logs .local/sessions/2026-11-03-prioA and -prioB)
B ran the main and render threads at 0x3A (profile confirms); the audio threads kept mask 0x7: `switch_audio_avoid_core` failed silently, RexSwitchSetCurrentThreadMask refuses a preferred core of -1 (fixed: the lowest core of the mask; not built). At 1,500-2,000 draws: A 17.1 FPS (9 windows), B 18.0 (5). Frames over 50 ms 43.5 % -> 35.8 %, the longest per window mostly 80-140 ms against 100-150. No hang or audio problem reported. Short runs: a hint, not a result. At stock 67-74 % of frames take over 35 ms, so relaxed vsync does not matter at stock clocks.
Built 2026-11-04 00:04 (27 min): fh1nx-audio-nucleo, `.local/elf/fh1nx-audio-nucleo.{elf,nro}`, staged as fh1nx.nro: the switch_audio_avoid_core fix (preferred core inside the mask) and a warning when the mask is refused. 23 self-branches; 89,170 tbl, 0 indexed by a table register; video hooks linked.

## 2026-11-04: fh1nx-audio-nucleo, 27 minutes at stock clocks (logs .local/sessions/2026-11-04-audio)
Audio Worker and XMA Decoder on mask 0x5 (preferred core 0), the main and render threads at 0x3A: both settings worked, no warning, no hang, no audio complaint. 141 windows: 20.6 FPS mean at 1,599 draws (GPU 40.8 ms). FPS fitted against draws at 1,500 / 1,800 / 2,100: 20.6 / 18.3 / 16.4, against 17.7 / 16.5 / 15.5 for sys0 (fh1nx-locals, 2026-11-03, four-core off): +16 / +11 / +6 %, the later-tile skip, the 128 MB geometry store and the priorities together. Frames over 50 ms 31.8 % (prioA 43.5 %). The 128 MB store: 104 MB used, 0 evictions, 21 image chunks at the end, no crash in 27 minutes.

## 2026-11-04: shader passes package, prepared (not built, not staged)
- GLSL with 22 of banjo-nx's passes (tools/deko3d_glsl_opt.py: alpha, tess, bonerow, vszero, vsout, pszero, pred, predmul, sext, bool01, sel, alphamask, earlyhoist, ifmerge, dowhile, selsame, deadcomp, guardsel, lightbranch, txq, earlyz, bonesel) into .local/shaders/{deko3d2,wrapped_out}/glsl_p2; all 3,867 compile with uam. Left out: scale1 (assumes every texture word's scale code is 0), fragscale (resolution_scale 1: the 960x540 option changes it), aw4 (assumes renut-nx's 16-byte fetch copy layout); gpr32 and nullps are inert by default anyway. On the PC (default variants, uam code bytes): pixel shaders -25.9 % in total (median -23.9 %), vertex shaders -6.3 % (vsout inert at its default).
- Package: out/switch/shaders_p2/deko3d_glsl.bin (4.0 MB). The NRO loads the package from the SD card, so the old one (out/switch/shaders/deko3d_glsl.bin) is the switch back.
- `fh1_dk_vs_solo_posicion` (on, fh1_dk_dibujos.cpp): a draw without a pixel shader and without a geometry shader takes the vertex variant with 905 = 0 (renut-nx 2.7: only gl_Position); inert with a package without vsout. tools/dksh_precompile adds that variant for every vertex shader.
- DKSH cache for it: out/switch/dksh_p2/shadercache_dksh.bin, 10,613 variants, 41.5 MB of DKSH, 165 s on the PC (the old one 44.4 MB).
Image correctness on FH1 is not checked: the player's visual check on the console is the test.
Built 2026-11-04 01:43 (28 min): fh1nx-pases (`.local/elf/fh1nx-pases.{elf,nro}`), staged with the shaders_p2 package and the dksh_p2 cache; the previous two kept as deko3d_glsl.bin.old and shadercache_dksh.bin.old in the staging folder. 23 self-branches; 89,170 tbl, 0 indexed by a table register; video hooks linked.

## 2026-11-04: fh1nx-pases on the console (stock clocks, 15 min, logs .local/sessions/2026-11-04-pases)
- The PC cache loaded (10,613 entries) but 423 of 1,048 shaders used were still compiled in the background (the session before: 0 of 794): variants the precompiler does not enumerate. They are now in the console's own cache (584 entries saved), so they compile once. Which variants they were is in the console's cache/fh1_variants.txt (not fetched).
- GPU per frame fitted against draws at 1,500 / 1,800 / 2,100: 38.0 / 40.7 / 43.4 ms against 40.1 / 42.1 / 44.1 (fh1nx-audio-nucleo): -2.1 / -1.4 / -0.7 ms. FPS 14.7 / 14.3 / 14.0: the background compiles took the CPU (and their draws were skipped), so FPS needs a session with a warm cache.
- Audio: the player heard stutter, drag and echo whenever the CPU struggled (crashes, heavy traffic). Requests without data 5.1 % of blocks (fh1nx-audio-nucleo 0.14 %, geo128 before the priorities 0.01 %). FMOD's threads (entry 82FB4AF8, and the stream decoder 82E4B478) run at 0x3B, below the raised main and render threads, so they starve when those are busy. Staged toml: both added to switch_guest_priority_entries (0x3A).

## 2026-11-04: second session on fh1nx-pases (stock clocks, 6.5 min, logs .local/sessions/2026-11-04-pases2)
0 shaders compiled (628 from the caches). With the new package, GPU per frame at 1,500 / 1,800 / 2,100 draws: 37.4 / 38.6 / 39.8 ms against 40.1 / 42.1 / 44.1 (fh1nx-audio-nucleo): -2.7 / -3.5 / -4.3 ms, 7-10 %. Audio: requests without data 0.06 % (5.09 % before FMOD's threads were raised). FPS fell (16.6 / 15.4 / 14.3 against 20.6 / 18.3 / 16.4): thread 82E4B478 (FMOD's stream decoder, NativeDecode) went from 14 % busy, 6.9 ms a frame, to 41 %, 26 ms, once at 0x3A: it spins, and 0x3A is not time-sliced. The FMOD mixer 82FB4AF8 stayed at 6 % busy. Staged toml: only 8255AE10, 825A6320 and 82FB4AF8 raised.

## 2026-11-04: third session on fh1nx-pases (stock clocks, 6 min, logs .local/sessions/2026-11-04-pases3)

Toml with only 8255AE10, 825A6320 and 82FB4AF8 raised (82E4B478 back at 0x3B). 82E4B478 back to 19 % busy, 10.5 ms a frame (41 %, 26 ms in pases2). Audio: requests without data 0.09 % (0.14 % fh1nx-audio-nucleo, 5.09 % before the raise), so the mixer alone is enough. FPS by draws 1,250-1,500 / 1,500-1,750 / 1,750-2,000 / 2,000-2,400 / 2,400+: 20.0 / 18.2 / 18.1 / 15.7 / 14.8 against 20.9 / 21.3 / 18.6 / 15.7 / 13.2 (audio-nucleo, 141 windows) and 16.6 / 15.8 / 16.4 / 14.3 / 12.5 (pases2); n = 2/4/4/16/4, so only the 2,000-2,400 bucket is solid: equal. The new shaders' GPU savings do not show as FPS at stock: the ring thread is 68 % busy at 19 us of CPU per draw (the same as before), the CPU is the limit. Frames over 50 ms: 58 % (heavier scenes, mean 2,028 draws against 1,599).

## 2026-11-04: defaults, two generator options from renut-nx, and the fresh PGO (the user asked for all three)

**Defaults (app/fh1_switch_defaults.toml).** `switch_guest_priority_entries = "8255AE10,825A6320,82FB4AF8"`,
`switch_audio_avoid_core = 1`, `fh1_dk_geometria_mb = 128` are compiled in now (the player's toml no longer needs them).

**Generator (sdk-fh1nx src/codegen, built from sdk-fh1nx now, not sdk-pinyon).**
- The sdk-fh1nx generator had crashed at its last step since 2a4a0e6d (sa2-nx's template names `register_files`, the
  writer gave none): fixed (codegen_writer.cpp). With FH1's manifest unchanged it writes the same 508 C++ files as the
  pinned sdk-pinyon binary, byte for byte; the pch has the GCC DEFINE_REX_FUNC form the tree already had.
- `rotate_word_shifts` (renut-nx): rlwinm / rlwimi with a mask that does not wrap as `x << sh`, `x >> (32 - sh)` or a
  32-bit rotate (one A64 instruction; devkitA64 GCC left `ror` + `and` or `bfi` + `ubfx` for the rotate of the
  duplicated word). Checked against the old form on all shifts and masks, 6.76 million cases, 0 differences.
- `non_argument_as_local` with `non_argument_as_local_keep` (renut-nx, from sa2-nx via peggle2-nx): r0, r2, r11, r12,
  f0, v32-v63 as C++ locals. The option existed here without the keep list or the hand-over; added: the keep list,
  `localizeNonArguments` (not in register_locals bodies, share_registers or keep functions), the hand-over as markers
  replaced once the function's locals are known (`//@na-in`: copies to ctx before a call to a keep function, a
  save/restore helper, a share_registers function, a tail call to one, and before every indirect call; `//@na-back`:
  copies back after a call to a keep function).
- `tools/non_argument_audit.py` (renut-nx's, adapted: REX_TAIL_CALL, ieee_ copies, register_locals sync lines, ref_
  copies left out, host calls transparent, `--keep` with the closure of returned values). On the tree without the
  option, `--noreturn=82A84DC0` (the C++ throw; without it 209 false RETs through the throw helpers sub_82A90538 /
  sub_82A90570): ENTRY 956 (917 of them r12: the SEH funclets and the helpers), RET 15; keep list 1,009 (788
  addresses + the helpers by name) + the 5 functions holding a whole-ctx mid-asm hook = 793 addresses in
  config/rexglue/analysis/fh1-nx-nonarg.toml. With the option: 71,243 of 76,792 functions localize them; HANDOVER 0;
  every ENTRY is a keep function; the 8 RET left are keep functions reading what keep callees (or, two of them, an
  indirect call: a vector family whose partial writes count as reads, and an f0 read reached only through a
  mid-instruction jump-table label) leave in ctx, as before.
- Generated code: `ctx.r11` uses 1,075,758 -> 14,151, `ctx.r12` 242,881 -> 8,767, `ctx.f0` 99,096 -> 842; rotates of the
  duplicated word ~48,000 -> 2,090. The tree before is in `.local/generated-before-nonarg` (the spliced bulk-locals tree);
  the new one is a full codegen, so the old PGO profile is mostly lost until the fresh one.
- Not taken from renut-nx: `dead_ctx_defs.py` (the scratch registers are locals now, and GCC drops dead writes to locals
  itself), `elide_lr_stores` (fh1_fisica_nativo's 82D3A528 override and the trace hooks read ctx.lr), `fp_mode_lookahead`
  and `dcbt_prefetch` (not measured there; 498 dcbt here).
- Built (2026-11-04): fh1nx-nonarg (out/nx-lto-novol, LTO + the old profile, 35 min): NRO 143.3 MB, `.text` 128.2 ->
  130.9 MB (GCC unrolls and inlines more with values in registers; the fresh codegen also loses what the old profile
  still covered). The 298 hottest functions (app/hot_functions.ld): instructions -2.8 %, memory accesses -4.1 %, 216
  shorter, 67 longer. Self-branches 24 in recompiled code: sub_82BA8948 and sub_82C01230 are new, both the game's own
  `b .` (sub_82C04248, sub_82C010A0) inlined into them; sub_82C74E78's is gone. Hooks 5 OK, tbl self-indexed 0 of
  97,787. ELF `.local/elf/fh1nx-nonarg.elf`, staged as fh1nx.nro.
- Instrumented NRO for the fresh profile (out/nx-pgo-gen, 35 min): 150.3 MB, 22 self-branches, staged as
  fh1nx-pgogen.nro (ELF .local/elf/fh1nx-pgogen-novol.elf).
- PC check: out/pc (Pinyon Shift's PC executable on FH1-nx/generated) rebuilt with `-DPINYON_SHIFT_FROZEN_CODEGEN=ON`
  (it was OFF: a build would have run Pinyon Shift's own codegen into generated/). Pinyon Shift's
  fh1-opening-sync.fh1test (fresh profile: boot, menus, the opening event's load, the Viper drive), hidden, on the
  25 Oct build and on the new code: both pass, the same four captures (drive frames 5700 and 5850 alike apart from
  timing).
- Next: one normal session with fh1nx-pgogen.nro (pgo/fh1_pgo_<N>.stream next to it), then move the 27 Oct pgo/*.gcda
  aside, tools/pgo_merge.sh, and the FH1_PGO=use build in out/nx-lto-novol.

## 2026-11-04: fh1nx-nonarg on the console, the fresh profile, the final build

**fh1nx-nonarg session** (stock clocks, handheld, 15 min, logs .local/sessions/2026-11-04-nonarg). No crash, no error
from the physics or audio checks. FPS by draws 0-1,250 / 1,250-1,500 / 1,500-1,750 / 1,750-2,000 / 2,000-2,400 /
2,400-2,800: 20.9 / 18.0 / 17.0 / 16.0 / 14.9 / 13.0 against pases3's 27.9 / 20.0 / 18.2 / 18.1 / 15.7 / 15.2: lower in
every bucket, at the same load (1,702 draws a frame against 1,755, 8-9 cars, box-plane calls per frame alike).
- rex_profile, CPU a frame: main thread 8255AE10 27.1 -> 35.6 ms, render thread 825A6320 21.7 -> 28.8 ms (+26 %
  both); the ring thread, whose code did not change, 34.5 -> 35.2. Recompiled code 25.1 -> 32.3 and 19.7 -> 26.2 ms.
- Not one function: almost every hot one +30-100 %. Helpers inlined before became calls (simde_mm_vmsum3fp128 0.01 ->
  0.67 ms a frame, __savefpr_14 / __restfpr_14), `.part` splits disappeared (sub_82CDEE38), and the hot code spread:
  90 % of the samples in 295 -> 470 64 KB blocks, the share in the first 16 MB 66 -> 51 %. The pattern of a build
  whose profile no longer matches: fh1nx-nonarg was built with the 27 Oct profile on a fresh codegen, so GCC dropped it
  for nearly every recompiled function (the static count had them 2.8 % shorter).
- Where the frame goes (the bottleneck): main thread 61 % busy, 33 % waiting on the step event (Pinyon Shift's step
  gate held about 4.1 s of every 10); render thread 51 % busy, 24 % in NtWaitForSingleObject, 12 % in
  WaitForGpuWrite (the ring), 9 % in the idle sleep of title_waits.cpp (no new frame from the simulation); ring thread
  61 % busy (ExecuteIndirectBuffer 26 %, IssueDraw 20 %, Dibujar 15 %, parcelTransact 11 %). The three threads take
  turns more than they overlap. Of the sampled instructions in recompiled code: guest-memory loads/stores about 42 %,
  ctx loads/stores about 20 %, host stack about 10 %, `msr fpcr` about 0 %.

**Fresh profile.** fh1nx-pgogen played 6.7 min (1785 MHz, three cores: its FPS does not count). The 27 Oct profile is
in .local/pgo-2026-10-27; tools/pgo_merge.sh merged fh1_pgo_1.stream into 343 .gcda.
- Ninja does not see the .gcda files as inputs (renut-nx docs/pgo-lto.md): the first use build recompiled 5 files and
  would have linked the objects compiled with the old profile. Stopped; built again with `--clean-first` (the
  scratchpad build_next.sh does that now).
- fh1nx-pgo2 (out/nx-lto-novol, 56 min): NRO 137.5 MB (143.3), `.text` 130.9 -> 125.1 MB; sub_82D2F348 0x5978 ->
  0x4E9C bytes (pases 0x4F78). Self-branches 21 in recompiled code, a subset of fh1nx-nonarg's 24 (sub_82BA8948,
  sub_82C01230, sub_82C3F7D8 gone); hooks 5 OK; 88,158 tbl/tbx, 0 self-indexed. ELF .local/elf/fh1nx-pgo2.elf,
  staged as fh1nx.nro (fh1nx-pgogen.nro taken out of the staging folder).
- Next: a stock-clock session on it against pases3. If it is not back at pases3 or better, non_argument_as_local is
  the cause, and .local/generated-before-nonarg goes back.

## 2026-11-04: fh1nx-pgo2 on the console (stock clocks, handheld, logs .local/sessions/2026-11-04-pgo2)

The fastest build so far. About 9 min of play in two parts: the console slept 2 h 8 min in between (every thread's log
stops at 17:29:56 and resumes at 19:38:04). On waking, the watchdog wrote fh1nx_hang.txt ("no swap for 7685.8 s"),
but the ring was empty (read = write) and frames resumed at once: a false alarm from the sleep, not a hang.
- FPS by draws 0-1,250 / 1,250-1,500 / 1,500-1,750 / 1,750-2,000 / 2,000-2,400 / 2,400-2,800: 24.7 / 22.6 / 20.2 /
  20.3 / 18.7 / 15.6, against pases3's 27.9 / 20.0 / 18.2 / 18.1 / 15.7 / 15.2. In scenes with 1,500+ draws:
  16.3 -> 19.2 FPS (+18 %), frame 62.1 -> 52.9 ms.
- CPU a frame against pases3: main thread 27.9 -> 24.3 ms, render thread 23.1 -> 20.0, ring thread 34.5 -> 32.1.
  So non_argument_as_local stays, and the fresh profile was the whole fh1nx-nonarg regression.
- The bottleneck shifts toward the GPU. In heavy scenes the GPU is busy 39.7 ms a frame, the same as pases3's 40.0.
  Its idle time between works fell from 21.7 to 13.0 ms. The main thread waits 41 % of the time on the step event, and
  the ring thread is idle 23 % (no work) plus 8 % in present / acquire. At 460 MHz the GPU caps these scenes at about
  25 FPS even if the CPU took no time.

## 2026-11-04: renut-nx's CPU passes ported (the user: "apply all the optimizations"; written, not built)

On a scratch copy (out/codegen_tmp/post), all 323 files compile (syntax check, Switch flags). Not in generated/ yet:
the next step is a fresh codegen with the new options, tools/codegen_post.sh, renut-nx's per-function locals chooser
(tools/locals_choice.py, adapted to compile plain -O3 objects from the LTO folder's commands), a PC check, then a new
instrumented build and profile session (the code changes again).
- Generator (sdk-fh1nx): REXGLUE_DUMP_IMAGE (the images the tools read; out/images); fcti_inline (also a fix: simde
  rounded fctid halves away from zero at 593 sites), fctiwz_inline, div_inline, dcbt_prefetch, in
  config/rexglue/analysis/fh1-nx-renut.toml with reserved_as_local.
- **REX_PHYS_HOST_OFFSET as 0 on the Switch** (pch_h.inja): the console always runs offset 0 ("Host page size 0x1000
  ... offset 0x0"), but as a run-time variable every computed guest access compared and branched: 832,356 such
  checks in fh1nx-nonarg's ELF. PhysicalHeap::Initialize stops the game if the offset is ever not 0.
- tools/codegen_post.sh runs, in renut-nx's order: pch_no_volatile, loop_barriers (now the guest-window barrier),
  pch_cold_traps, flush_mode_flow, vec_byteswap, pch_neon_shuffles, ro_constants (1,693 vector loads; the generator
  folds the scalars), float_loads, loop_locals, leaf_locals, fp_sign_ops, leaf_dead_stores, single_floats,
  vperm_one_source, inline_memcalls (on rexcrt_memcpy / rexcrt_memset, the SDK's host CRT: no guest stack slot),
  vec_unaligned_stores, dead_ctx_defs, flush_hoist, vsel_neon, loop_barriers again. Adapted: the source roots and
  entry point (from the image's PE header) of leaf_dead_stores / dead_ctx_defs; named functions without a generated
  body (rexcrt_*) count as host code; vsel_neon's pch name. Each has a FH1_GEN_* CMake switch (app/CMakeLists.txt);
  also FH1_GEN_VECTOR_LOCALS_BY_VALUE and FH1_GEN_MATH_FLAGS (-fno-math-errno).
- Counts on the scratch tree (default module): loop locals 7,209 regions, leaf locals 2,150 functions, dead writes
  17,376, leaf write-backs 3,025, flush checks proven 8,042 and hoisted 710, memcalls 1,593, byte reversals 41,976,
  vsel 1,841.
- Not taken: the fp_*_modeless / lookahead family (msr fpcr is about 0 % of the samples here), elide_lr_stores and
  lr_preserve (six hooks compare ctx.lr; the guest's C++ exceptions use the saved return addresses), skip_msr (the
  guest's interrupt-off sections share the SDK's global lock), inline_leaves / hot_layout / direct_calls (LTO, PGO
  and the generator's direct calls cover them), r1_local (needs renut-nx's per-function cost data), indirect-call
  promotions (need a PC census), and the Banjo-only steps (switch_goto, the XAudio limiter, store cards).

**Later the same day (fresh codegen with the new options, tools/codegen_post.sh into generated/, PC check).**
- tools/locals_choice.py (out/locals_choice): 6,155 functions with locals compared at -O3; loop-weighted cost -14.8 %
  with locals; 140 losers (off cheaper by more than 2 %) go to config/rexglue/locals_optout.txt.
- First PC run on the post-processed tree: no game thread started (thread stack size 0). Cause: the generator writes
  tail calls as `REX_TAIL_CALL(f);`, which renut-nx's tools do not parse (they look for `f(ctx, base)`), so 11,966
  calls were invisible; dead_ctx_defs dropped a register load a tail-called function still read, and the locals passes
  could see a function ending in a call as call-free. Fix: tools/tail_calls_plain.py, first step after
  pch_cold_traps, rewrites them as the call and `return;` (184 inside one-line blocks).
- Second PC run: the XMedia module failed to load (undefined RexFlushFlowMismatch / RexRoMismatch /
  g_rex_flush_flow_checked / g_rex_ro_checked). tools/pc/codegen_checks.cpp is linked into out/pc-fh1sdk's executable
  with `--export-dynamic-symbol` for the four (docs/building.md), so the module libraries resolve them.
- The PC crashed (host reboot) during the third run; rerun after the reboot.
- Third run (after the reboot): the main thread spun in sub_8247D520 (waits for byte 9 of a job's control block) a
  second into boot, from the destructor sub_825108A8: the singleton getter sub_82510928 released its temporary copy
  and the count reached 0, because sub_824E81A8 (smart-pointer assign) called AddRef with `mr r3,r4` written as a dead
  definition. Cause: leaf_dead_stores.load_mid_asm_hooks defaulted to renut-nx's app/generated, found no hooks in
  FH1's tree, so a hook test (`if (PinyonShiftGuardAssignAddRef(...)) { goto ...; }`) read as an unconditional goto
  and lost its fall-through. It affected leaf_dead_stores, dead_ctx_defs and single_floats. Fixed: the default is
  generated/* (199 hooks), and an empty hook list stops the step. (Found from a core dump: coredumpctl; ptrace_scope 1
  blocks attaching to the running game.)
- Fourth and fifth runs: boot, press start and the single-player menu, then SIGSEGV in RADV (libvulkan_radeon, a
  NULL it did not check) under VulkanPipelineCache::EnsurePipelineCreated, the same crash signature both times. The
  pre-optimisation out/pc build passes the test on the same driver, but out/pc is built on sdk-pinyon and out/pc-fh1sdk
  on sdk-fh1nx. The cause was sdk-fh1nx's SPIR-V translator: sa2-nx 1.0.3.1's patch inserts
  `var_main_vfetch_bound_ = createVariable(int ...)` between `var_main_tfetch_lod_ =` and its initializer, so
  tfetch_lod was an int variable receiving float stores (invalid SPIR-V). Fixed in sdk-fh1nx (the line moved above).
  Only the Vulkan backend uses that translator: the Switch (deko3d) never ran it.
- With both fixes the opening-drive test passes (three runs), captures alike to the out/pc build apart from timing.
  The PC checks (tools/pc/codegen_checks.cpp; FH1_VERIFY_LOG=<file>, since the runner drops the game's stderr on a
  pass, and totals every 30 s, since the game ends without static destructors): in one run, 178.6 million flush-mode
  checks proven by flow and 18.3 million folded read-only constants executed, 0 wrong.
- Next: the instrumented Switch build (out/nx-pgo-gen) on this tree, a profile session, then the FH1_PGO=use build.

## 2026-11-04: instrumented build on the renut-nx tree (fh1nx-pgogen-renut)

- out/nx-pgo-gen reconfigured (the FH1_GEN_* switches, all ON) and built, 20 min: NRO 109.7 MB (the previous
  instrumented build 150.3 MB), `.text` 92.1 MB. Self-branches 22 in recompiled code, the same functions as
  fh1nx-pgogen-novol; 54,779 tbl/tbx, 0 self-indexed. ELF .local/elf/fh1nx-pgogen-renut.elf, staged as
  fh1nx-pgogen.nro next to fh1nx.nro (still fh1nx-pgo2).
- Next: a profile session with fh1nx-pgogen.nro (stock clocks; its FPS does not count), then move pgo/*.gcda (the
  pgo2 profile) aside, tools/pgo_merge.sh, and the FH1_PGO=use build in out/nx-lto-novol with --clean-first.
- Profile session (2026-11-04 23:44 - 2026-11-05 00:00, 16 min, 16,200 swaps, handheld 460 MHz; logs
  .local/sessions/2026-11-05-pgogen-renut): no crash; physics and mixing checks 0 differences; the 5 errors are the
  ones pgo2's session had (update: paths, sub_83133430 80004001). The pgo2 profile moved to .local/pgo-2026-11-04-pgo2;
  fh1_pgo_1.stream merged into 343 .gcda. FH1_PGO=use build in out/nx-lto-novol started with --clean-first.
- fh1nx-renut (out/nx-lto-novol, LTO + the new profile, 30 min from clean): NRO 97.9 MB (pgo2 137.5), `.text`
  125.1 -> 85.6 MB; no missing-profile or coverage-mismatch warnings. Self-branches 22 in recompiled code: pgo2's 21
  plus sub_82C74E78 (the game's own `b .` sub_82C025E0 inlined into it, as before the nonarg build); 62,175 tbl/tbx, 0
  self-indexed. ELF .local/elf/fh1nx-renut.elf, staged as fh1nx.nro; pgo2 kept as fh1nx-prev.nro.
- Next: a stock-clock session against pgo2 (FPS by draws, rex_profile CPU a frame).

## 2026-11-05: fh1nx-renut on the console (stock clocks, handheld, logs .local/sessions/2026-11-05-renut)

13.5 min, 460 MHz handheld throughout; only the five known errors (update: paths, sub_83133430 80004001). A heavier
session than pgo2's: 2,137 draws a frame on average against 1,680 (12 windows above 2,800 draws; pgo2 had none).
- FPS by draws 0-1,250 / 1,250-1,500 / 1,500-1,750 / 1,750-2,000 / 2,000-2,400 / 2,400-2,800 / 2,800+: 28.0 / 24.2 /
  24.6 / 21.2 / 19.5 / 17.2 / 15.9, against pgo2's 23.8 / 22.6 / 20.2 / 20.3 / 18.7 / 15.6 / -. Faster in every
  bucket. With the same mix of draws (1,500-2,800, both sessions' windows as weights): 53.6 -> 49.2 ms a frame (-8 %,
  about +9 % FPS). In scenes with 1,500+ draws: 19.2 -> 19.5 FPS overall, despite the heavier mix.
- CPU a frame (every window, rex_profile): main thread (8255AE10) 23.8 -> 22.0 ms, render thread (825A6320) 19.8 ->
  17.4, ring thread 31.2 -> 34.7 (more draws: 18.6 -> 16.2 us a draw).
- The GPU sets the limit more often now: its idle time between works in the 1,500-1,750 bucket fell from 10.4 to 4.6 ms.
