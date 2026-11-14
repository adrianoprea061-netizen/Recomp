cmake_minimum_required(VERSION 3.22.1)
project(armrecomp_native LANGUAGES CXX)
add_library(armrecomp_native SHARED native_stub.cpp)
target_compile_features(armrecomp_native PRIVATE cxx_std_17)
