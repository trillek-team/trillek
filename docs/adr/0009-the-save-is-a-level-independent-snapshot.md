# The save is a level-independent snapshot that a bad file never overwrites

The Server saves a snapshot of the build, not a log of how it was built: each Structure's pose, Part list and Wire list
(the three Stream components, encoded as replication encodes them) and the Player Records, in one versioned Trillek JSON
document written through the encoding seam (`src/saving/server/save_file.hpp`). It names no level and no Network Ids.
Structures keep their world poses whatever level loads, so the placeholder hangar can change without breaking a save,
and a load assigns fresh Network Ids. A Structure is known across runs by a Server-local `SaveKey`, which the save keeps.

The Server loads the save straight after the level, starting each Structure through the path placing uses, so Parts,
Device bindings and Wires come back the same way, and only then opens to connections. It writes every 60 s of Ticks
and on a clean shutdown, always between Ticks, to a temp file renamed over the old one, so a crash mid-save leaves the
old file. A file that won't parse, or has no `version` or one this build doesn't read, stops the Game and is never
written, since the next autosave would otherwise destroy a world a bug only failed to read. A missing file is an empty
world.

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
