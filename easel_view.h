/*
 * How a picture that isn't the shape of the screen is shown: which part of it, moving from
 * where to where, and scaled to what. Plain C, checked natively by test/.
 */
#ifndef EASEL_VIEW_H
#define EASEL_VIEW_H

#include <string.h>
#include "easel_image.h"
#include "easel_cfg.h"

/* The view's top left corner within the picture, at the start and at the end. Negative: the
   picture is smaller than the screen, and centred. */
typedef struct {
	short x0, y0, x1, y1;
} View;

typedef struct {
	short left, top, right, bottom;
} Box;

/*
 * The picture is w x h, and `ink` is the part of it that matters (for a PICT, all of it).
 * Returns 1 if the picture must be scaled first: `from` is then the part to scale, to dw x dh,
 * and the view is of the result. Otherwise it is shown at its own size.
 */
static int View_Choose(short mode, short w, short h, const Box *ink, short sw, short sh,
                       View *v, Box *from, short *dw, short *dh)
{
	long cw, ch;

	View_Fit(w, ink->left, ink->right, sw, &v->x0, &v->x1);
	View_Fit(h, ink->top, ink->bottom, sh, &v->y0, &v->y1);

	if (mode == SIZE_FIT || mode == SIZE_STRETCH) {
		/* Where a MacPaint page is bigger than the screen but what is drawn on it isn't, the
		   screenful that would be shown is the picture. */
		from->left   = w <= sw ? 0 : v->x0;
		from->right  = w <= sw ? w : v->x1 + sw;
		from->top    = h <= sh ? 0 : v->y0;
		from->bottom = h <= sh ? h : v->y1 + sh;
		cw = from->right - from->left;
		ch = from->bottom - from->top;
		*dw = sw;
		*dh = sh;
		if (mode == SIZE_FIT) {
			if (cw * sh > ch * sw)
				*dh = (ch * sw + cw / 2) / cw;
			else
				*dw = (cw * sh + ch / 2) / ch;
			if (*dw < 1)
				*dw = 1;
			if (*dh < 1)
				*dh = 1;
		}
		if (*dw != cw || *dh != ch) {
			v->x0 = v->x1 = -((sw - *dw) / 2);
			v->y0 = v->y1 = -((sh - *dh) / 2);
			return 1;
		}
	}

	/* Move one way at most: along whichever side sticks out more. */
	cw = v->x1 - v->x0;
	ch = v->y1 - v->y0;
	if (mode != SIZE_SCROLL || cw * sh <= ch * sw)
		v->x0 = v->x1 = v->x0 + cw / 2;
	if (mode != SIZE_SCROLL || cw * sh > ch * sw)
		v->y0 = v->y1 = v->y0 + ch / 2;
	if (v->x0 == v->x1 && v->x0 > 0)
		v->x0 = v->x1 = v->x0 & ~7;     /* whole bytes copy much faster */
	return 0;
}

/*
 * Scaling a 1-bit picture. Dropping rows and columns would wreck anything dithered, so each
 * new pixel gets the average of the area it covers, and the greys that come of that are
 * dithered again by error diffusion. Doubling or trebling comes out exact.
 *
 * It still takes a while on a 68000, so it is done a few rows at a time, and arranged to need
 * only 16-bit sums and table lookups for each pixel. A source pixel is xunit wide and yunit high,
 * powers of two chosen so that a new pixel is 64 to 128 wide and 32 to 64 high.
 */
typedef struct {
	short byte;                 /* the byte this edge falls in */
	unsigned char mask;         /* the pixels in it that are wholly before the edge */
	unsigned char bit;          /* the pixel that the edge cuts through, or 0 */
	unsigned short part;        /* how much of that pixel is before the edge */
} ScaleEdge;

typedef struct {
	short srcBytes, dstBytes;   /* row lengths */
	short ch, dw, dh;
	short top, dy;              /* dy: rows done */
	short have;                 /* across[] is for this source row */
	short xshift;
	short wide;                 /* new pixels are this wide, or 1 more where wider[] is 1 */
	long yunit, y;              /* y: how far down the source, in units */
	ScaleEdge *edge;            /* dw + 1: where the new columns begin and end */
	short *sum;                 /* dw: black so far under each pixel of the new row */
	short *err;                 /* dw + 2: carried down from the row above */
	unsigned char *across;      /* dw: black in this source row under each new pixel */
	unsigned char *wider;
} Scaler;

#define SCALER_BYTES(dw) (((dw) + 1L) * sizeof(ScaleEdge) + (dw) * 6L + 8)  /* working space needed */

static unsigned char scale_ones[256];   /* how many bits are set */

static void Scale_Begin(Scaler *s, void *work, const Box *from, short srcBytes, short dw, short dh, short dstBytes)
{
	long cw = from->right - from->left, unit = 1, last = 0;
	short i;

	for (i = 1; i < 256; i++)
		scale_ones[i] = (i & 1) + scale_ones[i >> 1];
	memset(work, 0, SCALER_BYTES(dw));
	s->edge = (ScaleEdge *)work;
	s->sum = (short *)(s->edge + dw + 1);
	s->err = s->sum + dw;
	s->across = (unsigned char *)(s->err + dw + 2);
	s->wider = s->across + dw;
	s->srcBytes = srcBytes;
	s->dstBytes = dstBytes;
	s->ch = from->bottom - from->top;
	s->dw = dw;
	s->dh = dh;
	s->top = from->top;
	s->dy = 0;
	s->have = -1;

	for (s->xshift = 0; unit * cw < 64L * dw; unit <<= 1)
		s->xshift++;
	s->wide = unit * cw / dw;
	for (i = 0; i <= dw; i++) {
		ScaleEdge *e = s->edge + i;
		long at = i * (unit * cw) / dw, pixel = from->left + (at >> s->xshift);

		if (i > 0)
			s->wider[i - 1] = at - last > s->wide;
		last = at;
		e->byte = pixel >> 3;
		e->mask = 0xFF00 >> (pixel & 7);
		e->part = at & (unit - 1);
		if (e->part)
			e->bit = 0x80 >> (pixel & 7);
		else if ((pixel & 7) == 0 && pixel > 0) {       /* don't look past the end of the row */
			e->byte--;
			e->mask = 0xFF;
		}
	}
	for (s->yunit = 1; s->yunit * s->ch < 32L * dh; s->yunit <<= 1)
		;
	s->y = 0;
}

/* Count black up to each edge; the differences are what lies between them. The counts may wrap
   round, but the differences are small. */
static void Scale_Across(Scaler *s, const unsigned char *row)
{
	const ScaleEdge *e = s->edge;
	const unsigned char *ones = scale_ones;
	unsigned char *out = s->across;
	short byte = e->byte, n = s->dw, shift = s->xshift;
	const unsigned char *p = row + byte;
	unsigned short before = 0, count = 0, now;
	unsigned char b = *p;

	now = (unsigned short)(ones[b & e->mask] << shift);
	if (b & e->bit)
		now += e->part;
	before = now;
	for (; n > 0; n--) {
		e++;
		while (byte < e->byte) {
			count += ones[b];
			b = *++p;
			byte++;
		}
		now = (unsigned short)((count + ones[b & e->mask]) << shift);
		if (b & e->bit)
			now += e->part;
		*out++ = now - before;
		before = now;
	}
}

/* Make the next few rows. Returns 1 when the picture is finished. dst must start out clear. */
static int Scale_Rows(Scaler *s, const unsigned char *src, unsigned char *dst, short rows)
{
	while (rows-- > 0 && s->dy < s->dh) {
		long next = (s->dy + 1L) * (s->yunit * s->ch) / s->dh;
		short high = next - s->y, first = 1, n;
		short whole[2], half[2];
		unsigned char *out = dst + (long)s->dy * s->dstBytes;
		short right = 0, below = 0, belowRight = 0, room = 8;
		unsigned short bits = 0;
		const short *sum = s->sum;
		const unsigned char *wider = s->wider;
		short *err = s->err;

		while (s->y < next) {
			short sy = s->y / s->yunit, take, i, t;
			long end = (sy + 1L) * s->yunit;
			short times[130];                   /* times[n] = n * take */
			const unsigned char *a = s->across;
			short *to = s->sum;

			take = (end < next ? end : next) - s->y;
			s->y += take;
			if (s->have != sy) {
				Scale_Across(s, src + (long)(s->top + sy) * s->srcBytes);
				s->have = sy;
			}
			for (i = t = 0; i <= s->wide + 1; i++, t += take)
				times[i] = t;
			n = s->dw;
			if (first)
				for (; n > 0; n--)
					*to++ = times[*a++];
			else
				for (; n > 0; n--)
					*to++ += times[*a++];
			first = 0;
		}

		/* Floyd and Steinberg's: 7/16 right, 3/16 below left, 5/16 below, 1/16 below right.
		   err[i + 1] is for column i; what goes below is stored a column behind. */
		whole[0] = s->wide * high;
		whole[1] = whole[0] + high;
		half[0] = whole[0] >> 1;
		half[1] = whole[1] >> 1;
		for (n = s->dw; n > 0; n--) {
			short v = *sum++ + err[1] + right, w = *wider++, e;

			bits <<= 1;
			if (v > half[w]) {
				bits |= 1;
				v -= whole[w];
			}
			if (--room == 0) {
				*out++ = bits;
				room = 8;
			}
			e = v >> 4;
			*err++ = below + e + e + e;
			below = belowRight + e * 5;
			belowRight = e;
			right = v - e * 9;
		}
		*err = below;
		if (room < 8)
			*out = bits << room;
		s->dy++;
	}
	return s->dy >= s->dh;
}

#endif
