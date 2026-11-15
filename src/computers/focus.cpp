#include "computers/focus.hpp"

#include <nlohmann/json.hpp>

#include "engine/engine.hpp"
#include "netcode/commands.hpp"

namespace trillek::computers {

float PlanarDistance(const glm::vec3 a, const glm::vec3 b) { return glm::length(glm::vec2{a.x - b.x, a.z - b.z}); }

bool WithinInteractionRange(const InteractionRange& range, const glm::vec3 avatar, const glm::vec3 keyboard) {
	return PlanarDistance(avatar, keyboard) <= range.radius;
}

void RegisterFocus(flecs::world& world) {
	world.component<Focus>().member("yawOffset", &Focus::yawOffset).add(flecs::Relationship).add(flecs::Exclusive);
	world.component<ServerFocus>()
		.member("keyboard", &ServerFocus::keyboard)
		.member("command", &ServerFocus::command);
	netcode::MarkReplicated<ServerFocus, netcode::Stream>(world);
	world.component<InteractionRange>().member("radius", &InteractionRange::radius);
	engine::level::RegisterComponentLoader(
		world,
		"interaction_range",
		[](const flecs::entity e, const nlohmann::json& j) {
			InteractionRange range{};
			range.radius = j.value("radius", range.radius);
			e.set<InteractionRange>(range);
		}
	);

	world.component<EnterFocus>().member("keyboard", &EnterFocus::keyboard);
	// A std::vector is opaque to Flecs: reflected as Flecs' own vector of Keystroke, read and written element by element.
	using Keystrokes = std::vector<Keystroke>;
	world.component<Keystrokes>().opaque([](flecs::world& w) {
		return flecs::opaque<Keystrokes, Keystroke>()
			.as_type(w.vector<Keystroke>())
			.serialize([](const flecs::serializer* s, const Keystrokes* data) {
				for (const Keystroke& keystroke : *data) {
					s->value(keystroke);
				}
				return 0;
			})
			.count([](const Keystrokes* data) { return data->size(); })
			.resize([](Keystrokes* data, const size_t size) { data->resize(size); })
			.ensure_element([](Keystrokes* data, const size_t element) {
				if (data->size() <= element) {
					data->resize(element + 1);
				}
				return &(*data)[element];
			});
	});
	world.component<Type>().member("keystrokes", &Type::keystrokes);
	netcode::RegisterCommand<EnterFocus>(world, "enter_focus", netcode::CommandKind::Action);
	netcode::RegisterCommand<LeaveFocus>(world, "leave_focus", netcode::CommandKind::Action);
	netcode::RegisterCommand<Type>(world, "type", netcode::CommandKind::Action);
}

} // namespace trillek::computers
