#pragma once

#include <expected>
#include <string>
#include <string_view>

#include <flecs.h>

// What Trillek adds to the Framework's level loading: the rules a level must meet, and entities built from the same
// component data outside a level (prefabs, and additions to an entity that already exists).
namespace trillek::levels {

// Tag on the entity a level was loaded under. A level entity's place in the level, which names it on the wire, is its
// path from this root. One level is loaded at a time.
struct LevelRoot {};

// A Spawn Point: a place in a level where the Server puts a joining Player's new Avatar, at this entity's Transform.
// Level data's "spawn_point" ({}), on a top-level entity of the level.
struct SpawnPoint {};

// Flecs module for both worlds: registers the components above and the "spawn_point" level loader.
class LevelsModule {
public:
	explicit LevelsModule(flecs::world& world);
};

// Loads the level at `assetPath` (relative to the asset directory) under `root`, which it tags LevelRoot. A level
// that can't be read, or that has no Spawn Point, is an error naming the file; in the second case nothing of the
// level is left under `root`.
std::expected<void, std::string> LoadLevel(flecs::world& world, std::string_view assetPath, flecs::entity root);

// Defines a prefab named `name` at the world's root from the entity definition at `assetPath`: the same "components"
// object a level entity has, read by the level loaders this world registered. A key no Module in this world loads is
// skipped with a warning, as in a level, so each world builds its own version of the prefab from one file.
// Instantiate it with `world.entity().is_a(prefab)`. Call it after the Modules whose components it names are
// imported, and outside any module constructor so the prefab sits at the root.
std::expected<flecs::entity, std::string>
DefinePrefab(flecs::world& world, std::string_view name, std::string_view assetPath);

// Adds the entity definition at `assetPath` to `entity`, which already exists: its "components", and its "children"
// as new named child entities.
std::expected<void, std::string> ExtendEntity(flecs::world& world, flecs::entity entity, std::string_view assetPath);

} // namespace trillek::levels
