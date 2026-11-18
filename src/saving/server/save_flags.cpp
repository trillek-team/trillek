#include "saving/server/save_flags.hpp"

namespace trillek::saving {

std::expected<std::filesystem::path, std::string>
ParseSaveFlag(const std::span<const std::string_view> arguments, const std::filesystem::path& executableDirectory) {
	for (std::size_t i = 0; i < arguments.size(); ++i) {
		if (arguments[i] != "--save") {
			continue;
		}
		if (i + 1 >= arguments.size()) {
			return std::unexpected("--save needs a path");
		}
		return std::filesystem::path(arguments[i + 1]);
	}
	return executableDirectory / "saves" / "hangar.json";
}

std::filesystem::path ExecutableDirectory(const char* argv0) {
	std::error_code error;
	const auto absolute = std::filesystem::absolute(argv0, error);
	return error ? std::filesystem::current_path(error) : absolute.parent_path();
}

} // namespace trillek::saving
