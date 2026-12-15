cmake_minimum_required(VERSION 3.18)
project(emucore CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(emucore STATIC
    src/common/core_factory.cpp
    src/common/cheats.cpp
    src/common/rewind.cpp
    src/gb/apu.cpp
    src/gb/cartridge.cpp
    src/gb/cpu.cpp
    src/gb/gameboy.cpp
    src/gb/ppu.cpp
    src/gb/state.cpp
    src/gba/apu.cpp
    src/gba/arm7.cpp
    src/gba/backup.cpp
    src/gba/gba.cpp
    src/gba/hle_bios.cpp
    src/gba/ppu.cpp
    src/gba/rtc.cpp
    src/gba/state.cpp
)
target_include_directories(emucore PUBLIC include)
if(NOT MSVC)
    target_compile_options(emucore PRIVATE -Wall -Wextra -O2)
endif()
