#pragma once

#include <filesystem>
#include <format>
#include <random>
#include <system_error>

namespace trillek::tests {

// A new, empty directory under the system's temporary one, removed with this. No other TempDirectory has it, in this
// process or another: ctest runs each test in a process of its own, several at once. Declare it before whatever
// holds its files open, so that lets go of them first.
class TempDirectory {
public:
	TempDirectory() {
		std::random_device random;
		// create_directory says false for a directory that already exists, so two processes can't both take one.
		do {
			path = std::filesystem::temp_directory_path() / std::format("trillek_test_{:08x}{:08x}", random(), random());
		} while (!std::filesystem::create_directory(path));
	}
	~TempDirectory() {
		std::error_code ignored;
		std::filesystem::remove_all(path, ignored);
	}
	TempDirectory(const TempDirectory&) = delete;
	TempDirectory& operator=(const TempDirectory&) = delete;

	[[nodiscard]] const std::filesystem::path& Path() const { return path; }

private:
	std::filesystem::path path;
};

} // namespace trillek::tests
