# vcpkg's own x64-linux triplet, with Dawn built Release only: a cold Debug Dawn doubles its build time and disk, and a
# Debug exe calls Release Dawn through the webgpu.h C API. vcpkg.json's overlay-triplets makes this file shadow the stock
# triplet of the same name for every preset.
include("${VCPKG_ROOT_DIR}/triplets/x64-linux.cmake")

if (PORT STREQUAL "dawn")
    set(VCPKG_BUILD_TYPE release)
endif ()
