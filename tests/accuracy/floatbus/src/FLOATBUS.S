	processor 6502	; vaporlock test harness
	seg program	; (c) arekkusu 2026
	org $0C00	; written in 8bitworkshop/dasm

	MAC SAMEPAGE
	IF >{1} != >{2}
	ERR
	ENDIF
	ENDM

_SYS	equ 1		; sys id
_ZIP	equ 1		; toggle speed

ZEE	equ $EE		; ZP unused
KEYBD	equ $C000
COL40	equ $C00C	; e :w
COL80	equ $C00D	; e :w
TXTCHAR	equ $C00E	; e :w norm text
ALTCHAR	equ $C00F	; e :w mousetext
TBCOLOR equ $C022	; gs:7-4:text, 3-0:background
LANGSEL equ $C02B	; gs:bit4=50Hz
VPOS	equ $C02E	; gs:VPOS hi 8 bits +$100, wraps during VBL at $200
HPOS	equ $C02F	; gs:VPOS lo 1 bit, HPOS $[0, 40..7F]
CYAREG	equ $C036	; gs:bit7=speed
GRAFX	equ $C050
GTEXT	equ $C051
GFULL	equ $C052
GMIXD	equ $C053
PAGE1	equ $C054
PAGE2	equ $C055
LORES	equ $C056
HIRES	equ $C057
SNIFF	equ ZIPLOCK	; AN1 off, floating bus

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


; FLOATBUS test, arekkusu 2026
;
; capture entire NTSC/PAL video scanout via floating bus reads
;
; operational overview (repeated for various video modes):
; 1) BASIC shell loads (compressed) graphic data
; 2) decompress graphics to displayable address
; 3) modify graphics (to indicate page1/2, Hz...)
; 4) cycle-exact sync (vaporlock or VBL)
; 5) snapshop entire video scanout via floating bus reads
; 6) spot-check snapshot for bug-prone areas
; 7) compress snapshot
; 8) BASIC shell saves to disk, for visual inspection
;
; memory map is very tight to fit in 64k:
;     300- 3C0: free	args, tmp  (could move sysID here)
;     400- 800: TXT1	snap input (and BASIC shell status)
;     800- C00: TXT2	snap input (and preserve TXT1)
;     C00-1200: free	C00-1400 ASM, 1400-2000 BASIC
;    2000-4000: HGR1	snap input (and split output)
;    4000-6000: HGR2	snap input (snap output, needs 5000)
;    6000-9600: free	-9000 snap output
;    9600-BF00: BASIC	HIMEM shrinks 9600-9200
;    BF00-FFFF: PRODOS

args	equ $0300
;i: 0=test phase, 1=video mode
;o: 2=spotcheck failure (0=pass)

	; init entrypoint
	JMP init

	; test entrypoint
	JMP test

	; The basic idea of this snapshot is:
	;   LDA SNIFF (unconnected I/O location)
	;   STA DST++ (resulting framebuffer)
	; this is repeated every 65 cycles, so that one byte is
	; captured each scanline.  After a frame's worth of scanlines,
	; one extra cycle is delayed, and the next column of bytes is
	; captured.  Repeat 65 columns to capture the entire framebuffer
	; (65x265 NTSC, or 65x312 PAL.)  At 1 MHz, the whole process takes
	; about one second.
	;
	; On top of that, this implementation adds a few complications:
	; * If DST is advanced by 65 bytes each scanline, then the
	;   resulting framebuffer will be in normal row-major order.  But,
	;   when compression is considered, it ends up better to save the
	;   framebuffer in column-major order, so DST is simply incremented
	;   one byte at a time, which necessitates another scanline counter
	;   for the column reset.  This 9-bit counter is kept in X/Y.
	; * The capture is up to 20280 bytes, which just barely fits
	;   after HGR1 at $4000 up to ProDOS at $9600.  But we also need
	;   to capture HGR2, so in that case we start at $2000, and skip
	;   over HGR2 from $4000 to $6000.  The two parts of the capture
	;   are rejoined afterwards, prior to spotcheck and compression.
	; * The invoking LDA itself is self-modified code, to verify
	;   the values left on the bus during MegaII cycles depend on the
	;   instruction operands.
	; All of this squeezes into 65 cycles, with invariant timing.

	; note that the SMC address here also avoids
	; using any indexing, because 65816 cycle
	; counts are broken in MAME 0.287 ^_^;
synced SUBROUTINE	; vapor snapshot of active video + HBL/VBL
#if 1 ; column-major order
	BIT sysGS	; 4	SHR_DP setup
	BMI setupDP	; 2  3
	jsr wait19	;19
	BPL SMCendR	; 3	=28-3

setupDP	; we could efficiently TCD with 8-bit registers...
	; LDA #$C0	;    2	SMC to I/O direct page for 3-cycle read
	; HEX 0B EB	;    7	PHD XBA
	; LDA #$00	;    2
	; HEX 5B	;    2	TCD =20
	; ...however, XBA timing is broken < MAME 0.287 ^_^;
	; .: use slower 16-bit transition instead:
	CLC		;    2
	HEX 0B FB	;    6	PHD XCE
	HEX C2 20	;    3	REP #$20
SMCDP	HEX A9 00 00	;    3  LDA #$C000, I/O direct page for 3-cycle read
	HEX 5B FB	;    4	TCD XCE	=25
	; end preamble, no ZP writes until cleanup

collp	lda $8		;    3  (ZP and C000 safe)
SMCendR	LDX #5		;    2	NTSC 255+6
	LDY #1		;    2
SMClp	nop		; 2	SMC timing pad
	; IIgs direct page SMC changes to: LDA 08, LDA 5A
	LDA SNIFF	; 4	read floating bus
dest	STA $4050	; 4	SMC address, NO INDEXING
	INC dest+1	; 6	next 16-bit address
	BNE notdstH	; 2  3	no high byte rollover
	INC dest+2	; 6	rollover
	LDA dest+2	; 4	=28
	CMP #$40	; 2	check for HGR2
	BEQ skphgr2	; 2  3
SMCendH	CMP #$82	; 2	=34
	BCC .next	; 2  3	>= $4000 + 65 * 262?
	LDA dest+1	; 4
SMCendL	CMP #$D6	; 2
	BCS cleanup	; 2  3	+10
nextY	nop		; 2	=46
	nop		; 2
	TYA		; 2	9-bit scanline counter in X_Y
	CPX #1		; 2
	DEX		; 2
	SBC #0		; 2	+12
	BMI collp	; 2  3	+10 =66 X+1
	TAY		; 2
	nop		; 2
	BPL SMClp	; 3	+9  =65 Y=1
.next	nop		;    2
	nop		;    2
	BCC nextY	;    3	+10
skphgr2	LDA #$60	; 2	skip over HGR2
	STA dest+2	; 4
	nop		; 2	=41
	BNE nextY	; 3	skip END check
notdstH	LDA dest+2	;    4	check for END
	nop		;    2
	nop		;    2
	nop		;    2	=29
	BNE SMCendH	;    3
#else ; old row-major order
.lp	LDA SNIFF	; 4 read floating bus
dest	STA $4040	; 4 SMC address, NO INDEXING
	LDA dest+1	; 4 16-bit add next scanline
	CLC		; 2
	ADC #65		; 2
	STA dest+1	; 4
	LDA dest+2	; 4
	ADC #0		; 2
	STA dest+2	; 4
SMCendH	CMP #$82	; 2	=32 cycles
	BCC .nextY	; 2  3	>= $4000 + 65 * 262?
.cmpL	LDA dest+1	; 4
SMCendL	CMP #$86	; 2
	BCS .nextX	; 2  3
	jsr wait12	;12
	inc ZEE		; 5
	lda ZEE		; 3
	BCC .lp		; 3	=65 cycles (Y+=1)
.nextX	LDA #$40	;    2	reset to $40XX
	STA dest+2	;    4
	DEX		;    2
	BMI cleanup	;    2
	TXA		;    2
	STA dest+1	;    4
	nop		;    2
	BPL .lp		;    3	=64 cycles (X-=1)
.nextY	dec ZEE		;    5
	jsr wait22	;   22
	BCC .lp		;    3	=65 cycles (Y+=1)
#endif

	; init conventions:
	; * syncBeam depends on sysGS, so must getSys.
	; * syncBeam depends on SEI, so must PHP/PLP.
	; * syncBeam depends on sysHZ, which is dynamic
	;   on IIgs, and will be auto-detected during
	;   syncVPR on !IIgs.  But to allow test setups
	;   to query sysHZ, and when using VBL on IIe,
	;   must detect sysHZ, which requires initVPR.
init	JSR clrHGR1	; all black
	JSR getSys
	BIT sysGS
	BMI initEnd
	PHP
	JSR syncBeam	; sync once to detect NTSC/PAL
exit
#if _ZIP
	LDA #1
	JSR setFast	; restore accelerators
#endif
	PLP		; restore IRQs
initEnd	BIT GRAFX	; restore mode for test status text
	BIT GMIXD
	BIT PAGE1
	LDA sysID
	CMP #$06
	BNE alldone
	STA COL40	; e state
	STA TXTCHAR
	BIT sysGS
	BPL alldone
	LDA #$80	; gs state
	HEX 1C 29 C0	; TRB NEWVIDEO
alldone	RTS

cleanup	BIT sysGS	; SHR_DP cleanup
	BPL .+3
	HEX 2B		; PLD
	JSR movSnap	; restore TXT1 & contiguous snap
	JMP exit


	SAMEPAGE setEnd,doneEnd
setEnd	BIT sysHZ	; 4	end: NTSC=82C6 PAL=8F78
	BPL do60	; 2  3
	LDX #$8F	; 2
	STX SMCendH+1	; 4
	LDX #$88	; 2
	STX SMCendL+1	; 4
	LDX #55		; 2
	STX SMCendR+1	; 4
	BNE doneEnd	; 3	=23
do60	LDX #$82	;    2
	STX SMCendH+1	;    4
	LDX #$D6	;    2
	STX SMCendL+1	;    4
	LDX #5		;    2
	STX SMCendR+1	;    4
	NOP		;    2	=23
doneEnd JMP SMCini	; 3

; video modes: sparse combination coverage to fit in 140k
	; 1.HGR		2000
	; 2.HGR2	4000
	; 3.HGR.MIX	2000/400	Hz
	; 4.HGR2.MIX	4000/800
	; 5.GR		400 (][+ 1400)
	; 6.GR2		800 (][+ 1800)	Hz
	; 7.GR.MIX	=5 (col80 nop)
	; 8.TXT		=5 (altch nop)
	; 9.TXT2	=6 (col80 nop)
	; A.SHR		E1/2000
	; B.SHR.DP	E1/2000		Hz
	;   1  2  3  4  5  6  7  8  9  A  B
mdSMC0	HEX 50 50 50 50 50 50 50 51 51 51 50	; GRAFX/GTEXT
mdSMC1	HEX 52 52 53 53 52 52 53 52 52 53 53	; GFULL/GMIXD
mdSMC2	HEX 54 55 54 55 54 55 54 54 55 54 55	; PAGE1/PAGE2
mdSMC3	HEX 57 57 57 57 56 56 56 57 57 57 56	; LORES/HIRES
mdinit	HEX 0C 0C 0C 0C 0C 0C 0D 0F 0D 29 29	; COL80/ALTCH/SHR


;>>>----Vaporlock------------------------>>>

syncBeam SUBROUTINE
	SEI		; cycle-counting, no IRQs
#if _ZIP
	LDA #0
	JSR setFast	; disable accelerators
#endif
	LDA sysGS
	BPL syncVPR-3	; initVPR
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
waitVb	CPY VPOS	; 4	wait for line in 65-cycle increments
			;   -1	HPOS runs 1 cycle ahead of VBL
	BEQ phase	; 2  3	now at HPOS$6E on line 256
	jsr wait34	;34
	jsr wait22	;22
	bne waitVb	; 3	=65

	JSR initVPR	; re-init for each snap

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
	JMP setEnd	;33
SMCini	BIT SNIFF	; 4	SMC mode toggles
	BIT SNIFF	; 4
	BIT SNIFF	; 4
	BIT SNIFF	; 4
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
	BIT HIRES
	BIT PAGE1
	BIT GRAFX
wait59	BIT GFULL	; 4  cycle-counted but no branches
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
wait20	jmp wait17	; 3
wait19	nop		; 2
wait17	nop		; 2
wait15	jmp wait12	; 3

;<<<----Vaporlock------------------------<<<


	; one downside of saving snapshots in column-major
	; order is that rowbytes isn't constant; we need
	; to calculate base+x*[262, 312]+y.  Here we store
	; two arrays of precalculated spotcheck offsets,
	; for carefully chosen locations of unique values...
spots60 DC.w $4050+63*262+11	; #1 PAGE1/2 graphics
	DC.w $4050+64*262+168	; #2 PAGE1/2 mixed
	DC.w $4050+33*262+256	; #3 SE-of-UNUSED8, VBL wrap
	DC.w $4050+ 2*262+64	; #4 top/bot MG2    HBL off-by-one
	DC.w $4050+25*262+196	; #5 SHR SW corner, VBL VGC
	DC.w $4050+24*262+192	; #6 SW-of-active,  HBL off-by-one
	DC.w $4050+16*262+98	; #7 SHR palette
	DC.w $4050+17*262+97	; #8 SHR SCB
	; (x-macros are broken in DASM .: copy-paste)
spots50	DC.w $4050+63*312+11
	DC.w $4050+64*312+168
	DC.w $4050+33*312+256
	DC.w $4050+ 2*312+64
	DC.w $4050+25*312+196
	DC.w $4050+24*312+192
	DC.w $4050+16*312+98
	DC.w $4050+17*312+97

	; ...and an array of precalculated expectations
	;   1  2  3  4  5  6  7  8  9  A  B
expct1	HEX 3E 00 3E 00 DF 00 DF A0 A0 FF FF	; #1
expct2	HEX 60 60 00 FF A1 A1 00 00 FF DD DD	; #2
	;#3 0A 0A BC BC BC... 60Hz (C0...5A IIgs)
	;#3 03 03 03 03 A1... 50Hz (C0...5A IIgs)
	;#4 7F 7F 7F 7F AD... MG2 IIgs, HBL ][+
	;#5 00 00 00 00 00... VGC IIgs 0F 0F
	;#6 18 18 18 18 DC... VGC IIgs, HBL ][+
expct7	HEX 0F FF 00 0F ;     VGC IIgs pal col   #7
expct8	HEX 80 08 08 80 ;     VGC IIgs SCB col   #8

spot	INX
	STY ZEE-1
	BIT sysHZ	; double indirection to spot X
	BMI .+8
	LDY <#(spots60-2)
	LDA >#(spots60-2)
	BNE .+6
	LDY <#(spots50-2)
	LDA >#(spots50-2)
	STY $FA		; unused ZP
	STA $FB
	TXA
	ASL
	TAY
	LDA ($FA),Y	; spot X address
	STA ZEE
	INY
	LDA ($FA),Y
	STA ZEE+1
	LDY #0
	LDA (ZEE),Y	; Y is looped for tests 7-8
	LDY ZEE-1
	STA ZEE-1
	RTS

setup	PHP
	LDA mdSMC0-1,Y
	STA SMCini+1
	LDA mdSMC1-1,Y
	STA SMCini+4
	LDA mdSMC2-1,Y
	STA SMCini+7
	LDA mdSMC3-1,Y
	STA SMCini+10

	LDA sysID
	CMP #$06
	BNE endup	; skip <//e
	LDA mdinit-1,Y
	TAX
	CPX #$29
	BNE setalt	; skip !IIgs
	BIT sysGS
	BPL endup

	CPY #11
	BCC setSHR
	LDA #$C0
	STA SMCDP+2	; one-way SMC to I/O direct page
	LDA #$A5	; LDA DP
	STA SMClp
	STA SMClp+2	; this read via direct page is visible
	LDA #$08	; in the resulting snapshot, during HBL/VBL:
	STA SMClp+1	; the MegaII doesn't put anything on the bus
	LDA #$5A	; during PH1, so this 5A byte is left there.
	STA SMClp+3

setSHR	LDA $C029
	ORA #$80	; toggle SHR
setalt	STA $C000,X	; toggle COL80/ALTCH
endup	JSR txtPrep
	BIT sysGS
	BPL .+5
	JSR SHDTXT2	; shadow TXT page2 to $E0
	JSR syncBeam
	JMP synced

test0	JMP sanity

test	LDY args+1	; mode 0=sanity, mode 1..B=video
	BEQ test0
	LDA args	; 128=unpk, 0=snap, 64=test, 1=pack
	BEQ setup
	BPL .+5
	JMP unpk
	ASL
	BMI .+5
	JMP pack
	LDX #0		; unique spotcheck index
	STX args+2	; initially success

	JSR spot
	CMP expct1-1,Y
	BNE fail	; #1

	JSR spot
	CMP expct2-1,Y
	BNE fail	; #2

	JSR spot
	BIT sysHZ	; VBL wrap depends on Hz
	BMI VBL50
	LDA #$0A
	CPY #3
	BCC VBLchk
	LDA #$BC
	BNE VBLchk
VBL50	LDA #$03
	CPY #5
	BCC VBLchk
	LDA #$A1
VBLchk	JSR MG2gs	; VBL depends on GS
	CMP ZEE-1
	BNE fail	; #3

	JSR spot
	JSR HBL2p
	BCC HBL2e
	LDA mdSMC2-1,Y
	LSR		; 411, because HBL 0 repeats twice
	LDA $1411	; TXT1+1000, BASIC
	BCC HBLchk
	LDA $1811	; TXT2+1000, BASIC
	BCS HBLchk

fail	STX args+2	; indicate spot #
	LDA ZEE-1
	STA args+3	; and actual
	RTS

HBL2e	LDA #$7F
	CPY #5
	BCC HBLchk
	LDA #$AD
HBLchk	JSR MG2gs	; HBL depends on GS
	CMP ZEE-1
	BNE fail	; #4

	JSR spot
	LDA #0
	BIT sysGS
	BPL SHRchk
	CPY #$A		; VGC cycles, can't test
	BCC testCRN
	LDA #$0F	; SHR corner
SHRchk	CMP ZEE-1
	BNE fail	; #5

testCRN	JSR spot
	BIT sysGS	; VGC cycles, can't test
	BMI testPAL
	JSR HBL2p
	BCC HBL2e2
	LDA mdSMC2-1,Y
	LSR		; 477, last byte of HBL
	LDA $1477	; TXT1+1000, BASIC
	BCC HBLchk2
	LDA $1877	; TXT2+1000, BASIC
	BCS HBLchk2
HBL2e2	LDA #$18	; HGR corner
	CPY #5
	BCC HBLchk2
	LDA #$DC	; TXT corner
HBLchk2	CMP ZEE-1
	BNE fail	; #6

testPAL	CPY #$A		; SHR only
	BCC endtest
	JSR spot
	LDY #3
testlp7	LDA (ZEE),Y
	CMP expct7,Y
	BNE fail	; #7
	DEY
	BPL testlp7

	JSR spot
	LDY #3
testlp8	LDA (ZEE),Y
	CMP expct8,Y
	BNE fail	; #8
	DEY
	BPL testlp8

endtest	RTS

HBL2p	LDA sysID
	CMP #$07	; HBL depends on ][+...
	BCC .+4
	CPY #5		; ...in text modes
	RTS		; c=1 +1000

MG2gs	BIT sysGS	; MegaII refresh cycles
	BPL MG2not
	LDA #$C0	; softswitch
	CPY #$B
	BCC MG2not
	LDA #$5A	; direct page
MG2not	RTS

	; prepare text page 1/2
txtPrep	LDY args+1
	BIT sysHZ
	BPL txtPage
	LDA #$B5	; '5'
	STA $B61	; row 22 col 17, "#0 HZ"

	CPY #4		; HGR pages
	BCS txtPage
	LDA #$3F	; '5'
	STA $2361	; row 176 col 17
	STA $4361
	LDA #$03
	STA $2761	; row 177 col 17
	STA $4761
	LDA #$1F
	STA $2B61	; row 178 col 17
	STA $4B61
	LDA #$30
	STA $2F61	; row 179 col 17
	STA $4F61
	STA $3361	; row 180 col 17
	STA $5361

txtPage	LDX #$40	; start snap at $4050
	LDA mdSMC2-1,Y
	CMP #$55	; nop page1
	BNE txtHide
	LDA #$DF	; "1" 0010 0110 -> '2' 0110 0001
	STA $825	; row  0 col 37
	STA $8A7	; row  1 col 39
	LDA #$FF
	STA $A75	; row 20 col 37
	STA $AF7	; row 21 col 39
	LDA #$00
	STA $8A5	; row  1 col 37
	STA $8A6	; row  1 col 38
	STA $AF5	; row 21 col 37
	STA $AF6	; row 21 col 38

	STA $48A6	; HGR2 balls
	STA $4CA6
	STA $50A6
	STA $54A6
	STA $58A6
	STA $5CA6

	LDX #$27
	JSR drwBall
	LDX #$A7
	JSR drwBall
	LDX #$20	; start snap at $2050

txtHide	TXA
	STA dest+2	; snapshot starting address
	LDA #$50
	STA dest+1
	LDA mdSMC0-1,Y
	CMP #$51	; hide GR during TXT mode
	BNE nxtHide
	LDX #9
lpHideG LDA #$AD	; '-'
	STA $81D,X	; row  0 col 29
	LDA #$A0	; ' '
	STA $89D,X	; row  1 col 29
	STA $91D,X	; row  2 col 29
	STA $99D,X	; row  3 col 29
	DEX
	BPL lpHideG
	LDA #$DC	; '\'
	STA $827	; row  0 col 39
	LDA #$A1	; '!'
	STA $8A7	; row  1 col 39
	STA $927	; row  2 col 39
	STA $9A7	; row  3 col 39
	BMI txtSwap+3

nxtHide	LDA mdSMC1-1,Y
	CMP #$52	; hide TXT during FULL mode
	BNE txtSwap+3
	LDX #13
lpHideT LDA #$A0	; ' '
	STA $A69,X	; row 20 col 25
	STA $AE9,X	; row 21 col 25
	STA $B69,X	; row 22 col 25
	LDA #$DF	; '_'
	STA $BE9,X	; row 23 col 25
	DEX
	BPL lpHideT
	LDA #$A1	; '!'
	STA $A77	; row 20 col 39
	STA $AF7	; row 21 col 39
	STA $B77	; row 22 col 39
	LDA #$AF	; '/'
	STA $BF7	; row 23 col 39

	; swap text page 1/2
txtSwap	LDY args+1
	LDA mdSMC2-1,Y
	CMP #$55	; nop page2
	BEQ endSwap

	LDA #$04	; TXT1 <-> TXT2
	STA $07
	LDA #$08
doSwap	STA $09
	STA ZEE
	LDA #0		; whole pages, no page-crossing
	STA $06
	STA $08
lpSwapY LDY #$00	; include screen holes
lpSwapX	LDA ($06),Y
	TAX
	LDA ($08),Y
	STA ($06),Y
	TXA
	STA ($08),Y
	INY
	BNE lpSwapX

	INC $07
	INC $09
	LDA ZEE
	CMP $07		; swap whole pages
	BNE lpSwapY

endSwap	RTS

movSnap JSR txtSwap	; restore BASIC shell status

	LDY args+1
	CPY #9
	BNE notE1
	LDA #$97	; STAL [DP],Y
	STA SMCdst1	; one-way SMC to SHR E1
	STA SMCdst2

notE1	LDA mdSMC2-1,Y
	CMP #$55	; nop page2
	BNE noSwap
	LDA #$20	; HGR1 <-> HGR2 to rejoin split snap
	STA $07		; (2000...204F: EXTRA IGNORED?)
	LDA #$40
	JSR doSwap

noSwap	LDA #$50	; set up SRC/END/DST pack args
	STA SRC		; for next step called from BASIC
	LDA #$40
	STA SRC+1
	LDA SMCendL+1
	STA END
	LDA SMCendH+1
	STA END+1
	LDA #$20
	STA DST
	STA DST+1
	RTS

drwBall	LDA #$7C
	STA $5800,X
	STA $4C80,X

	LDA #$7E
	STA $5C00,X
	STA $4880,X

	LDA #$7F
	STA $4080,X
	STA $4480,X
	RTS

sanity	LDA #$FF	; all white
	LDX #$40	; page2
	STX ZEE-1
	LDX #$5F
	JSR clrHGR
	BIT HIRES	; floatbus setup
	BIT GFULL

	PHP		; no IRQs
	SEI
	LDA #$C0	; I/O page
	STA fltRd+2
	LDY #5
lpprob	BIT PAGE1
	LDX probes,Y
	JSR readFB
	BNE endsan	; fail not 00
	BIT PAGE2
	JSR readFB
	CMP #$FF
	BNE endsan	; fail not FF
	DEY
	BPL lpprob
endsan	STY args+2	; -1 success, else failing test index
	PLP		; restore IRQs
	JMP initEnd

	; sparse sanity checks:
	; these should be entirely floating on all Apples
	; see also SWITCHES test, and empty "Your Card" slots
probes	HEX 58 57 50 4F 47 30
	; (contrary to UTA2e 5-40, C07x is not floating on the //c)
	; (C08x is also not safe; at least one ][+ lang card doesn't float)
	; (CFFF is also not safe; not floating on the //c and card-specific elsewhere)

clrHGR1	LDA #$00	; all black
	LDX #$20	; page1
	STX ZEE-1
	LDX #$3F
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

readFB	BIT sysGS
	BPL fltRd	; !IIgs read any time
	SEC
	SAMEPAGE waitV,fltRd
waitV	LDA VPOS	; IIgs wait for active video
	SBC #$80	; > $100, > 1 after  VBL
	CMP #$5C	; < $1BC, > 4 before VBL
	BCS waitV
	SEC
waitH	LDA HPOS	; IIgs wait for active video
	ASL
	SBC #$AC	; > $56, > 1 after  HBL @ 16  MHz
	CMP #$28	; < $6A, >12 before HBL @ 0.5 MHz
	BCS waitH
fltRd	LDA $C000,X	; read floating bus
	RTS


;>>>----PackBits RLE--------------------->>>

; PackBits variant, where:
; [00..7F] indicates [1..128] literal bytes
; [80..FF] indicates [3..130] repeated byte
;
; This was handcoded specifically for vapor snapshots;
; there is NO HANDLING of the general case where the
; input data might be uncompressable.
;
; NOTE: for the last-page SMC optimization here to work,
; the SRC data must be allocated such that END is > 130
; bytes into the last page.  Otherwise, the compressor
; may read past END and corrupt the final output bytes.

; ZP unused bytes (and ZEE)
SRC	equ $06		; 16-bit source
DST	equ $EB		; 16-bit destination
END	equ $08		; 16-bit source+size
MAXDUPS	equ $ED		; 8-bit limit <= 129
MAXLITS	equ $EF		; 8-bit limit <= 127

;	PackBits RLE from [SRC..END] to DST
;	(DST may overrun SRC, after a small buffer)
;	fast-path keeps A=SYMB, X=DUPS, Y=HEAD
pack	LDA DST		; backup DST for final size
	STA SMCsubL+1
	LDA DST+1
	STA SMCsubH+1
	LDA #$B0	; BCS
	STA SMCpg	; init self-modifying branch
	LDA #_srcpg-SMCpg-2
	STA SMCpg+1

	LDA #129	; constant until final page
	STA MAXDUPS
	LDA #127
	STA MAXLITS
	LDY #0		; HEAD=0

start	LDX #0		; DUPS=0
getsymb	LDA (SRC),Y	; SYMB
scanlp	INY		; HEAD++
	CMP (SRC),Y	; dupe?
	BNE gotlit

	INX		; DUPS++
	CPX #2		; valid dupes?
	BEQ dumplit	; c=1
	CPX MAXDUPS	; emit overflow dupes,
	BNE scanlp	; or keep accumulating
	JSR emitDup	; A=SYMB, X=MAX_DUPS
	BCC start	; restart SYMB, DUPS=0
;	HEX 00 E3

gotlit	CPX #2		; emit any valid dupes
	BCC newlit
	JSR emitDup	; A=SYMB, X=DUPS
	BCC start	; rebased HEAD=0

newlit	CPY MAXLITS
	BCC start	; restart SYMB, DUPS=0
	BEQ start
	LDA MAXLITS	; emit overflow literals
	JSR emitLit	; A=MAX_LITS
	BCC start	; rebased HEAD-=(X+1)
;	HEX 00 E4

dumplit	TYA
	SBC #3		; LITS
	BMI getsymb	; emit any pending literals
	JSR emitLit	; A=LITS
	LDX #2		; restore DUPS
	BCC getsymb	; rebased HEAD-=(LITS+1)
;	HEX 00 E5

;	[1..128]-byte memcpy from SRC to DST
;	A=LITS, must have been limited such that SRC+A < END
;	X      -> clobbered
;	Y=HEAD -> rebased -= (LITS+1)
emitLit	STY ZEE		; spill
	TAX		; backup
	LDY #0
	STA (DST),Y	; emit count [0..127]
	INC DST
	BEQ dsthi	; DST++

cplits	TAY
lp	LDA (SRC),Y
	STA (DST),Y
	DEY		; copy LITS+1 bytes
	BPL lp

	LDA ZEE		; reverse subtract (can't EOR)
	STX ZEE
	CLC
	SBC ZEE		; HEAD -= LITS+1, c=1
	TAY

	TXA
	BCS rebase	; common with emit_dup
;	HEX 00 E0

dsthi	INC DST+1	; uncommon case,
	BNE cplits	; save 251 cycles per DST page
;	HEX 00 E1

;	[3..130]-byte repeat of one SRC byte
;	A=SYMB -> clobbered
;	X=DUPS, must have been limited such that SRC+X < END
;	Y=HEAD -> rebased to 0
emitDup	LDY #1
	STA (DST),Y	; emit sym
	DEY

	TXA
	CLC
	ADC #126	; 0x[80..FF], c=0
	STA (DST),Y	; emit count [2..129]

	; Y unused after this point, return HEAD=0 to caller
	LDA #2

rebase	ADC DST		; one DEY and one 16-bit add is
	STA DST		; cheaper than two 16-bit INCs
	BCS _dstpg	; DST += X+1

_src	TXA
	SEC
	ADC SRC
	STA SRC
SMCpg	BCS _srcpg	; SRC += X+1
	RTS		; c=0

_dstpg	INC DST+1	; uncommon case,
	BNE _src	; save 251 cycles per DST page
;	HEX 00 E2

_srcpg	INC SRC+1	; uncommon next SRC page case
	LDA SRC+1	; check for last page
	CMP END+1
	BCS lastpg
	RTS		; c=0

lastpg	LDA #$90	; BCC
	STA SMCpg	; self-modifying branch
	LDA #exitpg-SMCpg-2
	STA SMCpg+1
	CLC

exitpg	LDA END		; re-clamp MAX_DUPS, MAX_LITS
	SBC SRC
	BCC endPack	; last byte has been packed
	CMP MAXDUPS
	BCS .+4
	STA MAXDUPS
	CMP MAXLITS
	BCS .+4
	STA MAXLITS
	CLC		; c=0
	RTS

endPack	PLA
	PLA		; trash frame
	LDA DST
	SEC
SMCsubL SBC #0
	STA END		; compressed size
	LDA DST+1
SMCsubH SBC #0
	STA END+1
	RTS


;	un-PackBits RLE from [SRC..END] to DST
;	DST stores are SMC'd to allow 24-bit writes
unpk	LDA #$E1
	STA DST+2	; SHR bank (for SMC)
unpklp	LDY #0
	LDA (SRC),Y
	BPL unpkLit
	SEC
	SBC #125
	TAX		; [3..130] DUPS
	STA ZEE
	LDY #1		; cheaper than 16-bit INC
	LDA (SRC),Y	; SYMB
	LDY ZEE
	DEY
SMCdst1	STA (DST),Y	; 16- or 24-bit
	BNE .-3
	LDA #2		; SRC+=2, DST+=X

advsrc	CLC
	ADC SRC
	STA SRC
	BCC .+4
	INC SRC+1

	TXA
	CLC
	ADC DST
	STA DST
	BCC .+4
	INC DST+1

	LDA SRC+1	; check for END
	CMP END+1
	BCC unpklp
	LDA SRC
	CMP END
	BCC unpklp
	RTS

unpkLit	TAY		; [0..127] LITS
	TAX		; backup
	INC SRC
	BNE .+4
	INC SRC+1
	LDA (SRC),Y
SMCdst2	STA (DST),Y	; 16- or 24-bit
	DEY
	BPL .-5
	INX		; [1..128]
	TXA		; SRC+=X, DST+=X
	BNE advsrc

;<<<----PackBits RLE---------------------<<<


SHDTXT2 CLC		; shadow text page2, like FF/A992
	HEX 8B		; PHB
	HEX FB		; XCE		c=1
	HEX C2 30	; REP #$30
	HEX A2 00 08	; LDX #$0800	src
	HEX 9B		; TXY		dst
	HEX A9 FF 03	; LDA #$03FF	len-1
	HEX 54 E0 00	; MVN $00,$E0	src,dst banks
	HEX FB		; XCE		c=0
	HEX AB		; PLB
	RTS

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

	IF . > $1400
	ERR "stomp BASIC"
	ENDIF
