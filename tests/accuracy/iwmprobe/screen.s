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
