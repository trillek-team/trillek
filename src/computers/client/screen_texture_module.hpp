#pragma once

#include <cstdint>

#include <flecs.h>

namespace trillek::computers {

// The texture a Screen's output is uploaded to, on the Screen's entity once its Computer first drives it. A Local
// Component. The module owns `handle` and frees it when this component goes, so a scene unload frees it with the
// entity. `revision` is the ScreenOutput revision the texture last showed. A failed upload leaves `handle` at -1 and
// the placeholder in place.
struct ScreenTexture {
	int handle{-1};
	std::uint32_t revision{0};
};

// Client-only Flecs module that shows each Screen's ScreenOutput on its entity's material, keeping the renderer out of
// the Computer Modules:
// - Until the Screen is `driven`, its placeholder albedo stays untouched.
// - On the first driven frame it rasterizes the output, uploads it and swaps the entity's AlbedoMap for the upload
//   (remove, then set with an empty path, so the placeholder's reference is released).
// - After that it updates the same texture in place on frames where `revision` changed, and does nothing otherwise.
class ScreenTextureModule {
public:
	explicit ScreenTextureModule(flecs::world& world);
};

} // namespace trillek::computers
