; SPDX-License-Identifier: GPL-3.0-or-later
; Ordinary stock-ROM LOAD before/after intercepted fast transfers.
!cpu 6502
*=$2000
 lda #2 : sta $0700
 lda #5 : ldx #<name : ldy #>name : jsr $ffbd
 lda #1 : ldx #8 : ldy #0 : jsr $ffba
 lda #0 : ldx #0 : ldy #$58 : jsr $ffd5
 bcs fail
 lda #6 : sta $0700
 lda #1 : ldx #<directory : ldy #>directory : jsr $ffbd
 lda #1 : ldx #8 : ldy #0 : jsr $ffba
 lda #0 : ldx #0 : ldy #$60 : jsr $ffd5
 bcs fail
 lda #$a5 : sta $0700
finished: jmp finished
fail: sta $0701 : lda $0700 : sta $0702 : lda #$ff : sta $0700 : jmp finished
name: !text "SAVED"
directory: !text "$"
