#include "building/client/build_mode_module.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include "aim/client/aim_client_module.hpp"
#include "aim/client/highlight.hpp"
#include "building/building_module.hpp"
#include "building/client/remove_mode_module.hpp"
#include "building/client/wire_mode_module.hpp"
#include "building/orientation.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"
#include "computers/focus.hpp"
#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/client/input_gate.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::building {

namespace {

using engine::input::InputState;
namespace KeyCode = engine::input::KeyCode;

constexpr std::array<int, kPartTypeKeyCount> kPartTypeKeys{
	KeyCode::Key1, KeyCode::Key2, KeyCode::Key3, KeyCode::Key4, KeyCode::Key5, KeyCode::Key6, KeyCode::Key7,
};
static_assert(kPartTypeKeyCount <= kPartTypes.size());

bool IsLevelEntity(flecs::entity entity) {
	for (; entity; entity = entity.parent()) {
		if (entity.has<levels::LevelRoot>()) {
			return true;
		}
	}
	return false;
}

bool RootSelected(const BuildMode& mode) { return kPartTypes[mode.selected] == kRootPartType; }

// How many Connection Points the selected Part type has, 0 when it has no Part prefab.
std::uint32_t SelectedConnectionPoints(const flecs::world& world, const BuildMode& mode) {
	const flecs::entity prefab = FindPartPrefab(world, kPartTypes[mode.selected]);
	return prefab ? static_cast<std::uint32_t>(prefab.get<PartType>().connectionPoints.size()) : 0U;
}

float SnappedYaw(const float viewYaw) { return std::round(viewYaw / kRootYawStep) * kRootYawStep; }

float YawStepsTurn(const BuildMode& mode) { return static_cast<float>(mode.yawSteps) * kRootYawStep; }

Cell Negated(const Cell& cell) { return {-cell.x, -cell.y, -cell.z}; }

// The selected Part type attached by `mode`'s attach and spin to `where`'s aimed face, keeping `where`'s Structure,
// anchor, face and Nudge; none when the type has no Part prefab or Connection Points, or the attaching one is off the
// grid's axes.
std::optional<PlacePart> PartOn(const flecs::world& world, const BuildMode& mode, PlacePart where) {
	const flecs::entity prefab = FindPartPrefab(world, kPartTypes[mode.selected]);
	const auto* type = prefab ? &prefab.get<PartType>() : nullptr;
	if (type == nullptr || type->connectionPoints.empty()) {
		return std::nullopt;
	}
	const std::uint32_t attach = mode.attach % static_cast<std::uint32_t>(type->connectionPoints.size());
	const auto orientation = OrientationFacing(type->connectionPoints[attach].direction, where.face, mode.spin);
	if (!orientation) {
		return std::nullopt;
	}
	where.type = std::string(kPartTypes[mode.selected]);
	where.orientation = *orientation;
	where.connectionPoint = attach;
	return where;
}

// Releases a Hold that no longer fits: its aimed Part is gone, or the selection is no longer of its kind.
void ReleaseStaleHold(const flecs::world& world, BuildMode& mode) {
	if (!mode.hold.active) {
		return;
	}
	const bool kindChanged = mode.hold.ofRoot != RootSelected(mode);
	const bool partGone = !mode.hold.ofRoot
		&& !FindEntry(FindStructure(world, mode.hold.part.structure), mode.hold.part.anchor).has_value();
	if (kindChanged || partGone) {
		mode.hold.active = false;
	}
}

void Place(const flecs::entity avatar, BuildMode& mode) {
	const flecs::world world = avatar.world();
	bool sent = false;
	if (RootSelected(mode)) {
		if (const auto command = RootPlacement(world, mode, avatar.get<movement::ViewAngles>().yaw)) {
			sent = SendPlaceRoot(avatar, *command);
		}
	}
	else if (const auto command = PartPlacement(world, mode)) {
		sent = SendPlacePart(avatar, *command);
	}
	if (sent) {
		mode.hold.active = false;
	}
}

// The order F turns the way a held Part attaches, as the Player sees it: down, then around them, then up.
constexpr std::array<Nudge, 6> kFlipOrder{Nudge::Down, Nudge::Forward, Nudge::Right, Nudge::Up, Nudge::Back, Nudge::Left};

// The face whose outward normal is opposite `toward`, a unit Cell: the face a Part attaching toward it meets.
Face FaceMeeting(const Cell& toward) {
	for (const Face face : kFaces) {
		if (glm::length(FaceNormal(face) + CellCenter(toward)) < 1e-3F) {
			return face;
		}
	}
	return Face::Top;
}

// The anchor of the Part of `structure` filling `cell`, or none when it is empty.
std::optional<Cell> AnchorFilling(const flecs::entity structure, const Cell& cell) {
	const auto* cells = structure.try_get<CellMap>();
	if (cells == nullptr) {
		return std::nullopt;
	}
	const auto found = cells->parts.find(cell);
	if (found == cells->parts.end()) {
		return std::nullopt;
	}
	const auto entry = EntryOf(structure.world().entity(found->second));
	return entry ? std::optional<Cell>{entry->anchor} : std::nullopt;
}

// The foot of the Part `placed`, of type `type`: the Cell its attaching Connection Point `connectionPoint` is on, which
// a flip turns it about. Always a whole Cell, where a footprint's center can fall between Cells.
Cell FootCell(const PartType& type, const PartEntry& placed, const std::uint32_t connectionPoint) {
	const ConnectionPoint point = OrientedConnectionPoints(type, placed.orientation)[connectionPoint];
	const glm::vec3 center = PartCenter(placed.anchor, OrientedFootprint(type.footprint, placed.orientation));
	return NearestCell(center + point.position - point.direction * 0.5F);
}

// The Nudge each key gives while a placement is held.
constexpr std::array<std::pair<int, Nudge>, 6> kNudgeKeys{{
	{KeyCode::Up, Nudge::Forward},
	{KeyCode::Down, Nudge::Back},
	{KeyCode::Left, Nudge::Left},
	{KeyCode::Right, Nudge::Right},
	{KeyCode::PageUp, Nudge::Up},
	{KeyCode::PageDown, Nudge::Down},
}};

void UpdateBuildMode(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	if (avatar.has<computers::Focus>(flecs::Wildcard) || movement::GameplayInputClosed(world)) {
		return;
	}
	auto& input = world.get_mut<InputState>();
	auto& mode = world.get_mut<BuildMode>();
	if (input.WasKeyPressed(KeyCode::B)) {
		SetBuildMode(world, !mode.active);
	}
	if (!mode.active) {
		return;
	}
	if (input.WasKeyPressed(KeyCode::Escape)) {
		// Eaten, so the Pause menu doesn't open on the press that released the Hold or left Build mode.
		input.keys[KeyCode::Escape].pressed = false;
		if (mode.hold.active) {
			mode.hold.active = false;
		}
		else {
			SetBuildMode(world, false);
		}
		return;
	}
	if (input.WasKeyPressed(KeyCode::Tab)) {
		TurnHotbarPage(world);
	}
	for (std::size_t i = 0; i < kPartTypeKeys.size(); ++i) {
		const std::size_t index = HotbarFirstIndex(HotbarPageOf(mode.selected)) + i;
		if (input.WasKeyPressed(kPartTypeKeys[i]) && index < kPartTypes.size()) {
			mode.selected = static_cast<std::uint32_t>(index);
		}
	}
	if (RootSelected(mode)) {
		if (input.WasKeyPressed(KeyCode::Equals)) {
			mode.heightOffset += kHeightOffsetStep;
		}
		if (input.WasKeyPressed(KeyCode::Minus)) {
			mode.heightOffset = std::max(mode.heightOffset - kHeightOffsetStep, 0.0F);
		}
		if (input.WasKeyPressed(KeyCode::R)) {
			mode.yawSteps = (mode.yawSteps + 1) % kRootYawStepsPerTurn;
		}
	}
	else {
		if (input.WasKeyPressed(KeyCode::R)) {
			mode.spin = (mode.spin + 1) % 4;
		}
		const std::uint32_t points = SelectedConnectionPoints(world, mode);
		if (input.WasKeyPressed(KeyCode::T) && points > 1) {
			mode.attach = (mode.attach % points + 1) % points;
		}
	}
	ReleaseStaleHold(world, mode);
	if (input.WasKeyPressed(KeyCode::H)) {
		if (mode.hold.active) {
			mode.hold.active = false;
		}
		else {
			HoldPlacement(avatar);
		}
	}
	for (const auto& [key, nudge] : kNudgeKeys) {
		if (input.WasKeyPressed(key)) {
			NudgeHold(avatar, nudge);
		}
	}
	if (input.WasKeyPressed(KeyCode::F) && !RootSelected(mode) && (mode.hold.active || HoldPlacement(avatar))) {
		FlipHold(avatar);
	}
	if (input.mouse.left.pressed) {
		Place(avatar, mode);
	}
}

// Sends each `Command` set on the own Avatar, and takes it off again.
template<typename Command>
void SendCommandsSet(const flecs::world& world, const char* observer) {
	world.observer<const Command>(observer)
		.template with<movement::OwnAvatar>()
		.filter()
		.event(flecs::OnSet)
		.each([](const flecs::entity avatar, const Command& command) {
			const flecs::world world = avatar.world();
			netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
			avatar.remove<Command>();
		});
}

} // namespace

void SetBuildMode(const flecs::world& world, const bool active) {
	if (active) {
		SetWireMode(world, false);
		world.get_mut<RemoveMode>().active = false;
	}
	auto& mode = world.get_mut<BuildMode>();
	mode.active = active;
	if (!active) {
		mode.hold.active = false;
	}
}

Cell NudgeStep(const Nudge nudge, const float frameYaw, const float viewYaw) {
	if (nudge == Nudge::Up) {
		return {0, 1, 0};
	}
	if (nudge == Nudge::Down) {
		return {0, -1, 0};
	}
	// The view's forward in the frame: -Z turned by the view's yaw less the frame's.
	const float turn = viewYaw - frameYaw;
	const float aheadX = -std::sin(turn);
	const float aheadZ = -std::cos(turn);
	const Cell forward = std::abs(aheadX) > std::abs(aheadZ) ? Cell{aheadX > 0.0F ? 1 : -1, 0, 0}
															   : Cell{0, 0, aheadZ > 0.0F ? 1 : -1};
	const Cell right{-forward.z, 0, forward.x};
	switch (nudge) {
	case Nudge::Forward: return forward;
	case Nudge::Back: return Negated(forward);
	case Nudge::Right: return right;
	case Nudge::Left: return Negated(right);
	case Nudge::Up:
	case Nudge::Down: break;
	}
	return {};
}

std::optional<PlaceRoot> RootPlacement(const flecs::world& world, const BuildMode& mode, const float viewYaw) {
	if (!mode.hold.active) {
		return AimedRootPlacement(world, mode, viewYaw);
	}
	if (!mode.hold.ofRoot) {
		return std::nullopt;
	}
	return PlaceRoot{
		.position = mode.hold.ground.position + mode.hold.rootNudge + glm::vec3{0.0F, mode.heightOffset, 0.0F},
		.yaw = mode.hold.ground.yaw + YawStepsTurn(mode),
	};
}

std::optional<PlacePart> PartPlacement(const flecs::world& world, const BuildMode& mode) {
	if (!mode.hold.active) {
		return AimedPartPlacement(world, mode);
	}
	if (mode.hold.ofRoot) {
		return std::nullopt;
	}
	return PartOn(world, mode, mode.hold.part);
}

bool HoldPlacement(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	auto& mode = world.get_mut<BuildMode>();
	if (!mode.active) {
		return false;
	}
	if (RootSelected(mode)) {
		const float viewYaw = avatar.get<movement::ViewAngles>().yaw;
		if (!AimedRootPlacement(world, mode, viewYaw)) {
			return false;
		}
		mode.hold = {
			.active = true,
			.ofRoot = true,
			.part = {},
			.ground = {.position = world.get<aim::Aim>().point, .yaw = SnappedYaw(viewYaw)},
			.rootNudge = glm::vec3{0.0F},
		};
		return true;
	}
	const auto aimed = AimedPartPlacement(world, mode);
	if (!aimed) {
		return false;
	}
	mode.hold = {.active = true, .ofRoot = false, .part = *aimed, .ground = {}, .rootNudge = glm::vec3{0.0F}};
	return true;
}

void NudgeHold(const flecs::entity avatar, const Nudge nudge) {
	const flecs::world world = avatar.world();
	auto& mode = world.get_mut<BuildMode>();
	if (!mode.hold.active) {
		return;
	}
	const float viewYaw = avatar.get<movement::ViewAngles>().yaw;
	if (mode.hold.ofRoot) {
		if (nudge == Nudge::Up || nudge == Nudge::Down) {
			const float step = nudge == Nudge::Up ? kHeightOffsetStep : -kHeightOffsetStep;
			mode.heightOffset = std::max(mode.heightOffset + step, 0.0F);
			return;
		}
		const float yaw = mode.hold.ground.yaw + YawStepsTurn(mode);
		const glm::vec3 step =
			glm::angleAxis(yaw, glm::vec3{0.0F, 1.0F, 0.0F}) * CellCenter(NudgeStep(nudge, yaw, viewYaw));
		const glm::vec3 moved = mode.hold.rootNudge + step * kRootNudgeStep;
		if (glm::length(moved) <= kMaxRootNudge + 1e-4F) {
			mode.hold.rootNudge = moved;
		}
		return;
	}
	const flecs::entity structure = FindStructure(world, mode.hold.part.structure);
	const auto* pose = structure ? structure.try_get<StructurePose>() : nullptr;
	if (pose == nullptr) {
		return;
	}
	const Cell moved = mode.hold.part.offset + NudgeStep(nudge, pose->yaw, viewYaw);
	if (WithinNudgeLimit(moved)) {
		mode.hold.part.offset = moved;
	}
}

void FlipHold(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	auto& mode = world.get_mut<BuildMode>();
	if (!mode.hold.active || mode.hold.ofRoot) {
		return;
	}
	const flecs::entity structure = FindStructure(world, mode.hold.part.structure);
	const auto* pose = structure ? structure.try_get<StructurePose>() : nullptr;
	const flecs::entity prefab = FindPartPrefab(world, kPartTypes[mode.selected]);
	const auto current = PartOn(world, mode, mode.hold.part);
	const auto at = current ? SnapPlacement(world, *current) : std::nullopt;
	if (pose == nullptr || !prefab || !at) {
		return;
	}
	const PartType& type = prefab.get<PartType>();
	const Cell foot = FootCell(type, *at, current->connectionPoint);
	// The held placement attached toward `face` of the Part at `anchor`, and nudged to keep its foot; none when it
	// can't attach there or the Nudge would be past its limit.
	const auto attachedAt = [&](const Cell& anchor, const Face face) -> std::optional<PlacePart> {
		PlacePart where = mode.hold.part;
		where.anchor = anchor;
		where.face = face;
		where.offset = {};
		const auto turned = PartOn(world, mode, where);
		const auto base = turned ? SnapPlacement(world, *turned) : std::nullopt;
		if (!base) {
			return std::nullopt;
		}
		const Cell baseFoot = FootCell(type, *base, turned->connectionPoint);
		where.offset = {foot.x - baseFoot.x, foot.y - baseFoot.y, foot.z - baseFoot.z};
		return WithinNudgeLimit(where.offset) ? std::optional<PlacePart>{where} : std::nullopt;
	};
	const float viewYaw = avatar.get<movement::ViewAngles>().yaw;
	const auto toward = [&](const Nudge nudge) { return NudgeStep(nudge, pose->yaw, viewYaw); };
	// Where the way it attaches now is in the order; from a way the view doesn't name, the turn starts at down.
	std::size_t index = kFlipOrder.size() - 1;
	for (std::size_t i = 0; i < kFlipOrder.size(); ++i) {
		if (FaceMeeting(toward(kFlipOrder[i])) == mode.hold.part.face) {
			index = i;
		}
	}
	for (std::size_t step = 1; step < kFlipOrder.size(); ++step) {
		const Cell way = toward(kFlipOrder[(index + step) % kFlipOrder.size()]);
		const Face face = FaceMeeting(way);
		// The Part beside it that way first, so it attaches to that Part outright; else the held Part, nudged.
		std::optional<PlacePart> flipped;
		if (const auto beside = AnchorFilling(structure, foot + way)) {
			flipped = attachedAt(*beside, face);
		}
		if (!flipped) {
			flipped = attachedAt(mode.hold.part.anchor, face);
		}
		if (flipped) {
			mode.hold.part = *flipped;
			return;
		}
	}
}

void ReleaseHold(const flecs::world& world) { world.get_mut<BuildMode>().hold.active = false; }

void TurnHotbarPage(const flecs::world& world) {
	auto& mode = world.get_mut<BuildMode>();
	const auto slots = static_cast<std::uint32_t>(kPartTypeKeyCount);
	const std::uint32_t page = (HotbarPageOf(mode.selected) + 1) % HotbarPageCount();
	const auto last = static_cast<std::uint32_t>(kPartTypes.size()) - 1;
	mode.selected = std::min(HotbarFirstIndex(page) + mode.selected % slots, last);
}

void SelectPart(const flecs::world& world, const std::uint32_t index) {
	if (index >= kPartTypes.size()) {
		return;
	}
	SetBuildMode(world, true);
	world.get_mut<BuildMode>().selected = index;
}

std::vector<flecs::entity> PartMeshes(const flecs::entity part) {
	if (part.has<engine::render::UseMesh>(flecs::Wildcard)) {
		return {part};
	}
	std::vector<flecs::entity> meshes;
	part.children([&](const flecs::entity child) {
		if (child.has<engine::render::UseMesh>(flecs::Wildcard)) {
			meshes.push_back(child);
		}
	});
	return meshes;
}

std::optional<PlaceRoot> AimedRootPlacement(const flecs::world& world, const BuildMode& mode, const float viewYaw) {
	const auto& aim = world.get<aim::Aim>();
	const flecs::entity aimed = aim::AimedEntity(world);
	// A Part is aimed at by any face, so a new Structure can start from an old one and be nudged clear of it.
	const bool onLevelGround = aimed && IsLevelEntity(aimed) && aim.normal.y >= kSteepestRootGround;
	if (!onLevelGround && !EntryOf(aimed)) {
		return std::nullopt;
	}
	const float yaw = SnappedYaw(viewYaw) + YawStepsTurn(mode);
	return PlaceRoot{.position = aim.point + glm::vec3{0.0F, mode.heightOffset, 0.0F}, .yaw = yaw};
}

bool SendPlaceRoot(const flecs::entity avatar, const PlaceRoot& command) {
	const flecs::world world = avatar.world();
	if (const auto checked = CheckPlaceRoot(avatar, command); !checked) {
		engine::ecs::Log(world).debug("[Building] Not placing a Root Part: {}", checked.error());
		return false;
	}
	netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	return true;
}

std::optional<PlacePart> AimedPartPlacement(const flecs::world& world, const BuildMode& mode) {
	const flecs::entity aimed = aim::AimedEntity(world);
	const auto entry = EntryOf(aimed);
	const flecs::entity structure = entry ? aimed.parent() : flecs::entity{};
	const auto* id = structure ? structure.try_get<netcode::NetworkId>() : nullptr;
	const auto* pose = structure ? structure.try_get<StructurePose>() : nullptr;
	const flecs::entity aimedPrefab = entry ? FindPartPrefab(world, entry->type) : flecs::entity{};
	if (id == nullptr || pose == nullptr || !aimedPrefab) {
		return std::nullopt;
	}
	const Cell aimedFootprint = OrientedFootprint(aimedPrefab.get<PartType>().footprint, entry->orientation);
	const Face face = AimedFace(*pose, *entry, aimedFootprint, world.get<aim::Aim>().point);
	return PartOn(world, mode, PlacePart{.structure = *id, .anchor = entry->anchor, .face = face});
}

bool SendPlacePart(const flecs::entity avatar, const PlacePart& command) {
	const flecs::world world = avatar.world();
	if (const auto checked = CheckPlacePart(avatar, command); !checked) {
		engine::ecs::Log(world).debug("[Building] Not placing a '{}': {}", command.type, checked.error());
		return false;
	}
	netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	return true;
}

BuildModeModule::BuildModeModule(flecs::world& world) {
	world.import<BuildingModule>();
	world.import<movement::AvatarInputModule>();
	world.import<netcode::NetcodeClientModule>();
	world.import<aim::AimClientModule>();
	world.module<BuildModeModule>();

	world.component<Hold>()
		.member("active", &Hold::active)
		.member("ofRoot", &Hold::ofRoot)
		.member("part", &Hold::part)
		.member("ground", &Hold::ground)
		.member("rootNudge", &Hold::rootNudge);
	world.component<BuildMode>()
		.member("active", &BuildMode::active)
		.member("selected", &BuildMode::selected)
		.member("heightOffset", &BuildMode::heightOffset)
		.member("yawSteps", &BuildMode::yawSteps)
		.member("attach", &BuildMode::attach)
		.member("spin", &BuildMode::spin)
		.member("hold", &BuildMode::hold);
	world.set<BuildMode>({});
	// After BuildMode, which Remove mode and Wire mode leave Build mode through, and before this module's own systems,
	// so they read their keys first.
	world.import<RemoveModeModule>();
	world.import<WireModeModule>();

	SendCommandsSet<PlaceRoot>(world, "SendPlaceRootSet");
	SendCommandsSet<PlacePart>(world, "SendPlacePartSet");
	SendCommandsSet<RemovePart>(world, "SendRemovePartSet");

	world.system("UpdateBuildMode")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<computers::Focus>(flecs::Wildcard)
		.write<BuildMode>()
		.write<RemoveMode>()
		.write<netcode::OutgoingCommands>()
		.each([](flecs::iter& it, const size_t i) { UpdateBuildMode(it.entity(i)); })
		.add<engine::ecs::FrameSample>();

	// After UpdateBuildMode and the Remove and Wire mode systems, any of which may have just changed the mode.
	world.system<movement::MoveIntent>("FlyInBuildingModes")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<BuildMode>()
		.read<RemoveMode>()
		.read<WireMode>()
		.each([](const flecs::entity avatar, movement::MoveIntent& intent) {
			const flecs::world world = avatar.world();
			intent.fly =
				world.get<BuildMode>().active || world.get<RemoveMode>().active || world.get<WireMode>().active;
		})
		.add<engine::ecs::FrameSample>();
}

} // namespace trillek::building
