# Multiplayer

The game plays offline and online through one code path, for small groups of friends (see
[the game brief](../game-brief.md)). Terms are in [`GLOSSARY.md`](../../GLOSSARY.md), under Players, Network and
Replication.

## How it plays

### Three ways to play, one path

- **Offline** is an Integrated Server nobody else can join. **Hosting** opens the same Integrated Server to other
  Clients. A **Dedicated Server** runs the same Server alone, headless. All three take the same handshake, Commands
  and Replication, offline included.
- Up to 8 Players connect at once by default (`--max-players` changes it). Joining is LAN or a direct address on UDP
  port 27800. The host forwards the port when playing over the internet.
- Online, Players see each other's Avatars as floating `botplay` bodies that tilt to where their Player looks. Avatars
  don't collide with each other.
- Each Player's own movement is predicted, so it feels immediate on any connection. The Server's state always wins,
  and a correction eases in unless it is large, when the view snaps. Other Avatars are shown slightly in the past and
  interpolated smoothly ([ADR 0005](../adr/0005-server-authoritative-prediction-with-smoothed-reconciliation.md)).

### Joining and leaving

- A username is optional. A blank one joins as a guest, `Player N`, who leaves no Player Record. A name is 1 to 32
  printable characters and matched without regard to case. A name already connected is refused.
- A Player who leaves and joins again with the same username comes back where they were, also after a Server restart.
  Focus isn't restored. Offline with no username, the Client is the Local Player, which has a Player Record of its own.
- New Avatars take the level's Spawn Points in turn.
- The world is sent once a Player has joined, so its Structures fill in around them over the first seconds: about 4 s for
  the hub. The Server has all of them from the start, so the Player doesn't fall through what hasn't arrived.
- A Join that is refused (full, wrong version, bad or taken username) or can't reach the Server returns to the Start
  screen with the reason. A Session lost mid-game shows the Disconnected overlay, which offers the Start screen or
  Quit. There is no automatic reconnect.
- A Client plays any number of Sessions in one run, and each starts clean
  ([ADR 0011](../adr/0011-the-client-world-outlives-sessions.md)).

### Pausing

Offline, the Pause menu pauses the world. Hosting or connected, it pauses only the Player's own input: their Avatar
stands still while the world, and everyone else's game, carries on
([ADR 0010](../adr/0010-online-pause-is-a-client-local-menu-state.md)).

### The Save

- The Server keeps its world in a Save: every Structure with its Wires and Part state, the Player Records, and each
  Computer's record in its own file ([ADR 0009](../adr/0009-the-save-is-a-level-independent-snapshot.md)). Offline and
  Hosting share the Client's Save, so friends join the host's own world.
- It is written every 60 s and on a clean shutdown (quitting, leaving for the Start screen, or SIGINT/SIGTERM on a
  Dedicated Server), never mid-Tick, and safely, so a crash mid-save never corrupts it. A crash loses at most a minute.
- The Save is loaded before the Server opens to connections, so nobody sees a half-loaded world. A Save that won't
  load stops the Game and is never overwritten.
- `--save <path>` picks the file, so one machine can keep several worlds. With no Save, a Server starts from the Seed
  ([The hub](hub.md)).

## Open

- [Users and authentication](../../.scratch/backlog/issues/02-users-and-authentication.md): a username is a claim,
  not a login.
- [Avatar collision](../../.scratch/backlog/issues/29-avatar-collision.md)
- [Two-machine playtest](../../.scratch/backlog/issues/35-two-machine-playtest.md): the only proof over a real
  network so far is on one machine.
- [Shut down a Dedicated Server over REST](../../.scratch/backlog/issues/41-shut-down-a-dedicated-server-over-rest.md)
- [Solar-system-scale coordinates](../../.scratch/backlog/issues/38-solar-system-scale-coordinates.md) and
  [ships as a frame of reference](../../.scratch/backlog/issues/37-ships-as-a-frame-of-reference.md): the position
  format leaves room for both.
- [Web/WASM support](../../.scratch/backlog/issues/23-web-wasm-support.md): needs a second transport.
- [Graduate the netcode to the Framework](../../.scratch/backlog/issues/30-graduate-the-netcode-to-the-framework.md)
