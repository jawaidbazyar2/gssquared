	processor 6502	; (c) arekkusu 2025-2026
	seg program	; written in 8bitworkshop/dasm
	org $6000

	MAC SAMEPAGE
	IF >{1} != >{2}
	ERR
	ENDIF
	ENDM

_SYS	equ 1		; sys id
_ZIP	equ 1		; toggle speed

ZEE	equ $EE		; ZP unused
KEYBD	equ $C000
TXTCHAR	equ $C00E
ALTCHAR	equ $C00F	; ee:mousetext
KEYSTRB	equ $C010
TBCOLOR equ $C022	; gs:7-4:text, 3-0:background
LANGSEL equ $C02B	; gs:bit4=50Hz
VPOS	equ $C02E	; gs:VPOS hi 8 bits +$100, wraps during VBL at $200
HPOS	equ $C02F	; gs:VPOS lo 1 bit, HPOS $[0, 40..7F]
CYAREG	equ $C036	; gs:bit7=speed
SNIFF	equ GRAFX
GRAFX	equ $C050
GTEXT	equ $C051
GFULL	equ $C052
PAGE1	equ $C054	; by convention:
LORES	equ $C056	; UPPERCASE ops: functional
HIRES	equ $C057	; lowercase ops: pad timing

SYSID	equ $FBB3
SYSC0	equ $FBC0
SYSRM	equ $FBBF
SYSGS	equ $FE1F

VID1A	equ $24		; kudos: Don Lancaster, 1983
VID1B	equ $B6		; + hardening, PAL, Zip Chip
VID2A	equ $49
VID2B	equ $88
VID3A	equ $31		; produces 06=NTSC, 85=PAL

ZIPKEYU equ $5A		; Zip Chip (and IIc+)
ZIPKEYL equ $A5
ZIPLOCK equ $C05A	;    w
ZIPSTAT equ $C05B	;    r	PU $U LC DS DL .. 64_KB


; LANGSEL test, arekkusu 2025-2026
;
; beam-race ALTCHAR and LANGSEL
;
	; init entrypoint
	JMP init

	; sync entrypoint
	PHP
	JSR syncBeam

	; note: on the //e Enhanced and IIgs,
	; ALTCHAR and LANGSEL are latched two
	; cycles earlier than GRAFX.  This is
	; compensated for in the global phase.
synced SUBROUTINE
	SAMEPAGE frame,exit
frame	ldy #63		; 2	TEXT 8 rows
top8	jsr wait60	;60
	dey		; 2
	bne top8	; 2  3	=65
	jsr wait60	;60
;	STA GRAFX	; 4	=2+63 flip hgr
	STA ALTCHAR	; 4	=2+63

	ldy #63		; 2	ALT  8 rows
alt8	jsr wait60	;60
	dey		; 2
	bne alt8	; 2  3	=65
	jsr wait60	;60
;	STA GTEXT	; 4	=2+63 restore text
	STA TXTCHAR	; 4	=2+63

	ldy #23		; 2	nop  3 rows
nop3	jsr wait60	;60
	dey		; 2
	bne nop3	; 2  3	=65
	jsr wait22	;22
	jsr wait12	;12
	bit sysGS	; 4
	bit sysGS	; 4
	bmi lang2	; 2  3	=2+44+4+3+2+2+4+4
	bit sysGS	; 4
	jsr wait12	;12	=2+59+2+2

	ldy #16		; 2	nop 2 rows
nop2	jsr wait60	;60
	dey		; 2
	bne nop2	; 2  3	=65
	beq vblank	; 3

nxtln	php		;    3
	plp		;    4
	bne lang1	;    3	=52+13=65
lang2	LDA LANGSEL	; 4
	STA ZEE		; 3
	LDX #4		; 2	cycle langs [4..7] 1 row
lang8	LDY #8		; 2	then  langs [0..3] 1 row
lang1	LDA langs,X	; 4
;	STA GRAFX	; 4
	STA LANGSEL	; 4
	nop		; 2
	LDA langs+1,X	; 4
;	STA GTEXT	; 4
	STA LANGSEL	; 4
	nop		; 2
	LDA langs+2,X	; 4
	STA LANGSEL	; 4
	SEC		; 2
	LDA langs+3,X	; 4
	STA LANGSEL	; 4
	jsr wait12	;12
	DEY		; 2	=52
	BNE nxtln	; 2  3	repeat 8 scanlines
nxtrow  TXA		; 2
	SBC #4		; 2
	TAX		; 2
	BPL lang8	; 2  3	=2+52+11=65
	LDA ZEE		; 3
	STA LANGSEL	; 4
	nop		; 2
	nop		; 2	=11 prolog

vblank	ldy #93		; 2	NTSC vblank
	bit sysHZ	; 4
	bmi vPAL	; 2  3
	bpl vPAL+2	; 3
vPAL	ldy #93+50	;    2	PAL vblank
	jsr wait52	;52	=62+3
after	jsr wait52	;52
	LDA KEYBD	; 4
	BMI exit	; 2
	dey		; 2
	nop		; 2
	bne after	; 2  3	=65
	jmp frame	; 3

	; init conventions:
	; * syncBeam depends on sysGS, so must getSys.
	; * syncBeam depends on SEI, so must PHP/PLP.
	; * syncBeam depends on sysHZ, which is dynamic
	;   on IIgs, and will be auto-detected during
	;   syncVPR on !IIgs.  But to allow test setups
	;   to query sysHZ, and when using VBL on IIe,
	;   must detect sysHZ, which requires initVPR.
init	JSR getSys
	LDA #0		; #$55 to debug timing
	JSR clrHGR
	BIT sysGS
	BMI initEnd
	PHP
	JSR initVPR
	JSR syncBeam	; sync once to detect NTSC/PAL
exit
#if _ZIP
	LDA #1
	JSR setFast	; restore accelerators
#endif
	PLP		; restore IRQs
initEnd	RTS

	SAMEPAGE langs,clrHGR
	; "English (USA)" is "Spanish" here,
	; with primary bit3 turned off.
	; Toggling 50/60 Hz here does nothing:
	; bit4 is only latched when resetting
	; the IOU counter on scanline 256.
langs	HEX 98 B8 D8 F8 80 28 48 68

clrHGR	LDY #0		; memset HGR to A
	STY ZEE		; kudos: John Brooks, 2015
	LDX #$3F
.lpX	STX ZEE+1	; 3F..20
.lpY	DEY		; FF..00
	STA (ZEE),Y	; $3FFF..$2000
	BNE .lpY
	DEX
	CPX #$20
	BCS .lpX
	RTS		; c=0, A unchanged


; setup Lancaster-style vaporlock in UNUSED8, for NTSC/PAL
VID00	HEX DB		; default, unsafe if used on line 189
initVPR	SUBROUTINE
	LDA VID00	; not robust
	LDX #6
.lp1	STA $37F8,X	; HGR line 253/259
	DEX
	BPL .lp1
	LDX #3
.lp2	LDA #VID1A
	STA $3BF8,X	; HGR line 254/250
	LDA #VID1B
	STA $3BFC,X
	STA $27F8,X	; HGR line 249, NTSC prevent early lock
	STA $3C78,X	; HGR line 199, PAL  prevent early lock
	DEX
	BPL .lp2
	LDA #VID3A	; 2  cycle-counted but no branches
	STA $2BF8	; 4  HGR line 256/250, NTSC
	BIT HIRES	; 4
	BIT GFULL	; 4
wait59	BIT PAGE1	; 4
wait55	lda ZEE		; 3
wait52	LDA #VID3A-1	; 2  exit with A=non-zero, z=0
	STA $2BF9	; 4
wait46	LDA #VID3A-2	; 2
	STA $20F8	; 4  HGR line 256/200, PAL
wait40	LDA #VID3A-3	; 2
	STA $20F9	; 4
wait34	nop		; 2
wait32	LDA #VID2A	; 2
	STA $3FF8	; 4  HGR line 255/261
	STA $3FF9	; 4
wait22	LDA #VID2B	; 2
	STA $3FFA	; 4
	STA $3FFB	; 4
wait12	RTS		; 6
wait60	nop		; 2  additional synthetic waits
wait58	jmp wait55	; 3


syncBeam SUBROUTINE
	SEI		; cycle-counting, no IRQs
#if _ZIP
	LDA #0
	JSR setFast	; disable accelerators
#endif
	LDA sysGS
	BPL syncVPR
	LDX #6		; NTSC
	LDA LANGSEL	; IIgs Hz is dynamic, re-check
	AND #$10
	BEQ *+4
	LDX #$85	; PAL high bit set
	STX sysHZ

; 1 MHz cycle-exact (low latency) sync via IIgs C02E/2F HPOS/VPOS
; (this version is simple, the latency can be made very low...)
syncPOS	SUBROUTINE
	SAMEPAGE syncPOS,syncEnd
	LDA #$64	; HPOS$64 of EVEN line
	CMP HPOS	; 4	wait for HPOS match (latency here)
	BNE .-3		; 2  3
	LDY #$7D	; 2	line -6 (256 NTSC, 306 PAL)
waitV	CPY VPOS	; 4	wait for line in 65-cycle increments
			;   -1	HPOS runs 1 cycle ahead of VBL
	BEQ phase	; 2  3	now at HPOS$6E on line 256
	jsr wait34	;34
	jsr wait22	;22
	bne waitV	; 3	=65

; 1 MHz cycle-exact (low latency) sync via HGR vaporlock
; (this method is invisible in UNUSED8 and auto-detects 50/60 Hz...)
; (...but can not work on the IIgs because UNUSED8 is never scanned)
syncVPR	SUBROUTINE
	LDA VID00	;	line 253 sync begin
	CMP SNIFF	; 4	=7 loop: [0..6] jitter
	BNE .-3		; 2
	jsr wait59	;59
	LDA SNIFF	; 4	+65 after SNIFF 00
	CMP #VID1B	; 2	line 254
	BEQ .sync1	; 3  2	-4 jitter 1B
	CMP #VID1A	;    2
	BEQ .sync1	;    3
	BNE syncVPR	;
.sync1	jsr wait52	;52
	LDA SNIFF	; 4	+65 after SNIFF 1A
	CMP #VID2B	; 2	line 255
	BEQ .sync2	; 3  2	-2 jitter 2B
	CMP #VID2A	;    2
	BEQ .sync3	;    3
.sync2	BNE syncVPR	; 2
.sync3	jsr wait52	;52
	LDA SNIFF	; 4	+65 after SNIFF 2A
	LSR		; 2
	BCS .sync4	; 3  2	-1 jitter 3B
.sync4	CMP #VID3A/2	; 2	line 256 (250 NTSC or 200 PAL)
	BEQ .lock4	; 3  2	4-line lock successful (NTSC)
	CMP #VID3A/2-1	;    2
	BNE syncVPR	;    2  4-line lock successful (PAL)
	; wait 49 lines + 62 = 3247 cycles to match NTSC
	PHA		;    3
	ldx #41		;    2
.lpPAL	jsr wait52	;   52
	jsr wait22	;   22
	dex		;    2
	bne .lpPAL	; 2  3	+3238
	PLA		;    4	+9
.lock4	nop		; 2
	nop		; 2
wrHZ	LSR		; 2
	ROR		; 2
	STA sysHZ	; 4	NTSC=06, PAL=85
	; now at HPOS$6E on line 256
phase	ldx #1		; 2	configurable delay 3+0..1279
	dex		; 2
	bne .-1		; 3  2	+5 cycles per iteration
	cmp #ZEE	; 2..6	+SMC remainder (X=0)
	; cmp #=2, cmp $=3, cmp $,X=4, dec $=5, dec $,X=6
	BIT GTEXT	; 4	placeholder state toggle
syncEnd	RTS		; 6


sysHZ	equ $3CB	; below sysID
#if _SYS
sysID	equ $3CC	; below vectors
sysGS	equ sysID+3
getSys SUBROUTINE	; simple system identification
	LDA SYSID	; !06 = <//e, !C019
	STA sysID+0
	LDA SYSC0	;  00 = //c,  !C019
	STA sysID+1
	LDY SYSRM	;  05 = //c+, Zip
	LDA SYSGS	; !60 = IIgs, ^C019
	STA sysGS	; high bit clear on !IIgs
	LDX #0		; NTSC/PAL unknown
	CMP #$60
	BEQ .notgs
	LDA CYAREG
	AND #$80	; system speed = fast?
	LSR
	ORA #$80	; high bit set on IIgs
	STA sysGS
	JSR SYSGS	; Y=ROM, >01 = page2 shadow
	LDX #6		; NTSC
	LDA LANGSEL	; query here for test setups
	AND #$10	; (and re-query each syncBeam)
	BEQ .notgs
	LDX #$85	; PAL high bit set
.notgs	STY sysID+2
	STX sysHZ	; 0=unknown, determine via syncVPR
	LDA #0		; kudos: Ullrich von Bassewitz, 1999
	HEX 1A		; nop     on 6502,  INC     on 65c02
	BEQ .notc	; EB on 6502 is SBC, not nop...
	HEX EB 3A	; nop DEC on 65c02, XBA DEC on 65816
	HEX EB 1A	; nop INC on 65c02, XBA INC on 65816
.notc	ORA sysGS	; 0=6502, 1=65c02, 2=65816
	STA sysGS	; gs/fast/...../CPU
	RTS
#endif ; _SYS

#if _ZIP
setFast SUBROUTINE	; A=0 slow, or 1 restore previous
#if _SYS
	BIT sysGS	; v=fast
	BPL .notgs
	LSR		; c=A
	LDA CYAREG
	AND #$7F	; slow
	BCC .donegs
	BVC .donegs	; restore speed
	ORA #$80
.donegs	STA CYAREG	; if there is a ZipGS, rely
	RTS		; on CPS Follow to disable
#endif ; _SYS
.notgs	AND wasFast
	TAX
bit0inv	LDA #ZIPKEYU
	STA ZIPLOCK	; no cache prefetch, but we only
	STA ZIPLOCK	; touch AN1, no side effects
	STA ZIPLOCK
	STA ZIPLOCK	; Zip unlocked
	LDA ZIPSTAT	; bit 4 has disable status
	AND #$10
	STA ZIPLOCK,X	; X=0 disable, 1=enable
	TAX
	LDA bit0inv,X	; invert bit 4 into bit 0
	STA wasFast	; enabled=0xA9, disabled=0xC0
	LDA #ZIPKEYL
	STA ZIPLOCK	; Zip locked, AN1 off
	RTS
wasFast	DS  1
#endif ; _ZIP
