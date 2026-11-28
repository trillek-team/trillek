#include "netcode/stream.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <functional>
#include <set>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "netcode/encoding.hpp"

namespace trillek::netcode {

namespace {

using json = nlohmann::json;

// A List Delta's text: {"remove": [...], "add": [...]}, each entry as its encoding reads. Removals apply first.
constexpr const char* kRemove = "remove";
constexpr const char* kAdd = "add";

const StreamDelta* DeltaOf(const flecs::world& world, const flecs::id_t component) {
	return world.entity(component).try_get<StreamDelta>();
}

const StreamList* ListOf(const flecs::world& world, const flecs::id_t component) {
	return world.entity(component).try_get<StreamList>();
}

std::string ListDeltaText(json removed, json added) {
	return PlainText(json{{kRemove, std::move(removed)}, {kAdd, std::move(added)}});
}

// How far past the next unmatched held entry a current one is looked for, so an entry taken out of the middle, which
// shifts the rest down by one, keeps the encodings after it. A list reordered further than this still sends the right
// delta; it only encodes more.
constexpr std::size_t kMatchLookahead = 8;

bool SameList(const StreamList& list, const void* a, const void* b) {
	const std::size_t size = list.size(a);
	if (size != list.size(b)) {
		return false;
	}
	for (std::size_t i = 0; i < size; ++i) {
		if (!list.equal(list.at(a, i), list.at(b, i))) {
			return false;
		}
	}
	return true;
}

std::optional<std::string> EncodeListChange(
	const flecs::world& world, const StreamList& list, const void* current, std::optional<StreamHeld>& held
) {
	const void* before = held ? held->list.get() : nullptr;
	if (before != nullptr && SameList(list, before, current)) {
		return std::nullopt;
	}

	// Each current entry takes the encoding of the held entry it equals, matched in order, or is encoded afresh.
	const std::size_t heldSize = before != nullptr ? list.size(before) : 0;
	std::vector<bool> matched(heldSize, false);
	std::vector<std::string> encoded;
	std::vector<std::size_t> fresh;
	encoded.reserve(list.size(current));
	std::size_t next = 0;
	for (std::size_t i = 0; i < list.size(current); ++i) {
		const void* entry = list.at(current, i);
		const std::size_t end = std::min(heldSize, next + kMatchLookahead);
		std::size_t at = next;
		while (at < end && !list.equal(list.at(before, at), entry)) {
			++at;
		}
		if (at < end) {
			encoded.push_back(held->encoded[at]);
			matched[at] = true;
			next = at + 1;
		}
		else {
			fresh.push_back(i);
			encoded.push_back(EncodeValue(world, list.entry, entry));
		}
	}

	// An entry encoded afresh that a held one left unmatched also encodes was only moved: it is neither removed nor
	// added. The list holds no two equal entries, so the sets are exact.
	std::set<std::string_view> unmatched;
	for (std::size_t i = 0; i < heldSize; ++i) {
		if (!matched[i]) {
			unmatched.insert(held->encoded[i]);
		}
	}
	std::set<std::string_view> freshEncodings;
	json added = json::array();
	for (const std::size_t i : fresh) {
		freshEncodings.insert(encoded[i]);
		if (!unmatched.contains(encoded[i])) {
			added.push_back(json::parse(encoded[i]));
		}
	}
	json removed = json::array();
	for (const std::string_view entry : unmatched) {
		if (!freshEncodings.contains(entry)) {
			removed.push_back(json::parse(entry));
		}
	}

	// A Full Sync always says the list, even an empty one, so the Client holds the component.
	const bool unchanged = held && added.empty() && removed.empty();
	held = StreamHeld{.bytes = {}, .list = list.copy(current), .encoded = std::move(encoded)};
	if (unchanged) {
		return std::nullopt;
	}
	return ListDeltaText(std::move(removed), std::move(added));
}

// One constructed value of a reflected type, for decoding an entry into.
class EntryValue {
public:
	EntryValue(const flecs::world& world, const flecs::id_t type) :
			world(world), type(type), value(ecs_value_new(world.c_ptr(), type)) {}
	~EntryValue() { ecs_value_free(world.c_ptr(), type, value); }

	EntryValue(const EntryValue&) = delete;
	EntryValue& operator=(const EntryValue&) = delete;

	[[nodiscard]] void* Get() const { return value; }

private:
	const flecs::world& world;
	flecs::id_t type;
	void* value;
};

std::expected<void, std::string>
ApplyListChange(const flecs::world& world, const StreamList& list, void* value, const std::string& encoded) {
	json delta;
	try {
		delta = json::parse(encoded);
		if (!delta.at(kRemove).is_array() || !delta.at(kAdd).is_array()) {
			return std::unexpected(std::format("'{}' isn't a List Delta", encoded));
		}
	}
	catch (const std::exception& error) {
		return std::unexpected(std::format("'{}' isn't a List Delta: {}", encoded, error.what()));
	}

	if (!delta.at(kRemove).empty()) {
		// What arrived is decoded and found by equality, which agrees with the encoding, rather than encoding every
		// entry held.
		std::vector<std::size_t> gone;
		for (const auto& removed : delta.at(kRemove)) {
			const EntryValue entry(world, list.entry);
			if (auto decoded = DecodeValue(world, list.entry, entry.Get(), PlainText(removed)); !decoded) {
				return decoded;
			}
			for (std::size_t i = 0; i < list.size(value); ++i) {
				if (list.equal(list.at(value, i), entry.Get())) {
					gone.push_back(i);
					break;
				}
			}
		}
		std::ranges::sort(gone, std::greater{});
		for (const std::size_t index : gone) {
			list.erase(value, index);
		}
	}
	for (const auto& added : delta.at(kAdd)) {
		const EntryValue entry(world, list.entry);
		if (auto decoded = DecodeValue(world, list.entry, entry.Get(), PlainText(added)); !decoded) {
			return decoded;
		}
		list.append(value, entry.Get());
	}
	return {};
}

} // namespace

std::optional<std::string> EncodeStreamChange(
	const flecs::world& world, const flecs::id_t component, const void* current, std::optional<StreamHeld>& held
) {
	if (const StreamList* list = ListOf(world, component)) {
		return EncodeListChange(world, *list, current, held);
	}
	if (const StreamDelta* delta = DeltaOf(world, component)) {
		// The held value advances even when the delta says nothing changed: a component with its own delta promises
		// that whatever it leaves unsent (a Screen whose revision hasn't moved) is unchanged.
		auto encoded = delta->encode(held ? held->bytes.data() : nullptr, current);
		const auto size = static_cast<std::size_t>(ecs_get_type_info(world, component)->size);
		held = StreamHeld{.bytes = std::vector<std::byte>(size), .list = {}, .encoded = {}};
		std::memcpy(held->bytes.data(), current, size);
		return encoded;
	}
	std::string encoded = EncodeValue(world, component, current);
	const auto* bytes = reinterpret_cast<const std::byte*>(encoded.data());
	std::vector<std::byte> now(bytes, bytes + encoded.size());
	if (held && held->bytes == now) {
		return std::nullopt;
	}
	held = StreamHeld{.bytes = std::move(now), .list = {}, .encoded = {}};
	return encoded;
}

std::expected<void, std::string> ApplyStreamChange(
	const flecs::world& world, const flecs::id_t component, void* value, const std::string& encoded
) {
	if (const StreamList* list = ListOf(world, component)) {
		return ApplyListChange(world, *list, value, encoded);
	}
	if (const StreamDelta* delta = DeltaOf(world, component)) {
		return delta->apply(value, encoded);
	}
	return DecodeValue(world, component, value, encoded);
}

std::vector<StreamPiece> SplitStreamChange(
	const flecs::world& world, const flecs::id_t component, const std::string& encoded, const std::size_t largest
) {
	if (ListOf(world, component) == nullptr) {
		return {{.text = encoded, .size = std::nullopt}};
	}
	json delta;
	try {
		delta = json::parse(encoded);
	}
	catch (const std::exception&) {
		return {{.text = encoded, .size = std::nullopt}};
	}

	// Sizes as a message writes them: the empty delta, then each entry with the comma before it. That counts one comma
	// too many in each array that has entries, so a piece's size is at most this.
	const std::size_t empty = json{{kRemove, json::array()}, {kAdd, json::array()}}.dump().size();
	std::vector<StreamPiece> pieces;
	json removed = json::array();
	json added = json::array();
	std::size_t size = empty;
	const auto flush = [&] {
		pieces.push_back({
			.text = ListDeltaText(std::exchange(removed, json::array()), std::exchange(added, json::array())),
			.size = size,
		});
		size = empty;
	};
	const auto take = [&](json& into, json entry) {
		const std::size_t entrySize = entry.dump().size() + 1;
		if (size + entrySize > largest && (!removed.empty() || !added.empty())) {
			flush();
		}
		size += entrySize;
		into.push_back(std::move(entry));
	};
	for (auto& entry : delta.at(kRemove)) {
		take(removed, std::move(entry));
	}
	for (auto& entry : delta.at(kAdd)) {
		take(added, std::move(entry));
	}
	if (!removed.empty() || !added.empty() || pieces.empty()) {
		flush();
	}
	return pieces;
}

} // namespace trillek::netcode
