	processor 6502	; (c) arekkusu 2026
	seg program	; written in (the now completely
	org $6000	; ill-suited) 8bitworkshop/dasm

	MAC SAMEPAGE
	IF >{1} != >{2}
	ERR
	ENDIF
	ENDM

	MAC NEXTPAGE
	IF (>{1} == >{2}) || ({2}-{1} > 127)
	ERR
	ENDIF
	ENDM

_SYS	equ 1		; sys id

ZEE	equ $EE		; ZP unused
VPOS	equ $C02E	; gs:VPOS hi 8 bits +$100, wraps during VBL at $200
HPOS	equ $C02F	; gs:VPOS lo 1 bit, HPOS [0, 40..7F]
SHADOW	equ $C035	; gs:bit6=I/O inhibit
CYAREG	equ $C036	; gs:bit7=speed
INTEN	equ $C041	; gs:bit4-3=enable 1/4-sec, VBL
INTFLG	equ $C046	; gs:bit5=AN3, bit4-3=status, b0=IRQ
INTCLR	equ $C047	; gs:clear 1/4-sec and VBL

SYSID	equ $FBB3
SYSC0	equ $FBC0
SYSRM	equ $FBBF
SYSGS	equ $FE1F

; 65816 timing correctness validation, arekkusu 2026
;
; This suite validates timing *only*; it is intended to complement
; functional correctness test suites, such as:
; https://github.com/gilyon/snes-tests
;
; The goal is to bridge the gap between hardware logic analyzer traces
; (per-cycle bus activity) and software emulator instrumentation.
; It provides software-only methods which run on both real Apple IIgs
; hardware and emulators to validate:
; * total instruction cycle counts
; * TODO false-read cycles
; * TODO per-cycle bus activity
;
; To accomplish this, several Apple IIgs hardware features are repurposed
; in unconventional ways:
; * C02F 1 MHz video counter
;   Precise timing, when CPU clock is forced to 1 MHz
; * TODO C03C Ensoniq address auto-increment
;   Bus access side-channel detection
; * TODO C028 ROMBANK toggle
;   Bus access parity detection
; * TODO C08x language card write-protect
;   Bus consecutive-read sequence detection
; * TODO C05x floating bus
;   Operand fetch cycle detection
; * TODO C05x beam racing
;   Visual timing atlas generation
;
; Test coverage:
; * 255 opcodes (everything except STP)
; * All five execution modes: mx=00 mx=01 mx=10 mx=11 e=1
; * Branch, page-crossing, and direct-page alignment penalties
; * Binary and decimal arithmetic modes
; * No-overhead WAI via VBL IRQ (no NMI)
;
; The CPU clock is forced to 1 MHz, so other bus timing interactions
; are intentionally out of scope:
; * FPI fast RAM refresh
; * FPI synchronization to Mega II
; * accelerator cache misses
;
; Documentation:
; * WDC data sheet, including per-cycle bus activity
; http://www.westerndesigncenter.com/wdc/documentation/w65c816s.pdf
; * GTE data sheet
; http://6502.org/documents/datasheets/cmd/cmd_g65sc802_g65sc816.pdf
; * Cortland documentation, cycle-by-cycle listing
; http://www.brutaldeluxe.fr/documentation/cortland/v7%2065SC816%20opcodes%20Cycle%20by%20cycle%20listing.pdf
; * 65816 Opcodes, thorough discussion
; https://6502.org/tutorials/65c816opcodes.html
;
; Documentation errors:
; * WDC Table 5-4 lists opcode 87 STA [d] as 2 cycles instead of 6.
; GTE Table 8 does not have this error.
; * WDC Table 5-4 lists opcode 80 BRA as 2 cycles instead of 3.  The
; footnote assumes "branches are not taken" but BRA is unconditional;
; contrast with BRL which is correctly listed as 4 cycles.
; GTE Table 8 also lists BRA as 2 cycles, but lists BRL as 3 cycles.
; * WDC Table 5-4 lists opcode 40 RTI as 7 cycles.  The footnote says
; "RTI assumes native mode" unlike every other instruction, so it is
; not wrong, but is easily misunderstood.
; GTE Table 8 also lists RTI as 7 cycles; Table 7 lists 6/7.
; * WDC Table 5-4 names opcode 5C JMP al; contrast with DC JML (a).
; GTE Table 8 also inconsistently uses JMP instead of JML.
; * WDC Table 5-4 names opcode DC JML (a); constrast with 7x [d].
; GTE Table 8 also inconsistently uses (a) instead of [a].
;
; Undefined behavior:
; * COP and WDM are each executed with operand $07.  An emulator
; could potentially have special behavior here.
;
; Emulator warnings:
; * The timing critical section uses a few instructions:
;   LDAL STA PEA PLA PLP SEC XCE
; If any of these are broken, then all instructions will fail.
; * Similarly, BRK and COP depend on RTI.
;
; Emulator observed errors (perhaps due to documentation):
; * XCE is always 2 cycles.
; * RTI is 6 cycles when e=1, 7 when e=0.
; * MVP MVN must work with m=1 or e=1.
; * WAI must not wait if IRQ is already asserted.
; * There are three types of page cross penalty cycles:
; 1) non-BRL branches that cross a page add one cycle only when e=1.
; 2) all direct page instructions (including PEI) add 1 cycle if the
; direct page is not page-aligned.
; 3) abs indexing (but not pre-indirection direct page indexing) adds
; one cycle if adding the index crosses a page, when x=1.  When x=0, or
; with any store or RMW instruction, the penalty cycle is always added.
;
io	equ $300
;io:	i: mx mode
;	i: first, last opcodes
;	o: total tests (16-bit)
;	o: total fails (16-bit)
rslt	equ $4000
;rslt:  [[inst cycles, high bit set on any error] x256] x5 modes

	; init entrypoint
	JMP init	; BASIC shell checks sysID

	; test entrypoint
	HEX F4		; PEA #myDP
	DC.W myDP
	HEX 2B		; PLD  setup private DP
	LDA CYAREG
	PHA
	AND #$7F	; force slow (rely on CPSFollow)
	STA CYAREG

	; setup BASIC shell's requested mode
	LDX io		; mode 0-4
	LDA XCEs,X
	STA SMCxce	; set e
	LDA PLPs,X
	STA SMCplp+2	; set mx
	TXA
	CLC
	ADC >#rslt
	STA SMCbit+2	; output
	STA epilog+2

	; test requested range of instructions in this mx/e mode
	LDX io+1
lp	JSR cycTest
	INX
	CPX io+2
	BNE lp

	PLA
	STA CYAREG	; restore speed
	HEX F40000 2B	; PEA #$0000 PLD  restore ZP
	RTS

	; mode outer loop
	;   00 01 10 11 e=1
XCEs	HEX 18 18 18 18 38
PLPs	HEX 04 14 24 34 34	; IRQ inhibited during critical section (and WAI)


	; ABS and DP locations
	; * the DP toggles +1 for mis-alignment, so accesses 08-0A
abMEM	equ $2207	; 2207-09, index to 002306-08 (x=1) or 012206-08 (x=0)
myDP	equ $2000	; avoid trashing ZP, mis-align to 2001
dpMEM	equ $07		;   07-09, index to 002006-08 (e=1) or 002106-08 (e=0)
dpMTD	equ $EB		; opcode metadata
dpT1	equ $FA		; HPOS time 1
dpT2	equ $FB		; HPOS time 2
dpXY	equ $FC		; index (0000 or FFFF for page crossing)

	; Count total instruction cycles
	;
	; In a given mx/e mode, test one instruction with all combinations
	; of applicable penalties, per the opcode metadata.  For example:
	;   LDA  #    is tested 1x
	;   LDA  d    is tested 2x, for DP alignment
	;   LDA (d),y is tested 4x, also for page crossing
	;   ADC (d),y is tested 8x, also for decimal mode
	; Many of the combinations are negative tests, verifying that no
	; penalty occurs (decimal mode, or BRL for example.)  MVP/MVN are
	; tested 2x, with one and two iterations each.
	;
	; X=opcode
cycTest	JSR goMX00	; parse opcode
	TXA
	ASL
	TAY
	LDA opcodes,Y
	HEX 29 00FF	; AND #$FF00  (penalty bits)
	HEX C9 00FF	; CMP #$FF00  (skip)
	BNE valid
	JSR goEmu
	RTS

valid	LDA opcodes,Y
	HEX E2 10	; SEP #$10
	JSR setVecs	; set if needed (crash debugging)
	STX payload+15	; write opcode
	STA dpMTD+1	; backup copy of high byte
lpPLT	STA dpMTD	; backup metadata
	JSR PLTtest

	; iterate all combinations of applicable penalty bits
	LDA dpMTD+1
	AND #$0F	; penalty bits
	BEQ cycEnd
	HEX 3A		; DEC
	AND dpMTD+2	; submask bits
	HEX EB		; XBA
	LDA #$0F	; clear old penalties
	HEX 14		; TRB dpMTD+1
	DC dpMTD+1
	LDA #$0
	JSR goMX01
	ORA dpMTD	; z=0
	BNE lpPLT
cycEnd	JSR romVecs	; restore if needed
	RTS


	; A=opcode metadata, X=opcode
PLTtest	INC io+3	; global tests
	HEX DA		; PHX
	JSR setArgs
	JSR setExpt
	JSR goEmu
	STY SMCcmp+1	; expected cycles
	DEX		; expected bytes
	JSR cpyload

	; prolog state
	PHP
	TSX
	STX stkSav	; (can't use DP)
SMCstk	HEX F40000	; PEA #$0000
	HEX F40000	; PEA #$0000, PLB safety
SMCxce	SEC
	HEX FB		; XCE
	HEX C2 10	; REP #$10 (m=1, x=e)
	LDX dpXY	; 0000 or FFFF
	HEX 9B		; TXY
SMCdp	HEX F4		; PEA #myDP (low byte toggles unaligned)
	DC.W myDP
	HEX 2B		; PLD

	; aligned payload copied here
SMCop	DS 16		; (dasm can't evaluate difference of labels?)
postop	SEC		; 2
	HEX FB		; 2  XCE (e=1, SH=1)

	; stop 1 MHz timer
	HEX AF 2FC0E0	; 5 LDAL HPOS

	; restore potentially perturbed state
doneop	LDX stkSav
	TXS
	PLP		; restore d,i
	HEX FA F4	; PLX, PEA #myDP
	DC.W myDP
	HEX 2B		; PLD

	; calculate timer delta
	JSR adjHPOS
	STA dpT2
	LDA abT1
	JSR adjHPOS
	STA dpT1
	LDA dpT2
	SEC
	SBC dpT1
	BCS .+4
	ADC #65		; wraparound
	SEC
SMCovr	SBC #26		; subtract overhead
SMCcmp	CMP #0
	BEQ SMCbit
	JSR goMX00
	INC io+5	; global fails
	JSR goEmu
	ORA #$80	; error
SMCbit	HEX 3C		; BIT rslt,X
	DC.W rslt
	BMI .+5		; keep first failure
epilog	STA rslt,X
	RTS


	; payload copied into aligned prolog
payload	NOP		; variable padding to 4-byte payload
	NOP
	NOP
	; start 1 MHz timer via HPOS
	;
	; A more general version of this would be a 16-bit LDA, however
	; there is a problematic edge case: on the cycle when HPOS
	; wraps from 7F to 00, VPOS increments (toggling the high bit
	; of C02F.)  But a 16-bit LDA reads C02F one cycle *later*
	; than C02E, creating this ambiguity: "VV00".  It appears we
	; are on even scanline VV, HPOS 00, but in fact we are on VV+2;
	; the carry from HPOS happened just after we read VV.
	;
	; The per-byte cycle accuracy is one of the things this suite
	; is attempting to measure, so we do not assume this 16-bit
	; timing works correctly.  Instead we read 8-bit HPOS only,
	; and the maximum test period must always be << 65 cycles.
	;
	; With 26 cycle overhead, we have room for a few MVN iterations.
	HEX AF 2FC0E0	; LDAL HPOS (can't use bank 0 with IOLC inhibited)
	STA abT1	; 4  (can't use mis-aligned DP)
SMCplp	HEX F40000	; 5  PEA #$pp00
	PLA		; 4  m=1, zero low byte
	PLP		; 4  mx and forced branch state
	NOP		; n  payload opcode
stkSav	DC		; stack backup
abT1	DC		; non-DP T1


	; page-crossing relative branch copy of postop
	NEXTPAGE postop,pageop
pageop	SEC		; 2
	HEX FB		; 2  XCE (e=1, SH=1)

	; stop 1 MHz timer
	HEX AF 2FC0E0	; 5 LDAL HPOS
	JMP doneop


	; copy payload, aligned from X
cpyload	LDY #0
	TYA
	HEX EB		; zero high byte (for MVP)
lpload	LDA payload,X
	STA SMCop,Y	; copy payload
	INY
	INX
	CPX #16
	BNE lpload

	LDX payload+15
	CPX #$CB	; WAI
	BNE endload
	LDX #$20	; JSR myVBL
	STX SMCop	; (patch WAI setup, after PHP)
	LDX #<myVBL
	STX SMCop+1
	LDX #>myVBL
	STX SMCop+2
endload	RTS


	; Setup expectations for single-instruction payload
	;
	; Apply penalties from current test mode per opcode
	; metadata, to calculate expected cycles/bytes.
	;
	; A=opcode metadata, X=opcode
	; output: X=bytes, Y=cycles
setExpt STA ZEE
	LDY #26		; default payload overhead
	CPX #$00	; BRK
	BEQ .+6
	CPX #$02	; COP
	BNE notRTI
	LDY #26+6	; +6 RTI
	LDA SMCxce	; CLC or SEC
	HEX 29 2000	; AND #$0020 (e=1)
	BNE .+3
	INY		; +1 cycle for e=0
notRTI	CPX #$44	; MVP
	BEQ .+6
	CPX #$54	; MVN
	BNE notMVN
	HEX 29 0008	; AND #$0800  (decimal)
	BEQ notMVN
	LDY #26+7	; +7 MVN iteration
notMVN	STY SMCovr+1
	LDA ZEE
	HEX 29 F000	; AND #$00F0  (cycle count)
	LSR
	LSR
	LSR
	LSR		; nominal cycles
	TAY
	LDA ZEE
	HEX 29 0F00	; AND #$000F  (byte count)
	TAX		; nominal bytes
	LDA ZEE
	HEX 29 0030	; AND #$3000  (e/m/x, only one at a time)
	BEQ chkPNT
	HEX C9 0030	; CMP #$3000  (e)
	BNE notE
	ASL		; #$2000
	AND SMCxce-1	; CLC or SEC
	BNE chkPNT
	INY		; 1-cycle penalty
	BNE chkPNT
notE	LDA SMCplp+1
	HEX 49FFFF	; EOR #$FFFF
	AND ZEE
	HEX 29 0030	; AND #$3000  (one of m/x)
	BEQ chkPNT
	INY		; 1-cycle penalty
	LDA ZEE
	HEX 29 0040	; AND #$4000  (RMW)
	BEQ notRMW
	LSR
	AND SMCplp+1	; m
	BNE notRMW
	INY		; 1-cycle penalty extra
notRMW	LDA dpMTD+1
	HEX 29 0084	; AND #$0C00  (m/x and imm)
	HEX C9 0080	; CMP #$0800  (imm and not page cross)
	BNE chkPNT
	INX		; 1-byte penalty
chkPNT	LDA ZEE
	HEX 89 0003	; BIT #$0300  (branch or DP unaligned)
	BEQ .+3
	INY		; 1-cycle penalty
	LDA dpMTD+1
	HEX 29 0084	; AND #$0C00  (page cross)
	HEX C9 0004	; CMP #$0400  (page cross and not imm)
	BNE endPNT

	LDA payload+15	; opcode
	HEX 29 FF00	; AND #$00FD
	HEX C9 8000	; CMP #$0080  BRA (not BRL)
	BEQ braRel
	LDA dpMTD+1
	HEX 89 0002	; BIT #$0200  (branch)
	BEQ notRel
braRel	LDA ZEE
	EOR dpMTD+1	; conditional branch (or BRA) and page cross
	HEX 29 0006	; AND #$0600
	BNE endPNT	; penalty only applies if taken branch crosses page
	LDA SMCxce	; CLC or SEC
	HEX 29 2000	; AND #$0020 (e=1)
	BEQ endPNT	; no penalty for e=0
	BNE cross	; branch page cross penalty for e=1

notRel	LDA ZEE
	HEX 89 0004	; BIT #$0400  (page cross)
	BNE cross
	LDA SMCplp+1
	HEX 29 0010	; AND #$1000  (x)
	BNE endPNT	; either x=0 or actual page cross
cross	INY		; 1-cycle penalty
endPNT	RTS


	; Setup arguments used by single-instruction payload
	;
	; The main goal here is to ensure deterministic
	; destination addresses for writes/jumps.  We set all
	; possible operand sources, regardless of instruction.
	;
	; A=opcode metadata, X=opcode (preserve A,X)
setArgs	PHA
	HEX 9C		; STZ postop-2 (BRL safety)
	DC.W postop-2
	HEX A9		; LDA #$C3FF
	DC.W #$C3FF	; all branch bits, A low byte
	HEX 1C		; TRB SMCplp+1  (force clear)
	DC.W SMCplp+1
	CPX #$80	; BRA
	BEQ chkPage
	CPX #$82	; BRL
	BEQ chkPage
	LDA dpMTD+1
	HEX 89 0002	; BIT #$0200 (branch)
	BEQ notBxx

isRel	TXA		; branch to next instruction (postop)
	LSR		; or further (pageop) for page cross penalty
	LSR
	LSR
	LSR		; BPL/BMI distinguished by 02
	EOR ZEE+1	; toggle 0002 (branch taken)
	HEX 89 0200	; BIT #$0002 (BMI/BVS/BCS/BEQ)
	BEQ chkPage
setBxx	HEX A9		; LDA #$C300
	DC.W #$C300	; all branch bits
	HEX 0C		; TSB SMCplp+1  (force set)
	DC.W SMCplp+1
chkPage HEX A301	; LDA $01,S
	HEX 89 0004	; BIT #$0400 (page cross)
	BEQ setXY
	LDY #pageop-postop
	CPX #$82	; BRL
	BEQ isBRL
	STY postop-1
	BNE setXY
isBRL	STY postop-2
	BEQ setXY

notBxx	HEX A301	; LDA $01,S
	HEX 89 0400	; BIT #$0004 (4 bytes)
	BEQ not4
	CPX #$5C	; JML
	BEQ isJML
	CPX #$22	; JSL (stack reset, no RTS)
	BNE notJML
isJML	HEX A9		; LDA #postop
	DC.W postop
	STA postop-3
	BNE setXY
notJML	HEX A9		; LDA #abMEM
	DC.W abMEM	; al: 07 20 00
	STA postop-3
	BNE setXY
not4	HEX 89 0100	; BIT #$0001 (3 or 1 bytes)
	BEQ not3
	CPX #$44	; MVP
	BEQ isMVN
	CPX #$54	; MVN
	BNE tryJMP
isMVN	HEX A9		; LDA #abMEM
	DC.W abMEM	; abs: 07 20
	STA dpXY	; src=dst, in bank 00
	HEX A301	; LDA $01,S
	HEX 29 0008	; AND #$8000 (decimal)
	BEQ .+7
	LDY #$01
	STY SMCplp+1	; A low byte
	JMP setDec	; skip setABS (custom dpXY)
tryJMP	CPX #$4C	; JMP
	BEQ isJMP
	CPX #$20	; JSR (stack reset, no RTS)
	BNE notJMP
isJMP	HEX A9		; LDA #postop
	DC.W postop
	STA postop-2
	BNE setXY
notJMP	HEX A9		; LDA #abMEM
	DC.W abMEM	; abs: 07 20
	STA postop-2
	BNE setXY
not3	LDY #dpMEM	; dp: 07
	TXA
	HEX 29 0F00	; AND #$000F  (stack relative)
	HEX C9 0300	; CMP #$0003
	BNE .+4
	LDY #01		; s: 01 (SMCstk+4)
	STY postop-1

	; setup XY (indexing)
setXY	HEX 64		; STZ dpXY (index)
	DC dpXY		; 0000
	HEX A301	; LDA $01,S
	HEX 29 0004	; AND #$0400 (page cross)
	BEQ setDP
	DEC dpXY	; FFFF

	; setup DP (indirection): see WDC Caveats 7.2
	; (d,x) wraps within 8 bits, if e=1 and D  aligned
	; (d,x) wraps within bank 0, if e=0 or D unaligned
	; (d),y is similar, but we never access (FF),y
setDP	HEX 64		; STZ dpMEM+2 (bank)
	DC dpMEM+2
	HEX A302	; LDA $02,S  (high byte)
	HEX 29 0100	; AND #$0001 (DP unalign)
	TAY		; 0 or 1
	STY SMCdp+1
	HEX A9		; LDA #abMEM
	DC.W abMEM	; (d): 07 22 00
	STA myDP+dpMEM,Y

	HEX A9FFFF	; LDA #$FFFF
	STA SMCmsk+1
	TYA
	LSR		; c=DP unalign
	BCS setDPx
	LDA SMCxce	; CLC or SEC
	HEX 29 2000	; AND #$0020 (e=1)
	BEQ setDPx
	HEX A9FF00	; LDA #$00FF
	STA SMCmsk+1	; e=1 and aligned

setDPx	LDA SMCplp+1
	HEX 29 0010	; AND #$1000  (x)
	BNE .+4
	HEX C2 10	; REP #$10 (x=0)
	LDY dpXY	; 0000 or 00FF or FFFF
	TYA
	HEX 69		; ADC #dpMEM  (16-bit wrap)
	DC.W dpMEM
SMCmsk	HEX 29 FF00	; AND #$00FF  (8-bit wrap)
	HEX C2 10	; REP #$10 (x=0)
	TAY
	HEX A9		; LDA #abMEM
	DC.W abMEM	; (d,x): 07 22 (no bank)
	STA myDP,Y	; (OK if this stomps low byte of (d) pointer)
	HEX E2 10	; SEP #$10 (x=1)

	; setup abs (indirection): see WDC Caveats 7.9
	; JMP/JSR (a,x) wrap within bank K
setABS	LDA SMCplp+1
	HEX 29 0010	; AND #$1000  (x)
	BNE .+4
	HEX C2 10	; REP #$10 (x=0)
	LDY dpXY	; 0000 or 00FF or FFFF
	TYA
	CLC
	HEX 69		; ADC #abMEM  (16-bit wrap)
	DC.W abMEM
	HEX C2 10	; REP #$10 (x=0)
	TAY
	HEX A9 0000	; LDA #$0000  (bank)
	STA $0001,Y
	HEX A9		; LDA #postop
	DC.W postop	; (abs): postop l.h(0)
	STA $0000,Y
	HEX E2 10	; SEP #$10 (x=1)

	; setup decimal
setDec	HEX A301	; LDA $01,S
	HEX 29 0008	; AND #$0800 (decimal)
	BEQ notDec
	HEX 0C		; TSB SMCplp+1  (force set)
	DC.W SMCplp+1
	BPL setStk
notDec	HEX A9		; LDA #$0800 (decimal)
	DC.W #$0800
	HEX 1C		; TRB SMCplp+1  (force clear)
	DC.W SMCplp+1

	; setup stack (,s and RTS-like)
setStk	HEX 9C		; STZ SMCstk+1 (bank)
	DC.W SMCstk+1
	HEX 9C		; STZ SMCstk+4 (PLB safety)
	DC.W SMCstk+4
	TXA
	HEX 29 0F00	; AND #$000F  (stack relative)
	HEX C9 0300	; CMP #$0003
	BNE tryRTL
	HEX A9		; LDA #abMEM
	DC.W abMEM	; (s): 07 22 (no bank)
	BNE endRel
tryRTL	CPX #$6B	; RTL poptop-1 l.h.0
	BEQ isRTS
tryRTS	CPX #$60	; RTS postop-1 l.h
	BNE tryRTI
isRTS	HEX A9		; LDA #postop-1
	DC.W postop-1
endRel	STA SMCstk+4
	PLA
	RTS
tryRTI	CPX #$40	; RTI P postop l.h(0)
	BNE endStk
	LDY >#postop
	STY SMCstk+1
	LDY <#postop
	STY SMCstk+5
endStk	PLA
	RTS


	; transform HPOS to [00..40] for delta
adjHPOS	AND #$7F	; ignore VPOS
	BEQ .+5
	SEC
	SBC #$3F
	RTS


; 65816 interrupt vectors...........................
; EIRQ/BRK  FFFE > C074          NIRQ    FFEE > C074
; RESET     FFFC > FA62
; ENMI      FFFA > 03FB          NNMI    FFEA > 03FB
; EABORT    FFF8 > C079          NABORT  FFE8 > C079
;                                NBRK    FFE6 > C071
; ECOP      FFF4 > C07B          NCOP    FFE4 > C07B
;
; The ROM vectors trampoline to the MegaII IRQ ROM,
; but we circumvent that here by inhibiting IOLC.
; (see Apple IIgs Firmware Reference, pg 173)
;
; X=opcode (preserve A,X)
setVecs	CPX #$00	; BRK
	BEQ doVecs
	CPX #$02	; COP
	BEQ doVecs
	CPX #$CB	; WAI
	BEQ doVecs	; only set if needed
	RTS

doVecs	PHA
	LDA SHADOW
	HEX 09 4000	; ORA #$0040  (IOLC)
	STA SHADOW
	LDA $FFFE
	STA bkpVecs+0	; save ProDOS LC values
	LDA $FFF4
	STA bkpVecs+2
	LDA $FFEE
	STA bkpVecs+4
	LDA $FFE6
	STA bkpVecs+6
	LDA $FFE4
	STA bkpVecs+8
	HEX A9
	DC.W #myRTI
	STA $FFFE
	STA $FFF4
	STA $FFE6
	STA $FFE4
	HEX A9
	DC.W #myIRQ
	STA $FFEE
	CPX #$CB	; WAI
	BNE .+5
	STA $FFFE
	PLA
	RTS

myIRQ	HEX 8F 47C0E0	; STAL INTCLR (clear VBL, not used in critical section)
myRTI	RTI		; 6 (e=1) or 7 (e=0)
bkpVecs	DS 10		; backup

; restore default ROM vectors
romVecs	LDA payload+15
	CMP #$00	; BRK
	BEQ unVecs
	CMP #$02	; COP
	BEQ unVecs
	CMP #$CB	; WAI
	BNE endVecs	; only restore if needed

unVecs	HEX AF 41C0E0	; LDAL INTEN (inhibited IOLC)
	AND #$F7	; VBL IRQ (WAI cleanup)
	HEX 8F 41C0E0	; STAL INTEN
	HEX 8F 47C0E0	; STAL INTCLR (clear VBL)

	JSR goMX00
	LDA bkpVecs+0
	STA $FFFE	; restore ProDOS LC values
	LDA bkpVecs+2
	STA $FFF4
	LDA bkpVecs+4
	STA $FFEE
	LDA bkpVecs+6
	STA $FFE6
	LDA bkpVecs+8
	STA $FFE4
	JSR goEmu
	HEX AF 35C0E0	; LDAL SHADOW
	AND #$BF	; (IOLC)
	HEX 8F 35C0E0	; STAL SHADOW
endVecs	RTS


	; m=1, x=e (preserve X,Y)
myVBL	SEI		; disable IRQs during WAI setup

	; The strategy here is to exercise the "highest speed response"
	; WAI path, by keeping IRQs inhibited so that WAI will execute
	; the next instruction instead of jumping to the IRQ vector.
	HEX 8B		; PHB
	LDA #$E0	; (inhibited IOLC)
	PHA
	HEX AB		; PLB

	LDA #$08	; VBL IRQ
	HEX 0C 41C0	; TSB INTEN
	HEX 9C 47 C0	; STZ INTCLR
	BIT INTFLG	; spin on Mega II status bit
	BEQ .-3

	; IRQ is asserted now, but inhibited by SEI.
	;
	; WAI should *not* pull RDY low and wait, instead it should
	; immediately continue execution to the next instruction
	; (taking exactly 3 cycles.)
	;
	; In doneop, after the critical timing section, PLP will restore
	; the i bit, and IRQ is still asserted, so execution will jump to
	; the IRQ vector (myIRQ installed by setVecs.)  This lowers IRQ,
	; and the VBL source is disabled soon after in romVecs.
	HEX AB		; PLB
	RTS


goMX00	CLC
	HEX FB		; XCE
	HEX C2 30	; REP #$30
	RTS

goMX01	CLC
	HEX FB		; XCE
	HEX C2 20	; REP #$20
	RTS

goEmu	SEC
	HEX FB		; XCE
	RTS


; Opcode table derived from WDC W65C816S Datasheet, Table 5-4.
; (N.B. pay attention to RTI footnote, JMP/JML naming, BRA/STA [d] errors)
;
; Each opcode has 16 bits of metadata.  The first byte is per Table 5-4:
;   F000 cycles (nominal: no penalties, e=1)
;   0F00 bytes  (nominal: no penalties, e=1)
; The second byte encodes state-dependent penalty metadata:
;   00FF skip invalid test (STP)
;   0080 +1 byte  if imm
;   0040 +1 cycle if m=0 RMW
;   0030 +1 cycle if e=0 \
;   0020 +1 cycle if m=0  ) e/m/x mutually exclusive
;   0010 +1 cycle if x=0 /
;   0008 +0 cycle if decimal mode \   (also iterate MVP/MVN)
;   0084 +0 cycle if page crossed  \  (iterate but ignore penalty, imm)
;   0004 +1 cycle if page crossed   ) two test states each
;   0002 +1 cycle if branch taken  /
;   0001 +1 cycle if DP unaligned /
;
; Test iteration tally cross-check:
;     1 [invalid] x0 =   0
;   106 [       ] x1 = 106
;    35 [      D] x2 =  70
;    14 [  p    ] x2 =  28
;    24 [  i    ] x2 =  48
;    10 [d      ] x2 =  20
;     5 [  p   D] x4 =  20
;    31 [  i   D] x4 = 124
;     8 [  p b  ] x4 =  32
;     6 [d     D] x4 =  24
;     4 [d p    ] x4 =  16
;     4 [d i    ] x4 =  16
;     2 [d p   D] x8 =  16
;     6 [d i   D] x8 =  48
;   ----------------------
;   256 opcodes        568 tests
;                x5 = 2840 total
opcodes
;     y0    y1    y2    y3    y4    y5    y6    y7    y8    y9    yA    yB    yC    yD    yE    yF
; 0x  BRK   ORA   COP   ORA   TSB   ORA   ASL   ORA   PHP   ORA   ASL   PHD   TSB   ORA   ASL   ORA
;      s   (d,x)   s    d,s    d     d     d    [d]    s     #     A     s     a     a     a     al
  HEX 7230  62A5  7230  4220  5261  3221  5261  6221  3100  22A0  2100  4100  6360  4320  6360  5420
; 1x  BPL   ORA   ORA   ORA   TRB   ORA   ASL   ORA   CLC   ORA   INC   TCS   TRB   ORA   ASL   ORA
;      r   (d),y  (d) (d,s),y  d    d,x   d,x  [d],y   i    a,y    A     i     a    a,x   a,x   al,x
  HEX 2206  5225  5221  72A4  5261  42A5  62E5  62A5  2100  4324  2100  2100  6360  4324  73E4  54A4
; 2x  JSR   AND   JSL   AND   BIT   AND   ROL   AND   PLP   AND   ROL   PLD   BIT   AND   ROL   AND
;      a   (d,x)   al   d,s    d     d     d    [d]    s     #     A     s     a     a     a     al
  HEX 6300  62A5  8400  4220  3221  3221  5261  6221  4100  22A0  2100  5100  4320  4320  6360  5420
; 3x  BMI   AND   AND   AND   BIT   AND   ROL   AND   SEC   AND   DEC   TSC   BIT   AND   ROL   AND
;      r   (d),y  (d) (d,s),y d,x   d,x   d,x  [d],y   i    a,y    A     i    a,x   a,x   a,x   al,x
  HEX 2206  5225  5221  72A4  42A5  42A5  62E5  62A5  2100  4324  2100  2100  4324  4324  73E4  54A4
; 4x  RTI   EOR   WDM   EOR   MVP   EOR   LSR   EOR   PHA   EOR   LSR   PHK   JMP   EOR   LSR   EOR
;      s   (d,x)   #    d,s   xyc    d     d    [d]    s     #     A     s     a     a     a     al
  HEX 6130  62A5  2200  4220  7308  3221  5261  6221  3120  22A0  2100  3100  3300  4320  6360  5420
; 5x  BVC   EOR   EOR   EOR   MVN   EOR   LSR   EOR   CLI   EOR   PHY   TCD   JML   EOR   LSR   EOR
;      r   (d),y  (d) (d,s),y xyc   d,x   d,x  [d],y   i    a,y    s     i     al   a,x   a,x   al,x
  HEX 2206  5225  5221  72A4  7308  42A5  62E5  62A5  2100  4324  3110  2100  4400  4324  73E4  54A4
; 6x  RTS   ADC   PER   ADC   STZ   ADC   ROR   ADC   PLA   ADC   ROR   RTL   JMP   ADC   ROR   ADC
;      s   (d,x)   s    d,s    d     d     d    [d]    s     #     A     s    (a)    a     a     al
  HEX 6100  62AD  6300  4228  3221  3229  5261  6229  4120  22A8  2100  6100  5300  4328  6360  5428
; 7x  BVS   ADC   ADC   ADC   STZ   ADC   ROR   ADC   SEI   ADC   PLY   TDC   JMP   ADC   ROR   ADC
;      r   (d),y  (d) (d,s),y d,x   d,x   d,x  [d],y   i    a,y    s     i   (a,x)  a,x   a,x   al,x
  HEX 2206  522D  5229  72AC  42A5  42AD  62E5  62AD  2100  432C  4110  2100  6384  432C  73E4  54AC
; 8x  BRA   STA   BRL   STA   STY   STA   STX   STA   DEY   BIT   TXA   PHB   STY   STA   STX   STA
;      r   (d,x)   rl   d,s    d     d     d    [d]    i     #     i     s     a     a     a     al
  HEX 3204  62A5  4384  4220  3211  3221  3211  6221  2100  22A0  2100  3100  4310  4320  4310  5420
; 9x  BCC   STA   STA   STA   STY   STA   STX   STA   TYA   STA   TXS   TXY   STZ   STA   STZ   STA
;      r   (d),y  (d) (d,s),y d,x   d,x   d,y  [d],y   i    a,y    i     i     a    a,x   a,x   al,x
  HEX 2206  62A5  5221  72A4  4295  42A5  4295  62A5  2100  53A4  2100  2100  4320  53A4  53A4  54A4
; Ax  LDY   LDA   LDX   LDA   LDY   LDA   LDX   LDA   TAY   LDA   TAX   PLB   LDY   LDA   LDX   LDA
;      #   (d,x)   #    d,s    d     d     d    [d]    i     #     i     s     a     a     a     al
  HEX 2290  62A5  2290  4220  3211  3221  3211  6221  2100  22A0  2100  4100  4310  4320  4310  5420
; Bx  BCS   LDA   LDA   LDA   LDY   LDA   LDX   LDA   CLV   LDA   TSX   TYX   LDY   LDA   LDX   LDA
;      r   (d),y  (d) (d,s),y d,x   d,x   d,y  [d],y   i    a,y    i     i    a,x   a,x   a,y   al,x
  HEX 2206  5225  5221  72A4  4295  42A5  4295  62A5  2100  4324  2100  2100  4314  4324  4314  54A4
; Cx  CPY   CMP   REP   CMP   CPY   CMP   DEC   CMP   INY   CMP   DEX   WAI   CPY   CMP   DEC   CMP
;      #   (d,x)   #    d,s    d     d     d    [d]    i     #     i     I     a     a     a     al
  HEX 2290  62A5  3200  4220  3211  3221  5261  6221  2100  22A0  2100  3100  4310  4320  6360  5420
; Dx  BNE   CMP   CMP   CMP   PEI   CMP   DEC   CMP   CLD   CMP   PHX   STP   JML   CMP   DEC   CMP
;      r   (d),y  (d) (d,s),y  s    d,x   d,x  [d],y   i    a,y    s     i    [a]   a,x   a,x   al,x
  HEX 2206  5225  5221  72A4  6201  42A5  62E5  62A5  2100  4324  3110  31FF  6300  4324  73E4  54A4
; Ex  CPX   SBC   SEP   SBC   CPX   SBC   INC   SBC   INX   SBC   NOP   XBA   CPX   SBC   INC   SBC
;      #   (d,x)   #    d,s    d     d     d    [d]    i     #     i     i     a     a     a     al
  HEX 2290  62AD  3200  4228  3211  3229  5261  6229  2100  22A8  2100  3100  4310  4328  6360  5428
; Fx  BEQ   SBC   SBC   SBC   PEA   SBC   INC   SBC   SED   SBC   PLX   XCE   JSR   SBC   INC   SBC
;      r   (d),y  (d) (d,s),y  s    d,x   d,x  [d],y   i    a,y    s     i   (a,x)  a,x   a,x   al,x
  HEX 2206  522D  5229  72AC  5300  42AD  62E5  62AD  2100  432C  4110  2100  8384  432C  73E4  54AC


init	LDX #6
instat	HEX 9E		; STZ io,X
	DC.W io
	DEX
	BNE instat

	LDA #$00	; init rslt
	LDY #$40	; clear HGR2
	LDX #$5F
	JSR clrPage	; (debug vizualize via HGR2)

	LDA #$80	; trap errant indirections to 80xx
	LDY #$20	; clear HGR
	LDX #$3F
	JSR clrPage	; (debug safety)

	LDA #$02	; trap errant jumps to 80xx (COP)
	LDY #$80	; clear 80xx
	LDX #$80
	JSR clrPage	; (debug safety)

	; sanity tests
	LDA CYAREG
	PHA
	AND #$7F	; force slow (rely on CPSFollow)
	STA CYAREG
	JSR tryHPOS	; sanity check C02F
	PLA
	STA CYAREG	; restore speed
	JMP getSys


	; gather HPOS counter, one cycle at a time
	;
	; (see BEAMPOS for more video counter testing)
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
	; counts are broken in MAME 0.289 ^_^;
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

	; validate incrementing sequence
	LDX #0
	HEX 9B		; TXY
lpval	LDA $4C01,X
	JSR adjHPOS
	STA $4D00,Y	; BASIC shell validates
	INX
	INX
	INY
	BPL lpval
	RTS

wait24	jsr wait12
wait12	rts


clrPage	STY ZEE-1	; memset pages [Y...X] to A, X>=Y
	LDY #0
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
