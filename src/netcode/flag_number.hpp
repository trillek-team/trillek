#pragma once

#include <charconv>
#include <optional>
#include <string_view>

namespace trillek::netcode {

// A command-line flag's value as a number: the whole of `text`, within `lowest` to `highest`. Anything else is
// nullopt, for the flag's parser to report in its own words.
template <typename Number>
[[nodiscard]] std::optional<Number> ParseNumber(
	const std::string_view text, const Number lowest, const Number highest
) {
	Number value{};
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
	if (error != std::errc{} || end != text.data() + text.size() || !(value >= lowest && value <= highest)) {
		return std::nullopt;
	}
	return value;
}

} // namespace trillek::netcode
