/*
 * MacTCP parameter blocks and codes, for talking to the ".IPP" driver.
 *
 * Retro68 ships no MacTCP header, so these are written out from Apple's retired TCP
 * sample code (TCPPB.h, MacTCPCommonTypes.h). Names are prefixed Mtcp / MT_ to keep
 * clear of Toolbox names. The static assertions below pin the byte offsets the driver
 * expects, so a structure packed differently by the compiler fails the build rather
 * than the Mac.
 */
#ifndef MACTCP_H
#define MACTCP_H

#include <stddef.h>
#include <Devices.h>

typedef unsigned long  MtcpIP;       /* an IPv4 address, e.g. 192.168.1.20 = 0xC0A80114 */
typedef unsigned short MtcpPort;
typedef unsigned long  MtcpStream;   /* what the driver calls a StreamPtr */

/* csCode values */
enum {
	MT_TCP_CREATE       = 30,
	MT_TCP_PASSIVE_OPEN = 31,
	MT_TCP_ACTIVE_OPEN  = 32,
	MT_TCP_SEND         = 34,
	MT_TCP_NOCOPY_RCV   = 35,
	MT_TCP_RCV_RETURN   = 36,
	MT_TCP_RCV          = 37,
	MT_TCP_CLOSE        = 38,
	MT_TCP_ABORT        = 39,
	MT_TCP_STATUS       = 40,
	MT_TCP_RELEASE      = 42
};

/* validityFlags */
enum { MT_TIMEOUT_VALUE = 0x80, MT_TIMEOUT_ACTION = 0x40 };

/* MacTCP result codes (-23000 and down) */
enum {
	MT_IN_PROGRESS           = 1,
	MT_IP_BAD_LAP            = -23000,
	MT_IP_BAD_CNFG           = -23001,
	MT_IP_NO_CNFG            = -23002,
	MT_IP_LOAD_ERR           = -23003,
	MT_IP_BAD_ADDR           = -23004,
	MT_CONNECTION_CLOSING    = -23005,
	MT_INVALID_LENGTH        = -23006,
	MT_CONNECTION_EXISTS     = -23007,
	MT_CONNECTION_DOESNT_EXIST = -23008,
	MT_INSUFFICIENT_RESOURCES = -23009,
	MT_INVALID_STREAM_PTR    = -23010,
	MT_STREAM_ALREADY_OPEN   = -23011,
	MT_CONNECTION_TERMINATED = -23012,
	MT_INVALID_BUF_PTR       = -23013,
	MT_INVALID_RDS_WDS       = -23014,
	MT_OPEN_FAILED           = -23015,
	MT_COMMAND_TIMEOUT       = -23016,
	MT_DUPLICATE_SOCKET      = -23017,
	MT_IP_DEST_DEAD          = -23033,
	MT_IP_ROUTE_ERR          = -23037
};

typedef struct { unsigned short length; char *ptr; } MtcpWds;     /* write data structure */

typedef struct {
	Ptr rcvBuff;
	unsigned long rcvBuffLen;
	void *notifyProc;
	Ptr userDataPtr;
} MtcpCreatePB;

typedef struct {
	unsigned char ulpTimeoutValue, ulpTimeoutAction, validityFlags, commandTimeoutValue;
	MtcpIP remoteHost;
	MtcpPort remotePort;
	MtcpIP localHost;
	MtcpPort localPort;
	unsigned char tosFlags, precedence;
	Boolean dontFrag;
	unsigned char timeToLive, security, optionCnt, options[40];
	Ptr userDataPtr;
} MtcpOpenPB;

typedef struct {
	unsigned char ulpTimeoutValue, ulpTimeoutAction, validityFlags;
	Boolean pushFlag, urgentFlag;
	Ptr wdsPtr;
	unsigned long sendFree;
	unsigned short sendLength;
	Ptr userDataPtr;
} MtcpSendPB;

/* markFlag and urgentFlag follow commandTimeoutValue directly, with the pad byte after
 * them. (Apple's old sample header, and the Programmer's Guide, put the pad first; Universal
 * Interfaces 3.4.2, which Retro68's own MacTCP definitions were checked against, does not.
 * The size is the same either way, so only the offsets below tell them apart.) */
typedef struct {
	unsigned char commandTimeoutValue;
	Boolean markFlag, urgentFlag;
	Ptr rcvBuff;
	unsigned short rcvBuffLen;
	Ptr rdsPtr;
	unsigned short rdsLength;
	unsigned short secondTimeStamp;
	Ptr userDataPtr;
} MtcpReceivePB;

typedef struct {
	unsigned char ulpTimeoutValue, ulpTimeoutAction, validityFlags;
	Ptr userDataPtr;
} MtcpClosePB;

typedef struct { Ptr userDataPtr; } MtcpAbortPB;

typedef struct {
	unsigned char ulpTimeoutValue, ulpTimeoutAction;
	long unused;
	MtcpIP remoteHost;
	MtcpPort remotePort;
	MtcpIP localHost;
	MtcpPort localPort;
	unsigned char tosFlags, precedence, connectionState;
	unsigned short sendWindow, rcvWindow, amtUnackedData, amtUnreadData;
	Ptr securityLevelPtr;
	unsigned long sendUnacked, sendNext, congestionWindow, rcvNext, srtt, lastRTT, sendMaxSegSize;
	void *connStatPtr;
	Ptr userDataPtr;
} MtcpStatusPB;

typedef struct {
	char fill12[12];
	void *ioCompletion;
	short ioResult;
	char *ioNamePtr;
	short ioVRefNum;
	short ioCRefNum;
	short csCode;
	MtcpStream tcpStream;
	union {
		MtcpCreatePB  create;
		MtcpOpenPB    open;
		MtcpSendPB    send;
		MtcpReceivePB receive;
		MtcpClosePB   close;
		MtcpAbortPB   abort;
		MtcpStatusPB  status;
	} csParam;
} MtcpIopb;

/* The offsets the driver expects (same as Apple's compilers produced). */
_Static_assert(offsetof(MtcpIopb, ioCompletion) == 12, "iopb.ioCompletion");
_Static_assert(offsetof(MtcpIopb, ioResult) == 16, "iopb.ioResult");
_Static_assert(offsetof(MtcpIopb, ioCRefNum) == 24, "iopb.ioCRefNum");
_Static_assert(offsetof(MtcpIopb, csCode) == 26, "iopb.csCode");
_Static_assert(offsetof(MtcpIopb, tcpStream) == 28, "iopb.tcpStream");
_Static_assert(offsetof(MtcpIopb, csParam) == 32, "iopb.csParam");
_Static_assert(offsetof(MtcpCreatePB, rcvBuffLen) == 4 && offsetof(MtcpCreatePB, notifyProc) == 8 &&
               offsetof(MtcpCreatePB, userDataPtr) == 12, "create");
_Static_assert(offsetof(MtcpOpenPB, remoteHost) == 4 && offsetof(MtcpOpenPB, remotePort) == 8 &&
               offsetof(MtcpOpenPB, localHost) == 10 && offsetof(MtcpOpenPB, localPort) == 14 &&
               offsetof(MtcpOpenPB, options) == 22 && offsetof(MtcpOpenPB, userDataPtr) == 62, "open");
_Static_assert(offsetof(MtcpSendPB, pushFlag) == 3 && offsetof(MtcpSendPB, wdsPtr) == 6 &&
               offsetof(MtcpSendPB, sendFree) == 10 && offsetof(MtcpSendPB, sendLength) == 14 &&
               offsetof(MtcpSendPB, userDataPtr) == 16, "send");
_Static_assert(offsetof(MtcpReceivePB, markFlag) == 1 && offsetof(MtcpReceivePB, urgentFlag) == 2, "receive flags");
_Static_assert(sizeof(MtcpCreatePB) == 16 && sizeof(MtcpOpenPB) == 66 && sizeof(MtcpSendPB) == 20 &&
               sizeof(MtcpReceivePB) == 22 && sizeof(MtcpClosePB) == 8 && sizeof(MtcpAbortPB) == 4 &&
               sizeof(MtcpStatusPB) == 70, "parameter block sizes");
_Static_assert(sizeof(MtcpIopb) == 102, "TCPiopb is 32 + the 70-byte status block");
_Static_assert(offsetof(MtcpReceivePB, rcvBuff) == 4 && offsetof(MtcpReceivePB, rcvBuffLen) == 8 &&
               offsetof(MtcpReceivePB, rdsPtr) == 10 && offsetof(MtcpReceivePB, rdsLength) == 14 &&
               offsetof(MtcpReceivePB, secondTimeStamp) == 16 && offsetof(MtcpReceivePB, userDataPtr) == 18, "receive");
_Static_assert(offsetof(MtcpClosePB, userDataPtr) == 4, "close");
_Static_assert(sizeof(MtcpWds) == 6, "wds entry");
_Static_assert(sizeof(MtcpIP) == 4 && sizeof(MtcpPort) == 2 && sizeof(MtcpStream) == 4, "basic sizes");

static const char *Mtcp_ErrName(long e)
{
	switch (e) {
	case 0:                          return "ok";
	case MT_IP_BAD_LAP:              return "bad network configuration (ipBadLapErr)";
	case MT_IP_BAD_CNFG:             return "bad IP configuration (ipBadCnfgErr)";
	case MT_IP_NO_CNFG:              return "MacTCP is not configured (ipNoCnfgErr)";
	case MT_IP_LOAD_ERR:             return "MacTCP failed to load (ipLoadErr)";
	case MT_CONNECTION_CLOSING:      return "connection closing";
	case MT_INVALID_LENGTH:          return "invalid length";
	case MT_CONNECTION_EXISTS:       return "connection exists";
	case MT_CONNECTION_DOESNT_EXIST: return "connection doesn't exist";
	case MT_INSUFFICIENT_RESOURCES:  return "insufficient resources";
	case MT_INVALID_STREAM_PTR:      return "invalid stream";
	case MT_CONNECTION_TERMINATED:   return "connection terminated";
	case MT_INVALID_BUF_PTR:         return "invalid buffer";
	case MT_INVALID_RDS_WDS:         return "invalid RDS/WDS";
	case MT_OPEN_FAILED:             return "open failed (no answer or refused)";
	case MT_COMMAND_TIMEOUT:         return "timed out";
	case MT_DUPLICATE_SOCKET:        return "duplicate socket";
	case MT_IP_DEST_DEAD:            return "destination not responding";
	case MT_IP_ROUTE_ERR:            return "can't route (not on this network)";
	case -43:                        return "file not found (fnfErr)";
	case -37:                        return "bad name";
	case -23:                        return "no such driver (MacTCP not installed?)";
	case -108:                       return "out of memory";
	}
	return "unknown error";
}

#endif
