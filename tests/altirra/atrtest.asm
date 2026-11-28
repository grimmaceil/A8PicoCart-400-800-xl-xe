/*
 Test disk for the A8PicoCart 400/800 ATR mode (MADS; mkatrtest.py builds the
 ATRs around it). The OS boots it through the cartridge's SIO trap, then it
 checks, through SIOV:
   - status, PERCOM, sector reads against the pattern mkatrtest.py wrote
   - a sector write, read back, and that its neighbour is untouched
   - sector 0 and one past the end are refused (NAK, $8B)
   - D2: goes to the real SIO bus (no drive: timeout, $8A), then D1: again
   - RESET: after the first pass it jumps to WARMSV; the second pass needs
     the trap hooked again through DOSINI
 Results go to $0600 for the test harness, and to the screen.
*/

SIOV	= $E459
CIOV	= $E456
WARMSV	= $E474
DOSVEC	= $0A
DOSINI	= $0C
RAMTOP	= $6A
RAMSIZ	= $02E4
DVSTAT	= $02EA
DDEVIC	= $0300
DUNIT	= $0301
DCOMND	= $0302
DSTATS	= $0303
DBUFLO	= $0304
DTIMLO	= $0306
DBYTLO	= $0308
DAUX1	= $030A
ICCOM	= $0342
ICBAL	= $0344
ICBLL	= $0348

RES	= $0600		; results (page 6 survives a warm start)
RES_MAGIC = RES+0	; 'ATR' once pass 1 is done
RES_PASS = RES+3
RES_FAIL1 = RES+4	; failures in pass 1
RES_FAIL2 = RES+5	; failures in pass 2
RES_RAMTOP = RES+6
RES_RAMSIZ = RES+7
RES_STAT = RES+8	; 4 bytes: DVSTAT after the status command
RES_PERCOM = RES+12	; 12 bytes
RES_DOSINI = RES+24	; times DOSINI ran
RES_D2 = RES+25		; D2: status result
RES_S0 = RES+26		; read sector 0 result
RES_SMAX = RES+27	; read sector max+1 result
RES_A000 = RES+28	; 1 if $A000 is RAM
RES_DONE = RES+29	; = pass when that pass is finished
RES_CODES1 = RES+32	; failure codes, pass 1
RES_CODES2 = RES+64	; failure codes, pass 2

ptr	= $80
cnt	= $82

	opt h-
	org $0700
boot	.byte 0, [prog_end-boot+127]/128
	.word boot, on_dosini
	mwa #main DOSVEC	; boot continuation
	lda #0
	tax
@	sta RES,x
	inx
	bne @-
	clc
	rts

on_dosini	inc RES_DOSINI
	rts

max_sector	.word 720	; patched by mkatrtest.py
write_sector	.word 700	; patched by mkatrtest.py
sector_size	.word 128	; patched by mkatrtest.py

main	inc RES_PASS
	lda #0
	sta fails
	lda RAMTOP
	sta RES_RAMTOP
	lda RAMSIZ
	sta RES_RAMSIZ
	jsr test_a000

	; status
	lda #'S'
	ldx #$40
	jsr sio_d1_buf4
	cpy #1
	beq @+
	lda #1
	jsr fail
@	ldx #3
@	lda DVSTAT,x
	sta RES_STAT,x
	dex
	bpl @-

	; PERCOM
	mwa #RES_PERCOM DBUFLO
	mwa #12 DBYTLO
	lda #'N'
	ldx #$40
	jsr sio_d1
	cpy #1
	beq @+
	lda #2
	jsr fail
@
	; reads: the first sector after the boot sectors, some in the middle, the last
	mwa #[[prog_end-boot+127]/128+1] sec
	jsr check_sector
	mwa #100 sec
	jsr check_sector
	mwa #359 sec
	jsr check_sector
	mwa max_sector sec
	jsr check_sector

	; write a sector, read it back, and check its neighbour
	mwa write_sector sec
	jsr fill_buf_g
	mwa #buf DBUFLO
	mwa sector_size DBYTLO
	lda #'W'
	ldx #$80
	jsr sio_d1_sec
	cpy #1
	beq @+
	lda #3
	jsr fail
@	jsr clear_buf
	jsr read_sec
	cpy #1
	beq @+
	lda #4
	jsr fail
@	jsr check_buf_g
	beq @+
	lda #5
	jsr fail
@	inw sec
	jsr check_sector

	; sector 0 and max+1: NAK
	mwa #0 sec
	jsr read_sec128
	sty RES_S0
	cpy #$8B
	beq @+
	lda #6
	jsr fail
@	mwa max_sector sec
	inw sec
	jsr read_sec128
	sty RES_SMAX
	cpy #$8B
	beq @+
	lda #7
	jsr fail
@
	; D2: is not the cartridge's: the real SIO bus, no drive -> timeout
	lda #2
	sta DUNIT
	lda #$31
	sta DDEVIC
	lda #'S'
	sta DCOMND
	lda #$40
	sta DSTATS
	mwa #DVSTAT DBUFLO
	mwa #4 DBYTLO
	lda #1
	sta DTIMLO
	jsr SIOV
	sty RES_D2
	cpy #$8A
	beq @+
	lda #8
	jsr fail
@	mwa #100 sec		; and D1: still works after that
	jsr check_sector

	; report
	ldx RES_PASS
	lda fails
	sta RES_FAIL1-1,x
	mwa #RES_CODES1 ptr	; failure codes
	cpx #1
	beq @+
	mwa #RES_CODES2 ptr
@	ldy #31
@	lda codes,y
	sta (ptr),y
	dey
	bpl @-
	lda fails
	bne bad
	mwa #msg_pass ICBAL
	jmp prt
bad	mwa #msg_fail ICBAL
prt	lda RES_PASS
	ora #'0'
	sta msg_pass+5
	sta msg_fail+5
	mwa #40 ICBLL
	lda #9
	sta ICCOM
	ldx #0
	jsr CIOV
	lda RES_PASS
	sta RES_DONE
	cmp #1
	bne finished
	lda #'A'
	sta RES_MAGIC
	lda #'T'
	sta RES_MAGIC+1
	lda #'R'
	sta RES_MAGIC+2
	jmp WARMSV		; as RESET does
finished
	jmp finished

; ---- helpers ----
fail	ldy fails		; record failure code A
	cpy #32
	bcs @+
	sta codes,y
@	inc fails
	rts

test_a000			; $A000 RAM? (only for the 48K case; harmless otherwise)
	lda #0
	sta RES_A000
	lda $A000
	pha
	lda #$5A
	sta $A000
	cmp $A000
	bne @+
	lda #$A5
	sta $A000
	cmp $A000
	bne @+
	inc RES_A000
@	pla
	sta $A000
	rts

sio_d1_buf4			; command A, DSTATS X, 4 bytes to DVSTAT
	pha
	mwa #DVSTAT DBUFLO
	mwa #4 DBYTLO
	pla
sio_d1	sta DCOMND		; command A, DSTATS X, aux = 0
	lda #0
	sta DAUX1
	sta DAUX1+1
	beq sio_go
sio_d1_sec			; command A, DSTATS X, aux = sec
	sta DCOMND
	mwa sec DAUX1
sio_go	stx DSTATS
	lda #$31
	sta DDEVIC
	lda #1
	sta DUNIT
	lda #7
	sta DTIMLO
	jmp SIOV

read_sec128			; read sector sec, 128 bytes
	mwa #128 DBYTLO
	jmp rs
read_sec			; read sector sec (its size) into buf
	jsr sec_bytes
rs	mwa #buf DBUFLO
	lda #'R'
	ldx #$40
	jmp sio_d1_sec

sec_bytes			; DBYT = size of sector sec (1-3: 128)
	mwa sector_size DBYTLO
	lda sec+1
	bne @+
	lda sec
	cmp #4
	bcs @+
	mwa #128 DBYTLO
@	rts

check_sector			; read sector sec and check mkatrtest.py's pattern
	jsr clear_buf
	jsr read_sec
	cpy #1
	beq @+
	lda #9
	jmp fail
@	lda sec+1		; pattern: byte i = sec_lo + $55*sec_hi + 7*i
	asl
	asl
	asl
	asl
	sta tmp			; $10*hi
	lda sec+1
	asl
	asl			; $04*hi
	clc
	adc tmp
	clc
	adc sec+1		; $15*hi
	asl
	asl			; $54*hi
	clc
	adc sec+1		; $55*hi
	clc
	adc sec
	jsr check_pattern
	beq @+
	lda #10
	jmp fail
@	rts

check_pattern			; Z = 1 if buf[i] = A + 7i for i < DBYT (128 or 256)
	ldy #0
@	cmp buf,y
	bne cp_x
	clc
	adc #7
	iny
	cpy DBYTLO		; (256: 0, so the whole page)
	bne @-
	lda #0
cp_x	rts

fill_buf_g			; buf[i] = $A5 + 3i
	ldy #0
	lda #$A5
@	sta buf,y
	clc
	adc #3
	iny
	bne @-
	rts

check_buf_g			; Z = 1 if buf[i] = $A5 + 3i for i < sector size (128 or 256)
	ldy #0
	lda #$A5
@	cmp buf,y
	bne cg_x
	clc
	adc #3
	iny
	cpy sector_size		; (256: 0, so the whole page)
	bne @-
	lda #0
cg_x	rts

clear_buf
	lda #$EE
	ldy #0
@	sta buf,y
	sta buf+256,y
	iny
	bne @-
	rts

msg_pass .byte 'PASS 0: 400/800 ATR mode OK',$9B
msg_fail .byte 'FAIL 0: 400/800 ATR mode errors',$9B

sec	.word 0
tmp	.byte 0
fails	.byte 0
codes	.ds 32
prog_end
buf	= [prog_end+$FF]&$FF00	; 512 bytes, not on the disk
