#pragma once

#include <cstdint>
#include <string>

#include <flecs.h>

namespace trillek::computers {

// The CPU a Computer runs. A closed set fixed by the vcomputer library; crosses JSON as "tr3200" or "dcpu16n".
enum class Cpu { tr3200, dcpu16n };

// A Computer as level data authors it: its CPU, its ROM (an asset-relative path to a raw image of at most 32 KiB) and
// its RAM size in bytes. Booted once by the ComputerServerModule, which then adds ComputerRuntime or ComputerFault.
struct Computer {
	Cpu cpu{Cpu::tr3200};
	std::string rom;
	std::uint32_t ramSize{128U * 1024U};
};

// The Computer slot a Device connects to, 0 to 31.
struct DeviceSlot {
	std::uint32_t slot{0};
};

// Relationship from a Device to its Computer: an exclusive pair (WiredTo, computer). The Computer finds its Devices by
// querying the pair and holds no list of them.
struct WiredTo {};

// Level data's "wired_to": the name of the Computer among the Device's siblings. The Computer Module resolves it to
// the WiredTo pair once the level's entities exist, then removes it.
struct WiredToSibling {
	std::string name;
};

// An entity's path for a log line, without the leading separator: "HangarSceneRoot::bob::head".
[[nodiscard]] std::string EntityPath(flecs::entity e);

// Flecs module for both worlds that registers the Computer and Device components, including each Device type's (the
// Screen, the Keyboard, the Drive, the Button and the Door controller), with their level loaders, and wires each Device to its Computer. It also
// registers Focus (focus.hpp): its components and its Commands. It runs no Computer: booting, stepping and the Device
// ticks are the ComputerServerModule's, imported only into a Server's world. Imports core and NetcodeModule, and
// registers its level loaders when the Framework's LevelModule is present.
class ComputerModule {
public:
	explicit ComputerModule(flecs::world& world);
};

} // namespace trillek::computers
