#pragma once

#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

// The Aim and Interaction Range as both worlds need them: the Client casts the Aim (aim/client/aim_client_module.hpp),
// and the Server checks that what a Command names is within the Avatar's Interaction Range of its eye, never
// recomputing the ray.
namespace trillek::aim {

// How far an Avatar can aim and still use, place or remove: the length of its eye ray, in meters. `eyeHeight` is how
// far above the Avatar's origin its eye is: the Server measures from there, and the Client puts its own Avatar's
// camera there (avatar::MakeOwnAvatar), where its ray starts, so the two never disagree. Level data's
// "interaction_range" ({"distance": ..., "eye_height": ...}), on the `avatar` prefab in both worlds.
struct InteractionRange {
	float distance{3.0F};
	float eyeHeight{1.65F};
};

// How far past its Interaction Range the Server still accepts a Command's target. The Server applies an Action
// Command just before the Input Command of the same Tick, where its Avatar stands where the Client's stood, so this
// only covers a Client's small Misprediction at the edge of range.
inline constexpr float kRangeSlack = 0.1F;

// A box in world space: its center, its half extents along its own axes, and its rotation.
struct Box {
	glm::vec3 center{0.0F};
	glm::vec3 halfExtents{0.5F};
	glm::quat rotation{1.0F, 0.0F, 0.0F, 0.0F};
};

// A capsule in world space: the segment from `a` to `b`, grown by `radius`.
struct Capsule {
	glm::vec3 a{0.0F};
	glm::vec3 b{0.0F};
	float radius{0.0F};
};

// The eye of an Avatar standing at `position`.
[[nodiscard]] glm::vec3 EyePosition(const InteractionRange& range, glm::vec3 position);

// The distance from `point` to the nearest point of `box`: 0 inside it.
[[nodiscard]] float DistanceToBox(glm::vec3 point, const Box& box);

// Whether `box` is within `range` of the eye at `eye`, allowing kRangeSlack. The nearest point of a box is never
// farther than any point of it the Client's ray hit, so an honest Command always passes.
[[nodiscard]] bool WithinInteractionRange(const InteractionRange& range, glm::vec3 eye, const Box& box);

// The world-space box of the body around `entity`: the CollisionShape of `entity` itself or, when it has none, of its
// nearest ancestor that has one (a Device inside a body), placed by that entity's WorldTransform. None when that
// shape isn't a box, or no entity up the chain has one.
[[nodiscard]] std::optional<Box> CollisionBox(flecs::entity entity);

// The world-space capsule of `entity`'s capsule CollisionShape, upright, placed by its Transform, which for an
// Avatar (a root entity) is its place in the world: what an Avatar's body is. None when it has no capsule shape.
[[nodiscard]] std::optional<Capsule> CapsuleOf(flecs::entity entity);

// How far along the ray from `origin` in the unit `direction` it first enters `capsule`, or none if it misses it or
// starts inside it.
[[nodiscard]] std::optional<float> RayToCapsule(glm::vec3 origin, glm::vec3 direction, const Capsule& capsule);

// Flecs module for both worlds: registers InteractionRange and its level loader (when the Framework's LevelModule is
// present).
class AimModule {
public:
	explicit AimModule(flecs::world& world);
};

} // namespace trillek::aim
