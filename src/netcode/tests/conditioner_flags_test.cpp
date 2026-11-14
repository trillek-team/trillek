#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "netcode/conditioner_flags.hpp"

namespace trillek::netcode {
namespace {

using std::chrono::milliseconds;

auto Parse(const std::vector<std::string_view>& arguments) {
	return ParseConditionerFlags(arguments);
}

TEST(ConditionerFlags, NoFlagsLeaveTheNetworkAlone) {
	const auto settings = Parse({"trillek_client.exe"});

	ASSERT_TRUE(settings.has_value());
	EXPECT_TRUE(settings->IsOff());
}

TEST(ConditionerFlags, ReadsLagJitterAndLossAmongOtherFlags) {
	const auto settings =
			Parse({"trillek_client.exe", "--net-lag", "100", "--username", "alice", "--net-loss", "5", "--net-jitter", "20"});

	ASSERT_TRUE(settings.has_value()) << settings.error();
	EXPECT_EQ(settings->lag, milliseconds(100));
	EXPECT_EQ(settings->jitter, milliseconds(20));
	EXPECT_FLOAT_EQ(settings->lossPercent, 5.0F);
	EXPECT_FALSE(settings->IsOff());
}

TEST(ConditionerFlags, LossMayBeAFraction) {
	const auto settings = Parse({"--net-loss", "2.5"});

	ASSERT_TRUE(settings.has_value()) << settings.error();
	EXPECT_FLOAT_EQ(settings->lossPercent, 2.5F);
}

TEST(ConditionerFlags, RejectsAMissingOrBadValueNamingTheFlag) {
	for (const auto& arguments : std::vector<std::vector<std::string_view>>{
				 {"--net-lag"}, {"--net-lag", "fast"}, {"--net-jitter", "-5"}, {"--net-loss", "120"}, {"--net-loss", "nan"}, {"--net-lag", "10ms"}}) {
		const auto settings = Parse(arguments);

		ASSERT_FALSE(settings.has_value()) << arguments.back();
		EXPECT_NE(settings.error().find(arguments.front()), std::string::npos) << settings.error();
	}
}

} // namespace
} // namespace trillek::netcode
