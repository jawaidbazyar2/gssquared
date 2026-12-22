	processor 6502	; (c) arekkusu 2026
	seg program	; written in (the increasingly
	org $6000	; ill-suited) 8bitworkshop/dasm

	MAC SAMEPAGE
	IF >{1} != >{2}
	ERR
	ENDIF
	ENDM

_SYS	equ 1		; sys id

ZEE	equ $EE		; ZP unused
S80OFF	equ $C000	; e :w
S80ON	equ $C001	; e :w
RAMRD	equ $C002	; e :w main 48k
AUXRD	equ $C003	; e :w aux  48k
RAMWRT	equ $C004	; e :w main 48k
AUXWRT	equ $C005	; e :w aux  48k
SLOTCX	equ $C006	; e :w peripheral ROM
STDZP	equ $C008	; e :w main zp/stack/LC
AUXZP	equ $C009	; e :w aux  zp/stack/LC
RDCXROM	equ $C015	; e :bit7=peripheral ROM enabled
RDS80	equ $C018	; e :bit7=80STORE
ROMBANK equ $C028	; c :toggle bank
NEWVID	equ $C029	; gs:bit0=bank latch
SLTROM	equ $C02D	; gs:bit7-1=slot ROM
SHADOW	equ $C035	; gs:bit6=I/O inhibit
CYAREG	equ $C036	; gs:bit7=speed
GRAFX	equ $C050
GTEXT	equ $C051
HIRES	equ $C057
GFULL	equ $C052
PAGE1	equ $C054
PAGE2	equ $C055
STATER	equ $C068	; gs
ROMIN	equ $C082	; r :read ROM, write-protect LCBNK2
LCBANK2	equ $C083	; rr:r/w LCBNK2
MSLOT	equ $07F8	; slot owning C800
CLRROM	equ $CFFF	; release C800

SYSID	equ $FBB3
SYSC0	equ $FBC0
SYSRM	equ $FBBF
SYSGS	equ $FE1F

; Memory state interactions, arekkusu 2026
;
; Verify all legacy memory banking behavior:
; * C08x ][+ Language Card
; * C00x //e aux memory, 80STORE precedence
; * C02x //c ROMBANK
; And new interactions on the IIgs:
; * bank 00/01 E0/E1 independent LCs
; * ROM 1/3 ROMBANK behavior
; * C068 bit mirroring, LC writability
; * C029 bank LSB latching
; (C035 shadowing is *not* part of this test, see SHADOW)
;
;
; A matrix of banked addresses are tested, with:
; * a header row showing three address columns per bank
; * state rows toggling banking
; Each matrix cell shows two bytes from address, which are:
; * a unique RAM marker hashed from bank,address
; * or ROM content (machine- and slot card-specific)
;
; For example:
;           00/            01/              <bank
;           0000_0200_D000_0000_0200_D000   <header
; ALTZP 0   0102 0304 D1D2 1112 1314 D2D3   <state OFF
;       1   1112 0304 D2D3 1112 1314 D2D3   <state ON
;
; The addresses are chosen for positive and negative testing;
; ALTZP *should* affect the zero page and LC memory,
; but *not* affect the other 48K memory.
;
; The state rows chosen here only provide sparse coverage of
; the 256 possible C068 values (plus 80STORE interaction), in
; particular AUXWRT is not meaningfully tested independently
; of AUXRD. 
;
; The 00/ bank shows the behavior as it would be visible
; to a 6502 with banked 16-bit addressing.  The 01/ bank
; always shows the aux memory (forcing banking state.)
;
; Results are self-checked and any failures are FLASHING.
; Floating Bus reads are shown in INVERSE.
;
; The IIgs uses 80-column mode to additionally show
; banks E0/ E1/ and (as a content reference) FF/ ROM.
; Here failures are INVERSE, and Floating Bus is lowercase.
; Each header row also shows the C068 bits being mirrored.
;
; The IIgs forces the data bank register to the destination
; bank when setting up the unique RAM markers.  When verifying
; the addresses with the test state, different bank latching
; state is used; the entire test sequence is run twice:
;             data bank register   C029 bank latching
;   1st pass: 00/ 00/ E0/ E0/ FF/  on (but unused)
;   2nd pass: 00/ 01/ E1/ E1/ FF/  off for E0 only
; .: the first pass verifies the AUX switch state like a //e,
; the second pass verifies that C068 state works, odd data banks
; work, and that disabling C029 bank latching forces bank E1 to E0.
; The BASIC shell checks results from both passes for errors.
;
; Finally, additional tests verify the LC writability,
; and (on the IIgs) the MegaII IRQ ROM banking.
;
;
; Documentation:
; * Apple IIgs Hardware Reference pg 40, Table 3-2,
; but note the corrections in Apple IIgs Technical Note #30.
; N.B. the same table warns to never change bit 1 ROMBANK.
; * Apple IIgs Firmware Reference pg 289, note about using
; C083 to write-enable LC before changing C068.  The actual
; hardware behavior is that C068 preserves r/o or r/w state.
;
; Documentation errors:
; * HWRef pg 90 Table 4-17 and pg 91 Table 4-18 have the
; description of bit 0 bank latching backwards: Table 4-17
; says "0  0  Enable bank latch.  If this bit is 1...";
; the text describes the behavior for when bit 0 is on,
; but is positioned in the table for when bit 0 is off.
; The actual hardware behavior is that the data bank LSB
; selects between E0/E1 only when C029 bit 0 is on (see
; also "Mega II auxiliary memory bank access" pg 16.)
; N.B. Apple IIgs Firmware Reference pg 281 warns to never
; change this bit.
; * Internet lore (such as MG's Apple II I/O page) describes
; C028 as toggling the ROM bank visible at $D000-$FFFF.  The
; actual hardware behavior toggles $C000-$FFFF, including
; the internal slot, expansion, and Mega II IRQ ROM, in banks
; 00/01/E0/E1 (but not direct ROM access in banks FE/FF.)
; Also the state is reflected in C068 on both ROM1 and ROM3,
; even though the actual banking behavior is removed on ROM3.
;
tmp	equ $0300
;tmp:    0..15 bank.addr marker
;       16..47 address backup
;       48..65 addr high byte
rslt	equ $7000
;rslt:  [header: 1/3/28 set/error/unused bits, 28 byte address] \ 22 rows
;	[addrs : 4 byte error mask, 28 byte readback]           / (IIgs x2)
;	[2 byte FF/8078, FF/C078, ROMBANK/C078, 00/C078] (IIgs only)
;	[2 bytes IIe  LC rorw]
;	[2 bytes IIgs LC rorw]

	; init entrypoint
	JMP init

	; DP-accessible state
dpGS	equ $FA		; 7=sysGS, 1=force bank low bit
dpFB	equ $FB		; floating bus flag
dpB2	equ $FC		; bank backup
dpSR	equ $FD		; C068 statereg

	; test entrypoint
test	PHP
	SEI		; no IRQs while switching ROM
	BIT GRAFX	; HGR floating bus readback

	; only toggle SLTROM and 80STORE on IIgs
	LDA sysGS
	AND #$80
	STA dpGS
	BPL dotest
	LDA SLTROM	; backup
	PHA
	LDX #$FF	; all peripheral (slot 3 ignored)
	STX SLTROM
	LDA RDS80	; backup
	PHA
	STA S80OFF	; use PAGE2 normally
	LDA #0
	STA bnklim+0
	LDA #16
	STA bnklim+1

dotest	LDA #>rslt
	STA cpybyte+2
	LDY #0		; dst Y
lptest	LDX #16		; init ROM lookaside to zero
	LDA #0
lpzero	STA tmp+$4F,X
	DEX
	BNE lpzero	; src X=0
	STX $9		; SR counter

	JSR cpyhead	; ZP/S
	JSR rdaddrs
	JSR restore

	JSR cpyhead	; PAGE2
	JSR rdaddrs
	JSR rdaddrs
	JSR rdaddrs
	JSR rdaddrs
	JSR rdaddrs
	JSR rdaddrs
	JSR rdaddrs
	JSR restore

	JSR cpyhead	; LC
	JSR rdaddrs
	JSR rdaddrs
	JSR rdaddrs
	JSR restore

	JSR cpyhead	; I/O
	JSR rdaddrs
	JSR rdaddrs
	JSR rdaddrs
	JSR restore

	BIT dpGS
	BPL rstSLOT
	BVS endtest	; IIgs runs test twice
	LDA #$40
	HEX 04		; TSB
	DC dpGS
	BEQ lptest

	; only restore SLTROM and 80STORE on IIgs
endtest	JSR getmega
	PLA
	ROL
	ROL
	AND #1
	TAX
	STA S80OFF,X	; restore
	PLA
	STA SLTROM	; restore

rstSLOT	JSR rorwLC
	LDA MSLOT
	AND #$07
	BEQ rstTXT
	ORA #$C0
	STA SMCslot+2
	BIT CLRROM
SMCslot	BIT $C100	; restore previous slot's ROM
	BIT $C800	; i.e. 80-column firmware

rstTXT	BIT GTEXT
	PLP		; restore IRQs
	RTS


	; LC/main/aux RAM state for markers
bnkSR	HEX 04 04 B4 04 00 00 00 B0 B0 B0 00 00 00 00 00 00 09 09
	; LC, main, aux, shadow, ROM (unrolled)
banks	HEX E1 E0 01 00 00 00 00 01 01 01 E0 E0 E0 E1 E1 E1 FF FF
	; addresses grouped into four interacting C068 sections
probe	HEX 80 00 02 D0 90 B0	; b7	ZP/S,LC
	HEX 70 04 20 40 81 88	; b654	page2
	HEX 0C C1 D0 F0 D0 F0	; b32	LC
	HEX 03 C1 C8 D0 C1 C8	; b10	I/O
	; bit-marching rows (default is 0C: RDROM, r/o LCBNK2)
c068s	HEX 00 80 00 40 20 60 30 70 30 40 00 08 04 0C 08 0A 09 0B
	; remap c068 ROMIN/LCBNK2 to r/w C08x switches
LCbnk	HEX 8B 83 89 81
	; machine-specific legal bank iteration limits
bnklim	HEX 03 07
	; unState temp, while re-shuffling AUXZP
axysav	DS  3


; critical section run from aux ram, or with ALTZP or B=FF --->>>

; Reading the floating bus is undocumented (by Apple)
; but well-defined on !IIgs (see Jim Sather): the active
; HGR video is redundantly scanned out during HBL/VBL,
; usefully including the UNUSED8 screen holes. The IIgs
; works differently; WAR by waiting for active scanout.

readFB	JSR doState	; requires addr counter in $7
	SEC
SMCbcs	BCS SMCrd	; SMC'd sysGS
	SAMEPAGE waitV,SMCrd
waitV	HEX AF2EC0E0	; LDAL $E0C02E VPOS
	SBC #$80	; > $100, > 1 after  VBL
	CMP #$5C	; < $1BC, > 4 before VBL
	BCS waitV	; IIgs wait for active video
	SEC
waitH	HEX AF2FC0E0	; LDAL $E0C02F HPOS
	ASL
	SBC #$AD	; > $56, > 1 after  HBL @ 16  MHz
	CMP #$28	; < $6A, >12 before HBL @ 0.5 MHz
	BCS waitH	; IIgs wait for active video
	; we purposely avoid (DP),Y here
SMCrd	LDA $8000,X	; read (maybe floating bus)
	JSR unState
	RTS

doState	PHA
	TXA
	PHA
	LDX $7
	LDA banks,X
	STA dpB2

	; Before toggling AUX state, we must ensure that required
	; stack, variables, and self-modifying code are mirrored.
	; On a ][+, the AUX switches no-op, so this is harmless.
	; However there is the awkward case of a //e with a std80 card;
	; in that case the 1K of AUX memory is mirrored throughout the
	; AUX 64k address space, which may not be safe if SMC code
	; locations collide with ZP or stack.  So, skip it.
	LDA bnklim+0	; 00/02/03
	CMP #3
	BEQ skipaux

	TSX		; mirror one stack frame to aux
	LDA $103,X
	STA AUXZP
	STA $103,X
	STA STDZP
	LDA $104,X
	STA AUXZP
	STA $104,X
	STA STDZP
	PLA		; mirror locals to aux
	TAX
	PLA
	STA AUXZP
	PHA
	TXA
	PHA
	STA STDZP
	LDA dpGS	; mirror dp variables to aux
	LDX dpB2
	STA AUXZP
	STA dpGS
	STX dpB2
	STA STDZP
	LDA SMCrd+2	; mirror SMC to aux
	LDX SMCpt+2
	STA AUXWRT
	STA SMCrd+2
	STX SMCpt+2
	STA RAMWRT

skipaux	LDA dpSR
	BIT dpGS	; v=second pass
	BVC decode
	LDX $C081	; write-enable LC before banking
	LDX $C081
	STA STATER	; direct path
	BVS doBank

decode	LSR		; decode each bit
	BCC .+5
	STA SLOTCX+1	; INTCXROM
	LSR
	BCC .+5
	STA ROMBANK	; toggle aux
	AND #$03
	TAX
	LDA LCbnk,X
	TAX
	LDA $C000,X	; ROMIN/LCBNK combo
	LDA $C000,X	; (write-enable)
	LDA #$20
	BIT dpSR	; nvz
	BEQ .+8
	STA AUXWRT
	STA AUXRD
	BVC .+5
	STA PAGE2
	BPL doBank
	STA AUXZP

doBank	LDA dpGS
	BPL enddo
	LSR		; c=marker setup
	LDA dpB2
	BCS gotBank	; use bank low bit as-is

	BIT dpGS
	BVC chklow	; second pass
	CMP #$E0
	BNE gotBank	; use bank low bit as-is
	HEX 9C 29 C0	; STZ NEWVID disable bank latching
	LDA #$E1	; force E0 to E1
	BNE gotBank

chklow	CMP #$FF	; don't change FF to FE
	BEQ gotBank
	AND #$FE	; ignore low bit (rely on AUX switches)
gotBank	PHA
	HEX AB		; PLB
enddo	PLA
	TAX
	PLA
	RTS		; mirrored stack frame

unState	BIT dpGS	; nv
	BPL endun
	PHA
	LDA #0		; restore bank before softswitches
	PHA
	HEX AB		; PLB
	LDA #1
	STA NEWVID	; restore bank latching
	PLA
endun	STA RAMWRT	; restore default state
	STA RAMRD
	STA PAGE1
	BIT ROMIN	; default ROM, r/o LCBANK2

	; on a //e with std80, we won't have had AUXZP
	STA axysav+0
	STX axysav+1
	STY axysav+2
	TSX		; mirror one stack frame to main
	LDA $101,X
	LDY $102,X
	STA STDZP
	STA $101,X
	TYA
	STA $102,X

	LDA #02
	BIT dpSR
	BEQ .+5
	STA ROMBANK	; toggle main
	STA SLOTCX

	LDA axysav+0
	LDX axysav+1
	LDY axysav+2

	RTS		; mirrored stack frame

putbyte	JSR doState
SMCpt	STA $8000,X	; put (maybe ROM or write-protected LC)
	JSR unState
	RTS

	; C068 bit softswitch equivalences
	;   ZP P2 RD WT RA B2 BK CX
srBit	HEX 80 40 20 10 08 04 02 01
srRDs	HEX 16 1C 13 14 12 11 00 15 ; (ROMBANK doesn't have a RD)
	;    w rw  w  w r  r  rw  w
srONs	HEX 89 D5 83 85 00 02 A8 87 ; (RDCXROM is wrong in IIgs HW Ref)
srOFFs	HEX 88 D4 82 84 02 0A A8 86 ; (RDLCRAM inverts RDROM)
	; (high bits inverted here for indexed false-reads)
mirDBUG	equ $7700

	; verify C068 bit mirroring
mirror	BIT sysGS
	BMI .+5
	LDA #$80	; mark header
	RTS
	STA ZEE		; test mask for this header
	LDA STATER
	PHA		; backup

	HEX DA 5A 64 EF	; PHX, PHY, STZ ZEE+1
	LDY #7
lpmir	LSR ZEE
	BCC nxtmir
	LDA #0		; test result accumulator

	; this loop contains critical sections; the code
	; and srBit,etc table must be copied to aux RAM

	; force ON via softswitch
	LDX srONs,Y
	BMI .+7		; read C08x, else write (can't RMW ROMBANK)
	HEX 3C 80 C0	; BIT $C080,X
	HEX 80 03	; BRA .+5
	STA $BF80,X	; (false-read occurs from BFxx)

	; verify RD ON?
	SEC		; default one
	JSR RDbit

	; verify C068 bit ON (mirror updated)?
	PHA
	LDA STATER
	EOR #$08	; (inverse RDLCRAM)
	AND srBit,Y	; z=bit
	SEC
	BNE .+3
	CLC
	PLA
	ROL		; shift in one

	; force OFF via softswitch
	LDX srOFFs,Y
	BMI .+7		; read C08x, else write (can't RMW ROMBANK)
	HEX 3C 80 C0	; BIT $C080,X
	HEX 80 03	; BRA .+5
	STA $BF80,X	; (false-read occurs from BFxx)

	; verify RD OFF?
	CLC		; default zero
	JSR RDbit

	; verify C068 bit OFF (mirror updated)?
	PHA
	LDA STATER
	EOR #$08	; (inverse RDLCRAM)
	AND srBit,Y	; z=bit
	CLC
	BEQ .+3
	SEC
	PLA
	ROL		; shift in zero

	; force ON via C068
	TAX		; (can't use stack)
	LDA srBit,Y
	CMP #$08	; (inverse RDLCRAM)
	BNE .+7
	HEX 1C 68 C0	; TRB $C068
	HEX 80 03	; BRA .+5
	HEX 0C 68 C0	; TSB $C068
	TXA

	; verify RD ON (softswitch was updated)?
	SEC		; default one
	JSR RDbit

	; force OFF via C068
	TAX		; (can't use stack)
	LDA srBit,Y
	CMP #$08	; (inverse RDLCRAM)
	BNE .+7
	HEX 0C 68 C0	; TSB $C068
	HEX 80 03	; BRA .+5
	HEX 1C 68 C0	; TRB $C068
	TXA

	; verify RD OFF (softswitch was updated)?
	CLC		; default zero
	JSR RDbit

	; expect result 00110010
	STA mirDBUG,Y	; debug output
	CMP #$32
	CLC
	BEQ .+3
	SEC
	ROR ZEE+1	; mark error
nxtmir	DEY
	BPL lpmir

	HEX 7A FA	; PLY PLX
	PLA
	STA STATER	; restore
	LDA ZEE+1
	SEC
	ROR		; mark header
	RTS

RDbit	LDX srRDs,Y
	BEQ .+5		; skip ROMBANK
	ASL $C000,X	; c=RD
	ROL		; shift in result
	RTS
endAUX
; <<<--- end critical section run from aux ram


getbyte	LDA #0
	STA dpFB	; not FB
	JSR readFB
	PHA
	CMP #$FB	; unlike SWITCHES, this only
	BNE endbyte	; detects whole-byte Floating Bus
	BIT PAGE2
	JSR readFB
	BIT PAGE1
	CMP #$04
	BNE endbyte
	LDA #$80
	STA dpFB	; flag FB
endbyte	PLA
	RTS


	; read row of addresses with state
rdaddrs	TXA
	PHA
	LSR dpGS
	ASL dpGS	; skip bank low bit
	LDA cpybyte+2
	STA SMCerr+2
	STA rderr1+2
	STA rderr2+2
	BIT CLRROM	; allow C100 to latch C800
	STY $8		; error index
	TYA
	PHA
	INY		; skip over error codes
	INY
	INY
	INY
	LDA $9
	LSR
	CMP #4		; row 8 or 9
	BNE .+5
	STA S80ON	; enable PAGE2 interaction
	LDA #2
	STA $6		; error FB counter
	LDX #4		; skip LCBNK2 extras
	STX $7		; addr counter
rdaddr	LDA tmp+48,X
	STA SMCrd+2

	LDA banks,X
	LDX #0		; force nothing
	CMP #$FF	; ROM lookaside
	BNE notFF
	BIT sysGS	; IIgs sets B instead
	BMI notRB
	LDA #$40	; ROMBANK A14 bit
	BIT SMCrd+2
	BNE notRB
	ORA SMCrd+2	; force reading via ROMBANK
	STA SMCrd+2
	LDX #$0A	; force RDROM/ROMBANK
	BNE wrora
notRB	LDX #$08	; force RDROM
	BNE wrora
notFF	LSR		; c=odd
	BCC .+4
	LDX #$F0	; force AUXZP/PAGE2/AUXRD/AUXWRT
wrora	STX SMCora+1
	LDX $9
	LDA c068s,X
SMCora	ORA #0
	BIT SMCrd+2
	BPL .+4		; never set PAGE2 on ROM
	AND #$BF	; (for Floating Bus detection)
	LDX #3
	CPX bnklim+0	; 00/02/03
	BNE .+4		; never set AUX bits on //e with std80
	AND #$0F	; (require 128k RAM)
	STA dpSR

	LDX #0
	JSR getbyte
	JSR valid8	; shift in err flag
	JSR cpybyte

	LDX #1
	JSR getbyte
	JSR valid8	; shift in err flag
	JSR cpybyte
	DEC $6
	BNE nxtaddr
	LDA #4
	STA $6
	INC $8		; next error byte

nxtaddr	INC $7
	LDX $7
	CPX #18		; advance 14 addrs
	BNE rdaddr
	INC $9		; SR counter
	STA S80OFF	; disable PAGE2 interaction

	PLA		; first error byte only uses 4 flags
	TAX
rderr1	LDA rslt,X
	LSR
	LSR
	LSR
	LSR
rderr2	STA rslt,X
	PLA
	TAX
	RTS


	; validate expectations
valid8	ASL dpFB	; c=FB
	BCC .+5
	JMP rorErr
	STX ZEE+1	; 0 or 1
	PHA		; backup original

	LDA $9		; compensate for 80STORE
	LDX #$BF	; PAGE2 inactive
	LSR
	CMP #4		; row 8 or 9
	BNE .+4
	LDX #$CF	; AUXRD/AUXWRT inactive
	STX SMCand+1

	LDX $7		; addr counter
	LDA tmp+48,X	; addr high byte
	TAX
	LDA pgSRLUT,X
	ASL
	ASL		; c=PAGE2
	AND #$04	; INTCX?
	BEQ chkPG
	LDA dpSR
	AND #$01	; INTCX off?
	BNE chkPG
	PLA
	CLC		; slot ROM, skip validate
	JMP rorErr
chkPG	BCS lutAND
	LDA #$FF	; unaffected by PG2
	STA SMCand+1
lutAND	LDA pgSRLUT,X
SMCand	AND #$FF
	AND dpSR	; bits affecting this address
	STA ZEE

	LDA pgRMLUT,X	; n=always ROM
	BMI isROM

	LDX $7
	LDA dpB2
	CMP #$FF	; RDROM forced in bank, not in pgSRLUT
	BEQ tryROM

	LDA ZEE+1
	LSR		; c=X
	PLA
	PHA
	BCC .+5
	SEC
	SBC #1		; adjust for RAM marker
	PHA

	LDA ZEE
	BEQ valcmp
	AND #$08	; RDROM?
	BEQ chklc
	PLA
tryROM	LDA tmp+48,X	; addr high byte
	TAX
	LDA pgRMLUT,X	; z=0
	JMP isROM

chklc	LDA ZEE
	AND #$04	; LCBNK2?
	BEQ auxbnk
	LDA dpB2
	BMI .+4
	ORA #2		; 00/01 -> 3,2
	AND #3		; E0/E1 -> 1,0
	EOR #1
	TAX
	BPL valcmp

auxbnk	LDA ZEE
	AND #$E0	; AUXZP/PAGE2/AUXRD?
	BEQ valcmp
	LDA dpB2
	LSR		; c=aux bank
	BCS valcmp
	INX		; expect aux
	INX
	INX

valcmp	PLA		; (adjusted) test value
	CMP tmp,X
	CLC
	BEQ .+3
	SEC		; err flag
	PLA		; restore
rorErr	LDX $8		; error index
SMCerr	ROR rslt,X	; shift in err flag
	RTS

isROM	ASL		; translate ROM to lookaside
	ORA ZEE+1
	TAX

	LDA dpB2
	CMP #$FF	; ROMBANK does not affect banks FE/FF
	BEQ chklk
	LDA sysID+1
	BEQ chkRB	; //c supports ROMBANK
	BIT sysGS
	BPL chklk	; ][+, //e do not
	LDA sysID+2
	CMP #3
	BCS chklk	; ROM3 IIgs does not

chkRB	LDA ZEE
	AND #$02	; ROMBANK
	BEQ chklk
	TXA
	CLC
	ADC #8
	TAX

chklk	LDA tmp,X
	BNE .+7
	PLA
	STA tmp,X	; init lookaside to ROM
	PHA

	PLA		; compare original
	PHA
	PHA
	JMP valcmp


	; copy header row, set up markers
cpyhead	LDA probe,X	; mirroring bits
	INX
	JSR mirror	; mark mirroring errors
	JSR cpybyte	; mark header
	LDA #0		; clear header bytes
	JSR cpyA0
	JSR cpybyte

	LDA #4
	STA $6
lpword	JSR cpyaddr	; three addrs per bank
	JSR cpyaddr
	JSR cpyaddr
	DEC $6
	BEQ FFwords
	DEX
	DEX
	DEX
	BPL lpword
FFwords	JSR cpyaddr	; two trailing FF/ ROM addrs
	JSR cpyaddr

	TXA		; hash bank ^ addr into tmp
	PHA		; (unique memory marker)
	LDX #3
	LDA #$D0	; four extra LCBNK2 addrs
lpbnk1	STA tmp+48,X
	DEX
	BPL lpbnk1

	LDX bnklim+0	; 00/02/03
	BIT dpGS	; only toggle SHADOW on IIgs
	BPL lphash
	LSR dpGS
	SEC		; force bank low bit
	ROL dpGS
	LDA SHADOW
	PHA		; backup
	LDA #$BF	; inhibit everything except I/O
	STA SHADOW	; (while writing markers)

lphash	LDA bnkSR,X	; AUXRD etc
	STA dpSR
	LSR
	AND #2		; LCBNK2
	ORA #1
	STA SMCadd+1	; unique marker

	LDA tmp+48,X
	STA SMCrd+2
	STA SMCpt+2
	STA tmp,X
	CLC
	AND #$F0	; nybble visibility
	BEQ .+3
	SEC
	LDA banks,X
	AND #$BF	; chosen to avoid collisions
	BCS eorhash

	ASL		; nybble swap
	ADC  #$80	; kudos: David Galloway
	ROL
	ASL
	ADC  #$80
	ROL

eorhash	EOR tmp,X
	CLC
SMCadd	ADC #1
	STA tmp,X	; for verification

	STX $7		; addr counter
	LDX #0
	JSR readFB	; bank.addr
	LDX $7
	STA tmp+16,X	; backup
	LDX #1
	JSR readFB	; bank.addr+1
	LDX $7
	STA tmp+32,X	; backup

	LDA tmp,X
	LDX #0
	JSR putbyte	; mark bank.addr
	LDX $7
	LDA tmp,X
	TAX
	INX
	TXA
	LDX #1
	JSR putbyte	; mark bank.addr+1
	LDX $7

	INX
	CPX bnklim+1	; 07/0A/10
	BNE lphash

	BIT dpGS	; only restore SHADOW on IIgs
	BPL pophead
	PLA
	HEX 8F 35 C0 E0	; STAL E0C035

pophead	PLA
	TAX
	JSR rdaddrs	; first state row
	RTS


restore	TXA		; restore tmp to bank.addr
	PHA
	LSR dpGS
	SEC		; force bank low bit
	ROL dpGS
	LDX bnklim+0	; 00/02/03

lprstr	LDA bnkSR,X	; LCBNK2, etc
	STA dpSR
	LDA tmp+48,X
	STA SMCpt+2

	STX $7		; addr counter
	LDA tmp+16,X
	LDX #0
	JSR putbyte	; restore bank.addr
	LDX $7
	LDA tmp+32,X
	LDX #1
	JSR putbyte	; restore bank.addr+1
	LDX $7

	INX
	CPX bnklim+1	; 07/0A/10
	BNE lprstr

	PLA
	TAX
	RTS

cpyaddr STY ZEE
	TYA
	LSR
	AND #$0F
	TAY
	LDA probe,X	; big-endian order
	STA tmp+50,Y	; (skip extra LCBNK2)
	LDY ZEE
	INX
cpyA0	JSR cpybyte
	LDA #0
	JSR cpybyte
	RTS

cpybyte STA rslt,Y	; head
	INY
	BNE .+5
	INC cpybyte+2
	RTS


	; verify LC writeability
rorwLC	LDX $D000	; backup ROM ~6F
	STX ZEE

	; sanity-check R/O R/W
	LDA #0		; //e R/O accumulator
	BIT $C080	; RAM, r/o LCBANK2
	LDX $D000	; backup RAM ~EE
	STX ZEE+1
	DEX
	STX $D000	; should no-op
	LDX ZEE+1
	JSR cmpLC
	STA $6		; //e R/O

	LDA #0		; //e R/W accumulator
	BIT LCBANK2
	BIT LCBANK2	; RAM, r/w LCBANK2
	LDX #$2A
	STX $D000	; should write
	JSR cmpLC

	BIT $C08B
	BIT $C08B	; RAM, r/w LCBANK1
	LDX $D000	; backup RAM ~D8
	STX ZEE-1
	LDX #$1A
	STX $D000	; should write
	JSR cmpLC
	STA $7		; //e R/W

	BIT dpGS
	BPL chkRO

	; check if C068 preserves R/W status
	LDA #0		; IIgs R/W accumulator
	LDX #$04	; RAM, LCBANK2
	STX STATER
	LDX #$2B
	STX $D000	; should write
	JSR cmpLC
	STA $9		; IIgs R/W

	LDX #$0C	; ROM, LCBANK2
	STX STATER
	LDX #$2C
	STX $D000	; should write (can't read yet)

	LDX #$08	; ROM, LCBANK1
	STX STATER
	LDX #$1B
	STX $D000	; should write (can't read yet)

chkRO	LDA $6		; //e R/O
	BIT $C088	; RAM, r/o LCBANK1
	STA $D000	; should no-op
	JSR cmpLC	; 1B (or 1A)
	JSR cpybyte	; //e R/O
	BIT dpGS
	BPL chkRW
	LSR
	ROL $9		; IIgs R/W

	LDA #0		; IIgs R/O accumulator
	LDX #$00	; RAM, LCBANK1
	STX STATER
	STX $D000	; should no-op
	LDX #$1B
	JSR cmpLC

	LDX #$04	; RAM, LCBANK2
	STX STATER
	STX $D000	; should no-op
	LDX #$2C
	JSR cmpLC
	STA $8		; IIgs R/O
	LSR
	ROL $9		; IIgs R/W

chkRW	LDA $7		; //e R/W
	BIT LCBANK2
	BIT LCBANK2	; RAM, r/w LCBANK2
	LDX ZEE+1
	STX $D000	; should restore
	JSR cmpLC

	BIT $C08B
	BIT $C08B	; RAM, r/w LCBANK1
	LDX ZEE-1
	STX $D000	; should restore
	JSR cmpLC
	JSR cpybyte	; //e R/W

	LDA $8
	JSR cpybyte	; IIgs R/O
	LDA $9
	JSR cpybyte	; IIgs R/W

	BIT ROMIN	; default ROM, r/o LCBANK2
	RTS

cmpLC	CPX $D000
	BEQ .+3
	CLC
	ROL		; shift in result
	RTS


	; save MegaII bytes for identification
getmega	HEX AF 78 80 FF	; LDAL FF8078
	JSR cpybyte
	HEX AF 79 80 FF	; LDAL FF8079
	JSR cpybyte
	HEX AF 78 C0 FF	; LDAL FFC078
	JSR cpybyte
	HEX AF 79 C0 FF	; LDAL FFC079
	JSR cpybyte
	STA ROMBANK	; toggle aux
	LDA $C078	; bank-switched on ROM1
	JSR cpybyte
	LDA $C079
	JSR cpybyte
	STA ROMBANK	; restore
	LDA $C078	; MegaII IRQ ROM
	JSR cpybyte
	LDA $C079
	JSR cpybyte
	RTS


	; which SR bits affect each page
pages	HEX    02 04 08 20 40 C0 C1 D0 E0 00
pgSRs	HEX 80 30 70 30 70 30 00 03 BE BA
pgSRLUT	equ $7800

	; lookaside translation for ROM pages
pgRM	HEX    88 90 B0 C1 C8 D0 F0 81
pgRMx	HEX AC AD 2E 2F A8 A9 2A 2B	; high bit = always ROM
pgRMLUT	equ $7900

init	JSR getSys	; BASIC shell checks sysID

	BIT HIRES	; setup for floating bus
	BIT GFULL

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

	LDX #0		; build page -> SR mask LUT
	LDY #0
lpSR	CPX #0
	BNE wrSR
	LDA pages,Y
	STA lpSR+1
	LDA pgSRs,Y
	INY
wrSR	STA pgSRLUT,X
	INX
	BNE lpSR

	LDY #0		; build page -> ROM lookaside LUT
lpRM	LDA #0
	CPX #$81
	BNE wrRM
	LDA pgRM,Y
	STA lpRM+3
	LDA pgRMx,Y
	INY
wrRM	STA pgRMLUT,X
	INX
	BNE lpRM

	BIT sysGS
	BPL chk128
	LDA #$90	; BCC
	STA SMCbcs	; active video WAR

chk128	LDA sysID
	CMP #$06	; <//e are missing softswitches
	BNE not128
	LDA $BF98	; ProDOS MACHID
	AND #$30	; memory bits
	CMP #$30	; skip unextended 80-col card
	BCC not128
	LDA #<readFB	; copy critical section
	STA $3C		; to AUX to support RAMRD/WRT
	STA $42
	LDA #<endAUX
	STA $3E
	LDA #>readFB
	STA $3D
	STA $43
	LDA #>endAUX
	STA $3F
	JSR $C311	; AUXMOVE, c=1
	LDA #2
	STA bnklim+0
	LDA #10
	STA bnklim+1
not128	RTS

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
