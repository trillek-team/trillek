// The Server never draws, so its Part prefabs carry no mesh or texture: each Part spawned would otherwise try to load
// them, fail on the headless platform, and log a warning, thousands of times for a large Structure.

#include <gtest/gtest.h>

#include <string_view>

#include <flecs.h>

#include "building/part.hpp"
#include "engine/render/render_components.hpp"
#include "netcode/server/server.hpp"

namespace trillek::building {
namespace {

// Whether `prefab` or any prefab under it carries a mesh or a texture.
bool HasRenderAssets(const flecs::entity prefab) {
	if (prefab.has<engine::render::MeshPrimitive>() || prefab.has<engine::render::AlbedoMap>()) {
		return true;
	}
	bool found = false;
	prefab.children([&](const flecs::entity child) { found = found || HasRenderAssets(child); });
	return found;
}

TEST(PartRenderAssets, the_servers_part_prefabs_carry_no_mesh_or_texture) {
	netcode::Server server(TRILLEK_ASSET_DIR);
	for (const std::string_view type : kPartTypes) {
		const flecs::entity prefab = FindPartPrefab(server.World(), type);
		ASSERT_TRUE(prefab) << type;
		EXPECT_FALSE(HasRenderAssets(prefab)) << type;
	}
}

TEST(PartRenderAssets, a_child_prefab_is_still_there_without_its_mesh) {
	netcode::Server server(TRILLEK_ASSET_DIR);
	const flecs::entity prefab = FindPartPrefab(server.World(), "computer_small");
	ASSERT_TRUE(prefab);
	EXPECT_TRUE(prefab.lookup("body")) << "only the render components go, not the entities that held them";
}

} // namespace
} // namespace trillek::building
