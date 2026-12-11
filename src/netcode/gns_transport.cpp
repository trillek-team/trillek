#include "netcode/gns_transport.hpp"

#include <array>
#include <cassert>
#include <cstring>
#include <format>
#include <map>
#include <optional>
#include <string>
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

// How much GNS queues on one connection, each way. A joining Client is sent the whole world in one Tick, which its
// defaults (512 KB out, 1 MB or 1,000 messages in) can't hold. These are limits, not allocations: far above any world,
// and only there so a peer that stops reading can't use up this end's memory.
constexpr int32 kQueuedBytes = 64 * 1024 * 1024;
constexpr int32 kQueuedMessages = 64 * 1024;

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
		SteamNetworkingUtils()->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_SendBufferSize, kQueuedBytes);
		SteamNetworkingUtils()->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_RecvBufferSize, kQueuedBytes);
		SteamNetworkingUtils()->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_RecvBufferMessages, kQueuedMessages);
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

// Why a connection whose queue overflowed was closed.
constexpr const char* kOverflowReason = "too much was waiting to be sent";

// The largest message GNS sends at all, on either lane.
constexpr std::size_t kLargestMessage = k_cbMaxSteamNetworkingSocketsMessageSizeSend;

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

// Closes a connection after GNS has delivered the reliable messages already sent on it, so a Reject sent just before
// the close still arrives. The reason reaches the peer either way, as the close's debug text.
void CloseLingering(const HSteamNetConnection handle, const std::string_view reason) {
	const std::string text(reason);
	SteamNetworkingSockets()->CloseConnection(handle, k_ESteamNetConnectionEnd_App_Generic, text.c_str(), true);
}

// Puts the seam's two lanes on a GNS connection.
void ConfigureLanes(const HSteamNetConnection handle) {
	SteamNetworkingSockets()->ConfigureConnectionLanes(handle, kLaneCount, nullptr, nullptr);
}

// Sends one whole message on `handle`'s GNS lane for `lane`. False when the connection's queue is too full to take a
// reliable one: the lane has lost a message, so the connection can't go on. An unreliable one may be lost, and a send
// on a connection that has ended is reported by its Disconnected instead.
[[nodiscard]] bool SendOn(const HSteamNetConnection handle, const Lane lane, const std::span<const std::byte> payload) {
	// No Nagle: the caller sends once per Frame or Tick and wants it on the wire now, not batched with the next.
	SteamNetworkingMessage_t* message = SteamNetworkingUtils()->AllocateMessage(static_cast<int>(payload.size()));
	std::memcpy(message->m_pData, payload.data(), payload.size());
	message->m_conn = handle;
	message->m_nFlags =
			lane == Lane::Reliable ? k_nSteamNetworkingSend_ReliableNoNagle : k_nSteamNetworkingSend_UnreliableNoNagle;
	message->m_idxLane = static_cast<uint16>(lane == Lane::Reliable ? kReliableLane : kUnreliableLane);
	// GNS owns the message from here, and frees it itself if the send fails. A failure is a negative EResult.
	int64 result = 0;
	SteamNetworkingSockets()->SendMessages(1, &message, &result, true);
	return lane != Lane::Reliable || result != -static_cast<int64>(k_EResultLimitExceeded);
}

// A received GNS message as the seam's event, releasing the message.
Received TakeMessage(SteamNetworkingMessage_t* message, const ConnectionId id) {
	const auto* data = static_cast<const std::byte*>(message->m_pData);
	Received received{id, message->m_idxLane == kReliableLane ? Lane::Reliable : Lane::Unreliable,
			std::vector<std::byte>(data, data + message->m_cbSize)};
	message->Release();
	return received;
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
			ConfigureLanes(handle);
		}
		pair->handles = handles;
		pair->ids = {NextConnectionId(), NextConnectionId()};
		pair->unannounced = {true, true};
		return pair->ids[kConnecting];
	}

	void Send(const ConnectionId connection, const Lane lane, const std::span<const std::byte> payload) override {
		assert(payload.size() <= (lane == Lane::Reliable ? LargestReliableMessage() : LargestUnreliableMessage()));
		if (!IsOpen(connection)) {
			return;
		}
		// A pair hands a message straight to its other end, so nothing queues on the way out to overflow.
		[[maybe_unused]] const bool sent = SendOn(Handle(), lane, payload);
		assert(sent);
	}

	void Disconnect(const ConnectionId connection, const std::string_view reason) override {
		if (!IsOpen(connection)) {
			return;
		}
		CloseLingering(Handle(), reason);
		Forget();
	}

	[[nodiscard]] std::size_t LargestUnreliableMessage() const override { return LargestUnfragmentedMessage(); }
	[[nodiscard]] std::size_t LargestReliableMessage() const override { return kLargestMessage; }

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
				events.emplace_back(TakeMessage(messages[i], id));
			}
		}
	}

	std::shared_ptr<Pair> pair;
	End end;
};

// GNS over UDP: one end with any number of connections, the ones it opened with Connect() or, listening, the ones it
// accepted. GNS reports connection changes through a callback that RunCallbacks() dispatches for every transport in
// the process, so the callback routes each change to its transport, which holds it for its own Poll(). Every call,
// the callback included, comes from the one thread that polls.
class GnsUdpEnd final : public Transport {
public:
	GnsUdpEnd(std::shared_ptr<GnsLibrary> library, const std::optional<std::uint16_t> listenPort) :
			library(std::move(library)), pollGroup(SteamNetworkingSockets()->CreatePollGroup()) {
		if (listenPort) {
			SteamNetworkingIPAddr address{};
			address.Clear();
			address.m_port = *listenPort;
			const SteamNetworkingConfigValue_t option = StatusCallbackOption();
			listenSocket = SteamNetworkingSockets()->CreateListenSocketIP(address, 1, &option);
			if (listenSocket != k_HSteamListenSocket_Invalid) {
				Listeners()[listenSocket] = this;
			}
		}
	}

	~GnsUdpEnd() override {
		while (!connections.empty()) {
			Close(connections.begin()->first, "transport closed");
		}
		if (listenSocket != k_HSteamListenSocket_Invalid) {
			Listeners().erase(listenSocket);
			SteamNetworkingSockets()->CloseListenSocket(listenSocket);
		}
		SteamNetworkingSockets()->DestroyPollGroup(pollGroup);
	}

	GnsUdpEnd(const GnsUdpEnd&) = delete;
	GnsUdpEnd& operator=(const GnsUdpEnd&) = delete;

	// Whether this end listens: it was given a port and got it.
	[[nodiscard]] bool Listening() const { return listenSocket != k_HSteamListenSocket_Invalid; }

	std::expected<ConnectionId, std::string> Connect(const std::string_view address) override {
		if (Listening()) {
			return std::unexpected("a listening end only accepts");
		}
		// GNS parses numeric addresses only; localhost is the one name taken without a lookup.
		std::string text(address);
		if (text.starts_with("localhost:")) {
			text.replace(0, std::string_view("localhost").size(), "127.0.0.1");
		}
		SteamNetworkingIPAddr remote{};
		if (!remote.ParseString(text.c_str()) || remote.m_port == 0) {
			return std::unexpected(std::format("'{}' isn't an IP address and port", address));
		}
		const SteamNetworkingConfigValue_t option = StatusCallbackOption();
		const HSteamNetConnection handle = SteamNetworkingSockets()->ConnectByIPAddress(remote, 1, &option);
		if (handle == k_HSteamNetConnection_Invalid) {
			return std::unexpected(std::format("GNS couldn't start a connection to '{}'", address));
		}
		return Adopt(handle);
	}

	void Send(const ConnectionId connection, const Lane lane, const std::span<const std::byte> payload) override {
		assert(payload.size() <= (lane == Lane::Reliable ? LargestReliableMessage() : LargestUnreliableMessage()));
		if (const auto handle = HandleOf(connection)) {
			if (!SendOn(*handle, lane, payload)) {
				// Both ends learn of it: the peer by the close, and this end from its next Poll().
				SteamNetworkingSockets()
					->CloseConnection(*handle, k_ESteamNetConnectionEnd_App_Generic, kOverflowReason, false);
				ended.emplace_back(*handle, kOverflowReason);
			}
		}
	}

	void Disconnect(const ConnectionId connection, const std::string_view reason) override {
		if (const auto handle = HandleOf(connection)) {
			Close(*handle, reason);
		}
	}

	[[nodiscard]] std::size_t LargestUnreliableMessage() const override { return LargestUnfragmentedMessage(); }
	[[nodiscard]] std::size_t LargestReliableMessage() const override { return kLargestMessage; }

	std::vector<TransportEvent> Poll() override {
		SteamNetworkingSockets()->RunCallbacks();
		std::vector<TransportEvent> events = std::exchange(opened, {});

		// Messages that arrived before a peer closed are delivered ahead of its disconnect.
		std::array<SteamNetworkingMessage_t*, kReceiveBatch> messages{};
		int count = 0;
		while ((count = SteamNetworkingSockets()->ReceiveMessagesOnPollGroup(pollGroup, messages.data(), kReceiveBatch))
				> 0) {
			for (int i = 0; i < count; ++i) {
				const auto found = connections.find(messages[i]->m_conn);
				if (found == connections.end()) {
					messages[i]->Release();
					continue;
				}
				events.emplace_back(TakeMessage(messages[i], found->second.id));
			}
		}

		for (const auto& [handle, reason] : std::exchange(ended, {})) {
			const auto found = connections.find(handle);
			if (found == connections.end()) {
				continue;
			}
			// An outgoing connection that never got through is reported too, so its caller learns why. An incoming one
			// nobody was told about just goes.
			if (found->second.announced || !Listening()) {
				events.emplace_back(Disconnected{found->second.id, reason});
			}
			connections.erase(found);
			Owners().erase(handle);
			SteamNetworkingSockets()->CloseConnection(handle, 0, nullptr, false);
		}
		return events;
	}

private:
	struct Connection {
		ConnectionId id;
		// Whether Connected or Accepted has gone out for it.
		bool announced = false;
	};

	static std::map<HSteamListenSocket, GnsUdpEnd*>& Listeners() {
		static std::map<HSteamListenSocket, GnsUdpEnd*> listeners;
		return listeners;
	}

	// Each connection's transport, by GNS handle.
	static std::map<HSteamNetConnection, GnsUdpEnd*>& Owners() {
		static std::map<HSteamNetConnection, GnsUdpEnd*> owners;
		return owners;
	}

	static SteamNetworkingConfigValue_t StatusCallbackOption() {
		SteamNetworkingConfigValue_t option{};
		option.SetPtr(
				k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged,
				reinterpret_cast<void*>(&GnsUdpEnd::OnStatusChanged));
		return option;
	}

	static void OnStatusChanged(SteamNetConnectionStatusChangedCallback_t* change) {
		const HSteamNetConnection handle = change->m_hConn;
		const auto owner = Owners().find(handle);
		switch (change->m_info.m_eState) {
		case k_ESteamNetworkingConnectionState_Connecting: {
			const auto listener = Listeners().find(change->m_info.m_hListenSocket);
			if (owner == Owners().end() && listener != Listeners().end()) {
				listener->second->Admit(handle);
			}
			break;
		}
		case k_ESteamNetworkingConnectionState_Connected:
			if (owner != Owners().end()) {
				owner->second->Announce(handle);
			}
			break;
		case k_ESteamNetworkingConnectionState_ClosedByPeer:
		case k_ESteamNetworkingConnectionState_ProblemDetectedLocally:
			if (owner != Owners().end()) {
				owner->second->ended.emplace_back(handle, change->m_info.m_szEndDebug);
			}
			else {
				SteamNetworkingSockets()->CloseConnection(handle, 0, nullptr, false);
			}
			break;
		default:
			break;
		}
	}

	void Admit(const HSteamNetConnection handle) {
		if (SteamNetworkingSockets()->AcceptConnection(handle) != k_EResultOK) {
			SteamNetworkingSockets()->CloseConnection(handle, 0, nullptr, false);
			return;
		}
		Adopt(handle);
	}

	ConnectionId Adopt(const HSteamNetConnection handle) {
		ConfigureLanes(handle);
		SteamNetworkingSockets()->SetConnectionPollGroup(handle, pollGroup);
		const ConnectionId id = NextConnectionId();
		connections[handle] = Connection{.id = id};
		Owners()[handle] = this;
		return id;
	}

	void Announce(const HSteamNetConnection handle) {
		auto& connection = connections.at(handle);
		if (std::exchange(connection.announced, true)) {
			return;
		}
		opened.emplace_back(
				Listening() ? TransportEvent{Accepted{connection.id}} : TransportEvent{Connected{connection.id}});
	}

	void Close(const HSteamNetConnection handle, const std::string_view reason) {
		CloseLingering(handle, reason);
		connections.erase(handle);
		Owners().erase(handle);
	}

	[[nodiscard]] std::optional<HSteamNetConnection> HandleOf(const ConnectionId id) const {
		for (const auto& [handle, connection] : connections) {
			if (connection.id == id) {
				return handle;
			}
		}
		return std::nullopt;
	}

	std::shared_ptr<GnsLibrary> library;
	HSteamListenSocket listenSocket = k_HSteamListenSocket_Invalid;
	HSteamNetPollGroup pollGroup;
	std::map<HSteamNetConnection, Connection> connections;
	// Connected and Accepted events for the next Poll().
	std::vector<TransportEvent> opened;
	// Connections the peer closed, GNS lost or a full queue ended, with why, for the next Poll().
	std::vector<std::pair<HSteamNetConnection, std::string>> ended;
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

std::expected<std::unique_ptr<Transport>, std::string> MakeGnsListener(const std::uint16_t port) {
	auto library = GnsLibrary::Acquire();
	if (!library) {
		return std::unexpected(library.error());
	}
	auto end = std::make_unique<GnsUdpEnd>(std::move(*library), port);
	if (!end->Listening()) {
		return std::unexpected(std::format("can't listen on UDP port {}; is something else using it?", port));
	}
	return end;
}

std::expected<std::unique_ptr<Transport>, std::string> MakeGnsClient() {
	auto library = GnsLibrary::Acquire();
	if (!library) {
		return std::unexpected(library.error());
	}
	return std::make_unique<GnsUdpEnd>(std::move(*library), std::nullopt);
}

} // namespace trillek::netcode
