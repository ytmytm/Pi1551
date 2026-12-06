; SPDX-License-Identifier: GPL-3.0-or-later
; Load and run the supplied U0 test through the real KERNAL and image browser.
!cpu 6502
*=$7000
    lda #cdend-cd : ldx #<cd : ldy #>cd : jsr $ffbd
    lda #15 : ldx #8 : ldy #15 : jsr $ffba : jsr $ffc0
    lda #15 : jsr $ffc3
    lda #nameend-name : ldx #<name : ldy #>name : jsr $ffbd
    lda #1 : ldx #8 : ldy #0 : jsr $ffba
    lda #0 : ldx #$01 : ldy #$10 : jsr $ffd5
    bcs fail
    jsr $1010
    lda #$a5 : sta $0700
finished: jmp finished
fail:
    lda #$ff : sta $0700
    jmp finished
cd: !text "CD:TEST.D82"
cdend:
name: !text "U0TEST"
nameend:
