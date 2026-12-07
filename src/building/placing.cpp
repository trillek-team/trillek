#include "building/placing.hpp"

#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <limits>
#include <optional>

#include <glm/gtc/quaternion.hpp>

#include "avatar/avatar_module.hpp"
#include "building/connectivity.hpp"
#include "building/overlap.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "netcode/commands.hpp"

namespace trillek::building {

namespace {

using engine::spatial::Transform;

// The first filled Cell of the Structure posed at `pose`, with `cells`, that `box` overlaps, as the Part child filling
// it. Only the Cells around the box are looked at, so the cost follows the box, not the Structure's size.
flecs::entity_t FindOverlappedPart(const StructurePose& pose, const CellMap& cells, const aim::Box& box) {
	glm::vec3 low{std::numeric_limits<float>::max()};
	glm::vec3 high{std::numeric_limits<float>::lowest()};
	for (const float x : {-1.0F, 1.0F}) {
		for (const float y : {-1.0F, 1.0F}) {
			for (const float z : {-1.0F, 1.0F}) {
				const glm::vec3 corner =
					WorldToGrid(pose, box.center + box.rotation * (box.halfExtents * glm::vec3{x, y, z}));
				low = glm::min(low, corner);
				high = glm::max(high, corner);
			}
		}
	}
	const Cell first = NearestCell(low);
	const Cell last = NearestCell(high);
	flecs::entity_t found = 0;
	ForEachCell(first, {last.x - first.x + 1, last.y - first.y + 1, last.z - first.z + 1}, [&](const Cell& cell) {
		if (found != 0) {
			return;
		}
		// A Part counts as its whole Cells, so each filled Cell is tested as a cube.
		if (const auto part = cells.parts.find(cell);
			part != cells.parts.end() && BoxesOverlap(box, PartBox(pose, cell, {1, 1, 1}))) {
			found = part->second;
		}
	});
	return found;
}

// The first Part of any Structure but `own`, or Avatar, `box` overlaps, described for a refusal. A Part counts as its
// whole Cells, whatever its collider.
std::optional<std::string> FindOverlap(const flecs::world& world, const aim::Box& box, const flecs::entity own = {}) {
	std::optional<std::string> found;
	world.each(world.id<Structure>(), [&](const flecs::entity structure) {
		const auto* pose = structure.try_get<StructurePose>();
		const auto* cells = structure.try_get<CellMap>();
		if (found || structure == own || structure.has(flecs::Prefab) || pose == nullptr || cells == nullptr) {
			return;
		}
		if (const flecs::entity_t part = FindOverlappedPart(*pose, *cells, box); part != 0) {
			found = std::format("it overlaps Part {}/{}", structure.name().c_str(), world.entity(part).name().c_str());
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

// The aimed Part of a PlacePart or RemovePart, as found in its Structure.
struct Aimed {
	flecs::entity structure;
	StructurePose pose;
	PartEntry entry;
	PartType type;
	Cell footprint;
};

// Check 1: the Structure and the Part at `anchor` exist.
std::expected<Aimed, std::string> FindAimed(const flecs::world& world, const netcode::NetworkId id, const Cell& anchor) {
	const flecs::entity structure = FindStructure(world, id);
	const auto* pose = structure ? structure.try_get<StructurePose>() : nullptr;
	if (pose == nullptr) {
		return std::unexpected(std::format("there is no Structure with Network Id {}", id.value));
	}
	const auto entry = FindEntry(structure, anchor);
	const flecs::entity prefab = entry ? FindPartPrefab(world, entry->type) : flecs::entity{};
	if (!prefab) {
		return std::unexpected(std::format("{} has no Part at {}", structure.name().c_str(), PartName(anchor)));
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
	if (!WithinNudgeLimit(command.offset)) {
		return std::unexpected(std::format(
			"a Nudge of ({}, {}, {}) is past {} Cells", command.offset.x, command.offset.y, command.offset.z, kMaxNudge
		));
	}
	placed.anchor = placed.anchor + command.offset;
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

// Part of check 6: a Connection Point of `placed`, of type `type`, meets one of a Part of `structure` beside it.
std::expected<void, std::string> CheckJoins(const flecs::entity structure, const PartEntry& placed, const PartType& type) {
	constexpr std::array<Cell, 6> kSteps{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
	const flecs::world world = structure.world();
	const auto* cells = structure.try_get<CellMap>();
	bool joins = false;
	ForEachCell(placed.anchor, OrientedFootprint(type.footprint, placed.orientation), [&](const Cell& cell) {
		for (const Cell& step : kSteps) {
			if (joins || cells == nullptr) {
				return;
			}
			const auto beside = cells->parts.find(cell + step);
			if (beside == cells->parts.end()) {
				continue;
			}
			const auto entry = EntryOf(world.entity(beside->second));
			const flecs::entity prefab = entry ? FindPartPrefab(world, entry->type) : flecs::entity{};
			joins = prefab && PartsJoined(placed, type, *entry, prefab.get<PartType>());
		}
	});
	if (!joins) {
		return std::unexpected(std::format("it joins no Part of {} where it is nudged", structure.name().c_str()));
	}
	return {};
}

// Checks 3 and 4: what to place is valid, and where it snaps.
std::expected<PartEntry, std::string> SnapChecked(const flecs::world& world, const Aimed& aimed, const PlacePart& command) {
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
	return Snap(aimed, type, command);
}

} // namespace

std::expected<void, std::string> CheckPartInRange(
	const flecs::entity user,
	const netcode::NetworkId structureId,
	const Cell& anchor,
	const std::function<std::expected<void, std::string>(flecs::entity, flecs::entity)>& kindCheck
) {
	const flecs::world world = WorldOf(user.world());
	const flecs::entity structure = FindStructure(world, structureId);
	if (!structure) {
		return std::unexpected(std::format("there is no Structure with Network Id {}", structureId.value));
	}
	const flecs::entity part = FindPart(structure, anchor);
	if (!part) {
		return std::unexpected(std::format("{} has no Part at {}", structure.name().c_str(), PartName(anchor)));
	}
	if (kindCheck) {
		if (auto kind = kindCheck(structure, part); !kind) {
			return kind;
		}
	}
	const auto box = PartBoxOf(part);
	if (!box) {
		return std::unexpected(std::format("{}/{} has no box", structure.name().c_str(), part.name().c_str()));
	}
	return CheckRange(user, *box);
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

bool WithinNudgeLimit(const Cell& offset) {
	return std::abs(offset.x) <= kMaxNudge && std::abs(offset.y) <= kMaxNudge && std::abs(offset.z) <= kMaxNudge;
}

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

std::optional<PartEntry> SnapPlacement(const flecs::world& world, const PlacePart& command) {
	const auto aimed = FindAimed(world, command.structure, command.anchor);
	if (!aimed) {
		return std::nullopt;
	}
	auto placed = SnapChecked(world, *aimed, command);
	return placed ? std::optional<PartEntry>{std::move(*placed)} : std::nullopt;
}

std::expected<PartEntry, std::string> CheckPlacePart(const flecs::entity placer, const PlacePart& command) {
	const flecs::world world = WorldOf(placer.world());
	const auto aimed = FindAimed(world, command.structure, command.anchor);
	if (!aimed) {
		return std::unexpected(aimed.error());
	}
	// 2. Range to the aimed Part.
	if (auto inRange = CheckRange(placer, PartBox(aimed->pose, aimed->entry.anchor, aimed->footprint)); !inRange) {
		return std::unexpected(std::move(inRange.error()));
	}
	// 3 and 4. What to place, and where it snaps.
	auto placed = SnapChecked(world, *aimed, command);
	if (!placed) {
		return placed;
	}
	const flecs::entity prefab = FindPartPrefab(world, command.type);
	const Cell footprint = OrientedFootprint(prefab.get<PartType>().footprint, command.orientation);
	if (auto free = CheckCellsFree(aimed->structure, placed->anchor, footprint); !free) {
		return std::unexpected(std::move(free.error()));
	}
	// 6. Nudged, it is in reach and still joins the Structure.
	if (command.offset != Cell{}) {
		if (auto inRange = CheckRange(placer, PartBox(aimed->pose, placed->anchor, footprint)); !inRange) {
			return std::unexpected(std::move(inRange.error()));
		}
		if (auto joins = CheckJoins(aimed->structure, *placed, prefab.get<PartType>()); !joins) {
			return std::unexpected(std::move(joins.error()));
		}
	}
	// 7. No other Structure's Part and no Avatar.
	if (auto overlap = FindOverlap(world, PartBox(aimed->pose, placed->anchor, footprint), aimed->structure)) {
		return std::unexpected(std::move(*overlap));
	}
	return placed;
}

std::expected<void, std::string> CheckRemovePart(const flecs::entity placer, const RemovePart& command, RemoveMemo* memo) {
	const flecs::world world = WorldOf(placer.world());
	const auto aimed = FindAimed(world, command.structure, command.anchor);
	if (!aimed) {
		return std::unexpected(aimed.error());
	}
	if (auto inRange = CheckRange(placer, PartBox(aimed->pose, aimed->entry.anchor, aimed->footprint)); !inRange) {
		return inRange;
	}
	const auto lookup = [&world](const std::string_view type) -> const PartType* {
		const flecs::entity prefab = FindPartPrefab(world, type);
		return prefab ? &prefab.get<PartType>() : nullptr;
	};
	const auto& parts = aimed->structure.get<PartList>().parts;
	std::shared_ptr<const RemovalCheck> check;
	if (memo == nullptr) {
		check = std::make_shared<const RemovalCheck>(parts, lookup);
	}
	else if (memo->check == nullptr || memo->structure != aimed->structure.id() || memo->partCount != parts.size()) {
		*memo = {
			.structure = aimed->structure.id(),
			.partCount = parts.size(),
			.check = std::make_shared<const RemovalCheck>(parts, lookup),
		};
	}
	const bool stays = (memo != nullptr ? memo->check : check)->Stays(command.anchor);
	if (!stays) {
		return std::unexpected(
			command.anchor == kRootAnchor ? "the Root Part goes last" : "it would cut Parts off from the Root Part"
		);
	}
	return {};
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
		.member("connectionPoint", &PlacePart::connectionPoint)
		.member("offset", &PlacePart::offset);
	world.component<RemovePart>().member("structure", &RemovePart::structure).member("anchor", &RemovePart::anchor);
	netcode::RegisterCommand<PlaceRoot>(world, "place_root", netcode::CommandKind::Action);
	netcode::RegisterCommand<PlacePart>(world, "place_part", netcode::CommandKind::Action);
	netcode::RegisterCommand<RemovePart>(world, "remove_part", netcode::CommandKind::Action);
}

} // namespace trillek::building
