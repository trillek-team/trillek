# Debugging toolbelt

The tools for checking a running Game, and when to use each. `AGENTS.md` points here. Adapted from the Framework's
`docs/agents/debugging-toolbelt.md`, which also covers its headless test harness and profiling.

## Launching

- **Run the Debug build**: `cmake --build --preset desktop-test-debug`, then start
  `build/desktop-test/apps/client/Debug/trillek_client.exe` (or `apps/dedicated_server/Debug/trillek_server.exe`) from
  its own directory. Flecs asserts only fire in Debug.
- **Start it with a PID you keep** so you can capture and stop that exact process:
  `$proc = Start-Process trillek_client.exe -WorkingDirectory <its dir> -PassThru`.
- **Stop only the processes you started**, by PID (`Stop-Process -Id $proc.Id`). Killing by image name also kills the
  user's instances.
- **Every build copies `assets/`** next to the executables, so after editing a level or model, build before relaunching.

## Flecs Remote API

The `flecs-remote-api` skill covers the verbs. The Trillek-specific points:

- **Three worlds, three ports.** The Client's world serves on 27760 and the Dedicated Server's on 27761. A running
  Client also holds its Integrated Server's world, on the Client's port + 2 (27762), so
  `FLECS_REST_PORT=27762 node tools/flecs-api.js ...` reads what the Server believes while 27760 shows what the Client
  shows. A Client launched with `FLECS_REST_PORT=27763` has its Integrated Server on 27765.
- **After launching, `wait <Leaf>`** with a component only that world registers: `wait ScreenTexture` for the Client.
  A Server's world registers no component of its own yet (the Client's world still imports the Computers' Server
  half), so use `wait ComputerRuntime` there and tell a Server's world from a Client's by `find ScreenTexture`
  printing `[]`. The leaf is a component, not an entity such as `HangarSceneRoot`. If the timeout says no server
  answered, the Game didn't start; if it says the server is up without the component, someone else's instance holds
  the port, so relaunch yours with a free `FLECS_REST_PORT` and give the tools the same value.
- **Run `flecs-api.js` from Bash.** PowerShell mangles the quotes in `set`'s JSON argument. Launch the Game with
  PowerShell's `Start-Process -PassThru` for its PID, then drive it from Bash.
- **Query by full dot-path.** `find <Leaf>` prints it (`find Transform` gives `engine.spatial.SpatialModule.Transform`).
  Level entities are addressed by path from the scene root, for example `HangarSceneRoot.avatar.camera`.
- **`set` can report `applied: false` when the value did land.** Confirm with a `query` or `entity` read.

## Screenshots

`pwsh tools/screenshot.ps1 -Id $proc.Id -Out <scratchpad>/shot.png` captures the Game window's client area at full
resolution, even behind other windows, and you can read the PNG back. Write screenshots to your scratchpad, not the repo.
Run it with no arguments for the other modes (`-Process <name>`, `-Wasm`).

**To frame a shot**, move the Avatar and aim its view, since the spawn view rarely shows what you're checking:

```bash
node tools/flecs-api.js set engine.spatial.SpatialModule.Transform '{"position":{"x":-4.5,"y":0,"z":1.5}}' HangarSceneRoot.avatar
node tools/flecs-api.js set trillek.movement.MovementModule.ViewAngles '{"yaw":0,"pitch":-0.2}' HangarSceneRoot.avatar
```

`ViewAngles` is in radians (yaw 0 faces -Z; pitch clamps short of ±π/2), and both `set`s report `applied: false` even
when they land.

**To capture a chosen animation frame**, `pause` (`AdvanceAnimation` is pausable, so `time` holds), then `set` the
entity's `engine.animation.AnimationModule.AnimationPlayer` to `{"time": <seconds>}` and take the screenshot; the
skinned mesh poses at that time even while paused. To check a loop seam, compare a frame just under `clip_duration`
with one just past 0. Then `resume`.

## Logs

Each Game writes its log to the directory it was launched from: `trillek_client.log` and `trillek_server.log`. The
file is flushed on every line, so it is readable while the Game runs. Flecs asserts and errors go there too, tagged
`[Flecs]`; grep for `assert` and `fatal`. Raylib's own lines (`FILEIO`, `MODEL`) go to stdout only.

Each line names the world that wrote it after the timestamp: `[client]` or `[server]`. A Client's log holds both,
since its Integrated Server writes to the same file. Lines from code with no world in reach, which is most of the
Framework's for now and all of Flecs', say `[default]`.

A Server's world logs a handful of warnings as it loads the hangar, which are expected: `Failed to load asset` for
each model, texture and sound (a headless Platform loads none), `Unknown component` for the level keys only Client
Modules register (`interaction_range`, `focus_hint`), and bob's unbound `AnimationPlayer`.
