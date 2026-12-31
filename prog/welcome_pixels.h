/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_WELCOME_PIXELS_H
#define NS_WELCOME_PIXELS_H
#include "../welcome.h"

typedef struct { fi_rect a; uint32_t *pixels; } welcome_canvas;
static void welcome_fill(void *d,int x,int y,int w,int h,uint32_t color)
{
    welcome_canvas *c=d;
    x-=c->a.x; y-=c->a.y;
    if (x<0 || y<0 || x+w>c->a.w || y+h>c->a.h) return;
    for (int j=0;j<h;j++) {
        uint32_t *row=c->pixels+(y+j)*c->a.w+x;
        for (int i=0;i<w;i++) row[i]=color;
    }
}
static int welcome_image(void *d,int x,int y,const unsigned char *src,int w,int h)
{
    welcome_canvas *c=d;
    x-=c->a.x; y-=c->a.y;
    if (x<0 || y<0 || x+w>c->a.w || y+h>c->a.h) return -1;
    for (int j=0;j<h;j++) {
        uint32_t *row=c->pixels+(y+j)*c->a.w+x;
        for (int i=0;i<w;i++,src+=4) {
            unsigned k=255-src[3], old=row[i];
            unsigned r=src[0]+(((old>>16)&255)*k+127)/255;
            unsigned g=src[1]+(((old>>8)&255)*k+127)/255;
            unsigned b=src[2]+((old&255)*k+127)/255;
            row[i]=(r<<16)|(g<<8)|b;
        }
    }
    return 0;
}
#endif
