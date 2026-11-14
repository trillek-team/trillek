#include "netcode/conditioner_flags.hpp"

#include <format>

#include "netcode/flag_number.hpp"

namespace trillek::netcode {

std::expected<ConditionerSettings, std::string> ParseConditionerFlags(const std::span<const std::string_view> arguments) {
	ConditionerSettings settings;
	for (std::size_t i = 0; i < arguments.size(); ++i) {
		const std::string_view flag = arguments[i];
		if (flag != "--net-lag" && flag != "--net-jitter" && flag != "--net-loss") {
			continue;
		}
		if (i + 1 >= arguments.size()) {
			return std::unexpected(std::format("{} needs a value", flag));
		}
		const std::string_view value = arguments[++i];
		if (flag == "--net-loss") {
			const auto loss = ParseNumber(value, 0.0F, 100.0F);
			if (!loss) {
				return std::unexpected(std::format("{} '{}' isn't a percentage from 0 to 100", flag, value));
			}
			settings.lossPercent = *loss;
			continue;
		}
		const auto ms = ParseNumber<long long>(value, 0, 60'000);
		if (!ms) {
			return std::unexpected(std::format("{} '{}' isn't whole milliseconds from 0 to 60000", flag, value));
		}
		(flag == "--net-lag" ? settings.lag : settings.jitter) = std::chrono::milliseconds(*ms);
	}
	return settings;
}

} // namespace trillek::netcode
