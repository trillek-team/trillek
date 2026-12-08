; boot.asm - the Boot ROM every placeable Computer starts from (assets/roms/boot.ffi).
;
; It finds the first Drive and the first Screen by scanning the Computer's 32 slots, loads the first 16 sectors (8 KiB)
; of the Disk its Drive holds into RAM at 0 and jumps there. The image is raw, with no header. Without a Drive it says
; NO DRIVE on the Screen, if there is one, and sleeps (wiring a Drive reboots the Computer). With a Drive that holds no
; Disk it says NO DISK, asks the Drive for an interrupt and sleeps until a Disk goes in, then loads.
;
; A program jumps to BOOT_WARM (trillek.inc) to run all of this again without a power cycle.
;
; Registers: %r9 the Drive's block, %r10 the Screen's block or 0.

	.include "trillek.inc"

	.org 0x100000

boot:                                   ; BOOT_WARM
	mov %sp, STACK_TOP
	mov %r15, 0                         ; %flags: interrupts off, and a handler's flag, if we came from one, cleared
	mov %ia, VECTOR_TABLE
	mov %r0, drive_int
	mov %r1, DRIVE_INT_MSG * 4
	store %r1, VECTOR_TABLE, %r0

	; The Screen: point its text buffer at SCREEN_BUFFER and clear it.
	mov %r0, TDA_TYPE
	mov %r1, TDA_SUBTYPE
	rcall find_device
	mov %r10, %r0
	ifeq %r10, 0
		rjmp find_drive
	add %r0, %r10, DEV_A
	mov %r1, SCREEN_BUFFER
	store %r0, %r1                      ; B:A
	add %r0, %r10, DEV_CMD
	mov %r1, TDA_CMD_TEXT
	storew %r0, %r1
	mov %r0, SCREEN_BUFFER
	mov %r1, 0x40                       ; dark blue paper, black ink
	rcall clr_screen

find_drive:
	mov %r0, M5FDD_TYPE
	mov %r1, M5FDD_SUBTYPE
	rcall find_device
	mov %r9, %r0
	ifneq %r9, 0
		rjmp have_drive
	mov %r0, str_no_drive
	rcall show
no_drive:
	sleep                               ; nothing wakes it: wiring a Drive reboots the Computer
	rjmp no_drive

have_drive:
	mov %r1, DRIVE_INT_MSG
	storew %r9, DEV_A, %r1
	mov %r1, M5FDD_SET_INT
	storew %r9, DEV_CMD, %r1
	mov %r15, 0x100                     ; interrupts on, so a Disk going in wakes the sleep below

check_disk:
	loadw %r1, %r9, DEV_D
	ifneq %r1, M5FDD_NO_MEDIA
		rjmp read_disk
	mov %r0, str_no_disk
	rcall show
	sleep                               ; until the Drive's media-changed interrupt
	rjmp check_disk

; Reads sectors 0 to 15 of the Disk to RAM from 0, one 512 byte sector at a time. The library numbers a track's sectors
; from 1 and only takes 1 to 7 of its 8, so Disk sectors go head 0 sectors 1 to 7, head 1 sectors 1 to 7, then track 1,
; and so on (WriteWorkingCopy lays a Disk out the same way). A failed read (a Disk taken out mid-read) goes back to the
; status check.
read_disk:
	mov %r4, 0                          ; sector index
	mov %r5, 0                          ; where it goes
	mov %r6, 1                          ; the Drive's sector number
	mov %r7, 0                          ; head << 15
	mov %r8, 0                          ; track << 8
load_sector:
	or %r1, %r6, %r7
	or %r1, %r1, %r8                    ; C = head << 15 | track << 8 | sector
	storew %r9, DEV_C, %r1
	storew %r9, DEV_A, %r5
	mov %r1, 0
	storew %r9, DEV_B, %r1
	mov %r1, M5FDD_READ_SECTOR
	storew %r9, DEV_CMD, %r1
wait_sector:
	loadw %r1, %r9, DEV_D
	ifeq %r1, M5FDD_BUSY
		rjmp wait_sector
	loadw %r1, %r9, DEV_E
	ifneq %r1, 0
		rjmp check_disk
	add %r5, %r5, 512
	add %r4, %r4, 1
	add %r6, %r6, 1                     ; the next sector of the track,
	ifl %r6, M5FDD_SECTORS_PER_TRACK
		rjmp next_sector
	mov %r6, 1                          ; or sector 1 of the next head,
	xor %r7, %r7, 0x8000
	ifneq %r7, 0
		rjmp next_sector
	add %r8, %r8, 0x100                 ; or of the next track's first
next_sector:
	ifl %r4, DISK_SECTORS
		rjmp load_sector
	mov %r0, 0
	jmp %r0                             ; a register, never a label: the vasm rule in trillek.inc

; The Drive's interrupt only has to wake the sleep.
drive_int:
	rfi

; Writes the string at %r0 at the top of the Screen, if there is one.
show:
	ifeq %r10, 0
		ret
	mov %r1, SCREEN_BUFFER
	mov %r2, 0x4F                       ; white ink
	rcall print
	ret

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

; Fills the text buffer at %r0 with spaces in the attribute %r1 (paper in the high nibble, ink in the low).
clr_screen:
	mov %r3, SCREEN_BYTES
	add %r3, %r3, %r0
	lls %r1, %r1, 8
	or %r1, %r1, 0x20
	lls %r2, %r1, 16
	or %r1, %r1, %r2                    ; two characters
clr_loop:
	store %r0, %r1
	add %r0, %r0, 4
	ifl %r0, %r3
		rjmp clr_loop
	ret

; Writes the zero-terminated string at %r0 to the text buffer at %r1 in the attribute %r2. Clobbers %r0 to %r3.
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

str_no_drive:
	.asciiz "NO DRIVE"
str_no_disk:
	.asciiz "NO DISK"
