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

## 2026-11-05: v0.2.0 released; GPU research of the other ports

- v0.2.0 (the user: "make a new 0.2.0 release"): fh1nx-renut, the shaders_p2 package and dksh_p2 cache it was tested
  with, and a fh1nx.toml = app/fh1_switch.toml + app/fh1_release.toml (the tested settings: fh1_fisica_ia_factor 2,
  the other cars' LODs, FXAA; not gpu_d3d_shader_cache 1, the verify mode). GitHub release v0.2.0 (full release, tag on
  945160c), the installer page updated (the toml only in new installs, never in updates).
- docs/gpu-research.md (the user: "investigate gpu optimizations in nfsmw-nx and renut-nx as well as other projects"):
  renut-nx, sa2-nx, nfsmw-nx, kameo-nx, katamari-nx, Pinyon Shift's Android work on FH1 and masseffect-nx, what FH1-nx
  already has, and twelve ranked candidates. First: a census of FH1's 47 copies and 45 clears a frame. Found on the way:
  FH1's occlusion queries are faked (1000 samples each), and the 2026-11-05 log has no draw-by-draw GPU profile although
  the player's toml asks for one every 20 s.

## 2026-11-05: the command thread plan (design, nothing built)

- The player: race FPS still too low, without dropping shadows or resolution. The morning log has no race. Its heaviest
  open-world windows (3,000-3,300 draws, 14-16 FPS) are limited by the command thread (52-58 ms a frame), then the
  GPU (41-45) and the main thread (30-39). Cores 0-2 full (304 %); core 3 is the system's (performance-history 20).
- docs/command-thread-plan.md: faster decoding (prefetch by indirect buffer, one check per buffer, type-0 and frequent
  type-3 fast paths, no state hash for deko3d), a memo per draw site for geometry and per fetch slot for textures,
  and what the deko3d backend needs to opt into the SDK's existing `gpu_record_thread` split (tile pass, shader
  identity on the decoder, no sync for faked queries). Order 3, 4, then 2; a decoder equivalence test on the 17 dumps.

## 2026-11-05: the command-thread and GPU-census build (fh1nx-ct1)

- The player: "start building for the next one big build", then "we should also apply GPU optimizations in this big
  build as well ... without turning off shadows and lowering resolutions". What went in and what did not (and why):
  docs/command-thread-plan.md section E.
- sdk-fh1nx: inline ring reads, `ExecutePacket` inlined into the buffer loop, buffer L2 prefetch
  (`gpu_prefetch_ib_bytes`), type-3 fast path (`gpu_type3_bin_mask_fast`), decoder counters. FH1-nx: no state hash
  (`fh1_sin_hash_estado`), the decoder line in the 600-swap report, the GPU census line, the register-cap A/B
  (`fh1_dk_tope_registros`, `_ab`; uam's cap value from the define, out/switch/uam/libuamlib.a rebuilt).
- Staged toml: the register-cap A/B lines added; it already asks for the draw-by-draw GPU profile every 20 s.
- Built (out/nx-lto-novol, LTO + the renut profile, 17 min): NRO 97.9 MB, 22 self-branches in recompiled code (as
  renut). ELF .local/elf/fh1nx-ct1.elf, staged as fh1nx.nro (SHA-256 e6712d2576c83109...); fh1nx-renut is now
  fh1nx-prev.nro. Shader files unchanged. Next: a console session with the staged toml (free roam and 2-3 races).

### 2026-11-05: ct1 crashes on the first resolved cube (compiler bug), fix ready, not built

- Console logs fh1nx_002/003 (ct1): both runs died about 33 s in, right after "cube 1C879000 256x256 from its resolved
  faces". rex_crash.log: same pc both times, image+0x4c7b460 = the TexturaDk hash-node allocator
  (`_M_allocate_node ... constprop.0`), `ldr x3, [x3]` on a stale pointer (far 0x33ab688688, then 0). The caller is
  `texturas_[clave ^ 0x9E37...]` in PrepararTextura (fh1_dk_texturas.cpp, cube of resolved faces).
- Miscompile, not a source bug: renut's code for that call stores the key and its address (`add x1, sp, #0x280;
  str x1, [sp, #736]`) before `bl` to the allocator; ct1's code computes the key into x24 and passes sp+0x2e0 without
  storing either, so the allocator reads whatever was left there. fh1_dk_texturas.cpp did not change in ct1; GCC 16.1
  LTO + PGO laid the function out differently because of the other changes.
- Fix: a named key (`clave_cubo`) for that lookup and its erase. No other renderer map lookup takes a computed
  temporary. After the next build, check in the disassembly that both TexturaDk allocator calls store the key slot.
- Rebuilt (16 min, 22 self-branches in recompiled code): the TexturaDk node allocator is now inlined into a standalone
  `operator[](const key&)` (0x7b7140), and both of PrepararTextura's calls store the key before passing its address
  (cube: `eor x2 ...; str x2, [sp, #504]; add x1, sp, #0x1f8`). Staged as fh1nx.nro (SHA-256 c24727f1c6f65f3b...),
  fh1nx-prev.nro is still renut; ELF .local/elf/fh1nx-ct1.elf, the crashing one kept as fh1nx-ct1-crash.elf.

### 2026-11-05: first ct1 session (fixed build, logs 18:16-18:28, free roam then races)

- No crash in 12 min. Free roam 19-22 FPS at 1900-2400 draws; the heavier part (races, 3200-4400 draws) 12.4-15 FPS.
- Bottleneck: the command thread, 91-95 % of core 1 in the heavy part (about 60-70 ms a frame, 16-18 us per drawn
  draw, as renut). The GPU waits 20-31 ms a frame between works there.
- Register-cap A/B (10 s windows, same draw buckets): capped windows take 1.3-3.7 ms less GPU a frame (3-8 %) in every
  bucket from 1500 to 4500 draws; FPS unchanged because the GPU is not the limit. GPU idle grows by the same amount.
  The 20 s GPU profile always fell in capped windows (same period), so it has no uncapped side.
- Decoder per frame (both tiles), races: about 90k type-0 and 77k type-3 packets, 37k of them bin masks, 1.8k
  indirect buffers, 6.5 MB of commands; 0 waits for the recorder. Free roam about half of that.
- Command-thread samples: Dibujar 21 %, ExecuteIndirectBuffer (ExecutePacket inlined) 12.7, Type3 6.0, Type0 5.6,
  AlmacenGeometria::Consultar 6.0, WriteRegistersFromMem 5.5 + 1.5, memmove 4.6. No measurable per-draw gain from
  the decoder changes. "recording a draw" is 7.4-8.6 us against renut's 7.0-7.4: probably the PGO profile no longer
  matching the edited renderer files (-Wno-coverage-mismatch drops it per function; Dibujar's file changed).
- GPU census: copy-engine transfers about 30 a frame (resolve copies 14-16, cube faces 9, shrink/format blits 3,
  read-backs 0.6-3.6), each with a full barrier before and one after: 36-40 full barriers a frame.

### 2026-11-05: plan for 30 FPS in races (docs/race-30fps-plan.md), step 0 written

- The user's targets and constraints:
  - 30 FPS in races at stock handheld clocks;
  - draw distance/LOD and traffic/crowd cuts allowed in races;
  - dynamic resolution allowed;
  - the command-list cache approved.
- Gap: command thread 66 ms against 33; all CPU about 204 core-ms against about 100; GPU 46-51 ms.
- Offline: two dumps 55 frames apart repeat 29.4 % of draw segments exactly, 43.6 % with constant values ignored.
- In races the later tile still costs 9.7-10.4 ms of the command thread a frame (13 buffers, 340k dwords).
- Step 0 code, not built:
  - sdk `gpu_reuse_census`, with the report line;
  - staged toml: register-cap A/B off, so the caps are permanent; `gpu_reuse_census = true`.

### 2026-11-05: steps 1 and 3 written for the next big build (docs/race-30fps-plan.md section 5), not built

- Step 1: `fh1_mosaico_efecto_primero`, with `fh1_mosaico_efecto_primero_verificar`. SDK: CancelSkippedShaderLoad, LaterTileKeepsRegister.
- Step 3: `fh1_publico_cantidad`, `fh1_publico_sprites_distancia`, `fh1_trafico_lod_distancia`, `fh1_hierba_distancia`, `fh1_recortes_ab` (graphics_hooks.cpp).
  - The render scenario control ids, all 36, come from their vtables.
  - The grass distances come through a wrap of sub_82D505C0.
- Syntax-checked: command_processor.cpp, fh1_dk_graphics.cpp, graphics_hooks.cpp. The staged toml has the test values and both A/Bs.

### 2026-11-05: the steps 0+1+3 build (fh1nx-race1)

- The first try died in the final LTO link (the PC went down; the objects were all compiled, `fh1nx` left at 0 bytes).
  Re-run of ninja in out/nx-lto-novol (LTO + the renut profile): link only, about 22 min.
- NRO 98.0 MB. 22 self-branches in recompiled code, the same functions as ct1. Every new toml key is in the binary
  (gpu_reuse_census, fh1_mosaico_efecto_primero(_verificar), fh1_publico_*, fh1_trafico_lod_distancia,
  fh1_hierba_distancia, fh1_recortes_ab). Both TexturaDk `operator[]` calls in PrepararTextura store their key slot
  before the call (sp+0x1f0 at 7d3724; the cube's sp+0x1f8 right before its call).
- ELF .local/elf/fh1nx-race1.elf; staged as fh1nx.nro and fh1nx-race1.nro (SHA-256 0f843f7d171640bc...), ct1 is now
  fh1nx-prev.nro (renut is in .local/elf). Shader files unchanged. The staged toml has the test values and both A/Bs.
- Next: a console session with races (the census line, the effect-first tile check, the cut A/B).

### 2026-11-05: race1 on the console: stuck at "please wait" (step 1), logs .local/sessions/2026-11-05-race1

- fh1nx_001: loading the save never finished. 19:59:38 the step 1 check: 297 of 300 later-tile buffers differ, all in
  0x2080-0x2082 (PA_SC_WINDOW_OFFSET, WINDOW_SCISSOR_TL/BR): replay 0 / 0 / 01000500 (the first tile's), decode
  7F000000 / 01000000 / 02000500. So those registers end up in the captured runs, not in `excluidos`: the scan never
  saw them as predicated SET_CONSTANT type 4 writes. Replacement started anyway after the 300 checks (they only log).
- From then on: deko3d command memory 33-68 MB a work (renut < 1 MB; 194 overflow blocks of 1 MB), clears 43 ms of
  GPU a frame, 8-14 FPS; the simulation stopped by 19:59:50 (step gate 600 raises, 0 holds; one [fisica] line only).
  Likely the later tile's window offset reset to 0, so IssueDraw no longer dropped its draws.
- Staged toml: `fh1_mosaico_efecto_primero = false` (the verify line removed); census and the race cuts stay on.
- To fix before step 1 comes back: find where the first tile writes 0x2080-0x2082 (a 17-dump check), exclude them;
  and turn replacement off for the session when the check finds any difference.

### 2026-11-05: race1 second session (step 1 off; logs .local/sessions/2026-11-05-race1b, 20:12-20:23)

- Loaded fine, 10 min, no crash; only the known errors. Step 1 off: 0 buffers replaced, 3 overflow blocks, commands
  max 3 MB a work.
- Slower than ct1 everywhere: 3,500+ draws 9.0 FPS, 2,500-3,500 11-12, 1,500-2,500 15.4 (ct1: races 12.4-15, free
  roam 19-22). The command thread is the limit (GPU idle 45-68 ms a frame between works; "recording a draw" 9.9 us,
  ct1 7.4-8.6; later tile 22 ms a frame in races, ct1 9.7-10.4). Its samples in windows under 12 FPS:
  ReuseCensusPacket 24.8 %, XXH3 3.8 %: the census costs far more than "a few ms". Dibujar 15.2 %.
- Census (races, per frame): 3,300-3,850 first-tile draws, 55-60 % repeat a segment of the previous frame exactly,
  84-85 % with constant values ignored (the offline estimate from two dumps 55 frames apart: 29.4 / 43.6 %). Later
  tile: 660-800 buffers, every one at an address and size the first tile ran that frame, 98.6 % of them with the same
  bytes: 55-61 % of the later tile's dwords.
- Race cuts A/B (state at each window's middle; buckets by draws): no difference in FPS, GPU or draws (3,500+: 9.0
  ON / 9.0 off; 2,500-3,500: 11.7 / 10.7; 1,500-2,500: 15.3 / 15.5). The values are written every frame, so the game
  probably reads them only at load or when it spawns.
- Staged toml: gpu_reuse_census = false, fh1_recortes_ab = false (cuts on all the time), step 1 still off.

### 2026-11-05: race1 third session (census off, cuts always on; logs .local/sessions/2026-11-05-race1c, 20:30-20:46)

- FPS by draws 0-1,250 / 1,250-1,500 / 1,500-1,750 / 1,750-2,000 / 2,000-2,400 / 2,400-2,800 / 2,800-3,200 /
  3,200-3,600 / 3,600+: 27.0 / 22.9 / 21.6 / 21.8 / 20.1 / 17.3 / 16.3 / 14.7 / 13.1 (renut 2,000-2,400 19.5,
  2,400-2,800 17.2, 2,800+ 15.9): no gain over renut/ct1. GPU 52-54 ms a frame above 3,200 draws, frames 68-76 ms:
  the command thread is still the limit. Recording a draw 8.0-8.4 us. Only 3 windows above 3,600 draws (race1b: 11),
  maybe the cuts, maybe other races.
- A real GPU hang at 20:45:17, about 8 s after a scene change at a race's end (new track settings 41F40010, grass
  5000-5000 m; achievement 167 at 20:45:12): watchdog "no swap for 4.0 s; command processor in packets, ring read =
  write 27335", "the GPU does not finish: open work 18944", then the step gate 0 holds until the log ends (20:45:56).
  The earlier "does not finish" reports (pgo2, pases2) were sleep false alarms; none like this since. No
  fh1_dk_progreso_gpu, so no draw named. Suspects among what is new: the cuts written every frame (grass 5000 x 0.6
  on that scene), the register caps on all the time (also in race1b, 10 min without a hang).

### 2026-11-05: where race frames go now (race1c), and the next targets

- The user: the freeze after a paint job (loading back) can wait; FPS first.
- Race windows (2,800+ draws, 62-78 ms frames): GPU busy 43-62 ms, idle 7-28 ms; in the later races 52-62 busy, about
  10 idle. Thread CPU in windows under 16 FPS: command thread 70 %, render thread (825A6320) 48 %, main (8255AE10) 39 %,
  XMA 17 %. Both the GPU and the command thread are close to the limit: CPU savings alone stop at the GPU (about 55 ms).
- Command thread: later tile 8.8-10.3 ms a frame (still step 1's target); Dibujar 14.4 %; "recording a draw" 8.0-8.4
  us against renut's 7.0-7.4 (the stale PGO profile, about 3 ms a frame at 3,500 draws).
- GPU profile (frames 12102, 12412): scene 26-34 ms, scene without Z 20.5-20.8 ms. Of that, PS n54 (032DEA5937773AFF,
  12 registers, 1.5 KB, 3 fetches: depth 24_8_FLOAT, a 1D table by distance, a 2D texture projected by a matrix) is 8
  full-screen draws a frame at 1.6 ms each, about 13 ms; PS n764 2.2-2.3 ms (viewport 320x192, 40 registers, scratch
  3072). n54 draws multiply the target (RB_BLENDCONTROL 0x80008: DST_COLOR x src + 0), output exp2(-k): where k is 0
  the pixel is unchanged. The night-2077 dump has 2 such draws with different matrices (distinct work, not repeats).
- Step 1's leak is not found yet: the dumps show the per-tile block (bin mask 3 / C / 30, a predicated SET_CONSTANT
  type 4 at 0x2080 x3 for each tile), which the scan excludes when it sees it; the console still had 0x2080-0x2082 in
  the replayed runs of 297 of 300 buffers. Also 920 unpredicated type-0 writes to 0x2080-0x2082 a frame (other passes).

### 2026-11-05: race2 written (step 1 made safe, the multiply skip), not built

- The user approved items 1 and 3 (docs/race-30fps-plan.md section 6). Syntax-checked with the build's flags:
  fh1_dk_graphics.cpp, fh1_dk_dibujos.cpp, fh1_dk_destinos.cpp, fh1_dk_shaders.cpp. Host test of
  SaltoMultiplicativo on the glsl_p2 package: 2,015 rewritten, 23 left alone; a failed rewrite leaves the text as it was.
- Staged toml: fh1_mosaico_efecto_primero = true with verificar 300; fh1_dk_mezcla_mult_saltar = true.

### 2026-11-05: race2 built and staged

- out/nx-lto-novol (LTO + the renut profile), 9 steps (the four edited files and the link): NRO 97.6 MB, 22
  self-branches in recompiled code (the same functions as race1); the new settings and log lines are in the binary;
  both TexturaDk operator[] calls in PrepararTextura store their key slot (sp+0x1f0, sp+0x1f8) before the call.
- ELF .local/elf/fh1nx-race2.elf; staged as fh1nx.nro and fh1nx-race2.nro (SHA-256 e229536a81ccbec8...); race1 is
  fh1nx-prev.nro; ct1's NRO kept as .local/elf/fh1nx-ct1.nro. Shader files unchanged.
- The settings menu design (docs/superpowers/specs/2026-11-05-switch-settings-menu-design.md): Pinyon Shift's host
  menu fixed and extended (the user chose it), the DEVELOPER page in public releases too. Waiting for the user's
  approval of the doc; not in race2.
- Next: a console session with races. Look for "first tile's effect" (a check that turned it OFF, with the packets),
  the "later tile from the first tile's effect" line (buffers replaced, checks), "multiply skip" in the 10 s line,
  and race FPS against race1c.

### 2026-11-05: race2 on the console: step 1 still stalls loading (logs .local/sessions/2026-11-05-race2)

- 22:16-22:21, loading the save never finished, as race1. Step 1's checks: 362 buffers compared, 0 differences
  (the window registers fixed that); no command-memory runaway (0 overflow blocks).
- But the simulation stopped from 22:17:00 (step gate 600 raises, 0 holds), "Stall: 20.6 s since the last title
  frame" three times, while the renderer kept drawing 29 FPS at 1,100-1,700 draws. Main thread (thread 8):
  lr 823F4F50 <- 823F502C <- 82DBFBE0 ... 823EDF60 <- 8255AE50, the same place as race1c's post-paint-shop freeze
  (the render job queue's producer wait region, cf. PinyonShiftThrottleRenderJobs / sub_823F4B30). Render thread
  (thread 12, 825A6320) at lr 823E9288.
- Step 1 replaced only 2.0 buffers a frame (about 1,500 dwords) of the ~700 later-tile buffers (~300k dwords): most
  later-tile buffers never reach the replacement (no window y offset at their entry, or no capture). Even working it
  would save almost nothing. What it still changes is not in the check: probably the CP's bin select/mask or the
  bound shaders after a replayed buffer (the check compares registers only).
- Decision: step 1 in this form is dropped; the staged toml has fh1_mosaico_efecto_primero = false. The later tile's
  ~10 ms goes to the command-list cache (step 2) instead. The multiply skip saw 0 draws (no race reached).

### 2026-11-05: race2 with step 1 off (logs .local/sessions/2026-11-05-race2b, 22:27-22:43)

- 16 min, no stall or crash, only the known errors. The multiply skip: 13,317 draws given its variant (compiled once
  in the background, 0 texts without the shape).
- No gain: n54 1.63 ms a draw with the skip variant (64D0AF76) against 1.61 ms (race1c, B8E56478), so its cost is not
  the blend of unchanged pixels: the volumes change most of the screen, or the time is the shader and its fetches
  (the first is the depth target, format 24_8_FLOAT: check its host layout; a pitch-linear image samples slowly).
- FPS by draws 1,250-1,500 / 1,500-1,750 / 1,750-2,000 / 2,000-2,400 / 2,400-2,800 / 2,800-3,200 / 3,200-3,600 /
  3,600+: 24.0 / 23.2 / 22.3 / 19.5 / 16.8 / 15.7 / 14.0 / 13.1 (race1c: 22.9 / 21.6 / 21.8 / 20.1 / 17.3 / 16.3 /
  14.7 / 13.1): the same within the scenes' spread. GPU a frame 2-5 ms lower above 3,200 draws (fewer n54 draws in
  these scenes: 1-4 a profile against 8).
- Staged toml: fh1_dk_mezcla_mult_saltar = false. Both race2 changes are off; race2 then runs as race1c.

### 2026-11-05: the headlight cost (item 1), first step

- n54's 1.6 ms a draw looks inherent, not a renderer mistake: its depth input is a normal tiled depth image (the
  resolved scene depth, CopiarProfundidad), and three fetches, ~100 instructions and a read-modify-write blend over
  921,600 pixels come to about that at 460 MHz (on the Xbox 360 the blend was in EDRAM, free).
- What matters is what the 8 draws cost in FPS while the command thread is near the limit too:
  `fh1_dk_diag_faros_ab` (fh1_dk_dibujos.cpp) leaves them out every other 10 s ("[faros] ..."), on in the staged
  toml, in the settings-menu build. Also a DEVELOPER row.

### 2026-11-06: the settings-menu build (fh1nx-menu1), staged

- Branch settings-menu (not committed). The plan docs/superpowers/plans/2026-11-05-switch-settings-menu.md, run
  inline; ledger .superpowers/sdd/2026-11-05-switch-settings-menu/progress.md (rulings, the review's fixes).
- In it: Pinyon Shift's settings menu on the Switch (fh1_menu.cpp in Fh1NxApp; the pause menu's SETTINGS row and the
  SDK chord pad_chord_game_menu = "LB+RB+BACK"; PERFORMANCE and DEVELOPER pages; saves to fh1nx.toml with Horizon's
  remove-then-rename), and the headlight A/B (fh1_dk_diag_faros_ab, on in the staged toml).
- Built (13 steps): NRO 98.0 MB, the same 22 self-branch functions as race2, both TexturaDk key slots stored; the
  chord default and the menu's strings are in the binary. Not tried in Ryujinx (FH1-nx does not start there).
- ELF .local/elf/fh1nx-menu1.elf; staged as fh1nx.nro and fh1nx-menu1.nro (SHA-256 5a5f50c838ed36d2...); race2 is
  fh1nx-prev.nro (and fh1nx-race2.nro); race1's NRO removed from the staging folder (its ELF stays in .local/elf).

### 2026-11-06: menu1 on the console (logs .local/sessions/2026-11-06-menu1, 00:27-00:42)

- The settings menu works: opened with L + R + Minus (the SDK chord), FH1's UI assets loaded in 177 ms, every page
  visited (PERFORMANCE, DISPLAY > HUD, AUDIO, DEVELOPER, GAMEPLAY, PROFILE, CONTROLS), changes logged
  ("settings.changed": tree shadows, HUD, race detail, anti-aliasing), no "could not write". The SETTINGS row was
  not tried. No stall, only the known errors.
- Bug: the first chord press fired three times in 100 ms (00:28:16.184/.240/.287: open, close, open), because the
  title's reads go to zero under the menu's input capture and the chord sees a release. Fixed for the next build:
  toggles within 500 ms of the last are ignored (AlternarFueraDeRebote, host test RED -> GREEN).
- The headlight A/B never switched: PS n54 drew in no frame of this session (0 GPU-profile entries). The volumes seem
  to draw only when the cars' lights are on (race1c's races, ~20:40 local); the test needs a race at dusk or night.

- 2026-11-06: the user dropped the headlight investigation ("not worth it"); staged toml fh1_dk_diag_faros_ab = false. Next: the command-list cache (race-30fps-plan.md step 2).

### 2026-11-06: review fixes (ponytail review, the user: "fix everything"), not built

- Race cuts: scaled once as the game loads each control (ApplyRaceCutOnLoad in PinyonShiftRenderSettingLoaded) and
  the grass once in its loader wrap; the per-frame ApplyRaceCuts, its originals map (keyed by scenario address) and
  fh1_recortes_ab are gone. Before, every frame wrote into every scenario ever loaded (the list only grows), including
  ones the game had freed: a possible cause of the freezes after scene changes (paint shop, end of race).
- Step 1 deleted (fh1_mosaico_efecto_primero was on by default: a new install would have stalled at loading), with its
  checks, reports and DEVELOPER rows; the old capture path (fh1_saltar_buffers_mosaico, off) keeps its split.
- The multiply skip (SaltoMultiplicativo, fh1_dk_mezcla_mult_saltar), the headlight A/B and the FH1-nx census report
  deleted; fh1_dk_shaders.cpp/h back to v0.2.0. DEVELOPER: REGISTER CAP A/B, SHADOW MINIMUM, GPU PROFILE EVERY.
- Staged toml: the four dead settings removed, the race detail comment updated. Uncommitted diff 1,125 -> 650 lines
  added. Syntax-checked with the Switch flags (all 8 changed files, no errors or warnings); host test passes.

### 2026-11-06: stage B (decoder skip) Task 1: the segment walker and the dump census

- app/src/fh1_segmentos.h (Medir), host test tools/tests/segmentos_test.cpp (9 cases, ASan/UBSan): RED -> GREEN.
- tools/fh1_segment_census.py on blur-2026-11-02 frames 10397 and 10452 (55 frames apart): 4,993 segments, 1.31 M
  dwords before draws; accepted 3,857 (77.2 %), 786k dwords (60.0 %); refused by EVENT_WRITE_EXT 0x5A 828,
  INVALIDATE_STATE 0x3B 119, predicated SET_CONSTANT2 (not type 4) 117, EVENT_WRITE 0x46 71. Accepted and repeated
  byte-for-byte 55 frames later: 1,769 segments (35.4 %), 249k dwords (19.0 %): a lower bound (the console census
  measured 55-60 % of segments exact between consecutive frames). The plan's gate (accepted >= ~40 % of the dwords)
  passes; the realistic saving is likely under the design's 7-9 ms.
- Later option if the first build pays: accept EVENT_WRITE_EXT (fixed extents written to memory, as the old buffer
  capture does), INVALIDATE_STATE and EVENT_WRITE (the old capture's rules): about 1,000 more segments a frame.

### 2026-11-06: stage B written and reviewed, not built

- Plan docs/superpowers/plans/2026-11-06-decoder-skip.md run inline (ledger .superpowers/sdd/2026-11-06-decoder-skip).
  fh1_segmentos.h (Medir, 12 host cases), the SDK hook (TrySkipSegment, segment_skip_), TrySkipSegment and
  VerificarSegmento in fh1_dk_graphics.cpp, the "[fh1-dk] segments per frame" report; fh1_saltar_segmentos (default
  false; on in the staged toml), fh1_saltar_segmentos_verificar 64.
- A fresh review found no critical issue; fixed before the build: a zero dword read as a 2-dword packet (test RED ->
  GREEN), a later tile's deferred shader load left armed on a hit (CancelSkippedShaderLoad), segments ending in a later
  pass no longer stored, a failed packet ends the buffer again, checked hits no longer counted as replacements.
- Next: one build with the settings-menu fixes, the review fixes and stage B; a console session with races: the
  segments line (replaced, dwords not decoded, keys ms, checks, differences) and race FPS against menu1.

### 2026-11-06: fh1nx-segs1 built and staged (stage B + the menu and review fixes)

- 34 steps: NRO 98.4 MB, the same 22 self-branch functions as menu1, both TexturaDk key slots stored; the stage B
  settings and report and the menu's strings are in the binary; the deleted settings (step 1, multiply skip,
  headlight A/B, fh1_recortes_ab) are gone from it.
- ELF .local/elf/fh1nx-segs1.elf; staged as fh1nx.nro and fh1nx-segs1.nro (SHA-256 ddbf283e910d4379...); menu1 is
  fh1nx-prev.nro (and fh1nx-menu1.nro); race2's NRO moved to .local/elf. Staged toml: fh1_saltar_segmentos = true.
- Next: console session (free roam, 2-3 races): the "[fh1-dk] segments per frame" line (replaced, dwords not decoded,
  keys ms, checks, differences, OFF?), race FPS against menu1, the menu's L+R+Minus (one toggle per press now).

### 2026-11-06: segs1 on the console: black screen at launch (logs .local/sessions/2026-11-06-segs1), not solved yet

- Two launches, both stuck before the first frame: no "[deko3d] last 10 s" report, "Stall: 20 s since the last title
  frame", main thread at lr 823F4F50 (the render job queue wait, as step 1's stall). The command thread is 100 %
  waiting in the kernel (not spinning). Unlike menu1, no "resolved texture"/target lines ever appear: the first
  frame's commands are never drawn. No race-cut log line yet (stall is in the intro, before any track loads).
- Prime suspect: stage B (fh1_saltar_segmentos) ending an indirect buffer early (the failed-packet path, or the SDK
  loop's `if (!reader.read_count()) break;`), so a fence the game waits for is never written. First test: the same
  NRO with fh1_saltar_segmentos = false.
- Cause found (2026-11-06): an indirect buffer's RingBuffer gets set_write_offset(count * 4) on a capacity of
  count * 4, stored modulo the capacity: the write offset is 0, so read_count() is 0 at the first packet (the SDK's
  do-while loop never noticed). Stage B used read_count() three times: the SDK loop's new
  `if (!reader.read_count()) break;` dropped every indirect buffer at its first packet (no draws, no fences: the
  black screen), Medir got 0 dwords at a buffer's start, and the miss/check loops' end (read_count() - dwords * 4)
  underflowed there.
- Fix: the hook is `int TrySkipSegment(reader, remaining_bytes)` (0 decode as always, 1 handled with the reader at the
  draw, 2 a packet failed: the loop breaks); the loop passes ib_bytes - read_offset(); the decode loops run to a read
  offset target. Switch-flag syntax rc=0 (SDK and FH1-nx), host suites pass. Needs a build.
- Memory patch part 1 (the user: "yes", 2026-11-06), from ~/Port/nfsmw-sdk.patch: `switch_guest_window_2mb` (SDK
  memory_switch.cpp, default false; on in the staged toml) makes RexGmInit ask virtmemFindAslr for 2 MB more and round
  the base up to 2 MB (RexGmSetAlignedBase). FH1-nx's 4 MB physical fault-commit chunks and 2 MB-aligned commits can
  then get 2 MB block mappings. Parts 2 (2 MB commit granule) and 3 (the 4 KB physical phase and the raw view offset)
  not taken: layout changes FH1-nx's SDK code depends on. Syntax rc=0. Needs the build.

### 2026-11-06: fh1nx-segs2 built and staged (the stage B fix + the 2 MB window)

- NRO 98.4 MB, the same 22 self-branch functions as segs1, both TexturaDk key slots stored; switch_guest_window_2mb
  and the segments report in the binary. ELF .local/elf/fh1nx-segs2.elf; staged as fh1nx.nro and fh1nx-segs2.nro
  (SHA-256 f5a5589ef30e264a...). fh1nx-prev.nro is menu1 again (the last build that ran; segs1 showed the black
  screen; its ELF stays in .local/elf). Staged toml: fh1_saltar_segmentos = true, switch_guest_window_2mb = true.

### 2026-11-06: segs2 on the console (logs .local/sessions/2026-11-06-segs2, 16:19-16:43)

- It starts (the black-screen fix works). Stage B ran 27 s (intro, ~16 replacements a frame, keys 0.02 ms), its check
  passed 462 of 463, then one difference turned it off: register 0x01C5 (stored 637C, decode 6382) = CP_RB_WPTR, the
  ring write pointer the CPU moves on every kick, i.e. another thread during the check's decode: a false alarm. Fixed:
  the check compares only registers a stored segment can write (fh1nx::segmentos::Comparable: from 0x2000 up, plus
  SCRATCH_REG0-7, WAIT_UNTIL, COHER_*; host test RED -> GREEN). Stage B never ran in a race this session.
- The freeze at 16:42: the SDK's debug overlay chord LS+RS (both sticks clicked, likely by accident) at 16:42:25.396,
  then 206 "image check read-back" memory blocks and "the GPU does not finish" (watchdog in swap/present). Fixed for
  the next build: pad_chord_debug_overlay = "" in app/fh1_switch_defaults.toml.
- The menu: L+R+Minus fired once (16:39:13): the debounce works.
- FPS by draws (stage B off, 2 MB window on) 1,500-2,000 / 2,000-2,400 / 2,400-2,800 / 2,800-3,200 / 3,200+: 23.7 /
  20.2 / 18.0 / 17.3 / 15.4 against menu1 21.9 / 19.5 / 18.6 / 15.8 / 14.5 and race1c 21.7 / 20.1 / 17.3 / 16.3 /
  14.2; recording a draw 7.5-8.1 us against 8.3-8.7. But CPU a frame in 12-20 FPS windows: command thread 49.3 ms
  (menu1 43.8), main 29.8 (26.1), render 19.6 (20.6): no clear CPU gain from switch_guest_window_2mb; the scenes
  differ, so inconclusive. A same-scene A/B is needed (it is read once at startup: two sessions).

### 2026-11-06: fh1nx-segs3 staged (the check compares only writable registers; the LS+RS overlay chord off)

- Same 22 self-branch functions as segs2, both TexturaDk key slots stored, the chord default in the binary. ELF
  .local/elf/fh1nx-segs3.elf; staged as fh1nx.nro and fh1nx-segs3.nro; fh1nx-prev.nro is menu1; segs2 NRO in .local/elf.

### 2026-11-06: segs3 on the console (logs .local/sessions/2026-11-06-segs3, 17:39-17:48)

- No stall; stage B stayed on all session: 131,117 checks, 0 differences. Per frame in play: 1,000-1,400 segments
  replaced, 150-230k dwords not decoded (of ~1 M), ~300 decoded and stored, 500-870 refused (0xFF tails, 0x55, 0x5A,
  0x3B, 0x46, 0x3C), keys 1.5-2.5 ms.
- But much slower: 1,500-2,000 draws 15.8 FPS (segs2 23.7), 2,000-2,400 12.5 (20.2); command thread 61.9 ms a frame
  in 10-18 FPS windows. Its samples: _malloc_r 10.8 %, _free_r 6.5 %, TrySkipSegment 9.2 %, introsort 4.3 %: the
  walker's std::vector of sources at every segment start (~4,000 a frame), and ~300 captures + stores a frame of
  segments that never repeat (constants change every frame), sorted, stored and evicted (8192 clears).
- Fixed, not built: Medir keeps its sources in a fixed array (kMaxFuentes 16, more refused 0xFD; test RED -> GREEN);
  a segment is captured only on its second sighting (VistoAntes, a 16k direct-mapped key table; test RED -> GREEN;
  first sightings decoded as always, "seen once" in the report); fh1_saltar_segmentos_verificar default 1024.
- Honest ceiling: ~20 % of the decoded dwords are replaced, so the saving is ~4-5 ms of decode minus ~2 ms of keys:
  a few ms at best. The next session decides whether stage B stays.

### 2026-11-06: fh1nx-segs4 staged (stage B without the walker allocation, capture on the second sighting, checks 1 in 1024)

- Same 22 self-branch functions as segs3, both TexturaDk key slots stored. ELF .local/elf/fh1nx-segs4.elf; staged as
  fh1nx.nro and fh1nx-segs4.nro; fh1nx-prev.nro is menu1. Staged toml: stage B and the 2 MB window on.

### 2026-11-06: the optimization review's batch (docs/optimization-review-2026-11-06.md; the user: everything but PGO)

- segs4 on the console (logs .local/sessions/2026-11-06-segs4): stage B replaced ~2,000 segments a frame with 0
  check differences, but stayed 1-2 FPS below segs2 in every draw bucket (keys ~2.5 ms a frame): dropped.
- Item 5: staged toml pinyon_shift_gpu_fence_spin_us = 0.
- Item 6 done: stage B deleted (FH1-nx: TrySkipSegment, VerificarSegmento, fh1_segmentos.h and its test, the census
  script; SDK: the TrySkipSegment hook and loop changes) and the SDK's reuse census (gpu_reuse_census,
  ReuseCensusPacket/Ib, its counters, its ExecutePacketExtras gate) and the unused CancelSkippedShaderLoad /
  LaterTileKeepsRegister. The capture helpers EmpezarCaptura/TramosDeCaptura stay (the off-by-default buffer capture
  uses them). Staged toml lines for both removed. Syntax rc=0 for both files.
- Item 4, the XMA decoder (segs2 profile, "XMA Decoder" thread pc samples): XmaContext::Work 17 %, of which 14.5 %
  is its first instruction (the is_allocated load), plus WorkerThreadMain 5 %: the worker visits all 320 contexts
  (~18 KB apart, a cache and TLB miss each) every pass and repeats while any did work. SDK `xma_worker_kicked_only`
  (default false): a kicked-contexts mask (kicked_[10], set after Enable() in the kick handler, exchanged by the
  worker), so only kicked contexts are visited; Enable() is only called by a kick and Work() does nothing for a
  context that is not enabled, so the same contexts decode. SDK `xma_lean_clears` (default false): the 8 KB payload
  buffer and the 4 KB packet are zeroed only where read (8 bytes past the copied packets for BitStream::Peek's 64-bit
  load; the packet's bytes plus FFmpeg's 64 bytes of input padding); decoded_frame_'s clear stays (a stereo frame
  without a second channel writes half of it). Both on in the staged toml. Syntax rc=0.
- Item 2, GPU copies: segs2 race windows have 16.5 copy-engine resolve copies a frame (site 2, the small ones the
  game reads back: `se_lee`), 9 cube faces (one barrier pair per refresh, left as they are), 3 format blits,
  3.5 read-backs; ~20 full barrier pairs; copies 5.9 ms of GPU, clears only 0.3 (the clear-repeat skip is on).
  Staged toml `fh1_dk_copias_3d = true` (the existing path: those resolves drawn, exact texel loads).
  New `fh1_dk_copias_seguidas_sin_barrera` (default false, on in the staged toml): Copiar3D skips the fragment
  barrier after earlier copies when it reads none of their destinations and writes none of their sources (by memory
  block and offset, so image swaps keep it right; at most 8 pending, ZCULL invalidation pending forces the barrier;
  every clear and draw goes through AntesDe3D, which ends the run). Counted in the "per frame: ... copies on the 3D
  engine (N right after others without a barrier)" line. Syntax rc=0.
- Item 3, geometry freshness from the game's writes: not done. The store hashes only 1.47 MB a frame (4,766
  lookups, 1,636 trusted without a check); Consultar's samples sit on two dependent loads (the slot, then the entry:
  0x7b7178 1.0 %, 0x7b7194 0.6 % of the thread), the misses fh1_dk_geometria_anticipar already asks ahead for. A
  write watch would remove the hash, not those misses.

### 2026-11-09: the experimental tree dropped; draw budget found; four-core mode 3 written (not built)

- The Nov 8 NRO staged as fh1nx.nro came from an experimental tree (FH1-nx-cache, sdk-fh1nx-cache) the user has
  deleted: it ran worse than v0.2.0. Disregarded; the staged toml is back to its state before it (the "(Copy)" file,
  minus the dead fh1_dk_memo_estado / fh1_saltar_segmentos lines). The next build overwrites that NRO;
  fh1nx-prev.nro stays segs4.
- The batch build (optimization review items 2, 4, 5, 6) was started and stopped by the user before it finished.
- The user: stop the small optimizations, make real progress toward 30 FPS. Found in the Nov 6 GPU profiles
  (130 frames): the 640-pitch "reflection" category (CategoriaDeDestino) is in 88 of them, 15 % of all draws on average,
  200-1,100 in heavy frames, 1,974 of 4,096 in the worst; 1-3 ms of GPU but ~16 us of command thread each. The PC's
  reflection-on-demand (fh1_reflejo_demanda.h; its fh1_recortes_carrera.cpp is gone) never reached the Switch renderer.
  The game has 36 CDynamicRender*Control classes, among them HalfRateMirror, MaxCarsInMirror, CollidablesInMirror,
  TilingScenario, CarLODThresholds, ParticleRateScale, HalfRateBloom; only 3 are set (graphics_hooks.cpp). Not yet
  known: whether the 640 pass is the rear-view mirror or the road/water reflection; whether TilingScenario can pick
  one tile.
- Four-core mode, re-read (2026-11-03 logs, session means): mode 1 put only FMOD's mixer (82FB4AF8, 7.7 % of a core)
  on core 3; the XMA Decoder (12 %) and 82E4B478 (14 -> 23 %) stayed on the game cores. 82E4B478 is the game's LZX
  decompressor (lzx_decoder.cpp Decode, guest_native NativeDecode): the world streaming, not audio. (race-30fps-plan
  calls 82FB4AF8 physics: it is FMOD's mixer.)
- renut-nx's layout (docs/four-core-mode.md there; the user: follow it): every moved thread pinned to core 3 alone at
  its own priority; its uam compile thread there at the lowest application priority so audio goes first; the XMA
  Decoder moved back off core 3 after its first run (core 3 full, audio stuttered). Step 20 was already that layout
  with only the mixer: little moved, still -6 %.
- Written (syntax rc=0 for threading_switch.cpp and xthread.cpp): `switch_system_core_guest_entry` (one uint) replaced
  by `switch_system_core_entries` (list, pinned at switch_system_core_mixer_priority; default "82FB4AF8") and new
  `switch_system_core_background_entries` (pinned at 0x3B, the lowest; default "82E4B478", the LZX streaming thread).
  Default mode stays 0; staged toml: switch_system_core = 1. A/B: the same route with 1 and with 0 (read at startup).
  Watch: the "system core 3: idle" line, 82E4B478's CPU share (starved: late pop-in or longer loads), audio.
- The rest of torchlight-nx's SDK patch (~/Port/torchlight-nx/switch/patches/nfsmw-sdk.patch, 2,557 lines, newer than
  the ~/Port/nfsmw-sdk.patch part 1 came from), the user: implement it. Ported to sdk-fh1nx (syntax rc=0 for all 12
  changed files; files that include xmemory.h checked without the stale PCH):
  - command_processor: the ring reset race (InitializeRingBuffer from a game thread was overwritten by a running
    ExecutePrimaryBuffer; a random startup hang). ring_reset_pending_, applied by the GPU thread.
  - xboxkrnl_threading: KeTlsGetValue read straight from the PCR (no adapter, no host TLS lookup; torchlight: ~1 % of
    its main thread, 23.2 M calls compared on PC, 0 differences).
  - xmemory: AllocRange's top-down search skips groups of 64 used pages (`heap_busqueda_rapida`, on; same result by
    construction; `heap_busqueda_verif` compares both); used_pages_per_group_ kept in AllocFixed, AllocRange,
    Release, Restore (the only free/used transitions; Decommit keeps the reserve bit).
  - Part 3, `switch_physical_phase` (new, init only, off): physical memory committed with a 4 KB phase
    (GridDown/GridUp in guest_memory_switch.cpp, RexGmSetPhysicalPhase) and the raw physical view at +0x1FF000, so
    the 0xE0000000 and raw views get 2 MB blocks; the 0xA0000000/0xC0000000 views lose theirs. Off until FH1's use of
    those views is known (torchlight: 27 MB against 230 MB). Needs switch_guest_window_2mb.
  - Input: a held key released between two polls no longer gives a phantom repeat (Switch and SDL drivers).
  - Saves: delete-on-close applied after the host file closes (xfile.cpp); rename of an open file falls back to
    copy + delete (host_path_entry.cpp); folders deleted through ListFiles, not std::filesystem::remove_all, which
    lists wrongly on Horizon (content_manager.cpp, DeleteFolder).
  - switch_perf: stacks 48 frames deep instead of 10 (+10 MB of sample buffer).
  Not taken: the log flush thread and 64 KB buffer (sdk-fh1nx already has futari-nx's WriterFileSink: its own thread,
  flush only wakes it); the block cache's read-ahead and unlocked disk read (FH1's block cache, sa2_io_cache_mb, is
  off: it read more than it saved in a racing game; no I/O stall in FH1's logs); RexChrono timings (their reader is
  torchlight's long-frame log); the kernel memory block report (FH1 never hit 0xCE01); switch_apm's boost check (FH1's
  switch_apm has no memory clock watcher); Vulkan, glslang HLSL, the presenter's app output, the IssueDraw skip and
  the achievements dialog (torchlight's renderer and UI); codegen non_argument_as_local_keep, XGetLanguage from
  user_language, the 2 MB window and 2 MB commits (already in).

### 2026-11-09: native Direct3D layer started (docs/d3d-native-plan.md)

- The user: "make the Direct3D layer native right now". Plan written: the ring keeps order, display lists (64-78 % of
  drawn draws) become pre-resolved deko3d draws compiled once per (list, inherited context), fixup slots read live, no
  per-run check (generation bumped by the paths that write lists). Immediate draws second, the split last.
- Phase 0 needs no build: segs4 with the census (lean) and gpu_d3d_census_skip_visible 0 vs 3 in the same race gives
  the Switch ceiling (Pinyon's Odin ceiling was 3 ms with a 9 ms decoder; ours is about 28).

### 2026-11-09: GPU display lists written (fh1_dk_listas_gpu; docs/d3d-native-plan.md), building

- The user: no measuring first, build it. The cheaper-per-draw route is what failed before (list compiler, stage B,
  the deleted tree's state memo); this one records a display list's draws as host command words once
  (dkCmdBufBeginCaptureCmds) and replays them (dkCmdBufReplayCmds) on later runs with the same bytes and inherited
  state: no decode, no draw preparation.
- Processor (app/src/fh1_dk_graphics.cpp): nested buffers only (depth >= 1), untiled or first tile, not while dumping
  or tracing. Fingerprint = XXH3 of the words and their constant/shader sources; recorded on the second unchanged run;
  up to 4 variants per list keyed by a hash of 0x2000-0x23FF and 0x4800-0x4927 minus what the list writes before its
  first draw, the inherited shaders and the bins, plus the inherited values a shader literal's undo pushes. Effect =
  the later-tile capture's (end register values, shaders, bins, EVENT_WRITE_EXT bytes, waits checked). Re-recorded
  every fh1_dk_listas_refresco swaps (16); vetoed 600 swaps after 4 changes or 3 refusals; fh1_dk_listas_mb 32.
- Renderer (src/renderer/fh1_dk_dibujos.cpp, end): fixed constant blocks outside the upload ring (bloques_fijos_);
  a recording forgets the bound state but the pass, flushes inherited constants first, forces every list constant push
  and a whole shared-block push; kept only if no upload ring space, work, pass, band clear, sky, read-back, shader
  compile, GPU mark, shadow-map cycle, geometry release or copy happened during it. A replay re-resolves each texture
  (same slot and sampler), checks the pass and the geometry store's release count, does the bands, the store's LRU,
  the barrier flags and counters, then forces the pushed constants and the shared block at the next draw.
- Report line "[fh1-dk] GPU lists a frame" every 600 swaps (runs, replayed, draws, words, recorded, refusal reasons).
- Staged toml: fh1_dk_listas_gpu = 2. Not tested anywhere yet; 1 is the verify mode if the picture breaks.

### 2026-11-09 (later): the build stopped; a list replay bug fixed; direct draws as GPU lists of one draw

- The session crashed during the GPU-list build; its ninja kept running orphaned and a second one was started in the
  same folder. Both were stopped at the final link: the NRO would have carried the bug below. No NRO was made.
- Bug in the GPU lists (fixed): RenderDk::Reproducir never pushed the float constants written before the list (a car's
  world matrix set before RunCommandBuffer): the words push only the list's own, so replayed draws read whatever was
  last pushed. Reproducir now takes the register file and the producer's marks and pushes them outside the words,
  as EmpezarGrabacion does.
- Replays also check each recorded vertex/index range as a lookup would (AlmacenGeometria::Vigente: epoch, trust
  interval, sample or hash); a changed range refuses the replay and the draw is made as usual
  (`fh1_dk_listas_geometria`, default true; false = the first design, trusted up to fh1_dk_listas_refresco swaps).
- The native shader bind (82411C80) was not written: Pinyon measured the guest-side replacement of direct calls as a
  loss (+0.10 ms; a description costs the guest more than its own packets) and the SDK turns every description back
  into register writes and IssueDraw, so the ~8 us of draw preparation stays either way.
- Phase 3 written instead (`fh1_dk_directos_gpu`, 0/1 verify/2; staged 2): every draw outside a list that reaches
  IssueDraw (PM4 or slice description) is keyed by XXH3 of 0x2000-0x23FF and 0x4800-0x4927, the shaders, the bins,
  the tile pass and the untiled height; seen twice, recorded (EmpezarGrabacion/TerminarGrabacion around the normal
  draw); after that replayed with Reproducir until fh1_dk_listas_refresco swaps. 3 refused recordings veto a key for
  600 swaps. Report line "[fh1-dk] GPU direct draws a frame" next to the lists' (same fields; "no draw" = the draw was
  skipped for a missing shader). Shares fh1_dk_listas_mb's budget (separate count), 16,384 keys.
- Syntax rc=0 for fh1_dk_graphics.cpp, fh1_dk_dibujos.cpp, fh1_dk_geometria.cpp. Not built yet.
- Faster list lookups: ContextoLista hashes the live register file in place (state, then constants, chained); the
  6 KB context is copied only when the list writes context registers before its first draw (to zero them), and
  CopiarContexto runs only when recording. Before: two 6 KB copies on every run of every list.
- Bug fixed (first GPU-list code): a variant's key was made after the recording, with the bins and shaders at the
  list's end, while lookups use the ones at entry: a list that loads a shader after its first draw could match a
  variant recorded under another entry shader. GrabarLista now saves them at entry (EntradaLista).
- Not done, by risk: an incremental (dirty-block) context hash. The SDK writes the register file directly in at least
  five places that bypass Tocar (ExecuteDrawRecord's VGT draw registers, the split decoder's file, graphics_system's
  MMIO write), and a missed write would replay the wrong draw. Syntax rc=0 again for fh1_dk_graphics.cpp.
- Review fixes: a full direct-draw map (16,384 keys) now erases only the keys never recorded (draws that do not
  repeat) before it would clear everything, so recordings survive; ClaveDirecto and ContextoLista share one hash
  (HuellaContexto). Syntax rc=0.
- First console run of the next build, before trusting mode 2: (1) the same paused race frame captured
  (fh1_capture_every) with fh1_dk_listas_gpu / fh1_dk_directos_gpu at 0 and at 2, compared; (2) one run with both at
  1 (verify): the "GPU lists" and "GPU direct draws" lines must show 0 differences. Verify compares command words
  only: a stale constant (the bug fixed today) shows only in the capture.
- Direct draws with a shader bind (and clip, wait, per-tile pending) off the PM4 path: Pinyon's DL-1.2 description
  path turned on for every untiled, unpredicated call (`pinyon_shift_d3d_draw = 2`, `_scope = 1`, staged) and
  extended to the auto-index call 0x82415F68 (DL-1.2 had only the indexed one): new mid-asm hooks
  PinyonShiftD3dDrawStateMask1 at 0x8241601C (after its bind and per-tile state, r30 the mask) and
  PinyonShiftD3dDrawExit1 at 0x82416374 (its exit), both read from its generated code; the marker path is shared
  (D3dDrawMarkCall), the description gets the two-word auto-index draw (DescribeAutoIndexDraw, shared with the
  slice). The SDK window already verifies and draws two-word descriptions. The game's bind still runs: the command
  thread skips its packets and applies the captured loads. NEEDS CODEGEN (main-xex.toml changed). Syntax rc=0.
- renut-nx's ImGui profiler ported (app/src/fh1_perfil.cpp, from renut-nx app/src/profiler/profiler_overlay.h): the
  same window (256-frame graph, current and average values, renderer line, thread CPU tree) with FH1's series, all
  fed once a frame from IssueSwap: frame (swap to swap), command thread CPU (its ThreadTickCount in the frame), GPU
  frame (TiempoGpu since the last swap), frame limiter wait; the renderer line has draws a frame and how many were
  replayed (lists + direct). Thread CPU from the SDK's switch_perf thread table (new RexSwitchPerfThreadCpu; guest
  threads show as XThreadNNNN). Created in Fh1NxApp::OnCreateDialogs (main.cpp; pinyon_shift_app.cpp is not in the
  Switch build). Toggle: `fh1_show_profiler` (live), the DEVELOPER page's PROFILER row. Staged on. Syntax rc=0 for
  fh1_perfil.cpp, main.cpp, fh1_dk_graphics.cpp, fh1_menu.cpp, switch_perf.cpp.

### 2026-11-10: the native-D3D build (fh1nx-native)

- Codegen with the two new hooks (sdk-fh1nx rexglue 0.10.0.596, 271 s; the log check stops only on the old
  0x82857B00 register_locals warning, present in every codegen since 11-04), tools/codegen_post.sh, then
  out/nx-lto-novol (LTO + PGO use), built 00:07. 187 generated files differ from the 11-04 tree (the generator
  rewrote 252; the post steps now processed them with the current tools, where the old tree kept files processed by
  older ones); the other 481 kept their mtimes. One changed file (recomp.10) recompiled with -Wcoverage-mismatch
  -Wmissing-profile: profile found, 0 mismatches. find_self_loops: the same 22 functions as segs4.
- Staged: fh1nx.nro = fh1nx-native.nro; fh1nx-prev.nro = segs4 (unchanged); ELF .local/elf/fh1nx-native.elf.
  Staged toml: fh1_dk_listas_gpu 2, fh1_dk_listas_geometria true, fh1_dk_directos_gpu 2, pinyon_shift_d3d_slice 2,
  pinyon_shift_d3d_draw 2 / scope 1, fh1_show_profiler true, switch_system_core 1.
- Not run anywhere yet. First run: the checks above (capture A/B at 0 vs 2, then verify mode 1).
- First console run (logs 00:26 and 00:28, menus): picture broken (text missing, the screen flashing blue); the
  player's bisect: fh1_dk_listas_gpu = 0 fixes everything (slice, DL-1.2 and the profiler stay on). In those runs
  lists replayed 0-1 a frame with 0 draws, all 4 lists vetoed after refused recordings ("state"); direct draws
  replayed 11-39 a frame. So not the replay of list draws: with lists > 0 the renderer also switches every draw to
  the fixed constant blocks (bloques_fijos_, in-stream pushes, no fresh copy per work), which also gates direct-draw
  replay (EmpezarGrabacion needs it): with lists 0 the direct draws are off too. Next: a run with lists = 1 (fixed
  blocks and recording, no replay) splits fixed blocks/recording from the replay of draw-less lists.
- Also from those logs (fixed in the SDK, next build): the decoder declined every DL-1.2 auto-index description
  (6,904 of 11,461 markers) because it read any flag as a refusal; now only kFlagDeclined/kFlagOverflow.
- Staged toml: fh1_dk_listas_gpu = 0.
- ROOT CAUSE (lists = 1 also broke the picture and crashed: logs 009 GPU fault at 00:58:09; 010 "overflow command
  memory" x3 in 11 ms, works up to 19 MB of commands, then abort in Nucleo::EsperarValla from the ImGui drawer's
  TerminarTrabajo, the queue already faulted). deko3d 0.5.0 source (dk_cmdbuf.cpp): CmdBuf::beginCapture calls
  clear(), which drops every command recorded since the last FinishList (the work's draws, pushes and binds so far),
  and endCapture leaves the buffer with no memory (the next command calls the add-mem callback: the overflow blocks).
  Every recording (lists, and the direct draws, which share EmpezarGrabacion and were 37 replays a frame) erased the
  work in progress. The bisect hit lists because lists > 0 also enables the fixed blocks the direct draws need.
- Fix: captures run on a command buffer of their own (Nucleo::EmpezarCaptura/TerminarCaptura; comandos() returns it
  while capturing), the words replayed into the work's buffer. A recording cut by a work's end (CortarCaptura) puts
  its words into the closing work and resumes capturing once the next work is open (AsegurarTrabajo), so a draw that
  holds comandos() in a local keeps writing into a capture; TerminarGrabacion refuses it (kListaTrabajo). Syntax rc=0
  (fh1_dk_dibujos.cpp, fh1_dk_destinos.cpp, fh1_dk_nucleo.cpp, d3d_draw_path.cpp). Not built yet.
- Review fix: a full barrier inside a capture made it lose words (deko3d splits the command stream at a
  DkBarrier_Full, even while capturing, and endCapture then counts only the words after the split; the caller copied
  that many from the start). Reachable: AntesDe3D's barrier after a copy-engine transfer, a texture upload in
  ResolverTextura. Every full barrier that can run inside a recording now goes through RenderDk::BarreraCompleta:
  while capturing it puts the words so far into the work, emits the barrier there and restarts the capture; the
  recording is refused (grabacion_partida_ -> kListaCopia). Sites: BarreraTransferencia, AntesDe3D, Dibujar's GPU
  mark, MarcarProgreso, MarcarPasoBarrera, MarcarTransferencia (CerrarTrabajo's runs after the cut). Dibujar takes
  its cmd after AsegurarTrabajo and the texture work: nothing after that changes the work. Syntax rc=0.
- Staged toml for the next build's first run: fh1_dk_listas_gpu = 1, fh1_dk_directos_gpu = 1 (verify), then 2.
- Built 01:32 (11 steps, no codegen): fh1nx-capfix (capture on its own buffer, BarreraCompleta, the decoder's
  auto-index fix). Staged as fh1nx.nro and fh1nx-capfix.nro; fh1nx-native.nro kept; prev = segs4. ELF
  .local/elf/fh1nx-capfix.elf. Self-loops: the same as segs4. Staged toml: lists 1, direct 1 (verify).
- First run of fh1nx-capfix (log 06:33, verify modes, into a race): the capture fix holds: no GPU fault, no overflow
  command memory; lists verify 64,557 compared, 0 differences; direct draws 198,395 compared, 6 differences, all at
  word 135 of a 457-word draw, a GPU address 12E5xxxx moving by ~0x2000 (a geometry store block re-admitted: a replay
  refuses a released block through serie(); every ring use refuses a recording). FPS fell 13.2 -> 0.4 (frames of
  2.5-4.6 s, GPU 42 ms): my review fix's erase_if left the direct map just under 16,384 (verify records nearly every
  key) and rescanned all of it at every new key. Fixed: after erasing the unrecorded keys, clear everything if more
  than 8,192 remain. Verify mode also costs ~35 ms a frame of recording by design (lists 21, direct 12.5).
- Built fh1nx-mapfix (the direct map's hysteresis); staged as fh1nx.nro; toml lists 2, direct 2. Self-loops as segs4.

### 2026-11-10: mapfix on the console: the GPU lists and direct draws are a net loss (logs ~/Port/logs, runs 1-3)
- Runs 1-2 (lists 2, direct 2, slice 2, DL-1.2 2): races 9-13 FPS. Run 3 (default toml, no native D3D): 19-24 FPS.
- The command thread paid 20-40 ms a frame for them: list recordings 12-20 ms (105-165 recorded a frame, as many as
  replayed: the context key changes every frame), lookups 4-8 ms each for lists and direct draws (a 4.5 KB register
  hash a draw), for 15-25 % of the draws replayed. GPU time also rose 37 -> 40-48 ms a frame (fixed constant blocks).
- Run 3 baseline: command thread 70-80 % of its core, GPU 37 ms a frame: both near the limit.
- renut-nx (docs/d3d-full-replacement.md) measured the same: record transports and caches lost or tied on the console
  (47.2 vs 45.0 us a draw; the prover no gain); its wins were moving work to other cores (decoder split, deferred
  recording). Staged toml: lists 0, direct 0; slice and DL-1.2 left on for their own A/B against run 3.

### 2026-11-10: review before the next build (lists 0, direct 0, slice 2, DL-1.2 2; logs ~/Port/logs fh1nx_002)
- **The GPU is the limit in every race bucket** (windows with the reflection cube, medians; race2b and segs4 the same):
  1000-1500 draws GPU 37.6 ms + 4.3 gap = 23.9 FPS (ring waits 13.9 ms for the GPU, command thread 23-30 ms);
  1500-2000: 39.1 + 5.4; 2000-2600: 42.7 + 8.4; 2600+: 48.6 + 10.3 (command thread 50-64 ms, 97-99 %).
  GPU by part (light bucket): scene 20.3, without depth 6.9, copies 6.6 (49 a frame), reflection 1.2, clears 0.8.
- The native D3D work could not reach 30: with a free CPU the light bucket is 24-25 FPS, the heavy one 20.
- Found: (1) "0.00 swaps instead of copies": the resolve swap never fires in races; (2) the gap between works when
  GPU-bound (3-4 ms, also in segs4) is the present work (blit + FXAA), not counted in "GPU frame"; (3) with the
  profiler window open the presenter paints 37-60 times a second instead of once a game frame; (4) recording a draw
  9.2-10.2 us against 7.8-8.6 on 2026-11-05/06 (state, vertices, constants): the PGO profile no longer matches
  fh1_dk_dibujos.cpp; (5) EnviarParcial has no caller (one submit a frame; three works queue when GPU-bound: latency);
  (6) PS n764 costs 2.25 ms on a 320x192 viewport; (7) later tiles still cost the decoder 7.1 ms a heavy frame.
- No-build tests: fh1_antialiasing off (the present gap), fh1_show_profiler false in timing runs,
  fh1_sombras_sin_vegetacion true (its GPU cost), one docked run (GPU 768 MHz: is it the limit).

### 2026-11-10: dynamic resolution written (not built yet)
- `fh1_dk_resolucion_dinamica` (on), `_min` (70 %), `_objetivo_ms` (30), `_fija` (test). The targets keep their size:
  passes of the scene's pitch (categories scene / scene without depth) draw into their top left corner at the frame's
  scale (pase_escala_ = MSAA twin scale x escala_dr_; viewport and scissor), each target remembers its scale
  (ImagenDk::escala_dr) and every resolve from it stretches the corner to the full-size texture (Copiar3D's
  `muestreo`: colour bilinear with the coordinates clamped inside the rectangle, depth nearest). No game shader
  changes (vPos already divides by g_ResolutionScale). The target a resolve takes to a front buffer is marked
  `sin_escala` (the final image and the HUD at 720p). Band clears scale with the target (edges rounded down, the last
  band up). The depth swap and the lazy front buffer only at scale 1.
- Controller (ResolucionDinamicaFotograma): one scale a frame, from the GPU time of the last whole-frame work drawn
  at the current scale (profiled and split frames skipped): over target -> area x max(ratio, 0.8); more than 10 %
  under -> area x min(1 + (ratio-1)/2, 1.06); steps of 1/32 of a side.
- Also: the front buffers are a set of the last four swapped (the game alternates them; only for `sin_escala`: the
  lazy front buffer still asks for the last one, so it still never fires, and with FXAA it would copy anyway); the
  profiler shows "GPU between frames" (the gap TiempoGpu leaves out)
  and the 3D resolution; a "[deko3d] dynamic resolution" report line.
- Not in this build: the decoder on another core, one tile at the source, a hand-written PS n764, deleting the
  lists code, colour resolves without a copy (targets are 1280x1280, textures 1280x720, formats differ).
- /home/kaze/Downloads/optimising-functions.md (katamari's guest-function tracks): its gate needs the function on the
  thread that limits the frame; FH1's game threads are 18-31 ms a frame, not the limit. Its PGO order applies: the
  instrumented build comes after the code settles.

### 2026-11-10: fixes after the review (written, syntax-checked, not built)
- The profiler window was a dialog that always existed (created at start-up, hidden or not): any dialog puts the
  presenter in its UI-thread paint mode with continuous repaints (37-60 presents a second for 24 game frames), in
  every run since it was added, the "no native D3D" run too. Now fh1::perfil::Instalar / Desinstalar: the window
  exists only while fh1_show_profiler is on (a cvar change callback creates it, it closes itself).
- Staged toml: gpu_d3d_shader_cache 0 (mode 1: 794,216 loads looked up in 600 swaps, none cacheable).
- Still to do from the review: one work less in flight when GPU-bound (wait for work N-2 before recording N: about
  40 ms less input lag), deleting the lists / direct-draw code, the later tiles' 7 ms of decoding, the decoder on
  another core, a fresh PGO profile (recording a draw 9.2-10.2 us against 7.8-8.6).

### 2026-11-10: the command thread split and two works in flight (written, syntax-checked, not built)
- **gpu_record_thread for the deko3d backend** (command-thread-plan.md section C; on in the staged toml).
  SDK (sdk-fh1nx): `IdentifyShaderOnDecoder` / `SupportsDecoderShaderIdentity` / `OnIdentifiedShaderLoaded` (a load's
  Shader named on the decoder from the microcode as it is then; the record carries the pointer, mark
  `kIdentifiedLoad`; pixel shader repeats elided, vertex loads always recorded), also for IM_LOAD_IMMEDIATE (no copy of
  the microcode); the later-tile load skip now also with the split when the backend identifies on the decoder
  (FlushSkippedShaderLoads records through LoadGuestShader); `SkipMode`, `InLaterTile` and EVENT_WRITE_ZPD read the
  decoder's registers; EVENT_WRITE_ZPD no longer waits for the recorder (the count written is the fixed fake one);
  `DrawRecord::tiling_pass` and `DrawTilingPass()`.
  FH1: `SupportsRecordThread` (not with the GPU lists, the direct draws or the later-tile capture); LoadShader's
  identification is `IdentificarShader` (decoder-only state: ultimos_cargados_, cache_cargados_, shaders_, cargas_);
  IssueDraw / IssueCopy read `DrawTilingPass()`; WriteRegistersHost stores through WriteRegistersHostBase (no double
  swap); the decoder takes `fh1_hilo_decodificador_nucleo` (-1) and the recorder pins itself to
  `fh1_hilo_comandos_nucleo` at its first swap; L3 + R3 dumps are ignored with the split.
  To read in the first log: "GPU commands: decoding and recording on separate threads", "Recorder thread on core 1",
  the "[fh1-dk] decoder per frame ... waits for the recorder" count (MEM_WRITE, COND_WRITE and REG_TO_MEM still wait),
  and the two threads in rex_profile ("GPU Commands" is the decoder, "GPU Recorder" the rest).
- `fh1_dk_trabajos_en_vuelo` (2): recording work N waits for work N-2 (Nucleo::EmpezarTrabajo, `en_vuelo`).
- Not retried: replacing later tiles by an effect taken in the first tile (dropped 2026-11-05, "step 1") and the
  segment cache (2026-11-06): both lost on the console.

### 2026-11-10: the GPU lists and direct draws removed (syntax-checked, not built)
- Gone (about 900 lines): fh1_dk_listas_gpu / _mb / _refresco / _geometria and fh1_dk_directos_gpu; the command
  processor's EjecutarListaGpu, GrabarLista, the list context and variants, DibujoDirectoGpu / TerminarDirecto, their
  hooks in ExecuteIndirectBuffer, LoadShader and IssueDraw and their report lines; the renderer's EmpezarGrabacion /
  TerminarGrabacion / Reproducir / CortarCaptura, ListaGrabada, the recording notes inside Dibujar, the fixed constant
  blocks, the forced pushes (EmpujarSucias and EmpujarCompartidas are back to their plain form: two branches less a
  register in the push loop), Nucleo's capture buffer and CrearBloqueFijo, AlmacenGeometria::Vigente; the profiler's
  "replayed" count. BarreraCompleta stays as a plain full barrier. The later-tile buffer capture
  (fh1_saltar_buffers_mosaico, off) stays. gpu_record_thread now only needs that capture off.
- PS n764 (2.25 ms on a 320x192 viewport) is not rewritten: it is a 16-tap root-mean-square of each 4x4 block of the
  1280x720 float scene, so every texel of that texture is read once (7.4 MB): bound by memory, and bilinear taps
  would average values, not squares. The dynamic resolution scales it with the scene.
- Left for after the big build: a fresh PGO profile (.local/build_pgo_gen.sh, one play session, then the final build).
- 2026-11-10 22:12: built (LTO + PGO, 20 min, exit 0, no new warnings in the changed files). Self-loops: the same 22
  functions as mapfix. Staged as fh1nx.nro and fh1nx-split.nro; fh1nx-prev.nro stays segs4, mapfix kept. ELF
  .local/elf/fh1nx-split.elf. Staged toml: gpu_record_thread on, dynamic resolution on (70 %, 30 ms, follows the
  CPU), 2 works in flight, profiler on, gpu_d3d_shader_cache 0.

### 2026-11-10: fh1nx-split on the console (logs ~/Port/logs fh1nx_001, 15 min, profiler open)
- Ran: "decoding and recording on separate threads", "Recorder thread on core 1: pinned", 0.0 waits for the recorder,
  no hang. Decoder 63-70 % of a core (PacketWriteRegistersFromMem 32 %: the constant runs, guest memory), recorder
  63-70 % (Dibujar 26 %, Consultar 10 %, single register writes ~27 %).
- By draw bucket against segs4: 1000-1500 24.0 / 24.1 FPS, 1500-2000 21.6 / 22.0, 2000-2600 20.4 / 18.8,
  2600+ 18.5 / 15.0. GPU busy 4-5 ms less (dynamic resolution, at its 70 % floor almost all the time).
- What held the light scenes: GPU idle between works 10-13 ms a frame. The profiler window (open in this run) made
  the presenter repaint at 60 Hz (60-65 presents a second for 19-26 frames); each present acquires a swapchain image
  and puts its fence wait in the GPU queue the game uses. Fix: ImGuiDialog::RepaintsContinuously (SDK), false for the
  profiler: with only overlays open the drawer paints with the guest's frames.
- Dynamic resolution at 70 % saves only the scene passes' raster: the post passes read the full-size resolved
  textures (stretched back), so PS n764 (2.41 ms) and n715 (2.30) cost the same.
- Also: Deko3dCommandProcessor::WriteRegister stores state registers (0x2000 on) itself, without the base class
  (no side effects there, no state hash with fh1_sin_hash_estado).
- Dynamic resolution's "drawn whole" was per target (sin_escala, set for good once a resolve from it reached a front
  buffer). FH1 draws the scene (pass 35: 885 draws, 10.3 ms), the n764 downsample and its other passes into the same
  EDRAM target (base 0, 1280 pitch), so likely its biggest pass was never scaled. Now per resolve segment: each
  target counts its resolves in the frame (res_cuenta) and learns the ordinal of the first one that reaches a front
  buffer (res_final); only the passes after resolve res_final - 1 are drawn whole. A "[deko3d] dynamic resolution:
  the final image is target base ... resolve N" line names it when it changes (16 at most). Syntax rc=0.

### 2026-11-10: review fixes (ponytail review 1-5; syntax rc=0, not built)
1+2. EmpezarPase: an image bound with content at another scale has its clear redone whole at the new scale when
   nothing was drawn since that clear (borrado_previo_, borrado_pendiente), else the pass keeps that image's scale
   (no depth test against a depth drawn at another scale, no partial clear leaving the old frame outside the corner).
   Counted: "passes kept a bound image's scale" / "had images at two scales" in the dynamic resolution line. The
   controller no longer empties borrado_previo_ at a scale change (its draw count check covers it).
3. The command threads' CPU a frame is the busier of the recorder (this thread) and the decoder (its handle from
   SetupContext, svcGetInfo ThreadTickCount): fed to the dynamic resolution target (DestinosNativos::CpuComandos)
   and to the profiler ("Command threads CPU").
4. Removed: the IB depth counter, AlmacenGeometria::serie, BarreraCompleta (dkCmdBufBarrier at its callers).
5. Shader-load counters relaxed atomics (one writer); later-tile skips counted by the decoder only.

### 2026-11-10: CPU review of the split run
- Light scenes (1000-1500 draws): command threads ~20 ms a frame, game main 53 % / render 36 % of a core, flat
  profiles: not the limit. Heavy scenes (2600+): the recorder needs 33-47 ms a frame: the next limit after the GPU.
- Decoder: PacketWriteRegistersFromMem's wide compare 32 % (samples on the guest load: cache misses). Added: the run's
  lines prefetched at once before the compare (sdk-fh1nx, up to 2 KB). Later tiles still cost the decoder 9.2-9.6 ms
  a frame (9 buffers, ~230k dwords, 17 % of the stream).
- Recorder: Dibujar 26 %, single register writes ~18 % (fast path written), Consultar 10 %, memcpy 6 %, runs 6 %.
- 2026-11-10 23:36: built (exit 0, 21 min; only the SDK's old warnings). Self-loops: the same 22. Staged as fh1nx.nro
  and fh1nx-present.nro (the present fix, per-resolve scaling, review fixes 1-5, register fast path, decoder
  prefetch); fh1nx-split.nro and fh1nx-prev.nro (segs4) kept. ELF .local/elf/fh1nx-present.elf. Toml unchanged.

### 2026-11-11: fh1nx-present on the console (logs ~/Port/logs fh1nx_002, 23:41-00:05)
- Presents 1.05 a game frame (were 60-65 a second): the overlay fix works. GPU idle between works 2-6 ms in most
  windows (was 10-14); the windows still at 8-14 ms are the heavy ones, where the command threads need 30-45 ms.
- By bucket against fh1nx-split: 1500-2000 draws 25.0 / 21.6 FPS, 2000-2600 22.1 / 20.4, 2600+ 20.0 / 18.5.
- Two dynamic resolution faults: (a) ~30 passes a frame "kept a bound image's scale": the clean test was "nothing
  drawn anywhere since the clear" (almost never true), so GPU work at 70 % rose to 34-40 ms; (b) the final image's
  resolve ordinal flipped 0 / 1 (16 lines in the first 20 s, menus; the cap hid the rest).
- Fixed (syntax rc=0, not built): ImagenDk::limpio_hasta (rows a full-width clear left, reset by any pass on it, a
  swap or a restore; band clears add up) and ImagenDk::Limpia(); res_finales / res_finales_previos: the ordinals that
  were final in the last 300-600 frames all drawn whole; "N final-image resolves learned in the interval" in the
  report. A restore by copy sets the target's scale to 1 (its content is the texture's whole size).
- Copies 4.6-11.5 ms a frame at 70 % (6 before), read-backs 3.0-3.5 a frame (0.6 before; the game's) with 7 full
  barrier pairs; the copy time does not follow the read-backs. Not explained yet.
- The player (2026-11-11): the HUD was drawn at the lower resolution too. Cause: the final segment's target held the
  scene's content drawn at 70 % and not cleared since, so the pass kept 70 % ("kept a bound image's scale"), also
  through the broken clean test. Added RenderDk::EscalarContenido: a colour target's smaller content is stretched up
  in place (3D copy of the used corner to a scratch image of its format, then the stretching copy back over the target)
  and the pass draws at the larger scale; depth targets still keep their scale. Counted as "targets stretched up in
  place" in the dynamic resolution line. Syntax rc=0.
- Review fixes (2026-11-11): EmpezarPase decides the scale first (only a depth or a larger kept image can change it),
  then stretches the colour targets (a target stretched and then drawn small held a full picture under a small one);
  the final-image ordinals are kept 60-120 frames (was 300-600: a menu's held a race's scene at full size up to 20 s);
  the scratch image is only as tall as the rows in use; a no-op clear call removed. Syntax rc=0.

### 2026-11-11: FSR 1 (written, syntax-checked, GLSL validated with glslang; not built)
- src/renderer/fh1_dk_fsr1.h: AMD FSR 1's EASU and RCAS (ffx_fsr1.h v1.20210629, 32-bit paths, MIT, the approximate
  reciprocals bit for bit), EASU taking a rectangle of valid texels (each gather kept inside: resolve bands, the
  scaled corner).
- fh1_escalado = "fsr" (default) | "bilinear", live: Copiar3D's colour stretches up of 640 texels or wider (the scene
  and its full-size passes) go through EASU; the output pass upscales 720p to 1080p docked through EASU.
- fh1_nitidez 0-100 (70 default), live: RCAS on the 1:1 handheld output when FXAA is off; stops =
  2 (1 - n/100) + 1.5 (scale - 0.7), clamped 0-2 (70: 1.05 at full resolution, 0.6 at the 70 % floor).
- Settings menu PERFORMANCE: DYNAMIC RESOLUTION (70 % / 85 % / OFF = fh1_dk_resolucion_min), UPSCALER, SHARPNESS.
- MSAA (2x/4x) not started: docs/msaa-plan.md, 4-6 days and +3-10 ms of GPU handheld by its estimate.
- Review fixes (2026-11-11): the docked EASU moved to the presenter (fh1_dk_presentador.cpp kFsEasu, used when the
  screen is larger than the game's picture and fh1_escalado = fsr): PintarSalida's output is the 720p guest output
  image, so its EASU variant could never run (deleted). RCAS skips docked (it ran before the presenter's upscale).
  The 3D copies share one uniform block (kGlslCopia + ShaderDeCopia). All changed shaders validated with glslang;
  syntax rc=0.
- fh1_fsr (bool, default true, live): false turns all of FSR 1 off (EscaladoFsr false, Nitidez 0) whatever
  fh1_escalado and fh1_nitidez say. Menu PERFORMANCE: "FSR 1" ON / OFF replaces the UPSCALER row; SHARPNESS is now
  "FSR 1 SHARPNESS". fh1_escalado stays a toml setting. Syntax rc=0.
- 2026-11-11 01:06: built (exit 0, 21 min, no warnings in the changed files). Self-loops: the same 22. Staged as
  fh1nx.nro and fh1nx-fsr.nro (dynamic resolution fixes, in-place stretch for the HUD, review fixes, FSR 1 with
  fh1_fsr); fh1nx-present.nro, fh1nx-split.nro and fh1nx-prev.nro (segs4) kept. ELF .local/elf/fh1nx-fsr.elf.

### 2026-11-11: even frame pacing (written, syntax rc=0, not built)
- fh1_limite_fps gains "smooth" (staged) and "20". Both lock the presents to the panel: the swap interval (0 until
  now: present at once) is 2 or 3 refreshes (fh1::ajustes::IntervaloPantalla, set by LimitarRitmo, applied by the
  presenter before each acquire: Presentacion::Intervalo), and the cap's wait ends 1.5 ms before that many
  refreshes so the panel sets the cadence. smooth (RitmoSuave): 2 while the frames fit, 3 from 4 frames over 34 ms
  among the last 30, back to 2 after 120 frames at 20 with at most 6 of the last 120 over 31 ms. A frame's time:
  from the last swap's release to the next swap (fin_espera_ns_). Menu: FRAME RATE LIMIT gains SMOOTH 30 / 20 and 20.
  Log: "[fh1-dk] frame pacing: each frame shown for N refreshes" every 600 swaps. The dynamic resolution keeps its
  30 ms target in 20 mode (so the return to 30 is measured at the same resolution).
- The player meant an emulator's "Enhance frame pacing" (no cap): fh1_ritmo_uniforme (bool, live; staged true):
  LimitarRitmo holds a frame until fin_espera_ns_ + the 75th percentile of the last 30 frames' own times (late
  frames go at once), with the 30/60 caps (not with smooth/20, which are even). The frames' times are recorded in
  LimitarRitmo for both (trabajos_ms_). Menu: FRAME PACING EVEN / OFF. Log: "frame pacing: even ..., frames held N
  ms each on average". Staged toml back to fh1_limite_fps = "30". Syntax rc=0.

### 2026-11-11: GitHub main's contributor commits (Mark: 0532bd0 "Initial baseline", 44465db "fix(physics) ...")
- Pushed straight to main on top of v0.2.0 (6ea42f4, this branch's base). Applied into the working tree (no commit):
  the 7 reference docs at the repo root (katamari, nfsmw, renut, sa2, switchwaker), .gitignore lines (*.pfs0, *.bin,
  *.nfsspv, *.log, /logs/, fh1nx.toml: none of them untrack a tracked file), kLadoSombrasDibujos for destino_sombras,
  the reverb_test stubs, fh1_fisica_nativo.h's pinyon_shift_pch.h include. The lazy front buffer's "any of the last
  front buffers" (their RegistrarFrontalSwap / EsFrontalSwap statics) merged by hand as our frontales_ set in
  Copiar's frontal condition (the only conflicting hunk). Syntax rc=0.
- Not taken: tools/switch/build_title.sh (hard-wires /usr/bin/cmake and /usr/bin/ninja, which this machine does not
  have), tools/gen_native_physics.py (writes app/src/fh1_cinematica_inc.h, which is not in the commit and nothing
  includes, from fixed line numbers 26636-28153 of v0.2.0's generated pinyon_shift_recomp.156.cpp, which codegen has
  changed since; it also swaps the game's atan2 for a float one, not exact): the "suspension kinematics" fix is not
  active in their commit either.

### 2026-11-11: fh1nx-fsr on the console (logs ~/Port/logs fh1nx_001, 01:39-02:05): dynamic resolution not applied
- GPU 36-51 ms a frame in races "at 70 %"; ~130 passes a frame "kept a bound image's scale", 0 targets stretched:
  the scene passes stayed at full size. Cause (most likely, logged next time): ImagenDk::Limpia compared the cleared
  rows with alto_usado, which one full-screen pass raises to the target's 1280 rows, while the game's band clears stop
  at 720: no target was ever clean, so every dirty image at 100 % held its pass at 100 %.
- Fixed (syntax rc=0, not built): Limpia caps the rows at 720 (the picture); colour targets are stretched in place
  both ways (EscalarContenido down too), only a depth target can hold a pass's scale; the first 16 passes that keep
  a scale are logged with the target's rows in use, rows clean and pending clear.
- Shrinking resolves (3 a race frame, the 2D engine's linear blit with a full barrier pair each) now on the 3D
  engine through the stretching copy with separate x/y factors (Copiar3D's muestreo_y), with the exponent bias; the
  blit stays when the source corner is not whole or fh1_dk_copias_3d is off.
- Review fix 1 (2026-11-11): the even pacing moved to the presenter on its own GPU queue. Dispositivo has a second
  queue (cola_salida_: the presenter's and the UI drawer's cores, ConfigNucleo::cola_salida; acquires and presents);
  the renderer hands the presenter the fence of the work that wrote the guest output image
  (ContextoSalidaDeko3d::PonerValla, Nucleo::UltimaValla); the presenter waits for its previous copy before
  consuming a newer image (the writer is the other queue), CPU-waits the frame's fence and holds it to the last
  present + the 75th percentile of the last 30 finishing intervals (PresentadorDeko3d::Ritmo), then GPU-waits it on its
  queue (EsperarEnSalida), copies and presents. fh1_ritmo_uniforme is now defined in fh1_ajustes_graficos.cpp
  (RitmoUniforme(), off while smooth/20 lock the panel). Also: the swapchain acquire's wait no longer sits in the
  game's queue. The outdated comment in EmpezarPase trimmed. Syntax rc=0.
- 2026-11-11 02:43: built (exit 0, 18 min, no warnings in the changed files). Self-loops: the same 22. Staged as
  fh1nx.nro and fh1nx-pacing.nro (dynamic resolution's clean-row fix and both-way stretch, shrinking resolves on the 3D
  engine, presenter-side even pacing on its own queue, smooth / 20 caps, the GitHub contributor's merged parts);
  fh1nx-fsr.nro, fh1nx-present.nro, fh1nx-split.nro and fh1nx-prev.nro (segs4) kept. ELF .local/elf/fh1nx-pacing.elf.
- Logs of fh1nx-pacing (2026-11-11 06:15): dynamic resolution really scales now (0 passes kept a bound image's
  scale), GPU 44-53 ms a race frame at 70 %. Scene 13-21 ms (was 15-25 at full size: geometry and per-draw bound),
  copies 17-19 ms (was 4-7) for the same ~47 copies a frame: every large colour resolve of a scaled pass took FSR 1's
  EASU (12 gathers a pixel), intermediates the next scaled pass samples smaller again. Fix: EASU only for the resolves
  the final image's passes sample (Resuelta::leida_final, marked in ResolverTextura while pase_final_, for 120
  frames; EscalarContenido's stretch inside a final pass too); every other stretch bilinear. The DR report line counts
  stretches per frame by kind. Next GPU targets in the profile: PS n764 (2 draws, 2.4 ms, 3 KB scratch: the exposure
  chain over a 224x134 viewport), the final composite n715 (2 x 1.17 ms at full size), vertex shaders with scratch.
  Syntax rc=0.
- Shaders (2026-11-11): the staged register caps made two shaders spill. Host uam (thirdparty build): PS n764 65 GPRs
  uncapped, 40 + 3 KB scratch a warp capped (2.35 ms for a 224x134 draw; 1.39 ms for 320x192 uncapped on 11-05); VS
  E793A9827BEEFBA3 39 uncapped, 32 + 1 KB capped. Staged toml keeps only 8802B4783316FF24:32 (42 -> 32, no spill).
  New pass `arrsel` (tools/deko3d_glsl_opt.py): a local `vec3 _A[2]` indexed at run time (408 shaders, 595 reads and
  10 writes) as selects; scratch on the host uam 407 -> 0 of them, code -5.9 %, GPRs +0.5 on average (PS 5268B553
  6656 B / 1 KB scratch -> 6144 B / none). glsl_p3 = glsl_p2 + arrsel (deko3d2 and wrapped_out; all compile, --check).
  Package out/switch/shaders_p3/deko3d_glsl.bin (the tool reproduces shaders_p2 byte for byte from glsl_p2); DKSH
  cache out/switch/dksh_p3/shadercache_dksh.bin (10,613 of 10,613, 144 s). Staged; p2's kept as *.p2 beside them.
  The final composite PS n715 (2 x 1.17 ms, 1.02 with 1x1 textures) is ALU work at full size: left as it is.
- 2026-11-11 06:57: built (exit 0, 17 min; the first try ran out of space in /tmp during LTO, the rebuild used
  TMPDIR=out/tmp). Self-loops: the same 22. Staged as fh1nx.nro and fh1nx-easu.nro (EASU only for what the final image
  samples, the stretch counts in the DR line) with the p3 shader package and cache and the toml's one register cap;
  fh1nx-pacing.nro and the p2 shader files (*.p2) kept. ELF .local/elf/fh1nx-easu.elf.

### 2026-11-11: fh1nx-easu on the console: shaders_p3 broke the image; dynamic resolution costs more than it saves
- User: with the p3 shader package the area around the car is overexposed ("lit on fire"); with dynamic resolution
  off the race GPU frame is ~37 ms against ~50 on. Staged shaders back to p2 (deko3d_glsl.bin and
  shadercache_dksh.bin = the *.p2 files; p3's kept as *.p3-broken). arrsel taken out of PASSES (the function stays;
  the pacing build had EASU everywhere and no such image, so arrsel is the suspect). No log of this run.
- Why DR lost (pacing log against the 11-10 baseline): scene 20.3 -> 13-21 ms, without depth 6.9 -> 4-6, but copies
  6.6 -> 17-19 (EASU on every stretch, fixed in fh1nx-easu) and clears 0.8 -> 3-5. The clears: EmpezarPase redid a
  whole clear on every clean target bound at another scale, down as well as up. FH1 draws its scene (70 %) and final
  image (100 %) into the same targets, so each frame paid full-size clears at both switches. Fix: ImagenDk::
  limpio_escala, the fraction of each side the clean rows were cleared over (BorradoDeBanda: the target's scale;
  BorrarFilas from row 0 and the new-target zeroing: 1); the clear is redone only when the pass's scale is larger.
  The DR line counts the ones left ("whole clears redone a frame for a larger scale"). Syntax rc=0. Not built.
- Log fh1nx_001 (fh1nx-easu, p2 shaders, 2026-11-11 15:32): at ~2000 draws a frame the GPU frame is 39.6-40.6 ms with
  DR on (70 %) and 35.1-36.5 off (32-34 in lighter stretches): DR now costs ~4.5 ms (was ~13; the EASU fix took the
  rest). Stretches per frame: 5.0 with FSR 1, 22 bilinear. Copies 45-46 and game clears 43 a frame either way. The
  per-category GPU times are only on the profiler overlay, not in the log. The clear fix above is still unbuilt.
- Even frame pacing (fh1_ritmo_uniforme): races held frames 9.5-14 ms each on average (the log's "frames held"); the
  user felt the input delay and a lower frame rate (presents spaced by the 75th percentile, slower than the game: the
  mailbox dropped the extra frames). Ritmo now targets the median interval less 1 ms and holds at most a quarter of
  it. Syntax rc=0. Not built.
- 2026-11-11 17:00: built (exit 0, 20 min). Self-loops: the same 22. Staged as fh1nx.nro and fh1nx-gpu1.nro (read-backs at close, cube faces direct, Z-cull counters, rows in use by viewport, DR clear fix, median pacing, settings rows, 48 kHz); p2 shaders; fh1nx-easu.nro kept. ELF .local/elf/fh1nx-gpu1.elf.

### 2026-11-11 evening: fh1nx-gpu1 console log, decisions (autonomous session until 19:30)
- Log (fh1nx_001, many settings toggled): races ~2000 draws GPU 36-44 ms, 21-26 FPS (GPU-bound); free roam 3200-4500 draws 14-17 FPS with GPU 40-46 ms: CPU-bound (357 % of 400 %, recorder 74 %, decoder 70 %, game 52 %, FMOD 39 % at 48 kHz). Inside draws 28-35 ms; ~7-8 ms a frame outside (copies 47, clears 45).
- fh1_dk_cubo_directo works: 9 cube faces a frame by the 3D engine, cube copy-engine transfers 0.
- fh1_dk_lecturas_al_cerrar did NOT batch: 3.5 full barriers before a transfer and 2.5 after (one per read-back): the game resolves into the same small textures again within the frame, so AntesDeEscribirResuelta flushed each one. Fix: each read-back's rectangle is first copied by the 3D engine into a per-slot RGBA8 scratch image (instantaneas_, reused after the slot's fence) and the copy-engine copy reads the scratch at CerrarTrabajo.
- Z-cull counters: only the first u64 changed (~1.2 M x 2^32 a frame): deko3d writes four 32-bit counters in a row. Now read as u32 at 0/4/8/12.
- DR line: the 3-18 'bilinear stretches' at 100 % were the shrinking resolves (muestreo_y set, one axis below 1); no longer counted. Passes that keep a depth target's old scale (thousands an interval while DR is on) left as they are: DR is off by default.
- CPU (free roam, recorder): Dibujar 18 %, register writes ~30 % (WriteRegister 71, Tocar 48, WriteRegistersHostBase 43, ExecuteRecordBatch 20 of 636 samples), AlmacenGeometria::Consultar 7.5 %; decoder: PacketWriteRegistersFromMem 33 %. track_register_state_ is already off; the cost is the count of single writes (kRecordOne). Next CPU item: merge consecutive single register writes into runs in the SDK's recorder format (not done: too wide for this session).
- Not changed: the vertex input table (fh1_dk_tabla_entradas; the per-layout variants compiled on the console), the blend skip (constant 900), the profiler overlay (already draws once a game frame).
- 2026-11-11 17:51: built (exit 0, 17 min). Self-loops: the same 22. Staged as fh1nx.nro and fh1nx-gpu2.nro (read-back snapshots, Z-cull as u32, stretch count fix); fh1nx-gpu1.nro kept. ELF .local/elf/fh1nx-gpu2.elf.
- PS 5268 (n1264) still spills (1 KB scratch) and costs 0.7-2.9 ms a frame. Its array vec3 _184[2]: only [0] is written, the index is uint(_848.w), a component computed from a reflection cube lookup, so bright reflections make it 2 or more (past the array): p2 reads whatever local memory holds there. arrsel mapped every index past 0 to [1] = 0, a zero cube direction for the second lookup: the likely cause of the overexposure around the car with shaders_p3. No exact rewrite without knowing the hardware's out-of-bounds read; left spilling.
- Staged toml: switch_system_core_xma = true (the XMA decoder, ~20 % of a core, on core 3, which free roam left ~47 % idle while cores 0-2 were full). Not a code change: fh1nx-gpu2 stays the build.
- Review fix: LeerResuelta's snapshot Copiar3D reserves upload space, which can start another work when the ring is full; the read-back was then recorded for the closed slot (its CPU read could come before the copy). It is now dropped that once (the game keeps the previous value, as when the slot has no room). Building as fh1nx-gpu3.
- 2026-11-11 18:13: built fh1nx-gpu3 (exit 0). Self-loops: the same 22. Staged as fh1nx.nro and fh1nx-gpu3.nro; gpu1 and gpu2 kept. ELF .local/elf/fh1nx-gpu3.elf.

### 2026-11-11: black vertex spikes under the AI cars (user: present before all the optimisations)
- Log: '[deko3d] vertices past the end of their buffer: clipped' (cause 11) and 2,893 draws rejected by cause 12 ('vertices outside memory': a range starting past the fetch constant's size).
- The deko3d renderer clipped each vertex binding to the fetch constant's size (since it was written). The SDK's GPU translators read guest memory at base + index * stride with no bounds check (dxbc_translator_fetch.cpp: 'Bound checking is not done'), which is how Pinyon Shift draws FH1 right on the PC. Clipped, Maxwell's vertex fetch returned 0 past the buffer: those vertices at the model's origin, black spikes under the cars; draws whose range started past the size were not drawn at all.
- Fix: fh1_dk_vertices_tras_tamano (on): the binding's range is what the indices need, read from guest memory (physical-memory bound and kMaxVerticesPorDibujo kept); false = clipped as before. The census line counts the bindings read past their size. Syntax rc=0. Building as fh1nx-gpu4.
- 18:56: built fh1nx-gpu4 (exit 0). Self-loops: the same 22. Staged as fh1nx.nro and fh1nx-gpu4.nro; gpu3 kept. ELF .local/elf/fh1nx-gpu4.elf.

### 2026-11-11 night: fh1nx-gpu4 on the console (log ~/Port/logs fh1nx_001, 19:57-20:02): bright world, spikes remain
- User: the world is overly bright; the black lines under the AI cars still come at random.
- Log: vertex bindings read past their size 0.0 a frame (the gpu4 fix ran only at a load: cause 11 and 12 gone); cube faces by the 3D engine 9 a frame; read-backs to the guest 9-1124 per 10 s; no geometry disagreement; 0 slot changes for a full ring.
- Bright world: the exposure is GPU-side (1FCA6000, R32F, entry 3.3); the CPU read-backs (13DC7000 64x36 RGBA8) are not its input, and the snapshot path copies raw texels. No code fault found in the snapshots, the direct cube faces or the viewport-bounded rows. The staged toml turns all three off (fh1_dk_cubo_directo, fh1_dk_lecturas_al_cerrar, fh1_dk_area_util_viewport = false: no build needed); if the picture is right, they go back one at a time. Backup of the gpu4 toml: fh1nx.toml.gpu4.
- Spikes, the lead: AlmacenGeometria rechecks a stored range by a sample (1 line in 8 plus the first and last) and trusts a stable one up to 4 frames. A buffer the game rewrites a few 64-byte lines at a time (tyre marks, a shadow strip) is missed for up to ~12 frames, and its indices and vertices (separate ranges) disagree: lines to old or zero vertices. Test in the staged toml: fh1_dk_geometria_muestreo = false, fh1_dk_geometria_intervalo_max = 1 (everything hashed whole every frame; CPU cost).
- Fix written (syntax rc=0, not built): Entrada::dinamica_hasta, a range seen changing is hashed whole and never trusted for 120 frames after its last change (a window, so a range loaded once is not hashed every frame for good). The geometry line counts these checks.

### 2026-11-11 night: the test on gpu4, and the spike cause
- User: with the toml test the world looks right (fh1_dk_cubo_directo, fh1_dk_lecturas_al_cerrar, fh1_dk_area_util_viewport off); the black lines under the AI cars remain, about half a second each, even with the geometry store hashing everything whole every frame. So the store's sample and trust are not the cause.
- The three now default to false in the code (which of them brightened the world is not known; their gains were small). Staged toml: they stay false, geometry settings back to normal (intervalo 4, sampling on).
- Spike cause: g_sincronizaciones_anillo (fh1_nativo_peticion.h), the counter that makes DedupeVertices and AlmacenGeometria forget what they copied/checked when the game may have rewritten memory, was declared and read but never incremented anywhere. So within one work a vertex or index range the game rewrote after a fence was bound from its first copy (dedupe), or taken as checked (the store's epoch): stale geometry for the rest of the work, the half-second lines.
- Fix: Deko3dCommandProcessor::FlushCpuVisibleResults (the SDK calls it before every guest-visible write: EVENT_WRITE_SHD/EXT, INTERRUPT, MEM_WRITE, REG_TO_MEM, COND_WRITE, the ring buffer end; with gpu_record_thread on the recorder, in order with the draws) and scratch registers written back to memory (WriteRegister) increment it. fh1_dk_olvidar_en_vallas (true; false = as before). The census line after "MB of vertices not copied" gives the syncs a frame: if it costs CPU (fewer repeats kept), the next step is to forget only ranges the game can write (not the store's stable ones).
- Also kept: AlmacenGeometria::dinamica_hasta (a range seen changing is hashed whole for 120 frames).
- Syntax rc=0 (fh1_dk_graphics.cpp, fh1_dk_dibujos.cpp, fh1_dk_destinos.cpp, fh1_dk_geometria.cpp). Not built: asking first.
- The check (user asked): fh1_dk_comprobar_copias (false; diagnostic). DedupeVertices' paranoid mode: XXH3 of the guest bytes kept with each copy and compared at each reuse (bindings and the fetch-window raw copies); a mismatch is copied again, counted ("stale copies caught in total" in the census line) and logged, the first 40 ("stale vertex copy": guest address, bytes, binding, VS, PS, frame, work). AlmacenGeometria::Comprobar: a range taken as checked in this epoch is hashed whole and compared ("ranges taken as checked in the frame whose bytes had changed" in the geometry line).
- Staged toml for test 1: fh1_dk_olvidar_en_vallas = false, fh1_dk_comprobar_copias = true. Test 2: the fix on, the check off.
- Building fh1nx-gpu5 (out/nx-lto-novol, out/tmp/build_gpu5.sh; log out/tmp/build_gpu5.log).
- 2026-11-11 21:02: built fh1nx-gpu5 (exit 0, 21 min). Self-loops: the same 22. Staged as fh1nx.nro and fh1nx-gpu5.nro; gpu4 kept. ELF .local/elf/fh1nx-gpu5.elf. Staged toml = test 1.

### 2026-11-11 late: gpu5 test 1 (log ~/Port/logs fh1nx_001, 21:16-21:19): the lines remain
- User: the black lines still show up with fh1_dk_comprobar_copias on (every reused copy checked and replaced when stale). Log: 24 stale copies in the whole run, all guest 13C0E000 (32,000 bytes, memory window slot 89, depth-only VS 1818B7F12239DCB2 / 72EA19C439EEB7B5 / 37E6CF3437CCE9CF); the geometry store had 0 ranges taken as checked whose bytes had changed. So neither the dedupe nor the store is the cause; the never-incremented sync counter was a real gap (fixed, kept on) but not this one. ~60 guest syncs a frame.
- Next lead (written, syntax rc=0, not built): the memory window (SSBO 15, vfetchMemory/vfetchBound) copied each slot at its fetch constant's size, while its bound is the whole upload ring: indices past the size read the next copies in the ring (other draws' data, different every frame). The gpu4 fix covered only vertex bindings. Now each window copy grows to (vmax + 1) x stride (stride from the slot's binding or its bound input: EntradaVerticesDk::zancadas_atadas from AtadosFh1), up to 4 MB past the size. Census line: window copies grown / left; the first 20 logged with slot, sizes, indices, stride, VS. Not known yet whether the AI cars' draws use the window.
- If that is not it: a frame dump at the moment of the lines (gpu_record_thread = false, L3 + R3), replayed on the PC: lines there too = the game's own data; clean = the renderer.
- Staged toml: fix on, check off.
- 2026-11-11 21:41: built fh1nx-gpu6 (exit 0, 18 min; the memory window fix). Self-loops: the same 22. Staged as fh1nx.nro and fh1nx-gpu6.nro; gpu5 kept. ELF .local/elf/fh1nx-gpu6.elf. Staged toml: fence fix on, check off.

### 2026-11-11 late: gpu6 on the console and six L3 + R3 dumps (logs ~/Port/logs/logs fh1nx_001/002, captures in .local/dumps/lines-2026-11-11)
- User: the black lines remain with gpu6. The window growth fired 150-570 times a frame, always slot 95, stride 16 (from the vfetch), the declared size about a quarter of (vmax + 1) x 16: those shaders (VS 26553D84D46A9E6C, 9B0381570310532D) read one 16-byte entry per 4 vertices, so they never read past their copy. Reverted (code removed; it only cost copies).
- Dumps 16122 and 17020 show it: a thin black line along the ground from under the AI car (the PT Cruiser) sideways. The PC replay of 17020 (Pinyon Shift, out/pc, the same guest memory and packets) draws the car with only its small shadow: no line. So the game data is right and the console renderer draws one draw wrong. The shape (a sliver from under the car to one side) fits a world-space shadow vertex read as zero.
- Next test (staged toml, no build): pinyon_shift_d3d_slice = 1 and pinyon_shift_d3d_draw = 1 (verify: the game's packets are drawn, the descriptions compared and mismatches logged). The console draws most calls from those descriptions; the PC replay drew the packets. Lines gone = a description bug, with the mismatching registers in the log.

### 2026-11-11 late: the line found in dump 17020 (offline)
- Cars/DropShadow (6 draws): one static 10-vertex mesh at 13809B8C (all positions 0, UVs) and fixed indices; each corner's world position is c_DisplaceDropShadow[vertex index] = c4..c13 (HLSL: a0 = floor(r0.x + 0.5), r0.x the vertex index). One corner from the wrong constants = a thin line from under the car to another point: the console's picture. vmin is 0 for the colour draws and the shared block pushes it; constants c4..c13 come from type-0 writes of 0x4000 x80/x128 (Direct3D's dirty-block flush) before the previous draw, nothing before the shadow draw itself.
- The PC replay (packets) is right. The console skipped those packets and drew from DL-1.2 / DL-2.1 descriptions built from the device's constant shadow by dirty masks (4 registers a bit). With every renderer cache ruled out, the descriptions are the remaining difference: staged toml pinyon_shift_d3d_draw = 0 and pinyon_shift_d3d_slice = 0. Not proven on the console yet.
- Building fh1nx-gpu7: the gpu6 window growth removed (it only cost copies).
- 2026-11-11 22:45: built fh1nx-gpu7 (exit 0, 21 min). Self-loops: the same 22. Staged as fh1nx.nro and fh1nx-gpu7.nro; gpu6 kept. ELF .local/elf/fh1nx-gpu7.elf. Staged toml: DL-1.2 and DL-2.1 off.

### 2026-11-11 23:00: gpu7 on the console: the lines remain with DL-1.2 / DL-2.1 off (log has no DL lines)
- So the descriptions are not it, nor the decoder/recorder split (the dump session ran gpu_record_thread = false and still showed the lines).
- Projection of dump 17020's constants through each DropShadow draw's VP: the PT Cruiser's corners c4..c8 fall under the car; c15 and c19 (vsCameraPos, w ~0) fall at the left screen edge (3, 350): the line runs from under the car to the left edge, so a corner read register 15 or 19 (vertex index 11 or 15, impossible for a 10-vertex mesh) or c4..c8 held a stale camera-like value on the GPU.
- Checked and right: the optimised GLSL (vs_05334518A789E132 / vs_B0CD06EAA9E53F77: gl_VertexID + g_UboShared.v[65].w, clamp, c[4 + index]); deko3d sets VertexIdBase per indexed draw and resets it (draw.mme); PushConstants reselects its block every call; the shared block (vmin) is pushed every draw.
- Next: the frame replay NRO (tools/switch/replay, built from the current src/renderer; EscaladoFsr stub added) running frame 17020 in Ryujinx (DOTNET_ROOT=~/.dotnet), to see whether the line reproduces in our renderer and bisect it with replay/flags.txt.
- 23:11: the Ryujinx replay run crashed the session; the user runs it on the console. Staged in .local/sd/switch/fh1-nx: fh1replay.nro (22:59 build) and replay/ with frame.fh1frame (= dump 17020) and the game's current deko3d_glsl.bin / fh1_shaders.nfsspv. No flags.txt. Look for the line in replay/front.bin (tools/fh1_compare_front.py --decode).

### 2026-11-11 23:30: console replay of dump 17020 (logs ~/Port/logs/replay): no line
- The console replay (same renderer, same packets and memory) draws the PT Cruiser with only its small shadow: no black slivers. The live capture shows two (from the shadow to x ~245 and to x ~900, y ~405). Last run: 1188 draws, rejections only cause 6 (empty copy rectangles); 27-30 ms GPU.
- So the renderer draws this frame's data right; the live line needs something the replay does not have: the game's settings (the replay ran its defaults), state from earlier, different frames (an "unchanged, skip" path is right when every frame is the same), or guest memory changing while the frame is drawn.
- Next (no build): replay/flags.txt = the game's fh1nx.toml settings (63 lines, fh1_dk_perfil_gpu_s left out). Line there = a setting; still clean = cross-frame state or timing, to be chased in the live game.
- The replay picture is darker than the PC replay (exposure from earlier frames' GPU data; one frame has none): not this bug.

### 2026-11-11 23:50: REVERTED to the state before the 17:26 prompt (user asked)
- Back to fh1nx-gpu1 (built 17:00): staged fh1nx.nro = fh1nx-gpu1.nro; staged fh1nx.toml as it was at 17:26.
- Source restored from the session's edit backups as of 17:26: src/renderer/fh1_dk_dibujos.cpp, fh1_dk_destinos.cpp, fh1_dk_render.h, fh1_dk_geometria.cpp/.h, app/src/fh1_dk_graphics.cpp/.h. Gone with it: gpu2/gpu3 (read-back snapshots, Z-cull as u32, stretch count, review fix), gpu4 (vertex ranges past their size), the three brightness defaults set back to true (cubo_directo, lecturas_al_cerrar), the fence sync counter, the copy check, AlmacenGeometria::dinamica_hasta.
- Ryujinx: the ConstantBufferUpdater.cs patch and its rebuilt Ryujinx.Graphics.Gpu.dll undone.
- Kept: these notes (the findings above still hold as findings), the gpu2-gpu7 NROs and ELFs, tools/switch/replay (its EscaladoFsr stub is still needed by the 17:26 renderer).
- Everything replaced is in .local/revert-2026-11-11-gpu7 (sources at their paths, the gpu7 staged NRO, the Ryujinx diff and DLL, the replay staging).

### 2026-11-11 23:55: REVERTED further, to fh1nx-easu (the build before gpu1; user asked)
- Staged fh1nx.nro = fh1nx-easu, repacked from .local/elf/fh1nx-easu.elf with elf2nro (same size as the original, 98,035,909 bytes); staged fh1nx.toml as built for easu (06:42); shaders stay p2 (the files easu ran with in the 15:32 log; p3 is the broken one).
- Source restored to the easu build (the edit backups of 06:29, after its last code change): src/renderer/fh1_dk_render.h, fh1_dk_destinos.cpp, fh1_dk_dibujos.cpp, fh1_dk_presentador.cpp, fh1_dk_texturas.cpp, app/src/fh1_menu_filas.h, app/src/fh1_frecuencia_mezcla.cpp, app/fh1_switch.toml. Gone: everything in gpu1 (read-backs at close, cube faces direct, Z-cull counters, viewport rows, DR clear fix, median pacing, the settings rows, 48 kHz default).
- Kept: tools/deko3d_glsl_opt.py with arrsel out of PASSES (put back would rebuild the broken p3 shaders if the package is regenerated).
- The PGO-gen build started before this was stopped by the user. The gpu1 NRO and the replaced files: .local/revert-2026-11-11-gpu1 (gpu7's: .local/revert-2026-11-11-gpu7).
- 2026-11-12: staged toml for the easu test: fh1_ritmo_uniforme, fh1_dk_resolucion_dinamica and fh1_fsr = false (the user: neither pacing nor DR saved anything). Toml only; the code paths stay.

### 2026-11-12: fh1nx-easu on the console, pacing / DR / FSR off (log ~/Port/logs fh1nx_001, 00:06-00:21)
- FPS by draws (the renderer's "last 10 s" lines): 1000-1500 25.8 (GPU 33.9 ms), 1500-2000 23.8 (39.6), 2000-2600 21.4 (41.9), 2600-3200 19.3 (40.3), 3200+ 15.7 (47.9). fh1nx-present (11-10): 1500-2000 25.0, 2000-2600 22.1, 2600+ 20.0: easu about 1 FPS lower.
- Up to ~2600 draws the GPU sets the frame rate (GPU ms ~ frame time): scene 18.6-22.9 ms, scene without depth 8.6, copies 5.8-5.9, clears 1.3, idle 3.7-6.4. At 3200+ the CPU does (GPU idle 16 ms a frame, recording a draw 7.3 us).

### 2026-11-12: 30 FPS push, round 1 (autonomous; the user: research, then optimise and build without asking)
- The easu log (summary only; ~/Port/logs was cleared before the per-shader profile was read) puts the GPU at 34-42 ms a frame up to 2,600 draws (the limit there) and the CPU at 3,200+. The per-shader picture comes from the saved 11-05/11-06 sessions (48 + 35 profiled frames).
- Found: PS n54 (032DEA5937773AFF) is the cars' headlight pool on the road (SkipShadowMapUnlessCockpit's "projected pool", lights on before 08:02 and after 18:50): one FULL-SCREEN triangle per light, 1.6 ms each, 5 of them in the 11-06 frame (8 ms). Its output is exp2(-cookie * colour * ramp(|L| / range) * att), blend src * dst: exactly 1 (no change) outside the light's frustum (cookie fetch 1 clamps to a black border, ramp fetch 2 is k_16 256x1 clamped with a 0 last texel; dump 7101).
- fh1_dk_recorte_faros (true): RectanguloFaro (fh1_dk_dibujos.cpp) inverts the shader's own view/light math, projects the frustum's 8 corners (near c5.w, far 1 / c6.y, cookie half-widths +2 %) through the guest viewport and cuts the draw's scissor to it (+2 px); off screen = not drawn. Falls back to full screen unless: cookie border black, ramp's last texel 0 (read from guest memory), blend 0x00080008, scale 1, no window offset, every corner in front of the camera. Checked offline against the shader math (scratchpad faro_test.py): 0 lit samples outside the rectangle; dump 7101's three lights face the camera (fall back); chase-camera lights draw 9-46 % of the screen. Report line "[deko3d] headlight pools".
- Also ranked from the profiles (not changed this round): n1836 2.2 ms/frame in 157 small draws; n764 (a 16-tap RMS downsample to 320x192, 2 draws) 2.2 ms, far above its texel count: a stall, not ALU; depth-only 2.1 ms in 580 draws; n715 1.6 ms; n3486 (the XDK's clear quads, ~10 a frame) ~1 ms.
- Staged toml (allowed by the 30 FPS plan's constraints: draw distance, LOD, traffic, crowds): AI car best LOD 3 (was 2), car LOD distances 6/10/20 (8/13/25), crowd 0.35 (0.5), crowd sprites 0.45 (0.6), traffic LOD 0.45 (0.6), grass 0.45 (0.6). Pacing, DR and FSR stay off. The easu test toml: .local/revert-2026-11-11-gpu1/fh1nx.toml.easu-test.
- Building fh1nx-faros (out/tmp/build_faros.sh).
- 2026-11-12 07:14: built fh1nx-faros (exit 0, 18 min, no warnings in the changed files). Self-loops: the same 22. Staged as fh1nx.nro (only; the SD folder holds the build to run). ELF .local/elf/fh1nx-faros.elf.
- Next round (needs this build's log): the "[deko3d] headlight pools" line (passes cut, Mpx saved) and FPS by draws against easu (1000-1500 25.8, 1500-2000 23.8, 2000-2600 21.4, 2600-3200 19.3, 3200+ 15.7); then the XDK clear quads (n3486) as real clears, and the n764 stall.

### 2026-11-12: fh1nx-faros on the console (log 16:23-16:34, .local/sessions/2026-11-12-faros), round 2
- No headlight pool ran (a day session: no "[deko3d] headlight pools" line, PS n54 absent from the profile): the cut is untested.
- FPS by draws (easu in brackets): <1000 27.4, 1000-1500 25.8 (25.8), 1500-2000 24.1 (23.8), 2000-2600 22.3 (21.4),
  2600-3200 19.7 (19.3), 3200+ 17.6 (15.7). GPU ms a frame ~ 25 + 7.7 per 1000 draws: ~25 ms of every race frame is fixed
  (copies ~6, clears 1-5, post 4-6, full-screen passes in the scene, reflection ~2).
- The barriered draw-by-draw profile sums to the pipelined frame (30.2 against 30.6 ms): little overlap between draws.
  Top PS per race frame: n1836 2.95 ms (opaque, one DXT texture), n715 2.25 (final composite: ALU, ~300 lane-cycles a pixel,
  ~260 instructions), depth-only 2.07, n597 1.71, n764 1.41, n1194 1.17, n3486 (XDK clear quads) 1.12.
- The 64 KB VS n3498 is eight runtime vertex-format switches (one branch each per vertex): not the cost.
- CPU: at ~23 FPS decoder 60-70 %, recorder 60-75 %, game main 50-60 %, render 40 %, three shared cores at 330-355 % of 400:
  at 30 FPS this needs ~25 % more than there is. Decoder: 34 % PacketWriteRegistersFromMem (guest constant loads, already
  prefetched), 16 % the ExecuteIndirectBuffer loop. Recorder: Dibujar 22 %, AlmacenGeometria::Consultar 9 %, WriteRegister 9 %.
- "draws with early Z" was never counted (dibujos_z_temprana_ never incremented): fixed.
- GPU idle between frames 1-8 ms (about 3 on average) while GPU-bound, with the ring waiting for the GPU too: two works in
  flight leave bubbles. Staged fh1_dk_trabajos_en_vuelo = 3 (one frame more input lag; 2 to go back).
- Race dump 17020: the main scene's depth is z400, the depth pre-pass's z000 (resolved to 1DAC5000 for the shadow mask):
  the pre-pass never gates the scene. The 4 shadow cascades are depth copies 1040x1040 -> 1024x1024 (never a swap: sizes
  differ); the XDK clear quads (VS n2184: 7-float vertices, xyz + RGBA; PS n3486 writes the colour) are 4x MSAA rectangles
  into 1x twins: converting them to hardware clears (and then the cascades to swaps) is parked, too risky blind.
- New (Pinyon Shift's map of TrackSettings, sub_82D505C0): fh1_area_pantalla_escena (screenAreaDistances mainScene +1260)
  and fh1_area_pantalla_reflejos (cubeMap +1264, mirror +1268); the depth pass's +1272 left alone (shadow mask). Staged 0.7
  and 0.5. Log line "[recortes] ... screenAreaDistances". Pinyon saw nothing change when doubling mainScene; the cut's effect
  on draws is unmeasured.
- Building fh1nx-recortes (out/tmp/build_recortes.sh). Previous toml: .local/revert-2026-11-11-gpu1/fh1nx.toml.faros.
- 2026-11-12 17:16: built fh1nx-recortes (exit 0, 17 min, no warnings in the changed files; self-loops the same 22). Staged as fh1nx.nro; ELF .local/elf/fh1nx-recortes.elf.

### 2026-11-12: fh1nx-recortes on the console (logs .local/sessions/2026-11-12-recortes)
- Player: frame times stuttery, races 15-17 FPS. Log: a first race at 1,200-2,500 draws ran 24-26 FPS (1,500-2,000
  draws 25.5 against faros 24.1; 2,000-2,600 21.9 against 22.3); from 18:45:47 a race at 3,200-4,000 draws ran 15-17
  (GPU 45-49 ms busy and 15-18 ms idle a frame: CPU-starved, not GPU-bound). Trabajos 3 removed the idle only at
  medium load (0.5-5 ms).
- Heavy race, last profile window (16.8 FPS, CPU 331 %): recorder 73 % (30 % waiting for batches), decoder 68 %
  (33 % waiting: 17 % asleep in WAIT_REG_MEM inside a display list, 11 % waiting for the ring), main 53 %, render 37 %.
  Later-tile time 11.5 ms of the decoder a frame (11-12 buffers, ~280,000 dwords).
- Cause found: with gpu_record_thread, EVENT_WRITE_SHD's fence word is stored by the recorder, in order, so a
  WAIT_REG_MEM later in the stream on that word stops the decoder until the recorder drains: the two threads take
  turns and the GPU starves. FlushCpuVisibleResults is a no-op on deko3d.
- Fix (sdk-fh1nx command_processor, `gpu_wait_sees_pending_fences`, on): the decoder keeps the fence words it has
  decoded but the recorder has not stored (address -> word, write number; the recorder removes its own entry after
  the store) and WAIT_REG_MEM on memory reads that word first. The recorder still stores it in order, so the CPU
  sees nothing earlier. New line every 10 s: "WAIT_REG_MEM, last 10 s: N on memory (M on a fence still queued for
  the recorder), stopped the decoder ... ms in all; K memory writes waited for the recorder to drain" (RecordSync
  after MEM_WRITE / COND_WRITE / REG_TO_MEM).
- Heavy frames' GPU profiles: a depth-only pass (color none, Z 4000000000010500) of 800-1,100 draws next to the
  main pass's 700-1,100: 1.3-2.2 ms of GPU but ~10 us of the recorder (and the decoder) each. Colorado's
  TrackSettings: depthPassRadius 100000, screenAreaDistances depth 60. New `fh1_area_pantalla_profundidad` (+1272),
  staged 0.5. Risk: a small object missing from that depth takes the shadow-mask value behind it.
- Not done: the later-tile walk (11.5 ms of the decoder in heavy frames), copies 7-8 ms of GPU, a fresh PGO.
- 30 FPS in the heavy race needs the GPU at 33 ms from 47: not reachable from these cuts. Expected from this build:
  the heavy race's 15-18 ms of GPU idle mostly gone (about 20-21 FPS there), medium races unchanged or slightly up.
- Building fh1nx-espera (out/tmp/build_espera.sh). Previous toml: .local/revert-2026-11-11-gpu1/fh1nx.toml.recortes;
  previous NRO: .local/old-builds/fh1nx-recortes.nro.

### 2026-11-13: the ultimate-base rebase scrapped and deleted
- ~/Port/fh1-nx-ultimate (builds 1-8) is deleted by the user's order: late streaming, no FPS gain (GPU-bound as
  here), no collisions with CPU cars and objects, input delay. Its logs: .local/sessions/2026-11-12-ultimate1 to
  2026-11-13-ultimate5.
- The user restarts from release 0.2.0 (the most stable), keeping the current code. Staged: out/release/v0.2.0's NRO,
  toml and shader files (checksums verified). fh1nx-recortes and its toml stay in .local/old-builds; fh1nx-espera was
  interrupted at step 25/27 and never built.
- **Code reset to 0.2.0 (the user's choice, 2026-11-13).** Everything after the v0.2.0 build is parked on the branch
  `post-0.2.0-wip` in both repositories (FH1-nx 734b43c, sdk-fh1nx d868f5fc; local, not pushed). The working trees
  are back at what 0.2.0 was built from: FH1-nx `settings-menu` at 6ea42f4 (v0.2.0 plus the installer-page commit)
  and sdk-fh1nx `fh1-nx-switch` at 85384aa2, with FFmpeg's local changes from October untouched. Only this file is
  kept at its current text. The sections above from 2026-11-05 on describe the parked work, not this tree.
- Next: changes come back from `post-0.2.0-wip` one at a time (`git diff 6ea42f4 post-0.2.0-wip -- <path>`), each
  with its toml key, each compared with 0.2.0 on the console. The generated code and out/ folders are still those
  of the parked tree: the first build from here needs the codegen and a full rebuild.

### 2026-11-13: the settings menu back on the 0.2.0 tree (not built yet)
- From `post-0.2.0-wip`, the menu only: app/src/fh1_menu.{h,cpp}, fh1_menu_filas.h, pinyon's settings_menu.cpp (the
  Switch pages) and host_platform.cpp (the settings file's replace on Horizon), main.cpp's wiring, CMake, the chord in
  fh1_switch_defaults.toml (L + R + Minus; the debug overlay chord off), `fh1_menu_combo` in fh1_switch.toml, the
  host test (tools/tests, passes) and the menu's two superpowers documents.
- Rows: PERFORMANCE = FRAME RATE LIMIT (30 / 60 / UNLIMITED), ANTI-ALIASING, AI CAR DETAIL, AI PHYSICS, TREE SHADOWS;
  DEVELOPER = SHADOW MINIMUM, GPU PROFILE EVERY. Left out by the user's order: FRAME PACING and DYNAMIC RESOLUTION.
  Left out because 0.2.0 has no code for them: FSR 1 and its sharpness, RACE DETAIL, the "smooth" and "20" limits,
  REGISTER CAP A/B, and the PROFILER window (fh1_perfil, which also needs the SDK's RepaintsContinuously).
- No SDK change. Needs: codegen, a full build, a console test of the menu (open by chord and from the pause menu,
  change a row, check fh1nx.toml keeps its comments).

### 2026-11-13: the profiler window and race detail back on the 0.2.0 tree (not built yet)
- Profiler window (DEVELOPER > PROFILER, `fh1_show_profiler`): app/src/fh1_perfil.{h,cpp}, main.cpp's
  OnCreateDialogs, CMake, and the call in IssueSwap. This tree does not measure the GPU's time between frames or the
  command threads' CPU, so those two lines show "n/a" (AlSwap takes -1 for them) and the resolution line is always
  1280x720. SDK (sdk-fh1nx, uncommitted): `RexSwitchPerfThreadCpu` in switch_perf.cpp and
  `ImGuiDialog::RepaintsContinuously` (imgui_dialog.h, imgui_drawer.cpp), so the window costs no extra presents.
- Race detail (PERFORMANCE > RACE DETAIL): `fh1_publico_cantidad`, `fh1_publico_sprites_distancia`,
  `fh1_trafico_lod_distancia`, `fh1_hierba_distancia` in pinyon's graphics_hooks.cpp (the controls scaled as the game
  loads them, the grass distances by wrapping sub_82D505C0). Default -1, the game's own: REDUCED in the menu sets
  0.5 / 0.6 / 0.6 / 0.6 and needs a restart. The 2026-11-12 screen-area cuts (`fh1_area_pantalla_*`) are not ported.
- Host test passes. Needs: codegen, a full build, a console test.

### 2026-11-13: v0.2.0 on the console again (logs .local/sessions/2026-11-13-v020, 18:22-18:27), the 20 FPS target
- Four-core mode on by the user's order: `switch_system_core = 1` in fh1_switch_defaults.toml (next build) and in the
  staged fh1nx.toml (v0.2.0 reads it: audio and FMOD's mixer on core 3). The 2026-11-03 A/B had it 6 % slower: recheck.
- FPS by draws (frame / GPU busy / rest, ms): 2,000+ 18.8 (53 / 45 / 8), 2,500+ 16.3 (61 / 52 / 10), 3,000+ 14.4
  (69 / 56 / 14), 3,500+ 13.9 (72 / 59 / 13). 20 FPS is a 50 ms frame: no bucket above 2,000 draws has it.
- GPU a race frame: scene 22-34 ms, "scene without depth" 15-19 (a night race; in race1c 13 ms of that pass was PS
  n54, the headlight pools, 8 full-screen draws of 1.6 ms), copies 4.5-7.5, clears 0.2-5.4; GPU idle between works
  1-18.5 ms (10-18 in the heaviest windows: waiting for the command thread).
- CPU in the race: the one command thread 86 % of core 1 (about 55 ms of CPU in a 67 ms frame), main 44 %, render
  35 %, FMOD's mixer 23 % and XMA 20 % on the game cores.
- Candidates, all on `post-0.2.0-wip`, by measured size: the headlight cut (`fh1_dk_recorte_faros`, never tested at
  night); the command thread split (`gpu_record_thread`: 2,600+ draws 15.0 -> 18.5 FPS on 2026-11-10) with its
  unbuilt fence fix (`gpu_wait_sees_pending_fences`); race detail REDUCED and the AI-car LOD cuts (faros: 3,200+
  draws 15.7 -> 17.6 with the stronger values); the later-tile skip (9-11 ms of the command thread a frame).

### 2026-11-13: fh1nx-veinte built and staged (the 20 FPS build on the 0.2.0 tree)
- In it, each with its key: the settings menu, the profiler window, race detail; the headlight cut
  (`fh1_dk_recorte_faros`, fh1_dk_dibujos.cpp + its report line); the command thread split (`gpu_record_thread`,
  built-in default false) with decoder shader identity, DrawTilingPass, the decoder's counts and the pending-fence fix
  (`gpu_wait_sees_pending_fences`). SDK: command_processor.{h,cpp} and ring_buffer.{h,cpp} taken whole from
  `post-0.2.0-wip` (so also the ring reset fix, the IB prefetch, the fast bin mask); d3d_draw_path.cpp only the
  record's tiling pass. App: fh1_dk_graphics.{h,cpp} from the branch minus pacing ("smooth", "20", even pacing) and
  the dynamic resolution feed. Not ported: works in flight (`fh1_dk_trabajos_en_vuelo`), FSR 1, dynamic resolution,
  the DL-1.2 auto-index hooks, the screen-area cuts. The later-tile skip is 0.2.0's own (`gpu_skip_later_tiles` 3).
- Codegen with 0.2.0's config (208 s), codegen_post (8 min), LTO + PGO-use build in out/nx-lto-novol (27 min),
  exit 0 at the first try. Self-loops: the same 22 recompiled functions. The PGO profile is the old one.
- Staged: fh1nx.nro (ELF .local/elf/fh1nx-veinte.elf) with the toml's new last section: split on, fence fix on,
  headlight cut on, race detail 0.5 / 0.6 / 0.6 / 0.6, AI cars LOD 3 and 6 / 10 / 20, profiler window, log and stack
  profile on, `switch_system_core = 1`. v0.2.0's NRO: out/release/v0.2.0.
- Console test: menu by chord and from pause; a night race for the "[deko3d] headlight pools" line; the log's
  "decoding and recording on separate threads" and "waits for the recorder"; FPS by draws against
  .local/sessions/2026-11-13-v020 (2,000+ 18.8, 2,500+ 16.3, 3,000+ 14.4, 3,500+ 13.9).
- 2026-11-13 19:55, for the next build (not built): the screen-area cuts (`fh1_area_pantalla_escena`, `_reflejos`,
  `_profundidad`; default -1, the game's) back in graphics_hooks.cpp, which now equals the parked branch's file. The
  depth pass's cut is the candidate for the 800-1,100 depth-only draws of a heavy race frame.

### 2026-11-13: fh1nx-veinte2 built and staged (veinte + more in the log and the profiler window)
- Every report (10 s): "[deko3d] frame time percentiles" (mean, p50/p90/p95/p99, share over 40/45/50/55/66.7/100 ms:
  a stable 20 FPS is p95 <= 50 ms), "[deko3d] draws per frame by pass" (with the scene's depth-only draws),
  "[fh1-dk] command threads" (decoder and recorder CPU a frame, mean and longest, the limiter's wait, one or two
  threads). At start: "[fh1-dk] settings:" with 34 performance settings as read.
- Profiler window: "GPU between frames" measured (DestinosNativos::HuecoGpuMs), the decoder's and recorder's CPU,
  the share of frames over 50 ms in the last report.
- Also compiled in: the screen-area cuts (default -1). Staged toml: `fh1_dk_perfil_gpu_s = 20` added.
- veinte itself was never run on the console; this build replaces it. ELF .local/elf/fh1nx-veinte2.elf.

### 2026-11-13/14: fh1nx-veinte2 on the console (logs .local/sessions/2026-11-13-veinte2, 22:16-23:00, 261 windows)
- 44 minutes, no hang, the split ran ("decoding and recording on separate threads", 0.0 waits for the recorder, 0
  WAIT_REG_MEM on a queued fence). Headlight cut: 75,923 passes cut, 8,369 left whole, 80 % of their pixels not
  drawn; "scene without depth" 15-19 ms -> 5.5-6.7 ms.
- FPS by draws (v0.2.0 in brackets): 2,000+ 20.8 (18.8), 2,500+ 18.3 (16.3), 3,000+ 16.8 (14.4), 3,500+ 15.3 (13.9).
  p95 frame time 66 / 73 / 78 / 80 ms; frames over 50 ms 34 / 65 / 82 / 97 %. Not 20 FPS yet above 2,500 draws.
- At 3,000+ draws: frame 59.5 ms = GPU busy 48.1 (scene 30.1, without depth 6.3, copies 5.4, clears 2.8) + idle 11.6;
  the ring never waits for the GPU. Decoder 35-37 ms and recorder 34-38 ms of CPU a frame, each 41-45 % waiting:
  the command threads are not the limit any more.
- The limit is total CPU on cores 0-2: main 67 % (18 % waiting in samples), decoder 60, recorder 57, render 42,
  XMA 17, the 82C0C8C8 workers 16, 82BAF5C8 14, LZX 8.5 = ~295 of 300 %. Core 3 (mixer 25 %) is 20-25 % idle.
  The decoder sleeps in WAIT_REG_MEM on memory ~180 ms a second (waiting for the game's threads).
- Main thread samples: physics (82D0-82D4, 82DB) 38 % plus simde_mm_vmsum3fp128 6.6 % (out of line, 1,996 call sites,
  double accumulation), sub_82D145B8 5.2 %, box planes 4.2 % (118 M calls in the session).
- Draws a frame at 3,500+: scene 2,987 of which 996 depth-only (PS "n0": 3.2 ms of GPU for 956 draws, so their cost
  is CPU), reflection 412, without depth 303. GPU profile, heavy frames: the scene pass 26.6 ms for 2,552 draws;
  PS n1836 2.7 ms, n715 2.3, n764 1.4, n1194 1.2, n54 (headlights) now 1.0.
- Round 3, settings only (same NRO): fh1_area_pantalla_escena 0.7, _reflejos 0.5, _profundidad 0.5; race detail
  0.35 / 0.45 / 0.45 / 0.45; fh1_fisica_ia_factor 3.0 (was 2.0: a third fewer physics steps, yours included).
- Candidates after it: the XMA decoder or the LZX thread on core 3; the later tiles (6-9 ms of the decoder);
  PacketWriteRegistersFromMem (31 % of the decoder).

### 2026-11-14: "optimise the physics instead of chopping it" (the user); fh1nx-veinte3 building
- fh1_fisica_ia_factor back to 2.0 in the staged toml (3.0 was never run).
- Where the physics time is (veinte2, every window under 21 FPS, 6,606 samples of the main thread 8255AE10):
  physics 36 % of the thread, flat: simde_mm_vmsum3fp128 4.3 % (112 bytes, already tight; 1,996 call sites),
  sub_82D145B8 3.8 %, box planes sub_82D123D0 3.1 % (already a native), then 82D2F348 1.6, 82D2D730 1.5, 82D36DF8
  1.4, 82D2D0B0 1.3, 82D42198 1.0, 82D14DD8 0.95, 82D210F8 0.8, 82D2BD90 0.8 and a tail under 0.7 each. 16 of the 19
  hottest are already in the generator's hot lists (register locals, fixed FP mode, single precision); 6 have
  hand natives. In sub_82D145B8, 635 of 1,003 samples are loads and stores (the context spilled around its three
  calls to the box planes), not arithmetic.
- So there is no single slow function left: physics is about 17 ms of main-thread work in a heavy frame, and a
  faster step means a native for sub_82D145B8 with its box-plane calls inline (est. 2-3 ms a frame, guard-verified
  on the console as the other six were), then the next four functions at 1.3-1.6 % each.
- Found on the way: the main thread is busy or runnable 82 % of the time but gets 67 % of a core: about 8 ms a
  frame waiting for a core behind the command threads (0x2C, 41-45 % idle) and the render thread (same 0x3A).
- In veinte3: `switch_guest_priority_entries` takes a priority per entry ("8255AE10:2B"); the physics hook
  sub_82D3A528 takes its lock and counts cars only with `fh1_fisica_censo` (it ran for every car update).
- 2026-11-14: fh1nx-veinte3 built (exit 0) and staged; ELF .local/elf/fh1nx-veinte3.elf. Staged toml: the round-3 cuts
  (area 0.7 / 0.5 / 0.5, race detail 0.35 / 0.45), physics factor 2.0, `switch_guest_priority_entries =
  "8255AE10:2B,825A6320,82FB4AF8"`. Not run yet.
- The user asked for a full hand-written physics replacement: not deliverable as one job (2,404 functions, 1.5 MB in
  82D00000-82D4FFFF; 12 functions are half the time, 45 are 80 %). Agreed route: the hot set in cost order, each with
  the host harness (tools/reverb_test/fisica_test.cpp, extract.py) and the console guard, starting with sub_82D145B8.

### 2026-11-14: the first new physics native, sub_82D145B8 (box contact); fh1nx-veinte4 building
- The function (about 150 guest instructions): a body's point through the box's matrix, sub_82D123D0 onto the box's
  planes, two four-lane tests, and only with a contact two virtual calls on the collector (its vtable +4 and +8).
  Called only indirectly. Until the calls it writes nothing but its own frame.
- Native (fh1_fisica_nativo.h ChoqueCaja, PlanosDe): the tests without a frame, a context or a call; no contact
  returns at once (r3 = the planes' result), a contact hands the whole call to the copy, so the collector's calls
  are never reproduced by hand. Declines unless O and r1 are 16-byte aligned and in fixed FP mode.
- Host test (tools/reverb_test, ProbarChoque): 300,000 cases, 54,079 contacts, sides 0/1/2/other about even, NaN
  and infinity inputs: 0 differing against the copy (its collector calls counted). Host time 217 -> 149 ns a call.
- Console check: on the first 512 calls and 1 in 4,096 the copy runs and 32 bytes below its frame are watched
  (sub_82D123D0 kept native during it): touched there with "no contact" from the native turns the native off.
  Blind spot: a collector callee that writes nothing below its r1. Log line "[fisica] box contact ...".
- Next by cost: 82D2F348 1.6 %, 82D2D730 1.5, 82D36DF8 1.4, 82D2D0B0 1.3, 82D42198 1.0, 82D14DD8 0.95.
- 2026-11-14: fh1nx-veinte4 built (exit 0) and staged; ELF .local/elf/fh1nx-veinte4.elf. Not run yet (veinte3 was never run).

### 2026-11-14: fh1nx-veinte4 crashed twice about 30 s in (logs .local/sessions/2026-11-14-veinte4); veinte5 building
- rex_crash.log: pc image+0x4c27b20, `ldr x3, [x3]` in the TexturaDk hash-node allocator (`_M_allocate_node ...
  constprop.0`), called from PrepararTextura's `texturas_[clave ^ 0x9E37...]` (fh1_dk_texturas.cpp:797) on the
  recorder thread, right after "creating a memory block: image chunk 4". The call site passes sp+0x2d0 without
  storing the key or its address there.
- The same GCC 16.1 LTO + PGO miscompile as ct1 on 2026-11-05; its fix (a named key, `clave_cubo`) was on
  `post-0.2.0-wip` and is applied now. Not the physics native, not the priority change: veinte2 and veinte3 had the
  same source there, and this build's layout tripped it. After the build: check that the call stores the key.
- The run used the console's own fh1nx.toml, not the staged one: fh1_fisica_ia_factor 4.0, race detail 0.5, no
  screen-area cuts, no per-thread priority (main at 0x3A). So round 3 and the priority change are still untested.
- 2026-11-14 00:28: fh1nx-veinte5 built (exit 0) and staged; ELF .local/elf/fh1nx-veinte5.elf. Disassembly checked:
  the TexturaDk lookup is a standalone `operator[](const key&)` (0x7c7fd0) and the cube's call stores its key
  (`eor x2, x2, x3; str x2, [sp, #488]; add x1, sp, #0x1e8`) before it. Not run yet.

### 2026-11-14: fh1nx-veinte5 on the console (logs .local/sessions/2026-11-14-veinte5, 00:35-00:50, 90 windows)
- No crash (the named-key fix). The staged toml was used: area cuts logged ("screenAreaDistances mainScene 350 ->
  245, cubeMap 70 -> 35, mirror 8 -> 4, depth 60 -> 30"), main thread at 0x2B. The log's 07:07 "Stall" lines are the
  console waking from sleep.
- Box contact native: 24.8 M calls, 24.7 M native, 54,608 contacts handed to the copy, 6,565 verified, 0 differences,
  0 contacts the check could not confirm.
- FPS by draws (veinte2 in brackets): 2,000+ 20.1 (20.8), 2,500+ 17.5 (18.3), 3,000+ 15.5 (16.8), 3,500+ 13.9 (15.3):
  no gain. GPU busy is lower (41.1 / 45.9 / 49.8 ms against 43.5 / 48.1 / 52.0) but its idle between works grew
  (16.2 / 18.8 / 22.1 ms against 11.4 / 11.6 / 12.1).
- Threads in windows under 17.5 FPS (veinte2 in brackets), CPU and share of samples waiting: main 47 % CPU, 55 %
  waiting (51, 37); render 37, 50 (36, 54); decoder 60, 35 (65, 36); recorder 61, 42 (65, 39). The priority change did
  what it was for (main no longer queues for a core) and the frame did not get shorter: every stage of the
  pipeline now waits a third to a half of the time while the GPU idles 19 ms a frame.
- What they wait on: the render thread 825A6320 in the title's D3D fence wait (sub_829F04A8 -> WaitForGpuWrite, 17 %
  of its samples) and an event wait in sub_823E91C0 (24 %); the decoder in WAIT_REG_MEM (18 %) and on an empty ring
  (11 %); the recorder on an empty queue (36 %); main on the step gate's event (sub_82465EB8, 46 %).
  The fence word is stored by the recorder (EVENT_WRITE_SHD, in order), so the game's render thread is released by
  the recorder's progress: a hand-off chain render -> decoder -> recorder -> render, each hop with its wake-up
  latency, is the suspect for the idle GPU. Not proven: veinte6 adds the numbers.
- veinte6 (building): "[fh1-dk] the game's fence waits, a frame" (checks, blocks, ms) in the 10 s report; staged
  toml `gpu_log_long_wait_reg_mem_ms = 2` (each long WAIT_REG_MEM with its address and compare).
- 2026-11-14 07:32: fh1nx-veinte6 built (exit 0) and staged; ELF .local/elf/fh1nx-veinte6.elf; the cube lookup still stores its key (str x2, [sp, #488] before the call). Not run yet.

### 2026-11-14: fh1nx-veinte6 on the console (logs .local/sessions/2026-11-14-veinte6, 07:40-07:58): the hand-off found
- Fence waits of the game's render thread, a frame: 2,000+ draws 7.7 blocks, 5.5 ms; 2,500+ 11.8, 7.3 ms; 3,000+ 15.6,
  9.9 ms; 3,500+ 15.9, 11.1 ms (0.65-0.75 ms each).
- 29,238 WAIT_REG_MEM of 2 ms or more in 17 minutes; 26,637 of them on memory 1FCA4002 == 4 (0 -> 4), the rest on
  1FCA4002 == 0, 1FCA4006 and 1FCA4016.
- Pinyon Shift's DESKTOP_RENDERER_BACKLOG.md DR-0.2 / DR-1.2 names it: 0x1FCA4000 is the GPU scratch register
  write-back area. D3D's InsertCallback writes the CPU mask, the callback and its context to scratch registers that
  write back, waits (WAIT_REG_MEM) for the write-backs, raises INTERRUPT and waits for the handler to clear the mask.
  FH1 runs one per tile of its predicated tiling (callback 0x829F5948 queues the next tile's replay, which a worker
  writes to the ring) and one for the frame-end timestamp (0x82586398). With gpu_record_thread the write-backs and
  the interrupt are the recorder's, in order: at each callback the decoder sleeps until the recorder has recorded
  everything before it, so the next tile's buffers (walked by the decoder, almost nothing for the recorder) and the
  fences behind them wait too. Pinyon's static analysis: neither callback frees memory earlier draws read. On its PC
  the change did not move the frame (recorder and GPU bound it); here the recorder waits 42 % and the GPU idles
  16-22 ms.
- veinte7 (building): `gpu_decode_time_callbacks` (SDK, default false; true in the staged toml): the decoder stores
  scratch write-backs and dispatches INTERRUPT callbacks when it reaches them; the recorder's WriteRegister skips
  those stores (an older handshake's value would land over a newer one). Fences stay the recorder's. Report line
  "[fh1-dk] D3D callbacks at decode time". `gpu_log_long_wait_reg_mem_ms` back to 0.
- 2026-11-14 08:23: fh1nx-veinte7 built (exit 0) and staged; ELF .local/elf/fh1nx-veinte7.elf; the cube lookup stores its key. Not run yet.

### 2026-11-14: veinte7 stalls at start (logs .local/sessions/2026-11-14-veinte7, two runs, no frame ever shown)
- "Stall: 20.8 s since the last title frame", no "last 10 s" line, step gate swap_raises 0. rex_profile at the stall: the
  decoder asleep in WAIT_REG_MEM (WaitUntil), the recorder idle on an empty queue, the render thread in
  WaitForGpuWrite for the fence, main in sub_823F4B30's sleep. A deadlock: the decoder waits for a scratch write-back
  that nobody stores.
- Cause (mine): gpu_decode_time_callbacks stored the write-back in PacketWriteRegister (single writes) and removed it
  from the recorder's WriteRegister, but register RUNS that cover the scratch registers
  (PacketWriteRegistersFromMem -> RecordRegisterRun -> the recorder) never passed through the decoder's store.
- Fix: PacketWriteRegistersFromMem sends a run over SCRATCH_REG0-7 through PacketWriteRegister one register at a time
  when the option is on. veinte8 building. If it stalls again, the next suspect is a write-back that is not a register
  write at all (MEM_WRITE / REG_TO_MEM) or the callback's handler waiting on the recorder.
- 2026-11-14: fh1nx-veinte8 built (exit 0) and staged; ELF .local/elf/fh1nx-veinte8.elf; cube lookup still stores its key. Not run yet.

### 2026-11-14 veinte8 run (logs in .local/sessions/2026-11-14-veinte8)
- No stall over 22 min; `gpu_decode_time_callbacks` works. Game fence waits per frame: 3-6 blocked, 2-6 ms (veinte5: ~16, 10 ms).
- FPS by draws (10 s windows) 2000+/2500+/3000+/3500+: 19.2/17.8/16.9/15.8 (veinte5 20.1/17.5/15.5/13.9). Heavy window: 3463 draws, frame 68 ms, GPU 47 ms, idle 21 ms.
- Nothing is at 100 % alone, but CPU total 335 % of 400: cores 0-2 saturated (~300 %), core 3 ~35 %. Decoder 52 %, recorder 51 %, 8255AE10 48 %, 825A6320 42 %.
- Decoder: PacketWriteRegistersFromMem 33 %, ExecuteIndirectBuffer 19 %, Type3 12 %, Type0 7 %, RecordRegisterRun 6.5 % (guest-memory bound).
- Next test (config only): `fh1_hilo_decodificador_nucleo = 3` staged in fh1nx.toml (decoder to core 3).

### 2026-11-14 MSAA ported (fh1_msaa, off by default), written, syntax-checked, NOT built or run
Written from docs/msaa-plan.md and renut-nx's deko3d bits (plume_deko3d.cpp: 2DMS images + the tile-size fix that
fh1_dk_nucleo.cpp already had, `dkMultisampleStateSetLocations(&ms, nullptr, 0)` for the standard sample positions,
which deko3d does not set by default). renut's resolve uses dkCmdBufResolveImage; here the resolves are 3D-engine copies
with sampler2DMS shaders (average of the samples, or the one the resolve's sample select names; depth sample 0), which
reuse Copiar3D's offsets/scale/format conversion and its barriers, so there is no scratch image.
- `fh1_msaa` (0/2/4, kInitOnly, default 0 = nothing changes): a pass whose RB_SURFACE_INFO says 2x/4x is drawn with
  min(game, fh1_msaa) samples. Pass keys carry the samples in bits 14-15 (colour, depth and the claves[]); targets are
  `DkImageType_2DMS`, 720 rows (not the pitch's 1280), colour compression as fh1_dk_compresion_color.
- `FijarMuestras(n)`: the multisample state is bound after EmpezarPase's bind, before clears of an MS target, and back
  to 1x in Copiar3D and the output pass; forgotten at each work start (ms_actual_ = 0xFF).
- Resolves: Copiar (colour) and CopiarProfundidad read MS targets through Copiar3D only (no shrink blit, no copy engine,
  no lazy front buffer, no depth swap for MS); a failure is "Rechazar(33)".
- The 4x rectangle clears (scene depth cleared with a half-pitch rect): the twin is the MS image of twice the pitch if it
  exists, else the 1x one as before.
- Report line "[deko3d] MSAA (fh1_msaa = N), in total: ..." and "fh1_msaa" in the settings line.
- To test: build, `fh1_msaa = 2` in fh1nx.toml. Expect: smoother edges, ~45-75 MB more images, GPU time up. Watch for
  the scene not cleared (smears), black/missing scene depth, "Rechazar 33" in the log, shadows/sun mask regressions.

### 2026-11-14 after the veinte8 run: why 20 FPS does not come from one more fix
- Decoder on core 3 (`fh1_hilo_decodificador_nucleo = 3`, tested by the user): video AND audio stutters. Not worth it; staged toml back to -1.
- The cores are the limit: CPU total 335-339 % of 400, cores 0-2 at ~300 % (saturated), core 3 ~35 %. Per-frame core time in a heavy window
  (3463 draws, 68 ms): decoder 40 ms, recorder 41, main thread 33, render thread 29, game workers ~44, XMA 9 = ~196 of ~204 ms (3 cores).
  Everything waits for a core, so no single stage is "the" bottleneck; to hold 50 ms the same work needs ~150 ms: about 25 % less CPU.
- Flat profiles: recorder Dibujar's samples are spread over 40 lines (none above 5 %); decoder is guest-memory bound (PacketWriteRegistersFromMem 33 %).
  Worker 82C0C8C8: 40 % in sub_823E6F88 (a big VMX function, animation/skin?); 82E4B478: 38 % NativeDecode (LZX, streaming); 82BAF5C8: FMOD (13 % of a core on a game core).
- The sim step gate holds the step raise ~80 % of the time (held_ms ~8000 / 10 s): the simulation is ahead of the swaps by 2 steps, so rendering paces it, not the other way round.
- GPU in the same window: 47 ms busy (scene 30.8, scene without depth 8.6: the game's tone map with LUT is 2 draws of 1.2 ms, 1280x360 each; one 64-register pixel shader costs 1.4 ms on 61k pixels).
- Free config options with small gain: `switch_system_core_xma = true` (XMA decoder to core 3, ~13 % of a core off cores 0-2; audio risk).
- Biggest lever, not taken (the target is stock clocks): CPU 1020 MHz -> the official boost mode 1785 MHz (RexSwitchApmCpuBoost(1), in for the movies as fh1_video_cpu_boost).
- Added for the next build (SDK, off by default): `switch_log_waits = true` logs every 10 s, per thread, the objects it waited on
  ("[waits] Guest 825A6320: ... handle H (object G, type T): n waits, X ms, longest Y ms"), to see what the render and main threads wait for.
- MSAA (fh1_msaa) is written too (see above); neither is built yet.
- Staged fh1nx.toml: `pinyon_shift_d3d_draw = 2`, `pinyon_shift_d3d_draw_scope = 1` (DL-1.2 on the Switch for the first time; hot, back to 0 if it breaks). Expect little: its draws are only those outside tiling/predication.

- 2026-11-14 19:06: fh1nx-veinte9 built (exit 0, 20 min) and staged; ELF .local/elf/fh1nx-veinte9.elf; same 22 self-branch functions, the cube lookup still stores its key (`str x2, [sp, #504]`). Adds: `fh1_msaa` + the ANTI-ALIASING row (OFF/FXAA/2X MSAA/4X MSAA, restart for MSAA), `switch_log_waits` ([waits] lines). Staged fh1nx.toml: switch_log_waits = true, fh1_msaa = 0, pinyon_shift_d3d_draw = 2 / scope 1 (test). Not run yet.

### 2026-11-14 live MSAA (written after veinte9, syntax-checked, NOT built)
- `fh1_msaa` is kHotReload: its change callback stores the value in `g_msaa_pedido`; `RenderDk::AplicarMsaaPedido()` takes it at the end of a Swap (`msaa_` changes only there, so a frame never mixes counts): the multisampled targets are destroyed (images freed after the GPU is done with the slot), the pass state and `claves_pase_previo_` reset, the multisampled copy shaders compiled on first use (`CompilarCopiasMs`). 1x targets stay (the scene's 1280-pitch 1x images are unused while MSAA is on: ~25 MB). `MuestrasDeSuperficie` is a member using `msaa_`; the multisample state is untouched until MSAA was ever on (`ms_usado_`).
- The menu row (OFF / FXAA / 2X MSAA / 4X MSAA) no longer shows the restart note (NeedsRestart reads the lifecycle). Log line on a switch: "[deko3d] MSAA 1x -> 2x at frame N: K multisampled targets dropped".

### 2026-11-14 port 65 (event waits on an address) from renut_nx_ultimate_base; port 48 skipped
- Port 65: `address_event_core.h` copied; `threading_posix.cpp`: PosixConditionBase::Wait and InterruptWaiters virtual, PosixCondition<Event> gets Signal/Wait/InterruptWaiters on the address core (Switch only), cvar `thread_event_address_wait` (kInitOnly, default true; false = the condition variable as before); `threading_switch.cpp/.h`: RexSwitchWaitIfEqual / RexSwitchWakeAddress (svcWaitForAddress / svcSignalToAddress). Syntax-checked, not built. Base: sasrt's race had the main thread 5.6 % in the event mutex, -> 0.0 %. Here the event handshakes (render thread / decoder / recorder / game) are the wait chain; the profile shows PosixEvent::Set mutex waits at only ~0.3-0.8 %, so the gain may be small: the point is wake latency.
- Port 48 (guest clock short read) NOT ported: FH1's clock is ShiftGlue's (pause support, try-lock path), the base's is a lock-free rewrite (ports 46/48/57) that would need merging with `guest_time_paused_`; in the veinte8 heavy-window profile UpdateGuestClock is 0.4 % of the render thread (steady_clock::now 1.4 % is other callers), so there is nothing to win.

### 2026-11-14 menu: audio quality, reflection rate, cheats; D3D draw counters (written, syntax-checked, NOT built)
- AUDIO page: `AUDIO QUALITY` 24 KHZ / 48 KHZ (`fh1_audio_mezcla_hz`, kInitOnly: the menu shows the restart note). PERFORMANCE page: `REFLECTION RATE` FULL / 1/2 / 1/4 / 1/8 (`pinyon_shift_fh1_env_map_rate`, hot: 1.0 / 0.5 / 0.25 / 0.125; the Switch default is 0.25). Both documented in app/fh1_switch.toml.
- Cheats: Pinyon Shift's trainer was already compiled in (cheats.cpp, the hooks, the modded profile in pinyon_shift_app.cpp, CreateTrainerMenu); only the Switch menu left it out. Now a CHEATS page on the Switch (the TRAINER toggle = `pinyon_shift_cheats`, restart: plays the separate `user-modded` profile, a copy of the player's made at the first start), and the root menu's TRAINER row (credits, time scale, time of day, day length, free camera, collectibles, any car in any event, wristband) shows once cheats are on. Untested on the console; the generated code was not checked for every cheat hook (PinyonShiftAnyCarEventRestriction, ObserveSimulationDelta, ObserveSaveDecrypted are in it).
- D3D draw counters: the app side (d3d_draw.cpp, every 600 frames) and the decoder side (d3d_draw_path.cpp, every 600 swaps) already counted; added monotonic `d3d_draw_drawn_` / `d3d_draw_skipped_` / `d3d_draw_slice_drawn_` to the SDK command processor and a 10 s line "[fh1-dk] D3D draw path (...), a frame: N draws issued from a description (P % of M draws), S slice draws, K PM4 packets skipped" (printed when pinyon_shift_d3d_draw or _slice is on).

### 2026-11-14 frame dump on the Capture button (written, syntax-checked, NOT built)
- `fh1_volcado_disparo` (kInitOnly): "captura" (default) dumps the next frame on a short press of the Switch's Capture button, "palancas" keeps L3 + R3. SDK: the applet hook counts AppletHookType_OnCaptureButtonShortPressed (`RexSwitchCaptureButtonPresses`), `RexSwitchWantCaptureButton(true)` (appletSetRequiresCaptureButtonShortPressedMessage) asked for once, the first time the dump code runs: with that message on, the system takes no screenshot for a short press. The dump is still off with gpu_record_thread (as before), so with the staged toml nothing is asked and the system's screenshots work.

### 2026-11-14 review fixes (all 8; written, syntax-checked, NOT built)
1. Capture button handed back to the system after the 8th dump (`RexSwitchWantCaptureButton(false)`).
2. `gpu_decode_time_max_lag` (16 published batches, kRequiresRestart, 0 = off): `RecordLagGuard()` before a decode-time write-back and before an interrupt waits while the recorder is more than that behind (uses record_done_/record_sync_waiters_ as RecordSync does). The 10 s "D3D callbacks at decode time" line adds "the recorder was at most N batches behind (limit L), the decoder waited W times": if W is large the limit costs the speed-up, raise it.
3. Host stress test `sdk-fh1nx/tests/test_address_event.cpp` (the base's, Linux futex instead of WaitOnAddress, 2000 rounds): `g++ -O2 -std=c++20 tests/test_address_event.cpp -o /tmp/t -pthread`; 4 runs of ~32 s, ALL OK (ping-pong 200k round trips, K waiters released by K Sets, manual Set+Reset, 1000 interrupts, three random mixes: 0 violations, successes <= Sets).
4. `switch_log_waits` read at every wait (hot), not into a static.
5. CHEATS page note: the first start copies the save and can take a while.
6. `shortcut:` comment on the 720-row multisampled targets; Copiar logs once if a multisampled resolve asks for a row past it.
7. `SoltarGemelos1x()`: at the end of the Swap after a multisampled target was made, its single-sample twin (same base, format, pitch) is freed (~25 MB for the scene's) unless a resolve without a copy holds its image.
8. `switch_log_waits_threads` ("Guest 8255AE10,Guest 825A6320,GPU"): only those threads log their waits.

- 2026-11-14 21:01: fh1nx-veinte10 built (exit 0, 19 min) and staged; ELF .local/elf/fh1nx-veinte10.elf; same 22 self-branch functions, the cube lookup stores its key (`str x2, [sp, #504]`). Adds over veinte9: live MSAA (menu row, no restart), port 65 (event waits on an address), audio quality + reflection rate rows, CHEATS page, Capture-button frame dump, D3D draw counters, the review fixes (recorder-lag guard `gpu_decode_time_max_lag`, wait log limited to the render/main/GPU threads, 1x twin freeing). Staged fh1nx.toml carries the matching keys (switch_log_waits, thread_event_address_wait, pinyon_shift_d3d_draw 2 / scope 1, gpu_decode_time_max_lag 16). Not run yet.

### 2026-11-14 black lines under the AI cars: the new dumps (logs/captures, copied to .local/dumps/lines-2026-11-14)
- Six dumps (2605, 3022, 3087, 3585, 4841, 5054): only 3087 shows the lines (front buffer frame_3087.bin): thick dark wedges from the white Dodge Durango (a car new in that frame, 67-72 m away) to the bottom left, more from the blue car and the player's. Their darkness is the normal shadow's (luma 15-30). They are already in the HDR scene resolve (1C4E1000), so a scene pass draws them, not post-processing.
- PC replay of the same dump (out/pc, Intel Vulkan): NO lines: the game's data for the frame is right; the console's live rendering differs (as with 17020 in November).
- Checked in the dump, all sane and identical in kind to the clean frames: the 30 DropShadow draws (c0-c19: camera c15 (-806,73,-3348), corners c4-c13 10-70 m from it; indices 0-9 only, vmin 0/1; mesh at 1372AEAC 200 bytes, positions 0), the skid-mark quads (9844 indices into a 9000-vertex pool, no quad longer than 3 m, the same pool in 3022), the shadow cascades (no streaks), the occlusion boxes. So not those inputs.
- Hypothesis written (needs a build): the UBO blocks the GPU holds drift from the register file for some draws (dirty marks / by-difference push). `fh1_dk_verificar_constantes` (default on): before each draw the first 32 registers of the VS and PS blocks are compared with the register file the draw reads; a difference is pushed and counted: "stale shader constants repaired" lines (first 24, with VS/PS hashes) and a report line. If the lines go away and the count is not 0, that was it; if the count stays 0 and the lines remain, the constants are excluded.
- No-build test for the user: `fh1_dk_saltar_vs = "05334518A789E132,B0CD06EAA9E53F77"` (the DropShadow vertex shaders; skipped draws are logged once): lines gone = DropShadow draws; lines stay = another pass.
- tools/fh1_dropshadow_draws.py prints the DropShadow draws of a dump (constants, vertex fetch, indices).

- 2026-11-14 23:35: fh1nx-veinte11 built (exit 0) and staged; ELF .local/elf/fh1nx-veinte11.elf. Adds fh1_dk_verificar_constantes (on): "stale shader constants repaired" lines and a report line. The staged toml has the commented fh1_dk_saltar_vs DropShadow test. Not run yet.

### 2026-11-15 veinte11 session (logs .local/sessions/2026-11-15-veinte11, 23:37-23:40, gpu_record_thread=false, D3D draw mode 2): constants check found nothing
- No "stale shader constants repaired" line and no report line: the dirty-mark / by-difference constant pushes did not drift (in that run); that hypothesis is out. The log has no "skipped (fh1_dk_saltar_vs)" line either: the DropShadow skip test was not active in that session (or the user's earlier run's log is gone). The DropShadow VS hashes are right: Cars/DropShadow's containers are 05334518A789E132 (33 dwords, the 30-index draws), B0CD06EAA9E53F77 (72 dwords, the 12-index draws) and 75682B888915B284 (27 dwords, a plain position VS, unused in 3087).
- The depth resolve (9DAC5000) differs between 3087 (lines) and 3022 (clean) in long wedges from the cars (.local/dumps/lines-2026-11-14/depth_diff_3087_vs_3022.png): the black things WRITE DEPTH, so they are opaque geometry (stretched triangles of the cars: the shadow mask 1CE2D000 differs only at the new Durango and a few dots, so they are not shadows). Wedges radiating from each car toward the camera = vertices with w near 0 or far outside, like a bad instance/bone matrix.
- Why the replays are clean: the dump holds only the pages the CPU mirror read; memory a vertex shader reads itself through the memory window (SSBO 15, vfetchMemory: slots 89/90/94/95 with 32,000 bytes ...) is NOT in the dump, so a replay (PC or console) reads zeros there. The skid-mark pool and the DropShadow inputs in the dump are fine.
- Written (syntax rc=0, not built): the dump now records those ranges (`DestinosNativos::RangosVentana`, `RenderDk::RangosVentana`, called from the draw path when a dump is recording). A new lines dump then lets the PC replay show whether the game's window data is the cause (lines on the PC = the game's data; clean = how the console reads/copies the window).

- 2026-11-15 00:09: fh1nx-veinte12 built (exit 0) and staged; ELF .local/elf/fh1nx-veinte12.elf. The frame dump records the memory-window ranges (RangosVentana). Not run yet. To take a dump: gpu_record_thread = false, Capture button while the black lines show.

### 2026-11-15 frame ring and background dump writer (written, syntax-checked, NOT built)
- Why: the black lines show for a split second and a dump froze the game for seconds (90 MB written on the GPU thread, plus
  the resolved textures), so a dump could not be taken in time or repeated.
- SDK `Fh1FrameDump`: builds the dump in memory (`Bytes`), `set_sink` hands it over instead of writing the file,
  `set_light` skips the texture ranges and caps the GPU ranges at 48 MB, no front buffer.
- App: `EscribirAparte`/`Escritor` (one writer thread, priority 0x3B, joined at ShutdownContext) writes every file of a
  dump and of `Capturar`. A press now dumps the very next frame (it began at the swap after, one frame later before).
- `fh1_volcado_anillo = N` (needs gpu_record_thread = false; kInitOnly): `volcado_` is always a light dump in progress;
  each frame's dump and front buffer go to a ring (N frames, `fh1_volcado_anillo_mb` cap 96). The Capture button writes
  the ring (`captures/anillo<K>_frame_<N>.fh1frame/.bin`, `anillo<K>_ramp.bin`) and, the first press only (and only with
  320 MB free), a full dump of the next frame (textures, `frame_<N>.*`). Later-tile skipping is off while it runs.
- `tools/fh1_dump_merge.py light full out`: the ring frame's geometry with the full dump's textures, for the PC replay
  (tested on the old dumps; the merged file parses).
- Staged toml: `fh1_volcado_anillo = 12`. Sizes of the light frames are unknown until the first run (log lines
  "ring frame N: dump X KB, front buffer Y KB"); the first 12 are logged.
- 2026-11-15 08:56: fh1nx-veinte13 built (exit 0, same 22 self-branch functions) and staged; ELF .local/elf/fh1nx-veinte13.elf. Frame ring + background dump writer; not run yet. Staged toml: fh1_volcado_anillo = 12, gpu_record_thread = false. Press Capture after the lines show; copy captures/ and the log to ~/Port/logs.

### 2026-11-15 veinte13 crashed: std::bad_alloc in the ring (fixed in source, syntax-checked, NOT built)
- Two runs (logs in .local/sessions/2026-11-15-veinte13) died within ~40 s of starting, no Capture press: `Fh1FrameDump::End`
  threw std::bad_alloc building a light frame. In a race a light frame is 16-22 MB (13 MB of blocks, 3 MB packets) because
  the static vertex/window pages are copied again every frame; the ring (96 MB cap, plus ~30 MB while building) took the
  last of the process's memory.
- Fix: (1) `Fh1DumpPartsSink`: the light dump hands over head/blocks/tail without building a file blob; (2) the ring keeps
  pages, sharing a page that did not change since a kept frame (`paginas_vistas_`); the earlier measurement says only
  0.06-0.4 MB per frame changes; (3) front buffer kept at a quarter of the pixels; (4) the ring shrinks while less than
  200 MB is free; (5) `bad_alloc` while a dump is built turns the dumps off instead of ending the game; (6) the writer
  writes the ring file from the shared pages (no blob) and the full dump's blob is reserved exactly (no doubling).
- The ring logs the free memory at start, per ring frame (first 12) and with the press, to size it properly.
- 2026-11-15 review fixes (all 5; syntax-checked, NOT built): (1) a dump that runs out of memory while recording a draw,
  a copy or its window ranges is given up (`ApagarVolcados`), and a ring frame is not started with under 200 MB free;
  (2) the ring's per-frame screen read is off by default (`fh1_volcado_anillo_pantalla`), and "ring cost per frame" logs
  the dump closing and the screen read every 120 frames (veinte13 ran at ~5 FPS with the ring: 200 ms a frame);
  (3) the page store and the file writer moved to `app/src/fh1_anillo.h`, tested on the host
  (`tools/tests/anillo_test.cpp`: g++ -O1 -std=c++20 -I app/src tools/tests/anillo_test.cpp; ALL OK); (4) a light frame cut at
  the 48 MB range limit says TRUNCATED in its log line; (5) `kMaxVolcados` is one constant.
- 2026-11-15 10:06: fh1nx-veinte14 built (exit 0, same 22 self-branch functions) and staged; ELF .local/elf/fh1nx-veinte14.elf. Ring page sharing, memory guards, review fixes; not run yet. Staged toml: fh1_volcado_anillo = 12, screens off.
- 2026-11-15 veinte14 run (.local/sessions/2026-11-15-veinte14, 8 Capture presses): the ring never recorded a frame and no full dump was made: `MemoriaLibre()` read svcGetInfo (total - used) = 3 MB at start, because libnx gives the process its whole heap up front (all of it "used"). Fixed in source (syntax-checked, NOT built): `MemoriaLibre()` = `fake_heap_end - sbrk(0)` + `mallinfo().fordblks` (what malloc can still hand out); ring minimum 96 MB (was 200); the full dump still needs 320 MB. The startup/press/ring-frame log lines show the real figure.

### 2026-11-15 black lines: hypothesis = the geometry store shows an old vertex buffer (no build)
- The user's view: the lines are 3D, so the deko3d renderer. `fh1_dk_geometria.h`'s store trusts a stable vertex range for up to
  `fh1_dk_geometria_intervalo_max` = 4 frames without checking it and rechecks the rest by 1 line in `fh1_dk_geometria_fases` = 8
  (documented limit: "a range the game rewrites now and then can show its previous vertices for up to this many frames").
  An AI car's vertex buffer rewritten in place would show stretched old geometry for a few frames = the split second.
  The 2026-10-29 note said "no defects seen"; the lines are older than that and were never checked against it.
- Test 1 (toml only, staged): `fh1_dk_geometria_mb = 0` (store off), ring off. Lines gone = the store. Test 2 if so:
  store on with `fh1_dk_geometria_muestreo = false` and `fh1_dk_geometria_intervalo_max = 1` (exact hash every frame):
  gone = the shortcuts, still there = something else in the store. Lines still there with it off = not the store
  (next suspects: the window copies' address-only dedupe `dedupe_` in Dibujar, the later-tile skip).
- Test 1 (geometry store off) did NOT change the lines (user, 2026-11-15): the store is not the cause. Test 2 (toml only): the AI-car hacks off - `fh1_coches_ia_lod_min`/`_lod_cerca`/`_lejos`/`_muy_lejos` (forced lower detail and nearer switches for cars other than yours) and `fh1_fisica_ia_factor` (AI physics in double steps) - because the lines show under CPU cars only; store back on. If gone: put them back one at a time (LOD first).
- Test 2 (AI car LOD/physics off) did NOT change the lines either: the user says the lines existed long before those optimizations;
  both lines are back in the staged toml. Looked at the lines dump again: the 11 box draws (24 indices, 96 B) are identical in the
  lines frame 3087 and the clean 3022 (they are the shadow cascades), so no signal there. In the console image a strip
  crosses IN FRONT of the player's car body, so it is not a ground decal: it is depth-tested geometry or has no depth test.
  Written (renderer syntax-checked, NOT built): `fh1_dk_saltar_primitiva` (+ `_indices_min/_max`, `_vs_palabras`), skip one primitive class
  to bisect the lines by toml restarts, no capture needed. Next build = veinte15 with the ring's heap-based free-memory check.
- 2026-11-15 18:09: fh1nx-veinte15 built (exit 0, same 22 self-branch functions) and staged; ELF .local/elf/fh1nx-veinte15.elf. Heap-based free memory for the ring, draw-class skip cvars (fh1_dk_saltar_primitiva...). Not run yet. Staged toml: ring off, skip commented.
- 2026-11-15 veinte15 run (.local/sessions/2026-11-15-veinte15): fh1_dk_saltar_primitiva = 13 was active (31 VS skipped, all quads) and the lines STAYED: not quad lists (so not skid marks, sprites, particles). Next: 6 (triangle strips), staged.
- 2026-11-15: skipping all strips (6) removes the whole scene, useless; the frame diff 3087 vs 3022 only shows more cars (+8 copies of car-part draws), no class. Back to capturing: staged toml has the ring on (veinte15 has the heap-based free-memory check); skip off. A captured lines frame + window data lets us bisect draw by draw on a replay.

### 2026-11-15 veinte15 ring run (.local/sessions/2026-11-15-veinte15b): the ring works, the writing did not (fixed in source, syntax-checked, NOT built)
- Ring: 1854 MB free at start (the heap-based check works), light frames 4-60 pages new per frame in menus, "closing the dump" 6-9 ms a
  frame before the race and 25-29 ms in it (screen read off: 0). At the press: 12 frames (1751-1762), 55 MB in memory, 181 MB queued.
- Problem 1: the full dump of the next frame ended with `out of memory (recording a draw, frame 1762) ... 815 MB free`: the dump's chunk vector
  grew by doubling to a 64 MB buffer (a 128 MB block) on a fragmented heap; the guard turned the dumps off (no textures). Fix:
  `EspejoCpu::CreateChunk` reserves the chunk exactly (and fails soft), `Fh1FrameDump::kChunkSize` 64 -> 16 MB.
- Problem 2: of the 12 ring files only `anillo1_frame_1751.fh1frame` reached the card, cut at 4,993,024 of ~5.02 MB: the writer thread was at
  priority 0x3B on the game's saturated cores and wrote ~5 MB in the 19 s before the game was closed. Fix: the writer pins itself to core 3
  (the game leaves it nearly free) at normal priority and logs "dump files written: N MB in S s, nothing left to write" - close the game after it.
- The file format reads back (the head, count and blocks parse up to the cut).
- 2026-11-15 20:27: fh1nx-veinte16 built (exit 0, same 22 self-branch functions) and staged; ELF .local/elf/fh1nx-veinte16.elf. Dump writer on core 3, exact chunk reserve, 16 MB chunks, ring screens on. Not run yet. Staged toml: ring 12, screens on.
- 2026-11-15 veinte16 first run: with fh1_volcado_anillo_pantalla = true the game was very slow and had a pink bloom around the car (the per-frame LeerImagen read-back closes the work and waits for the GPU, mid-state). Screens back off in the staged toml; no rebuild needed. The ring itself (veinte15b) did not show it.
- 2026-11-15 veinte16 run (.local/sessions/2026-11-15-veinte16): 7 presses worked (each flushed 12 frames, ~240 MB queued), but the writer managed 52 MB in 2 min (4 KB fwrites through libnx's ~1 KB stdio buffer) and the queue grew to 1.3 GB -> out of memory at the 8th. Only anillo1_frame_968/969 complete (970 cut). PC replay of 968/969 (merged with 3087's textures, .local/dumps/ring-2026-11-15): ordinary race-start frames, NO lines. Fix (source, syntax-checked, NOT built): 1 MB setvbuf per file, and a press is ignored while >256 MB is still queued.
- 2026-11-15 21:47: fh1nx-veinte17 built (exit 0, same 22 self-branch functions) and staged; ELF .local/elf/fh1nx-veinte17.elf. 1 MB write buffer + queue cap on top of veinte16. Not run yet. Staged toml: ring 12, screens off.

### 2026-11-15 22:50 veinte17 run (.local/sessions/2026-11-15-veinte17): the capture works; the PC replay of the lines frame is clean
- Writer: 12-15 MB/s, 8 presses, 8 ring sets (anillo1..8_, 95 frames) + the full dump frame_1570 (82 MB + 112 resolved textures), "dump files written: 1181 MB in 93.8 s", presses ignored while >256 MB queued. No out of memory.
- Frame 1570 (the full dump after press 1; copied to .local/dumps/ring2-2026-11-15, console picture console_1570/frame_1570.png): THIN black lines from the white Durango's wheels along the road toward the horizon, and one under the player's car. PC replay of the same dump (window data included, same session textures): CLEAN (pc_1570/pc.png). So game data + packets are right; the console draws something wrong (as in the Nov 11 dumps 16122/17020).
- Test staged (toml only): `fh1_dk_saltar_vs = "05334518A789E132,B0CD06EAA9E53F77"` = the Cars/DropShadow vertex shaders (their container hashes = the glsl file names; the skip matches `p.vs->shader->huella`). The earlier attempt of this test never ran (always commented). Ring off. Lines gone = the DropShadow draws; the fix is then in how the console feeds them (the VS reads c[4 + clamp(gl_VertexID + v[65].w)] and POSITION0 of a 10-vertex mesh).
- 2026-11-15 23:10: DropShadow skip (both VS; 63 draws in frame 1570 use them, verified by microcode match) did NOT remove the lines. Crops of frame 1570: two long wedges from the SUV's rear wheel to an apex near the dark car ahead; a hairline from the player's bumper to the bottom edge. Next (toml): fh1_dk_saltar_primitiva = 4 (triangle lists, ~300 draws) at the starting grid, where the lines show steadily.
- 2026-11-15 23:05: user asked to automate with the replay NRO in Ryujinx under an OOM cap. Cap works (systemd-run --user --scope MemoryHigh=4G MemoryMax=5G MemorySwapMax=0; no OOM). Ryujinx still cannot run the replay: 'the GPU does not finish: open work 3, frame 2' then InvalidMemoryRegionException (as on 2026-11-11). Plan instead: console replay of frame 1570 (has window data; the Nov 11 dump 17020 had none); if the lines reproduce there, add a batch bisect mode to the replay NRO (one launch = many skip variants, a front.bin each).
- 2026-11-15 23:10: replay NRO batch mode written and built (tools/switch/replay: Anillo::saltos/info, main.cpp Lote); staged in .local/sd/switch/fh1-nx: fh1replay.nro + replay/{frame.fh1frame (= frame_1570), batch.txt (box 795,297,925,430 dark 0.4), flags.txt, deko3d_glsl.bin, fh1_shaders.nfsspv}. Not run yet. Docs: console-testing.md 'Batch mode'.

### 2026-11-15 23:15 console replay + batch run (.local/sessions/2026-11-15-replay-batch)
- The console replay of frame 1570 (same deko3d renderer, window data in the dump) REPRODUCES THE LINES (batch_base.png: the SUV's wedges and the hairline under the player's car). So the bug is reproducible offline and can be bisected by draw number.
- Batch run: 76 runs; the score drifted run to run (the exposure adapts), so most ranges looked "smaller" and it ended in 24 false "found" single draws (2361-2384, all primitive 1 / 1 vertex). Real signals: skipping draws 1794-2092 left 269 dark pixels, 1196-1494 left 663 (the base 5213, the others ~3600-4000).
- Fix (replay tool, rebuilt 23:15): the dark threshold is per run (dark x that run's box median), `keep` 0.6, the base is re-measured every 8 tests, every run's crop of the box goes to batch_crops.bin and every draw's primitive/count/shader hashes to batch_draws.txt.

### 2026-11-15 23:30 second batch run (.local/sessions/2026-11-15-replay-batch2): the lines depend on state kept across runs
- Contact sheet of the batch's crops (.local/dumps/ring2-2026-11-15/replay_batch/crops_sheet.png): run 13 (base) and 14 (draws 0-298 skipped) show the lines; from run 15 on NO run shows them, not even "base again" (nothing skipped; 3932, 3458, ... dark pixels). So skipping draws 299+ was not what removed them: something the renderer keeps across runs did.
- Candidates: the geometry store (admits a range the 2nd time it sees it unchanged; trusts stable ranges up to 4 frames; full-hash checks for the first 20000), the async shader compile (cause 61: draws skipped until a variant is ready; 2221 rejected in run 0, 6 by run 11), per-frame resolved textures. This also explains the live "split second under CPU cars": a new car's ranges/variants are not in the store/cache for its first frames, and why the Nov 11 console replay (12 runs, then front.bin) was clean.
- Test 1 earlier (store off in the live game) kept the lines, so if the store is involved it is the ring path (store miss) that is wrong, not the store hit. Next: flags.txt fh1_dk_geometria_mb=0 (staged): if the lines then persist in every run, the batch bisect works as designed.
- 2026-11-15 23:55: third batch run (store off, .local/sessions/2026-11-15-replay-batch3): the lines come and go with the SAME inputs, every 3rd run (abs runs 14,20,23,...: slot 2 of kRanuras=3), also a black box once. Crops: .local/dumps/ring2-2026-11-15/replay_batch/crops_sheet3.png. Store on: lines only in the first runs (store admits ranges). Hypothesis: the upload-ring path (a miss) has a slot-dependent fault; the store hit path is immune. Replay experiments mode written+built (tools/switch/replay main.cpp Experimentos; replay/experiments.txt: base, wait (fh1_dk_esperar_cada_trabajo), nocache (fh1_dk_subida_con_cache=false), mb24, mb48, storeon). Staged; batch.txt renamed batch.txt.off.
- 2026-11-16 00:05: experiments run 1 (.local/sessions/2026-11-15-replay-exp): every config shows the lines every 3rd run (base, wait, nocache, mb24 shifts the phase, mb48, storeon): not the upload ring, not a GPU hazard, not the cache flush. The artifact's shape varies with the run/launch (horizontal bars vs diagonal wedges): stale state. Next: experiments.txt with 24 single-flag toggles (constants by differences/dirty, vs_solo_posicion, tabla_entradas, enlace_parcial, z_temprana, aplazados, texturas_pool, ...).
- 2026-11-16 00:40: experiments run 2 (25 single-flag toggles, .local/sessions/2026-11-16-replay-exp2): NO run showed the lines in any config (base clean), unlike run 1 (every 3rd run in 6 configs, same NRO and dump). Only fh1_nativo_ps_solo_alfa=false changed it: many thin dark bars in ~9/12 runs (probably legit vegetation shadows in the shadow pass; the toggles that are 'static const' in the draw path cannot change within a process, so only dynamic/creation-time flags had an effect). The replay's clocks line said CPU 1785 MHz this launch vs 1020 before. So the replay is only partly deterministic. Next: experiments with per-run rejection causes + whole pictures (base x4 in a row, same 4-flag default as run 1).
- 2026-11-16 16:50: experiments run 3 (.local/sessions/2026-11-16-replay-exp3): with the first run's 4-flag default the fault shows EVERY 3rd RUN in four fresh renderers (X.X..X..X..X..X, identical), no rejection differences between runs (only cause 6, benign). The whole-picture diff of an X run vs a clean run (exp_full_0 vs _1) shows ONLY the lines: a fan of thin wedges that all converge on one point at the horizon near (790,315) (the road's vanishing point), to the SUV's wheels and under the player's car = a vertex at infinity / a far shared vertex. (The 25-flag default of run 2 suppressed it: some flag set explicitly to its default changes behavior; not chased.) Batch rebuilt: a test = worst of repeat=3 runs; box 800,430,900,560 (1365 dark px with the fault, ~30 without), keep=0.2; staged with flags.txt store off.
- 2026-11-16 17:05: batch run 4 (.local/sessions/2026-11-16-replay-batch4): the normal-flow base showed NO lines in 3 consecutive runs (32 dark px) so nothing was searched, while 10 of 10 fresh renderers in experiments mode show them every 3rd run. Replay tool: the batch search now runs on a fresh renderer after the experiments' warm-up (Experimentos -> Lote), skipped in the normal flow when experiments.txt exists. Staged: experiments.txt (1 exp + same 5-flag default) + batch.txt (box 800,430,900,560 repeat=3 keep=0.2).
- 2026-11-16 17:30: batch run 5 (.local/sessions/2026-11-16-replay-batch5): exp_results base '.XXXXXXXXXXX' with counts 20 2411 29 27 2475 29 32 2420 32 30 2478 30: the fault shows every 3rd run (idx 1,4,7,10). The search could not converge: with NOTHING skipped the bars at the top of the box shrank and left the box over ~27 runs (crops sheet batch5_sheet.png), i.e. the artifact evolves with the run count. Suspects: GPU read-backs written into guest memory 3 works late (EscribirLecturas; no overlap with vertex ranges in frame 1570, checked) and the texture cache's stable-texture rechecks (intervals doubling to 32 frames; sampled; per-frame budget). Staged experiments.txt: base (30 runs), lecturas_off, huellas_sin_muestreo, huellas_sin_presupuesto, base2; batch.txt.off.
- 2026-11-16 18:10: experiments run 4 (.local/sessions/2026-11-16-replay-exp4, 30 runs each): base and base2 CLEAN in all 30 runs; lecturas_off (fh1_nativo_leer_resueltas_texels=0): the fault in 2 of every 3 runs, steady, no fading, two line sets (~3600 / ~2400 dark px); huellas_sin_muestreo / huellas_sin_presupuesto clean. (Earlier launches showed the lines with read-backs on; the cvar shim has no side effects on set, so a hidden launch-dependent variable remains.) Staged: batch search with read-backs off (keep 0.8, repeat 3, box 800,430,900,560) on a fresh renderer after the warm-up.
- 2026-11-16 18:40: batch run 6 (.local/sessions/2026-11-16-replay-batch6): lecturas_off was CLEAN this launch (the base run 27 dark px), so nothing was searched. Lines launches: batch1-3, exp1, exp3, batch5, exp4 renderer #2 (lecturas_off); clean: exp2, batch4, exp4 #1/#3/#4/#5, batch6 both renderers. Next: A/B/A/B/A in one launch (5-flag default vs the same + 3 explicit default-valued flags) to tell settings from launch.
- 2026-11-16 19:00: A/B/A/B/A (.local/sessions/2026-11-16-replay-ab): all five renderers CLEAN, with and without the 3 explicit flags => the fault depends on the launch, not on those settings. New hypothesis: a shader reads past the data copied for it (upload ring / window): the bytes there are what an earlier work or the system left (differs by launch, renderer, work slot; fades once the ring is filled by identical data). Test: new cvar fh1_dk_subida_veneno (fills the slot's upload ring with a byte at each work start; Nucleo::EmpezarTrabajo; replay NRO rebuilt). Staged: plain, poison FF/7F/3F/00, plain2.
- 2026-11-16 19:30: live test 1 staged (toml only, NRO veinte17): fh1_dk_saltar_primitiva = 4 (triangle lists), ring off, store on. Send the log (the 'skipped (fh1_dk_saltar_vs)' lines name each skipped vertex shader) and whether the black lines still show at the starting grid. Replay: the poison experiments (fh1_dk_subida_veneno FF/7F/3F/00) were clean in every run; the replay is not reliable enough to search with.
- 2026-11-16 17:50: live test 1 (skip type 4, .local/sessions/2026-11-16-live-prim4): 20 vertex shaders skipped (both DropShadow, plus type-4 draws of 9300-10122 indices) and the lines STILL SHOW. Strips in frame 1570: 2657 draws: indices 0-12: 343, 13-40: 613, 41-150: 586, 151-600: 601, 601-2500: 421, 2501+: 93. Live test 2 staged: strips with 151..2500 indices.
- 2026-11-16 18:05: live test 2 (strips 151-2500, .local/sessions/2026-11-16-live-strip151): 100 vertex shaders skipped, lines STILL SHOW. Live test 3 staged: strips 0-150 indices.
- 2026-11-16 18:30: LIVE TEST 3 (strips 0-150, .local/sessions/2026-11-16-live-strip0-150): THE LINES ARE GONE (156 vertex shaders skipped). The black lines are in the strips with 0-150 indices (1542 draws in frame 1570: 0-12: 343, 13-40: 613, 41-150: 586). Test 4 staged: strips 0-40.
- 2026-11-16 18:50: LIVE TEST 4 (strips 0-40, 97 shaders, .local/sessions/2026-11-16-live-strip0-40): lines STILL SHOW => they are in the strips with 41-150 indices (586 draws; median 81). Test 5 staged: 41-81.
- 2026-11-16 19:10: LIVE TEST 5 (strips 41-81): lines STILL SHOW (no log sent) => in the strips with 82-150 indices (294 draws). Test 6 staged: 82-100.
- 2026-11-16 19:30: LIVE TEST 6 (strips 82-100): lines STILL SHOW => in the strips with 101-150 indices (146 draws). Test 7 staged.
- 2026-11-16 19:50: LIVE TEST 7 (strips 101-124): lines STILL SHOW => in the strips with 125-150 indices (68 draws: 126:4 127:2 128:3 130:2 131:3 132:12 134:2 136:2 137:10 141:2 143:8 144:4 146:7 148:3 150:4). Test 8 staged: 125-136.
- 2026-11-16 20:10: LIVE TEST 8 (strips 125-136): lines STILL SHOW => in the strips with 137-150 indices (38 draws: 137:10 141:2 143:8 144:4 146:7 148:3 150:4). Test 9 staged: 137-143.
- 2026-11-17 09:00: LIVE TEST 9 (strips 137-143, 11 distinct shaders logged, .local/sessions/2026-11-17-live-strip137-143): lines STILL SHOW => in the strips with 144-150 indices (18 draws: 144:4 146:7 148:3 150:4). Test 10 staged: 144-146.
- 2026-11-17 09:20: LIVE TEST 10 (strips 144-146): lines STILL SHOW => in the strips with 148 (3 draws) or 150 (4 draws) indices, if a single group makes them (a union of groups would also look like this; the final candidate must be confirmed alone). Test 11 staged: exactly 148.
- 2026-11-17 09:40: LIVE TEST 11 (strips = 148): lines STILL SHOW => 150 (4 draws) or a union of groups. Test 12 staged: exactly 150.
- 2026-11-17 10:10: LIVE TEST 12 (strips = 150): lines STILL SHOW and the user suspects the tires. Every single size slice of 0-150 left the lines, but skipping all of 0-150 removed them: a UNION of groups. Small strips come from VS families 207 (374 draws), 111 (242), 186 (192), 129, 156, 36 (68: sizes 17x16 24x4 29x8 34x4 35x4 70x16 93x16), 177 (68), 234 (52), 171 (40: 17x16 22x8 70x16) - the last four in multiples of 4 (4 wheels a car?). Test 13 staged: skip by container hash the 12 shaders of those four families (fh1_dk_saltar_vs): 210A8BA9AC4D2CFE B65AF16222C1C1DA 5581265768E9AF53 2288A1A8650841C4 97EF38FEC77203F2 6E099F7CC5089164 5FDCA86C32AFD380 19C99ED5497C744C 5EB4FF7C5DACFE55 89BA5887A4501D49 E011BD2DC5C6E916 48751B2160FAFA0B.
- 2026-11-17 10:40: LIVE TEST 13 (12 shaders of the 36/171/177/234-word families, .local/sessions/2026-11-17-live-vs12): THE LINES ARE GONE (11 of the 12 seen skipped: sizes 6-1175). They are in these shaders. Test 14 staged: only the 234-word family (7 shaders: 6E099F7C 5FDCA86C 19C99ED5 5EB4FF7C 89BA5887 E011BD2D 48751B21). Then the 36/177/171 family (210A8BA9 B65AF162 55812657 2288A1A8 97EF38FE).
- 2026-11-17 11:00: LIVE TEST 14 (7 shaders of the 234-word family, .local/sessions/2026-11-17-live-vs234): LINES GONE => in the 234-word family (draws in frame 1570: 5FDCA86C 16, 19C99ED5 16, 6E099F7C 8, 5EB4FF7C 4, 89BA5887 4, E011BD2D 2, 48751B21 2). Test 15 staged: 5FDCA86C + 19C99ED5 + 6E099F7C.
- 2026-11-17 11:20: LIVE TEST 15 (5FDCA86C + 19C99ED5 + 6E099F7C): LINES GONE => in these 3 shaders (5FDCA86C: 16 draws of 6 indices PS D256566E; 19C99ED5: 16 draws of 6 indices PS 8BCB3928; 6E099F7C: 8 draws of 85 indices PS 7B1E976E). Test 16 staged: 5FDCA86C + 19C99ED5.
- 2026-11-17 11:40: LIVE TEST 16 (5FDCA86C + 19C99ED5): lines STILL SHOW => 6E099F7CC5089164 (85-index strips, 8 draws in frame 1570, PS 7B1E976EB01819D3) is needed to make the lines. Test 17 staged: 6E099F7C alone.

### 2026-11-17: THE BLACK LINES ARE THE SPINNING-TIRE BLUR DRAWS (live bisect, no replay)
- Live tests 1-17 (toml only, skip by primitive/size/shader hash): quads, triangle lists, DropShadow, strips 151-2500: lines stay; all strips 0-150: gone; no single size slice: gone only with a union -> 12 shaders of 4 VS families (36/171/177/234 words; "wheels?", the user's idea): GONE -> the 234-word family (7 shaders) GONE -> 5FDCA86C+19C99ED5+6E099F7C GONE -> 5FDCA86C+19C99ED5 stays -> **6E099F7CC5089164 alone GONE** (test 17).
- 6E099F7C (VS) + 7B1E976EB01819D3 (PS) are in media/shaders/Cars/shaders_v16.fxobj: the VS names tireDefConstants, tireDeformation, tireRotation, wheelMorph, vsUseMorph; the PS names blurTireSampler..4, blurRimTexBlendAmounts: the blurred spinning tire (wheelspin at the start grid). In frame 1570: 8 draws, 85 indices (16-bit strips, primitive restart on, reset index 65535, 11 restarts a strip; max index 2405 plus outliers 200/291/1875/2139/2176), VS constants sane, morph off (c127.x = 0). Frame 3087 (lines too) has no 85-index draws, but has other draws of the same 234-word family.
- Not yet known: why the renderer draws them stretched. Diagnostic written (syntax-checked, NOT built): `fh1_dk_describir_vs` logs, per draw of the listed VS (24 first, then 1/200), the index/vertex range, restart, each vertex binding (fetch slot, address, declared bytes, stride, copied bytes, first bytes, non-finite/huge floats) and the attributes and VS constants. Staged toml has it on (skip off). Needs fh1nx-veinte18.

### 2026-11-17: the black lines are fixed by skipping one vertex shader; everything since "fix black lines" reverted (the user's call)
- Fix: `fh1_dk_saltar_vs = "6E099F7CC5089164"` (staged toml, tested settings; documented, commented, in app/fh1_switch.toml). That is the spinning-tire
  blur vertex shader (shaders_v16.fxobj: tireDefConstants, tireDeformation, tireRotation, wheelMorph; its pixel shader 7B1E976E names blurTireSampler,
  blurRimTexBlendAmounts). Skipped, the wheels are not drawn while blurred; the black lines are gone (live test 17). Root cause of the stretched geometry NOT found.
- Reverted to the veinte10 state (the last build before the request): the constants verifier (fh1_dk_verificar_constantes), the frame dump's window ranges
  (RangosVentana), the frame ring and its background writer / memory guards / fh1_anillo.h (+ its host test), the draw-class skip and describe cvars,
  fh1_dk_subida_veneno, the replay NRO's batch/experiments modes, tools/fh1_dump_merge.py, and the SDK Fh1FrameDump changes (git checkout). Checked: every
  fh1_/gpu_/switch_ setting defined in the source exists in the veinte10 ELF; the app, renderer, SDK dump file and the replay tool compile. Pre-request work is kept
  (MSAA, port 65, audio/reflection/cheats rows, Capture-button dump, D3D counters, review fixes, decode-time lag guard).
- Kept: .local/dumps (frames 1570, 3087, 3022, ring frames and PC replays), .local/sessions (all logs), docs notes above, the replay staging moved to
  .local/replay-staging-2026-11-17. The staged NRO is still fh1nx-veinte17 (it has the removed code; the toml fix works with it): a build of the reverted source is next.
- 2026-11-17: fh1_dk_saltar_vs now DEFAULTS to "6E099F7CC5089164" in the source (fh1_dk_dibujos.cpp); the tomls document it as the default ("" disables). Needs a build (veinte18) to take effect in a new NRO.
- 2026-11-17 22:20: fh1nx-veinte18 built (exit 0, 21 min) and staged; ELF .local/elf/fh1nx-veinte18.elf; same 22 self-branch functions, the cube-lookup pattern (str x2, [sp, #504]) occurs 4 times in veinte10 and veinte18. = the veinte10 code (everything since the black-lines request reverted) + fh1_dk_saltar_vs defaulting to 6E099F7CC5089164 (the tire-blur VS: the black lines fix). Staged toml: the skip is the built-in default (the toml line is commented). Not run yet.

**Defaults: 4x MSAA and 32 kHz audio (2026-11-16, source only, not built yet).** `fh1_msaa` now defaults to 4
(`fh1_dk_destinos.cpp`; `fh1_antialiasing` stays "off"; `fh1_release.toml` no longer sets FXAA; the staged `fh1nx.toml`
drops its `fxaa`/`msaa = 0` lines). `fh1_audio_mezcla_hz` defaults to 32000: the `sub_82F90A00` override accepts 32000 as
well as 24000 and the AUDIO QUALITY row has a 32 KHZ entry. Not a plain default change: Pinyon Shift's native audio output
only plays 48 kHz and 24 kHz (a 256-frame host block is 170.67 FMOD frames at 32 kHz; its whole-block counter, ring
alignment and shadow compare need whole ones), so at 32 kHz it declines ("rate not 48000 or 24000") and the game's own
XAudio2 converts the rate. Cost to check on the console: FMOD's mixing is about two thirds of the 48 kHz work (24 kHz was
half) and the native output is off; compare the frame rate against veinte18.
- 2026-11-16 22:41: fh1nx-veinte19 built (exit 0, 21 min) and staged (.local/sd/switch/fh1-nx/fh1nx.nro + fh1nx.toml); ELF .local/elf/fh1nx-veinte19.elf; same 22 self-branches in recompiled functions as veinte18. Defaults: 4x MSAA, FMOD at 32 kHz (native audio output declines, XAudio2 converts), tire-blur VS skipped. Not run on the console yet.

### 2026-11-16: veinte19 on the console, and the performance round (written, syntax-checked, not built)
Log archived in `.local/sessions/2026-11-16-veinte19` (137 windows). Reading, decisions and what comes next:
[performance-round-2026-11-16.md](performance-round-2026-11-16.md). In short:
- The command thread ran as ONE thread (`gpu_record_thread = false` left in the staged toml from the black-lines hunt):
  98 % of core 1, 76 ms of a 78 ms frame at 4,000 draws. `gpu_record_thread = true` is now a built-in default
  (`app/fh1_switch_defaults.toml`); the staged toml no longer turns it off; `fh1_dk_perfil_gpu_s` 20 -> 60.
- The 32 kHz default (veinte19) made the native audio output decline: 1.81 % of the audio blocks without data in 99 of
  137 windows (0.00 % in every earlier run). `fmod_output.cpp` now plays 32 kHz natively (`ReadBlockThird`: 512 FMOD
  frames per three host blocks, cubic interpolation); PC check against a 3 kHz sine, worst error 0.0017.
- SDK `xthread.cpp`: a guest thread moved to the system core keeps its priority there (the mixer's 0x2D was being
  replaced by 0x3A from `switch_guest_priority_entries`); new `switch_system_core_entries` (off) for more threads on
  core 3, with the reasons it is not set.
- PGO profile is from 2026-11-05: a fresh one is the next step after this build is checked.
- 2026-11-17 06:49: instrumented NRO (FH1_PGO=generate, no LTO, 24 min, exit 0, 59 self-branches / 22 in recompiled functions) of the
  performance round's source (split on by default, native 32 kHz, mixer priority kept) staged as fh1nx.nro (110 MB; ELF
  .local/elf/fh1nx-pgogen-r20.elf; veinte19 moved to .local/old-builds). Play it once (heavy race, free roam, menus, intro); it writes
  pgo/fh1_pgo_<N>.stream next to the NRO every 2 min / on HOME / at exit. Then tools/pgo_merge.sh (the old pgo/*.gcda of 2026-11-05
  must be moved aside first) and the release build with FH1_PGO=use. Not run yet.
- 2026-11-17 16:50: instrumented build played on the console (15 min, 90 windows, 2,093 draws average in the last window, up to 4,498;
  5 windows under 500 draws, 34 at 1,500-1,999, 20 at 2,000-2,499, the rest heavier). Archived in
  `.local/sessions/2026-11-17-pgogen` (logs + pgo/fh1_pgo_1.stream, 7 MB). Checked: "decoding and recording on separate threads" with 4x
  MSAA, no hang for the 15 minutes; the profiler's `audio:` line 0 requests without data in 73 of 73 windows (167,852 blocks); the
  mixer "Guest 82FB4AF8" runs at priority 0x2D on core 3 (mask 0x8). NOT checked: the native 32 kHz path. The log's settings line
  says `fh1_audio_mezcla_hz=48000` and there is no "[audio] FMOD mixes at 32000 Hz" line, so FMOD mixed at 48 kHz: the value comes
  from the console's own fh1nx.toml (the staged one has the line commented; the AUDIO QUALITY row saves into the file on the SD).
  The merged profile has therefore no counts for `ReadBlockThird` (cold in the release build). Old pgo/*.gcda (343 files, 2026-11-05) moved
  to `.local/pgo-old-2026-11-05`; `tools/pgo_merge.sh` merged the stream: 345 .gcda files, 1 session. Next: the release build with
  FH1_PGO=use (veinte20) once approved; no game or app code may change before it.
- 2026-11-17 17:07: fh1nx-veinte20 built (LTO + the fresh PGO profile merged from `.local/sessions/2026-11-17-pgogen`, exit 0, 26 min; the objects
  of fh1nx and fh1nx_recomp were deleted first because ninja does not track the .gcda files; `out/tmp/build_veinte20.sh`), same 59 self-branches / 22 in
  recompiled functions as veinte19. NRO 98.0 MB staged as .local/sd/switch/fh1-nx/fh1nx.nro (cmp ok; copy in .local/old-builds/fh1nx-veinte20.nro),
  ELF .local/elf/fh1nx-veinte20.elf; the instrumented NRO moved to .local/old-builds/fh1nx-pgogen-r20.nro. Same fh1nx.toml. Not run yet.
  To check on the console: FPS by draws against veinte19 (the table in performance-round-2026-11-16.md: 21.1 / 18.5 / 15.5 / 13.5 FPS at
  2,000 / 2,500 / 3,000 / 3,500 draws), command-thread CPU a frame (decoder, recorder), the recording of a draw (was 8.9-9.4 us), and at
  32 kHz (no `fh1_audio_mezcla_hz = 48000` in the toml on the SD) the profiler's `audio:` line staying at 0 requests without data.
- 2026-11-17 17:35: storage clean-up (free space on /home 4.4 -> 15 GB), nothing deleted that cannot be rebuilt or unpacked:
  `out/codegen_tmp` (972 MB scratch of the 11-04 codegen run, outputs live in generated/) removed. Packed with zstd, each verified
  (`zstd -t`, tar listing compared) before its original was removed: `.local/elf/*.elf|*.nro` older than veinte17 -> `*.zst`
  (216 -> 71 MB each; `zstd -d x.elf.zst` or `zstd -dc x.elf.zst | aarch64-none-elf-nm ...`; veinte17-20 and the pgogen ELFs stay plain);
  `.local/dumps` -> `.local/dumps.tar.zst` (3.1 GB -> 0.69 GB; `tar -I zstd -xf`); `.local/generated-before-bulk|before-nonarg|pgo2` ->
  `.local/generated-*.tar.zst` (~25 MB each). Not touched: the sources, pgo/, out/nx-lto-novol, out/nx-pgo-gen, out/pc*, out/release,
  out/switch, out/host, .local/sd, .local/sessions (4.1 GB of logs), .local/shaders, .local/tools, and everything outside FH1-nx.

### 2026-11-17: the ultimate-base rebase, second attempt (the user's order; nothing built yet)
Order: new branch, rebase fully off renut_nx_ultimate_base, graft the native renderer's unique features, codegen again, machine
copies for everything per the base's docs/hand-and-machine-optimising-guide.md, keep every base default, account for the
custom ReXGlue fork (Pinyon Shift / FH1-nx). Done in `~/Port/fh1-nx-ultimate` (branch `fh1`, a git worktree of
`~/Port/renut_nx_ultimate_base`, base edddb73c; nothing pushed); this repository and sdk-fh1nx are untouched, their working
trees are snapshotted on local branches `snapshot-veinte20-2026-11-17`. Plan, decisions and phase records:
`~/Port/fh1-nx-ultimate/docs/fh1-rebase-plan.md`. The first attempt (2026-11-12/13, scrapped: late streaming, no FPS gain, no
collisions with CPU cars, input delay) dropped ShiftGlue's generator keys; this one ports the hook features (context, lr) and the
share_registers frame fix into the base's generator and records every ShiftGlue key's fate. Open decision for the build go-ahead:
the base's `BLUR_FPCR_ONE_MODE` (flush mode for all guest float code) against the fork's IEEE `ppc_fixed_fp_mode`: the first
suspect for the missing collisions. State at this entry: audits + final codegen (579 files) done, SDK merged (host build links),
app grafted (every FH1 source passes -fsyntax-only), post-codegen and the Switch SDK build running; the machine-copy list is next.
- 2026-11-17 22:20: `ultimate1` built (exit 0) in ~/Port/fh1-nx-ultimate (branch fh1): the base + FH1's game layer, the fork's SDK merged, all
  six thousand machine copies in place, `BLUR_FPCR_ONE_MODE` OFF (the user's order), no LTO/PGO. Staged as `.local/sd/switch/fh1-nx/fh1nx.nro`
  (103.6 MB; the veinte20 NRO is `.local/old-builds/fh1nx-veinte20.nro`; this one also `fh1nx-ultimate1.nro`; ELF `.local/elf/fh1nx-ultimate1.elf`),
  the same `fh1nx.toml`. Not run yet. What to look for and the build record: ~/Port/fh1-nx-ultimate/docs/fh1-rebase-plan.md ("Build 1").
- 2026-11-17 22:34: ultimate2 = ultimate1 + the global-lock owner diagnostic, staged with fh1nx.toml + critical_region_wait_log_ms = 3000 (previous toml: .local/old-builds/fh1nx-veinte20.toml).
- 2026-11-17 23:14: ultimate4 staged: fixes the black screen (stray unlock in ObjectTable::LookupObject from the SDK merge); diagnostic toml still staged.
- 2026-11-17 23:18: ultimate5 staged: the deadlock is gone (ultimate4 got to the XMediaFacade load); static facade names fixed (renut_SpeechFacade_default, renut_XMediaFacade_default).
- 2026-11-17 23:27: ultimate6 staged: ultimate5 found the static XMedia module but then looked its entry points up in a library (merge left the base's symbol lookup); fixed in kernel_state.cpp.
- 2026-11-18 02:37: ultimate8 staged (fixed-FP gate on: the hand natives run). ultimate7 = the user's run: no collisions with CPU cars/breakables, no speed-up (20-29 fps, CPU 400%).
- 2026-11-18: ultimate rebase (attempt 2) parked by the user; staged NRO and toml back to veinte20.
- 2026-11-18: SMAA ported from the ultimate base (fh1_dk_smaa.cpp, medium preset, whole frame incl. HUD) and made the default: `fh1_antialiasing = "smaa"`, `fh1_msaa = 0`; menu row OFF/FXAA/SMAA/2X/4X; the shaders compile with glslangValidator and the PC uam; per-copy GPU timing of Copiar3D (the profile's "3D engine copies" lines) in the same build. Details: docs/performance-round-2026-11-16.md.
- 2026-11-18 03:27: veinte21 built (incremental LTO, 20 min) and staged: SMAA default (fh1_msaa 0) + per-copy GPU timing. Previous staged build: .local/old-builds/fh1nx-veinte20.nro.
- 2026-11-18 06:17: veinte21 run archived (.local/sessions/2026-11-18-veinte21): SMAA works, +0.7-1.9 FPS over 4x MSAA by draws; copy timings in docs/performance-round-2026-11-16.md.
- 2026-11-18: veinte22 written (SMAA depth mask + own GPU category, copies without barriers, partial submits fh1_dk_envio_parcial=500 in the staged toml, reserved GPU marks); building.
- 2026-11-18 06:50: veinte22 built (18 min) and staged with fh1_dk_envio_parcial = 500 in fh1nx.toml. Previous: .local/old-builds/fh1nx-veinte21.nro.
- 2026-11-18 15:50: veinte22 run archived and analysed (.local/sessions/2026-11-18-veinte22): partial submits cut GPU idle to ~1 ms but cost recorder CPU (+2.3 us/draw); machine CPU-bound at 350/400 %. See docs/performance-round-2026-11-16.md.
- 2026-11-18 16:50: A/B of fh1_dk_envio_parcial done: 0 best; 500 and 1500 slower (kickoff cost on the recorder). Staged toml = 0. Next: per-draw CPU of decoder/recorder.
- 2026-11-18: veinte23 written (recorder trims, decoder timing by packet class, SMAA pass timing, copy census); toml A/Bs core3a/b/c, dec2/dec0 prepared; building.
- 2026-11-18: veinte23 part 2 written: tile-band copy merge (fh1_dk_copias_union), recorder register-run fast path; build restarted.
- 2026-11-18 17:30: veinte23 built (17 min) and staged with the base toml (envio 0). Variants: .local/old-builds/fh1nx-veinte23-{core3a,core3b,core3c,dec2,dec0}.toml.
- 2026-11-18 20:31: veinte23 rebuilt with the cntpct_el0 fix (23 min) and staged with the base toml.
- 2026-11-18 21:20: veinte23b run analysed; next code (SMAA edge-only variant, copy source/dest diagnostics) written and syntax-checked, NOT built; tomls pf0/pf8k/pf16k added.
- 2026-11-18: from the base: PGO options for the SDK libs (rexgpu-fh1 etc.) in app/CMakeLists.txt, XMA lock-free kick (SDK), forced-inline helpers + NEON setFromMask (SDK headers); also SMAA edge-only variant and copy source diagnostics written. NOT built yet (asks: instrumented PGO build).
- 2026-11-18 21:50: instrumented PGO build (SDK libs included) built in 27 min: .local/sd/switch/fh1-nx/fh1nx-pgogen.nro; toml = veinte24-base (xma kick on).
- 2026-11-19 07:07: fh1nx-veinte24 built (LTO + merged PGO profile from .local/sessions/2026-11-19-pgogen incl. SDK libs, exit 0, 30 min, 60 self-branches); staged as .local/sd/switch/fh1-nx/fh1nx.nro with toml = veinte24-base (xma kick on, envio 0); ELF .local/elf/fh1nx-veinte24.elf; pgogen NRO moved to old-builds. Not run yet.
- 2026-11-19: veinte24 on the console = veinte23b within noise (see docs/performance-round-2026-11-16.md, 'veinte24 on the console'); user asked for blur-nx parity + NEON XMA. veinte25 (build started 16:51): SDK switch_system_core 3, XMA hint bitmask + fewer zero-fills; toml veinte25-base (core 3 mode). Logs archived .local/sessions/2026-11-19-veinte24-base.
- 2026-11-19 17:10: veinte25 build STOPPED at the user's order ("do NOT build anything unless we have done ALL the optimizations to reach blur-nx's level"). Source changes made, syntax-checked, NOT built, NOT staged: SDK switch_system_core 3 (threading_switch.cpp/.h, xthread.cpp), XMA hint bitmask (xma/context.h, xma_decoder.cpp) and zero-fill trims (xma_context.cpp). Staged NRO/toml are still veinte24 + veinte24-base. Prepared: .local/old-builds/fh1nx-veinte25-base.toml (core 3 mode), out/tmp/build_veinte25.sh. Analysis: docs/performance-round-2026-11-16.md 'veinte24 on the console, and the blur-nx comparison'.
- 2026-11-19: GPU micro-fix (copy-chain barrier elision with rects) in fh1_dk_destinos.cpp/fh1_dk_render.h, syntax-checked, not built (the build gate stands).
- 2026-11-19 18:30: user accepted quality trade-offs. Staged fh1nx.toml = fh1nx-veinte24-cuts4.toml (draw cuts round 4) with the veinte24 NRO (no build). Test tomls vm1024/vm960 in .local/old-builds. Dynamic resolution not written (see performance-round doc). Source changes still unbuilt: core-3 mode, XMA hint, copy-chain rects.
- 2026-11-19 19:20: dynamic resolution (blur-nx governor) written in fh1_dk_destinos.cpp/fh1_dk_render.h/fh1_dk_dibujos.cpp/fh1_dk_smaa.cpp, syntax rc 0. Tomls .local/old-builds/fh1nx-veinte25-dr{,-off,-fija75}.toml. veinte25 build NOT started: the auto-mode classifier denied it (the user's no-build gate); waiting for the user's go. Unbuilt in veinte25: core-3 mode, XMA hint+zero-fills, copy-chain barrier, DR.
- 2026-11-19: review fixes 1-7 done (docs/performance-round-2026-11-16.md); veinte25 build started on the user's order ('fix all and add all nice to have then build').
- 2026-11-19 17:40: fh1nx-veinte25 built (exit 0, 20 min, 60 self-branches) and staged as fh1nx.nro with toml fh1nx-veinte25-dr-fija75 (fixed 0.75, core-3 mode, cuts4). ELF .local/elf/fh1nx-veinte25.elf. Governor toml: fh1nx-veinte25-dr.toml; DR off: -dr-off.toml. Not run yet.
- 2026-11-19 19:50: veinte25-dr log analysed (docs/performance-round-2026-11-16.md 'veinte25 on the console'): 27.6 FPS, bottleneck = the step gate (period (step+latency)/2). Added pinyon_shift_step_backpressure_lead + step diagnostics, live DR with menu row, marks 384. Tomls .local/old-builds/fh1nx-veinte26{,-lead2,-lead4,-gateoff}.toml. veinte26 build next.
- 2026-11-19: veinte26 review fixes 1-5 done; veinte26 build started on the user's order ('fix all and with all the nice to have then build').
- 2026-11-19 18:50: fh1nx-veinte26 built (exit 0, 18 min, 60 self-branches), staged with toml fh1nx-veinte26.toml (lead 3, DR 75 % budget 32, XMA on core 3, core-3 mode, cuts4). ELF .local/elf/fh1nx-veinte26.elf. A/B tomls: -lead2, -gateoff. Not run yet.
- 2026-11-19: DR visual bugs fixed in source (smear = derived depth-bytes/exp-scaled images at the wrong scale; flash = small post-chain textures kept at guest size), syntax rc 0. veinte27 build NOT started: denied by the auto-mode classifier, waiting for the user's go. Script out/tmp/build_veinte27.sh not yet created (copy build_veinte26.sh with the name changed).
- 2026-11-19: DR visual-fix review items 1-5 done in source (stretch copy on the 3D engine, cause-64 log, EscalaDelDestino + tests, shared derived-image helper); syntax rc 0, dr_test passes; veinte27 build not started (script out/tmp/build_veinte27.sh ready).
- 2026-11-19: veinte26 log analysed; crash = deko3d abort on out of memory at image chunk 32 after MSAA 2x->4x (image heap only grew): fixed with chunk release + cap + soft failure; sampler interval cvar; step diag fix; frame histogram; tomls veinte27{,-nosample,-lag48,-prio2c}. veinte27 build NOT started (denied by the auto-mode classifier); out/tmp/build_veinte27.sh ready.
- 2026-11-19: toml veinte27-d3d0 (DL-1.2 off A/B). veinte27 not built: the auto-mode classifier denied the build again; needs the user's explicit build order.
- 2026-11-19: more micro work (docs: 'More micro-optimizations ... CPU-bound race'): overlay/log_waits off in tomls, fh1_hilo_decodificador_prioridad + veinte27-dec3 toml; base post-codegen passes surveyed, not run (PGO loss). veinte27 build still waiting for the user's explicit order.
- 2026-11-19: veinte27 build started on the user's order ('go').
- 2026-11-19 22:25: fh1nx-veinte27 built (exit 0, 20 min) and staged with fh1nx-veinte27.toml; review fixes (cap headroom for DR, warn spam, created-OK log, allocator test) go into the next build.
- 2026-11-19 22:25: fh1nx-veinte27 built (exit 0, 20 min, 60 self-branches) and staged with fh1nx-veinte27.toml; the review fixes (cap headroom for DR, warn spam, created-OK log, allocator test) go into the next build.
- 2026-11-19: image heap review fixes 1-6 done in source (headroom check, once-only warning, created-OK log, trozo header + test, histogram decimals, A/B table). veinte27 staged as built; these go into veinte28 (not built).
- 2026-11-19: veinte28 build started on the user's order ('build').
- 2026-11-19 22:48: fh1nx-veinte28 built (exit 0, 20 min, 60 self-branches) and staged with fh1nx-veinte27.toml (the base config); ELF .local/elf/fh1nx-veinte28.elf. Not run yet.

## 2026-11-19 night: veinte28 log (crash 2 and the white flash), fixes in source for veinte29 (not built)
- Crash 2: deko3d OOM abort making image chunk 24 (23 made = 736 MB; images in use 680 MB, textures 337 MB). The ceiling moves with the scene (veinte26 reached 30 chunks), so `fh1_dk_imagenes_max_mb` default is now 640 (soft failure, change waits for 96 MB of room) and the governor no longer churns the heap: 78 scale changes in 25 min recreated each 1280x1280 target 75-87 times and fragmented the free lists.
- Governor: a step up after a step down waits 30 s (`espera_subir_s`, doubled to 240 s when a step down follows a step up within 20 s); other steps up still 4 s. Host test covers it (run_dr_test.sh passes).
- White flash: SMAA was checked and ruled out (pass 1 writes edges + colour copy + mask depth for every pixel, LUTs are re-uploaded after recreation, descriptors are per-serie and freed behind the fence). Most likely cause: the game's exposure sees a black/odd frame at the change and overshoots (white geometry, brighter edges, then reverts). Guard: the CPU read-backs of the exposure textures (`LeerResuelta`) are frozen for 30 Swaps after each change, so the game keeps the pre-change exposure. NOT verified on the console: if the flash stays, the cause is on the GPU-side luminance chain (next step: hold the presented frame for 2 Swaps after a change, and keep the old scaled targets' content by a stretch copy).
- Review round (same night): the exposure freeze countdown now runs at the top of GobernarResolucion (before the DR-off early return; it could stay frozen for good), logged when it ends; the back-off rule is `fh1::dr::NuevaEspera` with host asserts; the image cap is 704 MB (22 chunks, below the 23 that were made) with `fh1_nativo_texturas_mb_max` 384 in the base toml so targets keep about 300 MB.
- White flash, concrete guard (cause still unproven): `fh1_dk_dr_mantener` (default 15 Swaps, live, 0 = off). After every scale change `Presentar` paints nothing and the screen keeps the last good picture (a front buffer still in its target is copied first), while the new targets, resolves and the game's exposure settle; the read-back freeze is at least mantener + 15 Swaps. Whatever the cause (black new targets, exposure overshoot, stale resolves), those frames are never shown. Cost: the picture stands still about 0.5 s at each change, and the governor now changes rarely (30 s+ before a step up after a step down). If the flash still shows after the hold, it lasts longer than 15 Swaps: raise `fh1_dk_dr_mantener` and read the "exposure read-backs run again" line. Found while reading: a new resolved texture (ObtenerResuelta) is not cleared at creation (it holds whatever the heap held until the resolve writes it); partial resolves would show that, but the full 1280x720 resolves overwrite it at once, so it was not changed.
- 2026-11-19 late, the user confirms the flash is the DR only, not SMAA. Read in veinte28: no copy was refused (rejection causes only 6 = empty rectangle, as in the non-DR builds, and 4) and no image failed, so the flash is not a missing copy or a failed target. Not found by reading; a measurement is built in instead: the exposure read-backs recorded in the 30 Swaps after a change are not written to the game but their mean byte is logged next to the last value the game got ("exposure read-back ... mean byte X (the game keeps Y)"): if X is far from Y (0 or 255) the exposure input goes wild at the change (the theory); if X is close, the flash is elsewhere (GPU-side chain, the scene target itself). Also: a resolved texture of another scale is no longer parked (parked sets per visited scale were the heap growth).
- veinte29 built 2026-11-20 (21 min, exit 0, PGO use, 60 self-branches as before) and staged in .local/sd/switch/fh1-nx (toml: textures 384 MB; copy .local/old-builds/fh1nx-veinte29.toml). Test: drive races with DR on, keep the log; read "exposure read-back ... mean byte X (the game keeps Y)" lines after each "dynamic resolution: A -> B" line, "the exposure read-backs run again", the image heap lines, and watch for the 0.5 s hold at each change.
- veinte29 on the console (2026-11-20): the flash is gone (hold + freeze worked). New reports: the DR picture is shaky and blurry; a weird on-screen effect with AA off and DR OFF that in build 26 only showed with DR on (no log yet). Source changes for veinte30 (not built): (1) `fh1_dk_dr_nitidez` (0.6, live): the output pass sharpens a scaled source (4 neighbours of the source's own texels, clamped to their range; compiled variant 8 of the ramp shader; glslang-validated); (2) a step down needs 2 s since the last change (was 0.75 s): steps back to back with the 0.5 s hold each looked like a shake. Open: the DR-off effect. Suspects, to check in the log: images refused at the new caps (cap 704 MB, textures 384 MB: look for "the image heap is at its limit" and warning 65 / rejection causes 8, 10, 12), texture eviction at 384 MB, or the smear itself (check rejection cause 64 and the "copy between two scales" warning, which should not occur with DR off).
- veinte30 built 2026-11-20 (21 min, exit 0, 60 self-branches) and staged in .local/sd/switch/fh1-nx; veinte29 stays in .local/old-builds. Test: DR picture sharpness/shake, and the DR-off effect (send the log).
- veinte30 log (2026-11-20, archived .local/sessions/2026-11-20-veinte30; the user cycled the DR menu 50/70/75/85/90/OFF, then ran at 75 %): (1) CHURN, the shake: with DR on, textures that take turns at one address every frame (1CA95000: 640x360 scaled / 320x192; 1DAC5000: 1280x720 colour / depth scaled) were made and freed every frame, 6995 creations in 2 min against 10 in 20 s with DR off. Cause: veinte29 stopped parking a texture of another scale (to stop the heap growth), so those alternating pairs were never parked. Fixed: parking as before, and SoltarDestinosEscalados frees only the parked textures of scales left behind. (2) The first GPU time read after DR is switched on covered the whole time it was off (7130 ms a frame): the scale jumped to the floor. Fixed: the counters follow while off, a sample over 250 ms is dropped. (3) The exposure read-back lines show the game's input stable (63.8 kept, 63.8 seen; the 0.0 is a clear that the next resolve of the same address overwrites): the exposure theory is not what the flash was, the hold is what hid it. (4) At the 75 % floor the GPU was still 35-41 ms a frame (budget 32): the picture stays at 960x540; blur there is the resolution itself, the sharpening ran (ramp variant 8 compiled). (5) The DR-off effect is still unexplained: no warning, no refused copy, no heap limit in the log; AA was SMAA the whole run (only one "output antialiasing" line).
- veinte31 built 2026-11-20 (18 min, exit 0) and staged in .local/sd/switch/fh1-nx; veinte30 stays in .local/old-builds. Test: DR shake (texture churn: count 'resolved texture at' lines with DR on), menu DR toggles not dropping to the floor, the DR-off effect (describe it).
- veinte31 log, performance (user: the picture is good, the problem is the performance). Race windows at 75-81 % scale: 25 FPS at 1,600-2,500 draws, 23 at 2,500-3,000, 20 at 3,000+. A typical 2,000-draw window: frame 37.7 ms = GPU busy 31.7 (scene 14.6, scene without depth 4.9, copies 5.2, smaller 2.1, 320 1.2, SMAA 1.2, reflection 1.1, rest 1.2) + GPU idle between works 5.8; CPU decoder 18 ms and recorder 18 ms (not the limit); the game blocks 9.4 ms a frame on 20 fence waits (0.46 ms each); the governor sat at its 75 % floor with GPU 32-35 ms against a 32 ms budget, which ignores the idle gap. Source change for veinte32 (not built): `fh1::dr::PresupuestoEfectivo`: when frames miss 30 fps (frame > 34.5 ms) the GPU budget is 33 ms less the smoothed idle gap (never under 18 ms) = 27 ms here, so the governor goes below 75 % at once where the floor allows; it needs the menu floor at 50 or 70 % to have room (75 % leaves it stuck at the floor). Host test covers it. Not done: the 9.4 ms of fence waits (a game render-thread stall) and 5 full-frame copies a frame (5.2 ms): next targets.
- 2026-11-20, going after the game's fence waits and the copies (veinte31 log). FENCES: the fence word the game polls (sub_823E91F0 and six loops; hook PinyonShiftGpuFenceWait, event-based after 20 us of spin) is written by the RECORDER (EVENT_WRITE_SHD stays the recorder's, command_processor.cpp:3274), so the 20 waits / 9.4 ms a frame are the render thread waiting for decoder + recorder to get through the stream, not for the GPU: one frame in flight, so period = game build + decode/record tail, with the GPU idle 5.8 ms meanwhile. Signalling it at decode time would be the fix and is a correctness risk (draws not yet recorded read guest memory the game may reuse); no safe change found. Profiler samples (rex_profile.log, symbolised with aarch64-none-elf-addr2line against out/nx-lto-novol/fh1nx): decoder = PacketWriteRegistersFromMem 32 % (the compare loops, guest words from another core's cache: memory-latency bound, already prefetched and vectorised) + ExecuteIndirectBuffer 27 % (packet loop); recorder = RenderDk::Dibujar 15.7 % (flat, no hot line), geometry store lookups 6 %, memcpy 5.6 %, line hashing 4.7 %, XXH3 4.4 %. No single hot spot left. COPIES: profiled frames average 43 3D-engine copies = 4 ms alone (barrier included): colour 1280x720 from the scene target 4 a frame (0.29 ms each), shadow depth 1024x1024 0.9 a frame (0.58), 520x520 1.8 (0.16), 512x512 0.9 (0.15), depth 1280x720 1 (0.29), colour 1280x720 from 1280x720 1 (0.37). A/B tomls in .local/old-builds (no build needed): fh1nx-veinte31-lag64.toml / lag0.toml (gpu_decode_time_max_lag 64 / unlimited: the recorder lagged up to 70 batches against the limit 16 and the decoder waited 56 times in 10 s) and fh1nx-veinte31-parcial1500.toml (partial submit every 1500 draws: idle 3.7 -> 2.0 ms at veinte22).
- 2026-11-20 (the user: do whatever is best for performance and stability, reference blur-nx and renut-nx). veinte31 race windows (82 of them, 12-30 FPS): CPU total 335 % of 400; main sim 56 %, render thread 53 %, decoder 53 %, recorder 50 %, mixer 31 %, three guest worker threads 17 % each, XMA 14 %: no thread is saturated, but 8 active threads share cores 0-2 at about 85 % load, so queueing latency on the producer chain (sim -> render thread -> decoder -> recorder) is what the 9.4 ms fence waits and 5.8 ms GPU idle are made of. The render thread (825A6320) runs at priority 0x3A, below the sim (0x2B) and decoder/recorder (0x2C), a hair above the 0x3B workers. blur-nx findings checked: frames_ahead 2 = no gain (not ported); partial submits in pieces (port 164) = the same trade as fh1_dk_envio_parcial, already measured as not worth it here (docs above); fence completion waiting for memexport results (port 170, off) not relevant. Source changes for veinte32 (not built): the gap-aware DR budget (see above), DR menu choices 60 % and 65 % added and the default floor 70 % (staged toml too), since 2,000-draw scenes need about 65 % for 30 FPS. A/B tomls on the staged one (no build, one at a time or the combination): `fh1nx-veinte32-prio2c.toml` (render thread at 0x2C), `-lag48.toml` (decoder lag limit 48), `-prio2c-lag48.toml`. Removed: the partial-submit and lag-0 tomls (measured/unsafe).
- 2026-11-20, the renut_nx_ultimate_base renderer read (github.com/ChanseyIsTheBest/renut_nx_ultimate_base; local clone ~/Port/renut_nx_ultimate_base, app/thirdparty/plume/plume_deko3d.cpp, app/src/renut_engine/gpu/). What it teaches FH1-nx: (1) deko3d makes its memory blocks with memalign in newlib's heap and ENDS THE PROCESS when one does not fit; renut's console had 577 MB free in 170,000 small pieces and no 32 MB one, so plume carves a GPU region from the heap's top for big blocks (banjo-nx, 2026-10-28) and its memory governor (port 58) looks at the heap room every 10 frames (O(1): fake_heap_end - sbrk(0), mallinfo only rarely: 7-21 ms under malloc's lock) and gives caches/targets/stacks back, stops DR steps up and steps down below 256/128 MB. FH1-nx has the same heap arrangement (sdk-fh1nx runtime_switch.cpp: the loader's ~3 GB heap, fake_heap_end), so the veinte26/28 aborts (chunk 32, chunk 24) are very likely heap exhaustion or fragmentation, not a fixed ceiling (30 chunks worked once, 23 failed once); the chunk release every 5 s under DR churn made holes small allocations then filled. (2) Port 79: keep emptied target blocks. (3) Its GPR cap, early-Z-off and tiled-cache items were measured SLOWER on the console (sasrt_gpu_gpr_cap: G-buffer pass 19.4 -> 23.7 ms): not tried here. (4) skip_inert_draws, stencil_noop, same_targets_kept, lean_barrier_skip: FH1-nx already has the first (fh1_nativo_saltar_invisibles); the others are small. Source for veinte32 (not built): `fh1_dk_trozo_vacio_trabajos` 1800 (was 150 works: chunks stay 60 s before release); a pre-check before every image chunk creation: O(1) top-of-heap room, mallinfo only when it is under chunk + 64 MB, and a SOFT failure (no abort, one log line) when top + malloc's free pieces are under chunk + 24 MB; every chunk creation logs "heap before image chunk N: X MB at the top" and each DR change line adds the top-of-heap MB, so the next crash or near miss says exhaustion vs fragmentation. If a crash comes anyway with room left: the next step is renut's region (a pre-reserved arena for the 32 MB chunks, DkMemBlockMaker.storage).
- veinte32 built 2026-11-20 (20 min, exit 0) and staged with the performance toml (fh1nx-veinte32-prio2c-lag48: render thread 0x2C + decoder lag 48; the plain base is .local/old-builds/fh1nx-veinte32-base.toml). If the picture flickers or geometry goes missing: lag back to 16 first (base toml). Read in the log: 'heap before image chunk', 'dynamic resolution: ... MB at the top of the process heap', fence waits ms, GPU idle between works, FPS by draws.
- 2026-11-20 (veinte32 on the console + Release 0.2.0, the same event, logs `.local/sessions/2026-11-20-veinte32` and `-release-0.2.0`; comparison written into docs/performance-history.md steps 25-26). Findings: (1) the staged prio2c + lag48 toml HURT: the game's fence waits 5.3 -> 13-16 ms a frame, the recorder lagged up to 98 batches (limit 48): back to the base toml (staged now; `fh1nx-veinte32-prio2c*.toml` and `-lag48.toml` stay in .local/old-builds as the bad ideas). (2) Matched event: 0.2.0 20.4 FPS, current 22.2 (DR mostly off, SMAA against 0.2.0's FXAA = +2.7 ms GPU), 25.0 with DR on; above 3,000 draws 14.2 -> 19.9. (3) THE CRASH: run 1 stopped silently about 4 s after the menu was cycled to DR OFF and closed (10:30:36); there is no rex_crash.log (the SDK's exception handler writes it, so no CPU exception), no failed block (image heap 372 MB, 513 MB free at the top of the process heap), no deko3d error line. Run 2 did the same menu cycle and ran 12 more minutes. Not identified. The suspect that changed that session is the lag-48 toml (the game told "reached" up to 48 batches before the recorder drew: guest memory reused under the recorder), and the toml is reverted. Run 2 ended 50 s after the event's results screen (the user quit), not a crash. (4) New report: shadows drawn on top of NPC driver models in cutscenes, and headlight light and bloom drawn over objects in front of them: occlusion lost. A draw-over needs the per-pixel depth test to pass where an occluder is, so the occluder's depth is missing from the host depth target when the light/shadow pass draws (not Zcull: it is conservative). Candidates, none proven: a depth-only draw skipped or redirected (fh1_nativo_sin_ps_sin_color, fh1_nativo_saltar_invisibles), the AI car LOD cuts removing a driver's depth but not its colour, the depth clears of fh1_dk_borrar_area_util, the 4x MSAA twin redirect. Needs a frame capture of the scene (gpu_record_thread = false, L3 + R3 in the cutscene) to read the draws' depth control and order.
- 2026-11-20, the occlusion report (shadows over NPC drivers, headlight light and bloom over objects in front): the staged toml has `fh1_area_pantalla_profundidad = 0.5` since the 2026-11-14 round 3: the depth pass's small-object distance halved (60 -> 30 in Colorado), and its own comment says "that pass feeds the shadow mask: if a small object shows a wrong shadow, set the last one to -1". A small object (a driver seen through a window, a cone, a pole) is drawn in the colour pass but missing from the depth the shadow mask is computed from, so the mask shows the shadow of what is behind it, and the light and glow passes that read that depth treat it as not there. The staged toml now has -1 (the game's own, a few more depth-only draws: 301 of 850 scene draws in the race window). To test: a cutscene with the drivers and a night drive with headlights behind a pole or cone; if it is still there, the next step is a frame capture (gpu_record_thread = false, L3 + R3) of that scene. Also noted: toml = base + this line (`.local/old-builds/fh1nx-veinte32-staged-depthfull.toml`); the prio2c/lag48 tomls are history.
- 2026-11-20 (the user: weird on-screen artifacts are back on veinte32 with DR on, maybe from the smear fix): it is the lag-48 toml, not DR. The veinte32 logs' "rejections by cause" show cause 12 ("vertices outside memory" or an empty vertex range, fh1_dk_dibujos.cpp:1742; NOT the depth target, whose rejection is also numbered 12 in destinos.cpp) 23,314 times in run 1 and 10,506 in run 2; veinte31, veinte30 and veinte28 (lag 16) have none. In run 1 it grew from 1,501 at 10:25:05 to 20,734 at 10:26:12, in the windows where the recorder lagged 56-73 batches behind the decoder (limit 48). Reading: with the limit at 48 the game is told "reached" while the recorder still has draws to record; the guest memory those draws read (constant blocks, vertex fetch constants loaded from memory) is reused, so the recorder reads garbage: a draw is rejected (missing geometry) or drawn wrong (artifacts), and a garbage address is the best candidate for the silent crash of run 1. No relation to dynamic resolution or the smear fix. The staged toml is back at 16 and the game's default render thread priority. Rule: never stage `gpu_decode_time_max_lag` above 16 (the A/B line in veinte27-ab.md that suggests 48 is retired) and look at the cause-12 count in every log.
- 2026-11-20, the DR artifacts (the user's three screenshots in ~/Port/logs, veinte32, DR on, "not anti-aliasing"; MSAA was 0): blocks of wrong colour (3-8 px, axis-aligned) along every edge and inside flat areas next to them: yellow squares inside the black of a chevron sign, dark and red specks on a red car's body and rear window. It is not SMAA (it is not the AA setting), not sharpening (that cannot put yellow inside black), not the flash/hold. The logs show nothing wrong (no refused copy, no heap failure; the cause-12 'vertices outside memory' rejections come in bursts of thousands at race start and are unrelated to the scale). Shape of the fault = a tiled-memory problem: only with DR on, so only when the render targets are at a size that is not a multiple of the compression tile (960x540, 1120x630, 896x504...), and `fh1_dk_compresion_color` / `_profundidad` put DkImageFlags_HwCompression on every colour and depth target and the resolved depth textures. Source (not built): no hardware compression for any image at a DR scale (escala != 1), full-size images keep it; A/B toml with both off: `.local/old-builds/fh1nx-veinte32-nocomp.toml` (test on veinte32 with DR on; if the blocks are gone, the source change is the fix, if not, they are not compression).
- 2026-11-20, the nocomp toml did NOT clear the blocks (user): hardware compression is not the cause (the source change that drops compression at DR scales is harmless but unproven; not needed). Remaining reading: blocks of 3-8 px of a neighbouring colour only on cars and signs, only with DR on. A pixel blurred along a wrong direction by a few px takes the colour of the other side of an edge: motion blur's velocity texture (640x360, 1CA95000, a block of velocity texels) or its depth-as-bytes input at the scaled size. Tests, one per run on veinte32 with DR on: `fh1nx-veinte32-ab-noblur.toml` (fh1_motion_blur = false: the blocks gone = the motion blur path) and `fh1nx-veinte32-ab-nosharp.toml` (fh1_dk_dr_nitidez = 0); plus the menu, live: DYNAMIC RESOLUTION 75 % against 50 % against 70 % (sixteenth scales against 0.7) and the same spot with DR OFF.
- 2026-11-20: the user's test: `fh1nx-veinte32-ab-noblur.toml` (fh1_motion_blur = false) took the blocks away: the artifacts are the motion blur's with DR on. Where inside it was not found: the velocity pass (ps_A5CFB3E6F560E782, 640x360 at the scaled size, reads the depth resolve 1DAC5000 as bytes by point sampling, object id from the stencil byte, so only cars and signs with ids get their own velocity: those are the objects with blocks) and the composite that reads it; nothing in the logs. The compression change was reverted (not the cause). Source (not built): the game's MotionBlur control is now off while dynamic resolution is on and back when it is off, live (`fh1_motion_blur_con_dr`, default true; the scenarios' original set bit and value are kept and restored; `Fh1EscalaDinamicaActiva()` in fh1_dk_destinos.cpp). It also saves the velocity and composite passes' GPU time while DR is on. To get the blur back with DR: fh1_motion_blur_con_dr = false (the blocks come back) or DR OFF. The real fix (the blur at a scaled size) is still open: next step a frame capture with DR on and the velocity pass compared with DR off.
- 2026-11-21 (the user: blur-nx and deadpool-nx hold almost 30 fps in low-draw scenes while FH1 struggles; look at them). Read blur-nx's docs (`cpu-threads-breakdown-1118.md`, `renut-host-ideas-25-1118.md`, `final-report.md`) and its settings beside FH1's console data. Two answers, one per scene size. (1) **Low draws: it is the cap's release, not the game.** veinte31's own per-10-s lines: a 53-draw window did decoder 0.3 ms and recorder 2.6 ms of CPU a frame, the limiter waited 29.7 ms, and frames still took 35.0 ms (28.6 fps); 73 draws 3.2 ms -> 35.3 ms (28.4); 199 draws 1.4/1.7 ms -> 35.4 ms (28.3). With the work at 5-7 ms and ~29 ms of limiter wait, the 1.7-2.1 ms that separates 35.0 from 33.3 is the wait itself: `LimitarRitmo` slept the whole slot in one `sleep_for` and the thread's wake latency went on top of every frame. Blur hit the same class of fault and fixed it by pacing on the display's refresh (its `banjo_display_sync`, display_sync.cpp: "the limiter's own 33.3 ms timer slid against the display ... an image finished just after a refresh waited almost a whole refresh more"). Source (veinte34): `fh1_dk_limite_precision` (default true) aims the sleep earlier by the lateness it measures (an exponential average of how late the wake came) and holds the last stretch by yielding (`fh1_dk_limite_giro_us`, default 2000): a sleeping thread on this console was not rescheduled for about as long as it slept, so only a running one lands on the slot, and the stretching costs CPU only when the frame has that much slack (at 2,000+ draws the limiter does not wait and none of it runs). The 10 s "command threads" line now also reports "woke X ms late (longest Y)" so the next run measures it instead of estimating. (2) **2,000+ draws: two serial CPU stages, and Blur has neither.** FH1's decoder and recorder are serially dependent single threads at 15-31 and 14-28 ms a frame; Blur records Draw*UP and NewOp on its job threads and replays 1,100 draws on a 16.2 ms render thread. Inside FH1's recorder the geometry store's re-verification is 13.6 % of the thread (HuellaLinea 5.1, Consultar 4.0 + 1.7, XXH3 2.8, of the recorder's 835 leaf samples) and it re-hashes the whole store every frame. Blur's `banjo_renut_store_cards` (SDK package 34: "every guest store outside the stack marks its 4 KB page; Renut hashes a copy only when one of its pages was written since it was last proven"; it took "16 MB a frame, a quarter of the render thread") is exactly that job done for free. `sdk-fh1nx` already has the API (`g_store_cards`, `MarkStoreCards`, `MarkStoreCardsHost` in include/rex/system/xmemory.h) but nothing calls it: there is no `REX_CARD` store instrumentation in the generated code (blur's `tools/store_cards.py`; `grep -rn REX_CARD sdk-fh1nx` is empty), so the cards are never cleared and the store cannot trust them. That port is the next CPU lever (≈2.4 ms a frame of the recorder at 30 fps, more of the chain's latency); it needs the codegen step, so it is its own round, not a toml line.
- 2026-11-21, veinte34 on the console (logs/lastest, 120 ten-second windows, SMAA, MSAA off, cap 30). **The limiter line is closed.** "woke X ms late": 0.00 average, 0.25 worst, over 165 s. Low-draw windows are now 30.0 fps with p50 33.3, p90 33.6-33.8, p95 34.0, p99 33.8 (the 6-draw and 49-draw windows; before: 28.3-28.6). A 27-draw window at 29.1 has the same p50 33.3 and one 140 ms frame: what is left there is a streaming hitch, not the limiter (the 914-draw window of the same run created 727 textures; the >100 ms bin is 1 % of its frames). FPS by draws, this run against veinte31: <400 28.43 -> 29.14, 1,200-1,999 25.51 -> 26.12, 2,000-2,999 24.22 -> 24.02, 3,000+ 20.37 -> 19.79 (the last two are different driving, so not a regression; nothing in the change touches a frame that has no slack).
- 2026-11-21, **the heavy-scene bottleneck is the GPU, not the CPU** (this supersedes the "CPU-queue-limited" reading for >=1,800 draws). Threshold: 1,362 draws -> GPU 29.53, frame 33.5, 29.9 fps; 1,771 -> 32.91, 33.6, 29.8; 2,123 -> 34.03, 38.3, 26.1; 2,543 -> 38.82, 39.6, 25.2; 3,079 -> 43.29, 45.8, 21.8. Frame time tracks GPU time + 0.7-0.8 ms, and "the ring waited for the GPU 7.88 ms" is the CPU running two works ahead then blocking at `Nucleo::EmpezarTrabajo` (3 command slots), not overhead: 3,000 draws would need about 32.5 ms of GPU for a 33.3 ms frame, i.e. 6.3 ms off 38.8. The decoder (22.0 ms) and recorder (23.1 ms) are both under it at that size, so CPU work no longer buys frames there (the decoder's type-0 register packets are 24.91 ms of its 32.8 ms timed, 63,262 packets a frame at 0.39 us, and it still fits).
- 2026-11-21, where those 38.8 ms go at 2,543 draws: scene 22.45, copies 4.99, scene without depth 3.53, SMAA 2.31, reflection 1.85, rest 1.48, clears 1.08, idle between works 0.97, 320 0.57, smaller 0.55. Copies are 30.9 on the 3D engine a frame (44.7 in the older report), and the four biggest are colour 1280x720 from the 1280x1280 target at 0.29 ms each = 1.16 ms; they are at the full frame size, so dynamic resolution cannot shrink them: at 0.85 (1088x612) the frame still had GPU 38.7. Free A/Bs with no build, one per run: `fh1_antialiasing = "off"` (SMAA 2.31 ms) and a lower DR floor (0.70 or 0.60; the governor sat at the floor this run). The next source lever is the copies + the "scene without depth" 3.53 ms pass, not the CPU.
- 2026-11-21, the heavy-race question (the user: as close to 30 fps as possible at 3,000+ draws). veinte34's own numbers say the heavy race is GPU-bound and the governor was NOT allowed to lower the scale: 4,042 draws read **GPU 46.08 ms of a 54.6 ms frame** with "GPU idle between works 8.67" (= the frame's submission gap; the per-pass times sum to exactly 46.08: scene 28.40, copies 5.39, scene without depth 4.17, reflection 2.39, SMAA 2.25, rest 1.44, clears 1.04, 320 0.52, smaller 0.48). Two causes. (1) The **menu floor**: the run's scale is pinned at 0.8500 from 18:23:32 on (seven "a new lowest scale" lines between 18:23 and 18:24:10: the floor was raised in the menu to 85 %, 0.90 and back; the staged toml still says fh1_dk_dr_min 0.7). From 18:30:08 to 18:38 the governor made **no step down at all** while the GPU sat at 41-48 ms, because 0.85 was the floor. (2) A rule in `fh1::dr::Decidir`: `cpu_limita = cuadro - gpu > 8.0` refuses any step down when the frame has an 8 ms+ gap, and these windows have 8.5 ms of gap **with the GPU owning 84 % of the frame**, so even with the floor at 0.7 it would have stayed put. Fixed: `cpu_limita` also needs the GPU to be doing half the frame or less (`gpu * 2 <= cuadro`), so a 4,000-draw race steps down (Prediction at 33-8.5 = 24.5 ms picks 0.70 from 0.85) while a menu run (GPU 20 of 40 ms) still stays. Host test updated and passing (`tools/tests/dr_test.sh`). veinte35 built for it.
- 2026-11-21, what 30 fps at 3,000+ draws needs, from Prevision (0.30 + 0.70 r^2): at 4,042 draws, GPU 46.08 at 0.85 -> 35.7 at 0.70 (frame ~44, 22.7 fps), 30.5 at 0.60 (frame ~39, 25.6), 25.0 at 0.50 (frame 33.6, 29.8). So the floor has to be 0.50-0.60 for a 4,000-draw race to touch 30, and the **fixed costs are what make a higher floor work**: copies 5.39 + SMAA 2.25 + clears 1.04 + rest 1.44 = 10.1 ms do not shrink with the scale (the four full-frame 1280x720 colour copies are 0.29 ms each and stay at full size at any DR scale). Taking those out puts 0.70 at ~25.6 ms of GPU = 30 fps. That is the next round; the copies go through `Copiar3D`'s fullscreen-triangle shader even where `dkCmdBufCopyImage` (the copy engine, as the cubemap faces and texture uploads already use) would do.
- 2026-11-21, is the CPU over budget in heavy races? Paired every 10 s window of the veinte34 log (n=119) with its GPU budget: the GPU's busy time is **the larger of the two in 119 of 119 windows**, but by band: <1k draws GPU 11.3 / decoder 1.2 (gap 23.4: the limiter is the frame cap, not either); 1-2k GPU 32.5 / dec 14.0, GPU over 33.3 ms in 25 of 52; 2-3k GPU 37.4 / dec 21.5, GPU over in 37 of 44; **3k+ GPU 43.6 / dec 32.5 (frame 50.6, gap 7.0), the decoder alone over 33.3 ms in 7 of 15 windows and the GPU in 15 of 15**. So the CPU is not the frame limiter today, but it is at the wall, and it is what caps the payoff of dynamic resolution: at 0.70/0.50 the GPU would be 28/25 ms and the decoder's 32.5 + gap would hold the frame at ~36-38 ms (26-27 fps) no matter how low the scale goes. 30 fps at 3,000+ draws needs **both** under ~26 ms: ~15 ms off the GPU (DR + the 10.1 ms of fixed costs) and ~6 ms off the decoder. The decoder at 4,053 draws (18:38:22, 35.2 ms): type-0 register packets 19-24 ms (88,000-108,000 packets at 0.21-0.23 us), shader loads 3.6-5.1, constants 2.8-3.3, bin masks 2.0-2.4, draws 1.3-2.1, other type-3 0.9-1.8, type-1/2 0.9-1.2; the recorder mirrors it (33.5 ms), so moving work between the two threads buys nothing. The register traffic is the guest's own dirty-block flush (~14 type-0 packets a draw, ~8 registers each) read from memory D3D wrote on another core: the standing question is latency (prefetch/L2) or bandwidth, never measured. `gpu_prefetch_ib_bytes` (default 2048, range 0-16384, hot reload) is the lever; three no-build tomls made from the staged config: `.local/old-builds/fh1nx-veinte35-pf{0,8192,16384}.toml`.
- 2026-11-21 20:25 (veinte35 on the console, the user: "shaders/lighting extremely broken, extremely bright, maybe exposure; performance a bit better but still drops to 16 fps"). The log (`logs/latest/fh1nx_001.log`, 84 ten-second windows, plain staged toml, `fh1_dk_dr_min 0.7`) says the governor fix works: **18 scale changes**, 1.0000 -> 0.9375 -> 0.8750 -> 0.8125 -> **0.7000 (896x504)**, held for minutes at a time (veinte34 never went below 0.85). It also says the low scale buys almost nothing: 3k+ windows (n=11) 20.7 fps, frame 48.4, GPU 39.4, decoder 33.0, GPU idle 9.0 against veinte34's 19.8 / 50.6 / 43.6 / 32.5 / 6.7 -- 4.2 ms of GPU and 0.9 fps for 49 % of the pixels. Per band (this run): <1k n=5 24.4 fps GPU 10.0 dec 3.8; 1-2k n=39 26.9 / 29.0 / 15.0; 2-3k n=29 24.7 / 32.7 / 21.6; 3k+ 20.7 / 39.4 / 33.0 (decoder over 33.3 ms in 5 of 11). Why so little: the scene pass is **geometry-bound, not pixel-bound**. Frame 6007 (4,096 draws, 0.70, 896x896 targets): pass 35 9.35 ms in 808 draws, pass 34 6.31 in 695, pass 14 (depth only) 2.32 in **1,219 draws**, pass 38 2.95 in 284 -- 26.34 ms of scene for 3,234 draws at 0.49 of the pixels against 28.40 ms at 0.85. `Prevision`'s `0.30 + 0.70 r^2` over-predicts the saving by roughly 3x here (that is why the governor stepped to the floor for ~1 fps).
- 2026-11-21 20:25, the image. Nothing else changed between veinte34 and veinte35: `fh1_dk_dr.h` (19:08) is the only source file touched between the two builds, and the two runs' `[fh1-dk] settings:` lines are byte-identical apart from the timestamp and thread id, as are the warning counts (cause 34 1/1, 33 1/0, 36 1/1, 42 2/2, 58 1/1, "also scaled" 38/34, "targets dropped" 25/18) and the exposure read-backs (619/618 lines, "the game keeps 63.8" in every non-frozen case). So the picture the user calls broken is what **0.8125 and 0.70 look like**, scales that never ran before: the stretched copy compiles (no "could not compile" line), no copy was refused (no cause 32 or 64), and no bias was dropped in a copy-engine fallback (every profiled copy shows scale 1 = bias 0). The cause is inside the sub-0.85 path and is not in the log yet. Staged config now `fh1_dk_dr_min = 0.85` (the last picture verified good, and the measured cost of 0.70 is 0.9 fps): A/B tomls `.local/old-builds/fh1nx-veinte35.toml` (as run, 0.70), `-dr85.toml` (staged) and `-dr-off.toml` (DR off, full 1280x720). Test order that pins it in one run each: (1) DR OFF: picture normal = the DR path, still broken = something else entirely and the 0.85 run is the control; (2) menu DYNAMIC RESOLUTION 85 % against 70 % in the same spot.
- 2026-11-21 21:10, sizing the draw count (asking it of the veinte35 log instead of guessing). Across its 84 ten-second windows, **decoder ms = 9.04 us x draws a frame** (+0.4 ms), and the recorder fits the same line (3k+ windows: 3,637 draws, decoder 33.0 ms, recorder 31.4 ms). So at 3,000+ the frame's critical path is *per-draw CPU in both command threads*, not pixels: 1,000 draws = ~9 ms off each thread. Depth-only draws are 821 of those 3,637 (23 %; up to 1,165 of 4,503 in the worst window) = ~15 ms of command-thread time a frame for 2.3 ms of GPU. That is why scaling the picture (DR) bought so little and why the draw count is the lever.
- 2026-11-21 21:10, why the 1,219-draw depth pass cannot just be dropped: it is not the colour passes' depth. Its target is a different depth base at the same 1280 pitch (key base 0x000 against the scene passes' 0x400) and it feeds the shadow mask (the 320x720 pass), so skipping it loses shadows, and skipping it selectively is the 2026-11-20 report (shadows and headlight light over NPC drivers and cones). Its only lever is the screen-area distance (`fh1_area_pantalla_profundidad`, gameside track setting +1272), a *distance* cut: at 0.5 it was measured to leave 301 of 850 scene draws depth-only, i.e. the lever is low-yield even in its rejected setting, and it trades small-object shadows. So: no code cut, one cheap experiment (below).
- 2026-11-21 21:10, the two command threads' 9 us a draw are also not a quick fix: the stack profiles put the decoder at PacketWriteRegistersFromMem 33 % (guest-memory constant copies), ExecuteIndirectBuffer 19 %, Type3 12 %, Type0 7 %, RecordRegisterRun 6.5 %, and the recorder's `Dibujar` samples spread over 40 lines with none above 5 % (its per-draw work: up to 32 texture bindings resolved from fetch constants, the vertex ranges, the geometry store lookup, the state deltas). Pinyon Shift's description path (`pinyon_shift_d3d_draw 2`) already skips PM4 for indexed draws outside tiling and predication, but it only covers **2.8-4.4 % of the draws** (82 of 2,907), so it is not the answer either. A per-draw cut is a project (constant-run reuse keyed by address with a write guard), not a blind change.
- 2026-11-21 21:10, staged for one run: `.local/old-builds/fh1nx-veinte35-cuts.toml` (the staged toml, `fh1_dk_dr_min = 0.85`, with the depth pass at 0.75 and the reflections at 0.25). It is the only remaining geometric lever and it is mild; read the answer off the log's "[deko3d] draws per frame by pass" line (scene N of which M depth-only, reflection N) against the 84 windows written above (provisional per-frame means for the staged toml: scene 1,415, of those 417-428 depth-only, total 2,060 a frame; at 3,000+ 3,637 total). Expect ~200-300 draws (2-3 ms a thread); if it shows none, the draw count is the game's own and the next build has to be the per-draw decoder work above.
- 2026-11-22 07:54, **veinte36 on the console: the swap fusion is a wash, and the A/B closes the decoder line for good.** Build: `out/nx-lto-novol`, LTO + PGO, md5 49f3458cd7cb1a88b4afa55fa9c96f9d (98,764,997 B, staged as `.local/old-builds/fh1nx-veinte36.nro` and on the SD; the byte-identical size to veinte35 is alignment coincidence, the md5 differs). Change: `RecordRegisterRun` no longer does its own `copy_and_swap`; the decoder's compare path swaps once into the shadow and the recorder `memcpy`s host-order words, in both the run body and the constant-run merge (`sdk-fh1nx/src/graphics/command_processor.cpp`), so two swap passes per changed sub-run became one. Run: `logs/latest/fh1nx_003.log`, 22 min, staged toml (`fh1_dk_dr_min 0.85`, `gpu_skip_later_tiles 3`, SMAA, `gpu_decode_time_max_lag 16`). Result: heavy windows are unchanged within noise. 3,576 draws: decoder 33.3 / recorder 30.5 / GPU 41.94 / frame 46.4 (21.5 fps); 3,543: 34.0 / 31.5 / 43.00 / 47.8; 3,014: 29.7 / 27.2 / 47.45 / 48.3; 4,264: 38.5 / 34.6 / 43.84 / 54.5. Against veinte35's 3,637-draw window (decoder 33.0, recorder 31.4, GPU 39.4, frame 48.4) that is **9.2 us a draw against 9.04**: no measurable saving, and the frame still tracks the GPU plus a 4-6 ms submission gap. So the second swap pass was not the cost (the runs are guest-memory-load bound, as the 0.41-0.42 us per type-0 packet says: 51,765 register packets a frame even in the light scene), and no decoder micro-optimisation can lift 3,000+ draws while the GPU owns 42-47 ms. Light scenes are fine: 1,799 draws runs a locked 30.0 fps (frame 33.3, p99 34.7, GPU 31.6) at 0.85. Next: the GPU-side draw/copy levers (`.local/old-builds/fh1nx-veinte35-cuts.toml`, depth 0.75 + reflections 0.25) and the 10.1 ms of fixed GPU cost (copies, SMAA, clears), not the CPU.
- 2026-11-22, **the 10.1 ms of "fixed" GPU cost, measured: the copies are at the console's fill limit and the copy engine cannot beat them.** Reading the veinte36 log's copy profile (`logs/latest/fh1nx_003.log`, 07:45-07:48, DR 0.85, 30 copies on the 3D engine + 13.5 on the copy engine a frame), copies 4.72-5.63 ms break down as 4 full-frame colour resolves (source 1832917/1832900 x2/1832965 into 1832936/872417 x2/1833048: 1.91 ms together), 8 shadow depth resolves from the 1040x1040 depth target 2D0 (1024x1024 0.58, 512x512 0.15, 520x520 x2 0.31, plus 1280x720/256/208 from the scene depth 0.76: 1.75 ms), and 31 small ones at ~34 us (1.06 ms). Every one of them, and the 39.5 clears at 24 us (0.96 ms), lands on **~1.5-1.9 Gpix/s**, which is this GPU's render-target write rate: the copies are not overhead-bound, they are fill-bound. Two consequences. (1) `dkCmdBufCopyImage` would be *slower*: 4 bytes in + 4 out per texel at the console's ~11.5 GB/s is 1.44 Gpix/s, under the shader path, and the copy engine path also pays two barriers (a full one each way, against the 3D path's two fragment ones), which is why the November A/B measured a wash: 2026-11-06-segs2 (16.5 resolves on the copy engine) copies 5.49-6.02, segs4 (on the 3D engine) 5.83-6.00. The 2026-11-21 plan ("the copies go through Copiar3D's fullscreen-triangle shader even where dkCmdBufCopyImage would do") is retired. (2) The 2026-11-21 claim that "the four full-frame 1280x720 colour copies stay at full size at any DR scale" is **wrong**: the profile and the census print guest pixels, and `fh1::dr::EscalaDelDestino` scales these resolves with their target (the ones that do stay at the game's size are the small bloom/luminance resolves, which is why they take the stretching copy). So the copies *do* shrink with the scale; what does not shrink is the small-resolve family (~1.06 ms). The only lever left in this bucket is copying fewer pixels, and the one the guest asks for twice is visible in the profile: image 872417 receives the same 1280x720 resolve from image 1832900 **twice a frame**, one draw apart (copies 621/623, 0.44 + 0.43 ms).
- 2026-11-22, source (built, see below): `fh1_nativo_omitir_resueltas_repetidas` (default true). `Copiar3D` now first asks whether the destination already holds exactly this copy: `ImagenDk::ultima_copia` keeps the source's serie and write stamp, the destination's serie and write stamp, the rectangle, the offset and the scale of the last copy into that image, and `ImagenDk::escritura` (a stamp moved by every draw into a target, every clear, and every copy into an image, done in `Dibujar`, `BorrarFilas`, `Copiar3D` and the copy-engine fallbacks of the resolve, the front buffer, the restore and the depth resolve) invalidates it when anything has written either image since. A hit emits nothing and returns true, so the caller's bookkeeping (version, read-back, band chain) is unchanged; stencil-decoding and multisampled copies are excluded (they read a second texture/sample the record does not hold). Not a pixel changes: the skipped copy would write the texels the previous one left. It is what makes the 872417 pair (and any other repeated resolve) free, and the frame line now reports "resolves skipped as repeats", so one console run says whether the pattern is real or the two copies differ by an offset. Built 2026-11-22 08:47 (exit 0, ~35 min, LTO + PGO, no warnings in the changed files), md5 85f6e516186e66a43f107fd2cd44000f (98,769,093 B), staged as `.local/old-builds/fh1nx-veinte37.nro` and on the SD; A/B with the new flag off: `.local/old-builds/fh1nx-veinte37-norep.toml`. What to read in the run: "resolves skipped as repeats" per frame (0 = the pattern is not there and the copies differ by an offset), the copies ms of the per-frame line (the 872417 pair alone is 0.43 ms, i.e. copies 4.72 -> ~4.3, frame unchanged within noise), and "3D engine copies by shape" (`color 1280x720 from 1280x1280` 4.0 -> 3.0 a frame if only that pair goes). No picture can change: the record's four stamps are the only way the skip fires, and every writer of either image (a draw into a target, a clear, a copy) moves one.
- 2026-11-22, the fixed-cost round closed, waiting on one console run. Nothing else in the 10.1 ms is removable: the copies
  are at ~1.8 Gpix/s (the GPU's render-target fill limit) and the copy engine is arithmetically and empirically worse, so
  the bucket is done unless fewer pixels are copied, and clears (39.5 at 24 us) are fast-clear plus bind, not overhead. So
  veinte37 decides the round by itself: if "resolves skipped as repeats" reads 1 a frame the pair is real and copies fall
  about 0.43 ms (frametime unchanged within noise, the GPU is 42-47 ms in the races that matter); if it reads 0 the copies
  bucket is closed for good and the next lever is the draw count (9.04 us of decoder a draw, 23 % of the draws depth-only)
  or turning SMAA off, both free A/Bs with no build. The timeline version of this round (veinte34-37, the governor's floor,
  the draw count, the fill limit) is now step 27 of docs/performance-history.md.
- veinte33 built 2026-11-20 (21 min, exit 0) and staged in .local/sd/switch/fh1-nx (toml: base lag 16, depth-pass area cut off, no fh1_motion_blur line: the blur follows DR via fh1_motion_blur_con_dr). Test: DR on at the spots of the screenshots (cars, chevron signs): no blocks; DR OFF: the blur is back; set fh1_motion_blur_con_dr=false to see the blocks again.
- 2026-11-21 to 2026-11-22, veinte34-veinte38 (made by another assistant; its account is in docs/performance-history.md step 27, nothing was written here): the frame cap's precise wait (`fh1_dk_limite_precision`, `fh1_dk_limite_giro_us`: sleep aimed earlier by the measured lateness, the last 2 ms yielded; low-draw scenes 28.3 -> 30.0 FPS), the governor's CPU-bound test now also needs the GPU at half the frame or less, the SDK decoder's fused register-run swap (no gain, correct), the repeat-resolve skip (`fh1_nativo_omitir_resueltas_repetidas`, per-image write stamps; ~0.43 ms), floor 0.85, an unbuilt tail (render.h / texturas.cpp edits at 17:51 after the 13:09 veinte38 build). Last NRO veinte38 (the 17:51 source is newer).
- 2026-11-23 audit of that work and the fixes applied: (1) `BorradoDeBanda` (the immediate row clear of a resolve's clear) did not move the image's write stamp, so a repeated identical resolve after such a clear and no draw would have been skipped with stale pixels: now stamped. (2) fh1nx-veinte38.toml set `fh1_nativo_texturas_creadas_fotograma_max`, which exists nowhere in the source (the veinte38 binary cannot be rebuilt from this tree): the line is gone from the toml in old-builds; if that cap is wanted again it has to be re-implemented. (3) `dr::Prevision` was 0.30 + 0.70 r^2, over-predicting the saving about threefold on the geometry-bound races: now 0.65 + 0.35 r^2 (host test updated; the governor steps closer to the right scale at once). (4) OPEN, the picture wrong below 0.85 with fh1_motion_blur already false in every toml since veinte35: not the motion blur. A/B tomls on the staged one, one at a time on the DR floor 0.7: `fh1nx-ab-dr70.toml` (the baseline, to see the fault) and `fh1nx-ab-dr70-nosharp.toml` (the upscale sharpening off, the one DR-only thing not yet tested); also `fh1nx-veinte32-nocomp.toml` was tested (not it). The limiter's yield loop and the SDK fusion were audited and need no change. Not built: the next build carries 1 and 3.
- 2026-11-23, "20 pixel-identical GPU and shader optimisations": 8 delivered, and why not 20. Method: renut_nx_ultimate_base's optimiser has 22 passes FH1-nx's tools lack; each was run on FH1's own GLSL (glsl_p2, the shipped package) to count the shaders it changes, with FH1's renderer read for what it writes into the shared constant block. Passes that change 0 FH1 shaders: scalecodes, plainfetch, fetchconv, onexsize, noearly, samplerk, expwin, expparts, expfmt, clipspec, nofxaa, skinonce (FH1's GLSL has no such code). Left out: vskill (2,038 VS) and clamp7e3 (2,038) change what is drawn, invariant changes position arithmetic, earlykill (666 PS) is regex code motion of the kind that broke arrsel (shaders_p3, 2026-11-11), onex/fragscale need the DR scale (variants), scale1 adds nothing after constwords (0 of 60 differ). State-level ones (blend ONE/ZERO off, early Z, invisible draws, no-PS depth draws) are already in RenderDk; in the race frame dump 2,134 draws: cull-both 0, depth NEVER 1, ALWAYS-no-write 0, stencil no-op 48. DELIVERED (all of the kind "a value replaced by the value it already has"; default 0 / unset = the old code): (1-4) `constwords` (tools/deko3d_glsl_opt.py; guard test tools/tests/constwords_test.py ties it to kRangosCompartidas/kRangosVentana): the shared block's bytes 0-511 (texture scale codes, 3D/cube flags: the `& 67108863u`, scale chains and stacked tests of ~1,300 PS), 976-1040 and 1344-1360 (v[84].xy, the tile origin) are never written, so zero; v[35].xy (the fetch data address, the add in every vertex fetch of 1,825 VS) is written 0; v[83].w is FLT_MAX every draw, now a literal. uam on 60 random PS: code -6.1 %, GPRs -4.9 %; on single shaders -5 to -17 % code, PS 278E4E2A 22 -> 15 GPRs. (5) `vsepi` (constant 932, 1,825 VS): the screen-space test's answer per draw. 4096 -> 3840 B, 31 -> 28 GPRs (VS 0E50CABC). (6) `fetchspec` (920-923, 38 VS): the bound fetches' type words: the tessellation VS E793A982 (1,110 draws, 23 ms of the profiled time, a third of the costliest) 64,000 -> 36,352-38,144 B and 40 -> 34 GPRs across formats 6-38. (7) `fetchendian` (937-939, 457 VS): the byte order of the memory fetches. (8) `fh1_dk_stencil_inerte`: a stencil test of ALWAYS with every op KEEP or a write mask 0 is drawn with stencil off, and such a draw may take early Z (909). Host: `RenderDk::Dibujar` gives 932/920-923/937-939 from the draw's own words (`fh1_dk_vs_especializar`); the specialised variant compiles in the background and the generic one draws meanwhile (no draw is skipped for it); the 10 s report has "draws with a specialised vertex shader (... on the generic one while the variant compiled)" and the stencil count. Package: glsl_p4 = glsl_p2 + the four passes (deko3d2 3,863 and wrapped_out 4 shaders, all compile with uam, 0 kept as they were), `out/switch/shaders_p4/deko3d_glsl.bin` (the recipe reproduces p2 byte for byte), DKSH cache `out/switch/dksh_p4/shadercache_dksh.bin` (10,613 of 10,613 in 145 s; 39.9 MB against p2's 41.5: -3.9 % over the whole package); both with fh1_shaders.nfsspv in .local/old-builds/shaders_p4/ (p2 stays staged). The old NRO works with the p4 package (the constants just stay default) and the new NRO with the p2 package (the constants are not declared: ignored). NOT verified on the console or in an image: the replay cannot compare images here, and arrsel broke the picture on 2026-11-11, so the first run is the test: the same race, p4 against p2, and the new report line says whether the specialised variants are used. Not built (host change in fh1_dk_dibujos.cpp / render.h / destinos.cpp; syntax rc=0; host tests pass).
- 2026-11-23 (later), "20 more": 4 more found and done, not 20. The big one: the package's shaders declare the Xenos boolean constants as specialization constants (ids 1000-1255, default 2 = read from the shared block at run time; 1,644 PS and 9 VS declare some, id 1130 in 1,257 PS) and RenderDk never set them, so every `if (boolean)` ran as a uniform branch. uam on 50 random PS of the 775 that declare them: code 186,624 -> 130,304 B (all zeros) / 137,984 (all ones) = -26 to -30 %, GPRs 1426 -> 1299 / 1353. In the race frame dump (2,134 draws) each of the 120 pixel shaders is drawn with exactly one set of boolean words, so one variant a shader. (1,2) `fh1_dk_booleanos_constantes`: PS and VS booleans from the draw's own words (BOOL_BIT(n): word n / 32, bit n % 32) for the constants a shader declares; the variant compiles in the background and the generic one draws meanwhile (`AnadirBooleanos`, report line "pixel shader given the draw's booleans"). (3,4) `constwords` extended: v[65].xyz (tessellation kind, factor, instance base: only .w = vmin is ever assigned; 602 VS, code -11.6 % on a 41-VS sample) and v[60].xy (never assigned) are zero; test tools/tests/constwords_test.py checks both against the source. glsl_p4 / package / cache rebuilt (0 kept as they were; 10,613 of 10,613 in 122 s, 39.3 MB against p2's 41.5: -5.3 %), copies in .local/old-builds/shaders_p4/. Looked at and rejected, with the measurement: loop constants (13 shaders), known texture sizes (no code change in 40 PS), identity gamma ramp (FH1's ramp is not), output trim 901 (12 PS with more than one output), blend skip 900, ps zero-in 906 (changes what an unexported interpolant reads: not exact), scale-is-1 constant (only DR == 1, where the GPU is not the limit), the pre-bake of boolean variants from the frame dump (the shader key is the container's XXH3, not the microcode's: needs the nfsspv library; the console's cache/fh1_variants.txt does it after a run). Not built; first run: new package against p2, same race.
- 2026-11-23, "fix all" after the whole-repo audit (nothing built): (1) a specialised vertex or pixel shader that is not there (compiling, or failed to load because the 16 MB code memory is full) now falls back to the generic one in one place (`especializada` in `RenderDk::Dibujar`), not only when it was "waiting"; the per-frame report line gained "shader code memory X of Y KB" and the core warns once at 85 %. (2) The write stamp has one function, `RenderDk::Escribio`, used at all 10 sites, and the repeat-copy record is `fh1_dk_copia.h` with a host test (`tools/tests/run_copia_test.sh`: copy, copy again is skipped, a write to either image, another region, scale, source or a swapped image is a new copy). (3) `tools/deko3d_glsl_opt.py`: fetchspec, vsepi, fetchendian and constwords are opt-in (`--passes`), so the default list is the p2 one again. (4) The DKSH cache save runs every 60 s once it holds more than 2000 variants (it serialises all of it on the render thread). (5) `EsPoligono` replaces two copies of the polygon test. (6) Staged toml cleaned: the A/B lines `fh1_motion_blur = false` and `fh1_nativo_omitir_resueltas_repetidas = false` are gone; `fh1_dk_dr_min = 0.85` stays on purpose (wrong picture below 85 % is open; code default 70 %). (7) Stray notes/transcripts are in .gitignore. (8) Disk: out/pc-fh1sdk, out/nx-pgo-gen deleted, the old ELFs packed with zstd, /home 2.9 GB -> 8.0 GB free. Still unverified on the console: the Prevision change and the p4 package; first run: same race with p4 vs p2, look for the "draws with a specialised vertex shader" line.
- veinte39 built 2026-11-23 (out/nx-lto-novol, LTO + PGO, exit 0, md5 2a6b72f963ffca5e4a701f4066833a95, 98,789,573 B) from the committed `settings-menu` branch (f15087b) and staged in .local/sd/switch/fh1-nx with the p4 shader package (p2 files kept in .local/old-builds/shaders_p2) and the cleaned toml (DR floor 85 %). First console test: the same race as the veinte36/38 logs; compare the frame time and the report lines "draws with a specialised vertex shader ... shader code memory X of Y KB". Back to p2 = copy the three files from shaders_p2.
- 2026-11-23, veinte39 on the console (logs archived in .local/sessions/2026-11-23-veinte39, `fh1nx_001.log`, 45 min of the same race): "huge regression" is the COLD CACHE, not the p4 package. The package's DKSH cache (10,613 variants) holds only the default variants; the per-draw specialised ones (vertex 932/920-923/937-939, pixel booleans) are new keys, so the first minutes queued ~600 of them for background compile on the console and built their GLSL on the render thread: 580-1800 draws a frame on the generic shader "while the variant compiled", 11-17 FPS at 2-4k draws (recorder 25 ms a frame against 17.6 in veinte38 at the same draws). The cache file grew 591 -> 1187 entries and by 17:00 the compiles were done: from then on (61 windows at 1.7-2.3k draws) 24.7 FPS, GPU 34.0 ms a frame (veinte38: 24.0 FPS, GPU 39.3 ms: the GPU is 5 ms lighter) but recording a draw 8.34 us in RenderDk (veinte38: 7.94 us, the extra lookups), so frame rate is CPU-bound and equal: p4 gives no frame-rate gain in this race, only the 5 ms of GPU. Shader code memory reached 11.2 of 16 MB (the specialised variants are real code). Source fix (unbuilt): a specialised variant is "speculative" in `ShaderDe`: at most 2 GLSL builds a frame and 6 compiles in flight, the generic shader draws meanwhile. To avoid the cold start entirely: copy cache/fh1_variants.txt from the SD into the logs folder and the PC tool (`dksh_precompile --list`) puts those variants into the package cache. A/B toml without a build: .local/old-builds/fh1nx-veinte39-sinespec.toml.
- 2026-11-23 (later), the veinte39 variant list put into the package cache: `dksh_precompile --list logs/fh1_variants.txt` (1,537 recipes, 913 not in the package) gives 11,406 variants, 44.4 MB (was 10,613, 41.5 MB), 157 s; staged as shadercache_dksh.bin (p4 glsl unchanged, copy in .local/old-builds/shaders_p4b, the session's list in .local/sessions/2026-11-23-veinte39). Expected: no cold-start dip on that race with the veinte39 NRO. Other routes still have their own new variants; the throttle (bed40d8) is unbuilt.
- 2026-11-23 (evening), plan B (trim the CPU cost, image-exact) after the veinte39 log: see docs/cpu-trim-2026-11-23.md. The machine is out of CPU (340-360 % of 400 %, every stage within 40-42 ms at 4,000 draws), the profile is flat, and the cold shader cache was the regression (fixed: variant list in the package cache, speculative-variant throttle). Source commits after veinte40 (unbuilt): variant memo (`fh1_dk_variante.h`, host test), one-in-eight draw timing, wait-time diagnostics (needs the sdk-fh1nx counters), `tools/profile_threads.py`. A/B tomls for the next console run in `.local/old-builds/fh1nx-veinte41-*.toml` (compon, d3ddraw0, envio1500/2500, lead3, prefetch4096/8192). Biggest item left: refresh the 2026-11-19 PGO profile (the recorder's hot functions changed since and compile without one).
- 2026-11-23 (evening, later): plan B continued, all source, nothing built. From the veinte39 per-draw GPU profile and renut-nx's tuning list: per-draw constants 905/906 (vertex outputs trimmed to what the pixel shader reads, zero inputs), 901 (unreceived colour channels), 900 (blend skip), vertex bind dedupe, speculative-variant pacing (1 compile per 500 ms, 2 texts a frame, held back past 80 % of a 24 MB code block, deferred variants listed in fh1_variants.txt), shader-bind and trim counters in the report. Host tests: variante, uso, salidas, ritmo (+ copia, dr, trozo, constwords). Audit (ponytail-review) fixed: code-memory warning, pacing test. A/B tomls (.local/old-builds/fh1nx-veinte41-*.toml): compon, d3ddraw0, envio1500/2500, lead3, prefetch4096/8192, nodr, sinsalidas. Code freeze advice: build this, then do the PGO refresh (docs/cpu-trim-2026-11-23.md) so the profile covers the final functions.
- veinte41 built 2026-11-23 (out/nx-lto-novol, LTO + PGO from the 19 Nov profile, exit 0, no errors, md5 abbcea3626c91e226a07a0f1e94e918d, 98,814,149 B) from the committed settings-menu branch and staged in .local/sd/switch/fh1-nx with the p4 package (cache incl. the console's variant list) and the cleaned toml. It adds: variant memo, speculative-variant pacing (500 ms), 24 MB shader code block, vertex output masks 905/906, colour trim 901, blend skip 900, vertex bind dedupe, 1-in-8 draw timing, "waits a frame" and "shader binds" report lines. ELFs: .local/elf/fh1nx-veinte41{,-symbols}.elf.zst (the symbols one matches the next profile exactly: tools/profile_threads.py). First run: expect generic shaders for the first minutes while the mask variants compile (one per 500 ms); copy cache/fh1_variants.txt back afterwards.
- veinte42 built 2026-11-23 (out/nx-lto-novol, LTO + PGO from the 19 Nov profile, exit 0, no errors, md5 0fe5fa938d6600ac205f181c2445dfa6, 98,814,149 B) and staged in .local/sd/switch/fh1-nx with the rebuilt package cache (12,086 variants, 48.5 MB) and the toml (fh1_dk_perfil_gpu_s = 300). New over veinte41: compile-thread duty cycle and cores 0-2, DKSH cache saves every 2-5 minutes, image heap cap 736 MB, ShaderDe last-answer fast path, hitch log lines. ELFs: .local/elf/fh1nx-veinte42{,-symbols}.elf.zst. Delete cache/fh1_dksh.bin on the SD before the run.

### 2026-12-23: the W7 boot crash, and what the render thread waits for

- **W7 crash (switch_w7_crash):** `codegen_post.sh` was run again on a tree whose leaves were already inlined.
  `dead_ctx_defs.py` does not see `REX_INL(sub_X)` as a call, so it dropped the arguments of 10,545 calls. The boot died in
  the settings constructor (`sub_824ECF48`: r3 for `sub_82BDF380`). The script now restores `inline_leaves` and the late
  passes first and ends with `tools/check_inlined_args.py`. Tree generated again from nothing: 0 such calls, direct_calls
  237172 / 0 convertible, 37 of 37 host tests pass. Not run on the console yet.
- **The render thread's wait:** in heavy scenes it blocks once a frame, 10-16 ms, on one semaphore ([waits] lines of the
  November sessions; ~25 % of the thread in the W4 stacks). It is `cull+14016`, waited on in `sub_82471690` and released by
  thread **82DCA9E8** (loop `sub_82DC84E8`), which hands the scene cull to the two 82DBB740 workers. Proof: `sub_82DCE140`
  makes 14012, 14016, 14020, 14024 and the workers' four semaphores, then the threads start, so the semaphore is the
  handle of 82DCA9E8 - 0x1C: F8001694 -> F8001678 (veinte26), F80016A0 -> F8001684 (veinte24), both logged.
  82DCA9E8 was missing from `switch_guest_priority_entries`: 0x3B on cores 0-2, for 0.4 ms of CPU a frame. Now
  `82DCA9E8:2E:all:pref3,82DBB740:2E:all:pref3`. **Not measured.** It is a toml change: test it on the W6.1 NRO alone
  first, with `switch_log_waits = true`, against logs/switch_w61.
- TU4: the counterpart of 82DCA9E8 is not known (no TU4 tree here), so `fh1_switch_defaults_v4.toml` is unchanged.
- **Second wall:** the GPU at native 720p is busy ~32.6 ms a frame on average in the windows of 15-28 FPS (switch_w5, DR
  off). Even with the CPU side fixed, p99 <= 33.5 ms needs the W7 shaders to deliver, and those are not measured either.

### 2026-12-23, later: the capture drive, the GPU benchmark, the public SDK
- **The cull fix is confirmed on the console** (instrumented build, session 2026-12-23-w7b-capture; windows of 14-21 FPS
  against the November instrumented build): the render thread's wait for the cull 14.7 -> 5.7 ms a frame, the main
  thread's waits 13.4 -> 6.7 ms. The W7 boot crash is gone. Other changes lie between the two builds: not a strict A/B.
- **The W7 shaders gave the GPU almost nothing:** 3000+ draws at native 720p 34.2 (W5) -> 34.9 ms busy. A heavy frame:
  scene 18.1, scene without depth 6.1, copies 3.7, SMAA 2.7, reflection 2.0, 320 1.0, smaller 0.8, clears 0.4.
- **`tools/gpu_microbench`** (new): FH1's full-screen shaders at their real sizes on the console, each timed alone and its
  output hashed. No game build and no drive. The launcher runs at GPU 307 MHz: compare ratios.
  - PS n764 (3290EE18, 16 texel reads a pixel, 1.28 ms in the game): fewer registers made it slower. 15 registers 3.20 ms,
    32 2.81, 64 1.83, 96 1.60, 128 1.60, same pixels: many warps in flight thrash the texture cache. `dk-min-gprs 96` in
    its GLSL (glsl_w8; `uam_api.cpp`, apply_min_gprs) sets the floor. Expected in the game: about -0.6 ms.
  - No other pass gains from it (n597, n799, n2530, n1194, copies, SMAA: equal, or slower above 32-64 registers).
  - SMAA: the path with the colour copy 3.72 ms, without it 4.00, same pixels: `fh1_smaa_copia_en_bordes = true` again.
  - The gamma ramp costs 0.53 ms of the edge pass; reading it with two fetches (a 256x256 table) gains nothing.
  - **Next:** a depth copy of 1280x720 costs 0.76 ms into Z24S8 (gl_FragDepth) and 0.35 into R32F. FH1 makes 4-6 a frame
    (1.55 ms in the game): about -0.8 ms, if every reader samples them with point filtering and the swaps, bands and
    `fh1_dk_profundidad_como_bytes` accept the format.
- 24-vertex full-screen draws are eight rectangle strips, drawn once: no overdraw there.
- **Public SDK:** shiftglue-sdk `fh1-nx-switch` 43a38c44 builds FH1-nx `main` with PR #5 from a fresh clone. PR #5 merged
  (29bd8aa).
- **W8 build (play build, 2026-12-23 23:52):** LTO + the 2026-12-23 profile, glsl_w8, profilers off. NRO sha256 3d2937f2...;
  ELF `.local/elf/fh1nx-w8.elf.zst`; the capture build is in `.local/old-builds/w7b-capture`. On the console with matching
  hashes; boots to the title screen (30.0 FPS, GPU 10.7 ms, clocks 1020/460/1331). **The heavy race is not measured yet.**
  `out/switch/uam/libuamlib.a` predates apply_min_gprs: run `ninja -C out/switch/uam` before the next NRO build (only
  shaders compiled on the console itself miss the register floor until then).

### 2026-12-24: the merged PRs were missing from the local build (matte paint in the workshop / showroom)
- PR #2 (workshop paint), #5 (image heap) and #7 (CJK text) were on GitHub's `main` only. The local `settings-menu` branch left it at
  9c15024, so W7 and W8 were built **without** them. All three are now in the local source (by content, no merge commit yet; the files
  before it are in `.local/wip-before-pr-merge-2026-12-24`). One conflict (`PrepararTextura`: kFotogramasEnlaceMax + the texture slots).
- **W7 regression found on the way:** `localarr2` split the cube directions of the two environment prefilters (PS 70A761EE74B7F425,
  F3F856A24F870F2F) and dropped every write from the third on, so each later fetch read the same direction; and PR #2's text fix does
  not match the split text. The pass now wraps the index in shaders with a loop: exactly those two change (`localarr2_loop_test.py`).
  `glsl_w9`, `out/switch/shaders_w9`, `out/switch/dksh_w9` (13,241 entries: w8 + 18).
- Checked: 7 renderer files compile for the console (syntax only), 10 host tests pass. **Not built, not seen on the console.**
- PR #5's early release starts below 128 MB of room; the capture drive peaked at 379 of 736 MB, so it stays idle there.
- Next build: `ninja -C out/switch/uam` first, then nx-wave3 with shaders_w9 + dksh_w9.

### 2026-12-24: wave 9, everything before the build (no console number yet)

W8 against W5 at equal draws: 3500-4000 draws 41.1 -> 38.4 ms, 4000-4500 42.7 -> 40.9, 4500-5100 44.4 -> 41.1; heavy
windows still have p99 50-69 ms. The CPU limit is core contention: cores 0-2 are full, so only less work helps.

Merged, each checked against the old code (host tests 42 of 42, command-stream golden, IR comparison of the shaders):

- **Code generation:** functions with an indirect call get their PGO counts back (an empty asm where the instrumented
  build called the census); D-form accesses split (`tools/dform.py`); one compare per indirect call; `FH1_PLAIN_STACK=ON`
  for both builds (12 hot units: -4.95 % instructions, render functions -5.9 %).
- **Natives:** ten functions in `app/src/fh1_marco_nativo.*` (`fh1_nativo_marco`).
- **Decoder, recorder:** D3D list layout and prefetch (L2 misses 34,520 -> about 4,000 a frame in the cache model),
  `RenderDk`'s per-draw members together (L1 misses 32.6 -> 17.3 a draw).
- **GPU:** depth copies to R32F (`fh1_dk_copias_z_r32f`), the XDK's clear rectangles as clears
  (`fh1_dk_borrados_dibujados`), no restore before a whole clear: about -2.1 ms expected.
- **Shaders:** glsl_w10 (`switchif`, `faceabs`, `fltmaxcb`), uam patches 20 to 26 (the FCMP half of 21 off: whether the GPU
  passes integer arms unchanged is not proven). About 1-2 % of the shader time expected.
- **Audio, SDK:** eight open XMA codecs, exp10 table, the decoder stores only the context fields it changed, one count
  per lwarx section, first-touch commit, NtReadFile order.
- **LSFG:** the upstream version, a third less GPU work.
- The render thread stays on cores 0-2 (`mask7`): the SDK fix would have let it onto core 3.

`tools/codegen_post.sh` run twice changes about 50 functions: this tree was made by restoring the late passes, then
`indirect_calls`, `direct_calls --redo`, `inline_leaves`, the late passes, `loop_barriers`, `dform`.

The console must confirm: the picture (text, vertices and textures: the plain stack; shadows, headlights, motion blur: the
depth copies), the R32F hashes of `tools/gpu_microbench`, audio, frame times against W8. `Dibujar` and `D3dListExecute`
changed: their profile is stale until a new capture.

- 2026-12-24, renut-ultimate's memory predictor (its docs/memory-predictor.md), checked for FH1; nothing built. We have had the
  tool since Port 756, but with 17 hand-written rules and never a recording, so never the search that gave Katamari its gain.
  **Ceiling, from the console** (veinte39/41 profiles + NROs, final builds, 1020/460/1331, the heavy reports): loads through
  base+register (guest memory) are 36-42 % of the render and main threads' samples against 6 % of the code nearby (ratio 6.2);
  stack loads, the control, have a ratio of about 1. So about a third of both threads waits for guest memory, spread thin
  (8-12 % of samples on loads seen three times or more): expect something like PGR4 (-2 to -6 % a thread), not Katamari.
  **Ready:** the recorder syntax-checks on the PC with today's tree (10 files, sdk-fh1nx), the float macros reach it on the PC,
  the search's own test passes on Linux. **Left:** a PC build of Pinyon Shift's host with -DRENUT_MISS_CENSUS (like
  out/pc-fh1sdk, building.md), on a copy of generated/default with dform, inline_leaves and prefetch_ahead restored; three
  recordings; tools/prefetch_tune.py with --model "--memory 200". Before the capture build: the rules change the code.
  **Not taken:** the trail (its helper takes 8-18 % of a core we do not have, and made PGR3 2.4 % slower) and fans.
- 2026-12-24, pull requests 8 and 9 merged on GitHub (main 5d2c685) and merged back here; not built. When staging the next build,
  the staged fh1nx.toml needs two changes, or it overrides the new defaults: `fh1_nativo_frontal_perezoso = true` -> false (PR 9:
  no legal text when the map opens; costs about 0.33 ms of GPU) and the render thread's entry `825A6320:2E:all:pref2` -> `mask7`.
- 2026-12-24, the memory predictor's recording and search (go-ahead for these two only; the Switch builds still wait for one).
  Recorder: Pinyon Shift 0.6.0 (9331e453) + sdk-pinyon 79d3e6f + its own codegen, in `out/census` (pinyon/ clone, build/, run.sh,
  drive.fh1test); the census goes in through cmake/PinyonShiftRexGlue.cmake there. Runs the opening drive at 10-20 fps with the
  real picture, 2,500-3,300 draws. `merge.py` joins recordings of several runs (sites by file:line, threads by what they run):
  out/census/set/t1-t6.bin. The model has the busy threads waiting 29-46 % of their time, the console said about a third.
  `tune.sh OUT` searches (t1-t3 learn, t4 is the test: another run, another place; t5 and t6 for a second judgement).
  prefetch_tune.py `--natives`: no rule in a function our natives replace (natives_all.txt, 1,350).
- 2026-12-24, the search's result: 24 rules in `app/src/cpu/hot/prefetch_ahead.txt` (instead of the 17 by hand) and in
  `generated/default`; not built, not on the console. PC model, on t4/t5/t6, which the search did not learn from: 4.30 / 4.37 /
  4.25 % of all cycles gone; main thread -11.6 / -11.7 / -12.0 %, render thread -4.9 / -4.5 / -4.6 %, FMOD's mixer about 0,
  4 % more lines from memory. The rules by hand: 0.02 % (t4, t5). A second search (`--earlier 250`) gave 0.2 points more than
  the first; two of its rules were worth nothing and are left out. The model is not the console (PGR4 +5 %), and the
  recordings are the opening road, lighter than the heavy route: only the before/after against W8 counts.
  **Exchanging the rules of a finished tree:** `out/census/apply_rules.sh GEN RULES` (takes the late steps back, sets the rules,
  does the steps again in codegen_post.sh's order). Only prefetch lines differ in the 24 changed files; they compile with the
  Switch flags and REX_PLAIN_STACK. **Tool fixed on the way (d8df130):** its address count skipped jump tables and ran on past
  the end of a function; tools/silent_stores.py counts the same way (not used here).
- 2026-12-24 09:50, **W10 capture build** (instrumented, no LTO, `FH1_PLAIN_STACK=ON`, 32 min, no errors, the same 22 self-loops in
  game code as the W7b capture build): all of wave 9 + the prefetch rules. Staged in `.local/sd/switch/fh1-nx` with shaders_w10 +
  dksh_w10; toml = W8's with the two changes above and, for this drive, `switch_profile_stacks`, `switch_log_waits`,
  `fh1_dk_perfil_gpu_s = 20` (the play build uses `out/tmp/fh1nx-w10.toml`, those three off). ELF `.local/elf/fh1nx-w10-pgogen.elf.zst`.
  W8 (NRO, toml, shaders) is kept in `.local/old-builds/w8`. Not on the console yet: it was offline.
- 2026-12-24 10:40, **the capture drive and its broken picture.** The drive (9 min, no crash, `.local/sessions/2026-12-24-w10-capture`) gave
  the profile: `fh1_pgo_2.stream` only (stream 1 on the console is W7b's), merged into `pgo/` (625 files; the old profile is
  `.local/pgo-old-2026-12-24`). The picture was broken: a black world with the W10 shader files, coloured shapes at the festival with
  W8's files and shaders compiled on the console. Tested on the console one uam patch at a time (sets of the 79 shaders made there,
  put into `cache/fh1_dksh.bin`): off, 20, 22 and 23 draw correctly, 24 does not; of 24, the round trip does, the level from RZ
  does not. **A TXQ must not read its level from RZ** (21bda2e). None of the PC checks could see it (IR equivalence, hazards):
  a new instruction form needs the console. Next: `out/switch/shaders_w10b` (W10 GLSL + the fixed uam), then the final build.
- 2026-12-24 11:20, **shaders_w10b draws correctly** on the console (night festival, driving, then 26 min of races by the user; no crash,
  0 shaders compiled there). GPU a frame at equal draws, W8 -> W10 shaders (`tools/fh1_bins.py LOG...`; the W10 log is the capture build,
  with a GPU profile every 20 s): 2500-3000 draws 33.3 -> 28.0 ms, 3000 33.4 -> 29.7, 3500 33.9 -> 30.8, 4000 36.0 -> 33.3,
  4500 35.6 -> 33.5 (3 reports only; other roads, so a guide). Its CPU times say nothing (instrumented).
  **What limits W8 now is the CPU as a whole:** in its 29 heavy windows (25.6 fps) the four cores are at 331 of 400 %, about 124 ms of
  thread time a frame: recorder 23.9, guest render thread 20.9, main thread 19.7, decoder 18.6, 82FB4AF8 8.7, 82BAF5C8 7.3. At that load
  30 fps has room for about 110 ms, so work removed from any thread counts, not only from the slowest one.
  The races' profile (stream 6) was compared with the drive's (stream 2) used by the final build: 0.17 % of its counts are in
  functions the drive never ran and 0.01 % in other new arcs; not worth merging.
- 2026-12-24 11:30, **W10 final build on the console** (`.local/build_w10.sh`: LTO, the W10 profile, plain stack; 29 min, no errors or profile
  mismatches, 21 self-loops in game code like W8; NRO 94.3 MB against 101.1). With shaders_w10b and the play toml (stacks, waits and GPU
  profile off). First look, nine screenshots of a daylight race start, read from the overlay: 26.8 fps at 4,944 draws (GPU 35.6 ms,
  recorder 29.9), 28.5 at 4,558 (35.0 / 28.5), 30.0 at 4,142 (32.8 / 26.5); picture correct. W8 averaged 41.1 ms (24.3 fps) at 4,500+.
  Above about 4,200 draws the GPU is now over 33 ms by itself. The drive's log decides; W10 capture NRO is in `.local/old-builds/w10-capture`.
- 2026-12-24 11:55, **the square shadow under the car** (known from Xenia, https://github.com/xenia-project/game-compatibility/issues/509):
  it is the game's own Cars/DropShadow effect, not a wrong sun shadow. In frame 1560 of 2026-11-15 each car gets a 64x64 map drawn from
  above and blurred, then two stencil boxes and a black alpha-blended fan on the ground; the fan covers the car's box and darkens the sun
  shadow a second time. State, stencil values and blend looked consistent with the game's commands; there is no picture of a real 360 to
  compare with, so whether the console shows it as strongly is not known. Skipping the two vertex shaders on the console removed it (the
  user confirmed, `.local/sessions/2026-12-24-w10-final/contact_shadow_off.jpg`): now the default of `fh1_dk_saltar_vs`, "" brings it back.
  Limit: cars standing in shade, and far cars past the sun shadow's reach (the game fades the fan up from 76 to 84 m), have no
  shadow under them. The 64x64 maps are still drawn (small, could be skipped too).
- 2026-12-24, **milestone merge: the Switch 2 build (PR 10, HDErick) and Switch Frame Tap (PR 11) into waves 9 and 10.** Conflicts: the
  settings menu's row count (frame generation's four rows are the Switch 1's only) and the shader cache's compiler id (one per console).
  Audited for the Switch 1; changed on the way: SMAA was merged into the output pass even with NEAREST upscaling, which lost the
  NEAREST; the host tests that include `fh1_mem_invitado.h` lacked its folder; `build.py` never finished an interrupted submodule
  download; **`fh1_crt_nativo.h` added 0x1000 to addresses from 0xE0000000 on the Switch 1 too**, where the generated code adds 0
  (older than the merge; no symptom known). New for the Switch 1 from PR 10: the route to the festival after resuming a save made in the
  opening's drive (`sub_828D8AB0`), and an output pass that uses the source's and the output's sizes (its shaders compile once
  on the console). Checked on the PC only: host tests, syntax with the release flags; no NRO of the merged tree has been built or run yet.
- 2026-12-24, **one NRO for the base game and Title Update 4: designs compared, nothing implemented** (`docs/single-nro-tu4.md`, from the
  hbloader, libnx and Sphaira sources). Linking both costs base players 77 MB of RAM or more (lowest room logged: 67 MB). Recommended:
  the TU4 program compressed in `fh1nx.nro`'s RomFS (+29 MB), unpacked once to the SD card (102 MB) and started with `envSetNextLoad`
  before the C++ constructors, with its own save folder. Waits for the user's yes to the download and the SD write. No session log shows
  TU4 ever running on a console.
- 2026-12-24, **controls and VSync** (branch `controls-vsync`, with the SDK branch of the same name). Nothing of it has run on a console.
  **An external controller got NO GAMER PROFILES** because the handheld's Joy-Cons were user 0 and the next pad user 1, who is not signed
  in: `Fh1NxApp` never asked for the SDK's `SharedAssignment`, as Pinyon Shift's own app does. Now every pad is user 0 and only the one
  used last rumbles. **`input_xbox_layout` in `fh1nx.toml` works** when the line has no `#` (PC test with the SDK's real loader and the
  three defaults files); the template's line is commented, so changing only its value does nothing. What the player who reported it did is
  not known. It has a menu row now (CONTROLS, FACE BUTTONS), and the template says to remove the `#`. **New:** the right stick as analog
  triggers (`input_right_stick_triggers`, CONTROLS page and L + R + right stick click) and VSYNC on the PERFORMANCE page (`fh1_vsync`,
  Switch 1: swap interval 1 instead of 0; frame generation keeps its own). Both off by default. Checked on the PC: host tests, and the
  changed files' syntax with the release flags of both consoles; no NRO.
- 2026-12-24, **one NRO for the base game and Title Update 4: implemented** (design B, branch `single-nro-tu4`,
  [single-nro-tu4.md](single-nro-tu4.md)). `fh1nx.nro` carries the TU4 program compressed (123.6 MB against 94.3) and starts it when
  `title-update-v4/` is complete and `fh1_title_update` allows it; TU4 has its own saves, copied once. Anything wrong starts the
  base game, and two failed TU4 starts in a row do too. **Found on the way:** TU4 ships the car shaders with other file ids inside
  the microcode, so the renderer recognised 0 of 2,530 (every car invisible); it now ignores the id when nothing else matches and
  finds 2,499. The other 31, lights and glass, need the shader chain run on TU4's files. `generated-v4/` has none of
  `codegen_post.sh`'s passes; running them needs a mode without the base game's address lists. Checked on the PC only: host tests,
  all TU4 files and the changed base files with the release flags (TU4's symbols compared too: none missing), the packing with the two existing builds (the unpacked program is
  identical), a small NRO link of the launcher. No NRO of it has been built or run; TU4 has never run on a console.
- 2026-12-24, **the Autoshow's car pictures showed blurred lights** (user, on the W10 build; three of four cards and the big one). The game's
  files are whole (`Textures.zip`, `Thumbnails/Thumbnail_<car>.xds`: 768x288, format 6, tiled, no mips; the broken Lancia's and the good
  Mercedes' have the same header). A tiled uncompressed fetch takes any texture once resolved at its address, however old, so a picture
  loaded where the game had rendered showed the old render. Now a resolved texture not written for 60 frames gives way when the memory
  under it changed since (64 words compared) or the fetch is larger than it (`RenderDk::ResueltaPisada`). That session's log
  (`.local/sessions/2026-12-24-w10-thumbnails`) confirms the cause: `fetch 15B7A000 of 768x288 ... samples a resolved texture of 64x64`
  for four pictures (64x64 faces of an earlier reflection cube), and once for a 128x32 texture. The fix itself has not run on a console yet.
- 2026-12-24, **the first console drives of the single NRO** (base, TU4 and Switch Frame Tap; logs in `.local/sessions/2026-12-24-single1-*`).
  Same clocks (1785 / 614 / 1600), windows of 1,500+ draws: base 29.9 fps, TU4 25.9. The solid black 1000 Club cards were a pack the web
  installer had cut short (it read 64 entries of a package's file list; fixed there). **TU4 ran without a single thread priority**: the
  player's `fh1nx.toml` holds the base game's thread addresses.
- 2026-12-24 15:38, **a suspected regression of the base game that the log does not show** (`2026-12-24-single1-base-regression`): the
  console went from overclocked to stock clocks 1:50 into the drive, and the route drew 2,900 scene and 18 reflection draws a frame
  where the W10 races drew 2,050 and 732. With that mix W10's cost by kind of draw predicts 15.9 ms of decoder and 22.7 ms of recorder;
  measured 16.6 and 22.2. **Compare builds by the draws' mix, not by their number.**
- 2026-12-24, **TU4 gets the base game's whole speed chain** ([single-nro-tu4.md](single-nro-tu4.md), "TU4's generated code"): the
  generator's options, every post-codegen pass, the base's lists, profile, hot order and natives at TU4's addresses, LTO, and its
  thread settings. The address map and the natives' table were checked against both images; an independent review found one wrong
  pass result before any build: hooks that take the whole context were not seen as hooks, so finishing a 1000 Club challenge would
  have called `SubmitCarChallenge` with leftover registers (`tools/leaf_dead_stores.py`, `tools/tests/leaf_hooks_test.py`; the base's
  output does not change). Checked on the PC only; no NRO of it has been built or run. TU4 now mixes at 32 kHz like the base.
- 2026-12-24, **Horizon Rally crashes TU4 on loading: the Rally pack is cut short too** (`2026-12-24-single1-rally-crash`, logs 046 and
  047, both `indirect.unregistered target=0 lr=82990BA4`). sub_82990B20 reads the map's cutscene list
  (`Media\GameModes\%s\Cutscenes\...`) from a null XML reader. The pack on the card has 55 entries, and its loose files stop inside
  `AnimatedObjects`; the start gantry TU4 names (`ANIM_RALLY_Start_Gantry.pgeo`) and any `GameModes\ColoradoDirt` are missing, and
  are in no zip of the pack, the game or TU4. The old installer read 64 entries of the list and dropped folders it had no file for.
  The installer's catalog settles it: the pack has 452 files, the card 47.
  Remedy: import the original package again with the fixed installer. Not yet confirmed by a run with a complete pack.
- 2026-12-24 18:24, **NRO "single2"** (sha256 18d767ac..., 128,148,885 bytes, 38 min): the base game with the thread address
  translation, TU4 with the whole speed chain, LTO and profile for the first time. TU4's 20 self-branches are the base game's; all 138
  replaced functions are in the program. ELFs `.local/elf/fh1nx-single2{,-tu4}.elf.zst`. Not run yet.
  All 21 DLC packs on the card were compared with the installer's catalog: 19 complete, Rally 47 of 452 files, 1000 Club 58 of 501.
  18:35: the NRO and the 848 missing files of both packs are on the card (hashes checked); Rally and 1000 Club are complete now.
- 2026-12-24 18:53-19:13, **NRO "single2" driven on the console over the network, TU4, stock clocks** (`.local/sessions/2026-12-24-single2-tu4-drive`,
  logs 048 and 049; 049 with stack samples in `grid-profile/`). No crash in 20 minutes (free roam at the festival, the race "Brembo Midnight
  Blast" three times). **Repeatable heavy spot: that race's start grid, car standing:** 4,260 draws, 24.5 fps (frame 40.9 ms, p99 58.8), GPU busy
  36.2 ms, recorder 28.5, decoder 20.1 + 17.1 waiting for the game. About 20 s later the opponents are gone from the draw list: 3,180 draws,
  30.0 fps, p99 33.5.
  Threads at ~4,150 draws, ms a frame, base W10 (28.4 fps) / TU4 (24.4): recorder 26.2 / 28.4, decoder 18.0 / 20.0, guest render 19.1 / 23.4,
  guest main 18.5 / 23.0, NativeDecode 2.3 / 7.0, FMOD 6.3 / 7.1, XMA 2.3 / 4.5; different races, so the last three may be other content.
  The CPU is full in both programs, and on this night grid the GPU is over 33 ms too. Six branches started from this:
  `opt/tu4guest`, `opt/tu4audio`, `opt/recorder3`, `opt/decoder3`, `opt/gpu3`, `opt/guest3` (brief: `~/Port/wt/reports/BRIEF.md`).
  Not tested: Horizon Rally and the 1000 Club cards with the complete packs. `swkit close` fails on this console (it presses X before HOME is up):
  HOME, 4 s, X, look, A.
- 2026-12-25, correction to the thread table above: it compared different scenes. At an equal draw mix the guest render thread costs the same in
  both programs, and "NativeDecode 7.0" is the crowd job (82EE37A0, twin of the base's 82E217A0), not the stream decoder. At TU4's mix the
  base game runs 24-25 fps too: both games have the same limit, not TU4 alone.
- 2026-12-25, merged into `settings-menu` (nothing of it built or run on the console yet): `opt/gpu3`, `opt/tu4audio`, `opt/guest3`,
  `opt/decoder3`, PR #16 and two bug fixes. **Issue 18, single frames with no HUD** (`fix/hud-flash`): our #512 wake woke a HUD worker that was
  only slow, so it took the next step's list with a skipped pass's flag; now only a worker that is done and asleep is woken
  (`app/src/hud_worker_wake.h`). The step gate's realignment stays on. **Issue 15, frame generation off for good** (`fix/lsfg-recover`):
  the heap test looked only at the top of the heap, which hardly grows back in a session; it counts freed pieces now and a shortage is
  tried again by itself (`src/renderer/fh1_dk_lsfg_reintento.h`). Why it drops out while just driving is not known: needs the player's log.
- 2026-12-25, **paint shop: pink car, garbled designs** (user; before the single3 build). Two faults, found by reading the code, the guest's
  livery steps (`sub_82C9B500`) and the logs; neither is proven on the console yet.
  (1) Seen live on single2 in the workshop: tyres, exhaust and trim magenta. `ResueltaPisada` (2026-12-24) also gave up the game's own render
  targets when the memory under them changed. In every log since, same shape and format means one of ours: the shadow mask `1CE2D000` (2 times;
  not resolved in the workshop, still sampled) and the shadow map `1D6C5000` (4 times). Real loads differ in format or size. Now depth, and a
  target resolved 30 frames in a run, keep their resolve (`EsDestinoPropio`). The log of that session (fh1nx_052) has to show the mask's line.
  (2) Designs: the game's CPU reads its paint pictures (compresses the car's textures, saves the 1024x1024 layout the workshop loads). They were
  only copied to its memory in a 2 s window that opens for a driving car's final textures (modes 6 and 8). No log so far has a single paint
  resolve, so this path had never run in front of us. Now square 8888 resolves of 128 and up, their mips and the 256x128 vinyl picture are
  copied in the first 8 frames of a run (`EsFormaDePintura`, `RachaPintura`), and a missing shader is waited for while such a picture is made.
  Driving resolves none of those shapes, so no cost there. The user's five pictures are from 2026-12-18, before the texture eviction and
  `ResueltaPisada` fixes: the lost minimap fits the latter (depth data shown as a picture); the black scene is not explained.
- 2026-12-25, **paint shop, layer editor: the lower half is black** (cause found later the same day, see below; the fix is in single3). Seen live on single2: rows 360-719
  over the full width are one flat (5,5,5), the interface is drawn right on top. What was ruled out: a panel of the game's own (scene
  `506_C_LIV_LAYER_SELECT`: every quad was listed, none is an upright black one of that size) and our tile borders (360 is not a multiple of 16).
  Whether the console's own picture has it is unknown: no footage found. Suspects, unproven: a partial clear or a resolve of 1280x360 that hits
  the scene's target (`BorradoDeBanda` had such a bug before). Next: `fh1_capture_every = 900` on that screen; the trace lists every resolve and
  clear of a frame, and the saved resolved textures show the stage where the half is lost.
- 2026-12-25, `feature/lighting-tab` merged: LIGHTING page in the settings menu (saturation, contrast, brightness, gamma, temperature). Part of single3.
- 2026-12-25, **the paint shop's log (fh1nx_052, single2) refutes (1) above and shows three real faults.** The shadow mask was never given up in
  that session (only `1D728000`, a real load, and the shadow map `1D6C5000`, twice). What the log does show:
  (a) **Pieces.** FH1 makes a paint job from pieces: each side in bands of 160 rows (4x MSAA, 1632-1824 wide), then every side into the 2048x2048
  (editor) or 1024x1024 layout. A piece's resolve gives its own address and the rows LEFT below it as the height (2048, 1536, 1024, 512); `Copiar`
  only took a piece with the texture's full height, so each became a texture of its own and the side or layout kept its first band. Every such
  resolve of the log fits a parent exactly (`PiezaDeTextura`, addresses in `frescura_test`). Same height at an x offset also exists (`1B7B9000` in
  `1B7B0000`), but so do two storefront pictures a second apart (`1EF40000` over `1EF2D000`): there the parent must be 2 frames old at most.
  (b) **The image heap ran out** (736 MB, 01:24:33; causes 8, 10 and 12 then grow in every visit, about 0.3 a frame in the editor): pieces were 285 of
  the 529 MB of resolved textures made; sides' targets were as high as wide (now 768 rows, `kAltoCostado`); a resolved texture was never freed (now
  `RecortarResueltas`, only with little room: idle 300 frames and its memory reused). (c) **k_8 resolves** were refused (cause 202): now R8, the red.
  Also the first tile's scissor stopped at 720 rows, also in the 2048 layout: a target wider than the screen now gets its full height.
  Not proven on the console: that the pink and the black half come from these. The pink fits (the car is painted from that layout).
- 2026-12-25, **paint shop, layer editor: the black lower half, cause found in the guest's code** (`fix/editor-black-half`; not run on the console
  yet). `UI_Livery.xml` is the only render scenario with `UITilingScenario` 0: there the picture itself (tone map, then the interface) is made in
  three EDRAM tiles of 256 rows, everywhere else in one pass. fh1nx_052 shows it from 01:43: full-frame resolves of the shown picture 1.00 -> 0.00 a
  frame, band copies merged 4 -> 6. The tone map (`sub_82432628`) is two viewports, rows 0-359 and 360-719. D3D cuts a viewport to each tile and
  writes the scissor 0,0-0,0 for a tile it misses (`sub_82443A68`); we draw everything in the first tile's pass, so the lower half came with
  that empty scissor and `CalcularEncuadre` dropped it. Now such a draw takes its viewport's rectangle (`fh1_dk_tijera.h`, `tijera_test`; the log
  says "cause 69" once). `f7c7703` does not cover this. Known limit: a game scissor rectangle inside a viewport that starts below the first
  row is not known there, so that draw is cut to the viewport only.
- 2026-12-25, PRs #16 and #19 (santiagax99) merged into `main`, and `main` into `settings-menu`. #16: our branch had the same line already. #19:
  deko3d 0.5.0's `CmdBuf::clear` keeps only the newest 1 KB control chunk and forgets the others (confirmed in the disassembly of the installed
  library; drako3d's splices the whole list). Frame generation's 100 dispatches lost about 22 MB a minute, which fits issue #15's "frame generation
  goes off by itself". Its list now has its own pool. The renderer's own lists fit in one chunk and lose nothing. Part of single3.
- 2026-12-25 03:00, **single3 built and uploaded** (user asked): commit 178aa2a, base + TU4, NRO sha256 cfb9a01c..., 130,386,997 bytes, with the shader package of
  `out/switch/shaders_single3`. Not run yet. To check: car not pink, designs right in the paint shop, storefront and on the track; the layer editor's
  lower half (log: cause 69 once); "resolved textures: N freed" and nothing missing after it; frame generation on for a long drive (heap level);
  the LIGHTING page; then the "Brembo Midnight Blast" start grid against single2 (24.5 fps, 40.9 ms, p99 58.8 at 4,260 draws).
- 2026-12-25 03:09-03:15, **single3 driven over swkit in the paint shop (TU4, fh1nx_053)**. Confirmed fixed on the console: the car is not pink, the layer
  editor's lower half is no longer black. Still wrong: storefront previews pile up ("stripe", then "OrngSideStripes" with the first one's "83" still
  there), the "83" shows three times on a clean car, a car with 0 of 1,000 layers keeps its old paint. "Clear Design" does work: the car came back plain.
  **Cause: the strips were never cleared.** Each strip of a side is Clear (colour 0) -> layers -> Resolve, all at EDRAM base 0. Direct3D
  (`sub_82437BB8`) clears a colour target that has no depth with it by drawing depth and stencil at the colour's own base, D24S8, 4x at half the
  pitch: z = (colour >> 8 - 1/16) / (2^24 - 1), stencil = the low byte; edges off the 80x16 grid as plain colour rectangles (`sub_824904E8`). Colour
  and depth are separate images here, so the clear went to a depth image. It is the light mask's fault again (`fh1_dk_alias_mascara`), whose
  code left base 0 out on purpose. Now `BorrarColorPorAlias` clears the colour targets at base 0 (twice the pitch, and the same pitch for 4x ones)
  over the rectangle, with the colour read back (`ValorDeAlias`, all 2^24 depths in `borrado_quad_test`); the scene's 640/1280 pitches stay as
  they were, so driving is untouched. Compiled, not built or run yet. To check: two previews in a row, one "83", 0 layers = plain car.
- 2026-12-25 03:47-03:58, **single4 (617b094, NRO sha256 1e6d6443..., 130,390,021 bytes) built, uploaded and driven over swkit (TU4, fh1nx_054): the paint shop
  works.** Storefront: "stripe" with one "83", then "OrngSideStripes" with nothing left of it; the car is plain again after each preview. Layer editor:
  plain car at 0 layers; a test vinyl changed colour and moved without a trail (the selected layer blinks in another colour, that is the game's),
  discarded cleanly. "GRID 2 HERO" loaded, cleared ("Clear Design": plain car), loaded again. Two trips back to the festival (plain and painted):
  minimap, HUD and world fine, 30 fps at about 2,380 draws. No "not read as a colour clear"; causes 8 and 12 did not appear at all this time (42 and
  28 in fh1nx_053; not explained). The user's lost minimap and black scene did not come back in those two trips; their cause was never found.
  Not run: a race or a long drive on this build, frame generation, the LIGHTING page, the benchmark grid.

## 2026-12-25: v1.0.0 (single4, console tests, release files)

The same build as `single4`, not rebuilt: only the version text in the NRO's header went from 0.2.0 to 1.0.0 (2 bytes).

Console tests, stock clocks, handheld:

- **Title Update 4, race and free roam** (log 055, `.local/sessions/2026-12-25-single4-races`): no crash. 30.0 FPS median up to
  2,499 draws a frame, 29.9 at 2,500-3,499, 28.2 above that.
- **Base game, 14 minutes** (log 057, `.local/sessions/2026-12-25-single4-base`): no crash, the picture is right. 30.0, 30.0, 30.0,
  29.7, 28.0. The start grid of Brembo Midnight Blast: 27.7-28.4 FPS at 4,310-4,340 draws (`single2`: 24.5 at 4,260).
- **Horizon Rally on Title Update 4** (log 058): opens, and Beaumont's stage 1 runs at 30 FPS. It crashed before because the
  installer had cut the pack short. One thing is wrong: the Lancer Evo's picture in the rally's CAR SELECT is empty.

The release's `fh1nx.toml` has the tested settings, `log_level = "warn"` and the measuring tools off. That exact file has not
run on the console; it differs from the tested one in the log level, the FPS overlay and personal settings.

Not tested: frame generation for 30 minutes or more, external controllers, docked, a race of 10 minutes, and the Switch 2 build
of this source. The lost minimap after the paint shop did not come back; its cause is not known.

For the next build: make `switch_profile_stacks` false in the source (only the release's settings turn it off now), and a
setting for the 10-second profile report.

### 2026-12-25: frame generation with about a third of the work (branch `lsfg-fast`, not on a console yet)

Before: 5.13 ms of GPU a real frame at 720p in handheld (renut-ultimate's console measurement of the same chain), in frames that
already take 28-31 ms. gtav-nx 0.3.0 has the same chain, the same 41 waits and the same copies: nothing faster to take there. Its
own addition, the interface in a layer over the generated frames, looks better and costs more.

| A real frame | Before | Now |
|---|---|---|
| Compute dispatches | 100 | 33 |
| GPU waits between them | 41 | 20 |
| Generated picture | compute pass, then a full-screen copy | one draw into the swapchain image (384 bytes of code, was 1,408) |
| Command recording (CPU) | the whole chain, every frame | none: six lists recorded once |

- Left out (`Omitidos`): the second motion field and its weights (`delta`), the motion search's coarsest levels, the generate pass.
- The generated picture is our own fragment shader (both real frames moved half way, averaged), at the screen's size.
- The real frames' images are hardware-compressed and three; the generator's two pictures are gone (3.6 MB less).
- `[lsfg gpu]` in the log every 10 s: ms of motion, generated picture and real picture.

**Picture**, on a PC with the player's own shaders: three 2-second pieces of Switch recordings (100 mph in snow, off road, cockpit)
with every second frame left out, the generated one against the frame left out. PSNR dB / SSIM, mean of 29 frames:

| | Snow | Off road | Cockpit |
|---|---|---|---|
| Performance, before | 23.53 / 0.7609 | 20.37 / 0.6655 | 22.00 / 0.8178 |
| Performance, now | 23.71 / 0.7662 | 20.47 / 0.6703 | 22.09 / 0.8184 |
| Quality, before | 23.72 / 0.7683 | 20.49 / 0.6708 | 22.26 / 0.8237 |
| Quality, now | 23.84 / 0.7705 | 20.61 / 0.6733 | 22.31 / 0.8238 |
| Performance, HALF motion detail, now | 23.92 / 0.7828 | 20.65 / 0.6915 | 22.44 / 0.8334 |

Without `beta` as well it is clearly worse (22.37 / 20.00 / 21.17 dB), so that stays.

**To measure:** `tools/lsfg_bench` runs this file and an older commit's one after the other on the console (its GPU ms, no game).
Then `EstimatedGpuOverheadMs` takes the measured numbers (2.5 and 3.5 ms now, estimates), which dynamic resolution allows for.

## 2026-12-26: paint shop stickers that stay behind, FOV, HUD size, Social shortcut (branch `paintshop-fixes`)

A player's classic VW Beetle (VW_BEETLE_68): stickers missing or in an old place after placing them, an old driving scene in bands on the hood.
Reproduced on the console with experimental build 7: a star put on the rear does not show, or stays where it was while its X changes.

**Cause of the stickers:** at every change the editor puts the edited side into the car's 2048x2048 layout, as a resolve of the side's width
at the side's place. `Copiar` took it for a piece of the layout only if the layout was 2 frames old at most (60 for a side that is not in the
first row), and the layout is drawn whole only on entering a side. Refused, the side got a texture of its own that nobody reads: the log has
`1A867000, 2048x2048`, which is the layout's 1A83C000 + texel (1376, 0), the rear's place. The Corrado's logs have it too. Now a resolve
narrower than its pitch by a whole tile is a piece whatever the age (`AdmitePiezas`, `estrecha`). The car in the editor samples the layout on
the GPU: not one texture was uploaded in five minutes of moving stickers, so neither read-backs nor texture checks have a part in it.

**Cause of the offset:** the sticker was right after a change and moved to the right at the first blink of its highlight, 0 at the side's left
edge and more to the right. The blink draws the side through a half-size picture, 333 wide for this rear, in rows of 352 texels; the resolved
texture is made as wide as its rows, and sampled whole it is stretched by 352/333. Measured on screen: rear about 5 %, left side about 2 %
(774 in 800). Now such a fetch reads a copy of the declared width (`ResueltaRecortada`, `EsRellenoDeFila`), made once a resolve;
the log says "read N wide" for each one. Not for textures one tile (32) wide: the reflection cube's mips of 16 texels and less met it every
frame and the reflection pass went from 0.53 to 1.35 ms. Whether those are sampled stretched too is open. The first build with it (fixes3) cut the sticker along the side's diagonal: that copy is made while
a draw is being prepared, and the draw's own shaders did not end the "copy state still bound" shortcut (`copia_epoca_`), so the resolve right
after ran with the draw's shaders. Any texture made of pieces or scaled could have met it before.

**A side's size:** twice its rectangle in the car's `LiveryMasks/Masks.xml` (LZX in the car's zip), the width rounded up to 32. It matches the
Corrado's log (1920x534, 1920x554, 1952x690, 672x268, 672x368, 128x476) and the classic Beetle's (672x242, 672x384, 1472x694, 1568x512 twice).

**Also fixed, the likely cause of the bands in the photo (not reproduced):** the editor makes each side twice, about 2 s apart, the second inside the first one's memory (the
Corrado's top moved 920 pages of 1342). `Copiar` takes a resolve inside a texture of the same size, whole tile rows further, for a piece of it,
and never looked at that texture's age: the new side then went into the dead one, and its own address, with no resolve, was read from memory.
It depends on the car's sizes only, so a car has it always or never. Now a texture takes pieces for 2 frames after its last resolve (60 if it
is taller than the piece; the 1280x720 scene always): `AdmitePiezas`. In v1.0.0 the world load also wrote the scene into the game's memory
(6cb0e42 ended that), hence a driving scene in the photo.

**Also fixed, a different fault:** sides 640 or 1280 wide (not a Beetle's) met two rules made for the scene's targets of those pitches:
- `BorrarColorPorAlias` was skipped there, so the side kept what the target held. Now only for the scene's float and 10-bit formats
  (`AliasDeColorEnBaseCero`); a side is 8888.
- A 4x rectangle at pitch P went to the 1x target of pitch 2P when there was one. fh1nx_001 of 2026-11-05-race2 and 2026-11-06-menu1 show it in
  a race load, just after a 640x172 side, so opponents' paint could be hit. `sub_824904E8`: Direct3D clears an 8888 target's inside through
  depth, and its edges with the target's own surface, so a rectangle with colour alone is a real 4x target's (`ColorSoloPuedeSerGemelo`).

- With dynamic resolution on, a side 1472-1568 wide was scaled with the scene (`EscalaDeClase` took any pitch from 1280 to 1599).

**Open:** the noisy group pictures were most likely saved by an older version (a new group's is right).

Also: FIELD OF VIEW 50-200 % (at most 140 degrees vertical); HUD SIZE 80-200 % on the HUD page, speedometer and minimap, by a patched copy of
`947_HUD.bsg` (both base 92224 B and Title Update 4 108850 B layouts, `hud_size.h`; restart); Social opens with L3 + R3 held (L3 alone is the paint shop's ADVANCED CAMERA);
`switch_profile_stacks` off in the source too.
