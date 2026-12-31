/* SPDX-License-Identifier: GPL-3.0-only
 * EP147 2.00 artwork. Four embedded PNGs. No logo bytes ship with the program. */
#ifndef NS_BRMARKS_H
#define NS_BRMARKS_H
#include "brmodel.h"
#if BR_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
typedef struct { uint32_t file, size, crc; } br_png;
static const br_png br_pngs[4] = { /* in SL_APPLE .. SL_TIDAL order */
    {0x2c6f310,2356,0x8c27fc2a}, {0x2c70190,1386,0x6c2bef92},
    {0x2c688b0,1594,0xa9231711}, {0x2c6eea0,1126,0x3357cbc9}
};
static inline uint32_t mark_be(const uint8_t *p)
{
    return (uint32_t)p[0]<<24 | p[1]<<16 | p[2]<<8 | p[3];
}
static inline uint32_t mark_crc(const uint8_t *p, unsigned n)
{
    uint32_t c=~0u;
    while (n--) {
        c^=*p++;
        for (int j=0;j<8;j++) c=(c>>1)^((0u-(c&1))&0xedb88320u);
    }
    return ~c;
}
typedef int (*mark_unpack)(uint8_t *,unsigned long *,const uint8_t *,unsigned long);
typedef uint8_t mark_rows[90][361];
static inline int mark_decode(const uint8_t *p,unsigned n,const br_png *expected,mark_unpack unpack,mark_rows raw)
{
    if (!unpack || n!=expected->size || mark_crc(p,n)!=expected->crc ||
        memcmp(p,"\211PNG\r\n\032\n",8) || mark_be(p+16)!=90 || mark_be(p+20)!=90 ||
        memcmp(p+24,"\010\006\0\0\0",5) || memcmp(p+n-8,"IEND",4)) return 0;
    /* Known non-interlaced RGBA8, one IDAT. Bound both input and output. */
    unsigned long size=sizeof(mark_rows);
    unsigned i=33;
    for (;;) {
        if (n-i<12 || mark_be(p+i)>n-i-12) return 0;
        unsigned len=mark_be(p+i);
        if (!memcmp(p+i+4,"IDAT",4)) {
            if (unpack(raw[0],&size,p+i+8,len) || size!=sizeof(mark_rows)) return 0;
            break;
        }
        i+=len+12;
    }
    for (int y=0;y<90;y++) {
        unsigned f=raw[y][0];
        if (f>4) return 0;
        for (int x=1;x<361;x++) {
            int a=x>4?raw[y][x-4]:0, b=y?raw[y-1][x]:0, c=y && x>4?raw[y-1][x-4]:0;
            int pa=abs(b-c), pb=abs(a-c), pc=abs(a+b-2*c);
            int add=f==0?0:f==1?a:f==2?b:f==3?(a+b)/2:pa<=pb && pa<=pc?a:pb<=pc?b:c;
            raw[y][x]=(uint8_t)(raw[y][x]+add);
        }
    }
    return 1;
}
static inline void mark_service(br_marks *m,int k,const mark_rows raw)
{
    int w=k?48:44, start=(90-w)/2;
    for (int y=0;y<48;y++) for (int x=0;x<48;x++) {
        const uint8_t *q=&raw[start+(y*w+24)/48][1+4*(start+(x*w+24)/48)];
        m->px[k][48*y+x]=mark_be(q)>>8;
    }
    m->mask|=1u<<k;
}
static inline void br_marks_read(br_marks *m)
{
    memset(m,0,sizeof *m);
#ifdef __APPLE__
    void *lib=dlopen("libz.dylib",RTLD_LAZY);
#else
    void *lib=dlopen("libz.so.1",RTLD_LAZY);
#endif
    if (!lib) return;
    mark_unpack unpack=(mark_unpack)dlsym(lib,"uncompress");
    uint8_t buf[4][2356];
    mark_rows raw;
    br_vec v[4];
    for (int i=0;i<4;i++) v[i]=(br_vec){0x400000+br_pngs[i].file,buf[i],br_pngs[i].size};
    int got=br_rdv(v,4);
    for (int i=0;i<got;i++)
        if (mark_decode(buf[i],br_pngs[i].size,&br_pngs[i],unpack,raw)) mark_service(m,i,raw);
    dlclose(lib);
}

/* Access serialized by the caller. A deck card can outlive a change of
 * EP pid. Once verified, the bytes of each fixed-CRC mark never change.
 * The current pid's mask still decides whether it may be offered. */
typedef struct { br_marks art; unsigned ready; int pid; } br_mark_cache;
static inline void br_marks_load(br_mark_cache *cache, int pid)
{
    if (cache->pid == pid) return;
    br_marks fresh = { 0 };
    if (pid > 1) br_marks_read(&fresh);
    for (int i = 0; i < 4; i++)
        if ((fresh.mask & ~cache->ready) >> i & 1)
            memcpy(cache->art.px[i], fresh.px[i], sizeof fresh.px[i]);
    cache->ready |= fresh.mask;
    cache->art.mask = fresh.mask;
    cache->pid = pid;
}
#endif
#endif
