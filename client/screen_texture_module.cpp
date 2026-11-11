#include "client/screen_texture_module.hpp"

#include <vector>

#include <spdlog/spdlog.h>

#include "engine/engine.hpp"
#include "shared/screen.hpp"

namespace trillek::client {

namespace {

using engine::platform::Platform;
using engine::platform::PlatformRef;
using engine::render::AlbedoMap;
using shared::ScreenOutput;

Platform& PlatformOf(const flecs::world& world) { return *world.get<PlatformRef>().ptr; }

// Uploads the Screen's first driven output and swaps its placeholder albedo for it. Runs outside deferral: a deferred
// remove-then-set of AlbedoMap on one entity batches into a move to the same table, which skips the remove's release.
void SwapInScreenTexture(const flecs::entity screen, const ScreenOutput& output) {
	Platform& platform = PlatformOf(screen.world());
	const int handle = platform.UploadTexture(
		static_cast<int>(shared::kScreenWidth), static_cast<int>(shared::kScreenHeight), shared::RasterizeScreen(output)
	);
	screen.set<ScreenTexture>({.handle = handle, .revision = output.revision});
	if (handle < 0) {
		spdlog::warn("[ScreenTexture] upload failed for {}; it keeps its placeholder", screen.path().c_str());
		return;
	}
	screen.remove<AlbedoMap>();
	screen.set<AlbedoMap>({.path = "", .handle = handle});
}

} // namespace

ScreenTextureModule::ScreenTextureModule(flecs::world& world) {
	world.module<ScreenTextureModule>();

	world.component<ScreenTexture>()
		.member("handle", &ScreenTexture::handle)
		.member("revision", &ScreenTexture::revision);

	world.observer<const ScreenTexture>("FreeScreenTexture")
		.event(flecs::OnRemove)
		.each([](const flecs::iter& it, size_t, const ScreenTexture& texture) {
			// At world teardown the Platform may already be gone; its Shutdown has freed every texture by then.
			const auto* platform = it.world().try_get<PlatformRef>();
			if (texture.handle >= 0 && platform != nullptr && platform->ptr != nullptr) {
				platform->ptr->UnloadTexture(texture.handle);
			}
		});

	// Immediate, so the swap can suspend deferral. The matches are collected first, because the swap changes the table
	// of the entity being iterated.
	world.system<const ScreenOutput>("SwapInScreenTextures")
		.with<AlbedoMap>()
		.without<ScreenTexture>()
		.kind(flecs::PreStore)
		.immediate()
		.run([](flecs::iter& it) {
			std::vector<flecs::entity> driven;
			while (it.next()) {
				const auto output = it.field<const ScreenOutput>(0);
				for (const auto i : it) {
					if (output[i].driven) {
						driven.push_back(it.entity(i));
					}
				}
			}
			if (driven.empty()) {
				return;
			}
			const flecs::world world = it.world();
			world.defer_suspend();
			for (const flecs::entity screen : driven) {
				SwapInScreenTexture(screen, screen.get<ScreenOutput>());
			}
			world.defer_resume();
		});

	world.system<const ScreenOutput, ScreenTexture>("UpdateScreenTextures")
		.kind(flecs::PreStore)
		.each([](const flecs::iter& it, size_t, const ScreenOutput& output, ScreenTexture& texture) {
			if (texture.handle < 0 || output.revision == texture.revision) {
				return;
			}
			PlatformOf(it.world()).UpdateTexture(texture.handle, shared::RasterizeScreen(output));
			texture.revision = output.revision;
		});
}

} // namespace trillek::client
