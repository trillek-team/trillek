# Interface

A person who isn't on the team can start, play and leave a game with no command line and no key list. Every
Player-facing screen uses the Framework's game UI. ImGui is the debug layer only. Terms are in
[`GLOSSARY.md`](../../GLOSSARY.md) (Start screen, Pause menu, HUD, Input gate).

## How it plays

### The Start screen

- The Client opens on the Start screen: a username field, an address field with port 27800 filled in, and Play
  offline, Host, Join, Settings and Quit. The fields keep their text for the run and are written nowhere.
- While a Join waits for its Server, which can take about 10 s to fail, "Connecting to <address>..." covers the
  screen with a Cancel button that returns here. A Join that fails returns here with the reason under the buttons.
- The command-line flags (`--host`, `--connect`, `--username`, `--max-players`) skip it, so scripts and
  `tools/launch-session.ps1` work unchanged. The Dedicated Server has no Start screen.

### The Pause menu

- Escape is layered: it cancels a picked Wire end or releases a Hold first, then leaves Build, Remove or Wire mode, and only when none
  applies opens the Pause menu. Escape again resumes.
- Offline and Hosting, the menu offers Resume, Settings, Start screen and Quit. Connected, it offers Resume,
  Settings, Disconnect and Quit. Leaving or quitting saves the Integrated Server first. While Hosting, a line under the
  buttons warns that leaving (Start screen or Quit) disconnects every guest.
- What pausing pauses is in [Multiplayer](multiplayer.md#pausing).

### Settings

- Settings, on the Start screen and in the Pause menu, opens the Framework's settings modal: music and effects volume
  (0 to 1) and a mute for each. A change takes effect and is saved at once; Back closes the modal.
- Settings belong to the machine, not to a world: they are kept in `saves/trillek_settings.json` beside the Client and
  loaded when it starts. Online, they change only this Player's sound.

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
| Space (hold) | Jump, and again on each landing while held. Flying, rise instead |
| Ctrl (hold) | Sink while Flying |
| E | Use the aimed Part: Focus on a Keyboard, open or close a Door |
| B / Del / V | Toggle Build / Remove / Wire mode |
| Left click | Place, remove, or pick a Wire end, by mode |
| 1–7, wheel, Tab | Pick a Part on the hotbar, step through all Parts, turn the page |
| R / T | Spin the Part about the aimed face / pick the attaching Connection Point |
| `=` / `-` | Raise / lower a Root Part (Height Offset) |
| H | Hold the placement in Build mode, or release a Hold |
| Arrows, Page Up / Page Down | Nudge a held placement along the grid, from the Player's view |
| F | Flip which way the Part attaches, holding it if it isn't held: down, forward, right, up, back, left |
| Alt (hold) | Free the cursor to click the HUD |
| Escape | Cancel (a Wire end or a Hold), leave the mode, leave Focus, or open the Pause menu, in that order |

## Open

- [Input-to-action maps](../../.scratch/backlog/issues/19-input-to-action-maps.md): key rebinding.
- [ImGui console and debug windows](../../.scratch/backlog/issues/13-imgui-console-and-debug-windows.md)
