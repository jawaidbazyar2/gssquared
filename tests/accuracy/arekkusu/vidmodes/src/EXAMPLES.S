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

ZEE	equ $EE		; ZP unused
KEYBD	equ $C000
KEYSTRB	equ $C010
RDVBL	equ $C019	; e :0x80=active, c:0x80=IRQ, gs:0x80=VBL
TBCOLOR equ $C022	; gs:7-4:text, 3-0:background
NEWVID	equ $C029	; gs:bit7=SHR, bit5=mono DHGR
LANGSEL equ $C02B	; gs:bit4=50Hz
CYAREG	equ $C036	; gs:bit7=speed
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


; beam-racing and floating bus examples, arekkusu 2026
;
; A collection of 3rd-party content...
; ...modified for compatibility improvements:
;	* IIgs / Zip Chip speed disabling
;	* NTSC / PAL auto-detection
;	* //e //c IIgs VBL differences
;	* IIgs HBL differences
;	* Esc key exits to shell
;
; Build only one of these at a time:
BISHOP_SPLIT	equ 1
SATHER_SPLIT	equ 0
SATHER_UNDER	equ 0
SATHER_WINDOW	equ 0
MMPHOS_RAINBOW	equ 0
QKUMBA_JSRC050	equ 0
QKUMBA_JSRC000	equ 0
ELLIOT_KILLER	equ 0
ELLIOT_WINDOW	equ 0


	; init entrypoint
	JMP init

	; sync entrypoint
	PHP
	JSR setup

show	SAMEPAGE show,exit

#if BISHOP_SPLIT
; author: Bob Bishop, 1982
; source: https://rich12345.tripod.com/aiivideo/softalk.html
; modify: HBL bug, Esc key

	sta LORES
	STA GFULL
frame	LDA #$E0	; match text row 11 @ $05A8
	LDX #$04
	CMP GTEXT
	BNE .-5
	DEX
	BNE .-6
	LDA #$A0	; match text row 23 @ $07D0
	LDX #$04
	CMP GRAFX
	BNE .-5
	DEX
	BNE .-6
	STA GTEXT
	lda KEYBD
	bpl frame
;	RTS
	; on a ][+, $E0 is a space, while
	; on a //e or later it is a back-tick `
	; and the top pixel is visible.
	;
	; note the original BASIC code left GR row 24 empty.
	; On //e and later, this allowed accidental sync where
	; $A0 could be read from spaces in HBL and then from
	; the top GR pixel of the gradient. (The bug never
	; occured on the ][+ due to HBL reading +$1000.)
	; This version closes the row so no sync can occur.
#endif


#if SATHER_SPLIT
; author: Jim Sather, 1983
; source: Understanding the Apple II, 3-16
; modify: NTSC/PAL, Esc key

;*******************************************************
;*                                                     *
;*                HIRES/LORES SPLIT                    *
;*                    8515/8515                        *
;*                  BY JIM SATHER                      *
;*                    2/15/1983                        *
;*                                                     *
;*******************************************************
KBD	EQU	$C000
KBDSTRB	EQU	$C010
PAGE1	EQU	$C054
LORES	EQU	$C056
;*
;* THIS PROGRAM TOGGLES THE HIRES/LORES SWITCH
;* EVERY 8515 CYCLES.
;*
;	ORG	$1F00
SPLIT	lda	#<wtNTSC
	bit	sysHZ
	bpl	.+4
	lda	#<wtPAL
	sta	SMCwt+1
SLEW	STY	KBDSTRB
	cpy	#$9B	; Esc
	beq	exit
	LDY	#39	;SLEW SCREEN IF KEY PRESSED.
	JSR	WAITX10
KEYCHK	LDY	KBD
	BMI	SLEW
	eor	#1	;TOGGLE HIRES/LORES SWITCH
	AND	#$01
	TAX
	LDY	LORES,X
SMCwt	jsr	wtNTSC
	LDX	#8
	JSR	WAITX1K	;WAIT 8000 CYCLES
	LDY	#48
	JSR	WAITX10	;WAIT 480 CYCLES
	beq	KEYCHK
;*
;* TIMING ROUTINES:
;* WAITX10 WAITS Y-REG TIMES 10 CYCLES.
;* (MINIMUM WAIT 20 CYCLES)
;* WAITX1K WAITS X-REG TIMES 1000 CYCLES.
;*
LOOP10	BNE	SVCYCLES
WAITX10	DEY		;WAIT Y-REG TIMES 10
SVCYCLES DEY
	NOP
	BNE	LOOP10
	RTS
LOOP1K	PHA
	PLA
	NOP
	NOP
WAITX1K	LDY	#98	;WAIT X-REG TIMES 1000
	JSR	WAITX10
	NOP
	DEX
	BNE	LOOP1K
wtNTSC	RTS
wtPAL	pha
	pla
	nop
	nop
	ldx	#1
	jsr	WAITX1K
	ldy	#61
	jsr	WAITX10
	rts
#endif


#if SATHER_UNDER
; author: Jim Sather, 1983
; source: Understanding the Apple II, 5-40
; modify: asm init, Esc key

;**************************************************
;*                                                *
;*                 UNDERLINE TEXT                 *
;*                                                *
;*                 BY JIM SATHER                  *
;*                                                *
;*                     1/4/83                     *
;*                                                *
;**************************************************
GRAPHIX	EQU	$C050
TEXT	EQU	$C051
NOMIX	EQU	$C052
PAGE1	EQU	$C054
PAGE2	EQU	$C055
WAIT	EQU	$FCA8
;*
;*
;*
;	ORG	$1C00
	jsr	initpg2
	; this relies on HBL scanning unique memory
	; (at +$1000) so it only works on the ][+.

	sta	LORES
DOSCRN	STA	NOMIX
	STA	PAGE1
	LDA	#$5B
SCRNLP	CMP	TEXT	;LOOK FOR STRING OF 15 "$5B"S
	BNE	SCRNLP
	NOP
	CMP	TEXT
	BNE	SCRNLP
	LDA	#$28	;GOT VBL
	JSR	WAIT	;WAIT 4553 CYCLES
	LDA	#$5B
	LDY	#23	;DO 23 LINES
	LDX	#8
	BNE	TEXTLP
;*
;*
DOLINE	LDX	#7	;7 TEXT LINES FOR 1 LINE OF GRAPHICS
TEXTLP	CMP	TEXT
	BNE	TEXTLP
	DEX		;GOT HBL
	BNE	TEXTLP
	STA	PAGE2	;SWITCH TO LORES
LORESLP	CMP	GRAPHIX
	BNE	LORESLP
	STA	PAGE1	;GOT HBL
	STA	TEXT
	DEY
	BNE	DOLINE
	bit	KEYBD
	bpl	SCRNLP
#endif


#if SATHER_WINDOW
; author: Jim Sather, 1984
; source: Understanding the Apple IIe, 3-26
; modify: NTSC/PAL, e/c/gs VBL, gs color, Esc key

;**********************************************
;*                                            *
;*             LITTLE TEXT WINDOW             *
;*                                            *
;*     DEMONSTRATES PRECISE VBL DETECTION     *
;*                                            *
;*           Jim Sather --- 8/15/84           *
;*                                            *
;**********************************************
H2	EQU	$2C	;HLINE RIGHT TERMINUS
COLOR	EQU	$30	;LORES COLOR BYTE
VBLOFF	EQU	$C019	;MINUS => VBL', PLUS => VBL
GRAFIX	EQU	$C050
TEXT	EQU	$C051
NOMIX	EQU	$C052
LORES	EQU	$C056
HLINE	EQU	$F819	;LORES HLINE SUBROUTINE
;*
;	ORG	$1F00
	bit	sysGS
	bpl	prepare
	lda	TBCOLOR
	pha		; backup text color
	lda	#$F0
	sta	TBCOLOR	; black background to match GR
prepare	lda	#<syncVBL
	bit	sysID+1
	bne	.+4	; //c C019 IRQ
	lda	#<syncIRQ
	sta	smcVBL+1
	lda	NOMIX
	LDA	LORES
	LDA	#39	;FILL SCREEN USING HLINE
	STA	H2	;RIGHT COORDINATE = 39
	LDA	#$CC
	STA	COLOR	;COLOR = HIRES40 GREEN
	LDX	#47	;CLEAR LINES 47-0
FILL	LDY	#0	;LEFT COORDINATE = 0
	TXA		;GET VERT COORDINATE FROM X
	JSR	HLINE
	DEX
	BPL	FILL
	LDX	#21	;INSERT MESSAGE
MSGLP	LDA	MSG,X
	STA	$5B1,X	;MESSAGE AT LINE 11, POSITION 10
	DEX
	BPL	MSGLP
smcVBL	jsr	syncVBL	; 70/120 lines and 14 cycles earlier than original
frame	ldx	#89	; 2	start of VBL is precisely located
	jsr	backX	;5725	wait 70/120 lines and 5733 cycles for text window
	nop		; 2
	nop		; 2
	LDX	#8	;(2)
TXTTIME	LDA	TEXT	;(4)
	JSR	RTS1	;(12) WINDOW RIGHT = WINDOW LEFT + 21
	LDA	$00	;(3)
	NOP		;(2)
	LDA	GRAFIX	;(4)
	LDY	#3	;(2) WINDOW LEFT = WINDOW RIGHT + 44
	JSR	WAITX10	;(30)
	LDA	$00	;(3)
	DEX		;(2)
	BNE	TXTTIME	;(3,2) SWITCHING TIME = 8 X 65 - 1 = 519
	LDX	#6	;(2)	wait remainder of frame for VBL
	JSR	WAITX1K	;(6000)
	LDY	#21	;(2)
	JSR	WAITX10	;(210)
	pha		; 3
	pla		; 4
	lda	KEYBD	; 4
	bpl	frame	;(3)
	bit	sysGS
	bpl	exit
	pla		; restore text color
	sta	TBCOLOR
	bne	exit
;*
LOOP10	BNE	SKIP
WAITX10	DEY		;WAIT Y-REG TIMES 10
SKIP	DEY
	NOP
	BNE	LOOP10
	RTS
LOOP1K	PHA
	PLA
	NOP
	NOP
WAITX1K	LDY	#98	;WAIT X-REG TIMES 1000
	JSR	WAITX10
	NOP
	DEX
	BNE	LOOP1K
RTS1	RTS
;*
MSG	DC	$00	;SWITCH IN THE BLACK
	HEX	AA CC E9 F4 F4 EC E5 A0 D4 E5 F8 F4 A0 D7 E9 EE E4 EF F7 AA A0
			;"*Little Text Window* "
#endif


#if MMPHOS_RAINBOW
; author: mmphosis, 2011
; source: https://groups.google.com/g/comp.sys.apple2.programmer/c/C70j36jSKvQ
; modify: IIgs HBL, Esc key

	ldx #$80	; HCOLOR 4
	sta GMIXD
	sta PAGE1
frame	sta HIRES
	cpx GRAFX	; 4
	bne .-3		; 3  2	=7 loop
	ldy #$19	; 2
	sta LORES	; 4	show LORES for two lines
	dey		; 2
	bne .-1		; 3  2	+124
	ldy #$19	; 2
	sta HIRES	; 4	show HIRES for two lines
	dey		; 2
	bne .-1		; 3 2	+124
	ldy #$19	; 2
	sta LORES	; 4	show LORES for two lines
	dey		; 2
	bne .-1		; 3  2	+124
	lda KEYBD
	bpl frame
	; the original BASIC code clears HGR to 0x80,
	; and pokes 0x00 into the HBL just prior to active
	; video for lines 52 (GR RED) and 56 (GR YELLOW).
	; This can't work on the IIgs, because HBL doesn't
	; rendundantly scan video memory like 8-bit Apples.
	;
	; We work around that here by instead syncing to
	; the last 7 bytes of active video on line 51, and
	; unrolling the delays another four lines.
	; We also invert the bit, so HGR is cleared to 0x00,
	; and we sync on 0x80, because during HBL the IIgs
	; will scan values which include 0x00 and 0xFF.
#endif


#if QKUMBA_JSRC050
; author: Peter Ferrie, 2019
; source: https://apple2infinitum.slack.com/archives/CA8AT5886/p1570821404081200
; modify: automation, IIgs shadow, BASIC shell

	sta LORES
	lda #0
	tax
clrlp	sta $800,x	; clear TXT2 (BASIC at $C00)
	sta $900,x
	sta $a00,x
	sta $b00,x
	dex
	bne clrlp

	lda #$E0	; sync byte
	sta $800
	ldx #7
cpylp	lda payload,x	; copy payload
	sta $80B,x
	dex
	bpl cpylp
	bit sysGS
	bpl main
	jsr shadTXT	; shadow to bank E0
	beq main

payload	LDX #$33	; 2  C050-51
	LDY #$44	; 2  C052-53
	INX		; 2, next byte not executed
	INY		;    C055
	RTS		; 6  C056
	RTS
	; to execute this correctly, the CPU core must
	; fetch opcode and operands on the correct cycles.
	; (circa MAME 0.287, it works for 6502 but not 65816)

main	LDX #$11
	LDY #$22
	LDA PAGE2
	LDA PAGE2	; read on 4th cycle
	CMP #$E0
	BNE .-5
	JSR GRAFX	;+10, execute floating bus
	BIT PAGE1
;	BRK

	sta $300	; for inspection
	stx $301
	sty $302
#endif


#if QKUMBA_JSRC000
; author: Peter Ferrie, 2019
; source: https://apple2infinitum.slack.com/archives/C055PTN6VC7/p1700746051242479
; modify: IIgs strobe, BASIC shell

	lda #<KEYBD
	bit sysGS
	bpl .+4
	lda #<KEYSTRB
	sta smcKEY+1
	LDA KEYSTRB	; back-tick ` = $60 = RTS
	LDA KEYBD	; with high bit $E0 = CPX
	BPL .-3		; wait for key...
smcKEY	lda KEYSTRB	; clear strobe (only on IIgs)
	JSR KEYBD	; ...and execute it
	; on a //e or //c:
	; first $C000..0F execute as eight CPX #$E0's,
	; then, $C010 as CPX #$E0 and clear the strobe,
	; then, $C012 as RTS (high bit RDLCRAM is zero.)
	;
	; on a ][+, there is no ` key to press, so the
	; test really can't run.  But it wouldn't work
	; anyway, because the keycode is only visible
	; in $C000..0F, not in $C010..1F.
	; (perhaps an RTI variant could work, via @ ?)
	;
	; on a IIgs, the keycode is visible in $C000..0F,
	; and in $C010, but not in $C011..1F, so the
	; test would crash at $C012.  We work around that
	; here by forcing the strobe to be cleared, so
	; on a IIgs it immediately returns from $C000.
	sta $300	; for inspection
#endif


#if ELLIOT_KILLER
; author: Scott Elliot, 2022
; source: http://www.youtube.com/watch?v=61clgpRHXYM
; modify: IIgs RGB monochrome, Esc key

	bit sysGS
	bpl prepare
	lda NEWVID
	pha		; backup monochrome
	lda #$21
	sta NEWVID	; on RGB monitor, b/w DHGR...
	sta $C05E	; ...and HGR
prepare	LDA HIRES
	LDA PAGE1
	LDA GMIXD
	LDA #$80	; HCOLOR 4
	CMP GRAFX	; sync left edge of active video
	BNE .-3		; 2	now at HPOS$5A
	LDA #$0A	; 2
	SEC		; 2
	SBC #01		; 2
	BNE .-2		; 3  2	+57
	NOP		; 2	now at HPOS$52 (left border)
line	CMP GRAFX	; 4
	CMP GRAFX	; 4
	CMP GRAFX	; 4
	CMP GRAFX	; 4
	CMP GRAFX	; 4
	CMP GRAFX	; 4
	CMP GRAFX	; 4
	CMP GRAFX	; 4
	CMP GRAFX	; 4
	CMP GRAFX	; 4
	CMP GRAFX	; 4	now at HPOS$7E
	CMP GTEXT	; 4	now at HPOS$41 (right border)
	CMP GTEXT	; 4
	CMP GTEXT	; 4
	NOP		; 2
	BIT KEYBD	; 4
	BPL line	; 3	=65
;	RTS
	bit sysGS
	bpl exit
	pla		; restore monochrome
	sta NEWVID
	sta $C05F
	; on a IIgs, the RGB output ignores the NTSC
	; colorburst signal, so the original code doesn't
	; work.  We workaround here by forcing the
	; monochrome 7M HGR mode, for a similar effect.
	;
	; on a IIgs, the composite output does honor the
	; colorburst signal, but this test doesn't work;
	; it appears that toggling GRFX mid-line is enough
	; to keep colorburst on for the entire line
	; (possibly due to the capacitor network between VGC
	; MONO/COLOR and MC1337 CHROMA.)
#endif


#if ELLIOT_WINDOW
; author: Scott Elliot, 2022
; source: https://apple2infinitum.slack.com/archives/C1J89GVL4/p1662229445842009?thread_ts=1662207849.657809&cid=C1J89GVL4
; modify: IIgs HBL, initial state, clamp keys, BASIC shell

;          ORG   $300
;* This polls for screen byte #$80 or hires alternate-black.
;* Then it uses a 65-cycle loop to split the screen into vertical strips.
;*
; ** BIOS locations **
A1L       EQU   $3C
A1H       EQU   $3D
A2L       EQU   $3E
A2H       EQU   $3F
NXTA1     EQU   $FCB4         ; routine to increment (A1) and compare (A2)
;
HBASL     EQU   $26           ; hires base address (low byte)
HPOSN     EQU   $F411         ; set HBASL to base address of HGR line in A
HGRPAGE   EQU   $E6           ;base address ($20 or $40)
;*
; ** Screen soft switches **
TEXTOFF   EQU   $C050
TEXTON    EQU   $C051
MIXEDOFF  EQU   $C052
MIXEDON   EQU   $C053
PAGE1     EQU   $C054
PAGE2     EQU   $C055
LORES     EQU   $C056
HIRES     EQU   $C057
;*
INIT      JSR   HISCRUB       ; start by scrubbing the HGR screen
;
FINDSYNC  LDA   HIRES         ;Choose hi resolution mode
          LDA   PAGE1         ;Default to page 1
          LDA   MIXEDOFF      ;text window off until sync acquired
          LDA   TEXTOFF       ; scan must occur in graphics mode
;
;* Various find loops
;* 1. FIND HIGH BIT for graphics without half-dot-shift
;
;FINDLOOP LDA   TEXTOFF
;         BPL   FINDLOOP      ; keep searching if high bit isn't set
;
;* 2. FIND ALTERNATE BLACK for #$80 in first column
          LDA   #$80
FINDLOOP  CMP   TEXTOFF
          BNE   FINDLOOP      ;keep searching if it doesn't match yet
;
          LDA   #10           ;TEN
          SEC
SHIFTLOOP SBC   #1
          BNE   SHIFTLOOP
;
          NOP                 ;SKIP 2 COLUMNS
          NOP                 ;plus 2 more to align with screen columns
;
SYNCLOOP  CMP   TEXTON        ;Cols 00 01 02 03    0, @
          CMP   TEXTOFF       ;     04 05 06 07    1, A
          CMP   TEXTON        ;     08 09 10 11    2, B
          CMP   TEXTOFF       ;     12 13 14 15    3, C
          CMP   TEXTON        ;     16 17 18 19    4, D
          CMP   TEXTOFF       ;     20 21 22 23    5, E
          CMP   TEXTON        ;     24 25 26 27    6, F
          CMP   TEXTOFF       ;     28 29 30 31    7, G
          CMP   TEXTON        ;     32 33 34 35    8, H
          CMP   TEXTOFF       ;     36 37 38 39    9, I
          CMP   TEXTOFF       ;     .. .. .. ..    :, J
          CMP   TEXTOFF       ;     HBL            ;, K
          CMP   TEXTOFF       ;     HBL            <, L (toggles colorburst)
          CMP   LORES         ;[4] + 34 = 38
          NOP                 ;[2] + 38 = 3A
          LDA   KEYBD         ;[4] + 3A = 3E
          BPL   SYNCLOOP      ;[3] + 3E = 41
          CMP   #$9B          ;[3] was 'esc' pressed?
          BNE   TOGGLE        ;[3] no, branch to toggle routine
;         RTS
          sta   KEYSTRB
          beq   exit
;
TOGGLE    AND   #$0F          ;[2] restrict to range 0-F
          cmp   #$0C          ; 2  restrict to range 0-C
          bcc   .+6           ; 2  3
          lda   #$0C          ; 2
          bne   .+4           ; 3
          nop                 ;    2
          nop                 ;    2
          nop                 ; 2
          BIT   KEYSTRB       ;[4] 16 LEFT
          BIT   KEYSTRB       ;[4] 12 LEFT
          BIT   KEYSTRB       ;[4] 8 LEFT
          BIT   KEYSTRB       ;[4] 4 LEFT
          BIT   KEYSTRB       ;[4] ALL DONE
          NOP                 ;[2] scratchwork extra cycles
; now resume toggle operation...
          STA   A1H           ;[3] store in memory for arithmetic
          ASL                 ;[2] A = keycode * 2
          SEC                 ;[2] set carry for next instruction
          ADC   A1H           ;[3] A = (keycode * 3) + 1
          TAX                 ;[2] move index to X reg
          LDA   SYNCLOOP,X    ;[4]get low-order byte of a SYNCLOOP instruction
          EOR   #1            ;[2]flip its low bit
          STA   SYNCLOOP,X    ;[5]update low-order byte
          BNE   SYNCLOOP      ;[3]
          RTS
;
;* Scrub high bits out of hires memory
;
HISCRUB   LDA   #$20
          STA   HGRPAGE       ;Set HGR page address
          STA   A1H           ;Set (A1) to start address
          LDA   #$40
          STA   A2H           ;Set (a2) to end address
          LDY   #0
          STY   A1L
          STY   A2L
MASKLOOP  LDA   (A1L),Y       ; read next byte
          AND   #$7F          ; remove high bit
          STA   (A1L),Y       ; store it back
          JSR   NXTA1
          BCC   MASKLOOP
;
;* Now add a high bit to 64 bytes in a column starting at line 64
;
          LDA   #64           ; start at line 64
          STA   A1L           ; current line
          STA   A1H           ; current count
DEMASKLOOP LDA  A1L
          JSR   HPOSN
          LDY   #0
          LDA   (HBASL),Y
          ORA   #$80          ; add high bit
          STA   (HBASL),Y
          INC   A1L
          DEC   A1H
          BNE   DEMASKLOOP
          RTS
          ; on the IIgs, it is not safe for FINDLOOP to
          ; simply look for a high bit, as values scanned
          ; during HBL include 0xFF.  Instead we require
          ; an exact match of 0x80.
#endif


exit
#if _ZIP
	LDA #1
	JSR setFast	; restore accelerators
#endif
	PLP		; restore IRQs
theend	RTS


#if SATHER_WINDOW
	; slew back 192-X lines-60 cycles
backX	PHA		; 3	preserve regs
	TXA		; 2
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
	PLA		; 4
	TAX		; 2
	PLA		; 4
	RTS		; 6	=16900 -2 +53 =16951 (-79 cycles)
#endif


init	JSR getSys	; BASIC shell checks sysID
#if SATHER_SPLIT || SATHER_WINDOW
	BIT sysGS
	BMI theend	; sysHz is dynamic
	JSR initVPR	; init vaporlock
	PHP
	JSR setup
	JSR syncVPR	; sync once to detect NTSC/PAL
	STA GMIXD	; restore shell HGR state
	JMP exit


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
	BIT HIRES
	BIT GFULL
	LDA #VID3A	; 2  cycle-counted but no branches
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
wait60	jsr wait48
	rts
wait48	jsr wait24
wait24	jsr wait12
#endif
wait12	rts

#if SATHER_UNDER
	; constants
initpg2	lda	#$1F	; char bits
	sta	ZEE
	lda	#$20	; space bit
	sta	ZEE+1

	; blank top line of page 2
	ldx	#39
	lda	#$00
toplp	sta	$800,x
	dex
	bpl	toplp

	; fill page 2 with underlines for the current page 1
	sta	6
	lda	#$04	; src $0400
	sta	7
	lda	#$80
	sta	8
	lda	#$08	; dst $0880 (shifted down one line)
	sta	9
	lda	#$F8	; byte count (skip screen holes)
	sta	ZEE-1

	ldx	#3
copy3	jsr	undrln
	inc	7
	inc	9
	dex
	bne	copy3

	lda	#$78	; last page
	sta	ZEE-1
	jsr	undrln

	lda	#$80
	sta	6	; src $0780
	lda	#$28
	sta	8
	lda	#$08
	sta	9	; dst $0828
	lda	#$50
	sta	ZEE-1	; last two lines
	jsr	undrln

	; flag HBL scanned memory with "$5B"s
	lda	#$10
	sta	6
	lda	#$90
	sta	8
	lda	#$14
	sta	7	; dst $1410, HBL before middle screen
	sta	9
	lda	#6	; flag count
	sta	ZEE
	lda	#24	; byte count
	sta	ZEE-1
	jsr	flagHBL

	lda	#$38
	sta	6
	lda	#$B8
	sta	8
	lda	#$14
	sta	7	; dst $1438, HBL before bottom screen
	sta	9
	jsr	flagHBL

	lda	#$60
	sta	6
	lda	#$E0
	sta	8
	lda	#$14
	sta	7	; dst $1460, HBL before VBL and top screen
	sta	9
	lda	#14	; flag count
	sta	ZEE
	lda	#32	; byte count
	sta	ZEE-1
	jsr	flagHBL
	rts

undrln	ldy	#$00
copylp	lda	(6),y
	bit	ZEE
	bne	ischar
	bit	ZEE+1
	beq	ischar
	cmp	#$20
	beq	isinvr
	lda	#$00	; space
	beq	putpg2
isinvr	lda	#$FF	; inverse space
	bne	putpg2
ischar	lda	#$AA	; gray underline
putpg2	sta	(8),y
	iny
	cpy	ZEE-1
	bne	copylp
	rts

flagHBL	ldx	#8
pagelp	lda	#$5B	; flashing left bracket
	ldy	#0
flaglp	sta	(6),y
	sta	(8),y
	iny
	cpy	ZEE
	bne	.+4
	lda	#$00
	cpy	ZEE-1	
	bne	flaglp
	inc	7
	inc	9
	dex
	bne	pagelp
	rts
#endif

#if QKUMBA_JSRC050
shadTXT	CLC		; shadow text page2, like FF/A992
	HEX 8B		; PHB
	HEX FB		; XCE		c=1
	HEX C2 30	; REP #$30
	HEX A9 FF 03	; LDA #$03FF	len-1
	HEX A2 00 08	; LDX #$0800	src
	HEX 9B		; TXY		dst
	HEX 54 E0 00	; MVN $00,$E0	src,dst banks
	HEX FB		; XCE		c=0
	HEX AB		; PLB
	RTS
#endif

#if SATHER_WINDOW
; Note that because of how the //c IRQ works, the VBL sense
; is inverted here compared to Sather's original; we sync
; to the start of VBL, not the start of active video.
; That's OK though, because we can then put the NTSC/PAL
; delay into the main loop, right after the sync.

; 1 MHz cycle-exact (high latency) sync via //e,IIgs C019 VBL
; (this is similar to Sather's "Little Text Window"...)
syncVBL	SUBROUTINE
	SAMEPAGE syncVBL,endIRQ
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
	TYA		; 2
	BPL .+2		; 2  3	-1 cycle on IIgs
endVBL	bit ZEE		; 3
	RTS		; 6	+14 to HPOS$50

; 1 MHz cycle-exact (high latency) sync via //c C019 VBL IRQ
; (this aligns exactly with C019 VBL...)
syncIRQ SUBROUTINE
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
endIRQ	STA VBLDIS	; 4	stop IRQ
	STA IOUDIS	; 4	reset VBLINT (and paddles)
	; now at HPOS$4A on line 192
	RTS		; 6	+14 to HPOS$50
#endif

setup
	SEI		; cycle-counting, no IRQs
#if _ZIP
	LDA #0
	JSR setFast	; disable accelerators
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
