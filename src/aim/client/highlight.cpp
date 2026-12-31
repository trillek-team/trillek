#include "aim/client/highlight.hpp"

#include <algorithm>

namespace trillek::aim {

namespace {

using engine::render::Material;

// Matches the entry for `entity` in Highlights.
auto EntryFor(const flecs::entity entity) {
	return [entity](const std::pair<flecs::entity, engine::core::Rgba>& entry) { return entry.first == entity; };
}

// Puts back what `entity` showed before its tint: its own color, or the Material it inherits from its prefab.
void Restore(const flecs::entity entity) {
	const Highlighted& highlighted = entity.get<Highlighted>();
	if (!highlighted.ownedMaterial) {
		entity.remove<Material>();
	}
	else if (auto* material = entity.try_get_mut<Material>()) {
		material->color = highlighted.original;
	}
	entity.remove<Highlighted>();
}

void Tint(const flecs::entity entity, const engine::core::Rgba color) {
	const auto* material = entity.is_alive() ? entity.try_get<Material>() : nullptr;
	if (material == nullptr) {
		return;
	}
	if (!entity.has<Highlighted>()) {
		entity.set<Highlighted>({.original = material->color, .ownedMaterial = entity.owns<Material>()});
	}
	// Through set, so an instance of a prefab gets a Material of its own rather than tinting the prefab's.
	Material tinted = *material;
	tinted.color = color;
	entity.set<Material>(tinted);
}

} // namespace

void Highlight(const flecs::world& world, const flecs::entity entity, const engine::core::Rgba color) {
	auto& entries = world.get_mut<Highlights>().entries;
	std::erase_if(entries, EntryFor(entity));
	entries.emplace_back(entity, color);
}

void RegisterHighlights(flecs::world& world) {
	world.component<Highlights>();
	world.set<Highlights>({});
	world.component<Highlighted>();

	const auto tinted = world.query_builder<>().with<Highlighted>().build();
	world.system("ApplyHighlights")
		.kind(flecs::PreStore)
		.write<Highlights>()
		.write<Highlighted>()
		.write<Material>()
		.run([tinted](flecs::iter& it) {
			// A task with no terms: its iterator only has to be drained. Its sets and removes are deferred to the
			// system's end, so restoring and tinting below never changes a table the query is walking.
			while (it.next()) {
			}
			const flecs::world world = it.stage();
			auto& entries = world.get_mut<Highlights>().entries;
			std::vector<flecs::entity> dropped;
			tinted.iter(world).each([&](const flecs::entity entity) {
				if (std::ranges::none_of(entries, EntryFor(entity))) {
					dropped.push_back(entity);
				}
			});
			for (const flecs::entity entity : dropped) {
				Restore(entity);
			}
			for (const auto& [entity, color] : entries) {
				Tint(world.entity(entity), color);
			}
			entries.clear();
		});
}

} // namespace trillek::aim
