#include "computers/client/focus_camera.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <vector>

#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/computer_module.hpp"
#include "computers/keyboard.hpp"
#include "computers/screen.hpp"

namespace trillek::computers {

namespace {

// The Screen model's face (models/vidstand/vidstand_screen.obj) in the Screen entity's own space: its middle, the
// direction it faces (tilted back a little) and its height.
constexpr glm::vec3 kFaceCenter{0.0F, 0.957F, 0.105F};
constexpr glm::vec3 kFaceNormal{0.0F, 0.1198F, 0.9928F};
constexpr float kFaceHeight = 0.296F;
// How much of the view's height the face fills.
constexpr float kFaceFill = 0.7F;

struct SlottedScreen {
	flecs::entity screen;
	std::uint32_t slot{0};
};

bool IsDevice(const flecs::entity e) { return e.has<Screen>() || e.has<Keyboard>(); }

std::vector<flecs::entity> DevicesOf(const flecs::entity part) {
	std::vector<flecs::entity> devices;
	part.children([&](const flecs::entity child) {
		if (IsDevice(child)) {
			devices.push_back(child);
		}
	});
	return devices;
}

// The Computer `keyboard` is wired to: its own (authored) WiredTo, else the Computer of the Part a Wire joins its Part
// to. A null entity when there is none.
flecs::entity ComputerOfKeyboard(const flecs::entity keyboard) {
	if (const flecs::entity computer = keyboard.target<WiredTo>()) {
		return computer;
	}
	const flecs::entity part = keyboard.parent();
	const auto entry = building::EntryOf(part);
	const flecs::entity structure = entry ? part.parent() : flecs::entity{};
	const auto* list = structure ? structure.try_get<building::WireList>() : nullptr;
	if (list == nullptr) {
		return {};
	}
	for (const building::WireEntry& wire : list->wires) {
		const bool isA = wire.a == entry->anchor;
		if (!isA && wire.b != entry->anchor) {
			continue;
		}
		if (const flecs::entity computer = building::ComputerOf(building::FindPart(structure, isA ? wire.b : wire.a))) {
			return computer;
		}
	}
	return {};
}

} // namespace

flecs::entity FindFocusScreen(const flecs::entity keyboard) {
	const flecs::entity computer = ComputerOfKeyboard(keyboard);
	if (!computer) {
		return {};
	}
	std::vector<SlottedScreen> screens;
	std::set<std::uint32_t> taken;
	// What the prefabs authored: Devices with a slot and the (WiredTo, computer) pair.
	computer.world().query_builder<const DeviceSlot>().with<WiredTo>(computer).build().each(
		[&](const flecs::entity device, const DeviceSlot& slot) {
			taken.insert(slot.slot);
			if (device.has<Screen>()) {
				screens.push_back({device, slot.slot});
			}
		}
	);
	// What Wires plug in, in list order.
	const flecs::entity computerPart = computer.parent();
	const auto computerEntry = building::EntryOf(computerPart);
	const flecs::entity structure = computerEntry ? computerPart.parent() : flecs::entity{};
	const auto* list = structure ? structure.try_get<building::WireList>() : nullptr;
	if (list != nullptr) {
		for (const building::WireEntry& wire : list->wires) {
			if (wire.a != computerEntry->anchor && wire.b != computerEntry->anchor) {
				continue;
			}
			const flecs::entity devicePart =
				building::FindPart(structure, wire.a == computerEntry->anchor ? wire.b : wire.a);
			if (!devicePart || building::WireKindOf(devicePart) != building::WireKind::Device) {
				continue;
			}
			for (const flecs::entity device : DevicesOf(devicePart)) {
				if (device.target<WiredTo>()) {
					continue;
				}
				const auto slot = building::LowestFreeSlot(taken);
				if (!slot) {
					break;
				}
				taken.insert(*slot);
				if (device.has<Screen>()) {
					screens.push_back({device, *slot});
				}
			}
		}
	}
	const auto lowest = std::ranges::min_element(screens, {}, &SlottedScreen::slot);
	return lowest == screens.end() ? flecs::entity{} : lowest->screen;
}

CameraPose FrameScreen(const glm::mat4& screenWorld, const float fovDegrees) {
	const glm::vec3 center = glm::vec3(screenWorld * glm::vec4(kFaceCenter, 1.0F));
	const glm::vec3 normal = glm::normalize(glm::vec3(screenWorld * glm::vec4(kFaceNormal, 0.0F)));
	const float halfFov = glm::radians(fovDegrees) / 2.0F;
	const float distance = kFaceHeight / (2.0F * std::tan(halfFov) * kFaceFill);
	const glm::vec3 look = -normal;
	return {
		.position = center + normal * distance,
		.yaw = std::atan2(-look.x, -look.z),
		.pitch = std::asin(std::clamp(look.y, -1.0F, 1.0F)),
	};
}

} // namespace trillek::computers
