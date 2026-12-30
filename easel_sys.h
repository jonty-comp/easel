/*
 * System 6 / System 7 portability. WaitNextEvent exists only when MultiFinder (or
 * System 7) is running, so use it when it is there and GetNextEvent when not.
 */
#ifndef EASEL_SYS_H
#define EASEL_SYS_H

#include <Events.h>
#include <OSUtils.h>

static Boolean sys_hasWNE;

/* The documented test for a Toolbox trap: its address differs from _Unimplemented's.
 * (Toolbox trap numbers are the opcode with the A8xx prefix masked off: 0xA860 is 0x060.) */
static void Sys_Init(void)
{
	sys_hasWNE = (NGetTrapAddress(0x060, kToolboxTrapType) != NGetTrapAddress(0x09F, kToolboxTrapType));
}

/* sleep is in ticks and only applies when WaitNextEvent is available. */
static Boolean Sys_NextEvent(short mask, EventRecord *e, long sleep)
{
	if (sys_hasWNE)
		return WaitNextEvent(mask, e, sleep, NULL);
	SystemTask();
	return GetNextEvent(mask, e);
}

#endif
