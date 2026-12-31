# The Client executable. Its target name differs from the trillek_client library's; the binary keeps the name.
add_executable(trillek_client_game main.cpp client_module.cpp graphics.cpp)
set_target_properties(trillek_client_game PROPERTIES OUTPUT_NAME trillek_client)
target_link_libraries(trillek_client_game PRIVATE trillek_client)
trillek_executable_setup(trillek_client_game)
# The Framework's: Dawn's DLLs beside the binary, which vcpkg's own copy step misses.
engine_copy_webgpu_runtime(trillek_client_game)
# That gives a Debug Client Dawn's Release abseil_dll.dll, and a process loads only one DLL of that name. Debug protobuf,
# which Debug GameNetworkingSockets loads, asserts at start-up on a Release Abseil. So a Debug Client takes both of them
# Release too: GameNetworkingSockets passes only plain data across its interface, so mixing is safe. This comes after
# vcpkg's copy step and the call above, both POST_BUILD, and overwrites what they put there.
if (WIN32)
    set(release_bin "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
    add_custom_command(TARGET trillek_client_game POST_BUILD
        COMMAND "$<$<CONFIG:Debug>:${CMAKE_COMMAND};-E;copy_if_different;${release_bin}/GameNetworkingSockets.dll;${release_bin}/libprotobuf.dll;$<TARGET_FILE_DIR:trillek_client_game>>"
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
endif ()
