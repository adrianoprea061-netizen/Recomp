cmake_minimum_required(VERSION 3.22.1)
project(armrecomp_native LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)

# This CMake project is nested under <repo>/launcher/app/src/main/cpp.
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../" ABSOLUTE)
set(RT "${REPO_ROOT}/runtime")
if(NOT EXISTS "${RT}/botw_rt.h")
  message(FATAL_ERROR "runtime/ not found at ${RT}. Expected this project inside <repo>/launcher.")
endif()

# Native sources may live in this directory or at the repository root, depending on
# which pieces of the launcher have been migrated. Prefer the local copy when present.
function(resolve_native_source out_var filename)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${filename}")
    set(${out_var} "${CMAKE_CURRENT_SOURCE_DIR}/${filename}" PARENT_SCOPE)
  elseif(EXISTS "${REPO_ROOT}/${filename}")
    set(${out_var} "${REPO_ROOT}/${filename}" PARENT_SCOPE)
  else()
    message(FATAL_ERROR "Required native source not found: ${filename}")
  endif()
endfunction()

set(RECOMP_CORE_SOURCES)
foreach(filename IN ITEMS interp.cpp pfs0.cpp hfs0.cpp romfs.cpp detect.cpp selftest.cpp nso_analyzer.cpp)
  resolve_native_source(source "${filename}")
  list(APPEND RECOMP_CORE_SOURCES "${source}")
endforeach()
add_library(recomp_core STATIC ${RECOMP_CORE_SOURCES})
target_include_directories(recomp_core PRIVATE "${REPO_ROOT}" "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(recomp_core PRIVATE -Wall -Wextra)

# Recompiled-game runtime and generated sources.
file(GLOB GEN_SRC CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/generated/*.cpp")
if(NOT GEN_SRC)
  message(STATUS "No generated sources: building with an empty function table")
  resolve_native_source(TABLE_STUB table_stub.cpp)
  set(GEN_SRC "${TABLE_STUB}")
endif()
add_library(botw_rt STATIC "${RT}/rt.cpp" ${GEN_SRC})
target_include_directories(botw_rt PUBLIC "${RT}" "${CMAKE_CURRENT_SOURCE_DIR}/generated")
target_compile_options(botw_rt PRIVATE -O1 -fno-strict-aliasing -w)
if(ANDROID)
  target_link_libraries(botw_rt PUBLIC log)
endif()

set(NATIVE_APP_SOURCES)
foreach(filename IN ITEMS jni_bridge.cpp engine_jni.cpp)
  resolve_native_source(source "${filename}")
  list(APPEND NATIVE_APP_SOURCES "${source}")
endforeach()
# The Vulkan probe is launcher-specific and optional for older layouts.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vk_probe.cpp")
  list(APPEND NATIVE_APP_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/vk_probe.cpp")
elseif(EXISTS "${REPO_ROOT}/vk_probe.cpp")
  list(APPEND NATIVE_APP_SOURCES "${REPO_ROOT}/vk_probe.cpp")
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
# Prefer the runtime headers over any stale repository-root copies of the same names.
target_include_directories(armrecomp_native PRIVATE
  "${RT}"
  "${REPO_ROOT}"
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/generated"
)
