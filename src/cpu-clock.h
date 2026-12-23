#ifndef _GSM_CPU_CLOCK_H_
#define _GSM_CPU_CLOCK_H_

#include <glib.h>

/* The clock speed of the CPU, from what the kernel's cpufreq says in sysfs.
   Many virtual machines do not have it. */

struct CpuClock
{
  /* Of the fastest core, in MHz, 0 if unknown */
  guint clock;
  /* The fastest any core can go, in MHz */
  guint max_clock;
};

/* Whether there is a clock speed here to read. */
bool
cpu_clock_is_available ();

CpuClock
cpu_clock_read ();

#endif /* _GSM_CPU_CLOCK_H_ */
