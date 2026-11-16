cmake_minimum_required(VERSION 3.22.1)
project(armrecomp_native LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)

# The runtime has ONE source of truth: <repo>/runtime. This project must live in <repo>/launcher.
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../" ABSOLUTE)
set(RT "${REPO_ROOT}/runtime")
if(NOT EXISTS "${RT}/botw_rt.h")
  message(FATAL_ERROR "runtime/ not found at ${RT}. Keep this project inside the repository as launcher/.")
endif()

# Engine core (IR interpreter, PFS0/HFS0/RomFS readers, self-tests). No JNI dependency, so it also builds on a host.
add_library(recomp_core STATIC
  "${REPO_ROOT}/interp.cpp"
  "${REPO_ROOT}/pfs0.cpp"
  "${REPO_ROOT}/hfs0.cpp"
  "${REPO_ROOT}/romfs.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/detect.cpp"
  "${REPO_ROOT}/selftest.cpp"
)
target_include_directories(recomp_core PRIVATE "${REPO_ROOT}" "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(recomp_core PRIVATE -Wall -Wextra)

# Recompiled-game runtime + generated sources (tools/prepare_android.py --target launcher).
file(GLOB GEN_SRC CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/generated/*.cpp")
if(NOT GEN_SRC)
  message(STATUS "No generated sources: building with an empty function table")
  set(GEN_SRC "${REPO_ROOT}/table_stub.cpp")
endif()
add_library(botw_rt STATIC "${RT}/rt.cpp" ${GEN_SRC})
target_include_directories(botw_rt PUBLIC "${RT}" "${CMAKE_CURRENT_SOURCE_DIR}/generated")
# Debug builds default to -O0; lifted code is huge, so keep it optimised.
target_compile_options(botw_rt PRIVATE -O1 -fno-strict-aliasing -w)
if(ANDROID)
  target_link_libraries(botw_rt PUBLIC log)
endif()

add_library(armrecomp_native SHARED jni_bridge.cpp engine_jni.cpp vk_probe.cpp)
target_link_libraries(armrecomp_native PRIVATE recomp_core botw_rt)
if(ANDROID)
  find_library(VK_LIB vulkan)
  if(VK_LIB)
    target_link_libraries(armrecomp_native PRIVATE ${VK_LIB})
    target_compile_definitions(armrecomp_native PRIVATE RT_VK_LINKED=1)
  else()
    message(STATUS "libvulkan not found: the Vulkan probe will report that it is unavailable")
  endif()
endif()
