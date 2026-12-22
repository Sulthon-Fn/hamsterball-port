cmake_minimum_required(VERSION 3.22)

project(hamsterball_port
    VERSION 0.2.0
    DESCRIPTION "Hamsterball Native Cross-Platform Port (C++20 + SDL3 + OpenGL ES 3.0)"
    LANGUAGES C CXX
)

# ------------------------------------------------------------------------------
# Global C++20 configuration (Desktop 64-bit & Android ARM64)
# ------------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ------------------------------------------------------------------------------
# Build Options
# ------------------------------------------------------------------------------
option(HAMSTERBALL_BUILD_CLI_TOOLS "Build headless CLI tools (meshworld_inspect, mesh_inspect)" ON)
option(HAMSTERBALL_BUILD_TESTS     "Build unit tests (CTest)" ON)
option(HAMSTERBALL_ENABLE_SDL3     "Enable SDL3 + OpenGL ES 3.0 runtime targets" OFF)

# Single source of truth for SDL3 version (parsed by android/app/build.gradle.kts)
set(HAMSTERBALL_SDL3_TAG "release-3.2.30" CACHE STRING "Pinned SDL3 git tag (shared with Android Gradle)")

# ------------------------------------------------------------------------------
# Optional SDL3 Integration via FetchContent (Desktop GUI / Offscreen & Android NDK)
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
        set(SDL_ANDROID_JAR OFF CACHE BOOL "" FORCE)
    else()
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
    endif()

    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG        ${HAMSTERBALL_SDL3_TAG}
        GIT_SHALLOW    TRUE
        GIT_PROGRESS   TRUE
    )
    FetchContent_MakeAvailable(SDL3)
endif()

# ------------------------------------------------------------------------------
# Core Library (Pure C++20: parsers, math, physics, input mapper, follow camera)
# Compiles cleanly headless AND with SDL3/Android NDK.
# ------------------------------------------------------------------------------
add_library(hamsterball_core STATIC
    src/core/BinaryReader.hpp
    src/core/MeshWorldLoader.hpp
    src/core/MeshWorldLoader.cpp
    src/core/MeshLoader.hpp
    src/core/MeshLoader.cpp
    src/core/ObjExporter.hpp
    src/core/ObjExporter.cpp
    src/math/MathTypes.hpp
    src/physics/CollisionWorld.hpp
    src/physics/CollisionWorld.cpp
    src/physics/BallPhysics.hpp
    src/physics/BallPhysics.cpp
    src/input/InputMapper.hpp
    src/input/InputMapper.cpp
    src/camera/FollowCamera.hpp
    src/camera/FollowCamera.cpp
    src/camera/FreeCamera.hpp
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
# OpenGL ES 3.0 Renderer & Interactive / Offscreen Runtime (SDL3 + GLES 3.0)
# ------------------------------------------------------------------------------
if(HAMSTERBALL_ENABLE_SDL3 OR ANDROID)
    add_library(hamsterball_render STATIC
        src/render/GlApi.hpp
        src/render/GlApi.cpp
        src/render/TextureCache.hpp
        src/render/TextureCache.cpp
        src/render/SceneRenderer.hpp
        src/render/SceneRenderer.cpp
    )
    target_link_libraries(hamsterball_render PUBLIC hamsterball_core SDL3::SDL3)
    hamsterball_apply_warnings(hamsterball_render)

    if(NOT ANDROID)
        find_package(PNG QUIET)
        if(PNG_FOUND)
            target_link_libraries(hamsterball_render PRIVATE PNG::PNG)
            target_compile_definitions(hamsterball_render PRIVATE HAMSTERBALL_HAS_LIBPNG=1)
        endif()
    endif()

    if(ANDROID)
        add_library(main SHARED src/main.cpp)
        target_link_libraries(main
            PRIVATE
                hamsterball_render
                SDL3::SDL3
                GLESv3
                EGL
                android
                log
        )
        target_compile_definitions(main PRIVATE HAMSTERBALL_PLATFORM_ANDROID=1)
        hamsterball_apply_warnings(main)
    else()
        add_executable(hamsterball_viewer src/main.cpp)
        target_link_libraries(hamsterball_viewer PRIVATE hamsterball_render SDL3::SDL3)
        hamsterball_apply_warnings(hamsterball_viewer)
    endif()
endif()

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
# Unit Tests (CTest: .MESHWORLD, .MESH, & M2 Physics/Collision/Input/Camera)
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

    add_executable(test_physics_m2
        tests/test_physics_m2.cpp
    )
    target_link_libraries(test_physics_m2 PRIVATE hamsterball_core)
    hamsterball_apply_warnings(test_physics_m2)
    set(HAMSTERBALL_CASCADE_DEFAULT
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/Levels/LevelCascade.MESHWORLD"
    )
    target_compile_definitions(test_physics_m2
        PRIVATE
            HAMSTERBALL_LEVEL_CASCADE_PATH="${HAMSTERBALL_CASCADE_DEFAULT}"
    )
    add_test(NAME physics_unit_tests COMMAND test_physics_m2)
endif()
