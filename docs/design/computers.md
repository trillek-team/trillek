# Computers

Players run what they build with virtual Computers (see [the game brief](../game-brief.md)). A Computer is a Part
that emulates a real CPU through the team's vcomputer library, and its Devices are Parts wired to it. Terms are in
[`GLOSSARY.md`](../../GLOSSARY.md), under Computers and Devices.

## How it plays

### Computers and Devices

- Every placeable Computer (`computer`, `computer_small`, `supercomputer`) runs a TR3200 booting the Boot ROM,
  `roms/boot.ffi`, which loads the program on the Disk its Drive holds (see Boot ROM, Drives and Disks). The Vidstand
  keeps vcomputer's `roms/type1.ffi`, so its typing demo needs no Drive. The Part type fixes the CPU and the ROM.
- A Computer powers on and boots as soon as it is placed or loaded. There is no power switch. A Screen shows its
  placeholder until a Computer first drives it.
- A Computer steps at its CPU's clock as a fixed number of cycles per Tick, on the Server only. Clients receive the
  Screen's contents as Stream Replication deltas.
- Five Device types exist: the Screen (output), the Keyboard, the Drive, the Button (input) and the Door controller. A new Device type can be
  added without changing the Computer or the existing Devices.
- Some Part types bundle a Computer with its Devices, prewired and never rewired: the `vidstand` (Computer, Screen
  and Keyboard) and `computer_small` (Computer and Screen). Their Computers still take more Devices by Wire.

### Wiring

- In Wire mode (V), a left click picks a Part and a second left click on another Part makes a Wire between them.
  Picking both ends of an existing Device-to-Device Wire removes it; a Wire between a Computer and a Device comes off
  with a number key on the Computer instead (below), and picking both ends of one does nothing. Escape drops a held
  end, or leaves Wire mode when nothing is held.
- Wire mode draws every Wire as a line between its Parts, hidden behind walls, with the aimed Part's Wires brighter.
  The first pick stays tinted with a line from the crosshair to it, and the second end is tinted green or red by
  whether the Wire would be allowed. Every Player sees every Wire.
- Only a Wire between a Device and a Computer does anything: it plugs the Device into one of the Computer's Slots.
  Other Wires (Device to Device, Computer to Computer) are kept, saved and drawn, but carry nothing yet.
- The Slot lives on the Wire. Every Device-to-Computer Wire says which Slot its Device sits in, the Server plugs the
  Device into that Slot, and every Player sees the same Slots because the Slot travels with the Wire. A left click that
  finishes a Wire gives it the lowest free Slot. A Slot a bundled Device holds (the Vidstand's or `computer_small`'s
  Screen and Keyboard) is never handed out and can't be chosen.
- In Wire mode a number key, 0 to 9, picks a Slot. Aimed at a wired Device with nothing picked, it moves the Device to
  that Slot, and a Device already there takes the first one's old Slot (a swap). With an end picked and the aim on the
  other end of a Computer and Device pair, it finishes the Wire into that Slot: a Device already in that Slot is
  unplugged, its Wire gone. A key that no Slot rule allows does nothing, and in Focus the number keys go to the
  Keyboard, and in Build mode to the hotbar. Slots 10 to 31 are only reached by a left click's lowest free Slot.
- Picking up: aimed at a Computer with nothing in hand, a number key takes the Wire out of that Slot. Its Device is
  unplugged, without a reboot, and stays in hand as the picked end, ready for a key into another Slot or a click on
  another Computer. An empty Slot or a bundled Device's does nothing. Finishing a Wire into a taken Slot does the same
  for the Device that was there: it comes off and ends up in hand. Escape drops what is in hand, and so does leaving
  Wire mode; nothing is sent, because the Device is already unplugged.
- The Slots panel lists the Computer's Slots 0 to 9 at the left of the screen, one line each: `N: <Part type>`,
  `N: free`, or `N: <Part type> (fixed)` for a bundled Device. The line of the Device the crosshair is on carries a `>`,
  and a last line counts Devices in Slots 10 and up when there are any. It shows only in Wire mode, with the crosshair on a Device wired to
  a Computer, on a Computer, or, with an end in hand, on the other end of a Computer and Device pair that could be
  wired.
- A save from before Slots has Wires without one. They take the lowest free Slots in the Wire list's order when the
  Structure loads, so each Device stays where it was.
- Limits: both ends on one Structure, at most one Wire per pair of Parts, a Device wired to at most one Computer, and
  32 Slots per Computer. Plain blocks can't be wired. Only the second end has to be within Interaction Range, so a
  Player can walk between picks. Moving a Device needs it within Interaction Range.
- Plugging a Device in or moving one reboots its Computer, because the Boot ROM and the programs look for Devices only
  at start. A swap, or several changes in one Tick, reboots it once. Unplugging, whether by removing a Wire or the
  Device, never reboots, and the Computer keeps running with an empty Slot.
- Removing a Computer leaves its Devices in place, blank and inert, ready to wire to another.

### Boot ROM, Drives and Disks

- A Drive is a small squarish box, wired to a Computer like a Screen. It holds one Disk, which ships with the game as a
  raw program binary in `assets/disks/` (`type1` and `airlock` so far). A new Drive holds `airlock`.
- The Boot ROM scans the Computer's slots for its first Drive and first Screen. With a readable Disk it loads the first
  8 KiB of it into RAM at 0 and runs it. With no Drive it writes `NO DRIVE` on the Screen, if there is one, and waits;
  wiring a Drive reboots the Computer. With a Drive holding no Disk it writes `NO DISK` and sleeps until a Disk goes
  in, then loads, with no rewiring.
- A program jumps to the Boot ROM's warm-reboot entry to load again without a power cycle. Every shipped program asks
  its Drive for an interrupt on a Disk change and warm-reboots on it, so a swapped Disk takes over.
- The `type1` Disk echoes the Computer's Keyboard on its Screen, as the Computers' ROM did before the Boot ROM.
- Which Disk a Drive holds is its Part state, `{"disk":"<name>"}`, saved and replicated like a Door's. The Server writes
  a working copy of the Disk for each Drive (a write-protected VCD image under `<save>.d/drives/`, or a temporary
  directory for a Server with no save, keyed by the Structure and the Drive's Cell) and inserts it, so two Drives
  with the same Disk never share a file. The working copy is rewritten whenever the Drive gets its Disk (placing,
  loading) and never read back, so an updated shipped Disk reaches the next load.
- A Drive naming a Disk that doesn't ship (or won't fit its 320 KiB) holds nothing and the Server logs a warning. Its
  Part state keeps the name. Removing the Drive deletes its working copy.
- Swapping a Disk: aiming at a Drive within Interaction Range shows two lines, `(<disk>)` and `E: next (<next>)`, tints
  it, and E swaps in the next shipped Disk (sorted by name, wrapping), in any mode. A Drive naming a Disk that no
  longer ships shows `(<disk>, missing)`, and E swaps in the first. The Client sends `set_drive_disk` (the Drive and the
  Disk by name, an Action Command, not predicted); both worlds check the Drive is in reach and the Disk ships, and the
  Server sets the Part state, so the working copy is rewritten and the Disk inserted as at placing. The Computer isn't
  rebooted by the swap itself: its Boot ROM and programs see the Disk change and warm-reboot. Both worlds read the
  shipped Disks from `assets/disks/` once.
- Whenever the Server gives a Drive a Disk (placing, loading, swapping), it empties the Drive at once and keeps it empty
  for 0.1 s of Ticks before inserting the Disk, so a program polling the Drive's status every 50 ms sees no Disk at
  least once.
- Trillek wraps the library's M5FDD to remember the interrupt message a program sets with command 0. The Computer's
  record saves it in the Drive's entry (`"message"`; a record without one loads as no message), and a load sets it again
  before the Disk goes back in, so the program is interrupted when its Drive's Disk is re-inserted. After a restart the
  Server inserts the named Disk again, and a read in progress is lost.
- The programs are assembly in `programs/`, built into `assets/roms/boot.ffi` and `assets/disks/*.bin` with listings
  beside the source by `tools/assemble-programs.sh` (run by hand; CMake and CI never assemble). Programs jump and call
  to labels only with `rjmp`/`rcall` (vasm's absolute-jump bug, ADR 0013), which `programs/trillek.inc` states.

### Buttons

- A Button is a light-green plate, one Cell, placed only by its back onto a Part's face, and wired to a Computer like any
  Device. Aiming at it within Interaction Range shows "E: press" and tints it, and E presses it in any mode. The press
  reaches the Server as an Action Command, so it counts on the Server only, not predicted. A Button no Computer has
  wired, or whose Computer is off, takes the press and does nothing with it.
- The Device is Trillek's own: type 0x10, subtype 0, device 1, vendor 0x7E11E600. Register A counts presses since it
  was cleared, up to 0xFFFF. A program clears it by writing 0 to A; other writes leave the count alone. Command 0 sets
  the interrupt message to the value last written to A (0 means none, and writing 0 also clears the count, so set the
  message first and read the count before). With a message set, a press raises that interrupt, which stays pending until
  the CPU takes it. The Computer booting clears the count and the message.
- The Computer's record saves each Button's count and message by slot, so a running program's Button carries on across a
  restart. A Wire between a Button and a Door does nothing.

### Door controllers

- Every Door holds a Door controller, a Device wired to a Computer like any other. The Door is then Run by a Computer:
  its program opens and closes it, and no Player can Use it (see [Building](building.md#part-state-and-doors)). A Door
  nobody wired works as it always did.
- The Device is Trillek's own: type 0x12, subtype 0, device 1, vendor 0x7E11E600. Register A reads 0 closed or 1 open,
  refreshed from the Door's Part state every Tick; a write to A is ignored. Command 1 opens and command 2 closes, and
  either sets A at once; other commands do nothing. There is no interrupt and no moving state: a program that wants to
  know the Door arrived reads A on a later Tick.
- A command is only a request. After each Tick's Computer step the Server applies it to the Door's Part state, the way
  a Player's `set_door` does, so every world slides the panels from the replicated state.
- The Computer's record saves an empty state for a Door controller. The Door's state is its Part state.

### Airlocks

- An Airlock is two Doors, four Buttons, a Computer and a Drive holding the `airlock` Disk, all wired to the Computer.
  The program finds its Devices by order within each type, by Slot, so the order they are wired in matters: the two
  Door controllers (Door 1, then Door 2) and the four Buttons (Buttons 1 and 2 ask for Door 1, Buttons 3 and 4 for Door
  2). A Door and its Buttons can sit in any Slots as long as each type's order holds, so wiring the Doors first, then
  the Buttons in pairs, then the Drive (anywhere) is the way to build one. Extra Doors and Buttons are ignored. With
  fewer than two Doors it closes the one it found and does nothing more; a Button with no Door to ask for does nothing.
- On boot it closes both Doors. A Button pressed for a closed Door closes the other Door if it is open, waits until the
  other Door has been closed for a second (by the Computer's timer, from its last close command, which the boot's close
  counts as), opens the asked-for Door, then clears every Button, so presses during the swap are dropped. A press when
  the other Door has long been closed opens at once.
  A Button pressed for an open Door does nothing. The Door last opened stays open, and the two are never open together.
- It shows nothing on a Screen. A missing Disk shows only as Doors that never answer. It wakes on its Buttons' and
  its timer's interrupts and polls every Button and the Drive each time, since vcomputer's interrupts can be lost; a
  changed Disk makes it warm-reboot like every shipped program. So an Airlock restarts on load: its Drive's re-inserted
  Disk warm-reboots it, closing both Doors and dropping any pending presses.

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
- [Further Device types](../../.scratch/backlog/issues/04-further-device-types.md): beeper, RTC and the rest
  the library offers.
- [Inventory and disks as held items](../../.scratch/backlog/issues/53-inventory-and-disks-as-held-items.md)
- [An assembler of our own](../../.scratch/backlog/issues/54-tr3200-assembler.md) (ADR 0013), in place of vasm.
- Interest management: the brief wants Screen state sent only to the Clients that can see it. The netcode leaves room
  for it, and today every Client receives every Screen.
