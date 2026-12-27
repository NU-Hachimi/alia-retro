# alia-retro

The Alia Pad's libretro front end: one game, one libretro core, full screen, with the
handheld's gamepad, sound and save rules. One front end for every core; cores that draw
with the GPU (PSP, N64) get a GLES context and an FBO.

It only uses what the Alia Pad platform offers every cart (see the devkit's
`docs/runtime.md` and `docs/platform.md`): SDL3, EGL/GLES 3, the system's gamepad mapping,
`$ALIA_SAVE_DIR` and `alia/save.h`, SIGSTOP/SIGCONT for pause, SIGTERM for exit, and zlib.

## What it does

- **Picture**: software cores' frames go into a texture (RGB565, XRGB8888, 0RGB1555);
  GPU cores draw into an FBO. Filling the screen in the core's aspect ratio, with sharp
  bilinear filtering (crisp at any scale), or by whole numbers (`--scale integer`);
  rotated games turned. `--layout ds-hybrid`: a picture of two DS screens stacked (melonDS
  DS's top-bottom layout) shown as the top screen large and both small on the right, 16:9,
  drawn by the GPU instead of composed by the core on the CPU.
- **Timing**: the sound is the clock. A core frame runs whenever less than ~2.5 frames of
  sound are queued, and the playback rate is nudged by up to ±0.5% to hold it there, so
  the game keeps its own speed (60, 59.73, 50 Hz) on the handheld's 66 Hz screen.
  Every 10 s a `stats:` line goes to the log.
- **GPU cores**: the core shares the window's GLES context. It gets it in GL's default state
  and finds it as it left it after each frame (the front end's own draw saves and restores
  what it touches), since some cores track GL state and never ask again. For debugging,
  `ALIA_RETRO_DUMP=FRAME:FILE` writes the core's picture at that frame as a PPM.
- **Sound**: SDL3 audio stream, 512-frame buffers, the "Game" role; SDL resamples the
  core's rate to 48 kHz.
- **Gamepad**: SDL_Gamepad by position to the RetroPad (A right, B bottom, X top, Y left),
  both sticks as analog, LT/RT as L2/R2, rumble through `SDL_RumbleGamepad`. Keyboard only
  outside a cart.
- **Touch**: the touch screen (the mouse outside a cart) as libretro's pointer, in the
  picture's coordinates: black bars and rotation taken off, and with `ds-hybrid` only the
  small bottom screen is touchable. A quick tap between two frames still counts.
- **Saves**: the game's save memory (SRAM, memory card) and RTC go through `alia/save.h`
  (atomic, two previous versions kept, the cart's quota) when they change, every 5 s and
  at exit.
- **Save states**: snapshots of the whole game (libretro's serialize), zlib-compressed, in
  the save directory with no old versions kept. `resume` is where the player left off:
  written at exit (after the SRAM) and loaded when the game starts again (retried for the
  first ~120 frames, since some cores can only load once running; `--no-resume` starts
  from the beginning). `state` is the player's own: SIGRTMIN+1 saves it, SIGRTMIN+2 loads
  it, between two frames, and the answer ("save ok", "load failed: why") goes into
  `$XDG_CACHE_HOME/alia-retro-state` for whoever sent the signal (the system's quick menu).

## Build

```sh
make                                                    # PC (x86-64), the PC's SDL3 and GLES
make BOARD=1 SYSROOT=<alia-devkit>/sysroot/out/aarch64  # the handheld (devkit: sysroot/fetch.sh)
```

## Run

```sh
alia-retro --core gambatte_libretro.so [--system-dir BIOS] [--save-dir DIR] [--opt key=value]...
           [--scale fit|integer] [--layout normal|ds-hybrid] [--no-resume] GAME
alia-retro-bench --core X_libretro.so [--frames N] [--warmup N] [--tap BUTTON@FRAME]... [--options] [--dump last.ppm] GAME
```

`alia-retro-bench` runs a core with no picture, no sound device and no frame limit and
prints how long a frame takes (GPU cores get a headless EGL context). The warm-up runs
at the game's own pace (PPSSPP boots on a thread, in real time); `--tap` presses a
button for 6 frames to get past menus.

## License

GPL-3.0-or-later (LICENSE): the front end loads GPL cores. `third_party/libretro.h` (the
libretro API) and `third_party/alia/save.h` (Alia Pad SDK) are MIT.
