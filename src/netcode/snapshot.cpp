#include "netcode/snapshot.hpp"

#include <algorithm>

#include "netcode/encoding.hpp"

namespace trillek::netcode {

namespace {

const ComponentState* FindComponent(const std::vector<ComponentState>& components, const std::string& name) {
	const auto found = std::ranges::find(components, name, &ComponentState::component);
	return found == components.end() ? nullptr : &*found;
}

} // namespace

std::vector<ComponentState> CaptureEntity(
	const flecs::world& world, const flecs::entity entity, const std::vector<ReplicatedComponent>& components
) {
	std::vector<ComponentState> states;
	for (const auto& [component, name] : components) {
		if (const void* value = entity.try_get(component)) {
			states.push_back({.component = name, .value = EncodeValue(world, component, value)});
		}
	}
	return states;
}

std::vector<EntityState> ComputeDelta(const EntityStates& current, const EntityStates& baseline) {
	std::vector<EntityState> delta;
	for (const auto& [id, components] : current) {
		const auto before = baseline.find(id);
		EntityState entry{.id = id, .components = {}, .removed = {}, .destroyed = false};
		for (const auto& state : components) {
			const ComponentState* old = before == baseline.end() ? nullptr : FindComponent(before->second, state.component);
			if (old == nullptr || old->value != state.value) {
				entry.components.push_back(state);
			}
		}
		if (before != baseline.end()) {
			for (const auto& old : before->second) {
				if (FindComponent(components, old.component) == nullptr) {
					entry.removed.push_back(old.component);
				}
			}
		}
		if (!entry.components.empty() || !entry.removed.empty()) {
			delta.push_back(std::move(entry));
		}
	}
	for (const auto& [id, components] : baseline) {
		if (!current.contains(id)) {
			delta.push_back({.id = id, .components = {}, .removed = {}, .destroyed = true});
		}
	}
	return delta;
}

EntityStates ApplyDelta(EntityStates baseline, const std::vector<EntityState>& delta) {
	for (const auto& entry : delta) {
		if (entry.destroyed) {
			baseline.erase(entry.id);
			continue;
		}
		auto& components = baseline[entry.id];
		std::erase_if(components, [&](const ComponentState& state) {
			return std::ranges::contains(entry.removed, state.component)
				|| FindComponent(entry.components, state.component) != nullptr;
		});
		components.insert(components.end(), entry.components.begin(), entry.components.end());
		std::ranges::sort(components, {}, &ComponentState::component);
	}
	return baseline;
}

} // namespace trillek::netcode
