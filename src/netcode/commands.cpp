#include "netcode/commands.hpp"

#include <format>

namespace trillek::netcode {

const CommandType* FindCommand(const flecs::world& world, const std::string_view name) {
	const auto& byName = world.get<CommandRegistry>().byName;
	const auto found = byName.find(name);
	return found == byName.end() ? nullptr : &found->second;
}

std::expected<void, std::string> DispatchCommand(const flecs::entity avatar, const StampedCommand& command) {
	const CommandType* type = FindCommand(avatar.world(), command.command);
	if (type == nullptr) {
		return std::unexpected(std::format("'{}' isn't a Command", command.command));
	}
	if (!type->handler) {
		return std::unexpected(std::format("nothing handles the Command '{}'", command.command));
	}
	return type->handler(avatar, command.tick, command.value);
}

} // namespace trillek::netcode
