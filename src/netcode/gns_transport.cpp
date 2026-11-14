#include "netcode/gns_transport.hpp"

#include <array>
#include <cassert>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>

#include <steam/isteamnetworkingutils.h>
#include <steam/steamnetworkingsockets.h>

namespace trillek::netcode {
namespace {

// GNS lane indices, one per seam Lane. Two GNS lanes keep a backed-up reliable lane from holding up the unreliable one.
constexpr int kReliableLane = 0;
constexpr int kUnreliableLane = 1;
constexpr int kLaneCount = 2;
constexpr int kReceiveBatch = 64;

// The GNS library, started while anything uses it and stopped after the last user goes.
class GnsLibrary {
public:
	static std::expected<std::shared_ptr<GnsLibrary>, std::string> Acquire() {
		static std::mutex mutex;
		static std::weak_ptr<GnsLibrary> current;
		const std::lock_guard lock(mutex);
		if (auto library = current.lock()) {
			return library;
		}
		SteamDatagramErrMsg error;
		if (!GameNetworkingSockets_Init(nullptr, error)) {
			return std::unexpected(std::string("GameNetworkingSockets_Init failed: ") + error);
		}
		// There are no credentials, so connections run encrypted but unauthenticated.
		SteamNetworkingUtils()->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_IP_AllowWithoutAuth, 1);
		auto library = std::shared_ptr<GnsLibrary>(new GnsLibrary());
		current = library;
		return library;
	}

	~GnsLibrary() { GameNetworkingSockets_Kill(); }

	GnsLibrary(const GnsLibrary&) = delete;
	GnsLibrary& operator=(const GnsLibrary&) = delete;

private:
	GnsLibrary() = default;
};

// The largest message GNS sends in one packet, so it never has to split an unreliable one.
std::size_t LargestUnfragmentedMessage() {
	int32 value = 0;
	size_t size = sizeof(value);
	ESteamNetworkingConfigDataType type{};
	const auto result = SteamNetworkingUtils()->GetConfigValue(
			k_ESteamNetworkingConfig_MTU_DataSize, k_ESteamNetworkingConfig_Global, 0, &type, &value, &size);
	assert(result == k_ESteamNetworkingGetConfigValue_OK || result == k_ESteamNetworkingGetConfigValue_OKInherited);
	(void)result;
	return static_cast<std::size_t>(value);
}

enum End : std::size_t { kConnecting = 0, kListening = 1 };

// What both ends of a pair share: the library, and the open pair's handle and id at each end.
struct Pair {
	std::shared_ptr<GnsLibrary> library;
	std::array<HSteamNetConnection, 2> handles{k_HSteamNetConnection_Invalid, k_HSteamNetConnection_Invalid};
	std::array<ConnectionId, 2> ids{};
	// Each end announces a new connection (Connected or Accepted) on its next poll.
	std::array<bool, 2> unannounced{};
};

class GnsPairEnd final : public Transport {
public:
	GnsPairEnd(std::shared_ptr<Pair> pair, const End end) : pair(std::move(pair)), end(end) {}

	~GnsPairEnd() override {
		if (Handle() != k_HSteamNetConnection_Invalid) {
			Disconnect(pair->ids[end], "transport closed");
		}
	}

	GnsPairEnd(const GnsPairEnd&) = delete;
	GnsPairEnd& operator=(const GnsPairEnd&) = delete;

	std::expected<ConnectionId, std::string> Connect(std::string_view /*address*/) override {
		if (end == kListening) {
			return std::unexpected("the listening end of a pair only accepts");
		}
		if (pair->handles[kConnecting] != k_HSteamNetConnection_Invalid ||
				pair->handles[kListening] != k_HSteamNetConnection_Invalid) {
			return std::unexpected("already connected");
		}
		auto* sockets = SteamNetworkingSockets();
		std::array<HSteamNetConnection, 2> handles{};
		if (!sockets->CreateSocketPair(&handles[kConnecting], &handles[kListening], false, nullptr, nullptr)) {
			return std::unexpected("CreateSocketPair failed");
		}
		for (const auto handle : handles) {
			sockets->ConfigureConnectionLanes(handle, kLaneCount, nullptr, nullptr);
		}
		pair->handles = handles;
		pair->ids = {NextConnectionId(), NextConnectionId()};
		pair->unannounced = {true, true};
		return pair->ids[kConnecting];
	}

	void Send(const ConnectionId connection, const Lane lane, const std::span<const std::byte> payload) override {
		assert(lane == Lane::Reliable || payload.size() <= LargestUnreliableMessage());
		if (!IsOpen(connection)) {
			return;
		}
		// No Nagle: the caller sends once per Frame or Tick and wants it on the wire now, not batched with the next.
		SteamNetworkingMessage_t* message = SteamNetworkingUtils()->AllocateMessage(static_cast<int>(payload.size()));
		std::memcpy(message->m_pData, payload.data(), payload.size());
		message->m_conn = Handle();
		message->m_nFlags = lane == Lane::Reliable ? k_nSteamNetworkingSend_ReliableNoNagle
												   : k_nSteamNetworkingSend_UnreliableNoNagle;
		message->m_idxLane = static_cast<uint16>(lane == Lane::Reliable ? kReliableLane : kUnreliableLane);
		// GNS owns the message from here, and frees it itself if the send fails.
		SteamNetworkingSockets()->SendMessages(1, &message, nullptr, true);
	}

	void Disconnect(const ConnectionId connection, const std::string_view reason) override {
		if (!IsOpen(connection)) {
			return;
		}
		const std::string text(reason);
		SteamNetworkingSockets()->CloseConnection(
				Handle(), k_ESteamNetConnectionEnd_App_Generic, text.c_str(), false);
		Forget();
	}

	[[nodiscard]] std::size_t LargestUnreliableMessage() const override { return LargestUnfragmentedMessage(); }

	std::vector<TransportEvent> Poll() override {
		std::vector<TransportEvent> events;
		if (Handle() == k_HSteamNetConnection_Invalid) {
			return events;
		}
		const ConnectionId id = pair->ids[end];
		if (std::exchange(pair->unannounced[end], false)) {
			events.emplace_back(end == kConnecting ? TransportEvent{Connected{id}} : TransportEvent{Accepted{id}});
		}
		ReceiveInto(events, id);

		// Messages that arrived before the peer closed are delivered above, ahead of the disconnect.
		SteamNetConnectionInfo_t info{};
		if (!SteamNetworkingSockets()->GetConnectionInfo(Handle(), &info)) {
			events.emplace_back(Disconnected{id, "connection lost"});
			Forget();
			return events;
		}
		if (info.m_eState == k_ESteamNetworkingConnectionState_ClosedByPeer ||
				info.m_eState == k_ESteamNetworkingConnectionState_ProblemDetectedLocally) {
			events.emplace_back(Disconnected{id, info.m_szEndDebug});
			SteamNetworkingSockets()->CloseConnection(Handle(), 0, nullptr, false);
			Forget();
		}
		return events;
	}

private:
	[[nodiscard]] HSteamNetConnection Handle() const { return pair->handles[end]; }

	[[nodiscard]] bool IsOpen(const ConnectionId connection) const {
		return Handle() != k_HSteamNetConnection_Invalid && connection == pair->ids[end];
	}

	void Forget() { pair->handles[end] = k_HSteamNetConnection_Invalid; }

	void ReceiveInto(std::vector<TransportEvent>& events, const ConnectionId id) const {
		std::array<SteamNetworkingMessage_t*, kReceiveBatch> messages{};
		int count = 0;
		while ((count = SteamNetworkingSockets()->ReceiveMessagesOnConnection(
						Handle(), messages.data(), kReceiveBatch)) > 0) {
			for (int i = 0; i < count; ++i) {
				const auto* data = static_cast<const std::byte*>(messages[i]->m_pData);
				const Lane lane = messages[i]->m_idxLane == kReliableLane ? Lane::Reliable : Lane::Unreliable;
				events.emplace_back(
						Received{id, lane, std::vector<std::byte>(data, data + messages[i]->m_cbSize)});
				messages[i]->Release();
			}
		}
	}

	std::shared_ptr<Pair> pair;
	End end;
};

} // namespace

std::expected<TransportPair, std::string> MakeGnsSocketPair() {
	auto library = GnsLibrary::Acquire();
	if (!library) {
		return std::unexpected(library.error());
	}
	auto pair = std::make_shared<Pair>(Pair{.library = std::move(*library)});
	return TransportPair{.connecting = std::make_unique<GnsPairEnd>(pair, kConnecting),
			.listening = std::make_unique<GnsPairEnd>(pair, kListening)};
}

} // namespace trillek::netcode
