	processor 6502	; simple test harness
	seg program	; (c) arekkusu 2026
	org $6000	; written in 8bitworkshop/dasm

	MAC SAMEPAGE
	IF >{1} != >{2}
	ERR
	ENDIF
	ENDM

_SYS	equ 1		; sys id
_ZIP	equ 1		; toggle speed
_HGR	equ 1		; 0 for BRD (gs only), 1 for PG2
_16BIT	equ 0		; 16-bit softswitch access test

ZEE	equ $EE		; ZP unused
KEYBD	equ $C000
RDVBL	equ $C019	; e :0x80=active, c:0x80=IRQ, gs:0x80=VBL
VGCINT	equ $C023	; gs:7=IRQ, 6-5=status, 2-1=enable
NEWVID	equ $C029	; gs:bit7=SHR, bit5=mono DHGR
LANGSEL equ $C02B	; gs:bit4=50Hz
VPOS	equ $C02E	; gs:VPOS hi 8 bits +$100, wraps during VBL at $200
HPOS	equ $C02F	; gs:VPOS lo 1 bit, HPOS $[0, 40..7F]
SCANINT	equ $C032	; gs:bit6-5=clear 1-sec, SCB
CLKCTRL	equ $C034	; gs:bit3-0=border
CYAREG	equ $C036	; gs:bit7=speed
INTFLG	equ $C046	; gs:bit5=AN3, bit4-3=status, b0=IRQ
SNIFF	equ GFULL
GRAFX	equ $C050
GTEXT	equ $C051
GFULL	equ $C052
GMIXD	equ $C053
PAGE1	equ $C054
PAGE2	equ $C055
HIRES	equ $C057
VBLDIS	equ $C05A	; c:C019 IRQ off
VBLEN	equ $C05B	; c:C019 IRQ on
IOUDIS	equ $C07E	; c:IOUDISON
IOUEN	equ $C07F	; c:IOUDISOFF

SYSID	equ $FBB3	; by convention:
SYSC0	equ $FBC0	; UPPERCASE ops: functional
SYSRM	equ $FBBF	; lowercase ops: pad timing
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


; simple calibration tests, arekkusu 2026
;
; visualization of cycle-exact sync methods
;
; NOTE using HPOS nomenclature here based on TN.IIGS.039:
;     $[0, 40...57 HBL, 58...7F active]
; which matches the IOU counter description in UTA2:3-11
; /!\ NOTE: IIgs HORIZCNT seems to be one cycle ahead!
;
	; init entrypoint
	JMP init

	; sync entrypoint
	PHP
	SEI		; cycle-counting, no IRQs
	JSR setup
	JSR sync

show	SAMEPAGE show,exit
#if _HGR
#if _16BIT
show16B	SUBROUTINE	; VBL now at HPOS$5E, line 192
	LDX #159	; 2	slew back to line 159-60 cycles
	JSR backX	;-60
	jsr wait24	;24	align to HBL
	HEX EB EB	; 6	XBA XBA
	nop		; 2	at HPOS$44
frame	LDA PAGE2	; 4
	inc ZEE		; 5
	jsr wait24	;24
	HEX C2 20	; 3	REP #$20 m=0
	LDA PAGE1	; 5	at HPOS$6C, line 159
	jsr wait24	;24
	HEX E2 20	; 3	SEP #$20 m=1
	LDA PAGE1	; 4	+65 at HPOS$6C, line 159
	jsr back79	;-79	wait rest of one frame
	LDA KEYBD	; 4
	BPL frame	; 3
#endif
#if !_16BIT
showPG2	SUBROUTINE	; VBL now at HPOS$5E, line 192
	LDX #159	; 2	slew back to line 159-60 cycles
	JSR backX	;-60	align to center of active
frame	bit ZEE		; 3	flip page (1 or 2 cycle latency...)
	STA PAGE2	; 4	at HPOS$6C, line 158
	jsr wait48	;48
	inc ZEE		; 5
	dec ZEE		; 5
	bit ZEE		; 3	restore page (1 or 2 cycle latency...)
	STA PAGE1	; 4	+65 at HPOS$6C, line 159
	jsr back79	;-79	wait rest of one frame
	LDA KEYBD	; 4
	BPL frame	; 3
#endif
#else
showBRD	SUBROUTINE	; VBL now at HPOS$5E, line 192
	lda HPOS	; 4	(hardware returns HORIZCNT$5F: +1)
	sta $06		; 3	(sanity check)
frame	LDA ZEE-1	; 3	invert border
	STA CLKCTRL	; 4	at HPOS$6C, line 192
	jsr wait48	;48
	inc ZEE		; 5
	dec ZEE		; 5
	LDA ZEE-2	; 3	restore border
	STA CLKCTRL	; 4	+65 at HPOS$6C, line 193
	jsr back79	;-79	wait rest of one frame
	LDA KEYBD	; 4
	BPL frame	; 3
#endif

exit
#if _16BIT
	HEX 38 FB	; SEC XCE
#endif
#if _ZIP
	LDA #1
	JSR setFast	; restore accelerators
#endif
#if _HGR
	STA GTEXT
#endif
	PLP		; restore IRQs
	RTS		; leave keystroke visible to shell


sync	SAMEPAGE sync,endsync
; enable only one of these sync methods

#if 0
; 1 MHz cycle-exact (low latency) sync via IIgs C02E/2F HPOS/VPOS
; (this version is simple, the latency can be made very low...)
syncPOS	SUBROUTINE
	LDA #$4E	; HPOS$4E of EVEN line
	CMP HPOS	; 4	wait for HPOS match (latency here)
	BNE .-3		; 2  3
	LDA #$E0	; 2	line 192 (or 193, but EVEN matches first)
waitV	CMP VPOS	; 4	wait for line in 65-cycle increments
	BNE wait58v	; 2 61	=65 loop
			;	(HPOS runs 1 cycle ahead of VBL)
	RTS		; 6	now at HPOS$5E on line 192
wait58v	jsr wait48	;48
	pha		; 3
	pla		; 4
	bne waitV	; 3
#endif

#if 1
; 1 MHz cycle-exact (low latency) sync via HGR vaporlock
; (this method requires a unique scanline visible on screen...)
syncHGR	SUBROUTINE	; kudos: Scott Elliott, 2023
	LDX #$06	; HGR must have been previously cleared
hgrinit	TXA		; [0..6] de-jitter index
	STA $3FE0,X
	LDA #$55	; $55x7
	STA $3FD0,X	; must be on left edge of HGR...
	ASL		; $AAx7
	STA $3FD8,X	; ...to be uniquely scanned
	DEX
	BPL hgrinit	; skip every eighth byte
hgrsync	LSR
	CMP SNIFF	; 4	find $55x7 at HPOS$[58..5E]
	BNE .-3		; 2  3	=7 loop: [0..6] jitter
	ASL		; 2	find $AAx7 at HPOS$[60..66]
	CMP SNIFF	; 4	+8
	BNE hgrsync	; 2
	nop		; 2
	; Elliott de-jitters via a BIT branch cascade, but
	; a single SMC branch offset is faster and smaller
	LDA SNIFF	; 4	+8, [0..6] at HPOS$[68..6E]
	LSR		; 2
	BCC .+2		; 2  3	de-jitter one cycle
	STA .+4		; 4	SMC branch offset
	BPL .+2		; 3	de-jitter [6,4,2,0] cycles
	nop		; 2
	nop		; 2
	nop		; 2	+18..12 cycles, 11 byte de-jitter
	; now at HPOS$7A on line 191
	pha		; 3
	pla		; 4
	nop		; 2	delay to match syncVBL
	; now at HPOS$42 on line 192
	STA GMIXD	; 4	restore shell text
	nop		; 2
	nop		; 2
	nop		; 2
	jsr wait12	;12	delay to center of active
	RTS		; 6	+28 to HPOS$5E
#endif

#if 0
; 1 MHz cycle-exact (low latency) sync via SHR vaporlock
; (this method requires a unique scanline visible on screen...)
syncSHR	SUBROUTINE
	LDA #$C1	; SHR visible (linearize)
	STA NEWVID	;
	HEX 8B		; PHB
	LDA #$E1
	PHA
	HEX AB		; PLB
	CLC
	HEX FB C2 30	; XCE, REP #$30 c=1
	HEX A9 00 00	; LDA #$0000
	HEX A2 FE 7F	; LDX #$7FFE
shrclr	STA $2000,X
	DEX
	DEX
	BPL shrclr
	HEX FB		; XCE		c=0

	LDX #$18
	LDY #$06
shrinit	TYA		; [0..6] de-jitter index
	STA $97A3,X
	LDA #$AA	; $AAx7
	STA $9783,X	; match syncHGR alignment
	LSR		; $55x7
	STA $9763,X
	DEX		; only the last of every
	DEX		; 4th byte is visible on
	DEX		; the floating bus...
	DEX
	DEY
	BPL shrinit
	HEX AB		; PLB

shrsync	CMP SNIFF	; 4	find $55x7 at HPOS$[58..5E]
	BNE shrsync	; 2  3	=7 loop: [0..6] jitter
	ASL		; 2	find $AAx7 at HPOS$[60..66]
	CMP SNIFF	; 4	+8
	BNE shrsync	; 2
	nop		; 2
	LDA SNIFF	; 4	+8, [0..6] at HPOS$[68..6E]
	LSR		; 2
	BCC .+2		; 2  3	de-jitter one cycle
	STA .+4		; 4	SMC branch offset
	BPL .+2		; 3	de-jitter [6,4,2,0] cycles
	nop		; 2
	nop		; 2
	nop		; 2	+18..12, 11 bytes
	; now at HPOS$7A on line 191
	pha		; 3
	pla		; 4
	nop		; 2	delay to match syncVBL
	; now at HPOS$42 on line 192
	LDA #$01	; 2
	STA NEWVID	; 4	restore shell text
	nop		; 2
	nop		; 2
	jsr wait12	;12	delay to center of active
	RTS		; 6	+28 to HPOS$5E
#endif

#if 0
; 1 MHz cycle-exact (high latency) sync via //e,IIgs C019 VBL
; (this is similar to Sather's "Little Text Window"...)
syncVBL	SUBROUTINE
	LDA sysGS
	ORA #$7F	; compare VBL bit7 (//e or IIgs)
	TAY
	CPY RDVBL	; kudos: Jim Sather, 1984
	BPL .-3		;	wait active
	CPY RDVBL	; 4	=7 loop: [0..6] jitter
	BMI .-3		; 2  3	wait VBL
	bit ZEE		; 3
	; Sather de-jitters one cycle at a time, so
	; the latency here is [1..7] frames. This
	; could be reduced to [1..3] frames by binary-
	; search, but... prefer VPR/POS methods instead.
djVBL	JSR back10	;-10	de-jitter by slewing back
	CPY RDVBL	; 4	bit7=VBL (or VBLBAR)
	nop		; 2	(should flip wrapping HPOS$7F->00)
	BPL djVBL	; 2  3	de-jitter one cycle
	; the final CPY identified the last cycle *before* VBL
	; Sather expects this to be $7F, UTA2e:3-24
	; /!\ NOTE: HORIZCNT indicates this cycle is $00, not $7F!
	; now at HPOS$42 on line 192
	inc ZEE		; 5
	dec ZEE		; 5
	jsr wait12	;12	delay to center of active
	RTS		; 6	+28 to HPOS$5E
#endif

#if 0
; 1 MHz cycle-exact (high latency) sync via IIgs C046 INTFLG
; (this aligns exactly with C019 VBL...)
syncIRQ SUBROUTINE
#if _HGR
	BIT sysGS
	BMI gsIRQ	; else //c

	STA IOUEN	;	reset VBLINT (and paddles)
	STA VBLEN	;	allow IRQ to fire (but SEI)
	BIT RDVBL	; 4	bit7=VBL IRQ pending
	BPL .-3		; 2  3	=7 loop: [0..6] jitter
	bit ZEE		; 3
djIRQc	BIT IOUEN	; 4	reset VBLINT (and paddles)
	JSR back14	;-14	de-jitter by slewing back
	BIT RDVBL	; 4	bit7=VBL IRQ pending
	nop		; 2
	BMI djIRQc	; 2  3	de-jitter one cycle
	; like VBL, this is the last cycle *before* IRQ fires
	; now at HPOS$42 on line 192
	STA VBLDIS	; 4	stop IRQ
	STA IOUDIS	; 4	reset VBLINT (and paddles)
	; now at HPOS$4A on line 192
	nop		; 2
	jsr wait12	;12	delay to center of active
	RTS		; 6	+28 to HPOS$5E
#endif

gsIRQ	LDA #$08	; bit3=VBL IRQ pending (even if not enabled)
	HEX 9C 47 C0	; STZ INTCLR
	BIT INTFLG	; 4	spin on Mega II status bit
	BEQ .-3		; 2  3	=7 loop: [0..6] jitter
	bit ZEE		; 3
djIRQg	HEX 9C 47 C0	; 4	STZ INTCLR
	JSR back14	;-14	de-jitter by slewing back
	BIT INTFLG	; 4	(should flip wrapping HPOS$7F->00)
	nop		; 2
	BNE djIRQg	; 2  3	de-jitter one cycle
	; like VBL, this is the last cycle *before* IRQ fires
	; now at HPOS$42 on line 192
	inc ZEE		; 5
	dec ZEE		; 5
	jsr wait12	;12	delay to center of active
	RTS		; 6	+28 to HPOS$5E
#endif

#if 0
; 1 MHz cycle-exact (high latency) sync via IIgs C023 INTFLG
; (this aligns 8 cycles after C019 VBL...)
syncSCB	SUBROUTINE
	LDA #$80	; bit7=SHR
	HEX 0C 29 C0	; TSB NEWVIDEO (must be linear)
	LDX #$C8	; (on cold boot, memory is nondeterministic)
clrscb	HEX 9F FF 9C E1	; STAL,X SCBs
	DEX
	BNE clrscb
	LSR		; bit6=IRQ
	HEX 8F C0 9D E1	; STAL scanline 192 SCB
	; not tested here, but it was verified that the
	; timing is identical for lines 192,193,194,195...
	LSR		; bit5=SCB IRQ pending (even if not enabled)
	HEX 9C 32 C0	; STZ SCANINT
	BIT VGCINT	; 4	spin on VGC status bit
	BEQ .-3		; 2  3	=7 loop: [0..6] jitter
	bit ZEE		; 3
djSCB	HEX 9C 32 C0	; 4	STZ SCANINT
	JSR back14	;-14	de-jitter by slewing back
	BIT VGCINT	; 4	(should flip reading SCB at HPOS$46)
	nop		; 2	(.: SCB IRQ fires 8 cycles after VBL)
	BNE djSCB	; 2  3	de-jitter one cycle
	; like VBL, this is the last cycle *before* SCB fires
	; now at HPOS$4A on line 192
	LDA #$80	; 2	exit SHR
	HEX 1C 29 C0	; 6	TRB NEWVIDEO
	HEX 8F C0 9D E1	; 5	STAL scanline 192 SCB
	inc ZEE		; 5	delay to center of active
	nop		; 2
	nop		; 2
	RTS		; 6	+28 to HPOS$66
#endif

; sync may fallthrough to here
#if _HGR && !_16BIT	; required for 8-bit Hz detection
; 1 MHz cycle-exact (low latency) sync via HGR vaporlock
; (this method is invisible in UNUSED8 and auto-detects 50/60 Hz...)
; (...but can not work on the IIgs because UNUSED8 is never scanned)
syncVPR SUBROUTINE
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
	BEQ wrHZ	;    3  4-line lock successful (PAL)
	BNE syncVPR	;
.lock4	nop		; 2
	nop		; 2
wrHZ	LSR		; 2
	ROR		; 2
	STA sysHZ	; 4	NTSC=06, PAL=85
	; now at HPOS$6E on line 256
	STA GMIXD	; 4	restore shell text
	LDX #128	; 2
	jsr backX	;-60
	; now at HPOS$79 on line 191
	jsr wait30	; 30	delay to center of active
	nop		; 2
	RTS		; 6	+38 to HPOS$5E
#endif

endsync

#if _HGR && !_16BIT	; required for 8-bit Hz detection
; setup Lancaster-style vaporlock in UNUSED8, for NTSC/PAL
VID00	HEX DB		; default, unsafe if used on line 189
initVPR SUBROUTINE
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
wait59	BIT PAGE1	; 4
wait55	lda ZEE		; 3
wait52	LDA #VID2A	; 2  exit with A=non-zero, z=0
	STA $3FF8	; 4  HGR line 255/261
	STA $3FF9	; 4
wait42	LDA #VID3A-1	; 2
	STA $2BF9	; 4
wait36	LDA #VID3A-2	; 2
	STA $20F8	; 4  HGR line 256/200, PAL
wait30	LDA #VID2B	; 2
	STA $3FFA	; 4
	STA $3FFB	; 4
wait20	nop		; 2
wait18	LDA #VID3A-3	; 2
	STA $20F9	; 4
	RTS		; 6
#endif ; _HGR

wait60	jsr wait48
	rts
wait48	jsr wait24
wait24	jsr wait12
wait12	rts


init	JSR getSys	; BASIC shell checks sysID
#if _HGR
	LDA #$FF	; all white for pageflip
	LDX #$40
	STX ZEE-1
	LDX #$5F
	JSR clrHGR
	LDA #$00	; all black for display
	LDX #$20
	STX ZEE-1
	LDX #$3F
	JSR clrHGR
#if _16BIT
	RTS
#else
; always init, only for VPR negative test
;	JSR initVPR	; init vaporlock
	BIT sysGS
	BMI wait12	; sysHz is dynamic
	JSR initVPR	; init vaporlock
	PHP
	SEI		; cycle-counting, no IRQs
	JSR setup
	JSR syncVPR	; sync once to detect NTSC/PAL
	JMP exit
#endif

clrHGR	LDY #0		; memset pages X to $ZEE-1 to A
	STY ZEE		; kudos: John Brooks, 2015
.lpX	STX ZEE+1	; 3F..20
.lpY	DEY		; FF..00
	STA (ZEE),Y	; $3FFF..$2000
	BNE .lpY
	DEX
	CPX ZEE-1
	BCS .lpX
	RTS		; c=0, A unchanged
#else
	RTS
#endif

	; slew back 192-X lines-60 cycles
backX	PHA		; 3	preserve regs
	TXA		; 2	z=
	PHA		; 3
	nop		; 2
	nop		; 2
	nop		; 2
	jsr wait12	;12
	SAMEPAGE .,backend
	BNE backV1	; 3	use current X

	; slew back exactly one frame-10/14/79 cycles
back10	nop		; 2
	nop		; 2
back14	nop		; 2
	bit ZEE		; 3
	jsr wait60	;60
back79	PHA		; 3	preserve regs
	TXA		; 2
	PHA		; 3
	LDX #192	; 2
backV1	jsr wait60	;60
	DEX		; 2
	BNE backV1	; 3  2	=65
	BIT sysHZ	; 4
	BMI isPAL	; 2  3
	LDX #68		; 2	NTSC vblank
	BPL backV2	; 3
isPAL	LDX #68+50	;    2	PAL vblank
	nop		;    2
backV2	jsr wait60	;60
	DEX		; 2
	BNE backV2	; 3  2	=65 *NTSC/PAL
backend	inc ZEE		; 5
	dec ZEE		; 5
	PLA		; 4	restore regs
	TAX		; 2
	PLA		; 4
	RTS		; 6	=16900 -2 +53 =16951 (-79 cycles)

setup
#if _ZIP
	LDA #0
	JSR setFast	; disable accelerators
#endif
#if _HGR
	STA HIRES	; defaults to LORES on boot
	STA GMIXD	; defaults to GFULL on boot
	STA GRAFX
#else
	LDA CLKCTRL	; old border color
	STA ZEE-2
	EOR #$0F	; invert, preserve clock
	STA ZEE-1
#endif
#if _16BIT
	HEX 18 FB	; CLC XCE
#endif
endset	RTS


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
