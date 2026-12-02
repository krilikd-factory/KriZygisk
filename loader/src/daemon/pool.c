// pool.rs: elastic worker pool for the daemon's connections.
//
// `min` workers block on the queue with no timeout (no wakeups when idle); a job arriving when
// nobody is free starts another worker, up to `max`; an extra worker leaves after
// `idle_timeout` without work and runs `on_retire` (the daemon hands freed heap back there).
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "zd.h"

struct zd_pool {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    intptr_t *q;
    size_t qcap, qhead, qlen;
    // Workers waiting for a job, workers alive, jobs queued and not yet taken.
    atomic_size_t idle, total, pending;
    size_t min, max;
    int idle_timeout_ms;
    char name[24];
    size_t stack;
    void (*on_retire)(void);
    void (*handler)(void *ctx, intptr_t job);
    void *ctx;
};

static void *worker(void *arg);

static void spawn_worker(struct zd_pool *p) {
    // Reserve a slot first so concurrent submits never overshoot `max`.
    size_t n = atomic_load(&p->total);
    do {
        if (n >= p->max) return;
    } while (!atomic_compare_exchange_weak(&p->total, &n, n + 1));
    char name[40];
    snprintf(name, sizeof(name), "%s-%zu", p->name, atomic_load(&p->total));
    if (!zd_thread(worker, p, p->stack, name)) {
        int e = errno;
        atomic_fetch_sub(&p->total, 1);
        LOGW("Failed to start a %s worker: %s", p->name, strerror(e));
    }
}

struct zd_pool *zd_pool_new(const char *name, size_t min, size_t max, size_t queue,
                            int idle_timeout_ms, size_t stack, void (*on_retire)(void),
                            void (*handler)(void *ctx, intptr_t job), void *ctx) {
    struct zd_pool *p = calloc(1, sizeof(*p));
    if (p == NULL) abort();
    pthread_mutex_init(&p->lock, NULL);
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&p->cond, &ca);
    pthread_condattr_destroy(&ca);
    p->qcap = queue ? queue : 1;
    p->q = calloc(p->qcap, sizeof(intptr_t));
    if (p->q == NULL) abort();
    p->min = min ? min : 1;
    p->max = max > p->min ? max : p->min;
    p->idle_timeout_ms = idle_timeout_ms;
    snprintf(p->name, sizeof(p->name), "%s", name);
    p->stack = stack ? stack : 2 * 1024 * 1024;
    p->on_retire = on_retire;
    p->handler = handler;
    p->ctx = ctx;
    for (size_t i = 0; i < p->min; i++) spawn_worker(p);
    return p;
}

bool zd_pool_submit(struct zd_pool *p, intptr_t job) {
    atomic_fetch_add(&p->pending, 1);
    pthread_mutex_lock(&p->lock);
    bool ok = p->qlen < p->qcap;
    if (ok) {
        p->q[(p->qhead + p->qlen) % p->qcap] = job;
        p->qlen++;
        pthread_cond_signal(&p->cond);
    }
    pthread_mutex_unlock(&p->lock);
    if (!ok) {
        atomic_fetch_sub(&p->pending, 1);
        return false;
    }
    if (atomic_load(&p->pending) > atomic_load(&p->idle)) spawn_worker(p);
    return true;
}

size_t zd_pool_workers(struct zd_pool *p) { return atomic_load(&p->total); }

static void *worker(void *arg) {
    struct zd_pool *p = arg;
    for (;;) {
        atomic_fetch_add(&p->idle, 1);
        pthread_mutex_lock(&p->lock);
        // Workers up to `min` block without a deadline; extra ones time out and leave.
        bool timed = atomic_load(&p->total) > p->min;
        struct timespec deadline;
        if (timed) {
            clock_gettime(CLOCK_MONOTONIC, &deadline);
            deadline.tv_sec += p->idle_timeout_ms / 1000;
            deadline.tv_nsec += (long) (p->idle_timeout_ms % 1000) * 1000000L;
            if (deadline.tv_nsec >= 1000000000L) deadline.tv_sec++, deadline.tv_nsec -= 1000000000L;
        }
        bool got = false, timeout = false;
        intptr_t job = 0;
        while (!got) {
            if (p->qlen > 0) {
                job = p->q[p->qhead];
                p->qhead = (p->qhead + 1) % p->qcap;
                p->qlen--;
                got = true;
            } else if (!timed) {
                pthread_cond_wait(&p->cond, &p->lock);
            } else if (pthread_cond_timedwait(&p->cond, &p->lock, &deadline) == ETIMEDOUT &&
                       p->qlen == 0) {
                timeout = true;
                break;
            }
        }
        pthread_mutex_unlock(&p->lock);
        atomic_fetch_sub(&p->idle, 1);
        if (got) {
            atomic_fetch_sub(&p->pending, 1);
            p->handler(p->ctx, job);
        } else if (timeout) {
            size_t n = atomic_load(&p->total);
            bool left = false;
            while (n > p->min) {
                if (atomic_compare_exchange_weak(&p->total, &n, n - 1)) {
                    left = true;
                    break;
                }
            }
            if (left) {
                if (p->on_retire) p->on_retire();
                return NULL;
            }
        }
    }
}
