#pragma once

#include <flecs.h>

namespace trillek::building {

// Expects `client`'s world to hold every Structure the Server's world `server` holds and no other, each as the Server
// has it: the same Network Id, pose and Part list, and the Part children and static bodies the Client built from it,
// each an instance of the same Part prefab at the same place, and the same Wire list.
void ExpectStructuresMatch(const flecs::world& server, const flecs::world& client);

// How many Structures `world` holds.
[[nodiscard]] int CountStructures(const flecs::world& world);

} // namespace trillek::building
