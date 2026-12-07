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
	const flecs::world world = WorldOf(user.world());
	const flecs::entity structure = FindStructure(world, command.structure);
	if (!structure) {
		return std::unexpected(std::format("there is no Structure with Network Id {}", command.structure.value));
	}
	const flecs::entity part = FindPart(structure, command.anchor);
	if (!part) {
		return std::unexpected(std::format("{} has no Part at {}", structure.name().c_str(), PartName(command.anchor)));
	}
	if (!IsButton(part)) {
		return std::unexpected(std::format("{}/{} isn't a Button", structure.name().c_str(), part.name().c_str()));
	}
	const auto box = PartBoxOf(part);
	if (!box) {
		return std::unexpected(std::format("{}/{} has no box", structure.name().c_str(), part.name().c_str()));
	}
	return CheckRange(user, *box);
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
