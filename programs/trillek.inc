; trillek.inc - what every Trillek TR3200 program includes: Trillek's Device IDs, the Boot ROM's warm-reboot entry,
; the memory map the shipped programs share and the Drive's interrupt message.
;
; RULE: jump and call to labels only with rjmp and rcall, never jmp or call. vasm's absolute jmp/call to a label stores
; the address undivided where the TR3200 spec (and vcomputer) divide it by 4, so the jump lands at four times the
; address (ADR 0013). A jump to an address held in a register (mov %r0, BOOT_WARM, then jmp %r0) is fine. vcomputer
; also shifts a 32-bit jmp/call literal, which the spec says not to, so avoid that form too.
;
; Programs are built with tools/assemble-programs.sh. Disk programs are built for RAM 0 (.org 0) and the Boot ROM for
; 0x100000, one .org each.

; --- Devices, found by scanning the 32 slots' enumeration blocks (0x110000 + slot * 0x100) ---
DEVICE_BLOCKS      .equ 0x110000        ; slot 0's block
DEVICE_BLOCKS_END  .equ 0x112000        ; one past slot 31's
DEVICE_BLOCK_SIZE  .equ 0x100
; A block: byte 0 is 0xFF when a Device is plugged in, then its type, subtype and ID bytes, its vendor ID as a
; double word, and the command and registers as words.
DEV_PRESENT        .equ 0x00
DEV_TYPE           .equ 0x01
DEV_SUBTYPE        .equ 0x02
DEV_ID             .equ 0x03
DEV_VENDOR         .equ 0x04
DEV_CMD            .equ 0x08
DEV_A              .equ 0x0A
DEV_B              .equ 0x0C
DEV_C              .equ 0x0E
DEV_D              .equ 0x10
DEV_E              .equ 0x12

; vcomputer's Text Display Adapter (the Screen): graphics type, TDA subtype. Command 0 points its text buffer at B:A.
TDA_TYPE           .equ 0x0E
TDA_SUBTYPE        .equ 0x01
TDA_CMD_TEXT       .equ 0x00

; vcomputer's M5FDD (the Drive): mass storage type, floppy subtype, ID 0x01, vendor 0x1EB37E91.
M5FDD_TYPE         .equ 0x08
M5FDD_SUBTYPE      .equ 0x01
M5FDD_ID           .equ 0x01
M5FDD_VENDOR       .equ 0x1EB37E91
M5FDD_SET_INT      .equ 0x00            ; A = interrupt message; 0 means none
M5FDD_READ_SECTOR  .equ 0x01            ; A, B = DMA address low and high words; C = head << 15 | track << 8 | sector
M5FDD_SECTORS_PER_TRACK .equ 8          ; sectors count from 1, and the library refuses the 8th: 1 to 7 work
M5FDD_NO_MEDIA     .equ 0               ; status (D)
M5FDD_READY        .equ 1
M5FDD_READY_WP     .equ 2
M5FDD_BUSY         .equ 3

; vcomputer's generic keyboard: HID type, Western/Latin subtype. Command 1 moves the oldest key event's keycode into A,
; and E counts the events waiting.
GKEYB_TYPE         .equ 0x03
GKEYB_SUBTYPE      .equ 0x01
GKEYB_CMD_PULL     .equ 0x01

; Trillek's own Devices: vendor 0x7E11E600, ID 0x01.
TRILLEK_VENDOR     .equ 0x7E11E600
BUTTON_TYPE        .equ 0x10            ; Ship Sensors, binary input array
BUTTON_SUBTYPE     .equ 0x00
DOOR_TYPE          .equ 0x12            ; Hydraulic/Pneumatic Actuators, generic door controller
DOOR_SUBTYPE       .equ 0x00
BUTTON_CMD_MESSAGE .equ 0               ; takes the interrupt message from the value last written to A; writing 0 to A clears the count
DOOR_CMD_OPEN      .equ 1               ; A reads 1 open, 0 closed; the commands set A at once
DOOR_CMD_CLOSE     .equ 2

; vcomputer's built-in timer (the PIT), at fixed addresses, counting down at 100 kHz. Timer 0 reloads from RE0 and, with
; its interrupt on, raises TIMER_INT_MSG each time it runs out; timer 1 only counts. CFG: bit 0 runs timer 0, bit 1 its
; interrupt, bit 3 runs timer 1.
TIMER_TMR0         .equ 0x11E000
TIMER_RE0          .equ 0x11E004
TIMER_TMR1         .equ 0x11E008
TIMER_CFG          .equ 0x11E010
TIMER_INT_MSG      .equ 1
TIMER_HZ           .equ 100000

; --- Memory ---
STACK_TOP          .equ 0x020000        ; the end of a Computer's 128 KiB of RAM
VECTOR_TABLE       .equ 0x010000        ; interrupt vector table: message m's handler address is at VECTOR_TABLE + m * 4
SCREEN_BUFFER      .equ 0x002000        ; where the shipped programs point the Screen's 40 x 30 text buffer (2400 bytes)
SCREEN_BYTES       .equ 2400
PROGRAM_VARS       .equ 0x003000        ; a Disk program's variables
DISK_SECTORS       .equ 16              ; the Boot ROM loads 16 sectors (8 KiB) of the Disk to RAM 0 and jumps to 0

; --- The Boot ROM ---
; Where a program jumps (through a register, see the rule above) to run the Boot ROM again, scan and load again,
; without a power cycle.
BOOT_WARM          .equ 0x100000
; The message every shipped program asks its Drive to interrupt with, so a swapped Disk wakes the Boot ROM and makes a
; running program jump to BOOT_WARM. Its handler sits at VECTOR_TABLE + DRIVE_INT_MSG * 4.
DRIVE_INT_MSG      .equ 2
; The message the airlock program asks its Buttons to interrupt with.
BUTTON_INT_MSG     .equ 3
