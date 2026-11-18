#pragma once

#include <optional>

#include <flecs.h>
#include <nlohmann/json.hpp>

// A Computer's record: everything a save keeps of a running Computer so its program carries on after a restart, as one
// JSON document. It holds the CPU state, RAM (base64), NVRAM, the PIT registers, the Beeper frequency, `cycleCarry` and
// `baseCycles`, a Device state per slot, and the ROM's identity (path, size and hash). The save adds and checks which
// Structure and Part it belongs to (saving/server/save_file.hpp); restoring ignores those fields.
namespace trillek::computers {

struct Computer;
struct ComputerRuntime;

// Server-local component on a Computer: a record waiting for the Computer's next boot, which applies it after its
// Devices plug in and it powers on, then removes it. A record that doesn't fit (another CPU, a changed ROM, another RAM
// size, or one that doesn't decode) is dropped with a warning and the Computer cold-boots.
struct PendingComputerRecord {
	nlohmann::json record;
};

// Server-local component on a Computer: a record its boot couldn't apply but must keep, written back unchanged by every
// save. A DCPU-16N's, since the library can't restore that CPU yet; it resumes once the library is fixed upstream.
struct CarriedComputerRecord {
	nlohmann::json record;
};

// The record a save writes for `computer`: the record it carries, else its running state, else the record still
// waiting for its boot (a Computer that faulted keeps it). None for a Computer with none of these.
[[nodiscard]] std::optional<nlohmann::json> RecordComputer(flecs::entity computer);

// Applies a pending record to `computer`, which has just booted into `runtime` with its Devices plugged in and powered
// on. Called by the boot alone.
void RestoreComputer(flecs::entity computer, const Computer& authored, ComputerRuntime& runtime, nlohmann::json record);

} // namespace trillek::computers
