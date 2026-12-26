*
* MASKS.SYSTEM - stationary CRT photography targets, ProDOS 8.
* Apple IIe: HGR and text. IIgs: also SHR, using bank E1 directly.
*
         xc
         xc
         org   $2000
         dsk   MASKS.SYSTEM
         typ   SYS
         mx    %11

kbd      equ   $C000
strobe   equ   $C010
newvid   equ   $C029
border   equ   $C034
shadow   equ   $C035
ptr      equ   $06
bas      equ   $28

MASKS    start
         cld
         sec
         jsr   $FE1F       ; IIgs ID routine clears carry
         bcs   begin
         lda   #'A'
         sta   first
         lda   newvid
         sta   oldvid
         lda   border
         sta   oldbdr
         and   #$F0
         sta   border
         lda   $C022
         sta   oldtext
         lda   #$F0
         sta   $C022       ; white text on black
         lda   shadow
         sta   oldshad
         and   #$FA        ; enable shadowing for text 1 and HGR 2
         sta   shadow
begin    bit   strobe
         jsr   menu

waitkey  lda   kbd
         bpl   waitkey
         bit   strobe
         and   #$7F
         cmp   #$1B
         beq   quit
         cmp   #'?'
         beq   help
         cmp   #$08        ; left
         beq   prev
         cmp   #$15        ; right
         beq   next
         cmp   #$0D
         beq   next
         cmp   #$20
         beq   next
         and   #$DF
         cmp   first
         bcc   waitkey
         cmp   #'S'
         bcs   waitkey
         bcc   show
help     jsr   menu
         jmp   waitkey
prev     lda   current
         cmp   first
         beq   last
         bcc   last
         dec   current
         lda   current
         bne   show
last     lda   #'R'
         bne   show
next     lda   current
         beq   restart
         cmp   #'R'
         beq   restart
         clc
         adc   #1
         bne   show
restart  lda   first
show     sta   current
         cmp   #'O'
         bcs   legacy
         jsr   drawshr
         jmp   waitkey
legacy   jsr   textmode
         lda   current
         cmp   #'Q'
         bcs   letters
         jsr   drawhgr
         jmp   waitkey
letters  jsr   drawtext
         jmp   waitkey

quit     jsr   textmode
         jsr   $FC58       ; HOME
         lda   first
         cmp   #'A'
         bne   exit
         lda   oldvid
         sta   newvid
         lda   oldtext
         sta   $C022
         lda   oldbdr
         sta   border
         lda   oldshad
         sta   shadow
exit     jsr   $BF00       ; ProDOS QUIT
         dfb   $65
         da    qparms
         jmp   begin
qparms   hex   04000000000000

* Use page 1 text, full screen, no firmware cursor or keyboard echo.
textmode sta   $C000       ; 80STORE off
         sta   $C00C       ; 40 columns
         bit   $C054
         bit   $C056
         bit   $C052
         bit   $C051
         lda   first
         cmp   #'A'
         bne   textdone
         lda   oldvid
         and   #$3F
         sta   newvid
textdone rts

menu     jsr   textmode
         jsr   $FB39       ; normal text window
         jsr   $FC58
         lda   #$FF
         sta   $32         ; normal, not inverse
         lda   #<title
         ldy   #>title
         jsr   puts
         lda   first
         cmp   #'A'
         bne   common
         lda   #<gslist
         ldy   #>gslist
         jsr   puts
common   lda   #<list
         ldy   #>list
         jsr   puts
         lda   current
         beq   menudone
         ora   #$80
         jsr   $FDF0
menudone rts

puts     sta   ptr
         sty   ptr+1
         ldy   #0
putloop  lda   (ptr),y
         beq   putdone
         ora   #$80
         jsr   $FDF0       ; COUT1
         iny
         bne   putloop
putdone  rts

* A-F: 320 fields. G-K: 640 crosses. L/M: 320/640 bars. N: black.
* Color index 1 is repeated in all four 640 subpalettes. Index 0
* is always black. Leave the other fifteen scanline palettes alone.
drawshr  sec
         sbc   #'A'
         asl
         tax
         php
         sei
         lda   newvid
         ora   #$40        ; linear E1; don't flash text between SHR targets
         sta   newvid
         clc
         xce
         rep   #$30
         mx    %00
         phx
         lda   #0
         ldx   #30
palzero  stal  $E19E00,x
         dex
         dex
         bpl   palzero
         plx
         lda   modes,x
         phx
         ldx   #198
scbloop  stal  $E19D00,x
         dex
         dex
         bpl   scbloop
         plx
         lda   fills,x
         phx
         ldx   #31998
fillloop stal  $E12000,x
         dex
         dex
         bpl   fillloop
         cmp   #0
         bne   shrdone

* Only crosses have a zero fill. First 2-bit pixel of byte 80
* is x=320. Draw y=100 last so the intersection is solid.
         ldx   #0
vline    lda   #$0040
         stal  $E12050,x
         txa
         clc
         adc   #160
         tax
         cpx   #32000
         bcc   vline
         ldx   #158
         lda   #$5555
hline    stal  $E15E80,x
         dex
         dex
         bpl   hline
shrdone  plx
         lda   colors,x
         stal  $E19E02
         stal  $E19E0A
         stal  $E19E12
         stal  $E19E1A
         sep   #$30
         mx    %11
         sec
         xce
         lda   newvid
         ora   #$80
         sta   newvid
         plp
         rts

colors   da    $FFF,$F00,$0F0,$00F,$888,$444
         da    $FFF,$F00,$0F0,$00F,$888
         da    $FFF,$FFF,$000
modes    da    0,0,0,0,0,0
         da    $8080,$8080,$8080,$8080,$8080
         da    0,$8080,0
fills    da    $1111,$1111,$1111,$1111,$1111,$1111
         da    0,0,0,0,0
         da    $1010,$4444,$1111

* Page 2 keeps the system program at $2000 out of the picture.
* Each 128-byte group holds three 40-byte rows and eight holes.
drawhgr  lda   #0
         sta   ptr
         lda   #$40
         sta   ptr+1
         ldx   #$7F
         lda   current
         cmp   #'O'
         beq   group
         ldx   #0
group    txa
         ldy   #119
hfill    sta   (ptr),y
         dey
         bpl   hfill
         cpx   #0
         bne   advance
         lda   #1          ; x=140, bit 0 of byte 20
         ldy   #20
         sta   (ptr),y
         ldy   #60
         sta   (ptr),y
         ldy   #100
         sta   (ptr),y
advance  lda   ptr
         eor   #$80
         sta   ptr
         bne   group
         inc   ptr+1
         lda   ptr+1
         cmp   #$60
         bne   group
         cpx   #0
         bne   hshow
         ldy   #39
         lda   #$7F
hrow     sta   $4228,y     ; y=96
         dey
         bpl   hrow
hshow    bit   $C057
         bit   $C055
         bit   $C050
         rts

* BASCALC supplies the page 1 row address. With 80STORE on, PAGE2
* selects auxiliary (even columns), PAGE1 main (odd columns).
drawtext lda   #0
         sta   row
         sta   $C001
trow     lda   row
         jsr   $FBC1
         ldy   #0
         ldx   #0
         lda   current
         cmp   #'R'
         bne   tmain
         sta   $C00D
taux     bit   $C055
         lda   sample,x
         ora   #$80
         sta   (bas),y
         inx
         bit   $C054
tmain    lda   sample,x
         ora   #$80
         sta   (bas),y
         inx
         iny
         cpy   #40
         beq   tnext
         lda   current
         cmp   #'R'
         beq   taux
         bne   tmain
tnext    inc   row
         lda   row
         cmp   #24
         bne   trow
         sta   $C000
         rts

sample   asc   'ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789   '
         asc   'ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789   '
title    asc   'MASKS - CRT PHOTO TARGETS'
         dfb   13,13,0
gslist   asc   'SHR 320 FIELDS / 640 CROSSES'
         dfb   13
         asc   '    FIELD   CROSS'
         dfb   13
         asc   '      A       G     WHITE'
         dfb   13
         asc   '      B       H     RED'
         dfb   13
         asc   '      C       I     GREEN'
         dfb   13
         asc   '      D       J     BLUE'
         dfb   13
         asc   '      E       K     GRAY 888'
         dfb   13
         asc   '      F             GRAY 444'
         dfb   13,13
         asc   'L/M 320/640 BARS   N BLACK'
         dfb   13,0
list     asc   'O/P HGR WHITE/CROSS'
         dfb   13
         asc   'Q/R 40/80 COLUMN TEXT'
         dfb   13,13
         asc   'LETTER: SELECT    ?: THIS MENU'
         dfb   13
         asc   'SPACE/RIGHT: NEXT    LEFT: BACK'
         dfb   13
         asc   'ESC: QUIT'
         dfb   13,13
         asc   'LAST TARGET: '
         dfb   0

first    dfb   $4F
current  dfb   0
row      dfb   0
oldvid   dfb   0
oldtext  dfb   0
oldbdr   dfb   0
oldshad  dfb   0
         end
