#include "netcode/server/usernames.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>

namespace trillek::netcode {

namespace {

constexpr std::string_view kWhitespace = " \t\r\n\v\f";

// The code point UTF-8 starts at `text[at]`, advancing `at` past it, or nullopt for a malformed or overlong sequence
// or a surrogate.
std::optional<std::uint32_t> NextCodePoint(const std::string_view text, std::size_t& at) {
	const auto lead = static_cast<std::uint8_t>(text[at]);
	std::size_t length = 0;
	std::uint32_t point = 0;
	if (lead < 0x80) {
		++at;
		return lead;
	}
	if ((lead & 0xE0) == 0xC0) {
		length = 2;
		point = lead & 0x1F;
	}
	else if ((lead & 0xF0) == 0xE0) {
		length = 3;
		point = lead & 0x0F;
	}
	else if ((lead & 0xF8) == 0xF0) {
		length = 4;
		point = lead & 0x07;
	}
	else {
		return std::nullopt;
	}
	if (at + length > text.size()) {
		return std::nullopt;
	}
	for (std::size_t i = 1; i < length; ++i) {
		const auto next = static_cast<std::uint8_t>(text[at + i]);
		if ((next & 0xC0) != 0x80) {
			return std::nullopt;
		}
		point = (point << 6) | (next & 0x3F);
	}
	constexpr std::uint32_t kShortest[] = {0, 0, 0x80, 0x800, 0x10000};
	if (point < kShortest[length] || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF)) {
		return std::nullopt;
	}
	at += length;
	return point;
}

// Control characters (C0, DEL and C1) aren't printable; everything else well-formed is.
bool Printable(const std::uint32_t point) { return point >= 0x20 && !(point >= 0x7F && point <= 0x9F); }

} // namespace

std::string_view TrimUsername(std::string_view username) {
	const auto first = username.find_first_not_of(kWhitespace);
	if (first == std::string_view::npos) {
		return {};
	}
	return username.substr(first, username.find_last_not_of(kWhitespace) - first + 1);
}

std::expected<std::string, std::string> CheckUsername(const std::string_view username) {
	const std::string_view trimmed = TrimUsername(username);
	if (trimmed.empty()) {
		return std::unexpected("a username needs at least one character");
	}
	std::size_t characters = 0;
	for (std::size_t at = 0; at < trimmed.size();) {
		const auto point = NextCodePoint(trimmed, at);
		// U+FFFD is what the wire puts in place of a byte that wasn't UTF-8.
		constexpr std::uint32_t kReplacementCharacter = 0xFFFD;
		if (!point || *point == kReplacementCharacter) {
			return std::unexpected("a username must be UTF-8");
		}
		if (!Printable(*point)) {
			return std::unexpected("a username can't hold control characters");
		}
		++characters;
	}
	if (characters > kLongestUsername) {
		return std::unexpected(std::format("a username is at most {} characters", kLongestUsername));
	}
	return std::string(trimmed);
}

std::string UsernameKey(const std::string_view username) {
	std::string key(username);
	std::ranges::transform(key, key.begin(), [](const char c) {
		return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
	});
	return key;
}

bool SameUsername(const std::string_view a, const std::string_view b) { return UsernameKey(a) == UsernameKey(b); }

} // namespace trillek::netcode
