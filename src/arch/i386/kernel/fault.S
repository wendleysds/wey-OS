bits 32

#include <def/config.h>

global page_fault_entry

extern page_fault_handler

extern __set_segments;
; unsigned long ds, es, fs, gs;
page_fault_entry:
	push dword 14 ; int num
	pushad
	push gs
	push fs
	push es
	push ds

	mov ax, GDT_KERNEL_DATA
	call __set_segments

	push esp
	call page_fault_handler
	add esp, 4

	pop ds
	pop es
	pop fs
	pop gs
	popad
	add esp, 8 ; clear codes
	iret