/*
 * Recognising and decoding picture files. Plain C, no Toolbox, so test/ can check it natively.
 *
 * Files are recognised by content, not by Finder type: anything that arrives by FTP or
 * from a PC tends to have the wrong type. A MacBinary wrapper is seen through as well.
 */
#ifndef EASEL_IMAGE_H
#define EASEL_IMAGE_H

#include <string.h>

#define PAINT_W        576
#define PAINT_H        720
#define PAINT_ROWBYTES 72
#define PAINT_BYTES    ((long)PAINT_ROWBYTES * PAINT_H)
#define PAINT_HEADER   512

enum { IMG_NONE = 0, IMG_PAINT, IMG_PICT };

typedef struct {
	short kind;
	long offset;            /* IMG_PAINT: the 512-byte header. IMG_PICT: the picture itself */
	long length;            /* bytes from offset */
	short top, left, bottom, right;     /* IMG_PICT: the picture frame */
} ImageInfo;

static unsigned short Img_U16(const unsigned char *p)
{
	return (unsigned short)((p[0] << 8) | p[1]);
}

/*
 * Unpack 720 PackBits rows of 72 bytes. dst may be NULL to check only. Returns 1 if every
 * row unpacks to exactly 72 bytes, which random data practically never does: this is also
 * how a MacPaint file is recognised, and how a half-downloaded one is rejected.
 */
static int Paint_Decode(const unsigned char *src, long len, unsigned char *dst)
{
	const unsigned char *end = src + len;
	short row;

	for (row = 0; row < PAINT_H; row++) {
		short n = 0;

		while (n < PAINT_ROWBYTES) {
			short c, count;

			if (src >= end)
				return 0;
			c = *src++;
			if (c == 128)
				continue;               /* defined as a no-op */
			count = c < 128 ? c + 1 : 257 - c;
			if (n + count > PAINT_ROWBYTES)
				return 0;
			if (c < 128) {
				if (end - src < count)
					return 0;
				if (dst)
					memcpy(dst + n, src, count);
				src += count;
			} else {
				if (src >= end)
					return 0;
				if (dst)
					memset(dst + n, *src, count);
				src++;
			}
			n += count;
		}
		if (dst)
			dst += PAINT_ROWBYTES;
	}
	return 1;
}

/* Is there a picture at p? Checks the version opcode, the frame and the end opcode. */
static int Pict_Check(const unsigned char *p, long len, ImageInfo *info)
{
	long last;

	if (len < 14)
		return 0;
	if (!(p[10] == 0x11 && p[11] == 0x01) &&
	    !(p[10] == 0x00 && p[11] == 0x11 && p[12] == 0x02 && p[13] == 0xFF))
		return 0;
	info->top    = (short)Img_U16(p + 2);
	info->left   = (short)Img_U16(p + 4);
	info->bottom = (short)Img_U16(p + 6);
	info->right  = (short)Img_U16(p + 8);
	if (info->bottom <= info->top || info->right <= info->left)
		return 0;
	/* DrawPicture would run off the end of a truncated file, so insist on the end-of-picture
	   opcode, allowing for zero padding after it. */
	for (last = len - 1; last > 12 && p[last] == 0; last--)
		;
	return last > 12 && p[last] == 0xFF;
}

static short Image_Identify(const unsigned char *p, long len, ImageInfo *info)
{
	long base = 0;

	memset(info, 0, sizeof *info);
	if (len > 128 && p[0] == 0 && p[1] >= 1 && p[1] <= 63 && p[74] == 0 && p[82] == 0 &&
	    (memcmp(p + 65, "PNTG", 4) == 0 || memcmp(p + 65, "PICT", 4) == 0)) {
		long fork = ((long)Img_U16(p + 83) << 16) | Img_U16(p + 85);

		if (fork <= 0 || fork > len - 128)
			return IMG_NONE;            /* incomplete */
		base = 128;
		len = fork;
	}
	p += base;

	if (len > PAINT_HEADER && Pict_Check(p + PAINT_HEADER, len - PAINT_HEADER, info)) {
		info->kind = IMG_PICT;
		info->offset = base + PAINT_HEADER;
		info->length = len - PAINT_HEADER;
	} else if (Pict_Check(p, len, info)) {          /* saved without the 512-byte header */
		info->kind = IMG_PICT;
		info->offset = base;
		info->length = len;
	} else if (len > PAINT_HEADER && p[0] == 0 && p[1] == 0 &&
	           Paint_Decode(p + PAINT_HEADER, len - PAINT_HEADER, NULL)) {
		info->kind = IMG_PAINT;
		info->offset = base;
		info->length = len;
	}
	return info->kind;
}

/* The smallest box (in pixels) holding every black pixel; returns 0 if there are none.
   Left and right are only found to the nearest byte, which is all the caller needs. */
static int Paint_Ink(const unsigned char *bits, short *top, short *left, short *bottom, short *right)
{
	unsigned char any[PAINT_ROWBYTES];
	short x, y, first = -1, last = -1;

	memset(any, 0, sizeof any);
	for (y = 0; y < PAINT_H; y++) {
		unsigned char seen = 0;

		for (x = 0; x < PAINT_ROWBYTES; x++) {
			any[x] |= bits[x];
			seen |= bits[x];
		}
		if (seen) {
			if (first < 0)
				first = y;
			last = y;
		}
		bits += PAINT_ROWBYTES;
	}
	if (first < 0)
		return 0;
	for (x = 0; !any[x]; x++)
		;
	*left = x * 8;
	for (x = PAINT_ROWBYTES - 1; !any[x]; x--)
		;
	*right = (x + 1) * 8;
	*top = first;
	*bottom = last + 1;
	return 1;
}

/*
 * Choose which part of a picture to show along one axis. The picture is `size` long and what
 * matters in it is [lo, hi); the screen is `screen` long. *from is where the view starts
 * (negative: the picture is smaller than the screen, and is centred), *to where it ends up
 * after panning (equal to *from if there is nothing to pan over).
 */
static void View_Fit(short size, short lo, short hi, short screen, short *from, short *to)
{
	if (size <= screen) {
		*from = *to = -((screen - size) / 2);
	} else if (hi <= screen) {              /* drawn from the top left, like a screenshot */
		*from = *to = 0;
	} else if (hi - lo <= screen) {
		short v = lo - (screen - (hi - lo)) / 2;

		if (v < 0)
			v = 0;
		if (v > size - screen)
			v = size - screen;
		*from = *to = v;
	} else {
		*from = lo;
		*to = hi - screen;
	}
}

#endif
