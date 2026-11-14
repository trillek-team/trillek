#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "netcode/server/server_flags.hpp"

using trillek::netcode::ParseServerFlags;

TEST(ServerFlags, no_flags_gives_port_27800_and_eight_players) {
	const std::vector<std::string_view> arguments{"trillek_server"};

	const auto flags = ParseServerFlags(arguments);

	ASSERT_TRUE(flags.has_value());
	EXPECT_EQ(flags->port, 27800);
	EXPECT_EQ(flags->maxPlayers, 8);
}

TEST(ServerFlags, port_and_max_players_are_read_among_other_flags) {
	const std::vector<std::string_view> arguments{
		"trillek_server", "--net-lag", "100", "--max-players", "4", "--port", "27900"
	};

	const auto flags = ParseServerFlags(arguments);

	ASSERT_TRUE(flags.has_value());
	EXPECT_EQ(flags->port, 27900);
	EXPECT_EQ(flags->maxPlayers, 4);
}

TEST(ServerFlags, a_bad_value_is_an_error_naming_the_flag_and_the_value) {
	for (const auto& [flag, value] : std::vector<std::pair<std::string_view, std::string_view>>{
			 {"--port", "0"}, {"--port", "70000"}, {"--port", "http"}, {"--max-players", "0"}, {"--max-players", "2.5"}}) {
		const std::vector<std::string_view> arguments{"trillek_server", flag, value};

		const auto flags = ParseServerFlags(arguments);

		ASSERT_FALSE(flags.has_value()) << flag << " " << value;
		EXPECT_NE(flags.error().find(flag), std::string::npos) << flags.error();
		EXPECT_NE(flags.error().find(value), std::string::npos) << flags.error();
	}
}

TEST(ServerFlags, a_flag_with_no_value_is_an_error) {
	const std::vector<std::string_view> arguments{"trillek_server", "--port"};

	EXPECT_FALSE(ParseServerFlags(arguments).has_value());
}
