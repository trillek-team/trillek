#pragma once

#include <cstdint>

#include <flecs.h>

namespace trillek::computers {

// The runtime image Asset a Screen's output is drawn into, on the Screen's entity once its Computer first drives it. A
// Local Component. The image is OwnedBy the Screen, so a scene unload destroys it with the entity. `revision` is the
// ScreenOutput revision the image last showed.
struct ScreenTexture {
	flecs::entity image;
	std::uint32_t revision{0};
};

// Client-only Flecs module that shows each Screen's ScreenOutput on its entity's material, keeping the renderer out of
// the Computer Modules:
// - Until the Screen is `driven`, its placeholder albedo stays untouched.
// - On the first driven frame it rasterizes the output into a new image and points the entity's Albedo at it, which
//   releases the placeholder.
// - After that it updates the same image on frames where `revision` changed, and does nothing otherwise.
class ScreenTextureModule {
public:
	explicit ScreenTextureModule(flecs::world& world);
};

} // namespace trillek::computers
