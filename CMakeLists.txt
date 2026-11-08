cmake_minimum_required(VERSION 3.30)
project(trillek VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── Framework (ADR 0001) ─────────────────────────────────────────────────────
# Pinned to a Framework release tag. To take a newer Framework, bump GIT_TAG and match vcpkg.json to its manifest.
# To work on both repos at once, point FETCHCONTENT_SOURCE_DIR_GAME_FRAMEWORK at a local checkout.
include(FetchContent)

FetchContent_Declare(
    game_framework
    GIT_REPOSITORY https://github.com/adam4813/game-framework.git
    GIT_TAG v0.8.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(game_framework)

include(cmake/trillek.cmake)

if (BUILD_TESTING)
    enable_testing()
    find_package(GTest CONFIG REQUIRED)
    include(GoogleTest)
endif ()

# ── Targets (ADR 0003) ───────────────────────────────────────────────────────
add_subdirectory(shared)
add_subdirectory(client)
add_subdirectory(server)
