// The `drive` Part state's payload: what parses, and the Disk a new Drive holds.

#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "building/drive.hpp"

namespace trillek::building {
namespace {

TEST(DrivePayload, a_payload_naming_a_disk_parses_to_its_name) {
	EXPECT_EQ(ParseDrive(R"({"disk":"type1"})"), std::optional<std::string>{"type1"});
}

TEST(DrivePayload, the_default_names_the_airlock_disk_and_round_trips) {
	EXPECT_EQ(kDefaultDisk, "airlock");
	EXPECT_EQ(ParseDrive(DrivePayload(kDefaultDisk)), std::optional<std::string>{"airlock"});
	EXPECT_EQ(DriveStateKind({}).defaultPayload, DrivePayload("airlock"));
}

TEST(DrivePayload, anything_but_an_object_with_one_safe_disk_name_is_refused) {
	for (const char* payload : {
			 "", "not json", "[]", "{}", R"({"disk":3})", R"({"disk":""})", R"({"disk":"a/b"})",
			 R"({"disk":".."})", R"({"disk":"type1","extra":1})", R"({"door":"type1"})",
		 }) {
		EXPECT_FALSE(ParseDrive(payload)) << payload;
	}
}

TEST(NextDisk, goes_to_the_one_after_wraps_at_the_end_and_a_missing_current_goes_to_the_first) {
	const std::vector<std::string> shipped{"airlock", "type1", "zed"};
	EXPECT_EQ(NextDisk(shipped, "airlock"), "type1");
	EXPECT_EQ(NextDisk(shipped, "type1"), "zed");
	EXPECT_EQ(NextDisk(shipped, "zed"), "airlock");
	EXPECT_EQ(NextDisk(shipped, "gone"), "airlock");
}

} // namespace
} // namespace trillek::building
