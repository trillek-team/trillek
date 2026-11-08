trillek_sources(TRILLEK_CLIENT_SOURCES)

add_executable(trillek_client main.cpp ${TRILLEK_CLIENT_SOURCES})
target_include_directories(trillek_client PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(trillek_client PRIVATE trillek_shared)
trillek_executable_setup(trillek_client)
