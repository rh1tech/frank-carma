/*
 * Copyright (c) 1993-1995 Argonaut Technologies Limited. All rights reserved.
 *
 * $Id: scratch.c 1.1 1997/12/10 16:41:10 jon Exp $
 * $Locker: $
 *
 * Manage a temporary scratchpad for the rest of the system
 *
 * Will only allow 1 buffer to be allocated at any time
 */
#include "fw.h"
#include "brassert.h"

BR_RCS_ID("$Id: scratch.c 1.1 1997/12/10 16:41:10 jon Exp $")

#ifdef FRANK_CARMA
/*
 * frank-carma: the scratchpad (softrend's per-model transformed
 * vertices and face flags, written and read for every model of every frame)
 * in SRAM, not in the PSRAM heap behind the 16 KB XIP cache; a bigger
 * request still goes to the heap. (After frank-quake2's model vertices in
 * SRAM: its triangle time 4.0 -> 2.5 ms.)
 */
#define FRANK_SCRATCH_SRAM (32 * 1024)
static br_uint_32 frank_scratch[FRANK_SCRATCH_SRAM / 4];

static int frank_scratch_is_sram(void *p)
{
	return p == (void *)frank_scratch;
}
#endif

/*
 * Allocate a scratch buffer of the given size
 */
void *BR_RESIDENT_ENTRY BrScratchAllocate(br_size_t size)
{
	if(fw.scratch_inuse)
		BR_ERROR0("Scratchpad not available");

	fw.scratch_last = size;

	if(size > fw.scratch_size) {

#ifdef FRANK_CARMA
		if(fw.scratch_ptr && !frank_scratch_is_sram(fw.scratch_ptr))
			BrResFree(fw.scratch_ptr);

		if(size <= FRANK_SCRATCH_SRAM)
			fw.scratch_ptr = frank_scratch;
		else
#else
		if(fw.scratch_ptr)
			BrResFree(fw.scratch_ptr);

#endif
		fw.scratch_ptr = BrResAllocate(fw.res,size,BR_MEMORY_SCRATCH);
#if 0
		fw.scratch_size = BrResSize(fw.scratch_ptr);
#else
		fw.scratch_size = size;
#endif
	}
	
	fw.scratch_inuse = 1;	

	return fw.scratch_ptr;
}

/*
 * Release a scratch buffer
 */
void BR_RESIDENT_ENTRY BrScratchFree(void *scratch)
{
	UASSERT(fw.scratch_ptr == scratch);

	fw.scratch_inuse = 0;	

#if 0
	BrResFree(fw.scratch_ptr);
	fw.scratch_ptr = NULL;
	fw.scratch_size = 0;
#endif
}

/*
 * Free any allocated scratch buffer
 */
void BR_RESIDENT_ENTRY BrScratchFlush(void)
{
	if(fw.scratch_inuse)
		BR_ERROR0("Scratchpad cannot be flushed while in use");

#ifdef FRANK_CARMA
	if(fw.scratch_ptr && !frank_scratch_is_sram(fw.scratch_ptr))
#else
	if(fw.scratch_ptr)
#endif
		BrResFree(fw.scratch_ptr);

	fw.scratch_ptr = NULL;
	fw.scratch_size = 0;
}

/*
 * Find out how much scratch space is 'easily' available
 */
/*
 * Initialised to a value because IBM Cset++ LIB hides the symbol
 * otherwise ???
 */
static char scratchString[512] = "SCRATCH";

br_size_t BR_RESIDENT_ENTRY BrScratchInquire(void)
{
	return fw.scratch_size;
}

char *BR_RESIDENT_ENTRY BrScratchString(void)
{
	return scratchString;
}

br_size_t BR_RESIDENT_ENTRY BrScratchStringSize(void)
{
	return BR_ASIZE(scratchString);
}


