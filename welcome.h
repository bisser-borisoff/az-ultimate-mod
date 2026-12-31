/* SPDX-License-Identifier: GPL-3.0-only
 * Design A. The companion paints into memory. Only the settings
 * row uses SDK drawing. Hits use the same coordinates as the painter. */
#ifndef NS_WELCOME_H
#define NS_WELCOME_H
#include "splash.h"
#include <stdio.h>

/* Persisted bit numbers are independent of extras.h's runtime cache.
 * Never reorder. row_lookup only accepts official rows. */
enum { FI_OVERLAY=8, FI_ALL=31, FI_PAGE=32, FI_MENU=64 };
static const struct {
    const char *key, *name, *where, *why, *short_why;
} fi_rows[] = {
    {"fps60-waveforms","60 FPS Waveforms","60 FPS",
     "It speeds up waveforms that are now hidden.","It speeds up hidden waveforms."},
    {"fps60-ui","60 FPS UI","60 FPS",
     "It speeds up scrolling in stock lists and menus.","It speeds up stock scrolling."},
    {"themes","Themes","MOD MENU",
     "Stock colors change. AZ Ultimate keeps its own.","AZ Ultimate keeps its own colors."},
    {"overlays","Overlays","Extras",
     "Its numbers can cover the top waveform.","Numbers can cover the top waveform."},
    {"compact-track-info","Compact Track Info","Extras",
     "It can block LINK CUE on 4 DECK.","It can block LINK CUE on 4 DECK."}
};
typedef struct { int x,y,w,h; } fi_rect;
static inline fi_rect fi_area(unsigned face)
{
    return face&FI_PAGE ? (fi_rect){0,70,1280,730} : (fi_rect){637,50,643,156};
}
/* A reminder starts at the top of the live lanes, like card_y(). */
static inline int fi_offset(unsigned face,int whole)
{
    return whole || (face&FI_PAGE) ? 0 : 22;
}
static inline fi_rect fi_screen_area(unsigned face,int whole)
{
    fi_rect r=fi_area(face);
    r.y+=fi_offset(face,whole);
    if (whole && (face&FI_PAGE)) r.y-=20, r.h+=20;
    return r;
}
static inline fi_rect fi_button(unsigned face)
{
    return !(face&FI_PAGE) ? (fi_rect){1124,95,120,60} :
           face&FI_ALL ? (fi_rect){40,716,320,64} : (fi_rect){480,708,320,64};
}
static inline int fi_inside(fi_rect a,int x,int y)
{
    return x>=a.x && x<a.x+a.w && y>=a.y && y<a.y+a.h;
}
static inline int fi_inset(int j,int h,int r)
{
    int k=j<h-1-j?j:h-1-j;
    if (k>=r) return 0;
    float dy=r-k-.5f;
    return (int)(r-sqrtf(r*r-dy*dy)+.5f);
}
static inline int fi_ok(unsigned face,int x,int y)
{
    fi_rect b=fi_button(face);
    if (!fi_inside(b,x,y)) return 0;
    int inset=fi_inset(y-b.y,b.h,b.h/2);
    return x>=b.x+inset && x<b.x+b.w-inset;
}

typedef struct { unsigned off; int adv,dx,dy,w,h; } fi_glyph;
#include "welcome_art.h"
typedef struct {
    void *d;
    void (*fill)(void *,int,int,int,int,uint32_t);
    int (*image)(void *,int,int,const unsigned char *,int,int);
    int failed;
} fi_paint;
enum { FI_TEXT=0xc9cfd8, FI_WHITE=0xffffff, FI_DIM=0xa3abb8, FI_LINE=0x2a2c30 };
static inline void fi_fill(fi_paint *p,int x,int y,int w,int h,uint32_t c)
{
    if (w>0 && h>0) p->fill(p->d,x,y,w,h,c);
}
static inline int fi_width(const fi_glyph *f,const char *s)
{
    int w=0;
    for (;*s;s++) w+=f[(unsigned char)*s].adv;
    return (w+8)/16;
}
/* Inter coverage masks. draw_image takes premultiplied RGBA. */
static inline int fi_text(fi_paint *p,int x,int y,const fi_glyph *f,uint32_t c,const char *s)
{
    unsigned char rgba[64*64*4];
    int advance=0;
    for (;*s;s++) {
        const fi_glyph *g=f+(unsigned char)*s;
        if (!g->adv) p->failed=1;
        if (g->w && g->h) {
            for (int i=0;i<g->w*g->h;i++) {
                unsigned a=fi_masks[g->off+i];
                for(int j=0;j<3;j++) rgba[4*i+j]=(unsigned char)((((c>>(16-8*j))&255)*a+127)/255);
                rgba[4*i+3]=(unsigned char)a;
            }
            if (p->image(p->d,x+(advance+8)/16+g->dx,y+g->dy,rgba,g->w,g->h)) p->failed=1;
        }
        advance+=g->adv;
    }
    return x+(advance+8)/16;
}
static inline void fi_center(fi_paint *p,int x,int base,const fi_glyph *f,uint32_t c,const char *s)
{
    fi_text(p,x-fi_width(f,s)/2,base,f,c,s);
}
static inline uint32_t fi_gradient(uint32_t a,uint32_t b,int j,int h)
{
    uint32_t c=0;
    for (int k=0;k<24;k+=8) c|=(((a>>k&255)*(h-j)+(b>>k&255)*j+h/2)/h)<<k;
    return c;
}
static inline void fi_panel(fi_paint *p,fi_rect a,int button,int info)
{
    int r=button?a.h/2:16;
    for(int j=0;j<a.h;j++) {
        int dx=fi_inset(j,a.h,r), l=a.x+dx, w=a.w-2*dx;
        fi_fill(p,l,a.y+j,w,1,button?0x4a8ae1:0x3c3d42);
        if (!j || j==a.h-1) continue;
        int edge=1+fi_inset(j-1,a.h-2,r-1);
        uint32_t blue=fi_gradient(0x1c66d2,0x185bc4,j,a.h);
        fi_fill(p,a.x+edge,a.y+j,a.w-2*edge,1,button?blue:fi_gradient(0x17191e,0x0e1014,j,a.h));
        if (info) fi_fill(p,a.x+edge,a.y+j,72-edge,1,blue);
    }
}
static inline void fi_logo(fi_paint *p,int cx,int cy,int w)
{
    const float k=w/860.f;
    for (int x=-w/2;x<w/2;x++) {
        float e=spl_env((int)floorf((x+.5f)/k))*k;
        static const uint32_t colors[]={0x2a78ff,0xffa826,0xfff3e0};
        static const float part[]={1,.62f,.26f};
        for(int j=0;j<3;j++) {
            int h=(int)(e*part[j]+.5f);
            fi_fill(p,cx+x,cy-h,1,2*h,x<0?spl_mix(colors[j],.38f):colors[j]);
        }
    }
    int h=(int)(132*k);
    fi_fill(p,cx-1,cy-h,2,h*2,FI_WHITE);
    int wide=w==540, base=wide?316:280;
    const fi_glyph *f=wide?fi_58b:fi_46b;
    int x=fi_text(p,cx-fi_width(f,"AZ Ultimate")/2,base,f,FI_WHITE,"AZ ");
    fi_text(p,x,base,f,0x5a9bff,"Ultimate");
    fi_center(p,cx,wide?360:315,wide?fi_23:fi_20,FI_DIM,"The new screen for AZ-MODS");
}
static inline void fi_strip(fi_paint *p,int x,int y,int w,int small)
{
    /* Palette strips from the same reference capture as draw.py.
     * Paint the pending-jump example separately, as on a live wave. */
    unsigned char rgba[566*4];
    for (int j=0;j<112;j++) {
        int edge=fi_inset(j,112,10);
        fi_fill(p,x+edge,y+j,w-2*edge,1,FI_LINE);
        if (!j || j==111) continue;
        edge=1+fi_inset(j-1,110,9);
        for (int i=edge;i<w-edge;i++) {
            unsigned k=fi_strips[(112*small+j-1)*566+i-1];
            memcpy(rgba+4*i,fi_palette+3*k,3);
            rgba[4*i+3]=255;
        }
        if (p->image(p->d,x+edge,y+j,rgba+4*edge,w-2*edge,1)) p->failed=1;
    }
    if (small) return;
    x+=114; y+=39;
    for(int j=0;j<36;j++) {
        int k=fi_inset(j,36,7);
        fi_fill(p,x+k,y+j,126-2*k,1,0xff8c28);
        if (j && j<35) {
            k=1+fi_inset(j-1,34,6);
            fi_fill(p,x+k,y+j,126-2*k,1,0x0b0c10);
        }
    }
    for (int i=0;i<6;i++) fi_fill(p,x+16+i,y+13+i,1,11-2*i,0xff8c28);
    fi_fill(p,x+29,y+13,11,11,0x22c03c);
    fi_text(p,x+46,y+24,fi_17b,FI_WHITE,"Drop");
    fi_text(p,x+98,y+25,fi_20b,FI_WHITE,"4");
}
static inline void fi_intro(fi_paint *p,int x,int y,int wide,int pilot)
{
    const fi_glyph *f=wide?fi_20:fi_19;
    fi_text(p,x,y,wide?fi_26b:fi_23b,FI_WHITE,pilot?"Phrase Pilot":"Your new screen");
    y+=wide?34:31;
    if (pilot) {
        int end=fi_text(p,x,y,wide?fi_20b:fi_19b,FI_WHITE,"TRACK SEARCH");
        fi_text(p,end,y,f,FI_TEXT," now jumps to the next phrase, not the next");
        fi_text(p,x,y+(wide?28:27),f,FI_TEXT,"track: on the beat, with a countdown on the wave.");
    } else {
        fi_text(p,x,y,f,FI_TEXT,"New waveforms, deck cards and lists. To go back,");
        fi_text(p,x,y+(wide?28:27),f,FI_TEXT,"switch AZ Ultimate off in MOD MENU.");
    }
}
static inline void fi_list(fi_paint *p,unsigned face)
{
    int n=__builtin_popcount(face&FI_ALL);
    fi_panel(p,(fi_rect){643,74,627,n==5?718:172+n*112},0,0);
    fi_text(p,675,125,fi_26b,FI_WHITE,"AZ Ultimate works best with these off");
    fi_text(p,675,155,fi_18,FI_TEXT,"They are on now. You can switch them off in MOD MENU.");
    int y=182;
    for(int i=0;i<5;i++) if(face>>i&1) {
        fi_fill(p,675,y,563,1,FI_LINE);
        fi_text(p,675,y+50,fi_24b,FI_WHITE,fi_rows[i].name);
        char place[32];
        snprintf(place,sizeof place,"in %s",fi_rows[i].where);
        fi_text(p,1238-fi_width(fi_18,place),y+50,fi_18,0x8e97a5,place);
        fi_text(p,675,y+79,fi_19,FI_TEXT,fi_rows[i].why);
        y+=112;
    }
    fi_fill(p,675,y,563,1,FI_LINE);
    if (face&FI_MENU) fi_text(p,675,y+37,fi_17,FI_DIM,"This list stays in MOD MENU > AZ Ultimate.");
}
static inline void fi_reminder(fi_paint *p,int i)
{
    fi_panel(p,(fi_rect){643,50,625,150},0,1);
    for(int j=-17;j<=17;j++) for(int k=-17;k<=17;k++) {
        int r=k*k+j*j;
        if ((r>=210 && r<=306) || ((j+7)*(j+7)+k*k<=5) || (j>=-2 && j<=8 && k>=-1 && k<=2))
            fi_fill(p,680+k,125+j,1,1,FI_WHITE);
    }
    char line[64];
    snprintf(line,sizeof line,"%s is on now",fi_rows[i].name);
    fi_text(p,739,106,fi_22b,FI_WHITE,line);
    fi_text(p,739,134,fi_18,FI_TEXT,fi_rows[i].short_why);
    snprintf(line,sizeof line,"To switch it off: MOD MENU%s%s.",i==2?"":" > ",i==2?"":fi_rows[i].where);
    fi_text(p,739,159,fi_18,FI_TEXT,line);
}
static inline int fi_draw(fi_paint *p,unsigned face)
{
    fi_rect a=fi_area(face), ok=fi_button(face);
    fi_fill(p,a.x,a.y,a.w,a.h,0);
    if (!(face&FI_PAGE)) {
        if (!(face&FI_ALL)) return 0;
        fi_reminder(p,__builtin_ctz(face&FI_ALL));
    } else if (face&FI_ALL) {
        fi_logo(p,322,160,460);
        fi_intro(p,40,374,0,0);
        fi_intro(p,40,490,0,1);
        fi_strip(p,40,576,566,0);
        fi_list(p,face);
    } else {
        fi_logo(p,640,168,540);
        for(int j=0;j<2;j++) {
            int x=j?643:6;
            fi_panel(p,(fi_rect){x,396,j?627:631,286},0,0);
            fi_intro(p,x+32,443,1,j);
            fi_strip(p,x+32,548,563,!j);
        }
    }
    fi_panel(p,ok,1,0);
    fi_center(p,ok.x+ok.w/2,ok.y+ok.h/2+9,ok.h==60?fi_22b:fi_24b,FI_WHITE,"OK");
    if (face&FI_PAGE) fi_text(p,ok.x+344,ok.y+39,fi_19,FI_DIM,"or just start playing");
    return !p->failed;
}
#endif
