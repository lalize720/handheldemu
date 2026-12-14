# HandheldEmu (working name)

A Game Boy, Game Boy Color and Game Boy Advance emulator, Android first.

No games or BIOS files are included. Players load their own ROM files.

## Status (v0.1)

| System | State |
|---|---|
| Game Boy | Playable core: CPU, graphics, timers, sound, MBC1/2/3/5 carts, battery saves |
| Game Boy Color | Playable core: colour palettes, VRAM/WRAM banking, double speed, HDMA |
| Game Boy Advance | Placeholder. The app recognises `.gba` files and says support is coming |

Test results (open test ROMs, run with `tools/run_gb_tests.sh`):
Blargg `cpu_instrs` (all 11), `instr_timing`, `mem_timing`, `mem_timing-2`, `halt_bug`,
`interrupt_time` pass. `dmg-acid2` and `cgb-acid2` render correctly.
Sound has not been accuracy-tested yet.

## Layout

```
core/                 Portable C++17 emulator core, no dependencies
  include/emu/core.h  The only API front ends use (Core interface + factory)
  src/gb/             Game Boy / Color: cpu, ppu, apu, cartridge, gameboy (bus, timer, DMA)
  src/gba/            Game Boy Advance (stub for now)
  src/common/         System detection and core factory
tools/headless/       Desktop runner for test ROMs (prints serial output, dumps a PPM)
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

- Start screen with an "Open ROM" button (system file picker, any folder).
- Game screen with on-screen d-pad, A, B, Start, Select (L/R for GBA).
- Physical controllers and keyboards work (arrows, Z/X, Enter, Backspace, A/S).
- Battery saves are written to app storage when the game is paused or closed.

## Roadmap

1. Try it on real devices, fix bugs found with homebrew games.
2. Save states, fast forward, settings screen (scaling, controls layout, colour palette).
3. Game Boy Advance core: ARM7TDMI CPU (ARM + Thumb), memory map and DMA,
   timers, tile and bitmap graphics modes, sound, and a high-level BIOS so a
   BIOS dump is optional.
4. Optional: rewind, link cable, cheats, a desktop front end.
