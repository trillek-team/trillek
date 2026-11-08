# Trillek is a separate repo that imports the Framework via FetchContent

The legacy codebase (TEC) is frozen. Trillek is a greenfield repo that consumes the Framework as an importable library
through CMake `FetchContent`, tracking the Framework's `main` branch until it is tagged (then pinned to a tag or commit), and overridable with a local source directory so both repos
can be edited side by side. The Framework does not host Trillek as a Game Target; it only provides the library.

## Considered options

- **Game Target inside the Framework repo**: rejected; Trillek and the Framework version independently.
- **vcpkg port**: premature while the Framework API is still moving. Revisit once it settles.
- **`find_package` on an installed build**: poor fit for editing both repos at once, and for web builds.

## Consequences

- Framework changes needed by Trillek land in the Framework repo and are picked up by bumping the pin.
- The Framework's ADRs on ECS, platform, and scripting are not repeated here.
