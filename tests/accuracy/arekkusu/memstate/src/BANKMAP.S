	processor 6502	; (c) arekkusu 2026
	seg program	; written in 8bitworkshop/dasm
	org $6000

_SYS	equ 1		; sys id

ZEE	equ $EE		; ZP unused

LANGSEL equ $C02B	; gs:bit4=50Hz
CYAREG	equ $C036	; gs:bit7=speed

SYSID	equ $FBB3
SYSC0	equ $FBC0
SYSRM	equ $FBBF
SYSGS	equ $FE1F


; BANKMAP, arekkusu 2026
;
; dump first byte of each memory bank, and measure noise
; (to verify RAM/expansion/ghost/floating bus/FF/ROM map)
;
; this depends on the ROM's boot-time ram size detection,
; so it has to run shortly after boot (not i.e. from GS/OS)
;
	; init entrypoint
	JMP getSys

	; test entrypoint
sysRAM	equ $3CA

	; machine-specific constants
	LDX #$02
	LDY #$FE
	HEX 9C		; STZ
	DC.W SMCunmp+1
	LDA sysID+2
	CMP #3
	BCC wrcnst
	DEC SMCunmp+1	; float high (TTL input?)
	LDX #$10
	LDY #$FC
wrcnst	STX $6		; first exp RAM bank
	STY $7		; first mbd ROM bank

	; number of 64K banks in machine, not including $E0/E1
	HEX AF 24 16 E1	; LDA $E11624, ROM1 or ROM3
	BNE .+6
	HEX AF 1A 16 E1	; LDA $E1161A, ROM0
	STA sysRAM

	; construct expectations
	CLC
	SBC $6		; number of exp banks (or -1)
	STA ZEE
	LSR
	TAX
	LSR
	TAY
	LSR
	LSR
	ORA ZEE
	STA ZEE
	TYA
	ORA ZEE
	STA ZEE
	TXA
	ORA ZEE
	STA sysRAM-1	; fast banks rounded up to POT-1 (mask)
	SEC
	ADC $6
	STA ZEE		; first ghost bank

	LDX #2
lpflt	TXA		; default to floating bus bank
	STA $2200,X
	INX
	BNE lpflt

lpcmp	TXA
	EOR #$FF	; boot-time complement detection
	STA $2200,X
	INX
	CPX sysRAM
	BNE lpcmp
	
	BIT sysRAM-1
	BMI endexp	; no exp banks, so no ghosting

	LDA sysID+2
	CMP #3
	BCC doghst	; ROM1 reads floating bus for unmapped

	LDA #$FF	; unmapped bank
	LDX #$F0
unROM	STA $2200,X
	INX
	CPX $7
	BNE unROM

	LDX sysRAM
	BMI endexp
unRAM	STA $2200,X
	INX
	BPL unRAM

doghst	LDX ZEE
	BMI endexp
lpghst	TXA
	SEC
	SBC $6
	AND sysRAM-1
	CLC
	ADC $6
	TAY
	LDA $2200,Y	; exp bank
	CPY sysRAM
	BCC wrghst
	TXA		; ROM1 reads floating bus for unmapped
SMCunmp	ORA #$FF	; float high on ROM3
wrghst	STA $2200,X	; POT ghost
	INX
	BPL lpghst
	
endexp	LDA $0000	; mandatory banks
	STA $2200
	HEX AF 00 00 01	; LDA $010000
	STA $2201
	HEX AF 00 00 E0	; LDA $E00000
	STA $22E0
	HEX AF 00 00 E1	; LDA $E10000
	STA $22E1
	LDX $7
lpROM	STX SMCROM+3
SMCROM	HEX AF 00 00 FC	; LDA $FC0000
	STA $2200,X
	INX
	BNE lpROM

	; read each bank 100 times, tracking noise
	LDY #100
lpchk	LDX #0
lpbnk	STX SMCbnk+3

#if 0			; avoid video bus noise...?
VPOS	equ $C02E	; gs:VPOS hi 8 bits +$100, wraps during VBL at $200
HPOS	equ $C02F	; gs:VPOS lo 1 bit, HPOS $[0, 40..7F]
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
#endif

SMCbnk	HEX AF 00 00 00	; LDA $000000
	CPY #100
	BEQ first
	CMP $2000,X
	BNE noise
cont	INX
	BNE lpbnk
	DEY
	BNE lpchk
	RTS
first	STA $2000,X
	HEX 9E 00 21	; STZ $2100,X
	BEQ cont
noise	INC $2100,X	; tally noise
	STX ZEE
	CMP ZEE
	BNE cont	; discard noise
	STA $2000,X	; keep floating bus
	BEQ cont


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
;	LDX #0		; NTSC/PAL unknown
	CMP #$60
	BEQ .notgs
	LDA CYAREG
	AND #$80	; system speed = fast?
	LSR
	ORA #$80	; high bit set on IIgs
	STA sysGS
	JSR SYSGS	; Y=ROM, >01 = page2 shadow
;	LDX #6		; NTSC
;	LDA LANGSEL	; query here for test setups
;	AND #$10	; (and re-query each syncBeam)
;	BEQ .notgs
;	LDX #$85	; PAL high bit set
.notgs	STY sysID+2
;	STX sysHZ	; 0=unknown, determine via syncVPR
	LDA #0		; kudos: Ullrich von Bassewitz, 1999
	HEX 1A		; nop     on 6502,  INC     on 65c02
	BEQ .notc	; EB on 6502 is SBC, not nop...
	HEX EB 3A	; nop DEC on 65c02, XBA DEC on 65816
	HEX EB 1A	; nop INC on 65c02, XBA INC on 65816
.notc	ORA sysGS	; 0=6502, 1=65c02, 2=65816
	STA sysGS	; gs/fast/...../CPU
	RTS
#endif ; _SYS
