// The kernel's console front end over a picture in memory. See boot_pages_test.sh.
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// What video_console.c takes from the rest of the kernel
typedef int boolean_t, spl_t;
#define TRUE 1
#define FALSE 0
#define ISO_CHAR_WIDTH 8
#define ISO_CHAR_HEIGHT 16
#define OS_FALLTHROUGH __attribute__((fallthrough))
#define __unused __attribute__((unused))
#define MACRO_BEGIN do {
#define MACRO_END } while (0)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define LCK_GRP_DECLARE(name, text) static int name
typedef int lck_ticket_t;
#define lck_ticket_init(lock, group) ((void)(group))
#define lck_ticket_lock(lock, group) assert((*(lock))++ == 0)
#define lck_ticket_unlock(lock) ((*(lock))--)
#define lck_ticket_lock_try(lock, group) TRUE
#define splhigh() 0
#define splx(s) ((void)(s))
#define kalloc_data(size, flags) malloc(size)
#define kfree_data(data, size) free(data)
#define console_is_serial() FALSE
#define panic_active() FALSE
#define SERIALMODE_OUTPUT 1
#define kSuccess 0
typedef void *DTEntry;
struct vc_info {
	unsigned int v_height, v_width, v_depth, v_rowbytes;
	unsigned long v_baseaddr;
	unsigned int v_rows, v_columns;
};
static struct { int logical_cpu; } machine_info = { 4 };
static unsigned long long max_mem = 896ull << 20;
static int serialmode;
int disableConsoleOutput;
char rootdevice[16] = "disk0s2";
static const char osrelease[] = "25.5.0";
static const char version[] = "Darwin Kernel Version 25.5.0: Tue Dec 29 03:18:00 UTC 2026; "
    "root:xnu-12377.121.6~1/RELEASE_ARM64_BCM2837";
static int ml_get_cpu_count(void) { return 4; }
static int PE_parse_boot_argn(const char *name, void *value, int size) { return 0; }
static int SecureDTLookupEntry(void *from, const char *path, DTEntry *entry) { return kSuccess; }
static int
SecureDTGetProperty(DTEntry entry, const char *name, void const **value, unsigned int *size)
{
	*value = "Raspberry Pi 3 Model B Plus Rev 1.3";
	*size = 35;
	return kSuccess;
}
#ifndef __APPLE__
static char *
kernel_strnstr(const char *text, const char *find, size_t size)
{
	for (; size-- > 0 && *text; text++) {
		if (strncmp(text, find, strlen(find)) == 0) {
			return (char *)text;
		}
	}
	return NULL;
}
#define strnstr kernel_strnstr
#define strlcpy(to, from, size) snprintf(to, size, "%s", from)
#endif
void serial_putc(char c) { }

#include "iso_font.c"
#include "front.inc"

static uint32_t *picture;
static uint32_t fore, back;

static void
color(int which, boolean_t is_fore)
{
	*(is_fore ? &fore : &back) = which == COLOR_FOREGROUND ? 0xffffff : which ? 0xff : 0;
}

static void
paint(unsigned int x, unsigned int y, unsigned char ch, int attrs, unsigned char old, int old_attrs)
{
	assert(x < vinfo.v_columns && y < vinfo.v_rows && y >= gc_header_rows);
	for (unsigned int row = 0; row < 16; row++) {
		for (unsigned int bit = 0; bit < 8; bit++) {
			picture[(y * 16 + row) * vinfo.v_width + (vc_margin + x) * 8 + bit] =
			    iso_font[ch * 16 + row] >> bit & 1 ? fore : back;
		}
	}
}

static void
clear(unsigned int x, unsigned int y, unsigned int top, unsigned int bottom, int which)
{
	memset(picture + top * 16 * vinfo.v_width, 0, (bottom - top) * 16 * vinfo.v_width * 4);
}

// As vc_reverse_cursor, for the screen without a text buffer
static void
reverse(unsigned int x, unsigned int y)
{
	assert(x < vinfo.v_columns && y < vinfo.v_rows && y >= gc_header_rows);
	for (unsigned int i = 0; i < 128; i++) {
		picture[(y * 16 + i / 8) * vinfo.v_width + (vc_margin + x) * 8 + i % 8] ^= 0xffffff;
	}
}

static void nothing_enable(boolean_t on) { }
static void nothing_scroll(int num, unsigned int top, unsigned int bottom) { }
static void nothing_initialize(struct vc_info *info) { }

static void
start(unsigned int width, unsigned int height)
{
	vc_margin = 4;
	vinfo = (struct vc_info){ .v_width = width, .v_height = height, .v_depth = 32,
	    .v_rowbytes = width * 4, .v_rows = height / 16 - 2, .v_columns = width / 8 - 8 };
	picture = calloc(width * height, 4);
	vinfo.v_baseaddr = (unsigned long)picture;
	gc_ops.initialize = nothing_initialize;
	gc_ops.enable = nothing_enable;
	gc_ops.paint_char = paint;
	gc_ops.clear_screen = clear;
	gc_ops.hide_cursor = gc_ops.show_cursor = reverse;
	gc_ops.scroll_up = gc_ops.scroll_down = nothing_scroll;
	gc_ops.update_color = color;
	gc_initialize(&vinfo);
	// Before the kernel's allocator is up there is no text buffer
	vm_initialized = FALSE;
	gc_enable(TRUE);
	for (unsigned int line = 0; line < 200; line++) {
		vc_draw_char('x');
		vc_draw_char('\r');
		vc_draw_char('\n');
	}
	assert(gc_page > 2);
	vm_initialized = TRUE;
	gc_enable(TRUE);
	assert(gc_page == 1);
}

static void
finish(void)
{
	vm_initialized = FALSE;
	gc_enable(FALSE);
	free(gc_header_picture);
	gc_header_picture = NULL;
	free(picture);
}

static uint32_t
pixel_of_number(unsigned int page, unsigned int offset)
{
	unsigned int x = (vc_margin + gc_page_left(page) + gc_page_columns() + 1) * 8;

	return picture[(gc_header_rows * 16 + offset) * vinfo.v_width + x + offset];
}

// The number on the screen for page, as pixels, is the one drawn for it, filled or outlined
static void
check_numbers(void)
{
	unsigned int first = gc_page - !(gc_page & 1);

	assert(gc_page_left(first) == 0 && gc_page_left(first + 1) > gc_page_columns());
	for (unsigned int page = first; page < first + 2; page++) {
		uint32_t mark = gc_header_stripes[(page - 1) % 7];

		assert(pixel_of_number(page, 0) == mark);
		assert(pixel_of_number(page, 3) == (page == gc_page ? mark : 0));
	}
}

static void
text(const char *string)
{
	for (; *string; string++) {
		if (*string == '\n') {
			vc_draw_char('\r');
		}
		vc_draw_char(*string);
	}
}

static void
row_is(unsigned int left, unsigned int row, const char *expect)
{
	const char *got = (const char *)gc_buffer_characters + (gc_header_rows + row) * gc_buffer_columns + left;

	if (strncmp(got, expect, strlen(expect)) != 0) {
		fprintf(stderr, "row %u, column %u: \"%.40s\", not \"%s\"\n", row, left, got, expect);
		exit(1);
	}
}

static void
check(unsigned int width, unsigned int height)
{
	char line[64];

	start(width, height);
	const unsigned int rows = vinfo.v_rows - gc_header_rows;
	const unsigned int right = gc_page_left(2);

	// Every line of twelve pages lands on its page, side and row, in reading order
	for (unsigned int n = 0; n < rows * 12; n++) {
		snprintf(line, sizeof(line), "line %u%s", n, n + 1 < rows * 12 ? "\n" : "");
		assert(gc_page == n / rows + 1);
		assert(gc_left == (n / rows % 2 ? right : 0));
		check_numbers();
		text(line);
		snprintf(line, sizeof(line), "line %u ", n);
		row_is(n / rows % 2 ? right : 0, n % rows, line);
	}
	for (unsigned int row = 0; row < rows; row++) {  // the last two pages stay whole
		snprintf(line, sizeof(line), "line %u ", rows * 10 + row);
		row_is(0, row, line);
		snprintf(line, sizeof(line), "line %u ", rows * 11 + row);
		row_is(right, row, line);
	}

	// A long line goes on below, indented, without cutting a word or leaving its half
	gc_enable(TRUE);
	for (unsigned int i = 0; i < gc_page_columns() - 3; i++) {
		text("a");
	}
	text(" words\tx\n");
	assert(gc_y == gc_header_rows + 2 && gc_x == 0);
	row_is(0, 1, "  words x ");
	row_is(gc_page_columns(), 0, "      ");

	// Any escape that moves the cursor ends the pages; colours do not
	text("\033[31mred\033[0m\n");
	assert(gc_page == 1);
	text("\033[J% ");
	assert(gc_page == 0 && gc_right == vinfo.v_columns);
	row_is(0, 0, "% ");
	for (unsigned int i = 0; i < rows + 5; i++) {
		text("ordinary\n");
	}
	assert(gc_y == vinfo.v_rows - 1);
	finish();
}

static void
save(const char *directory, unsigned int number)
{
	char path[1024];
	FILE *file;

	snprintf(path, sizeof(path), "%s/%02u.ppm", directory, number);
	file = fopen(path, "wb");
	assert(file != NULL);
	fprintf(file, "P6 %u %u 255\n", vinfo.v_width, vinfo.v_height);
	for (unsigned int i = 0; i < vinfo.v_width * vinfo.v_height; i++) {
		fputc(picture[i] >> 16 & 255, file);
		fputc(picture[i] >> 8 & 255, file);
		fputc(picture[i] & 255, file);
	}
	fclose(file);
}

int
main(int argc, char **argv)
{
	static const unsigned int sizes[][2] = { { 1024, 600 }, { 1280, 720 }, { 1360, 768 }, { 1920, 1080 }, { 1920, 1200 } };

	for (unsigned int i = 0; i < ARRAY_COUNT(sizes); i++) {
		check(sizes[i][0], sizes[i][1]);
	}
	if (argc == 3) {
		FILE *log = fopen(argv[1], "r");
		int c;

		assert(log != NULL);
		start(1360, 768);
		while ((c = fgetc(log)) != EOF && gc_page) {
			if (c == '\n') {
				vc_draw_char('\r');
			}
			vc_draw_char((char)c);
			if (c == '\n' && gc_y == gc_header_rows + 12 + gc_page % 5) {
				save(argv[2], gc_page);
			}
		}
		fclose(log);
		finish();
	}
	puts("ok   boot log pages 1 / 2, 3 / 4, 5 / 6 at five screen sizes");
	return 0;
}
