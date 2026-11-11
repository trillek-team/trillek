trillek_sources(TRILLEK_CLIENT_SOURCES)

# The Client's modules as a library, so client/tests links the same code the executable runs.
add_library(trillek_client_lib STATIC ${TRILLEK_CLIENT_SOURCES})
target_link_libraries(trillek_client_lib PUBLIC trillek_shared)
trillek_target_setup(trillek_client_lib)

add_executable(trillek_client main.cpp)
target_link_libraries(trillek_client PRIVATE trillek_client_lib)
trillek_executable_setup(trillek_client)

if (BUILD_TESTING)
    add_subdirectory(tests)
endif ()
