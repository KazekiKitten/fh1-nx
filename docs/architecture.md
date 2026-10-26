# Renderer architecture

Written at step 0, before any renderer code exists. It says what the renderer will be, and why it is not a copy of
either of the two deko3d renderers the sibling ports have.

## The two existing routes, and why neither fits FH1 as it is

| Route | Port | How it gets the game's GPU work | Fits FH1? |
|---|---|---|---|
| PM4 ring reader | nfsmw-nx (NVK, then deko3d), masseffect-nx, sa2-nx up to 1.0.2 | Reads the command packets the game's Direct3D writes into the ring, keeps the Xenos register file, derives each draw from it | Yes, for every draw. But each draw is decoded from packets and its state derived from about 20 registers steps, and FH1 draws 3,000-6,200 times a frame |
| Direct3D-level (Renut) | banjo-nx, sa2-nx 1.0.3, futari-nx | Hooks about twenty Direct3D functions and reads the device structure at each draw. No ring, no register file | Not alone. 64-78 % of FH1's drawn draws arrive inside prebuilt Direct3D command buffers (display lists), many loaded from asset files with their PM4 already in them; no Direct3D call describes those draws |

The display-list numbers are Pinyon Shift's (`site/findings/rendering.toml`, "command-buffer recording and tiling
brackets" and "command buffers from assets and run-time recording"). Renut records command buffers at
`BeginCommandBuffer` and replays its own ops at `RunCommandBuffer`; that covers lists recorded at run time (FH1's track
zones), not lists that come precompiled in model assets.

## The design: a PM4 front end with a list compiler, on deko3d

```text
game's Direct3D (unchanged)
  ├─ immediate draws  (82416380, 82415F68 ...)  ─┐
  └─ RunCommandBuffer (82416A00) + fixups         ├─> ring / indirect buffers (PM4)
                                                  │
render thread:  PM4 reader ──> Xenos register file ──> draw records
                     │                                     │
                     └─ list compiler: a display list      │
                        translated once, keyed on          │
                        (list, fixup values), replayed ────┘
                                                           v
                                         deko3d back end (no Vulkan, no driver)
                                         surfaces, resolves, textures, DKSH shaders
```

- **Front end: PM4.** Every draw is visible, whatever produced it, and the guest-visible side effects the game polls
  (fence words, `WAIT_REG_MEM`, `EVENT_WRITE`, scratch registers, interrupts, ZPD queries while loading) are answered
  in the same place. This is the nfsmw-nx / masseffect-nx design. nfsmw-nx's released build draws with Vulkan on
  NVK (Mesa); its deko3d renderer is the separate `deko3d-implementation` branch, whose own devlog reports races on
  the console, but only with NFSMW's shaders from its own translator. FH1's Renut GLSL (vertex fetch through the
  binding-15 storage buffer) on that renderer had never run on a console before this port.
- **FH1 knowledge from Pinyon Shift's native executor.** Its EDRAM model, the 20 resolve kinds (including depth
  resolves written as packed 24/8 bits into 8_8_8_8 textures), the `2_10_10_10_FLOAT` / `_AS_16_16_16_16` alias pair,
  untiling the three predicated tiles into one pass (`fh1_untile_predicated_tiling`, same image), and the per-band
  culling it has to keep. That code is Vulkan and xenia-shaped; the rules are ported, not the code.
- **List compiler (step 5).** Pinyon Shift found that 83-100 % of list runs are byte-identical to their previous run,
  and that the bytes that change are fixup slots the engine patches just before the run (`82450440` →
  `82C58DA8`). A list translated once into draw records and replayed with its fixups applied avoids decoding it again
  and avoids hashing its bytes. Pinyon Shift measured the decoder and submission at about 10 ms of a frame on the
  Odin's Cortex-X3; on a 1020 MHz A57 the same work is several times that, so this is the largest CPU saving
  available to the renderer.
- **Direct records for immediate draws (step 5).** The immediate draw path (`82416380`, 272 calls a frame) flushes
  the device's dirty state from five 64-bit masks; Pinyon Shift's DL-1.2 verified a draw description built from the
  device against 4.68 million HUD draws. These draws can skip PM4, as in sa2-nx's direct state records
  ([porting guide](../../docs/porting-guide.md), section 10).
- **Back end: deko3d.** Taken from the sibling ports: plume's deko3d back end (banjo-nx, MIT) for device, memory,
  command buffers, swapchain and state, uam (zlib/MIT, with SwitchWakerHD's seven patches) for DKSH, and the shader
  tools (`deko3d_shaders.py`, `deko3d_glsl_opt.py`, `deko3d_shader_package.py`) from sa2-nx 1.0.3. No Vulkan driver is
  linked at any point.

## What the code is built from (decided at step 1)

| Piece | Taken from | Why |
|---|---|---|
| PM4 → deko3d renderer: the deko3d core (device, work slots, upload ring, command memory, image heap, DKSH loading, descriptors, swapchain), the back end `RenderDk` (render targets, copies, draws, textures), the request and back-end interfaces | nfsmw-nx, branch `deko3d-implementation` at `266f943` (GPL-3.0): `app/src/nfsmw_dk_*`, `nfsmw_nativo_peticion.h`, `nfsmw_nativo_destinos.h`, `nfsmw_nativo_xenos.h` | The only PM4-level renderer on deko3d that has run a whole game on the console. Its back end reads every draw from the Xenos register file (`PeticionDibujo`), which is what FH1's display lists need. The deko3d core has no runtime dependency |
| Shader translator | Renut's XenosRecomp from sa2-nx 1.0.3.1, with FH1-nx's fixes ([shaders.md](shaders.md)) | nfsmw-nx's translator reads NFS's 2005 container layout and rewrites NFS shadow samplers by name; Renut's handles FH1's containers (3,863 of 3,864) |
| The shader interface between them | Renut's (`SharedConstants`, sa2-nx `render/draw.cpp`), filled from registers | nfsmw-nx's back end fills its own translator's layout; FH1-nx's back end fills Renut's: booleans, screen offset/scale/space, alpha test, bound fetches, point state, viewport size, resolution scale, pixel origin, and FH1-nx's loop constants. Every field is a function of Xenos registers |
| FH1's rules | Pinyon Shift's FH1 native executor (`sdk-pinyon/src/graphics/vulkan/fh1_native_executor.cpp`, BSD-3-Clause) | EDRAM aliasing, the 20 resolve kinds, untiled predicated tiling, per-band culling; ported as rules, not code |
| Front end | New: first a walker over a frame dump (the replay NRO), then the game's ring | nfsmw-nx's front end (`nfsmw_nativo_sistema.cpp`) is tied to its runtime and to NFS's hooks |

FH1-nx is therefore GPL-3.0, like the sibling ports it takes code from.

## Shaders

```text
FH1 shader containers ─XenosRecomp (Renut's, deko3d define)─> HLSL ─DXC─> SPIR-V ─SPIRV-Cross─> GLSL ─passes─> package
                                                                         └─ on the console, uam once per variant ─> DKSH cache
```

Pinyon Shift translates FH1's shaders with xenia's SPIR-V translator, whose shader ABI reads the Xenos register file
at run time. FH1-nx uses XenosRecomp instead (as every deko3d port does): constants arrive in uniform buffers, facts
fixed per draw become compile-time variants, and uam can compile it. The shader corpus tool from Pinyon Shift
(`tools/extract-fh1-shader-corpus.py`) still finds the containers.

Two FH1 facts to keep in mind: some shaders are generated at run time (`site/findings/rendering.toml`, "runtime-
generated shaders"), so the corpus has to come from a dump of a play session as well as from the files; and the v4
title update has its own shaders.

## What stays out of the repository

As in every sibling port: no game files, no generated code, no translated shaders, no DKSH. The player makes them
from their own disc.
