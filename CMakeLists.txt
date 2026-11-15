cmake_minimum_required(VERSION 3.22.1)
project(armrecomp_native LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)

# Engine core (IR interpreter, PFS0 reader). No JNI dependency: also builds on a host.
add_library(recomp_core STATIC interp.cpp pfs0.cpp selftest.cpp)
target_compile_options(recomp_core PRIVATE -Wall -Wextra)

# Recompiled-game runtime + generated sources (from tools/prepare_android.py).
set(RT ${CMAKE_CURRENT_SOURCE_DIR}/runtime)
file(GLOB GEN_SRC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/generated/*.cpp)
if(NOT GEN_SRC)
  message(STATUS "No generated sources: building with an empty function table")
  set(GEN_SRC ${RT}/table_stub.cpp)
endif()
add_library(botw_rt STATIC ${RT}/rt.cpp ${GEN_SRC})
target_include_directories(botw_rt PUBLIC ${RT} ${CMAKE_CURRENT_SOURCE_DIR}/generated)
# Debug builds default to -O0; lifted code is huge, so keep it optimised.
target_compile_options(botw_rt PRIVATE -O1 -fno-strict-aliasing -w)
if(ANDROID)
  target_link_libraries(botw_rt PUBLIC log)
endif()

add_library(armrecomp_native SHARED jni_bridge.cpp engine_jni.cpp)
target_link_libraries(armrecomp_native PRIVATE recomp_core botw_rt)
