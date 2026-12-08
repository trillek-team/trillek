# The two libraries every Game and test builds from (ADR 0006). A file's role comes from its path: anything under a
# client/ directory goes to trillek_client, everything else to trillek_game, and tests/ directories to the matching
# test executable. trillek_game never links trillek_client, so the linker stops code outside client/ depending on it.
# Globbed, so a new file needs no CMake edit.
file(GLOB_RECURSE TRILLEK_ALL_SOURCES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
set(TRILLEK_CLIENT_REGEX "(^|/)client/")
set(TRILLEK_TESTS_REGEX "(^|/)tests/")

set(TRILLEK_GAME_SOURCES ${TRILLEK_ALL_SOURCES})
list(FILTER TRILLEK_GAME_SOURCES EXCLUDE REGEX ${TRILLEK_CLIENT_REGEX})
list(FILTER TRILLEK_GAME_SOURCES EXCLUDE REGEX ${TRILLEK_TESTS_REGEX})

set(TRILLEK_CLIENT_SOURCES ${TRILLEK_ALL_SOURCES})
list(FILTER TRILLEK_CLIENT_SOURCES INCLUDE REGEX ${TRILLEK_CLIENT_REGEX})
list(FILTER TRILLEK_CLIENT_SOURCES EXCLUDE REGEX ${TRILLEK_TESTS_REGEX})

# ── trillek_game: what both worlds run, and the Server halves ────────────────
add_library(trillek_game STATIC ${TRILLEK_GAME_SOURCES})
# Headers are included relative to src/: #include "movement/movement_module.hpp"
target_include_directories(trillek_game PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
trillek_target_setup(trillek_game)

# The vcomputer library declares its include directory per directory, not on its target, so name it here. It is
# SYSTEM and PRIVATE: its headers are C++11 with warnings that aren't Trillek's to fix, and they stay out of
# trillek_game's public headers.
target_include_directories(trillek_game SYSTEM PRIVATE ${trillek_vcomputer_SOURCE_DIR}/include)
target_link_libraries(trillek_game PRIVATE VCOMPUTER_STATIC)
target_compile_options(VCOMPUTER_STATIC PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)

# GameNetworkingSockets carries netcode/'s GNS transport. It is PRIVATE so no header past the transport seam can see
# a GNS header. Its DLL hides protobuf and Abseil, but the exported target still links them into every consumer, and
# Abseil's MSVC-built config adds the MSVC-only linker flag -ignore:4221, which clang++'s GNU driver rejects. So keep
# only its system libraries; vcpkg's applocal step still copies protobuf and Abseil by walking the DLL's imports.
find_package(GameNetworkingSockets CONFIG REQUIRED)
if (TARGET GameNetworkingSockets::shared)
    if (WIN32)
        set_target_properties(GameNetworkingSockets::GameNetworkingSockets PROPERTIES
            INTERFACE_LINK_LIBRARIES "ws2_32;crypt32;winmm;Iphlpapi")
    endif ()
    target_link_libraries(trillek_game PRIVATE GameNetworkingSockets::shared)
elseif (TARGET GameNetworkingSockets::static)
    target_link_libraries(trillek_game PRIVATE GameNetworkingSockets::static)
endif ()

# ── trillek_client: the Client halves ────────────────────────────────────────
add_library(trillek_client STATIC ${TRILLEK_CLIENT_SOURCES})
target_link_libraries(trillek_client PUBLIC trillek_game)
trillek_target_setup(trillek_client)

if (BUILD_TESTING)
    set(TRILLEK_GAME_TESTS ${TRILLEK_ALL_SOURCES})
    list(FILTER TRILLEK_GAME_TESTS INCLUDE REGEX ${TRILLEK_TESTS_REGEX})
    list(FILTER TRILLEK_GAME_TESTS EXCLUDE REGEX ${TRILLEK_CLIENT_REGEX})

    set(TRILLEK_CLIENT_TESTS ${TRILLEK_ALL_SOURCES})
    list(FILTER TRILLEK_CLIENT_TESTS INCLUDE REGEX ${TRILLEK_TESTS_REGEX})
    list(FILTER TRILLEK_CLIENT_TESTS INCLUDE REGEX ${TRILLEK_CLIENT_REGEX})

    # The Computer tests boot the ROMs in Trillek's assets/ headless, through the Framework's HeadlessPlatform.
    add_trillek_test(trillek_game_test trillek_game ${TRILLEK_GAME_TESTS})
    target_compile_definitions(trillek_game_test PRIVATE TRILLEK_ASSET_DIR="${PROJECT_SOURCE_DIR}/assets")
    # Device tests plug Trillek's library devices (computers/server/*_device.hpp) into a bare VComputer, so they see the
    # library's headers, SYSTEM as above.
    target_include_directories(trillek_game_test SYSTEM PRIVATE ${trillek_vcomputer_SOURCE_DIR}/include)

    # Headless Client worlds through the Framework's HeadlessPlatform. The Netcode Harness loads the hangar from
    # Trillek's assets/ into a Server and its Clients.
    add_trillek_test(trillek_client_test trillek_client ${TRILLEK_CLIENT_TESTS})
    target_compile_definitions(trillek_client_test PRIVATE TRILLEK_ASSET_DIR="${PROJECT_SOURCE_DIR}/assets")
    target_include_directories(trillek_client_test SYSTEM PRIVATE ${trillek_vcomputer_SOURCE_DIR}/include)
endif ()
