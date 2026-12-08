// Stream Replication of a list: a Full Sync is the delta from empty, a send of any size reaches the Client split
// under the cap, building a list from empty ends where applying its deltas one at a time does, and an edit sends only
// the entries it changed, whatever the order.

#include <algorithm>
#include <cstdint>
#include <variant>
#include <vector>

#include <flecs.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "engine/ecs/opaque_containers.hpp"
#include "netcode/encoding.hpp"
#include "netcode/netcode_module.hpp"
#include "netcode/server/replication.hpp"
#include "netcode/stream.hpp"

namespace trillek::netcode {
namespace {

// A stand-in for a Structure's Part list: one entry per Part, a type and an anchor Cell.
struct TestEntry {
	std::uint32_t type{0};
	std::int32_t x{0};
	std::int32_t y{0};
	std::int32_t z{0};

	[[nodiscard]] auto operator<=>(const TestEntry&) const = default;
};

struct TestList {
	std::vector<TestEntry> entries;
};

void RegisterTestList(flecs::world& world) {
	world.import<NetcodeModule>();
	world.component<TestEntry>()
		.member("type", &TestEntry::type)
		.member("x", &TestEntry::x)
		.member("y", &TestEntry::y)
		.member("z", &TestEntry::z);
	engine::ecs::RegisterVector<TestEntry>(world);
	world.component<TestList>().member<std::vector<TestEntry>>("entries");
	MarkReplicated<TestList, Stream>(world);
	MarkStreamList<TestList, TestEntry, &TestList::entries>(world);
}

TestEntry Entry(const int i) { return {.type = static_cast<std::uint32_t>(i % 6), .x = i, .y = -i, .z = i * 7}; }

// One end of the wire: a world holding one entity with the list.
struct End {
	End() {
		RegisterTestList(world);
		entity = world.entity().set<TestList>({});
	}

	[[nodiscard]] std::vector<TestEntry> Sorted() const {
		auto entries = entity.get<TestList>().entries;
		std::ranges::sort(entries);
		return entries;
	}

	flecs::world world;
	flecs::entity entity;
};

// What the Client does with Stream messages for its one entity: applies every component state in order.
void Deliver(End& client, const std::vector<std::vector<std::byte>>& messages) {
	const flecs::id_t component = client.world.component<TestList>().id();
	for (const auto& bytes : messages) {
		const auto message = DecodeMessage(bytes);
		ASSERT_TRUE(message.has_value()) << message.error();
		const auto* update = std::get_if<StreamUpdate>(&*message);
		ASSERT_NE(update, nullptr);
		for (const auto& entity : update->entities) {
			for (const auto& state : entity.components) {
				auto* value = client.entity.try_get_mut<TestList>();
				const auto applied = ApplyStreamChange(client.world, component, value, state.value);
				ASSERT_TRUE(applied.has_value()) << applied.error();
			}
		}
	}
}

constexpr std::size_t kCap = 64 * 1024;

TEST(StreamList, AListOverTheCapArrivesWholeAfterTheSplit) {
	End server;
	Replication replication(server.world);
	replication.Spawn(server.entity, "structure");
	auto& list = server.entity.get_mut<TestList>();
	for (int i = 0; i < 3000; ++i) {
		list.entries.push_back(Entry(i));
	}
	End client;

	StreamBaseline baseline;
	const auto messages = replication.PackStream(replication.StreamChanges(baseline), kCap);
	Deliver(client, messages);

	EXPECT_GT(messages.size(), 1U) << "the list fits one message, so this test no longer forces a split";
	for (const auto& message : messages) {
		EXPECT_LE(message.size(), kCap);
	}
	EXPECT_EQ(client.Sorted(), server.Sorted());
}

TEST(StreamList, BuildingFromEmptyEqualsApplyingTheDeltasOneAtATime) {
	End server;
	Replication replication(server.world);
	replication.Spawn(server.entity, "structure");
	End live;
	StreamBaseline liveBaseline;
	const auto send = [&] { Deliver(live, replication.PackStream(replication.StreamChanges(liveBaseline), kCap)); };

	send();
	for (int i = 0; i < 2000; ++i) {
		server.entity.get_mut<TestList>().entries.push_back(Entry(i));
		// Removals now and then, from the middle, as removing Parts does.
		if (i % 7 == 6) {
			auto& entries = server.entity.get_mut<TestList>().entries;
			entries.erase(entries.begin() + i / 2);
		}
		if (i % 50 == 0) {
			send();
		}
	}
	send();
	End joiner;
	StreamBaseline joinerBaseline;
	Deliver(joiner, replication.PackStream(replication.StreamChanges(joinerBaseline), kCap));

	EXPECT_EQ(live.Sorted(), server.Sorted());
	EXPECT_EQ(joiner.Sorted(), server.Sorted());
	EXPECT_FALSE(server.Sorted().empty());
}

TEST(StreamList, NothingChangedSendsNothing) {
	End server;
	Replication replication(server.world);
	replication.Spawn(server.entity, "structure");
	server.entity.get_mut<TestList>().entries.push_back(Entry(1));
	StreamBaseline baseline;

	EXPECT_FALSE(replication.StreamChanges(baseline).empty()) << "a Full Sync sends the list";
	EXPECT_TRUE(replication.StreamChanges(baseline).empty());
}
// The List Delta one send carries for the test entity, read back.
nlohmann::json OnlyDelta(const std::vector<EntityState>& changes) {
	EXPECT_EQ(changes.size(), 1U);
	EXPECT_EQ(changes.front().components.size(), 1U);
	return nlohmann::json::parse(changes.front().components.front().value);
}

TEST(StreamList, AnEditSendsOnlyTheEntriesItChanged) {
	End server;
	Replication replication(server.world);
	replication.Spawn(server.entity, "structure");
	for (int i = 0; i < 100; ++i) {
		server.entity.get_mut<TestList>().entries.push_back(Entry(i));
	}
	End client;
	StreamBaseline baseline;
	Deliver(client, replication.PackStream(replication.StreamChanges(baseline), kCap));

	auto& entries = server.entity.get_mut<TestList>().entries;
	entries.erase(entries.begin() + 40);
	entries.push_back(Entry(100));
	const auto changes = replication.StreamChanges(baseline);
	const auto delta = OnlyDelta(changes);
	Deliver(client, replication.PackStream(changes, kCap));

	EXPECT_EQ(delta.at("remove").size(), 1U);
	EXPECT_EQ(delta.at("add").size(), 1U);
	EXPECT_EQ(client.Sorted(), server.Sorted());
}

TEST(StreamList, AReorderedListSendsNothing) {
	End server;
	Replication replication(server.world);
	replication.Spawn(server.entity, "structure");
	for (int i = 0; i < 100; ++i) {
		server.entity.get_mut<TestList>().entries.push_back(Entry(i));
	}
	StreamBaseline baseline;
	(void) replication.StreamChanges(baseline);

	// Further than the encoder looks ahead for a match.
	std::ranges::reverse(server.entity.get_mut<TestList>().entries);

	EXPECT_TRUE(replication.StreamChanges(baseline).empty());
}

TEST(StreamList, AnEntryMovedAndAnotherReplacedSendsOnlyTheReplacement) {
	End server;
	Replication replication(server.world);
	replication.Spawn(server.entity, "structure");
	for (int i = 0; i < 100; ++i) {
		server.entity.get_mut<TestList>().entries.push_back(Entry(i));
	}
	End client;
	StreamBaseline baseline;
	Deliver(client, replication.PackStream(replication.StreamChanges(baseline), kCap));

	auto& entries = server.entity.get_mut<TestList>().entries;
	std::ranges::rotate(entries, entries.begin() + 30);
	entries[60] = Entry(500);
	const auto changes = replication.StreamChanges(baseline);
	const auto delta = OnlyDelta(changes);
	Deliver(client, replication.PackStream(changes, kCap));

	EXPECT_EQ(delta.at("remove").size(), 1U);
	EXPECT_EQ(delta.at("add").size(), 1U);
	EXPECT_EQ(client.Sorted(), server.Sorted());
}


} // namespace
} // namespace trillek::netcode
