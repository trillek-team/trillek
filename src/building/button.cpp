#include "building/button.hpp"

#include <format>

#include "building/part.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "computers/button.hpp"
#include "netcode/commands.hpp"

namespace trillek::building {

namespace {

bool IsButton(const flecs::entity part) {
	bool found = false;
	part.children([&found](const flecs::entity child) { found = found || child.has<computers::Button>(); });
	return found;
}

} // namespace

std::expected<void, std::string> CheckPressButton(const flecs::entity user, const PressButton& command) {
	return CheckPartInRange(
		user,
		command.structure,
		command.anchor,
		[](const flecs::entity structure, const flecs::entity part) -> std::expected<void, std::string> {
			if (!IsButton(part)) {
				return std::unexpected(std::format("{}/{} isn't a Button", structure.name().c_str(), part.name().c_str()));
			}
			return {};
		}
	);
}

std::optional<PressButton> ButtonUseFor(const flecs::entity aimedPart, const flecs::entity user) {
	const auto entry = EntryOf(aimedPart);
	if (!entry || !IsButton(aimedPart)) {
		return std::nullopt;
	}
	const auto* id = aimedPart.parent().try_get<netcode::NetworkId>();
	if (id == nullptr) {
		return std::nullopt;
	}
	const PressButton command{.structure = *id, .anchor = entry->anchor};
	return CheckPressButton(user, command).has_value() ? std::optional{command} : std::nullopt;
}

void RegisterButtons(flecs::world& world) {
	world.component<PressButton>().member("structure", &PressButton::structure).member("anchor", &PressButton::anchor);
	netcode::RegisterCommand<PressButton>(world, "press_button", netcode::CommandKind::Action);
}

} // namespace trillek::building
