#include <io/ports.h>
#include <stdarg.h>

#include "boot.h"

uint16_t serial_port = 0;
int interrupts_disabled = 0;

void init_serial(void){
	set_fs(0x0000);

	for(int i = 0; i < 4; i++){
		const uint16_t port = rdfs16(0x400 + i*2);
		if (port > 0){
			port_write8(port + 1, 0x00);
			port_write8(port + 3, 0x80);
			port_write8(port + 0, 0x03);
			port_write8(port + 1, 0x00);
			port_write8(port + 3, 0x03);
			port_write8(port + 2, 0xC7);
			port_write8(port + 4, 0x0B);
			port_write8(port + 4, 0x1E);
			port_write8(port + 0, 0xAE);

			if(port_read8(port + 0) != 0xAE) {
				continue;
			}

			port_write8(port + 4, 0x0F);
			serial_port = port;
			break;
		}
	}
}

static char* itoa(int value, char *buf, int radix) {
	char *p1 = buf, *p2;
	unsigned int uval;
	int negative = 0, i;

	negative = (radix != 2 && value < 0);
	if (negative) {
		uval = (unsigned int)(-value);
	} else {
		uval = (unsigned int)value;
	}

	do {
		i = uval % radix;
		uval /= radix;
		if (i < 10)
			*p1++ = i + '0';
		else
			*p1++ = i + 'A' - 10;
	} while (uval > 0);

	if (negative && radix == 10) {
		*p1++ = '-';
	}
	
	*p1 = '\0';

	p2 = p1 - 1;
	p1 = buf;
	while (p1 < p2) {
		char tmp = *p1;
		*p1++ = *p2;
		*p2-- = tmp;
	}

	return p1;
}

static void serial_putchar(int ch){
	if(serial_port){
		while(!(port_read8(serial_port + 5) & 0x20));
		port_write8(serial_port, ch);
	}
}

void putc(int c){
	if (c == '\n'){
		putc('\r');
	}

	serial_putchar(c);

	if(interrupts_disabled){
		return;
	}

	struct biosregs ireg;
	initregs(&ireg);
	ireg.ah = 0x0E;
	ireg.bl = 0x07;
	ireg.cl = 0x01;
	ireg.al = c;
	intcall(0x10, &ireg, NULL);
}

void printf(const char* restrict fmt, ...) {
    va_list args;
    va_start(args, fmt);
    char buf[32], *s;

    for (; *fmt; fmt++) {
        if (*fmt != '%') { putc(*fmt); continue; }

        s = buf;
        switch (*++fmt) {
            case 'c': putc(va_arg(args, int)); continue;
            case 's': s = va_arg(args, char*); break;
            case 'd':
            case 'x': itoa(va_arg(args, long), buf, *fmt == 'd' ? 10 : 16); break;
            default:  putc('%'); putc(*fmt); continue;
        }

        while (*s) putc(*s++);
    }

    va_end(args);
}

