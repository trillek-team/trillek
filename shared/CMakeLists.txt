trillek_sources(TRILLEK_SHARED_SOURCES)

add_library(trillek_shared STATIC ${TRILLEK_SHARED_SOURCES})
# Headers are included relative to the repo root: #include "shared/shared_module.hpp"
target_include_directories(trillek_shared PUBLIC ${PROJECT_SOURCE_DIR})
trillek_target_setup(trillek_shared)

# The vcomputer library declares its include directory per directory, not on its target, so name it here. It is
# SYSTEM and PRIVATE: its headers are C++11 with warnings that aren't Trillek's to fix, and they stay out of
# trillek_shared's public headers.
target_include_directories(trillek_shared SYSTEM PRIVATE ${trillek_vcomputer_SOURCE_DIR}/include)
target_link_libraries(trillek_shared PRIVATE VCOMPUTER_STATIC)
target_compile_options(VCOMPUTER_STATIC PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)

if (BUILD_TESTING)
    add_subdirectory(tests)
endif ()
