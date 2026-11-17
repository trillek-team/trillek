#pragma once

#include <string_view>

#include <flecs.h>

namespace trillek::avatar {

// What a Client adds to its own Avatar and to no other: the camera child.
inline constexpr std::string_view kOwnAvatarPath = "prefabs/own_avatar.json";

// Makes `avatar` the one this Client's Player controls: tags it movement::OwnAvatar, so the Player's input drives it,
// gives it what Prediction keeps (movement/client/prediction.hpp), hides its body (avatar_body.hpp) from the camera,
// and adds what kOwnAvatarPath defines, its camera placed at the eye its InteractionRange names (aim/aim.hpp). Call it
// once, on the Avatar the Server's Welcome named. The world needs AvatarInputModule imported.
void MakeOwnAvatar(flecs::world& world, flecs::entity avatar);

} // namespace trillek::avatar
