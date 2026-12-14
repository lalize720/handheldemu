cmake_minimum_required(VERSION 3.18)
project(handheldemu CXX)

# The portable core lives at the repository root so other front ends can share it.
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../../../../core ${CMAKE_BINARY_DIR}/emucore)

add_library(handheldemu SHARED jni_bridge.cpp)
target_link_libraries(handheldemu PRIVATE emucore log)
