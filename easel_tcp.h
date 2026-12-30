/*
 * The network half of easel_sync.h, over the MacTCP driver (or anything that stands in for it,
 * such as MoofTCP). Each connection has one call in flight at a time: start it, then ask
 * Tcp_Poll how it is getting on.
 */
#ifndef EASEL_TCP_H
#define EASEL_TCP_H

#include <string.h>
#include <Events.h>
#include <Files.h>
#include <Memory.h>
#include "mactcp.h"

enum { TCP_OK = 0, TCP_BUSY, TCP_CLOSED, TCP_ERROR };

#define TCP_RCVBUF 8192L        /* for each connection */

typedef struct {
	MtcpIopb pb;                /* the call in flight: must stay put until it completes */
	MtcpWds wds[2];
	MtcpStream stream;          /* 0: none */
	Ptr buffer;                 /* belongs to the driver while there is a stream */
	short got;                  /* bytes received by the last Tcp_Recv */
	long err;
} Tcp;

static short tcp_ref;

static unsigned long SyncTicks(void)
{
	return TickCount();
}

/* The first call may take a few seconds, while the driver sorts out its address. */
static long Tcp_Startup(void)
{
	ParamBlockRec pb;
	OSErr err;

	if (tcp_ref)
		return 0;
	memset(&pb, 0, sizeof pb);
	pb.ioParam.ioNamePtr = (StringPtr)"\p.IPP";
	pb.ioParam.ioPermssn = fsCurPerm;
	err = PBOpenSync(&pb);
	if (err == noErr)
		tcp_ref = pb.ioParam.ioRefNum;
	return err;
}

static void Tcp_Prep(Tcp *t, short code)
{
	memset(&t->pb, 0, sizeof t->pb);
	t->pb.ioCRefNum = tcp_ref;
	t->pb.csCode = code;
	t->pb.tcpStream = t->stream;
	t->got = 0;
}

/* A call can be over before PBControlAsync returns, and not only when something is wrong: a
   receive ends at once with "connection closing" if everything has been read already. So the
   outcome, whatever it is, is always left for Tcp_Poll. */
static long Tcp_Async(Tcp *t)
{
	OSErr err;

	t->pb.ioResult = MT_IN_PROGRESS;    /* so a poll can't take it for finished too soon */
	err = PBControlAsync((ParmBlkPtr)&t->pb);
	if (err < 0 && t->pb.ioResult > 0)
		t->pb.ioResult = err;           /* it was refused without being queued */
	return 0;
}

/* Abort whatever is going on and give the stream back. The driver goes on writing to the buffer
   of a stream that isn't released, so this has to happen before the program exits. */
static void Tcp_Drop(Tcp *t)
{
	MtcpIopb pb;
	unsigned long until;

	if (t->stream) {
		memset(&pb, 0, sizeof pb);
		pb.ioCRefNum = tcp_ref;
		pb.csCode = MT_TCP_ABORT;
		pb.tcpStream = t->stream;
		PBControlSync((ParmBlkPtr)&pb);
		until = TickCount() + 60;
		while (t->pb.ioResult > 0 && TickCount() < until)
			;
		memset(&pb, 0, sizeof pb);
		pb.ioCRefNum = tcp_ref;
		pb.csCode = MT_TCP_RELEASE;
		pb.tcpStream = t->stream;
		PBControlSync((ParmBlkPtr)&pb);
		t->stream = 0;
	}
	if (t->buffer)
		DisposePtr(t->buffer);
	t->buffer = NULL;
}

static long Tcp_Connect(Tcp *t, unsigned long ip, unsigned short port)
{
	OSErr err;

	Tcp_Drop(t);
	t->buffer = NewPtr(TCP_RCVBUF);
	if (t->buffer == NULL)
		return memFullErr;
	Tcp_Prep(t, MT_TCP_CREATE);
	t->pb.csParam.create.rcvBuff = t->buffer;
	t->pb.csParam.create.rcvBuffLen = TCP_RCVBUF;
	err = PBControlSync((ParmBlkPtr)&t->pb);
	if (err != noErr) {
		Tcp_Drop(t);
		return err;
	}
	t->stream = t->pb.tcpStream;

	Tcp_Prep(t, MT_TCP_ACTIVE_OPEN);
	t->pb.csParam.open.ulpTimeoutValue = 20;
	t->pb.csParam.open.ulpTimeoutAction = 1;
	t->pb.csParam.open.validityFlags = MT_TIMEOUT_VALUE | MT_TIMEOUT_ACTION;
	t->pb.csParam.open.remoteHost = ip;
	t->pb.csParam.open.remotePort = port;
	return Tcp_Async(t);
}

/* p must stay put until the call completes. */
static long Tcp_Send(Tcp *t, const char *p, long len)
{
	t->wds[0].length = len;
	t->wds[0].ptr = (char *)p;
	t->wds[1].length = 0;
	t->wds[1].ptr = NULL;
	Tcp_Prep(t, MT_TCP_SEND);
	t->pb.csParam.send.ulpTimeoutValue = 30;
	t->pb.csParam.send.ulpTimeoutAction = 1;
	t->pb.csParam.send.validityFlags = MT_TIMEOUT_VALUE | MT_TIMEOUT_ACTION;
	t->pb.csParam.send.pushFlag = true;
	t->pb.csParam.send.wdsPtr = (Ptr)t->wds;
	return Tcp_Async(t);
}

static long Tcp_Recv(Tcp *t, char *p, unsigned short cap)
{
	Tcp_Prep(t, MT_TCP_RCV);
	t->pb.csParam.receive.commandTimeoutValue = 10;
	t->pb.csParam.receive.rcvBuff = p;
	t->pb.csParam.receive.rcvBuffLen = cap;
	return Tcp_Async(t);
}

static long Tcp_Close(Tcp *t)
{
	Tcp_Prep(t, MT_TCP_CLOSE);
	t->pb.csParam.close.ulpTimeoutValue = 10;
	t->pb.csParam.close.ulpTimeoutAction = 1;
	t->pb.csParam.close.validityFlags = MT_TIMEOUT_VALUE | MT_TIMEOUT_ACTION;
	return Tcp_Async(t);
}

static short Tcp_Poll(Tcp *t)
{
	OSErr e = t->pb.ioResult;

	if (e > 0)
		return TCP_BUSY;
	t->err = e;
	if (t->pb.csCode == MT_TCP_RCV) {
		if (e == noErr)
			t->got = t->pb.csParam.receive.rcvBuffLen;
		else if (e == MT_COMMAND_TIMEOUT)       /* nothing came: the caller may ask again */
			e = noErr;
		else if (e == MT_CONNECTION_CLOSING)    /* an orderly end, with everything delivered */
			return TCP_CLOSED;
	}
	return e == noErr ? TCP_OK : TCP_ERROR;
}

#endif
