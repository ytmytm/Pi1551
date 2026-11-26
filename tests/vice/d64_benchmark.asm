; SPDX-License-Identifier: GPL-3.0-or-later
; MODE 0 = installed LOAD vector, 1 = immediate U0, 2 = OPEN/TKSA $70.
; All modes transfer the same PRG, blank TED and disable host interrupts.
!cpu 6502
*=$0800
 sei
 lda $ff06 : and #$ef : sta $ff06
 lda $ff13 : and #$fd : sta $ff13
 jsr $ffcc
 lda #1 : jsr $ffc3
 lda #15 : jsr $ffc3
 jsr ready
measure_start:
 lda #request_end-request : ldx #<request : ldy #>request : jsr $ffbd
!if MODE=0 {
 lda #1 : ldx #8 : ldy #1 : jsr $ffba
 lda #0 : ldx #0 : ldy #$10 : jsr $ffd5
 bcs failed
}
!if MODE=1 {
 lda #15 : ldx #8 : ldy #15 : jsr $ffba : jsr $ffc0
 bcs failed
}
!if MODE=2 {
 lda #1 : ldx #8 : ldy #0 : jsr $ffba : jsr $ffc0
 bcs failed
 lda #8 : jsr $ffb4
 lda #$70 : jsr $ff96
}
!if MODE>0 {
 ; Header lands at $0ffe/$0fff; payload at $1000 just like ordinary LOAD.
 lda #$fe : sta $9d : lda #$0f : sta $9e
 lda #0 : sta $fef3 : sta $fef0 : sta $fef2 : sta dav
next:
 lda dav : bne high
low: bit $fef2 : bmi low
 jmp receive
high: bit $fef2 : bpl high
receive:
 lda $fef0 : ldy #0 : sta ($9d),y
 inc $9d : bne +
 inc $9e
+
 ldx $fef1
 lda dav : eor #$40 : sta dav : sta $fef2
 txa : and #3 : beq next
 lda #$40 : sta $fef2
 lda #$ff : sta $fef3
}
 jsr ready
 jsr $ffab : jsr $ffcc
 lda #1 : jsr $ffc3
 lda #15 : jsr $ffc3
 jsr ready
 lda #$a5 : sta $0700
measure_done: jmp measure_done
failed: sta $0701 : lda #$ff : sta $0700
failure_stop: jmp failure_stop
ready:
 lda $fef1 : and #3 : bne ready
 bit $fef2 : bpl ready
 rts
dav: !byte 0
request:
!if MODE=1 { !text "U0" : !byte $1f }
 !text "BENCH"
request_end:
