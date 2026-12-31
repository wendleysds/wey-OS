#include <device/terminal.h>
#include <kernel/init.h>
#include <uapi/headers.h>
#include <device/vga.h>
#include <def/errno.h>
#include <lib/string.h>

#include <mm/iomem.h>
#include <asm/page.h>

#define CURSOR_START 0x0
#define CUSOR_END 0xD

static unsigned long vga_vram_base;
static unsigned long vga_num_columns, vga_num_lines;
static unsigned int vga_origin;
static int vga_vram_size;
static int vga_scan_lines;
static int vga_font_height = 16;

static uint16_t vga_reg_port, vga_reg_val;
static uint8_t vga_video_type;
static uint8_t vga_cursor_enabled = 1;

static void vga_set_origin(unsigned int origin){
	vga_origin = origin;
	port_write8(vga_reg_port, VGA_CRTC_START_HI);
	port_write8(vga_reg_val, (origin >> 8) & 0xFF);
	port_write8(vga_reg_port, VGA_CRTC_START_LO);
	port_write8(vga_reg_val, origin & 0xFF);
}

static inline volatile uint16_t *vga_cell(unsigned int cell){
	return (volatile uint16_t *)vga_vram_base + cell;
}

static int __init vga_setup(struct video_info* video_info){
	if (!video_info)
		return -EINVAL;

	if (video_info->width == 0 || video_info->height == 0)
		return -EINVAL;

	// VGA16 modes not supported
	if (video_info->mode == 0x0D || video_info->mode == 0x0E ||
		video_info->mode == 0x10 || video_info->mode == 0x12 ||
		video_info->mode == 0x6A)
		return -EINVAL;

	vga_num_lines = video_info->height;
	vga_num_columns =video_info->width;
	vga_video_type = video_info->type;

	if (video_info->mode == 7) {
		// Mono
		vga_vram_base = 0xB0000;
		vga_reg_port = VGA_CRT_IM;
		vga_reg_val = VGA_CRT_DM;

		if ((video_info->mode & 0xff) != 0x10) {
			vga_video_type = VIDEO_TYPE_EGAM;
			vga_vram_size = 0x8000;
		} else {
			vga_video_type = VIDEO_TYPE_MDA;
			vga_vram_size = 0x2000;
			vga_font_height = 14;
		}
	} else {
		// Color
		vga_vram_base = 0xB8000;
		vga_vram_size = 0x8000;
		vga_reg_port = VGA_CRT_IC;
		vga_reg_val = VGA_CRT_DC;

		int mode = video_info->mode;

		vga_video_type = (mode > 0x00 && mode <= 0x03) || mode == 0x07 ? VIDEO_TYPE_VGAC : VIDEO_TYPE_EGAC;
	}

	vga_vram_base = __va(vga_vram_base);

	if (vga_video_type == VIDEO_TYPE_EGAC ||
		vga_video_type == VIDEO_TYPE_VGAC ||
		vga_video_type == VIDEO_TYPE_EGAM)
		vga_scan_lines = vga_font_height * vga_num_lines;

	vga_set_origin(0);

	return SUCCESS;
}

static void vga_init(struct vt_data *vt){
	vt->font.heigth = vt->vt_cell_height = vga_font_height;
	vt->vt_scan_lines = vga_scan_lines;
	vt->vt_cols = vga_num_columns;
	vt->vt_rows = vga_num_lines;
}

static void vga_putc(struct vt_data *vt, uint16_t ca, unsigned int x, unsigned int y)
{
	const unsigned int cell = vga_origin + y * vga_num_columns + x;
	if (cell >= (unsigned int)vga_vram_size / 2)
		return;

	*vga_cell(cell) = ca;
}

static void vga_cursor(struct vt_data *vt, uint8_t enabled){
	if (!vt->vt_is_text_mode)
		return;

	if (enabled) {
		const unsigned long pos = vga_origin + vt->state.y * vga_num_columns + vt->state.x;
		port_write8(vga_reg_port, VGA_CRTC_CURSOR_LO);
		port_write8(vga_reg_val, (uint8_t)(pos & 0xFF));
		port_write8(vga_reg_port, VGA_CRTC_CURSOR_HI);
		port_write8(vga_reg_val, (uint8_t)((pos >> 8) & 0xFF));
	}

	if (enabled == vga_cursor_enabled)
		return;

	port_write8(vga_reg_port, VGA_CRTC_CURSOR_START);
	if (enabled) {
		port_write8(vga_reg_val, (port_read8(vga_reg_val) & 0xC0) | CURSOR_START);
		port_write8(vga_reg_port, VGA_CRTC_CURSOR_END);
		port_write8(vga_reg_val, (port_read8(vga_reg_val) & 0xE0) | CUSOR_END);
	} else {
		port_write8(vga_reg_val, 0x20);
	}

	vga_cursor_enabled = enabled;
}

static void vga_exit_early(){
	vga_vram_base = (unsigned long)ioremap(0xB8000, vga_vram_size);
}

static uint8_t vga_build_attr(struct vt_data* vt, uint8_t color, enum vt_intensity intensity){
	uint8_t fg = VT_FG(color);
	uint8_t bg = VT_BG(color);
	uint8_t attr;

	if (intensity == TERMINAL_INTENSITY_BOLD) {
		fg |= 0x8;
	}

	attr = (bg << 4) | (fg & 0x0F);

	return attr;
}

static void vga_scroll(struct vt_data *vt, unsigned int top, unsigned int bottom, terminal_scroll_t dir, unsigned int lines) {
	const unsigned int cols   = vt->vt_cols;
	const unsigned int rows   = vt->vt_rows;
	const unsigned int screen = cols * rows;
	const unsigned int total  = vga_vram_size / 2;
	const uint16_t erase      = vt->vt_erase_char;

	if (top == 0 && bottom == rows) {
		if (dir == TERMINAL_SCROLL_UP) {
			if (vga_origin + lines * cols + screen > total) {
				memmove(
					(void *)vga_cell(0),
					(void *)vga_cell(vga_origin),
					screen * sizeof(uint16_t)
				);
				vga_origin = 0;
			}

			vga_set_origin(vga_origin + lines * cols);

			for (unsigned int i = (rows - lines) * cols; i < screen; i++)
				*vga_cell(vga_origin + i) = erase;

			return;
		}

		if (dir == TERMINAL_SCROLL_DOWN && vga_origin >= lines * cols) {
			vga_set_origin(vga_origin - lines * cols);

			for (unsigned int i = 0; i < lines * cols; i++)
				*vga_cell(vga_origin + i) = erase;

			return;
		}
	}

	volatile uint16_t *buf = vga_cell(vga_origin);
	unsigned int copy_rows = (bottom - top) - lines;

	if (dir == TERMINAL_SCROLL_UP) {
		memmove(
			(void *)&buf[top * cols],
			(void *)&buf[(top + lines) * cols],
			copy_rows * cols * sizeof(uint16_t)
		);

		for (unsigned int i = (bottom - lines) * cols; i < bottom * cols; i++)
			buf[i] = erase;
	} else {
		memmove(
			(void *)&buf[(top + lines) * cols],
			(void *)&buf[top * cols],
			copy_rows * cols * sizeof(uint16_t)
		);


		for (unsigned int i = top * cols; i < (top + lines) * cols; i++)
			buf[i] = erase;
	}
}

const struct consw vgadrv_consw = {
	.init = vga_init,
	.setup = vga_setup,
	.putc = vga_putc,
	.cursor = vga_cursor,
	.scroll = vga_scroll,
	.build_attr = vga_build_attr,
	.exit_early = vga_exit_early,
};
