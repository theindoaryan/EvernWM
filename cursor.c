/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern: this is  cursor.c: It utilizes a Plan 9 style pointer, drawn by the compositor in the
 * cursor and cursor_edge colors from config.h (swc_set_cursor_image).
 * Shapes are 16x16  scaled by integer factors. */
#include <stdint.h>
#include <stdio.h>
#include <swc.h>

#include "evern.h"

#define SZ 16
#define MAXPX 64

/* mask: every covered pixel; fore: the body. Two bytes per row, leftmost
 * pixel in the lowest bit. */
struct shape {
	int hx, hy;
	const unsigned char *mask, *fore;
};

/* The arrow, sweep cross and box below are Plan 9's rio cursors as carried
 * by 9wm, which is under this licence:
 *
 *   Copyright (c) 1994-1996 David Hogan
 *   Copyright (c) 2009 The Estate of David Hogan
 *   Copyright (c) 2014-2016 Neale Pickett
 *   Copyright (c) 2014-2016 Jacob Adams
 *
 *   Permission is hereby granted, free of charge, to any person obtaining a
 *   copy of this software and associated documentation files (the
 *   "Software"), to deal in the Software without restriction, including
 *   without limitation the rights to use, copy, modify, merge, publish,
 *   distribute, sublicense, and/or sell copies of the Software, and to
 *   permit persons to whom the Software is furnished to do so, subject to
 *   the following conditions: The above copyright notice and this
 *   permission notice shall be included in all copies or substantial
 *   portions of the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT
 *   WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
 *   THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 *   NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE
 *   LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
 *   OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
 *   WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
static const unsigned char arrow_mask[32] = {
	0xff, 0x07, 0xff, 0x07, 0xff, 0x03, 0xff, 0x00,
	0xff, 0x00, 0xff, 0x01, 0xff, 0x03, 0xff, 0x07,
	0xe7, 0x0f, 0xc7, 0x1f, 0x83, 0x3f, 0x00, 0x7f,
	0x00, 0xfe, 0x00, 0x7c, 0x00, 0x38, 0x00, 0x10
};
static const unsigned char arrow_fore[32] = {
	0x00, 0x00, 0xfe, 0x03, 0xfe, 0x00, 0x3e, 0x00,
	0x7e, 0x00, 0xfe, 0x00, 0xf6, 0x01, 0xe6, 0x03,
	0xc2, 0x07, 0x82, 0x0f, 0x00, 0x1f, 0x00, 0x3e,
	0x00, 0x7c, 0x00, 0x38, 0x00, 0x10, 0x00, 0x00
};
static const unsigned char sweep_mask[32] = {
	0xc0, 0x03, 0xc0, 0x03, 0xc0, 0x03, 0xc0, 0x03,
	0xc0, 0x03, 0xc0, 0x03, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xc0, 0x03, 0xc0, 0x03,
	0xc0, 0x03, 0xc0, 0x03, 0xc0, 0x03, 0xc0, 0x03
};
static const unsigned char sweep_fore[32] = {
	0x00, 0x00, 0x80, 0x01, 0x80, 0x01, 0x80, 0x01,
	0x80, 0x01, 0x80, 0x01, 0x80, 0x01, 0xfe, 0x7f,
	0xfe, 0x7f, 0x80, 0x01, 0x80, 0x01, 0x80, 0x01,
	0x80, 0x01, 0x80, 0x01, 0x80, 0x01, 0x00, 0x00
};
static const unsigned char box_mask[32] = {
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0x1f, 0xf8, 0x1f, 0xf8, 0x1f, 0xf8,
	0x1f, 0xf8, 0x1f, 0xf8, 0x1f, 0xf8, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff
};
static const unsigned char box_fore[32] = {
	0x00, 0x00, 0xfe, 0x7f, 0xfe, 0x7f, 0xfe, 0x7f,
	0x0e, 0x70, 0x0e, 0x70, 0x0e, 0x70, 0x0e, 0x70,
	0x0e, 0x70, 0x0e, 0x70, 0x0e, 0x70, 0x0e, 0x70,
	0xfe, 0x7f, 0xfe, 0x7f, 0xfe, 0x7f, 0x00, 0x00
};

static const struct shape shapes[] = {
	{ 1, 1, arrow_mask, arrow_fore },   /* rio arrow */
	{ 7, 7, sweep_mask, sweep_fore },   /* rio sweep cross */
	{ 7, 7, box_mask, box_fore },       /* rio box, shown while reshaping */
};

/* 0 clear, 1 fill, 2 outline, on the 16x16 grid */
static int
cell(const struct shape *sh, int x, int y)
{
	int bit = 1 << (x & 7), at = y * 2 + x / 8;

	if (x < 0 || y < 0 || x >= SZ || y >= SZ || !(sh->mask[at] & bit))
		return 0;
	return (sh->fore[at] & bit) ? 1 : 2;
}

static uint32_t cimg[6][MAXPX * MAXPX];   /* must stay valid after the swc calls */

void
cursor_install(void)
{
	/* swc cursor kind -> shape index */
	static const int kindshape[6] = { 0, 2, 1, 1, 0, 0 };
	int k = cfg.cursor_size / SZ, kind, x, y;
	uint32_t fill = 0xff000000u | (cfg.cursor & 0xffffff);
	uint32_t edge = 0xff000000u | (cfg.cursor_edge & 0xffffff);

	k = k < 1 ? 1 : k > MAXPX / SZ ? MAXPX / SZ : k;
	for (kind = 0; kind < 6; kind++) {
		const struct shape *sh = &shapes[kindshape[kind]];

		for (y = 0; y < SZ * k; y++)
			for (x = 0; x < SZ * k; x++) {
				int c = cell(sh, x / k, y / k);

				cimg[kind][y * SZ * k + x] = c == 1 ? fill : c == 2 ? edge : 0;
			}
		swc_set_cursor_image((enum swc_cursor_kind)kind, cimg[kind],
		    (uint32_t)(SZ * k), (uint32_t)(SZ * k), sh->hx * k, sh->hy * k);
	}
	swc_set_cursor_mode(cfg.cursor_force ? SWC_CURSOR_MODE_COMPOSITOR :
	    SWC_CURSOR_MODE_CLIENT);
	swc_set_cursor(SWC_CURSOR_DEFAULT);
}
