#include "boot.h"
#include <def/errno.h>
#include <io/ports.h>

#define LOOP_TRIES       255
#define TEST_ADDR        0x200
#define TRIES_TEST_SHORT 32
#define TRIES_TEST_LONG  2097152

#define TRIES_8042  0xFFFF
#define MAX_8042_FF 32

static inline void io_delay(void){
	port_read8(0x80);
}

static int empty_8042(void)
{
	uint8_t status;
	int loops = TRIES_8042;
	int ffs   = MAX_8042_FF;

	while (loops--) {
		status = port_read8_p(0x64);
		if (status == 0xFF) {
			if (!--ffs)
				return 1; // Assume no KBC present
		}

		if (status & 1) {
			port_read8_p(0x60);
		} else if (!(status & 2)) {
			return 0;
		}
	}

	return 1;
}

static int memory_wrap_test(int loops)
{
	int ok = 0;
	int saved, ctr;

	set_fs(0x0000);
	set_gs(0xffff);

	saved = ctr = rdfs32(TEST_ADDR);

	while (loops--) {
		wrfs32(++ctr, TEST_ADDR);

		io_delay();
		ok = rdgs32(TEST_ADDR+0x10) ^ ctr;
		if (ok)
			break;
	}

	wrfs32(saved, TEST_ADDR);
	return ok;
}

static int memory_test_short(void)
{
	return memory_wrap_test(TRIES_TEST_SHORT);
}

static int memory_test_long(void)
{
	return memory_wrap_test(TRIES_TEST_LONG);
}

static void from_bios(void){
	struct biosregs ireg;

	initregs(&ireg);
	ireg.ax = 0x2401;
	intcall(0x15, &ireg, NULL);
}

static void from_kbd_controller(void){
	empty_8042();

	port_write8(0xd1, 0x64); // Write command
	empty_8042();

	port_write8(0xdf, 0x60); // a20
	empty_8042();

	port_write8(0xff, 0x64); // NULL command
	empty_8042();
}

static void from_port(void){
	uint8_t port_a = port_read8(0x92);
	port_a |= 0x02;
	port_a &= ~0x01; // disable reset
	port_write8(port_a, 0x92);
}

int enable_a20(void){
	int loops = LOOP_TRIES;
    int kbc_err;

	while(loops--){
		if (memory_test_short()){
		    return SUCCESS;
		}

		from_bios();
		if(memory_test_short()){
			return SUCCESS;
		}

		kbc_err = empty_8042();

		if(!kbc_err){
			from_kbd_controller();
			if(memory_test_long()){
				return SUCCESS;
			}
		}	
		
		from_port();
		if (memory_test_long())
		    return 0;
	}

	return -EIO;
}
