#include <config.h>

#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "gpu.h"

namespace
{
const char DRM_DIR[] = "/sys/class/drm";

/* The counter has a resolution of 1 ms: over less time than this, the rounding
   would be a good part of the result. */
constexpr gint64 MIN_ELAPSED = 20 * G_TIME_SPAN_MILLISECOND;

struct Gpu
{
  /* Empty if there is no GPU to read */
  std::string rc6_path;
  std::string clock_path;
  std::string max_clock_path;
};

bool
read_number (const std::string &path,
             guint64           &value)
{
  gchar *contents = NULL;

  if (!g_file_get_contents (path.c_str (), &contents, NULL, NULL))
    return false;

  gchar *end = NULL;
  value = g_ascii_strtoull (contents, &end, 10);
  const bool ok = end != contents;
  g_free (contents);

  return ok;
}

Gpu
find_gpu ()
{
  Gpu gpu;
  GDir *dir = g_dir_open (DRM_DIR, 0, NULL);

  if (dir == NULL)
    return gpu;

  std::vector<std::string> cards;
  while (const gchar *name = g_dir_read_name (dir))
    /* card0, but not its connectors, like card0-eDP-1 */
    if (g_str_has_prefix (name, "card") && strchr (name, '-') == NULL)
      cards.push_back (std::string (DRM_DIR) + "/" + name);
  g_dir_close (dir);

  std::sort (cards.begin (), cards.end ());

  for (const auto &card : cards)
    /* The second one is where older kernels have it */
    for (const char *where : { "/gt/gt0/", "/power/" })
      {
        const std::string base = card + where;
        guint64 enabled, residency;

        /* With RC6 turned off the counter stands still, and the GPU would
           look busy all the time. */
        if (read_number (base + "rc6_enable", enabled) && enabled == 0)
          continue;

        if (!read_number (base + "rc6_residency_ms", residency))
          continue;

        gpu.rc6_path = base + "rc6_residency_ms";
        /* The clock the driver asked for. Not gt_act_freq_mhz: that one is read
           off the hardware, which can wake up the GPU being measured. */
        gpu.clock_path = card + "/gt_cur_freq_mhz";
        gpu.max_clock_path = card + "/gt_max_freq_mhz";
        return gpu;
      }

  return gpu;
}

const Gpu &
get_gpu ()
{
  static const Gpu gpu = find_gpu ();

  return gpu;
}
}

bool
gpu_is_available ()
{
  return !get_gpu ().rc6_path.empty ();
}

GpuSample
gpu_read ()
{
  static gint64 last_time = 0;
  static guint64 last_residency = 0;
  static double busy = 0.0;

  const Gpu &gpu = get_gpu ();
  GpuSample sample = {};
  guint64 value;

  if (read_number (gpu.rc6_path, value))
    {
      const gint64 now = g_get_monotonic_time ();
      const gint64 elapsed = now - last_time;

      /* Too soon after the previous sample (a graph takes two in a row when it
         starts), repeat it and keep counting from the same point. */
      if (last_time == 0 || elapsed >= MIN_ELAPSED)
        {
          /* The counter can go back to 0, when the driver is reset */
          if (last_time == 0 || value < last_residency)
            busy = 0.0;
          else
            busy = CLAMP (1.0 - (value - last_residency) * 1000.0 / elapsed, 0.0, 1.0);

          last_time = now;
          last_residency = value;
        }

      sample.busy = busy;
    }

  if (read_number (gpu.clock_path, value))
    sample.clock = value;
  if (read_number (gpu.max_clock_path, value))
    sample.max_clock = value;

  return sample;
}
