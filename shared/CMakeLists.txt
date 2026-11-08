trillek_sources(TRILLEK_SHARED_SOURCES)

add_library(trillek_shared STATIC ${TRILLEK_SHARED_SOURCES})
# Headers are included relative to the repo root: #include "shared/shared_module.hpp"
target_include_directories(trillek_shared PUBLIC ${PROJECT_SOURCE_DIR})
trillek_target_setup(trillek_shared)

if (BUILD_TESTING)
    add_subdirectory(tests)
endif ()
