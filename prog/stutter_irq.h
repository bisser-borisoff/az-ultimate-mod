/* SPDX-License-Identifier: GPL-3.0-only
 * /proc/interrupts is cumulative. Keep the kernel's unlabelled "intr"
 * totals on the low-priority reader. Resolve the names and sum all CPU
 * columns in a single pass over /proc/interrupts only on a remedy. */
#ifndef NS_STUTTER_IRQ_H
#define NS_STUTTER_IRQ_H
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { IRQ_LINES = 128, IRQ_SAMPLES = 12 }; /* AZ: RGA 49, VOP 56 and 57 */
typedef struct { int64_t at; unsigned n; uint64_t count[IRQ_LINES]; } irq_sample;
static irq_sample irq_history[IRQ_SAMPLES];
static pthread_mutex_t irq_mu = PTHREAD_MUTEX_INITIALIZER;

static irq_sample irq_intr(const char *line, int64_t now)
{
    irq_sample s = { .at = now };
    char *p;
    strtoull(line + 5, &p, 10); /* grand total, then IRQ zero */
    while (s.n < IRQ_LINES) {
        char *end;
        const uint64_t v = strtoull(p, &end, 10);
        if (end == p || !*end) break;
        s.count[s.n++] = v;
        p = end;
    }
    return s;
}

static void irq_sample_stat(int64_t now)
{
    static int64_t next;
    static unsigned head;
    if (now < next) return;
    next = now + 200000000;
    FILE *f = fopen("/proc/stat", "r");
    if (!f) return;
    char line[4096];
    irq_sample s = { .at = now };
    while (fgets(line, sizeof line, f)) if (!strncmp(line, "intr ", 5)) {
        s = irq_intr(line, now);
        break;
    }
    fclose(f);
    if (!s.n) return;
    pthread_mutex_lock(&irq_mu);
    irq_history[head++ % IRQ_SAMPLES] = s;
    pthread_mutex_unlock(&irq_mu);
}

static const irq_sample *irq_nearest(int64_t target)
{
    const irq_sample *best = NULL;
    int64_t diff = 200000001;
    for (int i = 0; i < IRQ_SAMPLES; i++) {
        const irq_sample *s = &irq_history[i];
        if (s->at && llabs(target - s->at) < diff)
            best = s, diff = llabs(target - s->at);
    }
    return best;
}

/* Return the totals at the trigger and the two earlier samples, summed
 * by device. A shared IRQ listing the same handler twice counts once. */
typedef struct { int64_t at; uint64_t rga, vop; } irq_counts;
static int irq_counts_read(int fd, int64_t now, irq_counts c[3])
{
    unsigned ids[IRQ_LINES] = { 0 };
    char buf[16384]; /* the deck's table is about 6 KiB */
    const ssize_t len = read(fd, buf, sizeof buf-1);
    if (len <= 0 || buf[len-1] != '\n') return 0;
    buf[len] = 0;
    int found = 0;
    c[0] = (irq_counts){ .at = now };
    char *next;
    for (char *line = buf; (next = strchr(line, '\n')); line = next) {
        *next++ = 0;
        const int kind = strstr(line, "rga") ? 1 : strstr(line, "vop") ? 2 : 0;
        if (!kind) continue;
        char *p;
        const unsigned long id = strtoul(line, &p, 10);
        if (*p != ':' || id >= IRQ_LINES || ids[id]) return 0;
        ids[id] = kind;
        found |= kind;
        p++;
        int cpus = 0;
        for (;;) {
            char *end;
            const uint64_t v = strtoull(p, &end, 10);
            if (end == p) break;
            if (kind == 1) c[0].rga += v;
            else c[0].vop += v;
            cpus++;
            p = end;
        }
        if (!cpus) return 0;
    }
    if (found != 3 || pthread_mutex_trylock(&irq_mu)) return 0;
    int n = 1;
    while (n < 3) {
        const irq_sample *s = irq_nearest(c[n-1].at - 1000000000LL);
        if (!s) break;
        irq_counts a = { .at = s->at };
        for (unsigned i = 0; i < IRQ_LINES; i++) {
            if (ids[i] && i >= s->n) goto done;
            if (ids[i] == 1) a.rga += s->count[i];
            if (ids[i] == 2) a.vop += s->count[i];
        }
        if (a.rga > c[n-1].rga || a.vop > c[n-1].vop) break;
        c[n++] = a;
    }
done:
    pthread_mutex_unlock(&irq_mu);
    return n;
}
static void irq_report(char *out, size_t cap, int64_t now)
{
    const int fd = open("/proc/interrupts", O_RDONLY | O_CLOEXEC);
    irq_counts c[3];
    const int n = fd >= 0 ? irq_counts_read(fd, now, c) : 0;
    if (fd >= 0) close(fd);
    char span[2][96] = { "unavailable", "unavailable" };
    if (n == 1) snprintf(span[0], sizeof span[0], "no baseline, totals RGA %llu VOP %llu",
                         (unsigned long long)c[0].rga, (unsigned long long)c[0].vop);
    for (int i = 0; i+1 < n; i++) {
        const double s = (c[i].at - c[i+1].at) * 1e-9;
        const unsigned long long r = c[i].rga - c[i+1].rga, v = c[i].vop - c[i+1].vop;
        snprintf(span[i], sizeof span[i], "%.3fs RGA %llu (%.1f/s) VOP %llu (%.1f/s)", s, r, r/s, v, v/s);
    }
    snprintf(out, cap, "irq %s prior %s ordinary RGA 118 or 234/s VOP 59/s", span[0], span[1]);
}
#endif
