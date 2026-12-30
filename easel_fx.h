/*
 * Transitions. Plain C, no Toolbox, so test/ can check them natively.
 *
 * Every effect gradually reveals `next` through a growing mask: Fx_Step() copies the pixels
 * the mask now covers from next into cur, and says which rows to put on the screen. The
 * mask depends only on the progress p (0..FX_ONE), never on the steps before it, so a slow
 * Mac simply takes fewer, bigger steps and the effect still lasts as long as it should.
 */
#ifndef EASEL_FX_H
#define EASEL_FX_H

#include <stdint.h>
#include <string.h>

#define FX_ONE       1024
#define FX_MAX_LONGS 64             /* widest screen: 2048 pixels */
#define FX_BAND      96             /* height or width of the dithered edge of a wipe */
#define FX_SLAT      32
#define FX_SLAT_EDGE 24
#define FX_TILE_BITS 8192           /* the noise tile: 128 x 64 pixels */

enum { FX_CUT = 0, FX_DITHER, FX_NOISE, FX_DOWN, FX_RIGHT, FX_BLINDS, FX_IRIS, FX_KINDS };

typedef struct {
	uint32_t *cur, *next;
	short longs;                    /* per row */
	short w, h;
} FxSurface;

static unsigned char fx_dither[65][8];      /* a row of 8 pixels at each level, by y & 7 */
static unsigned short fx_order[FX_TILE_BITS];
static uint32_t fx_tile[64][4];
static short fx_kind, fx_tileCount;

/* rnd must return something well spread over at least 0..32767 */
static void Fx_Init(short (*rnd)(void))
{
	short x, y, level, i;

	for (y = 0; y < 8; y++)
		for (x = 0; x < 8; x++) {
			/* the classic 8x8 ordered-dither matrix, from the bits of x^y and y */
			short q = x ^ y;
			short t = ((q & 1) << 5) | ((y & 1) << 4) | ((q & 2) << 2) |
			          ((y & 2) << 1) | ((q & 4) >> 1) | ((y & 4) >> 2);

			for (level = t + 1; level <= 64; level++)
				fx_dither[level][y] |= 0x80 >> x;
		}
	for (i = 0; i < FX_TILE_BITS; i++)
		fx_order[i] = i;
	for (i = FX_TILE_BITS - 1; i > 0; i--) {
		short j = (rnd() & 0x7FFF) % (i + 1);
		unsigned short t = fx_order[i];

		fx_order[i] = fx_order[j];
		fx_order[j] = t;
	}
}

static void Fx_Begin(short kind)
{
	fx_kind = kind;
	fx_tileCount = 0;
	memset(fx_tile, 0, sizeof fx_tile);
}

static short Fx_Level(short v, short range)
{
	if (v <= 0)
		return 0;
	if (v >= range)
		return 64;
	return (short)(v * 64) / range;
}

static uint32_t Fx_Spread(unsigned char b)
{
	uint32_t v = b;

	v |= v << 8;
	return v | (v << 16);
}

static void Fx_RowPattern(uint32_t *c, const uint32_t *n, short longs, uint32_t m)
{
	if (m == 0xFFFFFFFFUL)
		memcpy(c, n, longs * 4L);
	else
		while (longs-- > 0) {
			*c ^= (*c ^ *n) & m;
			c++;
			n++;
		}
}

static void Fx_RowMask(uint32_t *c, const uint32_t *n, short longs, const uint32_t *m)
{
	while (longs-- > 0) {
		*c ^= (*c ^ *n) & *m++;
		c++;
		n++;
	}
}

/* Set the bits [a, b) of a row mask. Bytes, so that it works whichever way round the CPU is. */
static void Fx_Span(unsigned char *m, short bytes, short a, short b)
{
	memset(m, 0, bytes);
	if (a < 0)
		a = 0;
	if (b > bytes * 8)
		b = bytes * 8;
	if (a >= b)
		return;
	if ((a >> 3) == (b >> 3)) {
		m[a >> 3] = (0xFF >> (a & 7)) & ~(0xFF >> (b & 7));
		return;
	}
	m[a >> 3] = 0xFF >> (a & 7);
	memset(m + (a >> 3) + 1, 0xFF, (b >> 3) - (a >> 3) - 1);
	if (b & 7)
		m[b >> 3] = ~(0xFF >> (b & 7));
}

/* Bring cur up to progress p. Rows [*top, *bottom) may have changed. */
static void Fx_Step(const FxSurface *s, short p, short *top, short *bottom)
{
	uint32_t *c = s->cur;
	const uint32_t *n = s->next;
	short longs = s->longs, h = s->h, y, i;

	*top = 0;
	*bottom = h;
	if (p >= FX_ONE || fx_kind == FX_CUT) {
		memcpy(c, n, (long)longs * 4 * h);
		return;
	}

	switch (fx_kind) {
	case FX_DITHER: {
		short level = p >> 4;

		for (y = 0; y < h; y++, c += longs, n += longs) {
			unsigned char b = fx_dither[level][y & 7];

			if (b)
				Fx_RowPattern(c, n, longs, Fx_Spread(b));
		}
		break;
	}
	case FX_NOISE: {
		short want = p * (long)FX_TILE_BITS / FX_ONE;

		for (; fx_tileCount < want; fx_tileCount++) {
			unsigned short bit = fx_order[fx_tileCount];

			fx_tile[bit >> 7][(bit >> 5) & 3] |= (uint32_t)1 << (bit & 31);
		}
		for (y = 0; y < h; y++, c += longs, n += longs) {
			const uint32_t *t = fx_tile[y & 63];
			short shift = (y >> 6) * 3;     /* so the tiles don't line up in columns */

			for (i = 0; i < longs; i++)
				c[i] ^= (c[i] ^ n[i]) & t[(i + shift) & 3];
		}
		break;
	}
	case FX_DOWN: {
		short pos = (long)p * (h + FX_BAND) / FX_ONE;

		*bottom = pos < h ? pos : h;
		for (y = 0; y < *bottom; y++, c += longs, n += longs)
			Fx_RowPattern(c, n, longs, Fx_Spread(fx_dither[Fx_Level(pos - y, FX_BAND)][y & 7]));
		break;
	}
	case FX_RIGHT: {
		uint32_t mask[8][FX_MAX_LONGS];
		short pos = (long)p * (s->w + FX_BAND) / FX_ONE;

		for (i = 0; i < longs * 4; i++) {
			const unsigned char *d = fx_dither[Fx_Level(pos - i * 8, FX_BAND)];

			for (y = 0; y < 8; y++)
				((unsigned char *)mask[y])[i] = d[y];
		}
		for (y = 0; y < h; y++, c += longs, n += longs)
			Fx_RowMask(c, n, longs, mask[y & 7]);
		break;
	}
	case FX_BLINDS: {
		short pos = (long)p * (FX_SLAT + FX_SLAT_EDGE) / FX_ONE;

		for (y = 0; y < h; y++, c += longs, n += longs) {
			short level = Fx_Level(pos - (y & (FX_SLAT - 1)), FX_SLAT_EDGE);

			if (level)
				Fx_RowPattern(c, n, longs, Fx_Spread(fx_dither[level][y & 7]));
		}
		break;
	}
	case FX_IRIS: {
		uint32_t mask[FX_MAX_LONGS];
		short cx = s->w / 2, cy = h / 2, r, dx = 0, dy;
		long rr, reach = (long)cx * cx + (long)cy * cy;

		for (r = 0; (long)r * r < reach; r += 8)
			;                               /* roughly the distance to a corner */
		r = (long)p * r / FX_ONE;
		rr = (long)r * r;
		*top = cy - r > 0 ? cy - r : 0;
		*bottom = cy + r < h ? cy + r : h;
		/* Work from the top or bottom of the circle inwards; dx only ever grows. */
		for (dy = r; dy > 0; dy--) {
			while ((long)dx * dx + (long)dy * dy < rr)
				dx++;
			if (cy - dy < 0 && cy + dy - 1 >= h)
				continue;
			Fx_Span((unsigned char *)mask, longs * 4, cx - dx, cx + dx);
			if (cy - dy >= 0)
				Fx_RowMask(c + (long)(cy - dy) * longs, n + (long)(cy - dy) * longs, longs, mask);
			if (cy + dy - 1 < h)
				Fx_RowMask(c + (long)(cy + dy - 1) * longs, n + (long)(cy + dy - 1) * longs, longs, mask);
		}
		break;
	}
	}
}

#endif
