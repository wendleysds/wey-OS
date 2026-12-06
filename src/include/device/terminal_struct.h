#ifndef _TERMINAL_STRUCT_H
#define _TERMINAL_STRUCT_H

#include <sync/spinlock.h>
#include <lib/font.h>

#define VT_MAX_PARAMS 8

enum vt_esc_state { ESnormal, ESesc, EScsi };

struct video_info {
	uint8_t type;

	uint16_t width;
	uint16_t height;
	uint16_t pitch;
	uint8_t bpp;

	uint64_t framebuffer;
	uint64_t framebuffer_size;

	uint16_t red_mask;
	uint16_t red_position;

	uint16_t green_mask;
	uint16_t green_position;

	uint16_t blue_mask;
	uint16_t blue_position;

	uint16_t reserved_mask;
	uint16_t reserved_position;

	uint16_t mode;
	uint16_t attributes;
};

enum vt_intensity {
	TERMINAL_INTENSITY_HALF_BRIGHT,
	TERMINAL_INTENSITY_NORMAL,
	TERMINAL_INTENSITY_BOLD,
	TERMINAL_INTENSITY_MASK = 0x3,
};

struct vt_state{
	unsigned int x, y;
	unsigned char color, reverse;
	enum vt_intensity intensity;
};

struct vt_data{
	unsigned short id;
	unsigned char vt_is_text_mode;

	struct vt_state state, saved_state;
	const struct consw* vt_sw;

	unsigned int vt_cols;
	unsigned int vt_rows;
	unsigned int vt_size_row;
	unsigned int vt_scan_lines;
	unsigned int vt_cell_height;

	unsigned long vt_screen_start;
	unsigned long vt_screen_end;
	unsigned long vt_visible_origin;

	/* Scrolling region */
	unsigned int vt_top, vt_bottom;

	/* In-memory character/color buffer */
	unsigned short* screenbuffer;
	unsigned long screenbuffer_size;
	unsigned long scrennbuffer_pos;

	unsigned short vt_erase_char;
	unsigned short vt_erase_attr;

	unsigned char vt_default_color;
	unsigned char vt_attr;

	spinlock_t lock;

	struct font_info font;

	/* ANSI parser */
	enum vt_esc_state esc_state;
	unsigned int esc_params[VT_MAX_PARAMS];
	unsigned int esc_nparams;      /* índice do parâmetro atual */
	unsigned char esc_private;     /* '?' depois do CSI */
	unsigned char cursor_hidden;
	unsigned char need_wrap;

	/* Alternate screen */
	unsigned short *alt_buffer;
	struct vt_state alt_saved_cursor;
	unsigned char in_alt;
};

struct vt {
	struct vt_data* data;
	struct tty_struct* tty;
};

#endif
