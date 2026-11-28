/* Boot ROM for A8PicoCart
 * by Robin Edwards/Electrotrains@AtariAge
 * This file builds with WUDSN/MADS into an 8K Atari ROM
 * The 8k ROM should be converted into a C include file using:
 *  xxd -i A8PicoCart.ROM > rom.h
 */

/*
 Theory of Operation
 -------------------
 Atari sends command to mcu on cart by writing to $D5DF ($D5E0-$D5FF = SDX)
 (extra paramters for the command in $D500-$D5DE)
 Atari must be running from RAM when it sends a command, since the mcu on the cart will
 go away at that point.
 Atari polls $D500 until it reads $11. At this point it knows the mcu is back
 and it is safe to rts back to code in cartridge ROM again.
 Results of the command are in $D501-$D5DF
*/

CART_CMD_OPEN_ITEM = $0
CART_CMD_READ_CUR_DIR = $1
CART_CMD_GET_DIR_ENTRY = $2
CART_CMD_UP_DIR = $3
CART_CMD_ROOT_DIR = $4
CART_CMD_SEARCH = $5
CART_CMD_MOUNT_ATR_400 = $24
CART_CMD_BUS_SCAN = $30		; 400/800: the cartridge finds its bus sample point (do_bus_scan)
CART_CMD_RESET_FLASH = $F0
CART_CMD_NO_CART = $FE
CART_CMD_ACTIVATE_CART = $FF

DIR_START_ROW = 7
DIR_END_ROW = 21
ITEMS_PER_PAGE = DIR_END_ROW-DIR_START_ROW+1

;@com.wudsn.ide.asm.outputfileextension=.rom

;CARTCS	= $bffa                    ;Start address vector, used if CARTFG has CARTFG_START_CART bit set
;CART	= $bffc                    ;Flag, must be zero for modules
;CARTFG	= $bffd                    ;Flags or-ed together, indicating how to start the module.
;CARTAD	= $bffe                    ;Initialization address vector

CARTFG_DIAGNOSTIC_CART = $80       ;Flag value: Directly jump via CARTAD during RESET.
CARTFG_START_CART      = $04       ;Flag value: Jump via CARTAD and then via CARTCS.
CARTFG_BOOT            = $01       ;Flag value: Boot peripherals, then start the module.

COLDSV = $E477				; Coldstart (powerup) entry point
WARMSV = $E474				; Warmstart entry point
CH = $2FC				; Internal hardware value for the last key pressed
BOOT = $09
CASINI = $02
PORTB = $D301
NMIEN = $D40E
PMBASE = $D407
SDMCTL = $22F
GPRIOR = $26F
PCOLR0 = $2C0
PCOLR1 = $2C1
PCOLR2 = $2C2
PCOLR3 = $2C3
COLOR0 = $2C4
COLOR1 = $2C5
COLOR2 = $2C6
COLOR3 = $2C7
COLOR4 = $2C8
STICK0 = $278

HPosP0	equ $D000
HPosP1	equ $D001
HPosP2	equ $D002
HPosP3	equ $D003
HPosM0	equ $D004
HPosM1	equ $D005
HPosM2	equ $D006
HPosM3	equ $D007
SizeP0	equ $D008
SizeP1	equ $D009
SizeP2	equ $D00A
SizeP3	equ $D00B
SizeM	equ $D00C
GrafP0	equ $D00D
GrafP1	equ $D00E
GrafP2	equ $D00F
GrafP3	equ $D010
Trig0	equ $D010
ColPM2	equ $D014
GRACTL	equ $D01D

sm_ptr = $58				; screen memory
search_string = $600
reboot_to_selected_cart = $630		; routine copied here
reboot_to_atr400 = $640			; routine copied here
WaitCodeAddress = $680			; wait_for_cart and wait_for_cart_p (WaitCode) copied here
WFC_CMD = $6F0				; wait_for_cart's state (page 6 survives RESET)
WFC_PARAM = $6F1
WFC_HASP = $6F2				; 1: write WFC_PARAM to $D500 with each send
WFC_SEQ = $6F3				; this command's sequence number (never 0)
WFC_TRY = $6F4				; 0 = first send, then re-sends
WFC_RESENDS = $6F5			; re-sends since the menu started

PMBuffer = $800
Player0Data = $A00
Player1Data = $A80
Player2Data = $B00
Player3Data = $B80

; ************************ VARIABLES ****************************
num_dir_entries = $80
dir_entry	= $81
ypos		= $82
cur_ypos	= $83
top_item	= $84
cur_item	= $85
search_text_len	= $86
search_results_mode = $87
trigger_state	= $88
stick_state	= $89
stick_timer	= $8a
trigger_pressed	= $8b
stick_input	= $8c
tmp_ptr		= $90	// word
text_out_x	= $92	// word
text_out_y	= $94	// word
text_out_ptr	= $96	// word
text_out_len	= $98

; XEX loader stuff from Jon Halliday/FJC
LoaderAddress	equ $700
VER_MAJ		equ $01
VER_MIN		equ $02
FMSZPG		equ $43
Critic		equ $42
IOPtr		equ FMSZPG
FileSize	equ FMSZPG+2 ; .ds 4
ptr1		equ FMSZPG
ptr2		equ FMSZPG+2
ptr3		equ FMSZPG+4
DOSINI		equ $0C
MEMLO		equ $02E7
RunVec		equ $02E0
IniVec		equ $02E2
VCOUNT		equ $D40B
WSYNC		equ $D40A
GINTLK		equ $03FA
BASICF		equ $03F8	; XL/XE OS: 0 = BASIC on after RESET, 1 = off
CONSOL		equ $D01F	; bit 2 = 0 while OPTION is held
TRIG3		equ $D013
SDLSTL		equ $230
CIOV		equ $E456

; 400/800 ATR mode (see "400/800 ATR MODE" below and docs/atr-400-800.md)
TRAMSZ		equ $06		; OS power-up: left cartridge present flag
WARMST		equ $08
POKMSK		equ $10
STATUS		equ $30		; SIO status
BUFRLO		equ $32		; SIO buffer pointer (word)
BFENLO		equ $34		; SIO buffer end (word): our byte count
RAMTOP		equ $6A
VIMIRQ		equ $0216	; IRQ vector: every IRQ, before the OS sorts them out
CDEVIC		equ $023A	; SIO command frame: device, command, aux1, aux2
RAMSIZ		equ $02E4
MEMTOP		equ $02E5
DSTATS		equ $0303	; DCB: bit 7 data to device, bit 6 data from device
DBUFLO		equ $0304
DBYTLO		equ $0308
STACKP		equ $0318	; SIO: stack pointer at entry
AUDC1		equ $D201
IRQEN		equ $D20E
IRQST		equ $D20E
PBCTL		equ $D303	; PIA CB2 = SIO command line
AtrStubAddress	equ $0600	; cold start only: hides the cartridge (RD5 low)

; the cartridge's CCTL window in 400/800 ATR mode: $D500-$D5EF code (copied
; by the firmware from this ROM at $BE00), $D5F0-$D5FF registers; keep in
; step with AW_* in the firmware (atari_cart.c)
AW_SAVEIRQ	equ $D5F0	; word: the OS's VIMIRQ, for every other IRQ
AW_SAVEINI	equ $D5F2	; word: the program's DOSINI, run after ours on RESET
AW_CFB		equ $D5F4	; 4 bytes: copy of CDEVIC..CAUX2 (device, command, aux1, aux2)
AW_DATA		equ $D5F8	; sector buffer port: each access moves to the next byte
AW_GO		equ $D5F9	; write: do the command; read: 0 while busy, then the SIO status
AW_SHOW		equ $D5FA	; write 1: cartridge (this ROM) visible at $A000 (RD5 high); 0: hidden;
				; 2: the 400/800's BASIC there instead (reads 2 if the cart has one)
AW_REWIND	equ $D5FB	; write: AW_DATA back to the buffer's first byte
AW_SIG		equ $D5FC	; 'A8PC' while the firmware is in 400/800 ATR mode

;	CIO Error Codes
	.enum IOErr
AlreadyOpen	= 129
NotOpen		= 133
EOF		= 136
NAK		= 139
NoFunction	= 146
BadName		= 165
NotFound	= 170
	.ende
	
	.struct IOCBlock
ID		.byte
DevNum		.byte
Command		.byte
Status		.byte
Address		.word
Put		.word	; put byte address
Len		.word
Aux1		.byte 	
Aux2		.byte
Aux3		.byte
Aux4		.byte
Aux5		.byte
Aux6		.byte
	.ends
	
	org $0340

IOCB	dta IOCBlock [8]

;	CIO commands

	.enum IOCommand
Open	= $03
GetText	= $05
Read	= $07
PutText	= $09
Write	= $0B
Close	= $0C
Status	= $0D
	.ende
	
; ************************ CODE ****************************


        opt h-                     ;Disable Atari COM/XEX file headers

        org $a000                  ;RD5 cartridge base
        opt f+                     ;Activate fill mode

;Cartridge initalization
;Only the minimum of the OS initialization is complete, you don't want to code here normally.
init    .proc
	lda AW_SIG		; 400/800 ATR mode? (in menu mode these read 0)
	cmp #'A'
	bne x
	lda AW_SIG+1
	cmp #'8'
	bne x
	jmp atr400_init
x       rts
        .endp ; proc init
	
;Cartridge start
;RAM, graphics 0 and IOCB no for the editor (E:) are ready
start   .proc
	lda ColPM2
	cmp #1
	beq pal_cols
ntsc_cols
	mva #$6F COLOR1
	mva #$62 COLOR2
	jmp patch_boot
pal_cols
	mva #$4F COLOR1
	mva #$42 COLOR2

patch_boot	
	mva #3 BOOT ; patch reset - from mapping the atari (revised) appendix 11
	mwa #reset_routine CASINI
	
        jsr display_boot_screen
	jsr copy_wait_for_cart
	jsr copy_reboot_to_selected_cart
	jsr setup_pmg
	jsr init_joystick
	jsr do_bus_scan
	
; check for trigger pressed on startup to reset flash on cartridge
	lda Trig0
	bne read_current_directory
	jsr reset_flash_prompt
	
; read directory
read_current_directory
	mva #0 search_results_mode
	lda #CART_CMD_READ_CUR_DIR
	jsr wait_for_cart
check_read_dir
	lda $D501
	cmp #1	; check for error flag
	bne read_dir_ok
	jsr display_error_msg_from_cart
	jmp read_current_directory
	
read_dir_ok
	lda $D502
	sta num_dir_entries
	mva #0 top_item
	mva #0 cur_item
	
; display_directory
display_directory
	jsr output_header_text
	jsr clear_screen
	
	lda num_dir_entries
	bne dir_ok
	
no_dir	jsr output_empty_dir_msg
	jsr hide_pmg_cursor
	jmp main_loop
	
dir_ok	jsr output_directory
	jsr draw_cursor
	
main_loop
	jsr wait_for_vsync
	jsr GetKey
	beq check_joystick
	cmp #$1C ; cur up
	beq up_pressed
	cmp #'-'
	beq up_pressed
	
	cmp #$1D ; cur down
	beq down_pressed
	cmp #'='
	beq down_pressed
	
	cmp #'b'
	bne _1
	jmp back_pressed
_1	cmp #$1E ; cur left
	bne _2 
	jmp back_pressed

_2	cmp #$9B ; ret
	bne _3
	jmp return_pressed

_3	cmp #'x'
	bne _4
	jmp disable_pressed

_4	cmp #$1B ; esc
	bne _5
	jmp search_pressed
_5
check_joystick
	jsr read_joystick
	lda trigger_pressed
	cmp #1
	beq return_pressed
	
	lda stick_input
	and #$01
	bne up_pressed
	
	lda stick_input
	and #$02
	bne down_pressed
	
	jmp main_loop

down_pressed
	lda cur_item
	clc
	adc #1
	cmp num_dir_entries
	bcs main_loop
; single row down
	inc cur_item
; do we need to page down?
	lda cur_item
	sec
	sbc top_item
	clc	
	cmp #ITEMS_PER_PAGE
	beq page_down
	jsr draw_cursor
	jmp main_loop
page_down
	lda top_item
	clc
	adc #ITEMS_PER_PAGE
	sta top_item
	jmp display_directory

up_pressed
	lda cur_item
	cmp #0
	beq main_loop
; single row up
	dec cur_item
; do we need to page up
	lda cur_item
	cmp top_item
	bmi page_up
	jsr draw_cursor
	jmp main_loop
page_up
	lda top_item
	sec
	sbc #ITEMS_PER_PAGE
	sta top_item
	jmp display_directory
	
return_pressed
	lda num_dir_entries
	bne return_pressed_ok	; check for empty dir
	jmp main_loop
return_pressed_ok
	ldx cur_item
	lda #CART_CMD_OPEN_ITEM
	jsr wait_for_cart_p

	lda $D501 ; look at return code from cart
	cmp #0
	beq directory_changed
	cmp #1
	beq file_loaded
	cmp #2
	beq xex_loaded
	cmp #3
	beq atr_loaded
	; if we get here, there was an error
	jsr display_error_msg_from_cart
	jmp read_current_directory
directory_changed
	jmp read_current_directory
file_loaded
	jmp reboot_to_selected_cart
xex_loaded
	jmp launch_xex
atr_loaded
	jmp launch_atr
		
back_pressed
	lda search_results_mode
	cmp #1
	beq exit_search_results
	lda #CART_CMD_UP_DIR
	jsr wait_for_cart
exit_search_results
	jmp read_current_directory
	
disable_pressed
	lda #CART_CMD_NO_CART
	jsr wait_for_cart
	jmp reboot_to_selected_cart

launch_xex
	jsr disable_pmg
	jsr copy_XEX_loader
	jmp LoadBinaryFile
	
launch_atr
	jsr disable_pmg
	; every machine, XL/XE too: the cartridge traps the ROM OS's own SIO
	; (no replacement OS in the RAM under the ROM, which programs may use)
launch_atr_400
	lda #CART_CMD_MOUNT_ATR_400
	jsr wait_for_cart
	lda $D501
	beq atr_400_ok
	jsr setup_pmg
	jsr display_error_msg_from_cart
	jmp read_current_directory
atr_400_ok
	jsr copy_reboot_to_atr400
	jmp reboot_to_atr400
		
search_pressed
	jsr output_search_box
	jsr get_search_string
	lda search_text_len
	cmp #0
	bne search
	jmp display_directory
search
	; copy search_text_len bytes from search_text to $D5xx
	ldy #0
@	lda search_string,y
	sta $D500,y
	iny
	tya
	cmp search_text_len
	bcc @-
	; null terminate
	lda #0
	sta $D500,y
		
	jsr clear_screen
	jsr output_searching_msg
		
	lda #CART_CMD_SEARCH
	jsr wait_for_cart
	mva #1 search_results_mode
	jmp check_read_dir
        .endp ; proc start


; ************************ SUBROUTINES ****************************
.proc init_joystick
	mva #$01 trigger_state
	mva #$0F stick_state
	mva #0 stick_timer
	rts
	.endp

.proc read_joystick
	mva #0 trigger_pressed
	mva #0 stick_input
	
	lda stick_timer
	beq @+
	dec stick_timer

@	
	lda Trig0
	cmp trigger_state
	bne trigger_change	; trigger change

	lda STICK0
	and #$0F
	cmp stick_state
	bne stick_change	; stick change
	ldy stick_timer
	beq stick_change
	rts
stick_change
	sta stick_state
	EOR #$0F
	sta stick_input
	ldy #8
	sty stick_timer
	rts
trigger_change			; trigger has either gone up or down
	sta trigger_state
	cmp #0
	bne done
	mva #1 trigger_pressed
done
	rts
	.endp

.proc wait_for_vsync
	lda VCount
	rne
	lda VCount
	req
	rts
	.endp

.proc   get_search_string
	mva #0 search_text_len
	jmp output
loop
	jsr GetKey
	beq loop
	cmp #$1B ; esc
	beq cancel
	cmp #$7E; del
	beq delete
	cmp #$9B ; ret
	beq done
	ldy search_text_len
	cpy #14
	beq loop
	jmp newchar
delete	
	lda search_text_len
	beq loop
	; erase character
	clc
	adc #16
	sta text_out_x
	mwa #cursor_text text_out_ptr
	mva #1 text_out_len
	jsr output_text
	
	dec search_text_len
	jmp output
newchar		
	ldy search_text_len
	sta search_string,y
	inc search_text_len
output	
	mva #16 text_out_x
	mva #9 text_out_y
	mwa #search_string text_out_ptr
	mva search_text_len text_out_len
	jsr output_text
	; draw cursor
	lda text_out_x
	clc
	adc text_out_len
	sta text_out_x
	mwa #cursor_text text_out_ptr
	mva #1 text_out_len
	jsr output_text_inverted
	
	jmp loop
cancel	mva #0 search_text_len
done	rts
	.endp
.proc	reset_routine
	mva #3 BOOT
	lda #CART_CMD_ROOT_DIR ; tell the mcu we've done a reset
	jsr wait_for_cart
	rts
	.endp

.proc	display_error_msg_from_cart
	jsr hide_pmg_cursor
	mva #1 text_out_x
	mva #8 text_out_y
	mwa #error_text1 text_out_ptr
	mva #(.len error_text1) text_out_len
	jsr output_text_internal
	inc text_out_y
	mwa #error_text2 text_out_ptr
	mva #(.len error_text2) text_out_len
	jsr output_text_internal
	inc text_out_y
	mwa #error_text3 text_out_ptr
	mva #(.len error_text3) text_out_len
	jsr output_text_internal
	; display the actual errro
	mva #8 text_out_x
	mva #9 text_out_y
	mwa #$D502 text_out_ptr
	mva #30 text_out_len
	jsr output_text
	jsr wait_key
	rts
	.endp
	
.proc	reset_flash_prompt
	jsr hide_pmg_cursor
	mva #1 text_out_x
	mva #8 text_out_y
	mwa #reset_flash_text1 text_out_ptr
	mva #(.len reset_flash_text1) text_out_len
	jsr output_text_internal
	inc text_out_y
	mwa #reset_flash_text2 text_out_ptr
	mva #(.len reset_flash_text2) text_out_len
	jsr output_text_internal
	inc text_out_y
	mwa #reset_flash_text3 text_out_ptr
	mva #(.len reset_flash_text3) text_out_len
	jsr output_text_internal
@	jsr GetKey
	beq @-
	cmp #'r'
	beq reset
	rts

reset	lda #CART_CMD_RESET_FLASH
	jsr wait_for_cart
	rts
	.endp
	
.proc	output_directory
	mva top_item dir_entry
	mva #DIR_START_ROW ypos
next_entry
	ldy ypos
	dey
	tya
	cmp #DIR_END_ROW
	beq end_of_page
	lda dir_entry
	cmp num_dir_entries
	beq end_of_page
	tax			; (the entry number goes to $D500)
	lda #CART_CMD_GET_DIR_ENTRY ; request from mcu
	jsr wait_for_cart_p
	
; output the directory entry
	mva ypos text_out_y
	mva #4 text_out_x
	ldx $D501 ; 0 = file, 1 = folder
	mwa #$D502 text_out_ptr
;	mwa #test_text text_out_ptr
	mva #31 text_out_len
	cpx #1
	beq folder
file	jsr output_text
	jmp next
folder	jsr output_text
	mva #0 text_out_x
	mva #3 text_out_len
	mwa #folder_text text_out_ptr
	jsr output_text_inverted
next	inc ypos
	inc dir_entry
	jmp next_entry
end_of_page
	rts
	.endp

; clear screen
clear_screen .proc
	mwa sm_ptr tmp_ptr
	ldy #DIR_START_ROW
@	dey
	bmi yend
	adw tmp_ptr #40
	jmp @-
yend
	ldx #ITEMS_PER_PAGE	; number of lines to clear
yloop	lda #0
	ldy #39
xloop	sta (tmp_ptr),y
	dey
	bpl xloop
	adw tmp_ptr #40
	dex
	bne yloop
	rts
	.endp

.proc 	draw_cursor
	lda cur_item
	sec
	sbc top_item
	clc
	adc #DIR_START_ROW
	sta cur_ypos
	jsr draw_pmg_cursor
	rts
	.endp

;	Scan keyboard (returns N = 1 for no key pressed, else ASCII in A)
.proc	GetKey
	ldx CH
	cpx #$FF
	beq NoKey
	mva #$FF CH		; set last key pressed to none
	lda scancodes,x
	cmp #$FF
NoKey
	rts
	.endp
	
.proc	setup_pmg 
	mva #>PMBuffer PMBASE	
	mva #$2E SDMCTL
	
	mva #$3 SizeP0
	mva #$48 PCOLR0
	mva #$40 HPosP0
	
	mva #$3 SizeP1
	mva #$48 PCOLR1
	mva #$60 HPosP1
	
	mva #$3 SizeP2
	mva #$48 PCOLR2
	mva #$80 HPosP2
	
	mva #$3 SizeP3
	mva #$48 PCOLR3
	mva #$A0 HPosP3
	
	mva #$1 GPRIOR
	rts
	.endp

.proc	disable_pmg
	mva #34 SDMCTL
	lda #0
	sta GRACTL
	ldy #$0c
@
	sta $D000,y
	dey
	bpl @-
	
	mva #$0 PCOLR0
	mva #$0 PCOLR1
	mva #$0 PCOLR2
	mva #$0 PCOLR3
	
	lda:cmp:req 20	; wait vbl
	rts
	.endp
	
.proc	hide_pmg_cursor
	lda:cmp:req 20	; wait vbl
	mva #$0 GRACTL
	rts
	.endp
	
.proc	draw_pmg_cursor
	lda:cmp:req 20	; wait vbl
	mva #$3 GRACTL
	lda #0 ; clear pmg memory
	ldy #127
@	sta Player0Data,y
	sta Player1Data,y
	sta Player2Data,y
	sta Player3Data,y
	dey
	bpl @-

	lda #$C ; offset row 0
	ldy cur_ypos
	clc
@	adc #4	; skip character lines
	dey
	bpl @-
	tay
	
	lda #$FF ; draw
	ldx #3
@	sta Player0Data,y
	sta Player1Data,y
	sta Player2Data,y
	sta Player3Data,y
	iny
	dex
	bpl @-
	rts
	.endp

.proc	display_boot_screen
	mva #0 text_out_x
	mva #0 text_out_y
	mwa #menu_text1 text_out_ptr
	mva #(.len menu_text1) text_out_len
	jsr output_text_internal
	inc text_out_y
	mwa #menu_text2 text_out_ptr
	mva #(.len menu_text2) text_out_len
	jsr output_text_internal
	inc text_out_y
	mwa #menu_text3 text_out_ptr
	mva #(.len menu_text3) text_out_len
	jsr output_text_internal
	inc text_out_y
	mwa #menu_text4 text_out_ptr
	mva #(.len menu_text4) text_out_len
	jsr output_text_internal
	inc text_out_y
	mwa #menu_text5 text_out_ptr
	mva #(.len menu_text5) text_out_len
	jsr output_text_internal
	mva #23 text_out_y
	mwa #menu_text_bottom text_out_ptr
	mva #(.len menu_text_bottom) text_out_len
	jsr output_text_inverted
	rts
	.endp

.proc	output_header_text
	mva #9 text_out_x
	mva #DIR_START_ROW-2 text_out_y
	lda search_results_mode
	bne _2
_1	mwa #directory_text text_out_ptr
	mva #(.len directory_text) text_out_len
	jmp out
_2	mwa #search_results_text text_out_ptr
	mva #(.len search_results_text) text_out_len
out	jsr output_text_inverted
	rts
	.endp

.proc	output_empty_dir_msg
	mva #6 text_out_x
	mva #DIR_START_ROW+1 text_out_y
	mwa #empty_dir_text text_out_ptr
	mva #(.len empty_dir_text) text_out_len
	jsr output_text
	rts
	.endp

.proc	output_searching_msg
	mva #12 text_out_x
	mva #9 text_out_y
	mwa #searching_text text_out_ptr
	mva #(.len searching_text) text_out_len
	jsr output_text
	rts
	.endp

.proc	output_search_box
	jsr hide_pmg_cursor
	mva #8 text_out_x
	mva #8 text_out_y
	mwa #search_text1 text_out_ptr
	mva #(.len search_text1) text_out_len
	jsr output_text_internal
	inc text_out_y
	mwa #search_text2 text_out_ptr
	mva #(.len search_text2) text_out_len
	jsr output_text_internal
	inc text_out_y
	mwa #search_text3 text_out_ptr
	mva #(.len search_text3) text_out_len
	jsr output_text_internal
	rts
	.endp

	
.proc	wait_key
	mva #$FF CH		; set last key pressed to none
@	ldx CH
	cpx #$FF
	beq @-
	mva #$FF CH
	rts
	.endp

; output text in text_out_ptr at (cur_x, cur_y)
.proc	output_text_internal
	mwa sm_ptr tmp_ptr
; add the cursor y offset
	ldy text_out_y
yloop	dey
	bmi yend
	adw tmp_ptr #40
	jmp yloop
yend	adw text_out_x tmp_ptr tmp_ptr ; add the cursor x offset
; text output loop
	ldy #0
nextchar ; text output loop
	lda (text_out_ptr),y
	sta (tmp_ptr),y
	iny
	cpy text_out_len
	bne nextchar
endoftext	
	rts
	.endp

; output text in text_out_ptr at (cur_x, cur_y)
.proc	output_text
	lda text_out_len
	bne ok
	rts
ok	mwa sm_ptr tmp_ptr
; add the cursor y offset
	ldy text_out_y
yloop	dey
	bmi yend
	adw tmp_ptr #40
	jmp yloop
yend	adw text_out_x tmp_ptr tmp_ptr ; add the cursor x offset
; text output loop
	ldy #0
nextchar ; text output loop
	lda (text_out_ptr),y
	beq endoftext ; end of line?
	cmp #96; convert ascii->internal
	bcs lower
	sec
	sbc #32
lower	sta (tmp_ptr),y
	iny
	cpy text_out_len
	bne nextchar
endoftext	
	rts
	.endp

; output text in text_out_ptr at (cur_x, cur_y)
output_text_inverted .proc 
	mwa sm_ptr tmp_ptr
; add the cursor y offset
	ldy text_out_y
yloop	dey
	bmi yend
	adw tmp_ptr #40
	jmp yloop
yend	adw text_out_x tmp_ptr tmp_ptr ; add the cursor x offset
; text output loop
	ldy #0
nextchar ; text output loop
	lda (text_out_ptr),y
	beq endoftext ; end of line?
	cmp #96; convert ascii->internal
	bcs lower
	sec
	sbc #32
lower	ora #$80
	sta (tmp_ptr),y
	iny
	cpy text_out_len
	bne nextchar
endoftext	
	rts
	.endp

/*
 Bus timing scan: on a 400/800 the cartridge times each bus cycle from pin S
 (RASTIME) and samples the bus a set delay later. Here it finds the best
 delay on this machine: while it steps the delay, ScanLoop (in RAM, with
 IRQs and NMIs off) reads a pattern from $D5A0-$D5AF and from $BF00-$BF0F
 and writes each byte back ($D5B0+i, $D5C0+i), so the cartridge sees what
 the 6502 got. It stops when $D5D0 reads $A5, and the cartridge's map of the
 scan ($D560, 40 characters) goes on row 22. On an XL/XE it ends at once.
*/
.proc	do_bus_scan
	ldy #.len[ScanLoopCode]
@	lda ScanLoopCode-1,y
	sta search_string-1,y	; (free until a search)
	dey
	bne @-
	lda #CART_CMD_BUS_SCAN
	jsr wait_for_cart
	sei
	lda #0
	sta NMIEN
	jsr search_string	; ScanLoopCode, until the cartridge says done
	lda #$40		; the OS's VBI back on
	sta NMIEN
	cli
	mva #0 text_out_x
	mva #22 text_out_y
	mwa #$D560 text_out_ptr
	mva #40 text_out_len
	jsr output_text
	rts
	.endp

; position independent: copied to RAM
.proc	ScanLoopCode
scan	ldx #15
loop	lda $D5A0,x
	sta $D5B0,x
	lda $BF00,x
	sta $D5C0,x
	dex
	bpl loop
	lda $D5D0
	cmp #$A5
	bne scan
	rts
	.endp

.proc	copy_wait_for_cart
	ldy #[EndWaitCode-WaitCode]
@
	lda WaitCodeStart-1,y
	sta WaitCodeAddress-1,y
	dey
	bne @-
	; carry on from the cartridge's last sequence number, so a command after
	; a RESET (or a cold start with the cart still powered) is never taken
	; for a re-send of an old one
	lda $D5DD
	sta WFC_SEQ
	mva #0 WFC_RESENDS
	rts
	.endp

/*
 The command handshake, run from RAM (the cartridge stops answering while it
 works on a command). wait_for_cart: A = command. wait_for_cart_p: A =
 command, X = its parameter, written to $D500 with each send.
 Each command gets a sequence number in $D5DE ($D5DC = the re-send count);
 the cartridge echoes the last one it ran in $D5DD and doesn't run a re-sent
 one twice. If $D500 = $11 with the echo doesn't come within ~0.5s, the
 command is sent again: a missed $D5DF write no longer hangs the menu.
*/
WaitCodeStart
	opt f-
	org WaitCodeAddress
	opt f+
WaitCode
wait_for_cart
	ldy #0
	beq wfc_go		; (always)
wait_for_cart_p
	ldy #1
wfc_go	sta WFC_CMD
	stx WFC_PARAM
	sty WFC_HASP
	mva #0 WFC_TRY
	inc WFC_SEQ
	bne wfc_send
	inc WFC_SEQ		; 0 means "no sequence number"
wfc_send
	lda WFC_HASP
	beq @+
	lda WFC_PARAM
	sta $D500
@	lda WFC_TRY
	sta $D5DC
	lda WFC_SEQ
	sta $D5DE
	lda WFC_CMD
	sta $D5DF		; send cmd to the cart
	ldx #0
	ldy #0			; 65536 polls, ~0.5s
wfc_poll
	lda $D500
	cmp #$11		; wait for the cart to signal it's back
	bne wfc_next
	lda $D5DD
	cmp WFC_SEQ		; ... having run this command
	beq wfc_done
wfc_next
	dey
	bne wfc_poll
	dex
	bne wfc_poll
	inc WFC_TRY
	inc WFC_RESENDS
	jmp wfc_send
wfc_done
	rts
EndWaitCode
	opt f-
	org WaitCodeStart + [EndWaitCode-WaitCode]
	opt f+

.proc	copy_reboot_to_selected_cart
	ldy #.len[RebootToSelectedCartCode]
@
	lda RebootToSelectedCartCode-1,y
	sta reboot_to_selected_cart-1,y
	dey
	bne @-
	rts
	.endp
	
.proc RebootToSelectedCartCode
	sei				; prevent GINTLK check in deferred vbi
	lda #CART_CMD_ACTIVATE_CART	; tell the cart we're ready for it switch ROM
	sta $D5DF
	jmp COLDSV
	.endp

.proc	copy_reboot_to_atr400
	ldy #.len[RebootToAtr400Code]
@
	lda RebootToAtr400Code-1,y
	sta reboot_to_atr400-1,y
	dey
	bne @-
	rts
	.endp

; 400/800 ATR mode: the cartridge switches to it (its second core serves the
; bus from then on), shown by the window signature; then cold start, so the
; OS finds the cartridge and calls init (atr400_init)
.proc RebootToAtr400Code
	sei
	lda #CART_CMD_ACTIVATE_CART
	sta $D5DF
@	lda AW_SIG
	cmp #'A'
	bne @-
	lda AW_SIG+1
	cmp #'8'
	bne @-
	jmp COLDSV
	.endp

; ************************ XEX LOADER ****************************

.proc copy_XEX_loader
	mwa #LoaderCodeStart ptr1
	mwa #LoaderAddress ptr2
	mwa #[EndLoaderCode-LoaderCode] ptr3
	jmp UMove
	.endp
	
; Move bytes from ptr1 to ptr2, length ptr3
.proc UMove
	lda ptr3
	eor #$FF
	adc #1
	sta ptr3
	lda ptr3+1
	eor #$FF
	adc #0
	sta ptr3+1
	
	ldy #0
Loop
	lda (ptr1),y
	sta (ptr2),y
	iny
	bne @+
	inc ptr1+1
	inc ptr2+1
@
	inc ptr3
	bne Loop
	inc ptr3+1
	bne Loop
	rts
	.endp


; ************************ DATA ****************************
	.local menu_text1
	.byte "   _   ___ ___ _       ___          _   "
	.endl
	.local menu_text2
	.byte "  /_\ ( _ ) _ (_)__ _ / __|__ _ _ _| |_ "
	.endl
	.local menu_text3
	.byte " / _ \/ _ \  _/ / _/_\ (__/ _' | '_|  _|"
	.endl
	.local menu_text4
	.byte "/_/ \_\___/_| |_\__\_/\___\__,_|_|  \__|"
	.endl
	.local menu_text5
	.byte "                      Electrotrains 2023"
	.endl
	.local menu_text_bottom
	.byte 'CurUp/Dn/Retn=Sel B=Back X=Boot Esc=Find'
	.endl
	.local directory_text
	.byte '[Directory contents]'
	.endl
	.local search_results_text
	.byte '[  Search results  ]'
	.endl
	
	.local error_text1
	.byte 81,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,69
	.endl
	.local error_text2
	.byte 124,"Error:",0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,124
	.endl
	.local error_text3
	.byte 90,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,"P"+$80,"r"+$80,"e"+$80,"s"+$80,"s"+$80," "+$80,"a"+$80," "+$80,"k"+$80,"e"+$80,"y"+$80,67
	.endl
	
	.local search_text1
	.byte 81,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,69
	.endl
	.local search_text2
	.byte 124,"Search:",0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,124
	.endl
	.local search_text3
	.byte 90,82,82,82,82,82,82,82,82,82,82,82,82,"E"+$80,"S"+$80,"C"+$80," "+$80,"C"+$80,"a"+$80,"n"+$80,"c"+$80,"e"+$80,"l"+$80,67
	.endl

	.local reset_flash_text1
	.byte 81,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,69
	.endl
	.local reset_flash_text2
	.byte 124,"Reset flash memory?                 ",124
	.endl
	.local reset_flash_text3
	.byte 90,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,82,"P"+$80,"r"+$80,"e"+$80,"s"+$80,"s"+$80," "+$80,"R"+$80," "+$80,"t"+$80,"o"+$80," "+$80, "r"+$80, "e"+$80, "s"+$80, "e"+$80, "t"+$80,67
	.endl

	
	.local folder_text
	.byte 'DIR',0
	.endl
	
	.local empty_dir_text
	.byte 'No valid files to display'
	.endl
	
	.local searching_text
	.byte 'Searching....'
	.endl
	
	.local cursor_text
	.byte ' '
	.endl
	
	.local test_text
	.byte 'Hello',0
	.endl
scancodes
	ins 'keytable.bin'
	
	
LoaderCodeStart

	opt f-
	org LoaderAddress
	opt f+
	
LoaderCode
	.byte 'L'
	.byte VER_MAJ
	.byte VER_MIN

	.proc LoadBinaryFile
	jsr InitLoader
Loop
	mwa #Return IniVec	; reset init vector
	jsr ReadBlock
	bmi Error
	cpw RunVec #Return
	bne @+
	mwa BStart RunVec	; set run address to start of first block
@
	jsr DoInit
	jmp Loop
Error
	jmp (RunVec)
Return
	rts
	.endp
	
	
//
//	Jump through init vector
//
	
	.proc DoInit
	jmp (IniVec)
	.endp


//
//	Read block from executable
//

	.proc ReadBlock
	jsr ReadWord
	bmi Error
	lda HeaderBuf
	and HeaderBuf+1
	cmp #$ff
	bne NoSignature
	jsr ReadWord
	bmi Error
NoSignature
	mwa HeaderBuf BStart
	jsr ReadWord
	bmi Error
	sbw HeaderBuf BStart BLen
	inw BLen
	mwa BStart IOPtr
	jsr ReadBuffer
Error
	rts
	.endp
	
	
	
	
//
//	Read word from XEX
//

	.proc ReadWord
	mwa #HeaderBuf IOPtr
	mwa #2 BLen		; fall into ReadBuffer
	.endp



//
//	Read buffer from XEX
//	Returns Z=1 on EOF
//
	
	.proc ReadBuffer
	jsr SetSegment
Loop
	lda BLen
	ora BLen+1
	beq Done
	
	lda FileSize		; first ensure we're not at the end of the file
	ora FileSize+1
	ora FileSize+2
	ora FileSize+3
	beq EOF

	inc BufIndex
	bne NoBurst			; don't burst unless we're at the end of the buffer
	
BurstLoop
	inc SegmentLo			; bump segment if we reached end of buffer
	bne @+
	inc SegmentHi
@
	jsr SetSegment

	lda Blen+1		; see if we can burst read the next 256 bytes
	beq NoBurst
	lda FileSize+1	; ensure buffer and remaining bytes in file are both >= 256
	ora FileSize+2
	ora FileSize+3
	beq NoBurst

	ldy #0			; read a whole page into RAM
@
	lda $D500,y		; doesn't matter about speculative reads (?)
	sta (IOPtr),y
	iny
	bne @-
	inc IOPtr+1		; bump address for next time

	ldx #3			; y is already 0
	sec
@
	lda FileSize,y	; reduce file size by 256
	sbc L256,y
	sta FileSize,y
	iny
	dex
	bpl @-
	dec Blen+1		; reduce buffer length by 256
	dec BufIndex
	bne ReadBuffer

NoBurst
	lda $D500
BufIndex	equ *-2
	ldy #0
	sta (IOPtr),y
	inw IOPtr
	dew BLen
	
	ldx #3		; y is already 0
	sec
@
	lda FileSize,y
	sbc L1,y
	sta FileSize,y
	iny
	dex
	bpl @-
	bmi Loop
	
Done
	ldy #1
	rts
EOF
	ldy #IOErr.EOF
	rts
	
SetSegment
	ldy #0
SegmentLo equ *-1
	ldx #0
SegmentHi equ *-1
	sty $D500
	stx $D501
	rts
L1
	.dword 1
L256
	.dword 256
	.endp


HeaderBuf	.word 0
BStart		.word 0
BLen		.word 0



; Everything beyond here can be obliterated safely during the load
	
//
//	Loader initialisation
//
	
	.proc InitLoader
	sei
	lda #CART_CMD_ACTIVATE_CART
	sta $D5DF

	jsr SetGintlk
	jsr BasicOff
	cli
	jsr OpenEditor
	mwa #EndLoaderCode MEMLO
	mwa #LoadBinaryFile.Return RunVec	; reset run vector
	ldy #0
	tya
@
	sta $80,y
	iny
	bpl @-
	jsr ClearRAM
	
	ldy #3
@
	lda $D500,y
	sta FileSize,y
	dey
	bpl @-
	mva #3 ReadBuffer.BufIndex
	rts
	.endp

	
	
	.proc BASICOff
	mva #$01 $3f8
	mva #$C0 $6A
	lda portb
	ora #$02
	sta portb
	rts
	.endp
	
	

	.proc SetGintlk
	sta WSYNC
	sta WSYNC
	lda TRIG3
	sta GINTLK
	rts
	.endp
	
	
	
	.proc ClearRAM
	mwa #EndLoaderCode ptr1
;	sbw $c000 ptr1 ptr2
	sbw SDLSTL ptr1 ptr2		; clear up to display list address
	
	lda ptr2
	eor #$FF
	clc
	adc #1
	sta ptr2
	lda ptr2+1
	eor #$FF
	adc #0
	sta ptr2+1
	ldy #0
	tya
Loop
	sta (ptr1),y
	iny
	bne @+
	inc ptr1+1
@
	inc ptr2
	bne Loop
	inc ptr2+1
	bne Loop
	rts
	.endp
	
	
	
	.proc OpenEditor
	ldx #0
	lda #$0c
	sta iocb[0].Command
	jsr ciov
	mwa #EName iocb[0].Address
	mva #$0C iocb[0].Aux1
	mva #$00 iocb[0].Aux2
	mva #$03 iocb[0].Command
	jmp ciov

EName
	.byte 'E:',$9B

	.endp
	


	.if 0
//
//	Wait for sync
//

	.proc WaitForSync2
	lda VCount
	rne
	lda VCount
	req
	rts
	.endp
	
	.endif
	

	

EndLoaderCode ; end of relocated code

LoaderCodeSize	= EndLoaderCode-LoaderCode
	
	opt f-
	org LoaderCodeStart + LoaderCodeSize
	opt f+

; ************************ 400/800 ATR MODE ****************************
/*
 Every machine uses this now, XL/XE too (the XL OS's SIO, at $C933, wraps
 the same SIO code at $E971: STACKP, CDEVIC and BUFRLO as in rev. A/B; its
 deferred VBI halts if TRIG3 no longer matches GINTLK, so AtrRamStub sets
 GINTLK again). A 400/800 has no RAM under its OS ROM, so the XL/XE way (a patched OS copied
 there) can't work. Instead the cartridge traps the ROM OS's own SIO routine
 for D1:. SIO sends a command frame from CDEVIC; the "serial output needed"
 IRQ for its first byte lands in AtrIrq (VIMIRQ, which every IRQ goes
 through, in OS rev. A and B), which does the whole command through the
 cartridge and leaves SIO the way SIO itself returns. Every other IRQ, and
 any other device, goes on to the OS's IRQ handler and the real SIO bus.
 (VIMIRQ, not VSEROR: DOS 2.0S and others put their own serial handlers in
 VSERIN/VSEROR, but still call the ROM's SIO.)

 AtrIrq runs in the CCTL window ($D500-$D5FF), which the firmware's second
 core keeps serving while its first core reads and writes the ATR file, so
 it costs no Atari RAM. The window's code is assembled here for $D500 and
 stored in this ROM at $BE00, where the firmware copies it from.

 Start-up: after CART_CMD_MOUNT_ATR_400 and CART_CMD_ACTIVATE_CART the
 cartridge shows this ROM at $A000 and the window, and the 6502 cold starts.
 The OS finds the cartridge and calls init, before it boots disks:
 atr400_init hooks VIMIRQ, then (from RAM) hides the cartridge and, on an
 800 with 48K, gives the program the RAM at $A000-$BFFF the way the OS would
 have, and tells the OS there's no cartridge (TRAMSZ = 0). The OS then boots
 D1: through the trap and runs DOSVEC. RESET resets VIMIRQ: AtrIrq keeps
 AtrReset in DOSINI (in front of the program's own) to hook it again.
 On an XL/XE the stub turns BASIC off first, so that RAM is there too: most
 boot disks are games, and with BASIC on they end in READY, ERROR 12 or
 "remove cartridge". Holding OPTION while choosing the ATR keeps BASIC on
 instead (the OS's own rule reversed), for BASIC disks: the OS then boots D1:
 and starts BASIC (TRAMSZ = 1), as it would without this cartridge. A
 400/800's BASIC is a cartridge, so with OPTION held the cartridge shows
 the user's BASIC image (from /BASIC-ROM on it) at $A000 instead of this ROM,
 if it has one; the rest is as on the XL/XE.
 See docs/atr-400-800.md.
*/

.proc	atr400_init		; from the OS's power-up, in this ROM (RD5 high)
	jsr AtrInstall
	lda WARMST
	bne warm
	ldy #0			; cold start: page 6 is free
@	lda AtrStubStart,y
	sta AtrStubAddress,y
	iny
	cpy #.len[AtrRamStub]
	bne @-
	jmp AtrRamStub
warm	lda #0			; RESET with the cartridge visible (no RAM under
	sta TRAMSZ		; it): no cartridge, so the OS runs DOSINI, DOSVEC
	rts
	.endp

AtrStubStart
	opt f-
	org AtrStubAddress
	opt f+

.proc	AtrRamStub		; cold start, from RAM: hide the cartridge
	php			; XL/XE: with I set the OS skips its deferred VBI,
	sei			; whose TRIG3 = GINTLK check would halt the machine
				; until GINTLK is set again below
	lda CONSOL		; BASIC off unless OPTION is held (the OS's rule
optkey	and #4			; reversed: most boot disks are games)
	tay			; Y = 0: OPTION held
	lda COLDSV+2		; an XL/XE OS? (its cold start is below $D800, where
	cmp #$D8		; a 400/800's OS ROM starts)
	bcs os800
	tya			; XL/XE: its own BASIC. BASICF keeps it so through
	lsr			; RESET (the XL OS's warm start sets PORTB from it)
	lsr
	sta BASICF		; 1 = off (OPTION up), 0 = on (OPTION held)
	asl
	sta $04
	lda PORTB
	and #$FD
	ora $04
	sta PORTB		; bit 1 = 1: BASIC off
	jmp hide
os800	tya			; 400/800: OPTION held, and a BASIC image in the
	bne hide		; cartridge's /BASIC-ROM (AW_SHOW reads 2)? Then the
	lda AW_SHOW		; cartridge shows that at $A000 instead of this ROM:
	cmp #2			; it's the BASIC cartridge as well, for disks that
	bne hide		; need BASIC
	sta AW_SHOW
	jmp noram		; TRAMSZ = 1, BASIC's init
hide	lda #0
	sta AW_SHOW		; RD5 low
	ldx #$A0		; RAM at $A000-$BFFF now (an 800 with 48K, an XL/XE
				; with BASIC off)?
	jsr ramtest
	bne noram
	ldx #$BF
	jsr ramtest
	bne noram
	lda #0			; clear it, as the OS clears the RAM it finds
	tay
	sta $04
	ldx #$A0
	stx $05
@	sta ($04),y
	iny
	bne @-
	inc $05
	ldx $05
	cpx #$C0
	bne @-
	lda #$C0		; 48K, as the OS would have sized it
	sta RAMSIZ
	sta MEMTOP+1
	sta RAMTOP
	lda #0
	sta MEMTOP
	tax			; TRAMSZ = 0: no cartridge, the OS boots D1:, then
	beq done		; runs DOSVEC
noram	ldx #1
	lda $BFFC		; a ROM there instead (BASIC: OPTION held)?
	beq done		; $00, the OS's own cartridge test: keep this one
				; hidden; TRAMSZ = 1: the OS boots D1:, then starts
				; BASIC, as without this cartridge
	stx AW_SHOW		; nothing there (open bus): stay visible, no RAM to
	dex			; conflict with; TRAMSZ = 0
done	sta WSYNC		; XL/XE: TRIG3 follows RD5, and the OS's VBI halts if
	sta WSYNC		; it no longer matches GINTLK (a 400/800 doesn't use
	lda TRIG3		; $03FA)
	sta GINTLK
	stx TRAMSZ
	plp
	txa
	beq basx
	jmp ($BFFE)		; BASIC's init: the OS called this cartridge's instead
basx	rts

ramtest	stx $05			; Z = 1 if page X holds $55 and $AA
	ldy #0
	sty $04
	lda #$55
	sta ($04),y
	cmp ($04),y
	bne x
	lda #$AA
	sta ($04),y
	cmp ($04),y
x	rts
	.endp

	.if .len[AtrRamStub] > 256
	.error "AtrRamStub is over a page"
	.endif
	opt f-
	org AtrStubStart + .len[AtrRamStub]
	opt f+

; ---- the CCTL window, $D500-$D5FF (stored at $BE00) ----
	org $BDFF		; (a byte here makes MADS fill up to it)
	.byte $FF
AtrWinStart
	opt f-
	org $D500
	opt f+

.proc	AtrIrq			; VIMIRQ: every IRQ
	pha
	lda IRQST
	and #$10
	bne chain		; not "serial output needed"
	lda BUFRLO+1
	cmp #>CDEVIC
	bne chain
	lda BUFRLO
	cmp #<CDEVIC
	bne chain		; not the first byte of a command frame
	lda CDEVIC
	cmp #$31
	beq d1
chain	pla
	jmp (AW_SAVEIRQ)	; the OS's IRQ handler (for SIO: the real SIO bus)

d1	lda DOSINI+1		; keep AtrReset first in line for RESET (only
	cmp #>AtrReset		; this window's code is at $D5xx)
	beq hooked
	mwa DOSINI AW_SAVEINI
	mwa #AtrReset DOSINI
hooked	ldx #3
@	lda CDEVIC,x
	sta AW_CFB,x
	dex
	bpl @-
	lda DSTATS
	sta AW_REWIND
	bpl go
	jsr xfer		; data to the drive: buffer -> cartridge
go	sta AW_GO
@	lda AW_GO
	beq @-			; 0 while the cartridge works
	sta STATUS
	cmp #1
	bne done
	bit DSTATS
	bvc done
	jsr xfer		; data from the drive: cartridge -> buffer

done	lda POKMSK		; leave SIO as SIO leaves (ROM $EA0D): serial
	and #$C7		; IRQs and sound off, CRITIC off, Y = STATUS,
	sta POKMSK		; returning to SIO's caller
	sta IRQEN
	lda #0
	sta Critic
	ldx #6
@	sta AUDC1,x
	dex
	dex
	bpl @-
	lda #$3C
	sta PBCTL		; command line off
	ldx STACKP
	txs
	ldy STATUS
	sty DSTATS
	cli
	rts

xfer	mwa DBUFLO BUFRLO	; DBYT bytes between DBUF and AW_DATA,
	lda DBYTLO		; direction from DSTATS bit 7
	sta BFENLO		; bytes in the last page
	ldx DBYTLO+1		; whole pages
	ldy #0
loop	txa
	bne one
	cpy BFENLO
	beq x
one	bit DSTATS
	bmi out
	lda AW_DATA
	sta (BUFRLO),y
	bvs next		; (a read: DSTATS bit 6 = 1)
out	lda (BUFRLO),y
	sta AW_DATA
next	iny
	bne loop
	inc BUFRLO+1
	dex
	bpl loop		; (DBYT < 32K)
x	rts
	.endp

.proc	AtrReset		; DOSINI: hook SIO again, then the program's DOSINI
	jsr AtrInstall
	jmp (AW_SAVEINI)
	.endp

.proc	AtrInstall		; VIMIRQ -> AtrIrq, once
	lda VIMIRQ+1
	cmp #>AtrIrq
	beq x
	php
	sei
	mwa VIMIRQ AW_SAVEIRQ
	mwa #AtrIrq VIMIRQ
	plp
x	rts
	.endp

AtrWinCodeEnd
	.if AtrWinCodeEnd > AW_SAVEIRQ
	.error "400/800 ATR window code overlaps its registers"
	.endif
	org AW_SIG
	.byte 'A8PC'		; the firmware serves its own copy; this marks the image

	opt f-
	org AtrWinStart + $100
	opt f+

; $BF00: pattern for the bus timing scan (do_bus_scan); none of $00, $FF or
; the bytes an undriven bus would show
ScanPatternROM
	.byte $5A, $61, $2C, $EB, $B6, $7D, $38, $C7, $82, $49, $14, $D3, $9E, $A5, $60, $2F


; ************************ CARTRIDGE CONTROL BLOCK *****************

        org $bffa                 ;Cartridge control block
        .word start               ;CARTCS
        .byte 0                   ;CART
        .byte CARTFG_START_CART   ;CARTFG
        .word init                ;CARTAD

