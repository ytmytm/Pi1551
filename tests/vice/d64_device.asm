; Exercise actual DEV output, KERNAL command transport and LOAD at both addresses.
*=$0800
start:
    lda #0
    sta $0700
    lda #8
    sta device
    jsr ready8
    jsr change
    lda #1
    sta $0700
    lda #9
    sta device
    jsr ready9
    jsr status
    jsr load
    jsr fast
    inc fastmode
    jsr fast
    lda #2
    sta $0700
    jsr change
    lda #3
    sta $0700
    lda #8
    sta device
    jsr ready8
    jsr status
    jsr load
    lda #$a5
    sta $0700
finished: jmp finished
ready8:
    lda $fef1 : and #3 : bne ready8
    bit $fef2 : bpl ready8
    rts
ready9:
    lda $fec1 : and #3 : bne ready9
    bit $fec2 : bpl ready9
    rts
change:
    lda device
    eor #1
!if MODE=1 {
    sta request+3
    lda #4
} else {
    ora #$30
    sta request+1
    lda #2
}
    ldx #<request
    ldy #>request
    jsr $ffbd
    lda logical
    ldx device
    ldy #15
    jsr $ffba
    jsr $ffc0
    dec logical
    rts
logical: !byte 15
request:
!if MODE=1 { !byte 'U','0','>',9 } else { !text "%9" }
status:
    lda #2
    ldx device
    ldy #15
    jsr $ffba
    lda device
    jsr $ffb4
    lda #$6f
    jsr $ff96
    ldx #0
.read:
    stx $06f0
    jsr $ffa5
    ldx $06f0
    sta $4000,x
    lda $4000,x
    cmp #13
    beq .done
    inx
    cpx #80
    bne .read
    jmp failed
.done:
    jsr $ffab
    lda $4000
    cmp #'0'
    beq +
    jmp failed
+
    lda $4001
    cmp #'0'
    beq +
    jmp failed
+
    rts
load:
    lda #5
    ldx #<filename
    ldy #>filename
    jsr $ffbd
    lda #1
    ldx device
    ldy #1
    jsr $ffba
    lda #0
    jsr $ffd5
    bcc +
    jmp failed
+
    ldx #128
.check:
    txa
    cmp $5000,x
    beq +
    jmp failed
+
    dex
    bpl .check
    rts
fast:
    jsr ready9
    lda fastmode
    bne .open
    lda #8
    ldx #<fastrequest
    ldy #>fastrequest
    jsr $ffbd
    lda #13
    ldx #9
    ldy #15
    jsr $ffba
    jsr $ffc0
    jmp .receive
.open:
    lda #5
    ldx #<filename
    ldy #>filename
    jsr $ffbd
    lda #12
    ldx #9
    ldy #0
    jsr $ffba
    jsr $ffc0
    lda #9
    jsr $ffb4
    lda #$70
    jsr $ff96
.receive:
    sei
    lda #0
    sta $fec3
    sta $fec0
    sta $fec2
    sta $9d
    sta dav
    lda #$60
    sta $9e
.next:
    lda dav
    bne .high
.low:
    bit $fec2
    bmi .low
    jmp .byte
.high:
    bit $fec2
    bpl .high
.byte:
    lda $fec0
    ldy #0
    sta ($9d),y
    inc $9d
    bne +
    inc $9e
+
    ldx $fec1
    lda dav
    eor #$40
    sta dav
    sta $fec2
    txa
    and #3
    beq .next
    lda #$40
    sta $fec2
    lda #$ff
    sta $fec3
    cli
    jsr $ffab
    jsr $ffcc
    lda $9d
    cmp #131
    beq +
    jmp failed
+
    lda $6000
    beq +
    jmp failed
+
    lda $6001
    cmp #$50
    beq +
    jmp failed
+
    ldx #128
.fastcheck:
    txa
    cmp $6002,x
    beq +
    jmp failed
+
    dex
    bpl .fastcheck
    rts
fastmode: !byte 0
dav: !byte 0
fastrequest: !byte 'U','0',$1f
    !text "CHECK"
failed:
    lda #$ff
    sta $0700
    jmp finished
device: !byte 8
filename: !text "CHECK"
