/* SPDX-License-Identifier: GPL-3.0-only
 * Included by press.c. SOURCE tabs and both LOAD buttons.
 * Each destination acts on down. There is no queue of follow-up clicks. */
#if BR_SOURCE
__attribute__((weak)) int br_src_look(uint64_t id, br_model *m);

static int src_live(const ns_contact *c)
{
    const int64_t t=now();
    return ns_live_contact(S,c->at) && !quits() && !atomic_load(&g_off) && !atomic_load(&g_dry) &&
        t>=c->at && t-c->at<150*MS && t-__atomic_load_n(&S->beat_ns,__ATOMIC_ACQUIRE)<1000*MS &&
        ns_u32(&S->touch.ready) && ns_u32(&S->touch.relay) && __atomic_load_n(&S->pr_finger,__ATOMIC_ACQUIRE) &&
        fg_get(S).n==fg_of(c->word).n && ns_inner_ready(S,c->id,t);
}
/* After the last press lock. Compare the entire fresh page with the
 * painted offer, then the actual hit under the pointer. No retries. */
static int src_final(const ns_contact *c)
{
    const fg_now f=fg_of(c->word);
    const src_point p=src_destination(&B.source,f.x,f.y);
    int x,y,down;
    mouse m;
    return p.button && src_live(c) && IO->where(&x,&y,&down)==1 && !down && x==p.x && y==p.y &&
        br_src_look(c->id,&B) && src_destination(&B.source,f.x,f.y).button==p.button &&
        look_mouse(&m) && m.under==p.button && m.x==x && m.y==y &&
        !((m.buttons|m.others)&SM_FINGER) && src_live(c);
}
static void src_press(const ns_contact *c)
{
    const fg_now f=fg_of(c->word);
    if (!br_src_look || !f.down || !src_live(c) || !br_src_look(c->id,&B)) return;
    const src_point p=src_destination(&B.source,f.x,f.y);
    mouse m;
    if (!p.button || !IO->open() || !look_mouse(&m) || ((m.buttons|m.others)&SM_FINGER) || !src_live(c)) return;
    uint32_t was=m.count;
    if (!IO->move(p.x-1,p.y) || !IO->move(p.x,p.y)) return;
    while (src_live(c)) {
        if (!look_mouse(&m) || ((m.buttons|m.others)&SM_FINGER)) return;
        if (m.count!=was && m.x==p.x && m.y==p.y) break;
        IO->nap(1000);
    }
    /* The offered identity includes the enabled button, the view, both
     * focus positions, media IDs, root, ordered providers and all panes. */
    if (!src_live(c) || m.under!=p.button) return;
    const int64_t checked=now();
    R_id=c->id;
    g_pressed=0;
    g_mt_down=5; /* same bounded, rescued stroke as a MY TAG switch */
    src_landing=c;
    int ok=press_down(-1,0,checked);
    src_landing=NULL;
    g_mt_down=0;
    if (g_pressed) {
        const int64_t start=now();
        while (ok && now()-start<50*MS && !quits() && !atomic_load(&g_off) &&
               __atomic_load_n(&S->pr_down,__ATOMIC_ACQUIRE)==5) {
            /* The grant normally changes immediately. Only release our
             * own button. Never move or send a second down into that pane. */
            if (!look_mouse(&m) || (m.others&SM_FINGER) || !offered() ||
                ((m.buttons&SM_FINGER) && now()-start>=40*MS)) break;
            IO->nap(1000);
        }
        let_go(0);
    }
    R_id=0;
}
#endif
