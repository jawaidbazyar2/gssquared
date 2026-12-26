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
MONOC	equ $C021	; gs:w 7=monocolor (composite only)
LANGSEL equ $C02B	; gs:bit4=50Hz
VPOS	equ $C02E	; gs:VPOS hi 8 bits +$100, wraps during VBL at $200
HPOS	equ $C02F	; gs:VPOS lo 1 bit, HPOS $[0, 40..7F]
CYAREG	equ $C036	; gs:bit7=speed
GRAFX	equ $C050
GTEXT	equ $C051
HIRES	equ $C057
GFULL	equ $C052
GMIXD	equ $C053
PAGE1	equ $C054
PAGE2	equ $C055

SYSID	equ $FBB3
SYSC0	equ $FBC0
SYSRM	equ $FBBF
SYSGS	equ $FE1F


; MUSTBE0 I/O grabbag, arekkusu 2026
;
; verify "reserved, must be zero" bits work like hardware
;
; This checks all the I/O with "must be zero" bits in the IIgs Firmware Ref
; (some of them are forced to zero on write)
; (some of them are forced to one on read!)
; (some of them allow read/write normally!)
;
args	equ $0300
; 0: read values
;16: floating bus flags
;32: error bitmasks
	; init entrypoint
	JMP init

	; test entrypoint
	PHP
	SEI		; no IRQs while changing regs
	BIT HIRES	; setup for floating bus
	BIT GFULL
	BIT GRAFX	; HGR floating bus readback

	; MONOC is not readable (returns floating bus)
	; however the BRAM is mirrored at E1/02C0, and
	; Color/Mono is stored at BRAM $18, so we can
	; retrieve the user's CDA Display preference...
	HEX AF D8 02 E1	; LDAL $E102D8
	ROR		; c=1 if mono
	ROR		; backup mono
	PHA

	; data-driven loop
	LDX #0
testlp	LDY regs,X
	BEQ done	; zero terminator
	JSR readIO	; LDA $C000,Y (and verify floating bus)
	STA args,X	; save

	EOR regex,X	; (zero, except for C03C)
	AND regro,X	; check expected bits
	STA args+32,X

	LDA regwo,X
	BMI testwr	; skip floating bus cases
	LDA args,X
	EOR regex,X
	AND regwo,X	; (zero, except for C03C)
	ORA args+32,X
	STA args+32,X

testwr	LDA regwo,X
	ORA regro,X
	EOR args,X	; flip wo and ro bits
	STA $C000,Y	; try writing
	LDA $C000,Y
	EOR args,X
	AND regro,X	; did anything change?
	ORA args+32,X
	STA args+32,X

	; (since C03C volume is write-only, this will incorrectly
	; restore it to max-volume.  It will fix itself though
	; after you Ctrl-G once from BASIC or the Monitor.)
	LDA args,X	; restore
	STA $C000,Y
	INX
	BPL testlp

done	PLA		; restore mono
	STA MONOC
	BIT GTEXT
	PLP		; restore IRQs
	RTS

	; note that C035 and C036 work normally, despite the Firmware Ref
regs	HEX 21 23 29 2B 2D 31 32 34 35 36 3C 41 00 00 00 00
regwo	HEX FF 00 00 00 00 00 FF 00 00 00 0F 00 00 00 00 00 ; write-only bits
regro	HEX 00 08 1E 07 09 3F 00 10 00 00 10 E0 00 00 00 00 ; read-only bits
regex	HEX 00 00 00 00 00 00 00 00 00 00 1F 00 00 00 00 00 ; expected bits

readIO	LDA #0
	STA args+16,X
	STA args+32,X
	BIT PAGE2
	JSR readFB	; maybe 04
	STA ZEE
	BIT PAGE1
	JSR readFB	; maybe FB
	CMP #$FB	; check for floating bus
	BNE notFB
	CMP ZEE
	BEQ notFB	; actual value FB
	DEC args+16,X	; signal FB
notFB	RTS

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

readFB	SEC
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
fltRd	LDA $C000,Y	; read I/O or floating bus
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
