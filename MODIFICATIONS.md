# Changes to dethrace

Dethrace's source is not in this repository. The build makes `dethrace/` from the
submodule `third_party/dethrace` ([dethrace](https://github.com/dethrace-labs/dethrace)
8ea5c0d with its own submodule, BRender d874c6f) and `patches/dethrace.patch`, which
holds our changes only (`tools/engine.py`; after editing `dethrace/`:
`tools/engine.py save`). BRender's sample
data and examples (`lib/BRender-v1.3.2/dat`, `examples`, the test materials of
`tools/modtest` and `tools/timetest`) and the decompilation tooling's agent notes
(`reccmp/AGENTS.md`) are left out. Every
change is under `#ifdef FRANK_CARMA`, which only the RP2350 build defines, so
the tree still builds for the PC as upstream does.

## New files

| File | What it is |
|---|---|
| `src/harness/platforms/frank.c` | The harness platform: the 8-bit frames go to the screen (frank-sdk's video: HDMI, VGA or composite), the palette is taken at vsync, keys, the mouse and gamepads come from frank-sdk's input and the console |
| `src/harness/platforms/hid_scancode_map.h` | USB HID usages to the game's PC scancodes, generated from `sdl2_scancode_map.h` |
| `src/harness/os/frank.c` | The OS layer: FatFs through newlib's stdio, `/carma` as the game's folder, no signals or sockets |
| `src/harness/audio/frank.c` | The audio backend: 24 voices of 8-bit samples (pitch, left and right volume, loops), mixed on core 1; the CD audio calls play the tracks from the card (`src/rp2350/cg_music.c`) |
| `lib/BRender-v1.3.2/drivers/pentprim/frank_queue.[ch]` | The rasteriser on the second core: the primitives softrend hands to pentprim are queued, core 1 draws them; while core 0 waits, the two share each triangle by rows; the frame's copy to the screen and the depth fog go through the queue, in order |
| `lib/BRender-v1.3.2/drivers/pentprim/frank_draw_pow2.h` | The power-of-2 textured spans (`DRAW_ZT[I]_I8_D16_POW2`) in plain C |
| `lib/BRender-v1.3.2/drivers/pentprim/frank_setup_float.h` | The triangle setup (`SETUP_FLOAT`: area, vertex order, edge gradients and intercepts) in single precision, for `fpsetup.c` and `pfpsetup.c` |

## Changed files

| File | Lines | Why |
|---|---|---|
| `src/harness/harness.c` | 7 | The frank platform in the list of platforms |
| `src/DETHRACE/main.c` | 2 | No OpenGL driver |
| `src/DETHRACE/pc-all/allsys.c` | 19 | The action replay buffer is `CG_REPLAY_BYTES` (1 MB), not 15 MB; the back buffer in SRAM |
| `src/DETHRACE/common/graphics.c` | 11 | The z-buffer in SRAM |
| `src/DETHRACE/common/sound.c` | 8 | A full installation (the whole game on the card, no CD drive): the CD music plays, from the tracks as files |
| `src/S3/s3.c` | 10 | The low-memory sound bank keeps the samples the mode drops altogether (their stand-in 9999 is no sound: the checkpoint, the repair, the race complete, the final lap, the credits, the powerups; 23 samples, 318 KB); the ones with a real stand-in still use it |
| `src/DETHRACE/common/pedestrn.c` | 50 | The low-memory mode's pedestrian substitutions (PEDSUBS.TXT: one kind of pedestrian for every one in the race, people for the cows) only once the PSRAM heap is down to 1 MB: the kinds met first load whole, the rest take the substitute; "pedsubs" on the console puts the mode's substitutions back |
| `src/DETHRACE/common/drmem.c` | 79 | The live bytes of each memory type ("~C memtypes~", and at an out-of-memory error) |
| `lib/BRender-v1.3.2/core/host/himage.c` | 2 | No dynamic images: the drivers are static |
| `lib/BRender-v1.3.2/core/fw/token.c` | 23 | A cache in front of `BrTokenType`'s list walk |
| `lib/BRender-v1.3.2/drivers/pentprim/fti8pizp.c` | 640 | The perspective span: subdivided (the texel exact every 16 pixels, linear between, as Quake does), or exact in plain C ("zptsub" switches); the lit span keeps the x86emu "registers", the flags and the scan state in locals; the trapezium is compiled once for each direction |
| `lib/BRender-v1.3.2/drivers/pentprim/zb8p2lit.c`, `zb8p2unl.c` | 285, 227 | The same for the power-of-2 textured spans, with the workspace in a local copy |
| `lib/BRender-v1.3.2/drivers/pentprim/match.c` | 55 | Its prim_work is `work_state` (the rasteriser's is core 1's); its blocks go through the queue; the last 16 primitive matches are kept (the search walks the tables in flash) |
| `src/DETHRACE/common/options.c` | 6 | The controls screen's DONE writes OPTIONS.TXT too (the key layout chosen is in it) |
| `src/DETHRACE/common/globvars.h`, `controls.c`, `loading.c` | 20 | The low-memory mode keeps the cockpit view (its images, the cockpit's gauges, looking left and right) |
| `lib/BRender-v1.3.2/drivers/pentprim/work.c` | 4 | `work_state` |
| `lib/BRender-v1.3.2/drivers/pentprim/plib.c` | 9 | The library's flush waits for core 1, unless the caller waits later (the race's scene) |
| `lib/BRender-v1.3.2/drivers/pentprim/fpsetup.c` | 60 | `SETUP_FLOAT` and `SETUP_FLOAT_PARAM` in single precision (no x87 doubles) |
| `lib/BRender-v1.3.2/drivers/pentprim/pfpsetup.c` | 10 | `SETUP_FLOAT` in single precision |
| `lib/BRender-v1.3.2/core/pixelmap/cmemloops.c` | 15 | Rectangle fills a row at a time, not a pixel |
| `lib/BRender-v1.3.2/drivers/pentprim/pstate.c` | 14 | The renderer's primitive state in SRAM |
| `lib/BRender-v1.3.2/drivers/softrend/renderer.[ch]` | 30 | The renderer and its current state in SRAM, the state stack in PSRAM |
| `lib/BRender-v1.3.2/core/fw/scratch.c` | 25 | The scratchpad (per-model vertices) in SRAM |
| `src/DETHRACE/common/depth.c` | 20 | The depth fog through the rasteriser's queue |
| `src/DETHRACE/common/graphics.c` | 60 | The scene's end does not wait for core 1: the race loop's next frame runs first (`gFrank_frame_overlap`), then the mirror and the heads-up display; frame phase timing |
| `src/DETHRACE/common/mainloop.c` | 110 | The game's part of a race frame as a function, so that it can run while core 1 still draws the frame before ("overlap" switches it off) |
| `src/DETHRACE/common/spark.c` | 75 | Smoke circles are drawn by core 1, in their place in the queue (their arguments copied, their own random numbers; "smokeq" switches it off); sparks and rays wait for the queue where they draw |
| `src/DETHRACE/common/loading.c` | 45 | `-halftex`: the 256x256 textures at 128x128 (off by default) |

The upstream network layer, `src/DETHRACE/pc-all/allnet.c` (BSD sockets), is
not built; `src/rp2350/frank_net.c` stands in for it, and has no network.
