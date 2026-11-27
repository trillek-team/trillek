# The save is a level-independent snapshot that a bad file never overwrites

The Server saves a snapshot of the build, not a log of how it was built: each Structure's pose, Part list and Wire list
(three Stream components, encoded as replication encodes them), its Part states (each payload as nested JSON; a
Structure without them loads with every default) and the Player Records, in one versioned Trillek JSON
document written through the encoding seam (`src/saving/server/save_file.hpp`). It names no level and no Network Ids.
Structures keep their world poses whatever level loads, so the placeholder hangar can change without breaking a save,
and a load assigns fresh Network Ids. A Structure is known across runs by a Server-local `SaveKey`, which the save keeps.

Each Computer's state (CPU, RAM, embedded devices and Device states, `src/computers/server/computer_record.hpp`) is a
file of its own under `<save>.d/computers/`, named by its Structure's key and its Part, and referenced from that
Structure's entry with the Framework's `@file:` references, so the main file stays small enough to read and diff. A
loaded record is applied when its Computer boots, after its Devices plug in and it powers on; a changed ROM, another CPU
or RAM size cold-boots it with a warning instead. A DCPU-16N, which the vcomputer library can't restore yet, cold-boots
and keeps its record for when it can.

The Server loads the save straight after the level, starting each Structure through the path placing uses, so Parts,
Device bindings and Wires come back the same way, and only then opens to connections. It writes every 60 s of Ticks
and on a clean shutdown, always between Ticks, each file to a temp file renamed over the old one, the Computer files
first and the main file last, then deletes the Computer files it no longer references. A crash mid-save leaves the old
main file, at worst beside Computer files up to one autosave newer, an accepted loss. A file that won't parse (or a
Computer file it references), or has no `version` or one this build doesn't read, stops the Game and is never written,
since the next autosave would otherwise destroy a world a bug only failed to read. A missing file is the Seed: a save
document of its own, in the same format, that the Server loads in the save's place and never writes, so the first
autosave writes the world to the Server's own save and that save is loaded from then on. A Server given no Seed starts
empty. The Seed is held to the rule above: one that is missing, won't parse or has an unknown `version` stops the Game.

The Local Player has a slot of its own beside the by-username map, so no name a Player types reaches it. The Server
knows it by its loopback link, which only the Client's own Integrated Server marks (`AddTransport`'s `local`).

## Considered options

- **The Framework's save module**: rejected. It is built around its own scene and entity model, while this save is a
  few components encoded as replication already encodes them, and it must run on a headless Server with plain files.
- **An edit log replayed on load**: rejected. It grows without bound, ties a save to every past rule, and a load has to
  replay through code that has since changed. A snapshot reads and diffs as it is.
- **Saving Network Ids**: rejected. They are handed out per run, so a saved one means nothing to the next.
- **Overwriting a save that won't load with an empty world**: rejected. It turns any parse bug or version skew into
  lost work.
