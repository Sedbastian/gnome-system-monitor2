#include <config.h>

#include <algorithm>
#include <string>
#include <vector>

#include "cpu-clock.h"
#include "util.h"

namespace
{
const char CPUFREQ_DIR[] = "/sys/devices/system/cpu/cpufreq";

struct Clocks
{
  /* One for every group of cores that share a clock, often a single core */
  std::vector<std::string> paths;
  /* In kHz, 0 if there is no clock to read */
  guint64 max;
};

Clocks
find_clocks ()
{
  Clocks clocks = {};
  GDir *dir = g_dir_open (CPUFREQ_DIR, 0, NULL);

  if (dir == NULL)
    return clocks;

  while (const gchar *name = g_dir_read_name (dir))
    {
      const std::string base = std::string (CPUFREQ_DIR) + "/" + name;
      guint64 current, max;

      /* Not cpuinfo_cur_freq: that one is only for root, and is read off the
         hardware. */
      if (!g_str_has_prefix (name, "policy")
          || !procman::read_number (base + "/scaling_cur_freq", current)
          || !procman::read_number (base + "/cpuinfo_max_freq", max))
        continue;

      clocks.paths.push_back (base + "/scaling_cur_freq");
      clocks.max = std::max (clocks.max, max);
    }
  g_dir_close (dir);

  return clocks;
}

const Clocks &
get_clocks ()
{
  static const Clocks clocks = find_clocks ();

  return clocks;
}
}

bool
cpu_clock_is_available ()
{
  return get_clocks ().max != 0;
}

CpuClock
cpu_clock_read ()
{
  const Clocks &clocks = get_clocks ();
  guint64 fastest = 0;

  for (const auto &path : clocks.paths)
    {
      guint64 value;

      /* Fails for the cores that have been turned off since */
      if (procman::read_number (path, value))
        fastest = std::max (fastest, value);
    }

  return { guint (fastest / 1000), guint (clocks.max / 1000) };
}
