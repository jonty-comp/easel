/*
 * The folder half of easel_sync.h: the "Images" folder beside the application, and never
 * anywhere else. A download goes into an invisible file, which takes its real name only once
 * it is complete, so the slideshow can't meet half a picture.
 *
 * The including file supplies appVRef and appDir, ReadFile() and Image_Identify().
 */
#ifndef EASEL_STORE_H
#define EASEL_STORE_H

#define STORE_CREATOR 'Easl'

static ConstStringPtr store_temp = "\pEasel Download";
static long store_dir;          /* the Images folder; 0 before Store_Begin */
static short store_ref;         /* the download, while it is open */

static OSErr Store_Info(ConstStringPtr name, CInfoPBRec *pb)
{
	static Str255 copy;         /* the File Manager may write to it */

	BlockMoveData(name, copy, name[0] + 1);
	memset(pb, 0, sizeof *pb);
	pb->hFileInfo.ioNamePtr = copy;
	pb->hFileInfo.ioVRefNum = appVRef;
	pb->hFileInfo.ioDirID = store_dir;
	return PBGetCatInfoSync(pb);
}

static void Store_Param(HParamBlockRec *pb, ConstStringPtr name)
{
	memset(pb, 0, sizeof *pb);
	pb->fileParam.ioNamePtr = (StringPtr)name;
	pb->fileParam.ioVRefNum = appVRef;
	pb->fileParam.ioDirID = store_dir;
}

static Boolean Store_Delete(ConstStringPtr name)
{
	HParamBlockRec pb;

	if (store_dir == 0)
		return false;
	Store_Param(&pb, name);
	return PBHDeleteSync(&pb) == noErr;
}

/* Find the folder, making it if need be. */
static Boolean Store_Begin(void)
{
	CInfoPBRec info;
	HParamBlockRec pb;

	store_dir = appDir;
	if (Store_Info("\pImages", &info) == noErr)
		store_dir = (info.dirInfo.ioFlAttrib & 0x10) ? info.dirInfo.ioDrDirID : 0;
	else {
		Store_Param(&pb, "\pImages");
		store_dir = PBDirCreateSync(&pb) == noErr ? pb.fileParam.ioDirID : 0;
	}
	Store_Delete(store_temp);           /* left over from a crash, perhaps */
	return store_dir != 0;
}

static void Store_End(void)
{
	if (store_dir)
		FlushVol(NULL, appVRef);
	store_dir = 0;
}

static Boolean Store_Find(ConstStringPtr name, long *size, Stamp *stamp)
{
	CInfoPBRec info;
	DateTimeRec d;

	if (store_dir == 0 || Store_Info(name, &info) != noErr || (info.hFileInfo.ioFlAttrib & 0x10))
		return false;
	*size = info.hFileInfo.ioFlLgLen;
	SecondsToDate(info.hFileInfo.ioFlMdDat, &d);
	stamp->month = d.month;
	stamp->day = d.day;
	stamp->year = d.year;
	/* Midnight is how Store_Commit records a time that the server didn't give. */
	stamp->minutes = d.hour * 60 + d.minute;
	if (stamp->minutes == 0)
		stamp->minutes = -1;
	return true;
}

static Boolean Store_Create(long size)
{
	HParamBlockRec pb;
	CInfoPBRec info;

	Store_Delete(store_temp);
	Store_Param(&pb, store_temp);
	if (PBHCreateSync(&pb) != noErr)
		return false;
	if (Store_Info(store_temp, &info) == noErr) {
		info.hFileInfo.ioFlFndrInfo.fdType = 'temp';
		info.hFileInfo.ioFlFndrInfo.fdCreator = STORE_CREATOR;
		info.hFileInfo.ioFlFndrInfo.fdFlags |= fInvisible;
		info.hFileInfo.ioDirID = store_dir;     /* it comes back as the file's own number */
		PBSetCatInfoSync(&info);
	}
	Store_Param(&pb, store_temp);
	pb.ioParam.ioPermssn = fsRdWrPerm;
	if (PBHOpenSync(&pb) != noErr) {
		Store_Delete(store_temp);
		return false;
	}
	store_ref = pb.ioParam.ioRefNum;
	if (SetEOF(store_ref, size) != noErr) {     /* find out now if there isn't room */
		FSClose(store_ref);
		store_ref = 0;
		Store_Delete(store_temp);
		return false;
	}
	return true;
}

static Boolean Store_Write(const char *p, long n)
{
	return FSWrite(store_ref, &n, (Ptr)p) == noErr;
}

static void Store_Abandon(void)
{
	if (store_ref)
		FSClose(store_ref);
	store_ref = 0;
	Store_Delete(store_temp);
}

/* Give the download its date, and then its name, replacing any older version. */
static Boolean Store_Commit(ConstStringPtr name, const Stamp *s)
{
	CInfoPBRec info;
	HParamBlockRec pb;
	DateTimeRec d, now;
	unsigned long secs;
	OSErr err = FSClose(store_ref);

	store_ref = 0;
	if (err != noErr || Store_Info(store_temp, &info) != noErr)
		return false;
	GetDateTime(&secs);
	SecondsToDate(secs, &now);
	memset(&d, 0, sizeof d);
	d.month = s->month;
	d.day = s->day;
	d.year = s->year;
	if (!d.year)                        /* the server leaves it out if it is recent */
		d.year = now.year - (s->month > now.month + 1 ? 1 : 0);
	if (s->minutes > 0) {
		d.hour = s->minutes / 60;
		d.minute = s->minutes % 60;
	}
	DateToSeconds(&d, &secs);
	info.hFileInfo.ioFlMdDat = secs;
	info.hFileInfo.ioFlFndrInfo.fdType = '????';
	info.hFileInfo.ioFlFndrInfo.fdFlags &= ~fInvisible;
	info.hFileInfo.ioDirID = store_dir;
	if (PBSetCatInfoSync(&info) != noErr)
		return false;
	Store_Delete(name);
	Store_Param(&pb, store_temp);
	pb.ioParam.ioMisc = (Ptr)name;
	return PBHRenameSync(&pb) == noErr;
}

/* The first visible file at or after position *at in the folder; *at becomes its position. */
static Boolean Store_Next(short *at, unsigned char *name)
{
	CInfoPBRec pb;
	Str255 found;

	if (store_dir == 0)
		return false;
	for (;; ++*at) {
		memset(&pb, 0, sizeof pb);
		pb.hFileInfo.ioNamePtr = found;
		pb.hFileInfo.ioVRefNum = appVRef;
		pb.hFileInfo.ioDirID = store_dir;
		pb.hFileInfo.ioFDirIndex = *at;
		if (PBGetCatInfoSync(&pb) != noErr)
			return false;
		if ((pb.hFileInfo.ioFlAttrib & 0x10) || found[0] > 31 ||
		    (pb.hFileInfo.ioFlFndrInfo.fdFlags & fInvisible))
			continue;
		BlockMoveData(found, name, found[0] + 1);
		return true;
	}
}

/* May it be deleted? Only what an earlier sync put here, or a picture: not somebody's notes. */
static Boolean Store_IsPicture(ConstStringPtr name)
{
	CInfoPBRec pb;
	ImageInfo info;
	Handle h;

	if (Store_Info(name, &pb) != noErr)
		return false;
	if (pb.hFileInfo.ioFlFndrInfo.fdCreator == STORE_CREATOR)
		return true;
	h = ReadFile(appVRef, store_dir, name);
	if (h == NULL)
		return false;
	HLock(h);
	Image_Identify((unsigned char *)*h, GetHandleSize(h), &info);
	DisposeHandle(h);
	return info.kind != IMG_NONE;
}

#endif
