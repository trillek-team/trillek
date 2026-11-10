set(TRILLEK_TEST_LIBS trillek_shared)

add_trillek_test(shared_sanity_test
    sanity_test.cpp
)

add_trillek_test(shared_movement_test
    movement_test.cpp
)

# Boots the ROMs in Trillek's assets/ headless, through the Framework's HeadlessPlatform.
add_trillek_test(shared_computer_test
    computer_test.cpp
)
target_compile_definitions(shared_computer_test PRIVATE TRILLEK_ASSET_DIR="${PROJECT_SOURCE_DIR}/assets")
