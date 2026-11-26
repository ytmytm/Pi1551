; SPDX-License-Identifier: GPL-3.0-or-later
; Prime the TPI through real KERNAL OPEN/status/CLOSE before monitor-deposited PRGs.
!cpu 6502
*=$0800
 lda #0 : sta $06f0
 lda #2 : ldx #<name : ldy #>name : jsr $ffbd
 lda #15 : ldx #8 : ldy #15 : jsr $ffba : jsr $ffc0
 bcs fail
 ldx #15 : jsr $ffc6
 ldx #0
next:
 jsr $ffcf : sta $0400,x : inx
 cmp #13 : beq done
 jsr $ffb7 : bne done
 cpx #60 : bne next
done:
 jsr $ffcc : lda #15 : jsr $ffc3
 lda #$a5 : sta $06f0
finished: jmp finished
fail: sta $06f1 : lda #$ff : sta $06f0 : jmp finished
name: !text "UI"
