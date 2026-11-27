# Computers

Players run what they build with virtual Computers (see [the game brief](../game-brief.md)). A Computer is a Part
that emulates a real CPU through the team's vcomputer library, and its Devices are Parts wired to it. Terms are in
[`GLOSSARY.md`](../../GLOSSARY.md), under Computers and Devices.

## How it plays

### Computers and Devices

- Every placeable Computer runs a TR3200 booting `roms/type1.ffi`. The Part type fixes the CPU and the ROM.
- A Computer powers on and boots as soon as it is placed or loaded. There is no power switch. A Screen shows its
  placeholder until a Computer first drives it.
- A Computer steps at its CPU's clock as a fixed number of cycles per Tick, on the Server only. Clients receive the
  Screen's contents as Stream Replication deltas.
- Two Device types exist: the Screen (output) and the Keyboard (input). A new Device type can be added without
  changing the Computer or the existing Devices.
- Some Part types bundle a Computer with its Devices, prewired and never rewired: the `vidstand` (Computer, Screen
  and Keyboard) and `computer_small` (Computer and Screen). Their Computers still take more Devices by Wire.

### Wiring

- In Wire mode (V), a left click picks a Part and a second left click on another Part makes a Wire between them.
  Picking both ends of an existing Wire removes it. Escape cancels a picked end, or leaves Wire mode when nothing is
  picked.
- Wire mode draws every Wire as a line between its Parts, hidden behind walls, with the aimed Part's Wires brighter.
  The first pick stays tinted with a line from the crosshair to it, and the second end is tinted green or red by
  whether the Wire would be allowed. Every Player sees every Wire.
- Only a Wire between a Device and a Computer does anything: it plugs the Device into the Computer's lowest free slot.
  Other Wires (Device to Device, Computer to Computer) are kept, saved and drawn, but carry nothing yet.
- Limits: both ends on one Structure, at most one Wire per pair of Parts, a Device wired to at most one Computer, and
  32 slots per Computer. Plain blocks can't be wired. Only the second end has to be within Interaction Range, so a
  Player can walk between picks.
- Plugging a Device in reboots its Computer, because `type1` looks for Devices only at boot. Unplugging, whether by
  removing a Wire or the Device, never reboots, and the Computer keeps running with an empty slot.
- Removing a Computer leaves its Devices in place, blank and inert, ready to wire to another.

### Focus

- E on a Part holding a Keyboard, within Interaction Range, puts the Player in Focus on it. Aiming at a Vidstand
  counts as aiming at its Keyboard. E does nothing on a Screen or a Computer.
- In Focus, every key goes to the Keyboard, and the Avatar stands still. The camera eases in front of the lowest-slot
  Screen plugged into the Keyboard's Computer, with mouse look off. With no Screen, the Player can still look around.
- Focus ends on Escape, or when someone removes the Keyboard. The camera eases back. Looking away never ends Focus.
- Keystrokes reach the Server as Action Commands. Typing isn't predicted, so the Screen answers after a round trip
  online.

### Across a restart

The Save keeps each Computer's CPU state, memory and Device state in a file of its own (a Computer record), so a
running program carries on after a restart. A record that doesn't fit the Computer it is loaded into (another ROM, CPU
or memory size) is dropped, and that Computer cold-boots with a warning. Small losses are accepted: a pending timer
interrupt, and the random number sequence.

## Open

- [DCPU-16N Computer Part](../../.scratch/backlog/issues/39-dcpu16n-computer-part.md): waiting on an upstream
  state-restore fix.
- [Computers in their own world](../../.scratch/backlog/issues/28-computers-in-their-own-world.md): only if profiling
  says so.
- [Further Device types](../../.scratch/backlog/issues/04-further-device-types.md): beeper, RTC, floppy and the rest
  the library offers.
- Interest management: the brief wants Screen state sent only to the Clients that can see it. The netcode leaves room
  for it, and today every Client receives every Screen.
