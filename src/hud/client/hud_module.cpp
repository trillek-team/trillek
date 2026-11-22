#include "hud/client/hud_module.hpp"

#include <array>
#include <format>
#include <functional>
#include <string>

#include "building/client/build_mode_module.hpp"
#include "building/client/remove_mode_module.hpp"
#include "building/client/wire_mode_module.hpp"
#include "building/part.hpp"
#include "computers/focus.hpp"
#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/client/input_gate.hpp"

namespace trillek::hud {

namespace {

using building::BuildMode;
using building::RemoveMode;
using building::WireMode;
using engine::core::Rgba;
using engine::ui::Button;
using engine::ui::UIAnchor;

constexpr float kMargin = 16.0F;
constexpr float kPartButtonWidth = 132.0F;
constexpr float kButtonHeight = 40.0F;
constexpr float kButtonFontSize = 18.0F;
constexpr float kButtonGap = 6.0F;
constexpr float kToolButtonWidth = 136.0F;

constexpr Rgba kDim{.r = 28, .g = 30, .b = 36, .a = 200};
constexpr Rgba kDimHover{.r = 60, .g = 64, .b = 76, .a = 230};
constexpr Rgba kBuildLit{.r = 232, .g = 160, .b = 40, .a = 245};
constexpr Rgba kBuildLitHover{.r = 250, .g = 184, .b = 80, .a = 255};
constexpr Rgba kChosenSoft{.r = 120, .g = 90, .b = 40, .a = 225};
constexpr Rgba kChosenSoftHover{.r = 150, .g = 114, .b = 52, .a = 235};
constexpr Rgba kWireLit{.r = 70, .g = 190, .b = 120, .a = 245};
constexpr Rgba kRemoveLit{.r = 215, .g = 60, .b = 60, .a = 245};
constexpr Rgba kRemoveLitHover{.r = 240, .g = 96, .b = 96, .a = 255};
constexpr Rgba kWireLitHover{.r = 96, .g = 214, .b = 144, .a = 255};


constexpr float kModeFontSize = 34.0F;
constexpr float kSmallFontSize = 18.0F;
constexpr float kModeLabelWidth = 360.0F;
constexpr float kHintsWidth = 1100.0F;
constexpr float kTagWidth = 260.0F;
constexpr float kLabelHeight = 28.0F;

// What the buttons were last colored for, so UpdateHudColors recolors only on a change.
struct HudShown {
	bool known{false};
	std::uint32_t selected{0};
	bool build{false};
	bool wire{false};
	bool remove{false};
};

void Style(Button& button, const Rgba normal, const Rgba hover) {
	button.normal = normal;
	button.hover = hover;
}

// Parents `element` to `parent` as `name` and anchors it.
flecs::entity Anchor(
	const flecs::entity element,
	const flecs::entity parent,
	const char* name,
	const glm::vec2 anchor,
	const glm::vec2 offset
) {
	return element.child_of(parent).set_name(name).set<UIAnchor>({.anchor = anchor, .pivot = anchor, .offset = offset});
}

void CreateHotbar(const flecs::world& world, const flecs::entity root) {
	constexpr auto kCount = static_cast<float>(building::kPartTypes.size());
	const float width = kCount * kPartButtonWidth + (kCount - 1.0F) * kButtonGap + 2.0F * kButtonGap;
	const flecs::entity hotbar = engine::ui::CreateStack(
		world,
		{.x = 0.0F, .y = 0.0F, .w = width, .h = kButtonHeight + 2.0F * kButtonGap},
		{.direction = engine::ui::StackDirection::Horizontal, .spacing = kButtonGap, .padding = kButtonGap}
	);
	Anchor(hotbar, root, "Hotbar", {0.5F, 1.0F}, {0.0F, kMargin});

	for (std::uint32_t i = 0; i < building::kPartTypes.size(); ++i) {
		const flecs::entity button = engine::ui::CreateButton(
			world,
			{.x = 0.0F, .y = 0.0F, .w = kPartButtonWidth, .h = kButtonHeight},
			std::format("{} {}", i + 1, building::kPartTypes[i]),
			[i](const flecs::entity e) {
				building::SelectPart(e.world(), i);
			}
		);
		button.get_mut<Button>().font_size = kButtonFontSize;
		button.child_of(hotbar).set_name(std::format("Part_{}", building::kPartTypes[i]).c_str()).set<PartButton>({i});
	}
}

void CreateTools(const flecs::world& world, const flecs::entity root) {
	const float width = 3.0F * kToolButtonWidth + 4.0F * kButtonGap;
	const flecs::entity tools = engine::ui::CreateStack(
		world,
		{.x = 0.0F, .y = 0.0F, .w = width, .h = kButtonHeight + 2.0F * kButtonGap},
		{.direction = engine::ui::StackDirection::Horizontal, .spacing = kButtonGap, .padding = kButtonGap}
	);
	Anchor(tools, root, "Tools", {0.0F, 0.0F}, {kMargin, kMargin});

	const auto add = [&](const Tool tool, const char* name, const char* label, std::function<void(flecs::world)> act) {
		const flecs::entity button = engine::ui::CreateButton(
			world,
			{.x = 0.0F, .y = 0.0F, .w = kToolButtonWidth, .h = kButtonHeight},
			label,
			[act](const flecs::entity e) { act(e.world()); }
		);
		button.get_mut<Button>().font_size = kButtonFontSize;
		button.child_of(tools).set_name(name).set<ToolButton>({tool});
	};
	add(Tool::Build, "Tool_Build", "Build (B)", [](const flecs::world& world) {
		building::SetBuildMode(world, !world.get<BuildMode>().active);
	});
	add(Tool::Wire, "Tool_Wire", "Wire (V)", [](const flecs::world& world) {
		building::SetWireMode(world, !world.get<WireMode>().active);
	});
	add(Tool::Remove, "Tool_Remove", "Remove (Del)", [](const flecs::world& world) {
		building::SetRemoveMode(world, !world.get<RemoveMode>().active);
	});
}

void CreateLabels(const flecs::world& world, const flecs::entity root) {
	const auto add = [&](const char* name, const float width, const float height, const float fontSize, const glm::vec2 anchor,
						 const glm::vec2 offset) {
		Anchor(
			engine::ui::CreateLabel(world, {.x = 0.0F, .y = 0.0F, .w = width, .h = height}, "", fontSize),
			root,
			name,
			anchor,
			offset
		);
	};
	add("ModeLabel", kModeLabelWidth, 40.0F, kModeFontSize, {0.5F, 0.0F}, {0.0F, kMargin});
	add("WireState", kModeLabelWidth, kLabelHeight, kSmallFontSize, {0.5F, 0.0F}, {0.0F, kMargin + 44.0F});
	// One line above the hotbar, which is kMargin from the bottom and a button and its padding tall.
	add("Hints", kHintsWidth, kLabelHeight, kSmallFontSize, {0.5F, 1.0F},
		{0.0F, kMargin + kButtonHeight + 2.0F * kButtonGap + kButtonGap});
	add("CursorTag", kTagWidth, kLabelHeight, kSmallFontSize, {1.0F, 0.0F}, {kMargin, kMargin});
}

void SetText(const flecs::entity label, const std::string& text) {
	if (label.get<engine::ui::Label>().text != text) {
		label.get_mut<engine::ui::Label>().text = text;
	}
}

void UpdateHudText(const flecs::world& world) {
	const auto& build = world.get<BuildMode>();
	const auto& wire = world.get<WireMode>();
	const bool removing = world.get<RemoveMode>().active;
	const HudMode mode = removing ? HudMode::Remove
		: wire.active             ? HudMode::Wire
		: build.active            ? HudMode::Build
								  : HudMode::Walk;
	const auto& cursor = world.get<movement::CursorState>();
	const bool locked = world.get<engine::platform::PlatformRef>().ptr->IsCursorLocked();

	SetText(world.lookup("HudRoot::ModeLabel"), HudModeName(mode));
	SetText(world.lookup("HudRoot::WireState"), HudWireState(mode == HudMode::Wire, wire.first.has_value()));
	SetText(world.lookup("HudRoot::Hints"), HudHints(mode, build.selected == 0));
	SetText(world.lookup("HudRoot::CursorTag"), HudCursorTag(locked, cursor.altHeld));
}

void UpdateHudColors(const flecs::world& world) {
	const auto& build = world.get<BuildMode>();
	const auto& wire = world.get<WireMode>();
	const auto& remove = world.get<RemoveMode>();
	auto& shown = world.get_mut<HudShown>();
	if (shown.known && shown.selected == build.selected && shown.build == build.active && shown.wire == wire.active &&
		shown.remove == remove.active) {
		return;
	}
	shown = {.known = true, .selected = build.selected, .build = build.active, .wire = wire.active, .remove = remove.active};

	world.query<Button, const PartButton>().each([&](Button& button, const PartButton& part) {
		if (part.index != build.selected) {
			Style(button, kDim, kDimHover);
		}
		else if (build.active) {
			Style(button, kBuildLit, kBuildLitHover);
		}
		else {
			Style(button, kChosenSoft, kChosenSoftHover);
		}
	});
	world.query<Button, const ToolButton>().each([&](Button& button, const ToolButton& tool) {
		if (tool.tool == Tool::Build && build.active) {
			Style(button, kBuildLit, kBuildLitHover);
		}
		else if (tool.tool == Tool::Wire && wire.active) {
			Style(button, kWireLit, kWireLitHover);
		}
		else if (tool.tool == Tool::Remove && remove.active) {
			Style(button, kRemoveLit, kRemoveLitHover);
		}
		else {
			Style(button, kDim, kDimHover);
		}
	});
}

void StepPartWithWheel(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	const auto& mode = world.get<BuildMode>();
	const float wheel = world.get<engine::input::InputState>().mouse.scroll.y;
	if (!mode.active || wheel == 0.0F || avatar.has<computers::Focus>(flecs::Wildcard) ||
		movement::GameplayInputClosed(world) || world.get<movement::CursorState>().altHeld ||
		!world.get<engine::platform::PlatformRef>().ptr->IsCursorLocked()) {
		return;
	}
	const auto count = static_cast<std::uint32_t>(building::kPartTypes.size());
	// Wheel down is the next Part, up the one before.
	world.get_mut<BuildMode>().selected = (mode.selected + (wheel < 0.0F ? 1U : count - 1U)) % count;
}

void UpdateHudVisibility(const flecs::world& world) {
	const flecs::entity hangar = engine::scene::FindScene<hangar::HangarSceneTag>(world);
	const bool visible = hangar && hangar.has<engine::scene::Active>();
	world.query_builder<engine::ui::UIElement>().with<HudRoot>().build().each([visible](engine::ui::UIElement& element) {
		element.visible = visible;
	});
}

} // namespace

std::string HudModeName(const HudMode mode) {
	switch (mode) {
	case HudMode::Build: return "Build";
	case HudMode::Wire: return "Wire";
	case HudMode::Remove: return "Remove";
	case HudMode::Walk: break;
	}
	return "Walk";
}

std::string HudWireState(const bool wireMode, const bool firstPicked) {
	if (!wireMode) {
		return "";
	}
	return firstPicked ? "first end picked: aim at the second Part" : "aim at a Part to start a Wire";
}

std::string HudHints(const HudMode mode, const bool rootPart) {
	switch (mode) {
	case HudMode::Build:
		return std::string{"left click place  |  R spin  |  wheel or 1-7 pick  |  "} +
			(rootPart ? "= / - height" : "T attach");
	case HudMode::Wire: return "left click pick an end  |  Escape cancel";
	case HudMode::Remove: return "left click remove the aimed Part";
	case HudMode::Walk: break;
	}
	return "hold Alt to free the cursor  |  right click toggles mouselook";
}

std::string HudCursorTag(const bool locked, const bool altHeld) {
	if (altHeld) {
		return "CURSOR FREE (Alt)";
	}
	return locked ? "" : "cursor free (RMB)";
}

HudModule::HudModule(flecs::world& world) {
	world.import<building::BuildModeModule>();
	world.import<movement::InputGateModule>();
	world.import<engine::scene::SceneManagementModule>();
	world.module<HudModule>();

	world.component<PartButton>();
	world.component<ToolButton>();
	world.component<HudRoot>();
	world.component<HudShown>();
	world.set<HudShown>({});
	world.component<hangar::HangarSceneTag>();

	// No UIRect: the children anchor to the canvas, and its UIElement hides the whole HUD at once.
	const flecs::entity root = world.entity("::HudRoot").add<HudRoot>().set<engine::ui::UIElement>({});
	CreateHotbar(world, root);
	CreateTools(world, root);
	CreateLabels(world, root);

	world.system("UpdateHudText").kind(flecs::PostLoad).run([](flecs::iter& it) {
		while (it.next()) {
		}
		UpdateHudText(it.world());
	});

	world.system("UpdateHudColors").kind(flecs::PostLoad).write<HudShown>().run([](flecs::iter& it) {
		while (it.next()) {
		}
		UpdateHudColors(it.world());
	});

	world.system("UpdateHudVisibility").kind(flecs::PostLoad).run([](flecs::iter& it) {
		while (it.next()) {
		}
		UpdateHudVisibility(it.world());
	});

	// After UpdateBuildMode, which reads the keys, and the gate, which closes the mouse.
	world.system("StepPartWithWheel")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<computers::Focus>(flecs::Wildcard)
		.write<BuildMode>()
		.each([](flecs::iter& it, const size_t i) { StepPartWithWheel(it.entity(i)); })
		.add<engine::ecs::FrameSample>();
}

} // namespace trillek::hud
