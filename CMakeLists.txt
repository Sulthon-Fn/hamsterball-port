cmake_minimum_required(VERSION 3.22)

project(hamsterball_port
    VERSION 0.1.0
    DESCRIPTION "Hamsterball Native Cross-Platform Port (C++20 + SDL3 + OpenGL ES 3.0)"
    LANGUAGES C CXX
)

# ------------------------------------------------------------------------------
# Global C++20 configuration (Desktop 64-bit & Android ARM64)
# ------------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ------------------------------------------------------------------------------
# Build Options
# ------------------------------------------------------------------------------
option(HAMSTERBALL_BUILD_CLI_TOOLS "Build headless CLI tools (meshworld_inspect)" ON)
option(HAMSTERBALL_BUILD_TESTS     "Build unit tests (CTest)" ON)
option(HAMSTERBALL_ENABLE_SDL3     "Enable SDL3 + OpenGL ES 3.0 runtime targets" OFF)

# ------------------------------------------------------------------------------
# Optional SDL3 Integration via FetchContent (Ready for M1+ GUI / Android NDK)
# ------------------------------------------------------------------------------
if(HAMSTERBALL_ENABLE_SDL3 OR ANDROID)
    include(FetchContent)

    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)

    if(ANDROID)
        set(SDL_SHARED ON CACHE BOOL "" FORCE)
        set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    else()
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
    endif()

    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG        release-3.2.30
        GIT_SHALLOW    TRUE
        GIT_PROGRESS   TRUE
    )
    FetchContent_MakeAvailable(SDL3)
endif()

# ------------------------------------------------------------------------------
# Core Library (Pure C++20, headless, no X11/Wayland/Win32/DirectX/BASS)
# ------------------------------------------------------------------------------
add_library(hamsterball_core STATIC
    src/core/BinaryReader.hpp
    src/core/MeshWorldLoader.hpp
    src/core/MeshWorldLoader.cpp
    src/core/MeshLoader.hpp
    src/core/MeshLoader.cpp
    src/core/ObjExporter.hpp
    src/core/ObjExporter.cpp
)

target_include_directories(hamsterball_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_features(hamsterball_core PUBLIC cxx_std_20)

if(HAMSTERBALL_ENABLE_SDL3 OR ANDROID)
    target_link_libraries(hamsterball_core PUBLIC SDL3::SDL3)
    target_compile_definitions(hamsterball_core PUBLIC HAMSTERBALL_HAS_SDL3=1)
endif()

function(hamsterball_apply_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target_name} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wconversion
            -Wsign-conversion
        )
    endif()
endfunction()

hamsterball_apply_warnings(hamsterball_core)

# ------------------------------------------------------------------------------
# Headless CLI Tools: meshworld_inspect & mesh_inspect
# ------------------------------------------------------------------------------
if(HAMSTERBALL_BUILD_CLI_TOOLS AND NOT ANDROID)
    add_executable(meshworld_inspect
        src/tools/meshworld_inspect.cpp
    )
    target_link_libraries(meshworld_inspect PRIVATE hamsterball_core)
    hamsterball_apply_warnings(meshworld_inspect)

    add_executable(mesh_inspect
        src/tools/mesh_inspect.cpp
    )
    target_link_libraries(mesh_inspect PRIVATE hamsterball_core)
    hamsterball_apply_warnings(mesh_inspect)
endif()

# ------------------------------------------------------------------------------
# Unit Tests (CTest + Synthetic .MESHWORLD & .MESH Binary Generators)
# ------------------------------------------------------------------------------
if(HAMSTERBALL_BUILD_TESTS AND NOT ANDROID)
    enable_testing()

    add_executable(test_meshworld
        tests/test_meshworld.cpp
    )
    target_link_libraries(test_meshworld PRIVATE hamsterball_core)
    hamsterball_apply_warnings(test_meshworld)
    add_test(NAME meshworld_unit_tests COMMAND test_meshworld)

    add_executable(test_mesh
        tests/test_mesh.cpp
    )
    target_link_libraries(test_mesh PRIVATE hamsterball_core)
    hamsterball_apply_warnings(test_mesh)
    add_test(NAME mesh_unit_tests COMMAND test_mesh)
endif()

# ------------------------------------------------------------------------------
# Android NDK Shared Library Placeholder (Activated when GUI src/main.cpp exists)
# ------------------------------------------------------------------------------
if(ANDROID AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
    add_library(main SHARED
        src/main.cpp
    )

    target_link_libraries(main
        PRIVATE
            hamsterball_core
            SDL3::SDL3
            GLESv3
            EGL
            android
            log
    )

    target_compile_definitions(main PRIVATE HAMSTERBALL_PLATFORM_ANDROID=1)
endif()
