#pragma once

#include <expected>
#include <string>
#include <string_view>

#include <flecs.h>

namespace trillek::avatar {

// Tag on an Avatar body: the child entity that draws the Avatar, the round floating `botplay` model, as wide as the
// capsule and centered on the Avatar's eye (`interaction_range.eye_height` in prefabs/avatar.json, where the own
// Avatar's camera sits), so the Player's eye is its lens.
// Only a Client's `avatar` prefab has one. Level data's "avatar_body" ({}).
struct AvatarBody {};

// What a Client adds to its `avatar` prefab: the body child.
inline constexpr std::string_view kAvatarBodyPath = "prefabs/avatar_body.json";

// Client Module: registers AvatarBody and its level loader. Its TiltAvatarBody system tilts each Avatar's body around
// its center by the Avatar's ViewAngles.pitch, per Frame as Presentation, after Interpolation has written the pitch,
// so a remote Player's body looks where they look. The Avatar's Transform stays yaw-only. Imports AvatarModule and
// InterpolationModule.
class AvatarBodyModule {
public:
	explicit AvatarBodyModule(flecs::world& world);
};

// Defines a Client's `avatar` prefab: the shared one (DefineAvatarPrefab) with the body from kAvatarBodyPath. Call it
// in place of DefineAvatarPrefab, under the same conditions, once AvatarBodyModule is imported.
std::expected<flecs::entity, std::string> DefineClientAvatarPrefab(flecs::world& world);

// `avatar`'s body, or a null entity.
[[nodiscard]] flecs::entity FindAvatarBody(flecs::entity avatar);

} // namespace trillek::avatar
