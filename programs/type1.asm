; type1.asm - the `type1` Disk: echoes its Keyboard on its Screen. A port of vcomputer's asm/tr3200/type1.asm to vasm
; syntax, built for RAM 0, with a vector table for the Drive's interrupt: when the Disk is swapped it jumps to the
; Boot ROM's warm-reboot entry.

	.include "trillek.inc"

; Variables, in RAM above the code.
COL            .equ PROGRAM_VARS        ; byte: the write cursor's column
ROW            .equ PROGRAM_VARS + 1    ; byte: its row
BLINK          .equ PROGRAM_VARS + 2    ; word: the cursor's blink counter
GKEYB_BASE     .equ PROGRAM_VARS + 4    ; double word: the Keyboard's block

	.org 0

start:
	mov %sp, STACK_TOP
	mov %r15, 0
	mov %ia, VECTOR_TABLE
	mov %r0, drive_int
	mov %r1, DRIVE_INT_MSG * 4
	store %r1, VECTOR_TABLE, %r0

	; Ask the Drive to interrupt when a Disk goes in or out.
	mov %r0, M5FDD_TYPE
	mov %r1, M5FDD_SUBTYPE
	rcall find_device
	ifeq %r0, 0
		rjmp find_screen
	mov %r1, DRIVE_INT_MSG
	storew %r0, DEV_A, %r1
	mov %r1, M5FDD_SET_INT
	storew %r0, DEV_CMD, %r1
	mov %r15, 0x100

find_screen:
	mov %r0, TDA_TYPE
	mov %r1, TDA_SUBTYPE
	rcall find_device
	ifeq %r0, 0
		rjmp crash                      ; Not found, so type on what?
	mov %r10, %r0

	; Point the Screen's text buffer at SCREEN_BUFFER and clear it.
	add %r0, %r10, DEV_A
	mov %r1, SCREEN_BUFFER
	store %r0, %r1                      ; B:A
	add %r0, %r10, DEV_CMD
	mov %r1, TDA_CMD_TEXT
	storew %r0, %r1
	mov %r0, SCREEN_BUFFER
	mov %r1, 0x40                       ; dark blue paper, black ink
	rcall clr_screen

	mov %r0, GKEYB_TYPE
	mov %r1, GKEYB_SUBTYPE
	rcall find_device
	ifeq %r0, 0
		rjmp not_found
	store GKEYB_BASE, %r0

	; Sets initial values of row and col
	mov %r0, 0
	storeb COL, %r0
	storeb ROW, %r0

;******************************************************************************
main_loop:
	; Get address to the write cursor
	loadb %r1, COL
	loadb %r0, ROW
	rcall get_offset_from_row_col
	add %r0, %r0, SCREEN_BUFFER

	; Makes the cursor to blink
	loadw %r3, BLINK
	add %r3, %r3, 1
	ifl %r3, 256
		rjmp blink_off

blink_on:
	ifl %r3, 512
		rjmp blink_on_real
	mov %r3, 0                          ; Resets the counter

blink_on_real:
	storew BLINK, %r3                   ; Increment value in blink variable

	add %r8, %r0, 1                     ; We only need to change colors
	mov %r3, 0xF4                       ; White paper, Dark blue Ink
	storeb %r8, %r3

	rjmp read_keyb

blink_off:
	storew BLINK, %r3                   ; Increment value in blink variable

	add %r8, %r0, 1                     ; We only need to change colors
	mov %r3, 0x4F                       ; Dark blue paper, White Ink
	storeb %r8, %r3

;******************************************************************************
read_keyb:
	mov %r8, %r0                        ; Put cursor ptr to r8
	load %r0, GKEYB_BASE
	add %r1, %r0, DEV_E                 ; %r1 points to E register of keyboard

	loadw %r2, %r1                      ; %r2 contains the number of key events in the keyboard
	ifeq %r2, 0
		rjmp main_loop                  ; Nothing to read

	add %r1, %r0, DEV_CMD
	mov %r2, GKEYB_CMD_PULL
	storew %r1, %r2

	; Now A register contains the key
	add %r1, %r0, DEV_A
	loadb %r4, %r1
	; Check the keys
	ifeq %r4, 0x0D                      ; Return KEY
		rjmp enter_key

	ifeq %r4, 0x08                      ; Backspace KEY
		rjmp delete_key

	ifeq %r4, 0x14                      ; Left Arrow KEY
		rjmp arrow_left

	ifeq %r4, 0x15                      ; Right Arrow KEY
		rjmp arrow_right

	ifl %r4, 0x20                       ; Ignores some no printable characters
		rjmp main_loop

	or %r4, %r4, 0x4F00                 ; We add attribute colors
	storew %r8, %r4                     ; And we write it to the screen

	rcall inc_cursor

	rjmp main_loop

;******************************************************************************
delete_key:
	mov %r4, 0x4F20                     ; Replace by a space
	storew %r8, %r4                     ; And we write it to the screen
	rcall dec_cursor

	rjmp main_loop

;******************************************************************************
enter_key:
	mov %r4, 0x4F20                     ; We enforce to clear actual cursor position
	storew %r8, %r4
	rcall next_line
	rjmp main_loop

;******************************************************************************
arrow_left:
	; We must clear the atribute color
	add %r8, %r8, 1
	mov %r4, 0x4F
	storeb %r8, %r4
	rcall dec_cursor
	rjmp main_loop

;******************************************************************************
arrow_right:
	; We must clear the atribute color
	add %r8, %r8, 1
	mov %r4, 0x4F
	storeb %r8, %r4
	rcall inc_cursor
	rjmp main_loop

;******************************************************************************
inc_cursor:                             ; Increase cursor
	loadb %r0, COL
	add %r0, %r0, 1
	ifl %r0, 40
		rjmp inc_cursor_end

	mov %r0, 0                          ; Resets column
	load %r1, ROW                       ; Increments row
	add %r1, %r1, 1
	ifeq %r1, 30
		mov %r1, 0                      ; Resets row
	storeb ROW, %r1

inc_cursor_end:
	storeb COL, %r0

	ret

;******************************************************************************
next_line:
	load %r1, ROW                       ; Increments row
	add %r1, %r1, 1
	ifeq %r1, 30
		mov %r1, 0                      ; Resets row
	storeb ROW, %r1

	mov %r0, 0                          ; Resets col
	storeb COL, %r0

	ret

;******************************************************************************
dec_cursor:                             ; Decrease cursor
	loadb %r0, COL
	sub %r0, %r0, 1
	ifsl %r0, 0
		rjmp dec_cursor_reset_col
	rjmp dec_cursor_end

dec_cursor_reset_col:
	mov %r0, 39                         ; Resets column
	load %r1, ROW                       ; Decrements row
	sub %r1, %r1, 1
	ifsl %r1, 0
		mov %r1, 29                     ; Resets row
	storeb ROW, %r1

dec_cursor_end:
	storeb COL, %r0

	ret

;******************************************************************************
not_found:
	; Prints "Generic Keyboard not found."
	mov %r1, SCREEN_BUFFER              ; %r1 ptr to text buffer
	mov %r0, str_not_found              ; %r0 ptr to string
	mov %r2, 0x4D                       ; Dark blue paper, Red Ink
	rcall print

crash:
	sleep
	rjmp crash

; The Drive's interrupt: a Disk went in or out, so start over from the Boot ROM.
drive_int:
	mov %r0, BOOT_WARM
	jmp %r0                             ; a register, never a label: the vasm rule in trillek.inc

;******************************************************************************
; The first Device of type %r0 and subtype %r1: its block's address in %r0, or 0 for none. Clobbers %r2 and %r3.
find_device:
	mov %r2, DEVICE_BLOCKS
find_next:
	ifeq %r2, DEVICE_BLOCKS_END
		rjmp find_none
	loadb %r3, %r2, DEV_PRESENT
	ifneq %r3, 0xFF
		rjmp find_skip
	loadb %r3, %r2, DEV_TYPE
	ifneq %r3, %r0
		rjmp find_skip
	loadb %r3, %r2, DEV_SUBTYPE
	ifneq %r3, %r1
		rjmp find_skip
	mov %r0, %r2
	ret
find_skip:
	add %r2, %r2, DEVICE_BLOCK_SIZE
	rjmp find_next
find_none:
	mov %r0, 0
	ret

; The offset into the text buffer of row %r0, column %r1, in %r0 (two bytes a character).
get_offset_from_row_col:
	lls %r1, %r1, 1
	mul %r0, %r0, 80
	add %r0, %r0, %r1
	ret

; Fills the text buffer at %r0 with spaces in the attribute %r1.
clr_screen:
	mov %r3, SCREEN_BYTES
	add %r3, %r3, %r0
	lls %r1, %r1, 8
	or %r1, %r1, 0x20
	lls %r2, %r1, 16
	or %r1, %r1, %r2
clr_loop:
	store %r0, %r1
	add %r0, %r0, 4
	ifl %r0, %r3
		rjmp clr_loop
	ret

; Writes the zero-terminated string at %r0 to the text buffer at %r1 in the attribute %r2.
print:
	lls %r2, %r2, 8
print_loop:
	loadb %r3, %r0
	ifeq %r3, 0
		ret
	or %r3, %r3, %r2
	storew %r1, %r3
	add %r1, %r1, 2
	add %r0, %r0, 1
	rjmp print_loop

str_not_found:
	.asciiz "Generic Keyboard not found."
