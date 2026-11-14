#include "computers/server/screen_device.hpp"

#include <algorithm>
#include <memory>

#include <devices/tda.hpp>
#include <vcomputer.hpp>

#include "computers/computer_module.hpp"
#include "computers/screen.hpp"
#include "computers/server/computer_server_module.hpp"

namespace trillek::computers {

namespace {

namespace tda = computer::tda;

// A blinking cursor is on for 8/60 s (about 133 ms) of base-clock cycles, then off for as many. A fixed time, so the
// blink keeps its pace whatever the Tick rate.
constexpr double kCursorBlinkHalfPeriodSeconds = 8.0 / 60.0;
constexpr auto kCursorBlinkHalfPeriodCycles =
	static_cast<std::uint64_t>(computer::BaseClock * kCursorBlinkHalfPeriodSeconds);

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

} // namespace

void RegisterScreenDevice(flecs::world& world) {
	world.observer("CreateScreenLibraryDevice")
		.with<Screen>()
		.event(flecs::OnAdd)
		.each([](const flecs::entity e) {
			e.set<DeviceRuntime>({std::make_shared<tda::TDADev>()});
			e.set<ScreenOutput>({});
		});

	// A Device tick system: after every Tick's Computer step, raise VSync, which a program waiting on it expects once
	// per Tick, then snapshot. Skips a Screen its Computer didn't plug in (a slot clash), whose library device has no
	// Computer to read from.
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

} // namespace trillek::computers
