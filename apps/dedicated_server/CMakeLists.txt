# The Dedicated Server executable. It links only trillek_game, never trillek_client (ADR 0006).
add_executable(trillek_dedicated_server main.cpp)
set_target_properties(trillek_dedicated_server PROPERTIES OUTPUT_NAME trillek_server)
target_link_libraries(trillek_dedicated_server PRIVATE trillek_game)
trillek_executable_setup(trillek_dedicated_server)
