// Whether a Structure stays whole when a Part goes: a Part that is the only link to others can't be removed, a Part
// inside a loop can, and the Root Part goes only last. Pure logic over hand-built Part types and entries.

#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "building/cell.hpp"
#include "building/connectivity.hpp"
#include "building/orientation.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"

namespace trillek::building {
namespace {

constexpr glm::vec3 kDown{0.0F, -1.0F, 0.0F};
constexpr glm::vec3 kBack{0.0F, 0.0F, 1.0F};

PartType Cube() {
	return {
		.footprint = {1, 1, 1},
		.connectionPoints = {
			{.position = {0.0F, 0.5F, 0.0F}, .direction = {0.0F, 1.0F, 0.0F}},
			{.position = {0.0F, -0.5F, 0.0F}, .direction = kDown},
			{.position = {-0.5F, 0.0F, 0.0F}, .direction = {-1.0F, 0.0F, 0.0F}},
			{.position = {0.5F, 0.0F, 0.0F}, .direction = {1.0F, 0.0F, 0.0F}},
			{.position = {0.0F, 0.0F, -0.5F}, .direction = {0.0F, 0.0F, -1.0F}},
			{.position = {0.0F, 0.0F, 0.5F}, .direction = kBack},
		},
	};
}

// A wedge's Connection Points: its bottom and its back. Its slope, the front and top, has none.
PartType Wedge() {
	return {
		.footprint = {1, 1, 1},
		.connectionPoints = {{.position = {0.0F, -0.5F, 0.0F}, .direction = kDown}, {.position = {0.0F, 0.0F, 0.5F}, .direction = kBack}},
	};
}

// "root" and "cube" are the same shape here; anything else unknown.
const PartType* TypeOf(const std::string_view name) {
	static const PartType cube = Cube();
	static const PartType wedge = Wedge();
	if (name == "root" || name == "cube") {
		return &cube;
	}
	return name == "wedge" ? &wedge : nullptr;
}

PartEntry Entry(const std::string& type, const Cell anchor, const std::uint32_t orientation = 0) {
	return {.type = type, .anchor = anchor, .orientation = orientation};
}

bool Stays(const std::vector<PartEntry>& parts, const Cell removed) { return StaysConnected(parts, removed, TypeOf); }

TEST(ConnectivityTest, a_branch_in_a_line_goes_from_its_end_but_not_from_its_middle) {
	const std::vector<PartEntry> line{Entry("root", {0, 0, 0}), Entry("cube", {1, 0, 0}), Entry("cube", {2, 0, 0})};
	EXPECT_FALSE(Stays(line, {1, 0, 0}));
	EXPECT_TRUE(Stays(line, {2, 0, 0}));
}

TEST(ConnectivityTest, one_check_answers_for_every_part_of_a_long_line) {
	std::vector<PartEntry> line{Entry("root", {0, 0, 0})};
	for (int x = 1; x < 3000; ++x) {
		line.push_back(Entry("cube", {x, 0, 0}));
	}
	const RemovalCheck check(line, TypeOf);
	EXPECT_TRUE(check.Stays({2999, 0, 0}));
	EXPECT_FALSE(check.Stays({2998, 0, 0}));
	EXPECT_FALSE(check.Stays({1, 0, 0}));
	EXPECT_FALSE(check.Stays({0, 0, 0})) << "the Root Part goes last";
}

TEST(ConnectivityTest, a_part_in_a_loop_can_go) {
	const std::vector<PartEntry> ring{
		Entry("root", {0, 0, 0}), Entry("cube", {1, 0, 0}), Entry("cube", {0, 0, 1}), Entry("cube", {1, 0, 1})
	};
	EXPECT_TRUE(Stays(ring, {1, 0, 0}));
	EXPECT_TRUE(Stays(ring, {0, 0, 1}));
	EXPECT_TRUE(Stays(ring, {1, 0, 1}));
}

TEST(ConnectivityTest, the_root_part_goes_only_when_it_is_the_last) {
	EXPECT_FALSE(Stays({Entry("root", {0, 0, 0}), Entry("cube", {1, 0, 0})}, {0, 0, 0}));
	EXPECT_TRUE(Stays({Entry("root", {0, 0, 0})}, {0, 0, 0}));
}

TEST(ConnectivityTest, a_wedge_touching_a_cube_only_at_its_slope_is_not_joined) {
	// A wedge at (1, 0, 1) behind the cube at (1, 0, 0), a leaf at (0, 0, -1) to remove.
	const std::vector<PartEntry> slope{
		Entry("root", {0, 0, 0}), Entry("cube", {1, 0, 0}), Entry("cube", {0, 0, -1}), Entry("wedge", {1, 0, 1}, 0)
	};
	EXPECT_FALSE(Stays(slope, {0, 0, -1})) << "the wedge hangs by its slope, which has no Connection Point";

	// Turned so its back faces the cube, the same wedge is joined.
	const auto turned = OrientationFacing(kBack, Face::Back, 0);
	ASSERT_TRUE(turned.has_value());
	const std::vector<PartEntry> joined{
		Entry("root", {0, 0, 0}), Entry("cube", {1, 0, 0}), Entry("cube", {0, 0, -1}), Entry("wedge", {1, 0, 1}, *turned)
	};
	EXPECT_TRUE(Stays(joined, {0, 0, -1}));
}

TEST(ConnectivityTest, a_part_of_an_unknown_type_has_no_connection_points) {
	const std::vector<PartEntry> parts{Entry("root", {0, 0, 0}), Entry("girder", {1, 0, 0}), Entry("cube", {0, 0, -1})};
	EXPECT_FALSE(Stays(parts, {0, 0, -1}));
}

TEST(ConnectivityTest, two_parts_are_joined_only_where_their_connection_points_meet) {
	const PartType cube = Cube();
	const PartType wedge = Wedge();
	EXPECT_TRUE(PartsJoined(Entry("cube", {0, 0, 0}), cube, Entry("cube", {1, 0, 0}), cube));
	EXPECT_TRUE(PartsJoined(Entry("cube", {0, 0, 0}), cube, Entry("wedge", {0, 1, 0}), wedge)) << "by its bottom";
	EXPECT_FALSE(PartsJoined(Entry("cube", {0, 0, 0}), cube, Entry("wedge", {0, 0, 1}), wedge)) << "its slope";
	EXPECT_FALSE(PartsJoined(Entry("cube", {0, 0, 0}), cube, Entry("cube", {2, 0, 0}), cube)) << "a gap";
	EXPECT_FALSE(PartsJoined(Entry("cube", {0, 0, 0}), cube, Entry("cube", {1, 1, 0}), cube)) << "only an edge";
}

} // namespace
} // namespace trillek::building
