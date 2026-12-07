#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <vector>

#include <devices/m5fdd.hpp>
#include <devices/media.hpp>
#include <tr3200/tr3200.hpp>
#include <vcomputer.hpp>

#include "computers/server/button_device.hpp"
#include "computers/server/working_copy.hpp"
#include "computers/server/door_controller_device.hpp"

namespace computer = trillek::computer;
using trillek::computers::ButtonDevice;
using trillek::computers::DoorControllerDevice;

namespace {

constexpr unsigned kStepMs = 3;
constexpr unsigned kBaseTicksPerMs = computer::BaseClock / 1000;

// An Airlock on a bare VComputer, no ECS: Door controllers in Slots 0 and 1, Buttons in Slots 2 to 5 and a Drive in 6,
// the committed Boot ROM, and the `airlock` Disk written to a temp directory. Plays the ECS system's part after every
// step: a Door controller's request is applied to the Door, and the Door's state goes back to its A. The never-both-open
// rule is checked after every step of every run.
// A directory under the system's temp that is gone when this is, which is after the Computer and Drive holding its
// Disk are.
struct TempDir {
	std::filesystem::path path = std::filesystem::temp_directory_path() / "trillek_airlock_program_test";
	TempDir() { std::filesystem::remove_all(path); }
	~TempDir() {
		std::error_code ignored;
		std::filesystem::remove_all(path, ignored);
	}
	TempDir(const TempDir&) = delete;
	TempDir& operator=(const TempDir&) = delete;
};

class AirlockProgram : public testing::Test {
protected:
	void SetUp() override {
		const std::filesystem::path assets = TRILLEK_ASSET_DIR;
		const auto written =
			trillek::computers::WriteWorkingCopy(assets / "disks" / "airlock.bin", dir_.path / "airlock.vcd");
		ASSERT_TRUE(written.has_value()) << written.error();

		std::ifstream file(assets / "roms" / "boot.ffi", std::ios::binary);
		rom_.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
		ASSERT_FALSE(rom_.empty());

		for (std::size_t i = 0; i < doors_.size(); ++i) {
			doors_[i] = std::make_shared<DoorControllerDevice>();
			computer_.AddDevice(static_cast<unsigned>(i), doors_[i]);
		}
		for (std::size_t i = 0; i < buttons_.size(); ++i) {
			buttons_[i] = std::make_shared<ButtonDevice>();
			computer_.AddDevice(static_cast<unsigned>(2 + i), buttons_[i]);
		}
		drive_ = std::make_shared<computer::m5fdd::M5FDD>();
		computer_.AddDevice(6, drive_);
		auto media = std::make_shared<computer::Media>((dir_.path / "airlock.vcd").string());
		ASSERT_TRUE(media->isValid());
		drive_->insertFloppy(std::move(media));

		computer_.SetCPU(std::make_unique<computer::TR3200>());
		computer_.SetROM(reinterpret_cast<const trillek::Byte*>(rom_.data()), rom_.size());
	}

	// Powers the Computer on with the Doors in the given states.
	void Boot(const bool door1Open, const bool door2Open) {
		open_ = {door1Open, door2Open};
		for (std::size_t i = 0; i < doors_.size(); ++i) {
			doors_[i]->SetOpen(open_[i]);
		}
		computer_.On();
		CheckRule();
	}

	// One step of simulated time, then the ECS system's part.
	void Step() {
		computer_.Tick(kStepMs * kBaseTicksPerMs);
		now_ += kStepMs;
		for (std::size_t i = 0; i < doors_.size(); ++i) {
			if (const auto request = doors_[i]->TakeRequest()) {
				++requests_;
				open_[i] = *request;
				(*request ? openTakenAt_ : closeTakenAt_)[i] = now_;
			}
			doors_[i]->SetOpen(open_[i]);
		}
		CheckRule();
	}

	void Run(const unsigned ms) {
		for (unsigned elapsed = 0; elapsed < ms; elapsed += kStepMs) {
			Step();
		}
	}

	// Boots both Doors closed and runs until the program has started.
	void BootClosed() {
		Boot(false, false);
		Run(1000);
		ASSERT_FALSE(open_[0] || open_[1]);
	}

	void Press(const std::size_t button) { buttons_[button]->Press(); }

	[[nodiscard]] unsigned PressedCounts() const {
		unsigned total = 0;
		for (const auto& button : buttons_) {
			total += button->Snapshot().count;
		}
		return total;
	}

	TempDir dir_;
	std::array<std::shared_ptr<DoorControllerDevice>, 2> doors_;
	std::array<std::shared_ptr<ButtonDevice>, 4> buttons_;
	std::shared_ptr<computer::m5fdd::M5FDD> drive_;
	computer::VComputer computer_{128 * 1024};
	std::array<bool, 2> open_{};
	// Simulated milliseconds at the step in which each Door controller's last open and last close command was taken.
	std::array<unsigned, 2> openTakenAt_{};
	std::array<unsigned, 2> closeTakenAt_{};
	unsigned now_{0};
	unsigned requests_{0};

private:
	// A run that starts with both Doors open is allowed that until the program first closes one; after that, never.
	void CheckRule() {
		const bool both = open_[0] && open_[1];
		if (!both) {
			armed_ = true;
		}
		if (armed_) {
			EXPECT_FALSE(both) << "both Doors open at " << now_ << " ms";
		}
	}

	bool armed_{false};
	std::vector<char> rom_;
};

} // namespace

TEST_F(AirlockProgram, both_doors_close_on_boot_from_both_open) {
	Boot(true, true);
	Run(1500);

	EXPECT_FALSE(open_[0]);
	EXPECT_FALSE(open_[1]);
	EXPECT_EQ(doors_[0]->A(), 0);
	EXPECT_EQ(doors_[1]->A(), 0);
}

// Each of the four Buttons, one run apiece.
class AirlockButton : public AirlockProgram, public testing::WithParamInterface<std::size_t> {};

TEST_P(AirlockButton, a_button_of_a_closed_door_opens_that_door) {
	BootClosed();

	Press(GetParam());
	Run(2500);

	const std::size_t asked = GetParam() / 2;
	EXPECT_TRUE(open_[asked]);
	EXPECT_FALSE(open_[1 - asked]);
	EXPECT_EQ(PressedCounts(), 0U) << "a swap ends by clearing every Button";
}

INSTANTIATE_TEST_SUITE_P(Buttons, AirlockButton, testing::Values<std::size_t>(0, 1, 2, 3));

TEST_F(AirlockProgram, a_door_opens_only_once_the_other_is_closed_at_least_a_second_later) {
	BootClosed();
	Press(0);
	Run(2500);
	ASSERT_TRUE(open_[0]);

	Press(3);
	Run(2500);

	ASSERT_TRUE(open_[1]);
	ASSERT_FALSE(open_[0]);
	ASSERT_GT(closeTakenAt_[0], 0U);
	EXPECT_GE(openTakenAt_[1] - closeTakenAt_[0], 1000U);
}

TEST_F(AirlockProgram, a_press_when_the_other_door_has_long_been_closed_opens_at_once) {
	BootClosed();
	Run(1500);

	Press(0);
	Run(100);

	EXPECT_TRUE(open_[0]);
	EXPECT_FALSE(open_[1]);
}

TEST_F(AirlockProgram, a_press_by_an_open_door_or_during_a_swap_changes_nothing) {
	BootClosed();
	Press(0);
	Run(2500);
	ASSERT_TRUE(open_[0]);

	// A press for a Door that is open: the Button clears and no Door is asked for anything.
	const unsigned requestsBefore = requests_;
	Press(0);
	Press(1);
	Run(1500);
	EXPECT_EQ(requests_, requestsBefore);
	EXPECT_TRUE(open_[0]);
	EXPECT_EQ(PressedCounts(), 0U);

	// Presses during a swap, which are for the Door being closed and for the one being opened: dropped.
	Press(2);
	Run(300);
	ASSERT_FALSE(open_[0]);
	ASSERT_FALSE(open_[1]);
	Press(0);
	Press(1);
	Press(3);
	Run(2500);
	EXPECT_FALSE(open_[0]);
	EXPECT_TRUE(open_[1]);
	EXPECT_EQ(PressedCounts(), 0U);
}

TEST_F(AirlockProgram, the_doors_are_never_open_together) {
	// The rule is checked on every step of every run; this one runs a mix of boots, presses and quick repeats.
	Boot(true, true);
	Run(1200);
	for (const std::size_t button : {0U, 3U, 2U, 1U, 1U, 2U, 0U, 3U, 3U, 0U}) {
		Press(button);
		Run(700);
		Press((button + 1) % 4);
		Run(1800);
	}
	EXPECT_FALSE(open_[0] && open_[1]);
}
