# MR-1 · a desk loudness meter

![MR-1 on the desk](docs/images/hero.jpg)

**studiobehr MR-1** is a small touch-screen meter that sits on your desk and shows how loud your mix
is: LUFS, true peak, LRA, RTA, phase, a scope, a tuner and more. A plugin on your master track does
the measuring; the box only draws what it is sent over one USB-C cable. No setup: plug it in, open the
plugin, and the screen comes alive.

No box? The plugin window **is** the box: the same picture, drawn by the same renderer.

![The screen](docs/images/mr1_screen.gif)

*(There's a secret on the box. Three fingers, held still.)*

![Close up](docs/images/closeup.jpg)

## What's in here

| Folder | What it is |
|---|---|
| `shared/` | `mr/frame.h`: one frame of meter values, the contract between plugin and box. `mr/wire.h`: the USB packets. |
| `dsp/` | The measuring core (C++17): BS.1770 loudness with gating, LRA, 4× true peak, peak, RMS, VU, PPM, correlation, goniometer, 31-band RTA, tuner. |
| `render/` | The screen renderer and UI (plain C99, no allocation): every screen, touch gestures, the dot-matrix font, and the pet. The very same code runs in the plugin and on the ESP32-P4. |
| `plugin/` | JUCE 8 plugin: VST3, AU (Mac), Standalone. Its window is a working copy of the box. |
| `firmware/mr1_test/` | The box's firmware (ESP-IDF). `firmware/screen_test/` is a bare screen check. |
| `cad/` | The printed case, as Python scripts (manifold3d) and ready STLs in `cad/out/`. |
| `tests/` | Tests for the measuring core (EBU Tech 3341 / 3342 style signals), touch, wire format and pet. |
| `tools/` | `mr_render_demo`: renders every screen to images from a test mix, no GUI needed. |

## Build the plugin (Mac)

One-time setup:

```sh
xcode-select --install          # compilers
brew install cmake ninja        # build tools (https://brew.sh if you don't have Homebrew)
```

Build (the first run downloads JUCE, about a minute):

```sh
git clone https://github.com/itsabear/MR-1-meter.git
cd MR-1-meter
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build          # all should pass
```

Or run `./install-mr1.sh`, which does all of the above for you.

The build copies the plugins into place:

- `~/Library/Audio/Plug-Ins/VST3/MR-1.vst3`
- `~/Library/Audio/Plug-Ins/Components/MR-1.component` (AU)
- the standalone app: `build/plugin/MR1_artefacts/Release/Standalone/MR-1.app`

**Ableton Live:** Settings › Plug-Ins › turn on *Use VST3 Plug-In System Folders*, then *Rescan*.
Put **MR-1** last on the Master track.

**Logic:** Logic › Settings › Plug-in Manager › *Reset & Rescan Selection* if MR-1 doesn't appear.

**Demo without any audio:**

```sh
MR1_DEMO=1 build/plugin/MR1_artefacts/Release/Standalone/MR-1.app/Contents/MacOS/MR-1
```

## Build the box

### What you need

**Electronics**

| Qty | Part | Notes |
|---|---|---|
| 1 | Waveshare **ESP32-P4-NANO** | the brain |
| 1 | Waveshare **7.9" DSI capacitive touch LCD, 400 × 1280** (GT911 touch) | comes with its DSI ribbon cable |
| 1 | USB-C data cable | power and data from the computer; a charge-only cable won't work |

**Printed parts** (PETG or PLA, about 150 g in all; a printer with a bed of at least 220 × 220 mm)

| Qty | File | Notes |
|---|---|---|
| 1 | `cad/out/mr1w_front_frame.stl` | holds the screen; print face down |
| 1 | `cad/out/mr1w_shell.stl` | the body; print floor down. The board's four risers are printed in |
| 4 | `cad/out/mr1w_screen_clip.stl` | press the screen onto the frame's lip |
| 1 | `cad/out/mr1w_fit_test.stl` (optional) | one end of the frame, about 30 minutes: check the screen fits before the big print |

**Screws and the rest**

| Qty | Part | Where |
|---|---|---|
| 4 | M3 × 8 screw | screen clips onto their posts in the frame |
| 4 | M3 × 12 screw | shell to frame, from below; they cut their own thread in the frame's corners |
| 4 | M2.5 × 5 screw | the board onto its risers; they cut their own thread |
| 1 | Steel flat bar, 130 × 30 × 10 mm (optional) | ballast on the shell's floor, so the box doesn't move when you touch it |
| 4 | Round rubber feet, 10 mm across | in the recesses under the shell |

**Tools:** a 3D printer, a Phillips or hex driver to match your screws, and a computer for flashing.

**Putting it together**

1. Lay the screen face down in the frame, against the lip, and screw the four clips over its back (M3 × 8).
2. Screw the board onto the risers in the shell (M2.5 × 5), USB-C toward the slot in the back wall.
3. Connect the screen's DSI cable to the board.
4. Lay the steel bar on the floor against the back wall, if you have one.
5. Fit the shell's tongue into the frame and screw them together from below (M3 × 12).
6. Stick on the feet, plug in the USB-C, flash the firmware (below).

> **Not test-printed yet:** the front frame with even borders, and the shell that matches it (built-in
> risers, two windows in the back wall). They pass the collision checks in the CAD script, but nobody has
> printed this version. Print the fit test first. Frames and shells from earlier versions don't fit these.
> The photos show an earlier frame.

The back wall has a slot for the USB-C and two windows beside it, so the board's BOOT and RESET
buttons are free and you can press them from behind.

To change the case, edit `cad/mr1_wedge.py` (it uses the measurements in `cad/mr1_parts.py`) and run:

```sh
pip install "manifold3d==3.5.5" numpy matplotlib
cd cad && python3 mr1_wedge.py
```

### Flash the firmware

Install [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/esp32p4/get-started/) v6.1, then
plug the board in and:

```sh
cd firmware/mr1_test
idf.py build
idf.py -p <port> flash         # the port: ls /dev/cu.usbmodem* on a Mac
```

Close your DAW first: while the plugin is connected it holds the port.

## Using MR-1

| Control | Mouse | Keyboard | Box touch screen |
|---|---|---|---|
| Pick a window | click it | `A` / `B` | tap it |
| Screen of a window | its name (top left) | `←` `→` | tap its name, or swipe sideways |
| Its setting (target, scope span, zoom, tuner A) | the setting (top right) | `Enter` | tap the setting, or swipe up or down |
| Wide: one window, full width | WIDE | `W` | double-tap, or WIDE under the window |
| Hold: freeze the numbers | HOLD | `H` | hold one finger still, or HOLD under the window |
| Reset integrated, LRA, peak hold | RESET (held) | `R` | hold two fingers still, or hold RESET under the window |
| SCOPE span and zoom | | Cmd + scroll | two-finger swipe sideways / up and down |

Tap a window once and HOLD / RESET / WIDE appear under it; tap again and they go.

The settings are saved with your project. Integrated loudness starts over each time the DAW starts
playing, and on RESET. With nothing playing and no touch for a while the box dims, and later turns its
screen off; a touch or the plugin wakes it.

## MR Node

Put **MR Node** on any track (up to 16). It sends that track's short-term loudness to MR-1's NODES
screen. Audio passes through untouched. macOS / Linux only for now.

## How the box talks to the plugin

- The NANO's USB-C is a CH343 USB-serial chip on the P4's UART0. The link runs at 2 Mbaud, about
  61 packets a second.
- The plugin only takes a port that prints `mr1: ...` (the box's status line), so other USB-serial
  gadgets are left alone. One MR-1 plugin drives the box at a time.
- Packets: `shared/include/mr/wire.h` (header, settings, frame, CRC-16), tested in `tests/test_wire.c`.
- The box sends each touch to the plugin (`mr1 ui: <event> <arg>`); the plugin applies it and sends the
  settings back, so the two always agree.

## License

- **Code** (everything outside `cad/`): [PolyForm Noncommercial 1.0.0](LICENSE.md). Build it, change
  it, share it, learn from it, for any non-commercial purpose. Selling it, or using it in a commercial
  product, needs permission.
- **Case design** (`cad/`): [CC BY-NC 4.0](cad/LICENSE.txt).
- **Names:** "studiobehr" and "MR-1" are the author's names for this product; please don't sell
  anything under them.
- The plugin is built with [JUCE](https://juce.com), which comes under its own license (AGPLv3, or a
  JUCE licence). If you share a plugin you built, JUCE's terms apply to it too.

Designed by studiobehr, built together with [Claude](https://claude.com/claude-code).

Copyright studiobehr.
