# Online, the pause menu pauses only the Player's own input

Offline, opening the Pause menu adds the Framework's `scene::Paused`, which stops the Client's fixed step, and the
Client sends `Pause` so the Integrated Server stops with it. Hosting and connected, it does neither: the menu is a
Client-local `MenuOpen` tag, the world keeps ticking, and the Client sends no `Pause` or `Resume` (only `PlayMode::Offline`
does). One system zeroes gameplay input at the source while `MenuOpen`, `scene::Paused`, the Start screen or a focused
UI text field is in effect, so the Client keeps queuing an Input Command every Tick and it is a zero one. The Server's
queue therefore never repeats a stale walk, and Prediction and the queue stay in step with no special case.

A Server open to outside connections already ignores `Pause` and `Resume`, because one Player's pause must not stop the
others. This is the Client half of that rule: pausing a shared game is only ever local.

## Considered options

- **Taking game-framework#68** (a world keeps its fixed step behind a pause menu): rejected for now. It makes a
  Framework change a dependency of Phase 5, and Trillek still needs the zeroed input either way. If #68 lands, the
  online `MenuOpen` can become a real pause with the Replication still applying; nothing here blocks that.
- **Sending one zero Input Command as the menu opens** and letting the queue repeat it: rejected. A lost packet or a
  Reconciliation can replay an earlier command, and every-Tick zeroing needs no case of its own.
- **Pausing the Client's world online anyway**: rejected. It stops applying Replication, so the view freezes while the
  Server's Avatar keeps walking, which is the bug this fixes.
