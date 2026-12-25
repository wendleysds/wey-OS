bits 32

global _switch_to

extern task_handle_state
extern task_handle_prev_status
extern cpu_update_current_task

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

;struct task {
;	pid_t pid; (00)
;	struct registers regs; (04)
;   ....
;};

; asmlinkage void _switch_to(struct task* prev, struct task* to);
_switch_to:
	; esp+0 = return addr
	; esp+4 = prev
	; esp+8 = to

	mov eax, [esp+4]
	mov ecx, [esp+8]

	test eax, eax
	jz _no_prev

	push ebp
	push ebx
	push esi
	push edi
	pushfd

	mov REG_KSP(eax+4), esp
	mov esp, REG_KSP(ecx+4)

	popfd
	pop edi
	pop esi
	pop ebx
	pop ebp

	push eax
	push ecx

	call cpu_update_current_task
	add esp, 4

	call task_handle_prev_status
	add esp, 4

	ret

_no_prev:
	mov esp, REG_KSP(ecx+4)

	popfd
	pop edi
	pop esi
	pop ebx
	pop ebp

	push ecx
	call cpu_update_current_task
	add esp, 4

	ret