#ifndef _GSM_GPU_H_
#define _GSM_GPU_H_

#include <glib.h>

/* What the Resources page plots of the GPU: how much of the time it is awake,
   out of the RC6 (sleep state) residency counter that the i915 driver keeps in
   sysfs. Anyone can read it, unlike the per-engine perf counters. */

struct GpuSample
{
  /* Fraction of the time since the previous sample, from 0 to 1 */
  double busy;
  /* In MHz, 0 if unknown */
  guint clock;
  guint max_clock;
};

/* Whether there is a GPU here with a counter to read. */
bool
gpu_is_available ();

/* Read the counters. Zero busy time on the first call. */
GpuSample
gpu_read ();

#endif /* _GSM_GPU_H_ */
