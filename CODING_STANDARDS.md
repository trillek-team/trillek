# Coding Standards

How code in this repo is written. Most of this is guidance: defaults with reasons, to be followed unless something
better fits and then said so in review. The few **Rules** are the ones where breaking them breaks the game. The
`flecs-systems` skill has the Flecs idioms and crash gotchas behind the ECS section. Decisions with history behind them
are in `docs/adr/`; "Framework ADR" names one of the Framework's own, whose numbers overlap Trillek's.

This file stands alone. Its ECS, platform, logging and style rules are adapted from the Framework's
`CODING_STANDARDS.md`; when the Framework is bumped, port what changed (`docs/guides/build-system.md`,
"The Framework").

## Design principles

- **Start simple.** Add a pattern, abstraction or extension point when it pays for itself: it removes code or makes
  authoring clearly easier. A flat `if` handles two or three stable cases; Strategy, Observer, Registry or Factory
  start to earn their place at the third variant.
- **Give abstractions a second user.** A hook, parameter or base class with one user is usually premature.
- **Unify duplicated intent.** Two pieces of code solving the same problem should share one function, component,
  registry or data field.
- **Generalize special cases.** Hard-coded entity or type names, asset paths, or one feature special-cased where the
  behavior applies broadly move to data, a registry, shared components or a factory.
- **Be consistent within a subsystem.** Error handling, events vs callbacks and similar choices should match their
  neighbors, and a system doing many jobs wants splitting into focused ones.
- **Put tunable behavior in data.** Open-ended taxonomies fit string-keyed registries so a designer can add one
  without a rebuild; a closed `enum class` fits sets fixed by the code or an outside specification. Enums cross data
  boundaries as strings, and a reflected enum registers its names with `.constant()`.
- **Name tuning constants once.** A tuning value lives as a `constexpr` in a shared header, or in a data file when
  designers tune it. A constant only one algorithm uses (an iteration count, an epsilon) sits at the top of that
  `.cpp`'s anonymous namespace. A magic number repeated across files wants a header.
- **Prefer composition to inheritance.** Inherit for polymorphism, and keep hierarchies shallow.
- **Let RAII own resources.** Avoid raw `new`/`delete`; `std::unique_ptr` for exclusive ownership, `std::shared_ptr`
  only for genuinely shared ownership, and raw pointers or references for non-owning access.
- **Lean on the type system**: `const` where it fits, and `enum class` over plain `enum` or integers.

## ECS

### Components and registration

- Components are plain data. Logic belongs in systems, apart from real predicates, factories and container operations.
  Tags are zero-size structs used only for filtering. Global state is a singleton, kept as an aggregate so
  `set<T>({})` works, never an ad-hoc mutable global.
- Register every component, tag and singleton in its Module constructor, before anything can reach it. The build
  defines `FLECS_CPP_NO_AUTO_REGISTRATION`, so an unregistered type panics at first use. Code that must tolerate a
  world without some Module asks `engine::ecs::HasSingleton<T>` / `engine::ecs::IsRegistered<T>`, not a bare
  `has<T>()`.
- Reflect the components a developer will inspect (positions, timers, relationships) with `.member<>()`, so the
  Explorer and the REST API show them. Use sequential `.member<T>("name")` when every field is listed in order, and
  pointer-to-member `.member(&T::field, "name")` once any field in between is skipped.
- **Rule: randomness is deterministic.** Draw from the Framework's RNG singleton, never `rand()` or a private
  generator, so the Server and Client simulate identically.

### Systems and observers

- Keep systems stateless and driven by `it.delta_time()`, not wall-clock time. State lives in components or
  singletons; a `static` is shared by every world in the process, the Client's and its Integrated Server's included.
- `.each()` for per-entity work, `.run()` for global or singleton work. Names are unique `PascalCase`.
- One `.kind(phase)` per system: a second silently replaces the first. The phases and pipeline tags are in the
  `flecs-systems` skill.
- Pausing is data (Framework ADR 0004): per-Frame simulation systems add `engine::ecs::Pausable`; input, render, UI,
  audio and debug systems omit it.
- Simulation that needs a fixed dt runs on the Tick (Framework ADR 0008): it adds `engine::ecs::FixedStep` (and no
  `Pausable`), never a Flecs `interval` or an accumulator of its own. Presentation (animation, camera, rendering)
  stays per Frame. Code that drives a world calls `engine::fixed_step::RunFrame`, since `progress()` runs no Tick.
- Prefer events to polling. A discrete state change reacts through an observer or an event; per-Frame systems are for
  continuous work.
- An observer that reads component data reacts to `OnSet`, never `OnAdd` (Framework ADR 0007), and tolerates any
  component order: level JSON applies components alphabetically.
- Change the world through the one a callback is handed: `it.stage()` in a system or observer, `widget.world()` in a UI
  callback. Its changes queue until the next merge. The real world (`it.world()`, or a world or entity kept from setup)
  is read-only while a system runs, except in an `.immediate()` system or an observer, where code that must read back
  its own changes uses it. The `flecs-systems` skill has the details.
- Keep per-Frame systems cheap: no needless allocation, no redundant queries, no `O(n²)` scans in the hot path.

### Scenes, levels and transforms

- A scene's `Load()` registers before it spawns, creates one root and parents everything to it; `Unload()` destroys
  that root. Hold no `flecs::entity` handle across Unload/Load, since a scene activates again with each Session.
  Scenes are switched by identity, never a runtime entity id.
- Author `Transform`, never `WorldTransform` (Framework ADR 0005); the Framework computes `WorldTransform`, and it is
  stale during `Load()`. Setting a rigid body's `Transform` teleports it.
- Link entities with relationships and derive dependent values from the target each Frame, rather than storing a
  copy.
- Unify duplicated level data too. An entity or component value written out more than once belongs in its own file,
  pulled in with the Framework's `@file:` references (its `docs/architecture.md`, "File references in levels"). A
  referenced file takes no per-instance overrides, so an instance becomes a thin wrapper (`name`, `transform`) whose
  `children` reference the shared file.

### Platform and dependencies

- Keep every SDL, WebGPU, miniaudio and ImGui call behind the Framework's seams (Framework ADR 0001), so game logic stays
  testable headless. Read `window::Canvas`, `FrameClock` and `AssetRoot`, and write `WindowSettings` and
  `input::CursorLock`; play sounds with `audio::PlaySound`, save with `save::Write`, draw debug panels with
  `debug::GetDebugUi(world)`, and draw by giving entities components the `render::Renderer` reads. Only the Client
  executable (`apps/client/`) names the real backends.
- Game logic reads input through the Framework's input state, never raw key codes.
- Use an Asset through its Asset Role pair (`e.add<render::UseMesh>(mesh)`), never a handle. A file's Asset goes with
  its last user; an image or mesh made in code is its maker's to destroy, or `assets::OwnedBy` an entity.
- **Rule: dependencies point one way.** Code outside a `client/` directory never depends on one, which the linker
  enforces (ADR 0006). Nothing includes the executables in `apps/`, and the Framework never includes Trillek.

## Replication

- **Rule: replication is opt-in and Server to Client only.** A Replicated Component carries the replication marker; a
  Local Component can't (ADR 0004). A fact the Server needs from a Client travels as a command.
- Write predicted components expecting the Server to overwrite them at any update; the Server's value wins (ADR 0005).

## Logging

Code holding a world logs through `engine::ecs::Log(world)` (`it.stage()` in a system), so with the Client's world and
its Integrated Server's in one process each line says which world wrote it. Only code with no world in reach (`main`,
a free helper taking none) calls `spdlog::*` directly; don't add a `flecs::world` parameter just to log.

## Code style

Formatting is `.clang-format` and `.editorconfig`: tabs, K&R braces, 120 columns. Format the lines you change rather
than whole files. `AGENTS.md`, "Build and test", has the changed-lines check and its fix.

- C++23 is the standard: `std::expected`, `std::erase_if`, ranges, structured bindings, designated initializers.
- The code builds with three compilers: clang locally on Windows, MSVC in Windows CI and GCC in Linux CI. Write what
  all three accept, and build warning-free on each; clang is the most lenient, so CI catches what it lets through.
- Names: `snake_case` files and namespaces; `PascalCase` types, functions and methods; `camelCase` locals and fields;
  constants follow the surrounding file. Use the glossary's words rather than its _Avoid_ synonyms.
- Keep files to one concern and functions short and single-purpose. A file or function that is edited for two unrelated
  reasons wants splitting.
- Prefer early returns to deep nesting.
- Put a body on one line only for a control statement, a return, an increment or a simple assignment; everything else
  gets braces and newlines.
- Comment the why and the contract: what a public function promises and what it assumes, and the reasoning behind
  anything non-obvious only. Skip comments that restate the code.
- Return `std::expected` or `std::optional` for failures callers can handle, and assert invariants during development.
  Load errors name the file and the bad entry.
- Include framework headers via the top-level include `#include "engine/engine.hpp"`. The one exception is an
  interface's backend, such as `engine/physics/jolt/jolt_backend.hpp`: the Framework deliberately never exports a
  backend through `engine/engine.hpp`, so code that needs one includes its header explicitly, next to
  `engine/engine.hpp`. A header includes what it names, so it compiles on its own.

## Docs

Keep the docs a change touches in step with it, including comments that describe old behavior; a stale doc misleads
the next reader. New domain terms go in the glossary rather than becoming new synonyms.

## Tests

- Test behavior a player, designer or caller would notice, through a public seam, with behavior-named `TEST`s.
  Take expected values from the spec or a worked example rather than recomputing them the way the code does.
- Each feature keeps its tests in its own `tests/` (Client code's in `client/tests/`), and one `ctest` run covers
  everything. What any feature's tests may use is in `src/tests/`.
- `ctest -j` runs each test in its own process, several at once, so tests share nothing outside it. One that writes
  files writes them in a `TempDirectory` (`src/tests/temp_directory.hpp`), never at a fixed path, and no two tests
  listen on the same port.
