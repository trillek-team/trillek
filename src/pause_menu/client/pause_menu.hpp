#pragma once

#include <flecs.h>

namespace trillek::pause_menu {

// On the Pause menu's root, the Modal: whether the cursor was locked when the menu opened, so Resume gives back only
// what opening took.
struct PauseMenu {
	bool relockCursor{false};
};

// Client Module for the Pause menu. While a Session runs (netcode::SessionPlayMode) and isn't lost
// (netcode::ConnectionLost), Escape opens it and, while it is open, resumes. Its TogglePauseMenu system is a
// FrameSample system in PostLoad, after Focus, Wire mode, Remove mode and Build mode, so it sees only an Escape none of
// them took: Escape cancels a picked Wire end, then leaves a mode, and only then opens the menu.
//
// The menu is a Framework Modal centered on the canvas, so the Framework's click capture keeps its clicks from
// Build, Wire and Remove mode and the HUD behind it. It holds Resume, Settings, Start screen and Quit Offline and
// Hosting, and Resume, Settings, Disconnect and Quit Connecting; Hosting, a line under the buttons says leaving (Start screen or Quit)
// disconnects every guest.
// - Opening frees the cursor. Offline it adds scene::Paused, which stops the Client's fixed step, and the connection
//   sends Pause so the Integrated Server stops with it. Hosting and Connecting it adds only movement::MenuOpen: the
//   world keeps ticking and the Input gate zeroes the Player's input (ADR 0010).
// - Resume (the button or Escape) takes the menu down, removes what opening added, and relocks the cursor only if it
//   was locked when the menu opened.
// - Disconnect (Connecting) and Start screen (Offline, Hosting) both ask for the Start screen
//   (netcode::StartScreenRequested), as the Disconnected overlay's button does; ending the Session saves an
//   Integrated Server.
// - Settings opens the settings modal over the menu (settings::OpenSettings); it goes with the menu.
// - Quit adds netcode::QuitRequested; the Client's main ends its Session, saving an Integrated Server, before it exits.
// The menu goes, without relocking the cursor, once the Session ends or is lost.
//
// None of its systems carries Pausable, so the menu works under scene::Paused.
class PauseMenuModule {
public:
	explicit PauseMenuModule(flecs::world& world);
};

} // namespace trillek::pause_menu
