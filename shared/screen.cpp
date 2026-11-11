#include "shared/screen.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <memory>

#include <devices/tda.hpp>
#include <vcomputer.hpp>

#include "engine/level/level_module.hpp"
#include "shared/computer_module.hpp"

namespace trillek::shared {

namespace {

namespace tda = computer::tda;

static_assert(kScreenColumns == tda::WIDTH_CHARS && kScreenRows == tda::HEIGHT_CHARS);
static_assert(kScreenFontBytes == tda::FONT_BUFFER_SIZE);
// RasterizeScreen copies the library's 0xAABBGGRR pixels byte for byte as RGBA.
static_assert(std::endian::native == std::endian::little);

// A blinking cursor is on for this many fixed ticks' worth of base-clock cycles, then off for as many.
constexpr std::uint64_t kCursorBlinkTicks = 8;
constexpr std::uint64_t kCursorBlinkHalfPeriodCycles = std::uint64_t{computer::BaseClock} * kCursorBlinkTicks /
													   ComputerClock{}.rate;
// The library's rasterizer draws the cursor while its frame counter is below this.
constexpr unsigned kLibraryCursorOnFrames = 8;

ScreenOutput Snapshot(const tda::TDADev& tdaDevice, const std::uint64_t baseCycles) {
	tda::TDAState state{};
	std::size_t stateSize = sizeof(state);
	tdaDevice.GetState(&state, stateSize);
	tda::TDAScreen screen;
	tdaDevice.DumpScreen(screen);

	ScreenOutput out;
	std::copy_n(screen.txt_buffer, out.text.size(), out.text.begin());
	std::copy_n(screen.font_buffer, out.font.size(), out.font.begin());
	out.userFont = screen.user_font;
	out.cursor = screen.cursor;
	out.cursorBlink = screen.cursor_blink;
	out.cursorColumn = screen.cur_col;
	out.cursorRow = screen.cur_row;
	out.cursorColor = screen.cur_color;
	out.cursorStart = screen.cur_start;
	out.cursorEnd = screen.cur_end;
	out.cursorShown = out.cursor && (!out.cursorBlink || (baseCycles / kCursorBlinkHalfPeriodCycles) % 2 == 0);
	out.driven = state.buffer_ptr != 0;
	return out;
}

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
	world.component<ScreenOutput>()
		.member("driven", &ScreenOutput::driven)
		.member("revision", &ScreenOutput::revision);
	engine::level::RegisterTag<Screen>(world, "screen");

	world.observer("CreateScreenLibraryDevice")
		.with<Screen>()
		.event(flecs::OnAdd)
		.each([](const flecs::entity e) {
			e.set<DeviceRuntime>({std::make_shared<tda::TDADev>()});
			e.set<ScreenOutput>({});
		});

	// A Device tick system: after every fixed tick, raise VSync, which a program waiting on it expects once per tick,
	// then snapshot. Skips a Screen its Computer didn't plug in (a slot clash), whose library device has no Computer to
	// read from.
	world.system<const DeviceRuntime, const DeviceSlot, ScreenOutput, const ComputerRuntime>("CaptureScreenOutput")
		.kind(0)
		.with<Screen>()
		.with<WiredTo>("$computer")
		.term_at(3)
		.src("$computer")
		.each([](const DeviceRuntime& runtime,
				 const DeviceSlot& slot,
				 ScreenOutput& output,
				 const ComputerRuntime& computer) {
			if (computer.libraryComputer->GetDevice(slot.slot) != runtime.device) {
				return;
			}
			auto& tdaDevice = static_cast<tda::TDADev&>(*runtime.device);
			tdaDevice.DoVSync();
			ScreenOutput next = Snapshot(tdaDevice, computer.baseCycles);
			next.revision = output.revision;
			if (next != output) {
				++next.revision;
				output = next;
			}
		})
		.add<DeviceTickSystem>();
}

} // namespace trillek::shared
