; airlock.asm - the `airlock` Disk: runs an Airlock of two Doors and four Buttons so that the Doors are never open
; together.
;
; Devices are paired by order within each type, by Slot: the first Door controller is Door 1, the second Door 2; Buttons
; 1 and 2 ask for Door 1, Buttons 3 and 4 for Door 2. Extra Devices are ignored. With fewer than two Doors it closes the
; one it found and does nothing more.
;
; On start it asks the Drive to interrupt when its Disk changes, closes the Doors, clears every Button and gives it an
; interrupt message, and starts the timer. Then it sleeps. A wake is a Button's interrupt, the timer's (every
; POLL_TICKS, 50 ms) or the Drive's, and every wake polls everything: vcomputer's interrupts are lossy, so the Buttons'
; counts and the Drive's status are read each time and an interrupt only makes the wake sooner.
;
; A Button pressed for a closed Door starts a swap: close the other Door if it is open, open the asked-for Door once the
; other has been closed for SWAP_WAIT_TICKS (1 s, by timer 1, from its last close command, which the start counts as one),
; then clear every Button. So a press when the other Door has long been closed opens at once. A Button pressed for an open
; Door is cleared and nothing else happens. The Door last opened stays open. When the Drive's status changes the program jumps to the Boot ROM.

	.include "trillek.inc"

POLL_TICKS      .equ TIMER_HZ / 20      ; timer 0's reload: 50 ms
SWAP_WAIT_TICKS .equ TIMER_HZ           ; 1 s between closing one Door and opening the other

; Variables, in RAM above the code (zeroed at start).
DOORS           .equ PROGRAM_VARS       ; 2 double words: the Door controllers' blocks, or 0
BUTTONS         .equ PROGRAM_VARS + 8   ; 4 double words: the Buttons' blocks, or 0
DRIVE           .equ PROGRAM_VARS + 24  ; double word: the Drive's block, or 0
DRIVE_STATUS    .equ PROGRAM_VARS + 28  ; word: its status at start; another one means the Disk changed
SWAP_DOOR       .equ PROGRAM_VARS + 32  ; double word: 0 for no swap, else the Door being opened, 1 or 2
CLOSED_AT       .equ PROGRAM_VARS + 36  ; 2 double words: timer 1 at each Door's last close command
VARS_END        .equ PROGRAM_VARS + 44

	.org 0

start:
	mov %sp, STACK_TOP
	mov %r15, 0
	mov %ia, VECTOR_TABLE
	mov %r0, wake_int
	mov %r1, TIMER_INT_MSG * 4
	store %r1, VECTOR_TABLE, %r0
	mov %r1, BUTTON_INT_MSG * 4
	store %r1, VECTOR_TABLE, %r0
	mov %r0, drive_int
	mov %r1, DRIVE_INT_MSG * 4
	store %r1, VECTOR_TABLE, %r0

	; Clear the variables.
	mov %r0, PROGRAM_VARS
	mov %r1, 0
clear_vars:
	store %r0, %r1
	add %r0, %r0, 4
	ifl %r0, VARS_END
		rjmp clear_vars

	; Find the Devices, in Slot order.
	mov %r0, DOOR_TYPE
	mov %r1, DOOR_SUBTYPE
	mov %r2, DOORS
	mov %r3, 2
	rcall collect
	mov %r0, BUTTON_TYPE
	mov %r1, BUTTON_SUBTYPE
	mov %r2, BUTTONS
	mov %r3, 4
	rcall collect
	mov %r0, M5FDD_TYPE
	mov %r1, M5FDD_SUBTYPE
	mov %r2, DRIVE
	mov %r3, 1
	rcall collect

	; Ask the Drive to interrupt when a Disk goes in or out, and remember its status.
	load %r4, DRIVE
	ifeq %r4, 0
		rjmp close_doors
	mov %r1, DRIVE_INT_MSG
	storew %r4, DEV_A, %r1
	mov %r1, M5FDD_SET_INT
	storew %r4, DEV_CMD, %r1
	loadw %r1, %r4, DEV_D
	storew DRIVE_STATUS, %r1

close_doors:
	load %r0, DOORS
	mov %r1, DOOR_CMD_CLOSE
	rcall door_cmd
	load %r0, DOORS + 4
	mov %r1, DOOR_CMD_CLOSE
	rcall door_cmd

	; Clear every Button and give it its interrupt message.
	mov %r6, BUTTONS
init_buttons:
	load %r0, %r6
	ifeq %r0, 0
		rjmp init_next
	mov %r1, 0
	storew %r0, DEV_A, %r1
	mov %r1, BUTTON_INT_MSG
	storew %r0, DEV_A, %r1
	mov %r1, BUTTON_CMD_MESSAGE
	storew %r0, DEV_CMD, %r1
init_next:
	add %r6, %r6, 4
	ifl %r6, BUTTONS + 16
		rjmp init_buttons

	; Timer 0 wakes the program every POLL_TICKS; timer 1 counts down for the swap's wait.
	mov %r1, POLL_TICKS
	store TIMER_RE0, %r1
	store TIMER_TMR0, %r1
	mov %r1, 0x7FFFFFFF
	store TIMER_TMR1, %r1
	mov %r1, 0x0B                       ; timer 0 on with its interrupt, timer 1 on
	storeb TIMER_CFG, %r1
	load %r1, TIMER_TMR1                ; the close above is each Door's last close command so far
	store CLOSED_AT, %r1
	store CLOSED_AT + 4, %r1
	mov %r15, 0x100                     ; interrupts on

;******************************************************************************
main_loop:
	sleep
	rcall check_drive
	load %r0, DOORS + 4
	ifeq %r0, 0
		rjmp main_loop                  ; fewer than two Doors: nothing more to do
	load %r0, SWAP_DOOR
	ifneq %r0, 0
		rjmp swap_waiting

	; No swap: look for a pressed Button. %r6 walks the Buttons' blocks, %r7 is its index.
	mov %r6, BUTTONS
	mov %r7, 0
scan_buttons:
	load %r0, %r6
	ifeq %r0, 0
		rjmp scan_next
	loadw %r1, %r0, DEV_A
	ifeq %r1, 0
		rjmp scan_next
	mov %r8, 0                          ; the Door it asks for: index 0 for Buttons 1 and 2, 1 for 3 and 4
	ifge %r7, 2
		mov %r8, 1
	lls %r9, %r8, 2
	load %r9, %r9, DOORS
	loadw %r1, %r9, DEV_A
	ifeq %r1, 0
		rjmp start_swap
	mov %r1, 0                          ; its Door is open already: clear the Button and nothing else
	storew %r0, DEV_A, %r1
	rjmp scan_next

start_swap:
	mov %r10, 1
	sub %r10, %r10, %r8                 ; the other Door's index
	lls %r10, %r10, 2
	load %r0, %r10, DOORS
	loadw %r1, %r0, DEV_A
	ifeq %r1, 0
		rjmp swap_begin
	mov %r1, DOOR_CMD_CLOSE
	rcall door_cmd
	load %r1, TIMER_TMR1
	store %r10, CLOSED_AT, %r1
swap_begin:
	add %r1, %r8, 1
	store SWAP_DOOR, %r1
	rjmp main_loop

scan_next:
	add %r6, %r6, 4
	add %r7, %r7, 1
	ifl %r7, 4
		rjmp scan_buttons
	rjmp main_loop

; A swap is under way: once the other Door has been closed for the wait, and reads closed, open the asked-for Door.
swap_waiting:
	load %r3, SWAP_DOOR
	mov %r1, 2
	sub %r1, %r1, %r3                   ; the other Door's index
	lls %r4, %r1, 2
	load %r2, %r4, CLOSED_AT
	load %r1, TIMER_TMR1
	sub %r2, %r2, %r1                   ; ticks since its last close command (the timer counts down)
	ifl %r2, SWAP_WAIT_TICKS
		rjmp main_loop
	load %r0, %r4, DOORS
	loadw %r1, %r0, DEV_A
	ifeq %r1, 0
		rjmp open_door
	mov %r1, DOOR_CMD_CLOSE             ; still open: ask again and wait again
	rcall door_cmd
	load %r1, TIMER_TMR1
	store %r4, CLOSED_AT, %r1
	rjmp main_loop
open_door:
	sub %r1, %r3, 1
	lls %r1, %r1, 2
	load %r0, %r1, DOORS
	mov %r1, DOOR_CMD_OPEN
	rcall door_cmd
	mov %r6, BUTTONS
clear_buttons:
	load %r0, %r6
	ifeq %r0, 0
		rjmp clear_next
	mov %r1, 0
	storew %r0, DEV_A, %r1
clear_next:
	add %r6, %r6, 4
	ifl %r6, BUTTONS + 16
		rjmp clear_buttons
	mov %r0, 0
	store SWAP_DOOR, %r0
	rjmp main_loop

;******************************************************************************
; Interrupts only wake the sleep; main_loop does the work.
wake_int:
	rfi

; The Drive's interrupt: a Disk went in or out.
drive_int:
	rjmp reboot

; Jumps to the Boot ROM when the Drive's status isn't what it was at start.
check_drive:
	load %r0, DRIVE
	ifeq %r0, 0
		ret
	loadw %r1, %r0, DEV_D
	loadw %r2, DRIVE_STATUS
	ifeq %r1, %r2
		ret
	rjmp reboot

; Starts over from the Boot ROM. The timer stops and the Button and timer vectors go null first, so nothing left from
; this program (whose code the next Disk overwrites) is ever jumped to.
reboot:
	mov %r0, 0
	storeb TIMER_CFG, %r0
	mov %r1, TIMER_INT_MSG * 4
	store %r1, VECTOR_TABLE, %r0
	mov %r1, BUTTON_INT_MSG * 4
	store %r1, VECTOR_TABLE, %r0
	mov %r0, BOOT_WARM
	jmp %r0                             ; a register, never a label: the vasm rule in trillek.inc

;******************************************************************************
; Sends command %r1 to the Device whose block is %r0, if there is one.
door_cmd:
	ifeq %r0, 0
		ret
	storew %r0, DEV_CMD, %r1
	ret

; Stores in order, at %r2 onwards as double words, the blocks of up to %r3 Devices of type %r0 and subtype %r1, scanning
; the slots from 0. Clobbers %r4 and %r5.
collect:
	mov %r4, DEVICE_BLOCKS
collect_next:
	ifeq %r4, DEVICE_BLOCKS_END
		ret
	loadb %r5, %r4, DEV_PRESENT
	ifneq %r5, 0xFF
		rjmp collect_skip
	loadb %r5, %r4, DEV_TYPE
	ifneq %r5, %r0
		rjmp collect_skip
	loadb %r5, %r4, DEV_SUBTYPE
	ifneq %r5, %r1
		rjmp collect_skip
	store %r2, %r4
	add %r2, %r2, 4
	sub %r3, %r3, 1
	ifeq %r3, 0
		ret
collect_skip:
	add %r4, %r4, DEVICE_BLOCK_SIZE
	rjmp collect_next
