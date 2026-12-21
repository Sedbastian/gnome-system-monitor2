#ifndef _GSM_GPU_H_
#define _GSM_GPU_H_

#include <glib.h>

/* What the Resources page plots of the GPU, from what anyone can read, unlike
   the perf counters:
   - how much of the time it is awake, out of the RC6 (sleep state) residency
     counter that the i915 driver keeps in sysfs;
   - how much of the time its 3D and video engines are working, adding up what
     the driver says of each open file in /proc/PID/fdinfo. That leaves out the
     processes of other users, and GPUs older than Broadwell do not have it. */

struct GpuSample
{
  /* Fraction of the time since the previous sample, from 0 to 1 */
  double busy;
  double render;
  double video;
  /* Whether render and video are known */
  bool engines;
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
