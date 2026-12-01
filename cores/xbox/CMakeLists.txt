# RecompArch: the original Xbox core (recipes whose "core" is core_xbox).
#
# Built on xboxrecomp (github.com/sp00nznet/xboxrecomp, MIT; its APU library is from xemu,
# LGPL-2.1-or-later): its Python pipeline turns a game's default.xbe (x86) into C, and its
# runtime libraries supply the Xbox kernel, D3D8 on D3D11, DirectSound, the APU and input.
# Its own CMake project, like cores/x360; it builds with MSVC.
#
#   cmake -S cores/xbox -B cores/xbox/out/build -G Ninja -DXBOXRECOMP_DIR=<xboxrecomp clone>
#   cmake --build cores/xbox/out/build
#
# For now it builds recomparch_xbox_check (the toolkit's libraries build and link here,
# without any game). A game's program comes with its disc: the pipeline's output and the
# game's main.c, following xboxrecomp's templates/new-game (docs/adding-a-game.md, "Original
# Xbox games").
cmake_minimum_required(VERSION 3.20)
project(RecompArchXbox C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

get_filename_component(RECOMPARCH_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(XBOXRECOMP_DIR "" CACHE PATH "The xboxrecomp toolkit (a clone of github.com/sp00nznet/xboxrecomp)")
if(NOT XBOXRECOMP_DIR OR NOT EXISTS "${XBOXRECOMP_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "XBOXRECOMP_DIR must point at a clone of github.com/sp00nznet/xboxrecomp (v0.18.0 is known to build)")
endif()

add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX)
add_subdirectory("${XBOXRECOMP_DIR}" xboxrecomp)

# No game needed: the toolkit's libraries build and link with this project
add_executable(recomparch_xbox_check selftest/main.c)
target_link_libraries(recomparch_xbox_check PRIVATE xbox_kernel)

# the recipes of this core (games are added once they have a disc and a pipeline run)
file(GLOB recipes CONFIGURE_DEPENDS "${RECOMPARCH_ROOT}/recipes/*/*/recipe.json")
foreach(json ${recipes})
    file(READ "${json}" j)
    string(JSON core ERROR_VARIABLE no_core GET "${j}" core)
    if(NOT no_core AND core STREQUAL "core_xbox")
        get_filename_component(dir "${json}" DIRECTORY)
        get_filename_component(game "${dir}" NAME)
        message(STATUS "Xbox game ${game}: recipe found; its program is not set up yet (needs the disc)")
    endif()
endforeach()
