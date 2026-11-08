trillek_sources(TRILLEK_SERVER_SOURCES)

add_executable(trillek_server main.cpp ${TRILLEK_SERVER_SOURCES})
target_include_directories(trillek_server PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(trillek_server PRIVATE trillek_shared)
trillek_executable_setup(trillek_server)
