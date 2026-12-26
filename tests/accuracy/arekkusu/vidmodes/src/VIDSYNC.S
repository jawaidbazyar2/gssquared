	processor 6502	; vaporlock test harness
	seg program	; (c) arekkusu 2025-2026
	org $6000	; written in 8bitworkshop/dasm

	MAC SAMEPAGE
	IF >{1} != >{2}
	ERR
	ENDIF
	ENDM

_SYS	equ 1		; sys id
_TX2	equ 1		; shadow text page 2 on init
_TXT	equ 1		; gs text colors
_ZIP	equ 1		; toggle speed
_SV0	equ 1		; robust VID00
_2GS	equ 1		; IIgs delay

ZEE	equ $EE		; ZP unused
KEYBD	equ $C000
S80OFF	equ $C000	; e :w
S80ON	equ $C001	; e :w
COL40	equ $C00C	; e :w
COL80	equ $C00D	; e :w
RDVBL	equ $C019	; e :0x80=active, c:0x80=IRQ, gs:0x80=VBL
TBCOLOR equ $C022	; gs:7-4:text, 3-0:background
VGCINT	equ $C023	; gs:7=IRQ, 6-5=status, 2-1=enable
NEWVID	equ $C029	; gs:bit7=SHR, bit5=mono DHGR
LANGSEL equ $C02B	; gs:bit4=50Hz
VPOS	equ $C02E	; gs:VPOS hi 8 bits +$100, wraps during VBL at $200
HPOS	equ $C02F	; gs:VPOS lo 1 bit, HPOS $[0, 40..7F]
SCANINT	equ $C032	; gs:bit6-5=clear 1-sec, SCB
CYAREG	equ $C036	; gs:bit7=speed
INTFLG	equ $C046	; gs:bit5=AN3, bit4-3=status, b0=IRQ
INTCLR	equ $C047	; gs:clear 1/4-sec and VBL
SNIFF	equ GRAFX
GRAFX	equ $C050
GTEXT	equ $C051
GFULL	equ $C052
GMIXD	equ $C053
PAGE1	equ $C054
PAGE2	equ $C055
LORES	equ $C056
HIRES	equ $C057
VBLDIS	equ $C05A	; c:C019 IRQ off
VBLEN	equ $C05B	; c:C019 IRQ on
AN3ON	equ $C05F	; e:DHGR off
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


; VIDSYNC test, arekkusu 2025-2026
;
; compare beam sync methods & beam-racing timing
;
args	equ $0300
;i: 0=mode, 1=sync method
	; init entrypoint
	JMP init

	; sync entrypoint
	PHP
	JSR initVPR	; re-init HGR state
	JSR initSMC
	JSR syncBeam

synced SUBROUTINE	; sync phase centering
	SAMEPAGE synced,exit
SMCSav	LDA GRAFX	; 4	old state
	STA ZEE-2	; 3
	LDX args	; 4
	EOR mdEOR,X	; 4	i.e. text E4 -> 31
	AND mdAND,X	; 4	i.e. avoid CLOCKCTL xfer
	ORA mdORA,X	; 4	i.e. set SHR
	STA ZEE-1	; 3
	LDX #$80	; 2	force page-crossing

frame	LDY #4		; 2	SMC'd YTOP period
	jsr backY	;-13
	LDY #32		; 2	center period
SMC80	STA COL40	; 4	+4
center	STY ZEE		; 3
	LDY ZEE-1	; 3
SMCTgl1	STY GRAFX	; 4	trigger during HBL
	LDA ZEE-2	; 3	...to latch SCB...
	nop		; 2	...and palettes...
SMCTgl2	STA GTEXT-128,X ; 5	(but not colorburst)
	jsr wait12	;12	(can't modify A)
	inc ZEE		; 5
	dec ZEE		; 5
SMCTgl3	STY GRAFX	; 4	page-crossing should *not* add
SMCTgl4	STA GTEXT-128,X	; 5	a cycle, broken in MAME 0.287 ^_^;
	nop		; 2
	nop		; 2
	nop		; 2
	LDY ZEE		; 3
	DEY		; 2
	BNE center	; 2  3	=65
SMC40	STA COL40	; 4	cleanup col80
vYBOT	LDY #155	; 2	SMC'd YBOT period
after	jsr wait60	;60
	DEY		; 2
	BNE after	; 3  2	=65
	jsr wait55	;55
	nop		; 2
	LDA KEYBD	; 4
	BMI exit	; 2
	BPL frame	; 3	=65


	; init conventions:
	; * syncBeam depends on sysGS, so must getSys.
	; * syncBeam depends on SEI, so must PHP/PLP.
	; * syncBeam depends on sysHZ, which is dynamic
	;   on IIgs, and will be auto-detected during
	;   syncVPR on !IIgs.  But to allow test setups
	;   to query sysHZ, and when using VBL on IIe,
	;   must detect sysHZ, which requires initVPR.
init	JSR initTxt	; fill text...
	JSR getSys	; ...and shadow text page2
	JSR initAux	; fill aux, SHR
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


	; sync method dispatch
syncBeam SUBROUTINE
	SEI		; cycle-counting, no IRQs
	LDA sysGS
	BPL doJMP	; !IIgs detects Hz via vapor
	LDX #6		; NTSC
	LDA LANGSEL	; IIgs Hz is dynamic, re-check
	AND #$10
	BEQ *+4
	LDX #$85	; PAL high bit set
	STX sysHZ

doJMP	; in other tests: sysGS BPL to VPR, else Hz+POS
#if _ZIP
	LDA #0
	JSR setFast	; disable accelerators
#endif
	LDX args+1	; SMC indirection [0..4]
	LDA syJMPl,x
	STA ZEE
	LDA syJMPh,x
	STA ZEE+1
	JMP (ZEE)

phase	ldx #1		; 2	configurable delay 3+0..1279
	dex		; 2
	bne .-1		; 3  2	+5 cycles per iteration
	cmp #ZEE	; 2..6	+SMC remainder (X=0)
	; cmp #=2, cmp $=3, cmp $,X=4, dec $=5, dec $,X=6
	BIT AN3ON	; 4
	BIT GMIXD	; 4	show "WAIT..."
SMCini1	STA SNIFF	; 4	placeholder state toggle
SMCini2	STA PAGE1	; 4
	RTS		; 6

	;   !IIgs     //e IIgs  //c IIgs  IIgs      IIgs
syJMPl	DC <syncVPR, <syncVBL, <syncIRQ, <syncSCB, <syncPOS
syJMPh	DC >syncVPR, >syncVBL, >syncIRQ, >syncSCB, >syncPOS

	SAMEPAGE backY,backend
	; slew back 192-Y lines-13 cycles
backY	PHA		; 3	preserve regs
	TYA		; 2	z=
	PHA		; 3
	BNE backV1	; 3	use current Y

	; slew back exactly one frame-10/14 cycles
back10	nop		; 2
	nop		; 2
back14	PHA		; 3	preserve regs
	TYA		; 2
	PHA		; 3
	LDY #192	; 2
backV1	jsr wait60	;60
	DEY		; 2
	BNE backV1	; 3  2	=65
	BIT sysHZ	; 4
	BMI isPAL	; 2  3
	LDY #69		; 2	NTSC vblank
	BPL backV2	; 3
isPAL	LDY #69+50	;    2	PAL vblank
	nop		;    2
backV2	jsr wait60	;60
	DEY		; 2
	BNE backV2	; 3  2	=65 *NTSC/PAL
backend inc ZEE		; 5
	dec ZEE		; 5
	PLA		; 4	restore regs
	TAY		; 2
	PLA		; 4
	RTS		; 6	=16965 +51 =17016 (-14 cycles)


; page alignment
	;   hg gr hi mx pg jp mt 80 8p 8s dy dh mo sh tx bd st lg
mdYPos	HEX 04 04 04 4C 04 04 04 04 04 04 04 04 04 04 04 74 04 04; starting Y position


; 1 MHz cycle-exact (low latency) sync via HGR vaporlock
; (this method is invisible in UNUSED8 and auto-detects 50/60 Hz...)
; (...but can not work on the IIgs because UNUSED8 is never scanned)
syncVPR SUBROUTINE
	SAMEPAGE syncVPR,endVPR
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
endVPR	JMP phase	; 3	HPOS$71


; 1 MHz cycle-exact (lowest latency) sync via IIgs C02E/2F HPOS/VPOS
; This implementation syncs HPOS first, then waits for VPOS in
; 65-cycle increments. The de-jitter is a simple SMC branch.
syncPOS	SUBROUTINE
	SAMEPAGE syncPOS,endPOS
	; sync 8-bit HORIZCNT first (ensuring an odd scanline)
	LDA #$F8	;	last 7 cycles [79..7F] of an ODD line
	CMP HPOS	; 4	(not using direct page)
	BCS .-3		; 2  3	=7 loop: [0..6] jitter
	; (could LDY #0 here, to count idle scanlines)
	nop		; 2	ensure delay past HPOS reset to 0
	LDA HPOS	; 4	now at HPOS$[40..46] of an EVEN line
	LSR		; 2	n=0, v=0
	BCC .+2		; 2  3	de-jitter 1 cycle
	STA .+4		; 4	SMC branch $[20..23] bytes away
	BPL .+34	; 3	de-jitter [6, 4, 2, 0] cycles
	; (pack other unrelated code here)
	DS 1
dlayVBL	BIT sysGS	; 4
#if _2GS
	BPL .+2		; 2  3	-1 cycle on IIgs
#else
	ldx #0		; 2
#endif
dlay64	LDX #64		; 2	delay from line 192
	jsr wait60	;60
	DEX		; 2
	BNE .-4		; 3  2	=65
	JMP phase	; 3	+4 and 64 lines
wait60	nop		; additional synthetic waits
wait58	jmp wait55
wait48	jsr wait24
wait24	jsr .+3
	rts
wtVPOS	jsr wait48	;48
	; (could INY here, to count idle scanlines)
	nop		; 2
	; SMC branch to here
	nop		; 2	(de-jitter in 18..24 cycles, 15 bytes)
	nop		; 2	now at HPOS$52,
	nop		; 2	19 cycles into the HBL of an EVEN line
	; sync 8-bit VERTCNT next (in 65-cycle steps)
	LDA #$E0	; 2	line 192 (or 193, but EVEN matches first)
	CMP VPOS	; 4
	BNE wtVPOS	; 3  2	=65 loop
	; now at HPOS$5A on line 192
endPOS	jsr wait12	;12	align with syncVPR
	lsr ZEE		; 5
			;-1	HPOS runs 1 cycle ahead of VBL
	JMP dlay64	; 7	HPOS$71 on line 256


; 1 MHz cycle-exact (high latency) sync via //e,IIgs C019 VBL
; (this is similar to Sather's "Little Text Window"...)
syncVBL	SUBROUTINE
	SAMEPAGE syncVBL,endVBL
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
endVBL	jsr wait30	;30	align with syncVPR
	nop		; 2
	nop		; 2
	JMP dlayVBL	;13	HPOS$71 on line 256


; 1 MHz cycle-exact (high latency) sync via IIgs C046 INTFLG
; (this aligns exactly with C019 VBL...)
syncIRQ SUBROUTINE
	SAMEPAGE syncIRQ,syncSCB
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
endIRQ	jsr wait24	;24	align with syncVPR
	nop		; 2
	JMP dlayVBL	;13	HPOS$71 on line 256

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
	lsr ZEE		; 5	align with endIRQ
	BPL endIRQ	; 3


; 1 MHz cycle-exact (high latency) sync via IIgs C023 INTFLG
; (this aligns 8 cycles after C019 VBL...)
syncSCB	SUBROUTINE
	LDA #$80	; bit7=SHR
	HEX 0C 29 C0	; TSB NEWVIDEO (must be linear)
	LDX #$C8	; (on cold boot, memory is nondeterministic)
clrscb	HEX BF FF 9C E1	; LDAL,X SCBs
	AND #$BF	; no IRQ (preserve mode)
	HEX 9F FF 9C E1	; STAL,X SCBs
	DEX
	BNE clrscb
	LDA #$40	; bit6=IRQ
	HEX 8F C0 9D E1	; STAL scanline 192 SCB
	; not tested here, but it was verified that the
	; timing is identical for lines 192,193,194,195...
	LSR		; bit5=SCB IRQ pending (even if not enabled)
	HEX 9C 32 C0	; STZ SCANINT
	SAMEPAGE .,endSCB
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
endSCB	LDA #$80	; 2	exit SHR
	HEX 1C 29 C0	; 6	TRB NEWVIDEO
	HEX 8F C0 9D E1	; 5	STAL scanline 192 SCB
	jsr wait12	;12	align with syncVPR
	pha		; 3
	pla		; 4
	JMP dlay64	; 7	HPOS$71 on line 256


; setup Lancaster-style vaporlock in UNUSED8, for NTSC/PAL
VID00	HEX DB		; default, unsafe if used on line 189
initVPR SUBROUTINE
#if _SV0
	LDA VID00	; scan for safe VID00 value
	LDY #23		; 37E0..37F7
lpscn	LDX $37E0,Y	; line 253 HBL, line 189
	CPX #231
	BCC skip
	STA scan25-231,X; mark used
skip	DEY
	BPL lpscn	; tracked E7..FF usage
	LDY #23		; never use FF
lpfnd	CMP scan25,Y
	BNE found
	DEY
	BPL lpfnd
found	TYA
	CLC
	ADC #231
	STA VID00	; E6..FE result
#else
	LDA VID00	; not robust
#endif ; _SV0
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
	BIT PAGE1	; 4
wait59	BIT GFULL	; 4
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
wait12	RTS		; 6


initTxt LDX #0		; fill text page2...
lptxt	LDA #$32	; inverse 2
	STA $800,X
	STA $900,X
	STA $A00,X
	STA $B00,X
	LDA #$B2	; normal  2
	STA $801,X
	STA $901,X
	STA $A01,X
	STA $B01,X
	INX
	INX
	BNE lptxt
	RTS

initAux	LDA sysID	; require 80STORE
	CMP #$06
	BNE not80
	STA S80ON
	STA HIRES
	STA PAGE2
	LDX #39		; fill middle of aux text page1
lpaux	LDA #$38	; inverse 8
	STA $428,X
	STA $528,X
	STA $628,X
	STA $728,X
	LDA #$B8	; normal  8
	STA $4A8,X
	STA $5A8,X
	STA $6A8,X
	STA $7A8,X
	LDA #$20
	STA lphgr+3
	STA lphgr+6
	CLC
lphgr	TXA		; column
	STA $2028,X	; fill middle of aux hgr page1...
	STA $20A8,X
	LDA lphgr+3
	ADC #$01
	STA lphgr+3
	STA lphgr+6
	CMP #$40	; ...3600+ overwritten by SHR later
	BCC lphgr
	DEX
	BPL lpaux
	STA PAGE1
	STA S80OFF

not80	BIT sysGS	; require SHR
	BPL notGS
	LDA #$40	; bit6=linearize
	HEX 0C 29 C0 8B	; TSB NEWVIDEO, PHB
	LDY #$E1	; (must be linear)
	HEX 5A AB	; PHY PLB
	CLC
	HEX FB C2 30	; XCE, REP #$30 c=1

	HEX A2 1E 00	; LDX #$001E
lppal	HEX BF		; LDAL SHRpal,X
	DC <SHRpal, >SHRpal, 00
	STA $9E00,X	; RGB gradient
	HEX A9 00 20	; LDA #$2000
	STA $9D40,X	; 320 top half, alternating fill mode
	HEX A9 80 A0	; LDA #$A080
	STA $9D60,X	; 640 bottom half
	DEX
	DEX
	BPL lppal

	HEX A0 FE 27	; LDY #$27FE
lpshr	TYA
	HEX 29 06 00	; AND #$0006
	TAX
	HEX BF		; LDAL SHRpix,X
	DC <SHRpix, >SHRpix, 00
	STA $4800,Y
	DEY
	DEY
	BPL lpshr

	HEX A9 00 27	; LDA #$2700
	SEC
lpfill	TAX		; fill-mode diagonal stripe
	HEX 9E 18 48	; STZ $4818,X
	HEX 9E B8 48	; STZ $48B8,X
	HEX E9 41 01	; SBC #321
	BPL lpfill

	SEC
	HEX AB FB	; PLB, XCE	c=0
	LDA #$40	; delinearize
	HEX 1C 29 C0	; TRB NEWVIDEO

notGS	RTS

SHRpal	HEX 5505 000F 300C 6009 9006 C003 F000 C300
	HEX 9600 6900 3C00 0F00 0C03 0906 0609 030C
SHRpix	HEX 0123 4567 89AB CDEF

initSMC	LDX args
	LDA mdIni1,X
	STA SMCini1+1
	LDA mdIni2,X
	STA SMCini2+1
	LDA md4080,X
	STA SMC80+1
	AND #$FE	; toggle 0D,55 back off
	STA SMC40+1
	LDA mdTgl1,X
	STA SMCTgl1+1
	STA SMCTgl3+1
	STA SMCSav+1
	LDA mdTgl2,X
	STA SMCTgl2+1
	STA SMCTgl4+1
	LDA mdYPos,X
	STA frame+1
	LDA #159
	SEC
	SBC mdYPos,X
	STA vYBOT+1
	RTS

	; data-driven test cases
	;                  jp ee 2e >> >> >> >> gs >> >> >> >> >>
	;   hg gr hi mx pg jp mt 80 8p 8s dy dh mo sh tx bd st lg
mdIni1	HEX 51 56 50 50 51 51 51 51 51 51 50 50 50 51 51 51 51 51; mode initialization
mdIni2	HEX 53 53 53 56 53 53 53 53 56 53 53 5E 5E 53 53 53 53 53; mode initialization
md4080	HEX 0C 0C 0C 0C 0C 0C 0C 0C 0D 55 0C 0C 0D 0C 0C 0C 0C 0C; strip setup
mdTgl1	HEX 50 50 56 52 55 5C 0F 0D 55 01 5E 0D 29 29 22 34 68 2B; on
mdTgl2	HEX D1 D1 D7 D3 D4 DD 8E 8C D4 80 DF 8C A9 A9 A2 B4 E8 AB; off, page-crossing
mdEOR	HEX 55 55 55 55 55 55 55 55 55 55 55 55 20 00 55 0F 00 D0; flips bits
mdAND	HEX FF FF FF FF FF FF FF FF FF FF FF FF FF DF FF 7F FF FF; force bits off
mdORA	HEX 00 00 00 00 00 00 00 00 00 00 00 00 00 C0 00 40 40 08; force bits on
	;
	; note that C021 is not included here; hardware testing shows
	; that unlike the other switches, it is not obviously beam race-
	; able (it probably disables colorburst, which needs a CRT-
	; specific number of scanlines to take effect...) and also is
	; not readable to restore the original value (although the
	; Display Type at BRAM E1/02D8 could substitute.)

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
#if _TX2
	CLC		; shadow text page2, like FF/A992
	HEX 8B		; PHB
	HEX FB		; XCE		c=1
	HEX C2 30	; REP #$30
	HEX A2 00 08	; LDX #$0800	src
	HEX 9B		; TXY		dst
	HEX A9 FF 03	; LDA #$03FF	len-1
	HEX 54 E0 00	; MVN $00,$E0	src,dst banks
	HEX FB		; XCE		c=0
	HEX AB		; PLB
#endif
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
#if _TXT
	BCS .donet
	LDX TBCOLOR	; save text color
	STX wasText
	LDX #$E4	; aqua on dark green
	STX TBCOLOR	; (to see glitches)
.donet
#endif
	LDA CYAREG
	AND #$7F	; slow
	BCC .donegs
#if _TXT
	LDX wasText	; restore text color
	STX TBCOLOR
#endif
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
#if _TXT
wasText	DS  1
#endif
#endif ; _ZIP
#if _SV0
scan25	equ .
#endif
