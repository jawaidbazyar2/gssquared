; Disposable GS/OS System:Start for the IIgs smoke test.
; Use GetFileInfoGS to probe Host FST on both sides of QuitGS.
; On first launch ROUNDTRIP is absent. Return to this program after
; BASIC.SYSTEM saves that file and quits. Leave results in text RAM.
         rel
         dsk   START
         typ   S16
         mx    %00
         xc
         xc
main     START
         phk
         plb
         clc
         xce
         rep   #$30
         longa on
         longi on
         jsl   $E100A8
         dw    $2006
         adrl  info
         sta   >$E00404
         lda   #$4853
         sta   >$E00400
         jsl   $E100A8
         dw    $2006
         adrl  check
         sta   >$E00406
         bcc   done
         jsl   $E100A8
         dw    $2029
         adrl  quitpb
         sta   >$E00408
         lda   #$dead
         bra   mark
done     lda   #$600d
mark     sta   >$E00402
halt     bra   halt
info     dw    2
         adrl  hello
         ds    2
check    dw    2
         adrl  result
         ds    2
hello    dw    15
         asc   ':Host:HELLO.TXT'
result   dw    15
         asc   ':Host:ROUNDTRIP'
quitpb   dw    2
         adrl  dest
         dw    $8000
dest     dw    14
         asc   '*:BASIC.System'
         END
