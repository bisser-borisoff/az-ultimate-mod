/* SPDX-License-Identifier: GPL-3.0-only
 * brmodel.c only. Keep the addresses from a successful MY TAG walk, never
 * its answers. Fetch the entire walk again on EACH look. The normal decoder
 * still follows every pointer, checks every length, validates names and
 * parents, and checks for overlays. If its next request differs, discard
 * the speculative tail and resume ordinary reads at that request.
 *
 * Only readers with a fault-safe transport may speculate. In particular
 * never pass last frame's addresses to a harness which uses plain memcpy. */
__attribute__((weak)) int br_batch(const br_vec *v, int n)
{
    (void)v, (void)n;
    return -1; /* no fault-safe transport linked */
}
typedef struct {
    br_vec v[BR_BATCH];
    int n;
} br_plan;
static __thread struct {
    br_plan full, quick, *active;
    int pos, ready;
    size_t used;
    unsigned char bytes[192 * 1024];
} batch;

static int batch_start(br_plan *p)
{
    if (p->n < 0) return 1;
    if (p->n) {
        const int got = br_batch(p->v, p->n);
        if (got < 0) { p->n = -1; return 1; }
        if (!got) {
            p->n = 0; /* a short read cancels this look, rediscover next time */
            return 0;
        }
    }
    batch.active = p;
    batch.pos = 0;
    batch.used = 0;
    batch.ready = p->n;
    return 1;
}
static void batch_end(int keep)
{
    if (batch.active) batch.active->n = keep ? batch.pos : 0;
    batch.active = NULL;
}
static int batch_match(const br_vec *v, int n, int names)
{
    if (n > batch.ready - batch.pos) return 0;
    const br_vec *old = batch.active->v + batch.pos;
    for (int i = 0; i < n; i++) {
        if (old[i].at != v[i].at) return 0;
        if (old[i].n != v[i].n && (!names || old[i].n > v[i].n ||
            !memchr(old[i].to, 0, old[i].n))) return 0;
    }
    for (int i = 0; i < n; i++) {
        memcpy(v[i].to, old[i].to, old[i].n);
        batch.used += old[i].n;
    }
    batch.pos += n;
    return 1;
}
static void batch_note(const br_vec *v, int n, int names)
{
    batch.ready = 0;
    for (int i = 0; i < n; i++) {
        /* Only the actual UTF-8 bytes through NUL on subsequent walks.
         * A longer string at the same address forces a fresh bounded read. */
        const unsigned char *end = names ? memchr(v[i].to, 0, v[i].n) : NULL;
        const uint32_t len = end ? (uint32_t)(end - (const unsigned char *)v[i].to) + 1 : v[i].n;
        if (batch.pos >= BR_BATCH || len > sizeof batch.bytes - batch.used) {
            batch_end(0);
            return;
        }
        batch.active->v[batch.pos++] = (br_vec){ v[i].at, batch.bytes + batch.used, len };
        batch.used += len;
    }
}
static int batch_one(uint64_t a, void *out, size_t n)
{
    if (!batch.active) return br_rd(a, out, n);
    const br_vec v = { a, out, (uint32_t)n };
    if (batch_match(&v, 1, 0)) return 1;
    const int ok = br_rd(a, out, n);
    if (ok) batch_note(&v, 1, 0);
    else batch_end(0);
    return ok;
}
static int batch_many(const br_vec *v, int n, int names)
{
    if (!batch.active) return br_rdv(v, n);
    if (batch_match(v, n, names)) return n;
    const int got = br_rdv(v, n);
    if (got == n) batch_note(v, n, names);
    else batch_end(0);
    return got;
}
