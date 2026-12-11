#include "computers/client/screen_texture_module.hpp"

#include "computers/screen.hpp"
#include "engine/engine.hpp"

namespace trillek::computers {

using engine::render::Albedo;

ScreenTextureModule::ScreenTextureModule(flecs::world& world) {
	world.module<ScreenTextureModule>();

	world.component<ScreenTexture>()
		.member("image", &ScreenTexture::image)
		.member("revision", &ScreenTexture::revision);

	world.system<const ScreenOutput>("SwapInScreenTextures")
		.with<Albedo>(flecs::Wildcard)
		.without<ScreenTexture>()
		.kind(flecs::PreStore)
		.each([](const flecs::entity screen, const ScreenOutput& output) {
			if (!output.driven) {
				return;
			}
			const flecs::entity image = engine::assets::CreateImage(
				screen.world(),
				static_cast<int>(kScreenWidth),
				static_cast<int>(kScreenHeight),
				RasterizeScreen(output)
			);
			image.add<engine::assets::OwnedBy>(screen);
			screen.add<Albedo>(image);
			screen.set<ScreenTexture>({.image = image, .revision = output.revision});
		});

	world.system<const ScreenOutput, ScreenTexture>("UpdateScreenTextures")
		.kind(flecs::PreStore)
		.each([](const flecs::iter& it, size_t, const ScreenOutput& output, ScreenTexture& texture) {
			if (output.revision == texture.revision) {
				return;
			}
			// Through the stage this system runs on, not the one the entity was kept from.
			engine::assets::UpdateImage(it.world().entity(texture.image), RasterizeScreen(output));
			texture.revision = output.revision;
		});
}

} // namespace trillek::computers
