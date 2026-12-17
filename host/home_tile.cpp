/* PS5 Media-tab shortcut, always added/restored at payload start: a
 * registered app, VOLB00001, whose
 * sce_sys/param.json deeplinkUri opens the PS5 browser on the settings page
 * (port 8085). Its folder is /data/ps5vol/tile/VOLB00001/
 * (sce_sys/param.json, sce_sys/icon0.png, a placeholder eboot.bin).
 *
 * The registration is ported from ps5upload by phantomptr (GPL-3.0),
 * payload/src/register.c (register_title_from_path, mount_title_nullfs,
 * register_module_init_impl) and payload/src/webui_tile.c (the tile's files
 * and its startup worker), cut down to this one automatic tile.
 *
 * shortcut: no app.db reads or writes (ps5upload checks, hides and sweeps the
 * tile's app.db rows): a tile Sony refuses to uninstall stays on the home
 * screen until the user deletes it there; port that sweep if users report it.
 * Deleting the tile on the home screen is detected best-effort through the
 * staged title artifacts (the marker under /data/ps5vol/tile may survive).
 */
#include "home_tile.hpp"

#include "home_tile_plan.hpp"
#include "settings_server.hpp"

#include <onion/log.h>

#include <ps5/kernel.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>

#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

extern "C" {
extern const uint8_t volbridge_tile_icon_start[];
extern const uint8_t volbridge_tile_icon_end[];
}

namespace {

#define TILE_PARENT "/data/ps5vol/tile"
#define TILE_DIR TILE_PARENT "/" VOLB_TILE_ID
#define TILE_USER_APP "/user/app/" VOLB_TILE_ID
#define TILE_APPMETA "/user/appmeta/" VOLB_TILE_ID

/* Written after an add: the tile is registered. Outside the tile folder,
 * which the nullfs exposes to Sony. */
constexpr const char *kMarker = TILE_PARENT "/registered";
constexpr const char *kSystemEx = "/system_ex/app/" VOLB_TILE_ID;
/* ps5upload's tile tracker: mount.lnk under another name, because
 * ShadowMount+ releases the bind of any /user/app/<id>/mount.lnk within
 * seconds (measured by ps5upload on FW 13.60). */
constexpr const char *kTracker = TILE_USER_APP "/volbridge.lnk";
constexpr const char *kAppInstUtil =
    "/system/common/lib/libSceAppInstUtil.sprx";
/* ps5upload SONY_API_POST_SLEEP_US: lets Sony's stub release its locks. */
constexpr useconds_t kSonyPostSleepUs = 200 * 1000;
/* register_title_from_path refuses a folder without one; nothing runs it,
 * the deeplinkUri opens the browser. */
constexpr char kEboot[] =
    "PS5 Volume Bridge media tile: opens the settings page\n";

/* ---- Sony's installer, resolved at first use (register_module_init_impl).
 * Not linked: ps5upload saw link-time imports of these sprx hang payload
 * start on some firmware. */
using InstallTitleDirFn = int (*)(const char *, const char *, void *);
/* FW 13.x no longer exports InstallTitleDir; InstallAll registers every app
 * staged under /user/app that the console does not know yet. */
using InstallAllFn = int (*)(void *);
using InitFn = int (*)();

struct Sony {
  InstallTitleDirFn install_title_dir;
  InstallAllFn install_all;
  InitFn init;
};
Sony g_sony{};
pthread_once_t g_sony_once = PTHREAD_ONCE_INIT;

/* Looked up in the dlopen handle: on FW 13.60 RTLD_DEFAULT found none of
 * them (the SDK's hello_dlfcn and ShadowMount+ use the handle too). */
void *sony_sym(void *lib, const char *name) {
  void *p = dlsym(lib, name);
  if (!p) LOG_DEBUG("ps5vol: home tile %s not exported on this firmware", name);
  return p;
}

void sony_init() {
  dlerror();
  void *lib = dlopen(kAppInstUtil, RTLD_LAZY); // kept loaded for the process
  if (!lib) {
    const char *e = dlerror();
    LOG_WARN("ps5vol: home tile dlopen %s failed: %s", kAppInstUtil,
             e ? e : "unknown");
    lib = RTLD_DEFAULT;
  }
  g_sony.install_title_dir = reinterpret_cast<InstallTitleDirFn>(
      sony_sym(lib, "sceAppInstUtilAppInstallTitleDir"));
  g_sony.install_all = reinterpret_cast<InstallAllFn>(
      sony_sym(lib, "sceAppInstUtilAppInstallAll"));
  g_sony.init =
      reinterpret_cast<InitFn>(sony_sym(lib, "sceAppInstUtilInitialize"));
  LOG_INFO("ps5vol: home tile APIs: InstallTitleDir=%d InstallAll=%d "
           "Initialize=%d",
           g_sony.install_title_dir != nullptr, g_sony.install_all != nullptr,
           g_sony.init != nullptr);
}

std::string fmt(const char *f, unsigned v) {
  char buf[160];
  snprintf(buf, sizeof(buf), f, v);
  return buf;
}

/* ---- Files ---- */

bool mkdir_p(const char *path, mode_t mode) {
  char buf[512];
  const size_t n = strlen(path);
  if (n == 0 || n + 1 > sizeof(buf)) return false;
  memcpy(buf, path, n + 1);
  for (size_t i = 1; i <= n; ++i) {
    if (buf[i] != '/' && buf[i] != '\0') continue;
    buf[i] = '\0';
    if (mkdir(buf, mode) != 0 && errno != EEXIST) {
      LOG_ERROR("ps5vol: home tile mkdir %s failed errno=%d", buf, errno);
      return false;
    }
    buf[i] = i < n ? '/' : '\0';
  }
  return true;
}

/* `path` holds exactly these bytes. */
bool same_bytes(const char *path, const uint8_t *data, size_t len) {
  uint8_t buf[4096];
  struct stat st {};
  size_t at = 0;
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return false;
  bool same = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
              static_cast<size_t>(st.st_size) == len;
  while (same && at < len) {
    const ssize_t r =
        read(fd, buf, len - at < sizeof(buf) ? len - at : sizeof(buf));
    if (r < 0 && errno == EINTR) continue;
    same = r > 0 && memcmp(buf, data + at, static_cast<size_t>(r)) == 0;
    at += r > 0 ? static_cast<size_t>(r) : 0;
  }
  close(fd);
  return same;
}

/* `<path>.tmp` in the same directory, fsync, rename over `path`. */
bool write_atomic(const char *path, const uint8_t *data, size_t len) {
  char tmp[600];
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0) {
    LOG_ERROR("ps5vol: home tile open %s failed errno=%d", tmp, errno);
    return false;
  }
  size_t done = 0;
  while (done < len) {
    const ssize_t w = write(fd, data + done, len - done);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) break;
    done += static_cast<size_t>(w);
  }
  bool ok = done == len && fsync(fd) == 0;
  ok = close(fd) == 0 && ok;
  if (ok && rename(tmp, path) == 0) return true;
  LOG_ERROR("ps5vol: home tile write %s failed errno=%d", path, errno);
  unlink(tmp);
  return false;
}

struct TileFile {
  const char *dir;
  const char *name;
  int blob; // 0 param.json, 1 icon0.png, 2 eboot.bin
};

/* The tile folder, and the copies register_title_from_path stages for Sony:
 * sce_sys into /user/app/<id>/sce_sys, icon0.png next to it, the param and
 * images into /user/appmeta/<id>. Written from memory, not copied. */
constexpr TileFile kTileFiles[] = {
    {TILE_DIR "/sce_sys", "param.json", 0},
    {TILE_DIR "/sce_sys", "icon0.png", 1},
    {TILE_DIR, "eboot.bin", 2},
};
constexpr TileFile kStagedFiles[] = {
    {TILE_USER_APP "/sce_sys", "param.json", 0},
    {TILE_USER_APP "/sce_sys", "icon0.png", 1},
    {TILE_USER_APP, "icon0.png", 1},
    {TILE_APPMETA, "param.json", 0},
    {TILE_APPMETA, "icon0.png", 1},
};

/* Writes each file whose bytes differ. Files rewritten, or -1 (logged). */
int sync_files(std::span<const TileFile> files) {
  const std::string param =
      ps5vol::tile::param_json(ps5vol::host::kSettingsPort);
  const struct {
    const uint8_t *data;
    size_t len;
  } blobs[] = {
      {reinterpret_cast<const uint8_t *>(param.data()), param.size()},
      {volbridge_tile_icon_start,
       static_cast<size_t>(volbridge_tile_icon_end -
                           volbridge_tile_icon_start)},
      {reinterpret_cast<const uint8_t *>(kEboot), sizeof(kEboot) - 1},
  };
  int changed = 0;
  for (const TileFile &f : files) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", f.dir, f.name);
    const auto &b = blobs[f.blob];
    if (same_bytes(path, b.data, b.len)) continue;
    if (!mkdir_p(f.dir, 0755) || !write_atomic(path, b.data, b.len)) return -1;
    ++changed;
  }
  return changed;
}

/* ---- nullfs bind at /system_ex/app/<id> (mount_title_nullfs) ---- */

bool mount_live() {
  struct statfs sfs {};
  return statfs(kSystemEx, &sfs) == 0 &&
         strcmp(sfs.f_mntonname, kSystemEx) == 0;
}

iovec iov_str(const char *s) {
  return {const_cast<char *>(s), strlen(s) + 1};
}

/* Flip a mounted filesystem to read-write in place. FW 13.x mounts
 * /system_ex read-only, so the mountpoint mkdir failed with EROFS. */
int remount_rw(const char *mnt) {
  struct statfs sfs {};
  if (statfs(mnt, &sfs) != 0 || strcmp(sfs.f_mntonname, mnt) != 0) return -1;
  iovec iov[] = {iov_str("fstype"), iov_str(sfs.f_fstypename),
                 iov_str("fspath"), iov_str(mnt),
                 iov_str("from"),   iov_str(sfs.f_mntfromname)};
  return nmount(iov, sizeof(iov) / sizeof(iov[0]), MNT_UPDATE);
}

bool file_present(const char *path);

/* "" or what failed (logged). Clears any mount already there first. */
std::string mount_nullfs() {
  int app_mk = mkdir("/system_ex/app", 0755);
  if (app_mk != 0 && errno == EROFS) {
    if (remount_rw("/system_ex") == 0)
      LOG_INFO("ps5vol: home tile remounted read-only /system_ex rw");
    else
      LOG_WARN("ps5vol: home tile /system_ex is read-only and the rw "
               "remount failed errno=%d",
               errno);
    app_mk = mkdir("/system_ex/app", 0755);
  }
  if (app_mk != 0 && errno != EEXIST) {
    LOG_ERROR("ps5vol: home tile mkdir /system_ex/app failed errno=%d", errno);
    return "could not create /system_ex/app";
  }
  int mk = mkdir(kSystemEx, 0755);
  if (mk != 0 && errno == EROFS) {
    if (remount_rw("/system_ex") == 0)
      LOG_INFO("ps5vol: home tile remounted read-only /system_ex rw");
    else
      LOG_WARN("ps5vol: home tile /system_ex is read-only and the rw "
               "remount failed errno=%d",
               errno);
    mk = mkdir(kSystemEx, 0755);
  }
  if (mk != 0 && errno != EEXIST) {
    LOG_ERROR("ps5vol: home tile mkdir %s failed errno=%d", kSystemEx, errno);
    return "could not create the mount point";
  }
  if (mount_live() && unmount(kSystemEx, 0) != 0 && errno != EINVAL &&
      errno != ENOENT && unmount(kSystemEx, MNT_FORCE) != 0 &&
      errno != EINVAL && errno != ENOENT) {
    LOG_ERROR("ps5vol: home tile unmount stale %s failed errno=%d", kSystemEx,
              errno);
    return "could not clear the old mount";
  }
  iovec iov[] = {iov_str("fstype"), iov_str("nullfs"), iov_str("from"),
                 iov_str(TILE_DIR), iov_str("fspath"), iov_str(kSystemEx)};
  if (nmount(iov, 6, 0) != 0) {
    LOG_ERROR("ps5vol: home tile nullfs mount %s failed errno=%d", kSystemEx,
              errno);
    return "could not mount the tile folder";
  }
  /* The bind must surface eboot.bin; a mount without it fails at launch. */
  if (!file_present("/system_ex/app/" VOLB_TILE_ID "/eboot.bin")) {
    LOG_ERROR("ps5vol: home tile mount at %s shows no eboot.bin", kSystemEx);
    (void)unmount(kSystemEx, MNT_FORCE);
    return "the tile mount shows no eboot.bin";
  }
  return "";
}

/* Nothing mounted (EINVAL / ENOENT) counts as done. */
bool unmount_nullfs() {
  if (unmount(kSystemEx, 0) == 0 || errno == EINVAL || errno == ENOENT)
    return true;
  if (unmount(kSystemEx, MNT_FORCE) == 0 || errno == EINVAL || errno == ENOENT)
    return true;
  LOG_ERROR("ps5vol: home tile unmount %s failed errno=%d", kSystemEx, errno);
  return false;
}

/* ---- add / restore: "" on success, else the error for Diagnostics ---- */

std::string add_tile() {
  if (sync_files(kTileFiles) < 0) return "could not write the tile files";
  if (sync_files(kStagedFiles) < 0)
    return "could not stage the tile in /user/app";
  if (std::string err = mount_nullfs(); !err.empty()) return err;
  const int fd = open(kTracker, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  bool tracked = fd >= 0;
  size_t tracker_written = 0;
  const size_t tracker_len = sizeof(TILE_DIR) - 1;
  while (tracked && tracker_written < tracker_len) {
    const ssize_t w =
        write(fd, &TILE_DIR[tracker_written], tracker_len - tracker_written);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) {
      tracked = false;
      break;
    }
    tracker_written += static_cast<size_t>(w);
  }
  if (tracked && fsync(fd) != 0) tracked = false;
  if (fd >= 0 && close(fd) != 0) tracked = false;
  if (!tracked) {
    LOG_ERROR("ps5vol: home tile write %s failed errno=%d", kTracker, errno);
    (void)unmount_nullfs();
    return "could not write the tracking link";
  }
  pthread_once(&g_sony_once, sony_init);
  if (!g_sony.install_title_dir && !g_sony.install_all) {
    /* ps5upload leaves the bind and the staged files: a retry reuses them. */
    LOG_ERROR("ps5vol: home tile: no app install API on this firmware "
              "(sceAppInstUtilAppInstallTitleDir / AppInstallAll)");
    return "this firmware has no app install API";
  }
  if (g_sony.init) (void)g_sony.init(); // idempotent
  const char *api =
      g_sony.install_title_dir ? "AppInstallTitleDir" : "AppInstallAll";
  /* A hang inside Sony's installer leaves this as the last tile line. */
  LOG_INFO("ps5vol: home tile files staged and bound; calling %s", api);
  const int rc =
      g_sony.install_title_dir
          ? g_sony.install_title_dir(VOLB_TILE_ID, "/user/app/", nullptr)
          : g_sony.install_all(nullptr);
  usleep(kSonyPostSleepUs);
  if (!ps5vol::tile::install_ok(rc)) {
    LOG_ERROR("ps5vol: home tile %s rc=%#x", api, static_cast<unsigned>(rc));
    (void)unmount_nullfs(); // no app.db row: do not leak the bind
    return fmt("the console refused to install it (0x%08x)",
               static_cast<unsigned>(rc));
  }
  const int mfd = open(kMarker, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (mfd < 0) {
    LOG_ERROR("ps5vol: home tile write %s failed errno=%d", kMarker, errno);
    return "added, but could not save that it is on";
  }
  close(mfd);
  LOG_INFO("ps5vol: home tile %s added via %s rc=%#x", VOLB_TILE_ID, api,
           static_cast<unsigned>(rc));
  return "";
}

/* open() follows effective credentials (unlike access(), which checks the
 * real UID and can reject /user/app paths on the console payload sandbox). */
bool file_present(const char *path) {
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return false;
  close(fd);
  return true;
}

/* Best-effort check that Sony still has the staged title artifacts (not just
 * our marker): deleting the tile on the home screen removes these even if
 * the marker file under /data/ps5vol/tile is left behind. */
bool tile_artifacts_present() {
  return file_present(TILE_USER_APP "/sce_sys/param.json") &&
         file_present(TILE_APPMETA "/param.json");
}

bool tile_installed_now() {
  return file_present(kMarker) && tile_artifacts_present();
}

/* After a reboot: Sony still has the title, only the bind is gone. */
std::string restore_tile() {
  const int changed = sync_files(kTileFiles);
  if (changed < 0) return "could not write the tile files";
  /* If the staged title files are gone, the tile was removed outside this
   * process; register it again instead of only re-mounting the nullfs. */
  const bool needs_register = changed > 0 || !tile_artifacts_present();
  switch (ps5vol::tile::startup_plan(needs_register, mount_live())) {
  case ps5vol::tile::Startup::None:
    LOG_DEBUG("ps5vol: home tile already bound this boot");
    return "";
  case ps5vol::tile::Startup::Remount:
    if (const std::string err = mount_nullfs(); err.empty()) {
      LOG_INFO("ps5vol: home tile re-mounted after reboot (no Sony call)");
      return "";
    } else {
      LOG_WARN("ps5vol: home tile re-mount failed (%s); registering "
               "it again",
               err.c_str());
    }
    break;
  case ps5vol::tile::Startup::Register:
    LOG_INFO("ps5vol: home tile files changed; registering it again");
    break;
  }
  return add_tile();
}

/* ---- The worker: one detached thread applies the latest startup request. */

enum class Want { On, Restore };

pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
unsigned g_gen = 0, g_done = 0;
Want g_want = Want::Restore;
bool g_running = false, g_busy = false;
bool g_installed = false, g_marker_initialized = false;
time_t g_marker_checked_at = 0;
std::string g_error;
time_t g_settle_sec = 0;
constexpr time_t kMarkerRecheckSec = 5;

time_t uptime() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec;
}

void *worker(void *) {
  /* Sony calls right at boot are what kBootSettleSec avoids for the inject;
   * a request this early waits too. */
  if (const time_t up = uptime(); up < g_settle_sec)
    LOG_INFO("ps5vol: home tile waits %ld s for the console to settle",
             static_cast<long>(g_settle_sec - up));
  for (time_t up; (up = uptime()) < g_settle_sec;)
    sleep(static_cast<unsigned>(g_settle_sec - up));
  pthread_mutex_lock(&g_mu);
  while (g_done != g_gen) {
    const unsigned gen = g_gen;
    const Want want = g_want;
    g_error.clear();
    pthread_mutex_unlock(&g_mu);
    LOG_INFO("ps5vol: home tile %s",
             want == Want::On ? "adding" : "restoring after start");
    std::string err = want == Want::On ? add_tile() : restore_tile();
    if (!err.empty()) LOG_WARN("ps5vol: home tile failed: %s", err.c_str());
    const bool installed = tile_installed_now();
    const time_t checked_at = uptime();
    pthread_mutex_lock(&g_mu);
    g_installed = installed;
    g_marker_initialized = true;
    g_marker_checked_at = checked_at;
    g_done = gen;
    g_error = std::move(err);
  }
  g_busy = g_running = false;
  pthread_mutex_unlock(&g_mu);
  return nullptr;
}

void request(Want want) {
  pthread_mutex_lock(&g_mu);
  ++g_gen;
  g_want = want;
  g_busy = true;
  g_error.clear();
  if (!g_running) {
    pthread_t thr = nullptr;
    if (const int rc = pthread_create(&thr, nullptr, worker, nullptr)) {
      LOG_ERROR("ps5vol: home tile thread failed to start rc=%d", rc);
      g_done = g_gen;
      g_busy = false;
      g_error = "could not start the shortcut thread";
    } else {
      pthread_detach(thr);
      g_running = true;
    }
  }
  pthread_mutex_unlock(&g_mu);
}

} // namespace

HomeTileService &home_tile_service() {
  static HomeTileService service;
  return service;
}

void HomeTileService::start(time_t boot_settle_sec) {
  g_settle_sec = boot_settle_sec;
  const bool installed = tile_installed_now();
  const time_t checked_at = uptime();
  pthread_mutex_lock(&g_mu);
  g_installed = installed;
  g_marker_initialized = true;
  g_marker_checked_at = checked_at;
  pthread_mutex_unlock(&g_mu);
  switch (ps5vol::tile::start_action(installed)) {
  case ps5vol::tile::Start::Restore:
    request(Want::Restore);
    break;
  case ps5vol::tile::Start::Add:
    LOG_INFO("ps5vol: home tile not registered yet; adding it");
    request(Want::On);
    break;
  }
}

HomeTileState HomeTileService::state() {
  const time_t now = uptime();
  pthread_mutex_lock(&g_mu);
  const bool due =
      !g_marker_initialized || now - g_marker_checked_at >= kMarkerRecheckSec;
  pthread_mutex_unlock(&g_mu);
  if (due) {
    const bool installed = tile_installed_now();
    const time_t checked_at = uptime();
    pthread_mutex_lock(&g_mu);
    if (!g_marker_initialized ||
        checked_at - g_marker_checked_at >= kMarkerRecheckSec) {
      g_installed = installed;
      g_marker_initialized = true;
      g_marker_checked_at = checked_at;
    }
    pthread_mutex_unlock(&g_mu);
  }
  /* While busy, the tile is being added/restored (at payload start there is
   * no marker yet). */
  pthread_mutex_lock(&g_mu);
  HomeTileState s{g_busy ? true : g_installed, g_busy, g_error};
  pthread_mutex_unlock(&g_mu);
  return s;
}
