#pragma once

#include <flecs.h>

// The Server's half of wiring: the handlers that edit a Structure's Wire list, and the reconcile that makes the running
// Computers match it.
namespace trillek::building {

// Tag on a Device that a Wire plugged into its Computer. Devices without it (a Vidstand's, wired by its Part type) are
// never touched by the reconcile.
struct PluggedByWire {};

// Gives each Computer–Device Wire of `structure` that has no Slot the lowest free one (AssignSlots) and writes the list
// back. Runs when a Wire is placed and on every reconcile, so a loaded Structure's old Wires get theirs once its Parts exist.
void AssignWireSlots(flecs::entity structure);

// Registers PluggedByWire, the handlers of PlaceWire, MoveDeviceSlot and RemoveWire, and the PlugWiredDevices system: a FixedStep
// system in PreUpdate, ahead of the Computer Module's BootComputers, that each Tick makes each Device's plugging match
// the Wire lists:
// - a Device end with a Wire to a Computer end and no Computer yet is plugged into the Slot its Wire carries (DeviceSlot,
//   the (WiredTo, computer) pair and PluggedByWire), and one plugged into another Slot of that Computer is moved to it;
//   either reboots a Computer that has booted, by removing its ComputerRuntime, which BootComputers boots again with
//   every Device wired to it (once, however many Devices changed that Tick);
// - a Device with PluggedByWire whose Wire is gone, or whose Computer is gone, is unplugged without a reboot, and a
//   Screen's output is reset to a blank one with a newer revision;
// - every other Wire, and every Device without PluggedByWire, is left alone.
// Wires without a Slot are given one first (AssignWireSlots), in Wire list order, so an old save loads as it was. Called by BuildingServerModule.
void RegisterWiringServer(flecs::world& world);

} // namespace trillek::building
