#include "start_screen/client/start_scene.hpp"

#include <format>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "netcode/client/disconnected_overlay.hpp"
#include "netcode/server/server_flags.hpp"
#include "settings/client/settings.hpp"

namespace trillek::start_screen {

namespace {

using engine::core::Rgba;
using engine::ui::UIAnchor;

// The reason label's tag, so ShowStartScreenReason finds it.
struct StartScreenReason {};

// Under the Platform's asset directory.
constexpr const char* kLogoPath = "logo.jpg";

// The logo's own aspect (2000 x 450), drawn across the top of the canvas.
constexpr float kLogoWidth = 960.0F;
constexpr float kLogoHeight = 216.0F;
constexpr float kLogoTop = 8.0F;

constexpr float kFormWidth = 440.0F;
// Five buttons and the reason under them; the form ends 20 px above the canvas bottom, clear of the logo above it.
constexpr float kFormHeight = 474.0F;
constexpr float kFormBottom = 20.0F;
constexpr float kRowWidth = 360.0F;
constexpr float kCaptionHeight = 22.0F;
constexpr float kFieldHeight = 36.0F;
constexpr float kButtonHeight = 42.0F;
constexpr float kButtonStep = 50.0F;
constexpr float kFirstButton = 168.0F;
constexpr float kReasonHeight = 48.0F;

// The logo's space black behind everything, and its horizon's teal for the form's edge and the buttons.
constexpr Rgba kBackdropColor{.r = 1, .g = 1, .b = 2, .a = 255};
constexpr Rgba kFormColor{.r = 10, .g = 20, .b = 26, .a = 235};
constexpr Rgba kTealEdge{.r = 40, .g = 120, .b = 130, .a = 255};
constexpr Rgba kTealButton{.r = 24, .g = 96, .b = 108, .a = 255};
constexpr Rgba kTealHover{.r = 40, .g = 140, .b = 150, .a = 255};
constexpr Rgba kTealPressed{.r = 16, .g = 64, .b = 72, .a = 255};
constexpr Rgba kReasonColor{.r = 255, .g = 120, .b = 110, .a = 255};

// Parents `element` to `parent` as `name`, centered across it, `top` pixels below its top edge.
flecs::entity Place(const flecs::entity element, const flecs::entity parent, const char* name, const float top) {
	return element.child_of(parent).set_name(name).set<UIAnchor>({
		.anchor = {0.5F, 0.0F},
		.pivot = {0.5F, 0.0F},
		.offset = {0.0F, top},
	});
}

engine::core::Rect Row(const float height) { return {.x = 0.0F, .y = 0.0F, .w = kRowWidth, .h = height}; }

void AddCaption(
	const flecs::world& world,
	const flecs::entity form,
	const char* name,
	const char* text,
	const float top
) {
	const flecs::entity caption = engine::ui::CreateLabel(world, Row(kCaptionHeight), text, 18.0F);
	caption.get_mut<engine::ui::Label>().align = engine::ui::TextAlign::Left;
	Place(caption, form, name, top);
}

// A text field showing `text`, which writes each edit back through `store`, so StartScreenFields keeps it.
void AddField(
	const flecs::world& world,
	const flecs::entity form,
	const char* name,
	const std::string& text,
	const char* placeholder,
	std::string StartScreenFields::*store,
	const float top
) {
	const flecs::entity field = engine::ui::CreateTextInput(world, Row(kFieldHeight), placeholder);
	auto& input = field.get_mut<engine::ui::TextInput>();
	input.text = text;
	input.focus_border_color = kTealHover;
	input.on_change = [field, store](const std::string& edited) {
		field.world().get_mut<StartScreenFields>().*store = edited;
	};
	Place(field, form, name, top);
}

// The `index`th button down the form, in the logo's teal.
void AddButton(
	const flecs::world& world,
	const flecs::entity form,
	const char* name,
	const char* label,
	const int index,
	std::function<void(flecs::entity)> onClick
) {
	const flecs::entity button = engine::ui::CreateButton(world, Row(kButtonHeight), label, std::move(onClick));
	auto& style = button.get_mut<engine::ui::Button>();
	style.normal = kTealButton;
	style.hover = kTealHover;
	style.pressed_color = kTealPressed;
	style.border_color = kTealEdge;
	Place(button, form, name, kFirstButton + static_cast<float>(index) * kButtonStep);
}

// Asks SessionRunner for a Session in `mode`.
std::function<void(flecs::entity)> Request(const netcode::PlayMode mode) {
	return [mode](const flecs::entity e) { e.world().set<SessionRequested>({mode}); };
}

} // namespace

void StartScene::InitializePipeline(const flecs::world& world) {
	// A menu scene: every system but the Framework's gameplay-only ones.
	BuildPipelines(world, {.excluded_tag = world.id<engine::scene::GameScene>(), .pausable = false});
}

void StartScene::Load(flecs::world& world) {
	const auto& fields = world.get<StartScreenFields>();
	const auto& platform = *world.get<engine::platform::PlatformRef>().ptr;

	// A backdrop over the whole canvas, so the screen is the logo's black rather than the renderer's clear color.
	const float width = static_cast<float>(platform.Width());
	const float height = static_cast<float>(platform.Height());
	sceneRoot_ = engine::ui::CreatePanel(
					 world,
					 {.x = 0.0F, .y = 0.0F, .w = width, .h = height},
					 {.color = kBackdropColor, .border_thickness = 0.0F}
	)
					 .set_name("StartSceneRoot");

	logoPath_ = std::format("{}/{}", platform.AssetDirectory(), kLogoPath);
	logo_ = engine::assets::LoadTexture(world, logoPath_);
	Place(
		world.entity()
			.set<engine::ui::UIRect>({.rect = {.x = 0.0F, .y = 0.0F, .w = kLogoWidth, .h = kLogoHeight}})
			.set<engine::ui::Image>({.texture = logo_, .fit = engine::ui::FitMode::Fit}),
		sceneRoot_,
		"StartScreenLogo",
		kLogoTop
	);

	const flecs::entity form =
		engine::ui::CreatePanel(
			world,
			{.x = 0.0F, .y = 0.0F, .w = kFormWidth, .h = kFormHeight},
			{.color = kFormColor, .border_color = kTealEdge, .border_thickness = 2.0F, .roundness = 0.04F}
		)
			.child_of(sceneRoot_)
			.set_name("StartScreenForm")
			.set<UIAnchor>({.anchor = {0.5F, 1.0F}, .pivot = {0.5F, 1.0F}, .offset = {0.0F, kFormBottom}});

	AddCaption(world, form, "UsernameCaption", "Username (optional)", 16.0F);
	AddField(
		world, form, "UsernameField", fields.username, "assigned if left empty", &StartScreenFields::username, 40.0F
	);
	AddCaption(world, form, "AddressCaption", "Address to join", 88.0F);
	AddField(world, form, "AddressField", fields.address, "host:port", &StartScreenFields::address, 112.0F);

	AddButton(world, form, "PlayOfflineButton", "Play offline", 0, Request(netcode::PlayMode::Offline));
	AddButton(world, form, "HostButton", "Host", 1, Request(netcode::PlayMode::Hosting));
	AddButton(world, form, "JoinButton", "Join", 2, Request(netcode::PlayMode::Connecting));
	AddButton(world, form, "SettingsButton", "Settings", 3, [](const flecs::entity e) {
		settings::OpenSettings(e.world(), e.world().lookup("StartSceneRoot"));
	});
	AddButton(world, form, "QuitButton", "Quit", 4, [](const flecs::entity e) {
		e.world().add<netcode::QuitRequested>();
	});

	const flecs::entity reason = engine::ui::CreateLabel(world, Row(kReasonHeight), fields.reason, 18.0F);
	auto& label = reason.get_mut<engine::ui::Label>();
	label.wrap = true;
	label.color = kReasonColor;
	Place(reason.add<StartScreenReason>(), form, "StartScreenReason", kFirstButton + 5.0F * kButtonStep);
}

void StartScene::Unload(flecs::world& world) {
	if (sceneRoot_) {
		sceneRoot_.destruct();
		sceneRoot_ = flecs::entity{};
	}
	if (logo_ >= 0) {
		engine::assets::Release(world, engine::assets::AssetType::Texture, logoPath_);
		logo_ = -1;
	}
}

StartScreenModule::StartScreenModule(flecs::world& world) {
	world.module<StartScreenModule>();
	world.component<StartSceneTag>();
	world.component<StartScreenReason>();
	world.component<netcode::QuitRequested>();
	world.component<StartScreenFields>()
		.member<std::string>("username")
		.member<std::string>("address")
		.member<std::string>("reason");
	world.set<StartScreenFields>({.address = std::format("localhost:{}", netcode::kDefaultGamePort)});
	// Not reflected: PlayMode is a uint8_t enum, which Flecs would serialize as 4 bytes.
	world.component<SessionRequested>();

	world.system<engine::ui::Label>("ShowStartScreenReason")
		.with<StartScreenReason>()
		.each([](const flecs::entity e, engine::ui::Label& label) {
			label.text = e.world().get<StartScreenFields>().reason;
		});

	engine::scene::RegisterScene<StartSceneTag>(world, std::make_shared<StartScene>());
}

} // namespace trillek::start_screen
