#pragma once

#include <expected>
#include <string>
#include <string_view>

#include <flecs.h>

namespace trillek::avatar {

// Tag on an Avatar: the in-world entity that represents one Player. The `avatar` prefab carries it (its definition's
// "avatar": {}), so every Avatar in either world has it.
struct Avatar {};

// The prefab every Avatar is an instance of. Each world defines its own from the same file, with the components its
// Modules load: the Server spawns one for a joining Player, and a Client builds its own when the spawn arrives.
inline constexpr std::string_view kAvatarPrefab = "avatar";
inline constexpr std::string_view kAvatarPrefabPath = "prefabs/avatar.json";

// Flecs module for both worlds: registers Avatar and its "avatar" level loader. Imports MovementModule, whose
// components an Avatar is made of, and LevelsModule, whose Spawn Points say where one appears.
class AvatarModule {
public:
	explicit AvatarModule(flecs::world& world);
};

// Defines this world's `avatar` prefab from kAvatarPrefabPath. Call it once, after every Module the world uses is
// imported and outside any module constructor (see levels::DefinePrefab).
std::expected<flecs::entity, std::string> DefineAvatarPrefab(flecs::world& world);

} // namespace trillek::avatar
