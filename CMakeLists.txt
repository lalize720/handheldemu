# Desktop build of the core plus the headless test runner.
# The Android app builds the core separately through android/app/src/main/cpp.
cmake_minimum_required(VERSION 3.18)
project(emulator CXX)
add_subdirectory(core)
add_executable(emu_headless tools/headless/main.cpp)
target_link_libraries(emu_headless PRIVATE emucore)
