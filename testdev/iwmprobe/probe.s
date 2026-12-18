* IIgs IWMTest v1.0 diagnostic overlay. Build with build.py.
         xc
         xc
         mx    %11
         org   $3960
         dsk   PROBE
         typ   BIN

slot     equ   $c02d
disk     equ   $c031
speed    equ   $c036
off      equ   $c0e8
on       equ   $c0e9
q6h      equ   $c0ed
q7l      equ   $c0ee
swim     equ   $23e8
timer    equ   $2793
setmode  equ   $2a3e
readbit  equ   $2e9d
ptr      equ   $80
line     equ   $82

* Before any disk switch access. Retain inherited drive, mode and ENABLE.
probe    start
         lda   disk
         sta   entry
         lda   slot
         sta   entry+1
         and   #$40
         beq   internal
         jmp   external
internal lda   speed
         sta   entry+2
         lda   $c035
         sta   entry+3
         ldx   #0
         jsr   sample
         jsr   family5
         jsr   sample
         jsr   family3
         jsr   sample
         jsr   idle
         lda   #4             ; immediate disable for controlled pairs
         jsr   setmode
         bit   $c0ea
         bit   $c0e6
         ldx   #12
         jsr   family5
         jsr   pair
* Isolate CA1 on 5.25 with /ENBL inactive, CA2=CA0=1 and SEL=0.
         lda   disk
         and   #$7f
         sta   disk
         bit   $c0e5
         bit   $c0e1
         bit   q6h
         lda   q7l
         sta   phase
         bit   $c0e3
         lda   q7l
         sta   phase+1
         bit   $c0e2
         lda   q7l
         sta   phase+2
         jsr   clearca
         jsr   family3
         jsr   pair
         jsr   clearca

* Same $2793 routine, $27A4 loop and $0C-$0E variables as the disk.
         lda   entry+2
         sta   fast
         jsr   series
         ldx   #15
move     lda   counts,x
         sta   fast+1,x
         dex
         bpl   move
         lda   entry+2
         and   #$7f
         sta   speed
         sta   slow
         jsr   series
         lda   entry+2
         sta   speed
         lda   rows
         and   #$1f
         jsr   setmode
         lda   entry
         sta   disk
         lda   #<report
         ldx   #>report
         jsr   show
choose   jsr   key
         cmp   #$57           ; W
         beq   opt
         cmp   #$50           ; P
         bne   choose
opt      jmp   writeopt

family5  lda   disk
         and   #$bf
         sta   disk
         rts
family3  lda   disk
         ora   #$40
         sta   disk
         rts
clearca  bit   $c0e0
         bit   $c0e2
         bit   $c0e4
         rts
pair     jsr   sample
         jsr   clearca
         bit   on
         jsr   sample
         bit   off
         jmp   clearca

* The four AND #$80 instructions are ORA #0 in this image.
sample   stx   save
         jsr   swim
         ldx   save
         lda   $33a8
         sta   rows,x
         lda   $33ba
         sta   rows+1,x
         lda   $33f0
         sta   rows+2,x
         lda   $3402
         sta   rows+3,x
         txa
         clc
         adc   #4
         tax
         rts

* Wait out any previous holdover before attempting a mode write.
idle     bit   off
         bit   q6h
         ldy   #0
         ldx   #0
         lda   #16
         sta   limit
waiting  lda   q7l
         and   #$20
         beq   done
         dex
         bne   waiting
         dey
         bne   waiting
         dec   limit
         bne   waiting
         jmp   timeout
done     rts

series   jsr   idle
         lda   #0
         sta   index
         sta   pos
again    ldx   index
         lda   modes,x
         jsr   timer
         ldx   pos
         sta   counts+2,x
         lda   $0e
         sta   counts,x
         lda   $0d
         sta   counts+1,x
         inx
         inx
         inx
         stx   pos
         jsr   idle
         inc   index
         lda   index
         cmp   #4
         bne   again

* Repeat mode 00 with just the overflow return patched to continue.
* A second expiry inside the normal loop still follows the stock exit.
         lda   #$4c
         sta   $27b6
         lda   #<wrap
         sta   $27b7
         lda   #>wrap
         sta   $27b8
         stz   wide
         lda   #0
         jsr   timer
         lda   $0e
         sta   wide+1
         lda   $0d
         sta   wide+2
         lda   #$a9
         sta   $27b6
         lda   #$ff
         sta   $27b7
         lda   #$60
         sta   $27b8
         jsr   idle

* Independent elapsed-time trial. Count VBL rising edges until bit 5 falls.
         lda   #0
         jsr   setmode
         bit   q6h
         ldx   #0
         lda   $c019
         sta   last
         bit   on
         bit   off
vloop    lda   q7l
         and   #$20
         beq   vdone
         lda   $c019
         eor   last
         bpl   vloop
         eor   last
         sta   last
         bpl   vloop
         inx
         bne   vloop
         jmp   timeout
vdone    stx   frames
         rts
wrap     inc   wide
         lda   wide
         cmp   #8
         bcs   over
         jmp   $27a4
over     jmp   timeout

* Optional destructive branch. Repeat original 3.5 preparation with the
* protected disk. Keep the original eject/insert sequence and write timing.
writeopt sta   choice
         lda   #<warning
         ldx   #>warning
         jsr   show
         jsr   key
         cmp   #$59
         beq   consent
         jmp   stop
consent  jsr   $2018         ; restore IWMTest 80-column UI
         jsr   $2110
         jsr   $2409         ; original Status00Test
         jsr   $21cc         ; protected disk out, scratch disk in
         lda   disk
         and   #$40
         beq   blocked
         bit   on
         ldx   #2
         jsr   readbit
         bmi   blocked
         ldx   #6
         jsr   readbit
         bpl   blocked
         bit   off
         lda   choice
         cmp   #$50
         bne   normal
         lda   #$4c
         sta   $28b5
         lda   #<extra
         sta   $28b6
         lda   #>extra
         sta   $28b7
normal   jsr   $27d6
         lda   $340b
         sta   writes
         lda   $340c
         sta   writes+1
         lda   $340d
         sta   writes+3
         lda   #69
         sta   field
         lda   #<written
         ldx   #>written
         jmp   finish
extra    ldx   $c0ec         ; additional handshake before third store
         stx   writes+2
         sta   q6h
         jmp   $28b8
blocked  bit   off
         lda   #<refused
         ldx   #>refused
         jmp   finish
external lda   #<wrong
         ldx   #>wrong
         jmp   finish
timeout  lda   entry+2
         sta   speed
         lda   #<stuck
         ldx   #>stuck
finish   jsr   show
stop     jmp   stop

key      bit   $c010
keywait  lda   $c000
         bpl   keywait
         bit   $c010
         and   #$5f
         rts

* 40-column page 1. Each # consumes one result byte, high nibble first.
show     sta   ptr
         stx   ptr+1
         sta   $c054
         sta   $c00c
         sta   $c000
         sta   $c00e
         ldx   #0
clear    txa
         and   #$7f
         cmp   #$78
         bcs   hole
         lda   #$a0
         sta   $400,x
         sta   $500,x
         sta   $600,x
         sta   $700,x
hole     inx
         bne   clear
         ldx   field
         stz   row
newline  ldy   row
         lda   lows,y
         sta   line
         lda   highs,y
         sta   line+1
         inc   row
         stz   col
get      ldy   #0
         lda   (ptr),y
         beq   endshow
         inc   ptr
         bne   same
         inc   ptr+1
same     cmp   #13
         beq   newline
         cmp   #$23
         beq   number
         jsr   put
         jmp   get
number   cpx   #71
         bne   numeric
         lda   choice
         cmp   #$50
         beq   numeric
         lda   #$2d
         jsr   put
         jsr   put
         inx
         jmp   get
numeric  lda   entry,x
         lsr
         lsr
         lsr
         lsr
         jsr   digit
         lda   entry,x
         and   #15
         jsr   digit
         inx
         jmp   get
digit    cmp   #10
         bcc   decimal
         adc   #6
decimal  clc
         adc   #$30
put      ora   #$80
         ldy   col
         sta   (line),y
         inc   col
endshow  rts
lows     hex   008000800080008028A828A828A828A850D050D050D050D0
highs    hex   040405050606070704040505060607070404050506060707
modes    hex   00010208
save     dfb   0
index    dfb   0
pos      dfb   0
limit    dfb   0
last     dfb   0
row      dfb   0
col      dfb   0
field    dfb   0
choice   dfb   0
entry    ds    4
rows     ds    28
phase    ds    3
fast     ds    17
slow     dfb   0
counts   ds    12
frames   dfb   0
wide     ds    3
writes   ds    4

report   asc   'IWM PROBE 1    RAW HEX    ROM 01/03'
         dfb   13
         asc   'C031 #   C02D #   C036 #   C035 #'
         dfb   13,13
         asc   'SENSE / STATUS     05  07  0D  0F'
         dfb   13
         asc   'AS FOUND           #  #  #  #'
         dfb   13
         asc   'FORCE 5.25         #  #  #  #'
         dfb   13
         asc   'FORCE 3.5          #  #  #  #'
         dfb   13
         asc   '5.25 OFF           #  #  #  #'
         dfb   13
         asc   '5.25 ON            #  #  #  #'
         dfb   13
         asc   '3.5  OFF           #  #  #  #'
         dfb   13
         asc   '3.5  ON            #  #  #  #'
         dfb   13
         asc   '5.25 OFF CA1 0/1/0   #  #  #'
         dfb   13,13
         asc   '36 00      01      02      08      VBL'
         dfb   13
         asc   '# ##/# ##/# ##/# ##/#  #'
         dfb   13
         asc   '   EXTENDED MODE 00  ###'
         dfb   13
         asc   '# ##/# ##/# ##/# ##/#  #'
         dfb   13
         asc   '   EXTENDED MODE 00  ###'
         dfb   13
         asc   'TARGET E766/66  LATCH 001D/1D'
         dfb   13,13
         asc   'PHOTO NOW. RESET TO FINISH.'
         dfb   13
         asc   'OPTIONAL WRITE TEST ON SCRATCH DISK'
         dfb   13
         asc   'W ORIGINAL   P EXTRA PRE-WRITE READ'
         dfb   0
warning  asc   'WARNING - DESTRUCTIVE WRITE TEST'
         dfb   13,13
         asc   'KEEP PROTECTED 3.5 DISK IN DRIVE 1.'
         dfb   13
         asc   'AT EJECT PROMPT REMOVE IT. THEN'
         dfb   13
         asc   'INSERT ONLY A DISPOSABLE 800K BLANK.'
         dfb   13
         asc   'ITS CONTENTS WILL BE DAMAGED.'
         dfb   13,13
         asc   'Y TO PROCEED. ANY OTHER KEY STOPS.'
         dfb   0

written  asc   'IWM WRITE HANDSHAKE - HEX'
         dfb   13,13
         asc   'POLL  READY  PRE3  POST3'
         dfb   13
         asc   ' #     #     #    #'
         dfb   13,13
         asc   'TARGET 01-02 / FF / -- / 3F'
         dfb   13
         asc   'PRE3 ONLY SAMPLED IN P RUN.'
         dfb   13,13
         asc   'PHOTO NOW. RESET TO FINISH.'
         dfb   0
refused  asc   'NO WRITABLE 3.5 DISK. RESET.'
         dfb   0
wrong    asc   'USE INTERNAL SLOT 6. RESET.'
         dfb   0
stuck    asc   'ENABLE TIMEOUT. RESET.'
         dfb   0
