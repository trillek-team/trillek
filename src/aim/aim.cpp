#include "aim/aim.hpp"

#include <cmath>

#include <nlohmann/json.hpp>

#include "engine/engine.hpp"

namespace trillek::aim {

namespace {

using engine::physics::CollisionShape;
using engine::physics::ShapeType;
using engine::spatial::WorldTransform;

std::optional<Box> OwnCollisionBox(const flecs::entity entity) {
	const auto* shape = entity.try_get<CollisionShape>();
	const auto* transform = entity.try_get<WorldTransform>();
	if (shape == nullptr || transform == nullptr || shape->type != ShapeType::Box) {
		return std::nullopt;
	}
	// From the matrix the Framework composed, so the box sits wherever the body is drawn and built.
	const auto placed = engine::physics::PhysicsTransform::FromMatrix(transform->matrix);
	return Box{
		.center = glm::vec3(transform->matrix * glm::vec4(shape->offset, 1.0F)),
		.halfExtents = shape->box_half_extents * placed.scale,
		.rotation = placed.rotation * shape->rotation,
	};
}

} // namespace

glm::vec3 EyePosition(const InteractionRange& range, const glm::vec3 position) {
	return position + glm::vec3{0.0F, range.eyeHeight, 0.0F};
}

float DistanceToBox(const glm::vec3 point, const Box& box) {
	const glm::vec3 local = glm::inverse(box.rotation) * (point - box.center);
	return glm::length(local - glm::clamp(local, -box.halfExtents, box.halfExtents));
}

bool WithinInteractionRange(const InteractionRange& range, const glm::vec3 eye, const Box& box) {
	return DistanceToBox(eye, box) <= range.distance + kRangeSlack;
}

std::optional<Box> CollisionBox(const flecs::entity entity) {
	for (flecs::entity e = entity; e; e = e.parent()) {
		if (e.has<CollisionShape>()) {
			return OwnCollisionBox(e);
		}
	}
	return std::nullopt;
}

std::optional<Capsule> CapsuleOf(const flecs::entity entity) {
	const auto* shape = entity.try_get<CollisionShape>();
	const auto* transform = entity.try_get<engine::spatial::Transform>();
	if (shape == nullptr || transform == nullptr || shape->type != ShapeType::Capsule) {
		return std::nullopt;
	}
	const glm::vec3 center = transform->position + shape->offset;
	const glm::vec3 halfSegment{0.0F, shape->capsule_height / 2.0F, 0.0F};
	return Capsule{.a = center - halfSegment, .b = center + halfSegment, .radius = shape->capsule_radius};
}

std::optional<float> RayToCapsule(const glm::vec3 origin, const glm::vec3 direction, const Capsule& capsule) {
	// A capsule is the union of a finite cylinder and a sphere at each end, so from outside, the ray enters it where
	// it first enters any of the three. The cylinder's flat ends lie inside the spheres, so only its side counts.
	const float radiusSq = capsule.radius * capsule.radius;
	std::optional<float> nearest;
	const auto consider = [&nearest](const float t) {
		if (t >= 0.0F && (!nearest || t < *nearest)) {
			nearest = t;
		}
	};
	for (const glm::vec3 center : {capsule.a, capsule.b}) {
		const glm::vec3 toOrigin = origin - center;
		const float c = glm::dot(toOrigin, toOrigin) - radiusSq;
		if (c < 0.0F) {
			return std::nullopt;
		}
		const float b = glm::dot(direction, toOrigin);
		if (const float h = b * b - c; h >= 0.0F) {
			consider(-b - std::sqrt(h));
		}
	}
	const glm::vec3 axis = capsule.b - capsule.a;
	const float axisSq = glm::dot(axis, axis);
	const glm::vec3 fromA = origin - capsule.a;
	const float axisDir = glm::dot(axis, direction);
	const float axisFromA = glm::dot(axis, fromA);
	const float a = axisSq - axisDir * axisDir;
	const float b = axisSq * glm::dot(direction, fromA) - axisFromA * axisDir;
	const float c = axisSq * glm::dot(fromA, fromA) - axisFromA * axisFromA - radiusSq * axisSq;
	if (c < 0.0F && axisFromA > 0.0F && axisFromA < axisSq) {
		return std::nullopt;
	}
	if (a > 1e-6F) {
		if (const float h = b * b - a * c; h >= 0.0F) {
			const float t = (-b - std::sqrt(h)) / a;
			if (const float along = axisFromA + t * axisDir; along > 0.0F && along < axisSq) {
				consider(t);
			}
		}
	}
	return nearest;
}

AimModule::AimModule(flecs::world& world) {
	world.module<AimModule>();

	world.component<InteractionRange>()
		.member("distance", &InteractionRange::distance)
		.member("eyeHeight", &InteractionRange::eyeHeight);
	engine::level::RegisterComponentLoader(
		world,
		"interaction_range",
		[](const flecs::entity e, const nlohmann::json& j) {
			InteractionRange range{};
			range.distance = j.value("distance", range.distance);
			range.eyeHeight = j.value("eye_height", range.eyeHeight);
			e.set<InteractionRange>(range);
		}
	);
}

} // namespace trillek::aim
