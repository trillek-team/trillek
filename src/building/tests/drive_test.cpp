// The `drive` Part state's payload: what parses, and the Disk a new Drive holds.

#include <optional>
#include <string>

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

} // namespace
} // namespace trillek::building
