# GameNetworkingSockets behind a transport seam

The netcode reaches the network only through a transport seam in `src/netcode/transport.hpp`. It moves whole
messages on a reliable-ordered lane and an unreliable lane, names connections by Trillek's own `ConnectionId`, reports
the largest unreliable message it sends without splitting and the largest reliable message it carries at all, raises
connect, accept and disconnect events (a disconnect with a reason), and does its work when the caller polls it once
per Frame. Addresses are strings the transport interprets.

Behind it, GameNetworkingSockets (1.6.1, from vcpkg) is Phase 3's transport, and its socket pair is the Integrated
Server's loopback. An in-memory transport (two queues, no threads, no clock) carries the netcode's GTests, and a
Network Conditioner wraps any transport to add lag, jitter and loss from a seed. One contract suite proves every
transport.

GNS covers what takes the longest to get right (reliability, fragmentation, congestion control, encryption) and its
Steam path is the shortest, but it doesn't run in a browser. A web Client may later need WebRTC data channels or
WebTransport beside it or in its place, so the seam offers only what those can offer too. Nothing past it names a GNS
type, handle or flag, and GNS links privately into `trillek_game`, so no other file can include its headers. The
largest unreliable message matters because WebTransport datagrams can't be split; Replication fits its Snapshot
messages to it rather than relying on GNS to fragment them. Likewise the Server splits every Stream send under a cap
that stays under the largest reliable message (ADR 0004, amended 2026-11-15), so no send needs a transport that carries
any size.

## Considered options

- **yojimbo**: the runner-up. Lighter, with a loopback and a network simulator, and its custom packet I/O keeps a web
  path open; rejected for a weaker Steam path, no lanes or congestion control, a lagging vcpkg port, and one author.
- **ENet**: rejected; no encryption, no loopback, no hook for another transport.
- **GNS used directly, no seam**: rejected; it would tie Commands and Replication to GNS and close the web path.
- **GNS's own fake lag and loss**: rejected for the Network Conditioner, which works on every transport, including the
  in-memory one, and repeats exactly from a seed.

## Consequences

- Lane priorities, network simulation and connection statistics may be exposed as extras, but Commands and
  Replication never depend on them. Encoding stays above the seam (JSON, then a reflection-driven binary encoder),
  never GNS's protobuf.
- Splitting a send doesn't bound how much waits at once: a joining Client's Full Sync goes out in one Tick, and GNS's
  default queue (512 KB per connection) drops what doesn't fit. The GNS transport raises its queues to 64 MB each way,
  and ends a connection that fills even that rather than leave a hole in the reliable lane.
- Connection ids are unique across every transport in the process, so a Server listening through a list of
  transports needs no remapping.
- Each Game ships about 19.4 MB more DLLs (mostly protobuf), and a cold vcpkg cache spends about 340 s once building
  GNS's dependencies.
- The root `project()` enables C, which GNS's exported target requires, and Trillek trims GNS's exported link
  interface to its system libraries, because the protobuf and Abseil it leaks carry an MSVC-only linker flag that
  clang++ rejects.
