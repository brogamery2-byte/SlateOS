#ifndef SLATEOS_H
#define SLATEOS_H

/* SlateOS-specific functions: things a Unix would put in unistd.h and time.h. */

#include <stdint.h>

int      getpid(void);                  /* the id of this process */
void     msleep(uint32_t milliseconds); /* sleep; other programs keep running */
uint32_t uptime_ms(void);               /* milliseconds since the machine booted */
void     yield(void);                   /* give up the rest of this time slice */
void    *sbrk(int increment);           /* grow the heap; returns the old end of it, or (void *)-1 */

#endif
