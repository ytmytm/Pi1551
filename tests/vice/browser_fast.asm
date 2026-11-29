; SPDX-License-Identifier: GPL-3.0-or-later
; Independent host-side exerciser for tcbm2sd byte handshakes.
!cpu 6502
!ifndef TRACK { TRACK=0 }
!ifndef SECTOR { SECTOR=0 }
*=$0800
 ; RAMBOard/Parobek returns at EOI before the drive's ROM tail is idle.
 ; Stock VICE behaves the same: wait before the next KERNAL device probe.
ready:
 lda $fef1 : and #3 : bne ready
 bit $fef2 : bpl ready
 jsr $ffcc
 lda #1 : jsr $ffc3
 lda #15 : jsr $ffc3
 lda #1 : sta $0700
!if IMMEDIATE=1 {
 lda #request_end-request : ldx #<request : ldy #>request : jsr $ffbd
 lda #15 : ldx #8 : ldy #15 : jsr $ffba : jsr $ffc0
 bcc +
 jmp failed
+
}
!if IMMEDIATE=0 {
 lda #request_end-request : ldx #<request : ldy #>request : jsr $ffbd
 lda #1 : ldx #8 : ldy #0 : jsr $ffba : jsr $ffc0
 bcc +
 jmp failed
+
 lda #8 : jsr $ffb4
 lda #$70 : jsr $ff96
}
 sei
 lda #0 : sta $fef3 : sta $fef0 : sta $fef2 : sta $9d
 ; $FB is the KERNAL ROM-bank selector, so use the LOAD pointer instead.
 lda #$10 : sta $9e
 lda #0 : sta dav
next:
 lda dav
 bne high
low:
 bit $fef2
 bmi low
 jmp receive
high:
 bit $fef2
 bpl high
receive:
 lda $fef0 : ldy #0 : sta ($9d),y
 inc $9d
 bne +
 inc $9e
+
 ldx $fef1
 lda dav : eor #$40 : sta dav : sta $fef2
 txa : and #3 : beq next
 lda #$40 : sta $fef2
 lda $9d : sta $0703 : lda $9e : sta $0704
 lda #$ff : sta $fef3
transfer_done:
 cli
 jsr $ffab
 jsr $ffcc
 lda #1 : jsr $ffc3
 lda #15 : jsr $ffc3
 lda #$a5 : sta $0700
finished: jmp finished
failed: sta $0701 : lda #$ff : sta $0700 : jmp finished
dav: !byte 0
request:
!if IMMEDIATE=1 {
 !text "U0"
 !if TRACK=0 { !byte $1f }
 !if TRACK>0 { !byte $3f,TRACK,SECTOR }
}
!if DIRECTORY=1 { !text "$" }
!if DIRECTORY=0 {
 !if TRACK=0 { !text "LARGE" }
}
request_end:
