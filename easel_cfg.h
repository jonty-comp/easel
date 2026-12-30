/*
 * easel.cfg: "name=value" lines, any line ending. A # at the start of a line or after a space
 * begins a comment. Anything missing or unintelligible keeps its default. Plain C, checked
 * natively by test/.
 */
#ifndef EASEL_CFG_H
#define EASEL_CFG_H

#include <string.h>
#include "easel_fx.h"

#define CFG_MIXED (-1)
#define CFG_TEXT  64

/* What to do with a picture that isn't the size of the screen. */
enum { SIZE_SCROLL = 0, SIZE_CENTER, SIZE_FIT, SIZE_STRETCH, SIZE_KINDS };

typedef struct {
	short hold;             /* seconds each picture stays up */
	short fade;             /* seconds a transition lasts */
	short effect;           /* FX_..., or CFG_MIXED for a different one each time */
	short shuffle;          /* 0: in name order */
	short size;             /* SIZE_... */
	unsigned long ip;       /* the FTP server to sync with at startup, or 0 */
	unsigned short port;
	char user[CFG_TEXT], password[CFG_TEXT], folder[CFG_TEXT];
} Config;

static const char *const cfg_effects[FX_KINDS] = {
	"cut", "dither", "noise", "down", "right", "blinds", "iris"
};

static const char *const cfg_sizes[SIZE_KINDS] = { "scroll", "center", "fit", "stretch" };

static void Cfg_Default(Config *c)
{
	memset(c, 0, sizeof *c);
	c->hold = 30;
	c->fade = 2;
	c->effect = CFG_MIXED;
	c->shuffle = 1;
	c->port = 21;
	strcpy(c->user, "anonymous");
	strcpy(c->password, "easel@");
}

static int Cfg_Number(const char *s, short lo, short hi, short *out)
{
	long v = 0;

	if (!*s)
		return 0;
	for (; *s; s++) {
		if (*s < '0' || *s > '9' || v > 9999)
			return 0;
		v = v * 10 + (*s - '0');
	}
	if (v < lo || v > hi)
		return 0;
	*out = (short)v;
	return 1;
}

/* a.b.c.d or a.b.c.d:port. Names would need a DNS lookup, which this doesn't do. */
static void Cfg_Address(Config *c, const char *s)
{
	unsigned long ip = 0, v, port = 21;
	short i;

	c->ip = 0;
	for (i = 0; i < 4; i++) {
		if (*s < '0' || *s > '9')
			return;
		for (v = 0; *s >= '0' && *s <= '9' && v < 1000; s++)
			v = v * 10 + (*s - '0');
		if (v > 255 || (i < 3 && *s++ != '.'))
			return;
		ip = (ip << 8) | v;
	}
	if (*s == ':') {
		for (port = 0, s++; *s >= '0' && *s <= '9' && port < 100000; s++)
			port = port * 10 + (*s - '0');
		if (port < 1 || port > 65535)
			return;
	}
	if (*s)
		return;
	c->ip = ip;
	c->port = (unsigned short)port;
}

static void Cfg_Set(Config *c, const char *name, const char *value)
{
	char word[CFG_TEXT];
	short i;

	for (i = 0; value[i]; i++)
		word[i] = value[i] >= 'A' && value[i] <= 'Z' ? value[i] + 32 : value[i];
	word[i] = 0;

	if (!strcmp(name, "hold"))
		Cfg_Number(word, 1, 3600, &c->hold);
	else if (!strcmp(name, "fade"))
		Cfg_Number(word, 0, 60, &c->fade);
	else if (!strcmp(name, "order")) {
		if (!strcmp(word, "name"))
			c->shuffle = 0;
		else if (!strcmp(word, "shuffle"))
			c->shuffle = 1;
	} else if (!strcmp(name, "effect")) {
		if (!strcmp(word, "mixed"))
			c->effect = CFG_MIXED;
		for (i = 0; i < FX_KINDS; i++)
			if (!strcmp(word, cfg_effects[i]))
				c->effect = i;
	} else if (!strcmp(name, "size")) {
		if (!strcmp(word, "centre"))
			c->size = SIZE_CENTER;
		for (i = 0; i < SIZE_KINDS; i++)
			if (!strcmp(word, cfg_sizes[i]))
				c->size = i;
	} else if (!strcmp(name, "server"))
		Cfg_Address(c, word);
	else if (!strcmp(name, "user"))
		strcpy(c->user, value);
	else if (!strcmp(name, "password"))
		strcpy(c->password, value);
	else if (!strcmp(name, "folder"))
		strcpy(c->folder, value);
}

/* Copy [s, e) without the spaces around it. Returns 0 if it doesn't fit. */
static int Cfg_Trim(const char *s, const char *e, char *out, short cap)
{
	while (s < e && (*s == ' ' || *s == '\t'))
		s++;
	while (e > s && (e[-1] == ' ' || e[-1] == '\t'))
		e--;
	if (e - s >= cap)
		return 0;
	memcpy(out, s, e - s);
	out[e - s] = 0;
	return 1;
}

static void Cfg_Parse(Config *c, const char *text, long len)
{
	const char *p = text, *end = text + len;

	while (p < end) {
		const char *line = p, *stop, *eq = NULL;
		char name[16], value[CFG_TEXT];
		short i;

		while (p < end && *p != '\r' && *p != '\n')
			p++;
		for (stop = line; stop < p; stop++) {
			if (*stop == '#' && (stop == line || stop[-1] == ' ' || stop[-1] == '\t'))
				break;
			if (*stop == '=' && !eq)
				eq = stop;
		}
		if (eq && Cfg_Trim(line, eq, name, sizeof name) && Cfg_Trim(eq + 1, stop, value, sizeof value)) {
			for (i = 0; name[i]; i++)
				if (name[i] >= 'A' && name[i] <= 'Z')
					name[i] += 32;
			Cfg_Set(c, name, value);
		}
		p++;
	}
}

#endif
