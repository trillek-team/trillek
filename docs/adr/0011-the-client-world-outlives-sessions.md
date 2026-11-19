# The Client's world outlives Sessions, and EndSession is the one cleanup

A Client plays many Sessions in one run (Start screen, then Offline, Hosting or connected, then back). It keeps its
window, platform, `EngineContext`, Client world, Module imports, prefabs, conditioner, save path and the Start screen's
text fields for the whole run. What belongs to a Session goes at its end, through one `EndSession` in the Client's
netcode: destroy every entity with a `NetworkId` (Avatars, spawns, Parts built after the level loaded, and with them the
own Avatar's Prediction state and camera), empty the per-connection singletons (`ReplicatedEntities`,
`ReceivedReplication`, `SnapshotHistory`, `OutgoingCommands`, `PlaybackClock`, `LastFocusCommand`), and remove `Welcome`,
`OwnAvatarStateTaken` and `ConnectionLost`. The `ServerConnection` and the Integrated Server (saved first) are destroyed,
which frees its REST port, and the scene switch unloads the hangar. `ServerConnection`'s constructor runs the same
reset, so a missed teardown can't leak into the next Session. It is an explicit function, not a destructor, so process
exit never touches a world that is going away.

The scene switch alone isn't enough: the Client spawns Replicated entities at the world's root, not under the scene's
root, so they survive an `Unload`.

The Start screen is a Framework `MenuScene`, and the flags call the same session-starting function before the loop
instead of showing it, so `--connect`, `--host` and `launch-session.ps1` work unchanged.

## Considered options

- **Recreating the `EngineContext` per Session**: rejected. It reopens the window and fights the Flecs REST port the
  Client serves on, to throw away state that is durable anyway.
- **Relying on scene reload to clear the world**: rejected, as above: Replicated spawns are outside the scene.
- **Cleaning up in `~ServerConnection`**: rejected. It would run at process exit, after the world may be gone, and ties
  cleanup to an object's lifetime rather than to the Session ending.
