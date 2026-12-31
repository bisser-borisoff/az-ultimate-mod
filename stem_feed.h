/* SPDX-License-Identifier: GPL-3.0-only
 * Included by next-screen.c. Only the feeder reads stem state. The SDK's
 * stems_on is the audio gate, not a pad mask. Never call ctl_set or the
 * filesystem probe has_stems. Unknown images give no answer. */
#ifndef NS_STEM_FEED_H
#define NS_STEM_FEED_H
#include "ns_image.h"
#include "shared.h"
#include "stem_trace.h"
#include "prog/services.h"
#include "azmod-mod.h"
#include <sys/uio.h>
#include <stddef.h>
#include <dlfcn.h>

typedef struct {
    int (*wave)(int,const unsigned char **,int *,int *,float *);
    unsigned (*gen)(int), (*track)(int);
    int (*final)(int), (*gain)(int,int);
    int (*bound)(int,unsigned,const unsigned char **,int *,int *,long *,int *,unsigned *);
    const unsigned *enable, *ctrl, *cid, *filled;
    const unsigned char *env;
    const char *path;
    unsigned (*fx_on)(int), (*present)(int);
} stem_api;
static stem_api stem_core;

/* Official CHOICE rows are live atomic reads. On the default page the
 * core swallows the second BEAT LOOP press: PadState stays on page one
 * while g_bl_vpage2[d] gives the loop pads back to EP147. */
typedef struct {
    int page, fx;
    int (*value)(int);
    const unsigned *vpage2;
} stem_rows;
static stem_rows stem_menu;
static inline stem_rows stem_lookup(const az_core_v1 *c)
{
    if (!AZ_HAS(c,row_lookup) || !AZ_HAS(c,row_value)) return (stem_rows){0};
    return (stem_rows){.page=c->row_lookup("stem-pads-page"), .fx=c->row_lookup("stem-pads-fx"),
                       .value=c->row_value};
}
static unsigned stem_buttons(const stem_api *a, const stem_rows *r, int d, unsigned ctrl, int raw)
{
    if (raw!=3 && raw!=4) return 0; /* PadState + 1, before the LED fallback */
    if (!r->value || r->page<0 || r->fx<0 || !r->vpage2 || !a->present) return 0;
    const unsigned page=r->value(r->page), fx=r->value(r->fx);
    if (page!=(unsigned)(raw-3) || fx>1 || (!page && ns_u32(r->vpage2+d)) || (fx && !a->fx_on)) return 0;
    /* Solo follows the toggles, even when a gain knob is at zero. */
    const unsigned mask=ctrl&15, present=a->present(d);
    const unsigned lit=fx ? a->fx_on(d) : (mask & (mask-1)) ? 0 : mask;
    if (lit>15 || present>15) return 0;
    return NS_SP_ON | (page ? NS_SP_PAGE2 : 0) | (fx ? NS_SP_FX : 0) | lit |
           (present << NS_SP_PRESENT_SHIFT);
}

#ifdef __linux__
#include <fcntl.h>
#include <linux/falloc.h>
#include <sys/stat.h>
#include <unistd.h>
/* Only the feeder owns the peak storage. On tmpfs return the payload
 * after revoking its seq. Reserve it again BEFORE any mapped store:
 * ENOSPC must be a missing display, never SIGBUS in the deck program.
 * The file is replaced on Reload. Never act on the next instance. */
static struct stat stem_file;
static int stem_storage(int d, int need, int64_t now)
{
    static int released[4];
    static int64_t retry[4];
    if ((need && !released[d]) || (!need && released[d])) return 1;
    if (now < retry[d]) return 0;
    int fd=open(NS_SHM,O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    struct stat st;
    int ok=fd>=0 && !fstat(fd,&st) && st.st_dev==stem_file.st_dev && st.st_ino==stem_file.st_ino &&
        !fallocate(fd,need ? 0 : FALLOC_FL_PUNCH_HOLE|FALLOC_FL_KEEP_SIZE,
                   offsetof(ns_shared,stems)+d*sizeof(ns_stems)+offsetof(ns_stems,peak),
                   NS_PEAKS*sizeof(uint32_t));
    if (fd>=0) close(fd);
    if (ok) released[d]=!need;
    else retry[d]=now+1000000000LL;
    return ok;
}
/* Release 1.2.9. Same build ID as src/out/azstem.so.full. ctrl is
 * g_dk[d]+0x58 (the store at 0x5ce4). Verify every function belongs
 * to this image too: RTLD_DEFAULT may pick up an interposer. */
static int stem_image(struct dl_phdr_info *lib, size_t size, void *arg)
{
    (void)size;
    const char *path = lib->dlpi_name, *name = path ? strrchr(path,'/') : NULL;
    char id[41];
    if (!path || strcmp(name ? name+1 : path,"azstem.so") || !ns_build(lib,id) ||
        strcmp(id,"1065b19ce618c50ecc93981ee9d9c0d012425c2f")) return 0;
    stem_api a = {0};
#define GETTER(field, symbol, off) do { \
    void *f = dlsym(RTLD_DEFAULT,"azstem_" #symbol); \
    if (f && (uintptr_t)f == ns_segment(lib,off,4,PF_R|PF_X)) a.field = (__typeof__(a.field))f; \
} while (0)
    GETTER(wave,wave,0x16f80);
    GETTER(gen,env_gen,0x16dc0);
    GETTER(final,env_final,0x16de8);
    GETTER(gain,stem_gain,0x17270);
    GETTER(track,trackgen,0x16e48);
    GETTER(bound,track_env,0x16ec0);
    if (!a.wave || !a.gen || !a.final || !a.gain || !a.track || !a.bound) return 0;
    /* Missing pad getters must not take away the existing waves. */
    GETTER(present,present,0x16d58);
    GETTER(fx_on,stem_fx_on,0x17438);
#undef GETTER
#define DATA(field, off, bytes) do { \
    a.field = (__typeof__(a.field))ns_segment(lib,off,bytes,PF_R|PF_W); \
    if (!a.field) return 0; \
} while (0)
    DATA(enable,0x393a8,4);
    DATA(ctrl,0x39b28,3*0x3a8+4);
    DATA(cid,0x3ab88,16);
    DATA(path,0x3ba30,4*600);
    DATA(filled,0x3e8a0,16);
    DATA(env,0x36fd98,4*4*NS_PEAKS);
#undef DATA
    *(stem_api *)arg = a;
    return 1;
}
#else
static int stem_storage(int d, int need, int64_t now)
{
    (void)d; (void)need; (void)now;
    return 1;
}
#endif

typedef struct {
    unsigned load, order, cid, track, gen, final, copied, want, missed;
    int64_t progress;
} stem_job;
typedef int (*stem_read_fn)(void *,const struct iovec *,const struct iovec *,int);

static inline unsigned stem_gain_q(int gain)
{
    return gain <= 0 ? 0 : gain >= 2000 ? 512 : (unsigned)(gain*256+500)/1000;
}

/* Source path as well as content ID: different sticks reuse rekordbox
 * numbers. Both paths come from azmod_trackid_path. A full buffer can
 * be a cut path. Never attach an old decode to the next load. */
static int stem_path(const stem_api *a, int d, const ns_load *l, unsigned order,
                     unsigned load, unsigned cid, stem_read_fn readv_)
{
    ns_order p;
    char src[600];
    if (!order || ns_order_get(l,&p) != order || p.gen != load || p.phase != ID_TRACK ||
        p.tid.id != cid || !p.tid.media || cd_service((p.tid.media>>32)&31) ||
        p.oversized || p.file[0] != '/' ||
        strnlen(p.file,sizeof p.file) >= 299) return 0;
    struct iovec to = {src,sizeof src}, from = {(void *)(a->path+d*600),sizeof src};
    return !readv_(NULL,&to,&from,1) && !strncmp(src,p.file,sizeof src);
}

static int stem_source(const stem_api *a, int d, const stem_job *j, unsigned cid,
                       const unsigned char **data)
{
    int n = 0, lanes = 0;
    float pos;
    if (j->final) {
        long frames; int rate; unsigned gen;
        if (!a->bound(d,cid,data,&n,&lanes,&frames,&rate,&gen) ||
            rate != 44100 || frames <= 0 || gen != j->gen) return 0;
    } else if (!a->wave(d,data,&n,&lanes,&pos) || ns_u32(a->filled+d) < j->want) return 0;
    return n == NS_PEAKS && lanes == 4 && *data == a->env + d*4*NS_PEAKS &&
           a->gen(d) == j->gen && a->track(d) == j->track && ns_u32(a->cid+d) == cid &&
           a->final(d) == (int)j->final;
}

/* g_env is static .bss, not the freed PCM. The kernel copies only
 * published buckets into private scratch. Recheck ready, address,
 * generation, identity and final/prefix before committing any bytes.
 * Replacement first revokes the old sequence. A growing prefix appends
 * outside the visible range. No retry loop, mutex or work on audio. */
#define STEM_CHUNK 8192
static int stem_piece(const stem_api *a, int d, stem_job *j, unsigned cid,
                      ns_stems *s, stem_read_fn readv_)
{
    static uint8_t scratch[4][STEM_CHUNK]; /* feeder only */
    const unsigned char *data = NULL;
    if (!stem_source(a,d,j,cid,&data)) return 0;
    unsigned n = j->want - j->copied;
    if (n > STEM_CHUNK) n = STEM_CHUNK;
    struct iovec to[4], from[4];
    for (int k=0;k<4;k++) {
        to[k] = (struct iovec){scratch[k],n};
        from[k] = (struct iovec){(void *)(data+k*NS_PEAKS+j->copied),n};
    }
    if (readv_(NULL,to,from,4) || !stem_source(a,d,j,cid,&data)) return 0;
    for (unsigned i=0;i<n;i++) {
        unsigned v = scratch[0][i] | scratch[1][i]<<8 | scratch[2][i]<<16 | (unsigned)scratch[3][i]<<24;
        __atomic_store_n(&s->peak[j->copied+i],v,__ATOMIC_RELAXED);
    }
    j->copied += n;
    return 1;
}

static int stem_revoke(ns_stems *s, int d, int64_t now, const char *why)
{
    static unsigned slot;
    if (!__atomic_load_n(&s->mix,__ATOMIC_RELAXED)) return 0;
    int64_t at=__atomic_load_n(&s->checked,__ATOMIC_RELAXED);
    __atomic_store_n(&s->mix,0,__ATOMIC_RELEASE);
    __atomic_store_n(&s->checked,0,__ATOMIC_RELEASE);
    stem_write(NS_STEM_TRACE "feed",&slot,(stem_event){now,at,d,why});
    return 0;
}
static void stem_begin(ns_stems *s, int d, int64_t now, const char *why)
{
    stem_revoke(s,d,now,why);
    unsigned seq = ns_u32(&s->seq);
    if (!(seq & 1)) __atomic_store_n(&s->seq,seq+1,__ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&s->count,0,__ATOMIC_RELAXED);
}
static void stem_drop(ns_shared *page, int d, stem_job *j, int64_t now)
{
    if (!j->load) return;
    stem_begin(page->stems+d,d,now,"drop");
    *j=(stem_job){0};
    stem_storage(d,0,now);
}
static void stem_publish(ns_stems *s, const stem_job *j)
{
    /* A growing prefix never overwrites a published tuple. Commit the
     * suffix with count alone so an in-flight draw can finish its prefix.
     * A replacement still passes through stem_begin and a new sequence. */
    if (j->progress) {
        __atomic_store_n(&s->count,j->copied,__ATOMIC_RELEASE);
        return;
    }
    unsigned seq = ns_u32(&s->seq) | 1;
    __atomic_store_n(&s->seq,seq,__ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&s->load,j->load,__ATOMIC_RELAXED);
    __atomic_store_n(&s->track,j->track,__ATOMIC_RELAXED);
    __atomic_store_n(&s->count,j->copied,__ATOMIC_RELAXED);
    __atomic_store_n(&s->seq,seq+1 ? seq+1 : 2,__ATOMIC_RELEASE);
}

/* At most one 32 KiB piece across all four decks per feeder turn. */
static int stem_feed(const stem_api *a, ns_shared *page, int d, stem_job *j,
                     const az_deck_info *di, int64_t now, int *budget, stem_read_fn readv_)
{
    ns_stems *s = &page->stems[d];
    const ns_load *l = &page->load[d];
    const uint64_t gate = ns_gate(page,d);
    const unsigned load = gate>>32, order = ns_u32(&l->seq);
    if (load != j->load || !ns_confirmed(gate)) stem_drop(page,d,j,now);
    if (!a->wave || !a->bound || !a->gen || !a->track || !a->final || !a->gain ||
        (di && (di->loaded == 0 || di->has_stems != 1 || di->stems_on != 1)) ||
        ns_u32(a->enable) != 1) return stem_revoke(s,d,now,"disabled");
    if (!(load & NS_NATIVE) || !ns_confirmed(gate) || ns_uncertain(page,d) ||
        ns_u32(&l->retry)==load || ns_u32(&l->failed)==load || ns_u32(&l->conflict)==load ||
        !order || (order & 1)) return stem_revoke(s,d,now,"load");
    const unsigned cid = di && di->content_id ? di->content_id : j->cid;
    const unsigned track = a->track(d), gen = a->gen(d), final = a->final(d);
    const unsigned *ctrl = a->ctrl+d*(0x3a8/4);
    const unsigned mask = ns_u32(ctrl);
    if ((mask & ~15u) != 128) return stem_revoke(s,d,now,"control");
    if (!cid || !gen || !track || final > 1 || ns_u32(a->cid+d) != cid)
        return stem_revoke(s,d,now,"identity");
    if (!di || di->loaded!=1 || !di->content_id) {
        /* SDK snapshot unavailable or LoadedTrackInfo copy missed. Do
         * not refresh anything. Only bridge a missed feeder turn with
         * independent confirmation of exactly the same live source. */
        const unsigned char *data;
        const int64_t at=__atomic_load_n(&s->checked,__ATOMIC_ACQUIRE);
        if (!j->missed && at && now>=at && now-at<=50000000 && order==j->order && cid==j->cid &&
            track==j->track && gen==j->gen && final==j->final && stem_source(a,d,j,cid,&data)) {
            j->missed=1;
            return 0;
        }
        return stem_revoke(s,d,now,"sdk-miss");
    }
    if (load != j->load || order != j->order || cid != j->cid || track != j->track || gen != j->gen || final != j->final) {
        if (!stem_path(a,d,l,order,load,cid,readv_)) return stem_revoke(s,d,now,"path");
        if (load != j->load || cid != j->cid || track != j->track || gen != j->gen || final != j->final) {
            stem_begin(s,d,now,"replace");
            *j = (stem_job){.load=load,.cid=cid,.track=track,.gen=gen,.final=final};
        }
        j->order=order;
    }
    if (j->want == j->copied && (!j->progress || now-j->progress >= 500000000LL)) {
        const unsigned n = final ? NS_PEAKS : ns_u32(a->filled+d);
        if (!n || n > NS_PEAKS || n < j->copied) return stem_revoke(s,d,now,"prefix");
        j->want = n;
    }
    if (j->copied < j->want && *budget) {
        *budget = 0;
        if (!stem_storage(d,1,now) || !stem_piece(a,d,j,cid,s,readv_))
            return stem_revoke(s,d,now,"copy");
        if (j->copied == j->want) stem_publish(s,j), j->progress = now;
    }
    if (!j->progress) return 0; /* already revoked by stem_begin */
    const unsigned char *data;
    if (!stem_source(a,d,j,cid,&data)) return stem_revoke(s,d,now,"source");
    uint64_t mix = mask;
    for (int k=0;k<4;k++) {
        const int g = a->gain(d,k);
        if (g < 0 || g > 2000) return stem_revoke(s,d,now,"gain");
        mix |= (uint64_t)stem_gain_q(g) << (8+10*k);
    }
    const int raw=__atomic_load_n(&page->deck[d].pad_mode,__ATOMIC_ACQUIRE);
    mix |= (uint64_t)stem_buttons(a,&stem_menu,d,mask,raw) << 48;
    unsigned end=ns_u32(ctrl);
    if ((end & ~15u) != 128 || gen != a->gen(d) || track != a->track(d) ||
        ns_u32(a->cid+d) != cid || ns_u32(a->enable) != 1)
        return stem_revoke(s,d,now,"changed");
    /* A pad moved during the sample. Both masks are engaged, and the
     * last complete mix still has its original 50 ms deadline. */
    if (mask != end) return 0;
    j->missed=0;
    if (__atomic_load_n(&s->mix,__ATOMIC_RELAXED) != mix)
        __atomic_store_n(&s->mix,mix,__ATOMIC_RELEASE);
    __atomic_store_n(&s->checked,now,__ATOMIC_RELEASE);
    return 1;
}
#endif
