#include "avatar/client/own_avatar.hpp"

#include "aim/aim.hpp"
#include "avatar/client/avatar_body.hpp"
#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/client/prediction.hpp"

namespace trillek::avatar {

namespace {

// The camera goes where the Server measures Interaction Range from, so the Aim the Client casts from it and the
// range the Server checks start at the same eye.
void PlaceCameraAtEye(const flecs::entity avatar) {
	const auto* range = avatar.try_get<aim::InteractionRange>();
	if (range == nullptr) {
		return;
	}
	avatar.children([range](const flecs::entity child) {
		if (child.has<engine::render::Camera>() && child.has<engine::spatial::Transform>()) {
			child.get_mut<engine::spatial::Transform>().position = {0.0F, range->eyeHeight, 0.0F};
			child.modified<engine::spatial::Transform>();
		}
	});
}

} // namespace

void MakeOwnAvatar(flecs::world& world, const flecs::entity avatar) {
	avatar.add<movement::OwnAvatar>()
		.add<movement::PredictionHistory>()
		.add<movement::PredictionStats>()
		.add<movement::VisualOffset>();
	// Hidden, not removed, so a later third-person view or mirror can still show it.
	if (const flecs::entity body = FindAvatarBody(avatar)) {
		body.add(flecs::Disabled);
	}
	// The Avatar's camera child takes over from the placeholder the world has had until now.
	levels::RemovePlaceholderCamera(world);
	if (const auto extended = levels::ExtendEntity(world, avatar, kOwnAvatarPath); !extended) {
		engine::ecs::WorldLog(world).error("[Avatar] {}", extended.error());
	}
	PlaceCameraAtEye(avatar);
}

} // namespace trillek::avatar
