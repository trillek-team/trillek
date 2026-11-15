// The Screen's delta for Stream Replication: what EncodeScreenDelta writes, applied to the value it was computed
// against, gives the new value, whatever changed.

#include <cstdint>
#include <string>

#include <gtest/gtest.h>

#include "computers/screen.hpp"

namespace trillek::computers {
namespace {

// A driven Screen part way through a program: some text, a blinking cursor, the default font.
ScreenOutput Running() {
	ScreenOutput output;
	output.driven = true;
	output.revision = 10;
	for (std::size_t i = 0; i < 80; ++i) {
		output.text[i] = static_cast<std::uint16_t>(0x0F00U | ('A' + i % 26));
	}
	output.cursor = true;
	output.cursorBlink = true;
	output.cursorColumn = 3;
	output.cursorRow = 2;
	output.cursorColor = 15;
	output.cursorEnd = 7;
	output.cursorShown = true;
	return output;
}

ScreenOutput Applied(ScreenOutput baseline, const std::string& delta) {
	const auto applied = ApplyScreenDelta(baseline, delta);
	EXPECT_TRUE(applied.has_value()) << applied.error();
	return baseline;
}

TEST(ScreenDelta, a_full_sync_carries_the_whole_screen_onto_a_blank_one) {
	const ScreenOutput current = Running();
	const auto delta = EncodeScreenDelta(nullptr, current);
	ASSERT_TRUE(delta.has_value());
	EXPECT_EQ(Applied({}, *delta), current);
}

TEST(ScreenDelta, nothing_is_sent_while_the_revision_has_not_moved) {
	const ScreenOutput current = Running();
	EXPECT_FALSE(EncodeScreenDelta(&current, current).has_value());
}

TEST(ScreenDelta, typed_characters_travel_as_a_small_run_and_round_trip) {
	const ScreenOutput baseline = Running();
	ScreenOutput current = baseline;
	current.text[400] = 0x0F68;
	current.text[401] = 0x0F69;
	current.text[1199] = 0x0F21;
	current.cursorColumn = 2;
	current.cursorRow = 10;
	++current.revision;

	const auto delta = EncodeScreenDelta(&baseline, current);
	ASSERT_TRUE(delta.has_value());
	EXPECT_EQ(Applied(baseline, *delta), current);
	EXPECT_EQ(delta->find("font"), std::string::npos) << "the font didn't change, so it isn't sent";
	EXPECT_LT(delta->size(), 200U) << *delta;
}

TEST(ScreenDelta, a_cursor_blink_alone_sends_no_text_or_font) {
	const ScreenOutput baseline = Running();
	ScreenOutput current = baseline;
	current.cursorShown = false;
	++current.revision;

	const auto delta = EncodeScreenDelta(&baseline, current);
	ASSERT_TRUE(delta.has_value());
	EXPECT_EQ(Applied(baseline, *delta), current);
	EXPECT_EQ(delta->find("text"), std::string::npos);
	EXPECT_EQ(delta->find("font"), std::string::npos);
}

TEST(ScreenDelta, a_font_change_round_trips) {
	const ScreenOutput baseline = Running();
	ScreenOutput current = baseline;
	for (std::size_t i = 0; i < current.font.size(); ++i) {
		current.font[i] = static_cast<std::uint8_t>(0xA5U ^ i);
	}
	current.userFont = true;
	++current.revision;

	const auto delta = EncodeScreenDelta(&baseline, current);
	ASSERT_TRUE(delta.has_value());
	EXPECT_EQ(Applied(baseline, *delta), current);
}

// The largest a Stream message about one Screen gets: every cell and the font changed at once. It goes on the
// reliable lane, which a transport splits into packets, so this keeps it to a few of them.
constexpr std::size_t kPracticalReliableMessage = 8 * 1024;

TEST(ScreenDelta, a_full_redraw_with_a_new_font_round_trips_within_a_practical_reliable_message) {
	const ScreenOutput baseline = Running();
	ScreenOutput current = baseline;
	for (std::size_t i = 0; i < current.text.size(); ++i) {
		current.text[i] = static_cast<std::uint16_t>(~baseline.text[i]);
	}
	for (std::size_t i = 0; i < current.font.size(); ++i) {
		current.font[i] = static_cast<std::uint8_t>(~baseline.font[i]);
	}
	current.userFont = true;
	current.cursor = false;
	++current.revision;

	const auto delta = EncodeScreenDelta(&baseline, current);
	ASSERT_TRUE(delta.has_value());
	EXPECT_EQ(Applied(baseline, *delta), current);
	EXPECT_LT(delta->size(), kPracticalReliableMessage);
}

TEST(ScreenDelta, a_run_outside_the_screen_is_an_error) {
	ScreenOutput output;
	EXPECT_FALSE(ApplyScreenDelta(output, R"({"revision":1,"driven":true,"text":[[1199,"AAAAAA=="]]})").has_value());
	EXPECT_FALSE(ApplyScreenDelta(output, "not json").has_value());
}

} // namespace
} // namespace trillek::computers
