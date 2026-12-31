---
name: flecs-systems
description: >
  How Trillek writes Flecs 4.x C++: component registration, systems, singletons, observers, phases and pipeline tags,
  scene Load/Unload, test worlds, and the gotchas behind Flecs asserts and crashes. Use whenever writing or changing
  Flecs code, or debugging a Flecs assert or crash.
---

# Flecs in Trillek

Adapted from the Framework's `flecs-systems` skill. When the Framework is bumped, port what changed
(`docs/guides/build-system.md`, "The Framework").

Trillek is on Flecs **4.2.0** (from the `vcpkg.json` baseline, matching the Framework). The rules (what a component, system or scene must be) live in `CODING_STANDARDS.md`, "ECS". This skill is the how:
the idioms for following them, and the gotchas that have crashed real runs. Check every gotcha that touches the code
you're writing.

Upstream reference: [Systems](https://www.flecs.dev/flecs/md_docs_2Systems.html),
[Registration](https://www.flecs.dev/flecs/EntitiesComponents.html#registration).

## Registration comes first

The build defines `FLECS_CPP_NO_AUTO_REGISTRATION`: any C++ call that names a type the world hasn't registered (`set`,
`add`, `has`, `try_get`, `get`, a `system<T>` / `observer<T>` / `query<T>`, `with<T>`) panics with
`component 'T' must be registered before use`. Test builds keep the assert in Release (`FLECS_KEEP_ASSERT`); shipping
builds compile it out, where a missed registration is undefined behavior. So a type's `world.component<T>()` runs
before **anything** can reach it, tags, singletons and event-only types included.

A Module constructor registers in this order:

```cpp
DisconnectedOverlayModule::DisconnectedOverlayModule(flecs::world& world) {
	// (1) Import what it builds on, then register and reflect every type it owns.
	world.import<NetcodeClientModule>();
	world.module<DisconnectedOverlayModule>();
	world.component<QuitRequested>();
	world.component<DisconnectedOverlay>();

	// (2) Singletons, only after their component<T>().
	// (3) Observers and systems.
}
```

- **Shared registration functions.** When several entry points need the same types (the Module, its setup helpers,
  test fixtures), put them in one `RegisterXComponents(world)` and call it from each. The call is idempotent.
- **A setup helper that sets a type registers it**, rather than relying on which Module was imported first.
- **A scene's own types** register in its Module constructor or at the top of `Load()`, before the spawns and the
  systems that name them.
- **Optional Modules.** Code that runs on worlds with and without some Module (the Client's world and its Integrated
  Server's, a test world) asks `engine::ecs::HasSingleton<T>(world)` / `engine::ecs::IsRegistered<T>(world)`
  (`engine/ecs/registration.hpp`). A bare `has<T>()` on a type that Module never registered is itself an assert.
- **Order inside one function.** `world.set<T>()` above the same function's `world.component<T>()` panics. Register
  first, then set.

The panic names the type, so a new one surfaces as a failing test or a dead Game; register it where its owner is set
up, not at the crash site.

## Systems

```cpp
world.system<engine::spatial::Transform, const movement::ViewAngles>("TiltAvatarBody")
	.kind(flecs::OnUpdate)
	.each([](engine::spatial::Transform& transform, const movement::ViewAngles& view) { ... });
```

- **`each()` for per-entity work; `run()` for singleton or global work.** A `run()` callback is called once per
  matched table and must drive the iterator: `while (it.next()) { ... }`. A task (`world.system("Name").run(...)`,
  no terms) runs once per Frame and still loops `it.next()`.
- **Template/parameter parity.** Every type in the template list, including a `.term_at<T>().src<T>()` singleton term,
  is a callback parameter, in order.
- **Singletons.** Read them in the body with `it.stage().get<T>()` / `get_mut<T>()`. To match one as a term, put it in
  the template list and give that term `.src<T>()`. There is no `.singleton()` term method. A
  component with the Singleton trait (`.add(flecs::Singleton)`) may only be set on its own entity, and a query matches
  it without `.src<T>()`.
- **Window data comes from singletons**: `engine::window::Canvas`, `FrameClock` and `AssetRoot`. The cursor lock is asked
  for in `engine::input::CursorLock` and read, a Frame later, from `engine::input::InputSample`. The debug UI is
  `engine::debug::GetDebugUi(it.stage())`, and a sound is `engine::audio::PlaySound(it.stage(), handle)`. Fetch them from
  the world each time; never capture a backend pointer.
- **An Asset Role is a pair**: query and test it with a wildcard (`.with<engine::render::UseMesh>(flecs::Wildcard)`), and
  read the Asset with `e.target<engine::render::UseMesh>()`. Prefab instances inherit it.
- **State lives in components or singletons**, not `static` locals or captures. A static is shared across every world
  in the process, so the Client's world and its Integrated Server, or two test worlds, corrupt each other. A
  per-entity timer is a field; a global one is a singleton.
- **Time is `it.delta_time()`**: the Frame dt in a Frame pipeline, the fixed dt in a FixedStep system.
- **Structural changes inside a system queue.** `add` / `remove` / `set` through `it.stage()` or `it.entity(i)` are
  commands merged at the next sync point; writing a queried field in place is not. Declare a component you write without querying with
  `.write<T>()` so the sync point lands correctly.
- **`multi_threaded(true)`** only for a system that writes its own query fields and nothing else: no structural
  commands, no ImGui (global context), no physics backend calls (shared temp allocator).

### Worlds and stages

The **real world** applies changes at once and is read-only while `progress()` runs a system. A **stage** queues
changes until the next merge, always, inside `progress()` or not.

| Expression                                                                       | Gives                                                                                                                                                   |
|----------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------|
| `it.stage()`, `it.entity(i)`, an `each` callback's entity, and their `.world()`  | the stage                                                                                                                                               |
| `it.world()`                                                                     | the real world: writable in an `.immediate()` system and in an observer, except one run by a system's `emit()`; read-only in any other system |
| an entity from a captured query's own `.each`, or a world or entity kept from setup | the real world                                                                                                                                       |
| `SceneBase::Load`                                                                | the real world, writable                                                                                                                                |
| `SceneBase::Tick` / `Unload`, a UI callback's `widget.world()`                   | the stage                                                                                                                                               |

- **Use `it.stage()` by default**, reads included. Use `it.world()` to create a system, observer or pipeline, for raw C
  APIs that read world storage, and for changes the same code reads back (`ApplyReceivedReplication`,
  `ReconcileOwnAvatar`).
- **Iterate a captured query on the stage**: `query.iter(it.stage()).each(...)`.
- **Re-home a kept entity** before changing it: `it.stage().entity(kept).destruct()`.
- **A helper that takes either kind and must apply at once** re-homes to the real world itself:
  `building::WorldOf(e.world()).entity(e)` (`BuildStructure`). Call it only from an observer, an immediate system or
  outside `progress()`.
- **An `.immediate()` system still queues** through `it.stage()` and `it.entity(i)`; only `it.world()` applies at once.

### Phases and pipeline tags

A system gets exactly one `.kind(phase)`; a second silently replaces the first. Within a phase, systems run in
registration order, so a comment above a system says what it must run after or before.

| Phase                                              | Use                                                                                   |
|----------------------------------------------------|---------------------------------------------------------------------------------------|
| `flecs::PostLoad`                                  | Client Frame work that reacts to input and mode changes before gameplay and rendering |
| `flecs::PreUpdate`                                 | input sampling, UI layout                                                             |
| `flecs::OnUpdate`                                  | gameplay, AI, physics, UI interaction, debug panels                                   |
| `flecs::PostUpdate`                                | per-Frame cleanup                                                                     |
| `flecs::PreStore`                                  | last changes to what is drawn (highlights)                                            |
| `flecs::OnStore`                                   | 3D rendering                                                                          |
| `engine::ecs::OnUI` (`.kind<engine::ecs::OnUI>()`) | push 2D overlays onto `ui::UIDrawList`; depends on `OnStore`                          |
| `engine::ecs::OnUIFlush`                           | the UI Module draws the 2D list (nothing else draws in 2D); depends on `OnUI`         |
| `engine::ecs::OnDebugUI`                           | the debug UI; depends on `OnUIFlush`                                                  |
| `flecs::PostFrame`                                 | end-of-Frame bookkeeping (stats emitters, physics debug draw)                         |

Tags on the system entity pick which pipelines run it (`engine/ecs/pipelines.hpp`):

| Tag                                      | Meaning                                                                                                           |
|------------------------------------------|-------------------------------------------------------------------------------------------------------------------|
| `engine::ecs::Pausable`                  | Per-Frame simulation; the paused pipeline drops it (Framework ADR 0004). Input, render, UI, audio, debug omit it. |
| `engine::ecs::FixedStep`                 | Runs on the Tick, not per Frame (Framework ADR 0008). No `Pausable`: pause stops the whole fixed step.            |
| `engine::ecs::FrameSample`               | Samples input once per Frame before the Ticks, so the Frame's Ticks see this Frame's intent.                      |
| `engine::scene::GameScene` / `MenuScene` | Module-registered system that runs in every gameplay / every menu scene.                                          |
| `.child_of(sceneRoot)`                   | System a scene's `Load()` creates; runs in that scene only and dies with its root.                                |

An untagged, unparented system runs in every scene. A scene's identity tag (`HangarSceneTag`) never goes on a system.
Code that drives a world calls `engine::fixed_step::RunFrame`; `world.progress()` alone runs no Tick.

## Observers

```cpp
world.observer<const KeyOverride>("KeyOverrideNameCheck")
	.event(flecs::OnSet)
	.each([](const flecs::iter& it, size_t, const KeyOverride& keyOverride) { ... });
```

- **Read data on `OnSet`, never `OnAdd`** (Framework ADR 0007): on the real world, `set<T>(v)` fires `OnAdd`
  with `T` default-constructed, before `v` lands. `OnRemove` handles teardown.
- **Tolerate component order.** Level JSON applies components alphabetically, so a sibling the observer reads may not
  exist yet; the sibling's own `OnSet` covers the late case.
- **A term that must not trigger takes `.filter()`.** A plain `with<T>()` counts as read/write access in Flecs 4 C++,
  so the observer also fires on a set of `T`, and a system with `detect_changes()` counts a change to `T`. Write
  `.with<T>().filter()` for a term that only narrows the match.
- **`modified<T>()` on a Framework component fires its Module's `OnSet`**, which may rebuild meshes or restart
  streaming. Mutate in place without it unless the rebuild is the point.

## Scenes

- **Register scenes in the Module constructor.** `ActivateScene<T>()` runs `Load` at once, at the root scope, so a
  scene root never lands under a Module.
- **`Load()` gets the real world** (Framework ADR 0007), so it can look up and `get_mut<>()` what it just made. `Tick()`
  and `Unload()` get the stage.
- **`Load()` creates one root** and parents everything, systems included, to it. **`Unload()` destroys the root**;
  hold no `flecs::entity` handle across Unload/Load, since a scene can activate again (`HangarScene` does, once per
  Session).
- **`WorldTransform` is stale during `Load()`.** Transform propagation fills it only once the world progresses; load
  code reads `Transform`.

## Test worlds

- **A bare `flecs::world`** has nothing registered. A fixture imports the Modules the code under test needs and
  registers the stray Framework types the code touches when importing their Module would drag in too much
  (`MovementWorld` in `src/movement/tests/movement_test.cpp`).
- **A full Framework world** is an `EngineContext` with no arguments (headless), or with a `window::Window` given the
  asset directory (`src/levels/tests/level_test.cpp`).
- **A Server and Clients** together are the Netcode Harness (`src/netcode/client/tests/netcode_harness.hpp`): one
  Server and any number of headless Client worlds in one process.
- **Release tests catch registration misses** (`FLECS_KEEP_ASSERT`); a missed type shows as a
  `fatal: ... must be registered before use` line in the test's output.
- **Only Debug tests catch a write to the real world inside a system.** That assert is in the Flecs library, which vcpkg
  builds without `FLECS_KEEP_ASSERT`, so Release and CI pass. After changing a system, build `desktop-test-debug` and run
  `ctest --preset desktop-test-debug`.

## Gotchas

Each of these has crashed, corrupted or broken the build of a real run.

- **A write to the real world inside a system asserts** in Debug (`!(world->flags & EcsWorldReadonly)`) and corrupts
  storage in a build without asserts. Use `it.stage()`, and re-home kept entities (see "Worlds and stages").
- **A stage passed to a raw C API that reads world storage** (`ecs_get_entities`, ...), or used to create a system,
  observer or pipeline, asserts (`hdr->type == ecs_world_t_magic`). Pass `it.world()`; code handed either one resolves it
  with `ecs_get_world(world.c_ptr())` (`building::WorldOf`).
- **`emit()` in a system applies its observers' changes on the spot**, though the world is read-only there. Use
  `.enqueue()`, which runs the observers at the merge.
- **What an observer queues during a merge is applied before the rest of the batch**, right after the change that
  triggered it. An observer can't wait for the end of the batch; leave that to a system that runs after the merge.
- **A stage kept for later never applies on its own.** Work put off past the callback takes `*context->GetWorld()`, not a
  copy of `widget.world()`.
- **Reflected enums use the default `int` underlying type.** The serializer reads 4 bytes for every enum, even one
  declared `: uint8_t`, so a narrow enum serializes padding and the REST API reports garbage or "is not a valid
  constant".
- **`add()` returns `flecs::entity`, not `flecs::component<T>`.** Chain `.member<>()` first and `.add(...)` last.
- **Inside a function template, write `.template add<T>()` and `.template set<T>()`** on an entity chain. GCC (the
  Linux CI build) takes the bare `add<Tag>()` there as a dependent template name and fails to compile; clang (the local
  Windows build) and MSVC (the Windows CI build) accept it, so only Linux CI catches it.
- **Tag queries match every entity carrying the tag**, systems included. Filter on the identity data too
  (`.with<SceneTag>().with<Data>()`).
- **Finding a system by name.** Systems registered in a Module constructor live under the Module's scope, so a bare
  `lookup("Name")` misses them. Iterate `world.query_builder().with(flecs::System).build()` and compare `e.name()`
  (guard a null name). Toggle with `system.disable()` / `.enable()`.
- **Comparing an entity name.** `e.name()` is a `flecs::string_view` with no `==` against `std::string`; compare
  `std::string_view{e.name().c_str()} == name`.
- **Naming a child.** `world.entity("lamp").child_of(owner)` looks the name up in the root scope, so a second owner's
  `"lamp"` resolves to the first one's entity. Create, parent, then name:
  `world.entity().child_of(owner).set_name("lamp")`.
- **An optional term on a query variable walks the whole world.** `const T*` with `.src("$other")` makes Flecs visit
  every entity to bind `$other` before the pair that names it, in milliseconds rather than microseconds. Keep that term
  required, or look the other entity up in the callback (`e.target<Pair>()`).
- **Adding components inside a query's `each`** (outside a system) moves the entity's table mid-iteration. Collect the
  matches first, then mutate.
