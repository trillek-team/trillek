#include "building/orientation.hpp"

#include <array>
#include <cmath>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/euler_angles.hpp>

namespace trillek::building {

namespace {

constexpr float kQuarterTurn = glm::half_pi<float>();
constexpr float kAxisTolerance = 1e-4F;

// The six ways a Part's top can face, in orientation order, each with the turn that takes +Y there.
struct TopFacing {
	glm::vec3 direction;
	glm::quat fromUp;
};

const std::array<TopFacing, 6>& TopFacings() {
	static const std::array<TopFacing, 6> facings{{
		{{0.0F, 1.0F, 0.0F}, glm::quat{1.0F, 0.0F, 0.0F, 0.0F}},
		{{0.0F, -1.0F, 0.0F}, glm::angleAxis(2.0F * kQuarterTurn, glm::vec3{1.0F, 0.0F, 0.0F})},
		{{1.0F, 0.0F, 0.0F}, glm::angleAxis(-kQuarterTurn, glm::vec3{0.0F, 0.0F, 1.0F})},
		{{-1.0F, 0.0F, 0.0F}, glm::angleAxis(kQuarterTurn, glm::vec3{0.0F, 0.0F, 1.0F})},
		{{0.0F, 0.0F, 1.0F}, glm::angleAxis(kQuarterTurn, glm::vec3{1.0F, 0.0F, 0.0F})},
		{{0.0F, 0.0F, -1.0F}, glm::angleAxis(-kQuarterTurn, glm::vec3{1.0F, 0.0F, 0.0F})},
	}};
	return facings;
}

// A rotation with its entries snapped to -1, 0 and 1, so turning a whole-number vector stays exact.
glm::mat3 Snapped(const glm::mat3& rotation) {
	glm::mat3 snapped{0.0F};
	for (int column = 0; column < 3; ++column) {
		for (int row = 0; row < 3; ++row) {
			snapped[column][row] = std::round(rotation[column][row]);
		}
	}
	return snapped;
}

const std::array<glm::mat3, kOrientationCount>& Orientations() {
	static const std::array<glm::mat3, kOrientationCount> orientations = [] {
		std::array<glm::mat3, kOrientationCount> all{};
		for (std::uint32_t i = 0; i < kOrientationCount; ++i) {
			const TopFacing& top = TopFacings()[i / 4];
			const glm::quat spin = glm::angleAxis(static_cast<float>(i % 4) * kQuarterTurn, top.direction);
			all[i] = Snapped(glm::mat3_cast(spin * top.fromUp));
		}
		return all;
	}();
	return orientations;
}

bool SameDirection(const glm::vec3 a, const glm::vec3 b) { return glm::length(a - b) < kAxisTolerance; }

std::optional<std::uint32_t> OrientationOf(const glm::mat3& rotation) {
	for (std::uint32_t i = 0; i < kOrientationCount; ++i) {
		if (Orientations()[i] == rotation) {
			return i;
		}
	}
	return std::nullopt;
}

} // namespace

glm::vec3 FaceNormal(const Face face) {
	switch (face) {
	case Face::Top:
		return {0.0F, 1.0F, 0.0F};
	case Face::Bottom:
		return {0.0F, -1.0F, 0.0F};
	case Face::Right:
		return {1.0F, 0.0F, 0.0F};
	case Face::Left:
		return {-1.0F, 0.0F, 0.0F};
	case Face::Front:
		return {0.0F, 0.0F, -1.0F};
	case Face::Back:
		return {0.0F, 0.0F, 1.0F};
	}
	return {0.0F, 1.0F, 0.0F};
}

std::string_view FaceName(const Face face) {
	static constexpr std::array<std::string_view, kFaces.size()> names{"top", "bottom", "right", "left", "front", "back"};
	return names[static_cast<std::size_t>(face)];
}

std::optional<Face> FaceAlong(const glm::vec3 direction) {
	for (const Face face : kFaces) {
		if (SameDirection(direction, FaceNormal(face))) {
			return face;
		}
	}
	return std::nullopt;
}

glm::mat3 OrientationMatrix(const std::uint32_t orientation) {
	return orientation < kOrientationCount ? Orientations()[orientation] : glm::mat3{1.0F};
}

glm::vec3 OrientationEuler(const std::uint32_t orientation) {
	float z = 0.0F;
	float y = 0.0F;
	float x = 0.0F;
	glm::extractEulerAngleZYX(glm::mat4(OrientationMatrix(orientation)), z, y, x);
	return {x, y, z};
}

std::optional<std::uint32_t> OrientationFacing(const glm::vec3 attachDirection, const Face face, const std::uint32_t spin) {
	const glm::vec3 normal = FaceNormal(face);
	for (std::uint32_t i = 0; i < kOrientationCount; ++i) {
		if (SameDirection(Orientations()[i] * attachDirection, -normal)) {
			const glm::quat turn = glm::angleAxis(static_cast<float>(spin % 4) * kQuarterTurn, normal);
			return OrientationOf(Snapped(glm::mat3_cast(turn) * Orientations()[i]));
		}
	}
	return std::nullopt;
}

Cell OrientedFootprint(const Cell& footprint, const std::uint32_t orientation) {
	return NearestCell(glm::abs(OrientationMatrix(orientation) * CellCenter(footprint)));
}

std::vector<ConnectionPoint> OrientedConnectionPoints(const PartType& type, const std::uint32_t orientation) {
	const glm::mat3 rotation = OrientationMatrix(orientation);
	std::vector<ConnectionPoint> points;
	points.reserve(type.connectionPoints.size());
	for (const auto& [position, direction] : type.connectionPoints) {
		points.push_back({.position = rotation * position, .direction = rotation * direction});
	}
	return points;
}

} // namespace trillek::building
