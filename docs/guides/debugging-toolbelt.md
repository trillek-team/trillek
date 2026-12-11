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
- **A multiplayer session**: `pwsh tools/launch-session.ps1 -Setup Dedicated` starts a Dedicated Server and two
  Clients, alice (REST 27760) and bob (REST 27763), joined with `--connect`; `-Setup Hosting` has alice `--host`
  instead (her Integrated Server on 27762). `-Lag` gives both Clients `--net-lag 100 --net-jitter 20 --net-loss 5`.
  It prints each PID and log; each process runs in its own `session-logs/<name>/` beside the executable, so their
  logs don't collide. Stop them by PID. Close a Client's window (`(Get-Process -Id $id).CloseMainWindow()`) rather
  than killing it when the Server should see a clean leave: a killed Client is only noticed once it times out, about
  10 s, and its username stays in use until then.
- **The Client's launch flags**: none opens the Start screen (`click PlayOfflineButton`, `HostButton`, `JoinButton` or
  `QuitButton` over REST; set the `StartScreenFields` singleton first for a username or address), and any of the
  following skips it; `--host [port]` opens the Integrated Server on UDP 27800 (or the
  port), `--connect [address[:port]]` joins another Server (bare means `localhost:27800`), `--username <name>` picks
  the name (else the Server assigns `Player N`), and `--max-players N` caps a Hosting Server. The Dedicated Server
  takes `--port N` and `--max-players N`. Every Game takes the `--net-*` flags, which put a Network Conditioner on
  that process's own ends: a Client's connection, and a Hosting or Dedicated Server's listener.

## Flecs Remote API

The `flecs-remote-api` skill covers the verbs. The Trillek-specific points:

- **Three worlds, three ports.** The Client's world serves on 27760 and the Dedicated Server's on 27761. A running
  Client also holds its Integrated Server's world, on the Client's port + 2 (27762), so
  `FLECS_REST_PORT=27762 node tools/flecs-api.js ...` reads what the Server believes while 27760 shows what the Client
  shows. A Client launched with `FLECS_REST_PORT=27763` has its Integrated Server on 27765.
- **After launching, `wait <Leaf>`** with a component only that world registers: `wait ScreenTexture` for the Client.
  For a Server's world, `wait ReplicationConfig`, which only a Server registers. The leaf is a component, not an
  entity such as `HangarSceneRoot`. If the timeout says no server answered, the Game didn't start; if it says the
  server is up without the component, someone else's instance holds the port, so relaunch yours with a free
  `FLECS_REST_PORT` and give the tools the same value.
- **Run `flecs-api.js` from Bash.** PowerShell mangles the quotes in `set`'s JSON argument. Launch the Game with
  PowerShell's `Start-Process -PassThru` for its PID, then drive it from Bash.
- **Query by full dot-path.** `find <Leaf>` prints it (`find Transform` gives `engine.spatial.SpatialModule.Transform`).
  Level entities are addressed by path from the scene root, for example `HangarSceneRoot.bob`. A Part's Devices sit
  under its Structure, as in `structure_12.p_0_1_0.screen`.
- **Avatars aren't level entities.** The Server spawns one for each Player, and both worlds name it `avatar_<id>` at
  the world's root, `<id>` being its Network Id (`avatar_18`, with the Client's own camera at `avatar_18.camera`).
  To find them, query `trillek.avatar.AvatarModule.Avatar, trillek.netcode.NetcodeModule.NetworkId` on either port;
  on the Client, add `trillek.movement.AvatarInputModule.OwnAvatar` for the one its Player controls, and read the
  `trillek.netcode.NetcodeClientModule.Welcome` singleton for the username and Avatar the Server gave it. The
  Client predicts its own Avatar and sends the same input to the Server as Input Commands, so the Server's copy walks
  in step. The Server's position wins: a `set` on the Client's own `Transform` is undone by the next Reconciliation,
  so move an Avatar on its Server's world (27762 offline) and the Client follows. `ViewAngles` is the other way round:
  the Client's own commands set it, so aim the view on the Client's world. The own Avatar's
  `trillek.movement.PredictionModule.PredictionStats` counts Mispredictions, and its `VisualOffset` shows the
  Reconciliation still easing in.
- **Structures** are spawned like Avatars: both worlds name one `structure_<id>` at the world's root, with a child per
  Part named by its anchor Cell (`structure_22.p_0_0_0`). Query `trillek.building.BuildingModule.StructurePose,
  trillek.building.BuildingModule.PartList` on each port to compare them; a Client builds the Part children from the
  Part list, so their presence on 27760 shows it applied it. The own Player's Build mode is the Client's
  `trillek.building.BuildModeModule.BuildMode` singleton. To place by input, `press-keys "B"`, aim the view at the
  floor (`ViewAngles` pitch about -0.6), then `override-input` a left click and `restore-input` straight after. For a
  cube or wedge, `press-keys "Key2"` (or `Key3`, then `T` to attach a wedge by its back), and aim at a Part's face:
  `get trillek.aim.AimClientModule.Aim` shows what the ray hit before you click. The overridden click stays down for the
  few Frames until `restore-input`, so it can place a second Part on the one it just placed (offline) or send a
  duplicate the Server refuses (over the network). Aim so that a repeat lands somewhere refused, or count on it.
- **To place or remove without aiming**, set the Command itself on the own Avatar, on the Client's world: `PlaceRoot`,
  `PlacePart` or `RemovePart` (`trillek.building.BuildingModule.*`). It is sent and taken off again, so `set` reports
  `applied: false`, and only the Server checks it (its log says why it refuses one). `"structure"` is the Structure's
  `NetworkId` value, such as `{"value": 5}`. Within Interaction Range, 10 m, there needn't be a line of sight.
- **To fly**, set `engine.physics.PhysicsModule.Gravity` to a zero `acceleration` on the Avatar in both worlds, once it
  stands still (a falling one keeps its speed), then move it on its Server. `tools/hub/build_hub.js` does both.
- **A new world starts as the hub** (the Seed). For an empty one, launch with `--save` on a file holding
  `{"version": 1, "structures": []}`.
- **Remote Avatars** (every Avatar on a Client but its own) have no `CharacterBody` or `MoveIntent`: Replication
  alone places them. They show a Snapshot delay (100 ms) behind the Server, so a read on the Client trails one on the
  Server while the Avatar moves and matches once it stops. Their
  `trillek.netcode.InterpolationModule.InterpolationBuffer`
  says whether they are being extrapolated (`shown`), and the `trillek.netcode.InterpolationModule.PlaybackClock`
  singleton is the Server Tick they're shown at. Each Avatar's `body` child draws the `botplay` bot, tilted by its
  `ViewAngles.pitch`; the own Avatar's body is `Disabled`, so it never shows from the first-person camera.
- **Pausing an offline Client pauses its Integrated Server too**: `pause` on 27760 sends `Pause`, and `resume` sends
  `Resume`. Pausing 27762 directly pauses only the Server. Only an Offline Client sends either, and a Server open to
  outside connections (Hosting, Dedicated) ignores both, so one Player's pause never stops the others; a Hosting or
  connected Client's own world still stops under `pause`.
- **The Pause menu** opens on `press-keys "Escape" 150` (once no Wire end is picked and no mode is on), and its
  buttons click by name: `PauseMenuResumeButton`, `PauseMenuDisconnectButton` (connected only),
  `PauseMenuStartScreenButton` (Offline and Hosting) and `PauseMenuQuitButton`. Offline it shows as `paused` on both
  27760 and 27762; Hosting or connected nothing pauses,
  and the Client's world carries the `trillek.movement.InputGateModule.MenuOpen` tag instead.
- **Avatar ids follow join order**, so in a two-Client session alice isn't always `avatar_18`. Read each Client's
  `Welcome` singleton for its own.
- **A lost connection** shows the Disconnected overlay ("Disconnected: <reason>"), whose Start screen button returns to
  the Start screen and whose Quit button quits. The world's
  `trillek.netcode.NetcodeClientModule.ConnectionLost` singleton holds the reason.
- **`set` can report `applied: false` when the value did land.** Confirm with a `query` or `entity` read.

## In-game panels

On a Client:

- **Backtick** opens the Framework's Engine panel: FPS, frame time and entity count.
- **F3** toggles the Framework's debug render overlays.

## Screenshots

`pwsh tools/screenshot.ps1 -Id $proc.Id -Out <scratchpad>/shot.png` captures the Game window's client area at full
resolution, even behind other windows, and you can read the PNG back. Write screenshots to your scratchpad, not the
repo.
Run it with no arguments for the other modes (`-Process <name>`, `-Wasm`).

**To frame a shot**, move the Avatar on its Server (Prediction takes the Client's copy there) and aim its view on the
Client, since the spawn view rarely shows what you're checking:

```bash
FLECS_REST_PORT=27762 node tools/flecs-api.js set engine.spatial.SpatialModule.Transform '{"position":{"x":-4.5,"y":0,"z":1.5}}' avatar_18
node tools/flecs-api.js set trillek.movement.MovementModule.ViewAngles '{"yaw":0,"pitch":-0.2}' avatar_18
```

Use the name the Avatar query above printed. To walk it instead, `node tools/flecs-api.js press-keys "W" 1000` holds
a key for a second.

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

A Server's world logs a handful of warnings as it loads the hangar, which are expected: `Skipping unsupported member`
from the script bindings, `Unknown component` for the level keys only a Client Module registers (`crosshair`,
`focus_hint`, `slots_panel`), and `No camera found`, since it has none. It reads models and images like a Client, so a
`Failed to load` or `No triangles read` names a missing or unreadable asset.

## Timings

Starting a Session logs how long its slow steps took, so a slowdown shows in any run's log with nothing attached.
Compare them before and after a change that might be slow, on the same save and the same build (Debug runs several
times slower than Release):

- `[Save] Loaded N Structures (M Parts) from <path> in X ms`: the Server reading the save and building every Structure.
- `[Server] Sent <username> the Stream state, N bytes, in X ms`: the Stream part of a joining Client's Full Sync.
- `[Session] Joined in X ms`: on a Client, from asking for the Session to the end of the first Frame after Welcome.
  It covers both of the above when Offline or Hosting, and the Client building what the Full Sync carries.

For where the time goes inside those steps, `engine::profiling::Zone` marks the hot paths (`LoadSave`,
`BuildStructure`, `Server::SendStream`, `Replication::StreamChanges`, `Replication::PackStream`, `Apply
StreamUpdate`, `Server::Step`) beside the Framework's zone for each Flecs system. They are free unless the build
enables Tracy (the Framework's `ENABLE_TRACY` option), which Trillek's presets don't yet.
