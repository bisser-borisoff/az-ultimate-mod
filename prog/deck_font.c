/* SPDX-License-Identifier: GPL-3.0-only
 * The companion runs separately from EP147. Use only fonts installed on
 * the system image, never files from removable media. The SDK has no
 * FreeType development package. Load the deck's library on first miss. */
#ifndef NS_DECK_FONT
#define NS_DECK_FONT
#endif
#include "deck_font.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>

/* Public FreeType 2 ABI through FT_FaceRec.glyph and
 * FT_GlyphSlotRec.bitmap_top on LP64. See tests/letters74.c. */
typedef struct {
    void *library, *face, *next;
    unsigned index;
    void *data, *finalizer;
    long metrics[8], linear_h, linear_v, advance_x, advance_y;
    unsigned format;
    struct {
        unsigned rows, width;
        int pitch;
        unsigned char *buffer;
        unsigned short levels;
        unsigned char mode, palette_mode;
        void *palette;
    } bitmap;
    int left, top;
} ns_ft_slot;
typedef struct {
    long faces, index, flags, style_flags, glyphs;
    char *family, *style;
    int sizes;
    void *fixed;
    int maps;
    void *charmaps, *data, *finalizer;
    long bbox[4];
    short units, asc, desc, height, max_w, max_h, underline, thickness;
    ns_ft_slot *slot;
} ns_ft_face;
static struct {
    int tried;
    void *lib;
    int (*init)(void **);
    int (*open)(void *,const char *,long,ns_ft_face **);
    unsigned (*index)(ns_ft_face *,unsigned long);
    int (*size)(ns_ft_face *,unsigned,unsigned);
    int (*load)(ns_ft_face *,unsigned,int);
} ft;
#if defined(NS_FONT_TEST) && defined(__APPLE__)
#define NS_FT_PATH "libfreetype.6.dylib"
#elif defined(NS_FONT_TEST)
#define NS_FT_PATH "libfreetype.so.6"
#else
#define NS_FT_PATH "/usr/lib/libfreetype.so.6"
#endif
static int init_font(void)
{
    if (ft.tried) return ft.lib != NULL;
    ft.tried=1;
    void *lib=dlopen(NS_FT_PATH,RTLD_LOCAL|RTLD_NOW);
    if (!lib) return 0;
    ft.init=dlsym(lib,"FT_Init_FreeType");
    ft.open=dlsym(lib,"FT_New_Face");
    ft.index=dlsym(lib,"FT_Get_Char_Index");
    ft.size=dlsym(lib,"FT_Set_Pixel_Sizes");
    ft.load=dlsym(lib,"FT_Load_Glyph");
    if (ft.init && ft.open && ft.index && ft.size && ft.load && !ft.init(&ft.lib)) return 1;
    ft.lib=NULL;
    dlclose(lib);
    return 0;
}

enum { JAPANESE, KOREAN, GB, BIG5, GOTHIC_J, NFACES };
static const char *const paths[NFACES]={
    "PDJ-TsukuGoCustomPro-B.otf", "PioneerDJ-UCGothic_H-DB.ttf",
    "PioneerDJ-UCFZLTZH_GB18030.ttf", "PioneerDJ-FZLTZH_Big5+HK2008.ttf",
    "PioneerDJ-UCGothic_J-DB.ttf"
};
static struct { int tried, px; ns_ft_face *face; } faces[NFACES];
/* 1 ink, 0 no usable glyph, -1 no installed face at all. On a miss
 * every face has been tried, so even a partial install is conclusive. */
static int render(ns_bitmap *out, unsigned cp, int px)
{
    if (!init_font()) return -1;
    int available=0;
    /* Tsuku for kana and shared ideographs, H for Hangul. GB covers
     * simplified characters missing from Tsuku, Big5 adds HK forms. */
    const int hangul=(cp>=0xac00 && cp<=0xd7ff) || (cp>=0x1100 && cp<=0x11ff) ||
                     (cp>=0x3130 && cp<=0x318f);
    const int order[]={hangul ? KOREAN : JAPANESE, GB, BIG5, GOTHIC_J, hangul ? JAPANESE : KOREAN};
    for (int j=0;j<NFACES;j++) {
        const int i=order[j];
        if (!faces[i].tried) {
            faces[i].tried=1;
            char path[128]="/usr/share/fonts/ttf/";
#ifdef NS_FONT_TEST
            path[0]=0; /* test runs in a private, temporary font directory */
#endif
            if (strlen(paths[i])+strlen(path)>=sizeof path) continue;
            strcat(path,paths[i]);
            if (ft.open(ft.lib,path,0,&faces[i].face)) faces[i].face=NULL;
        }
        ns_ft_face *f=faces[i].face;
        if (!f) continue;
        available=1;
        const unsigned glyph=ft.index(f,cp);
        if (!glyph) continue; /* never rasterize .notdef */
        if (faces[i].px!=px) {
            if (ft.size(f,0,px)) continue;
            faces[i].px=px;
        }
        /* FT_LOAD_RENDER | FT_LOAD_NO_BITMAP: antialiased outlines. */
        if (ft.load(f,glyph,4|8)) continue;
        const ns_ft_slot *s=f->slot;
        const unsigned w=s->bitmap.width,h=s->bitmap.rows;
        if (w>NS_MASK_SIDE || h>NS_MASK_SIDE || s->advance_x<=0 || s->advance_x>64*NS_MASK_SIDE ||
            (w && h && (!s->bitmap.buffer || s->bitmap.mode!=2 || s->bitmap.pitch<(int)w))) continue;
        out->glyph=(ns_glyph){cp,-1,(unsigned short)w,(unsigned short)h,s->left,-s->top,s->advance_x/64.f};
        if (w) for (unsigned y=0;y<h;y++)
            memcpy(out->mask+y*w,s->bitmap.buffer+y*s->bitmap.pitch,w);
        return 1;
    }
    return available ? 0 : -1;
}

/* 128 sets, eight least-recently-used ways per set. Negative results
 * occupy a slot too. Copy out before releasing the lock so eviction on
 * another worker cannot race a blit. No lock on an Inter hit. */
enum { SETS=128, WAYS=8 };
typedef struct { uint64_t age; unsigned cp; int px; ns_bitmap image; } entry;
static entry cache[SETS][WAYS];
static uint64_t tick;
#ifdef NS_FONT_TEST
static unsigned misses;
#endif
static pthread_mutex_t mu=PTHREAD_MUTEX_INITIALIZER;
_Static_assert(sizeof cache <= 1100000, "glyph cache budget");
const ns_glyph *deck_glyph(unsigned cp, int px)
{
    static __thread ns_bitmap local;
    if (cp<128 || cp>0x10ffff || (cp>=0xd800 && cp<=0xdfff) || px<1 || px>NS_MASK_SIDE) return NULL;
    entry *set=cache[((cp*2654435761u) >> 25) ^ (unsigned)px], *e=set;
    pthread_mutex_lock(&mu);
    for (int i=0;i<WAYS;i++) {
        if (set[i].cp==cp && set[i].px==px) { e=set+i; break; }
        if (set[i].age<e->age) e=set+i;
    }
    if (e->cp!=cp || e->px!=px) {
#ifdef NS_FONT_TEST
        misses++;
#endif
        e->cp=cp; e->px=px;
        const int rc=render(&e->image,cp,(px*15+8)/16); /* CJK ink extends beyond Inter caps */
        if (rc<0 && title_letter(cp)) e->image.glyph=(ns_glyph){0};
        else if (rc<=0) ns_box_mask(&e->image,cp,px);
    }
    e->age=++tick;
    local.glyph=e->image.glyph;
    if (local.glyph.cp) memcpy(local.mask,e->image.mask,(size_t)local.glyph.w*local.glyph.h);
    pthread_mutex_unlock(&mu);
    return local.glyph.cp ? &local.glyph : NULL;
}
