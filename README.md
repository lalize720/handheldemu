# Mnemo Emu

A Game Boy, Game Boy Color and Game Boy Advance emulator, Android first.

No games or BIOS files are included. Players load their own ROM files.

## Status (v0.1)

| System | State |
|---|---|
| Game Boy | Playable core: CPU, graphics, timers, sound, MBC1/2/3/5 carts, battery saves |
| Game Boy Color | Playable core: colour palettes, VRAM/WRAM banking, double speed, HDMA |
| Game Boy Advance | New: ARM7TDMI CPU, all six video modes, sprites, windows, blending, DMA, timers, sound, SRAM/Flash/EEPROM saves. Runs without a BIOS; a BIOS dump from your own console is optional |

Test results (open test ROMs, run with `tools/run_gb_tests.sh`):
Blargg `cpu_instrs` (all 11), `instr_timing`, `mem_timing`, `mem_timing-2`, `halt_bug`,
`interrupt_time` pass. `dmg-acid2` and `cgb-acid2` render correctly.
Sound: all 12 Blargg `dmg_sound` and all 12 `cgb_sound` tests pass (`tools/run_sound_tests.sh`),
covering length counters, sweep, triggering, power-off behaviour and the wave channel's
DMG-only quirks. Output is averaged over each 48 kHz sample instead of point-sampled, so
very high tones don't alias into audible noise; `build/emu_apu_test` checks this.
The GBA mixer clips to the hardware's 10-bit range like the real one.

Save states are checked by `build/emu_state_test <roms...>`: it saves mid-game, restores
into a fresh core and verifies that video and audio continue identically.

GBA (jsmolka `gba-tests`, run with `tools/run_gba_tests.sh`): all pass, including `nes`
(the CPU pipeline quirk the "Classic NES Series" carts rely on), and DenSinH's `FuzzARM`
finishes with no failures. Against mGBA's test suite (`github.com/mgba-emu/suite`, built
separately): BIOS math 615/615, timing 1562/2020, timers 530/936, timer IRQ 75/90.
Code fetches follow the pipeline (sequential/non-sequential rules) and the cartridge
prefetch buffer is modelled; DMA timing and the BIOS's own instruction timing (we use a
built-in BIOS replacement) are approximate.
`tools/gba-demo/` is a small original GBA program (built with stock clang) that
exercises backgrounds, sprites, blending, windows, interrupts and both kinds of sound.

Link cable (two games on one phone): GB/GBC serial transfers, and GBA multiplayer and
normal-mode transfers, with both games run in lockstep in 130-microsecond slices.
`build/emu_link_test tools/gba-link-test/linktest.gba` checks both (build the GBA test ROM
first with `tools/gba-link-test/build.sh`). Any extra ROMs given to it are run on two
simulated phones to check they stay identical, which link over Wi-Fi depends on.

Link over Wi-Fi (two phones on one network): each phone runs both games, linked as above,
and only the buttons travel over the network (3 frames ahead, about 50 ms of slack). At the
start each phone sends the other its game and save, the host's clock is shared, and the
built-in GBA BIOS is used on both, so the two copies stay identical; a picture hash every
2 seconds warns if they drift. The host announces itself by UDP broadcast on port 47811;
the game link uses TCP port 47810.

The cartridge real-time clock (Pokemon Ruby/Sapphire/Emerald, detected from the ROM) uses
the phone's local time; `build/emu_rtc_test` checks it.

Cheats: GB/GBC GameShark (`010138CD`) and Game Genie (`00A-17B-C49`); GBA raw
(`02025BC4:0063`), CodeBreaker / GameShark SP (`82025BC4 0063`), GameShark v1/v2 and
Action Replay v3 (both `XXXXXXXX YYYYYYYY`, told apart automatically). Writes, fills,
add/and/or and if-conditions run once per frame; Game Genie and GameShark ROM patches
change the ROM in memory. Not supported: encrypted CodeBreaker, key-changing (DEADFACE)
codes, slide/pointer codes and Action Replay blocks. `build/emu_cheat_test` checks them.

Rewind snapshots the machine every 2 frames; only the newest snapshot is kept whole and
older ones as XOR differences, run-length coded (core/include/emu/rewind.h), capped at
48 MB. Typically 0.1-0.5 ms per frame and 1-50 MB for 10 seconds, depending on how much
the game changes. `build/emu_rewind_test <roms>` checks that stepping back lands exactly
on earlier moments.

Known GBA gaps: link cable between phones, and exact DMA timing (a few timing-sensitive games may still glitch).

## Layout

```
core/                 Portable C++17 emulator core, no dependencies
  include/emu/core.h  The only API front ends use (Core interface + factory)
  src/gb/             Game Boy / Color: cpu, ppu, apu, cartridge, gameboy (bus, timer, DMA)
  src/gba/            Game Boy Advance: arm7 (CPU), gba (bus, timers, DMA), ppu, apu,
                      backup (saves), hle_bios (BIOS calls emulated in C++)
  src/common/         System detection and core factory
tools/headless/       Desktop runner for test ROMs (prints serial output, dumps a PPM)
tools/gba-demo/       Original GBA test program, build with tools/gba-demo/build.sh
android/              Kotlin app; builds the core through the NDK + CMake
```

The app talks to the core through a small JNI bridge
(`android/app/src/main/cpp/jni_bridge.cpp`). The core knows nothing about
Android, so a desktop, iOS or web (WebAssembly) front end can reuse it later.

## Building

Desktop core and test runner:

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/emu_headless some-homebrew.gb 600 out.ppm
```

Android: open the `android/` folder in Android Studio (it installs the SDK,
NDK and CMake on first sync), then run on a device. Or from the command line
with the SDK installed: `cd android && ./gradlew assembleDebug`.

## Android app

- Look: navy, purple and gold, matching the memory spiral icon.
- First launch: a three-page welcome (what the app is, bring your own games, Resume/REW/MENU)
  ending with "Choose games folder". An empty library shows the steps and big buttons instead of
  a blank list. One-time tips appear on the first library visit and the first game.
  Settings > "Show the welcome and tips again" brings them back.
- Game library start screen: pick a games folder once (Add games) and every .gb/.gbc/.gba file in it
  (and its subfolders) is shown in a grid with the screenshot of where you left it and a GB/GBC/GBA
  badge, recently played first. Search, system filters and favourites. "Continue playing" at the top
  resumes the last game exactly where you left it. Tap a game for its card: Play/Resume, "Start from
  the in-game save", link options, favourite, remove from list, delete save data.
  Add games > "Open one file" still opens a single ROM from anywhere (it is added to the list too).
- Game screen with on-screen d-pad, A, B, Start, Select (L/R for GBA).
- REW, FF and MENU buttons on screen. MENU pauses and opens a sheet: Back to game, Save, Load,
  Rewind, Screen, the save slots with screenshots, Controls, Cheats and Quit to library.
- MENU > Controls: move and resize the on-screen buttons (drag, pinch, or Smaller/Bigger; separate
  portrait and landscape layouts), change their opacity, hide them while a controller is in use,
  and set up controller buttons (saved per controller). Analog sticks work as the d-pad.
- On-screen buttons give a short buzz when pressed (MENU > Controls to turn it off).
- Problems (a file that isn't a game, a zip that needs unzipping, a Wi-Fi link that can't connect,
  a cheat code that doesn't work) are explained in plain words with what to do next.
- Large system font sizes are supported: menus have big touch targets and the library uses wider
  cards when the font is large.
- Physical controllers and keyboards work out of the box (keyboard: arrows, Z/X, Enter, Backspace, A/S).
- Battery saves are written to app storage when the game is paused or closed.
- Save states: 5 slots per game, each with a screenshot. In the menu, tap a slot, then Save or Load.
  MENU > Controls > "Quick SAVE / LOAD buttons on screen" adds one-tap buttons for the current slot.
  On a keyboard, F2 / F4 quick-save and quick-load the current slot and 1-5 pick the slot.
- Screen options (MENU > Screen, saved): size (pixel perfect, fit, stretch), filter (sharp,
  smooth, LCD grid, scanlines), colour correction that mimics the real GBC/GBA screens, and five
  colour palettes for original Game Boy games. Changes show immediately behind the menu.
- Link cable: tap a game in the library and choose "Link on this phone".
- Link with a friend's phone: on the same Wi-Fi, both tap their game and choose
  "Link with a friend"; one picks Host, the other Join. Each phone keeps
  only its own game's save.
  Both games run side by side (stacked in portrait); tap a game to give it the controls and
  its sound. Linking the same game with itself gives player 2 its own separate save.
  Save states are off while linked.
- Fast-forward: the FF button toggles 4x speed; hold R2 on a controller or Space on a keyboard.
- Rewind: hold REW (L2 on a controller, R on a keyboard) to go back; let go to play on
  from there. MENU > Rewind sets how far back (5-30 seconds, default 10) or turns it off.
  Off while games are linked.
- Cheats: MENU, then Cheats. Add a cheat with a name and its code lines, tick it to turn it
  on. Saved per game. Off during a Wi-Fi link (both phones must run identical games).

## Releasing

App name, package id and version live in `android/gradle.properties`. Signing, building
the Play Store bundle or a shareable APK, and the store checklist are in
[docs/RELEASE.md](docs/RELEASE.md); draft store text in `docs/store/listing.md`, store
graphics in `docs/store/`, and a privacy policy draft in `docs/PRIVACY.md`.

## Roadmap

1. Try it on real devices, fix bugs found with homebrew games.
2. Link cable over the internet.
3. GBA polish: DMA timing, speed tuning on older phones.
4. Optional: a desktop front end.
