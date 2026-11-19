#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <type_traits>

#include <flecs.h>

#include "netcode/encoding.hpp"
#include "netcode/messages.hpp"

// The Command registry: the one list of what a Client may ask of the Server. Each Command type is a plain reflected
// struct, declared with its feature and registered by name in that feature's Module for both worlds; the Server
// gives it a handler in a Server Module. Commands travel through the encoding seam, stamped with the Client Tick
// they belong to.
namespace trillek::netcode {

// How a Command travels and when the Server applies it.
enum class CommandKind : std::uint8_t {
	// One per Client Tick, sent redundantly on the unreliable lane. The Server's queue applies one per Tick.
	Input,
	// A discrete event, exactly once and in order on the reliable lane. The Server applies it just before the Input
	// Command with the same number, or at the start of the next Tick if that one is already applied.
	Action,
};

// Configuration both worlds read.
struct CommandConfig {
	// How many of the newest unacknowledged Input Commands each Frame's message carries.
	std::uint32_t redundancy{4};
	// How many Input Commands the Server's queue holds for a Player before it drops the oldest.
	std::uint32_t queueCapacity{4};
};

// What the Server does with a Command, stamped with Client Tick `tick`, for the Player whose Avatar is `avatar`. The
// value is undecoded until the handler is set, so an error means it didn't decode.
using CommandHandler = std::function<
	std::expected<void, std::string>(flecs::entity avatar, std::uint64_t tick, const std::string& value)>;

struct CommandType {
	flecs::id_t type{0};
	CommandKind kind{CommandKind::Action};
	// Empty in a Client's world, and in a Server's until a Server Module handles it.
	CommandHandler handler;
};

// World singleton, set by NetcodeModule: every registered Command type by its name on the wire.
struct CommandRegistry {
	std::map<std::string, CommandType, std::less<>> byName;
};

// The Command type `name` names, or null.
[[nodiscard]] const CommandType* FindCommand(const flecs::world& world, std::string_view name);

// Applies `command` for the Player whose Avatar is `avatar`. An error for a Command that isn't registered, has no
// handler or doesn't decode; the caller logs it and goes on.
std::expected<void, std::string> DispatchCommand(flecs::entity avatar, const StampedCommand& command);

// Registers `Command`, already reflected unless it is an empty struct, as the Command named `name`. Call it in a
// Module constructor for both worlds, after importing NetcodeModule.
template<typename Command>
void RegisterCommand(flecs::world& world, std::string name, const CommandKind kind) {
	world.get_mut<CommandRegistry>().byName[std::move(name)] = {
		.type = world.component<Command>().id(),
		.kind = kind,
		.handler = {},
	};
}

// The name `Command` is registered under. It must be registered.
template<typename Command>
[[nodiscard]] const std::string& CommandName(const flecs::world& world) {
	const flecs::id_t type = world.component<Command>().id();
	for (const auto& [name, entry] : world.get<CommandRegistry>().byName) {
		if (entry.type == type) {
			return name;
		}
	}
	static const std::string none;
	return none;
}

// Gives the registered `Command` its handler, called as `handler(avatar, command)` or, for one that needs the Client
// Tick the Command was stamped with, `handler(avatar, tick, command)`. Call it in a Server Module constructor.
template<typename Command, typename Handler>
void HandleCommand(flecs::world& world, Handler handler) {
	constexpr bool kTakesTick = std::is_invocable_v<Handler&, flecs::entity, std::uint64_t, const Command&>;
	static_assert(kTakesTick || std::is_invocable_v<Handler&, flecs::entity, const Command&>);
	auto& registry = world.get_mut<CommandRegistry>();
	const auto entry = registry.byName.find(CommandName<Command>(world));
	if (entry == registry.byName.end()) {
		return;
	}
	const flecs::id_t type = entry->second.type;
	entry->second.handler = [type, handler = std::move(handler)](
		const flecs::entity avatar, const std::uint64_t tick, const std::string& value
	) mutable -> std::expected<void, std::string> {
		Command command{};
		if constexpr (std::is_empty_v<Command>) {
			// An empty Command has nothing to decode.
			static_cast<void>(type);
			static_cast<void>(value);
		}
		else if (auto decoded = DecodeValue(avatar.world(), type, &command, value); !decoded) {
			return decoded;
		}
		if constexpr (kTakesTick) {
			handler(avatar, tick, command);
		}
		else {
			static_cast<void>(tick);
			handler(avatar, command);
		}
		return {};
	};
}

// `command` stamped with Client Tick `tick`, encoded for the wire.
template<typename Command>
[[nodiscard]] StampedCommand Stamp(const flecs::world& world, const std::uint64_t tick, const Command& command) {
	std::string value = "{}";
	if constexpr (!std::is_empty_v<Command>) {
		value = EncodeValue(world, world.component<Command>().id(), &command);
	}
	return {.tick = tick, .command = CommandName<Command>(world), .value = std::move(value)};
}

// The session's Action Commands. Only an Offline Client sends them: Pause as it stops its own fixed step and Resume as
// it restarts it, and the Integrated Server pauses and resumes with it. Online, the pause menu pauses only the Player's
// own input (ADR 0010).
struct Pause {};
struct Resume {};

} // namespace trillek::netcode
