#pragma once

#include <expected>
#include <string>
#include <string_view>

#include <flecs.h>

// Building as both worlds run it: Structures, Part types and placing. See structure.hpp, part.hpp and placing.hpp.
namespace trillek::building {

inline constexpr std::string_view kStructurePrefabPath = "prefabs/structure.json";

// Flecs module for both worlds: registers the Structure, Part type and Part state components, their level loaders, the
// state kinds (the Door's), the observers that build a Structure's Parts and apply their state, and the building
// Commands. Imports AvatarModule, whose Avatars placing must not
// overlap, and AimModule, whose Interaction Range limits it.
class BuildingModule {
public:
	explicit BuildingModule(flecs::world& world);
};

// Defines this world's `structure` prefab and its Part prefabs (DefinePartPrefabs). Call it once, after every Module
// the world uses is imported and outside any module constructor (see levels::DefinePrefab).
std::expected<void, std::string> DefineBuildingPrefabs(flecs::world& world);

} // namespace trillek::building
