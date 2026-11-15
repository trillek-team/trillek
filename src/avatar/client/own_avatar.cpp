#include "avatar/client/own_avatar.hpp"

#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/client/prediction.hpp"

namespace trillek::avatar {

void MakeOwnAvatar(flecs::world& world, const flecs::entity avatar) {
	avatar.add<movement::OwnAvatar>()
		.add<movement::PredictionHistory>()
		.add<movement::PredictionStats>()
		.add<movement::VisualOffset>();
	// The Avatar's camera child takes over from the placeholder the world has had until now.
	levels::RemovePlaceholderCamera(world);
	if (const auto extended = levels::ExtendEntity(world, avatar, kOwnAvatarPath); !extended) {
		engine::ecs::WorldLog(world).error("[Avatar] {}", extended.error());
	}
}

} // namespace trillek::avatar
