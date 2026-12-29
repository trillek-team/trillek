# Trillek

A multiplayer game built on the game framework as an imported library. Successor to the frozen legacy codebase TEC
([adam4813/tec](https://github.com/adam4813/tec)). The Framework's vocabulary that Trillek uses is under **Framework**
and **Time**, adapted from the
Framework's `docs/GLOSSARY.md`; when the Framework is bumped, port what changed (`docs/guides/build-system.md`, "The
Framework").

## Language

**Framework**:
The data-driven Flecs/Raylib game engine library that Trillek imports. Owned and versioned separately from Trillek.
_Avoid_: engine, base engine

**Game**:
An executable that links the Framework and chooses the Modules its worlds import. Trillek has two: the Client and the
Dedicated Server, in `apps/`. _Avoid_: Game Target (that term is for games inside the Framework's own repo), app, binary

**Client**:
The Game that renders, takes input, and predicts the simulation locally. It may also run an Integrated Server. _Avoid_:
frontend

**Server**:
The authoritative simulation of a game, which owns the true simulation state, wherever it runs. _Avoid_: authority (as a
noun), backend, host (as a noun)

**Dedicated Server**:
The headless Game that runs a Server alone, with no local Player. _Avoid_: server binary, headless client

**Integrated Server**:
A Server running inside a Client's process. Offline play is an Integrated Server that no other Client can join. _Avoid_:
listen server, local server

**Hosting**:
A Client opening its Integrated Server so other Clients can join. "Host" is acceptable only as the verb. _Avoid_: listen
server

**Feature**:
A directory under `src/` that holds one area of the game (`movement/`, `computers/`). A file at its root runs in both
worlds; Server-only and Client-only code sits in its `server/` and `client/` directories (ADR 0006). _Avoid_: shared,
common, core

**Server Module**:
A Module that only a Server's world imports, in whichever Game that Server runs. _Avoid_: server-side module

**Client Module**:
A Module that only a Client's world imports, never a Server's. _Avoid_: client-side module

## Framework

**EngineContext**:
The Framework's root object: it owns a `flecs::world`, its Window and its Renderer, imports the Framework's Modules in
dependency order, and exposes non-owning handles as Singletons so any system can reach them without a global. _Avoid_: engine root,
engine manager

**Module**:
A C++ class imported into a world with `world.import<T>()`. Its constructor registers its components, systems and
observers, and imports the Modules it depends on. _Avoid_: plugin, subsystem, manager

**Window**:
The surface a Client is shown in, and its link to the OS: its size and fullscreen state, how often Frames are paced, and
each Frame's input, handed over as an Input Sample. A headless world's Window, as in tests and on a Server, has no
surface. It doesn't draw. _Avoid_: platform, display, screen

**Canvas**:
The fixed-size surface the Client lays out its 2D drawing and UI on, 1280 by 720 in its own units and fitted into the
Window. The mouse is reported in Canvas units. _Avoid_: screen, window size, resolution

**Input Sample**:
One Frame's input as the Window read it, including whether the Window holds the Cursor Lock. The Framework copies it
into the input state gameplay reads, leaving out what the UI captured. _Avoid_: input event, raw input

**Cursor Lock**:
The Window hiding the cursor and reporting the mouse's movement without bounds, for mouselook. The Client asks for it,
and the next Frame's Input Sample says whether the Window holds it. _Avoid_: cursor capture, mouse grab

**Renderer**:
The Framework's code that draws each Frame from what its systems gathered out of the world, and the only code that talks
to a graphics API. A headless world has none. _Avoid_: render backend, Window (the Window doesn't draw)

**Asset**:
Something loaded or made once and used by many entities: an image, mesh, animation set, font, sound or music. It is an
entity holding the data on the CPU, found by its file path. A **runtime Asset**, such as a driven Screen's image, is made
in code: it has no path, and goes with whoever made it. _Avoid_: resource, handle

**Asset Role**:
The part an Asset plays for the entity that uses it, such as albedo, mesh or sound: a relationship from the user to the
Asset. _Avoid_: slot, asset type

**Scene**:
A distinct screen or game state, such as the Start screen or the hangar: a C++ class deriving from the Framework's
scene base. Each Scene owns its Pipelines, and only one Scene is active at a time. _Avoid_: screen, state, level (a
Level is data loaded inside a Scene)

**Level**:
A JSON file (`*.level.json`) that declares an entity tree: names, components and children. A Scene loads it; it is
data, not a Scene. _Avoid_: map, world file, scene file

**File Reference**:
A JSON string `"@file:<path>"` that stands in for the whole JSON document at `<path>`, resolved against the directory
of the file holding it. Levels use them to share an entity tree written once. _Avoid_: include

**Pipeline**:
A Scene's filtered sequence of systems that Flecs runs: a Frame Pipeline, a paused Pipeline without the Pausable
systems, and a fixed-step Pipeline that each Tick runs. _Avoid_: system pipeline, execution graph

**Phase**:
The slot within a Pipeline that decides when a system runs relative to others, set with `.kind(phase)`: the Flecs
phases plus the Framework's `OnUI` (2D on top of 3D), `OnUIFlush` (which draws that 2D) and `OnDebugUI`. _Avoid_: stage, step

**Tag**:
A zero-size component used only for filtering. A component that carries data is never called a Tag. _Avoid_: marker,
flag component

**Singleton**:
A component stored on the world entity itself (`world.set<T>({})`) rather than on an ordinary entity, for state the
whole world shares. _Avoid_: global component, world component

**World Logger**:
A world's own named logger, read through `engine::ecs::Log(world)`. It shares the default log's sinks, so a Client's
world and its Integrated Server's write one log, each line labeled with the world that wrote it. _Avoid_: per-world sink

**Transform**:
The authorable local position, rotation (Euler radians) and scale of an entity relative to its parent, or the origin
when it has none. Game code writes only `Transform`. _Avoid_: local transform, position component

**WorldTransform**:
The computed position, orientation (a quaternion), scale and matrix relative to a Client's Render Origin, derived
from `Transform` by the Framework or written by the physics backend for a dynamic body. A direct write is overwritten
the next Frame. _Avoid_: world position, global transform

**Space Position**:
An entity's position in open space, at solar-system range, held only by an entity with no parent, such as a
Structure or an Avatar in open space. _Avoid_: address, world position, large position, global position

**Render Origin**:
The Space Position every `WorldTransform` on a Client is relative to, so what is drawn near the viewer stays in small
floats: that of the viewer's Structure, or of the viewer in open space, followed each Frame. A Server has none.
_Avoid_: floating origin, camera origin, world origin

**Character Body**:
An entity's physical presence as a walking character: a capsule that moves at the velocity it is given, falls under
its Gravity, stays on the ground, climbs slopes and steps, and slides along walls. It knows nothing of input. Each
Avatar simulated on its own Client or the Server has one; the Avatar body drawn for it does not. _Avoid_: character
controller, player controller, kinematic body

**Gravity**:
The single acceleration an entity is subject to, which also defines its up. An entity without its own uses the
world's, and nothing blends sources. _Avoid_: gravity source, gravity field

## Time

**Tick**:
One fixed step of the simulation, at a fixed rate. Only Ticks advance simulation state, and commands and replicated
state are stamped with the number of the Tick they belong to. _Avoid_: frame, step, update

**Frame**:
One pass of input and rendering. A Frame runs zero or more Ticks, and Frames and Ticks run at independent rates.
_Avoid_: tick

**FixedStep**:
A Tag on a simulation system that runs it on the Tick, in the fixed-step Pipeline, instead of once per Frame. It needs
no Pausable, since pause stops the whole fixed step. _Avoid_: fixed update, interval system

**FrameSample**:
A Tag on a system that samples input once per Frame, before the Frame's Ticks, so every Tick and the rest of the Frame
see the same sample. _Avoid_: pre-tick system, input phase

**Pausable**:
A Tag on a per-Frame simulation system that leaves it out of the paused Pipeline. Input, rendering, UI and audio
systems omit it. _Avoid_: pause-aware

**Presentation**:
What a Game shows or plays to its Player, derived from simulation state: animation, particles, the camera, a Screen's
texture. It advances every Frame and never feeds back into simulation state. Anything gameplay reads is simulation
state, not Presentation, even when it looks like animation. _Avoid_: visuals, cosmetic state

## Players

**User**:
An account, known by its username, that can join a game as a Player, whether a person or a bot drives it. Accounts that
never
play, such as service accounts for tools, are not Users. _Avoid_: account, login

**Player**:
A User in a running game, controlling exactly one Avatar. _Avoid_: client (that is the Game), user (outside a game)

**Avatar**:
The in-world entity that represents one Player and that the Player moves only through commands. NPCs are not Avatars.
_Avoid_: player entity, pawn, character

**Avatar body**:
What a Client draws for an Avatar: the round floating `botplay` model, a child of the Avatar centered on its eye, tilted
by where its Player looks. Presentation only, with no physics: not the Avatar's Character Body, which the Framework
simulates. The own Avatar's is hidden from its first-person view. _Avoid_: bot (a bot is a User driving a Player),
model, mesh

**Spawn Point**:
A place in a level where the Server puts a joining Player's new Avatar: a level entity with the `spawn_point`
component. A level needs at least one, and joining Players take them in turn. A Structure built over one moves the
new Avatar the least way clear of its Parts, as it does an Avatar a Player Record puts back inside one. _Avoid_: spawn,
start position

**Player Record**:
What the Server remembers about a User's Player after they leave, so they come back as themselves when they join
again. A Player who joined without choosing a username is a guest and leaves no Player Record, except the Local
Player, who has one of its own. _Avoid_: profile, save, session

**Save**:
The file a Server keeps its world in between runs: every Structure with its Wires, and the Player Records, with each
Computer's state in a file of its own beside it, so a running program carries on after a restart. It is a
snapshot independent of the level, written every minute and on a clean shutdown, and loaded before the Server opens to
connections. A save that won't load stops the Game and is never overwritten (ADR 0009). _Avoid_: world file, backup

**Seed**:
The save a Server starts from when it has none of its own. It is a save document in the current save format, loaded
the way a save is, and never written: the world is written to the Server's own save from the first autosave on, and then
that save is loaded instead. A Seed that won't load stops the Game like a bad save (ADR 0009). _Avoid_: template,
default world, starter save

**Local Player**:
The Player of a Client on its own Integrated Server, when that Client gave no username. Its Player Record stands apart
from every username's, so no name a Player types reaches it. A Dedicated Server has none. _Avoid_: host player, default
user

**NPC**:
An in-world character the game drives, with no Player behind it. _Avoid_: bot (a bot is a User driving a Player), mob,
AI

**Aim**:
What a Player is looking at: the first thing straight ahead of their view, a Part (and which face of it), the level,
or another Player's Avatar, which blocks it like a wall. Using, placing and removing all act on the Aim, and only
within Interaction Range. A Player never aims at their own Avatar. _Avoid_: target, focus (Focus is the typing state),
crosshair (the crosshair only shows the Aim), hover

**Use**:
What a Player does to the Part they aim at by pressing E: enter Focus on a Keyboard, open or close a Door, press a
Button, or swap a Drive's Disk. It works
in any mode, and only within Interaction Range. _Avoid_: interact, activate, toggle

**Interaction Range**:
How far a Player can aim and still use, place or remove: the straight-line distance from the Avatar's eye to what it
aims at. Each Avatar has one, tuned in level data. _Avoid_: reach, interaction radius, use distance, focus range

## Building

**Structure**:
Something Players build out of Parts joined together: a ship, a station or a base. Ship, station and base are plain
words for kinds of Structure, not separate things. _Avoid_: construct, grid, vehicle, build

**Reference Frame**:
What an entity's position, movement and Gravity are relative to: the Structure it is in, so it moves with that
Structure, or open space when it is in none. Things collide, and are aimed at, only within one Reference Frame. Always
written in full, since a Frame is a pass of rendering. _Avoid_: frame (alone), space, spatial reference, frame of
reference

**Handoff**:
An Avatar's move from one Reference Frame to another, such as stepping out of a Structure into open space, without a
jump in its position or in how it moves beside the Structure. _Avoid_: transfer, reparent, frame switch

**Drift**:
The velocity an Avatar in open space keeps with no input: that of the Structure it left, at the point it left it, so it
floats alongside. Its own movement adds to it, and only a Handoff changes it. _Avoid_: momentum, inertia, carried
velocity

**Backdrop**:
The sparse stars and the sun drawn behind everything in open space. It never turns with a Structure, so it shows one
turning, and nobody gets any nearer to it. _Avoid_: skybox, sky, background

**Part**:
One placeable piece of a Structure, such as a build block or a Device. _Avoid_: block, build block (as the general
term), piece, module (that is the Framework's), component

**Part type**:
The kind of a Part, such as a cube, a wedge or a Computer. Every Part of one type looks, collides and connects the same
way. _Avoid_: blueprint, proto, block type, schematic

**Hub block**:
A Part type cut from the hub's art: a solid Part with a plate (the hub's floor, wall or ceiling tile) on one face and
the dark panel on the others. The ramp's plate is its slope. _Avoid_: hub tile (that is the art's), panel, building
block

**Lamp**:
A one Cell Part with a point light at its center and the hub's wall light (a tube in a rounded housing) along the edge
between its back and top faces. It joins a Structure by any face, its back first, so put on a wall it hangs at the top
of the wall, along it. It has no collider, so an Avatar walks through it. The hub's are placed from its model's light
fixtures (`tools/hub/plan_lights.py`). _Avoid_: light (the Framework's component), bulb, fixture (the model's)

**Railing**:
A Part type cut from the hub's balcony railing: a 1 m high handrail, bars and kick plate along the middle of its Cells,
its posts' braces leaning out over the drop on one side. It comes as `railing_1` and `railing_5` (1 and 5 Cells long)
and a `railing_corner`, since the braces make it one-handed. A Lamp can sit on top of it. _Avoid_: rail, fence,
balustrade, guardrail

**Build platform**:
One of the hub's three railed, lit floors of 50 x 50 Cells, each reached from one of the hub's Airlocks' outer Doors
by a walkway and two ramps down, for Players to build on (`tools/hub/plan_platforms.py`). _Avoid_: pad, deck (the hub's
own floors), yard

**Door**:
A Part that is open or closed, which any Player can Use to change it unless it is Run by a Computer. Closed, it blocks
Avatars; open, it lets them through. Its Part type gives its shape and how it moves between the two. _Avoid_: hatch,
gate, airlock (an Airlock is two Doors and a Computer)

**Part state**:
What a Part remembers beyond its type, anchor and orientation, such as whether a Door is open. Only Part types that
name a state kind have it, and every Part of such a type always has some. See ADR 0012. _Avoid_: part data, properties,
attributes

**Root Part**:
The one Part a Structure grows out of, which fixes the Structure's cube grid. A Part belongs to a Structure only while
it connects back to the Root Part through other Parts. Placing a Root Part is the only way to start a Structure, and
the Root Part is removed last: removing it ends the Structure. _Avoid_: core, anchor, foundation, seed

**Cell**:
One 1 m cube of a Structure's grid. Every Part fills one or more whole Cells, and no two Parts share one. _Avoid_:
voxel, slot (that is a Computer's), tile, block

**Connection Point**:
A place on a Part, facing outward in one direction, where another Part can join it. Two Parts join where their
Connection Points meet facing each other. _Avoid_: attach node, socket, snap point, mount

**Build mode**:
The state a Player switches into to place Parts. Outside it and Remove mode, nothing a Player does adds a Part to a
Structure or takes one away; opening or closing a Door changes only that Part. The Avatar is Flying while in it, as in
Remove and Wire mode. _Avoid_: edit mode, construction mode, build tool

**Flying**:
An Avatar moving without gravity: forward goes where its Player looks, pitch included, strafing stays level, Space and
Ctrl rise and sink straight up and down, and with no movement it hovers. It still collides. For now an Avatar is Flying
exactly while its Player is in Build, Remove or Wire mode, and falls once they leave it. _Avoid_: noclip, free cam,
spectator

**Remove mode**:
The state a Player switches into (Del) to remove Parts: a left click removes the aimed Part, which is tinted red. It,
Build mode and Wire mode exclude one another. _Avoid_: delete mode, demolish mode

**Wire mode**:
The state a Player switches into to make and remove Wires and see every Wire drawn. It and Build mode exclude each
other. _Avoid_: wiring tool, link mode, cable mode

**HUD**:
The Client's on-screen controls while a Session runs: the hotbar of Part buttons along the bottom (seven slots a page,
turned by Tab or its page indicator) and the Build,
Wire and Remove buttons (the tools) top left. A click on it selects a Part or toggles a mode, as its key does, and never
reaches Build or Wire mode. It also names the mode top center (Walk, Build, Wire or Remove), says whether a Wire's
first end is picked, lists the keys that work now above the hotbar, and tags top right when the cursor is free and
why. Hidden on the Start screen. _Avoid_: toolbar, overlay

**Ghost**:
A preview of the Part a Player in Build mode would place, shown where it would go. Every Player sees each other's
Ghosts. _Avoid_: preview, hologram, placement marker, blueprint

**Height Offset**:
How far above the aimed ground a Player places a Root Part, so a Structure can start off the floor. _Avoid_: elevation,
lift, hover height

**Hold**:
A placement in Build mode that a Player has fixed where it is (H), so it stops following the Aim until they place it
or release it. A Hold keeps where, not what: the Player can still turn the Part or pick another. _Avoid_: lock, freeze,
pin

**Nudge**:
One step that moves a held placement along its Structure's grid (or a Root Part along its own axes), in a direction
taken from the Player's view. A Part's Nudge is carried in its PlacePart Command as a Cell offset, at most 10 Cells
along each axis. _Avoid_: shift, offset (as the general term), jog

## Computers and Devices

**Computer**:
A Part that runs one CPU over its own memory and program, with numbered slots that Devices connect to. A
Computer is not itself a Device. _Avoid_: virtual computer, vcomputer, VM, emulator

**Computer record**:
What the Save keeps of one Computer so its program carries on after a restart: its CPU state, memory, Device states
and which ROM it ran. A record that doesn't fit the Computer it is loaded into (another ROM, CPU or memory size) is
dropped and that Computer cold-boots: it starts its program afresh, as if newly placed. _Avoid_: snapshot, dump,
Computer save

**CPU**:
The processor model a Computer runs, which fixes the instructions its program is written in (DCPU-16N or TR3200).
_Avoid_: processor, core, architecture

**Device**:
A Part that a Computer can drive or read, once a Player connects it to the Computer with a Wire. It is an output
device (the Computer writes) or an input device (the Computer reads). _Avoid_: peripheral, component

**Slot**:
One of a Computer's 32 numbered places a Device is plugged into. A program tells its Devices apart by their Slots. A
Device keeps its Slot until a Player moves it or takes its Wire away. _Avoid_: port, socket, address

**Screen**:
An output Device: the in-world surface that shows a connected Computer's output, and a placeholder image while nothing
drives it. _Avoid_: monitor, display, screen device

**Keyboard**:
An input Device that a Computer reads keystrokes from. It takes the Player's typing only while the Player has Focus on
it. _Avoid_: terminal, input device

**Button**:
A Part a Player presses. Wired to a Computer, it is an input Device that tells the Computer how many times it has been
pressed. _Avoid_: switch, lever

**Disk**:
Something that holds a program, which can move from one Drive to another. Disks ship with the game, and later Players
may make them in-game. _Avoid_: floppy, media, cartridge, image

**Drive**:
An input Device that holds at most one Disk and lets its Computer read it. _Avoid_: floppy drive, disk drive, M5FDD

**Boot ROM**:
The ROM a Computer runs when it powers on, which loads the program from the Disk in its Drive and runs it. _Avoid_: ROM
(for a Computer that loads its program from a Disk), BIOS, bootloader

**Door controller**:
The Device every Door holds, through which a Computer wired to the Door opens and closes it. _Avoid_: door device,
actuator

**Run by a Computer**:
The state of a Door wired to a Computer: only that Computer's program opens and closes it, and Players can't Use it,
even while the Computer is off. _Avoid_: locked, controlled, automated

**Airlock**:
A chamber between two Doors Run by one Computer whose program never lets both be open at once, so that one day it can
hold air in. It is an arrangement of Parts a Player can build, not a Part type. It holds no air yet. _Avoid_: hatch,
lock, cycler

**Wire**:
A link a Player makes between two Parts of one Structure that each hold a Device or a Computer. A Wire between a
Device and a Computer connects the Device to that Computer; any other Wire carries nothing yet. _Avoid_: cable, link,
connection (Parts connect at Connection Points), bus

**Focus**:
The state of a Player whose typing goes to one Keyboard instead of moving their Avatar. A Player enters it on the
Keyboard they aim at. The world keeps running, and the camera eases to the front of the lowest-slot Screen plugged into
the Keyboard's Computer, along the normal of its face, with mouse look off (with no Screen, the Player can still look
around). The Avatar stays where it is until the Player leaves Focus, which eases the camera back, or the Keyboard is
removed. _Avoid_: typing mode, terminal mode, interacting

**Vidstand**:
A Part type that bundles one Computer, one Screen and one Keyboard, already wired to each other and never rewired. More
Devices can still be wired to its Computer. _Avoid_: terminal, console, kiosk

## Network

**Transport**:
Whatever moves messages between a Client and a Server, behind the transport seam in `netcode/` (ADR 0007): GNS, its
socket pair, the in-memory transport, or a Network Conditioner around one of them. It carries whole messages on two
Lanes, between connections named by Trillek's own ids. _Avoid_: socket, network layer, connection (that is one link the
Transport carries)

**Lane**:
One of a Transport's two ways to send a message. On the reliable lane every message arrives once and in order; on the
unreliable lane a message arrives once or not at all, possibly out of order. A message is no larger than the
Transport's largest for its lane. _Avoid_: channel

**Network Conditioner**:
A Transport that wraps another to make a worse network: it delays messages by a lag and jitter, and loses and reorders
unreliable ones, from a seed so a run repeats. Set in a Game with `--net-lag`, `--net-jitter` and `--net-loss`. _Avoid_:
network simulator, fake lag

**Session**:
One run of a Client against one Server, from joining it to leaving or losing it. A Client plays any number of Sessions
in one run of the program. _Avoid_: match, round, connection (that is one link the Transport carries)

**Disconnect**:
A Client leaving a Server it explicitly joined, to the Start screen. Quitting is not a Disconnect, and neither is
losing the Server, which the Client is told of rather than does. _Avoid_: leave, log out

**Start screen**:
What a Client opens on when no flag chose a Session: Play offline, Host, Join, and Quit. Reached again by Disconnect, by
the
Pause menu's Start screen button when Offline or Hosting, or after a lost Session. _Avoid_: main menu, lobby

**Pause menu**:
What a Client's Player opens during a Session to resume, leave for the Start screen (Disconnect when they joined a
Server) or quit. Offline
it pauses the world; online it pauses nothing but the Player's own input. _Avoid_: escape menu

**Input gate**:
The one place a Client decides gameplay input is off: while the Pause menu is open, the world is paused or the Start
screen is up, the own Avatar's movement and look are zero, and the Client still sends a zero Input Command every Tick.
Nothing else the Player does reaches the world either: Build, Wire and Remove mode and Focus ignore their keys.
A focused text field holds the keyboard on its own, through the Framework. _Avoid_: input block, input lock

## Replication

**Local Component**:
A component that exists in one Game only and is never sent over the wire. It is Server-local (e.g. user credentials) or
Client-local (e.g. sound effects, camera). A Module both worlds import may register a component in both and still
leave it local. _Avoid_: private component, unreplicated component

**Replicated Component**:
A component that has explicitly opted in to being sent from Server to Client. Replication only flows Server to Client;
a Client reaches the Server only through commands. _Avoid_: networked component, synced component, shared component

**Command**:
A message from a Player's Client asking the Server to change simulation state on that Player's behalf. It is the
Client's only way to reach the Server. The Server validates each one and may reject it. A Command is an Input Command
or an Action Command. _Avoid_: request, RPC, message (the general wire term), user command

**Input Command**:
The Command a Client sends for each of its Ticks: a snapshot of what its Player is doing with the Avatar's controls
(movement, jumping, whether it is Flying, and where they look). A newer one supersedes a lost one, so they are sent
unreliably, and the Client numbers each with its own Tick. _Avoid_: usercmd, move, input (alone: that is the Framework's
raw device state)

**Action Command**:
A Command for a discrete event that must reach the Server exactly once and in order, such as entering or leaving Focus,
a keystroke, or pausing. _Avoid_: event (Flecs' term), RPC, reliable command

**Prediction**:
The Client applying its own unacknowledged commands to its own entity before the Server confirms them. _Avoid_:
client-side simulation

**Reconciliation**:
Correcting the Client's predicted state when the Server's state shows a Misprediction: taking the Server's value and
reapplying the commands it hasn't acknowledged yet. The Server's value always wins, and the simulation takes the
corrected state at once. Only Presentation smooths the change, unless the difference passes a configurable threshold,
in which case the view snaps. _Avoid_: correction, rubber-banding

**Misprediction**:
The Server's state after a command differs from what the Client predicted for that command, by more than a
configurable tolerance. It is what starts a Reconciliation. _Avoid_: desync (that is the Client and Server disagreeing
with no way back), prediction error

**Visual Offset**:
How far the Client draws an entity from where it simulates it, decaying to nothing each Frame. A Reconciliation adds
its jump to the offset, so the view eases from the old prediction to the new while the simulation already holds the
new one. Past the snap distance it is dropped and the view jumps. Presentation only. _Avoid_: smoothing error, render
offset

**Interpolation**:
Rendering a remote entity between two received Server states, at the Playback Clock's time. _Avoid_: tweening

**Playback Clock**:
The Client's single clock for showing remote entities: a Server Tick that trails the newest received one by a
configurable delay, so Interpolation always has two states to render between. _Avoid_: render time, interpolation time

**Extrapolation**:
Estimating a remote entity's state beyond the latest received Server state, for example from its last known velocity,
when no newer update has arrived. It is limited by a configurable duration, after which the entity snaps back to its
last
known good state. _Avoid_: dead reckoning

**Teleport**:
A remote entity moving farther between two consecutive received states than a configurable distance, as a respawn
does. Interpolation shows it as a jump, never a slide. _Avoid_: warp

**Baseline**:
The Replicated Component state the Server knows a given Client holds, which Delta Updates for that Client are computed
against. A joining Client's Baseline is empty for spawned entities and, for level entities, the state the level loaded
with. _Avoid_: shadow state, snapshot cache

**Delta Update**:
A message carrying only the Replicated Component changes between a Client's Baseline and the current state. _Avoid_:
diff, patch

**Full Sync**:
A message carrying all Replicated Component state for a Client that the level it loaded doesn't already give it, sent
when it joins or reconnects and when it falls too far behind to receive a Delta Update. _Avoid_: resync, keyframe

**Snapshot Replication**:
Replicating a component's state unreliably, as Delta Updates against whichever state the Client last acknowledged, so a
lost update is covered by the next. For state that changes continuously, such as where an Avatar is. _Avoid_: unreliable
replication

**Stream Replication**:
Replicating a component's changes reliably and in order, so every change arrives and none is skipped. For state that
changes rarely or in bursts, such as a Screen's output. _Avoid_: reliable replication, event replication

**List Delta**:
How a Stream Replication component that is a list of entries travels: the entries removed and the entries added since
the Client's Baseline, so one edit is one entry on the wire. A Full Sync is the List Delta from empty, and a large one
splits across messages at entry boundaries. _Avoid_: list diff, patch

**Network Id**:
The number the Server gives a replicated entity, which both worlds use to name it on the wire. A level entity is matched
to its Network Id by its place in the level, and a Device inside a Part by its place in the Structure; an entity the
Server spawns is created on the Client when its Network Id first arrives. _Avoid_: entity id (that is Flecs' own, which
differs per world), net id
