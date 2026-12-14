cmake_minimum_required(VERSION 3.18)
project(emucore CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(emucore STATIC
    src/common/core_factory.cpp
    src/gb/apu.cpp
    src/gb/cartridge.cpp
    src/gb/cpu.cpp
    src/gb/gameboy.cpp
    src/gb/ppu.cpp
    src/gba/gba.cpp
)
target_include_directories(emucore PUBLIC include)
if(NOT MSVC)
    target_compile_options(emucore PRIVATE -Wall -Wextra -O2)
endif()
