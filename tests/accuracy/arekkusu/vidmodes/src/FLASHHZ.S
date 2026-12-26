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


; Flash timer Hz test, arekkusu 2025-2026
;
; flash screen at various rates, for visual match
; ][ uses a 555 timer, //e and later use IOU overflow
;
cntrs	equ $0300
	; init entrypoint
	JMP init

	; sync entrypoint
	PHP
	JSR syncBeam

synced SUBROUTINE
	SAMEPAGE frame,exit
#if 0	; cycle alignment verification
	; SMC vblank
	LDA #181	; NTSC delay
	BIT sysHZ
	BMI *+4
	BPL *+4
	LDA #181+50	; PAL  delay
	STA vblank+1
frame	LDY #80		;    2	top 80 scanlines
	BIT $C055	;    4	page 2 flip
before	jsr wait58	;58
	DEY		; 2
	BEQ end1	; 2  3
	BNE before	; 3	=65
end1	nop		; 2	=65 + 65*80

	BIT $C054	; 4 page 1
	jsr wait55	; 55
vblank	LDY #181	; 2

after	jsr wait52	;52
	LDA KEYBD	; 4
	BMI exit	; 2
	DEY		; 2
	BEQ frame	; 2  3	=63+2
	BNE after	; 3	=65
SMCdec  DS 3
#else
	; SMC vblank
	LDA #101	; NTSC delay
	BIT sysHZ
	BMI *+4
	BPL *+4
	LDA #101+50	; PAL  delay
	STA vblank+1
frame	LDY #80		;    2
before	jsr wait58	;58
	DEY		; 2
	BEQ end1	; 2  3
	BNE before	; 3	=65
end1	nop		;    2

	; 80 scanlines of time
	LDX #34		;    2
flash	LDA #$80	; 2
SMCdec	DEC cntrs,X	; 7
	BMI flip	; 2  3
nope	ASL		; 2
	STA ZEE		; 3
	sta ZEE		; 3
	BEQ docol	; 3
flip	STA ZEE		;    3
	TXA		;    2
	STA cntrs,X	;    5
docol	JSR xorcol	;120
	DEX		; 2
	BPL flash	;    3	=2 + 147 * 35 - 1 =5146
	jsr wait52	;52	+2 =5200

	JSR getKey	;63
	BMI exit	; 2

vblank	LDY #101	;    2	SMC 50/60 Hz
after	jsr wait58	;58
	DEY		; 2
	BEQ frame	; 2  3	=63+2
	BNE after	; 3	=65
#endif

	; init conventions:
	; * syncBeam depends on sysGS, so must getSys.
	; * syncBeam depends on SEI, so must PHP/PLP.
	; * syncBeam depends on sysHZ, which is dynamic
	;   on IIgs, and will be auto-detected during
	;   syncVPR on !IIgs.  But to allow test setups
	;   to query sysHZ, and when using VBL on IIe,
	;   must detect sysHZ, which requires initVPR.
init	LDA #0
	JSR clrHGR
	LDX #35
lpclr	STA cntrs,X
	DEX
	BPL lpclr
	JSR getSys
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

	; keyboard handler, 63 cycles
	SAMEPAGE getKey,xorcol
getKey  LDA KEYBD	; 4
	PHP		; 3	=6 +7 =13
	BPL noKey	; 2  3
	AND #$DF	; 2	toupper
	CMP #$C4	; 2	'D'
	BNE noSkip	; 2  3
	BIT KEYSTRB	; 4
	; SMC nop 7 cycles in 3 bytes
	; (delay one frame, to align flash phase)
	PLP		; 4
	LDA #$06	; 2	ASL zp
	PHP		; 3	n=0
	STA SMCdec	; 4
	LDA #$EE	; 2	ZEE
	STA SMCdec+1	; 4
	LDA #$0A	; 2	ASL ($80->$00)
	BNE endKey	; 3
noSkip	jsr wait12	;   12
	; SMC DEC 7 cycles in 3 bytes
	LDY #<cntrs	;    2
	STY SMCdec+1	;    4
	LDA #$DE	;    2	DEC abs,X
	STA SMCdec-<cntrs,Y ;5
	LDA #>cntrs	;    2
endKey	STA SMCdec+2	; 4
	PLP		; 4	n=1 if unhandled
	RTS		; 6	=50 +13 =63
noKey	sta ZEE		;    3
	BPL noSkip	;    3

	; flip chars in 9 rows (branchless)
xorcol	LDA $403,X
	EOR ZEE		; 00 or 80
	STA $403,X
	LDA $483,X
	EOR ZEE
	STA $483,X
	LDA $503,X
	EOR ZEE
	STA $503,X
	LDA $583,X
	EOR ZEE
	STA $583,X
	LDA $603,X
	EOR ZEE
	STA $603,X
	LDA $683,X
	EOR ZEE
	STA $683,X
	LDA $703,X
	EOR ZEE
	STA $703,X
	LDA $783,X
	EOR ZEE
	STA $783,X
	LDA $42B,X
	EOR ZEE
	STA $42B,X
	RTS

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
syncVPR SUBROUTINE
	SAMEPAGE syncVPR,syncEnd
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
