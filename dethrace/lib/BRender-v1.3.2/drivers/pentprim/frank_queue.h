/*
 * frank-carma: the rasteriser on the second core (frank_queue.c).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef FRANK_QUEUE_H
#define FRANK_QUEUE_H

struct brp_block;

/* core 0 */
void FrankPrimInstall(struct brp_block *block);
void FrankPrimWorkChanged(void);
void FrankPrimDrain(void);
/* non-zero: the library's flush does not wait (the caller drains later) */
extern volatile int frank_defer_flush;
void FrankPrimEnable(int on);
void FrankPrimPresent(const void *src);

/* core 1 */
int FrankPrimService(int budget);

#endif
