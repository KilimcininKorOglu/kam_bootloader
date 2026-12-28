; KAM Linux fixture for BIOS: a file with the setup header of a Linux kernel
; (Documentation/arch/x86/boot.rst) and the 64-bit entry at 0x200 of its
; second part. bzimage_main.c checks what the loader passed.
; nasm -f bin -DPAYLOAD='"file"' [-DPREFER=address]

BITS 64
DEFAULT REL
%ifndef PREFER
%define PREFER 0x1000000     ; 16MB, as most kernels have it
%endif

TIMES 0x1F1 db 0xCC          ; the loader must not copy this part
    db 1                     ; 0x1F1 setup_sects
    dw 0
    dd (image_end - image) / 16
    dw 0, 0, 0
    dw 0xAA55                ; 0x1FE
    db 0xEB, header_end - 0x202
    db 'HdrS'                ; 0x202
    dw 0x020F                ; 0x206 version
    TIMES 0x211 - ($ - $$) db 0
    db 1                     ; 0x211 loadflags: LOADED_HIGH
    TIMES 0x22C - ($ - $$) db 0
    dd 0x7FFFFFFF            ; 0x22C initrd_addr_max
    dd 0x200000              ; 0x230 kernel_alignment
    db 1, 21                 ; 0x234 relocatable_kernel, min_alignment
    dw 3                     ; 0x236 xloadflags: 64-bit entry, above 4GB
    dd 2047                  ; 0x238 cmdline_size
    TIMES 0x258 - ($ - $$) db 0
    dq PREFER                ; 0x258 pref_address
    dd 0x2000000             ; 0x260 init_size: 32MB
    dd 0, 0
header_end equ $ - $$
    TIMES 1024 - ($ - $$) db 0xCC

image:
    TIMES 0x200 db 0xF4      ; hlt: the 32-bit entry is not for 64-bit loaders
    ; kam_bz_main(params, start, CS, DS, flags)
    pushfq
    pop r8
    lea rsp, [image + 0x100000]
    mov rdi, rsi
    lea rsi, [image]
    mov edx, cs
    mov ecx, ds
    jmp payload
align 16
payload:
    incbin PAYLOAD
align 16
image_end:
