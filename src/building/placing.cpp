#include "building/placing.hpp"

#include <cmath>
#include <format>
#include <optional>

#include <glm/gtc/quaternion.hpp>

#include "avatar/avatar_module.hpp"
#include "building/overlap.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "netcode/commands.hpp"

namespace trillek::building {

namespace {

using engine::spatial::Transform;

// How far apart two Connection Points can be and still meet, in meters, and two directions and still face.
constexpr float kMeetTolerance = 1e-3F;

// The world-space box of `structure`'s Part `entry`, or none when its Part type has no Part prefab.
std::optional<aim::Box> EntryBox(const flecs::world& world, const flecs::entity structure, const PartEntry& entry) {
	const flecs::entity prefab = FindPartPrefab(world, entry.type);
	if (!prefab) {
		return std::nullopt;
	}
	const Cell footprint = OrientedFootprint(prefab.get<PartType>().footprint, entry.orientation);
	return PartBox(structure.get<StructurePose>(), entry.anchor, footprint);
}

// The first Part of any Structure but `own`, or Avatar, `box` overlaps, described for a refusal. A Part counts as its
// whole Cells, whatever its collider.
std::optional<std::string> FindOverlap(const flecs::world& world, const aim::Box& box, const flecs::entity own = {}) {
	std::optional<std::string> found;
	world.each(world.id<Structure>(), [&](const flecs::entity structure) {
		const auto* list = structure.try_get<PartList>();
		if (found || structure == own || structure.has(flecs::Prefab) || list == nullptr
			|| !structure.has<StructurePose>()) {
			return;
		}
		for (const PartEntry& entry : list->parts) {
			if (const auto partBox = EntryBox(world, structure, entry); partBox && BoxesOverlap(box, *partBox)) {
				found = std::format("it overlaps Part {}/{}", structure.name().c_str(), PartName(entry.anchor));
				return;
			}
		}
	});
	world.each(world.id<avatar::Avatar>(), [&](const flecs::entity avatar) {
		if (found || avatar.has(flecs::Prefab)) {
			return;
		}
		if (const auto capsule = aim::CapsuleOf(avatar); capsule && BoxOverlapsCapsule(box, *capsule)) {
			found = std::format("it overlaps Avatar {}", avatar.name().c_str());
		}
	});
	return found;
}

std::expected<void, std::string> CheckRange(const flecs::entity placer, const aim::Box& box) {
	const auto* range = placer.try_get<aim::InteractionRange>();
	const auto* standing = placer.try_get<Transform>();
	if (range == nullptr || standing == nullptr
		|| !aim::WithinInteractionRange(*range, aim::EyePosition(*range, standing->position), box)) {
		return std::unexpected("it is out of the placer's Interaction Range");
	}
	return {};
}

// The aimed Part's Connection Point on `face`, from the Part's center along the grid, or none.
std::optional<ConnectionPoint> TargetPoint(const PartType& type, const PartEntry& entry, const Face face) {
	const glm::vec3 normal = FaceNormal(face);
	const glm::vec3 size = CellCenter(OrientedFootprint(type.footprint, entry.orientation));
	const float faceDistance = glm::dot(size, glm::abs(normal)) * 0.5F;
	for (const ConnectionPoint& point : OrientedConnectionPoints(type, entry.orientation)) {
		if (glm::length(point.direction - normal) < kMeetTolerance
			&& std::abs(glm::dot(point.position, normal) - faceDistance) < kMeetTolerance) {
			return point;
		}
	}
	return std::nullopt;
}

// The aimed Part of a PlacePart, as found in its Structure.
struct Aimed {
	flecs::entity structure;
	StructurePose pose;
	PartEntry entry;
	PartType type;
	Cell footprint;
};

// Check 1: the Structure and the aimed Part exist.
std::expected<Aimed, std::string> FindAimed(const flecs::world& world, const PlacePart& command) {
	const flecs::entity structure = FindStructure(world, command.structure);
	const auto* pose = structure ? structure.try_get<StructurePose>() : nullptr;
	if (pose == nullptr) {
		return std::unexpected(std::format("there is no Structure with Network Id {}", command.structure.value));
	}
	const auto entry = FindEntry(structure, command.anchor);
	const flecs::entity prefab = entry ? FindPartPrefab(world, entry->type) : flecs::entity{};
	if (!prefab) {
		return std::unexpected(std::format("{} has no Part at {}", structure.name().c_str(), PartName(command.anchor)));
	}
	const PartType& type = prefab.get<PartType>();
	return Aimed{
		.structure = structure,
		.pose = *pose,
		.entry = *entry,
		.type = type,
		.footprint = OrientedFootprint(type.footprint, entry->orientation),
	};
}

// Check 4: the aimed face has a Connection Point and the attaching one meets it, and so where the new Part goes.
std::expected<PartEntry, std::string> Snap(const Aimed& aimed, const PartType& type, const PlacePart& command) {
	const auto target = TargetPoint(aimed.type, aimed.entry, command.face);
	if (!target) {
		return std::unexpected(std::format(
			"the {} face of {}/{} has no Connection Point",
			FaceName(command.face),
			aimed.structure.name().c_str(),
			PartName(aimed.entry.anchor)
		));
	}
	const ConnectionPoint attaching = OrientedConnectionPoints(type, command.orientation)[command.connectionPoint];
	if (glm::length(attaching.direction + target->direction) > kMeetTolerance) {
		return std::unexpected(std::format(
			"Connection Point {} of '{}' in orientation {} doesn't face the {} face",
			command.connectionPoint,
			command.type,
			command.orientation,
			FaceName(command.face)
		));
	}
	const glm::vec3 meeting = PartCenter(aimed.entry.anchor, aimed.footprint) + target->position;
	const Cell footprint = OrientedFootprint(type.footprint, command.orientation);
	const glm::vec3 lowest = meeting - attaching.position - (CellCenter(footprint) - glm::vec3{1.0F}) * 0.5F;
	PartEntry placed{.type = command.type, .anchor = NearestCell(lowest), .orientation = command.orientation};
	if (glm::length(PartCenter(placed.anchor, footprint) + attaching.position - meeting) > kMeetTolerance) {
		return std::unexpected(std::format(
			"Connection Point {} of '{}' can't meet the {} face with the Part on whole Cells",
			command.connectionPoint,
			command.type,
			FaceName(command.face)
		));
	}
	return placed;
}

// Check 5: the Cells of `footprint` from `anchor` are free in `structure`.
std::expected<void, std::string> CheckCellsFree(const flecs::entity structure, const Cell& anchor, const Cell& footprint) {
	const auto* cells = structure.try_get<CellMap>();
	std::optional<Cell> filled;
	ForEachCell(anchor, footprint, [&](const Cell& cell) {
		if (!filled && cells != nullptr && cells->parts.contains(cell)) {
			filled = cell;
		}
	});
	if (filled) {
		return std::unexpected(std::format("{} already fills Cell {}", structure.name().c_str(), PartName(*filled)));
	}
	return {};
}

} // namespace

glm::vec3 RootCellCenter(const PlaceRoot& command) { return command.position + glm::vec3{0.0F, 0.5F, 0.0F}; }

aim::Box RootBox(const PlaceRoot& command) {
	return {
		.center = RootCellCenter(command),
		.halfExtents = glm::vec3{0.5F},
		.rotation = glm::angleAxis(command.yaw, glm::vec3{0.0F, 1.0F, 0.0F}),
	};
}

std::expected<void, std::string> CheckPlaceRoot(const flecs::entity placer, const PlaceRoot& command) {
	const flecs::world world = WorldOf(placer.world());
	const aim::Box box = RootBox(command);
	if (auto inRange = CheckRange(placer, box); !inRange) {
		return inRange;
	}
	if (!FindPartPrefab(world, kRootPartType)) {
		return std::unexpected(std::format("Part type '{}' has no Part prefab", kRootPartType));
	}
	if (auto overlap = FindOverlap(world, box)) {
		return std::unexpected(std::move(*overlap));
	}
	return {};
}

std::expected<PartEntry, std::string> CheckPlacePart(const flecs::entity placer, const PlacePart& command) {
	const flecs::world world = WorldOf(placer.world());
	const auto aimed = FindAimed(world, command);
	if (!aimed) {
		return std::unexpected(aimed.error());
	}
	// 2. Range to the aimed Part.
	if (auto inRange = CheckRange(placer, PartBox(aimed->pose, aimed->entry.anchor, aimed->footprint)); !inRange) {
		return std::unexpected(std::move(inRange.error()));
	}
	// 3. What to place.
	const flecs::entity prefab = FindPartPrefab(world, command.type);
	if (!prefab) {
		return std::unexpected(std::format("Part type '{}' has no Part prefab", command.type));
	}
	const PartType& type = prefab.get<PartType>();
	if (command.orientation >= kOrientationCount || command.connectionPoint >= type.connectionPoints.size()) {
		return std::unexpected(std::format(
			"Part type '{}' has no orientation {} or no Connection Point {}",
			command.type,
			command.orientation,
			command.connectionPoint
		));
	}
	auto placed = Snap(*aimed, type, command);
	if (!placed) {
		return placed;
	}
	const Cell footprint = OrientedFootprint(type.footprint, command.orientation);
	if (auto free = CheckCellsFree(aimed->structure, placed->anchor, footprint); !free) {
		return std::unexpected(std::move(free.error()));
	}
	// 6. No other Structure's Part and no Avatar.
	if (auto overlap = FindOverlap(world, PartBox(aimed->pose, placed->anchor, footprint), aimed->structure)) {
		return std::unexpected(std::move(*overlap));
	}
	return placed;
}

Face AimedFace(const StructurePose& pose, const PartEntry& entry, const Cell& orientedFootprint, const glm::vec3 hit) {
	const glm::vec3 halfExtents = CellCenter(orientedFootprint) * 0.5F;
	const glm::vec3 local = (WorldToGrid(pose, hit) - PartCenter(entry.anchor, orientedFootprint)) / halfExtents;
	const glm::vec3 size = glm::abs(local);
	if (size.x >= size.y && size.x >= size.z) {
		return local.x >= 0.0F ? Face::Right : Face::Left;
	}
	if (size.y >= size.z) {
		return local.y >= 0.0F ? Face::Top : Face::Bottom;
	}
	return local.z >= 0.0F ? Face::Back : Face::Front;
}

void RegisterPlacing(flecs::world& world) {
	world.component<Face>()
		.constant("Top", Face::Top)
		.constant("Bottom", Face::Bottom)
		.constant("Right", Face::Right)
		.constant("Left", Face::Left)
		.constant("Front", Face::Front)
		.constant("Back", Face::Back);
	world.component<PlaceRoot>().member("position", &PlaceRoot::position).member("yaw", &PlaceRoot::yaw);
	world.component<PlacePart>()
		.member("structure", &PlacePart::structure)
		.member("anchor", &PlacePart::anchor)
		.member("face", &PlacePart::face)
		.member("type", &PlacePart::type)
		.member("orientation", &PlacePart::orientation)
		.member("connectionPoint", &PlacePart::connectionPoint);
	netcode::RegisterCommand<PlaceRoot>(world, "place_root", netcode::CommandKind::Action);
	netcode::RegisterCommand<PlacePart>(world, "place_part", netcode::CommandKind::Action);
}

} // namespace trillek::building
