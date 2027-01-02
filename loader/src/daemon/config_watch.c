// config_watch.rs: event-driven watcher for config.prop (and, best effort, packages.list).
//
// The thread blocks in poll() with no timeout on an inotify descriptor and a stop eventfd, so
// an idle daemon has no timed wakeup at all.
// - The watch is on the directory holding config.prop (the WebUI saves with .tmp + mv, which
//   replaces the inode); only events naming exactly config.prop count.
// - The watch is registered before the first read, so a change in between is not lost.
// - A burst is coalesced: after the first relevant event the thread waits for a quiet period
//   (bounded), runs one reconcile, then blocks again with no timeout.
// - A missing directory: the nearest existing ancestor is watched for the next component.
// - IN_Q_OVERFLOW: watches rebuilt and a full reconcile, counted.
// - A failure of the watcher is reported to the caller (per-request reads, no shared cache).
// - packages.list is watched on a second inotify descriptor; if that fails it is dropped
//   (app_list_watch=unavailable) and re-tried only when the config watches are rebuilt.
// - Under Magisk the same descriptor also watches magisk.db's directory (magisk.db and its
//   -wal/-journal files, by the name prefix: a DenyList or root grant change), magisk_db_watch
//   in the status.
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <unistd.h>

#include "zd.h"

#define DIR_MASK                                                                                   \
    (IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_DELETE_SELF |       \
     IN_MOVE_SELF | IN_ONLYDIR)
#define ANCESTOR_MASK (IN_CREATE | IN_MOVED_TO | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR)
#define LIST_DIR_MASK                                                                              \
    (IN_CLOSE_WRITE | IN_MOVED_TO | IN_DELETE | IN_MOVED_FROM | IN_DELETE_SELF | IN_MOVE_SELF |    \
     IN_ONLYDIR)
// packages.list itself, so writes to the other files of /data/system wake nobody. Its
// replacement by rename takes the old inode's link (IN_ATTRIB): the new file is watched then.
#define LIST_FILE_MASK (IN_CLOSE_WRITE | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF)
#define FILE_EVENTS (IN_CLOSE_WRITE | IN_MOVED_TO | IN_DELETE | IN_MOVED_FROM)
// magisk.db stays open in magiskd: its writes are IN_MODIFY, a journal comes and goes.
#define DB_EVENTS (FILE_EVENTS | IN_MODIFY | IN_CREATE)
#define DB_DIR_MASK (LIST_DIR_MASK | DB_EVENTS)
#define SELF_GONE (IN_DELETE_SELF | IN_MOVE_SELF | IN_IGNORED)

enum { ERR_INIT = 1, ERR_WATCH = 2, ERR_POLL = 3, ERR_READ = 4 };

const char *zd_wm_code(uint8_t m) {
    return zd_nth("starting\0inotify\0degraded\0error\0stopped", m < 5 ? m : 0);
}

const char *zd_ws_code(uint8_t w) {
    return w == WS_ACTIVE ? "active" : w == WS_ANCESTOR ? "ancestor" : "lost";
}

const char *zd_lw_code(uint8_t l) {
    return l == LW_ACTIVE ? "active" : l == LW_UNAVAILABLE ? "unavailable" : "off";
}

const char *zd_watch_last_error(const struct zd_watch_status *s) {
    switch (atomic_load(&s->last_error)) {
        case ERR_INIT: return "inotify_init";
        case ERR_WATCH: return "watch_add";
        case ERR_POLL: return "poll";
        case ERR_READ: return "read";
        default: return NULL;
    }
}

static void mark_degraded(struct zd_watch_status *s) {
    atomic_store(&s->mode, WM_DEGRADED);
    atomic_store(&s->watch_state, WS_LOST);
    atomic_store(&s->last_error, ERR_INIT);
}

int zd_inotify_init(void) { return inotify_init1(IN_NONBLOCK | IN_CLOEXEC); }

struct zd_watcher {
    int stop_fd;
    pthread_t thread;
    atomic_bool finished;
#ifdef ZD_HOST_TEST
    int inject_r, inject_w;
#endif
    // The loop state, owned by the thread.
    int ino;
    char *config_dir, *config_name;
    int dir_wd, anc_wd;
    char *anc_next;
    char *list_dir, *list_name; // NULL: not watched
    char *db_dir;               // magisk.db's directory; NULL: not watched
    int list_ino, list_wd, db_wd;
    zd_inotify_init_fn init;
    struct zd_watch_status *status;
    struct zd_watch_hooks hooks;
};

static int add_watch(int fd, const char *path, uint32_t mask) {
    return inotify_add_watch(fd, path, mask);
}

static bool establish(struct zd_watcher *w) {
    for (;;) {
        if (w->dir_wd >= 0) inotify_rm_watch(w->ino, w->dir_wd);
        if (w->anc_wd >= 0) inotify_rm_watch(w->ino, w->anc_wd);
        w->dir_wd = w->anc_wd = -1;
        free(w->anc_next);
        w->anc_next = xstrdup("");
        int wd = add_watch(w->ino, w->config_dir, DIR_MASK);
        if (wd >= 0) {
            w->dir_wd = wd;
            atomic_store(&w->status->watch_state, WS_ACTIVE);
            return true;
        }
        if (errno != ENOENT && errno != ENOTDIR) {
            atomic_store(&w->status->watch_state, WS_LOST);
            atomic_store(&w->status->last_error, ERR_WATCH);
            return false;
        }
        char *child = xstrdup(w->config_dir);
        bool again = false;
        for (;;) {
            char *parent = path_parent(child);
            if (parent == NULL) break;
            wd = add_watch(w->ino, parent, ANCESTOR_MASK);
            if (wd >= 0) {
                // The child may have appeared between the failed add and this one.
                if (path_is_dir(child)) {
                    inotify_rm_watch(w->ino, wd);
                    free(parent);
                    again = true;
                    break;
                }
                w->anc_wd = wd;
                free(w->anc_next);
                w->anc_next = xstrdup(path_file_name(child));
                atomic_store(&w->status->watch_state, WS_ANCESTOR);
                free(parent);
                free(child);
                return true;
            }
            free(child);
            child = parent;
        }
        free(child);
        if (again) continue;
        atomic_store(&w->status->watch_state, WS_LOST);
        atomic_store(&w->status->last_error, ERR_WATCH);
        return false;
    }
}

static void drop_list(struct zd_watcher *w) {
    if (w->list_ino >= 0) close(w->list_ino);
    w->list_ino = -1;
    w->list_wd = w->db_wd = -1;
    if (w->list_name) atomic_store(&w->status->list_watch, LW_UNAVAILABLE);
    if (w->db_dir) atomic_store(&w->status->db_watch, LW_UNAVAILABLE);
}

static void arm_list(struct zd_watcher *w) {
    if ((w->list_name == NULL && w->db_dir == NULL) || w->list_ino >= 0) return;
    drop_list(w);
    int fd = w->init();
    if (fd < 0) return;
    if (w->list_name) {
        char *p = path_join(w->list_dir, w->list_name);
        w->list_wd = add_watch(fd, p, LIST_FILE_MASK);
        free(p);
        // Missing: its directory, until it is back.
        if (w->list_wd < 0) w->list_wd = add_watch(fd, w->list_dir, LIST_DIR_MASK);
        if (w->list_wd >= 0) atomic_store(&w->status->list_watch, LW_ACTIVE);
    }
    if (w->db_dir && (w->db_wd = add_watch(fd, w->db_dir, DB_DIR_MASK)) >= 0)
        atomic_store(&w->status->db_watch, LW_ACTIVE);
    if (w->list_wd >= 0 || w->db_wd >= 0) w->list_ino = fd;
    else close(fd);
}

struct zd_actions zd_watch_classify(const uint8_t *buf, size_t n, int dir_wd, int anc_wd,
                                    const char *config_name, const char *anc_next) {
    struct zd_actions a = {0};
    const size_t head = sizeof(struct inotify_event);
    size_t off = 0;
    while (off + head <= n) {
        struct inotify_event ev;
        memcpy(&ev, buf + off, head);
        size_t end = off + head + ev.len;
        if (end > n) break; // a truncated record: ignore the rest
        const char *raw = (const char *) buf + off + head;
        size_t nl = strnlen(raw, ev.len);
        off = end;
        if (ev.mask & IN_Q_OVERFLOW) {
            a.overflow = a.rewatch = true;
            continue;
        }
        if (ev.wd == dir_wd && dir_wd >= 0) {
            if (ev.mask & SELF_GONE) a.rewatch = true;
            else if (eq_lit(raw, nl, config_name) && (ev.mask & FILE_EVENTS)) a.relevant++;
            else a.ignored++;
        } else if (ev.wd == anc_wd && anc_wd >= 0) {
            bool appeared = eq_lit(raw, nl, anc_next) && (ev.mask & (IN_CREATE | IN_MOVED_TO));
            if ((ev.mask & SELF_GONE) || appeared) a.rewatch = true;
            else a.ignored++;
        } else {
            a.ignored++; // a descriptor already removed
        }
    }
    return a;
}

struct zd_actions zd_watch_classify_list(const uint8_t *buf, size_t n, int list_wd,
                                         const char *list_name, int db_wd) {
    struct zd_actions a = {0};
    const size_t head = sizeof(struct inotify_event);
    size_t off = 0;
    while (off + head <= n) {
        struct inotify_event ev;
        memcpy(&ev, buf + off, head);
        size_t end = off + head + ev.len;
        if (end > n) break;
        const char *raw = (const char *) buf + off + head;
        size_t nl = strnlen(raw, ev.len);
        off = end;
        bool db = ev.wd == db_wd && db_wd >= 0;
        if (ev.mask & IN_Q_OVERFLOW) a.overflow = true;
        else if ((ev.wd != list_wd || list_wd < 0) && !db) a.ignored++;
        else if (ev.mask & (SELF_GONE | IN_ATTRIB)) a.rewatch = true;
        else if (db ? (starts_lit(raw, nl, "magisk.db") || starts_lit(raw, nl, ".allowlist") ||
                      starts_lit(raw, nl, "package_config")) &&
                             (ev.mask & DB_EVENTS)
                    : (nl == 0 || eq_lit(raw, nl, list_name)) && (ev.mask & FILE_EVENTS))
            a.relevant++;
        else a.ignored++;
    }
    return a;
}

static void add_actions(struct zd_actions *t, const struct zd_actions *a) {
    t->relevant += a->relevant;
    t->ignored += a->ignored;
    t->overflow |= a->overflow;
    t->rewatch |= a->rewatch;
}

// Reads every queued record (non-blocking) and classifies it. false on a read error.
static bool drain(struct zd_watcher *w, int fd, bool list, uint8_t *buf, size_t cap,
                  struct zd_actions *total) {
    memset(total, 0, sizeof(*total));
    for (;;) {
        ssize_t n = read(fd, buf, cap);
        if (n < 0) {
            if (errno == EAGAIN) return true;
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return true;
        struct zd_actions a =
                list ? zd_watch_classify_list(buf, (size_t) n, w->list_wd, w->list_name, w->db_wd)
                     : zd_watch_classify(buf, (size_t) n, w->dir_wd, w->anc_wd, w->config_name,
                                         w->anc_next);
        add_actions(total, &a);
    }
}

static void fail(struct zd_watcher *w, uint8_t code) {
    atomic_store(&w->status->last_error, code);
    atomic_store(&w->status->watch_state, WS_LOST);
    atomic_store(&w->status->mode, WM_ERROR);
    w->hooks.on_failure(w->hooks.ctx);
}

static void run(struct zd_watcher *w) {
    struct zd_watch_status *st = w->status;
    if (!establish(w)) {
        atomic_store(&st->mode, WM_ERROR);
        w->hooks.on_failure(w->hooks.ctx);
        return;
    }
    arm_list(w);
    atomic_store(&st->mode, WM_INOTIFY);
    // The watch is registered first, then the first read: a change in between is queued.
    w->hooks.on_batch(w->hooks.ctx, TRIG_INITIAL);

    const size_t cap = 16 * 1024;
    uint8_t *buf = malloc(cap);
    if (buf == NULL) abort();
    bool pending = false;
    uint64_t first = 0, last = 0;
    int trig = TRIG_EVENTS;
    const uint64_t debounce = (uint64_t) ZD_DEBOUNCE_MS * 1000000, max_delay = (uint64_t) ZD_MAX_DELAY_MS * 1000000;
    for (;;) {
        int timeout = -1;
        if (pending) {
            uint64_t due = last + debounce < first + max_delay ? last + debounce : first + max_delay;
            uint64_t now = mono_ns();
            // Rounded up to whole milliseconds: truncated, the last fraction of every debounce
            // became a 0 ms poll() spinning until the deadline.
            uint64_t left = due > now ? due - now : 0;
            uint64_t ms = (left / 1000 + 999) / 1000;
            timeout = ms > INT32_MAX ? INT32_MAX : (int) ms;
        }
        struct pollfd fds[4];
        int nfds = 0;
        fds[nfds++] = (struct pollfd){w->ino, POLLIN, 0};
        fds[nfds++] = (struct pollfd){w->stop_fd, POLLIN, 0};
        int list_idx = -1;
        if (w->list_ino >= 0) {
            list_idx = nfds;
            fds[nfds++] = (struct pollfd){w->list_ino, POLLIN, 0};
        }
#ifdef ZD_HOST_TEST
        int inject_idx = nfds;
        fds[nfds++] = (struct pollfd){w->inject_r, POLLIN, 0};
#endif
        int r = poll(fds, (nfds_t) nfds, timeout);
        atomic_fetch_add_explicit(&st->wakeups_total, 1, memory_order_relaxed);
        if (r < 0) {
            if (errno == EINTR) {
                atomic_fetch_add_explicit(&st->interrupted_total, 1, memory_order_relaxed);
                continue;
            }
            fail(w, ERR_POLL);
            break;
        }
        if (fds[1].revents != 0) {
            atomic_store(&st->mode, WM_STOPPED);
            break;
        }
        if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            fail(w, ERR_POLL);
            break;
        }
        struct zd_actions acts = {0}, list_acts = {0};
        if ((fds[0].revents & POLLIN) && !drain(w, w->ino, false, buf, cap, &acts)) {
            fail(w, ERR_READ);
            break;
        }
        if (list_idx >= 0) {
            short rev = fds[list_idx].revents;
            if (rev & (POLLERR | POLLHUP | POLLNVAL)) drop_list(w);
            else if ((rev & POLLIN) && !drain(w, w->list_ino, true, buf, cap, &list_acts))
                drop_list(w);
        }
#ifdef ZD_HOST_TEST
        if (fds[inject_idx].revents & POLLIN) {
            struct zd_actions a;
            if (drain(w, w->inject_r, false, buf, cap, &a)) add_actions(&acts, &a);
        }
#endif
        if (list_acts.rewatch) {
            // packages.list was replaced or went away: one attempt to watch it again, else
            // the lazy check covers it.
            atomic_fetch_add_explicit(&st->rewatch_total, 1, memory_order_relaxed);
            if (w->list_ino >= 0) close(w->list_ino);
            w->list_ino = -1;
            arm_list(w);
        }
        // A lost list event only means a full reconcile; the config watches stay valid.
        acts.relevant += list_acts.relevant;
        acts.ignored += list_acts.ignored;
        bool list_full = list_acts.overflow || list_acts.rewatch;
        atomic_fetch_add_explicit(&st->ignored_events_total, acts.ignored, memory_order_relaxed);
        uint64_t now = mono_ns();
        if (acts.overflow || list_acts.overflow)
            atomic_fetch_add_explicit(&st->overflow_total, 1, memory_order_relaxed);
        if (acts.rewatch) {
            atomic_fetch_add_explicit(&st->rewatch_total, 1, memory_order_relaxed);
            if (!establish(w)) {
                fail(w, ERR_WATCH);
                break;
            }
            if (w->list_ino < 0) arm_list(w);
        }
        if (acts.relevant > 0 || acts.overflow || acts.rewatch || list_full) {
            atomic_fetch_add_explicit(&st->coalesced_events_total, acts.relevant,
                                      memory_order_relaxed);
            int t = acts.overflow || acts.rewatch || list_full ? TRIG_FULL : TRIG_EVENTS;
            if (!pending) {
                pending = true;
                first = last = now;
                trig = t;
            } else {
                last = now;
                if (trig != TRIG_FULL) trig = t;
            }
        }
        if (pending && (now >= last + debounce || now >= first + max_delay)) {
            pending = false;
            atomic_fetch_add_explicit(&st->batches_total, 1, memory_order_relaxed);
            w->hooks.on_batch(w->hooks.ctx, trig);
        }
    }
    free(buf);
}

static void *watch_thread(void *p) {
    struct zd_watcher *w = p;
    run(w);
    // The loop's descriptors go with the thread (the stop eventfd stays for stop_and_join).
    close(w->ino);
    w->ino = -1;
    if (w->list_ino >= 0) close(w->list_ino);
    w->list_ino = -1;
    atomic_store(&w->finished, true);
    return NULL;
}

struct zd_watcher *zd_watch_spawn(const char *config, const char *list, const char *db,
                                  const struct zd_watch_hooks *hooks,
                                  struct zd_watch_status *status, zd_inotify_init_fn init) {
    int ino = init();
    int stop = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (ino < 0 || stop < 0) {
        if (ino >= 0) close(ino);
        if (stop >= 0) close(stop);
        mark_degraded(status);
        hooks->on_failure(hooks->ctx);
        return NULL;
    }
    struct zd_watcher *w = calloc(1, sizeof(*w));
    if (w == NULL) abort();
    w->stop_fd = stop;
    w->ino = ino;
    w->init = init;
    w->status = status;
    w->hooks = *hooks;
    w->dir_wd = w->anc_wd = w->list_wd = w->db_wd = -1;
    w->list_ino = -1;
    w->anc_next = xstrdup("");
    char *dir = path_parent(config);
    w->config_dir = dir ? dir : xstrdup("/");
    w->config_name = xstrdup(path_file_name(config));
    if (list) {
        char *ld = path_parent(list);
        if (ld != NULL && path_file_name(list)[0] != '\0') {
            w->list_dir = ld;
            w->list_name = xstrdup(path_file_name(list));
        } else {
            free(ld);
        }
    }
    if (db) w->db_dir = path_parent(db);
    status->db_is_magisk = db && strcmp(path_file_name(db), "magisk.db") == 0;
    atomic_init(&w->finished, false);
#ifdef ZD_HOST_TEST
    int p[2] = {-1, -1};
    if (pipe2(p, O_CLOEXEC | O_NONBLOCK) != 0) abort();
    w->inject_r = p[0];
    w->inject_w = p[1];
#endif
    // 256 KiB like the daemon's other own threads: this loop reads and parses one small file
    // and never runs module code.
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    int r = pthread_create(&w->thread, &attr, watch_thread, w);
    pthread_attr_destroy(&attr);
    if (r != 0) {
        mark_degraded(status);
        // The thread never ran: the handle and the loop state go with it.
        close(ino);
        close(stop);
#ifdef ZD_HOST_TEST
        close(w->inject_r);
        close(w->inject_w);
#endif
        free(w->anc_next);
        free(w->config_dir);
        free(w->config_name);
        free(w->list_dir);
        free(w->list_name);
        free(w->db_dir);
        free(w);
        return NULL;
    }
    pthread_setname_np(w->thread, "kzd-cfgwatch");
    return w;
}

bool zd_watch_stop_and_join(struct zd_watcher *w, int timeout_ms) {
    if (w == NULL) return true;
    uint64_t one = 1;
    (void) !write(w->stop_fd, &one, sizeof(one));
    uint64_t deadline = mono_ns() + (uint64_t) timeout_ms * 1000000;
    while (!atomic_load(&w->finished)) {
        if (mono_ns() >= deadline) return false;
        sleep_ms(5);
    }
    pthread_join(w->thread, NULL);
    close(w->stop_fd);
#ifdef ZD_HOST_TEST
    close(w->inject_r);
    close(w->inject_w);
#endif
    free(w->anc_next);
    free(w->config_dir);
    free(w->config_name);
    free(w->list_dir);
    free(w->list_name);
    free(w->db_dir);
    free(w);
    return true;
}

#ifdef ZD_HOST_TEST
pthread_t zd_watch_pthread(struct zd_watcher *w) { return w->thread; }

void zd_watch_inject(struct zd_watcher *w, const void *bytes, size_t n) {
    (void) !write(w->inject_w, bytes, n);
}
#endif

char *zd_watch_render_status(const struct zd_watch_status *w, const struct zd_excl_stats *s,
                             uint64_t generation) {
    struct sb b = {0};
    uint8_t mode = atomic_load(&w->mode);
    sb_addf(&b, "schema=1\nwatcher_mode=%s\nwatcher_watch_state=%s\napp_list_watch=%s\n",
            zd_wm_code(mode), zd_ws_code(atomic_load(&w->watch_state)),
            zd_lw_code(atomic_load(&w->list_watch)));
    uint8_t db = atomic_load(&w->db_watch);
    if (db != LW_OFF) sb_addf(&b, "%s_watch=%s\n", w->db_is_magisk ? "magisk_db" : "root_policy", zd_lw_code(db));
    sb_addf(&b, "reload_total=%llu\nreload_success=%llu\nreload_unchanged=%llu\nreload_error=%llu\n",
            (unsigned long long) s->reload_total, (unsigned long long) s->reload_success,
            (unsigned long long) s->reload_unchanged, (unsigned long long) s->reload_error);
    sb_addf(&b, "coalesced_events_total=%llu\noverflow_total=%llu\nrewatch_total=%llu\nwakeups=%llu\nignored=%llu\n",
            (unsigned long long) atomic_load_explicit(&w->coalesced_events_total, memory_order_relaxed),
            (unsigned long long) atomic_load_explicit(&w->overflow_total, memory_order_relaxed),
            (unsigned long long) atomic_load_explicit(&w->rewatch_total, memory_order_relaxed),
            (unsigned long long) atomic_load_explicit(&w->wakeups_total, memory_order_relaxed),
            (unsigned long long) atomic_load_explicit(&w->ignored_events_total, memory_order_relaxed));
    sb_addf(&b, "last_result=%s\n", s->has_last_result ? zd_rc_code(s->last_result) : "none");
    const char *last_error = "none";
    const char *we = zd_watch_last_error(w);
    if (s->has_last_result && s->last_result.kind == RC_ERROR)
        last_error = zd_load_error_code(s->last_result.err);
    else if (we != NULL && mode != WM_INOTIFY)
        last_error = we;
    sb_addf(&b, "last_error=%s\n", last_error);
    if (s->has_last_reload_ms)
        sb_addf(&b, "last_reload_monotonic_ms=%llu\n", (unsigned long long) s->last_reload_ms);
    else
        sb_adds(&b, "last_reload_monotonic_ms=none\n");
    sb_addf(&b, "generation=%llu\n", (unsigned long long) generation);
    return sb_take(&b);
}
