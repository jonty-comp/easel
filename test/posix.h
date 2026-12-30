/*
 * Stand-ins for easel_tcp.h and easel_store.h: BSD sockets and an ordinary folder, behaving
 * as the Mac's do in the ways that matter (one call at a time, names that ignore case, dates
 * to the minute). The network can be made awkward: tcp_dribble limits each receive.
 */
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>

typedef unsigned char Boolean;
#define true 1
#define false 0
#define NewPtr(n)     malloc(n)
#define DisposePtr(p) free(p)

/* ---- network ---- */

enum { TCP_OK = 0, TCP_BUSY, TCP_CLOSED, TCP_ERROR };
enum { OP_NONE, OP_OPEN, OP_SEND, OP_RECV, OP_CLOSE };

typedef struct {
	int fd, op;                 /* fd is one more than the real one, so that 0 means none */
	const char *out;
	char *in;
	long left, cap;
	short got;
	long err;
} Tcp;

static int tcp_dribble, tcp_open;

static unsigned long SyncTicks(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 60 + t.tv_nsec / 16666667;
}

static long Tcp_Startup(void) { return 0; }

static void Tcp_Drop(Tcp *t)
{
	if (t->fd) {
		close(t->fd - 1);
		tcp_open--;
	}
	memset(t, 0, sizeof *t);
}

static void Tcp_Begin(Tcp *t, int op)
{
	assert(t->fd && t->op == OP_NONE);      /* one call at a time, on a live connection */
	t->op = op;
	t->got = 0;
}

static long Tcp_Connect(Tcp *t, unsigned long ip, unsigned short port)
{
	struct sockaddr_in a;

	Tcp_Drop(t);
	t->fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0) + 1;
	tcp_open++;
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = htonl(ip);
	if (connect(t->fd - 1, (struct sockaddr *)&a, sizeof a) < 0 && errno != EINPROGRESS)
		return errno;
	Tcp_Begin(t, OP_OPEN);
	return 0;
}

static long Tcp_Send(Tcp *t, const char *p, long len)
{
	Tcp_Begin(t, OP_SEND);
	t->out = p;
	t->left = len;
	return 0;
}

static long Tcp_Recv(Tcp *t, char *p, unsigned short cap)
{
	Tcp_Begin(t, OP_RECV);
	t->in = p;
	t->cap = tcp_dribble && tcp_dribble < cap ? tcp_dribble : cap;
	return 0;
}

static long Tcp_Close(Tcp *t)
{
	Tcp_Begin(t, OP_CLOSE);
	return 0;
}

static short Tcp_Poll(Tcp *t)
{
	struct pollfd p = { t->fd - 1, 0, 0 };
	socklen_t len = sizeof(int);
	int e = 0;
	long n;

	assert(t->fd);
	switch (t->op) {
	case OP_OPEN:
		p.events = POLLOUT;
		if (poll(&p, 1, 0) == 0)
			return TCP_BUSY;
		getsockopt(p.fd, SOL_SOCKET, SO_ERROR, &e, &len);
		break;
	case OP_SEND:
		n = send(p.fd, t->out, t->left, MSG_NOSIGNAL);
		if (n < 0 && errno == EAGAIN)
			return TCP_BUSY;
		if (n < 0)
			e = errno;
		else if ((t->left -= n) > 0) {
			t->out += n;
			return TCP_BUSY;
		}
		break;
	case OP_RECV:
		n = recv(p.fd, t->in, t->cap, 0);
		if (n < 0 && errno == EAGAIN)
			return TCP_BUSY;
		t->op = OP_NONE;
		if (n == 0)
			return TCP_CLOSED;
		if (n < 0)
			e = errno;
		else
			t->got = n;
		break;
	case OP_CLOSE:
		shutdown(p.fd, SHUT_WR);
		break;
	}
	t->op = OP_NONE;
	t->err = e;
	return e ? TCP_ERROR : TCP_OK;
}

/* ---- folder ---- */

static const char *store_root;          /* the application's folder */
static char store_folder[400];
static FILE *store_file;
static long store_space = 1L << 30;     /* pretend free space */

static const char *Store_Path(const unsigned char *name)
{
	static char path[700];
	char want[40];
	DIR *d = opendir(store_folder);
	struct dirent *e;

	memcpy(want, name + 1, name[0]);
	want[name[0]] = 0;
	assert(!strchr(want, '/') && name[0] <= 31 && name[0] > 0 && !strchr(want, ':'));
	snprintf(path, sizeof path, "%s/%s", store_folder, want);
	while (d && (e = readdir(d)))
		if (!strcasecmp(e->d_name, want))
			snprintf(path, sizeof path, "%s/%s", store_folder, e->d_name);
	if (d)
		closedir(d);
	return path;
}

static Boolean Store_Begin(void)
{
	struct stat s;

	snprintf(store_folder, sizeof store_folder, "%s/Images", store_root);
	mkdir(store_folder, 0755);
	return stat(store_folder, &s) == 0 && S_ISDIR(s.st_mode);
}

static void Store_End(void) { assert(!store_file); }
