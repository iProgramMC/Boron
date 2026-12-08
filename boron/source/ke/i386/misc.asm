;
;    The Boron Operating System
;    Copyright (C) 2025 iProgramInCpp
;
; Module name:
;    ke/i386/misc.asm
;
; Abstract:
;    This module implements certain utility functions for
;    the i386 platform.
;
; Author:
;    iProgramInCpp - 14 October 2025
;
bits 32

%include "arch/i386.inc"

; these functions get the EIP and EBP respectively
global KiGetEIP
global KiGetEBP

KiGetEIP:
	mov eax, [esp]
	ret

KiGetEBP:
	mov eax, ebp
	ret

; these functions set the CR3
global KeSetCurrentPageTable
global KeGetCurrentPageTable

; void* KeGetCurrentPageTable()
KeGetCurrentPageTable:
	mov eax, cr3
	ret

; void KeSetCurrentPageTable(void* pt)
KeSetCurrentPageTable:
	mov eax, [esp + 4]
	mov cr3, eax
	ret

; void KeFlushTLB()
global KeFlushTLB
KeFlushTLB:
	mov eax, cr3
	mov cr3, eax
	ret

; void KiSwitchThreadStack(void** OldStack, void** NewStack)
global KiSwitchThreadStack
KiSwitchThreadStack:
	push ebp
	mov  ebp, esp

	mov  eax, [ebp + 8]
	mov  ecx, [ebp + 12]

	; push System V ABI callee saved registers
	pushfd
	push ebx
	push esi
	push edi

	; Store the current rsp into *OldStack.
	mov  dword [eax], esp

	; Load the current rsp from NewStack.
	mov  esp, dword [ecx]

	; Pop everything and return as usual.
KiPopEverythingAndReturn:
	pop  edi
	pop  esi
	pop  ebx
	xor  eax, eax

	; Pop EFLAGS and return
	popfd
	pop ebp
	ret

; Arguments:
; edi - Thread entry point.
; esi - Thread context.
extern KiUnlockDispatcher
global KiThreadEntryPoint
KiThreadEntryPoint:
	push esi

	push dword 0
	call KiUnlockDispatcher
	add  esp, 4

	; ebx saved because KiUnlockDispatcher is SysV compliant
	; eax still pushed-- will be used as the argument
	call edi

; Used for the init phase of the scheduler, before a thread is scheduled in.
global KiSwitchThreadStackForever
KiSwitchThreadStackForever:
	mov esp, [esp + 4]
	jmp KiPopEverythingAndReturn

; void KepLoadGdt(GdtDescriptor* desc);
global KepLoadGdt
KepLoadGdt:
	mov  eax, [esp + 4]
	lgdt [eax]

	; update the code segment
	push dword 0x08     ; code segment
	lea  eax, [rel .a]  ; jump address
	push eax
	retfd               ; return far - will go to .a now
.a:
	; update the segments
	mov  ax, 0x10
	mov  ds, ax
	mov  es, ax
	mov  fs, ax
	mov  gs, ax
	mov  ss, ax
	ret

; void KepLoadTss(int descriptor)
global KepLoadTss
KepLoadTss:
	mov  ax, [esp + 4]
	ltr  ax
	ret
