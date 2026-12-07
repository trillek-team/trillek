#include "computers/server/computer_record.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <expected>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

#include <dcpu16n/dcpu16n.hpp>
#include <devices/gkeyb.hpp>
#include <devices/m5fdd.hpp>
#include <devices/tda.hpp>
#include <tr3200/tr3200.hpp>
#include <vcomputer.hpp>

#include "computers/computer_module.hpp"
#include "computers/server/button_device.hpp"
#include "computers/server/door_controller_device.hpp"
#include "computers/server/drive_device.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/engine.hpp"
#include "netcode/encoding.hpp"

namespace trillek::computers {

namespace {

using nlohmann::json;
namespace gk = computer::gkeyboard;
namespace tda = computer::tda;

// The embedded PIT's and Beeper's registers on the memory bus (the library's timer.cpp and beeper.cpp). The library
// has no other way in to them. The PIT's pending-interrupt flags have no address, so a pending timer interrupt is lost.
struct PitCounter {
	const char* name;
	std::uint32_t address;
};
constexpr std::array<PitCounter, 4> kPitCounters{{
	{"tmr0", 0x11E000},
	{"re0", 0x11E004},
	{"tmr1", 0x11E008},
	{"re1", 0x11E00C},
}};
constexpr std::uint32_t kPitConfig = 0x11E010;
constexpr std::uint32_t kBeeperFrequency = 0x11E020;

const char* CpuName(const Cpu cpu) {
	return cpu == Cpu::tr3200 ? "tr3200" : "dcpu16n";
}

// FNV-1a, 64-bit: enough to tell a changed ROM from the one a save ran against, and the same on every platform.
std::string RomHash(const std::span<const std::uint8_t> rom) {
	std::uint64_t hash = 0xCBF29CE484222325ULL;
	for (const std::uint8_t byte : rom) {
		hash = (hash ^ byte) * 0x100000001B3ULL;
	}
	return std::format("{:016x}", hash);
}

json RomIdentity(const std::string& path, const std::span<const std::uint8_t> rom) {
	return {{"path", path}, {"size", rom.size()}, {"fnv1a", RomHash(rom)}};
}

json CaptureTr3200(const computer::VComputer& vc) {
	computer::TR3200State state{};
	vc.GetState(&state, sizeof(state));
	return {
		{"r", std::vector<std::uint32_t>(std::begin(state.r), std::end(state.r))},
		{"pc", state.pc},
		{"wait_cycles", state.wait_cycles},
		{"int_msg", state.int_msg},
		{"interrupt", state.interrupt},
		{"step_mode", state.step_mode},
		{"skiping", state.skiping},
		{"sleeping", state.sleeping},
	};
}

// The DCPU-16N's state as GetState fills it, as raw bytes: nothing reads it back until the library can restore it.
std::string CaptureDcpu16n(const computer::VComputer& vc) {
	computer::DCPU16NState state{};
	vc.GetState(&state, sizeof(state));
	return netcode::Base64Encode({reinterpret_cast<const std::uint8_t*>(&state), sizeof(state)});
}

// Each plugged-in Screen's, Keyboard's, Button's, Drive's and Door controller's state, by slot. A Button's is its count
// and message, a Drive's its interrupt message. A Door controller's is empty: its Door is its Part's Part state. The Disk
// a Drive holds is its Part's Part state too, which a load inserts again. A library device of another type saves
// nothing.
json CaptureDevices(computer::VComputer& vc) {
	json devices = json::array();
	for (unsigned slot = 0; slot < computer::MAX_N_DEVICES; ++slot) {
		const auto device = vc.GetDevice(slot);
		if (const auto* screen = dynamic_cast<const tda::TDADev*>(device.get())) {
			tda::TDAState state{};
			std::size_t size = sizeof(state);
			screen->GetState(&state, size);
			devices.push_back(
				{{"slot", slot},
				 {"type", "screen"},
				 {"buffer_ptr", state.buffer_ptr},
				 {"font_ptr", state.font_ptr},
				 {"vsync_msg", state.vsync_msg},
				 {"a", state.a},
				 {"b", state.b},
				 {"d", state.d},
				 {"e", state.e},
				 {"do_vsync", state.do_vsync}}
			);
		}
		else if (const auto* keyboard = dynamic_cast<const gk::GKeyboardDev*>(device.get())) {
			gk::GKeyboardState state{};
			std::size_t size = sizeof(state);
			keyboard->GetState(&state, size);
			devices.push_back(
				{{"slot", slot},
				 {"type", "keyboard"},
				 {"a", state.a},
				 {"b", state.b},
				 {"c", state.c},
				 {"keybuffer", std::vector<std::uint32_t>(state.keybuffer.begin(), state.keybuffer.end())},
				 {"int_msg", state.int_msg},
				 {"do_int", state.do_int}}
			);
		}
		else if (const auto* button = dynamic_cast<const ButtonDevice*>(device.get())) {
			const auto& state = button->Snapshot();
			devices.push_back({{"slot", slot}, {"type", "button"}, {"count", state.count}, {"message", state.message}});
		}
		else if (const auto* drive = dynamic_cast<const DriveDevice*>(device.get())) {
			devices.push_back({{"slot", slot}, {"type", "drive"}, {"message", drive->Message()}});
		}
		else if (dynamic_cast<const DoorControllerDevice*>(device.get()) != nullptr) {
			devices.push_back({{"slot", slot}, {"type", "door_controller"}});
		}
	}
	return devices;
}

json Capture(const Computer& authored, const ComputerRuntime& runtime) {
	computer::VComputer& vc = *runtime.libraryComputer;
	json record{{"cpu", CpuName(authored.cpu)}, {"rom", RomIdentity(authored.rom, runtime.rom)}};
	if (authored.cpu == Cpu::tr3200) {
		record["tr3200"] = CaptureTr3200(vc);
	}
	else {
		record["dcpu16n"] = CaptureDcpu16n(vc);
	}
	record["ram"] = netcode::Base64Encode({vc.Ram(), vc.RamSize()});
	std::ostringstream nvram(std::ios::binary);
	vc.SaveNVRAM(nvram);
	const std::string nvramBytes = nvram.str();
	record["nvram"] =
		netcode::Base64Encode({reinterpret_cast<const std::uint8_t*>(nvramBytes.data()), nvramBytes.size()});
	json pit{{"cfg", vc.ReadB(kPitConfig)}};
	for (const auto& [name, address] : kPitCounters) {
		pit[name] = vc.ReadDW(address);
	}
	record["pit"] = std::move(pit);
	record["beeper"] = vc.ReadW(kBeeperFrequency);
	record["cycle_carry"] = runtime.cycleCarry;
	record["base_cycles"] = runtime.baseCycles;
	record["devices"] = CaptureDevices(vc);
	return record;
}

struct SavedScreen {
	std::uint32_t slot;
	tda::TDAState state;
};

struct SavedKeyboard {
	std::uint32_t slot;
	gk::GKeyboardState state;
};

struct SavedButton {
	std::uint32_t slot;
	ButtonDevice::State state;
};

struct SavedDrive {
	std::uint32_t slot;
	DriveDevice::State state;
};

using SavedDevice = std::variant<SavedScreen, SavedKeyboard, SavedButton, SavedDrive>;

// A TR3200 record, decoded whole before any of it is applied, so a bad record never leaves a half-restored Computer.
struct Restorable {
	computer::TR3200State cpu{};
	netcode::ByteBuffer ram;
	netcode::ByteBuffer nvram;
	std::array<std::uint32_t, 4> pitCounters{};
	std::uint8_t pitConfig{0};
	std::uint16_t beeper{0};
	std::uint32_t cycleCarry{0};
	std::uint64_t baseCycles{0};
	std::vector<SavedDevice> devices;
};

std::expected<netcode::ByteBuffer, std::string> DecodeBytes(const json& record, const char* member) {
	auto bytes = netcode::Base64Decode(record.at(member).get<std::string>());
	if (!bytes) {
		return std::unexpected(std::format("'{}': {}", member, bytes.error()));
	}
	return bytes;
}

// None for a Device type this build doesn't save: only that Device's state is dropped.
std::optional<SavedDevice> DecodeDevice(const json& device) {
	const auto slot = device.at("slot").get<std::uint32_t>();
	const auto type = device.at("type").get<std::string>();
	if (type != "screen" && type != "keyboard" && type != "button" && type != "drive") {
		return std::nullopt;
	}
	if (type == "screen") {
		SavedScreen screen{.slot = slot, .state = {}};
		screen.state.buffer_ptr = device.at("buffer_ptr").get<std::uint32_t>();
		screen.state.font_ptr = device.at("font_ptr").get<std::uint32_t>();
		screen.state.vsync_msg = device.at("vsync_msg").get<std::uint16_t>();
		screen.state.a = device.at("a").get<std::uint16_t>();
		screen.state.b = device.at("b").get<std::uint16_t>();
		screen.state.d = device.at("d").get<std::uint16_t>();
		screen.state.e = device.at("e").get<std::uint16_t>();
		screen.state.do_vsync = device.at("do_vsync").get<bool>();
		return screen;
	}
	if (type == "drive") {
		// A record from before the message was saved has none.
		SavedDrive drive{.slot = slot, .state = {}};
		drive.state.message = device.value("message", std::uint16_t{0});
		return drive;
	}
	if (type == "button") {
		SavedButton button{.slot = slot, .state = {}};
		button.state.count = device.at("count").get<std::uint16_t>();
		button.state.message = device.at("message").get<std::uint16_t>();
		return button;
	}
	SavedKeyboard keyboard{.slot = slot, .state = {}};
	keyboard.state.a = device.at("a").get<std::uint16_t>();
	keyboard.state.b = device.at("b").get<std::uint16_t>();
	keyboard.state.c = device.at("c").get<std::uint16_t>();
	for (const auto& key : device.at("keybuffer")) {
		keyboard.state.keybuffer.push_back(key.get<std::uint32_t>());
	}
	keyboard.state.int_msg = device.at("int_msg").get<std::uint16_t>();
	keyboard.state.do_int = device.at("do_int").get<bool>();
	return keyboard;
}

std::expected<Restorable, std::string> DecodeTr3200(const json& record, const std::size_t ramSize) {
	Restorable restorable;
	const json& cpu = record.at("tr3200");
	const auto registers = cpu.at("r").get<std::vector<std::uint32_t>>();
	if (registers.size() != std::size(restorable.cpu.r)) {
		return std::unexpected(std::format("{} registers, not {}", registers.size(), std::size(restorable.cpu.r)));
	}
	std::ranges::copy(registers, restorable.cpu.r);
	restorable.cpu.pc = cpu.at("pc").get<std::uint32_t>();
	restorable.cpu.wait_cycles = cpu.at("wait_cycles").get<unsigned>();
	restorable.cpu.int_msg = cpu.at("int_msg").get<std::uint16_t>();
	restorable.cpu.interrupt = cpu.at("interrupt").get<bool>();
	restorable.cpu.step_mode = cpu.at("step_mode").get<bool>();
	restorable.cpu.skiping = cpu.at("skiping").get<bool>();
	restorable.cpu.sleeping = cpu.at("sleeping").get<bool>();

	auto ram = DecodeBytes(record, "ram");
	if (!ram) {
		return std::unexpected(ram.error());
	}
	if (ram->size() != ramSize) {
		return std::unexpected(std::format("the save has {} bytes of RAM and the Computer {}", ram->size(), ramSize));
	}
	restorable.ram = std::move(*ram);
	auto nvram = DecodeBytes(record, "nvram");
	if (!nvram) {
		return std::unexpected(nvram.error());
	}
	restorable.nvram = std::move(*nvram);

	const json& pit = record.at("pit");
	for (std::size_t i = 0; i < kPitCounters.size(); ++i) {
		restorable.pitCounters[i] = pit.at(kPitCounters[i].name).get<std::uint32_t>();
	}
	restorable.pitConfig = pit.at("cfg").get<std::uint8_t>();
	restorable.beeper = record.at("beeper").get<std::uint16_t>();
	restorable.cycleCarry = record.at("cycle_carry").get<std::uint32_t>();
	restorable.baseCycles = record.at("base_cycles").get<std::uint64_t>();
	for (const auto& device : record.at("devices")) {
		if (auto decoded = DecodeDevice(device)) {
			restorable.devices.push_back(std::move(*decoded));
		}
	}
	return restorable;
}

// Writes a decoded record over a Computer that has just powered on, in the order that keeps each part: RAM and the CPU
// first, then the Devices (On() reset them), the PIT, NVRAM and the Beeper, then the cycle counts. The RNG restarts
// at its default seed and the RTC reads the host's clock, accepted losses.
void Apply(const flecs::entity e, ComputerRuntime& runtime, Restorable& saved) {
	computer::VComputer& vc = *runtime.libraryComputer;
	std::ranges::copy(saved.ram, vc.Ram());
	vc.SetState(&saved.cpu, sizeof(saved.cpu));
	for (auto& device : saved.devices) {
		std::visit(
			[&](auto& savedDevice) {
				using Saved = std::decay_t<decltype(savedDevice)>;
				using Library = std::conditional_t<
					std::is_same_v<Saved, SavedScreen>,
					tda::TDADev,
					std::conditional_t<
						std::is_same_v<Saved, SavedButton>,
						ButtonDevice,
						std::conditional_t<std::is_same_v<Saved, SavedDrive>, DriveDevice, gk::GKeyboardDev>>>;
				const auto plugged = vc.GetDevice(savedDevice.slot);
				if (auto* library = dynamic_cast<Library*>(plugged.get())) {
					library->SetState(&savedDevice.state, sizeof(savedDevice.state));
					return;
				}
				engine::ecs::Log(e.world()).warn(
					"[Computer] '{}' has no {} in slot {} now; that Device's saved state is dropped",
					EntityPath(e),
					std::is_same_v<Saved, SavedScreen> ? "Screen"
					: std::is_same_v<Saved, SavedButton> ? "Button"
					: std::is_same_v<Saved, SavedDrive> ? "Drive"
					: "Keyboard",
					savedDevice.slot
				);
			},
			device
		);
	}
	for (std::size_t i = 0; i < kPitCounters.size(); ++i) {
		vc.WriteDW(kPitCounters[i].address, saved.pitCounters[i]);
	}
	vc.WriteB(kPitConfig, saved.pitConfig);
	std::istringstream nvram(std::string(saved.nvram.begin(), saved.nvram.end()), std::ios::binary);
	vc.LoadNVRAM(nvram);
	vc.WriteW(kBeeperFrequency, saved.beeper);
	runtime.cycleCarry = saved.cycleCarry;
	runtime.baseCycles = saved.baseCycles;
}

// Why `record` can't be applied to the Computer `authored` booted from `rom`, if it can't, before its CPU state is
// looked at.
std::optional<std::string>
Mismatch(const json& record, const Computer& authored, const std::span<const std::uint8_t> rom) {
	const auto cpu = record.at("cpu").get<std::string>();
	if (cpu != CpuName(authored.cpu)) {
		return std::format("the save has a {} and the Computer is a {}", cpu, CpuName(authored.cpu));
	}
	const json& savedRom = record.at("rom");
	const auto savedPath = savedRom.at("path").get<std::string>();
	if (savedPath != authored.rom) {
		return std::format("its ROM was {} at the save and is {} now", savedPath, authored.rom);
	}
	if (savedRom != RomIdentity(authored.rom, rom)) {
		return std::format("its ROM {} changed since the save", authored.rom);
	}
	return std::nullopt;
}

} // namespace

std::optional<json> RecordComputer(const flecs::entity computer) {
	if (const auto* carried = computer.try_get<CarriedComputerRecord>()) {
		return std::optional<json>{std::in_place, carried->record};
	}
	const auto* authored = computer.try_get<Computer>();
	const auto* runtime = computer.try_get<ComputerRuntime>();
	if (authored != nullptr && runtime != nullptr && runtime->libraryComputer) {
		return Capture(*authored, *runtime);
	}
	if (const auto* pending = computer.try_get<PendingComputerRecord>()) {
		return std::optional<json>{std::in_place, pending->record};
	}
	return std::nullopt;
}

void RestoreComputer(
	const flecs::entity computer,
	const Computer& authored,
	ComputerRuntime& runtime,
	nlohmann::json record
) {
	auto log = engine::ecs::Log(computer.world());
	try {
		if (const auto mismatch = Mismatch(record, authored, runtime.rom)) {
			log.warn("[Computer] '{}' cold-booted: {}", EntityPath(computer), *mismatch);
			return;
		}
		if (authored.cpu == Cpu::dcpu16n) {
			log.warn(
				"[Computer] '{}' cold-booted: the library can't restore a DCPU-16N yet, so its saved state is kept for "
				"when it can",
				EntityPath(computer)
			);
			computer.set<CarriedComputerRecord>({std::move(record)});
			return;
		}
		auto restorable = DecodeTr3200(record, runtime.libraryComputer->RamSize());
		if (!restorable) {
			log.warn("[Computer] '{}' cold-booted: its saved state doesn't fit: {}", EntityPath(computer), restorable.error());
			return;
		}
		Apply(computer, runtime, *restorable);
	}
	catch (const json::exception& error) {
		log.warn("[Computer] '{}' cold-booted: its saved state doesn't decode: {}", EntityPath(computer), error.what());
	}
}

} // namespace trillek::computers
