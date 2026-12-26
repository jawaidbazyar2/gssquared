; 65C816 instruction-test payload for GSSquared tests/performance/cpuperftest.
; Derived from ~/src/snes-tests/cputest/main.asm with SNES PPU / display
; code removed. Success is STP; failure is an infinite jump.

.p816
.i16
.a8

.segment "HEADER"
	.byte "65C816 PERF TEST     "
.segment "ROMINFO" ; $FFD5
	.byte $30  ; LoROM
	.byte 0    ; no battery/chips
	.byte $08  ; 256K
	.byte 0, 0, 0, 0
	.word $0000, $FFFF ;checksum+complement

native_brk_handler = $1000
native_cop_handler = $1004
emulation_brk_handler = $1008
emulation_cop_handler = $100C

.segment "VECTORS"
	.word 0, 0, native_cop_handler, native_brk_handler, 0, 0, 0, 0
	.word 0, 0, emulation_cop_handler, 0, 0, 0, main, emulation_brk_handler

.segment "ZEROPAGE"
.res $10
test_num: .word 0
result_a: .word 0
result_x: .word 0
result_y: .word 0
result_p: .word 0
result_s: .word 0
result_d: .word 0
result_dbr: .byte 0
retaddr: .word 0  ; return address from bankN_save_results

.segment "CODE"

main:
	clc
	xce
	sei
	rep #$18  ; 16 bit X/Y
	sep #$20  ; 8 bit A
	ldx #$01EF
	txs

	jsr init

	ldx #$ffff
	stx test_num
	jmp start_tests

;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;

init:
	jsr init_mem
	rts

;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;

init_mem:
	; Put STP opcodes in some places in case of errant jumps or software interrupts
	lda #$DB
	; BRK/COP handlers
	sta $1000
	sta $1004
	sta $1008
	sta $100C
	rts

;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;

; x = new test num
init_test:
	; Check that we haven't skipped a test
	dex
	cpx test_num
	beq @ok

	; Invalid test order — hang as failure
	jmp fail

@ok:
	inx
	stx test_num
	rtl

;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;

; Save the register values, and reset state (D, DBR, etc.)
save_results:
	; p register was already saved, and emulation mode was cleared.
	sei
	rep #$38
	.a16
	.i16
	phd
	pha
	lda #$0000
	tcd
	pla
	sta result_a
	stx result_x
	sty result_y
	plx  ; d register
	stx result_d
	tsc  ; original S value minus 3 (due to jsl).
	inc a
	inc a
	inc a
	sta result_s

	sep #$20
	.a8
	phb
	pla
	sta result_dbr
	lda #$00
	pha
	plb
	rtl

;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;

success:
	; Magic for the host: $00A5 / $015A, then STP.
	lda #$A5
	sta $00
	lda #$5A
	sta $01
	stp
	jmp success

;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;

fail:
	jmp fail

;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;

.ifdef basic
	.include "tests-basic.inc"
.else
	.include "tests-full.inc"
.endif


.segment "RODATA"
tests_table:
	.include "tests_table.inc"
	.faraddr success

.segment "TEST_DATA"  ; At address FFA0. Used by some tests
test_addr:    ; $FFA0
	.word $1212
test_target:  ; $FFA2
	.word $8000
test_target24:  ; $FFA4
	.word $8000
	.byte $7E
