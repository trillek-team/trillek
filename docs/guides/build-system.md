# Build system

How Trillek's dependencies come in, and how to move them. `AGENTS.md` has the three everyday commands and points here.

## The Framework

The Framework comes in through CMake `FetchContent`, pinned to a Framework release tag (`GIT_TAG` in
`CMakeLists.txt`). Set `FETCHCONTENT_SOURCE_DIR_GAME_FRAMEWORK` to a local checkout to work on both repos at once.

Between tags the pin may be a commit SHA (with `GIT_SHALLOW FALSE`, since a shallow fetch can't reach one); go back to
a tag, and `GIT_SHALLOW TRUE`, once the Framework cuts it.

To take a newer Framework, bump `GIT_TAG`, set `vcpkg.json`'s `builtin-baseline` and `overrides` to the Framework's at
that tag, copy its `vcpkg-ports/` and the x64 Windows and Linux files of its `triplets/` over Trillek's, and match its
`dawn`, `sdl3`, `dbus` and `imgui` entries, so every commit builds against one vcpkg baseline. Its
`docs/render-migration.md` and `CHANGELOG.md` say what a game has to change. If a configure keeps the old checkout,
delete `build/<preset>/_deps/game_framework-*` and configure again.
Delete the `-subbuild` and `-tmp` dirs too if the configure still fails to populate, and pass
`-DFETCHCONTENT_FULLY_DISCONNECTED=OFF` once if a failed configure left it cached ON.

`CODING_STANDARDS.md`, `GLOSSARY.md` and the `flecs-systems` skill (`.claude/skills/`) adapt the Framework's own at a
named version. With each bump, diff the Framework's `CODING_STANDARDS.md`, `docs/GLOSSARY.md` and
`.github/skills/flecs-systems/` between the old and new tags, port what applies to Trillek, and move the version each
file names.

## vcpkg

Dependencies come from vcpkg, with `VCPKG_ROOT` pointing at a bootstrapped checkout. `vcpkg.json` lists the
Framework's dependencies too, because vcpkg doesn't read a `FetchContent` subproject's manifest.

`vcpkg-ports/` (imgui, whose WebGPU binding would otherwise pull in all of Dawn's backends) and `triplets/` (vcpkg's own
x64 triplets, with Dawn built Release only) are unchanged copies of the Framework's, for the same reason: vcpkg runs
before the Framework is fetched. Only the triplets Trillek builds for are copied. A cold vcpkg cache builds Dawn, which
can take tens of minutes. On Windows, the Framework's `engine_copy_webgpu_runtime()` puts Dawn's DLLs beside the Client.
They include a Release Abseil, so a Debug Client also takes GameNetworkingSockets and protobuf from the Release tree
(`apps/client/CMakeLists.txt` says why).

GameNetworkingSockets comes from vcpkg and links privately into `trillek_game`, so only `src/netcode/gns_transport.cpp`
can include its headers (ADR 0007). On a cold vcpkg cache it adds several minutes to the first configure, building
OpenSSL, protobuf and Abseil.

## The vcomputer library

The team's vcomputer library (`trillek-team/trillek-vcomputer-module`) comes in through `FetchContent` too, pinned to
commit `1c2ea94` (the one TEC uses) until upstream tags a release that includes it. Only its static core builds; its
tools, tests and shared library are switched off, and only `trillek_game` links it. Set
`FETCHCONTENT_SOURCE_DIR_TRILLEK_VCOMPUTER` to a local checkout to work on it alongside Trillek.
