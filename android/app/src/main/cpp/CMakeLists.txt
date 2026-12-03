cmake_minimum_required(VERSION 3.22.1)
project(fab)

# Repo root: android/app/src/main/cpp -> ../../../../..
get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)

file(GLOB ENGINE_SRC
    ${ROOT}/src/app/*.cpp
    ${ROOT}/lib/fab_core/src/*.cpp)

add_library(fab SHARED
    fab_phone.cpp
    ${ENGINE_SRC}
    ${ROOT}/lib/fab_sim/src/fake_ecu.cpp)

target_include_directories(fab PRIVATE
    ${ROOT}/src/app
    ${ROOT}/lib/fab_core/src
    ${ROOT}/lib/fab_sim/src)

target_compile_definitions(fab PRIVATE FAB_PHONE)
target_compile_options(fab PRIVATE -O2 -w)
target_link_libraries(fab android log)
