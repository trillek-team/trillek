#include "levels/level.hpp"

#include <format>
#include <vector>

#include <nlohmann/json.hpp>

#include "engine/engine.hpp"

namespace trillek::levels {

namespace {

using json = nlohmann::json;

constexpr const char* kPlaceholderCamera = "PlaceholderCamera";

bool IsUnder(flecs::entity entity, const flecs::entity root) {
	while (entity) {
		if (entity == root) {
			return true;
		}
		entity = entity.parent();
	}
	return false;
}

bool HasSpawnPoint(const flecs::world& world, const flecs::entity root) {
	bool found = false;
	world.query_builder().with<SpawnPoint>().build().each([&](const flecs::entity entity) {
		found = found || IsUnder(entity, root);
	});
	return found;
}

void DestroyChildren(const flecs::entity root) {
	std::vector<flecs::entity> children;
	root.children([&](const flecs::entity child) { children.push_back(child); });
	for (const flecs::entity child : children) {
		child.destruct();
	}
}

// Applies `definition`'s "components" to `entity` through the level loaders, then builds its "children" under it.
void ApplyDefinition(const flecs::world& world, const flecs::entity entity, const json& definition) {
	const auto& loaders = world.get<engine::level::LevelRegistry>().loaders;
	if (definition.contains("components")) {
		for (const auto& [key, value] : definition.at("components").items()) {
			const auto loader = loaders.find(key);
			if (loader == loaders.end()) {
				engine::ecs::WorldLog(world).warn("[Levels] Unknown component '{}' in an entity definition", key);
				continue;
			}
			try {
				loader->second(entity, value);
			}
			catch (const json::exception& error) {
				engine::ecs::WorldLog(world).warn("[Levels] Skipping component '{}': {}", key, error.what());
			}
		}
	}
	if (!definition.contains("children")) {
		return;
	}
	for (const auto& child : definition.at("children")) {
		// Created, parented, then named, so the name is scoped under the parent (as the Framework's loader does).
		const flecs::entity built = world.entity().child_of(entity);
		if (child.contains("name")) {
			built.set_name(child.at("name").get<std::string>().c_str());
		}
		ApplyDefinition(world, built, child);
	}
}

std::expected<json, std::string> ReadDefinition(const flecs::world& world, const std::string_view assetPath) {
	if (!world.has<engine::level::LevelRegistry>()) {
		return std::unexpected(std::format("'{}' can't be loaded: the world has no level loaders", assetPath));
	}
	auto definition = engine::core::LoadJsonFile(engine::assets::ResolveAsset(world, assetPath), "Levels");
	if (!definition || !definition->is_object()) {
		return std::unexpected(std::format("Entity definition '{}' can't be read", assetPath));
	}
	return std::move(*definition);
}

} // namespace

LevelsModule::LevelsModule(flecs::world& world) {
	world.module<LevelsModule>();

	world.component<LevelRoot>();
	world.component<SpawnPoint>();
	// A no-op in a world without the Framework's LevelModule.
	engine::level::RegisterTag<SpawnPoint>(world, "spawn_point");
}

std::expected<void, std::string>
LoadLevel(flecs::world& world, const std::string_view assetPath, const flecs::entity root) {
	root.add<LevelRoot>();
	if (engine::level::LoadLevel(world, engine::assets::ResolveAsset(world, assetPath), root) < 0) {
		return std::unexpected(std::format("Level '{}' can't be read", assetPath));
	}
	if (!HasSpawnPoint(world, root)) {
		DestroyChildren(root);
		return std::unexpected(
			std::format(
				"Level '{}' has no Spawn Point: give at least one entity a \"spawn_point\" component, "
				"or Players have nowhere to appear",
				assetPath
			)
		);
	}
	return {};
}

std::expected<flecs::entity, std::string>
DefinePrefab(flecs::world& world, const std::string_view name, const std::string_view assetPath) {
	const auto definition = ReadDefinition(world, assetPath);
	if (!definition) {
		return std::unexpected(definition.error());
	}
	// A prefab before any component lands on it, so no observer takes it for a live entity (a physics body, say).
	const flecs::entity prefab = world.prefab(std::string(name).c_str());
	ApplyDefinition(world, prefab, *definition);
	return prefab;
}

std::expected<void, std::string>
ExtendEntity(flecs::world& world, const flecs::entity entity, const std::string_view assetPath) {
	const auto definition = ReadDefinition(world, assetPath);
	if (!definition) {
		return std::unexpected(definition.error());
	}
	ApplyDefinition(world, entity, *definition);
	return {};
}

void AddPlaceholderCamera(flecs::world& world) {
	if (!world.lookup(kPlaceholderCamera)) {
		world.entity(kPlaceholderCamera).set<engine::spatial::Transform>({}).set<engine::render::Camera>({});
	}
}

void RemovePlaceholderCamera(flecs::world& world) {
	if (const flecs::entity camera = world.lookup(kPlaceholderCamera)) {
		camera.destruct();
	}
}

} // namespace trillek::levels
