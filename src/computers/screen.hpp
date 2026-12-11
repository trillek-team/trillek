#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

namespace trillek::computers {

// A Screen, driven by the library's Text Display Adapter (TDA): 40 x 30 characters of 8 x 8 pixels. Authored on the
// entity that shows it, with a DeviceSlot and a WiredTo its Computer. The face is where its model shows the output, in
// the entity's own space, which Focus frames the camera on: its middle, the direction it faces and its size in meters.
// Level data's "screen" may give `face_center`, `face_normal` (a unit vector), `face_width` and `face_height`; what it
// leaves out is the Vidstand's (models/vidstand/vidstand_screen.glb), tilted back a little.
struct Screen {
	glm::vec3 faceCenter{0.0F, 0.957F, 0.105F};
	glm::vec3 faceNormal{0.0F, 0.1198F, 0.9928F};
	float faceWidth{0.395F};
	float faceHeight{0.296F};
};

inline constexpr std::uint32_t kScreenColumns = 40;
inline constexpr std::uint32_t kScreenRows = 30;
inline constexpr std::uint32_t kScreenCellPixels = 8;
inline constexpr std::uint32_t kScreenFontBytes = 256 * kScreenCellPixels;
inline constexpr std::uint32_t kScreenWidth = kScreenColumns * kScreenCellPixels;
inline constexpr std::uint32_t kScreenHeight = kScreenRows * kScreenCellPixels;

// A snapshot of a Screen's output as plain data, taken once per Tick on the Server, so tests and the Client read it
// without the library. A Stream Replicated Component with its own delta (EncodeScreenDelta): a Client never runs a
// Computer, and shows what the Server's Screens show. Only `driven` and `revision` are reflected, which keeps the REST
// payload small.
struct ScreenOutput {
	// One cell per character, row-major: glyph in the low byte, ink and paper colors in the high byte.
	std::array<std::uint16_t, kScreenColumns * kScreenRows> text{};
	std::array<std::uint8_t, kScreenFontBytes> font{};
	bool userFont{false};
	bool cursor{false};
	bool cursorBlink{false};
	std::uint8_t cursorColumn{0};
	std::uint8_t cursorRow{0};
	std::uint8_t cursorColor{0};
	std::uint8_t cursorStart{0};
	std::uint8_t cursorEnd{0};
	// The blink phase: whether the cursor is drawn this Tick. Always true for a cursor that doesn't blink, and it
	// alternates every 8/60 s worth of its Computer's base cycles for one that does, so a blink bumps `revision`.
	bool cursorShown{false};
	// True once the program has pointed the Screen at a text buffer. Until then the Screen shows its placeholder.
	bool driven{false};
	// Goes up only when a snapshot differs from the one before, so a reader can skip unchanged ticks.
	std::uint32_t revision{0};

	[[nodiscard]] bool operator==(const ScreenOutput&) const = default;
};

// Stream Replication's delta for a Screen: what turns `baseline` into `current`, as JSON text. The changed runs of
// `text` cells as (start, cells), the cursor fields when any changed, and the font only when it changed; `driven` and
// `revision` always. The full value against a null baseline, and none when `revision` hasn't moved.
[[nodiscard]] std::optional<std::string> EncodeScreenDelta(const ScreenOutput* baseline, const ScreenOutput& current);

// Applies a delta EncodeScreenDelta wrote to `output`. An error for text that isn't one, or a run outside the Screen;
// `output` may then be partly written.
std::expected<void, std::string> ApplyScreenDelta(ScreenOutput& output, std::string_view delta);

// Rasterizes a snapshot with the library's TDA rasterizer to kScreenWidth x kScreenHeight RGBA8, row-major from the
// top-left. Plain pixels, no renderer: the Client uploads them.
[[nodiscard]] std::vector<std::uint8_t> RasterizeScreen(const ScreenOutput& output);

// Registers the Screen Device type's components, marking ScreenOutput for Stream Replication, and its level tag.
// Called by ComputerModule; the library device and the per-tick capture are RegisterScreenDevice's.
void RegisterScreen(flecs::world& world);

} // namespace trillek::computers
