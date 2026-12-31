#ifndef _IO_PORTS_H
#define _IO_PORTS_H

#include <stdint.h>

static inline uint8_t port_read8 (uint16_t port){
	uint8_t value;

	__asm__ volatile ("inb %w1,%0":"=a" (value):"Nd" (port));
	return value;
}

static inline uint16_t port_read16 (uint16_t port){
	unsigned short value;

	__asm__ volatile ("inw %w1,%0":"=a" (value):"Nd" (port));
	return value;
}

static inline uint32_t port_read32 (uint16_t port){
	uint32_t value;

	__asm__ volatile ("inl %w1,%0":"=a" (value):"Nd" (port));
	return value;
}

static inline void port_write8 (uint16_t port, uint8_t val){
	__asm__ volatile ("outb %b0,%w1": :"a" (val), "Nd" (port));
}

static inline void port_write16 (uint16_t port, uint16_t val){
	__asm__ volatile ("outw %w0,%w1": :"a" (val), "Nd" (port));
}

static inline void port_write32 (uint16_t port, uint32_t val){
	__asm__ volatile ("outl %0,%w1": :"a" (val), "Nd" (port));
}

// Pause variants

static inline uint8_t port_read8_p (uint16_t port){
	uint8_t value;

	__asm__ volatile ("inb %w1,%0\noutb %%al,$0x80":"=a" (value):"Nd" (port));
	return value;
}

static inline uint16_t port_read16_p (uint16_t port){
	uint16_t value;

	__asm__ volatile ("inw %w1,%0\noutb %%al,$0x80":"=a" (value):"Nd" (port));
	return value;
}

static inline uint32_t port_read32_p (uint16_t port){
	uint32_t value;
	__asm__ volatile ("inl %w1,%0\noutb %%al,$0x80":"=a" (value):"Nd" (port));
	return value;
}

static inline void port_write8_p (uint16_t port, uint8_t val){
	__asm__ volatile ("outb %b0,%w1\noutb %%al,$0x80": :"a" (val), "Nd" (port));
}

static inline void port_write16_p (uint16_t port, uint16_t val){
	__asm__ volatile ("outw %w0,%w1\noutb %%al,$0x80": :"a" (val), "Nd" (port));
}

static inline void port_write32_p (uint16_t port, uint32_t val){
	__asm__ volatile ("outl %0,%w1\noutb %%al,$0x80": :"a" (val), "Nd" (port));
}

// REP instructions

static inline void port_readsb (uint16_t port, void *addr, uint32_t count){
	__asm__ volatile ("cld ; rep ; insb":"=D" (addr), "=c" (count) 
		:"d" (port), "0" (addr), "1" (count));
}

static inline void port_readsw (uint16_t port, void *addr, uint32_t count) {
	__asm__ volatile ("cld ; rep ; insw":"=D" (addr), "=c" (count)
		:"d" (port), "0" (addr), "1" (count));
}

static inline void port_readsl (uint16_t port, void *addr, uint32_t count){
	__asm__ volatile ("cld ; rep ; insl":"=D" (addr), "=c" (count)
		:"d" (port), "0" (addr), "1" (count));
}

static inline void port_writesb (uint16_t port, const void *addr, uint32_t count){
	__asm__ volatile ("cld ; rep ; outsb":"=S" (addr), "=c" (count)
		:"d" (port), "0" (addr), "1" (count));
}

static inline void port_writesw (uint16_t port, const void *addr, uint32_t count){
	__asm__ volatile ("cld ; rep ; outsw":"=S" (addr), "=c" (count)
		:"d" (port), "0" (addr), "1" (count));
}

static inline void port_writesl (uint16_t port, const void *addr, uint32_t count){
	__asm__ volatile ("cld ; rep ; outsl":"=S" (addr), "=c" (count)
		:"d" (port), "0" (addr), "1" (count));
}

#endif
