# alia-retro

The Alia Pad's libretro front end: one game, one libretro core, full screen, with the
handheld's gamepad, sound and save rules. One front end for every core; cores that draw
with the GPU (PSP, N64) get a GLES context and an FBO.

It only uses what the Alia Pad platform offers every cart (see the devkit's
`docs/runtime.md` and `docs/platform.md`): SDL3, EGL/GLES 3, the system's gamepad mapping,
`$ALIA_SAVE_DIR` and `alia/save.h`, SIGSTOP/SIGCONT for pause, SIGTERM for exit.

## What it does

- **Picture**: software cores' frames go into a texture (RGB565, XRGB8888, 0RGB1555);
  GPU cores draw into an FBO. Scaled by whole numbers when that fits the screen
  (GB ×5, NES/PS1 ×3, GBA ×4 on 1280×720), sharp bilinear otherwise, in the core's
  aspect ratio; rotated games turned.
- **Timing**: the sound is the clock. A core frame runs whenever less than ~2.5 frames of
  sound are queued, and the playback rate is nudged by up to ±0.5% to hold it there, so
  the game keeps its own speed (60, 59.73, 50 Hz) on the handheld's 66 Hz screen.
- **Sound**: SDL3 audio stream, 512-frame buffers, the "Game" role; SDL resamples the
  core's rate to 48 kHz.
- **Gamepad**: SDL_Gamepad by position to the RetroPad (A right, B bottom, X top, Y left),
  both sticks as analog, LT/RT as L2/R2, rumble through `SDL_RumbleGamepad`. Keyboard only
  outside a cart.
- **Saves**: the game's save memory (SRAM, memory card) and RTC go through `alia/save.h`
  (atomic, two previous versions kept, the cart's quota) when they change, every 5 s and
  at exit.

## Build

```sh
make                                                    # PC (x86-64), the PC's SDL3 and GLES
make BOARD=1 SYSROOT=<alia-devkit>/sysroot/out/aarch64  # the handheld (devkit: sysroot/fetch.sh)
```

## Run

```sh
alia-retro --core gambatte_libretro.so [--system-dir BIOS] [--save-dir DIR] [--opt key=value]... GAME
alia-retro-bench --core X_libretro.so [--frames N] [--options] [--dump last.ppm] GAME
```

`alia-retro-bench` runs a core with no picture, no sound device and no frame limit and
prints how long a frame takes (GPU cores get a headless EGL context).

## License

GPL-3.0-or-later (LICENSE): the front end loads GPL cores. `third_party/libretro.h` (the
libretro API) and `third_party/alia/save.h` (Alia Pad SDK) are MIT.
