#include <gtest/gtest.h>

#include <string_view>
#include <vector>

#include "netcode/client/client_flags.hpp"

using trillek::netcode::ClientFlags;
using trillek::netcode::ParseClientFlags;
using trillek::netcode::PlayMode;

namespace {

ClientFlags Parse(std::vector<std::string_view> arguments) {
	arguments.insert(arguments.begin(), "trillek");
	const auto flags = ParseClientFlags(arguments);
	EXPECT_TRUE(flags.has_value()) << flags.error();
	return flags.value_or(ClientFlags{});
}

std::string ErrorFor(std::vector<std::string_view> arguments) {
	arguments.insert(arguments.begin(), "trillek");
	const auto flags = ParseClientFlags(arguments);
	EXPECT_FALSE(flags.has_value());
	return flags ? std::string() : flags.error();
}

} // namespace

TEST(ClientFlags, no_flags_plays_offline_as_a_guest) {
	const ClientFlags flags = Parse({});

	EXPECT_EQ(flags.mode, PlayMode::Offline);
	EXPECT_EQ(flags.username, "");
	EXPECT_EQ(flags.maxPlayers, 8);
}

TEST(ClientFlags, no_flags_leave_the_session_to_the_start_screen) {
	EXPECT_FALSE(Parse({}).sessionChosen);
	EXPECT_FALSE(Parse({"--net-lag", "100"}).sessionChosen) << "a conditioner flag chooses no Session";
}

TEST(ClientFlags, each_session_flag_skips_the_start_screen) {
	EXPECT_TRUE(Parse({"--connect"}).sessionChosen);
	EXPECT_TRUE(Parse({"--host"}).sessionChosen);
	EXPECT_TRUE(Parse({"--username", "alice"}).sessionChosen);
	EXPECT_TRUE(Parse({"--max-players", "4"}).sessionChosen);
}

TEST(ClientFlags, a_bare_connect_joins_localhost_on_the_game_port) {
	const ClientFlags flags = Parse({"--connect", "--username", "bob"});

	EXPECT_EQ(flags.mode, PlayMode::Connecting);
	EXPECT_EQ(flags.address, "localhost:27800");
	EXPECT_EQ(flags.username, "bob");
}

TEST(ClientFlags, connect_takes_an_address_with_or_without_a_port) {
	EXPECT_EQ(Parse({"--connect", "192.168.1.20"}).address, "192.168.1.20:27800");
	EXPECT_EQ(Parse({"--connect", "192.168.1.20:28000"}).address, "192.168.1.20:28000");
	EXPECT_EQ(Parse({"--connect", "localhost"}).address, "localhost:27800");
	EXPECT_EQ(Parse({"--connect", "::1"}).address, "[::1]:27800");
	EXPECT_EQ(Parse({"--connect", "[::1]"}).address, "[::1]:27800");
	EXPECT_EQ(Parse({"--connect", "[::1]:28000"}).address, "[::1]:28000");
}

TEST(ClientFlags, host_opens_on_the_game_port_or_the_one_given) {
	const ClientFlags bare = Parse({"--host", "--username", "alice"});
	EXPECT_EQ(bare.mode, PlayMode::Hosting);
	EXPECT_EQ(bare.hostPort, 27800);
	EXPECT_EQ(bare.username, "alice");

	const ClientFlags given = Parse({"--host", "28000", "--max-players", "3"});
	EXPECT_EQ(given.hostPort, 28000);
	EXPECT_EQ(given.maxPlayers, 3);
}

TEST(ClientFlags, the_net_flags_are_left_for_their_own_parser) {
	const ClientFlags flags = Parse({"--net-lag", "100", "--connect", "10.0.0.2", "--net-loss", "5"});

	EXPECT_EQ(flags.mode, PlayMode::Connecting);
	EXPECT_EQ(flags.address, "10.0.0.2:27800");
}

TEST(ClientFlags, bad_flags_are_errors_that_name_the_flag) {
	EXPECT_NE(ErrorFor({"--host", "--connect"}).find("--host"), std::string::npos);
	EXPECT_NE(ErrorFor({"--connect", "10.0.0.2", "--host"}).find("--connect"), std::string::npos);
	EXPECT_NE(ErrorFor({"--username"}).find("--username"), std::string::npos);
	EXPECT_NE(ErrorFor({"--host", "0"}).find("--host"), std::string::npos);
	EXPECT_NE(ErrorFor({"--host", "70000"}).find("--host"), std::string::npos);
	EXPECT_NE(ErrorFor({"--max-players", "0"}).find("--max-players"), std::string::npos);
	EXPECT_NE(ErrorFor({"--connect", "10.0.0.2:port"}).find("--connect"), std::string::npos);
}
