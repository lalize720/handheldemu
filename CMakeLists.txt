# Desktop build of the core plus the headless test runner.
# The Android app builds the core separately through android/app/src/main/cpp.
cmake_minimum_required(VERSION 3.18)
project(emulator CXX)
add_subdirectory(core)
add_executable(emu_headless tools/headless/main.cpp)
target_link_libraries(emu_headless PRIVATE emucore)

# Unit test for the GBA cartridge clock: ./build/emu_rtc_test
add_executable(emu_rtc_test tools/tests/rtc_test.cpp)
target_link_libraries(emu_rtc_test PRIVATE emucore)

# Sound output filtering test: ./build/emu_apu_test
add_executable(emu_apu_test tools/tests/apu_test.cpp)
target_link_libraries(emu_apu_test PRIVATE emucore)

# Link cable test: ./build/emu_link_test [tools/gba-link-test/linktest.gba]
add_executable(emu_link_test tools/tests/link_test.cpp)
target_link_libraries(emu_link_test PRIVATE emucore)

# Save-state round trip test: ./build/emu_state_test <roms...>
add_executable(emu_state_test tools/tests/state_test.cpp)
target_link_libraries(emu_state_test PRIVATE emucore)

# Cheat codes: decoding and applying (GB GameShark/Game Genie, GBA formats): ./build/emu_cheat_test
add_executable(emu_cheat_test tools/tests/cheat_test.cpp)
target_link_libraries(emu_cheat_test PRIVATE emucore)

# Rewind: ./build/emu_rewind_test <rom> [<rom> ...]
add_executable(emu_rewind_test tools/tests/rewind_test.cpp)
target_link_libraries(emu_rewind_test PRIVATE emucore)
