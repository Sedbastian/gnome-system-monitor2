#include <config.h>

#include <dirent.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include <algorithm>
#include <map>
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
  /* PCI address, as in drm-pdev */
  std::string address;
};

/* Nanoseconds each engine has worked */
struct Engines
{
  guint64 render;
  guint64 video;
};

/* By drm-client-id. Many descriptors, even from different processes, can be
   the same client, and all of them show the same numbers. */
typedef std::map<guint64, Engines> Clients;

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

        gchar *device = g_file_read_link ((card + "/device").c_str (), NULL);
        if (device != NULL)
          {
            gchar *address = g_path_get_basename (device);
            gpu.address = address;
            g_free (address);
            g_free (device);
          }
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

/* The number after key at the start of a line, if it is there */
bool
find_number (const char *text,
             const char *key,
             guint64    &value)
{
  const size_t length = strlen (key);

  for (const char *line = text; line != NULL; line = strchr (line, '\n'))
    {
      if (*line == '\n')
        line++;
      if (strncmp (line, key, length) == 0)
        {
          value = g_ascii_strtoull (line + length, NULL, 10);
          return true;
        }
    }

  return false;
}

void
read_client (int                fdinfo_dir,
             const char        *fd,
             const std::string &address,
             Clients           &clients)
{
  char text[4096];
  const int file = openat (fdinfo_dir, fd, O_RDONLY | O_CLOEXEC);

  if (file < 0)
    return;

  const ssize_t length = read (file, text, sizeof text - 1);
  close (file);
  if (length <= 0)
    return;
  text[length] = '\0';

  guint64 id;
  Engines engines = {};

  if (strstr (text, address.c_str ()) == NULL
      || !find_number (text, "drm-client-id:", id)
      || !find_number (text, "drm-engine-render:", engines.render))
    return;
  find_number (text, "drm-engine-video:", engines.video);

  clients[id] = engines;
}

Clients
read_clients (const std::string &address)
{
  Clients clients;
  DIR *proc = address.empty () ? NULL : opendir ("/proc");

  if (proc == NULL)
    return clients;

  while (const dirent *process = readdir (proc))
    {
      if (!g_ascii_isdigit (process->d_name[0]))
        continue;

      const std::string base = std::string ("/proc/") + process->d_name;
      /* Fails for the processes of other users */
      DIR *fds = opendir ((base + "/fd").c_str ());
      if (fds == NULL)
        continue;

      const int fdinfo_dir = open ((base + "/fdinfo").c_str (),
                                   O_RDONLY | O_DIRECTORY | O_CLOEXEC);

      while (const dirent *fd = readdir (fds))
        {
          static const char DRI[] = "/dev/dri/";
          char target[sizeof DRI - 1];

          /* Only the start of the link matters, so let it be cut there */
          if (fdinfo_dir >= 0
              && readlinkat (dirfd (fds), fd->d_name, target, sizeof target) == sizeof target
              && memcmp (target, DRI, sizeof target) == 0)
            read_client (fdinfo_dir, fd->d_name, address, clients);
        }

      if (fdinfo_dir >= 0)
        close (fdinfo_dir);
      closedir (fds);
    }

  closedir (proc);

  return clients;
}

/* What an engine worked for one client since the previous sample. Nothing can
   work for longer than the time gone by: that is a client that was there
   before but could not be read. */
guint64
worked (guint64 now,
        guint64 before,
        gint64  elapsed)
{
  const guint64 time = now > before ? now - before : 0;

  return time <= guint64 (elapsed) * 1100 ? time : 0;
}

/* Fills in the engines of sample */
void
read_engines (const std::string &address,
              GpuSample         &sample)
{
  static Clients last;
  static gint64 last_time = 0;

  Clients clients = read_clients (address);
  const gint64 now = g_get_monotonic_time ();

  if (!clients.empty ())
    sample.engines = true;

  sample.render = sample.video = 0.0;

  if (last_time != 0)
    {
      const gint64 elapsed = now - last_time;
      Engines total = {};

      for (const auto &client : clients)
        {
          const auto found = last.find (client.first);
          const Engines before = found != last.end () ? found->second : Engines {};

          total.render += worked (client.second.render, before.render, elapsed);
          total.video += worked (client.second.video, before.video, elapsed);
        }

      sample.render = MIN (total.render / (elapsed * 1000.0), 1.0);
      sample.video = MIN (total.video / (elapsed * 1000.0), 1.0);
    }

  last = std::move (clients);
  last_time = now;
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
  /* Once the engines are known, they stay so */
  static GpuSample sample = {};

  const Gpu &gpu = get_gpu ();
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
            sample.busy = 0.0;
          else
            sample.busy = CLAMP (1.0 - (value - last_residency) * 1000.0 / elapsed, 0.0, 1.0);

          last_time = now;
          last_residency = value;

          read_engines (gpu.address, sample);
        }
    }

  if (read_number (gpu.clock_path, value))
    sample.clock = value;
  if (read_number (gpu.max_clock_path, value))
    sample.max_clock = value;

  return sample;
}
