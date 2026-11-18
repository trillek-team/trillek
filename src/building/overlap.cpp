#include "building/overlap.hpp"

#include <array>
#include <cmath>

#include <glm/gtc/quaternion.hpp>

namespace trillek::building {

namespace {

// How deep two shapes must go into each other to overlap: placing on a grid puts faces exactly together, and float
// rounding mustn't make that an overlap.
constexpr float kSliver = 0.001F;

std::array<glm::vec3, 3> Axes(const aim::Box& box) {
	return {box.rotation * glm::vec3{1.0F, 0.0F, 0.0F},
			box.rotation * glm::vec3{0.0F, 1.0F, 0.0F},
			box.rotation * glm::vec3{0.0F, 0.0F, 1.0F}};
}

// Half the length of `box`'s shadow on the unit `axis`.
float Radius(const aim::Box& box, const std::array<glm::vec3, 3>& axes, const glm::vec3 axis) {
	return box.halfExtents.x * std::abs(glm::dot(axes[0], axis)) + box.halfExtents.y * std::abs(glm::dot(axes[1], axis))
		+ box.halfExtents.z * std::abs(glm::dot(axes[2], axis));
}

} // namespace

bool BoxesOverlap(const aim::Box& a, const aim::Box& b) {
	// Separating axes: two convex boxes are apart exactly when their shadows are apart on one of their six face normals
	// or on the cross product of an edge of each.
	const auto axesA = Axes(a);
	const auto axesB = Axes(b);
	std::array<glm::vec3, 15> candidates{};
	std::size_t count = 0;
	for (const auto& axis : axesA) {
		candidates[count++] = axis;
	}
	for (const auto& axis : axesB) {
		candidates[count++] = axis;
	}
	for (const auto& edgeA : axesA) {
		for (const auto& edgeB : axesB) {
			candidates[count++] = glm::cross(edgeA, edgeB);
		}
	}
	const glm::vec3 between = b.center - a.center;
	for (glm::vec3 axis : candidates) {
		// Parallel edges have no cross product; a face normal already covers them.
		const float length = glm::length(axis);
		if (length < 1e-6F) {
			continue;
		}
		axis /= length;
		const float gap = std::abs(glm::dot(between, axis)) - Radius(a, axesA, axis) - Radius(b, axesB, axis);
		if (gap > -kSliver) {
			return false;
		}
	}
	return true;
}

bool BoxOverlapsCapsule(const aim::Box& box, const aim::Capsule& capsule) {
	// The distance from a point to a box is convex along any line, so a ternary search over the segment finds its
	// nearest approach to the box.
	const auto distanceAt = [&](const float t) { return aim::DistanceToBox(capsule.a + (capsule.b - capsule.a) * t, box); };
	float low = 0.0F;
	float high = 1.0F;
	constexpr int kSteps = 48;
	for (int step = 0; step < kSteps; ++step) {
		const float left = low + (high - low) / 3.0F;
		const float right = high - (high - low) / 3.0F;
		if (distanceAt(left) < distanceAt(right)) {
			high = right;
		}
		else {
			low = left;
		}
	}
	return distanceAt((low + high) / 2.0F) < capsule.radius - kSliver;
}

} // namespace trillek::building
