#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <flecs.h>

namespace trillek::shared {

// A Screen, driven by the library's Text Display Adapter (TDA): 40 x 30 characters of 8 x 8 pixels. Authored on the
// entity that shows it, with a DeviceSlot and a WiredTo its Computer.
struct Screen {};

inline constexpr std::uint32_t kScreenColumns = 40;
inline constexpr std::uint32_t kScreenRows = 30;
inline constexpr std::uint32_t kScreenCellPixels = 8;
inline constexpr std::uint32_t kScreenFontBytes = 256 * kScreenCellPixels;
inline constexpr std::uint32_t kScreenWidth = kScreenColumns * kScreenCellPixels;
inline constexpr std::uint32_t kScreenHeight = kScreenRows * kScreenCellPixels;

// A snapshot of a Screen's output as plain data, taken once per Computer fixed tick, so tests and the Client read it
// without the library. A Local Component for now. Only `driven` and `revision` are reflected, which keeps the REST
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
	// The blink phase: whether the cursor is drawn this tick. Always true for a cursor that doesn't blink, and it
	// alternates every 8 fixed ticks' worth of its Computer's base cycles for one that does, so a blink bumps `revision`.
	bool cursorShown{false};
	// True once the program has pointed the Screen at a text buffer. Until then the Screen shows its placeholder.
	bool driven{false};
	// Goes up only when a snapshot differs from the one before, so a reader can skip unchanged ticks.
	std::uint32_t revision{0};

	[[nodiscard]] bool operator==(const ScreenOutput&) const = default;
};

// Rasterizes a snapshot with the library's TDA rasterizer to kScreenWidth x kScreenHeight RGBA8, row-major from the
// top-left. Plain pixels, no renderer: the Client uploads them.
[[nodiscard]] std::vector<std::uint8_t> RasterizeScreen(const ScreenOutput& output);

// Registers the Screen Device type: its components, the observer that creates its library device and the per-tick
// system that raises VSync and snapshots ScreenOutput. Called by ComputerModule.
void RegisterScreen(flecs::world& world);

} // namespace trillek::shared
