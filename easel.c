/*
 * Easel: a full-screen slideshow of 1-bit pictures, for a compact Mac on a shelf.
 *
 * Shows every MacPaint and PICT file in the folder "Images" beside the application (or, if
 * there isn't one, beside the application itself). The folder is read again each time round,
 * so pictures can be added or removed while it runs. Settings are in "easel.cfg".
 *
 *     Space, Return, right arrow   next picture         P                     pause
 *     left arrow                   previous picture     click, Esc, Q, Cmd-.  quit
 *     S                            sync now
 *
 * If easel.cfg names an FTP server, the Images folder is made to match a folder there each
 * time Easel starts. The show goes on meanwhile, above a thin status bar.
 *
 * Pictures bigger than the screen are panned over, top to bottom, while they are up.
 * System 6 (with or without MultiFinder) and System 7, 68000 and up. Decoding, transitions,
 * settings and the sync are in easel_image.h / easel_fx.h / easel_cfg.h / easel_sync.h,
 * checked natively; this file is the Toolbox, with MacTCP and the File Manager in easel_tcp.h
 * and easel_store.h.
 */
#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Menus.h>
#include <Events.h>
#include <TextEdit.h>
#include <Dialogs.h>
#include <Memory.h>
#include <OSUtils.h>
#include <Files.h>
#include <Resources.h>
#include <ToolUtils.h>
#include <Gestalt.h>
#include <AppleEvents.h>
#include <LowMem.h>

#include "easel_sys.h"
#include "easel_image.h"
#include "easel_fx.h"
#include "easel_cfg.h"
#include "easel_view.h"
#include "easel_tcp.h"
#include "easel_sync.h"

#ifndef __MWERKS__
QDGlobals qd;
#endif

#define MAX_FILES   1000
#define MAX_PICT_W  2048        /* a PICT bigger than this is cropped about its centre */
#define MAX_PICT_H  2048
#define RESERVE     (48L * 1024)    /* left free for QuickDraw while it draws a PICT */
#define RETRY_TICKS (5L * 60)   /* how often to look again when there are no pictures */
#define CORNER      8           /* radius of the screen's rounded corners */
#define BAR_H       14          /* the status bar */
#define SUSPEND_RESUME 1        /* osEvt message: high byte, then bit 0 set for resume */

typedef struct {
	Handle bits;                /* NULL: nothing loaded */
	BitMap map;                 /* baseAddr is only valid while bits is locked */
	View view;
	Handle big;                 /* what it is being scaled from; NULL once that is done */
	Ptr work;
	Scaler scaler;
} Page;

enum { ST_EMPTY = 0, ST_HOLD, ST_FADE };

static WindowPtr win;
static Rect screen;             /* the main screen, from 0,0 */
static BitMap curMap, nextMap;  /* screen-sized: what is showing, and what is coming */
static FxSurface surface;
static Page shown, coming;
static Config cfg;

static short appVRef, imagesVRef;
static long appDir, imagesDir;
static Str31 *files;
static short fileCount, shownPos, comingPos;
static Str31 shownName;
static Boolean bundled;          /* the list is of the pictures inside Easel itself */
static Boolean anyLoaded = true;        /* something in the list turned out to be a picture */

static short state, lastEffect;
static unsigned long stateStart, pausedAt;
static short viewX, viewY;
static Boolean paused, suspended, quitting;

static short savedMBar;
static RgnHandle savedGray;
static Boolean covering;

static Boolean barShown, folderChanged, syncStarted;
static BitMap barMap;
static GrafPort barPort;
static char barText[sizeof sync_text];
static short barFill;
static unsigned long barUntil;  /* when to take it down, once the sync is over */
static short seenChanges;

/* ---- the screen --------------------------------------------------------- */

/* Fill part of the screen with black, whoever it belongs to. */
static void Blacken(RgnHandle rgn)
{
	GrafPtr port, wmgr;

	GetPort(&port);
	GetWMgrPort(&wmgr);
	SetPort(wmgr);
	SetClip(rgn);
	FillRgn(rgn, &qd.black);
	ClipRect(&qd.screenBits.bounds);
	SetPort(port);
}

/* The window gets the whole screen except for black rounded corners, like the desktop's. They
   are outside its visible region, so nothing that draws in it need know about them. */
static void CoverScreen(void)
{
	RgnHandle all, round;

	if (covering)
		return;
	covering = true;
	savedMBar = LMGetMBarHeight();
	LMSetMBarHeight(0);
	CopyRgn(LMGetGrayRgn(), savedGray);
	all = NewRgn();
	round = NewRgn();
	RectRgn(all, &qd.screenBits.bounds);
	OpenRgn();
	FrameRoundRect(&qd.screenBits.bounds, 2 * CORNER, 2 * CORNER);
	CloseRgn(round);
	DiffRgn(LMGetGrayRgn(), all, LMGetGrayRgn());   /* any other screens */
	UnionRgn(LMGetGrayRgn(), round, LMGetGrayRgn());
	ShowWindow(win);
	SelectWindow(win);
	CalcVis((WindowPeek)win);
	DiffRgn(all, round, all);
	Blacken(all);
	DisposeRgn(all);
	DisposeRgn(round);
	SetPort(win);
	HideCursor();
}

static void UncoverScreen(void)
{
	RgnHandle corners, bar;
	Rect r;

	if (!covering)
		return;
	covering = false;
	HideWindow(win);
	LMSetMBarHeight(savedMBar);

	/* What the desktop doesn't own, other than the menu bar, is black. */
	corners = NewRgn();
	bar = NewRgn();
	RectRgn(corners, &qd.screenBits.bounds);
	DiffRgn(corners, savedGray, corners);
	r = qd.screenBits.bounds;
	r.bottom = r.top + savedMBar;
	RectRgn(bar, &r);
	DiffRgn(corners, bar, corners);
	Blacken(corners);
	DisposeRgn(corners);
	DisposeRgn(bar);

	CopyRgn(savedGray, LMGetGrayRgn());
	DrawMenuBar();
	ShowCursor();
}

/* Copy to the window. QuickDraw is much slower where the visible region isn't a rectangle, so
   the few rows with corners in them go separately. from and to are the same size. */
static void ToWindow(BitMap *src, const Rect *from, const Rect *to)
{
	short edge[4], i;
	Rect a, b;

	edge[0] = to->top;
	edge[1] = CORNER;
	edge[2] = screen.bottom - CORNER;
	edge[3] = to->bottom;
	for (i = 0; i < 3; i++) {
		b = *to;
		if (b.top < edge[i])
			b.top = edge[i];
		if (b.bottom > edge[i + 1])
			b.bottom = edge[i + 1];
		if (b.top >= b.bottom)
			continue;
		a = b;
		OffsetRect(&a, from->left - to->left, from->top - to->top);
		CopyBits(src, &win->portBits, &a, &b, srcCopy, NULL);
	}
}

static void Blit(short top, short bottom)
{
	Rect r;

	if (top >= bottom)
		return;
	SetRect(&r, 0, top, screen.right, bottom);
	ToWindow(&curMap, &r, &r);
}

static Boolean NewScreenMap(BitMap *m)
{
	m->rowBytes = ((screen.right + 31) / 32) * 4;
	m->bounds = screen;
	m->baseAddr = NewPtr((long)m->rowBytes * screen.bottom);
	if (m->baseAddr == NULL)
		return false;
	memset(m->baseAddr, 0xFF, (long)m->rowBytes * screen.bottom);
	return true;
}

/* Copy the part of a page at view position x, y to a screen-sized map, with black around it. */
static void Compose(Page *p, short x, short y, BitMap *dst)
{
	Rect from, to;

	from = screen;
	OffsetRect(&from, x, y);
	if (!SectRect(&from, &p->map.bounds, &from))
		return;
	to = from;
	OffsetRect(&to, -x, -y);
	if (!EqualRect(&to, &screen))
		memset(dst->baseAddr, 0xFF, (long)dst->rowBytes * screen.bottom);
	HLock(p->bits);
	p->map.baseAddr = *p->bits;
	CopyBits(&p->map, dst, &from, &to, srcCopy, NULL);
	HUnlock(p->bits);
}

/* Panning: straight from the page to the screen, which is half the work of Compose + Blit. */
static void ShowPage(short x, short y)
{
	Page *p = &shown;
	Rect from, to;

	viewX = x;
	viewY = y;
	from = screen;
	OffsetRect(&from, x, y);
	if (!SectRect(&from, &p->map.bounds, &from))
		return;
	to = from;
	OffsetRect(&to, -x, -y);
	HLock(p->bits);
	p->map.baseAddr = *p->bits;
	ToWindow(&p->map, &from, &to);
	HUnlock(p->bits);
}

static void Centred(ConstStringPtr s, short y)
{
	MoveTo((screen.right - StringWidth(s)) / 2, y);
	DrawString(s);
}

static void DrawEmpty(void)
{
	FillRect(&screen, &qd.black);
	TextFont(0);
	TextSize(12);
	TextMode(srcBic);
	Centred("\pNo pictures yet.", screen.bottom / 2 - 10);
	Centred("\pPut MacPaint or PICT files in the \"Images\" folder beside Easel.", screen.bottom / 2 + 10);
	TextMode(srcOr);
}

static void Redraw(void)
{
	if (state == ST_EMPTY)
		DrawEmpty();
	else
		Blit(0, screen.bottom);
}

/* ---- files -------------------------------------------------------------- */

/* The folder the application is in, wherever it was started from. */
static void FindAppFolder(void)
{
	FCBPBRec pb;
	Str255 name;

	memset(&pb, 0, sizeof pb);
	pb.ioNamePtr = name;
	pb.ioRefNum = CurResFile();
	if (PBGetFCBInfoSync(&pb) == noErr) {
		appVRef = pb.ioFCBVRefNum;
		appDir = pb.ioFCBParID;
	}
}

static void FindImagesFolder(void)
{
	CInfoPBRec pb;
	Str31 name = "\pImages";

	imagesVRef = appVRef;
	imagesDir = appDir;
	memset(&pb, 0, sizeof pb);
	pb.dirInfo.ioNamePtr = name;
	pb.dirInfo.ioVRefNum = appVRef;
	pb.dirInfo.ioDrDirID = appDir;
	if (PBGetCatInfoSync(&pb) == noErr && (pb.dirInfo.ioFlAttrib & 0x10))
		imagesDir = pb.dirInfo.ioDrDirID;
}

/* Read a whole data fork, or return NULL (missing, empty, busy or too big). */
static Handle ReadFile(short vref, long dir, ConstStringPtr name)
{
	HParamBlockRec pb;
	Handle h = NULL;
	long len;
	OSErr err;

	memset(&pb, 0, sizeof pb);
	pb.ioParam.ioNamePtr = (StringPtr)name;
	pb.ioParam.ioVRefNum = vref;
	pb.fileParam.ioDirID = dir;
	pb.ioParam.ioPermssn = fsRdPerm;
	if (PBHOpenSync(&pb) != noErr)
		return NULL;
	err = GetEOF(pb.ioParam.ioRefNum, &len);
	if (err == noErr && len > 0 && len < MaxBlock() - RESERVE)
		h = NewHandle(len);
	if (h) {
		HLock(h);
		err = FSRead(pb.ioParam.ioRefNum, &len, *h);
		HUnlock(h);
		if (err != noErr) {
			DisposeHandle(h);
			h = NULL;
		}
	}
	FSClose(pb.ioParam.ioRefNum);
	return h;
}

#include "easel_store.h"

static void ScanFolder(void)
{
	CInfoPBRec pb;
	Str255 name;
	short i;

	FindImagesFolder();
	fileCount = 0;
	for (i = 1; fileCount < MAX_FILES; i++) {
		memset(&pb, 0, sizeof pb);
		pb.hFileInfo.ioNamePtr = name;
		pb.hFileInfo.ioVRefNum = imagesVRef;
		pb.hFileInfo.ioDirID = imagesDir;
		pb.hFileInfo.ioFDirIndex = i;
		if (PBGetCatInfoSync(&pb) != noErr)
			break;
		/* Not folders, empty or invisible files, or ".name": a download in progress. */
		if ((pb.hFileInfo.ioFlAttrib & 0x10) || pb.hFileInfo.ioFlLgLen <= PAINT_HEADER ||
		    (pb.hFileInfo.ioFlFndrInfo.fdFlags & fInvisible) || name[0] > 31 || name[1] == '.')
			continue;
		BlockMoveData(name, files[fileCount++], name[0] + 1);
	}
}

/* The pictures that come with Easel, as resources. */
static void ScanBundled(void)
{
	short i, n = CountResources('EPic'), id;
	ResType type;
	Str255 name;
	Handle h;

	fileCount = 0;
	SetResLoad(false);              /* only the names for now */
	for (i = 1; i <= n && fileCount < MAX_FILES; i++) {
		h = GetIndResource('EPic', i);
		if (h == NULL)
			continue;
		GetResInfo(h, &id, &type, name);
		if (name[0] <= 31)
			BlockMoveData(name, files[fileCount++], name[0] + 1);
	}
	SetResLoad(true);
}

static Handle ReadBundled(ConstStringPtr name)
{
	Handle h = GetNamedResource('EPic', name);

	if (h)
		DetachResource(h);      /* so that it can be treated like a file's */
	return h;
}

/* List the pictures afresh: those in the folder, or if there are none there, or the last list
   was of the folder and nothing in it was any good, the bundled ones. */
static void ScanFiles(void)
{
	Str31 name;
	short i, j;

	bundled = !bundled && !anyLoaded;
	if (!bundled) {
		ScanFolder();
		bundled = fileCount == 0;
	}
	if (bundled)
		ScanBundled();
	anyLoaded = false;
	if (cfg.shuffle)
		for (i = fileCount - 1; i > 0; i--) {
			j = (Random() & 0x7FFF) % (i + 1);
			BlockMoveData(files[i], name, 32);
			BlockMoveData(files[j], files[i], 32);
			BlockMoveData(name, files[j], 32);
		}
}

/* ---- pictures ----------------------------------------------------------- */

static void FreePage(Page *p)
{
	if (p->bits)
		DisposeHandle(p->bits);
	if (p->big)
		DisposeHandle(p->big);
	if (p->work)
		DisposePtr(p->work);
	p->bits = p->big = NULL;
	p->work = NULL;
}

static Boolean NewPage(Page *p, short w, short h)
{
	p->map.rowBytes = ((w + 15) / 16) * 2;
	SetRect(&p->map.bounds, 0, 0, w, h);
	p->bits = NewHandleClear((long)p->map.rowBytes * h);
	return p->bits != NULL;
}

/* Do some more of the scaling, if the page is being scaled. */
static void ScalePage(Page *p, short rows)
{
	if (p->big && Scale_Rows(&p->scaler, (unsigned char *)*p->big, (unsigned char *)*p->bits, rows)) {
		DisposeHandle(p->big);
		DisposePtr(p->work);
		p->big = NULL;
		p->work = NULL;
	}
}

/* Decide how a page is to be shown, and start scaling it if that is called for. If there isn't
   the memory for that, it is shown at its own size instead. */
static void SetView(Page *p, const Box *ink)
{
	short w = p->map.bounds.right, h = p->map.bounds.bottom, dw, dh;
	BitMap map = p->map;
	Handle big = p->bits;
	Box from;

	if (!View_Choose(cfg.size, w, h, ink, screen.right, screen.bottom, &p->view, &from, &dw, &dh))
		return;
	p->work = NewPtr(SCALER_BYTES(dw));
	if (p->work && NewPage(p, dw, dh)) {
		p->big = big;
		Scale_Begin(&p->scaler, p->work, &from, map.rowBytes, dw, dh, p->map.rowBytes);
		return;
	}
	if (p->work)
		DisposePtr(p->work);
	p->work = NULL;
	p->bits = big;
	p->map = map;
	View_Choose(SIZE_CENTER, w, h, ink, screen.right, screen.bottom, &p->view, &from, &dw, &dh);
}

static Boolean LoadPaint(Page *p, Handle file, const ImageInfo *info)
{
	Box ink;

	if (!NewPage(p, PAINT_W, PAINT_H))
		return false;
	/* No Toolbox calls in here, so neither handle can move. */
	Paint_Decode((unsigned char *)*file + info->offset + PAINT_HEADER,
	             info->length - PAINT_HEADER, (unsigned char *)*p->bits);
	memset(&ink, 0, sizeof ink);
	Paint_Ink((unsigned char *)*p->bits, &ink.top, &ink.left, &ink.bottom, &ink.right);
	SetView(p, &ink);
	return true;
}

/* Draws the picture at its own size; the file handle becomes the picture handle. */
static Boolean LoadPict(Page *p, Handle file, const ImageInfo *info)
{
	short fw, fh, w, h;
	Box all;
	long lw = (long)info->right - info->left, lh = (long)info->bottom - info->top;
	GrafPort port;
	GrafPtr old;
	Rect r;

	if (lw > 16000 || lh > 16000)
		return false;
	fw = lw;
	fh = lh;
	w = fw < MAX_PICT_W ? fw : MAX_PICT_W;
	h = fh < MAX_PICT_H ? fh : MAX_PICT_H;
	if ((long)((w + 15) / 16) * 2 * h > MaxBlock() - RESERVE || !NewPage(p, w, h))
		return false;
	if (info->offset)
		BlockMoveData(*file + info->offset, *file, info->length);

	HLock(p->bits);
	p->map.baseAddr = *p->bits;
	GetPort(&old);
	OpenPort(&port);
	SetPortBits(&p->map);
	port.portRect = p->map.bounds;
	RectRgn(port.visRgn, &p->map.bounds);
	ClipRect(&p->map.bounds);
	SetRect(&r, 0, 0, fw, fh);
	OffsetRect(&r, (w - fw) / 2, (h - fh) / 2);
	DrawPicture((PicHandle)file, &r);
	SetPort(old);
	ClosePort(&port);
	HUnlock(p->bits);

	all.left = all.top = 0;
	all.right = w;
	all.bottom = h;
	SetView(p, &all);
	return true;
}

static Boolean LoadPage(Page *p, ConstStringPtr name)
{
	ImageInfo info;
	Boolean ok = false;
	Handle file;

	FreePage(p);
	file = bundled ? ReadBundled(name) : ReadFile(imagesVRef, imagesDir, name);
	if (file == NULL)
		return false;
	HLock(file);
	Image_Identify((unsigned char *)*file, GetHandleSize(file), &info);
	HUnlock(file);
	if (info.kind == IMG_PAINT)
		ok = LoadPaint(p, file, &info);
	else if (info.kind == IMG_PICT)
		ok = LoadPict(p, file, &info);
	DisposeHandle(file);
	return ok;
}

/* ---- the show ----------------------------------------------------------- */

/* Load the picture after the one showing, passing over anything that isn't a picture, and
   reading the folder again at the end of the list. False if there is nothing to show. */
static Boolean LoadNext(void)
{
	short tries, rescans = 0;

	comingPos = shownPos;
	for (tries = 0; tries <= 2 * MAX_FILES; tries++) {
		if (++comingPos >= fileCount) {
			if (rescans++ == 3)
				break;
			ScanFiles();
			shownPos = -1;
			comingPos = 0;
			if (fileCount == 0)
				break;
			/* A fresh shuffle shouldn't start with what is already on the screen. */
			if (cfg.shuffle && fileCount > 1 && EqualString(files[0], shownName, false, true)) {
				Str31 t;

				BlockMoveData(files[0], t, 32);
				BlockMoveData(files[fileCount - 1], files[0], 32);
				BlockMoveData(t, files[fileCount - 1], 32);
			}
		}
		if (LoadPage(&coming, files[comingPos])) {
			anyLoaded = true;
			return true;
		}
	}
	return false;
}

static Boolean LoadPrevious(void)
{
	short tries, pos = shownPos;

	for (tries = 0; tries < fileCount; tries++) {
		if (--pos < 0)
			pos = fileCount - 1;
		if (LoadPage(&coming, files[pos])) {
			comingPos = pos;
			return true;
		}
	}
	return false;
}

static void Enter(short newState)
{
	state = newState;
	stateStart = TickCount();
	pausedAt = stateStart;
}

static void StartFade(void)
{
	short kind = cfg.effect;

	if (coming.bits == NULL)
		return;
	if (state == ST_HOLD)
		Compose(&shown, viewX, viewY, &curMap);     /* it may have been panned */
	ScalePage(&coming, screen.bottom);              /* whatever is left to do */
	Compose(&coming, coming.view.x0, coming.view.y0, &nextMap);
	if (kind == CFG_MIXED) {
		do
			kind = 1 + (Random() & 0x7FFF) % (FX_KINDS - 1);
		while (kind == lastEffect);
		lastEffect = kind;
	}
	Fx_Begin(kind);
	Enter(ST_FADE);
}

/* The folder has changed: read it again, and choose the next picture afresh. */
static void Reload(void)
{
	short i;

	folderChanged = false;
	FreePage(&coming);
	anyLoaded = true;               /* give the folder another chance */
	ScanFiles();
	shownPos = -1;
	if (!cfg.shuffle)               /* carry on from where we were, if it is still there */
		for (i = 0; i < fileCount; i++)
			if (EqualString(files[i], shownName, false, true))
				shownPos = i;
	LoadNext();
}

static void StartHold(void)
{
	FreePage(&shown);
	shown = coming;
	coming.bits = NULL;             /* it was finished before the transition began */
	shownPos = comingPos;
	if (shownPos < fileCount)
		BlockMoveData(files[shownPos], shownName, 32);
	viewX = shown.view.x0;
	viewY = shown.view.y0;
	Enter(ST_HOLD);
	if (folderChanged)
		Reload();
	else
		LoadNext();     /* now, while the picture is still: it can take a moment */
}

/* Do whatever is due. Returns how many ticks it can wait before being called again. */
static long Animate(void)
{
	long t = TickCount() - stateStart;

	switch (state) {
	case ST_EMPTY:
		if (t < RETRY_TICKS && !folderChanged)
			return RETRY_TICKS - t;
		folderChanged = false;
		if (LoadNext())
			StartFade();
		else
			Enter(ST_EMPTY);
		return 0;

	case ST_FADE: {
		long len = cfg.fade * 60L;
		short p = t >= len ? FX_ONE : t * FX_ONE / len, top, bottom;

		Fx_Step(&surface, p, &top, &bottom);
		Blit(top, bottom);
		if (p >= FX_ONE || cfg.effect == FX_CUT)
			StartHold();
		return 0;
	}

	case ST_HOLD: {
		long hold = cfg.hold * 60L, still = hold / 5, wait = 60;

		if (folderChanged)
			Reload();
		if (t >= hold) {
			if (coming.bits == NULL && !LoadNext()) {       /* every picture has gone */
				FreePage(&shown);
				Enter(ST_EMPTY);
				Redraw();
				return 0;
			}
			StartFade();
			return 0;
		}
		if (shown.view.x1 != shown.view.x0 || shown.view.y1 != shown.view.y0) {
			/* Still for a fifth of the time, move for three, and still again. */
			long along = t - still, span = hold - 2 * still;
			short x, y;

			if (along < 0)
				along = 0;
			if (along > span)
				along = span;
			x = shown.view.x0 + (shown.view.x1 - shown.view.x0) * along / span;
			y = shown.view.y0 + (shown.view.y1 - shown.view.y0) * along / span;
			if (x != viewX || y != viewY)
				ShowPage(x, y);
			if (along < span)
				wait = 1;
		}
		if (coming.big) {               /* get the next picture ready meanwhile */
			ScalePage(&coming, 2);
			return 0;
		}
		return wait < hold - t ? wait : hold - t;
	}
	}
	return 60;
}

/* ---- the status bar and the sync ---------------------------------------- */

static Boolean NewBar(void)
{
	GrafPtr old;

	barMap.rowBytes = curMap.rowBytes;
	SetRect(&barMap.bounds, 0, 0, screen.right, BAR_H);
	barMap.baseAddr = NewPtrClear((long)barMap.rowBytes * BAR_H);
	if (barMap.baseAddr == NULL)
		return false;
	GetPort(&old);
	OpenPort(&barPort);
	SetPortBits(&barMap);
	barPort.portRect = barMap.bounds;
	RectRgn(barPort.visRgn, &barMap.bounds);
	ClipRect(&barMap.bounds);
	TextFont(3);                    /* Geneva */
	TextSize(9);
	SetPort(old);
	return true;
}

/* The bar covers the bottom of the picture. Everything else that draws in the window is kept
   off it by the clip region, so neither has to know about the other. */
static void DrawBar(void)
{
	Rect to = screen;

	to.top = to.bottom - BAR_H;
	SetPort(win);
	ClipRect(&screen);
	CopyBits(&barMap, &win->portBits, &barMap.bounds, &to, srcCopy, NULL);
	to.bottom = to.top;
	to.top = 0;
	ClipRect(&to);
}

/* The text, with the part already done in white on black. Only redrawn if it looks different. */
static void UpdateBar(void)
{
	long done = Sync_Done(), total = Sync_Total();
	short fill = 0;
	Rect r;

	if (total > 0 && Sync_Busy()) {
		while (total > 30000) {         /* keep the product within 32 bits */
			total >>= 1;
			done >>= 1;
		}
		fill = done * screen.right / total;
	}
	if (barShown && fill == barFill && strcmp(barText, sync_text) == 0)
		return;
	strcpy(barText, sync_text);
	barFill = fill;
	SetPort(&barPort);
	EraseRect(&barMap.bounds);
	MoveTo(0, 0);
	Line(screen.right, 0);
	MoveTo(6, 10);
	DrawText(barText, 0, strlen(barText));
	SetRect(&r, 0, 1, fill, BAR_H);
	InvertRect(&r);
	barShown = true;
	DrawBar();
}

static void HideBar(void)
{
	if (!barShown)
		return;
	barShown = false;
	SetPort(win);
	ClipRect(&screen);
	if (state == ST_HOLD)
		Compose(&shown, viewX, viewY, &curMap);
	if (state == ST_EMPTY)
		DrawEmpty();
	else
		Blit(screen.bottom - BAR_H, screen.bottom);
}

static void StartSync(void)
{
	syncStarted = true;
	if (!cfg.ip || Sync_Busy() || barMap.baseAddr == NULL)
		return;
	seenChanges = 0;
	strcpy(sync_text, "Looking for the network...");
	UpdateBar();                    /* opening MacTCP can take a few seconds */
	Sync_Start(&cfg);
	UpdateBar();
	barUntil = TickCount() + 10 * 60;   /* if it has failed already */
}

/* Give the sync some time. Returns how many ticks it can wait. */
static long TendSync(void)
{
	short i;

	if (!syncStarted && state != ST_FADE)
		StartSync();
	if (Sync_Busy()) {
		for (i = 0; i < 8 && Sync_Poll(); i++)
			;
		if (!Sync_Busy())
			barUntil = TickCount() + (Sync_Ok() ? 4 : 10) * 60;
		UpdateBar();
	}
	/* With nothing on the screen yet, show the first picture to arrive. Otherwise wait until
	   it has all settled down. */
	if (sync_added + sync_removed != seenChanges && (state == ST_EMPTY || !Sync_Busy())) {
		seenChanges = sync_added + sync_removed;
		folderChanged = true;
	}
	if (Sync_Busy())
		return 1;
	if (barShown) {
		if (TickCount() >= barUntil)
			HideBar();
		return 15;
	}
	return 60;
}

static void SetPaused(Boolean on)
{
	if (on == paused)
		return;
	paused = on;
	if (on)
		pausedAt = TickCount();
	else
		stateStart += TickCount() - pausedAt;
}

/* ---- events ------------------------------------------------------------- */

static void Skip(Boolean back)
{
	if (state == ST_EMPTY || suspended)
		return;
	SetPaused(false);
	if (state == ST_FADE) {             /* finish this one first */
		short top, bottom;

		Fx_Step(&surface, FX_ONE, &top, &bottom);
		Blit(top, bottom);
		StartHold();
	}
	if (back)
		LoadPrevious();
	else if (coming.bits == NULL)
		LoadNext();
	StartFade();
}

static void DoKey(const EventRecord *e)
{
	char c = e->message & charCodeMask;

	if (e->modifiers & cmdKey) {
		if (c == 'q' || c == 'Q' || c == '.' || c == 'w' || c == 'W')
			quitting = true;
		return;
	}
	switch (c) {
	case 27: case 'q': case 'Q':
		quitting = true;
		break;
	case ' ': case '\r': case 3: case 29:
		Skip(false);
		break;
	case 28:
		Skip(true);
		break;
	case 'p': case 'P':
		SetPaused(!paused);
		break;
	case 's': case 'S':
		StartSync();
		break;
	}
}

static void DoSuspend(Boolean out)
{
	static Boolean wasPaused;

	if (out == suspended)
		return;
	suspended = out;
	if (out) {
		wasPaused = paused;
		SetPaused(true);
		UncoverScreen();
	} else {
		CoverScreen();
		if (!wasPaused)
			SetPaused(false);
	}
}

static pascal OSErr OnQuit(const AppleEvent *event, AppleEvent *reply, long refcon)
{
	quitting = true;
	return noErr;
}

static pascal OSErr OnOther(const AppleEvent *event, AppleEvent *reply, long refcon)
{
	return noErr;
}

/* System 7 asks applications to quit, at Shut Down for instance, with an Apple event. */
static void InitAppleEvents(void)
{
	long v;

	if (NGetTrapAddress(0xA1AD, kOSTrapType) == NGetTrapAddress(0xA89F, kToolboxTrapType) ||
	    Gestalt(gestaltAppleEventsAttr, &v) != noErr || !(v & 1))
		return;
	AEInstallEventHandler(kCoreEventClass, kAEQuitApplication, NewAEEventHandlerUPP((void *)OnQuit), 0, false);
	AEInstallEventHandler(kCoreEventClass, kAEOpenApplication, NewAEEventHandlerUPP((void *)OnOther), 0, false);
}

static void DoEvent(EventRecord *e)
{
	switch (e->what) {
	case mouseDown:
		quitting = true;
		break;
	case keyDown:
		DoKey(e);
		break;
	case updateEvt:
		BeginUpdate((WindowPtr)e->message);
		if ((WindowPtr)e->message == win) {
			if (state == ST_HOLD)
				Compose(&shown, viewX, viewY, &curMap);
			Redraw();
			if (barShown)
				DrawBar();
		}
		EndUpdate((WindowPtr)e->message);
		break;
	case osEvt:
		if (((e->message >> 24) & 0xFF) == SUSPEND_RESUME)
			DoSuspend(!(e->message & 1));
		break;
	case kHighLevelEvent:
		AEProcessAppleEvent(e);
		break;
	}
}

static short RandomShort(void)
{
	return Random();
}

static void LoadConfig(void)
{
	Handle h;

	/* The file if there is one, or else what was built in: not both, so that commenting out a
	   line in the file does what it looks as if it does. */
	Cfg_Default(&cfg);
	h = ReadFile(appVRef, appDir, "\peasel.cfg");
	if (h == NULL) {
		h = GetResource('TEXT', 128);
		if (h)
			DetachResource(h);
	}
	if (h) {
		HLock(h);
		Cfg_Parse(&cfg, *h, GetHandleSize(h));
		DisposeHandle(h);
	}
}

int main(void)
{
	EventRecord e;
	unsigned long now;

	MaxApplZone();
	InitGraf(&qd.thePort);
	InitFonts();
	InitWindows();
	InitMenus();
	TEInit();
	InitDialogs(NULL);
	InitCursor();
	FlushEvents(everyEvent, 0);
	Sys_Init();
	InitAppleEvents();

	GetDateTime(&now);
	qd.randSeed = now ^ TickCount();
	screen = qd.screenBits.bounds;
	OffsetRect(&screen, -screen.left, -screen.top);
	if (screen.right > FX_MAX_LONGS * 32)
		screen.right = FX_MAX_LONGS * 32;

	savedGray = NewRgn();
	files = (Str31 *)NewPtr(MAX_FILES * (long)sizeof(Str31));
	if (files == NULL || !NewScreenMap(&curMap) || !NewScreenMap(&nextMap)) {
		SysBeep(10);
		return 1;
	}
	surface.cur = (uint32_t *)curMap.baseAddr;
	surface.next = (uint32_t *)nextMap.baseAddr;
	surface.longs = curMap.rowBytes / 4;
	surface.w = screen.right;
	surface.h = screen.bottom;

	FindAppFolder();
	LoadConfig();
	NewBar();
	win = NewWindow(NULL, &qd.screenBits.bounds, "\p", false, plainDBox, (WindowPtr)-1, false, 0);
	SetPort(win);
	CoverScreen();
	FillRect(&screen, &qd.black);
	ValidRect(&screen);
	Fx_Init(RandomShort);

	shownPos = -1;
	Enter(ST_EMPTY);
	if (LoadNext())
		StartFade();
	else
		Redraw();

	while (!quitting) {
		long wait = suspended || paused ? 30 : Animate();

		if (!suspended) {
			long soon = TendSync();

			if (soon < wait)
				wait = soon;
		}
		if (Sys_NextEvent(everyEvent, &e, wait))
			DoEvent(&e);
	}
	Sync_Stop();                    /* MacTCP must not be left with our buffers */
	UncoverScreen();
	FlushEvents(everyEvent, 0);
	return 0;
}
