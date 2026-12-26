	processor 6502	; (c) arekkusu 2026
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
RDVBL	equ $C019	; e :0x80=active, c:0x80=IRQ, gs:0x80=VBL
VGCINT	equ $C023	; gs:7=IRQ, 6-5=status, 2-1=enable
LANGSEL equ $C02B	; gs:bit4=50Hz
VPOS	equ $C02E	; gs:VPOS hi 8 bits +$100, wraps during VBL at $200
HPOS	equ $C02F	; gs:VPOS lo 1 bit, HPOS $[0, 40..7F]
SCANINT	equ $C032	; gs:bit6-5=clear 1-sec, SCB
CYAREG	equ $C036	; gs:bit7=speed
INTFLG	equ $C046	; gs:bit5=AN3, bit4-3=status, b0=IRQ
INTCLR	equ $C047	; gs:clear 1/4-sec and VBL
SNIFF	equ GFULL
GRAFX	equ $C050
GTEXT	equ $C051
GFULL	equ $C052
PAGE1	equ $C054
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

testPOS SUBROUTINE
; BEAMPOS test, arekkusu 2026
;
; verify NTSC and PAL video counter wrapping
; and alignment with VBL, floating bus, IRQs
;
; NOTE mixed nomenclature; where HPOS is used, it matches TN.IIGS.039:
;     $[0, 40...57 HBL, 58...7F active]
; which also matches the IOU counter description in UTA2:3-11
;
; where "col" nomenclature is used, it instead refers to a
; column of 40-char wide active video, i.e. [0..39]

outs	equ $4000	; verified by BASIC shell
;o: vposhpos 1024 bytes repeated at $4400, $4800, PAL at $5000, $5400, $5800
;   vxxxhpos  254 bytes at $4C00
;   alignment  88 bytes at $4E00

	; init entrypoint
	JMP init

	; test entrypoint
	PHP
	JSR setup

	BIT sysGS
	BPL notGS	; only test VBL vs floating bus

	; six vertical scans
	LDA #$10
	HEX 0C 2B C0	; TSB LANGSEL, PAL
	LDY #$5D	; match HPOS $77 (active)
	LDX #$50
	JSR tryVPOS

	LDY #$69	; match HPOS $42 (HBL, right border)
	LDX #$54
	JSR tryVPOS

	LDY #$7C	; match HPOS $55 (HBL, left border)
	LDX #$58
	JSR tryVPOS

	LDA #$10
	HEX 1C 2B C0	; TRB LANGSEL, NTSC
	LDY #$5D	; match HPOS $77 (active)
	LDX #$40
	JSR tryVPOS

	LDY #$69	; match HPOS $42 (HBL, right border)
	LDX #$44
	JSR tryVPOS

	LDY #$7C	; match HPOS $55 (HBL, left border)
	LDX #$48
	JSR tryVPOS

	; horizontal scan
	JSR tryHPOS

	LDA LANGSEL
	BIT sysHZ
	BPL *+4
	ORA #$10
	STA LANGSEL	; restore sysHZ

	; VBL, floating bus, IRQ alignment
notGS	JSR tryALGN

exit	BIT GTEXT
#if _ZIP
	LDA #1
	JSR setFast	; restore accelerators
#endif
	PLP		; restore IRQs
	RTS

	; read out an aligned column of counters
tryVPOS	STX dest+2
	LDX #0
	STX dest+1
	STY hmatch+2
	JSR goMX00
	HEX A9 80 00	; LDA #$0080	line 0
	HEX C0 66 00	; CPY $66
	BCC wrline
	HEX C0 73 00	; CPY $73
	BCS wrline
	HEX A9 7F 80	; LDA #$807F	line -1
wrline	STA line0+1
	SAMEPAGE waitH,tryHPOS
waitH	LDA VPOS	; 5	wait for HPOS match
	HEX 29 00 7F	; 3	AND #$7F00, HPOS only
hmatch  HEX C9 00 5D	; 3	CMP #$XX00 match-26 cycles
	BNE waitH	; 2  3	=8 min, 14 loop
waitV	LDA VPOS	; 5	wait for line 0
	HEX 29 FF 80	; 3	AND #$80FF, VPOS only
line0	HEX C9 80 00	; 3	CMP #$0080, line 0
	BNE wait51	; 2  3	=13 min, 65 loop
	; we are now on line 0, 21 cycles after HPOS match
	; next LDA will read 25-26 cycles after HPOS match
	;
	; note that by waiting for line 0, we also avoid
	; any weirdness with the VPOS counter resetting
	; during NTSC/PAL switches (which latch on line 256)

	; record counters, 65 cycles apart
	;
	; this loop is written oddly, to avoid
	; using any indexing, because 65816 cycle
	; counts are broken in MAME 0.287 ^_^;
lpcnt	LDA VPOS	; 5
dest	STA $4000	; 5	SMC address, NO INDEXING
	LDA dest+1	; 5
	HEX 29 FF 03	; 3	AND #$03FF
	TAX		; 2
	INX		; 2
	INX		; 2
	LDA dest+1	; 5
	HEX 29 00 FC	; 3	AND #$FC00
	STA dest+1	; 5
	sta dest+1	; 5
	sta dest+1	; 5
	TXA		; 2
	ORA dest+1	; 5
	STA dest+1	; 5
	HEX E0 00 04	; 3	CPX $0400, 512 lines (PAL + wrap)
	BNE lpcnt	; 3	=65
	JSR goEmu
	RTS

wait51	jsr wait48
	bne waitV

tryHPOS	LDA #0
	STA dest2+1
	JSR goMX00
waitV2	LDA VPOS	; wait for arbitrary line 50
	HEX 29 FF 80	; AND #$80FF, VPOS only
	HEX C9 99 00	; CMP #$0099, line 50
	BNE waitV2	;
	SAMEPAGE waitH2,doneH
waitH2	LDA VPOS	; 5	wait for HPOS match
	HEX 29 00 7F	; 3	AND #$7F00, HPOS only
	HEX C9 00 73	; 3	CMP #$7300 match-13 cycles (hpos=0)
	BNE waitH2	; 2  3	=8 min, 14 loop
	; we are now after line 50, 8 cycles after HPOS match
	; .: next LDA will read 12-13 cycles after HPOS match

	; record counters, 66 cycles apart
	;
	; this loop is written oddly, to avoid
	; using any indexing, because 65816 cycle
	; counts are broken in MAME 0.287 ^_^;
lpcnt2	LDA VPOS	; 5
dest2	STA $4C00	; 5	SMC address, NO INDEXING
	LDA dest2+1	; 5
	HEX 1A		; 2	INC
	HEX 1A		; 2	INC
	STA dest2+1	; 5
	jsr wait24	;24
	jsr wait12	;12
	HEX C9 FE 4C	; 3	CMP $4CFE, 127 cycles (wrap)
	BNE lpcnt2	; 3	=66
doneH	JSR goEmu
	RTS

goMX00	CLC
	HEX FB		; XCE
	HEX C2 30	; REP #$30
	RTS

goEmu	SEC
	HEX FB		; XCE
bail	RTS

syncVBL	LDA sysGS
	ORA #$7F	; compare VBL bit7 (//e or IIgs)
	CMP RDVBL	; kudos: Jim Sather, 1984
	BPL .-3		;	wait active
	SAMEPAGE syncVBL,wait51a
waitvbl	CMP RDVBL	; 4	=7 loop: [0..6] jitter
	BMI waitvbl	; 2  3	wait VBL
	bit ZEE		; 3
dejittr	JSR back10	;-10
	CMP RDVBL	; 4	=9-10 =-1 cycle
	nop		; 2
	BPL dejittr	; 3  2

synced	; at this point, A was read exactly 1 cycle before
	; VBL and we are now on the 4th cycle of VBL:
	; HGR line 191, col 43 (really line 192, HBL 3)

	; on the IIgs, we can collect various data to compare:
	; * C019 VBL vs C02F HORIZCNT
	; * C019 VBL vs floating bus
	; with both 8-bit and 16-bit reads, paying attention to
	; the boundary condition where HORIZCNT wraps around:
	;
	;	00/08   02/0A   04/0C   06/0E
	; 4E0x	V,H39   V,H40   36,37   38,39	 8-bit reads
	; 4E0y	V-H39   V-H40   36-37   38-39	16-bit reads
	; 4E1x	0,0   128,128   32,32   40,40	VBL bit7,3
	; 4E2x	VGCINT x64			SCB bit5

	; Hardware C019 VBL appears to be exactly aligned with
	; readback of the video scanner's floating bus.
	; However, C02E HORIZCNT appears to be offset one cycle
	; ahead: given HORIZCNT sequence [00, 40...7F], we might
	; expect 7F when reading (as 8-bit) at the last column
	; of active video, but hardware actually returns 00.

	; (More generally-- the entire MegaII appears to be
	; delayed one cycle relative to the VGC.)

	; The test timing here compensates for this 1-cycle
	; offset, so hardware produces:
	;	00/08   02/0A   04/0C   06/0E
	;	223,255 224,0   36,37   38,39	 8-bit reads
	;	223-255 223-0   36-37   38-39	16-bit reads
	;	0,0   128,128   32,32   40,40	VBL bit7,3
	;	0 x47		32 x5   0 x12	SCB bit5
	;
	; Also note:    ^^^^^ misleading 16-bit behavior!
	; 16-bit reads get the HORIZCNT byte one cycle later
	; than VERTCNT, which makes it appear as if the first
	; HBL cycle [00] occurs on the previous line.  Software
	; looking for an exact 16-bit match needs to avoid this!

	; read 8-bit floating bus
	JSR back10	;-10
	nop		; 2
	LDA GRAFX	; 4	=col 39 @3FF7
	STA $4E07,Y	; 5
	JSR back10	;-10
	LDA GRAFX	; 4	=col 38 @3FF6
	STA $4E06	; 4	/!\ early 1 extra cycle

	; on the //e or //c, we can only compare:
	; * C019 VBL vs floating bus
	;
	; ...and unlike the IIgs, the relative timing
	; of C019 is off by one cycle, so hardware produces:
	;	00/08   02/0A   04/0C   06/0E
	;	n/a     n/a     n/a     37,38	 8-bit reads

	BIT sysGS	; 4
	BPL bail	; 2
	bit ZEE		; 3

	; NOTE one cycle early to compensate HPOS

	; read VPOS/HPOS, relative to VBL
	JSR back19	;-19
	nop		; 2
	LDA HPOS	; 4	=col 39
	STA $4E01,Y	; 5
	JSR back10	;-10
	nop		; 2
	LDA HPOS	; 4	=col 40 (right border)
	STA $4E03,Y	; 5

	JSR back10	;-10
	LDA VPOS	; 4	=col 39
	STA $4E00,Y	; 5
	JSR back10	;-10
	nop		; 2
	LDA VPOS	; 4	=col 40 (right border)
	STA $4E02,Y	; 5

	; re-read right border as 16-bit VPOS/HPOS
	; HPOS should read 1 cycle after VPOS
	CLC		; 2
	HEX FB		; 2	XCE
	HEX C2 20	; 3	REP #$20
	JSR back10	;-10
	nop		; 2
	JSR back10	;-10
	LDA VPOS	; 5	=col 38, 39
	STA $4E08,Y	; 6

	; NOTE because HPOS is read one cycle later,
	; hardware produces "223,0" which shows the previous
	; line, and the first HBL cycle of the next line!

	JSR back10	;-10
	LDA VPOS	; 5	=col 39, 40 (right border)
	STA $4E0A,Y	; 6	/!\ late 1 extra cycle

	; NOTE one cycle late to un-compensate HPOS

	; also read 16-bit floating bus
	; should have a 1-cycle delay between bytes
	stx ZEE		; 3
	JSR back10	;-10
	stx ZEE		; 3
	JSR back10	;-10
	stx ZEE		; 3
	LDA $C04F	; 5	=col 38, 39 @3FF6-F7
	STA $4E0E	; 5

	; re-synchronize via VPOS/HPOS
waitHa	LDA VPOS	; 5	wait for HPOS match
	HEX 29 00 7F	; 3	AND #$7F00, HPOS only
	HEX C9 00 64	; 3	CMP #$6400 match-25 cycles (hpos=36)
	BNE waitHa	; 2  3	=8 min, 14 loop
waitVa	LDA VPOS	; 5	wait for line 191
	HEX 29 FF 80	; 3	AND #$80FF, VPOS only
	HEX C9 DF 80	; 3	CMP #$80DF, line 191
	BNE wait51a	; 2  3	=13 min, 65 loop

	; NOTE one cycle late to compensate HPOS

	; we are now on line  191, 21 cycles after HPOS match
	; .: next LDA will read 25-26 cycles after HPOS match

	; now we can collect more data to compare:
	; C02F HORIZCNT vs floating bus (8-bit and 16-bit)
	; C02F HORIZCNT vs C019 VBL
	; C02F HORIZCNT vs C023 SCB

	; read 16-bit floating bus
	LDA $C04F	; 5	=col 36, 37 @3FF4-F5
	STA $4E0C	; 5

	; read 8-bit floating bus
	JSR goEmu	;16
	JSR back10	;-10
	stx ZEE		; 3
	JSR back10	;-10
	nop		; 2
	JSR back10	;-10
	LDA GRAFX	; 4	=col 37 @3FF5
	STA $4E05,Y	; 5
	JSR back10	;-10
	LDA GRAFX	; 4	=col 36 @3FF4
	STA $4E04,Y	; 5

	JMP tryVBL	; 3	(page alignment)

wait51a	jsr wait48
	bne waitVa

	; slew back exactly one frame-10/14/19 cycles
back10	nop		; 2
	nop		; 2
back14	ldx ZEE		; 3	(can't use A or BIT)
	nop		; 2
	SAMEPAGE back19,backend
back19	ldx sysHZ	; 4	(can't use A or BIT)
	bmi isPAL	; 2  3
	ldx #69		; 2	NTSC vblank
	bpl lpV1	; 3
isPAL	ldx #69+50	;    2	PAL vblank
	nop		;    2
lpV1	jsr wait60	;60
	dex		; 2
	bne lpV1	; 3  2	=65 *NTSC/PAL
	ldx #192	; 2
lpV2	jsr wait60	;60
	dex		; 2
	bne lpV2	; 3  2	=65
backend	jsr wait12	;12
	php		; 3
	plp		; 4
	nop		; 2
	nop		; 2
	rts		; 6	=16965 +46 =17011 (-19 cycles)

tryALGN	LDX #47		; identify HGR line 191 + UNUSED8
lphgr	TXA
	STA $3FD0,X
	DEX
	BPL lphgr
	LDY #0		; for extra STA cycle
	BIT sysGS
	BPL chk2c
	JSR clrSCB	; SHR setup
not2c	JMP syncVBL
chk2c	LDA sysID+1
	BNE not2c

	; //c-only VBLIRQ (polling, no handler)
	SAMEPAGE syncIRQ,doneIRQ
syncIRQ STA IOUEN	;	reset VBLINT (and paddles)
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
doneIRQ	STA VBLDIS	; 4	stop IRQ
	STA IOUDIS	; 4	reset VBLINT (and paddles)
	jsr back14	;-14
	bit ZEE		; 3	align with syncVBL
	JMP synced	; 3	+4 after BIT RDVBL

	; read VBL, relative to HPOS/VPOS
	SAMEPAGE tryVBL,doneSCB
tryVBL	JSR back10	;-10
	stx ZEE		; 3
	LDA RDVBL	; 4	=col 41 (high bit should be set)
	STA $4E13,Y	; 5
	JSR back10	;-10
	LDA RDVBL	; 4	=col 40 (high bit should be set)
	STA $4E12,Y	; 5
	JSR back10	;-10
	LDA RDVBL	; 4	=col 39 (high bit should be clear)
	STA $4E11,Y	; 5
	JSR back10	;-10
	LDA RDVBL	; 4	=col 38 (high bit should be clear)
	STA $4E10,Y	; 5

	; read MegaII VBLIRQ, relative to HPOS/VPOS
	JSR back10	;-10
	STY INTCLR	; 4
	LDA INTFLG	; 4	=col 41 (bit 3 should be set)
	JSR back10	;-10
	STY INTCLR	; 4
	LDX INTFLG	; 4	=col 39 (bit 3 should be clear)
	STA $4E17	; 4
	STX $4E15	; 4
	JSR back10	;-10
	inc ZEE		; 5
	JSR back10	;-10
	STY INTCLR	; 4
	LDA INTFLG	; 4	=col 40 (bit 3 should be set)
	JSR back10	;-10
	STY INTCLR	; 4
	LDX INTFLG	; 4	=col 38 (bit 3 should be clear)
	STA $4E16	; 4
	STX $4E14	; 4

	; read VGC SCBIRQ, relative to HPOS/VPOS
	;
	; recall that the MegaII and VGC swap control of the bus
	; during HBL: the MegaII does "RAM refresh" for the first
	; 5 cycles, followed by the VGC latching SCB/palettes.
	; .: the SCB IRQ bit for the current line can not be known
	; any earlier than HPOS=5.
	;
	; hardware appears to actually fire SCB IRQs around HPOS=8;
	; we capture a wider range of cycle offsets here to verify.
	; (> 1 sec real time to run this loop)

	LDA #$80	; 2	bit7=SHR
	HEX 0C 29 C0	; 6	TSB NEWVIDEO (allow SCB)
	LDY #63		; 2	=col 56
	jsr wait12	;12
	inc ZEE		; 5
	nop		; 2	=col 75, align first LDA @ col=64

	; NOTE still one cycle early to compensate HPOS

lpscb	JSR back19	;-19
	HEX 9C 32 C0	; 4	STZ SCANINT
	LDA VGCINT	; 4	=col [64..1] (bit 5 should flip @ 11)
	STA $4E20,Y	; 5
	DEY		; 2
	BPL lpscb	; 3	=-1 loop

doneSCB	LDA #$80
	HEX 1C 29 C0	; TRB NEWVIDEO
	ASL		; clear IRQ
	HEX 8F C0 9D E1	; STAL scanline 192 SCB
	HEX 9C 32 C0	; STZ SCANINT
	RTS


; 1 MHz cycle-exact (low latency) sync via HGR vaporlock
; (this method is invisible in UNUSED8 and auto-detects 50/60 Hz...)
; (...but can not work on the IIgs because UNUSED8 is never scanned)
	SAMEPAGE syncVPR,wrHZ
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
	RTS		; 6	(no align, Hz detection only)

wait60  jsr wait48
	rts
wait48	jsr wait24
wait24	jsr wait12
wait12	rts

clrSCB	LDA #$40	; linearize SHR
	HEX 0C 29 C0	; TSB NEWVIDEO
	LDA #0		; no IRQ
	LDX #$C8
inscb	HEX 9F FF 9C E1	; STAL,X SCBs
	DEX
	BNE inscb
	LDA #$40	; bit6=IRQ, delinearize
	HEX 8F C0 9D E1	; STAL scanline 192 SCB
	HEX 1C 29 C0	; TRB NEWVIDEO
	RTS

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
	RTS		; 6

setup	SEI		; cycle-counting, no IRQs
#if _ZIP
	LDA #0
	JSR setFast	; disable accelerators
#endif
	BIT PAGE1
	BIT GFULL
	BIT HIRES
	BIT GRAFX	; floating bus readback
setend	RTS

init	JSR getSys
	BIT sysGS
	BMI setend	; sysHz is dynamic
	JSR initVPR	; init vaporlock
	PHP
	JSR setup
	JSR syncVPR	; sync once to detect NTSC/PAL
	JMP exit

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
