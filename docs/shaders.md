# Shaders

How FH1's Xenos shaders become DKSH for deko3d, and what the chain reaches today.

## The chain

```text
FH1 files ──tools/fh1_dump_containers.py──> container files (.local/shaders/containers)
          ──XenosRecomp (Renut's, RENUT_RECOMP, BANJO_DEKO3D_SPIRV_DIR)──> HLSL ──DXC 1.9──> SPIR-V (.local/shaders/deko3d/spirv)
          ──tools/deko3d_shaders.py: SPIRV-Cross → GLSL (tools/deko3d_glsl.py) → uam──> DKSH (.local/shaders/deko3d/out)
```

Everything under `.local/shaders` is made from the game and stays out of the repository.

```sh
python3 -I tools/fh1_dump_containers.py ../game_root .local/shaders/containers \
    --archive-extractor out/pc/pinyon_shift_fh1_archive_extract
BANJO_DEKO3D_SPIRV_DIR=$PWD/.local/shaders/deko3d/spirv out/host/xenosrecomp/XenosRecomp/XenosRecomp \
    .local/shaders/containers .local/shaders/deko3d/spirv_pass.cpp \
    thirdparty/reblue-XenosRecomp/XenosRecomp/shader_common.h .local/shaders/deko3d/hlsl
python3 -I tools/deko3d_shaders.py --spirv .local/shaders/deko3d/spirv --out .local/shaders/deko3d/out
```

- **Containers.** FH1 keeps its shaders in three places: 175 loose `media/shaders/**/*.fxobj` files, the `.fxobj`
  members of the track archives (`media/**/*.zip`, most of them XMem LZX, method 21, read with Pinyon Shift's
  `pinyon_shift_fh1_archive_extract`), and `default.xex` itself (Direct3D's own shaders and the game's built-in ones,
  from the decompressed image). `fh1_dump_containers.py` writes each container-bearing file whole: XenosRecomp scans
  files for containers itself. 4,790 containers in 372 files.
- **XenosRecomp** is Renut's translator (`thirdparty/reblue-XenosRecomp`, MIT, taken from sa2-nx 1.0.3.1 with banjo-nx's
  changes), built with `XENOS_RECOMP_RENUT=ON`. With `BANJO_DEKO3D_SPIRV_DIR` set it also writes the deko3d SPIR-V:
  `-DBANJO_DEKO3D` and no Y flip (deko3d takes Direct3D's clip space as it is).
- **deko3d_shaders.py** and the other `tools/deko3d_*.py` are banjo-nx's (GPL-3.0, from sa2-nx 1.0.3.1); the only change
  is the tool paths, which point at the Linux host builds (`docs/building.md`, section 3).

## Step 1.1 result (2026-10-24)

| Stage of the chain | In | Out | Failed |
|---|---|---|---|
| XenosRecomp + DXC → SPIR-V | 3,864 unique containers | 3,769 | 95 (2.5 %) |
| SPIRV-Cross → GLSL → uam → DKSH (default variant, no optimisation passes) | 3,769 | 3,769 | 0 |

- uam printed **no warnings** (no integer division decaying to floating point), and no shader uses fp64.
- DKSH sizes: vertex median 3,328 bytes (largest 126 KB), pixel median 3,328 bytes (largest 143 KB). The largest
  ones are to be looked at first when GPU time is measured.
- Scale: FH1 has 3,864 unique shaders where SA2 had 103. A first-start uam compile of all of them on the console
  would take minutes (nfsmw-nx measured a mean of 58 ms a variant there), so the console compiles variants on demand
  and keeps them (`deko3d_shaders.bin`, as sa2-nx does), and the PC can pre-build the variants a play session lists.

## The translator fixes, and the result after them

The first run left 95 shaders that DXC could not compile, all from five FH1 features that Banjo-Kazooie: Nuts & Bolts
and SA2 never used. Each is now handled in the vendored translator (`patches/reblue-xenosrecomp-sa2-nx-1.0.3.1.patch`):

| Shaders | What was missing | Fix |
|---|---|---|
| 32 vertex | A vertex input location for `NORMAL1` (DXC: "partial explicit stage input location assignment"); the driver's hands and some car shaders read a second normal | `NORMAL1` at location 23, the first free one |
| 27 vertex | `cubeMapData`: cube-map fetches in vertex shaders (the driver's hands, car LOD shaders); it was declared for pixel shaders only | Declared in both stages (vertex shaders already sample an explicit LOD) |
| 15 pixel | `r32` and up: FH1 shaders use up to r36, the translator declared r0-r31 | 64 temporaries declared (the Xenos limit); DXC drops the unused ones |
| 10 vertex + 3 pixel | `i0`, `i16`: the integer constants of Xenos loops | The 32 loop constants (`SHADER_CONSTANT_LOOP_00`-`31`: Direct3D gives vertex shaders 0-15 and pixel shaders 16-31) in the shared constant block, bytes 1360-1487, decoded by `renutLoopConstant` (count bits 0-7, start 8-15, signed step 16-23, as xenia reads them). Loop constants the container defines as literals keep their literal |
| 4 vertex + 4 pixel | `oPosition1` / `iPosition1`: FH1's animated track materials pass a vector through a second `POSITION` interpolator | `POSITION1` appended to the interpolator list (last, so the others keep their locations) |

| Stage of the chain (after the fixes) | In | Out | Failed |
|---|---|---|---|
| XenosRecomp + DXC → SPIR-V | 3,864 unique containers | 3,863 | 1 |
| SPIRV-Cross → GLSL → uam → DKSH (default variant) | 3,863 | 3,863 | 0 |

The one left is a memory-export pixel shader in `default.xex` (it writes `eM` export registers the translator does
not name). Pinyon Shift's frame census found no memory-export draw in any mode of the game, so it never runs; it is
left as it is.

**banjo-nx's GLSL passes** (`tools/deko3d_glsl_opt.py --check`, all 27 of its default list): all 3,863 shaders
compile with uam after them, none kept as it was. That only says uam accepts the output. Whether each pass keeps the
image has to be checked on FH1's own frames (sa2-nx had to turn `alpha` off), so the passes stay off until the
replay can compare images, then go on one at a time.

The renderer must fill the new shared constants: the loop constants at bytes 1360-1487, and bind 1,488 bytes of
shared constants (93 vectors) instead of Renut's 1,360.

## Which library shader a load is

The renderer sees the microcode a draw loads (`IM_LOAD`, `IM_LOAD_IMMEDIATE`), not a container. Measured on the
opening-drive frame dump ([progress.md](progress.md), step 1.3):

- **Pixel:** byte for byte the library's (133 of 134 programs in the frame).
- **Vertex:** never byte for byte, because Direct3D rewrites each vertex fetch for the bound vertex declaration: in
  xenia's `VertexFetchInstruction` terms, the fetch constant index and its selector, the prefetch count (dword 0, bits
  20-29), and all of dwords 1 (swizzle, format, signedness, exponent) and 2 (stride, offset). Compared with those
  fields cleared, 99 of 123 match. 10 more match when an ALU instruction may also have become the Xenos ALU no-op
  (`C8000000 00000000 02000000`): the game prunes interpolator exports the pixel shader does not read, as Pinyon Shift
  found for car selection. The library shader draws the same picture for both, and the loaded program's fetch fields
  give the renderer its vertex layout.
- **Not identified yet:** Direct3D's own programs, loaded as immediate microcode (7 vertex, 1 pixel in this frame), and
  7 vertex programs with a further rewrite.

## The interface each GLSL declares (what the renderer binds)

Read from the 3,863 packaged shaders (2026-10-24) and from plume's deko3d back end in sa2-nx 1.0.3.1, which binds the
same GLSL. The renderer (src/renderer, nfsmw-nx's `RenderDk`) has to bind this instead of nfsmw-nx's layout.

**Uniform buffers** (std140):

| Binding | Block | Shaders | Content |
|---|---|---|---|
| 0 | `g_UboVertex` (`vec4 v[256]`) | 1,801 | vertex float constants c0-c255 |
| 1 | `g_UboPixel` (`vec4 v[256]`) | 1,955 | pixel float constants |
| 2 | `g_UboShared` | all | Renut's `SharedConstants`, 1,360 bytes (sa2-nx `render/draw.cpp`): texture indices `[2D, 3D, cube][fetch]` at 0, sampler indices at 384, booleans (VS 0-127, PS 128-255) at 512, screen offset 544, alpha threshold 552 and function 556, fetch data offset 560, screen scale 568, fetch slots 576 (per fetch: copy offset, endian), screen space 968, fetch bytes 972, tessellation 1040, bound fetches 1056, point state 1312, viewport size 1328, resolution scale 1336, FLT_MAX 1340, pixel origin 1344 |
| 3 | `g_UboTexSize` | 1,360 | the level-0 size of each texture binding the shader queries (`txq=` mask; constant 908 = 1, the default). With 908 = 0 the shader calls `textureSize` instead and needs no buffer |

**Storage buffer** 15 (`g_DkAddressWindow`, also read as `uvec4`): 526 vertex shaders read vertex data themselves
(bone and bound fetches) from a window over guest memory, from `SharedConstants` byte 560 on, swapping as the fetch
slot's endian says.

**Textures**: the first line `// banjo-dk ubo=<mask> ssbo=<mask> tex=<0|1> texb=k:t:s,... txq=<mask> vin=...`
(plume's `parseUsage`). `texb` gives, for texture binding `k` in order, the **byte** offsets in `SharedConstants`
where Renut would write that texture's and sampler's descriptor indices: `t` in `texture_indices` (`t / 128` is the
dimension: 0 2D, 1 3D, 2 cube; `t % 128 / 4` the fetch constant), `s` in `sampler_indices` (`(s - 384) / 4` the
fetch constant), 65535 none (a size query only). `0:52:436` is the 2D texture of fetch constant 13 with sampler 13.
The renderer binds, at `k`, the texture that Xenos fetch constant describes.

**Vertex inputs**: `vin=` lists the original location of each attribute the shader reads, in attribute order.

**Which GLSL**: the package is made from the GLSL before banjo-nx's passes with two of them applied, `alpha` (constant
903, the alpha function) and `earlyz` (909): both only declare a constant whose default leaves the shader as it was,
and the renderer sets them per draw (`RenderDk::Dibujar`). The others stay off until the replay compares images:

```sh
python3 tools/deko3d_glsl_opt.py --in .local/shaders/deko3d2/out/glsl --out .local/shaders/deko3d2/glsl_ae \
    --passes alpha,earlyz --check --jobs 16
python3 tools/deko3d_glsl_opt.py --in .local/shaders/wrapped_out/out/glsl --out .local/shaders/wrapped_out/glsl_ae \
    --passes alpha,earlyz --check --jobs 16
python3 tools/deko3d_shader_package.py --glsl .local/shaders/deko3d2/glsl_ae .local/shaders/wrapped_out/glsl_ae
```

Constants 904-912, `txq=` and `banjo-vszero` come with the other passes.

**Bound inputs** (`vfetchBound`, 69 shaders): their index is the element's place in XenosRecomp's `vertexInputs`,
which only its shader cache file (its second argument, `g_shaderVertexInputs`) records. XenosRecomp writes that file
only when no shader fails, and the memory-export pixel shader `4A55A9928F3F0852` always fails, so the cache run
takes the containers with that one blanked (its flags word zeroed in a copy of `default.xex.image`):

```sh
R=.local/shaders/cache_run; mkdir -p $R/in $R/spirv $R/hlsl
# $R/in: links to .local/shaders/containers/*, and default.xex.image copied with 4A55A9928F3F0852's flags zeroed
BANJO_DEKO3D_SPIRV_DIR=$PWD/$R/spirv out/host/xenosrecomp/XenosRecomp/XenosRecomp $R/in $R/shader_cache.cpp \
    thirdparty/reblue-XenosRecomp/XenosRecomp/shader_common.h $R/hlsl   # 13 minutes
```

`tools/deko3d_shader_package.py` reads it (`--cache`) and writes `// fh1-bound=<input>:<usage>.<index>,...` into each
vertex shader that has bound inputs.

**Specialization constants**: see `src/renderer/fh1_dk_shaders.h`. Left at their defaults every shader is correct:
booleans default to 2 (read at run time from `SharedConstants`), the alpha function and the tessellation kind to 0
(read at run time), the output trim, blend skip and early Z to off. Specializing them is speed only, except 908,
which picks between the size buffer (1, default) and texture queries (0).

## Passes added 2026-12-24 (glsl_w10)

`tools/deko3d_glsl_opt.py --passes switchif,dowhile,faceabs,fltmaxcb` on glsl_w9. `switchif` (and `dowhile`, now for nested exits)
makes the bound vertex fetch's format decode if / else, so it folds on the variant's type; `faceabs` drops the sign of the face under
an `abs`; `fltmaxcb` reads v[83].w again (undoing that part of `constwords`): the renderer must go on writing it as FLT_MAX before
the first draw. `tools/tests/w10_glsl_opt_test.py` tests them; `tools/tests/glsl_ir_diff.py OLD NEW VARIANT_LIST` runs uam's
final code of two versions of each shader over the same random inputs and compares the outputs bit by bit. Use it for any new pass.

```sh
for d in deko3d2 wrapped_out; do python3 tools/deko3d_glsl_opt.py --in .local/shaders/$d/glsl_w9 --out .local/shaders/$d/glsl_w10 \
    --passes switchif,dowhile,faceabs,fltmaxcb --check --jobs 8; done
```

## Passes added 2026-11-23 (glsl_p4)

`tools/deko3d_glsl_opt.py --passes fetchspec,vsepi,fetchendian,constwords` on glsl_p2. `constwords` folds the shared constant
block's words the renderer never writes (bytes 0-511, 976-1040, 1344-1360), writes as 0 (v[35].xy) or writes as FLT_MAX
(v[83].w); `tools/tests/constwords_test.py` fails if the renderer's written ranges (`kRangosCompartidas`, `kRangosVentana`)
ever reach them. `vsepi` (932), `fetchspec` (920-923) and `fetchendian` (937-939) are renut's, given per draw by
`RenderDk::Dibujar` from its own words (`fh1_dk_vs_especializar`). Package and cache:

```sh
python3 tools/deko3d_glsl_opt.py --in .local/shaders/deko3d2/glsl_p2 --out .local/shaders/deko3d2/glsl_p4 \
    --passes fetchspec,vsepi,fetchendian,constwords --check --jobs 8      # and wrapped_out
python3 tools/deko3d_shader_package.py --glsl .local/shaders/deko3d2/glsl_p4 .local/shaders/wrapped_out/glsl_p4 \
    --cache .local/shaders/cache_run/shader_cache.cpp .local/shaders/wrapped_out/shader_cache.cpp --out out/switch/shaders_p4
out/host/dksh_precompile/dksh_precompile out/switch/shaders_p4/deko3d_glsl.bin out/switch/dksh_p4/shadercache_dksh.bin \
    --jobs 7 --list .local/shaders/fh1_variants.txt
```

## Vertex outputs trimmed to what the pixel shader reads (constants 905 and 906), 2026-11-23

A vertex shader of the package writes every output the Xenos vertex shader declared (up to 26 attributes; in the profiled
shader 0E50CABCFFDAC2CA, 14 of 26 are constant zeros), and deko3d links nothing between stages, so each vertex stores all of
them to the attribute buffer and the pixel shader reads 4-8. renut-nx's `banjo_deko3d_vs_outputs` gives a draw's vertex shader
constant 905 = (the pixel shader's input locations) & (the vertex shader's output locations), so uam drops the dead outputs and
what computes them, and constant 906 = (the vertex shader's `banjo-vszero` outputs) & (the pixel shader's inputs), so the pixel
shader takes those as zeros instead of interpolating them. `fh1_dk_vs_salidas` (default on) does both in `RenderDk::Dibujar`:
not with a geometry shader (point and rectangle lists), which reads every output. Pixel-exact by construction: a pixel shader
only reads the inputs it declares (`UsoShader::lee`, the parser also counts "centroid in"/"flat in": host test
`tools/tests/run_uso_test.sh`); the 906 zeros are what the vertex shader would have written; the generic variants (every output)
stay the fallback while a variant compiles, and each is independent of the other stage's variant, so any pairing draws the same.
Cost: one vertex variant per (vertex shader, pixel input mask) pair and one pixel variant per zero mask, made on first use; the
compile thread starts at most one every 500 ms and the code block holds back speculative variants past 80 % (the DKSH cache keeps
them; `fh1_variants.txt` lists them: copy it from the SD and run `dksh_precompile --list` to put them in the package cache). The
vertex scene pass is the GPU's largest cost and its measured scaling with the pixel count is nil (0.85 -> 0.70 saved 2 ms), so
the attribute traffic and vertex ALU are the likely limit; the 2026-11-23 veinte39 profile has a 4,096-draw frame with 3,151 scene
draws costing 26 ms.

## Colour output trim (901) and blend skip (900), 2026-11-23

Both are renut-nx's `banjo_gpu_output_trim` and `banjo_gpu_blend_skip`, constants the package's pixel shaders already declare
(2,038 of 2,039 do) and the renderer never set. 901 (`fh1_dk_recorte_salidas`): per pixel shader output, the channels nothing
receives (not in the colour write mask, an output without a target, a target that does not blend) are written as 0, so uam drops
what computed only them: the colour of alpha-tested depth draws, the alpha of RGB-only passes (`masks 0007` in the GPU profile).
The alpha test still sees the shader's alpha, the first targets only (output k goes to slot k), a blended target is left whole
(more careful than renut, which trims by what the blend reads). 900 (`fh1_dk_mezcla_salto`): a blended draw to one UNORM target
that does not write depth or stencil discards the pixels the host's clamped blend would leave unchanged (source alpha <= 0, or the
whole source <= 0, by the blend factors); the discard is not early-Z-safe, but such draws are forced early by 909 (they test depth,
write none). The rules are `fh1_dk_salidas.h` (`RecorteDeSalidas`, `SaltoDeMezcla`), host test `tools/tests/run_salidas_test.sh`.
Both are extra pixel variants made on first use; the report line "draws with trimmed colour outputs" counts 901.
