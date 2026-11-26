; SPDX-License-Identifier: GPL-3.0-or-later
; Real Plus/4 KERNAL file IO; monitor checks stage and payloads.
!cpu 6502
*=$2000
!macro stage .n { lda #.n : sta $0700 }
!macro name .s,.e { lda #.e-.s : ldx #<.s : ldy #>.s : jsr $ffbd }
!macro command .s,.e {
 +name .s,.e
 lda #15 : ldx #8 : ldy #15 : jsr $ffba : jsr $ffc0
 lda #15 : jsr $ffc3
}
!macro load .s,.e,.addr {
 +name .s,.e
 lda #1 : ldx #8 : ldy #0 : jsr $ffba
 lda #0 : ldx #<.addr : ldy #>.addr : jsr $ffd5
 bcc +
 jmp fail
+
}
 +stage 1
!if IMAGE_TYPE > 0 { +command cdimage,cdimageend }
 +stage 2
 +name savename,savenameend
 lda #1 : ldx #8 : ldy #0 : jsr $ffba
 lda #0 : sta $f8 : lda #$50 : sta $f9
 lda #$f8 : ldx #$01 : ldy #$54 : jsr $ffd8
 bcc +
 jmp fail
+
 +stage 3
 +load savename,savenameend,$5800
 +stage 4
 +name seqwrite,seqwriteend
 lda #4 : ldx #8 : ldy #4 : jsr $ffba : jsr $ffc0
 ldx #4 : jsr $ffc9
 ldx #0
- lda text,x : jsr $ffd2 : inx : cpx #8 : bne -
 jsr $ffcc
 ; A second PRINT# resumes the same open channel after UNLISTEN.
 ldx #4 : jsr $ffc9 : lda #'!' : jsr $ffd2
 jsr $ffcc : lda #4 : jsr $ffc3
 +stage 5
 +name seqread,seqreadend
 lda #4 : ldx #8 : ldy #4 : jsr $ffba : jsr $ffc0
 ldx #4 : jsr $ffc6
 ldx #0
- jsr $ffcf : sta $06e0,x : inx : cpx #4 : bne -
 jsr $ffcc
 ; GET#/INPUT# may release TALK between reads.
 ldx #4 : jsr $ffc6 : ldx #4
- jsr $ffcf : sta $06e0,x : inx : cpx #9 : bne -
 jsr $ffcc : lda #4 : jsr $ffc3
 +stage 6
 +load directory,directoryend,$6000
 +stage $a5
finished: jmp finished
fail: sta $0701 : lda $0700 : sta $0702 : +stage $ff : jmp finished
cdimage: !text "CD:TEST.D",IMAGE_TYPE/10+48,IMAGE_TYPE%10+48
cdimageend:
savename: !text "SAVED"
savenameend:
seqwrite: !text "PRINTED,S,W"
seqwriteend:
seqread: !text "PRINTED,S,R"
seqreadend:
directory: !text "$"
directoryend:
text: !text "ONE",13,"TWO",13
