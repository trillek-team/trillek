# Features own their roles

Supersedes ADR 0003.

Code is organized by feature under `src/`. A file at a feature's root (`src/movement/`) runs in both worlds, and
role-specific code sits in that feature's `server/` or `client/` directory, never at its root. Tests sit in the
feature's `tests/`, or in its `client/tests/` for Client code. The two Games are thin executables in `apps/client/`
and `apps/dedicated_server/` that only choose which Modules to import and start the loop.

There are two library targets, split by path. `trillek_game` takes everything under `src/` except `*/client/*`, and
`trillek_client` takes `*/client/*` and links `trillek_game`. The Dedicated Server links only `trillek_game`, so code
outside a `client/` directory can't depend on one: the linker rejects it, with no include check to keep up. Server
code builds into `trillek_game` too, because the Client runs an Integrated Server and needs it; there is no separate
Server target. Each library has one test executable.

ADR 0003 split the repo into `shared/`, `client/` and `server/` by Game. That worked while each Game ran one world,
but an Integrated Server puts Server Modules in the Client's process, and Prediction puts movement in both worlds. A
feature's code then spread across three trees, and the Server half of a Client feature had nowhere to go. Grouping by
feature keeps a feature in one place, and the directory a file sits in says which worlds run it.

## Considered options

- **Keep ADR 0003's layout with exceptions**: rejected; the Integrated Server makes "which Game" the wrong axis, and
  each exception weakens the rule.
- **A third `trillek_server` target**: rejected; no code needs to be kept away from the Client, since the Client runs
  the Server too, so a third target would only add link plumbing.
- **An include check (a script or CI step) instead of the linker**: rejected; the link already fails for a real
  dependency, and a check is one more thing to maintain.

## Consequences

- A Module's role (Server Module, Client Module, or neither) follows from its directory.
- The linker catches any use of compiled Client code. `src/` is one include root, so code outside `client/` can still
  include a Client header and use only what is header-only (a component struct, an inline function); review catches
  that.
- During the move, before a Server existed, the Client's world imported both halves of `computers/`, so offline play
  was unchanged until the slice that first replicated Screens. Since then the Client's world imports only the half for
  both worlds, and Computers run on the Server alone.
- `SimulationTick` sat in a temporary `simulation/` feature until the Framework's Tick counter (`FixedStepState::tick`)
  replaced it.
- REST component paths follow the feature namespaces, for example `trillek.movement.MovementModule.ViewAngles`.
