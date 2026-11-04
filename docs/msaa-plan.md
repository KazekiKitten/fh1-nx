# Plan: the game's 4x MSAA as an option (shelved)

Written 2026-10-29. Not started: the frame rate work comes first. This page is the design, so the work can start
from it later without the research again.

## What the option is

FH1 on the Xbox 360 draws its main scene with 4x MSAA (multisample antialiasing: four depth and colour samples per
pixel along triangle edges, averaged into one pixel when the image is copied out) and its 320-wide reflection pass
with 2x. The Switch renderer draws everything at one sample a pixel, so edges are as jagged as the geometry; FXAA
(`fh1_antialiasing = "fxaa"`) is the only smoothing today.

The option gives back the game's own MSAA: the passes the game draws multisampled are drawn multisampled again,
and resolved the way the game asks. It is not a new effect, and it changes nothing for the passes the game draws at
one sample.

Setting: `fh1_msaa` = `0` (off, the default), `2` (every multisampled pass at 2x) or `4` (the game's own counts: the
scene 4x, the reflections 2x). Possibly `docked` (4 docked, 0 handheld), see "What it costs".

## What the game does (frame 12802, a free-roam frame)

Counted from an L3+R3 dump with the register state at every draw (`RB_SURFACE_INFO` bits 16-17 the sample count,
bits 0-13 the pitch in pixels; `RB_COPY_CONTROL` bits 4-6 the resolve's sample select):

| Draws | Samples | Pitch | Colour format | What |
|---|---|---|---|---|
| 1,918 | 4x | 1280 | 3, `k_2_10_10_10_FLOAT` (7e3) | the scene |
| 598 | 4x | 1280 | 12, `k_2_10_10_10_FLOAT_AS_16_16_16_16` | the scene (other passes into the same EDRAM) |
| 12 | 4x | 1280 | 3 | depth only (pre-pass) |
| 190 + 6 | 2x | 320 | 3 / 12 | the reflection pass |
| 5 + 3 + 2 + 1 | 4x | 520 / 640 | 0 / 3 | the shadow cascades' and scene depth's clear rectangles (already handled, below) |
| the rest (about 1,200) | 1x | 1040, 1280, 160, 80 | various | shadow maps, post-processing, bloom, the small targets |

| Resolves | Samples | Sample select | Meaning |
|---|---|---|---|
| 9 | 4x | 6 | the scene's colour, the four samples averaged |
| 3 | 4x | 0 | sample 0 only (depth, or a colour the game does not want averaged) |
| 6 + 1 | 2x | 4 | the reflection, samples 0 and 1 averaged |
| about 80 | 1x | 0 | everything else |

So about 2,500 of the frame's 3,900 draws, and a dozen of its 100 copies, are affected.

The scene targets map to `DkImageFormat_RGBA16_Float` today (`FormatoDestinoColor`: formats 3, 7 and 12), the depth
to `Z24S8`.

## What the renderer does today

- Targets are keyed by EDRAM base, format and pitch; the sample count is ignored, so a 4x surface of pitch 1280 is a
  1280-wide single-sample image (`EmpezarPase`, `fh1_dk_destinos.cpp`).
- Predicated tiling is drawn untiled, as one pass (`fh1_untile_height`).
- One exception already reads the sample count: a 4x **rectangle list** whose targets have a 1x twin of twice the
  pitch (FH1 clears its shadow cascades, scene depth, sun mask and post target with one 4x rectangle at half the
  pitch) is drawn into that twin at twice the size (`Dibujar`, "4x MSAA rectangles", `escala_muestras`). That must
  keep working with MSAA on.
- Resolves are copies: `Copiar3D` (a draw on the 3D engine, fragment barriers) or a copy engine transfer (full
  barriers); depth goes through `CopiarProfundidad` with `gl_FragDepth`.

## Design

### 1. Multisampled targets

When the setting is on and a pass's `RB_SURFACE_INFO` says 2x or 4x, its colour and depth images are created
multisampled:

- `DkImageLayoutMaker`: `type = DkImageType_2DMS`, `msMode = DkMsMode_4x` (or `_2x`), `flags |=
  DkImageFlags_UsageRender | DkImageFlags_HwCompression`. Compression matters more with MSAA than without: Maxwell
  stores a fully covered pixel's samples once, which is most of a frame's pixels.
- The target key gets the sample count, so the 1x and 4x images of one EDRAM range are distinct (as the EDRAM model
  already distinguishes them). The 4x rectangle redirect keeps going to the 1x twins: those clears are for 1x
  surfaces drawn elsewhere (cascades, sun mask), not for the multisampled scene.
- The custom tile size fix (`HowToDeko3d.md` section 5, `image_tile_size_fix`) doubles the rows for 4x and 8x
  `2DMS` layouts: apply it to these images as to the others.
- A multisampled image is never sampled as a texture directly. Every read of it goes through a resolve (below);
  `PrepararTextura` must never find a multisampled image for an address (the resolved texture is a separate 1x
  image, as today).

### 2. Drawing

- The pass binds its multisampled targets as usual (`dkCmdBufBindRenderTargets`).
- `dkCmdBufBindMultisampleState` at every pass change: `mode = rasterizerMode = DkMsMode_4x` for a multisampled
  pass, `1x` otherwise (`dkMultisampleStateDefaults`, then the mode). Kept in the renderer's recorded state (`g_`)
  so it is bound only when the pass's sample count changes.
- Sample positions: the defaults (deko3d's standard pattern). The Xenos's 4x pattern differs slightly; the
  resolved image is what matters and the difference is below what the eye sees. If a comparison ever shows it,
  `dkMultisampleStateSetLocations` takes the Xenos positions.
- Shaders: unchanged. The pixel shader still runs once per pixel; only coverage and depth are per sample. No
  shader variant is needed, so the DKSH cache stays as it is.
- Alpha to coverage: off (the game does not use it; its alpha-tested foliage keeps hard edges as on the 360).
- Clears (`dkCmdBufClearColor`, `dkCmdBufClearDepthStencil`, the deferred and banded clears) clear every sample:
  nothing changes there, except that the clear sizes are pixels, not samples.
- Viewport, scissor and the screen-space offsets are in pixels: unchanged. `escala_muestras` stays the 4x-rectangle
  redirect's own scale.

### 3. Resolves

Each copy out of a multisampled target honours `RB_COPY_CONTROL`'s sample select:

| Sample select | Resolve |
|---|---|
| 6 (all four averaged) or 4 / 5 (two averaged, 2x) | `dkCmdBufResolveImage(src_ms, dst_1x)`: the 3D engine's fixed-function downsample, one call, into a 1x scratch of the source's format, then the existing copy path into the resolved texture (format conversion, exponent bias, offsets) |
| 0-3 (one sample) | a `Copiar3D` variant whose fragment shader reads `texelFetch(sampler2DMS, p, n)`: sample n, no average |
| depth (`CopiarProfundidad`) | the same `texelFetch` variant writing `gl_FragDepth`: sample 0, as the Xenos does |

- When the resolved texture has the source's format, size and offset 0 (the common case for the scene),
  `dkCmdBufResolveImage` writes straight into it and the scratch and the copy are skipped.
- `ResolveImage` works on whole images: a resolve of a rectangle (the game's tiled resolves of one screen band)
  resolves the whole image once per pass and copies bands from the 1x result, which the existing band logic already
  does for copies.
- A resolve-with-clear (the game clears the EDRAM as it copies) clears the multisampled target after the resolve,
  as it clears the 1x target today.
- Barriers: a resolve reads what the pass drew (a `Fragments` barrier, as `Copiar3D` now), and the resolved texture
  is read as a texture after (`DkInvalidateFlags_Image`). No copy engine transfer, so no full barrier is added.
- The front buffer path (`fh1_nativo_frontal_perezoso`, painting the scene from its target instead of copying it):
  with a multisampled scene it paints from the resolved 1x image, never from the multisampled one.

### 4. Keeping it cheap

The cost of MSAA on Maxwell is memory traffic, not shading. In order of effect:

- **Hardware compression on** for every multisampled target (above).
- **Only the passes the game multisamples.** Shadow maps, post-processing and the small targets stay 1x: no
  global "MSAA everywhere" switch.
- **Tiled caching for the scene pass.** The renderer disables Maxwell's tiled cache at every work start
  (`dkCmdBufTiledCacheOp(DkTiledCacheOp_Disable)`, for correctness at work boundaries). For a multisampled pass it
  keeps the samples of a screen tile on chip; enable it for the scene pass with a tile size measured on the console
  (`dkCmdBufSetTileSize`), and flush it before every resolve (`DkTiledCacheOp_Flush`).
- **A smaller scene format where the game allows it.** The scene's 7e3 format is 10-bit float RGB with a 2-bit
  alpha; today it becomes `RGBA16_Float` (8 bytes a sample). If no pass reads the scene's alpha (to check with the
  frame tool: which shaders sample the scene's resolved texture and whether they read `.a`), `RG11B10_Float`
  (4 bytes) halves the traffic and the memory. It would help the 1x path too.
- **Resolves with the fixed-function path**, not a shader, whenever the sample select is an average.
- **Depth resolves are rare** (3 a frame): the shader path is fine there.

### 5. Memory

At 1280x720 (921,600 pixels): an `RGBA16_Float` 4x image is 29.5 MB, a `Z24S8` 4x image 14.7 MB. The scene uses one
colour and one depth target at 4x (formats 3 and 12 alias the same EDRAM; whether they need two images or one is
for `EmpezarPase`'s key, today two at 1x), and the reflection pass a 2x pair at 320 wide (under 3 MB). About 45-75
MB of the image heap, against 316 MB in use now. With `RG11B10_Float`, about 30-45 MB.

## What it costs (estimates, before any measurement)

- **GPU:** the scene pass was 2-14 ms a frame at 460.8 MHz in recent sessions (the replayed frame: 4 ms of 43). A 4x
  scene with compression and the tiled cache typically costs 1.5-2x its 1x time on this class of GPU, plus about
  0.3 ms a resolve: about +3-10 ms a frame handheld.
- **CPU:** a multisample-state bind per pass change and the resolve calls: negligible.
- **Frame rate:** today the CPU sets the pace (the GPU is busy about 44 of a 55 ms frame), so in handheld the first
  few ms are hidden; once the CPU work shrinks, the GPU becomes the limit near 20 FPS and MSAA would lower that
  limit. Docked (GPU at 768 MHz) there is about 1.7x the GPU time: the natural default for a `docked` setting.

## Order of work

1. **Census in the frame tool** (`tools/fh1_frame_draws.py` or a sibling): per pass, its sample count, targets and
   resolves with their sample select, over several dumps (free roam, race, night, cockpit, garage), to confirm the
   table above holds everywhere, and to list who reads the scene's alpha.
2. **Targets and drawing**, behind `fh1_msaa`, with resolves still copying sample 0 (`texelFetch` path) so the
   image is right before it is smooth.
3. **Average resolves** with `dkCmdBufResolveImage`, direct into the resolved texture where the formats match.
4. **Replay first:** `fh1replay.nro` with `fh1_msaa = 4` on the existing dumps; every resolved texture compared with
   `fh1_msaa = 0` (`tools/fh1_compare_stages.py`): equal away from edges, smoother on them, nothing else different.
5. **Then the game:** free roam, a race, night, the cockpit, the garage and photo mode (the car thumbnails read the
   shadow mask's channels, Pinyon Shift's #700), menus.
6. **Performance:** compression on and off, tiled cache on and off and its tile size, `RG11B10_Float` if allowed;
   GPU time by pass kind from the log's per-frame line, handheld and docked.

## Risks

- **EDRAM aliasing.** The game reuses EDRAM ranges at different sample counts within a frame (the 4x clear
  rectangles over 1x surfaces). Separate images per sample count can miss a dependency the EDRAM model had: a 1x
  draw that expects what a 4x pass left in the same EDRAM. The census lists every such pair before any code.
- **Resolve bands.** The game resolves the scene in bands (predicated tiling); resolving the whole image once per
  pass must not hand a band its content before the pass has drawn it. The untiled path already draws a pass whole
  before its first resolve; verify it holds for the multisampled pass.
- **Memory** on top of the texture cache in long sessions: the heap budget and the eviction of resolved textures.
- **Picture regressions in the areas that recently had bugs** (shadow mask, sun mask, cascades, the black area):
  this touches the same target and resolve paths, so each of those is in the test list.

## Effort

About 4-6 days: 1 for the census, 2-3 for targets, drawing and resolves, 1-2 for the replay and in-game checks and
the performance passes.
