# Testing on the console

What to copy to the SD card for each test build, how to run it, and what to send back. Every test writes its results
under `sdmc:/switch/fh1-nx/`.

The console needs the Homebrew Menu. Use handheld mode for anything that measures speed: the stock clocks the targets
are set at (CPU 1020 MHz, GPU 460.8 MHz, memory 1331.2 MHz) are the handheld performance configuration, and the tools
ask for it themselves.

## GPU budget probe (step 1.2)

Make the files (they are made from your own game, so they never leave your machine):

```sh
python3 -I tools/fh1_probe_pack.py .local/dumps/opening-5700.fh1frame --containers .local/shaders/containers \
    --compiled .local/shaders/deko3d2/out --out .local/sd/switch/fh1-nx/probe/fh1probe.bin
make -C tools/switch/probe && cp tools/switch/probe/fh1probe.nro .local/sd/switch/fh1-nx/
```

Copy `.local/sd/switch/` onto the SD card's `switch/` folder, so that it holds:

```text
sdmc:/switch/fh1-nx/fh1probe.nro
sdmc:/switch/fh1-nx/probe/fh1probe.bin
```

Undock the console, start **FH1-nx GPU probe** from the Homebrew Menu and wait. The screen stays as it is for a few
seconds (the probe draws off screen), then the menu comes back. Send `sdmc:/switch/fh1-nx/probe/results.txt`.

What the file says:

- the performance mode and configuration before, whether `0x92220008` was accepted, and the clocks read back
  (expected: CPU 1020.0, GPU 460.8, memory 1331.2 MHz);
- the time of a trivial full-screen pass, for scale;
- every pixel shader's full-screen time, most expensive first, with how many times the frame loads it.

With `nxlink` (the Homebrew Menu's netloader, Y on the menu), the NRO can also be sent from this machine:
`/opt/devkitpro/tools/bin/nxlink -s .local/sd/switch/fh1-nx/fh1probe.nro`. The pack still has to be on the card.

## Frame replay (step 1.4)

Make the files (all of them come from your own game; they stay on your machine and the SD card):

```sh
python3 tools/deko3d_shader_package.py          # out/switch/shaders/deko3d_glsl.bin
python3 tools/fh1_shader_library.py             # out/switch/shaders/fh1_shaders.nfsspv
make -C tools/switch/replay
D=.local/sd/switch/fh1-nx; mkdir -p $D/replay
cp tools/switch/replay/fh1replay.nro $D/
cp .local/dumps/opening-5700.fh1frame $D/replay/frame.fh1frame
cp out/switch/shaders/deko3d_glsl.bin out/switch/shaders/fh1_shaders.nfsspv $D/replay/
```

The SD card then holds:

```text
sdmc:/switch/fh1-nx/fh1replay.nro
sdmc:/switch/fh1-nx/replay/frame.fh1frame       (75 MB)
sdmc:/switch/fh1-nx/replay/fh1_shaders.nfsspv
sdmc:/switch/fh1-nx/replay/deko3d_glsl.bin
```

The replay needs more memory than an applet gets (512 MB of guest memory plus the dump): start the Homebrew Menu
**over a game** (hold R while launching any game), undock, and run **FH1-nx frame replay**. It says so and waits for
+ if it was started as an applet. It sets the handheld target clocks, runs the frame 12 times and prints a line per
run; the first run compiles the frame's shader variants (tens of seconds), later runs and later launches use the
DKSH cache it writes next to the dump. It returns to the menu by itself.

Send back `sdmc:/switch/fh1-nx/replay/results.txt` and `log.txt`. `results.txt` has, per run, the CPU time to record
the frame, the GPU time read back by then (the GPU's timestamps lag a run or two: the later runs are the measurement),
the draws and copies handed to the renderer and how many it rejected; then the walker's counts of the last run, the
rejections by cause and the GPU time by pass kind. `log.txt` is the renderer's log: each rejection cause's text, the
shader compiles, any uam error.

If the GPU stops finishing work, the replay waits 10 s (`fh1_dk_cuelgue_s`), logs where it stopped and returns to the
menu: `log.txt` then ends with `the GPU does not finish`, the last draw the GPU finished, and the draws recorded around it
(each with its frame, draw number, work and shader hashes). The GPU writes a timestamp after every draw for this
(`fh1_dk_progreso_gpu`). Every flag can be overridden from an optional `sdmc:/switch/fh1-nx/replay/flags.txt`, one
`name=value` per line (for example `nfsmw_dk_perfil_gpu_s=0` turns off the per-draw profile run).
