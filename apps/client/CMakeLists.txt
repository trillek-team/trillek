# The Client executable. Its target name differs from the trillek_client library's; the binary keeps the name.
add_executable(trillek_client_game main.cpp client_module.cpp)
set_target_properties(trillek_client_game PROPERTIES OUTPUT_NAME trillek_client)
target_link_libraries(trillek_client_game PRIVATE trillek_client)
trillek_executable_setup(trillek_client_game)
