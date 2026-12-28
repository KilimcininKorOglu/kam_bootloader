; KAM MBR boot sector. x86 16-bit real mode, 512 bytes.
; Prints "KAM", loads the first 16KB of stage2 via LBA (int 0x13 AH=0x42) to
; 0x8000 and jumps to it with the boot drive in DL. The image tools and the
; installer write where stage2 is to stage2_lba, in sectors of the drive.

BITS 16
CPU 386
ORG 0x7C00

%ifdef CDROM
; El Torito no-emulation: the drive speaks 2048-byte CD sectors.
%define S2_COUNT    8
%else
%define S2_COUNT    32
%endif
%define STAGE2_LOAD  0x8000
%define DAP_ADDR     0x0600

start:
    cli
    xor ax, ax
    mov ds, ax               ; the BIOS may leave any value in DS
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    cld
    push dx                  ; boot drive, BIOS calls may change DL

    mov si, msg
    call puts

    mov si, DAP_ADDR
    mov word [si + 0], 16    ; size, reserved byte
    mov word [si + 2], S2_COUNT
    mov word [si + 4], STAGE2_LOAD
    mov word [si + 6], 0
    mov eax, [stage2_lba]
    mov [si + 8], eax
    mov eax, [stage2_lba + 4]
    mov [si + 12], eax
    pop dx
    push dx
    mov ah, 0x42
    int 0x13
    pop dx
    jc .fail
    jmp 0x0000:STAGE2_LOAD

.fail:
    mov si, msg_dap
    call puts
    mov al, dl
    call puthex
    mov al, ah
    call puthex
.halt:
    hlt
    jmp .halt

; DS:SI = ASCIZ, BIOS teletype.
puts:
    push ax
    push bx
    push si
.next:
    lodsb
    test al, al
    jz .done
    mov ah, 0x0E
    mov bx, 0x0007
    int 0x10
    jmp .next
.done:
    pop si
    pop bx
    pop ax
    ret

; AL = byte, prints 2 hex digits + space via teletype.
puthex:
    push ax
    push bx
    push cx
    mov cl, al
    shr al, 4
    call .nib
    mov al, cl
    and al, 0x0F
    call .nib
    mov al, ' '
    mov ah, 0x0E
    mov bx, 0x0007
    int 0x10
    pop cx
    pop bx
    pop ax
    ret
.nib:
    cmp al, 10
    jb .dig
    add al, 'A' - 10
    jmp .out
.dig:
    add al, '0'
.out:
    mov ah, 0x0E
    mov bx, 0x0007
    int 0x10
    ret

msg:     db 'KAM BIOS MBR', 13, 10, 0
msg_dap: db 'KAM MBR: DAP ERR', 13, 10, 0

; KAM_MBR_STAGE2_LBA in bios_addrs.h. The disk signature and the partition
; table follow at 440.
TIMES 432 - ($ - $$) db 0
stage2_lba: dq 1

TIMES 510 - ($ - $$) db 0
DW 0xAA55
