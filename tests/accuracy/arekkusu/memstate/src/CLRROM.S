	processor 6502	; simple test harness
	seg program	; (c) arekkusu 2026
	org $6000	; written in 8bitworkshop/dasm

	MAC SAMEPAGE
	IF >{1} != >{2}
	ERR
	ENDIF
	ENDM

_SYS	equ 1		; sys id

ZEE	equ $EE		; ZP unused
MSLOT	equ $07F8	; C800 owner
SLOTCX	equ $C006	; peripheral ROM
INTC3	equ $C00A	; internal 80col
RDCXROM	equ $C015	; bit7=peripheral ROM enabled
RDC3ROM	equ $C017	; bit7=peripheral ROM enabled (see TN.GSOS.02)
ROMBANK equ $C028	; c :toggle bank
LANGSEL equ $C02B	; gs:bit4=50Hz
SLTROM	equ $C02D	; gs:bit7-1=slot ROM
VPOS	equ $C02E	; gs:VPOS hi 8 bits +$100, wraps during VBL at $200
HPOS	equ $C02F	; gs:VPOS lo 1 bit, HPOS $[0, 40..7F]
CYAREG	equ $C036	; gs:bit7=speed
SNIFF	equ GRAFX
GRAFX	equ $C050
GTEXT	equ $C051
HIRES	equ $C057
GFULL	equ $C052
GMIXD	equ $C053
PAGE1	equ $C054
PAGE2	equ $C055
CLRROM	equ $CFFF

SYSID	equ $FBB3	; by convention:
SYSC0	equ $FBC0	; UPPERCASE ops: functional
SYSRM	equ $FBBF	; lowercase ops: pad timing
SYSGS	equ $FE1F


; CFFF CLRROM floating bus interaction, arekkusu 2026
;
; inspect CFFX bus relinquish decoding
; inspect CFFF reading ROM or floating bus
;
; * Xdrive    disables on CFFC and returns floating bus
; * Grappler+ disables on CFF0 and returns 00/FF (version 3.1) or FF (version 3.3)
; * SSC II    disables on CF00 and returns FF
; * Videx     disables on CE00 and returns floating bus
; * SoftSP    disables on CFF0 and returns floating bus
; * Liron     disables on CFFE and returns FF
;
args	equ $0300
;i: 0=slot/int/bank, 1=slot#
;o: 2-3=rm_max, 4-5=fb_min, 6-17=C800..03, Cxxx..CFFF reads
	; init entrypoint
	JMP init

	; test entrypoint
	PHP
	SEI		; no IRQs while switching ROM
	BIT HIRES	; setup for floating bus
	BIT GFULL
	BIT GRAFX	; HGR floating bus readback

	; only toggle ROMBANK on //c or IIgs
	LDA #2
	CMP args
	BNE .+5
	STA ROMBANK	; toggle aux bank

	; only toggle SLTROM on IIgs
	BIT sysGS
	BPL chk2E
	LDA SLTROM	; backup
	PHA
	LDX #0		; all internal
	LDA args
	BNE .+4
	LDX #$FF	; all peripheral (slot 3 too)
	STX SLTROM

	; only toggle internal ROM on //e or IIgs
chk2E	LDA #6
	CMP sysID	; //+ no internal
	BNE selSLOT
	LDA sysID+1	; //c always internal
	BEQ selSLOT

selINT	LDA RDC3ROM	; backup (could be on if user has 80col card)
	ROL
	ROL
	AND #1
	PHA
	LDA RDCXROM	; (IIgs HWRef is backwards: on after C007)
	ROL
	ROL
	AND #1
	PHA
	LDX #0
	LDA args
	BEQ .+3
	INX
	STA SLOTCX,X	; select peripheral/internal
	TXA
	EOR #1
	TAX
	STA INTC3,X	; select peripheral/internal slot3

selSLOT	LDA args+1
	AND #$07
	ORA #$C0
	STA readROM+2
	BIT CLRROM
	LDX #0		; src
	STX args+2	; init rm_max
	STX args+3
	LDY #$FF	; dst
	STY args+4	; init fb_min
	STY args+5
	INY
	LDA #$C8	; head four bytes
	STA fltRd+2
headlp	JSR readROM
	CPY #4
	BNE headlp
	LDX #$F8	; tail eight bytes
	LDA #$CF
	STA fltRd+2
taillp	JSR readROM
	CPY #12
	BNE taillp

	LDA args+2
	ORA args+3	; done if no ROM
	BEQ endSLOT
	LDX args+5
	INX		; done if no FB
	BEQ endSLOT

	; search for relinquish point
	LDX #$F8	; real tail
search	LDA fltRd+2
	CMP args+5
	BNE found
	CPX args+4
	BNE found
	; keep searching while fb_min == our lowest search point
	LDY #12		; temp tail
	TXA
	SEC
	SBC #8		; in steps of 8
	TAX
	BCS .+5
	DEC fltRd+2
	JSR readROM
	DEX
	JMP search
found	CPY #12		; initial tail
	BEQ rescan
	; cards probably relinquish on power-of-two address, but
	; do linear scan of final tail for general case
finllp	JSR readROM
	CPY #20
	BNE finllp
	; re-scan the found relinquish point into the real tail
rescan	LDA args+5
	STA fltRd+2
	LDX args+4
	LDY #4
reallp	JSR readROM
	CPY #8		; four bytes at relinquish point, and
	BNE reallp	; four bytes from CFFC..CFFF

	; only restore ROMBANK on //c or IIgs
endSLOT	LDA #2
	CMP args
	BNE .+5
	STA ROMBANK	; re-toggle aux bank

	; only restore internal ROM on //e or IIgs
	LDA #6
	CMP sysID	; //+ no internal
	BNE rstSLOT
	LDA sysID+1	; //c always internal
	BEQ rstSLOT
	PLA
	TAX
	STA SLOTCX,X	; restore peripheral
	PLA
	TAX
	STA INTC3,X	; restore internal slot3

	; only restore SLTROM on IIgs
	BIT sysGS
	BPL .+6
	PLA
	STA SLTROM	; restore

rstSLOT	LDA MSLOT
	AND #$07
	BEQ done
	ORA #$C0
	STA rstorA+2
	BIT CLRROM
rstorA	BIT $C100	; restore previous slot's ROM
	BIT $C800	; i.e. 80-column firmware

done	BIT GTEXT
	PLP		; restore IRQs
	RTS

readROM	BIT $C100	; slot X IOSEL
	BIT PAGE1
	JSR readFB	; maybe FB (and/or relinquish)
	STA args+6,Y
	BIT PAGE2
	JSR readFB	; maybe 04
	STA ZEE
	BIT PAGE1
	JSR readFB	; maybe FB
	; check for floating bus
	CMP #$FB
	BNE chkROM
	CMP ZEE
	BEQ chkROM	; actual ROM byte FB
	; lower min watermark
	LDA fltRd+2
	CMP args+5
	BCS minlo
	STA args+5
	BCC yeslo
minlo	BNE chkROM
	CPX args+4
	BCS .+5
yeslo	STX args+4	; fb_min = MIN(fb_min, fltRd,X)
	; check for ROM
chkROM	LDA ZEE
	CMP args+6,Y
	BNE readEnd
	; raise max watermark
	LDA fltRd+2
	CMP args+3
	BCC readEnd
	STA args+3
	BNE yeshi
	CPX args+2
	BCC readEnd
yeshi	STX args+2	; rm_max = MAX(rm_max, fltRd,X)
readEnd	INX
	INY
	RTS

init	JSR getSys	; BASIC shell checks sysID
	LDA #$04	; "04" to detect floating bus
	LDX #$40	; (avoid common 00/FF ROM values)
	STX ZEE-1
	LDX #$5F
	JSR clrHGR
	LDA #$FB	; "FB" to detect floating bus
	LDX #$20
	STX ZEE-1
	LDX #$3F
	JSR clrHGR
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
fltRd	LDA $C800,X	; read ROM or floating bus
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
