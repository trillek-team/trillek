#include "computers/screen.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

#include <devices/tda.hpp>
#include <vcomputer.hpp>

#include "engine/engine.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::computers {

namespace {

namespace tda = computer::tda;

static_assert(kScreenColumns == tda::WIDTH_CHARS && kScreenRows == tda::HEIGHT_CHARS);
static_assert(kScreenFontBytes == tda::FONT_BUFFER_SIZE);
// RasterizeScreen copies the library's 0xAABBGGRR pixels byte for byte as RGBA.
static_assert(std::endian::native == std::endian::little);

// The library's rasterizer draws the cursor while its frame counter is below this.
constexpr unsigned kLibraryCursorOnFrames = 8;

tda::TDAScreen ToLibraryScreen(const ScreenOutput& output) {
	tda::TDAScreen screen;
	std::copy(output.text.begin(), output.text.end(), screen.txt_buffer);
	std::copy(output.font.begin(), output.font.end(), screen.font_buffer);
	screen.user_font = output.userFont;
	screen.cursor = output.cursor;
	screen.cursor_blink = output.cursorBlink;
	screen.cur_col = output.cursorColumn;
	screen.cur_row = output.cursorRow;
	screen.cur_color = output.cursorColor;
	screen.cur_start = output.cursorStart;
	screen.cur_end = output.cursorEnd;
	return screen;
}

} // namespace

std::vector<std::uint8_t> RasterizeScreen(const ScreenOutput& output) {
	// The library blinks by a frame counter of its own. Starting it at 0 or at kLibraryCursorOnFrames hands it the blink
	// phase the snapshot already decided.
	unsigned frames = output.cursorShown ? 0U : kLibraryCursorOnFrames;
	std::vector<trillek::DWord> pixels(std::size_t{kScreenWidth} * kScreenHeight);
	tda::TDAtoRGBATexture(ToLibraryScreen(output), pixels.data(), frames);
	std::vector<std::uint8_t> rgba(pixels.size() * sizeof(trillek::DWord));
	std::memcpy(rgba.data(), pixels.data(), rgba.size());
	return rgba;
}

void RegisterScreen(flecs::world& world) {
	world.component<Screen>();
	world.component<ScreenOutput>().member("driven", &ScreenOutput::driven).member("revision", &ScreenOutput::revision);
	netcode::MarkReplicated<ScreenOutput, netcode::Stream>(world);
	netcode::MarkStreamDelta<ScreenOutput, EncodeScreenDelta, ApplyScreenDelta>(world);
	engine::level::RegisterComponentLoader(world, "screen", [](const flecs::entity e, const nlohmann::json& j) {
		Screen screen{};
		const auto vec = [&](const char* key, glm::vec3& into) {
			if (j.contains(key)) {
				into = {j.at(key).at(0).get<float>(), j.at(key).at(1).get<float>(), j.at(key).at(2).get<float>()};
			}
		};
		vec("face_center", screen.faceCenter);
		vec("face_normal", screen.faceNormal);
		screen.faceWidth = j.value("face_width", screen.faceWidth);
		screen.faceHeight = j.value("face_height", screen.faceHeight);
		e.set<Screen>(screen);
	});
}

} // namespace trillek::computers
