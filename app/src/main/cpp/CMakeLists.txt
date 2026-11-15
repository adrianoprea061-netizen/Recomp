cmake_minimum_required(VERSION 3.22.1)
project(armrecomp_native LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
set(RUNTIME_DIR "${REPO_ROOT}/runtime")
file(GLOB GENERATED_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/generated/*.cpp")
if(NOT GENERATED_SOURCES)
    set(GENERATED_SOURCES "${REPO_ROOT}/table_stub.cpp")
endif()
add_library(armrecomp_native SHARED
    "${REPO_ROOT}/interp.cpp"
    "${REPO_ROOT}/pfs0.cpp"
    "${REPO_ROOT}/selftest.cpp"
    "${REPO_ROOT}/jni_bridge.cpp"
    "${REPO_ROOT}/engine_jni.cpp"
    "${RUNTIME_DIR}/rt.cpp"
    ${GENERATED_SOURCES})
target_include_directories(armrecomp_native PRIVATE "${REPO_ROOT}" "${RUNTIME_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/generated")
target_compile_options(armrecomp_native PRIVATE -O1 -fno-strict-aliasing -Wall -Wextra)
find_library(log-lib log)
target_link_libraries(armrecomp_native PRIVATE ${log-lib})
