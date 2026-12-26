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
NEWVID	equ $C029	; gs:bit0=bank latch
SHADOW	equ $C035	; gs:bit6=I/O inhibit
CYAREG	equ $C036	; gs:bit7=speed
ROMIN	equ $C082	; r :read ROM, write-protect LCBNK2
LCBANK2	equ $C083	; rr:r/w LCBNK2

SYSID	equ $FBB3
SYSC0	equ $FBC0
SYSRM	equ $FBBF
SYSGS	equ $FE1F

; C035 SHADOW interactions, arekkusu 2026
;
; Verify all memory shadowing behavior:
; * each region (ROM1/3 TEXT2 behavior)
; * C036 all banks interaction
; * C029 bank LSB latching, linearization
;
;
; A series of matrices of addresses are tested, with:
; * a header row showing page addresses
; * state rows toggling shadow inhibit bits
; Each matrix cell shows two digits, which indicate the
; result of writes to even and odd banks:
;   . nothing was shadowed
;   1 first write was shadowed to even bank
;   2 second write was shadowed to odd bank
;   3 both writes were shadowed to even bank
;
; For example:
;         00/01              <banks
;         020420406008C0B0   <header
; I/O     ..121212.212....   <state inhibiting page C0 I/O
; TEXT2   ..121212.2..32..   <state inhibiting page 08 TEXT2
;
; This shows that:
; * some pages (02, B0) are never shadowed
; * some pages (60) are only shadowed in odd banks
; * state bits inhibit corresponding (08, C0) pages
; * I/O is shared (3) between even and odd banks
;
; This matrix is repeated for a series of bank pairs:
;   00/01 02/03 02/03 F0/F1 7E/7F 80/81 00/01 EE/EF
; The first two matrices operate with typical state,
; showing that banks 02/03 do not shadow anything at all.
; The third and later matrices enable C036 "all banks";
; all RAM banks (not ROM) should exactly match banks 00/01.
; The last two matrices also disable C029 bank latching;
; all writes to E1 should now be redirected to E0.
;
; Results are self-checked and any failures are INVERSE.
;
; Additional tests sanity-check shadowing in each bank,
; and C029 linearization precedence.
;
; Not tested here (see BANKMAP) but shadowing only affects
; writes (except for Cxxx I/O), so reads from unpopulated
; banks (80, EE) end up returning the bank address, or
; ghost (7E, 7F) populated RAM banks.
;
;
; Documentation:
; * Apple IIgs Hardware Reference pg 18, Fig 2-4.
;
; Documentation errors:
; * HWRef pg 21 Table 2-1 describes bit 4 as "...shadowing
;   is disabled for all Hi-Res graphics pages 1 and 2
;   (as determined by bits 0 through 3 in this register)"
; but only bits 1-2 affect Hi-Res shadowing.
; * HWRef pg 23 Table 2-2 describes C036 bit 4 as "Shadow
;   register bits 0 through 4 will determine which portion..."
; which implies that bits 5-6 are ignored, but the actual
; hardware behavior honors all bits (I/O is in all banks.)
; * The same description of bit 4 continues as "To enable
;   shadowing in all RAM banks, $00 through $7F, set this
;   bit to 1" but the actual hardware behavior affects
; banks $00 through $EF (not ROM $F0 through $FF.)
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
;
rslt	equ $7000
;rslt:	[[even/odd bytes x 8 pages] x 8 state rows] x 8 matrices
;	[yes/no shadow result] x 256 banks
;	[linearization result] x 16 read, 16 write
;	[IOLC result] x 4 reads
probe	equ $7700	; four long pointers: B0/B1 E0/E1

	; init entrypoint
	JMP getSys	; BASIC shell checks sysID

	; DP-accessible state
dpSM	equ $FD		; C035 mask

	; test entrypoint
test	PHP
	SEI		; no IRQs

	LDX #7
	STX $6
	LDA CYAREG
	PHA
	LDA SHADOW
	PHA
	HEX 64		; STZ $8
	DC.B $8
	LDA #$3E	; low probe byte (C03E I/O is r/w)
	STA probe	; b0pp3E
	STA probe+3	; b1pp3E
	STA probe+6	; E0pp3E
	STA probe+9	; E1pp3E
	LDA #$E0
	STA probe+8
	LDA #$E1
	STA probe+11
	LDA #>rslt
	STA SMCo1+2
	STA SMCo2+2
	LDA sysID+2
	CMP #3
	BCS lpbnk	; ROM1 can't shadow TEXT2
	HEX 9C
	DC.W inhbt0+2
	HEX 9C
	DC.W inhbt1+2

lpbnk	LDY $6
	CPY #5		; first two shadow normally
	BNE dobnk
	HEX AF 36C0E0	; LDAL CYAREG
	ORA #$10	; shadow all banks
	HEX 8F 36C0E0	; STAL CYAREG
dobnk	LDX banks,Y
	JSR setbnk
	LDA #7
	STA $7

lpshd	LDY $7
	LDA c035s,Y
	HEX 8F 35C0E0	; STAL SHADOW
	EOR #$FF
	LDY $6
	AND bnkmsk,Y
	STA dpSM

	LDY #7
lppag	LDA $6
	CMP #2		; c=latch
	LDA pages,Y
	JSR shadow
	JSR valid8
	HEX DA		; PHX
	LDX $8
SMCo1	STA rslt+0,X
	PLA
SMCo2	STA rslt+1,X
	INX
	INX
	STX $8
	DEY
	BPL lppag

	DEC $7
	BPL lpshd

	TXA
	BNE .+8
	INC SMCo1+2
	INC SMCo2+2

	DEC $6
	BPL lpbnk

	JSR eachbnk	; sanity-check each bank
	JSR linear	; sanity-check linearization
	JSR LCread	; sanity-check LC shadow read

	PLA
	HEX 8F 35C0E0	; STAL SHADOW
	PLA
	STA CYAREG
	PLP		; restore IRQs
	RTS


	; shadow banks
banks	HEX EE 00 80 7E F0 02 02 00
	; shadow/latch masks
bnkmsk	HEX 7F 7F FF FF 80 FF 80 FF
	; shadow states
c035s	HEX 01 02 04 08 18 10 20 40	; AUXHGR+SHR combo, to see effect
	; shadow pages
pages	HEX B0 C0 08 60 40 20 04 02
	; page inhibit bits, bank 0
inhbt0	HEX 00 40 20 00 04 02 01 00
	; page inhibit bits, bank 1
inhbt1	HEX 00 40 20 08 18 18 01 00


	; X=bank
setbnk	STX probe+2	; b0 even
	INX
	STX probe+5	; b1 odd
	RTS

	; A=page, c=latch
shadow	HEX 5A		; PHY
	HEX 0B F4	; PHD PEA probe
	DC.W probe
	HEX 2B		; PLD
	STA $01		; [00] b0pp3E
	STA $04		; [03] b1pp3E
	STA $07		; [06] E0pp3E
	STA $0A		; [09] E1pp3E

	; backup
	HEX A7 09	; LDAL [09] E1pp3E
	PHA
	HEX A7 06	; LDAL [06] E0pp3E
	PHA
	HEX A7 03	; LDAL [03] b1pp3E
	PHA
	HEX A7 00	; LDAL [00] b0pp3E
	PHA

	; I/O reads & clear
	LDA #$FF	; mark B0
	HEX 87 00	; STAL [00] b0pp3E, possibly writing I/O
	LDA #0
	HEX 87 06	; STAL [06] E0pp3E
	HEX A7 00	; LDAL [00] b0pp3E, possibly reading I/O
	BEQ .+4		; expect FF or (if unpopulated) B0
	LDA #$10	; B0 high nybble
	STA ZEE-1	; memoize B0 (zero if I/O)
	LDA #$FF	; mark B1
	HEX 87 03	; STAL [03] b1pp3E, possibly writing I/O
	LDA #0
	HEX 87 09	; STAL [09] E1pp3E
	HEX A7 03	; LDAL [03] b1pp3E, possibly reading I/O
	BEQ .+4		; (see BANKMAP for more rigorous validation)
	LDA #$20	; B1 high nybble
	STA ZEE-2	; memoize B1 (zero if I/O)

	; shadow writes & test
	BCS .+8
	LDA #0
	HEX 8F 29C0E0	; STAL NEWVID bank latch OFF
	LDA #$01
	HEX 87 00	; STAL [00] b0pp3E, possibly shadowing to E0
	HEX A7 06	; LDAL [06] E0pp3E
	STA ZEE
	LDA #$02
	HEX 87 03	; STAL [03] b1pp3E, possibly shadowing to E1 (or E0)
	LDA #1
	HEX 8F 29C0E0	; STAL NEWVID bank latch ON
	HEX A7 06	; LDAL [06] E0pp3E
	ORA ZEE		; merge un-latched writes
	ORA ZEE-1	; merge B0 read
	TAY
	HEX A7 09	; LDAL [09] E1pp3E
	ORA ZEE-2	; merge B1 read
	TAX

	; restore
	PLA
	HEX 87 00	; STAL [00] b0pp3E, possibly shadowing to E0
	PLA
	HEX 87 03	; STAL [03] b1pp3E, possibly shadowing to E1
	PLA
	HEX 87 06	; STAL [06] E0pp3E
	PLA
	HEX 87 09	; STAL [09] E1pp3E

	TYA
	HEX 2B 7A	; PLD PLY
	RTS

	; A=B0, X=B1, Y=page index
valid8	PHA
	LDA dpSM
	AND inhbt0,Y	; even bank expectation
	BNE .+6
	LDA #$10	; write inhibited
	BNE evnexp
	LDA #$11	; write shadowed
	CPY #1		; page C0
	BNE evnexp
	LDA #$01	; I/O read/write
evnexp	STA ZEE

	HEX DA		; PHX
	LDA dpSM
	AND inhbt1,Y	; odd bank expectation
	BNE .+6
	LDA #$20	; write inhibited
	BNE oddexp
	LDA #$22	; write shadowed
	CPY #1		; page C0
	BNE oddexp
	LDA #$02	; I/O read/write
oddexp	STA ZEE+1

	CPY #1		; page C0
	BEQ merge
	LDX $6
	HEX 3C		; BIT bnkmsk,X
	DC.W bnkmsk
	BMI latch
	LSR ZEE+1	; latch off
	LSR ZEE+1
	ASL ZEE+1
	ASL ZEE+1
merge	AND #$0F
	ORA ZEE
	STA ZEE		; odd -> even
latch	PLA
	CMP ZEE+1	; verify odd
	BEQ .+4
	ORA #$80	; mark error
	TAX

	PLA
	CMP ZEE		; verify even
	BEQ .+4
	ORA #$80	; mark error
	RTS


	; check one write in each bank
	; BASIC shell verifies 00-EF shadow, F0-FF do not
eachbnk	LDA #0		; inhibit nothing
	HEX 8F 35C0E0	; STAL SHADOW
	STA $6
	TAX		; bank
lpeach	JSR setbnk

	LDA #$20	; HGR1
	SEC
	JSR shadow

	HEX DA		; PHX
	LDX $6
	AND #$0F
	STA rslt+$400,X
	PLA
	AND #$0F	; ignore reads
	STA rslt+$401,X
	INX
	INX
	STX $6
	BNE lpeach
	RTS


	; check precedence of C029 bank latch vs linearization
	; linearization only affects E1/2000-9FFF
	; ...and doesn't occur if bank latch OFF
linear	HEX AF 0020E0	; LDAL E02000
	PHA
	HEX AF 0120E0	; LDAL E02001
	PHA
	HEX AF 0060E0	; LDAL E06000
	PHA
	HEX AF 0020E1	; LDAL E12000
	PHA
	HEX AF 0120E1	; LDAL E12001
	PHA
	HEX AF 0060E1	; LDAL E16000
	PHA
	HEX AF 012000	; LDAL 002001
	PHA
	HEX AF 012001	; LDAL 012001
	PHA

	JSR linmark

	LDX #0
	LDA #$01	; default sanity
	JSR linrw

	LDA #$41	; SHR linearization
	JSR linrw

	LDA #$00	; bank latch OFF
	JSR linrw

	LDA #$40	; SHR linearization + bank latch OFF
	JSR linrw

	DEX		; validate
lpvld8	LDA rslt+$500,X
	CMP linexp,X
	BEQ .+4
	ORA #$80	; mark read error
	STA rslt+$500,X
	LDA rslt+$510,X
	CMP linexp+$10,X
	BEQ .+4
	ORA #$80	; mark write error
	STA rslt+$510,X
	DEX
	BPL lpvld8

	; restore
	PLA
	HEX 8F 012001	; STAL 012001
	PLA
	HEX 8F 012000	; STAL 002001
	PLA
	HEX 8F 0060E1	; STAL E16000
	PLA
	HEX 8F 0120E1	; STAL E12001
	PLA
	HEX 8F 0020E1	; STAL E12000
	PLA
	HEX 8F 0060E0	; STAL E06000
	PLA
	HEX 8F 0120E0	; STAL E02001
	PLA
	HEX 8F 0020E0	; STAL E02000
	RTS

	; linearization expectations
linexp	HEX 1011 2021 1011 2060 1011 1011 1011 1011	; read
	HEX 5031 6041 5031 4121 5041 6021 5041 6021	; write

	; A=C029 state
linrw	STA NEWVID

	; check where reads come from
	HEX AF 0020E0	; LDAL E02000
	STA rslt+$500,X
	HEX AF 0120E0	; LDAL E02001
	STA rslt+$501,X
	HEX AF 0020E1	; LDAL E1200
	STA rslt+$502,X
	HEX AF 0120E1	; LDAL E12001
	STA rslt+$503,X

	; shadow with current linearization state
	LDA #$31
	HEX 8F 012000	; STAL 002001
	LDA #$41
	HEX 8F 012001	; STAL 012001 (may go to E0)

	; check where writes went to
	LDA #$01	; restore default
	STA NEWVID
	HEX AF 0060E0	; LDAL E06000
	STA rslt+$510,X
	HEX AF 0120E0	; LDAL E02001
	STA rslt+$511,X
	HEX AF 0060E1	; LDAL E16000
	STA rslt+$512,X
	HEX AF 0120E1	; LDAL E12001
	STA rslt+$513,X

	; restore markers
	JSR linmark

	INX
	INX
	INX
	INX
	RTS

linmark	LDA #$60	; marker values
	HEX 8F 0060E1	; STAL E16000
	LDA #$20
	HEX 8F 0020E1	; STAL E12000
	LDA #$21
	HEX 8F 0120E1	; STAL E12001
	LDA #$50
	HEX 8F 0060E0	; STAL E06000
	LDA #$10
	HEX 8F 0020E0	; STAL E02000
	LDA #$11
	HEX 8F 0120E0	; STAL E02001
	RTS


	; check that IOLC only shadows IO, not LC
	; ($D000-$FFFF are never shadowed...)
LCread	BIT LCBANK2
	BIT LCBANK2	; RAM, r/w LCBANK2
	HEX AF 00E0E0	; LDAL E0E000
	PHA
	LDA $E000
	PHA

	; write & read
	LDA #$E0
	HEX 8F 00E0E0	; STAL E0E000
	LDA #$0E
	STA $E000	; should not shadow writes
	LDA $E000
	STA rslt+$520
	HEX AF 00E0E0	; LDAL E0E000
	STA rslt+$521
	LDA #$E1
	HEX 8F 00E0E0	; STAL E0E000
	LDA $E000	; should not shadow reads
	STA rslt+$522
	HEX AF 00E0E0	; LDAL E0E000
	STA rslt+$523

	; restore
	PLA
	STA $E000
	PLA
	HEX 8F 00E0E0	; STAL E0E000
	BIT ROMIN	; default ROM, r/o LCBANK2
	RTS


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
