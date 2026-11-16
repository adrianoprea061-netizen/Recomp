cmake_minimum_required(VERSION 3.22.1)
project(armrecomp_native LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)

# Resolve repository root from the launcher layout. This project lives under <repo>/launcher.
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../" ABSOLUTE)
set(RT "${REPO_ROOT}/runtime")
if(NOT EXISTS "${RT}/botw_rt.h")
  message(FATAL_ERROR "runtime/ not found at ${RT}. Keep this project inside the repository as launcher/.")
endif()

# Engine core (IR interpreter, PFS0/HFS0/RomFS readers, self-tests). Some branches keep
# these sources at the repo root, while newer layouts place the reader sources under launcher/.
set(RECOMP_CORE_SOURCES)
foreach(src IN ITEMS detect.cpp interp.cpp pfs0.cpp selftest.cpp hfs0.cpp romfs.cpp)
  set(candidate "${CMAKE_CURRENT_SOURCE_DIR}/${src}")
  if(NOT EXISTS "${candidate}")
    set(candidate "${REPO_ROOT}/${src}")
  endif()
  if(EXISTS "${candidate}")
    list(APPEND RECOMP_CORE_SOURCES "${candidate}")
  else()
    message(FATAL_ERROR "Required native source not found: ${src}")
  endif()
endforeach()
add_library(recomp_core STATIC ${RECOMP_CORE_SOURCES})
target_include_directories(recomp_core PRIVATE "${REPO_ROOT}" "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(recomp_core PRIVATE -Wall -Wextra)

# Recompiled-game runtime + generated sources (tools/prepare_android.py --target launcher).
set(GEN_SRC)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/generated")
  file(GLOB GEN_SRC CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/generated/*.cpp")
endif()
if(NOT GEN_SRC)
  message(STATUS "No generated sources: building with an empty function table")
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/table_stub.cpp")
    set(GEN_SRC "${CMAKE_CURRENT_SOURCE_DIR}/table_stub.cpp")
  elseif(EXISTS "${REPO_ROOT}/table_stub.cpp")
    set(GEN_SRC "${REPO_ROOT}/table_stub.cpp")
  else()
    message(FATAL_ERROR "table_stub.cpp not found")
  endif()
endif()
add_library(botw_rt STATIC "${RT}/rt.cpp" ${GEN_SRC})
target_include_directories(botw_rt PUBLIC "${RT}" "${CMAKE_CURRENT_SOURCE_DIR}/generated")
# Debug builds default to -O0; lifted code is huge, so keep it optimised.
target_compile_options(botw_rt PRIVATE -O1 -fno-strict-aliasing -w)
if(ANDROID)
  target_link_libraries(botw_rt PUBLIC log)
endif()

# JNI bridge and Vulkan probe live in this directory for the launcher build.
set(NATIVE_APP_SOURCES
  "${CMAKE_CURRENT_SOURCE_DIR}/jni_bridge.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/engine_jni.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/vk_probe.cpp"
)
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/jni_bridge.cpp")
  set(NATIVE_APP_SOURCES "${REPO_ROOT}/jni_bridge.cpp" "${REPO_ROOT}/engine_jni.cpp")
endif()
add_library(armrecomp_native SHARED ${NATIVE_APP_SOURCES})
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
