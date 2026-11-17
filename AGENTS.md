# AGENTS.md

Trillek is a multiplayer game built on the game framework (Flecs 4.x ECS, Raylib, Jolt, AngelScript), imported as a
library. It has a Client and a Dedicated Server, both built from the same feature code. It succeeds the frozen legacy
codebase at `D:\src\tec`, which is reference only.

## Orientation

- `CODING_STANDARDS.md` holds the design principles and style. Skim it before writing code and lean on it in review.
- `GLOSSARY.md` is the project's vocabulary. Use its words in code and docs rather than the synonyms under _Avoid_.
- `docs/game-brief.md` says what the game is meant to become, kept to what shapes technical decisions.
- `docs/adr/` holds decisions and their reasons. If your work cuts against one, say so and explain why, rather than
  quietly overriding it.
- The Framework's own coding standards, glossary and ADRs (ECS, platform, scripting, scenes) apply here and are not
  repeated. The fetched Framework source is at `build/desktop-test/_deps/game_framework-src` (or the local source
  override if one is set). Read it by absolute path or `git -C`, keeping your shell's working directory outside
  `_deps`; a shell parked there locks the directory and the next configure fails to replace it.
- The `flecs-systems` skill is worth loading before writing or debugging Flecs code. It has the patterns and the gotchas
  that cause crashes.

## Layout

Code is organized by feature (ADR 0006):

- `src/<feature>/`: what both worlds run (`aim/`, `movement/`, `avatar/`, `levels/`, `computers/`, `hangar/`,
  `logging/`, `netcode/`)
- `src/netcode/server/`: the `Server` class, which owns a headless world with the hangar loaded. The Client steps one
  beside its own world as its Integrated Server, and the Dedicated Server is one stepped alone
- `src/<feature>/server/` and `src/<feature>/client/`: Server-only and Client-only code, never at a feature's root
- `src/<feature>/tests/` (or `server/tests/`, `client/tests/`): GTest, next to the code they cover
- `apps/client/` and `apps/dedicated_server/`: the two thin executables
- `assets/`: game data; `docs/`: ADRs and guides

Everything under `src/` except `*/client/*` builds into `trillek_game`; `*/client/*` builds into `trillek_client`,
which links `trillek_game`. The Dedicated Server links only `trillek_game`. Each library has one test executable
(`trillek_game_test`, `trillek_client_test`). New files need no CMake edit.

## Build and test

The Framework comes in through CMake `FetchContent`, pinned to a Framework release tag (`GIT_TAG` in `CMakeLists.txt`), and overridable with
`FETCHCONTENT_SOURCE_DIR_GAME_FRAMEWORK` for working on both repos at once. Dependencies come from vcpkg, with `VCPKG_ROOT`
pointing at a bootstrapped checkout. `vcpkg.json` lists the Framework's dependencies too, because vcpkg doesn't read a
`FetchContent` subproject's manifest.

```bash
cmake --preset desktop-test                    # configure with tests
cmake --build --preset desktop-test-release    # build
ctest --preset desktop-test-release            # run tests
```

The team's vcomputer library (`trillek-team/trillek-vcomputer-module`) comes in the same way, pinned to commit `1c2ea94`
(the one TEC uses) until upstream tags a release that includes it. Only its static core builds; its tools, tests and
shared library are switched off, and only `trillek_game` links it. Override it with
`FETCHCONTENT_SOURCE_DIR_TRILLEK_VCOMPUTER` to work on it alongside Trillek.

GameNetworkingSockets comes from vcpkg and links privately into `trillek_game`, so only `src/netcode/gns_transport.cpp`
can include its headers (ADR 0007). On a cold vcpkg cache it adds several minutes to the first configure, building
OpenSSL, protobuf and Abseil.

To take a newer Framework, bump `GIT_TAG` and set `vcpkg.json`'s `builtin-baseline` and `overrides` to the Framework's
at that tag, so every commit builds against one vcpkg baseline. If a configure keeps the old checkout, delete
`build/<preset>/_deps/game_framework-*` and configure again.

In GitHub workflows, `$/.github/actions/<name>` is the canonical way to reference an action in this repo from the repo
root. Keep that form; don't rewrite it to `./.github/actions/...`.

## Running and inspecting the game

The desktop build serves the Flecs REST API on `localhost:27760`, and the `flecs-remote-api` skill covers using it. It
works through the `flecs_*` MCP tools (configured in `.mcp.json`) or `node tools/flecs-api.js`. Prefer it to
confirm that a new scene or gameplay loop works at runtime, since a passing build doesn't catch crashes or broken
interactions. Run the Debug build, because Flecs asserts only fire there.

Each world has its own port, so a Client and a Dedicated Server can run side by side, and a Client's world and its
Integrated Server's can be read separately. The ports also stay clear of the Framework's default, 27750, which its
Sandbox serves on, so a Framework session can run at the same time:

| World                           | Port  | MCP server         | CLI                                                 |
|---------------------------------|-------|--------------------|-----------------------------------------------------|
| Client                          | 27760 | `flecs-client`     | `node tools/flecs-api.js ...` (the default)         |
| Dedicated Server                | 27761 | `flecs-server`     | `FLECS_REST_PORT=27761 node tools/flecs-api.js ...` |
| Integrated Server (in a Client) | 27762 | `flecs-integrated` | `FLECS_REST_PORT=27762 node tools/flecs-api.js ...` |
| Second Client (bob)             | 27763 | none               | `FLECS_REST_PORT=27763 node tools/flecs-api.js ...` |
| Second Client's Integrated      | 27765 | none               | `FLECS_REST_PORT=27765 node tools/flecs-api.js ...` |

Each Game's `main` gives its port as the default for `InitializeRemoteAPI(world, port)`, and `FLECS_REST_PORT` on
launch still overrides it, for example to run a second instance of either Game. The Integrated Server always serves
two ports above its Client, wherever `FLECS_REST_PORT` put the Client, and ignores the variable itself. If you override
a port, give the tools the same `FLECS_REST_PORT`. After launching, `wait <Leaf>` with a component only that world
registers confirms the server on the port is the process you started.

`pwsh tools/launch-session.ps1 -Setup Dedicated|Hosting [-Lag]` starts a two-Client session, alice and bob, on the
ports above and prints their PIDs. For launching and stopping a Game by PID, screenshots (`tools/screenshot.ps1`) and logs, see
`docs/guides/debugging-toolbelt.md`.

## Working well here

- **Prefer small, focused changes** that fit the surrounding code. Mention unrelated problems you notice rather than
  fixing them along the way.
- **Check your work.** Build and run the tests before calling something done, and say plainly what failed and whether
  your change caused it.
- **Keep docs current as you go.** If a change makes a doc, comment or glossary entry wrong, fix it in the same change.
  Add a glossary term when you reach for a word the project doesn't have, and an ADR when a decision is hard to
  reverse, surprising without context, and had real alternatives.
- **Suggestions are guidance.** When the user or a doc suggests an approach, say so if you see a simpler or better one.
  Treat direction as fixed only when it is explicitly required.
- **Name scope growth.** If a request goes past the current task, say so and let the user decide whether to fold it in or
  follow up.

## Agent skills

### Issue tracker

Issues live as local markdown files under `.scratch/`, with the unscheduled backlog in `.scratch/backlog/`. See
`docs/agents/issue-tracker.md`.

### Triage labels

The default five roles (`needs-triage`, `needs-info`, `ready-for-agent`, `ready-for-human`, `wontfix`), each written as
a `Status:` line. See `docs/agents/triage-labels.md`.

### Domain docs

Single-context: `GLOSSARY.md` and `docs/adr/` at the repo root. See `docs/agents/domain.md`.

## Hard rules

These are the few that matter enough to be rules:

- Replication is opt-in and Server to Client only (ADR 0004). A fact the Server needs from a Client is a command.
- Code outside a `client/` directory never depends on one; the linker enforces it (ADR 0006).
- Work on a branch and merge by pull request; don't commit to `main`. Use conventional commits and stage specific
  files.
