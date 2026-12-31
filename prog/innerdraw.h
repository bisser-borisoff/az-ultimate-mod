/* SPDX-License-Identifier: GPL-3.0-only
 * A2 only. Included by browse.c, drawn in its canvas below the live
 * header. The stock rectangles and gesture routing live elsewhere. */
#if BR_INNER
enum { A_IDLE, A_BLUE, A_GREY, A_ROW, A_LOAD, A_LIT };
static void a_box(const cv *c,int x,int y,int w,int h,int radius,int state)
{
    static const uint32_t top[]={0x20252d,0x1d67d3,0x465060,0x1c2026,0x3a414d,0x16407f};
    static const uint32_t end[]={0x20252d,0x185bc4,0x384150,0x171a20,0x2a3039,0x16407f};
    static const float alpha[]={.09f,.35f,.28f,.08f,.2f,.18f};
    uint32_t edge=state==A_BLUE || state==A_LIT ? 0xa0cdff : 0xffffff;
    box(c,x,y,w,h,radius,top[state],1,end[state],1,0);
    box(c,x,y,w,h,radius,edge,alpha[state],edge,alpha[state],1);
}
static void a_name(const cv *c,int x,int y,const char *label,const char *detail)
{
    float end=text(c,K20,x,y,label,INK,-1,-.4f,0);
    if (detail) text(c,W20,end+8,y,detail,DIM,-1,-.4f,0);
}
static void a_dot(const cv *c,int x,int y,int d,uint32_t k)
{
    box(c,x-d/2,y-d/2,d,d,d*.5f,k,1,k,1,0);
}
static void a_segments(const cv *c,int x,int y,int w,int h,const char *const *labels,
                       int n,int choice,int grey,unsigned disabled,int f,int pressed)
{
    a_box(c,x,y,w,h,11,A_IDLE);
    for (int i=0;i<n;i++) {
        int l=x+(w*i+n/2)/n, dx=x+(w*(i+1)+n/2)/n-l;
        int off=disabled>>i&1, on=i==choice;
        uint32_t k=off?0x8790a0:on?0xffffff:0xcdd4de;
        if (on) a_box(c,l,y,dx,h,11,grey||off?A_GREY:A_BLUE);
        const char *s=labels[i], *nl=strchr(s,'\n');
        if (nl) {
            char first[16];
            snprintf(first,sizeof first,"%.*s",(int)(nl-s),s);
            ctext(c,f,l,y-10,dx,h,first,k);
            ctext(c,f,l,y+11,dx,h,nl+1,k);
        } else ctext(c,f,l,y,dx,h,s,k);
        if (pressed==i && !off) held(c,l,y,dx,h);
    }
}
#if BR_SHORT
static void a_sun(const cv *c,int x,int y,int size)
{
    a_dot(c,x,y,size==20?7:10,DIM);
    for (int i=0;i<8;i++) {
        float a=i*.78539816f, dx=cosf(a), dy=sinf(a);
        float ray[]={12+8*dx,12+8*dy,12+10.5f*dx,12+10.5f*dy};
        stroke(c,x-size/2,y-size/2,size/24.f,ray,2,2,DIM,1);
    }
}
static void paint_short(turn *t,const br_short *p)
{
    static const struct {
        int x,y,w,n;
        const char *name,*detail,*labels[5];
    } row[SH_COUNT]={
        {60,139,486,4,"Quantize","beat value",{"1/8","1/4","1/2","1"}},
        {60,323,364,3,"Vinyl speed","applies on",{"Touch","Release","Touch +\nRelease"}},
        {60,450,523,5,"Vinyl speed","time",{"1","2","3","4","5"}},
        [SH_JOG_IMAGE]={696,323,242,2,"Jog screen","picture",{"Artwork","Custom\nimage"}},
        {977,323,243,2,"Pad info",NULL,{"Off","On"}},
        {729,524,446,5,"Brightness","main screen",{NULL}},
        {729,607,446,5,"Brightness","jog screens",{NULL}}
    };
    for (int i=0;i<SH_COUNT;i++) {
        if (!row[i].n) continue;
        int x=row[i].x,y=Y(row[i].y),w=row[i].w,bar=i>=SH_MAIN;
        int press=t->s->held-1-i*5;
        if (press<0 || press>=row[i].n) press=-1;
        const br_short_value v=p->item[i];
        uint64_t h=H0;
        H(v),H(press),H(p->fine);
        const cv *c=part(t,i,bar?680:x,bar?y-38:y-42,bar?560:w,bar?76:i==SH_TIME?166:104,h);
        if (!c) continue;
        a_name(c,x,y-17,row[i].name,row[i].detail);
        if (bar) {
            int cy=Y(i==SH_MAIN?540:614);
            a_sun(c,704,cy,20);
            a_sun(c,1205,cy,28);
            for (int j=0;j<5;j++) {
                int left=x+90*j;
                a_box(c,left,cy-16,86,32,8,j==v.choice?A_BLUE:j<v.choice?A_LIT:A_IDLE);
                if (v.disabled>>j&1) box(c,left,cy-16,86,32,8,0x101214,.65f,0x101214,.65f,0);
                if (j==press) held(c,left,cy-16,86,32);
            }
            continue;
        }
        if (i==SH_TIME && p->fine) continue; /* AZ-MODS' own bar shows there, through the window */
        a_segments(c,x,y,w,58,row[i].labels,row[i].n,v.choice,i==SH_PAD_INFO && !v.choice,
                   v.disabled,i==SH_TIME || i==SH_QUANTIZE?W20:F18,press);
        /* Only the two end shapes are documented by EP. */
        if (i==SH_TIME) for (int j=0;j<5;j++) {
            float ramp[]={6,5,34-j*5,5,34+j*5,27,62,27};
            int on=j==v.choice;
            stroke(c,71+105*j,Y(527),80/68.f,ramp,4,on?4:3,on?0xffffff:0x7b8595,1);
        }
    }
    static const char *const labels[][2]={{"Track","Phrase"},{"Scan","Repeat /\nSkip"}};
    static const char *const decimals[]={"128.0","128.00"};
    uint64_t h=H0;
    H(p->two);
    const cv *bpm=part(t,SH_COUNT+2,SH_CARD_X,Y(SH_CARD_Y),SH_CARD_W,SH_CARD_H,h);
    if (bpm) {
        text(bpm,K20,60,Y(628),"Precision BPM",0xffffff,-1,0,0);
        text(bpm,W16,60,Y(653),"“128.00” makes whole BPMs",DIM,-1,0,0);
        text(bpm,W16,60,Y(673),"easier to find and hold.",DIM,-1,0,0);
        a_segments(bpm,SH_BPM_X,Y(SH_BPM_Y),SH_BPM_W,SH_BPM_H,decimals,2,p->two,0,0,F18,-1);
    }
    static const char *const help[][2]={{"Previous / next track","Jumps now, on the beat"},
        {"Back / forward while held","Waits for the end of the phrase"}};
    const int live=p->pilot&SH_PILOT_LIVE;
    for (int i=0;i<2;i++) {
        const int x=i?SH_SEARCH_X:SH_TRACK_X, y=Y(SH_PILOT_Y);
        const int mode=!live?0:i?(p->pilot>>1)&3:p->pilot&1;
        const int choice=i && mode==1?-1:!!mode;
        uint64_t h=H0;
        H(live),H(choice);
        const cv *c=part(t,SH_COUNT+i,x,y-42,SH_PILOT_W+16,134,h);
        if (!c) continue;
        text(c,K20,x,y-17,i?"SEARCH":"TRACK SEARCH",live?INK:0x787d86,-1,-.4f,0);
        a_segments(c,x,y,SH_PILOT_W,SH_PILOT_H,labels[i],2,choice,0,live?0:3,F18,-1);
        text(c,W16,x,y+82,choice<0?"Off":help[i][choice],live?DIM:0x60656e,-1,-.27f,0);
    }
}
#endif
#if BR_SOURCE
int br_source_letters(const br_source *p)
{
    for (int i=0;i<p->n;i++) if (!mt_letters(T22,p->row[i].label)) return 0;
    return mt_letters(T24,p->date);
}
static void a_usb(const cv *c,int x,int y,float scale)
{
    float pins[]={9,12,9,2,25,2,25,12};
    stroke(c,x,y,scale,pins,4,2.8f,0xffffff,1);
    box(c,x+(int)(2.5f*scale),y+(int)(10.5f*scale),(int)(29*scale),(int)(31*scale),
        5*scale,0xffffff,1,0xffffff,1,2.8f*scale);
}
/* Only this fixed caption needs 34 px. Share the existing Inter masks,
 * resampled once on a layout change, without another packed font. */
static float a_prompt(const cv *c,int font,const char *label,float x)
{
    const float scale=34.f/28;
    while (*label) {
        const bglyph *g=letter(font,&label);
        const uint8_t *bits=glyph_bits(g,BBITS);
        int left=(int)roundf(x+scale*g->dx), base=Y(424)+(int)roundf(scale*g->dy);
        for (int j=0;j<(int)roundf(g->h*scale);j++) for (int i=0;i<(int)roundf(g->w*scale);i++) {
            float u=(i+.5f)/scale-.5f,v=(j+.5f)/scale-.5f;
            int ix=(int)floorf(u),iy=(int)floorf(v);
            float alpha=0;
            for (int b=iy;b<=iy+1;b++) for (int a=ix;a<=ix+1;a++)
                if ((unsigned)b<(unsigned)g->h && (unsigned)a<(unsigned)g->w)
                    alpha+=bits[b*g->w+a]*(1-fabsf(u-a))*(1-fabsf(v-b));
            uint32_t *d=&c->p[base+j][left+i];
            *d=over(*d,INK,(unsigned)(alpha+.5f));
        }
        x+=scale*(g->adv-.56f);
    }
    return x;
}
static void a_check(const cv *c,int x,int y)
{
    static const float points[]={4,16,13,25,30,5};
    stroke(c,x,y,1,points,3,5,0xffffff,1);
}
static void a_left(const cv *c,const br_source *p)
{
    /* Every row stays over the deck's own: the core lays its AZ icon
     * there, and a finger that we cannot take must still mean the same.
     * The hidden row is an empty place between sticks and MOD MENU. */
    for (int i=0;i<p->n;i++) {
        int y=Y(74)+90*i-p->top;
        if (p->row[i].kind==SRC_SKIP || y>=c->y1 || y+86<=c->y0) continue;
        const br_source_row *r=p->row+i;
        int state=i==p->blue?A_BLUE:i==p->cursor?A_GREY:A_ROW;
        a_box(c,6,y,631,86,12,state);
        const char *label=r->label;
        if (r->kind==SRC_USB) {
            a_usb(c,37,y+12,26.f/34);
            ctext(c,F17,6,y+48,88,26,r->port==1?"USB 1":"USB 2",0xffffff);
        } else if (r->kind==SRC_MOD) {
            box(c,7,y+1,88,84,11,0,1,0,1,0);
            rect(c,80,y+1,15,84,0,1);
            ctext(c,W28,6,y+13,88,40,"AZ",0xff9800);
            rect(c,21,y+56,58,1,DIM,.45f);
            ctext(c,C14,6,y+56,88,19,"MODS",DIM);
        } else if (r->kind==SRC_DJ_APP) label="DJ application";
        else if (r->kind==SRC_INTERNAL) label="Internal";
        else {
            label=r->kind==SRC_SD?"SD":(r->media>>32&31)==3?"LINK SD":"LINK USB";
            char port[24];
            snprintf(port,sizeof port,"%d / %d",(int)(r->media>>8&255),r->port);
            ctext(c,F17,6,y,88,86,port,INK);
        }
        /* EP 1c2e19c: alternate label ink (+21), independent of check and focus. */
        uint32_t ink = r->kind==SRC_USB && r->flags[1] ? 0x19d94f : INK;
        text(c,T22,116,line(y,86,22),label,ink,-1,-.44f,r->checked?570:615);
        if (r->checked) a_check(c,583,y+28);
    }
}
static void a_load(const cv *c,int gear,int off)
{
    int x=gear?671:1016, y=Y(gear?613:82), w=gear?578:242, h=gear?60:48;
    a_box(c,x,y,w,h,h/2,off?A_IDLE:A_LOAD);
    ctext(c,gear?F19:F17,x,y,w,h,"My Settings Load",off?0x8790a0:INK);
}
static void a_head(const cv *c,const br_source *p)
{
    static const char *const page[]={"Library","Info","Settings"}, *const tabs[]={"Local","Streaming"};
    int off=(p->pane==SRC_INFO?p->info_off:p->gear_off) | (p->info_off<<1) | (p->gear_off<<2);
    a_segments(c,655,Y(82),297,48,page,3,p->pane,0,off,F17,-1);
    if (!p->pane) a_load(c,0,p->load_off);
    else a_segments(c,960,Y(82),298,48,tabs,p->pane==SRC_INFO?1:2,0,1,(p->tab_off&1)|((p->tab_off&4)>>1),p->pane==SRC_INFO?F17:F16,-1);
    rect(c,644,Y(140),625,1,0xffffff,.09f);
}
static void a_libs(const cv *c,const br_source *p,const br_marks *marks)
{
    static const char *const names[]={"Local library","SD",NULL,"Apple Music","Beatport","Spotify","TIDAL"};
    for (int i=0;i<p->libraries;i++) {
        const br_library *l=p->lib+i;
        if (l->type==SL_SKIP) continue; /* an empty place, as on the left */
        int y=Y(140)+93*i-p->lib_top;
        int on=p->right && l->selected;
        if (on) { y+=3; a_box(c,647,y,619,87,12,A_BLUE); }
        else if (i && !(p->right && p->lib[i-1].selected)) rect(c,667,y,579,1,0xffffff,.09f);
        char free_gb[40];
        const char *detail="";
        if (l->type==SL_USB) {
            a_usb(c,674,y+25,1);
            double size=(double)(float)p->free_bytes/1073741824.;
            snprintf(free_gb,sizeof free_gb,"%.1f GB free",fmin(size,9999.9));
            detail=free_gb;
        } else if (l->type>=SL_APPLE && (marks->mask>>(l->type-SL_APPLE)&1)) {
            const uint32_t *mark=marks->px[l->type-SL_APPLE];
            cv b=clip(c,667,y+22,715,y+70);
            /* the PNG has the stock row's grey in its four corners: rounded off here */
            for (int j=b.y0;j<b.y1;j++) for (int i=b.x0;i<b.x1;i++) {
                const float R=7.5f, u=(float)(i-667)+.5f, w=(float)(j-y-22)+.5f;
                const float dx=fmaxf(0,fmaxf(R-u,u-48+R)), dy=fmaxf(0,fmaxf(R-w,w-48+R)), a=cov(hypotf(dx,dy)-R);
                if (a>0) c->p[j][i]=over(c->p[j][i],mark[(j-y-22)*48+i-667]&0xffffff,(unsigned)(a*256));
            }
        }
        const char *name = l->type==SL_USB && p->no_library ? "No library" : names[l->type];
        text(c,T22,741,y+54,name,INK,-1,-.44f,947);
        if (l->active) a_check(c,1212,y+31);
        float right=l->active?1194:1246;
        int f=E18;
        float start=fmaxf(950,right-width(f,detail,-.1f));
        text(c,f,start,y+53,detail,on?0xdbe8ff:DIM,-1,-.1f,right);
    }
}
static void a_info(const cv *c,const br_source *p)
{
    static const char *const caption[]={"Songs","Playlists","Library date","Total space","Free space"};
    for (int i=0;i<5;i++) {
        int y=Y(144)+70*i;
        if (i) rect(c,667,y,579,1,0xffffff,.09f);
        text(c,W20,667,line(y,70,20),caption[i],DIM,-1,0,0);
        char value[BP_NAME+4];
        snprintf(value,sizeof value,"%s%s",p->info[i],i>=3?" GB":"");
        text(c,T24,fmaxf(883,1236-width(T24,value,-.48f)),line(y,70,24),value,INK,-1,-.48f,1236);
    }
}
static const uint32_t src_swatch[SRC_COLORS]={0x15305f,0xa023a0,0x910000,0x874600,0x87780a,0x007300,0x006982,0x001e82,0x5f0087};
static void a_chooser(const cv *c,int selected)
{
    const int x=SRC_COLOR_X, w=SRC_COLOR_W, y=Y(SRC_COLOR_Y);
    box(c,x-2,y-2,w+4,SRC_COLORS*SRC_COLOR_H+4,12,0x141820,1,0x141820,1,0);
    box(c,x-2,y-2,w+4,SRC_COLORS*SRC_COLOR_H+4,12,0x687283,1,0x394252,1,2);
    for (int i=0;i<SRC_COLORS;i++) {
        int top=y+i*SRC_COLOR_H;
        if (i==selected) a_box(c,x+2,top+2,w-4,SRC_COLOR_H-4,9,A_BLUE);
        else if (i && i!=selected+1) rect(c,x+16,top,w-32,1,0xffffff,.09f);
        a_dot(c,x+30,top+26,26,0xcdd4de);
        a_dot(c,x+30,top+26,22,src_swatch[i]);
        text(c,W20,x+58,line(top,SRC_COLOR_H,20),src_colors[i],INK,-1,-.2f,x+w-54);
        if (i==selected) a_check(c,x+w-49,top+11);
    }
}
static void a_settings(const cv *c,const br_source *p)
{
    static const char *const caption[]={"Blue","RGB","3Band"};
    static const uint32_t rgb[]={0xff2a1f,0xff8a00,0xffe600,0x5fe000,0x00c853,0x00d5c8,0x0077ff,0x2a10b0,0xc000b8};
    static const uint32_t bands[]={0xffffff,0xff9d00,0x0a78e6};
    a_name(c,671,Y(188),"Waveform","color");
    for (int i=0;i<3;i++) {
        int x=671+i*194, y=Y(205), on=p->wave==(i?i+2:1);
        a_box(c,x,y,190,87,12,on?A_BLUE:A_ROW);
        box(c,x+38,y+15,114,30,7,0x0a0c10,1,0x0a0c10,1,0);
        for (int j=0;j<110;j++) {
            float f=j*8.f/110;
            int k=(int)f;
            uint32_t ink=!i?0x2a6bc8:i==1?mix(rgb[k],rgb[k+1],f-k):bands[3*j/110];
            cv col=clip(c,x+40+j,y+17,x+41+j,y+43);
            box(&col,x+40,y+17,110,26,5,ink,1,ink,1,0);
        }
        ctext(c,F18,x,y+51,190,26,caption[i],INK);
        if (p->wave_off>>i&1) box(c,x,y,190,87,12,0x101214,.6f,0x101214,.6f,0);
    }
    a_name(c,671,Y(372),"Background","color");
    a_box(c,1024,Y(333),222,64,12,A_ROW);
    a_dot(c,1057,Y(365),30,0xcdd4de);
    a_dot(c,1057,Y(365),26,src_swatch[p->background]);
    text(c,W20,1086,Y(372),src_colors[p->background],INK,-1,-.2f,1204);
    static const float up[]={3,9,11,2,19,9}, down[]={3,17,11,24,19,17};
    stroke(c,1208,Y(352),1,up,3,3,0xffffff,1);
    stroke(c,1208,Y(352),1,down,3,3,0xffffff,1);
    if (p->background_off) box(c,1024,Y(333),222,64,12,0x101214,.6f,0x101214,.6f,0);
    a_load(c,1,p->load_off);
}
static void paint_source(turn *t,const br_source *p)
{
    uint64_t h=H0;
    H(*p),H(t->s->marks.mask);
    const cv *c=part(t,0,0,0,640,Y(703),h);
    if (c) {
        a_left(c,p);
        if (p->chooser) a_chooser(c,p->background);
    }
    c=part(t,1,640,0,640,Y(703),h);
    if (!c || p->hole || !p->root) return;
    a_head(c,p);
    cv body=clip(c,644,Y(140),1269,Y(695));
    if (p->pane==SRC_LIST) a_libs(&body,p,&t->s->marks);
    else if (p->pane==SRC_INFO) a_info(&body,p);
    else a_settings(&body,p);
}
#endif
static void a_card(const cv *c,int x,int y,int w,int h)
{
    card(c,x,Y(y),w,h,18,0);
    box(c,x,Y(y),w,h,18,0xffffff,.16f,0xffffff,.16f,1);
}
static void inner_ground(const cv *c,int view)
{
    rect(c,0,0,BR_W,BR_H,0,1);
#if BR_SHORT
    if (view==BV_SHORT) {
        a_card(c,6,78,631,160); a_card(c,643,78,627,160); a_card(c,6,246,631,328);
        a_card(c,SH_CARD_X,SH_CARD_Y,SH_CARD_W,SH_CARD_H);
        a_card(c,643,246,627,183); a_card(c,643,437,627,259);
    }
#endif
#if BR_SOURCE
    if (view==BV_SOURCE) a_card(c,643,74,627,622);
    if (view==BV_BEFORE) {
        a_card(c,6,78,1264,618);
        a_usb(c,606,Y(284),2);
        float w=width(W28,"Press ",-.56f)+width(T28,"SOURCE",-.56f);
        float end=a_prompt(c,W28,"Press ",640-w*17/28);
        a_prompt(c,T28,"SOURCE",end);
    }
#endif
}
#endif
