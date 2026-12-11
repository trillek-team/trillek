#include "settings/client/settings.hpp"

#include <string>

#include "engine/engine.hpp"
#include "engine/settings/settings_modal.hpp"

namespace trillek::settings {

flecs::entity OpenSettings(const flecs::world& world, const flecs::entity parent) {
	flecs::entity modal = parent.lookup(std::string(kSettingsModalName).c_str());
	if (!modal) {
		const auto& canvas = world.get<engine::window::Canvas>();
		modal = engine::settings::BuildSettingsModal(
			world,
			parent,
			static_cast<float>(canvas.width),
			static_cast<float>(canvas.height)
		);
	}
	// Through set: a click runs inside a system, where a modal just built doesn't have its Modal yet (the commands that
	// add it wait for the merge), and BuildSettingsModal gives it the defaults.
	const auto* current = modal.try_get<engine::ui::Modal>();
	engine::ui::Modal state = current != nullptr ? *current : engine::ui::Modal{};
	state.open = true;
	modal.set<engine::ui::Modal>(state);
	return modal;
}

} // namespace trillek::settings
