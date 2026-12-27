<a href="https://frank2350.com/"><img src="https://raw.githubusercontent.com/rh1tech/frank/master/.github/frank-banner.svg" alt="FRANK: small boards that run old computers and consoles. frank2350.com, rh1.tech, by Mikhail Matveev" width="100%"></a>

<p align="center"><a href="https://frank2350.com/"><b>frank2350.com</b></a> · <a href="https://frank2350.com/firmware">All firmware</a> · <a href="https://rh1.tech/">rh1.tech</a></p>

# frank-carma

Carmageddon (Stainless Software, 1997) on one RP2350 with 8 MB of PSRAM:
HDMI, VGA or composite video, the sound and the CD music on HDMI or the
board's DAC, a USB keyboard, mouse or gamepad, the game data on the SD card.
Built on [frank-sdk](https://github.com/rh1tech/frank-sdk).

![Welcome screen](screenshots/welcome.png)
![Main menu](screenshots/menu.png)
![Before the race](screenshots/prerace.png)
![Loading](screenshots/loading.png)
![The race](screenshots/race.png)

The game is [dethrace](https://github.com/dethrace-labs/dethrace), the
open-source reimplementation of Carmageddon, with BRender 1.3.2's software
renderer, and a platform layer for the board in place of SDL
(`dethrace/src/harness/{platforms,os,audio}/frank.c`).

- 320x200 8-bit, the game's low-resolution mode, shown doubled at 640x480
  60 Hz with black bars above and below
- both cores render: core 0 runs the game and BRender's geometry, core 1
  draws the triangles (and runs the video output and the sound mix); while
  core 0 waits for it, the two share each triangle by rows
- 25-32 fps in the full game's first race (Main Street) on the M2, 504 MHz;
  the menus at 47.6
- the sound at 22050 Hz, through a 2x low-pass filter to 44.1 kHz (the
  DACs without a filter of their own sound clean), on HDMI or the board's
  DAC; the CD music from the card (`/carma/MUSIC`)
- the game's own low-memory mode (`-lomem`, as for 8 MB DOS machines), but
  with the cockpit view, the kinds of pedestrians as the memory allows (the
  mode's stand-in, one kind for every pedestrian of the race, the same white
  shirt on everybody and people for the cows, only once the PSRAM is down
  to 1 MB) and the sounds the mode drops (the checkpoint, the repair, the
  race complete, the final lap, the powerups): fewer pedestrians, simpler
  cars, no crush damage, no pratcam, the smaller sound bank (the full
  detail needs ~3 MB more than the PSRAM has)
- not supported: the intro and race cutscenes (Smacker video), network play

## Boards

Every frank-sdk board with a picture and 8 MB of PSRAM. The image is
`<board>_frank-carma_<output>_<MHz>_A_BB.uf2`:

| Board | | Outputs |
|---|---|---|
| `m2` | FRANK M2 (Murmulator 2.0) | `hdmi`, `vga`, `vgapio`, `composite` |
| `pb` | FRANK PGA rev B | `hdmi`, `vga` |
| `m1` | Murmulator 1.x + Pico 2 | `hdmi`, `vga` |
| `na`, `nb` | FRANK Next rev A, rev B (the master chip) | `hdmi` |
| `fz` | FRANK Z0 | `hdmi` |
| `fn` | FRANK Nano | `hdmi` |
| `z0` | Waveshare RP2350-PiZero | `hdmi` |
| `op` | Olimex PICO-PC + Pico 2 with PSRAM | `hdmi`, `vga` |
| `af` | Adafruit Fruit Jam | `hdmi` |
| `ol` | Olimex RP2350pc | `hdmi` |

The M2's and the Waveshare Z0's HDMI builds are tested on hardware; the
others are built, not run yet. `dvi` is the HDMI port as plain DVI (frank-sdk's murm back-end), for
older DVI monitors: no HDMI sound; 504 MHz, the Waveshare Z0's 504, 378
and 252. The UKTailwind Pico Computer 3 (`tw`) is not released: frank-sdk
marks it unstable (it does not run 504 MHz; `./build.sh TW
-DFRANK_ALLOW_UNSTABLE=ON` builds it at 378 MHz for a test). The sound goes
to HDMI with an HDMI picture, else to the board's DAC
or codec (PWM where it has none). The USB port is the keyboard, mouse and
gamepad host (on the Nano, the Z0 and the Fruit Jam: their PIO-USB port).

## Installing

1. Hold BOOTSEL, plug the board in and copy the firmware for your board and
   output to the RP2350 drive (or `picotool load -f FILE.uf2`). A launcher
   starts the image too: frank-kickstart, or murmulator-os2's "flash and
   run .uf2" (1.02 and later: frank-sdk keeps the top of RAM, where MOS2
   keeps its start word, out of the stack).
2. Copy the game's folder to the SD card (FAT32 or exFAT) as `/carma`: the
   folder with `DATA` in it, from the full game (CD or GOG), the Splat Pack
   or the [Carmageddon demo](https://rr2000.cwaboard.co.uk/R4/PC/carmdemo.zip):

   ```
   /carma/DATA/GENERAL.TXT
   /carma/DATA/...
   ```

3. The CD music (optional): the CD's audio tracks 2 to 8 as
   `/carma/MUSIC/Track02.wav` .. `Track08.wav`, 22050 Hz stereo, IMA ADPCM
   (48 MB for the seven) or 16-bit PCM. From the CD's tracks, e.g.:

   ```
   ffmpeg -i "02. Track 2.wav" -ar 22050 -ac 2 -c:a adpcm_ima_wav -block_size 2048 Track02.wav
   ```

4. Start the board.

Optional files in `/carma`:

- `args.txt`: more command line words, e.g. `-nosound`, or `--demo-timeout=0`
  (the demo's races without their time limit); `-hdmisound` puts the sound on
  HDMI (the default is the board's DAC, with the picture in plain DVI, which
  every monitor shows; Del held at power-on keeps that boot in DVI)
- `dethrace.ini`: dethrace's settings (see dethrace's `docs/CONFIGURATION.md`)

The game writes its saves (`/carma/DATA/SAVEGAME`) and options to the card.
No game data is included in this repository or in the releases.

## Controls

The game's own keys (`DATA/KEYMAP_0.TXT`; Options, Controls to change them,
then DONE: CANCEL or Escape forgets the changes). It drives with the
keypad, as the DOS original; the arrows are the menus' and the camera's
keys.

| Key | In the game |
|---|---|
| keypad 8 | accelerate |
| keypad 2 | brake, reverse |
| keypad 4, 6 | steer |
| Space | handbrake |
| Backspace | repair |
| Insert | recover the car |
| C | cockpit view |
| Q, W, E | look left, forward, right (cockpit) |
| Tab | map |
| M | mirror |
| -, = | smaller, larger view |
| Enter (keypad) | action replay |
| Delete, End, Page Down | buy armour, power, offence |
| Escape | the menu |

A gamepad drives too:

| Gamepad | Key | In the game |
|---|---|---|
| d-pad up, down | up, down | the menus, the camera |
| d-pad left, right | keypad 4, 6 | steer |
| A / cross | keypad 8 | accelerate |
| X / square | keypad 2 | brake, reverse |
| B / circle | space | handbrake |
| Y / triangle | Backspace | repair |
| L1 | C | cockpit view |
| R1 | Insert | recover the car |
| Start | Enter | |
| Select | Escape | |

## Building

Needs the Pico SDK 2.2 (`PICO_SDK_PATH`, default `~/pico/pico-sdk`), the Arm
GNU toolchain, CMake and Ninja. The board code is frank-sdk, the `frank-sdk`
submodule (`git clone --recursive`, or `git submodule update --init --recursive`).

```
./build.sh M2                 # the bench build: the USB port is a CDC console (build/m2)
./build.sh M2 hid             # the release build: USB is the keyboard/mouse/gamepad host
./build.sh M2 hid -DFRANK_VIDEO_OUT=vga          # VGA (-DFRANK_VGA_BACKEND=pio: on PIO)
./build.sh M2 hid -DFRANK_VIDEO_OUT=composite    # composite
./flash.sh build/m2           # "~BOOT~" on the console, then picotool
./release.sh [A.BB]           # every board and output into release/
```

Boards: M1 M2 PB NA NB FZ FN Z0 OP TW AF OL. `FRANK_SDK=<dir>` builds against
another frank-sdk checkout. Dethrace's source is not in this repository: the
build makes `dethrace/` from the submodule `third_party/dethrace` and our
`patches/dethrace.patch` (`tools/engine.py`; clone with `--recursive`, or
`git submodule update --init --recursive`). The dethrace sources are built as upstream
builds them: `cmake/dethrace_sources.cmake` is generated from a PC build of
`dethrace/` (`tools/gen_dethrace_cmake.py`). The game's hottest functions
run from SRAM (`tools/hot_link.sh`, `tools/hot_funcs.txt`, and
`tools/hot_funcs_extra.txt` on the boards with the room). `MODIFICATIONS.md`
lists the changes to dethrace and BRender.

## Development

With a bench build (`./build.sh M2`) the board's USB port is a console
(`tools/console.py`); `~C ...~` sends a command (`help` lists frank-sdk's
too):

| Command | |
|---|---|
| `tap 28`, `key 52 1` | a key (HID usage, hex): tapped, or held / released |
| `shot` | the screen (`tools/console.py shot OUT.png`) |
| `get`, `put`, `ls`, `mkdir`, `rm` | the SD card (`tools/console.py`, `tools/sdsync.py LOCAL /carma`) |
| `memtypes` | the game's memory by type |
| `prof N`, `prof1 N` | N seconds of core 0's (core 1's) PC samples at 1 kHz (`tools/prof.py`) |
| `tone N` | N seconds of a 1 kHz test tone |
| `freeze` | stop the game's clock: the scene stays still and is drawn on (benchmarks) |
| `c0help`, `qclear`, `slots N`, `vsync0`, `noraster` | switches for A/B tests: core 0 sharing triangles, the z-buffer cleared on the drawing cores, the work snapshots, the scanout window, no drawing |
| `overlap`, `smokeq`, `zptsub` | more switches: the game's next frame while core 1 finishes the scene, smoke drawn by core 1, the subdivided perspective span (or the exact one) |
| `pedsubs` | the low-memory mode's pedestrian substitutions (PEDSUBS.TXT) as the game applies them, from the next race |
| `core1`, `bootinfo` | frank-sdk's: core 1's stack, the last boots and crash |

`tools/race.sh` goes from a fresh boot to the first race; `tools/play.py`
sends keys and takes screenshots; `tools/bench.sh` measures the frame rate
(it varies from race to race); `tools/fbench.sh` measures it on a frozen
scene; `tools/abbench.sh CMD` measures one frozen scene before and after a
console switch (the only reliable comparison); `tools/grab.sh` and
`tools/cap_audio.sh` record the HDMI picture and sound from a capture card.

## Credits

Carmageddon
- **[Stainless Software](https://www.stainlessgames.com)** and **SCi**:
  Carmageddon (1997)

The game code
- **Dethrace Labs** and the dethrace contributors:
  [dethrace](https://github.com/dethrace-labs/dethrace), the
  reimplementation of Carmageddon
- **Argonaut Software**: BRender 1.3.2, the renderer, released under the
  MIT license

Libraries
- **Greg Kennedy**: [libsmacker](https://libsmacker.sourceforge.net/)
- **Ben Hoyt**: [inih](https://github.com/benhoyt/inih)
- **Raspberry Pi Ltd**: the [Pico SDK](https://github.com/raspberrypi/pico-sdk)
- [frank-sdk](https://github.com/rh1tech/frank-sdk): the board code (clocks,
  PSRAM, the console, recovery, HDMI/VGA/composite and HDMI's sound, I2S and
  the codecs, PWM, the microSD, USB, PIO-USB and PS/2 input); its own
  credits are in its README and `docs/provenance.md`

RP2350 port
- **Mikhail Matveev** ([rh1.tech](https://rh1.tech), xtreme@rh1.tech): the
  port to RP2350, the rasteriser on the second core, the boot screen, the
  CD music from the card. Sister ports:
  [frank-duke3d](https://github.com/rh1tech/frank-duke3d),
  [frank-blood](https://github.com/rh1tech/frank-blood),
  [frank-shadowwarrior](https://github.com/rh1tech/frank-shadowwarrior),
  [frank-diablo](https://github.com/rh1tech/frank-diablo).

## License

frank-carma is released under the GNU General Public License, version 3 or
later (`LICENSE`).

- The project's own code (`src/`, `tools/`, the build files) is
  Copyright (c) 2026 Mikhail Matveev ([rh1.tech](https://rh1.tech)),
  GPL-3.0-or-later.
- dethrace is GPL-3.0, and so is `patches/dethrace.patch`; BRender is MIT (`dethrace/lib/BRender-v1.3.2/LICENSE`);
  inih is BSD (`dethrace/lib/inih/LICENSE.txt`).
- frank-sdk is MIT (its third-party code keeps its own licences, listed in
  its LICENSE).
- Carmageddon and its data are (c) 1997 Stainless Software / SCi and are not
  included.
