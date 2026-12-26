	processor 6502	; (c) arekkusu 2025
	seg program	; written in 8bitworkshop/dasm
	org $6000

	MAC SAMEPAGE
	IF >{1} != >{2}
	ERR
	ENDIF
	ENDM

_SYS	equ 1		; sys id

ZEE	equ $EE		; ZP unused
VPOS	equ $C02E	; gs
HPOS	equ $C02F	; gs
CYAREG	equ $C036	; gs:bit7=speed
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

; Softswitch scan test, arekkusu 2025
;
; read IO locations to detect floating bus
;
; This is looped from a BASIC shell.
; It reads all softswitches from C000 to C08F: displays the current value,
; and indicates (via a second INVERSE value) if the switch reads the floating
; bus.  Should be deterministic on a ][+, but later Apples have a few switches
; which change dynamically (C019, C02E, etc), these will be FLASHING.

args	equ $0300
;i: 0=test 1=key
;o: 2=res
	PHP
	SEI

	BIT HIRES	; setup for floating bus
	BIT GFULL
	BIT PAGE1
	BIT GRAFX	; HGR floating bus readback

	LDY args+0	; starting test
	LDX args+1	; key
	LDA testlo,Y	; jump table
	STA ZEE
	LDA testhi,Y
	STA ZEE+1
	JMP (ZEE)

exit	STA args+2	; result
	BIT GTEXT
	PLP
	RTS

	; test index jump table
testhi	DC >init,>scan
testlo	DC <init,<scan

init	TXA
	JSR clrHGR	; fill HGR with arg (0, FF)
	JSR getSys
	JMP exit

; Reading the floating bus is undocumented (by Apple)
; but well-defined on !IIgs (see Jim Sather): the active
; HGR video is redundantly scanned out during HBL/VBL,
; usefully including the UNUSED8 screen holes. The IIgs
; works differently; WAR by waiting for active scanout.

scan	BIT sysGS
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

	; restore sanity
	CPX #$20	; ROMBANK
	BCC nop1
	CPX #$30
	BCS nop1
	LDA $C000,X	; re-toggle bank

	; Restore annunciator state to match Autostart ROM,
	; i.e. AN0 and AN1 cleared, AN2 and AN3 set @FA6F
	; a useful MAME watchpoint is:
	; wp C058,8,rw,,{ printf "AN%d=%d @%04x, IOUDIS=%d", (wpaddr-C058)/2, wpaddr&1, PC, b@C0FE>>7; g }
nop1	CPX #$59
	BNE nop2
	LDY $C058	; re-clear AN0
nop2	CPX #$5B
	BNE nop3
	LDY $C05A	; re-clear AN1
nop3	CPX #$80	; LC
	BCC nop4
	LDY $C081
	LDY $C081	; LC r=ROM, w=bank2
nop4	JMP exit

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
	CMP #$60
	BEQ .notgs
	LDA CYAREG
	AND #$80	; system speed = fast?
	LSR
	ORA #$80	; high bit set on IIgs
	STA sysGS
	JSR SYSGS	; Y=ROM, >01 = page2 shadow
.notgs	STY sysID+2
	LDA #0		; kudos: Ullrich von Bassewitz, 1999
	HEX 1A		; nop     on 6502,  INC     on 65c02
	BEQ .notc	; EB on 6502 is SBC, not nop...
	HEX EB 3A	; nop DEC on 65c02, XBA DEC on 65816
	HEX EB 1A	; nop INC on 65c02, XBA INC on 65816
.notc	ORA sysGS	; 0=6502, 1=65c02, 2=65816
	STA sysGS	; gs/fast/...../CPU
	RTS
#endif ; _SYS
