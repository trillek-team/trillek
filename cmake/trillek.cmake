# Shared CMake helpers for Trillek's targets (ADR 0003).
#
# The Framework's own setup_game_target() is not used because it reads variables that a FetchContent consumer does not
# see (GAME_COMPILE_OPTS lives in the Framework's directory scope) and it copies only the consuming repo's assets/,
# which leaves out the Framework's shaders. Once the Framework layers a Game's assets over its own on main (see
# cmake/GameTarget.cmake there), executables can call setup_game_target() instead of trillek_executable_setup().

set(TRILLEK_COMPILE_OPTS
    $<$<AND:$<COMPILE_LANG_AND_ID:CXX,MSVC>,$<OR:$<CONFIG:Debug>,$<CONFIG:RelWithDebInfo>>>:/Zi>
    $<$<AND:$<NOT:$<COMPILE_LANG_AND_ID:CXX,MSVC>>,$<OR:$<CONFIG:Debug>,$<CONFIG:RelWithDebInfo>>>:-g>
    $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/permissive-;/W4;/w14322>
    $<$<CXX_COMPILER_ID:Clang>:-Wall;-Wpedantic;-Werror=return-type>
)

# trillek_target_setup(<target>)
# Compile options, the Framework link and the version definition, for libraries and executables alike.
function(trillek_target_setup target)
    target_compile_options(${target} PRIVATE ${TRILLEK_COMPILE_OPTS})
    target_link_libraries(${target} PUBLIC game_framework::engine_lib)
    target_compile_definitions(${target} PRIVATE GAME_VERSION="${PROJECT_VERSION}")
endfunction()

# trillek_executable_setup(<target>)
# trillek_target_setup plus an assets/ directory next to the binary: the Framework's assets first, then Trillek's own
# layered over them, because the engine looks up its shaders and config under <executable dir>/assets.
# The copy is its own always-run target rather than a POST_BUILD step, which runs only when the executable relinks and
# so left an edited level or model stale. copy_directory_if_different keeps an unchanged copy cheap.
function(trillek_executable_setup target)
    trillek_target_setup(${target})

    set(asset_commands
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            ${game_framework_SOURCE_DIR}/assets $<TARGET_FILE_DIR:${target}>/assets)
    if (EXISTS ${PROJECT_SOURCE_DIR}/assets)
        list(APPEND asset_commands
            COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
                ${PROJECT_SOURCE_DIR}/assets $<TARGET_FILE_DIR:${target}>/assets)
    endif ()
    add_custom_target(${target}_assets ALL ${asset_commands}
        COMMENT "Copying assets next to ${target}")
    add_dependencies(${target} ${target}_assets)
endfunction()

# trillek_sources(<out-var>)
# Every .cpp under the calling directory except tests/ and main.cpp, so new files need no CMake edit.
function(trillek_sources out_var)
    file(GLOB_RECURSE found CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
    list(FILTER found EXCLUDE REGEX "/tests/")
    list(FILTER found EXCLUDE REGEX "/main\\.cpp$")
    set(${out_var} ${found} PARENT_SCOPE)
endfunction()

# add_trillek_test(<name> <sources>...)
# A GoogleTest executable linked against the calling target's library (set TRILLEK_TEST_LIBS first) and registered with
# ctest.
function(add_trillek_test name)
    add_executable(${name} ${ARGN})
    target_compile_options(${name} PRIVATE ${TRILLEK_COMPILE_OPTS})
    target_link_libraries(${name} PRIVATE GTest::gtest GTest::gtest_main ${TRILLEK_TEST_LIBS})
    gtest_discover_tests(${name})
endfunction()
