/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE
#include "film.h"
#include <stdatomic.h>
#include "msgrun.h"
#include "core_settings.h"
#include <sys/stat.h>
#pragma GCC diagnostic ignored "-Wunused-function" /* browse_map.h has more than is needed here */
#include "msg_map.h"
#include "keycode.h"
#include "msgcard.h"
#include <pthread.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
static ms_host H0;
static _Atomic int banner;
const char *ms_banner(void)
{
    int k=atomic_load(&banner);
    return k==MB_USB_HEADER ? MB_USB_WORDS : k==MB_STEMS_HEADER ? MB_STEMS_WORDS : NULL;
}
#include "fxrun.h"
#include "heardrun.h"
#include "stage_map.h"
#include "stagerun.h"
/* the BEAT FX panel, GRID ADJUST and the grids, with the looks of this thread */
static void stage_look(ea view)
{
    static sg_at_ at;
    static int64_t tried;
    static int told, closed;
    sg_now n;
    int r = 0;
    if (!view) return;
    if (at.view != view) at.ok = 0;
    static int64_t whole; /* shut and at rest, by one short look each time, and four times a second by all of it: so the panel is ready with what it has to show (CLOSED_NS) */
    const int64_t t = fxr_ns();
    if (at.ok && closed && t - whole < 250000000LL && !sg_want() && sg_closed(&at)) { sg_seen(NULL, t, 0); return; }
    closed = 0, whole = t;
    if (!at.ok) {
        if (tried && t - tried < 300000000LL) return;
        tried = t;
        if (!sg_find(view, &at)) { if (told++ == 20) H0.say("stage: the BEAT FX panel and GRID ADJUST are not where they should be: the stock ones"); return; }
    }
    for (int k = 0; k < 3 && r == 0; k++) r = sg_look_for(&at, &n, H0.S);
    if (r < 0) { at.ok = 0; return; }
    if (r) closed = !n.open && !n.grid, sg_seen(&n, t, fxd_decode(atomic_load_explicit(&g_fxr_word, memory_order_relaxed)).ch);
}
/* On the panel thread, just for a real tap on the closed tab. Its own
 * map: a delayed watcher must not lend it the previous effect. */
int sg_present(sg_now *n, int *ch)
{
    static sg_at_ a;
    char name[32];
    ea view;
    if (!br_view(name, sizeof name, &view) || strcmp(name, "WaveformView")) return 0;
    if ((!a.ok || a.view != view) && !sg_find(view, &a)) return 0;
    int r = 0;
    for (int i = 0; !r && i < 3; i++) r = sg_look(&a, n);
    if (r < 0) a.ok = 0;
    *ch = fxd_decode(atomic_load_explicit(&g_fxr_word, memory_order_relaxed)).ch;
    return r == 1;
}
#ifndef MSG_CLOCK /* a test has its own */
static int64_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
#endif
/* ---- the message as our own card ---- */
static mc_pic PIC[3];               /* one shows, one is still going to the chip, one is free */
static _Atomic int g_pic;           /* which shows, + 1; 0 none */
static _Atomic int g_upload;        /* slot the drawing thread may still read, + 1 */
static _Atomic int64_t g_pic_at;    /* the last look that had it: a thread that stands leaves no card up */
static pthread_mutex_t g_say_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_says[4][64];          /* the errors in the decks' fields, by deck */
const mc_pic *ms_card(void)
{
    const int k = atomic_load_explicit(&g_pic, memory_order_acquire);
    return k && ms() - atomic_load(&g_pic_at) < MSG_BLIND ? &PIC[k - 1] : NULL;
}
/* One writer and one GL reader. Keep the last pin until the reader takes another.
 * Publication, pin and recheck are sequentially consistent. Either the writer sees
 * the pin or the reader sees the change before touching any bytes of the slot. */
const mc_pic *ms_upload(void)
{
    int k;
    do {
        k = atomic_load(&g_pic);
        if (!k) return NULL;
        atomic_store(&g_upload, k);
    } while (atomic_load(&g_pic) != k);
    return ms() - atomic_load(&g_pic_at) < MSG_BLIND ? &PIC[k - 1] : NULL;
}
static int free_slot(int showing)
{
    const int held = atomic_load(&g_upload);
    int k = 0;
    while (k + 1 == showing || k + 1 == held) k++;
    return k;
}
static _Atomic uint32_t g_no;       /* ms_stock() */
void ms_stock(uint32_t n) { atomic_store(&g_no, n); }
static uint32_t g_says_gen[4];
static const ns_shared *g_says_page;
static int64_t four_footer_at;
static int current_error(int deck, char out[64])
{
    if (g_says_page && ns_generation(g_says_page, deck) == g_says_gen[deck]) memcpy(out, g_says[deck], 64);
    else out[0] = 0;
    return out[0] != 0;
}
int ms_error(int deck, char out[64])
{
    pthread_mutex_lock(&g_say_mu);
    int has = current_error(deck & 3, out);
    pthread_mutex_unlock(&g_say_mu);
    return has;
}
void ms_footer(int deck, char out[64], char other[64])
{
    pthread_mutex_lock(&g_say_mu);
    current_error(deck & 3, out);
    if (four_footer_at && ms()-four_footer_at < MSG_BLIND)
        current_error((deck & 3)^2, other);
    else other[0]=0;
    pthread_mutex_unlock(&g_say_mu);
}
int ms_card_of(uint64_t box, uint32_t sum, mc_pic *o)
{
    mb_box b;
    const int r = mb_read(box, &b);
    if (r != MB_OURS || mb_sum(&b) != sum) return r == MB_STOCK ? 0 : -1;
    o->box = box, o->touch = b.touch;
    FILM(film_message(1, sum, b.n, b.line, mb_kind(&b), -1));
    return mc_draw(o, b.n, (const char (*)[MB_LEN])b.line, mb_kind(&b), -1);
}
/* what the looks at the box say: saw as it is for the window. Ours: as if there were none, and the card is up */
static int card(const ns_shared *S, const ms_what *w, int64_t t, int saw, const mb_tempo *tempo)
{
    static mb_box had;
    static int ok, now, lines;
    static uint32_t count;
    if (saw == MS_UNSURE || saw == MSG_NOVIEW) { if (now) atomic_store(&g_pic_at, t); return saw; } /* no look: what was there holds (msgsm.h says how long) */
    if (saw != MS_WHOLE || !w->box || S->whole != 1) { had.at = 0, now = 0, atomic_store(&g_pic, 0); return saw; }
    mb_box b;
    const int r = mb_read(w->box, &b);
    if (r == MB_UNSURE) { if (now) atomic_store(&g_pic_at, t); return MS_UNSURE; }
    if (r == MB_OURS && memcmp(&b, &had, sizeof b)) {
        had = b;
        const int k = free_slot(now);
        PIC[k].n = 0;
        const int deck = mb_tempo_deck(tempo, b.rec, t);
        if ((ok = mc_draw(&PIC[k], b.n, (const char (*)[MB_LEN])b.line, mb_kind(&b), deck))) {
            PIC[k].box = b.at, PIC[k].touch = b.touch;
            if (!++count) count = 1;
            PIC[k].n = count, now = k + 1;
            FILM(film_message(0, count, b.n, b.line, mb_kind(&b), deck));
        }
        if (lines++ < 200) H0.say("message: %s, lines %d, deck %d", ok ? "our card" : "letters that we do not have", b.n, deck + 1);
    }
    if (r == MB_OURS && ok && atomic_load(&g_no) == count) ok = 0, H0.say("message: a touch on our card could not close it");
    if (r != MB_OURS || !ok) { if (r != MB_OURS) had.at = 0; now = 0, atomic_store(&g_pic, 0); return MS_WHOLE; }
    atomic_store(&g_pic_at, t), atomic_store(&g_pic, now);
    return w->strip ? MS_STRIP : MS_NONE;
}
/* The core's hide mask is private. A non-empty native label is the
 * permission to show this deck's own metadata, including a filename.
 * Keep that permission through Browse, never across a load. */
/* The cards and list can start before this thread. */
static _Atomic int privacy_on = 1, numeric;
static _Atomic uint64_t titled[4], detached[4];
int ms_detached(int d, uint32_t gen)
{
    return gen && atomic_load(&detached[d]) == 1 + (uint64_t)gen;
}
int ms_private(int d)
{
    const int privacy=atomic_load(&privacy_on);
    if (privacy < 0) return 1;
    if (!privacy) return 0;
    uint64_t allowed = atomic_load(&titled[d]);
    return !allowed || allowed != 1 + (uint64_t)ns_generation(H0.S, d) || ns_uncertain(H0.S,d);
}
int ms_numeric(void) { return atomic_load(&numeric); }

/* EP147 2.00, extras.c pl_field: the Component base is +0x2d8.
 * Follow actual layout, including Compact and Phase. When the four
 * fields are not laid out, use the saved preference. */
static int native_order(ea view, int fallback)
{
    static const int offset[4] = {0x3f0,0x3f8,0x418,0x420};
    ea field[4], vt[4], component[4];
    int y[4];
    struct sm_vec v[12];
    for (int d=0; d<4; d++) v[d]=(struct sm_vec){view+offset[d], &field[d], 8};
    if (!sm_rdv(v,4)) return fallback;
    for (int d=0; d<4; d++) {
        ea a = field[d];
        if (a < 0x10000 || a >= (1ull<<48) || (a & 7)) return fallback;
        v[d*3]=(struct sm_vec){a, &vt[d], 8};
        v[d*3+1]=(struct sm_vec){a+0x2d8, &component[d], 8};
        v[d*3+2]=(struct sm_vec){a+0x2d8+0x24, &y[d], 4};
    }
    if (!sm_rdv(v,12)) return fallback;
    for (int d=0; d<4; d++)
        if (vt[d]!=0x2eee3c8 || component[d]!=0x2eee650 || y[d]<0 || y[d]>=800) return fallback;
    if (y[0]<y[1] && y[1]<y[2] && y[2]<y[3]) return 1;
    if (y[2]<y[0] && y[0]<y[1] && y[1]<y[3]) return 0;
    return fallback;
}
static void extras_look(ea view, int64_t t)
{
    static int64_t next;
    static core_settings settings;
    static struct stat previous;
    if (t < next) return;
    next = t + 250;
    struct stat st;
    if (!stat(CONF, &st) && (st.st_ino != previous.st_ino || st.st_mtime != previous.st_mtime) &&
        core_settings_read(&settings)) {
        previous = st;
        if (settings.privacy && !atomic_load(&privacy_on))
            for (int i=0; i<4; i++) atomic_store(&titled[i], 0);
        if (settings.privacy >= 0) atomic_store(&privacy_on, settings.privacy);
    }
    const int four = __atomic_load_n(&H0.S->decks, __ATOMIC_ACQUIRE)==4;
    atomic_store(&numeric, view && four ? native_order(view, settings.straight) : settings.straight);
}

/* the decks' errors: those that have a card of ours are drawn on it; what is left goes to the stock screen as before (msgsm.h). Its words, "" none */
/* Bracket the field walk with the stock screen's layout. A label in
 * the left field belongs to its then owner, even if the LEDs change. */
typedef struct { ea view; uint64_t layout; uint32_t gen[4]; int64_t at; } field_read;
static uint64_t field_layout(const ns_shared *s, ea view)
{
    uint32_t mode, lr[2];
    ea shown;
    if (!br_u32(view + HM_MODE, &mode) || mode > 2 || !br_u64(view + 0x210, &shown) ||
        shown < 0x10000 || !br_rd(shown + 0xf0, lr, sizeof lr) || lr[0] > 3 || lr[1] > 3) return 0;
    return ns_picture(NS_WAVE, 0, ns_layout_for(s, 2 + mode, lr[0], lr[1]));
}
static field_read field_begin(const ns_shared *s, ea view)
{
    field_read f = { .view = view, .at = ms() };
    for (int i = 0; i < 4; i++) f.gen[i] = ns_generation(s, i);
    f.layout = field_layout(s, view);
    if (!ns_fits(s, f.layout)) f.layout = 0;
    return f;
}
static field_read footer_begin(const ns_shared *s)
{
    field_read f = { .at = ms() };
    int side[2], master[2];
    ns_lights(s,side,master);
    f.layout = ns_picture(NS_WAVE, 0, ns_layout_for(s, __atomic_load_n(&s->decks,__ATOMIC_ACQUIRE),side[0],side[1]));
    for (int i=0;i<4;i++) f.gen[i] = ns_generation(s,i);
    return f;
}
#define OLD_WORDS 1500
static int errors(ns_shared *S, const ms_what *w, char rest[64], const field_read *f)
{
    char o[4][64];
    if (!f->layout || (f->view && field_layout(S, f->view) != f->layout) ||
        ms() - f->at > 64 || !ns_fits(S, f->layout)) return 0;
    const int four = f->view && ns_small(ns_decks(f->layout)), left = ns_side(f->layout, 0), right = ns_side(f->layout, 1);
    if (f->view && !!w->four != four) return 0;
    memset(o, 0, sizeof o), rest[0] = 0;
    unsigned seen = 0;
    for (int i = 0; i < 4; i++) {
        if (!(w->seen & (1<<i)) && !w->says[i][0]) continue;
        const int d = w->four ? i : i ? right : left;
        if ((d & 1) != (i & 1) || f->gen[d] != ns_generation(S,d)) return 0;
        seen |= 1u<<d;
        memcpy(o[d], w->says[i], 64);
    }
    pthread_mutex_lock(&g_say_mu);
    g_says_page = S;
    four_footer_at = !f->view && w->four ? f->at : 0;
    for (int i = 0; i < 4; i++) {
        /* A footer has no title labels. Preserve only this load's permission. */
        if (f->view && atomic_load(&privacy_on))
            atomic_store(&titled[i], (seen & w->titled & (1u << i)) ? 1 + (uint64_t)f->gen[i] : 0);
        if (!(seen & (1u<<i))) continue;
        if (f->view && (w->icons & (1u<<i)))
            atomic_store(&detached[i], (w->detached & (1u<<i)) ? 1 + (uint64_t)f->gen[i] : 0);
        /* The words may still be those of the load before: right after a missing file a good track was taken for a failed one, and its
         * deck stood as "Not loaded" while it played (the real EP147 in the emulator, 6 of 12 tries, 2026-12-28). So the same words with a
         * new load count only once the field was seen without them, or when they stay for OLD_WORDS ms and no sound has come. */
        static uint8_t old_words[4];
        static int64_t load_at[4], clear_at[4];
        const int is = !strncmp(o[i], "E-83", 4), same = !strcmp(o[i], g_says[i]);
        const uint64_t gate = ns_gate(S, i);
        if (f->gen[i] != g_says_gen[i]) old_words[i] = is && same, load_at[i] = ms();
        else if (!is || !same) old_words[i] = 0;
        if (f->view && f->gen[i] && is && (!old_words[i] || (!(gate & NS_SOUND) && ms() - load_at[i] >= OLD_WORDS)))
            __atomic_store_n(&S->load[i].failed, f->gen[i], __ATOMIC_RELEASE);
        /* taken for failed, but the deck itself says nothing of the kind any more: the feeder looks again (identity.h) */
        if (is || !f->view || (gate & 255) != ID_FAILED) clear_at[i] = 0;
        else if (!clear_at[i]) clear_at[i] = ms();
        else if (ms() - clear_at[i] >= 300) __atomic_store_n(&S->load[i].failed, NS_NOT_FAILED, __ATOMIC_RELEASE);
        memcpy(g_says[i], o[i], 64);
        g_says_gen[i] = f->gen[i];
    }
    pthread_mutex_unlock(&g_say_mu);
    return 1;
}
/* Q is per PlayerInfoState. The single ERP lamp has no such owner.
 * The low bit of time is the choice being shown. Bits 1..2 remember
 * the last native value + 1. Only a native change replaces a tap. */
static _Atomic int g_quantize[4], g_time[4];
int ms_quantize(int d) { return atomic_load(&g_quantize[d]) - 1; }
int ms_remain(int d) { return atomic_load(&g_time[d]) & 1; }
void ms_toggle_time(int d) { atomic_fetch_xor(&g_time[d], 1); }
static void time_seen(int d, int on)
{
    int old = atomic_load(&g_time[d]);
    while ((old >> 1) != on + 1) {
        const int next = ((on + 1) << 1) | (old == 1 ? 1 : on);
        if (atomic_compare_exchange_weak(&g_time[d], &old, next)) break;
    }
}
#define Q_PERIOD 60
#define Q_HOLD 2000
static int address_ok(ea a) { return a >= 0x10000 && a < (1ull << 48) && !(a & 7); }
/* EP147 2.00: DeckStateInfo +1040 owns CueState (2137994).
 * Its first shared_ptr is CurrentCues, +10 is MemoryCues (20ed1a0).
 * 20d7738 indexes the live records by kind 1..8. The screen at
 * 1f5a148 checks kind and set, takes position in ms, loop and the
 * resolved JUCE colour. The jog does the same at 216b2d0.
 * A gather of the eight slots twice catches a bank edit mid-copy. */
typedef struct { uint8_t bytes[8][0x88]; } ms_records;
void ms_cues(int d, ns_bank *out, int64_t since)
{
    static ns_bank_hold banks[4]; /* cards thread */
    if (!H0.S) { *out = (ns_bank){.checked=1}; return; }
    ns_bank_paint(H0.S, d, ms(), since, out, banks+d);
}
static void cue_look(const ea ds[4], const ea cue[4], const uint64_t gate[4], const uint32_t order[4], int64_t t)
{
    struct sm_vec v[28];
    ea vt[4], current[4] = {0}, ctrl[4], tag[4], owner[4], again[4];
    ms_records a[4], b[4];
    ns_bank result[4] = {0};
    int n = 0;
    for (int d=0; d<4; d++) if (address_ok(cue[d]) && (!gate[d] || ns_confirmed(gate[d]))) {
        v[n++] = (struct sm_vec){cue[d]-16,&vt[d],8};
        v[n++] = (struct sm_vec){cue[d],&current[d],8};
        v[n++] = (struct sm_vec){cue[d]+8,&ctrl[d],8};
    }
    if (!n || !sm_rdv(v,n)) goto done;
    n = 0;
    for (int d=0; d<4; d++) {
        ea c = current[d];
        if (!address_ok(c) || ctrl[d] != c-16 || vt[d] != 0x31a1198) { current[d] = 0; continue; }
        v[n++] = (struct sm_vec){c-16,&tag[d],8};
        v[n++] = (struct sm_vec){c+0x150,&a[d],sizeof a[d]};
        v[n++] = (struct sm_vec){c+0x150,&b[d],sizeof b[d]};
        v[n++] = (struct sm_vec){cue[d],&again[d],8};
        v[n++] = (struct sm_vec){ds[d]+0x1040,&owner[d],8};
    }
    if (!n || !sm_rdv(v,n)) goto done;
    /* A record changed between the two copies. Repeat the gather once,
     * including both owner checks, before declaring a pad absent. */
    for (int d=0; d<4; d++) if (current[d] && memcmp(&a[d],&b[d],sizeof a[d])) {
        if (!sm_rdv(v,n)) goto done;
        break;
    }
    for (int d=0; d<4; d++) {
        if (!current[d] || tag[d] != 0x3188290 || owner[d] != cue[d] || again[d] != current[d] ||
            ns_gate(H0.S,d) != gate[d] || ns_uncertain(H0.S,d)) continue;
        result[d].checked = 1;
        for (int i=0; i<8; i++) {
            const uint8_t *r = a[d].bytes[i];
            int64_t pos;
            uint32_t kind, rgb;
            memcpy(&kind,r+12,4), memcpy(&pos,r+0x30,8), memcpy(&rgb,r+0x75,4);
            if (memcmp(r,b[d].bytes[i],0x79) || kind != (unsigned)i+1 || r[0x10] != 1 ||
                pos < -600000 || pos > 36000000 || r[0x38] > 1 || r[0x74] > 1) continue;
            const int loop = r[0x38] || r[0x74];
            /* EP147 20ec034 and 20ec828: end in ms, +68 is duration.
             * The loop icon alone (+74) does not establish an end. */
            int64_t end;
            memcpy(&end, r+0x58, 8);
            if (r[0x38] && end > pos && end > 0 && end <= 36000000)
                result[d].end_ms[i] = (int32_t)end;
            result[d].pad[i] = (ns_pad){(int32_t)pos, rgb & 0xffffff, loop, 1};
        }
    }
done:
    for (int d=0; d<4; d++)
        ns_bank_put(&H0.S->bank[d], &result[d], gate[d], order[d], result[d].checked ? t : 0);
}
/* KeyWidget already accounts for key sync, manual shift and the tempo
 * fader with MT off. Sample alongside Q even when Browse owns the glass,
 * independently of whether it is safe to press a control. */
static _Atomic uint64_t sounding[4];
int ms_key(int d, int *sync, int *mt_off)
{
    uint64_t w=atomic_load(&sounding[d]);
    if (!w || !H0.S || (w>>32)!=ns_generation(H0.S,d) || ns_uncertain(H0.S,d)) w=0;
    if (sync) *sync=(int)(w>>5 & 1);
    if (mt_off) *mt_off=(int)(w>>6 & 1);
    return (int)(w & 31);
}
static void key_look(ea wave, const ea ds[4], const uint64_t gate[4])
{
    uint32_t mode = 0;
    const int ok = wave && br_u32(wave+WV_MODE,&mode) && mode<=2;
    const int four = mode==2;
    const ea field = ok ? sm_tray_field(wave,four) : 0;
    for (int d=0;d<4;d++) {
        char label[16]="";
        uint64_t w=0;
        if (field && ds[d] && (!gate[d] || ns_confirmed(gate[d])) &&
            sm_key_label(sm_deck_panel(field,d,four),four,label)) {
            int k=br_key_of(label);
            ea state=sm_ptr(ds[d]+DS_KEY);
            /* Two bytes, as the real EP147 has them (the emulator, 2026-12-29): an ordinary deck 1 1, key shift 1 1, KEY SYNC 1 0,
             * MASTER TEMPO off 0 0. The second alone made every ordinary key green and the synced one white. */
            uint8_t kept[2]={0,0};
            const int read_ok=state && br_rd(state+0xa0,kept,2);
            const int sync=read_ok && kept[0]==1 && kept[1]==0;
            const int mt_off=read_ok && kept[0]==0 && kept[1]==0;
            if (k && gate[d]==ns_gate(H0.S,d) && !ns_uncertain(H0.S,d))
                w=(gate[d] & 0xffffffff00000000ull) | (unsigned)k | ((unsigned)sync<<5) | ((unsigned)mt_off<<6);
        }
        atomic_store(&sounding[d],w);
    }
}
static void quantize_look(ea view, int64_t t)
{
    static int64_t next, good[4];
    static ea last_view, owner[4], source[4];
    static int told;
    if (view == last_view && t < next) return;
    next = t + (view ? Q_PERIOD : 250);
    last_view = view;
    /* WaveformView is registered even in Browse. */
    const ea wave = view ? (br_is(view, VT_WAVEVIEW) ? view : 0) : wave_view();
    const ea mgr = wave ? sm_ptr(wave + WV_MGR) : 0;
    ea ds[4] = {0}, cue[4] = {0};
    uint64_t gate[4];
    uint32_t order[4];
    struct sm_vec v[4];
    for (int d = 0; d < 4; d++) v[d] = (struct sm_vec){mgr + d*16, &ds[d], 8};
    if (!mgr || !sm_rdv(v, 4)) memset(ds, 0, sizeof ds);
    int known = 0;
    for (unsigned d = 0; d < 4; d++) {
        ea block, q = 0, time = 0, vt;
        uint32_t deck;
        uint8_t on;
        order[d] = ns_u32(&H0.S->load[d].seq);
        gate[d] = ns_gate(H0.S,d);
        /* Gather Q, time and the cue owner together. The key labels
         * below are separate and only read for identified decks. */
        const struct sm_vec pair[] = {{ds[d]-16,&block,8}, {ds[d],&deck,4},
            {ds[d]+DS_QUANTIZE,&q,8}, {ds[d]+DS_REMAIN,&time,8}, {ds[d]+0x1040,&cue[d],8}};
        const int ok = address_ok(ds[d]) && sm_rdv(pair, 5) && block == 0x31a3270 && deck == d;
        if ((ds[d] && (ds[d] != owner[d] || !ok)) || (ok && q && q != source[d]) || !wave)
            atomic_store(&g_quantize[d], 0);
        if (!ok) cue[d] = ds[d] = 0;
        if (ok) owner[d] = ds[d], source[d] = q ? q : source[d];
        const struct sm_vec qs[] = {{q,&vt,8}, {q+0xbc,&on,1}};
        if (ok && address_ok(q) && sm_rdv(qs, 2) && vt == VT_QUANTIZE && on < 2)
            atomic_store(&g_quantize[d], on + 1), good[d] = t;
        else if (t - good[d] > Q_HOLD) atomic_store(&g_quantize[d], 0);
        known |= atomic_load(&g_quantize[d]) != 0;
        const struct sm_vec ts[] = {{time,&vt,8}, {time+0xb0,&on,1}};
        if (ok && address_ok(time) && sm_rdv(ts, 2) && vt == 0x31985c8 && on < 2) time_seen(d, on);
    }
    cue_look(ds,cue,gate,order,t);
    key_look(wave,ds,gate);
    if (known && told != 1) told = 1, H0.say("quantize: read in the deck program");
    if (!known && view && told != 2 && t - good[0] > 10000) told = 2, H0.say("quantize: not readable, unknown");
}
/* one look, at t: what holds for the window */
static msg_sm messages;
static int turn_at(int64_t t)
{
    static mb_tempo tempo;
    static int was, lines;
    static unsigned turn;
    static int64_t since, asked;
    static char error[64];
    ns_shared *S = H0.S;
    char name[32];
    ea view = 0;
    ms_what w;
    int saw = MSG_NOVIEW;
    static ea last_view, last_vt;
    static int field_bad, native, page_box;
    int wave = 0;
    memset(&w, 0, sizeof w);
    if (H0.asks()) asked = t;
    uint64_t vt;
    if (br_view(name, sizeof name, &view) && br_u64(view, &vt)) {
        const int looks = turn++ % 4 == 0 || last_view != view || last_vt != vt ||
                          !messages.last || t - messages.last >= MSG_BLIND;
        last_view = view, last_vt = vt;
        wave = !strcmp(name, "WaveformView");
        extras_look(wave && vt == VT_WAVEVIEW ? view : 0, t);
        if (!wave) {
            /* Normally every fourth turn. While a question owns the page,
             * check for the close at the list reader's cadence. */
            if (!looks && !messages.blind && !page_box) return was;
            field_read f = footer_begin(S);
            if (vt != VT_WAVEVIEW && vt >= EP_LO && vt < EP_HI)
                saw = ms_read(view, 0, 1, &w);
            if (saw >= 0 && !w.gap && !w.native && w.seen && !errors(S, &w, error, &f)) w.gap = MSG_NOVIEW;
            page_box = w.vt == MV_BOX;
        } else if (vt == VT_WAVEVIEW) {
            const int deep = looks || field_bad;
            if (S->whole == 1) mb_tempo_look(&tempo, view, t), stage_look(view);
            field_read f = { 0 };
            if (deep && S->whole == 1) f = field_begin(S, view);
            saw = ms_read(view, (asked && t - asked < 300 ? MO_EJECT : 0) | (S->whole == 1 && !sg_grid_ours() ? 0 : MO_GRID),
                          deep ? 1 + (atomic_load(&privacy_on) > 0) : 0, &w);
            if (deep) {
                if (saw >= 0 && !w.gap && !w.native && S->whole == 1 && !errors(S, &w, error, &f)) w.gap = MSG_NOVIEW;
                field_bad = saw < 0 || w.gap;
                if (!field_bad) native = w.native;
            }
            if (native && !field_bad && saw >= 0) saw = MS_WHOLE, w.box = 0;
        }
        quantize_look(wave ? view : 0, ms());
    }
    if ((saw < 0 || w.gap || (wave && w.native)) && atomic_load(&privacy_on))
        for (int i=0; i<4; i++) atomic_store(&titled[i],0);
    /* A real warning without a verified owner belongs on stock. */
    if (w.gap && w.deck) saw = MS_WHOLE, w.box = 0;
    /* A partial look at a strip says nothing about a card beside it. */
    if (w.gap && saw != MS_WHOLE) saw = w.gap;
    const int raw = saw;
    saw = card(S, &w, t, saw, &tempo);
    if (w.gap && saw >= 0 && saw != MS_WHOLE) saw = w.gap;
    if (!wave && saw < 0) saw = MSG_NOVIEW;
    const int is = msg_view(&messages, t, wave, saw, w.strip, error);
    if (is == MS_WHOLE && saw < 0) atomic_store(&g_pic, 0); /* nothing sure for too long: the stock screen, without a card on the way */
    const int header = is==MS_STRIP && !w.gap && (!wave || w.header==MB_STEMS_HEADER) ? w.header : 0;
    const int changed = atomic_exchange(&banner,header)!=header;
    __atomic_store_n(&S->msg_banner,wave && header==MB_STEMS_HEADER,__ATOMIC_RELEASE);
    if (is==MS_STRIP && (!wave || header) && (changed || is!=was))
        H0.say("message: %s", header==MB_USB_HEADER ? "USB removal header" :
            header==MB_STEMS_HEADER ? "Make Stems header" :
            header==MB_MOVE_HEADER ? "held playlist row" : "native header only");
    else if (is != was && lines++ < 200) {
        if (is) H0.say("message: %s; vt %llx at %d,%d %dx%d", saw < 0 ? "one may be up, the screen cannot be read" : is == MS_STRIP ? "a warning in the strip: our top gives way" : "the stock screen shows it",
            (unsigned long long)w.vt, w.x, w.y, w.w, w.h);
        else H0.say("message: gone after %lld ms", (long long)(t - since));
    }
    if (is && !was) since = t;
    /* a finger of way A goes to the stock screen itself: with a box there, also one that is a card of ours, it would only close it */
    hr_look(S, wave && raw != MSG_NOVIEW ? view : 0, !wave && raw != MSG_NOVIEW, !is && saw == MS_NONE && !atomic_load(&g_pic), H0.say);
    return was = is;
}
static void publish_message(ns_shared *S, int is)
{
    static int64_t published;
    /* Only the page gate may bridge this miss. Keep the actual time
     * of the last observation intact for every other consumer. */
    const int gap=messages.page && messages.blind && is!=MS_WHOLE &&
        (__atomic_load_n(&S->br_view,__ATOMIC_ACQUIRE)==4 || __atomic_load_n(&S->msg_gap,__ATOMIC_ACQUIRE));
    if (gap) {
        if (!__atomic_exchange_n(&S->msg_gap,1,__ATOMIC_ACQ_REL)) ns_revoke(S,fxr_ns());
        const uint8_t beat=__atomic_load_n(&S->msg_beat,__ATOMIC_RELAXED);
        __atomic_store_n(&S->msg_beat,(uint8_t)(beat==255 ? 1 : beat+1),__ATOMIC_RELEASE);
        if (is==MS_STRIP) __atomic_store_n(&S->msg,MS_STRIP,__ATOMIC_RELEASE);
        return;
    }
    const int64_t observed = messages.last;
    const int fresh = observed && observed != published && ms() - observed < MSG_BLIND;
    if (fresh || is == MS_WHOLE) {
        if ((__atomic_load_n(&S->msg,__ATOMIC_ACQUIRE) == MS_WHOLE) != (is == MS_WHOLE))
            ns_revoke(S, fxr_ns());
        __atomic_store_n(&S->msg, (uint8_t)is, __ATOMIC_RELEASE);
        if (fresh) {
            published = observed;
            __atomic_store_n(&S->msg_sample, observed * 1000000LL | is, __ATOMIC_RELEASE);
            const uint8_t beat = __atomic_load_n(&S->msg_beat,__ATOMIC_RELAXED);
            __atomic_store_n(&S->msg_beat, (uint8_t)(beat == 255 ? 1 : beat + 1), __ATOMIC_RELEASE);
        } else __atomic_store_n(&S->msg_sample, 0, __ATOMIC_RELEASE);
        if (__atomic_load_n(&S->msg_gap,__ATOMIC_ACQUIRE)) {
            ns_revoke(S,fxr_ns());
            __atomic_store_n(&S->msg_gap,0,__ATOMIC_RELEASE);
        }
    } else if (is == MS_STRIP && __atomic_load_n(&S->msg,__ATOMIC_ACQUIRE) == MS_NONE && published) {
        /* A partial look can raise severity, never advance time or beat. */
        __atomic_store_n(&S->msg, MS_STRIP, __ATOMIC_RELEASE);
        __atomic_store_n(&S->msg_sample, published * 1000000LL | MS_STRIP, __ATOMIC_RELEASE);
    }
}
static void *run(void *u)
{
    (void)u;
    ns_shared *S = H0.S;
    setpriority(PRIO_PROCESS, 0, 0); /* this thread only, as the reader of Browse */
    while (!__atomic_load_n(H0.quit, __ATOMIC_RELAXED)) {
        /* pr_finger: the mod knows this firmware's memory */
        if (!__atomic_load_n(&S->pr_finger, __ATOMIC_RELAXED)) { atomic_store(&g_pic, 0), __atomic_store_n(&S->msg_beat, 0, __ATOMIC_RELEASE); usleep(200000); continue; }
        fxr_look(H0.say);
        const int is = turn_at(ms());
        publish_message(S, is);
        usleep(16000);
    }
    return NULL;
}
int ms_start(const ms_host *h)
{
    pthread_t t;
    H0 = *h;
    /* The companion owns the bank from startup. Until its
     * first verified sample, neither pads nor Pilot can use saved cues. */
    for (int d=0; d<4; d++)
        ns_bank_put(&H0.S->bank[d], &(ns_bank){0}, 0, 0, 0);
    core_settings initial = {.privacy=-1};
    core_settings_read(&initial);
    atomic_store(&privacy_on, initial.privacy);
    atomic_store(&numeric, initial.straight);
    if (pthread_create(&t, NULL, run, NULL)) return -1;
    pthread_detach(t);
    return 0;
}
