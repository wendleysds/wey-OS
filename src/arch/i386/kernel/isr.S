bits 32

#include <def/config.h>

global interrupt_pointer_table
global ret_from_fork
global ret_from_registers
global kernel_thread_trampoline

global __set_segments

; methods
extern arch_handle_irq
extern interrupt_eoi
extern schedule
extern sys_exit
extern do_signal

; vars
extern need_resched

;struct registers {
; 	// segments
; 	unsigned long ds(0), es(4), fs(8), gs(12);
;
; 	// pushad regs order
; 	unsigned long di(16), si(20), bp(24), ksp(28);
; 	unsigned long bx(32), dx(36), cx(40), ax(44);
;
; 	// err_code pushed by the processor if
; 	// theres one
; 	unsigned long int_no(48), err_code(52);
;
; 	// Automatically pushed by the processor
; 	// he dont push SS and SP if the privelege level inst change
; 	unsigned long ip(56);
; 	unsigned long cs(60);
; 	unsigned long flags(64), sp(68);
; 	unsigned long ss(72);
;} __packed;

%define REG_DS(reg)        [reg + 0]
%define REG_ES(reg)        [reg + 4]
%define REG_FS(reg)        [reg + 8]
%define REG_GS(reg)        [reg + 12]
%define REG_DI(reg)        [reg + 16]
%define REG_SI(reg)        [reg + 20]
%define REG_BP(reg)        [reg + 24]
%define REG_KSP(reg)       [reg + 28]
%define REG_BX(reg)        [reg + 32]
%define REG_DX(reg)        [reg + 36]
%define REG_CX(reg)        [reg + 40]
%define REG_AX(reg)        [reg + 44]
%define REG_INT_NO(reg)    [reg + 48]
%define REG_ERR_CODE(reg)  [reg + 52]
%define REG_IP(reg)        [reg + 56]
%define REG_CS(reg)        [reg + 60]
%define REG_FLAGS(reg)     [reg + 64]
%define REG_SP(reg)        [reg + 68]
%define REG_SS(reg)        [reg + 72]

; asmlinkage void ret_from_registers(struct registers* regs);
ret_from_registers:
	mov ebp, [esp+4]

	xor eax, eax
	mov ax, cs
	cmp eax, REG_CS(ebp)
	je .same_priv
	
	push dword REG_SS(ebp)
	push dword REG_SP(ebp)

.same_priv:
	push dword REG_FLAGS(ebp)
	push dword REG_CS(ebp)
	push dword REG_IP(ebp)

	mov ds, REG_DS(ebp)
	mov es, REG_ES(ebp)
	mov fs, REG_FS(ebp)
	mov gs, REG_GS(ebp)

	mov edi, REG_DI(ebp)
	mov esi, REG_SI(ebp)
	mov ebx, REG_BX(ebp)
	mov edx, REG_DX(ebp)
	mov ecx, REG_CX(ebp)
	mov eax, REG_AX(ebp)
	mov ebp, REG_BP(ebp)

	iret

_ret_from_intr:
	mov ebp, esp

	mov eax, REG_INT_NO(ebp)
	cmp eax, 32
	jl .no_eoi

	push eax
	call interrupt_eoi
	add esp, 4

.no_eoi:
	mov eax, [need_resched]
	test eax, eax
	jz .restore

	mov dword [need_resched], 0
	call schedule

	mov ebp, esp

.restore:
	test dword REG_CS(ebp), 3
	jz .no_signal

	push ebp
	call do_signal
	add esp, 4

.no_signal:
	pop ds
	pop es
	pop fs
	pop gs
	popad       ; restore all registers
	add esp, 8  ; clear err_code and int_no
	iret        ; kachow

; __no_return void kernel_thread_trampoline(int (*fn)(void*), void* args)
kernel_thread_trampoline:
	pop eax ; fn
	call eax

	push eax
	call sys_exit

; __no_return void ret_from_fork(void);
ret_from_fork:
	mov ebp, esp

	xor eax, eax
	mov ax, cs
	cmp eax, REG_CS(ebp)
	jne .not_same_priv

	; memmove 8 bytes up to clear ss and sp
	lea esi, REG_FLAGS(ebp)
	lea edi, REG_SS(ebp)
	mov ecx, 17 ; (sizeof(struct registers) / (registers count)) - (SS and SP)

	std
	rep movsd
	cld

	add esp, 8

.not_same_priv:
	pop ds
	pop es
	pop fs
	pop gs
	popad
	add esp,8 ; clear err_code and int_no
	iret

__set_segments:
	mov ds, ax
	mov es, ax
	mov gs, ax
	mov fs, ax
	ret

_isr_common:
	pushad
	push gs
	push fs
	push es
	push ds

	mov ax, GDT_KERNEL_DATA
	call __set_segments

	push esp
	call arch_handle_irq
	add esp, 4

	jmp _ret_from_intr

%macro ISR_NERRC 1
	global int%1:
	int%1:
		push 0  ; Dummy error code
		push %1
		jmp _isr_common
%endmacro

%macro ISR_ERRC 1
	global int%1:
	int%1:
		push %1
		jmp _isr_common
%endmacro

;ISR_NERRC 0
;ISR_NERRC 1
;ISR_NERRC 2
;ISR_NERRC 3
;ISR_NERRC 4
;ISR_NERRC 5
;ISR_NERRC 6
;ISR_NERRC 7
;ISR_ERRC 8
;ISR_NERRC 9
;ISR_ERRC 10
;ISR_ERRC 11
;ISR_ERRC 12
;ISR_ERRC 13
;ISR_ERRC 14
;ISR_NERRC 15
;ISR_NERRC 16
;ISR_ERRC 17
;ISR_NERRC 18
;ISR_NERRC 19
;ISR_NERRC 20
;ISR_ERRC 21
;ISR_NERRC 22
; ...
;ISR_NERRC 255

%assign i 0
%rep 256
	%if (i == 8) || (i == 10) || (i == 11) || (i == 12) || (i == 13) || (i == 14) || (i == 17) || (i == 21)
		ISR_ERRC i
	%else
		ISR_NERRC i
	%endif
%assign i i+1
%endrep

%macro create_int 1
	dd int%1
%endmacro

interrupt_pointer_table:
%assign i 0
%rep 256
	create_int i
%assign i i+1
%endrep
