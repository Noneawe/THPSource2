cmake_minimum_required(VERSION 3.22)
project(OpenTonyAndroid C CXX)

get_filename_component(TOOLS "${CMAKE_CURRENT_SOURCE_DIR}/../.tools/android" ABSOLUTE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
add_subdirectory("${TOOLS}/SDL3-3.4.2" SDL3)   # before the port: its forced include and flags are not SDL's

# long double is 128-bit on both Android ABIs, and Android draws with OpenGL ES
set(OPENTONY_MATH_DOUBLE ON CACHE BOOL "" FORCE)
set(OPENTONY_GLES ON CACHE BOOL "" FORCE)
set(OPENTONY_SDL3_INCLUDE "${TOOLS}/SDL3-3.4.2/include" CACHE PATH "" FORCE)
set(OPENTONY_FFMPEG_INCLUDE "${TOOLS}/ffmpeg/${ANDROID_ABI}/out/include" CACHE PATH "" FORCE)
add_subdirectory(../src/linux port)
