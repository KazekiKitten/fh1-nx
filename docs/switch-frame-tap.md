# Switch Frame Tap

[Switch Frame Tap](https://github.com/TomasUribe/switch-frame-tap), by TomasUribe, shows a Switch game on a computer,
with its sound, over USB or the network. FH1-nx does not link with it or talk to it; it only keeps the rules that let the
tool read the picture. **Not tested on a console yet.**

| Rule | In FH1-nx |
|---|---|
| All the swapchain's images in one block of exactly their size, with ordinary memory on each side, not compressed | `Presentacion::Crear` (`src/renderer/fh1_dk_nucleo.cpp`): three RGBA8 images in one block, with 64 KB on each side that the GPU never gets. If that memory cannot be had, deko3d allocates the block itself, as before |
| Keep handling faults with a debugger attached (the tool attaches as one, and the game runs on handled faults) | `__nx_exception_ignoredebug = 1` in `app/src/main.cpp` |
| Stop presenting before a swapchain is destroyed | Already so: `lsfg::Drain` ends frame generation's presents, then `Presentacion::Destruir` waits for the GPU and calls the SDK's `RexSwitchPerfPresentQuiesce`, which gives back the image asked for in advance |
| Leave core 3 free while streaming | Not done. The main, command and recorder threads never run there. The audio does, and so can some of the game's workers, when a forwarder grants four cores. If the game or the stream stutters, start FH1-nx by holding R over a game, which normally gives it cores 0-2 only |

## Testing it

1. Install the tool and turn on its **Network** connection, or use USB in handheld mode. Start FH1-nx from a forwarder or
   by holding R over a game.
2. Open the viewer **before** starting FH1-nx: the tool then attaches while the swapchain appears.
3. Check the picture in the start screen, the menus and a race, with frame generation off and on.
4. Dock and undock with the viewer open (the swapchain is made again), and close and open FH1-nx several times.
5. Compare the frame rate with and without the viewer, from a forwarder and holding R over a game (core 3).

FH1-nx's log has a line for each swapchain; the two numbers must be equal (11,796,480 at 1280x720, 26,542,080 at
1920x1080):

```text
[dk] swapchain block: 11796480 bytes, memory map entry 11796480 bytes (equal: Switch Frame Tap can find it)
```

The tool's own log, `sdmc:/config/switch-frame-tap/log.txt`, should then say `swapchain (11796480 B) at 0x...`, without
`no region of exactly ... B` before it.
