cmake_minimum_required(VERSION 3.18)
project(handheldemu CXX)

# The portable core lives at the repository root so other front ends can share it.
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../../../../core ${CMAKE_BINARY_DIR}/emucore)

add_library(handheldemu SHARED jni_bridge.cpp)
target_link_libraries(handheldemu PRIVATE emucore log)

# Android 15+ devices may use 16 KB memory pages; Google Play requires native
# libraries aligned for them.
target_link_options(handheldemu PRIVATE "-Wl,-z,max-page-size=16384")
