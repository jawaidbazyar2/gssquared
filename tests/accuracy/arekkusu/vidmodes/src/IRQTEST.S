	processor 6502	; (c) arekkusu 2025-2026
	seg program	; written in (the increasingly
	org $6000	; ill-suited) 8bitworkshop/dasm

	MAC SAMEPAGE
	IF >{1} != >{2}
	ERR
	ENDIF
	ENDM

_SYS	equ 1		; sys id

ZEE	equ $EE		; ZP unused
RDVBL	equ $C019	; //e:0x80=active, IIgs:0x80=VBL
VGCINT	equ $C023	; gs:7=IRQ, 6-5=status, 2-1=enable
LANGSEL	equ $C02B	; gs:bit4=50Hz
VPOS	equ $C02E	; gs
HPOS	equ $C02F	; gs
SCANINT	equ $C032	; gs:bit6-5=clear 1-sec, SCB
CLKDATA	equ $C033	; gs
CLKCTRL	equ $C034	; gs:bit3-0=border
CYAREG	equ $C036	; gs:bit7=speed
INTEN	equ $C041	; gs:bit4-3=enable 1/4-sec, VBL
INTFLG	equ $C046	; gs:bit5=AN3, bit4-3=status, b0=IRQ
INTCLR	equ $C047	; gs:clear 1/4-sec and VBL
SNIFF	equ GRAFX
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

	; init entrypoint
	JMP getSys

; IIgs IRQ test suite, arekkusu 2025-2026
; written to resolve documentation ambiguities,
; and improve MAME emulation.
;
; This verifies a few VGC/MegaII IRQ behaviors,
; and simulates programmer errors that *should* hang.
; (because I made those errors, and MAME didn't hang!)
; All tests were verified on Apple IIgs ROM3 hardware.
;
; Overall strategy:
; * a sequence of tests, which are invoked one at a
;   time via a BASIC shell that interprets the results.
; * each test contains a number of subtests, sharing
;   common setup and generally focusing on one area.
; * a failed subtest will generally abort the rest of
;   that tests's subtests.
;
; Caveats:
; * SCC/DOC/ADB/slot IRQs aren't tested at all.
;
; Documentation:
; These resources are available online:
; * Apple IIgs Hardware Reference Second Edition
; * Apple IIgs Firmware Reference
; * Programming the 65816 (Eyes/Lichty)
; * Apple IIc Technical Reference Second Edition
; * Understanding the Apple IIe (Sather)
; * Apple II I/O Page @ MG's Apple II Site
;
; Documentation problems:
; These resources are misleading:
; * Programming the Apple IIgs (Andrews)
; * Apple IIe Technical Reference (1985, 1987)
; These both state IOUDIS/RDDHIRES are available,
; but they are only on the IIc. RDDHIRES is
; replaced on the IIgs INTFLAG bit5.
;
; The IIgs Hardware Reference warns to use a RMW
; instruction sequence when modifying C032, but
; given that it reads the floating bus, this is
; questionable advice. For example, TRB $40 will
; definitely reset bit6, but a random value will
; be written to bit5. We STA/Z here instead.
;
; Summary of findings:
; (these are un- or under-documented elsewhere)
; * status bits in C023/C046 can be set by HW events
;   without setting the corresponding enable bit.
; * status bits in C023/C046 are sticky; once set
;   they remain so until manually cleared.
;   (contrast with i.e. C019)
; * an IRQ is triggered when the status and enable
;   bits are both set.  However, setting an enable
;   bit when status is already set doesn't trigger.
; * clearing a VGC enable bit clears the IRQ bit,
;   but not the status bit, and doesn't lower the IRQ.
; * clearing a MegaII enable bit clears the IRQ bit,
;   but not the status bit, and does lower the IRQ.
; * Both VGC and MegaII IRQs are signaled in C046 bit0,
;   but only VGC IRQs are signaled in C023 bit7.
; * C032/C047 read the floating bus.
; * C032 is documented as undefined when writing a 1,
;   the actual behavior is that IRQs are not cleared.
; * C047 is largely undocumented, the actual behavior
;   is that any read/write clears VBL and 1/4-sec IRQs.
; * reading the C02E/C02F counters resets the SCB
;   status bit in C023 (like writing to C032), this
;   can be problematic if you attempt to measure when
;   SCB IRQs occur using VERTCNT ^_^;
; * C07E IOUDIS doesn't exist (C07X is MegaII IRQ ROM).
; * C07F RDDHIRES doesn't exist (but see C046 bit5).
; * exiting an IRQ handler without clearing the IRQ
;   source should re-jump to the IRQ vector immediately
;   after RTI (level-triggered IRQ line is still asserted).
; * leaving an IRQ unclaimed eventually goes to the
;   ProDOS 8 handler (at DFxx LC bank 1) which will
;   spinloop "RESTART SYSTEM" after 256 unclaimed IRQs.
; * 1/4-sec IRQs use the same timing mechanism as the
;   FLASH text rate, which means they are actually
;   3.75 Hz (NTSC) or 3.125 Hz (PAL), not 4.0 Hz, and
;   always trigger on scanline 256 (wrapped to 250 or 200.)
; * 1-sec IRQs really trigger every second, and are not
;   tied to NTSC/PAL or any particular scanline.
; * [unrelated] floating bus reads on the IIgs differ
;   from 8-bit Apples, which redundantly scan out video
;   memory during HBL/VBL.  The IIgs HBL instead has 5
;   cycles of MegaII "memory refresh" followed by 20
;   cycles of VGC reading the SCB/palette SHR memory.
;   (It is instructive to visualize this, by saving a
;   full "screen capture" using only floating bus reads.)
;   This means that clearing i.e. HGR to "all black" can
;   return "not black" if a floating bus read occurs
;   during HBL/VBL.  A workaround here limits floating
;   bus reads to occur only during active video scanout.
;
args	equ $0300
;i: 0=test
;o: 1=res 2=subtest
testIRQ SUBROUTINE
	PHP
	SEI

	BIT HIRES	; setup for floating bus
	BIT GFULL
	BIT PAGE1

	LDY args+0	; starting test
	LDX #0		; starting subtest
	LDA testlo,Y	; jump table
	STA ZEE
	LDA testhi,Y
	STA ZEE+1
	JMP (ZEE)

	; test index jump table
testhi	DC >main,>cntr,>cint,>iscb,>ivbl,>iqtr,>isec,>hvgc,>hmg2
testlo	DC <main,<cntr,<cint,<iscb,<ivbl,<iqtr,<isec,<hvgc,<hmg2

	;   constant....floating bus
	;   VGC MG2 FLG SCN CLR
regs	HEX 23  41  46  32  47

rdregs	LDX #4		; reset status bits before reading,
rdlp	LDY regs,X	; so that multiple readings match
	JSR fltBusY
wrregs	STA args,X	; SMC destination
	DEX
	BPL rdlp
	RTS

	; WAR MegaII/VGC address bus during HBL/VBL
	; by waiting for active video.
fltBusY	SEC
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
fltRd	LDA $C000,Y	; read floating bus
	RTS

	; Some cycle-counting timing below needs
	; a dependable clock speed, so we use 1MHz.
	; There is no extra handing for accelerators,
	; i.e. if there is a ZipGS, we assume that
	; CPSFollow is enabled.
goSlow	LDA #$80
	HEX 1C 36 C0	; TRB CYAREG
	RTS

goBack	BIT sysGS
	BVC wasSlow
	LDA #$80
	HEX 0C 36 C0	; TSB CYAREG
wasSlow	RTS

goMX00	CLC
	HEX FB		; XCE
	HEX C2 30	; REP #$30
	RTS

goMX01	CLC
	HEX FB		; XCE
	HEX C2 10	; REP #$10
	RTS

goEmu	SEC
	HEX FB		; XCE
	RTS

	; VGC query-with-timeout
waitVGC	JSR goMX01	; wait for any bit in A
	HEX A0		; LDY	x=0
	DC.W 0
	SAMEPAGE spinVGC,failVGC
spinVGC	INY		; 2
	BMI failVGC	; 2	allow about 1/3 sec @ 1MHz
	BIT VGCINT	; 4
	BEQ spinVGC	; 3
	HEX C2 80	; REP #$80
	JSR goEmu
	RTS
failVGC	LDA #$FF	; fail timeout
	BMI .-6

	; MegaII query-with-timeout
waitMG2	JSR goMX01	; wait for any bit in A
	HEX A0		; LDY	x=0
	DC.W 0
	SAMEPAGE spinMG2,failMG2
spinMG2	INY		; 2
	BMI failMG2	; 2	allow about 1/3 sec @ 1MHz
	BIT INTFLG	; 4
	BEQ spinMG2	; 3
	HEX C2 80	; REP #$80
	JSR goEmu
	RTS
failMG2	LDA #$FF	; fail timeout
	BMI .-6

clrSCB	LDA #$40	; linearize SHR
	HEX 0C 29 C0	; TSB NEWVIDEO
	LDA #0		; no IRQ
	LDX #$C8
inscb	HEX 9F FF 9C E1	; STAL,X SCBs
	DEX
	BNE inscb
	LDA #$40	; delinearize SHR
	HEX 1C 29 C0	; TRB NEWVIDEO
	RTS

; Read some IRQ-related softswitches, to verify
; if they are readable or return floating bus.
;
main	LDA #$FF
	JSR clrHGR	; HGR = all white
	BIT GRAFX	; HGR floating bus readback
	LDA #$08
	STA wrregs+1
	JSR rdregs

	LDA #$00
	JSR clrHGR	; HGR = all black
	LDA #$10
	STA wrregs+1
	JSR rdregs

	; init SHR SCBs for later tests
	; (on cold boot, memory is nondeterministic)
	JSR clrSCB

	; verify readable softswitches
	LDX #0
vrlp	LDA args+$08,X
	EOR args+$10,X	; all bits should be constant
	BNE exit	; fail X@AA
	INX
	CPX #3
	BCC vrlp

	; verify floating bus softswitches
vrlp1	LDA args+$08,X
	EOR #$FF
	BNE exit	; readback1 must be FF
	INX
	CPX #5
	BCC vrlp1

vrlp2	LDA args+$10-2,X
	BNE exit	; readback2 must be 00
	INX
	CPX #7
	BCC vrlp2

exit	STA args+1	; 0=pass, !0=fail
	STX args+2	; subtest index
	LDA #$80	; exit SHR
	HEX 1C 29 C0	; TRB NEWVIDEO
	BIT GTEXT
	JSR goBack	; restore speed
	PLP
	RTS

; Verify MegaII counters basic sanity
; (we depend on counters in later tests...)
;
cntr	JSR goSlow
	LDA HPOS
	EOR HPOS	; must be dynamic
	HEX 3A		; DEC
	CMP #$FF
	BEQ exit	; fail 0@FF

	INX
	LDA VPOS
	BPL .-3		; wait for active/bottom VBL
	LDA VPOS	; (broken emulators will hang)
	BMI .-3		; wait for top VBL
	CMP #$7D	; first line of NTSC
	BNE try50
	LDA LANGSEL
	AND #$10	; bit4=0 if NTSC
	JMP exit	; fail 2@10
try50	CMP #$64	; first line of PAL
	BNE exit	; fail 2@XX
	LDA LANGSEL
	AND #$10	; bit4=1 if PAL
	EOR #$10
	ASL
	JMP exit	; fail 1@20

; Verify MegaII counters interaction with VGCINT
;
; Reading either counter clears VGCINT bit5 (SCB status)
;
; This is undocumented in the IIgs Hardware/Firmware Ref
; (but see "Cortland Custom ICs", page 45...)
;
cint	LDA VGCINT	; IRQ, SCB should be off
	AND #$AF
	BNE fail1	; fail 0@XX

	; verify clean state, with SHR on
	INX
	JSR goSlow	; wait loops @ 1MHz
	LDA #$80	; bit7=SHR
	HEX 0C 29 C0	; TSB NEWVIDEO (allow SCB)
	LDA #$20	; wait for SCB status bit
	JSR waitVGC	; (should never be set without SCBs)
	BPL fail1	; fail 1@20

	INX		; enable SCB on one scanline
	JSR upSCB	; (but don't enable SCB IRQs)
	LDA #$20	; wait for SCB status bit
	JSR waitVGC	; (should be set sometime soon)
	BMI fail1	; fail 2@FF

	INX
	STY VPOS	; write counter (should no-op)
	JSR getSCB	; SCB should still be on
	EOR #$20
	BNE fail1	; fail 3@20

	INX
	STY HPOS	; write other counter (should no-op)
	JSR getSCB	; SCB should still be on
	EOR #$20
	BNE fail1	; fail 4@20

	INX
	LDA VPOS	; read counter (clears status)
	JSR getSCB	; SCB should be clear
	BNE fail1	; fail 5@20

	INX
	LDA #$80	; bit7=SHR
	HEX 1C 29 C0	; TRB NEWVIDEO (disallow SCB)
	LDA #$20	; wait for SCB status bit
	JSR waitVGC	; (should never be set without SHR)
	BPL fail1	; fail 6@20

	INX
	LDA #$80	; bit7=SHR
	HEX 0C 29 C0	; TSB NEWVIDEO (allow SCB)
	LDA #$20	; wait for SCB status bit
	JSR waitVGC	; (should be set again 1 frame later)
	BMI fail1	; fail 7@FF

	INX
	LDA HPOS	; read other counter (clears status)
	JSR getSCB	; SCB should be clear
	BNE fail1	; fail 8@20

	INX
	LDA #$00	; IRQ off
	HEX 8F B7 9D E1	; STAL scanline 183 SCB
	LDA #$A0	; wait for IRQ or SCB status bit
	JSR waitVGC	; (should never be set)
	BPL fail1	; fail 9@X0

	; not tested here, but if you access the counters
	; within an IRQ handler, they work exactly like
	; writing to C032: bit5 and bit7 are cleared, and
	; the IRQ is lowered.

	LDA #0
fail1	JMP exit

getSCB	LDA VGCINT	; sizecoding
	AND #$20	; bit5
	RTS

; Verify VGC SCB IRQs
;
; Verify triggering/clearing status, scanline accuracy,
; IRQ enable, simple handler, unhandled IRQ re-trigger,
; and clearing the enable bit within the handler.
;
iscb	LDA #$DF	; clear SCB bit only
	STA SCANINT	; (unlikely to already be set)
	JSR getSCB	; should be clear
	BNE fail1	; fail 0@20

	INX
	JSR goSlow	; wait loops @ 1MHz
	JSR upSCB	; SHR and enable SCB bit (but not IRQ)
	LDA #$20	; wait for SCB status bit
	JSR waitVGC	; (should be set sometime soon)
	BMI fail1	; fail 1@FF timeout

	INX
	LDA #$BF	; clear 1-sec bit only
	STA SCANINT
	LDA VGCINT	; no IRQ should have fired yet
	BMI fail1	; fail 2@80

	INX		; SCB should still be set
	AND #$20
	EOR #$20
	BNE fail2	; fail 3@20

	INX
	LDA #$20	; try writing status bit
	HEX 1C 23 C0	; TRB VGCINT (read-only, should nop)
	JSR getSCB	; should still be set
	EOR #$20
	BNE fail2	; fail 4@20

	INX
	HEX 9C 32 C0	; STZ SCANINT re-clear
	LDA VGCINT	; check if all cleared
	BNE fail2	; fail 5@XX

	INX
	JSR getSCB	; wait for SCB status bit
	BEQ .-3		; (timeout caught in 1@)
	LDA VPOS	; (clears the SCB status)
	CMP #$DB	; scanline 182/3
	BNE fail2	; fail 6@XX

	INX
	JSR getSCB	; wait for SCB status bit
	BEQ .-3		; (timeout caught in 1@)
	LDY #0		; enable SCB IRQ handler
	JSR waitIRQ	; (bit5 is already set)
	LDA args+3	; C023 at time of IRQ
	BIT ZEE+1	; should not have fired immediately
	BMI fail2	; fail 7@XX

	INX
	EOR #$A0	; bits7,5 should be set at IRQ
	AND #$A0
	BNE fail2	; fail 8@X0

	INX
	LDA args+4	; bits7,5 should be clear after IRQ
	AND #$A0
	BNE fail2	; fail 9@X0

	; Verify an uncleared SCB IRQ stays asserted
	; and immediately re-triggers the handler
	; (heading towards ProDOS system death)
	INX
	LDY #4		; enable SCB IRQ (unhandled)
	JSR waitIRQ	; should re-trigger IRQs
	; this clear is required, else hang
	HEX 9C 32 C0	; STZ SCANINT	clear IRQ source
	LDA #$EE
	BIT ZEE-1	; should have re-triggered immediately
	BPL fail2	; fail A@EE

	INX
	LDA args+5
	AND #$A2	; bit7,5 should be set before disable
	EOR #$A2	; bit1   should be set before disable
	BNE fail2	; fail B@XX

	; VGC clears IRQ bit (but does not lower IRQ)
	INX
	LDA args+6
	AND #$A2	; bit7 should be clear after disable
	EOR #$20	; bit1 should be clear after disable
	BNE fail2	; fail C@XX

	LDA #0
fail2	JMP exit

; Verify MegaII VBL IRQs
;
; Similar tests as SCBs, plus C019 and line 192 invariance,
; and VGCINT (non-)interaction.
;
ivbl	HEX 9C 47 C0	; STZ INTCLR	(unlikely to be set)
	JSR getVBL	; should be clear
	BNE fail2	; fail 0@08

	; like the VGC, MegaII status bits get set
	; even if the IRQ is not enabled
	INX
	JSR goSlow	; wait loops @ 1MHz
	LDA #$08	; wait for VBL status bit
	JSR waitMG2	; (should be set sometime soon)
	BMI fail2	; fail 1@FF timeout

	; VBL should trigger at line 192
	INX
	LDA VPOS
	CMP #$E0	; scanline 192/3
	BNE fail2	; fail 2@XX

	; C019 should also be set now
	INX
	LDA RDVBL	; high bit set during VBL
	AND #$80	; (polarity is reverse of //e)
	EOR #$80
	BNE fail2	; fail 3@80

	; C019 should turn back off during active video
	INX
	LDA RDVBL
	BMI .-3		; (broken emulators will hang)
	LDA VPOS
	CMP #$80	; scanline 0/1
	BNE fail2	; fail 4@XX

	; unlike C019, the MegaII bit doesn't turn back off
	INX
	JSR getVBL	; should still be set
	EOR #$08
	BNE fail2	; fail 5@08

	; Reading a MegaII video counter
	; should not clear the VBL status bit
	INX
	LDA VPOS	; read counter
	JSR getVBL	; should still be set
	EOR #$08
	BNE fail2	; fail 6@10

	INX
	LDA #$08	; try writing status bit
	HEX 1C 46 C0	; TRB INTFLG (read-only, should nop)
	JSR getVBL	; should still be set
	EOR #$08
	BNE fail2	; fail 7@10

	INX
	LDA #$FF	; write all 1's (any write clears)
	STA INTCLR
	JSR getVBL	; should be clear
	BNE fail2	; fail 8@08

	INX
	JSR getVBL	; wait for VBL status bit
	BEQ .-3		; (timeout caught in 1@)
	LDY #1		; enable VBL IRQ handler
	JSR waitIRQ	; (bit3 is already set)
	LDA args+3	; C046 at time of IRQ
	BIT ZEE+1	; should not have fired immediately
	BMI fail3	; fail 9@XX

	INX
	EOR #$09	; bits3,0 should be set at IRQ
	AND #$09
	BNE fail3	; fail A@0X

	INX
	LDA args+4	; bits3,0 should be clear after IRQ
	AND #$09
	BNE fail3	; fail B@0X

	; repeat with SHR, behavior shouldn't change
	INX
	LDA #$80	; bit7=SHR
	HEX 0C 29 C0	; TSB NEWVIDEO (200 lines, not 192)
	JSR getVBL
	BEQ .-3		; (timeout caught in 1@)
	LDA VPOS
	CMP #$E0	; still scanline 192/3
	BNE fail3	; fail C@XX

	INX
	LDA RDVBL	; high bit set during VBL
	AND #$80	; (polarity is reverse of //e)
	EOR #$80
	BNE fail3	; fail D@80

	INX
	LDA RDVBL
	BMI .-3		; (broken emulators will hang)
	LDA VPOS
	CMP #$80	; scanline 0/1
	BNE fail3	; fail E@XX

	INX
	JSR getVBL	; should still be set
	EOR #$08
	BNE fail3	; fail F@08

	INX
	LDA INTCLR	; (reads also clear)
	JSR getVBL	; should be clear
	BNE fail3	; fail G@08

	; Verify an uncleared VBL IRQ stays asserted
	; and immediately re-triggers the handler
	; (heading towards ProDOS system death)
	INX
	LDY #5		; enable VBL IRQ (unhandled)
	JSR waitIRQ	; should re-trigger IRQs
	; this clear is not required
;	HEX 9C 47 C0	; STZ INTCLR	clear IRQ source
	LDA #$EE
	BIT ZEE-1	; should have re-triggered immediately
	BPL fail3	; fail H@EE

	INX
	LDA args+5
	AND #$09	; bit3 should be set before disable
	EOR #$09	; bit0 should be set before disable
	BNE fail3	; fail I@XX

	; MegaII clears IRQ bit (and lowers IRQ, unlike VGC)
	INX
	LDA args+6
	AND #$09	; bit3   should be set after disable
	EOR #$08	; bit0 should be clear after disable
	BNE fail3	; fail J@XX

	; verify non-interaction with VGCINT
        INX
        HEX 9C 32 C0	; STZ SCANINT ensure clear
        LDA #$08	; VBL IRQ (no handler, but SEI)
	HEX 0C 41 C0	; TSB INTEN MegaII
	JSR waitMG2	; wait for VBL status bit & IRQ
	LDA VGCINT	; MegaII IRQ is not a VGC IRQ
        HEX 9C 41 C0	; STZ INTEN clear IRQ source
	BMI fail3	; fail K@8X

	LDA #0
fail3	JMP exit

getVBL	LDA INTFLG	; sizecoding
	AND #$08	; bit3
	RTS

; Verify MegaII 1/4-sec IRQs
;
; Similar tests as VBL, plus verify AN3 and IRQ rate
;
iqtr	LDX #3
tryqtr	HEX 9C 47 C0	; STZ INTCLR	(unlikely to be clear)
	DEX		; (could have triggered just now)
	BEQ fail3	; fail 0@10
	JSR getQTR	; check if it is clear
	BNE tryqtr	; unlucky timing, try again

	LDX #1
	JSR goSlow	; wait loops @ 1MHz
	LDA #$10	; wait for qtr status bit
	JSR waitMG2	; (should be set sometime soon)
	BMI fail3	; fail 1@FF timeout

	INX		; no IRQ should have fired yet
	LDA INTFLG
	AND #$01	; bit0=IRQ
	BNE fail3	; fail 2@01

	; Reading a MegaII video counter
	; should not clear the qtr status bit
	INX
	LDA VPOS	; read counter
	JSR getQTR	; qtr should still be set
	EOR #$10
	BNE fail3	; fail 3@10

	INX
	LDA #$10	; try writing status bit
	HEX 1C 46 C0	; TRB INTFLG (read-only, should nop)
	JSR getQTR	; qtr should still be set
	EOR #$10
	BNE fail3	; fail 4@10

	INX
	HEX 9C 47 C0	; STZ INTCLR re-clear
	LDA INTFLG	; verify all cleared
	AND #$19
	BNE fail3	; fail 5@XX

	INX		; no IRQ should fire yet
	LDA INTFLG	; spin until qtr triggers
	AND #$11
	BEQ .-5		; (timeout caught in 1@)
	AND #$01
	BNE fail3	; fail 6@01

	INX
	LDY #2		; enable qtr IRQ handler
	JSR waitIRQ	; (bit4 is already set)
	LDA args+3	; C046 at time of IRQ
	BIT ZEE+1	; should not have fired immediately
	BMI fail4	; fail 7@XX

	INX
	EOR #$11	; bits4,0 should be set at IRQ
	AND #$11
	BNE fail4	; fail 8@XX

	INX
	LDA args+4	; bits4,0 should be clear after IRQ
	AND #$11
	BNE fail4	; fail 9@XX

	; verify AN3
	; (C07F RDDHIRES is non-functional on the IIgs,
	;  C046 is a replacement, not an addition)
	; (C07E RDIOUDIS is non-functional on the IIgs,
	;  C071..7F are interrupt vectors in MegaII ROM.)
	INX
	LDA INTFLG	; annunciators are cleared at reset...
	STA ZEE		; (Sather UTA2E Fig7.1)
	AND #$20	; ...but AN2 and AN3 are set during
	EOR #$20	; boot by ROM @ FF/B475
	BNE fail4	; fail A@20

	INX
	LDA ZEE
	ASL
	ASL
	ASL
	ROL
	AND #$01	; AN3 now in bit0
	STA ZEE+1
	EOR #$01
	TAY
	STA $C05E,Y	; toggle AN3 off
	LDA INTFLG
	LDY ZEE+1
	STA $C05E,Y	; restore AN3 on
	EOR ZEE		; verify toggled
	AND #$20
	EOR #$20
	BNE fail4	; fail B@20

	INX
	LDA INTFLG
	EOR ZEE		; verify restored
	AND #$20
	BNE fail4	; fail C@20

	; measure vblanks between QTR signals: both NTSC and PAL
	; should have 16 vblanks, and the QTR signal fires on
	; line 256 when VERTCNT wraps to line 250 (NTSC) or 200 (PAL)
	LDA #$7D	; expect NTSC wrap to line 250
	JSR qtrtime	; D,E,F
	BNE fail4

	LDA #$64	; expect PAL wrap to line 200
	JSR qtrtime	; G,H,I
	BNE fail4

	LDA #0
fail4	JMP exit

getQTR	LDA INTFLG	; sizecoding
	AND #$10	; bit4
	RTS

; Verify VGC 1-second interrupts
;
; Similar tests as 1/4-sec, plus MegaII interaction
;
isec	LDX #3
	LDA #$BF	; clear 1-sec bit only
trysec	STA SCANINT	; (unlikely to already be clear)
	DEX		; (could have triggered just now)
	BEQ fail4	; fail 0@BF
	BIT VGCINT	; check if it is clear
	BVS trysec	; unlucky timing, try again

	LDX #1
	JSR goSlow	; wait loops @ 1MHz
	LDA #$40
	JSR waitVGC
	BPL gotsec
	LDA #$40	; wait another 1/3 sec
	JSR waitVGC
	BPL gotsec
	LDA #$40	; wait last 1/3 sec
	JSR waitVGC
	BMI fail4	; fail 1@FF

gotsec	INX
	LDA #$DF	; clear SCB bit only
	STA SCANINT
	BIT VGCINT	; 1-sec should still be set
	BVC fail4	; fail 2@DF

	INX		; no IRQ should have fired yet
	BMI fail5	; fail 3@DF

	; Reading a MegaII video counter
	; should not clear the 1-sec status bit
	INX
	LDA VPOS	; read counter
	BIT VGCINT	; 1-sec should still be set
	BVC fail5	; fail 4@DF

	INX
	LDA #$40	; try writing status bit
	HEX 1C 23 C0	; TRB VGCINT (read-only, should nop)
	BIT VGCINT	; should still be set
	BVC fail5	; fail 5@40

	INX
	HEX 9C 32 C0	; STZ SCANINT re-clear
	LDA VGCINT	; verify all cleared
	BNE fail5	; fail 6@XX

	INX		; no IRQ should fire yet
	LDA VGCINT	; spin until 1-sec triggers
	BMI fail5	; fail 7@XX
	BVC .-5		; (timeout caught in 1@)

	INX
	LDY #3		; enable 1-sec IRQ handler
	JSR waitIRQ	; (bit6 is already set)
	LDA args+3	; C023 at time of IRQ
	BIT ZEE+1	; should not have fired immediately
	BMI fail5	; fail 8@XX

	INX
	EOR #$C0	; bits7-6 should be set at IRQ
	AND #$C0
	BNE fail5	; fail 9@X0

	INX
	LDA args+4	; bits7-6 should be clear after IRQ
	AND #$C0
	BNE fail5	; fail A@X0

	; verify interaction with MegaII status
	INX
	LDA args+7	; bit0 should be set at IRQ
	EOR #$01	; (even though not a MegaII IRQ)
	AND #$01
	BNE fail5	; fail B@01

	INX
	LDA args+8	; bit0 should be clear after IRQ
	AND #$01	; (even though not a MegaII IRQ)
	BNE fail5	; fail C@01

	; One way to verify the 1-sec IRQ rate is to compare
	; the C02E/2F video counters around the VGCINT signal:
	; NTSC video shows a delta of -[1319..1326] cycles every
	; second (about 20.3 scanlines) which corresponds to the
	; difference between 60 Hz and the actual 59.92 Hz CRT.
	;
	; However, we don't measure that here.  Instead, we verify
	; that the RTC seconds value remains constant except right
	; around the VGCINT signal, when it must advance by one
	; second: the RTC forwards the 1SEC line to the VGC, which
	; sets the status bit, and may raise IRQ, if enabled.
	;
	; Note that unlike the "quarter" second IRQ, the 1-sec
	; IRQ rate is independent of the 50/60 Hz display rate.
	LDA #$00	; test NTSC
	JSR SECtime	; D,E
	BNE fail5

	LDA #$10	; test PAL
	JSR SECtime	; F,G
	BNE fail5

	LDA #0
fail5	JMP exit

qtrtime	INX
	STA ZEE
	AND #$10
	EOR #$10
	STA ZEE-1	; NTSC/PAL bit
	LDA LANGSEL
	STA ZEE+1	; save original NTSC/PAL
	AND #$EF
	ORA ZEE-1
	STA LANGSEL	; set NTSC/PAL
	HEX 9C 47 C0	;	STZ INTCLR re-clear
	JSR getQTR	;18	spin until qtr triggers (on line 256)
	BEQ .-3		; 2
	LDA RDVBL	; 4	coarse test: must fire during VBL
	EOR #$80	; 2
	BMI qtrdone	; 2	fail D@VV, z=0
	LDA VPOS	; 4	(22 cycles after qtr)
	INX
	SEC		; precise test:
	SBC ZEE		; must fire on 7D (NTSC) or 64 (PAL)
	BNE qtrdone	; fail E@DD, z=0
	INX
	HEX 9C 47 C0	; STZ INTCLR re-clear
	LDY #0
qtrskip	BIT RDVBL
	BPL .-3		; skip active
	INY		; count VBLs...
qtrwait	BIT RDVBL
	BPL qtrskip	; check qtr until active
	JSR getQTR
	BEQ qtrwait
	CPY #$11	; 16 frames between qtrs (same as IOU FLASH timer)
	BEQ qtrdone
	TYA		; fail F@YY, z=0
qtrdone	PHP
	LDY ZEE+1	; restore original NTSC/PAL
	STY LANGSEL
	PLP
	RTS		; z=1 on success

SECtime	INX
	STA ZEE
	LDA LANGSEL
	STA ZEE+1	; save original NTSC/PAL
	AND #$EF
	ORA ZEE
	STA LANGSEL	; set NTSC/PAL
	HEX 9C 32 C0	; STZ SCANINT re-clear
	BIT VGCINT	; spin until 1-sec triggers
	BVC .-3
	JSR readSEC	; reference RTC seconds
	STA ZEE
	HEX 9C 32 C0	; STZ SCANINT re-clear
waitSEC	JSR readSEC
	BIT VGCINT
	BVS tickSEC	; spin until 1-sec triggers
	SEC		; seconds low byte shouldn't change
	SBC ZEE		; until 1-sec signal
	BNE SECdone	; fail D@DD, z=0
	BEQ waitSEC
tickSEC	INX
	JSR readSEC	; re-read after tick
	CLC		; seconds low byte should change by 1
	SBC ZEE		; fail E@DD, z=0
SECdone PHP
	LDY ZEE+1	; restore original NTSC/PAL
	STY LANGSEL
	PLP
	RTS

	; read clock data, like the Misc toolset @ ROM3 FF/BA8B
	; (note C034 bit 5 is inverted from the Hardware Reference)
readSEC	LDA #$81	; read 32-bit seconds, low byte
	STA CLKDATA
	LDA CLKCTRL
	AND #$3F
	ORA #$A0	; start, write, control
	STA CLKCTRL
	BIT CLKCTRL	; wait for write
	BMI .-3
	LDA #$E0	; start, read, control
	HEX 0C 34 C0	; TSB CLKCTRL
	BIT CLKCTRL	; wait for read
	BMI .-3
	LDA #$20	; un-control
	HEX 1C 34 C0	; TRB CLKCTRL
	LDA CLKDATA	; data
	RTS

; Hang the system with VGC SCB IRQs
;
; Leaving the IRQ enabled with no handler
; should hit ProDOS system death very quickly
;
hvgc	JSR clrSCB
	LDY #6		; SCB hang
	; programmer error: skip clearing VGCINT
	JSR waitIRQ
	; SHR, SCB and VGCINT are left enabled,
	; but the handler has been removed
	; also SEI, so re-allow IRQs now
	CLI
	; wait a while, the next unclaimed IRQ
	; (one frame later on scanline 183)
	; should lead to system death
	JSR goSlow	; wait loops @ 1MHz
	LDA #$A0	; wait for IRQ or SCB status bit
	JSR waitVGC	; (should die waiting)
	; if we didn't die, clean up so test is repeatable
	JSR noSCB
	JMP exit	; fail 0@XX if we didn't hang

; Hang the system with MegaII 1/4-sec IRQs
;
; Leaving the IRQ uncleared
; should deadlock very quickly
;
hmg2	LDY #7		; 1/4-sec hang
	; programmer error: skip clearing INTCLR
	JSR waitIRQ	; should deadlock
	; handler doesn't clear IRQ source, but returns CLC
	; so never goes to ProDOS, just spins forever
	LDA #$08
	JMP exit	; fail 0@08 if we didn't hang

waitIRQ	HEX DA 5A	; PHX PHY
	LDX vcIRQ,Y	; Y=handler index
	HEX DA		; PHX
	HEX BF 01 00 E1	; LDAL,X
	STA args+24	; save original vector
	HEX BF 02 00 E1	; LDAL,X
	STA args+25
	HEX BF 03 00 E1	; LDAL,X
	STA args+26
	TYA
	ASL		; Y*=2
	TAY
	LDA doIRQ,Y	; load new vector
	HEX 9F 01 00 E1	; STAL,X
	LDA doIRQ+1,Y
	HEX 9F 02 00 E1	; STAL,X
	LDA #0
	HEX 9F 03 00 E1	; STAL,X
	HEX BB		; TYX
	HEX FC		; JSR (abs,X)
	DC.W onIRQ
	HEX 64 EE	; STZ ZEE	IRQ counter
	LDA #$FF
	STA ZEE+1	; will remain FF if immediate IRQ
	STA ZEE-1	; will remain FF if immediate re-IRQ
	CLI		; (inexact delay until IRQ fires)
spin	BIT ZEE
	BMI unspin	; IRQ(s) fired
	; if we get here, it means the first IRQ did
	; not fire immediately, i.e. setting an enable
	; bit when a status bit is already set should
	; not immediately assert IRQ-- it is the setting
	; of the status bit which asserts.
	HEX 64 EF	; STZ ZEE+1	not immediate
	BEQ spin	; still waiting for first IRQ
	; if we get here, it means subsequent IRQs did
	; not re-trigger immediately after RTI, which
	; is wrong if IRQ sources are left uncleared.
	; note: the "unhdl" handler patches the RTI
	; address to skip directly to unspin
	HEX 64 ED	; STZ ZEE-1	not immediate
	BVC spin	; wait for IRQ
unspin	SEI		; AXY preserved from onIRQ
	HEX FC		; JSR (abs,X)
	DC.W noIRQ
	HEX FA		; PLX
	LDA args+24	; load original vector
	HEX 9F 01 00 E1	; STAL,X
	LDA args+25
	HEX 9F 02 00 E1	; STAL,X
	LDA args+26
	HEX 9F 03 00 E1	; STAL,X
	HEX 7A FA	; PLY PLX
	RTS

; 65816 interrupt vectors...........................
; EIRQ/BRK  FFFE > C074          NIRQ    FFEE > C074
; RESET     FFFC > FA62
; ENMI      FFFA > 03FB          NNMI    FFEA > 03FB
; EABORT    FFF8 > C079          NABORT  FFE8 > C079
;                                NBRK    FFE6 > C071
; ECOP      FFF4 > C07B          NCOP    FFE4 > C07B
;
; IRQ/BRK JMPL to E1/0010, ABORT/COP JMPL to FF/BC54
;
; The main IRQ dispatch at E1/0010:
;    JSLs to .......... when .......................
; SCAN    -> E1/0028-2B VGCINT C023      bits A2 set
; VBL     -> E1/0030-33 MegaII C041&C046 bit   3 set
; QTR     -> E1/0038-3B MegaII C041&C046 bit   4 set
; 1SEC    -> E1/0054-57 VGCINT C023      bits C4 set
;
onIRQ	DC.W onSCB, onVBL, onQTR, onSEC, onSCB, onVBL, onSCB, onQTR
noIRQ	DC.W noSCB, noMG2, noMG2, noVGC, noSCB, noMG2, hgVGC, noMG2
doIRQ	DC.W doVGC, doMG2, doMG2, doVGC, unhdl, unVBL, doVGC, hgMG2
vcIRQ	HEX  28     30     38     54     28     30     28     38

	; turn on/off each IRQ source
onVBL	LDA #$08	; VBL IRQ
	BNE onQTR+2
onQTR	LDA #$10	; 1/4 second IRQ
	HEX 0C 41 C0	; TSB INTEN MegaII
	RTS
noMG2	LDX INTFLG
	STX args+5	; memoize before
	HEX 1C 41 C0	; TRB INTEN MegaII
	LDX INTFLG	; (bit0 should be cleared)
	STX args+6	; memoize after
	RTS
onSCB	JSR upSCB
	LDA #$02	; SCB IRQ
	BNE onSEC+2
onSEC	LDA #$04	; one second IRQ
	HEX 0C 23 C0	; TSB VGCINT
	RTS
noSCB	LDA #$00	; IRQ off
	HEX 8F B7 9D E1	; STAL scanline 183 SCB
	LDA #$80	; bit7=SHR
	HEX 1C 29 C0	; TRB NEWVIDEO
	LDA #$02
noVGC	LDX VGCINT
	STX args+5	; memoize before
	HEX 1C 23 C0	; TRB VGCINT
	LDX VGCINT	; (bit7 should be cleared)
	STX args+6	; memoize AFTER
hgVGC	RTS		; should hang if uncleared
upSCB	LDA #$80	; bit7=SHR
	HEX 0C 29 C0	; TSB NEWVIDEO (must be linear)
	LSR		; bit6=IRQ
	HEX 8F B7 9D E1	; STAL scanline 183 SCB
	RTS

	; clear each IRQ source
	; we memoize some state to inspect later,
	; and verify exactly which bits change
doVGC	LDA VGCINT
	STA args+3	; memoize before
	LDA INTFLG
	STA args+7	; memoize before
	HEX 9C 32 C0	; STZ SCANINT	clear bit6-5
	LDA VGCINT
	STA args+4	; memoize after
	LDA INTFLG
	STA args+8	; memoize after
	HEX 80		; BRA
	DC doCMN-.-1
	; programmer error here, clearing wrong bits
	; should quickly deadlock, re-triggering IRQs
hgMG2	HEX 9C 46 C0	; STZ INTFLAG (not INTCLR)
	HEX 80		; BRA
	DC doCMN-.-1
doMG2	LDA INTFLG
	STA args+3	; memoize before
	HEX 9C 47 C0	; STZ INTCLR
	LDA INTFLG
	STA args+4	; memoize after
doCMN	DEC ZEE		; unblock spinloop
exCMN	CLC		; IRQ handled
	HEX 6B		; RTL

	; don't handle anything, instead wait for
	; the IRQ to re-trigger 64 times before
	; forcibly aborting the spinloop
unhdl	INC ZEE		; count IRQs
	BIT ZEE
	BVC exCMN	; expect IRQ to re-trigger immediately
	HEX A3 04	; LDA 4,S
	ORA #4		; SEI in pushed P
	HEX 83 04	; STA 4,S
	LDA #<unspin	; RTI back to unspin
	HEX 83 05	; STA 5,S
	LDA #>unspin
	HEX 83 06	; STA 6,S
	BNE exCMN	; abort (IRQ source isn't cleared!)

unVBL	INC ZEE		; count IRQs
	BIT ZEE
	BVC exCMN	; expect IRQ to re-trigger immediately
	HEX A3 05	; LDA 5,S
	ORA #4		; SEI in pushed P
	HEX 83 05	; STA 5,S
	LDA #<unspin	; RTI back to unspin
	HEX 83 06	; STA 6,S
	LDA #>unspin
	HEX 83 07	; STA 7,S
	BNE exCMN	; abort (IRQ source isn't cleared!)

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
