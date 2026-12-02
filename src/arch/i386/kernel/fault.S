bits 32

#include <def/config.h>

global page_fault_entry

extern page_fault_handler

extern __set_segments;

page_fault_entry:
	push dword 14 ; int num
	pushad

	mov ax, GDT_KERNEL_DATA
	call __set_segments

	push esp
	call page_fault_handler
	add esp, 4

	popad
	add esp, 8 ; clear codes
	iretd