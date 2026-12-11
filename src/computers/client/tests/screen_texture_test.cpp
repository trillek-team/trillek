#include <gtest/gtest.h>

#include <flecs.h>

#include "computers/client/screen_texture_module.hpp"
#include "computers/computer_module.hpp"
#include "computers/screen.hpp"
#include "engine/engine.hpp"

using engine::assets::ImageData;
using engine::render::Albedo;
using trillek::computers::kScreenHeight;
using trillek::computers::kScreenWidth;
using trillek::computers::RasterizeScreen;
using trillek::computers::ScreenOutput;

namespace {

// A headless Framework world with a Screen on its placeholder albedo, as a Part prefab authors one.
struct ScreenTextures : testing::Test {
	engine::EngineContext context;
	flecs::world& world = *context.GetWorld();
	flecs::entity placeholder;
	flecs::entity screen;

	ScreenTextures() {
		world.import<trillek::computers::ComputerModule>();
		world.import<trillek::computers::ScreenTextureModule>();
		placeholder = engine::assets::CreateImage(world, 1, 1, {0, 0, 0, 255});
		screen = world.entity().set<ScreenOutput>({}).add<Albedo>(placeholder);
		Frame();
	}

	void Frame() { engine::fixed_step::RunFrame(world, 1.0F / 60.0F); }

	// Drives the Screen with a new revision of its output, as a Snapshot from the Server does.
	void Drive() {
		auto& output = screen.get_mut<ScreenOutput>();
		output.driven = true;
		++output.revision;
		Frame();
	}
};

} // namespace

TEST_F(ScreenTextures, a_screen_keeps_its_placeholder_until_its_computer_drives_it) {
	EXPECT_EQ(screen.target<Albedo>(), placeholder);

	Drive();

	const flecs::entity image = screen.target<Albedo>();
	ASSERT_NE(image, placeholder);
	const auto& pixels = image.get<ImageData>();
	EXPECT_EQ(pixels.width, static_cast<int>(kScreenWidth));
	EXPECT_EQ(pixels.height, static_cast<int>(kScreenHeight));
	EXPECT_EQ(pixels.rgba, RasterizeScreen(screen.get<ScreenOutput>()));
}

TEST_F(ScreenTextures, new_output_updates_the_same_image_and_unchanged_output_leaves_it) {
	Drive();
	const flecs::entity image = screen.target<Albedo>();
	const auto version = image.get<ImageData>().version;

	Frame();
	EXPECT_EQ(image.get<ImageData>().version, version);

	Drive();
	EXPECT_EQ(screen.target<Albedo>(), image);
	EXPECT_EQ(image.get<ImageData>().version, version + 1);
}

TEST_F(ScreenTextures, the_image_goes_with_its_screen) {
	Drive();
	const flecs::entity image = screen.target<Albedo>();

	screen.destruct();

	EXPECT_FALSE(image.is_alive());
}
