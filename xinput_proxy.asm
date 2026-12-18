; xinput_proxy.asm - Transparent x64 proxy thunks for System32\xinput1_4.dll
; Preserves all argument registers (rcx, rdx, r8, r9), XMM0-XMM3, and stack args.
; Lazy-resolves real System32\xinput1_4.dll on first call (never holds loader lock in DllMain).

EXTERN ResolveXInputFunction : PROC

.data
ALIGN 8
g_XInputSlots QWORD 14 DUP(0)

.code

; Helper: eax = slot index (0..13)
; Preserves rcx, rdx, r8, r9, returns target function address in rax (or 0).
DispatchSlot PROC
    lea r10, g_XInputSlots
    mov r11d, eax
    mov rax, QWORD PTR [r10 + r11*8]
    test rax, rax
    jnz DoJump

    ; Slow path (runs once per export): save volatile arg regs & align stack
    sub rsp, 68h
    mov QWORD PTR [rsp+20h], rcx
    mov QWORD PTR [rsp+28h], rdx
    mov QWORD PTR [rsp+30h], r8
    mov QWORD PTR [rsp+38h], r9
    mov DWORD PTR [rsp+40h], r11d

    mov ecx, r11d
    call ResolveXInputFunction

    mov r11d, DWORD PTR [rsp+40h]
    mov rcx, QWORD PTR [rsp+20h]
    mov rdx, QWORD PTR [rsp+28h]
    mov r8,  QWORD PTR [rsp+30h]
    mov r9,  QWORD PTR [rsp+38h]
    add rsp, 68h

    test rax, rax
    jz FailReturn

    lea r10, g_XInputSlots
    mov QWORD PTR [r10 + r11*8], rax

DoJump:
    jmp rax

FailReturn:
    mov eax, 48Fh ; ERROR_DEVICE_NOT_CONNECTED (1167)
    ret
DispatchSlot ENDP

PROXY_STUB MACRO fnName, slotIdx
PUBLIC fnName
fnName PROC
    mov eax, slotIdx
    jmp DispatchSlot
fnName ENDP
ENDM

PROXY_STUB Proxy_XInputGetState,               0
PROXY_STUB Proxy_XInputSetState,               1
PROXY_STUB Proxy_XInputGetCapabilities,        2
PROXY_STUB Proxy_XInputEnable,                 3
PROXY_STUB Proxy_XInputGetBatteryInformation,  4
PROXY_STUB Proxy_XInputGetKeystroke,           5
PROXY_STUB Proxy_XInputGetAudioDeviceIds,      6
PROXY_STUB Proxy_XInputOrd100,                 7
PROXY_STUB Proxy_XInputOrd101,                 8
PROXY_STUB Proxy_XInputOrd102,                 9
PROXY_STUB Proxy_XInputOrd103,                 10
PROXY_STUB Proxy_XInputOrd104,                 11
PROXY_STUB Proxy_XInputOrd108,                 12
PROXY_STUB Proxy_XInputOrd109,                 13

END
