# Game brief

What Trillek is meant to become, kept to what shapes technical decisions. It isn't a design document: features,
balance and progression are decided where they're built, and recorded once built in [`design/`](design/README.md).

## The game

- **Building is the core loop.** Players build ships, bases and space stations, and run them with virtual Computers.
- **Procedurally generated solar systems** give variety and emergent play. The world is generated from a seed, and
  what players change is stored as edits to the generated world.
- **The setting is near the heat death of the universe.** The world is sparse: there are few simulated entities at any
  time, and no crowds of NPCs.
- **Planetary destruction isn't planned, but isn't ruled out.** Nothing should assume the generated world can only be
  edited a little.

## Playing together

- The game plays **offline and online**, through one code path: offline is the authority with nobody connected.
- **Online means small groups of friends**, around 2 to 8, building together. Hostile Clients don't drive the design.
- Players can **host** a game for friends, or join a **dedicated Server**. Dedicated Servers for larger groups must stay
  possible, but they aren't a goal to perfect.
- Joining should be easy: LAN and a direct address first, with matchmaking (for example through Steam) open as a later
  path.

## What this means for the technology

- Building edits are infrequent and must be reliable; they're commands the authority validates.
- Players only see a few Screens at once, though there may be thousands of Devices, so Screen state goes only to the
  Clients that can see it.
- Clients generate the world from the seed and receive only the edits, which needs world generation that gives the same
  result on every machine.
- Players walk inside ships that move at solar-system scale, so positions need a frame of reference (the ship) and
  coordinates large enough for a solar system.
- Libraries are welcome where they carry their weight, especially for problems that take iteration to get right.
