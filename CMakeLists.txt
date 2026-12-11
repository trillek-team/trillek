cmake_minimum_required(VERSION 3.30)
# C as well as CXX: GameNetworkingSockets' exported target requires the c_std_99 compile feature.
project(trillek VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── Framework (ADR 0001) ─────────────────────────────────────────────────────
# Pinned to a Framework release tag, or to a commit until the next tag is cut. To take a newer Framework, bump GIT_TAG and
# match vcpkg.json to its manifest.
# To work on both repos at once, point FETCHCONTENT_SOURCE_DIR_GAME_FRAMEWORK at a local checkout.
include(FetchContent)

FetchContent_Declare(
        game_framework
        GIT_REPOSITORY https://github.com/adam4813/game-framework.git
        # v0.14.1 plus the render phase 1 refactor (game-framework #246), UI callbacks that get their widget (#271) and
        # prefabs counted as Asset users (#272). Go back to a tag, and GIT_SHALLOW TRUE, once the Framework cuts one.
        GIT_TAG e46eb2ddbb60389dfe1e945c82d01159e23b2846
        GIT_SHALLOW FALSE
)
FetchContent_MakeAvailable(game_framework)

# ── vcomputer library (Phase 2 Computers) ────────────────────────────────────
# Pinned to the commit TEC uses until upstream tags a release that includes it (the latest tag, v0.5.2, is 40 commits
# older and misses TR3200 fixes). Only the static core builds. To work on it alongside Trillek, point
# FETCHCONTENT_SOURCE_DIR_TRILLEK_VCOMPUTER at a local checkout.
# Cache entries, because the library predates policy CMP0077 and its option() calls ignore plain variables.
set(BUILD_STATIC_VCOMPUTER ON CACHE BOOL "" FORCE)
set(BUILD_DYNAMIC_VCOMPUTER OFF CACHE BOOL "" FORCE)
set(BUILD_TOOLS_VCOMPUTER OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS_VCOMPUTER OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
        trillek_vcomputer
        GIT_REPOSITORY https://github.com/trillek-team/trillek-vcomputer-module.git
        GIT_TAG 1c2ea949a36252622a3d664e36ecbd294f225569
        GIT_SUBMODULES ""
)
# Its cmake_minimum_required predates 3.10, which CMake warns is deprecated on every configure. Raise its policy
# version to 3.10 for its own configure only.
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
FetchContent_MakeAvailable(trillek_vcomputer)
unset(CMAKE_POLICY_VERSION_MINIMUM)

include(cmake/trillek.cmake)

if (BUILD_TESTING)
    enable_testing()
    find_package(GTest CONFIG REQUIRED)
    include(GoogleTest)
endif ()

# ── Targets (ADR 0006) ───────────────────────────────────────────────────────
add_subdirectory(src)
add_subdirectory(apps/client)
add_subdirectory(apps/dedicated_server)
