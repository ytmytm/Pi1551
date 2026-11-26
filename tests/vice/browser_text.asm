; SPDX-License-Identifier: GPL-3.0-or-later
; Real KERNAL OPEN/LOAD with absent CR, final CR, and penultimate CR.
*=$2000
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
 jmp failed
+
}
 lda #1 : sta $0700
!if IMAGE_TYPE>0 { +command cdimage,cdend }
 +load filename,fileend,$5000
 lda #2 : sta $0700
 +load directory,dirend,$6000
 lda #3 : sta $0700
 +command rename,renameend
 +load renamed,renamedend,$5800
 lda #$a5 : sta $0700
finished: jmp finished
failed: sta $0701 : lda $0700 : sta $0702 : lda #$ff : sta $0700 : jmp finished
cdimage: !text "CD:TEST.D",IMAGE_TYPE/10+48,IMAGE_TYPE%10+48
cdend:
filename: !text "CHECK"
!if ENDING>0 { !byte 13 }
!if ENDING=2 { !byte 'X' }
fileend:
directory: !text "$:CHECK"
!if ENDING>0 { !byte 13 }
!if ENDING=2 { !byte 'X' }
dirend:
rename: !text "R0:RENAMED=CHECK"
!if ENDING>0 { !byte 13 }
!if ENDING=2 { !byte 'X' }
renameend:
renamed: !text "RENAMED"
renamedend:
