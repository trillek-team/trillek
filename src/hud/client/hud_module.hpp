#pragma once

#include <cstdint>
#include <string>

#include <flecs.h>

namespace trillek::hud {

// Tags a hotbar button: the slot it holds (from 0, a key's number less one) and the Part type in that slot on the current
// page, `index` in building::kPartTypes. The HUD retargets `index` when the page turns; past the types shipped, the slot
// is empty and the button hidden.
struct PartButton {
	std::uint32_t index{0};
	std::uint32_t slot{0};
};

// Tags the page indicator, a button by the hotbar that turns its page.
struct PageButton {};

// The tool buttons, top left: Build, Wire and Remove, each a mode.
enum class Tool : std::uint8_t { Build, Wire, Remove };

// Tags a tool button.
struct ToolButton {
	Tool tool{Tool::Build};
};

// Tags the root of the HUD's UI tree, whose UIElement hides the whole HUD.
struct HudRoot {};

// The mode the HUD names: Remove wins over Wire, Wire over Build, and Walk is none of them.
enum class HudMode : std::uint8_t { Walk, Build, Wire, Remove };

// The HUD's text, as pure functions of the state it reads.
[[nodiscard]] std::string HudModeName(HudMode mode);
// Empty outside Wire mode.
[[nodiscard]] std::string HudWireState(bool wireMode, bool firstPicked);
// `rootPart`: the Root Part is selected, which has height where the others have attach. `held`: a Hold is active, so
// the keys to Nudge and release it show in place of the key to hold.
[[nodiscard]] std::string HudHints(HudMode mode, bool rootPart, bool held);
// Empty while the cursor is locked.
[[nodiscard]] std::string HudCursorTag(bool locked, bool altHeld);

// Client Module for the HUD, layout A (the hotbar). Every element is anchored (UIAnchor) on the canvas, so it sits in
// the same place at any window size:
// - A button per hotbar slot (seven) in a Stack along the bottom center, showing the current page of kPartTypes: each
//   labeled with its key and its type, and hidden when the slot is empty. The page is the selected Part type's
//   (building::HotbarPageOf), so a Tab, a wheel step or a click that moves the selection turns it.
// - A page indicator ("1/2") at the bottom right, a button that turns the page (building::TurnHotbarPage).
//   The hotbar and the indicator show only in Build mode (SyncHotbar hides them, and a hidden button takes no click).
// - Build, Wire and Remove buttons in a row top left, labeled with their keys.
// The HUD hangs from the hangar scene's root, so it exists only while the hangar is loaded: nothing of it is left on
// the Start screen.
//
// Clicks write through the same paths as the keys (building::SelectPart, SetBuildMode, SetWireMode, SetRemoveMode), so
// the two never disagree. Choosing a Part (SelectPart) enters Build mode; each tool button toggles its mode and leaves the others.
// The Framework's click capture keeps a click on a button from reaching Build, Wire or Remove mode.
//
// Its UpdateHudColors system (in PostLoad) recolors the buttons when BuildMode, WireMode or RemoveMode changes, not
// every Frame: the selected Part is orange, dimmer while Build mode is off, the Wire button is green while Wire mode is
// on and the Remove button red while Remove mode is.
// Its StepPartWithWheel system (a FrameSample system in PostLoad) steps the selected Part type with the wheel, wrapping,
// only in Build mode with the cursor locked and Alt not held.
// Its UpdateHudText system (PostLoad) keeps four anchored labels current: the mode top center, the Wire state below it,
// the hints above the hotbar and the cursor tag top right.
// Its EnsureHud system builds the HUD under the hangar scene's root as soon as that exists.
class HudModule {
public:
	explicit HudModule(flecs::world& world);
};

} // namespace trillek::hud
