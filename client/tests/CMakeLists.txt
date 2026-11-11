set(TRILLEK_TEST_LIBS trillek_client_lib)

# A headless Client world through the Framework's HeadlessPlatform.
add_trillek_test(client_focus_test
    focus_test.cpp
)
