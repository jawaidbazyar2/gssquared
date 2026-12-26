	processor 6502	; vaporlock test harness
	seg program	; (c) arekkusu 2026
	org $6000	; written in 8bitworkshop/dasm

	MAC SAMEPAGE
	IF >{1} != >{2}
	ERR
	ENDIF
	ENDM

_SYS	equ 1		; sys id
_ZIP	equ 1		; toggle speed

ZEE	equ $EE		; ZP unused
KEYBD	equ $C000
S80OFF	equ $C000	; e :w
S80ON	equ $C001	; e :w
RAMRD	equ $C002	; e :w
AUXRD	equ $C003	; e :w
RAMWRT	equ $C004	; e :w
AUXWRT	equ $C005	; e :w
COL40	equ $C00C	; e :w
COL80	equ $C00D	; e :w
TXTCHAR	equ $C00E
ALTCHAR	equ $C00F	; ee:mousetext
MONOC	equ $C021	; gs:w 7=monocolor (composite only)
TBCOLOR equ $C022	; gs:7-4:text, 3-0:background
NEWVID	equ $C029	; gs:bit7=SHR, bit5=mono DHGR
LANGSEL equ $C02B	; gs:bit4=50Hz
CLKCTRL	equ $C034	; gs:bit3-0=border
CYAREG	equ $C036	; gs:bit7=speed
SOUNDH	equ $C03F	; gs:Ensoniq register used as temp
SNIFF	equ GFULL
GRAFX	equ $C050
GTEXT	equ $C051
GFULL	equ $C052
GMIXD	equ $C053
PAGE1	equ $C054
PAGE2	equ $C055
LORES	equ $C056
HIRES	equ $C057
KANAON	equ $C05C	; jp
KANAOFF	equ $C05D	; jp
DHGRON	equ $C05E
DHGROFF	equ $C05F
STATER	equ $C068	; gs:bit6=page2

SYSID	equ $FBB3	; by convention:
SYSC0	equ $FBC0	; UPPERCASE ops: functional
SYSRM	equ $FBBF	; lowercase ops: pad timing
SYSGS	equ $FE1F

VID1A	equ $24		; kudos: Don Lancaster, 1983
VID1B	equ $B6		; + hardening, PAL, Zip Chip
VID2A	equ $49
VID2B	equ $88
VID3A	equ $31		; produces sysHz 06=NTSC, 85=PAL

ZIPKEYU equ $5A		; Zip Chip (and IIc+)
ZIPKEYL equ $A5
ZIPLOCK equ $C05A	;    w
ZIPSTAT equ $C05B	;    r	PU $U LC DS DL .. 64_KB

HIDEGLITCHES equ 1	; hide some uninteresting edges


; VIDMODES test, arekkusu 2026
;
; Video modeswitch dashboard (torture-test)
;
; Toggles all video switches, in two columns:
; off<ON>off   C0XX SWITCH      off<ON>off
; The left- and right-hand columns show interaction
; against different base state, i.e. text or graphics.
;
; The machine- and softswitch-specific latency is
; compensated for here, to make the columns align.
;
; It is expected that many of the switches show glitching
; artifacts for 1-2 cycles around the toggle point.
;
; Note that MONOCOLOR C021 only affects composite output,
; and requires a (CRT-specific) number of scanlines to sync.

	; init entrypoint
	JMP init

	; mem entrypoint
	JMP setMem

	; sync entrypoint
	PHP
	JSR setup
	JSR syncHGR

	; align at HPOS$7B (or $79 on !gs)
synced SUBROUTINE	; vidmode toggles
	SAMEPAGE synced,row68
	ldx #129	; 2	configurable phase delay 3+0..1279
	dex		; 2	(650 by default = 10 scanlines)
	bne .-1		; 3  2	+5 cycles per iteration
	cmp ZEE,X	; 2..6	+SMC remainder (X=0)
	; cmp #=2, cmp $=3, cmp $,X=4, dec $=5, dec $,X=6

frame	LDY ZEE+1	; 3	vblank lines
vblnk	jsr wait60	; 60	VBL
	DEY		; 2
	BNE vblnk	; 2  3	=65
	STA ALTCHAR	; 4	(for row01 inverse lowercase)
SMCjmp	JMP row34	; 3	+9

pre34	STA COL40	;    4
	LDY #$01	;    2	R
	LDX #$0C	;    2	G
	BNE line34	;    3	=65

	; now at HPOS$43 on line -9
row34	LDA #$C0	; 2	SMC to I/O direct page for 3-cycle writes
	HEX 0B EB	; 7	PHD XBA (broken < MAME 0.287!)
	LDA #$00	; 2
	HEX 5B		; 2	+20 TCD (no ZEE access until PLD)
	jsr wait52	;52	=65

	; now at HPOS$43 on line -8
	LDY #16		; 2	prolog
	STY <SOUNDH	; 3	(temp)
	nop		; 2
	STA <COL40	; 3
	LDY #$01	; 2	R
	LDX #$0C	; 2	+14, G, HPOS$51 (align =0)
line34	STA <GTEXT	; 3
	LDA #$06	; 2
	STY <CLKCTRL	; 3	+8 (start of active video)

	STX <CLKCTRL	; 3
	STA CLKCTRL	; 4
	HEX 64 34	; 3	STZ CLKCTRL
	LDY #$07	; 2	C
	LSR		; 2	M
	LDX #$0D	; 2	Y
	nop		; 2
	DEC <SOUNDH	; 5	z=
	STA COL80	; 4
	STY <CLKCTRL	; 3
	STA <CLKCTRL	; 3
	STX CLKCTRL	; 4
	HEX 64 34	; 3	+40, STZ CLKCTRL

	STA <GRAFX	; 3	colorburst
	BNE pre34	; 2  3	=65-12, fallthrough saves one cycle

	; our choice of text colors is limited by:
	; * non-black background and non-white foreground,
	;   because mode switching uses those colors during glitches
	; * color [0..3] or [C..F] for background, because only
	;   those colors are possible during GR->TEXT glitches
	; * high-contrast light text on dark background
	;   .: aqua text on dark blue background
TXTCLRS	equ $E2

row22	LDY #8		; 2	prolog
	STA <COL40	; 3
	STY <SOUNDH	; 3	(temp)
	LDY #$12	; 2	R
	LDX #$C2	; 2	+12, G, HPOS$51 (align =0)
line22	STA <GTEXT	; 3
	; here, TBCOLOR is set two cycles earlier than active video.
	; setting it immediately before active video results in a
	; 1-pixel wide glitch on the first column of pixels!
	STY <TBCOLOR	; 3
	LDA #$62	; 2	+8

	STX <TBCOLOR	; 3
	STA TBCOLOR	; 4
	LDY #TXTCLRS	; 2
	STY <TBCOLOR	; 3	prep label
	LDY #$07	; 2	C
	LDA #$03	; 2	M
	LDX #$0D	; 2	Y
	DEC <SOUNDH	; 5	z=
	STA COL80	; 4
	STY <TBCOLOR	; 3	stop label
	STA <TBCOLOR	; 3
	STX TBCOLOR	; 4	+37

	BEQ row2B	; 2  3	=65-17
	STA <GRAFX	; 3	colorburst
	STX <COL40	; 3
	asl <CLKCTRL	; 5	(nop)
	LDY #$12	; 2	R
	LDX #$C2	; 2	G
	BNE line22	; 3	=65

row2B	LDY #8		; 2	prolog
	STA GRAFX	; 4	colorburst
	LDA #TXTCLRS	; 2
	STA <TBCOLOR	; 3	restore label
SMClngA	LDX #$08	; 2	orig
	nop		; 2	+15, HPOS$4F (align-=2)
line2B  STA <GTEXT	; 3
	STA <COL40	; 3
SMClngB	LDA #$68	; 2	+8

	STA LANGSEL	; 4	Danish
	STX LANGSEL	; 4
	jsr wait12	;12	prep label
	STA HIRES	; 4
SMClngC	LDA #$88	; 2
	STA COL80	; 4	stop label
	STA LANGSEL	; 4	Spanish
	STX LANGSEL	; 4
	DEY		; 2	+40

	BEQ row21	; 2  3	=65-14
	STA <GRAFX	; 3	colorburst
	pha		; 3
	pla		; 4
	nop		; 2
	BNE line2B	; 3	=65

	; MONOCOLOR is not cycle-by-cycle beam-race-able like
	; the other switches.  It has unpredictable (probably
	; CRT-specific) timing delays to latch: on a 1983
	; Amdek Color-1 CRT, the colorburst can be disabled in
	; ~1 scanline, but it may take up to ~24 scanlines to
	; re-enable color (with wobble and gradual color fade.)
	;
	; to simplify and avoid weirdness, we leave colorburst
	; disabled for the entire 8 scanlines (toggling it
	; mid-scanline introduces extra wobble...?)
row21	LDA #$80	; 2	prolog
	STA <MONOC	; 3	HBL b/w
	STA <GRAFX	; 3	(MONOC overrides colorburst)
	LDY #8		; 2	prolog
	STA <HIRES	; 3	+13, HPOS$4E (align-=1)
line21  STA COL40	; 4
	STA DHGROFF	; 4	+8

	HEX EB EB	; 6	XBA XBA
	STA GTEXT	; 4	prep label
	asl <CLKCTRL	; 5	(nop)
	asl <CLKCTRL	; 5
	STA DHGRON	; 4
	STA <COL80	; 3
	STA <GRAFX	; 3	stop label
	HEX EB EB	; 6	XBA XBA
	DEY		; 2	+38

	BEQ row68	; 2  3	=65-16
	jsr wait12	;12
	nop		; 2
	BNE line21	; 3	=65

	; the timing placement of disabling MONOCOLOR affects
	; the wobble; doing it later during HBL increases it.
row68	HEX 64 21 EB	; 6	STZ MONOC, XBA
	LDY #8		; 2	prolog
	STA COL40	; 4
	STA DHGROFF	; 4	+16, HPOS$4E
	SAMEPAGE line68,row0F
line68  STA GTEXT	; 4
SMCreg2	LDA #$44	; 2
SMCreg1	LDX #$04	; 2	+8

	STA STATER	; 4	TXT PAGE2
	STX STATER	; 4
	jsr wait12	;12	prep label
	nop		; 2
	STA HIRES	; 4
	STA GRAFX	; 4	stop label
	STA STATER	; 4	HGR PAGE2
	STX STATER	; 4
	DEY		; 2	+40

	BEQ row29	; 2  3	=65-14
	jsr wait12	;12
	BNE line68	; 3	=65

row29	LDA #$C1	; 2	prolog
	STA <NEWVID	; 3	latch SCB/palette
	LDY #8		; 2
	nop		; 2
	STA GTEXT	; 4
	STA DHGRON	; 4	+17, HPOS$51 (align+=3)
line29  LDX #$01	; 2	SHR off
	STA COL40	; 4
	nop		; 2	+8

	HEX EB EB	; 6	XBA XBA
	STX NEWVID	; 4	prep label
SMCshrM	LDA #$21	; 2	mono DHGR
	pha		; 3
	pla		; 4
	nop		; 2
	STA <COL80	; 3
	STA <GRAFX	; 3	stop label
	DEY		; 2	z=
	STA NEWVID	; 4
	STX NEWVID	; 4	+37

	BEQ rowGS	; 2  3	=65-17
SMCshr	LDA #$C1	; 2
	STA NEWVID	; 4	latch SCB/palette
	STA GTEXT	; 4
	asl <CLKCTRL	; 5	(nop)
	BEQ line29	; 3	=65

rowGS	LDY #24		; 2	prolog
	STA GRAFX	; 4	colorburst
	STA COL40	; 4
	HEX 2B		; 5	+15, PLD, HPOS$4F (align-=2)
lineGS  STA GTEXT	; 4
	STA DHGROFF	; 4	+8

	; GRAFX colorburst should be re-enabled at least
	; 1 cycle after the end of active video:
	; toggling it right at the end of active video
	; results in a modechange glitch on the IIgs.
	; Note that softswitch writes below here are all
	; 4 cycles, so align is one extra cycle earlier.
	jsr wait34	;34
	DEY		; 2
	STA GRAFX	; 4	+40 colorburst

	BEQ row01	; 2  3	=65-14
	jsr wait12	;12
	BNE lineGS	; 3	=65

row01	LDY #8		; 2	prolog
	STA DHGRON	; 4
	STA PAGE2	; 4
	STA COL80	; 4	+14, HPOS$4F
line01  STA GTEXT	; 4
	bit ZEE		; 3	+7

	STA S80ON	; 4	TXT PAGE2
	STA S80OFF	; 4
	nop		; 2
	STA COL40	; 4	prep label
	nop		; 2
	nop		; 2
	nop		; 2
	DEY		; 2	z=
	STA COL80	; 4	stop label
	STA GRAFX	; 4
	STA S80ON	; 4	DHGR PAGE2
	STA S80OFF	; 4
	sta ZEE		; 3	+41

	BEQ row0D	; 2  3	=65-14
	jsr wait12	;12
	BNE line01	; 3	=65

row0D	LDY #8		; 2	prolog
	STA DHGRON	; 4
	STA PAGE1	; 4
	STA COL40	; 4	+14, HPOS$4F
line0D  STA GTEXT	; 4
	STA GTEXT	; 4	+8

	STA COL80	; 4	TXT80
	STA COL40	; 4
	jsr wait12	;12	prep label
	bit ZEE		; 3
	LDX #0		; 2
	STA GRAFX	; 4	stop label
	STA COL80,X	; 5	DHGR (false read ignored)
	STA COL40	; 4
	DEY		; 2	+40

	BEQ row0F	; 2  3	=65-14
	jsr wait12	;12
	BNE line0D	; 3	=65

	; unrelated code here for page alignment
shadTXT	CLC		; shadow text page2, like FF/A992
	HEX 8B		; PHB
	HEX FB		; XCE		c=1
	HEX C2 30	; REP #$30
	HEX A9 FF 03	; LDA #$03FF	len-1
	HEX A2 00 08	; LDX #$0800	src
	HEX 9B 48 DA	; TXY PHA PHX	dst
	HEX 54 E0 00	; MVN $00,$E0	src,dst banks
	HEX FA 68 9B	; PLX PLA TXY
	HEX 54 E1 01	; MVN $01,$E1	src,dst banks
	HEX FB		; XCE		c=0
	HEX AB		; PLB
	RTS

row0F	LDY #8		; 2	prolog
	STA TXTCHAR	; 4
	STA PAGE1	; 4
	STA COL40	; 4	+14, HPOS$4F
	SAMEPAGE line0F,row50
line0F  STA GTEXT	; 4
	STA COL40	; 4	+8

	STA ALTCHAR	; 4	TXT40 MouseText
	STA TXTCHAR	; 4
	jsr wait12	;12	prep label
	sta PAGE1	; 4
	STA COL80	; 4	stop label
	nop		; 2
	STA ALTCHAR	; 4	TXT80 MouseText
	STA TXTCHAR	; 4
	DEY		; 2	+40

	BEQ row50d	; 2  3	=65-14
	STA GRAFX	; 4	colorburst
	nop		; 2
	nop		; 2
	nop		; 2
	nop		; 2
	BNE line0F	; 3	=65

row50d	STA GRAFX	; 4	colorburst
	LDY #8		; 2	prolog
	STA COL80	; 4
	nop		; 2	+12, HPOS$4D (align-=2)
line50d	STA GTEXT	; 4
	STA LORES	; 4	+8

	STA GRAFX	; 4	DGR
	STA GTEXT	; 4
	nop		; 2
	STA COL40	; 4	prep label
	STA HIRES	; 4
	nop		; 2
	nop		; 2
	nop		; 2
	nop		; 2
	STA COL80	; 4	stop label
	STA GRAFX	; 4	DHGR
	STA GTEXT	; 4
	DEY		; 2	+40

	BEQ row5E	; 2  3	=65-14
	STA GRAFX	; 4	colorburst
	nop		; 2
	nop		; 2
	nop		; 2
	nop		; 2
	BNE line50d	; 3	=65

row5E	STA GRAFX	; 4	colorburst
	LDY #8		; 2	prolog
	STA COL40	; 4
	nop		; 2
	nop		; 2	+14, HPOS$4D
line5E	STA DHGROFF	; 4
	STA LORES	; 4	+8

	nop		; 2
	STA DHGRON	; 4	7M GR
	STA DHGROFF	; 4
	STA GTEXT	; 4	prep label
	STA HIRES	; 4
	inc ZEE		; 5
	LDX #0		; 2
	DEY		; 2
	STA GRAFX	; 4
	STA DHGRON,X	; 5	7M HGR (false read ignored)
	STA DHGROFF	; 4	+40

	BEQ row2E	; 2  3	=65-14
	jsr wait12	;12
	BNE line5E	; 3	=65

row2E	LDY #24		; 2	prolog
	STA GRAFX	; 4	colorburst
	STA COL40	; 4
	nop		; 2
	nop		; 2	(SMC'd here on !gs)
	nop		; 2	+16, HPOS$4F (align+=2)
line2E  STA GTEXT	; 4
	STA DHGROFF	; 4	+8

	; GRAFX colorburst re-enabled at least 1 cycle
	; after the end of active video, again.
	jsr wait34	;34
	DEY		; 2
	STA GRAFX	; 4	+40, colorburst

SMC2E	BEQ row50	; 2  3	=65-14
	jsr wait12	;12
	BNE line2E	; 3	=65

	; KATAKANA is only branched into on J-Plus
row5C	LDY #8		; 2	prolog
	STA LORES	; 4
	sta PAGE1	; 4
	nop		; 2
	nop		; 2	+14, HPOS$4F
line5C  STA GTEXT	; 4
	STA HIRES	; 4	+8

	STA KANAON	; 4	KATAKANA
	STA KANAOFF	; 4
	jsr wait12	;12	prep label
	nop		; 2
	nop		; 2
	nop		; 2
	STA GTEXT	; 4	stop label
	STA KANAON	; 4	flash KATAKANA
	STA KANAOFF	; 4
	DEY		; 2	+40

	BEQ row50	; 2  3	=65-14
	STA GRAFX	; 4	colorburst
	nop		; 2
	nop		; 2
	nop		; 2
	nop		; 2
	BNE line5C	; 3	=65

	; unrelated code here for page alignment
wait60	jsr wait48
	rts
wait48	jsr wait24
wait24	jsr wait12
wait12	rts

GRgltch	HEX 22		; background color to hide GR glitch

clrMem	LDA #$00	; HGR all black
	LDX #$20
	STX ZEE-1
	LDX #$3F
	JSR clrHGR
	RTS

row50	STA GRAFX	; 4	colorburst
	LDY #8		; 2	prolog
	sta PAGE1	; 4
	nop		; 2	+12, HPOS$4D (align-=2)
	SAMEPAGE line50,init
line50	STA GTEXT	; 4
	STA LORES	; 4	+8

	STA GRAFX	; 4	GR
	STA GTEXT	; 4
	jsr wait12	;12	prep label
	STA HIRES	; 4
	nop		; 2
	nop		; 2
	nop		; 2	stop label
	STA GRAFX	; 4	HGR
	STA GTEXT	; 4
	DEY		; 2	+40

	BEQ row55	; 2  3	=65-14
	STA GRAFX	; 4	colorburst
	nop		; 2
	nop		; 2
	nop		; 2
	nop		; 2
	BNE line50	; 3	=65

row55	STA GRAFX	; 4	colorburst
	LDY #8		; 2	prolog
	STA HIRES	; 4
	inc ZEE		; 5	+15, HPOS$4E (align+=1)
line55	STA GTEXT	; 4
	STA PAGE1	; 4	+8

	STA PAGE2	; 4	TXT PAGE2
	STA PAGE1	; 4
	STA HIRES	; 4	prep label
	jsr wait12	;12
	nop		; 2
	STA GRAFX	; 4	stop label
	STA PAGE2	; 4	HGR PAGE2
	STA PAGE1	; 4
	DEY		; 2	+40

	BEQ row57	; 2  3	=65-14
	jsr wait12	;12
	BNE line55	; 3	=65

row57	STA GRAFX	; 4	colorburst
	LDY #8		; 2	prolog
	STA LORES	; 4
	; here, the //e glitch timing is one cycle later
	; than the IIgs, so the relative alignment is SMC'd.
SMC57	inc ZEE		; 5	+15, HPOS$4F (align+=1)
line57	STA LORES	; 4
	LDX #$80	; 2
	nop		; 2	+8

	STA HIRES	; 4	HGR
	STA LORES	; 4
	STA GTEXT	; 4	prep label
	STA HIRES	; 4
	pha		; 3
	pla		; 4
SMC57b	lda #ZEE	; 2
	STA GRAFX	; 4	stop label
	; here, the IIgs access is on the 5th page-crossing cycle,
	; while the //e is on the (SMC'd to non-indexing) 4th.
SMC57c	LDA LORES-$80,X	; 5	GR
	STA HIRES	; 4
	DEY		; 2	+40

	BEQ row52	; 2  3	=65-14
	jsr wait12	;12
	BNE line57	; 3	=65

row52	STA GRAFX	; 4	colorburst
	LDY #8		; 2	prolog
	STA GMIXD	; 4
SMC52	lda #$EA	; 2	+12, HPOS$4D (align-=2)
line52	STA GRAFX	; 4
	STA LORES	; 4	+8

	STA GFULL	; 4	GR
	STA GMIXD	; 4
	STA GTEXT	; 4	prep label
	STA HIRES	; 4
	nop		; 2
	nop		; 2
	nop		; 2
	nop		; 2
	nop		; 2
	STA GRAFX	; 4	stop label
	STA GFULL	; 4	HGR
	STA GMIXD	; 4
	DEY		; 2	+40

	BEQ chkkey	; 2  3	=65-15
	jsr wait12	;12
	BNE line52	; 3	=65

chkkey	STA GRAFX	; 4	colorburst
	LDX #24		; 2
status	jsr wait12	;12
	STA GTEXT	; 4
	jsr wait40	;40
	DEX		; 2
	STA GRAFX	; 4	colorburst
	BNE status	; 2  3	=65, X=0
	LDA KEYBD	; 4	transition to VBL
	BMI done	; 2
	jsr wait34	;34
	LDA ZEE-3	; 3	regular vblank interval
	STA ZEE+1,X	; 4
SMCend	inc ZEE		; 5
	JMP frame	; 3	=65-5 (align+=4)
	; gs direct page writes are 3 cycles, so
	; align is 1 extra cycle later.


init	JSR getSys
	JSR clrMem	; clear HGR prior to syncVPR
	BIT sysGS
	BMI exit	; sysHz is dynamic
	JSR initVPR	; init vaporlock
	PHP
	JSR setup
	BIT GRAFX	; prepare syncVPR
	JSR syncVPR	; sync once to detect NTSC/PAL
	BIT GTEXT	; restore shell
done
#if _ZIP
	LDA #1
	JSR setFast	; restore accelerators
#endif
	BIT GTEXT	; restore shell (leave keystroke)
	BIT sysGS
	BPL exit2E
	LDA line29+1	; restore mono
	STA NEWVID
	PLA		; restore mono
	STA MONOC
	LDA SMClngA+1	; restore language
	STA LANGSEL
	PLA		; restore text color
	STA TBCOLOR
	PLA		; restore border color
	STA CLKCTRL
exit2E	PLP		; restore IRQs
exit	RTS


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
	BIT GRAFX
	BIT PAGE1
	SAMEPAGE hgrsync,hgrdone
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
hgrdone	nop		; 2	+12..18 cycles, 11 byte de-jitter
	; now at HPOS$7A on line 191
	jsr wait52	;52
	nop		; 2
	nop		; 2
SMCpre	nop		; 2	(SMC align-2 on !gs)
	nop		; 2
	RTS		; 6	+66 to HPOS$7B on line 192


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
wait65	LDA #VID3A	; 2  cycle-counted but no branches
	STA $2BF8	; 4  HGR line 256/250, NTSC
wait59	BIT PAGE1	; 4
wait55	lda ZEE		; 3
wait52	LDA #VID3A-1	; 2
	STA $2BF9	; 4
wait46	LDA #VID3A-2	; 2
	STA $20F8	; 4  HGR line 256/200, PAL
wait40	LDA #VID3A-3	; 2  exit with A=non-zero, z=0
	STA $20F9	; 4
wait34	nop		; 2
wait32	LDA #VID2A	; 2
	STA $3FF8	; 4  HGR line 255/261
	STA $3FF9	; 4
wait22	LDA #VID2B	; 2
	STA $3FFA	; 4
	STA $3FFB	; 4
	RTS		; 6

; 1 MHz cycle-exact (low latency) sync via HGR vaporlock
; (this method is invisible in UNUSED8 and auto-detects 50/60 Hz...)
; (...but can not work on the IIgs because UNUSED8 is never scanned)
syncVPR SUBROUTINE
	SAMEPAGE syncVPR,wrHZ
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


setup	SEI		; cycle-counting, no IRQs
#if _ZIP
	LDA #0
	JSR setFast	; disable accelerators
#endif
	BIT HIRES	; defaults to LORES on boot
	LDA #60		; NTSC vblank
	BIT sysHZ
	BPL .+4
	LDA #60 + #50	; PAL vblank
	BIT sysGS
	BMI setGS

	CLC
	ADC #81
	STA ZEE-3
	LDA #<row01
	STA SMCjmp+1
	LDA #>row01
	STA SMCjmp+2
	LDA #$A9	; LDA 2 cycles
	STA SMCpre
	LDA #$24	; BIT 3 cycles
	STA SMCend
	LDA #$EA	; NOP 4 cycles
	STA SMC57
	STA SMC57+1
	LDA #$24	; BIT 3 cycles
	STA SMC57b
	STA SMC52
	LDA #$AD	; LDA 4 cycles
	STA SMC57c
	LDA #$56
	STA SMC57c+1
	LDA #$C0
	STA SMC57c+2

#if HIDEGLITCHES
	LDA #0
	STA GRgltch	; black background
#endif

	LDA #6
	CMP sysID
	BEQ endset

	LDA ZEE-3	; II+
	ADC #40
	STA ZEE-3
	LDA #<row2E
	STA SMCjmp+1
	LDA #>row2E
	STA SMCjmp+2
	LDA #$54	; PAGE1
	STA SMCjmp-2
	LDA #$A9	; LDA 2 cycles
	STA line2E-2

	LDA #$C9	; J-Plus
	CMP sysID
	BNE endset

	LDA #16
	STA row2E+1
	LDA #row5C-SMC2E-2
	STA SMC2E+1

	BNE endset

setGS	STA ZEE-3
	HEX FA 7A	; PLX PLY rts
	LDA CLKCTRL	; backup border color
	PHA
	AND #$F0	; black border
	STA CLKCTRL
	LDA TBCOLOR	; backup text color
	PHA
	LDA #TXTCLRS	; aqua on dark blue
	STA TBCOLOR	; (to see glitches)
	LDA LANGSEL
	STA SMClngA+1	; backup (English)
	ORA #$08	; force primary
	EOR #$60
	STA SMClngB+1	; flip   (Danish)
	EOR #$E0
	STA SMClngC+1	; flip   (Spanish)
	; MONOC is not readable (returns floating bus)
	; however the BRAM is mirrored at E1/02C0, and
	; Color/Mono is stored at BRAM $18, so we can
	; retrieve the user's CDA Display preference...
	HEX AF D8 02 E1	; LDAL $E102D8
	ROR		; c=1 if mono
	ROR		; backup mono
	PHA
	LDA NEWVID	; backup mono
	ORA #$80	; SHR on
	STA row29+1
	STA SMCshr+1
	AND #$7F	; SHR off
	STA line29+1
	EOR #$20	; SHR flip mono
	STA SMCshrM+1
	LDA STATER
	STA SMCreg1+1
	ORA #$40	; PAGE2
	STA SMCreg2+1
	HEX 5A DA	; PHY PHX rts

endset	LDA ZEE-3	; regular vblank interval
	SEC
	SBC #10		; first time phase adjustment
	STA ZEE+1
	RTS

setMem	PHP
	SEI		; no IRQs during AUX
	JSR setTXT

	LDA #5		; row 20
	LDY #$D0
	LDX #GRpal-STRs
	JSR setSTR
#if HIDEGLITCHES
	LDA GRgltch
	STA $05DA	; hide glitch
	STA $05DB
#endif

	LDA #5		; row 20
	LDY #$EE
	LDX #GRpal-STRs
	JSR setSTR

	LDX #3
cpGR	LDA $5D3,X	; row 20
	STA $4D3,X	; row 18
	STA $653,X	; row 21
	DEX
	BPL cpGR

	LDA #0		; scanline 136
	LDY #$F7
	JSR setHGR
	LDA #1		; scanline 144
	LDY #$77
	JSR setHGR
	LDA #1		; scanline 152
	LDY #$D9
	JSR setHGR
	LDA #1		; scanline 152
	LDY #$F7
	JSR setHGR
	LDA #2		; scanline 160
	LDY #$77
	JSR setHGR

	BIT sysGS
	BPL .+5
	JSR setSHR	; HGR writes
	LDA #6
	CMP sysID
	BEQ .+7
	JSR invHGR2	; HGR inv
	BCC endMem
	JSR setAUX	; HGR writes + inv
	BIT sysGS
	BPL .+5
	JSR shadTXT
endMem	PLP
	RTS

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

invHGR2	LDY #0		; invert HGR1 into HGR2
	STY ZEE
	STY ZEE-2
	LDX #$5F
	STX ZEE-1
	LDX #$3F
.lpiX	STX ZEE+1	; 3F..20
.lpiY	DEY		; FF..00
	PHP
	LDA (ZEE),Y	; $3FFF..$2000
	EOR #$FF
	STA (ZEE-2),Y	; $5FFF..$4000
	PLP
	BNE .lpiY
	DEC ZEE-1
	DEX
	CPX #$20
	BCS .lpiX
	RTS		; c=0, A unchanged

setTXT	LDX #$77	; preserve screen holes
invTXT	LDA $0400,X	; invert TXT1 -> TXT2
	JSR invCHR
	STA $0800,X
	LDA $0480,X
	JSR invCHR
	STA $0880,X
	LDA $0500,X
	JSR invCHR
	STA $0900,X
	LDA $0580,X
	JSR invCHR
	STA $0980,X
	LDA $0600,X
	JSR invCHR
	STA $0A00,X
	LDA $0680,X
	JSR invCHR
	STA $0A80,X
	LDA $0700,X
	JSR invCHR
	STA $0B00,X
	LDA $0780,X
	JSR invCHR
	STA $0B80,X
	DEX
	BPL invTXT
	RTS

invCHR	CMP #$A0
	BEQ invend
	CPX #$34	; skip center col
	BCC .+6		; for 80STORE...
	CPX #$42
	BCC invend
	STA ZEE
	AND #$20
	ASL
	ORA #$3F
	AND ZEE
invend	RTS

auxTXT	LDX #setSTR-setTXT
lpCode	LDA setTXT,X	; copy code to aux
	STA setTXT,X
	DEX
	BPL lpCode
	STA AUXRD	; jump to aux
	JSR setTXT
	STA RAMRD	; jump back
	RTS

setSTR	STA ZEE-1	; A=dst.hi Y=dst.lo, X=src
	LDA #0
	STA ZEE-2
	TXA
	CLC
	ADC #10
	STA ZEE
lpSTR	LDA STRs,X
	STA (ZEE-2),Y	; main or aux
	INY
	INX
endSTR	CPX ZEE
	BNE lpSTR
	RTS

STRs	;   8  c  l  <  0  c  l  <  0  o
txtaux	HEX B8 E3 EC BC B0 E3 EC BC B0 EF
	;   <  /  ]  <  v  CA +  <  /  ]
txtalt	HEX 7C 6F 5D 48 44 40 5D 7C 6F 5D
	;   {  |  ]  o  #  ~  c  {  |  ]
txtlng	HEX FB FC DD FB A3 FE DD FB FC DD
	;   BW R  O  Y  G  T  C  B  M  BW
GRaux	HEX 0A 08 4C CE 26 67 3B 13 89 0A	; rotated >> 1
GRpal	HEX 5A 13 9D DF CE CE 7F 67 3B 5A
HGRpal0	HEX 33 2A AA 55 2A 55 D5 2A 55 66
HGRpal1	HEX 4C D5 AA D5 2A AA D5 AA 55 19
	;   (avoid 55 AA because syncHGR)

setHGR	CLC		; A=row, Y=dst offset
	ADC #$20
	STA lpHGR+5
	ADC #$04
	STA lpHGR+20
	ADC #$04
	STA lpHGR+8
	ADC #$04
	STA lpHGR+23
	ADC #$04
	STA lpHGR+11
	ADC #$04
	STA lpHGR+26
	ADC #$04
	STA lpHGR+14
	ADC #$04
	STA lpHGR+29
	LDX #9
lpHGR	LDA HGRpal0,X
	STA $2000,Y
	STA $2800,Y
	STA $3000,Y
	STA $3800,Y
	LDA HGRpal1,X
	STA $2400,Y
	STA $2C00,Y
	STA $3400,Y
	STA $3C00,Y
	DEY
	DEX
	BPL lpHGR
	RTS

cpHGR	STA ZEE		; Y=dst offset, X=start, A=end
lpCPY	LDA HGRpal0,X
	STA $2100,Y
	STA $2900,Y
	STA $3100,Y
	STA $3900,Y
	LDA HGRpal1,X
	STA $2500,Y
	STA $2D00,Y
	STA $3500,Y
	STA $3D00,Y
	DEY
	DEX
	CPX ZEE
	BNE lpCPY
	RTS

	; R    O    Y    G    C    B    M
	; 1001 1110 1111 0111 1111 1011 1101	hi
	; 1000 1100 1110 0110 1011 0011 1001	mid
	; 0000 0100 1100 0010 0011 0001 1000	lo
	; ...5 pix each, 7 pix in 4 bytes...
DHhiaux HEX 19 26 6E 7F 7F 5D 7F 6F 3B 77
DHhipal	HEX 33 77 7D 7F 6E 7B 7F 5D 3B 6E
DHGRaux HEX 08 22 4C 3B 6E 19 3B 4E 33 66
DHGRpal	HEX 11 66 59 77 4C 5B 77 19 32 4C
DHloaux HEX 00 00 44 33 2C 08 33 44 11 22
DHlopal	HEX 00 22 08 66 44 19 66 08 10 44

DHhiau2 HEX 5D 77 3B 7F 7F 5D 7F 3B 6E 66	; page2 horiz flip
DHhipa2	HEX 3B 5D 77 7F 6E 7B 7F 77 33 4C
DHGRau2 HEX 19 66 33 6E 6B 19 6E 33 4C 22
DHGRpa2	HEX 33 19 66 5D 4C 73 5D 66 11 44
DHloau2 HEX 08 62 11 4C 23 08 4C 13 44 00
DHlopa2	HEX 11 08 62 19 44 61 19 22 00 00

setDHGR	CLC		; A=row, Y=dst offset, X=page2
	ADC #$20
	STA lpDHGR+5
	STA lpDAUX+5
	ADC #$04
	STA lpDHGR+11
	STA lpDAUX+11
	ADC #$04
	STA lpDHGR+14
	STA lpDAUX+14
	ADC #$04
	STA lpDHGR+17
	STA lpDAUX+17
	ADC #$04
	STA lpDHGR+20
	STA lpDAUX+20
	ADC #$04
	STA lpDHGR+23
	STA lpDAUX+23
	ADC #$04
	STA lpDHGR+26
	STA lpDAUX+26
	ADC #$04
	STA lpDHGR+32
	STA lpDAUX+32
	STY ZEE
	CPX #2
	BCS srcpg2
	LDX #$FF
	STX ZEE-2
	LDX #9
	STX ZEE-1
	BNE lpDHGR
srcpg2	LDX #59
	STX ZEE-2
	LDX #69
	STX ZEE-1
lpDHGR	LDA DHhipal,X
	STA $2000,Y
	LDA DHGRpal,X
	STA $2400,Y
	STA $2800,Y
	STA $2C00,Y
	STA $3000,Y
	STA $3400,Y
	STA $3800,Y
	LDA DHlopal,X
	STA $3C00,Y
	DEY
	DEX
	CPX ZEE-2
	BNE lpDHGR
	LDY ZEE
	LDX ZEE-1
	STA AUXWRT
lpDAUX	LDA DHhiaux,X
	STA $2000,Y
	LDA DHGRaux,X
	STA $2400,Y
	STA $2800,Y
	STA $2C00,Y
	STA $3000,Y
	STA $3400,Y
	STA $3800,Y
	LDA DHloaux,X
	STA $3C00,Y
	DEY
	DEX
	CPX ZEE-2
	BNE lpDAUX
	STA RAMWRT
	RTS

setAUX	LDA #6		; row 14
	LDY #$A8
	LDX #GRpal-STRs
	JSR setSTR
#if HIDEGLITCHES
	LDA GRgltch
	STA $06B2	; hide glitch
	STA $06B3
	STA $06B4
#endif

	LDX #3
cpGR2	LDA GRpal+3,X
	STA $62B,X	; row 13
	DEX
	BPL cpGR2

	LDA #0		; scanline 72
	LDY #$CF
	LDX #1
	JSR setDHGR
	LDA #1		; scanline 80
	LDY #$4F
	LDX #1
	JSR setDHGR
	LDA #2		; scanline 96
	LDY #$4F
	LDX #1
	JSR setDHGR
	LDA #2		; scanline 104
	LDY #$CF
	JSR setHGR

	; copy HGR onto DHGR VID80 row
	LDA #$FF
	LDX #2
	LDY #$48
	JSR cpHGR
	LDA #6
	LDX #9
	LDY #$4F
	JSR cpHGR

	JSR invHGR2	; HGR inv

	LDA #$20	; scanline 72, page2
	LDY #$CF
	LDX #2
	JSR setDHGR

	STA AUXWRT	; copy TXT1 -> AUX1
	LDX #$77	; preserve screen holes
cpTXT	LDA $0400,X
	STA $0400,X
	LDA $0480,X
	STA $0480,X
	LDA $0500,X
	STA $0500,X
	LDA $0580,X
	STA $0580,X
	LDA $0600,X
	STA $0600,X
	LDA $0680,X
	STA $0680,X
	LDA $0700,X
	STA $0700,X
	LDA $0780,X
	STA $0780,X
	DEX
	BPL cpTXT

	; write 80-col-specific content
	LDA #5		; row 3
	LDY #$1E
	LDX #txtlng-STRs
	JSR setSTR
	LDA #4		; row 10
	LDY #$A8
	LDX #txtaux-STRs
	JSR setSTR
	LDA #5		; row 12
	LDY #$C6
	LDX #txtalt-STRs
	JSR setSTR
	LDA #6		; row 13
	LDY #$28
	LDX #txtaux-STRs
	JSR setSTR
	LDA #6		; row 13
	LDY #$46
	LDX #txtaux-STRs
	JSR setSTR

	LDX #3
cpAUX	LDA txtaux+3,X
	STA $52B,X	; row 11
	LDA GRaux+3,X
	STA $62B,X	; row 13
	DEX
	BPL cpAUX

	JSR auxTXT	; invert aux TXT1 -> TXT2
	STA RAMWRT

	RTS

; a nonlinear gradient, reserving one BG color
#if HIDEGLITCHES
SHRpal	HEX 0900 D006 E003 F000 E300 D600 B900 9B00
	HEX 6D00 3E00 0F00 000F 300E 600D 900B B009
SHRpix	HEX BBBC CCCD DDDE EEEF FFF1 1112 2223 3333
	HEX 3334 4445 5556 6667 7778 8889 999A AAA0
#else
SHRpal	HEX 000F 300E 600D 900B B009 D006 E003 F000
	HEX E300 D600 B900 9B00 6D00 3E00 0F00 F00F
SHRpix	HEX 0001 1112 2223 3334 4445 5556 6667 7777
	HEX 7778 8889 999A AAAB BBBC CCCD DDDE EEEF
#endif

setSHR	LDA #$40	; bit6=linearize
	HEX 0C 29 C0 8B	; TSB NEWVIDEO, PHB
	LDY #$E1	; (must be linear)
	HEX 5A AB	; PHY PLB
	CLC
	HEX FB C2 30	; XCE, REP #$30 c=1

	HEX A2 1E 00	; LDX #$001E
lppal	HEX BF		; LDAL SHRpal,X
	DC <SHRpal, >SHRpal, 00
	STA $9E00,X	; RGB gradient
	HEX 9E 20 9D	; STZ $9D20,X
	DEX
	DEX
	BPL lppal

	HEX E2 21	; SEP #$21
	HEX A0 23 00	; LDY #$0023
	HEX A2 1C 00	; LDX #$001C
lpgrad	HEX BF		; LDAL SHRpix+2,X
	DC <SHRpix+2, >SHRpix, 00
	STA $3904,Y	; scanline 40
	STA $3903,Y
	HEX BF		; LDAL SHRpix+1,X
	DC <SHRpix+1, >SHRpix, 00
	STA $3902,Y
	HEX BF		; LDAL SHRpix+0,X
	DC <SHRpix+0, >SHRpix, 00
	STA $3901,Y
	STA $3900,Y
	DEX
	DEX
	DEX
	DEX
	DEY
	DEY
	DEY
	DEY
	DEY
	BPL lpgrad

#if HIDEGLITCHES
	; there is a 3-cycle glitch during a SHR->TXT40 transition:
	; first the next 10 SHR pixels (5 bytes) are visible,
	; then the 4th byte (which was just displayed) is re-used
	; as a TXT character, then the 8th byte is used as TXT.
	; The TXT bytes may differ each scanline, jumbling chars.
	; After this, TXT40 display resumes normally.

	; fill out extra bytes to extend blue fill, displaying
	; last three SHR pixels as background color followed by
	; two space characters (hiding glitch...)
	LDA #$AA	; blue
	STA $3928
	STA $3929
	STA $392A
	LDA #$A0	; blue, background, ' '
	STA $392B	; this byte used as both SHR and TXT
	STA $392F	; this byte TXT only
	LDA #$00	; background
	STA $392C
#endif

	HEX C2 30	; REP #$30
	HEX A0 EE 03	; LDY #$03EE
lprowy	HEX A2 2E 00	; LDX #$002E
lprowx	LDA $3900,X
	STA $39A0,Y	; replicate 7 scanlines
	DEY
	DEY
	DEX
	DEX
	BPL lprowx
	TYA
	SEC
	HEX e9 70 00	; SBC #$0070
	TAY
	BPL lprowy

	SEC
	HEX AB FB	; PLB, XCE	c=0
	LDA #$40	; delinearize
	HEX 1C 29 C0	; TRB NEWVIDEO

#if HIDEGLITCHES
	LDA GRgltch
	STA $05DC	; hide glitch (one extra cycle)
#endif
	LDA #1
	LDY #$89
	JSR setHGR
	LDA #2
	LDY #$27
	JSR setHGR
	LDA #1		; scanline 24
	LDY #$A7
	LDX #1
	JSR setDHGR	; (this memory has to not stomp on SHR...)
	LDA #2		; scanline 40
	LDY #$A7
	LDX #1
	JSR setDHGR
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
