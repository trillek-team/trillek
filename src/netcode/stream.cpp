#include "netcode/stream.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <functional>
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

std::optional<std::string> EncodeListChange(
	const flecs::world& world, const StreamList& list, const void* current, std::optional<StreamHeld>& held
) {
	std::set<std::string> now;
	json added = json::array();
	for (std::size_t i = 0; i < list.size(current); ++i) {
		std::string entry = EncodeValue(world, list.entry, list.at(current, i));
		if (!held || !held->entries.contains(entry)) {
			added.push_back(json::parse(entry));
		}
		now.insert(std::move(entry));
	}
	json removed = json::array();
	if (held) {
		for (const auto& entry : held->entries) {
			if (!now.contains(entry)) {
				removed.push_back(json::parse(entry));
			}
		}
	}
	// A Full Sync always says the list, even an empty one, so the Client holds the component.
	const bool fullSync = !held;
	held = StreamHeld{.bytes = {}, .entries = std::move(now)};
	if (!fullSync && added.empty() && removed.empty()) {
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
		// An entry is named by its encoding as this world writes it, so what arrived is decoded and encoded again.
		std::map<std::string, std::size_t> held;
		for (std::size_t i = 0; i < list.size(value); ++i) {
			held.emplace(EncodeValue(world, list.entry, list.at(value, i)), i);
		}
		std::vector<std::size_t> gone;
		for (const auto& removed : delta.at(kRemove)) {
			const EntryValue entry(world, list.entry);
			if (auto decoded = DecodeValue(world, list.entry, entry.Get(), PlainText(removed)); !decoded) {
				return decoded;
			}
			if (const auto found = held.find(EncodeValue(world, list.entry, entry.Get())); found != held.end()) {
				gone.push_back(found->second);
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
		held = StreamHeld{.bytes = std::vector<std::byte>(size), .entries = {}};
		std::memcpy(held->bytes.data(), current, size);
		return encoded;
	}
	std::string encoded = EncodeValue(world, component, current);
	const auto* bytes = reinterpret_cast<const std::byte*>(encoded.data());
	std::vector<std::byte> now(bytes, bytes + encoded.size());
	if (held && held->bytes == now) {
		return std::nullopt;
	}
	held = StreamHeld{.bytes = std::move(now), .entries = {}};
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

std::vector<std::string> SplitStreamChange(
	const flecs::world& world, const flecs::id_t component, const std::string& encoded, const std::size_t largest
) {
	if (ListOf(world, component) == nullptr) {
		return {encoded};
	}
	json delta;
	try {
		delta = json::parse(encoded);
	}
	catch (const std::exception&) {
		return {encoded};
	}

	// Sizes as a message writes them: the empty delta, then each entry with the comma before it.
	const std::size_t empty = json{{kRemove, json::array()}, {kAdd, json::array()}}.dump().size();
	std::vector<std::string> pieces;
	json removed = json::array();
	json added = json::array();
	std::size_t size = empty;
	const auto flush = [&] {
		pieces.push_back(ListDeltaText(std::exchange(removed, json::array()), std::exchange(added, json::array())));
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
