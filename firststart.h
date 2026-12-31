/* SPDX-License-Identifier: GPL-3.0-only
 * next-screen.c, UI thread. The UI alone reads settings and saves OK.
 * The renderer owns the picture and confirms it independently. */
#ifndef NS_FIRSTSTART_H
#define NS_FIRSTSTART_H
static struct {
    int pending, menu, spent, done;
    unsigned saved, face, gen, layout, options;
    uint64_t gate[4];
    uint32_t track[4], play[4];
    int64_t guard;
} s_welcome;
static inline int fi_row(const az_core_v1 *api,const char *key)
{
    int h=api->row_lookup(key);
    return h>=0 && api->row_value(h)==1;
}
static inline unsigned fi_options(const az_core_v1 *api)
{
    if (!AZ_HAS(api,row_lookup) || !AZ_HAS(api,row_value)) return 0;
    unsigned on=0;
    for (unsigned i=0;i<5;i++) if (fi_row(api,fi_rows[i].key)) on|=1u<<i;
    if (on&FI_OVERLAY) {
        static const char *const numbers[]={"overlay-fps","overlay-cpu-temp","overlay-cpu-usage","overlay-cpu-clock","overlay-ram"};
        for (int i=0;i<5;i++) if (fi_row(api,numbers[i])) return on;
        on&=~FI_OVERLAY;
    }
    return on;
}
static void review_fill(void *d,int x,int y,int w,int h,uint32_t c)
{
    C->fill_rect(d,x,y,w,h,c);
}
static int review_image(void *d,int x,int y,const unsigned char *src,int w,int h)
{
    return C->draw_image(d,x,y,src,w,h);
}
static unsigned first_options(void) { return fi_options(C); }

static void first_review(az_draw *d,az_rect a,void *user)
{
    (void)user;
    fi_paint p={d,review_fill,review_image,0};
    unsigned on=first_options();
    fi_fill(&p,a.x,a.y,a.w,a.h,0x101217);
    int x=a.x+16, y=a.y+30;
    fi_text(&p,x,y,fi_22b,FI_WHITE,on?"Recommended to switch off":"No listed extras are on");
    int n=__builtin_popcount(on);
    if (!n) return;
    int pitch=(a.h-48)/n;
    if (pitch>96) pitch=96;
    for(int i=0;i<5;i++) if (on>>i&1) {
        char place[32];
        snprintf(place,sizeof place,"in %s",fi_rows[i].where);
        const fi_glyph *f=pitch>=58?fi_22b:fi_19;
        fi_fill(&p,x,y+12,a.w-32,1,FI_LINE);
        fi_text(&p,x,y+12+(pitch>=58?27:pitch-4),f,FI_WHITE,fi_rows[i].name);
        fi_text(&p,a.x+a.w-16-fi_width(fi_17,place),y+12+(pitch>=58?27:pitch-4),fi_17,FI_DIM,place);
        if (pitch>=58) fi_text(&p,x,y+63,fi_18,FI_TEXT,a.w>=580?fi_rows[i].why:fi_rows[i].short_why);
        y+=pitch;
    }
}
static void first_disable(const char *why)
{
    s_welcome.pending=0;
    ns_start_log(why);
}
static void first_init(void)
{
    s_welcome=(typeof(s_welcome)){0};
    if (!g_fw || !AZ_HAS(C,cfg_get) || !AZ_HAS(C,cfg_set) || !AZ_HAS(C,row_lookup)) {
        first_disable("services"); return;
    }
    static const az_screen_v1 review={.size=sizeof review,.on_draw=first_review};
    const az_row_v1 opt={.size=sizeof opt,.key="welcome-list",.kind=AZ_ROW_SCREEN,
        .parent="on",.label="Recommended settings",.screen=&review,
        .help="Press the browse knob to see which active extras we recommend switching off."};
    s_welcome.menu=AZ_HAS(C,fill_rect) && AZ_HAS(C,draw_image) && C->register_row(MOD_ID,&opt)>=0;
    int seen=C->cfg_get(MOD_ID,"welcome-seen",0);
    if (seen>=FI_PAGE && seen<2*FI_PAGE) s_welcome.saved=(unsigned)seen;
    if (s_welcome.saved && !(first_options() & ~s_welcome.saved)) first_disable("seen");
    else s_welcome.pending=1;
}
/* Use the same view as the window. A stock paint can time out during
 * LOAD before the first three visible swaps. The menu always wins. */
static int first_wave(int64_t t)
{
    int said=GET(br_want) && GET(br_look) && t-s_btold<WORD_NS ? GET(br_view) : 0;
    return s_layout && selected_view(C->view(),said)==AZ_VIEW_DECK;
}
static const char *first_ready(int64_t t,unsigned input)
{
    if (input&FI_BACK) return "back";
    if (input&FI_VIEW) return "view";
    if (input&FI_LOAD) return "load";
    if (!s_on || !s_up || !GET(visible) || !GET(pr_up) || !atomic_load(&g_shown) ||
        !first_wave(t) || GET(touch.cover) || GET(br_beat) || s_spl_up) return "view";
    if (!current_windows() || !s_xid || !GET(picture_ready) || !GET(alive) ||
        (GET(window_found)&NS_WIN_PREPARE) || !GET(touch.ready) || !GET(pr_finger) ||
        !s_alive_at || t-s_alive_at>=FRESH_NS || !s_swap_at || t-s_swap_at>=FRESH_NS ||
        /* PREPARE may have one swap queued when the core raises us.
         * As for the splash, count only a complete visible pipeline. */
        (unsigned)(GET(frames)-s_fr0)<3 || s_stale || C->launch_alive(MOD_ID,s_pid)!=1) return "renderer";
    if (GET(msg) || ns_message(S,t) || GET(touch.over)) return "message";
    if ((ns_guard(S)&3) || atomic_load(&g_slow)>=SLOW_MOST || GET(ctl_open) ||
        GET(sheet) || GET(info_open) || GET(pr_hold) || GET(pr_down)) return "busy";
    uint64_t gl=ns_face(S,NS_GL);
    if (!gl || !ns_fits(S,gl) || GET(decks)!=s_layout ||
        ns_has(gl,NS_INFO|NS_CTL|NS_BOX|NS_SLIDE|NS_FX)) return "picture";
    unsigned layout=(unsigned)(gl>>4)&127;
    if (s_welcome.face && (s_welcome.gen!=s_gen || layout!=s_welcome.layout ||
        s_welcome.guard!=ns_guard(S))) return "change";
    s_welcome.layout=layout;
    for(int i=0;i<4;i++) {
        az_deck_info d={.size=sizeof d,.loaded=-1,.playing=-1};
        if (C->deck_info(i,&d) || d.playing<0 || d.loaded<0) return "unknown";
        uint32_t play=GET(touch.play[i]), track=GET(touch.tracks[i]);
        uint64_t gate=ns_gate(S,i);
        if (d.playing || (play&1)) return "playing";
        if (ns_uncertain(S,i) || (GET(load[i].seq)&1) || (!gate && d.loaded && !track) ||
            (gate && (d.loaded ? !ns_confirmed(gate) && (uint32_t)gate!=(ID_NAME|NS_SOUND)
                               : (uint32_t)gate!=ID_EMPTY))) return "loading";
        if (s_welcome.face && (gate!=s_welcome.gate[i] || track!=s_welcome.track[i] ||
            play!=s_welcome.play[i])) return "change";
        s_welcome.gate[i]=gate; s_welcome.track[i]=track; s_welcome.play[i]=play;
        /* Card touch targets can be republished while their last image
         * remains valid. Check their delivery on entry. The deck, track,
         * layout and control checks above still apply throughout. */
        if (!s_welcome.face && GET(whole) && (ns_small(s_layout) || ns_side(gl,i&1)==i)) {
            uint64_t card=ns_face(S,NS_WAVE+i);
            if (!ns_current(S,card)) return "cards";
        }
    }
    return input&FI_PLAY ? "play" : NULL;
}
static void first_tick(int64_t t)
{
    unsigned face=s_welcome.face, up=GET(welcome_up);
    /* Keep the post-swap hook through the unmap. A new request must
     * never inherit a previous visit's acknowledgement. */
    if (!face && !up && (GET(window_found)&NS_WIN_WELCOME))
        PUT(window_found,GET(window_found)&~NS_WIN_WELCOME);
    if (s_welcome.done) {
        if (!up) s_welcome.pending=0;
        return;
    }
    unsigned input=atomic_exchange(&first_input,0);
    const char *why=first_ready(t,input);
    if (!why && up==128) why="declined";
    if (!why && face && !GET(welcome)) why="cancel";
    if (!why && face && (first_options()&~s_welcome.saved)!=s_welcome.options) why="settings";
    if (why) {
        /* BACK, a short PLAY and interruptions must not put it straight
         * back. A fresh visit or observed playing -> stopped can rearm. */
        if (face && (up || (input&(FI_PLAY|FI_LOAD|FI_BACK|FI_VIEW)))) s_welcome.spent=1;
        if (!first_wave(t) || !strcmp(why,"playing")) s_welcome.spent=0;
        if (face) PUT(welcome,0);
        s_welcome.face=0;
        if (!s_welcome.spent || face) ns_start_log(why);
        return;
    }
    if (s_welcome.spent || (!face && up)) return;
    if (face) {
        if (up!=face) { ns_start_log("loading"); return; }
        ns_start_log("shown");
        if ((input&FI_ACK) && GET(welcome_up)==face &&
            __atomic_exchange_n(&S->welcome,0,__ATOMIC_ACQ_REL)==face) {
            C->cfg_set(MOD_ID,"welcome-seen",(int)(s_welcome.saved|FI_PAGE|(face&FI_ALL)));
            s_welcome.face=0;
            s_welcome.done=1;
            ns_start_log("ok");
        }
        return;
    }
    if (GET(pr_finger)>1 || GET(touch.glass)) return;
    const unsigned on=first_options(), fresh=on&~s_welcome.saved;
    if (s_welcome.saved && !fresh) { first_disable("seen"); return; }
    s_welcome.face=s_welcome.saved ? fresh&-fresh : FI_PAGE|on|(s_welcome.menu?FI_MENU:0);
    s_welcome.options=fresh;
    s_welcome.gen=s_gen;
    s_welcome.guard=ns_guard(S);
    PUT(welcome,s_welcome.face);
    PUT(window_found,GET(window_found)|NS_WIN_WELCOME);
}
#endif
