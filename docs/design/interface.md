# Interface

A person who isn't on the team can start, play and leave a game with no command line and no key list. Every
Player-facing screen uses the Framework's game UI. ImGui is the debug layer only. Terms are in
[`GLOSSARY.md`](../../GLOSSARY.md) (Start screen, Pause menu, HUD, Input gate).

## How it plays

### The Start screen

- The Client opens on the Start screen: a username field, an address field with port 27800 filled in, and Play
  offline, Host, Join and Quit. The fields keep their text for the run and are written nowhere.
- A Join that fails returns here with the reason under the buttons.
- The command-line flags (`--host`, `--connect`, `--username`, `--max-players`) skip it, so scripts and
  `tools/launch-session.ps1` work unchanged. The Dedicated Server has no Start screen.

### The Pause menu

- Escape is layered: it cancels a picked Wire end first, then leaves Build, Remove or Wire mode, and only when none
  applies opens the Pause menu. Escape again resumes.
- Offline and Hosting, the menu offers Resume, Start screen and Quit. Connected, it offers Resume, Disconnect and
  Quit. Leaving or quitting saves the Integrated Server first. While Hosting, the menu warns that guests will be
  disconnected.
- What pausing pauses is in [Multiplayer](multiplayer.md#pausing).

### The HUD

Shown whenever a Session runs, anchored to the screen's edges so it holds its place at any window size:

- **The hotbar** along the bottom: seven Part slots a page, numbered 1 to 7, with a page indicator. Tab or a click on
  the indicator turns the page, keeping the slot position. The wheel steps through every Part type across all pages.
  The selected Part is highlighted, dimmer outside Build mode. Clicking a Part selects it and enters Build mode.
- **The tools** top left: Build, Wire and Remove, each toggling its mode as its key does.
- **The mode** top center (Walk, Build, Wire or Remove), with the Wire tool's state below it.
- **The keys that work right now** above the hotbar, changing with the mode, the selected Part and the Aim (such as
  "E: open" on a Door).
- **The cursor tag** top right, saying when the cursor is free and why.

### The cursor rule

- The cursor is free on the Start screen and while a menu is open. In play it starts free, and right click toggles
  mouselook.
- Holding Alt frees the cursor to click the HUD. Releasing it gives back mouselook only if Alt took it.
- A click on the HUD or a menu never also places a Part or picks a Wire end behind it.
- The Input gate is the one place gameplay input turns off: behind the Pause menu, while paused, on the Start screen,
  and while a text field has focus. Typing a username never walks the Avatar.

### Controls

| Key | Does |
|---|---|
| W A S D, mouse | Walk and look (mouselook toggled by right click) |
| E | Use the aimed Part: Focus on a Keyboard, open or close a Door |
| B / Del / V | Toggle Build / Remove / Wire mode |
| Left click | Place, remove, or pick a Wire end, by mode |
| 1–7, wheel, Tab | Pick a Part on the hotbar, step through all Parts, turn the page |
| R / T | Spin the Part about the aimed face / pick the attaching Connection Point |
| `=` / `-` | Raise / lower a Root Part (Height Offset) |
| Alt (hold) | Free the cursor to click the HUD |
| Escape | Cancel, leave the mode, leave Focus, or open the Pause menu, in that order |

## Open

- [Input-to-action maps](../../.scratch/backlog/issues/19-input-to-action-maps.md): key rebinding.
- [Show "Connecting…" while a Join waits](../../.scratch/backlog/issues/48-connecting-feedback-on-join.md)
- [Warn about guests on Hosting's Start screen button](../../.scratch/backlog/issues/49-guest-warning-on-hostings-start-screen-button.md)
- [Recheck: the HUD is reachable from the Start screen](../../.scratch/backlog/issues/51-hud-reachable-from-the-start-screen.md)
- [ImGui console and debug windows](../../.scratch/backlog/issues/13-imgui-console-and-debug-windows.md)
