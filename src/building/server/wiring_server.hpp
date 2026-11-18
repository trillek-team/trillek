#pragma once

#include <flecs.h>

// The Server's half of wiring: the handlers that edit a Structure's Wire list, and the reconcile that makes the running
// Computers match it.
namespace trillek::building {

// Tag on a Device that a Wire plugged into its Computer. Devices without it (a Vidstand's, wired by its Part type) are
// never touched by the reconcile.
struct PluggedByWire {};

// Registers PluggedByWire, the handlers of PlaceWire and RemoveWire, and the PlugWiredDevices system: a FixedStep
// system in PreUpdate, ahead of the Computer Module's BootComputers, that each Tick makes each Device's plugging match
// the Wire lists:
// - a Device end's Screen or Keyboard with a Wire to a Computer end and no Computer yet is plugged into the lowest
//   free slot of the Computer (DeviceSlot, the (WiredTo, computer) pair and PluggedByWire), and a Computer that has
//   booted is rebooted by removing its ComputerRuntime, which BootComputers boots again with every Device wired to it;
// - a Device with PluggedByWire whose Wire is gone, or whose Computer is gone, is unplugged without a reboot, and a
//   Screen's output is reset to a blank one with a newer revision;
// - every other Wire, and every Device without PluggedByWire, is left alone.
// Wires are visited in Wire list order, so a reload gives the same slots. Called by BuildingServerModule.
void RegisterWiringServer(flecs::world& world);

} // namespace trillek::building
