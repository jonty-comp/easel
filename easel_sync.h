/*
 * Make the Images folder match a folder on an FTP server. Plain C and driven by polling, so
 * the slideshow carries on meanwhile and test/ can run the whole thing natively:
 *
 *     Sync_Start(&config)   begin
 *     Sync_Poll()           call from the event loop; true if there may be more to do at once
 *     Sync_Busy()           still going?       sync_text, Sync_Done()/Sync_Total()  for the bar
 *     Sync_Stop()           abandon it (must be called before the program exits)
 *
 * The including file supplies the network beforehand (easel_tcp.h on the Mac, test/posix.h
 * natively): the type Tcp, and Tcp_Startup, _Connect, _Send, _Recv, _Close, _Poll and _Drop;
 * and SyncTicks(), in 60ths of a second. It supplies the folder, the Store_ functions declared
 * below, before or after (easel_store.h or test/sync_test.c).
 *
 * One conversation: log in, TYPE I, CWD, LIST, then RETR for each file that is new or differs
 * in size or date, all in passive mode. Names no longer on the server are deleted last, and
 * only if the listing arrived whole, every line of it made sense, and it had a file in it: a
 * fault at the other end must never empty the folder.
 */
#ifndef EASEL_SYNC_H
#define EASEL_SYNC_H

#include <string.h>
#include "easel_cfg.h"

#define SYNC_MAX_FILES 1000
#define SYNC_POOL      32000L           /* for the server's names */
#define SYNC_MAX_SIZE  (2048L * 1024)   /* nothing bigger could be shown anyway */
#define SYNC_CHUNK     4096
#ifndef SYNC_SECOND
#define SYNC_SECOND    60L              /* ticks; shorter in the tests */
#endif
#define SYNC_QUIET     (30 * SYNC_SECOND)       /* give up after hearing nothing for this long */
#define SYNC_RETRY     (10 * SYNC_SECOND)
#define SYNC_TRIES     4                /* at power-on the network may not be ready yet */

/* A date as LIST gives it: either the time or the year is missing. */
typedef struct {
	short month, day;
	short minutes;                      /* since midnight, or -1 */
	short year;                         /* or 0 */
} Stamp;

/* The folder. Names are Pascal strings. */
static Boolean Store_Begin(void);           /* find it, or make it */
static void    Store_End(void);
static Boolean Store_Find(const unsigned char *name, long *size, Stamp *stamp);
static Boolean Store_Create(long size);     /* start a download, under a temporary name */
static Boolean Store_Write(const char *p, long n);
static Boolean Store_Commit(const unsigned char *name, const Stamp *stamp);  /* and finish it */
static void    Store_Abandon(void);
static Boolean Store_Next(short *at, unsigned char *name);   /* the file at *at or after, from 1 */
static Boolean Store_IsPicture(const unsigned char *name);   /* ours to delete? */
static Boolean Store_Delete(const unsigned char *name);

typedef struct {
	const char *name;                   /* the server's own bytes, for RETR */
	long size;
	Stamp stamp;
	unsigned char local[32];            /* Pascal string */
} SyncFile;

enum { SO_NONE = 0, SO_WAIT, SO_CTL_OPEN, SO_CTL_SEND, SO_CTL_RECV, SO_DATA_OPEN, SO_DATA_RECV, SO_DATA_CLOSE };
enum { SS_GREET = 0, SS_USER, SS_PASS, SS_TYPE, SS_CWD, SS_PASV, SS_PRELIM, SS_FINAL, SS_QUIT };

static char sync_text[80];
static short sync_added, sync_removed, sync_failed;     /* files, over the whole sync */

static const Config *sy_cfg;
static Tcp sy_ctl, sy_data;
static short sy_op, sy_step, sy_try;
static Boolean sy_ok;                   /* how it ended */
static unsigned long sy_heard;          /* when something last happened */

static char *sy_mem, *sy_pool, *sy_chunk;
static SyncFile *sy_files;
static short sy_count, sy_at;           /* sy_at: the file in hand, or -1 for the listing */
static long sy_poolUsed;
static Boolean sy_listBad;              /* something in the listing was not understood */
static Boolean sy_storing, sy_finalSeen;
static long sy_got, sy_done, sy_total;
static short sy_wanted, sy_nth;

static char sy_cmd[600], sy_in[256], sy_line[400];
static short sy_inLen, sy_inPos, sy_lineLen, sy_multi;

static Boolean Sync_Busy(void)  { return sy_op != SO_NONE; }
static Boolean Sync_Ok(void)    { return sy_ok; }
static long    Sync_Done(void)  { return sy_done; }
static long    Sync_Total(void) { return sy_total; }

/* ---- text --------------------------------------------------------------- */

static void Sy_Say(const char *a, const char *b, long n, const char *c)
{
	char num[14], *p = sync_text, *end = sync_text + sizeof sync_text - 1;
	const char *parts[4];
	short i = sizeof num - 1;

	num[i] = 0;
	if (n >= 0)
		do
			num[--i] = '0' + n % 10;
		while ((n /= 10) > 0);
	parts[0] = a; parts[1] = b; parts[2] = num + i; parts[3] = c;
	for (i = 0; i < 4; i++) {
		const char *s = parts[i];

		while (s && *s && p < end)
			*p++ = *s++;
	}
	*p = 0;
}

/* ---- the listing -------------------------------------------------------- */

static short Sy_Lower(unsigned char c)
{
	return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

/* HFS names ignore case. */
static Boolean Sy_SameName(const unsigned char *a, const unsigned char *b)
{
	short i;

	if (a[0] != b[0])
		return false;
	for (i = a[0]; i > 0; i--)
		if (Sy_Lower(a[i]) != Sy_Lower(b[i]))
			return false;
	return true;
}

static SyncFile *Sy_Listed(const unsigned char *local)
{
	short i;

	for (i = 0; i < sy_count; i++)
		if (Sy_SameName(sy_files[i].local, local))
			return &sy_files[i];
	return NULL;
}

/* A name HFS will take. One that has to be altered gets a tag worked out from the original, so
   that it comes out the same every time and two long names can't collide. */
static void Sy_LocalName(const char *name, Boolean tag, unsigned char *out)
{
	static const char hex[] = "0123456789abcdef";
	unsigned short hash = 0;
	short n = 0;
	const char *p;

	for (p = name; *p; p++) {
		unsigned char c = *p;

		hash = hash * 31 + c;
		if (c < 32 || c > 126 || c == ':') {
			c = '-';
			tag = true;
		}
		if (n < 31)
			out[++n] = c;
		else
			tag = true;
	}
	if (tag) {
		if (n > 26)
			n = 26;
		out[++n] = '~';
		out[++n] = hex[hash >> 12];
		out[++n] = hex[(hash >> 8) & 15];
		out[++n] = hex[(hash >> 4) & 15];
		out[++n] = hex[hash & 15];
	}
	out[0] = n;
}

/* Read a number that is all of a word; -1 if it isn't one. */
static long Sy_Number(const char *s, short len)
{
	long v = 0;

	if (len < 1 || len > 9)
		return -1;
	while (len-- > 0) {
		if (*s < '0' || *s > '9')
			return -1;
		v = v * 10 + (*s++ - '0');
	}
	return v;
}

/*
 * -rw-r--r--    1 ftp      ftp         18749 Dec 30 13:08 The Great Wave
 * Owners and groups vary, so work from the month: the size is before it, then come the day,
 * the time or the year, one space, and the name, which can have spaces of its own.
 */
static Boolean Sy_ParseLine(const char *s, SyncFile *f)
{
	static const char months[] = "janfebmaraprmayjunjulaugsepoctnovdec";
	long prev = -1;
	short word = 0;

	while (*s) {
		const char *w;
		short len, m;

		while (*s == ' ')
			s++;
		w = s;
		while (*s && *s != ' ')
			s++;
		len = s - w;
		if (++word > 3 && len == 3 && prev >= 0)
			for (m = 0; m < 12; m++)
				if (Sy_Lower(w[0]) == months[m * 3] && Sy_Lower(w[1]) == months[m * 3 + 1] &&
				    Sy_Lower(w[2]) == months[m * 3 + 2]) {
					long day, a, b;

					f->size = prev;
					f->stamp.month = m + 1;
					while (*s == ' ')
						s++;
					for (w = s; *s && *s != ' '; s++)
						;
					day = Sy_Number(w, s - w);
					while (*s == ' ')
						s++;
					for (w = s; *s && *s != ' '; s++)
						;
					if (day < 1 || day > 31 || s[0] != ' ' || !s[1])
						return false;
					f->stamp.day = day;
					f->stamp.minutes = -1;
					f->stamp.year = 0;
					len = s - w;
					if ((len == 5 && w[2] == ':') || (len == 4 && w[1] == ':')) {
						a = Sy_Number(w, len - 3);
						b = Sy_Number(w + len - 2, 2);
						if (a < 0 || a > 23 || b < 0 || b > 59)
							return false;
						f->stamp.minutes = a * 60 + b;
					} else {
						a = Sy_Number(w, len);
						if (len != 4 || a < 1904)
							return false;
						f->stamp.year = a;
					}
					f->name = s + 1;
					return true;
				}
		prev = Sy_Number(w, len);
	}
	return false;
}

static void Sy_ListLine(void)
{
	SyncFile f;
	long len;

	while (sy_lineLen > 0 && sy_line[sy_lineLen - 1] == '\r')
		sy_lineLen--;
	sy_line[sy_lineLen] = 0;
	if (sy_lineLen == 0 || strncmp(sy_line, "total ", 6) == 0)
		return;
	/* Folders, links and so on are fine, but not for us. */
	if (sy_line[0] != '-' && sy_lineLen > 10 && strchr("dlbcps", sy_line[0]) && strchr("r-", sy_line[1]))
		return;
	if (sy_line[0] != '-' || !Sy_ParseLine(sy_line, &f)) {
		sy_listBad = true;
		return;
	}
	if (f.name[0] == '.')               /* hidden, or an upload that hasn't finished */
		return;
	len = strlen(f.name) + 1;
	if (sy_count >= SYNC_MAX_FILES || sy_poolUsed + len > SYNC_POOL) {
		sy_listBad = true;
		return;
	}
	memcpy(sy_pool + sy_poolUsed, f.name, len);
	f.name = sy_pool + sy_poolUsed;
	Sy_LocalName(f.name, false, f.local);
	if (Sy_Listed(f.local)) {
		Sy_LocalName(f.name, true, f.local);
		if (Sy_Listed(f.local)) {
			sy_listBad = true;
			return;
		}
	}
	sy_poolUsed += len;
	sy_files[sy_count++] = f;
}

static void Sy_ListBytes(const char *p, long n)
{
	while (n-- > 0) {
		char c = *p++;

		if (c == '\n') {
			Sy_ListLine();
			sy_lineLen = 0;
		} else if (sy_lineLen < (short)sizeof sy_line - 1)
			sy_line[sy_lineLen++] = c;
		else
			sy_listBad = true;
	}
}

static Boolean Sy_Want(const SyncFile *f)
{
	Stamp have;
	long size;

	if (f->size <= 0 || f->size > SYNC_MAX_SIZE)
		return false;
	if (!Store_Find(f->local, &size, &have))
		return true;
	return size != f->size || have.month != f->stamp.month || have.day != f->stamp.day ||
	       (f->stamp.minutes >= 0 && have.minutes >= 0 && have.minutes != f->stamp.minutes);
}

/* ---- ending ------------------------------------------------------------- */

static void Sy_Disconnect(void)
{
	Tcp_Drop(&sy_data);
	Tcp_Drop(&sy_ctl);
	if (sy_storing)
		Store_Abandon();
	sy_storing = false;
}

static void Sy_End(Boolean ok)
{
	Sy_Disconnect();
	if (sy_mem) {
		DisposePtr(sy_mem);
		sy_mem = NULL;
	}
	Store_End();
	sy_op = SO_NONE;
	sy_ok = ok;
}

static void Sync_Stop(void)
{
	if (sy_op != SO_NONE)
		Sy_End(false);
}

/* Something that trying again won't cure. */
static void Sy_Fail(const char *what, const char *detail, long number)
{
	Sy_Say(what, detail, number, NULL);
	Sy_End(false);
}

/* Something that it might. What has arrived so far is kept, and won't be fetched again. */
static void Sy_Lost(const char *what, long err)
{
	Boolean minus = err < 0;

	Sy_Disconnect();
	if (err == 0)
		err = -1;                   /* no number to give */
	else if (minus)
		err = -err;
	if (sy_try >= SYNC_TRIES) {
		Sy_Fail(what, minus ? " -" : err < 0 ? NULL : " ", err);
		return;
	}
	Sy_Say(what, minus ? " -" : err < 0 ? NULL : " ", err, ": will try again");
	sy_op = SO_WAIT;
	sy_heard = SyncTicks();
}

/* ---- the conversation --------------------------------------------------- */

static void Sy_Connect(void)
{
	long err;

	sy_try++;
	sy_count = 0;
	sy_poolUsed = 0;
	sy_listBad = false;
	sy_at = -1;
	sy_inLen = sy_inPos = sy_lineLen = sy_multi = 0;
	sy_done = sy_total = 0;
	sy_heard = SyncTicks();
	if (sy_try > 1)
		Sy_Say("Connecting to the picture server, try ", NULL, sy_try, "...");
	else
		Sy_Say("Connecting to the picture server...", NULL, -1, NULL);
	if ((err = Tcp_Startup()) != 0) {
		Sy_Fail("No sync: can't open MacTCP, error ", err < 0 ? "-" : "", err < 0 ? -err : err);
		return;
	}
	sy_step = SS_GREET;
	sy_op = SO_CTL_OPEN;
	if ((err = Tcp_Connect(&sy_ctl, sy_cfg->ip, sy_cfg->port)) != 0)
		Sy_Lost("Can't connect to the picture server, error", err);
}

static Boolean Sync_Start(const Config *cfg)
{
	if (sy_op != SO_NONE || !cfg->ip)
		return false;
	sync_added = sync_removed = sync_failed = 0;
	sy_cfg = cfg;
	sy_try = 0;
	sy_ok = false;
	sy_mem = NewPtr(SYNC_MAX_FILES * (long)sizeof(SyncFile) + SYNC_POOL + SYNC_CHUNK);
	if (sy_mem == NULL) {
		Sy_Say("No sync: not enough memory", NULL, -1, NULL);
		return false;
	}
	sy_files = (SyncFile *)sy_mem;
	sy_pool = sy_mem + SYNC_MAX_FILES * (long)sizeof(SyncFile);
	sy_chunk = sy_pool + SYNC_POOL;
	Sy_Connect();
	return true;
}

static void Sy_Command(short step, const char *verb, const char *arg)
{
	long n = strlen(verb), a = arg ? strlen(arg) : 0, err;

	memcpy(sy_cmd, verb, n);
	if (arg) {
		if (n + a + 3 > (long)sizeof sy_cmd) {
			Sy_Fail("A name is too long", NULL, -1);
			return;
		}
		sy_cmd[n++] = ' ';
		memcpy(sy_cmd + n, arg, a);
		n += a;
	}
	sy_cmd[n++] = '\r';
	sy_cmd[n++] = '\n';
	sy_step = step;
	sy_op = SO_CTL_SEND;
	if ((err = Tcp_Send(&sy_ctl, sy_cmd, n)) != 0)
		Sy_Lost("Lost the picture server, error", err);
}

/* Take a whole reply, "250 text" or "211-text ... 211 text", from what has been received, and
   return its code; 0 if it isn't all here yet. sy_line has its last line. */
static short Sy_TakeReply(void)
{
	while (sy_inPos < sy_inLen) {
		char c = sy_in[sy_inPos++];
		long code;
		short len;

		if (c != '\n') {
			if (sy_lineLen < (short)sizeof sy_line - 1)
				sy_line[sy_lineLen++] = c;
			continue;
		}
		sy_line[sy_lineLen] = 0;
		len = sy_lineLen;
		sy_lineLen = 0;
		code = len >= 3 ? Sy_Number(sy_line, 3) : -1;
		if (code < 100)
			continue;
		if (len > 3 && sy_line[3] == '-') {
			if (!sy_multi)
				sy_multi = code;
		} else if (!sy_multi || code == sy_multi) {
			sy_multi = 0;
			return code;
		}
	}
	return 0;
}

static void Sy_StartRecv(void)
{
	long err;

	sy_op = SO_DATA_RECV;
	if ((err = Tcp_Recv(&sy_data, sy_chunk, SYNC_CHUNK)) != 0)
		Sy_Lost("Lost the picture server, error", err);
}

static void Sy_NextFile(void)
{
	while (++sy_at < sy_count)
		if (Sy_Want(&sy_files[sy_at])) {
			char name[32];
			unsigned char *local = sy_files[sy_at].local;

			memcpy(name, local + 1, local[0]);
			name[local[0]] = 0;
			Sy_Say("Fetching ", NULL, ++sy_nth, " of ");
			{
				/* "Fetching 3 of 7: The Great Wave" */
				char head[40];

				strcpy(head, sync_text);
				Sy_Say(head, NULL, sy_wanted, ": ");
				strncat(sync_text, name, sizeof sync_text - 1 - strlen(sync_text));
			}
			sy_got = 0;
			Sy_Command(SS_PASV, "PASV", NULL);
			return;
		}

	/* Everything is here. Now, and only now, remove what the server no longer has. */
	if (!sy_listBad && sy_count > 0) {
		unsigned char name[32];
		short i = 1;

		while (Store_Next(&i, name))
			if (!Sy_Listed(name) && Store_IsPicture(name) && Store_Delete(name))
				sync_removed++;         /* the one after now has this number */
			else
				i++;
	}
	Sy_Command(SS_QUIT, "QUIT", NULL);
}

static void Sy_Plan(void)
{
	short i;

	if (sy_count == 0) {                /* don't even make the folder */
		Sy_NextFile();
		return;
	}
	if (!Store_Begin()) {
		Sy_Fail("No sync: can't make the Images folder", NULL, -1);
		return;
	}
	sy_wanted = sy_nth = 0;
	for (i = 0; i < sy_count; i++)
		if (Sy_Want(&sy_files[i])) {
			sy_wanted++;
			sy_total += sy_files[i].size;
		}
	Sy_NextFile();
}

/* The listing or a file has ended, as far as the server is concerned well or badly. */
static void Sy_TransferOver(Boolean good)
{
	SyncFile *f;

	if (sy_at < 0) {
		if (good)
			Sy_Plan();
		else
			Sy_Lost("The picture server's listing broke off", 0);
		return;
	}
	f = &sy_files[sy_at];
	if (sy_storing) {
		sy_storing = false;
		if (good && sy_got == f->size && Store_Commit(f->local, &f->stamp))
			sync_added++;
		else {
			Store_Abandon();
			sync_failed++;
		}
	} else
		sync_failed++;
	if (sy_got < f->size)               /* so the bar stays right whatever happened */
		sy_done += f->size - sy_got;
	Sy_NextFile();
}

static void Sy_Finish(void)
{
	char head[60];

	if (sy_count == 0 && !sy_listBad)
		Sy_Say("The picture server's folder is empty: nothing changed", NULL, -1, NULL);
	else if (sync_added + sync_removed + sync_failed == 0)
		Sy_Say("Pictures are up to date", sy_listBad ? " (listing not fully understood)" : NULL, -1, NULL);
	else {
		Sy_Say("Pictures: ", NULL, sync_added, " fetched, ");
		strcpy(head, sync_text);
		Sy_Say(head, NULL, sync_removed, " removed");
		if (sync_failed) {
			strcpy(head, sync_text);
			Sy_Say(head, ", ", sync_failed, " failed");
		}
	}
	Sy_End(sync_failed == 0 && !sy_listBad);
}

static void Sy_Reply(short code)
{
	short kind = code / 100;
	long err;

	switch (sy_step) {
	case SS_GREET:
		if (kind == 2)
			Sy_Command(SS_USER, "USER", sy_cfg->user);
		else if (kind != 1)
			Sy_Lost("The picture server is busy:", code);
		break;
	case SS_USER:
		if (kind == 3)
			Sy_Command(SS_PASS, "PASS", sy_cfg->password);
		else if (kind == 2)
			Sy_Command(SS_TYPE, "TYPE I", NULL);
		else
			Sy_Fail("The picture server refused the login: ", NULL, code);
		break;
	case SS_PASS:
		if (kind == 2)
			Sy_Command(SS_TYPE, "TYPE I", NULL);
		else
			Sy_Fail("The picture server refused the login: ", NULL, code);
		break;
	case SS_TYPE:
		if (kind != 2)
			Sy_Fail("The picture server won't send binary files: ", NULL, code);
		else if (sy_cfg->folder[0])
			Sy_Command(SS_CWD, "CWD", sy_cfg->folder);
		else
			Sy_Command(SS_PASV, "PASV", NULL);
		break;
	case SS_CWD:
		if (kind == 2)
			Sy_Command(SS_PASV, "PASV", NULL);
		else
			Sy_Fail("No folder on the picture server called ", sy_cfg->folder, -1);
		break;
	case SS_PASV: {
		/* 227 Entering Passive Mode (192,168,0,11,117,48). Only the port is used: a server
		   in a container is apt to give an address that can't be reached from outside. */
		long n[6];
		short i = 0;
		const char *p = sy_line + 4;

		while (*p && (*p < '0' || *p > '9'))
			p++;
		while (code == 227 && i < 6) {
			const char *w = p;

			while (*p >= '0' && *p <= '9')
				p++;
			n[i] = Sy_Number(w, p - w);
			if (n[i] < 0 || n[i] > 255 || (i < 5 && *p++ != ','))
				break;
			i++;
		}
		if (i < 6) {
			Sy_Fail("The picture server has no passive mode: ", NULL, code);
			break;
		}
		sy_op = SO_DATA_OPEN;
		if ((err = Tcp_Connect(&sy_data, sy_cfg->ip, n[4] * 256 + n[5])) != 0)
			Sy_Lost("Can't open a data connection, error", err);
		break;
	}
	case SS_PRELIM:
		sy_finalSeen = kind == 2;
		if (kind == 1 || kind == 2) {
			if (sy_at >= 0) {
				if (!Store_Create(sy_files[sy_at].size)) {
					Sy_Fail("Stopped: the disk is full or locked", NULL, -1);
					break;
				}
				sy_storing = true;
			}
			Sy_StartRecv();
		} else {
			Tcp_Drop(&sy_data);
			Sy_TransferOver(false);
		}
		break;
	case SS_FINAL:
		Sy_TransferOver(kind == 2);
		break;
	case SS_QUIT:
		Sy_Finish();
		break;
	}
}

static void Sy_AwaitReply(void)
{
	short code = Sy_TakeReply();
	long err;

	if (code) {
		Sy_Reply(code);
		return;
	}
	sy_op = SO_CTL_RECV;
	if ((err = Tcp_Recv(&sy_ctl, sy_in, sizeof sy_in)) != 0)
		Sy_Lost("Lost the picture server, error", err);
}

/* Do whatever can be done without waiting. Returns true if it did something, in which case it
   may be worth calling again straight away. */
static Boolean Sync_Poll(void)
{
	Tcp *t = sy_op >= SO_DATA_OPEN ? &sy_data : &sy_ctl;
	long quiet;
	short r;

	if (sy_op == SO_NONE)
		return false;
	quiet = SyncTicks() - sy_heard;
	if (sy_op == SO_WAIT) {
		if (quiet < SYNC_RETRY)
			return false;
		Sy_Connect();
		return true;
	}

	r = Tcp_Poll(t);
	if (r == TCP_BUSY) {
		if (sy_op == SO_DATA_CLOSE && quiet > 3 * SYNC_SECOND)
			;                           /* we have the data: never mind the goodbyes */
		else if (sy_step == SS_QUIT && quiet > 2 * SYNC_SECOND) {
			Sy_Finish();
			return true;
		} else {
			if (quiet > SYNC_QUIET)
				Sy_Lost("The picture server stopped answering", 0);
			return false;
		}
	} else if (r != TCP_OK || t->got > 0 || (sy_op != SO_CTL_RECV && sy_op != SO_DATA_RECV))
		sy_heard = SyncTicks();         /* a receive that timed out empty-handed isn't news */

	if (sy_step == SS_QUIT && r != TCP_OK) {
		Sy_Finish();
		return true;
	}
	switch (sy_op) {
	case SO_CTL_OPEN:
		if (r != TCP_OK)
			Sy_Lost("Can't connect to the picture server, error", t->err);
		else
			Sy_AwaitReply();
		break;
	case SO_CTL_SEND:
		if (r != TCP_OK)
			Sy_Lost("Lost the picture server, error", t->err);
		else
			Sy_AwaitReply();
		break;
	case SO_CTL_RECV:
		if (r != TCP_OK) {
			Sy_Lost("Lost the picture server, error", t->err);
			break;
		}
		sy_inPos = 0;
		sy_inLen = t->got;
		Sy_AwaitReply();
		break;
	case SO_DATA_OPEN:
		if (r != TCP_OK)
			Sy_Lost("Can't open a data connection, error", t->err);
		else if (sy_at < 0)
			Sy_Command(SS_PRELIM, "LIST", NULL);
		else
			Sy_Command(SS_PRELIM, "RETR", sy_files[sy_at].name);
		break;
	case SO_DATA_RECV:
		if (r == TCP_ERROR) {
			Sy_Lost("Lost the picture server, error", t->err);
			break;
		}
		if (r == TCP_CLOSED) {
			sy_op = SO_DATA_CLOSE;
			if (Tcp_Close(&sy_data) != 0)
				sy_heard -= 4 * SYNC_SECOND;    /* already gone: don't wait for it */
			break;
		}
		if (t->got > 0) {
			if (sy_at < 0)
				Sy_ListBytes(sy_chunk, t->got);
			else {
				long room = sy_files[sy_at].size - sy_got, n = t->got < room ? t->got : room;

				if (n > 0 && !Store_Write(sy_chunk, n)) {
					Sy_Fail("Stopped: the disk is full or locked", NULL, -1);
					break;
				}
				sy_done += n;
				sy_got += t->got;           /* so that a file which has grown doesn't match */
				if (sy_got > sy_files[sy_at].size + 65536L) {
					Sy_Lost("The picture server sent too much", 0);
					break;
				}
			}
		}
		Sy_StartRecv();
		break;
	case SO_DATA_CLOSE:
		Tcp_Drop(&sy_data);
		if (sy_at < 0 && sy_lineLen > 0)    /* it stopped in the middle of a line */
			sy_listBad = true;
		sy_lineLen = 0;                     /* sy_line is about to be used for the reply */
		if (sy_finalSeen)
			Sy_TransferOver(true);
		else {
			sy_step = SS_FINAL;
			Sy_AwaitReply();
		}
		break;
	}
	return true;
}

#endif
