bits 32

#include <def/config.h>

global _entry_isr80h_32
extern isr80h_handler

extern __set_segments

_entry_isr80h_32:
	push dword 0    ; err code
	push dword 0x80 ; int num
	pushad
	push gs
	push fs
	push es
	push ds

	mov ax, GDT_KERNEL_DATA
	call __set_segments

	push esp
	call isr80h_handler
	add esp, 4

	pop ds
	pop es
	pop fs
	pop gs
	popad
	add esp, 8 ; clear err_code and int_no
	iret