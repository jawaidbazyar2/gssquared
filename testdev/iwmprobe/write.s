* Probe 2. Overlay on the pinned v1.0 system file. All results in one photo.
         xc
         xc
         mx    %11
         org   $3960
         dsk   PROBE
         typ   BIN

ptr      equ   $80
line     equ   $82
off      equ   $c0e8
on       equ   $c0e9
hs       equ   $c0ec
load     equ   $c0ed
read     equ   $c0ee
write    equ   $c0ef
sense    equ   $2e9d
control  equ   $2d0e
trial    equ   $2846
third    equ   $28b5
post     equ   $28b8

probe    start
         lda   $c02d
         and   #$40
         beq   begin
         jmp   refuse
begin    lda   $c036
         sta   entry
         jsr   $2409         ; original protected-disk preparation
         bit   on
         ldx   #2
         jsr   sense
         bmi   unsafe
         ldx   #6
         jsr   sense
         bmi   unsafe
         bit   off
         stz   $338f         ; require fresh eject result (STAT_02 + 2)
         jsr   $21cc
         lda   $338f
         bpl   unsafe
         lda   #<warning
         ldx   #>warning
         jsr   show
         jsr   key
         cmp   #$59
         bne   unsafe
         jsr   check
         lda   #$60          ; stop original seek at first write
         sta   trial
         jsr   $27d6
         lda   #$8d
         sta   trial
         jsr   check
         ldx   #11
         jsr   sense         ; restore original ready selector
         bmi   unsafe
         sei
         jmp   tests
unsafe   bit   off
refuse   lda   #<blocked
         ldx   #>blocked
         jmp   finish
check    lda   $c031
         and   #$40
         beq   unsafe
         bit   on
         ldx   #2
         jsr   sense
         bmi   unsafe
         ldx   #6
         jsr   sense
         bpl   unsafe
         rts

* Keep the v1.0 first and second stores, poll code and starvation delay.
* Each trial begins in read mode. Stop at the first POST3 sample.
tests    lda   #$60
         sta   post+3
* Redirect only a taken first-byte wait branch. Fail safely if Q7
* restart never makes the buffer ready. Sweep code ends at $28CB.
         lda   #$79          ; $2853 + $79 = $28CC
         sta   $2852
         lda   #$4c
         sta   $28cc
         lda   #<waiting
         sta   $28cd
         lda   #>waiting
         sta   $28ce
         ldy   #0
repeat   sty   idx
         jsr   run
         ldy   idx
         sta   wvals,y
         lda   $340b
         sta   polls,y
         lda   $340c
         sta   ready,y
* D: only the trailing JMP differs from W.
         lda   #$4c
         sta   post
         lda   #<delayed
         sta   post+1
         lda   #>delayed
         sta   post+2
         jsr   run
         ldy   idx
         sta   dvals,y
         lda   #$ad
         sta   post
         lda   #$ec
         sta   post+1
         lda   #$c0
         sta   post+2
* C: same instructions as P, substitute a VBL read for the handshake.
         lda   #$4c
         sta   third
         lda   #<extra
         sta   third+1
         lda   #>extra
         sta   third+2
         lda   #$19
         sta   extra+1
         jsr   run
         ldy   idx
         sta   cvals,y
         lda   #$ec
         sta   extra+1
         jsr   run
         ldy   idx
         sta   pvals,y
         lda   before
         sta   pre,y
         lda   #$8d
         sta   third
         lda   #$ed
         sta   third+1
         lda   #$c0
         sta   third+2
         iny
         cpy   #4
         beq   sweep
         jmp   repeat
extra    ldx   hs
         stx   before
         sta   load
         jmp   post
delayed  lda   hs
         rts
run      bit   read
         bit   hs
         ldy   #0
         lda   #0
         jsr   trial
         rts
waiting  dey
         beq   giveup
         jmp   $284e
giveup   jsr   shutdown
         lda   #<timeout
         ldx   #>timeout
         jmp   finish

* Tail from $28B8 through $28CB is disposable after seek.
sweep    stz   idx
next     ldy   idx
         ldx   delays,y
         lda   #$ad
         sta   post,x
         lda   #$ec
         sta   post+1,x
         lda   #$c0
         sta   post+2,x
         lda   #$60
         sta   post+3,x
         lda   #$ea
fill     dex
         sta   post,x
         bne   fill
         jsr   run
         ldy   idx
         sta   samples,y
         inc   idx
         cpy   #7
         bne   next

* Stop each fresh two-byte trial just before store 3.
         lda   #$60
         sta   third
         jsr   run
         lda   hs
         ldx   hs
         ldy   hs
         sta   reads
         stx   reads+1
         sty   reads+2
         lda   #$ff
         sta   load
         ldx   hs
         sta   load
         ldy   hs
         sta   load
         lda   hs
         stx   more
         sty   more+1
         sta   more+2
         lda   hs
         sta   more+3

* Compare restart via Q7 and a brief ENABLE pulse with Q7 left high.
         jsr   run
         lda   hs
         sta   qvals
         bit   read
         bit   load
         lda   #$ff
         sta   write
         lda   hs
         ldx   hs
         ldy   hs
         sta   qvals+1
         stx   qvals+2
         sty   qvals+3
         jsr   run
         lda   hs
         sta   evals
         bit   off
         bit   on
         lda   #$ff
         sta   load
         lda   hs
         ldx   hs
         ldy   hs
         sta   evals+1
         stx   evals+2
         sty   evals+3
         bit   read
         jsr   media
         jsr   shutdown
         lda   #<report
         ldx   #>report
         jmp   finish
pause    ldx   #0
spin     dex
         bne   spin
         rts
shutdown bit   read
         ldx   #9
         jsr   control
         bit   off
         rts

* Three distinctive repeated patterns on the same track. Measure longest
* runs before and after. Include all circular alignments of each pattern.
media    ldx   #1            ; select lower head for both scans and all bursts
         jsr   sense
         jsr   scan
         ldx   #2
copy     lda   peaks,x
         sta   prior,x
         dex
         bpl   copy
         bit   load
         lda   #$de
         sta   write
         jsr   burst
         sta   left
         jsr   pause
         lda   #$ee
         sta   load
         jsr   burst
         sta   left+1
         jsr   pause
         bit   read
         bit   load
         lda   #$fa
         sta   write
         jsr   burst
         sta   left+2
         jsr   pause
         bit   read
         jmp   scan

* Bound a stuck ready poll. X counts stores still outstanding.
burst    ldx   #96
         ldy   #0
again    bit   hs
         bpl   busy
         sta   load
         dex
         bne   again
         txa
         rts
busy     dey
         bne   again
         txa
         rts

* $5000 is above the loaded system file. Table values 1,2,3 name patterns.
scan     ldx   #0
zero     stz   $5000,x
         inx
         bne   zero
         ldy   #3
pattern  lda   #0
         sta   peaks-1,y
         lda   markers-1,y
         sta   rotate
         lda   #8
         sta   limit
rot      ldx   rotate
         tya
         sta   $5000,x
         asl   rotate
         bcc   shifted
         inc   rotate
shifted  dec   limit
         bne   rot
         dey
         bne   pattern
         stz   prev
         stz   limit
         stz   limit+1
         bit   read
fetch    lda   hs
         bpl   count
         tax
         lda   $5000,x
         beq   clearseq
         cmp   prev
         beq   match
         sta   prev
         stz   streak
match    tax
         inc   streak
         lda   streak
         cmp   peaks-1,x
         bcc   count
         sta   peaks-1,x
         bra   count
clearseq stz   prev
count    dec   limit
         bne   fetch
         dec   limit+1
         bne   fetch
         rts

finish   jsr   show
stop     jmp   stop
         put   screen.s
markers  hex   DEEEFA
delays   hex   0102030406080C10
limit    ds    2
rotate   dfb   0
prev     dfb   0
streak   dfb   0
idx      dfb   0
before   dfb   0
row      dfb   0
col      dfb   0
field    dfb   0
choice   dfb   0
entry    ds    1
polls    ds    4
ready    ds    4
wvals    ds    4
dvals    ds    4
cvals    ds    4
pre      ds    4
pvals    ds    4
samples  ds    8
reads    ds    3
more     ds    4
qvals    ds    4
evals    ds    4
prior    ds    3
peaks    ds    3
left     ds    3
warning  asc   'IWM PROBE 2 - DESTRUCTIVE TEST'
         dfb   13,13
         asc   'ONLY A DISPOSABLE WRITABLE 800K DISK'
         dfb   13
         asc   'IN THE FIRST 3.5 DRIVE IS SAFE.'
         dfb   13
         asc   'THIS TEST DESTROYS DISK DATA.'
         dfb   13,13
         asc   'Y TO PROCEED. ANY OTHER KEY STOPS.'
         dfb   0
blocked  asc   'STOPPED. CHECK MEDIA AND SLOT 6. RESET.'
         dfb   0
timeout  asc   'FIRST BYTE READY TIMEOUT. RESET.'
         dfb   0
report   asc   'IWM PROBE 2    HEX   SPEED #'
         dfb   13
         asc   'TRIAL       1  2  3  4'
         dfb   13
         asc   'POLL        # # # #'
         dfb   13
         asc   'READY       # # # #'
         dfb   13
         asc   'W DIRECT    # # # #'
         dfb   13
         asc   'D JMP       # # # #'
         dfb   13
         asc   'C VBL       # # # #'
         dfb   13
         asc   'P PRE       # # # #'
         dfb   13
         asc   'P POST      # # # #'
         dfb   13,13
         asc   'CYCLES +2  +4  +6  +8 +12 +16 +24 +32'
         dfb   13
         asc   'POST   #  #  #  #  #  #  #  #'
         dfb   13,13
         asc   'STARVE      # # #'
         dfb   13
         asc   'WR 3/4/5    # # #  NEXT #'
         dfb   13
         asc   'Q7 RESET    # # # #'
         dfb   13
         asc   'EN PULSE    # # # #'
         dfb   13,13
         asc   'MEDIA       DE EE FA'
         dfb   13
         asc   'BEFORE      # # #'
         dfb   13
         asc   'AFTER       # # #'
         dfb   13
         asc   'UNSENT      # # #'
         dfb   13
         asc   'PHOTO NOW. RESET TO FINISH.'
         dfb   0
