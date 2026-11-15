#include "netcode/client/own_avatar_state.hpp"

#include "netcode/client/netcode_client_module.hpp"

namespace trillek::netcode {

void ReceiveOwnAvatarState(flecs::world& world, const flecs::entity avatar, const EntityState& state) {
	if (avatar.has<OwnAvatarStateTaken>()) {
		return;
	}
	WriteReplicatedState(world, avatar, state);
	avatar.add<OwnAvatarStateTaken>();
}

} // namespace trillek::netcode
