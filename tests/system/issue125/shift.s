* ProDOS 8 SYS, IIgs. No SRQ handler or ADB mode changes.
         xc
         xc
         org   $2000
         dsk   SHIFT.SYSTEM
         typ   SYS
         mx    %11

results  equ   $6000
probe    start
         sei
         cld
         lda   $c036
         sta   speed
         clc
         xce
         rep   #$30
         mx    %00
         phk
         plb
         stz   pos
         jsr   settle
         ldx   #16
drain    sep   #$20
         mx    %10
         lda   $c000
         bpl   empty
         sta   $c010
         rep   #$20
         mx    %00
         jsr   settle
         dex
         bne   drain
empty    sep   #$20
         mx    %10
         lda   $c000
         sta   initial
         lda   $c025
         sta   initial+1
         rep   #$20
         mx    %00
         lda   #$ffff
         sta   results+6
         jsr   wake
         jsr   sample

* Each additional row uses the same tool command. Record the error
* word here, outside the timing-sensitive original pair.
         stz   index
next     ldx   index
         lda   codes,x
         and   #$ff
         sta   data
         pea   $0001
         pea   $0000
         pea   data
         pea   $0011
         ldx   #$0909
         jsl   $e10000
         bcs   failed
         lda   #0
failed   xba
         ldx   pos
         sta   results+6,x
         jsr   sample
         inc   index
         lda   index
         cmp   #12
         bcc   next
         sep   #$30
         mx    %11
         sec
         xce
         jmp   display

* WakeUp data fork $1A7..$1D8, relocated to bank zero. The second
* word load overlaps the first so its low byte is the release code.
         mx    %00
wake     lda   pair
         sta   data
         lda   ticks
         sta   delay
again    pea   $0001
         pea   $0000
         pea   data
         pea   $0011
         ldx   #$0909
         jsl   $e10000
         lda   delay
         beq   done
pause    dec   delay
         bne   pause
         lda   pair+1
         sta   data
         bra   again
done     rts
delay    dw    0
data     dw    0
ticks    dw    $1111
pair     hex   38B817

* Record latch and modifiers on return, after settling, then after
* acknowledging one pending character. Leave Shift state alone.
         mx    %00
sample   ldx   pos
         sep   #$20
         mx    %10
         lda   $c000
         sta   results,x
         lda   $c025
         sta   results+1,x
         rep   #$20
         mx    %00
         jsr   settle
         sep   #$20
         mx    %10
         lda   $c000
         sta   results+2,x
         lda   $c025
         sta   results+3,x
         lda   results+2,x
         bpl   nodata
         sta   $c010
nodata   rep   #$20
         mx    %00
         jsr   settle
         sep   #$20
         mx    %10
         lda   $c000
         sta   results+4,x
         lda   $c025
         sta   results+5,x
         lda   results+4,x
         bpl   clear
         sta   $c010
clear    rep   #$20
         mx    %00
         jsr   settle
         txa
         clc
         adc   #8
         sta   pos
         rts

         mx    %00
settle   ldy   #$2000
spin     dey
         bne   spin
         rts
index    dw    0
pos      dw    0
initial  dw    0
speed    dfb   0
codes    hex   38B80080380080B8382CACB8
         dfb   0

* 40 columns, one photograph. A # prints the next result byte.
         mx    %11
display  sta   $c00c
         sta   $c000
         sta   $c00e
         bit   $c054
         bit   $c051
         jsr   $fc58
         lda   speed
         sta   results+104
         lda   initial
         sta   results+105
         lda   initial+1
         sta   results+106
         lda   #<title
         sta   $80
         lda   #>title
         sta   $81
         stz   pos
char     lda   ($80)
         beq   stop
         inc   $80
         bne   got
         inc   $81
got      cmp   #$23
         beq   num
         cmp   #$40
         beq   skip
         jsr   put
         bra   char
skip     inc   pos
         bra   char
num      ldy   pos
         inc   pos
         lda   results,y
         pha
         lsr
         lsr
         lsr
         lsr
         jsr   digit
         pla
         and   #15
         jsr   digit
         bra   char
digit    cmp   #10
         bcc   decdig
         adc   #6
decdig   clc
         adc   #$30
put      phx
         ora   #$80
         jsr   $fded
         plx
         rts
stop     bra   stop
title    asc   'ADB SENDINFO $11   KEY/MOD   HEX'
         dfb   13,13
         asc   'TEST    CODE NOW    WAIT   NEXT   ERR'
         dfb   13
         asc   'WAKE   38 B8 #/#  #/#  #/#  ----@@'
         dfb   13,13
         asc   'SHIFT +   38 #/#  #/#  #/#  ##'
         dfb   13
         asc   'SHIFT -   B8 #/#  #/#  #/#  ##'
         dfb   13,13
         asc   'A     +   00 #/#  #/#  #/#  ##'
         dfb   13
         asc   'A     -   80 #/#  #/#  #/#  ##'
         dfb   13,13
         asc   'SHIFT +   38 #/#  #/#  #/#  ##'
         dfb   13
         asc   'A     +   00 #/#  #/#  #/#  ##'
         dfb   13
         asc   'A     -   80 #/#  #/#  #/#  ##'
         dfb   13
         asc   'SHIFT -   B8 #/#  #/#  #/#  ##'
         dfb   13,13
         asc   'SHIFT +   38 #/#  #/#  #/#  ##'
         dfb   13
         asc   '/     +   2C #/#  #/#  #/#  ##'
         dfb   13
         asc   '/     -   AC #/#  #/#  #/#  ##'
         dfb   13
         asc   'SHIFT -   B8 #/#  #/#  #/#  ##'
         dfb   13,13
         asc   'START #/#/#  SPEED/KEY/MOD'
         dfb   13
         asc   'PHOTO NOW. RESET TO FINISH.'
         dfb   0
         end
