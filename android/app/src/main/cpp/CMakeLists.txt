# ouyaWind: the game (source/) as a library for Android 4.1 and later, OpenGL ES 2.0 (source/platform/android)
cmake_minimum_required(VERSION 3.18)
project(ouyawind C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)

get_filename_component(GAME "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../source" ABSOLUTE)
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS ${GAME}/*.cpp ${GAME}/*.c)
list(FILTER GAME_SOURCES EXCLUDE REGEX "/platform/vita/")

add_library(ouyawind SHARED ${GAME_SOURCES})
target_include_directories(ouyawind PRIVATE ${GAME} ${GAME}/legacy)
# The Vita build's flags (-O3 for the Cortex-A9), with Android's calling convention
target_compile_options(ouyawind PRIVATE -O3 -g -march=armv7-a -mtune=cortex-a9 -mfpu=neon -fvisibility=hidden
  -ffunction-sections -fdata-sections -fno-math-errno -Wall -Wno-unused-function -Wno-unused-variable -Wno-format
  -Wno-unused-const-variable -Wno-unused-but-set-variable)
target_compile_options(ouyawind PRIVATE
  "$<$<COMPILE_LANGUAGE:CXX>:-fno-rtti;-fno-exceptions;-include;${GAME}/platform/android/android_compat.h>")
target_link_options(ouyawind PRIVATE -Wl,--gc-sections -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc
  -Wl,--wrap=memalign -Wl,--wrap=free)
target_link_libraries(ouyawind GLESv2 EGL OpenSLES z log android m dl)
