#include <algorithm>
#include <cstddef>
#include <format>
#include <span>

#include <nlohmann/json.hpp>

#include "computers/screen.hpp"
#include "netcode/encoding.hpp"

namespace trillek::computers {

namespace {

using json = nlohmann::json;

// Changed cells this close together go in one run: a run's start and quotes cost about as much as a few cells.
constexpr std::size_t kRunGap = 4;

constexpr std::size_t kCells = std::tuple_size_v<decltype(ScreenOutput::text)>;

// Cells as little-endian bytes, then base64.
std::string EncodeCells(const std::span<const std::uint16_t> cells) {
	std::vector<std::uint8_t> bytes;
	bytes.reserve(cells.size() * 2);
	for (const std::uint16_t cell : cells) {
		bytes.push_back(static_cast<std::uint8_t>(cell & 0xFFU));
		bytes.push_back(static_cast<std::uint8_t>(cell >> 8U));
	}
	return netcode::Base64Encode(bytes);
}

// Every run of cells that differs from `baseline` (all of them for none), as [start, cells].
json TextRuns(const ScreenOutput* baseline, const ScreenOutput& current) {
	json runs = json::array();
	const auto changed = [&](const std::size_t i) { return baseline == nullptr || baseline->text[i] != current.text[i]; };
	std::size_t i = 0;
	while (i < kCells) {
		if (!changed(i)) {
			++i;
			continue;
		}
		const std::size_t start = i;
		std::size_t end = i + 1;
		for (std::size_t next = end; next < kCells && next - end <= kRunGap; ++next) {
			if (changed(next)) {
				end = next + 1;
			}
		}
		runs.push_back({start, EncodeCells(std::span(current.text).subspan(start, end - start))});
		i = end;
	}
	return runs;
}

bool CursorChanged(const ScreenOutput& a, const ScreenOutput& b) {
	return a.cursor != b.cursor || a.cursorBlink != b.cursorBlink || a.cursorColumn != b.cursorColumn
		|| a.cursorRow != b.cursorRow || a.cursorColor != b.cursorColor || a.cursorStart != b.cursorStart
		|| a.cursorEnd != b.cursorEnd || a.cursorShown != b.cursorShown;
}

json Cursor(const ScreenOutput& output) {
	return {
		{"on", output.cursor},
		{"blink", output.cursorBlink},
		{"column", output.cursorColumn},
		{"row", output.cursorRow},
		{"color", output.cursorColor},
		{"start", output.cursorStart},
		{"end", output.cursorEnd},
		{"shown", output.cursorShown},
	};
}

void ApplyCursor(ScreenOutput& output, const json& cursor) {
	output.cursor = cursor.at("on").get<bool>();
	output.cursorBlink = cursor.at("blink").get<bool>();
	output.cursorColumn = cursor.at("column").get<std::uint8_t>();
	output.cursorRow = cursor.at("row").get<std::uint8_t>();
	output.cursorColor = cursor.at("color").get<std::uint8_t>();
	output.cursorStart = cursor.at("start").get<std::uint8_t>();
	output.cursorEnd = cursor.at("end").get<std::uint8_t>();
	output.cursorShown = cursor.at("shown").get<bool>();
}

std::expected<void, std::string> ApplyRun(ScreenOutput& output, const json& run) {
	const auto start = run.at(0).get<std::size_t>();
	auto bytes = netcode::Base64Decode(run.at(1).get<std::string>());
	if (!bytes) {
		return std::unexpected(bytes.error());
	}
	const std::size_t count = bytes->size() / 2;
	if (bytes->size() % 2 != 0 || start > kCells || count > kCells - start) {
		return std::unexpected(std::format("a run of {} bytes at cell {} doesn't fit the Screen", bytes->size(), start));
	}
	for (std::size_t i = 0; i < count; ++i) {
		output.text[start + i] =
			static_cast<std::uint16_t>((*bytes)[2 * i] | (static_cast<unsigned>((*bytes)[2 * i + 1]) << 8U));
	}
	return {};
}

} // namespace

std::optional<std::string> EncodeScreenDelta(const ScreenOutput* baseline, const ScreenOutput& current) {
	if (baseline != nullptr && baseline->revision == current.revision) {
		return std::nullopt;
	}
	json delta{{"revision", current.revision}, {"driven", current.driven}};
	if (auto runs = TextRuns(baseline, current); !runs.empty()) {
		delta["text"] = std::move(runs);
	}
	if (baseline == nullptr || CursorChanged(*baseline, current)) {
		delta["cursor"] = Cursor(current);
	}
	if (baseline == nullptr || baseline->font != current.font || baseline->userFont != current.userFont) {
		delta["font"] = netcode::Base64Encode(current.font);
		delta["user_font"] = current.userFont;
	}
	return delta.dump();
}

std::expected<void, std::string> ApplyScreenDelta(ScreenOutput& output, const std::string_view delta) {
	try {
		const json document = json::parse(delta);
		if (const auto text = document.find("text"); text != document.end()) {
			for (const auto& run : *text) {
				if (auto applied = ApplyRun(output, run); !applied) {
					return applied;
				}
			}
		}
		if (const auto cursor = document.find("cursor"); cursor != document.end()) {
			ApplyCursor(output, *cursor);
		}
		if (const auto font = document.find("font"); font != document.end()) {
			auto bytes = netcode::Base64Decode(font->get<std::string>());
			if (!bytes || bytes->size() != output.font.size()) {
				return std::unexpected("a Screen's font must be 2048 bytes of base64");
			}
			std::ranges::copy(*bytes, output.font.begin());
			output.userFont = document.at("user_font").get<bool>();
		}
		output.driven = document.at("driven").get<bool>();
		output.revision = document.at("revision").get<std::uint32_t>();
	}
	catch (const json::exception& error) {
		return std::unexpected(std::format("not a Screen delta: {}", error.what()));
	}
	return {};
}

} // namespace trillek::computers
