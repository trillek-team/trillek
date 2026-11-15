#pragma once

#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

// The rules a username keeps on a Server. They guard against mistakes, not impostors: there are no credentials, so
// whoever gives a name holds it while connected.
namespace trillek::netcode {

// The longest username, in characters (Unicode code points), not bytes.
inline constexpr std::size_t kLongestUsername = 32;

// `username` with surrounding whitespace trimmed, if what is left is 1 to kLongestUsername printable characters of
// well-formed UTF-8, without the U+FFFD the wire puts in place of a byte that wasn't. The error says which rule it
// breaks. A username that trims to nothing is a guest's, which the caller handles before asking.
[[nodiscard]] std::expected<std::string, std::string> CheckUsername(std::string_view username);

// `username` with ASCII whitespace trimmed from both ends.
[[nodiscard]] std::string_view TrimUsername(std::string_view username);

// Whether two usernames name the same Player: equal ignoring the case of ASCII letters. Other letters must match
// exactly, so `Ålice` and `åLICE` are two Players.
[[nodiscard]] bool SameUsername(std::string_view a, std::string_view b);

// `username` as SameUsername compares it, for keying records by username.
[[nodiscard]] std::string UsernameKey(std::string_view username);

} // namespace trillek::netcode
