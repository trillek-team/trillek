#include "avatar/client/remote_avatar.hpp"

#include "engine/engine.hpp"
#include "movement/client/prediction.hpp"
#include "movement/movement_module.hpp"

namespace trillek::avatar {

void MakeRemoteAvatar(const flecs::entity avatar) {
	avatar.remove<engine::physics::CharacterBody>().remove<movement::MoveIntent>().add<movement::VisualOffset>();
}

} // namespace trillek::avatar
