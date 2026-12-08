// The 24 orientations and the Connection Points a Part's orientation turns: every orientation is a distinct turn, the
// four spins on each of a cube's six Connection Points reach all 24, and a Part's Connection Points, footprint and
// drawn pose turn with it.

#include <set>
#include <tuple>
#include <vector>

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "building/orientation.hpp"
#include "building/part.hpp"
#include "engine/engine.hpp"

namespace trillek::building {
namespace {

constexpr glm::vec3 kUp{0.0F, 1.0F, 0.0F};
constexpr glm::vec3 kDown{0.0F, -1.0F, 0.0F};
constexpr glm::vec3 kBack{0.0F, 0.0F, 1.0F};

std::vector<float> Entries(const glm::mat3& m) {
	std::vector<float> entries;
	for (int column = 0; column < 3; ++column) {
		for (int row = 0; row < 3; ++row) {
			entries.push_back(m[column][row]);
		}
	}
	return entries;
}

void ExpectNear(const glm::vec3 actual, const glm::vec3 expected, const char* what) {
	EXPECT_LT(glm::length(actual - expected), 1e-5F)
		<< what << ": (" << actual.x << ", " << actual.y << ", " << actual.z << ") wanted (" << expected.x << ", "
		<< expected.y << ", " << expected.z << ")";
}

// A wedge's Connection Points: its bottom and its back, the centers of those faces facing out.
PartType Wedge() {
	return {
		.footprint = {1, 1, 1},
		.connectionPoints = {{.position = {0.0F, -0.5F, 0.0F}, .direction = kDown}, {.position = {0.0F, 0.0F, 0.5F}, .direction = kBack}},
	};
}

TEST(OrientationTest, the_24_orientations_are_distinct_turns) {
	std::set<std::vector<float>> seen;
	for (std::uint32_t i = 0; i < kOrientationCount; ++i) {
		const glm::mat3 m = OrientationMatrix(i);
		EXPECT_FLOAT_EQ(glm::determinant(m), 1.0F) << "orientation " << i << " mirrors";
		EXPECT_EQ(Entries(m * glm::transpose(m)), Entries(glm::mat3{1.0F})) << "orientation " << i << " isn't a turn";
		for (const float entry : Entries(m)) {
			EXPECT_TRUE(entry == -1.0F || entry == 0.0F || entry == 1.0F) << "orientation " << i << " isn't axis-aligned";
		}
		EXPECT_TRUE(seen.insert(Entries(m)).second) << "orientation " << i << " repeats an earlier one";
	}
	EXPECT_EQ(Entries(OrientationMatrix(0)), Entries(glm::mat3{1.0F})) << "orientation 0, a Root Part's, turns";
}

TEST(OrientationTest, four_spins_on_each_of_six_faces_reach_every_orientation) {
	std::set<std::uint32_t> reached;
	for (const Face attach : kFaces) {
		for (std::uint32_t spin = 0; spin < 4; ++spin) {
			const auto orientation = OrientationFacing(FaceNormal(attach), Face::Top, spin);
			ASSERT_TRUE(orientation.has_value());
			reached.insert(*orientation);
		}
	}
	EXPECT_EQ(reached.size(), kOrientationCount);
}

TEST(OrientationTest, a_wedge_attached_by_its_back_on_a_top_face_points_its_back_down_and_spins_its_bottom_around) {
	std::set<std::tuple<float, float, float>> bottoms;
	for (std::uint32_t spin = 0; spin < 4; ++spin) {
		const auto orientation = OrientationFacing(kBack, Face::Top, spin);
		ASSERT_TRUE(orientation.has_value());
		const auto points = OrientedConnectionPoints(Wedge(), *orientation);
		ASSERT_EQ(points.size(), 2U);
		ExpectNear(points[1].direction, kDown, "the back faces the top it attaches to");
		ExpectNear(points[1].position, {0.0F, -0.5F, 0.0F}, "the back sits on the top it attaches to");
		EXPECT_FLOAT_EQ(points[0].direction.y, 0.0F) << "the bottom lies on its side";
		ExpectNear(points[0].position, points[0].direction * 0.5F, "the bottom stays the center of its face");
		bottoms.emplace(points[0].direction.x, points[0].direction.y, points[0].direction.z);
	}
	EXPECT_EQ(bottoms.size(), 4U) << "each spin points the bottom another way";
	EXPECT_EQ(OrientationFacing(kBack, Face::Top, 4), OrientationFacing(kBack, Face::Top, 0)) << "four spins go round";
}

TEST(OrientationTest, a_wedge_attached_by_its_bottom_on_a_top_face_stands_upright) {
	const auto orientation = OrientationFacing(kDown, Face::Top, 0);
	ASSERT_TRUE(orientation.has_value());
	EXPECT_EQ(*orientation, 0U);
	const auto turned = OrientationFacing(kDown, Face::Top, 1);
	ASSERT_TRUE(turned.has_value());
	ExpectNear(OrientationMatrix(*turned) * kUp, kUp, "spun about the top it stands on, it stays upright");
	ExpectNear(OrientedConnectionPoints(Wedge(), *turned)[1].direction, {1.0F, 0.0F, 0.0F}, "a quarter turn about +Y");
}

TEST(OrientationTest, a_connection_point_off_the_axes_meets_no_face) {
	EXPECT_FALSE(OrientationFacing(glm::normalize(glm::vec3{1.0F, 1.0F, 0.0F}), Face::Top, 0).has_value());
}

TEST(OrientationTest, a_footprint_turns_with_its_part) {
	const auto onItsSide = OrientationFacing(kDown, Face::Left, 0);
	ASSERT_TRUE(onItsSide.has_value());
	EXPECT_EQ(OrientedFootprint({1, 2, 1}, *onItsSide), (Cell{2, 1, 1}));
	EXPECT_EQ(OrientedFootprint({1, 2, 1}, 0), (Cell{1, 2, 1}));
}

TEST(OrientationTest, a_part_is_drawn_and_built_turned_by_its_orientation) {
	for (std::uint32_t i = 0; i < kOrientationCount; ++i) {
		engine::spatial::WorldTransform drawn{.orientation = engine::spatial::EulerToQuat(OrientationEuler(i))};
		drawn.ComputeMatrix();
		const glm::mat3 expected = OrientationMatrix(i);
		for (int column = 0; column < 3; ++column) {
			ExpectNear(glm::vec3(drawn.matrix[column]), expected[column], "a column of the drawn turn");
		}
	}
}

} // namespace
} // namespace trillek::building
