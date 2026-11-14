#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include <flecs.h>
#include <gtest/gtest.h>

#include "engine/engine.hpp"
#include "levels/level.hpp"

namespace trillek::levels {
namespace {

// A headless world whose asset directory is a fresh temporary one, so a test writes the level it loads.
class LevelLoading : public testing::Test {
protected:
	LevelLoading() :
			assets(std::filesystem::temp_directory_path() / "trillek_level_test"),
			context(MakeContext(assets)),
			world(*context->GetWorld()) {
		world.import<LevelsModule>();
	}

	~LevelLoading() override { std::filesystem::remove_all(assets); }

	void WriteAsset(const std::string& path, const std::string& text) const {
		std::filesystem::create_directories((assets / path).parent_path());
		std::ofstream(assets / path) << text;
	}

	static int CountChildren(const flecs::entity parent) {
		int count = 0;
		parent.children([&](flecs::entity) { ++count; });
		return count;
	}

	std::filesystem::path assets;
	std::unique_ptr<engine::EngineContext> context;
	flecs::world& world;

private:
	static std::unique_ptr<engine::EngineContext> MakeContext(const std::filesystem::path& assets) {
		std::filesystem::remove_all(assets);
		std::filesystem::create_directories(assets);
		return std::make_unique<engine::EngineContext>(
			std::make_unique<engine::platform::HeadlessPlatform>(assets.generic_string())
		);
	}
};

TEST_F(LevelLoading, a_level_with_a_spawn_point_loads_under_its_root) {
	WriteAsset(
		"levels/yard.level.json",
		R"({"entities": [
			{"name": "crate", "components": {"transform": {}}},
			{"name": "start", "components": {"transform": {"position": [1, 0, 2]}, "spawn_point": {}}}
		]})"
	);
	const flecs::entity root = world.entity("YardRoot");

	const auto loaded = LoadLevel(world, "levels/yard.level.json", root);

	ASSERT_TRUE(loaded.has_value()) << loaded.error();
	EXPECT_TRUE(root.has<LevelRoot>());
	EXPECT_EQ(CountChildren(root), 2);
	EXPECT_TRUE(root.lookup("start").has<SpawnPoint>());
}

TEST_F(LevelLoading, a_level_with_no_spawn_point_fails_to_load_with_an_error_naming_the_file) {
	WriteAsset(
		"levels/nowhere.level.json",
		R"({"entities": [{"name": "crate", "components": {"transform": {}}}]})"
	);
	const flecs::entity root = world.entity("NowhereRoot");

	const auto loaded = LoadLevel(world, "levels/nowhere.level.json", root);

	ASSERT_FALSE(loaded.has_value());
	EXPECT_NE(loaded.error().find("levels/nowhere.level.json"), std::string::npos) << loaded.error();
	EXPECT_NE(loaded.error().find("no Spawn Point"), std::string::npos) << loaded.error();
	EXPECT_EQ(CountChildren(root), 0) << "nothing of the level is left behind";
}

TEST_F(LevelLoading, a_level_file_that_is_missing_fails_to_load) {
	const auto loaded = LoadLevel(world, "levels/missing.level.json", world.entity("MissingRoot"));

	ASSERT_FALSE(loaded.has_value());
	EXPECT_NE(loaded.error().find("levels/missing.level.json"), std::string::npos) << loaded.error();
}

TEST_F(LevelLoading, a_prefab_is_defined_from_an_entity_definition_and_instances_copy_it) {
	WriteAsset(
		"prefabs/marker.json",
		R"({"components": {"transform": {"position": [1, 2, 3]}, "spawn_point": {}, "warp_drive": {}}})"
	);

	const auto prefab = DefinePrefab(world, "marker", "prefabs/marker.json");

	ASSERT_TRUE(prefab.has_value()) << prefab.error();
	EXPECT_TRUE(prefab->has(flecs::Prefab));
	EXPECT_EQ(world.lookup("marker"), *prefab);
	const flecs::entity instance = world.entity().is_a(*prefab);
	EXPECT_TRUE(instance.has<SpawnPoint>());
	EXPECT_EQ(instance.get<engine::spatial::Transform>().position, (glm::vec3{1.0F, 2.0F, 3.0F}));
}

TEST_F(LevelLoading, an_entity_is_extended_with_a_definitions_components_and_children) {
	WriteAsset(
		"prefabs/extras.json",
		R"({"components": {"spawn_point": {}},
			"children": [{"name": "lamp", "components": {"transform": {"position": [0, 2, 0]}}}]})"
	);
	const flecs::entity entity = world.entity();

	const auto extended = ExtendEntity(world, entity, "prefabs/extras.json");

	ASSERT_TRUE(extended.has_value()) << extended.error();
	EXPECT_TRUE(entity.has<SpawnPoint>());
	const flecs::entity lamp = entity.lookup("lamp");
	ASSERT_TRUE(lamp);
	EXPECT_EQ(lamp.get<engine::spatial::Transform>().position.y, 2.0F);
}

} // namespace
} // namespace trillek::levels
