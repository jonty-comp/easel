/*
 * Run easel_sync.h natively:  sync_test APPFOLDER HOST:PORT USER PASSWORD FOLDER [dribble] [stop-after]
 * Prints the final message and the counts. verify_sync.py drives it.
 */
#include "posix.h"
#include "../easel_image.h"
#define SYNC_SECOND 3L          /* time passes twenty times faster */
#include "../easel_sync.h"

static Boolean Store_Find(const unsigned char *name, long *size, Stamp *stamp)
{
	struct stat s;
	struct tm *t;

	if (stat(Store_Path(name), &s) || !S_ISREG(s.st_mode))
		return false;
	t = localtime(&s.st_mtime);
	*size = s.st_size;
	stamp->month = t->tm_mon + 1;
	stamp->day = t->tm_mday;
	stamp->year = t->tm_year + 1900;
	stamp->minutes = t->tm_hour * 60 + t->tm_min;
	if (!stamp->minutes)
		stamp->minutes = -1;
	return true;
}

static char *Temp(void)
{
	static char path[500];

	snprintf(path, sizeof path, "%s/.Easel Download", store_folder);
	return path;
}

static Boolean Store_Create(long size)
{
	assert(!store_file);
	if (size > store_space)
		return false;
	store_file = fopen(Temp(), "wb");
	return store_file != NULL;
}

static Boolean Store_Write(const char *p, long n)
{
	return fwrite(p, 1, n, store_file) == (size_t)n;
}

static void Store_Abandon(void)
{
	if (store_file)
		fclose(store_file);
	store_file = NULL;
	remove(Temp());
}

static Boolean Store_Commit(const unsigned char *name, const Stamp *s)
{
	struct tm t;
	struct timespec when[2];
	time_t now = time(NULL);

	fclose(store_file);
	store_file = NULL;
	memset(&t, 0, sizeof t);
	t.tm_mon = s->month - 1;
	t.tm_mday = s->day;
	t.tm_year = s->year ? s->year - 1900 : localtime(&now)->tm_year;
	t.tm_min = s->minutes > 0 ? s->minutes : 0;
	t.tm_isdst = -1;
	when[0].tv_sec = when[1].tv_sec = mktime(&t);
	when[0].tv_nsec = when[1].tv_nsec = 0;
	utimensat(AT_FDCWD, Temp(), when, 0);
	remove(Store_Path(name));
	{
		char to[500];

		snprintf(to, sizeof to, "%s/%.*s", store_folder, name[0], name + 1);
		return rename(Temp(), to) == 0;
	}
}

static int Visible(const struct dirent *e)
{
	return e->d_name[0] != '.' && e->d_type == DT_REG && strlen(e->d_name) <= 31;
}

static Boolean Store_Next(short *at, unsigned char *name)
{
	struct dirent **list;
	int n = scandir(store_folder, &list, Visible, alphasort), i;
	Boolean ok = *at <= n;

	if (ok) {
		name[0] = strlen(list[*at - 1]->d_name);
		memcpy(name + 1, list[*at - 1]->d_name, name[0]);
	}
	for (i = 0; i < n; i++)
		free(list[i]);
	free(list);
	return ok;
}

static Boolean Store_IsPicture(const unsigned char *name)
{
	static unsigned char d[3 << 20];
	FILE *f = fopen(Store_Path(name), "rb");
	ImageInfo info;
	long n = f ? (long)fread(d, 1, sizeof d, f) : 0;

	if (f)
		fclose(f);
	return Image_Identify(d, n, &info) != IMG_NONE;
}

static Boolean Store_Delete(const unsigned char *name)
{
	return remove(Store_Path(name)) == 0;
}

int main(int argc, char **argv)
{
	static Config c;
	long polls = 0, stop, last = 0;
	unsigned long start = SyncTicks();

	assert(argc >= 6);
	Cfg_Default(&c);
	store_root = argv[1];
	Cfg_Address(&c, argv[2]);
	assert(c.ip);
	strcpy(c.user, argv[3]);
	strcpy(c.password, argv[4]);
	strcpy(c.folder, argv[5]);
	tcp_dribble = argc > 6 ? atoi(argv[6]) : 0;
	stop = argc > 7 ? atol(argv[7]) : 0;
	if (getenv("SPACE"))
		store_space = atol(getenv("SPACE"));

	Sync_Start(&c);
	while (Sync_Busy()) {
		if (!Sync_Poll())
			usleep(500);
		else
			polls++;
		if (Sync_Busy()) {
			assert(Sync_Done() <= Sync_Total() && Sync_Done() >= 0);
			if (sy_op != SO_WAIT && Sync_Done() < last)
				assert(Sync_Done() == 0);       /* only a new attempt starts again */
			last = Sync_Done();
		}
		assert(strlen(sync_text) < sizeof sync_text);
		if (stop && polls >= stop)
			Sync_Stop();
		assert(SyncTicks() - start < 60 * 40);
	}
	assert(tcp_open == 0 && !store_file && !sy_mem);
	printf("%s|%d|%d|%d|%d\n", sync_text, sync_added, sync_removed, sync_failed, Sync_Ok());
	return 0;
}
