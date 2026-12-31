#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <flecs.h>
#include <spdlog/sinks/ringbuffer_sink.h>
#include <spdlog/spdlog.h>

#include "computers/button.hpp"
#include "computers/computer_module.hpp"
#include "computers/keyboard.hpp"
#include "computers/screen.hpp"
#include "computers/server/button_device.hpp"
#include "computers/server/computer_record.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/engine.hpp"
#include "netcode/encoding.hpp"
#include "tests/temp_directory.hpp"

using trillek::computers::Button;
using trillek::computers::ButtonDevice;
using trillek::computers::Computer;
using trillek::computers::ComputerFault;
using trillek::computers::ComputerRuntime;
using trillek::computers::Cpu;
using trillek::computers::CyclesForTick;
using trillek::computers::DeviceSlot;
using trillek::computers::Keyboard;
using trillek::computers::KeyboardInput;
using trillek::computers::Keystroke;
using trillek::computers::PendingComputerRecord;
using trillek::computers::RasterizeScreen;
using trillek::computers::RecordComputer;
using trillek::computers::Screen;
using trillek::computers::ScreenOutput;
using trillek::computers::WiredTo;
using trillek::tests::TempDirectory;

namespace {

constexpr float kTick = 1.0F / 60.0F;

// A headless world with both Computer halves, whose asset directory is `assetDir` (Trillek's assets/ by default)
// through the Framework's AssetRoot, and whose log lines are captured for the tests to read.
struct ComputerWorld {
	std::shared_ptr<spdlog::sinks::ringbuffer_sink_mt> log = std::make_shared<spdlog::sinks::ringbuffer_sink_mt>(64);
	std::shared_ptr<spdlog::logger> previousLogger = spdlog::default_logger();
	flecs::world world;

	explicit ComputerWorld(std::string assetDir = TRILLEK_ASSET_DIR) {
		spdlog::set_default_logger(std::make_shared<spdlog::logger>("test", log));
		world.component<engine::window::AssetRoot>();
		world.set<engine::window::AssetRoot>({.path = std::move(assetDir)});
		// Before the fixed step Module, which names the scene types without importing their Module.
		world.import<engine::scene::SceneManagementModule>();
		world.import<engine::fixed_step::FixedStepModule>();
		world.import<engine::level::LevelModule>();
		world.import<trillek::computers::ComputerServerModule>();
	}

	~ComputerWorld() { spdlog::set_default_logger(previousLogger); }

	ComputerWorld(const ComputerWorld&) = delete;
	ComputerWorld& operator=(const ComputerWorld&) = delete;

	[[nodiscard]] flecs::entity MakeComputer(const Cpu cpu, const std::string& rom) const {
		return world.entity().set<Computer>({.cpu = cpu, .rom = rom});
	}

	[[nodiscard]] flecs::entity MakeScreen(const flecs::entity computer, const std::uint32_t slot) const {
		return world.entity().add<Screen>().set<DeviceSlot>({slot}).add<WiredTo>(computer);
	}

	void Run(const int frames, const float delta = kTick) {
		for (int frame = 0; frame < frames; ++frame) {
			engine::fixed_step::RunFrame(world, delta);
		}
	}

	[[nodiscard]] bool Logged(const std::string& needle) const {
		for (const auto& line : log->last_formatted()) {
			if (line.find(needle) != std::string::npos) {
				return true;
			}
		}
		return false;
	}
};

// The glyphs (low bytes) of `count` cells starting at `row`, `column`.
std::string TextAt(const ScreenOutput& output, const unsigned row, const unsigned column, const std::size_t count) {
	std::string text;
	for (std::size_t i = 0; i < count; ++i) {
		text += static_cast<char>(output.text.at(row * trillek::computers::kScreenColumns + column + i) & 0xFF);
	}
	return text;
}

// hello.asm writes "Hello World!" 1226 bytes into its text buffer: cell 613, row 15, column 13.
void ExpectHelloWorld(const flecs::entity screen) {
	const auto& output = screen.get<ScreenOutput>();
	EXPECT_TRUE(output.driven);
	EXPECT_EQ(TextAt(output, 15, 13, 12), "Hello World!");
}

} // namespace

TEST(ComputerBoot, hello_rom_on_a_dcpu16n_writes_hello_world_to_its_screen) {
	ComputerWorld w;
	const auto computer = w.MakeComputer(Cpu::dcpu16n, "roms/hello.ffi");
	const auto screen = w.MakeScreen(computer, 5);
	ASSERT_FALSE(screen.get<ScreenOutput>().driven);

	w.Run(60);

	EXPECT_TRUE(computer.has<ComputerRuntime>());
	EXPECT_FALSE(computer.has<ComputerFault>());
	ExpectHelloWorld(screen);
	EXPECT_GT(screen.get<ScreenOutput>().revision, 0U);
}

TEST(ComputerBoot, type1_rom_on_a_tr3200_drives_its_screen) {
	ComputerWorld w;
	const auto computer = w.MakeComputer(Cpu::tr3200, "roms/type1.ffi");
	const auto screen = w.MakeScreen(computer, 5);

	w.Run(60);

	EXPECT_FALSE(computer.has<ComputerFault>());
	EXPECT_TRUE(screen.get<ScreenOutput>().driven);
}

TEST(ComputerBoot, screen_created_before_its_computer_is_still_plugged_in) {
	ComputerWorld w;
	const auto computer = w.world.entity();
	const auto screen = w.MakeScreen(computer, 5);
	computer.set<Computer>({.cpu = Cpu::dcpu16n, .rom = "roms/hello.ffi"});

	w.Run(60);

	ExpectHelloWorld(screen);
}

// Level data names the Computer as a sibling, which may come before or after the Device in the file.
TEST(ComputerBoot, level_wired_to_resolves_a_sibling_computer_in_either_order) {
	for (const bool computerFirst : {true, false}) {
		ComputerWorld w;
		const std::string computerJson =
			R"({"name": "computer", "components": {"computer": {"cpu": "dcpu16n", "rom": "roms/hello.ffi"}}})";
		const std::string screenJson =
			R"({"name": "screen", "components": {"screen": {}, "device_slot": 5, "wired_to": "computer"}})";
		const std::string children = computerFirst ? computerJson + "," + screenJson : screenJson + "," + computerJson;
		// Two stands, so a name lookup that isn't scoped to the Device's parent would cross-wire them.
		const std::string level = R"({"entities": [{"name": "stand_a", "children": [)"
								  + children
								  + R"(]}, {"name": "stand_b", "children": [)"
								  + children
								  + "]}]}";
		ASSERT_EQ(engine::level::LoadLevelFromSource(w.world, level), 2);

		w.Run(60);

		for (const char* stand : {"stand_a", "stand_b"}) {
			const auto computer = w.world.lookup((std::string{stand} + "::computer").c_str());
			const auto screen = w.world.lookup((std::string{stand} + "::screen").c_str());
			ASSERT_TRUE(computer && screen) << stand;
			EXPECT_EQ(screen.target<WiredTo>(), computer) << stand;
			ExpectHelloWorld(screen);
		}
	}
}

TEST(ComputerBoot, a_slot_clash_skips_the_second_device_and_logs_both) {
	ComputerWorld w;
	const auto computer = w.MakeComputer(Cpu::dcpu16n, "roms/hello.ffi");
	const auto first = w.MakeScreen(computer, 5).set_name("first");
	const auto second = w.MakeScreen(computer, 5).set_name("second");

	w.Run(60);

	EXPECT_TRUE(computer.has<ComputerRuntime>());
	// hello.ffi drives the first TDA it finds, so exactly one Screen is plugged in and driven.
	EXPECT_NE(first.get<ScreenOutput>().driven, second.get<ScreenOutput>().driven);
	EXPECT_TRUE(w.Logged("'second' wants slot 5")) << "the skipped Device is named";
	EXPECT_TRUE(w.Logged("which 'first' already has")) << "the Device holding the slot is named";
}

TEST(ComputerBoot, an_out_of_range_slot_skips_that_device_and_logs) {
	ComputerWorld w;
	const auto computer = w.MakeComputer(Cpu::dcpu16n, "roms/hello.ffi").set_name("stand_computer");
	const auto stray = w.MakeScreen(computer, 32).set_name("stray");
	const auto screen = w.MakeScreen(computer, 5);

	w.Run(60);

	EXPECT_FALSE(stray.get<ScreenOutput>().driven);
	ExpectHelloWorld(screen);
	EXPECT_TRUE(w.Logged("'stray' wants slot 32 of 'stand_computer'"));
}

TEST(ComputerBoot, a_device_type_with_no_observer_is_ignored) {
	ComputerWorld w;
	const auto computer = w.MakeComputer(Cpu::dcpu16n, "roms/hello.ffi");
	w.world.entity().set<DeviceSlot>({3}).add<WiredTo>(computer);
	const auto screen = w.MakeScreen(computer, 5);

	w.Run(60);

	EXPECT_TRUE(computer.has<ComputerRuntime>());
	ExpectHelloWorld(screen);
}

TEST(ComputerFaults, a_missing_rom_faults_that_computer_and_the_other_keeps_running) {
	ComputerWorld w;
	const auto broken = w.MakeComputer(Cpu::tr3200, "roms/missing.ffi").set_name("broken");
	const auto working = w.MakeComputer(Cpu::dcpu16n, "roms/hello.ffi");
	const auto screen = w.MakeScreen(working, 5);

	w.Run(60);

	ASSERT_TRUE(broken.has<ComputerFault>());
	EXPECT_FALSE(broken.has<ComputerRuntime>());
	EXPECT_NE(broken.get<ComputerFault>().reason.find("missing.ffi"), std::string::npos);
	EXPECT_TRUE(w.Logged("'broken' failed to boot"));
	ExpectHelloWorld(screen);
}

TEST(ComputerFaults, a_rom_over_32_kib_faults_that_computer_and_the_other_keeps_running) {
	const TempDirectory temp;
	const auto& assetDir = temp.Path();
	std::filesystem::create_directories(assetDir / "roms");
	std::filesystem::copy_file(
		std::filesystem::path{TRILLEK_ASSET_DIR} / "roms/hello.ffi",
		assetDir / "roms/hello.ffi",
		std::filesystem::copy_options::overwrite_existing
	);
	{
		std::ofstream big(assetDir / "roms/big.ffi", std::ios::binary | std::ios::trunc);
		const std::vector<char> bytes(32 * 1024 + 1, '\0');
		big.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
	}

	ComputerWorld w(assetDir.string());
	const auto broken = w.MakeComputer(Cpu::tr3200, "roms/big.ffi").set_name("broken");
	const auto working = w.MakeComputer(Cpu::dcpu16n, "roms/hello.ffi");
	const auto screen = w.MakeScreen(working, 5);

	w.Run(60);

	ASSERT_TRUE(broken.has<ComputerFault>());
	EXPECT_NE(broken.get<ComputerFault>().reason.find("32769 bytes"), std::string::npos);
	ExpectHelloWorld(screen);
}

TEST(ComputerCycles, cycles_for_tick_runs_a_million_base_cycles_per_sixty_ticks) {
	std::uint32_t carry = 0;
	std::uint64_t total = 0;
	for (int tick = 0; tick < 60; ++tick) {
		const auto [cycles, next] = CyclesForTick(60, carry);
		EXPECT_TRUE(cycles == 16'666U || cycles == 16'667U) << cycles;
		total += cycles;
		carry = next;
	}
	EXPECT_EQ(total, 1'000'000U);
	EXPECT_EQ(carry, 0U);
}

TEST(ComputerCycles, a_computer_runs_a_million_base_cycles_over_sixty_ticks) {
	ComputerWorld w;
	const auto computer = w.MakeComputer(Cpu::dcpu16n, "roms/hello.ffi");
	w.Run(1); // boots
	const auto before = computer.get<ComputerRuntime>().baseCycles;
	const auto tickBefore = w.world.get<engine::fixed_step::FixedStepState>().tick;

	w.Run(30, 2.0F * kTick);

	EXPECT_EQ(w.world.get<engine::fixed_step::FixedStepState>().tick - tickBefore, 60U);
	EXPECT_EQ(computer.get<ComputerRuntime>().baseCycles - before, 1'000'000U);
}

TEST(ComputerCycles, a_frame_worth_ten_ticks_runs_only_four) {
	ComputerWorld w;
	const auto computer = w.MakeComputer(Cpu::dcpu16n, "roms/hello.ffi");
	w.Run(1); // boots
	const auto before = computer.get<ComputerRuntime>().baseCycles;

	w.Run(1, 10.0F * kTick);

	// Four Ticks of 1,000,000 / 60 cycles, whole cycles with the remainder carried; the other six are dropped.
	const auto afterCatchUp = computer.get<ComputerRuntime>().baseCycles;
	EXPECT_TRUE(afterCatchUp - before == 66'666U || afterCatchUp - before == 66'667U) << afterCatchUp - before;
	w.Run(1);
	const auto oneMore = computer.get<ComputerRuntime>().baseCycles - afterCatchUp;
	EXPECT_TRUE(oneMore == 16'666U || oneMore == 16'667U) << "the dropped time doesn't come back: " << oneMore;
}

TEST(ComputerCycles, a_paused_world_runs_no_computer_cycles_and_its_screen_holds_still) {
	ComputerWorld w;
	const auto computer = w.MakeComputer(Cpu::dcpu16n, "roms/hello.ffi");
	const auto screen = w.MakeScreen(computer, 5);
	w.Run(10);
	const auto cycles = computer.get<ComputerRuntime>().baseCycles;
	const auto revision = screen.get<ScreenOutput>().revision;

	w.world.add<engine::scene::Paused>();
	w.Run(60);

	EXPECT_EQ(computer.get<ComputerRuntime>().baseCycles, cycles);
	EXPECT_EQ(screen.get<ScreenOutput>().revision, revision);

	w.world.remove<engine::scene::Paused>();
	w.Run(1);
	EXPECT_GT(computer.get<ComputerRuntime>().baseCycles, cycles) << "it runs again once unpaused";
}

TEST(ComputerTeardown, destroying_a_computer_or_its_screen_first_is_safe) {
	for (const bool computerFirst : {true, false}) {
		ComputerWorld w;
		const auto computer = w.MakeComputer(Cpu::dcpu16n, "roms/hello.ffi");
		const auto screen = w.MakeScreen(computer, 5);
		w.Run(10);

		(computerFirst ? computer : screen).destruct();
		w.Run(10);
		(computerFirst ? screen : computer).destruct();
		w.Run(10);
	}
}

namespace {

using Pixel = std::array<std::uint8_t, 4>;
constexpr unsigned kCell = trillek::computers::kScreenCellPixels;

Pixel PixelAt(const std::vector<std::uint8_t>& rgba, const unsigned x, const unsigned y) {
	const std::size_t at = (std::size_t{y} * trillek::computers::kScreenWidth + x) * 4;
	return {rgba.at(at), rgba.at(at + 1), rgba.at(at + 2), rgba.at(at + 3)};
}

// The distinct colors in the 8 x 8 pixels of the cell at `row`, `column`.
std::set<Pixel> CellColors(const std::vector<std::uint8_t>& rgba, const unsigned row, const unsigned column) {
	std::set<Pixel> colors;
	for (unsigned y = 0; y < kCell; ++y) {
		for (unsigned x = 0; x < kCell; ++x) {
			colors.insert(PixelAt(rgba, column * kCell + x, row * kCell + y));
		}
	}
	return colors;
}

} // namespace

TEST(ScreenRaster, hello_world_rasterizes_to_320_by_240_opaque_rgba_with_glyphs_where_the_rom_wrote_them) {
	ComputerWorld w;
	const auto screen = w.MakeScreen(w.MakeComputer(Cpu::dcpu16n, "roms/hello.ffi"), 5);
	w.Run(60);

	const auto rgba = RasterizeScreen(screen.get<ScreenOutput>());

	ASSERT_EQ(rgba.size(), 320U * 240U * 4U);
	for (std::size_t i = 3; i < rgba.size(); i += 4) {
		ASSERT_EQ(rgba[i], 255U) << "pixel " << i / 4 << " isn't opaque";
	}
	// The "H" of "Hello World!" (row 15, column 13) has ink and paper; the space after "Hello" has paper only.
	EXPECT_EQ(CellColors(rgba, 15, 13).size(), 2U);
	EXPECT_EQ(CellColors(rgba, 15, 18).size(), 1U);
}

// Neither ROM in hand turns the cursor on, so the snapshot is built by hand: a cursor at row 2, column 3 covering the
// cell's scanlines 6 and 7 in palette color 15, over a blank screen.
TEST(ScreenRaster, cursor_is_drawn_in_its_cell_only_while_shown) {
	ScreenOutput output;
	output.cursor = true;
	output.cursorBlink = true;
	output.cursorRow = 2;
	output.cursorColumn = 3;
	output.cursorStart = 6;
	output.cursorEnd = 7;
	output.cursorColor = 15;

	output.cursorShown = false;
	const auto hidden = RasterizeScreen(output);
	output.cursorShown = true;
	const auto shown = RasterizeScreen(output);

	EXPECT_EQ(CellColors(hidden, 2, 3).size(), 1U);
	EXPECT_EQ(PixelAt(shown, 3 * 8, 2 * 8 + 5), PixelAt(hidden, 3 * 8, 2 * 8 + 5)); // above the cursor's scanlines
	EXPECT_NE(PixelAt(shown, 3 * 8, 2 * 8 + 6), PixelAt(hidden, 3 * 8, 2 * 8 + 6));
	EXPECT_NE(PixelAt(shown, 3 * 8 + 7, 2 * 8 + 7), PixelAt(hidden, 3 * 8 + 7, 2 * 8 + 7));
	EXPECT_EQ(PixelAt(shown, 4 * 8, 2 * 8 + 6), PixelAt(hidden, 4 * 8, 2 * 8 + 6)); // the next cell
}

// type1.asm polls its Keyboard and echoes each printable keycode at its cursor, which starts at row 0, column 0.
TEST(KeyboardInputDrain, keystrokes_reach_the_program_in_order_and_the_queue_empties) {
	ComputerWorld w;
	const auto computer = w.MakeComputer(Cpu::tr3200, "roms/type1.ffi");
	const auto screen = w.MakeScreen(computer, 5);
	const auto keyboard = w.world.entity().add<Keyboard>().set<DeviceSlot>({1}).add<WiredTo>(computer);
	w.Run(30);

	keyboard.get_mut<KeyboardInput>().pending = {
		Keystroke{.scancode = 'H', .keycode = 'h'},
		Keystroke{.scancode = 'I', .keycode = 'I', .modifiers = 0x1},
		Keystroke{.scancode = '1', .keycode = '!', .modifiers = 0x1},
	};
	w.Run(1);
	EXPECT_TRUE(keyboard.get<KeyboardInput>().pending.empty());

	w.Run(30);
	EXPECT_EQ(TextAt(screen.get<ScreenOutput>(), 0, 0, 3), "hI!");
}

TEST(KeyboardInputDrain, a_keyboard_whose_computer_faulted_still_empties_its_queue) {
	ComputerWorld w;
	const auto computer = w.MakeComputer(Cpu::tr3200, "roms/missing.ffi");
	const auto keyboard = w.world.entity().add<Keyboard>().set<DeviceSlot>({1}).add<WiredTo>(computer);
	w.Run(1);
	ASSERT_TRUE(computer.has<ComputerFault>());

	keyboard.get_mut<KeyboardInput>().pending = {Keystroke{.scancode = 'A', .keycode = 'a'}};
	w.Run(1);

	EXPECT_TRUE(keyboard.get<KeyboardInput>().pending.empty());
}

namespace {

// count.ffi, a TR3200 program hand-assembled for these tests, counts in the RAM dword at 0x1000 forever:
//   loop: LOAD %r1, %r0, 0x1000   ; r0 stays 0 after reset
//         ADD  %r1, %r1, <step>
//         STORE %r1, %r0, 0x1000
//         JMP  0x100000            ; the ROM's start
constexpr std::uint32_t kCounterAddress = 0x1000;

std::vector<std::uint8_t> CountRom(const std::uint32_t step) {
	const std::array<std::uint32_t, 4> program{0x93841000, 0x84844000 | step, 0x96841000, 0x25840000};
	std::vector<std::uint8_t> bytes;
	for (const std::uint32_t word : program) {
		for (int shift = 0; shift < 32; shift += 8) {
			bytes.push_back(static_cast<std::uint8_t>(word >> shift));
		}
	}
	return bytes;
}

// Makes `assetDir` an asset directory holding count.ffi counting by `step`, and Trillek's type1.ffi.
void WriteCountAssets(const std::filesystem::path& assetDir, const std::uint32_t step) {
	std::filesystem::create_directories(assetDir / "roms");
	std::filesystem::copy_file(
		std::filesystem::path{TRILLEK_ASSET_DIR} / "roms/type1.ffi",
		assetDir / "roms/type1.ffi",
		std::filesystem::copy_options::overwrite_existing
	);
	const auto rom = CountRom(step);
	std::ofstream file(assetDir / "roms/count.ffi", std::ios::binary | std::ios::trunc);
	file.write(reinterpret_cast<const char*>(rom.data()), static_cast<std::streamsize>(rom.size()));
}

// The counter count.ffi keeps, read from a record's RAM.
std::uint32_t CounterIn(const nlohmann::json& record) {
	const auto ram = trillek::netcode::Base64Decode(record.at("ram").get<std::string>());
	EXPECT_TRUE(ram.has_value());
	std::uint32_t counter = 0;
	for (unsigned i = 0; i < 4; ++i) {
		counter |= std::uint32_t{ram->at(kCounterAddress + i)} << (8 * i);
	}
	return counter;
}

} // namespace

TEST(ComputerRestore, a_restored_tr3200_has_the_saved_registers_and_ram_and_keeps_counting) {
	const TempDirectory assets;
	WriteCountAssets(assets.Path(), 1);
	ComputerWorld running(assets.Path().string());
	const auto original = running.MakeComputer(Cpu::tr3200, "roms/count.ffi");
	running.Run(30);
	const auto saved = RecordComputer(original);
	ASSERT_TRUE(saved.has_value());
	const std::uint32_t savedCount = CounterIn(*saved);
	ASSERT_GT(savedCount, 0U) << "the program counted before the save";

	ComputerWorld restarted(assets.Path().string());
	const auto restored = restarted.MakeComputer(Cpu::tr3200, "roms/count.ffi");
	restored.set<PendingComputerRecord>({*saved});
	// A Computer boots in one Tick and first runs in the next, so after one Tick it holds exactly what was saved.
	restarted.Run(1);

	EXPECT_FALSE(restored.has<PendingComputerRecord>());
	const auto resumed = RecordComputer(restored);
	ASSERT_TRUE(resumed.has_value());
	EXPECT_EQ(resumed->at("tr3200"), saved->at("tr3200")) << "the registers match";
	EXPECT_TRUE(resumed->at("ram") == saved->at("ram")) << "the RAM matches";
	EXPECT_EQ(*resumed, *saved) << "and so does everything else";

	restarted.Run(30);
	running.Run(30);
	const std::uint32_t count = CounterIn(*RecordComputer(restored));
	EXPECT_GT(count, savedCount) << "it counts on from the saved value";
	EXPECT_EQ(count, CounterIn(*RecordComputer(original))) << "just as the Computer that never stopped";
}

TEST(ComputerRestore, a_changed_rom_cold_boots_with_a_warning) {
	const TempDirectory assets;
	WriteCountAssets(assets.Path(), 1);
	nlohmann::json saved;
	{
		ComputerWorld running(assets.Path().string());
		const auto original = running.MakeComputer(Cpu::tr3200, "roms/count.ffi");
		running.Run(30);
		saved = *RecordComputer(original);
	}
	const std::uint32_t savedCount = CounterIn(saved);
	WriteCountAssets(assets.Path(), 2);

	ComputerWorld restarted(assets.Path().string());
	const auto restored = restarted.MakeComputer(Cpu::tr3200, "roms/count.ffi").set_name("counter");
	restored.set<PendingComputerRecord>({saved});
	restarted.Run(1);

	EXPECT_TRUE(restarted.Logged("'counter' cold-booted")) << "the warning names the Computer";
	EXPECT_TRUE(restarted.Logged("roms/count.ffi changed")) << "and says why";
	EXPECT_FALSE(restored.has<PendingComputerRecord>());
	EXPECT_LT(CounterIn(*RecordComputer(restored)), savedCount) << "the count started over";
}

// type1.asm echoes each typed character at its cursor; the cursor lives in RAM, the Screen's text buffer address in the
// Screen's own registers, so both have to come back for the typing to carry on where it was.
TEST(ComputerRestore, a_restored_computer_carries_on_with_its_screen_and_keyboard) {
	const TempDirectory assets;
	WriteCountAssets(assets.Path(), 1);
	auto type = [](ComputerWorld& w, const flecs::entity keyboard, const Keystroke keystroke) {
		keyboard.get_mut<KeyboardInput>().pending = {keystroke};
		w.Run(10);
	};
	ComputerWorld running(assets.Path().string());
	const auto original = running.MakeComputer(Cpu::tr3200, "roms/type1.ffi");
	(void)running.MakeScreen(original, 5);
	const auto originalKeyboard = running.world.entity().add<Keyboard>().set<DeviceSlot>({1}).add<WiredTo>(original);
	running.Run(30);
	type(running, originalKeyboard, Keystroke{.scancode = 'H', .keycode = 'h'});
	type(running, originalKeyboard, Keystroke{.scancode = 'I', .keycode = 'I', .modifiers = 0x1});
	const auto saved = *RecordComputer(original);

	ComputerWorld restarted(assets.Path().string());
	const auto restored = restarted.MakeComputer(Cpu::tr3200, "roms/type1.ffi");
	restored.set<PendingComputerRecord>({saved});
	const auto screen = restarted.MakeScreen(restored, 5);
	const auto keyboard = restarted.world.entity().add<Keyboard>().set<DeviceSlot>({1}).add<WiredTo>(restored);
	restarted.Run(2); // boots, then runs and redraws its Screen
	EXPECT_EQ(TextAt(screen.get<ScreenOutput>(), 0, 0, 2), "hI") << "the Screen shows what it showed";

	type(restarted, keyboard, Keystroke{.scancode = '1', .keycode = '!', .modifiers = 0x1});
	EXPECT_EQ(TextAt(screen.get<ScreenOutput>(), 0, 0, 3), "hI!") << "and typing carries on after it";
}

// A Button is a library device free of the ECS: a program writes 0 to A to clear the count, and sets its interrupt message
// by writing it to A and sending command 0.
TEST(ButtonDeviceTest, writing_zero_clears_a_and_a_press_with_a_message_set_raises_that_interrupt) {
	ButtonDevice button;
	trillek::Word message = 0;
	button.Press();
	button.Press();
	EXPECT_EQ(button.A(), 2U);
	EXPECT_FALSE(button.DoesInterrupt(message)) << "no message is set";

	button.A(0);
	EXPECT_EQ(button.A(), 0U) << "writing 0 clears the count";
	button.A(7);
	EXPECT_EQ(button.A(), 0U) << "any other write leaves it alone";

	button.A(7);
	button.SendCMD(0);
	EXPECT_FALSE(button.DoesInterrupt(message)) << "setting the message raises nothing";
	button.Press();
	EXPECT_EQ(button.A(), 1U);
	ASSERT_TRUE(button.DoesInterrupt(message));
	EXPECT_EQ(message, 7U);
	EXPECT_TRUE(button.DoesInterrupt(message)) << "it stays pending until the CPU takes it";
	button.IACK();
	EXPECT_FALSE(button.DoesInterrupt(message));
}

TEST(ComputerRestore, a_buttons_count_and_message_survive_a_save_and_restart) {
	const TempDirectory assets;
	WriteCountAssets(assets.Path(), 1);
	ComputerWorld running(assets.Path().string());
	const auto original = running.MakeComputer(Cpu::tr3200, "roms/count.ffi");
	const auto originalButton = running.world.entity().add<Button>().set<DeviceSlot>({3}).add<WiredTo>(original);
	running.Run(2);
	auto& device = static_cast<ButtonDevice&>(*originalButton.get<trillek::computers::DeviceRuntime>().device);
	device.A(9);
	device.SendCMD(0);
	ASSERT_TRUE(trillek::computers::PressButtonDevice(originalButton));
	ASSERT_TRUE(trillek::computers::PressButtonDevice(originalButton));
	const auto saved = RecordComputer(original);
	ASSERT_TRUE(saved.has_value());

	ComputerWorld restarted(assets.Path().string());
	const auto restored = restarted.MakeComputer(Cpu::tr3200, "roms/count.ffi");
	restored.set<PendingComputerRecord>({*saved});
	const auto button = restarted.world.entity().add<Button>().set<DeviceSlot>({3}).add<WiredTo>(restored);
	restarted.Run(1);

	const auto& after = static_cast<ButtonDevice&>(*button.get<trillek::computers::DeviceRuntime>().device).Snapshot();
	EXPECT_EQ(after.count, 2U);
	EXPECT_EQ(after.message, 9U);
}
