; SPDX-License-Identifier: GPL-3.0-or-later
; Boot via the installed KERNAL LOAD vector, including Parobek's dispatch.
!cpu 6502
*=$0800
 lda #0 : sta $06f0
 lda #name_end-name : ldx #<name : ldy #>name : jsr $ffbd
 lda #1 : ldx #8 : ldy #SECONDARY : jsr $ffba
 lda #0 : ldx #1 : ldy #$10 : jsr $ffd5
 bcs failed
 stx $06f2 : sty $06f3
 lda #$a5 : sta $06f0
finished: jmp finished
failed: sta $06f1 : lda #$ff : sta $06f0 : jmp finished
name: !binary "boot-name.bin"
name_end:
