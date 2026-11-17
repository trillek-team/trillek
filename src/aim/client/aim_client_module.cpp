#include "aim/client/aim_client_module.hpp"

#include <array>

#include <nlohmann/json.hpp>

#include "aim/aim.hpp"
#include "aim/client/highlight.hpp"
#include "avatar/avatar_module.hpp"
#include "engine/engine.hpp"
#include "movement/client/avatar_input_module.hpp"

namespace trillek::aim {

namespace {

using engine::spatial::WorldTransform;
using AvatarQuery = flecs::query<>;

// The own Avatar's camera child, or a null entity.
flecs::entity CameraOf(const flecs::entity avatar) {
	flecs::entity camera;
	avatar.children([&camera](const flecs::entity child) {
		if (!camera && child.has<engine::render::Camera>() && child.has<WorldTransform>()) {
			camera = child;
		}
	});
	return camera;
}

// The first body the ray hits, passing through the own Avatar's.
void HitBodies(const flecs::world& world, const flecs::entity own, const float range, Aim& aim) {
	const std::array<flecs::entity_t, 1> ignore{own.id()};
	const auto hit = engine::physics::Raycast(
		world,
		{.origin = aim.origin, .direction = aim.direction, .max_distance = range},
		{.ignore = ignore}
	);
	if (hit) {
		aim.entity = hit->entity;
		aim.point = hit->hit_point;
		aim.normal = hit->normal;
		aim.distance = hit->distance;
	}
}

// Every other Avatar blocks the Aim like a wall. A Client simulates none of them, so they have no body in its physics
// world for the raycast to hit; their capsules are tested here instead.
void HitOtherAvatars(
	const flecs::world& world,
	const AvatarQuery& avatars,
	const flecs::entity own,
	const float range,
	Aim& aim
) {
	avatars.iter(world).each([&](const flecs::entity other) {
		const auto capsule = other == own ? std::nullopt : CapsuleOf(other);
		const auto t = capsule ? RayToCapsule(aim.origin, aim.direction, *capsule) : std::nullopt;
		if (!t || *t > range || (aim.entity != 0 && *t >= aim.distance)) {
			return;
		}
		aim.entity = other.id();
		aim.distance = *t;
		aim.point = aim.origin + aim.direction * *t;
		// The capsule's surface normal at the hit: away from the nearest point of its segment.
		const glm::vec3 axis = capsule->b - capsule->a;
		const float along = glm::clamp(glm::dot(aim.point - capsule->a, axis) / glm::dot(axis, axis), 0.0F, 1.0F);
		aim.normal = glm::normalize(aim.point - (capsule->a + axis * along));
	});
}

Aim Cast(
	const flecs::world& world,
	const AvatarQuery& avatars,
	const flecs::entity own,
	const InteractionRange& range
) {
	Aim aim;
	const flecs::entity camera = CameraOf(own);
	if (!camera) {
		return aim;
	}
	const auto& eye = camera.get<WorldTransform>();
	aim.origin = eye.position;
	// The camera looks down its own -Z.
	aim.direction = glm::normalize(-glm::vec3(eye.matrix[2]));
	HitBodies(world, own, range.distance, aim);
	HitOtherAvatars(world, avatars, own, range.distance, aim);
	return aim;
}

} // namespace

flecs::entity AimedEntity(const flecs::world& world) {
	const auto* aim = world.try_get<Aim>();
	if (aim == nullptr || aim->entity == 0) {
		return {};
	}
	const flecs::entity entity = world.get_alive(aim->entity);
	return entity.is_valid() ? entity : flecs::entity{};
}

AimClientModule::AimClientModule(flecs::world& world) {
	// Core reflects glm's vectors, which Aim holds. Spatial first, so the Framework's TransformPropagation registers
	// ahead of CastAim in PreStore.
	world.import<engine::core::CoreModule>();
	world.import<engine::spatial::SpatialModule>();
	world.import<AimModule>();
	world.import<avatar::AvatarModule>();
	world.module<AimClientModule>();

	world.component<Aim>()
		.member("entity", &Aim::entity)
		.member("point", &Aim::point)
		.member("normal", &Aim::normal)
		.member("distance", &Aim::distance)
		.member("origin", &Aim::origin)
		.member("direction", &Aim::direction);
	world.set<Aim>({});
	world.component<Crosshair>();
	engine::level::RegisterComponentLoader(world, "crosshair", [](const flecs::entity e, const nlohmann::json&) {
		e.add<Crosshair>();
	});
	RegisterHighlights(world);

	// After the Framework's TransformPropagation (also PreStore, registered earlier), so the camera is where this Frame
	// draws it.
	const AvatarQuery avatars = world.query_builder<>().with<avatar::Avatar>().build();
	world.system<const InteractionRange>("CastAim")
		.kind(flecs::PreStore)
		.with<movement::OwnAvatar>()
		.write<Aim>()
		.each([avatars](const flecs::entity own, const InteractionRange& range) {
			const flecs::world world = own.world();
			world.get_mut<Aim>() = Cast(world, avatars, own, range);
		});

	world.system<engine::ui::UIRect>("PlaceCrosshair")
		.kind(flecs::PostLoad)
		.with<Crosshair>()
		.each([](const flecs::entity e, engine::ui::UIRect& rect) {
			const auto& platform = *e.world().get<engine::platform::PlatformRef>().ptr;
			rect.rect.x = (static_cast<float>(platform.Width()) - rect.rect.w) / 2.0F;
			rect.rect.y = (static_cast<float>(platform.Height()) - rect.rect.h) / 2.0F;
		});
}

} // namespace trillek::aim
