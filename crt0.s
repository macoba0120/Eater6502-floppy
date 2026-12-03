; ==========================================
; Custom crt0.s for WOS
; ==========================================

.import _main
.export _os_putc
.export _os_getc
.export __STARTUP__ : absolute

.smart
.segment "STARTUP"

__STARTUP__:
    ; 1. Initialize the C software stack
    LDA #$00
    STA $00
    LDA #$3F        ; Stack starts at $3F00
    STA $01

    ; 2. Initialize the ACIA (6551)
    LDA #$00
    STA $5001       ; Programmed Reset
    LDA #$1F        ; 19200 baud, 8 bits, 1 stop
    STA $5003
    LDA #$01        ; DTR low, IRQ disabled
    STA $5002

    ; 3. Clear BSS (RAM from $0200 to $3F00)
    ; We use Zero Page $02/$03 as our pointer. (Leaving $00/$01 for cc65)
    LDA #$00
    STA $02         ; Pointer low byte
    LDA #$02
    STA $03         ; Pointer high byte ($0200)

    LDY #$00
    TYA             ; A = 0
CLEAR_LOOP:
    STA ($02),Y     ; Store 0 at address in $02/$03 + Y
    INY
    BNE CLEAR_LOOP  ; Loop 256 times (clears one page)

    INC $03         ; Move to the next page ($0300, $0400...)
    LDA $03
    CMP #$3F        ; Have we reached $3F00?
    BNE CLEAR_LOOP  ; If not, keep going!
    
    ; 4. Jump to C main()
    JMP _main

; ==========================================
; os_putc - Send a character to the ACIA
; ==========================================
_os_putc:
    STA $5000
    RTS

; ==========================================
; os_getc - Read a character from the ACIA
; ==========================================
_os_getc:
    LDA $5001
    AND #$08
    BEQ _os_getc_none
    LDA $5000
    RTS
_os_getc_none:
    LDA #$00
    RTS