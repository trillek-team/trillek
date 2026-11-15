# Coding Standards

How code in this repo is written. Most of this is guidance: defaults with reasons, to be followed unless something
better fits and then said so in review. The few **Rules** are the ones where breaking them breaks the game. Trillek
imports the Framework, so its coding standards and ADRs (ECS, scenes, platform, scripting) also apply and are not
repeated here. Flecs API details and crash gotchas live in the `flecs-systems` skill. Decisions with history behind
them are in `docs/adr/`.

## Design principles

- **Start simple.** Add a pattern, abstraction or extension point when it pays for itself: it removes code or makes
  authoring clearly easier. A flat `if` handles two or three stable cases; Strategy, Observer, Registry or Factory
  start to earn their place at the third variant.
- **Give abstractions a second user.** A hook or base class with one user is usually premature.
- **Unify duplicated intent.** Two pieces of code solving the same problem should share one function, component,
  registry or data field.
- **Be consistent within a subsystem.** Error handling, events vs callbacks and similar choices should match their
  neighbors, and a system doing many jobs wants splitting into focused ones.
- **Put tunable behavior in data.** Open-ended taxonomies fit string-keyed registries so a designer can add one
  without a rebuild; a closed `enum class` fits sets fixed by the code or an outside specification. Enums cross data
  boundaries as strings.
- **Prefer composition to inheritance.** Inherit for polymorphism, and keep hierarchies shallow.
- **Let RAII own resources.** Avoid raw `new`/`delete`; `std::unique_ptr` for exclusive ownership, `std::shared_ptr`
  only for genuinely shared ownership, and raw pointers or references for non-owning access.
- **Lean on the type system**: `const` where it fits, and `enum class` over plain `enum` or integers.

## ECS and Modules

- Components are plain data. Logic belongs in systems, apart from real predicates, factories and container operations.
  Tags are zero-size structs.
- Register and reflect every component in its Module constructor so the Explorer can show it and nothing registers
  lazily inside a system.
- Keep systems stateless and driven by `it.delta_time()`, not wall-clock time.
- Unify duplicated level data too. An entity or component value written out more than once belongs in its own file,
  pulled in with the Framework's `@file:` references (its `docs/architecture.md`, "File references in levels"). A
  referenced file takes no per-instance overrides, so an instance becomes a thin wrapper (`name`, `transform`) whose
  `children` reference the shared file.
- Keep Raylib and ImGui calls behind the Framework's `platform::Platform`, so game logic stays testable headless.
- **Rule: randomness is deterministic.** Draw from the Framework's RNG singleton, never `rand()` or a private
  generator, so the Server and Client simulate identically.
- **Rule: dependencies point one way.** Code outside a `client/` directory never depends on one, which the linker
  enforces (ADR 0006). Nothing includes the executables in `apps/`, and the Framework never includes Trillek.

## Replication

- **Rule: replication is opt-in and Server to Client only.** A Replicated Component carries the replication marker; a
  Local Component can't (ADR 0004). A fact the Server needs from a Client travels as a command.
- Write predicted components expecting the Server to overwrite them at any update; the Server's value wins (ADR 0005).

## Code style

Formatting is `.clang-format` and `.editorconfig` once they land; let the formatter do it rather than reviewing by eye.
Until then, match the Framework: tabs, K&R braces, 120 columns.

- C++23 is the standard: `std::expected`, `std::erase_if`, ranges, structured bindings, designated initializers.
- Names: `snake_case` files and namespaces; `PascalCase` types, functions and methods; `camelCase` locals and fields;
  constants follow the surrounding file. Use the glossary's words rather than its _Avoid_ synonyms.
- Keep files to one concern and functions short and single-purpose. A file or function that is edited for two unrelated
  reasons wants splitting.
- Prefer early returns to deep nesting.
- Comment the why and the contract: what a public function promises and what it assumes, and the reasoning behind
  anything non-obvious only. Skip comments that restate the code.
- Return `std::expected` or `std::optional` for failures callers can handle, and assert invariants during development.
  Load errors should name the file and the bad entry.
- Include framework headers via the top-level include `#include "engine/engine.hpp"`. The one exception is an
  interface's backend, such as `engine/physics/jolt/jolt_backend.hpp`: the Framework deliberately never exports a
  backend through `engine/engine.hpp`, so code that needs one includes its header explicitly, next to
  `engine/engine.hpp`.

## Docs

Keep the docs a change touches in step with it, including comments that describe old behavior; a stale doc misleads
the next reader. New domain terms go in the glossary rather than becoming new synonyms.

## Tests

- Test behavior a player, designer or caller would notice, through a public seam, with behavior-named `TEST`s.
  Take expected values from the spec or a worked example rather than recomputing them the way the code does.
- Each feature keeps its tests in its own `tests/` (Client code's in `client/tests/`), and one `ctest` run covers
  everything.
