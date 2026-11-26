; SPDX-License-Identifier: GPL-3.0-or-later
; Selected using the real BOOT.T2SD browser, loaded through TKSA $70.
!cpu 6502
*=$1001
 !byte $0b,$10,$0a,$00,$9e
 !text "8192"
 !byte 0,0,0
 !fill $2000-*,0
 lda #$5a
 sta $0710
finished: jmp finished
