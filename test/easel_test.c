/*
 * Native checks. Given files, prints what Easel makes of each one: kind, frame, and for
 * MacPaint a checksum of the decoded page (verify.py compares these with its own). With no
 * arguments, checks the transitions, the settings parser and the view fitting, and throws
 * damaged files at the decoders (build with -fsanitize=address,undefined).
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../easel_image.h"
#include "../easel_fx.h"
#include "../easel_cfg.h"
#include "../easel_view.h"

static short Rnd(void) { return (short)(rand() >> 3); }

static void Fill(uint32_t *p, long n)
{
	while (n-- > 0)
		*p++ = ((uint32_t)rand() << 16) ^ (uint32_t)rand();
}

static void Effects(short w, short h)
{
	FxSurface s;
	long n, i;
	uint32_t *old;
	short kind, trial;

	s.w = w; s.h = h; s.longs = (w + 31) / 32;
	n = (long)s.longs * h;
	s.cur = malloc(n * 4); s.next = malloc(n * 4); old = malloc(n * 4);
	uint32_t *prev = malloc(n * 4);
	for (kind = 0; kind < FX_KINDS; kind++)
		for (trial = 0; trial < 2; trial++) {
			short p, top, bottom, step = trial ? 131 : 16;
			long lastDone = -1, half = 0;

			Fill(old, n);
			for (i = 0; i < n; i++)
				s.next[i] = ~old[i];        /* so every pixel must change */
			memcpy(s.cur, old, n * 4);
			Fx_Begin(kind);
			for (p = 0; ; p += step) {
				long done = 0;

				if (p > FX_ONE)
					p = FX_ONE;
				memcpy(prev, s.cur, n * 4);
				Fx_Step(&s, p, &top, &bottom);
				assert(top >= 0 && bottom <= h);
				for (i = 0; i < n; i++) {
					uint32_t now = s.cur[i] ^ old[i], was = prev[i] ^ old[i];

					assert((was & ~now) == 0);      /* nothing un-reveals */
					if (now != was)                 /* and the dirty rows are honest */
						assert(i / s.longs >= top && i / s.longs < bottom);
					done += __builtin_popcount(now);
				}
				assert(done >= lastDone);
				lastDone = done;
				if (p <= FX_ONE / 2)
					half = done;
				if (p == 0 && kind != FX_CUT)
					assert(done == 0);
				if (p == FX_ONE)
					break;
			}
			assert(memcmp(s.cur, s.next, n * 4) == 0);
			if (kind != FX_CUT && !trial)       /* no effect is all at one end */
				assert(half > n * 32 / 10 && half < n * 32 * 9 / 10);
		}
	free(s.cur); free(s.next); free(old); free(prev);
	printf("effects ok at %dx%d\n", w, h);
}

static void Settings(void)
{
	Config c;
	const char *t = "# comment\rhold = 45\r\nFADE=0\neffect=Iris # x\rorder=name\rjunk\r=\rhold=banana\rfade=999";

	Cfg_Default(&c);
	assert(c.hold == 30 && c.fade == 2 && c.effect == CFG_MIXED && c.shuffle);
	Cfg_Parse(&c, t, strlen(t));
	assert(c.hold == 45 && c.fade == 0 && c.effect == FX_IRIS && !c.shuffle);
	t = "effect=mixed\neffect=nonsense\naveryveryverylongname=averyverylongvalue";
	Cfg_Parse(&c, t, strlen(t));
	assert(c.effect == CFG_MIXED && c.ip == 0 && c.size == SIZE_SCROLL);
	Cfg_Parse(&c, "size=Fit\r", 9);     assert(c.size == SIZE_FIT);
	Cfg_Parse(&c, "size=wobble\r", 12); assert(c.size == SIZE_FIT);
	Cfg_Parse(&c, "size=centre", 11);   assert(c.size == SIZE_CENTER);
	Cfg_Parse(&c, "size=stretch", 12);  assert(c.size == SIZE_STRETCH);
	t = "server = 192.168.1.20 # the NAS\r\nuser=User Name\rpassword=a#B 1=2 \rfolder= /MAC/My Pictures\r";
	Cfg_Parse(&c, t, strlen(t));
	assert(c.ip == 0xC0A80114UL && c.port == 21 && !strcmp(c.user, "User Name"));
	assert(!strcmp(c.password, "a#B 1=2") && !strcmp(c.folder, "/MAC/My Pictures"));
	{
		static const char *const bad[] = { "", "nas.local", "1.2.3", "1.2.3.256", "1.2.3.4:", "1.2.3.4:70000",
		                                   "1.2.3.4x", "1..3.4", "1.2.3.4.5" };
		unsigned i;

		for (i = 0; i < sizeof bad / sizeof *bad; i++) {
			Cfg_Address(&c, bad[i]);
			assert(c.ip == 0);
		}
		Cfg_Address(&c, "10.0.0.1:2121");
		assert(c.ip == 0x0A000001UL && c.port == 2121);
	}
	puts("settings ok");
}

static void Fits(void)
{
	short a, b;

	View_Fit(300, 0, 300, 342, &a, &b);   assert(a == -21 && b == -21);
	View_Fit(720, 10, 342, 342, &a, &b);  assert(a == 0 && b == 0);
	View_Fit(720, 200, 500, 342, &a, &b); assert(a == 179 && b == 179);
	View_Fit(720, 600, 720, 342, &a, &b); assert(a == 378 && b == 378);
	View_Fit(720, 0, 720, 342, &a, &b);   assert(a == 0 && b == 378);
	puts("fits ok");
}

static int Choose(short mode, short w, short h, short l, short t, short r, short b, View *v, short *dw, short *dh)
{
	Box ink = { l, t, r, b }, from;
	int scaled = View_Choose(mode, w, h, &ink, 512, 342, v, &from, dw, dh);

	if (scaled)
		assert(from.left >= 0 && from.top >= 0 && from.right <= w && from.bottom <= h &&
		       from.left < from.right && from.top < from.bottom && *dw >= 1 && *dw <= 512 && *dh >= 1 && *dh <= 342);
	return scaled;
}

#define VIEW(a, b, c, d) assert(v.x0 == (a) && v.y0 == (b) && v.x1 == (c) && v.y1 == (d))

static void Views(void)
{
	short dw, dh, m, w, h;
	View v;

	for (m = 0; m < SIZE_KINDS; m++) {          /* screen-sized: always left alone */
		assert(!Choose(m, 512, 342, 0, 0, 512, 342, &v, &dw, &dh)); VIEW(0, 0, 0, 0);
		assert(!Choose(m, 576, 720, 0, 0, 512, 342, &v, &dw, &dh)); VIEW(0, 0, 0, 0);
		assert(!Choose(m, 576, 720, 0, 0, 0, 0, &v, &dw, &dh)); VIEW(0, 0, 0, 0);
	}
	assert(!Choose(SIZE_SCROLL, 1200, 342, 0, 0, 1200, 342, &v, &dw, &dh)); VIEW(0, 0, 688, 0);
	assert(!Choose(SIZE_SCROLL, 576, 720, 0, 0, 512, 720, &v, &dw, &dh));   VIEW(0, 0, 0, 378);
	assert(!Choose(SIZE_SCROLL, 640, 2000, 0, 0, 640, 2000, &v, &dw, &dh)); VIEW(64, 0, 64, 1658);
	assert(!Choose(SIZE_SCROLL, 2000, 400, 0, 0, 2000, 400, &v, &dw, &dh)); VIEW(0, 29, 1488, 29);
	assert(!Choose(SIZE_SCROLL, 100, 100, 0, 0, 100, 100, &v, &dw, &dh));   VIEW(-206, -121, -206, -121);
	assert(!Choose(SIZE_CENTER, 1200, 342, 0, 0, 1200, 342, &v, &dw, &dh)); VIEW(344, 0, 344, 0);
	assert(!Choose(SIZE_CENTER, 576, 720, 0, 0, 512, 720, &v, &dw, &dh));   VIEW(0, 189, 0, 189);
	assert(Choose(SIZE_FIT, 1024, 342, 0, 0, 1024, 342, &v, &dw, &dh) && dw == 512 && dh == 171); VIEW(0, -85, 0, -85);
	assert(Choose(SIZE_FIT, 576, 720, 0, 0, 512, 684, &v, &dw, &dh) && dw == 256 && dh == 342);   VIEW(-128, 0, -128, 0);
	assert(Choose(SIZE_FIT, 100, 171, 0, 0, 100, 171, &v, &dw, &dh) && dw == 200 && dh == 342);
	assert(Choose(SIZE_STRETCH, 100, 171, 0, 0, 100, 171, &v, &dw, &dh) && dw == 512 && dh == 342); VIEW(0, 0, 0, 0);
	for (w = 1; w <= 2048; w += 23)
		for (h = 1; h <= 2048; h += 23)
			for (m = 0; m < SIZE_KINDS; m++) {
				Choose(m, w, h, 0, 0, w, h, &v, &dw, &dh);
				assert(v.x0 == v.x1 || v.y0 == v.y1);
				assert(m == SIZE_SCROLL || (v.x0 == v.x1 && v.y0 == v.y1));
			}
	puts("views ok");
}

/* Scale random dither of some darkness; it should keep it, everywhere. In odd-sized steps. */
static void Scaling(void)
{
	static const short sizes[][6] = {   /* w, h, left, dw, dh, percent black */
		{ 576, 720, 0, 273, 342, 30 }, { 1024, 342, 0, 512, 171, 50 }, { 2048, 2048, 0, 512, 342, 80 },
		{ 100, 80, 0, 427, 342, 50 }, { 513, 343, 1, 512, 342, 10 }, { 1, 1, 0, 342, 342, 100 },
		{ 2048, 1, 0, 512, 1, 40 }, { 40, 2000, 3, 7, 342, 0 }, { 533, 342, 5, 512, 329, 100 } };
	unsigned i;

	for (i = 0; i < sizeof sizes / sizeof *sizes; i++) {
		const short *z = sizes[i];
		short srb = ((z[0] + 15) / 16) * 2, drb = ((z[3] + 15) / 16) * 2, x, y, n = 1;
		unsigned char *src = calloc(srb, z[1]), *dst = calloc(drb, z[4]);
		void *work = malloc(SCALER_BYTES(z[3]));
		Box from = { z[2], 0, z[0], z[1] };
		long black = 0, want = 0, q[4] = { 0, 0, 0, 0 };
		Scaler s;

		for (y = 0; y < z[1]; y++)
			for (x = 0; x < z[0]; x++)
				if (rand() % 100 < z[5]) {
					src[y * (long)srb + x / 8] |= 0x80 >> (x & 7);
					want += x >= z[2];
				}
		Scale_Begin(&s, work, &from, srb, z[3], z[4], drb);
		while (!Scale_Rows(&s, src, dst, n))
			n = n % 5 + 1;
		for (y = 0; y < z[4]; y++)
			for (x = 0; x < drb * 8; x++)
				if (dst[y * (long)drb + x / 8] & (0x80 >> (x & 7))) {
					assert(x < z[3]);
					black++;
					q[(y * 2 / z[4]) * 2 + x * 2 / z[3]]++;
				}
		{
			double got = 100.0 * black / ((double)z[3] * z[4]), was = 100.0 * want / ((double)(z[0] - z[2]) * z[1]);

			assert(got - was < 2.5 && was - got < 2.5);
			if (z[5] == 0 || z[5] == 100)
				assert(got == z[5]);
			if (z[3] > 200 && z[4] > 100)
				for (x = 0; x < 4; x++)
					assert(q[x] * 400.0 / ((double)z[3] * z[4]) - was < 6 && was - q[x] * 400.0 / ((double)z[3] * z[4]) < 6);
		}
		free(src); free(dst); free(work);
	}
	/* Doubling is exact. */
	{
		unsigned char src[2 * 16], dst[4 * 32] = { 0 };
		long work[SCALER_BYTES(32) / sizeof(long) + 1];
		Box from = { 0, 0, 16, 16 };
		Scaler s;
		short x, y;

		for (x = 0; x < 32; x++)
			src[x] = rand();
		Scale_Begin(&s, work, &from, 2, 32, 32, 4);
		assert(Scale_Rows(&s, src, dst, 32));
		for (y = 0; y < 32; y++)
			for (x = 0; x < 32; x++)
				assert(!(dst[y * 4 + x / 8] & (0x80 >> (x & 7))) == !(src[(y / 2) * 2 + x / 16] & (0x80 >> ((x / 2) & 7))));
	}
	puts("scaling ok");
}

/* Exactly-sized heap copies, so that the sanitizer sees any overrun. */
static void Damage(const unsigned char *good, long len)
{
	static unsigned char page[PAINT_BYTES];
	ImageInfo info;
	int i, found = 0;

	for (i = 0; i < 3000; i++) {
		long n = rand() % 3 ? len : rand() % (len + 1), k;
		unsigned char *p = malloc(n ? n : 1);

		memcpy(p, good, n);
		for (k = rand() % 6; k > 0 && n; k--)
			p[rand() % (rand() % 2 ? n : (n < 700 ? n : 700))] = rand();
		if (Image_Identify(p, n, &info)) {
			found++;
			assert(info.offset >= 0 && info.length > 0 && info.offset + info.length <= n);
			if (info.kind == IMG_PAINT)
				assert(Paint_Decode(p + info.offset + 512, info.length - 512, page));
		}
		free(p);
	}
	printf("damage ok (%d of 3000 still usable)\n", found);
}

int main(int argc, char **argv)
{
	int i;

	srand(1);
	Fx_Init(Rnd);
	if (argc < 2) {
		Effects(512, 342);
		Effects(640, 480);
		Effects(544, 100);
		Settings();
		Fits();
	Views();
	Scaling();
	}
	for (i = 1; i < argc; i++) {
		static unsigned char page[PAINT_BYTES];
		static const char *const kinds[] = { "none", "paint", "pict" };
		int damage = !strcmp(argv[i], "--damage") && i + 1 < argc;
		FILE *f = fopen(argv[damage ? ++i : i], "rb");
		unsigned char *d;
		long len;
		ImageInfo info;

		assert(f);
		fseek(f, 0, SEEK_END);
		len = ftell(f);
		rewind(f);
		d = malloc(len ? len : 1);
		assert(fread(d, 1, len, f) == (size_t)len);
		fclose(f);
		if (damage) {
			Damage(d, len);
			free(d);
			continue;
		}
		Image_Identify(d, len, &info);
		printf("%s", kinds[info.kind]);
		if (info.kind == IMG_PICT)
			printf(" %d %d %ld %ld", info.right - info.left, info.bottom - info.top, info.offset, info.length);
		if (info.kind == IMG_PAINT) {
			unsigned long sum = 0;
			short t = 0, l = 0, b = 0, r = 0;
			long k;

			assert(Paint_Decode(d + info.offset + 512, info.length - 512, page));
			for (k = 0; k < PAINT_BYTES; k++)
				sum = (sum * 31 + page[k]) & 0xFFFFFFFFUL;
			Paint_Ink(page, &t, &l, &b, &r);
			printf(" %lu %d %d %d %d", sum, t, l, b, r);
		}
		puts("");
		free(d);
	}
	return 0;
}
