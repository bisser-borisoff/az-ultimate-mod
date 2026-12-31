/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_SHADERS_H
#define NS_SHADERS_H
#define GLSL "#version 300 es\nprecision highp float;precision highp int;precision highp usampler2D;\n"
/* a full rect: v in pixels from the window's top left */
static const char VS_RECT[] =
GLSL "layout(location=0)in vec2 p;uniform vec4 r;uniform vec2 s;out vec2 v;\n"
"void main(){vec2 q=r.xy+p*r.zw;v=q;gl_Position=vec4(q.x/s.x*2.-1.,1.-q.y/s.y*2.,0,1);}\n";
/* the track's pixel X at this zoom and tempo is always the same columns, so a peak keeps its height as it moves; whole
 * pixels only. A band is bright where it stands alone and deeper over another: that is what looks sharp. */
#define WAVE_FN \
"vec3 lo(float q){return mix(vec3(.040,.333,.941),vec3(.247,.553,1.),q);}\n" \
"vec3 lm(float q){return mix(vec3(.725,.416,.071),vec3(.851,.553,.180),q);}\n" \
"vec4 ink(vec3 c,float q){vec3 b=lo(q);float a=c.r;\n" \
" b=mix(b,mix(vec3(1.,.678,.141),lm(q),c.r),c.g);a=max(a,c.g);\n" \
" b=mix(b,mix(mix(vec3(1),vec3(.812,.863,1.),c.r),vec3(1.,.953,.871),c.g),c.b);return vec4(b,max(a,c.b));}\n"
static const char FS_WAVE[] =
GLSL "uniform usampler2D t;uniform int n,x0,head;uniform float k,cy,gain,deep;in vec2 v;out vec4 o;\n"
"vec3 tx(int i){if(i<0||i>=n)return vec3(0);return vec3(texelFetch(t,ivec2(i&2047,i>>11),0).rgb);}\n"
"vec3 col(int X){return tx(int(floor(float(X)*k)))*gain;}\n" /* one column a pixel, as the stock screen: see nt_far */
WAVE_FN
"void main(){float d=abs(v.y-cy);vec3 c=clamp(col(x0+int(floor(v.x))-head)-d+.5,0.,1.);\n"
" o=ink(c,clamp(d/deep,0.,1.));if(int(floor(v.x))<head)o.rgb*=.80;}\n";
/* Far away whole pixels are taken only 9 to 37 times a second, and the picture trembled: it fades from one to the next instead. What a
 * pixel's column shows is worked out once, by nt_far(), and drawn as one strip (done in every one of its 138 pixels it was
 * too much for the chip: 50 pictures a second, b.sr's deck, 2026-12-26). */
/* The two pixels are mixed as LIGHT (squares), not as numbers: half of 1 and half of 1 as numbers is less than half the light, and every
 * thin line went dark and bright again at each step (b.sr saw it tremble, 2026-12-26). */
static const char VS_FAR[] =
GLSL "layout(location=0)in vec2 p;layout(location=1)in vec4 a;layout(location=2)in vec4 b;uniform vec4 r;uniform vec2 s;\n"
"uniform float gain;out vec2 v;flat out vec3 h0;flat out vec3 h1;\n"
"void main(){float g=255.*gain;h0=a.rgb*g;h1=b.rgb*g;vec2 q=vec2(r.x+float(gl_InstanceID)+p.x,r.y+p.y*r.w);v=q;gl_Position=vec4(q.x/s.x*2.-1.,1.-q.y/s.y*2.,0,1);}\n";
static const char FS_FAR[] =
GLSL "uniform float cy,w,deep;uniform int head;in vec2 v;flat in vec3 h0;flat in vec3 h1;out vec4 o;\n"
WAVE_FN
"void main(){float d=abs(v.y-cy),q=clamp(d/deep,0.,1.);vec4 a=ink(clamp(h0-d+.5,0.,1.),q),b=ink(clamp(h1-d+.5,0.,1.),q);\n"
" float t=mix(a.a,b.a,w);o=vec4(sqrt(mix(a.rgb*a.rgb*a.a,b.rgb*b.rgb*b.a,w)/max(t,.001)),sqrt(t));if(int(floor(v.x))<head)o.rgb*=.80;}\n";
/* One PWV5 column, big endian, RG8UI. The far path brings the same
 * colour and height in normalized vertex bytes. Interpolate energy with
 * coverage BEFORE taking the square root, including on a transparent edge. */
#define COLOR_FINISH \
" float shade=1.-dim+(dim+.10)*min(d/deep,1.);if(int(floor(v.x))<head)shade*=.80;o.rgb*=shade;}\n"
static const char FS_RGB[] =
GLSL "uniform usampler2D t;uniform int n,x0,head;uniform float k,cy,gain,deep,dim;uniform vec2 full;in vec2 v;out vec4 o;\n"
"void main(){float d=abs(v.y-cy);int i=int(floor(float(x0+int(floor(v.x))-head)*k));\n"
" if(i<0||i>=n){o=vec4(0);return;}uvec2 p=texelFetch(t,ivec2(i&2047,i>>11),0).rg;uint u=p.r*256u+p.g;\n"
" vec3 c=vec3(uvec3(u>>8,u>>5,u>>2)&224u)/255.;float h=float((u>>2)&31u)*gain;\n"
" float m=max(c.r,max(c.g,c.b));if(m>0.)c=max(m-(m-c)*(1.+full.x),0.)*(1.+full.y*(1./m-1.));\n" /* nt_vivid() */
" o=vec4(c,sqrt(clamp(h-d+.5,0.,1.)));\n"
COLOR_FINISH;
static const char VS_RGB_FAR[] =
GLSL "layout(location=0)in vec2 p;layout(location=1)in vec4 a;layout(location=2)in vec4 b;layout(location=3)in vec4 c;layout(location=4)in vec4 e;\n"
"uniform vec4 r;uniform vec2 s;uniform float gain;out vec2 v;flat out vec4 h;flat out mat4 light;\n"
"vec4 power(vec3 ink){return vec4(ink*ink,1.); }\n"
"void main(){h=round(vec4(a.a,b.a,c.a,e.a)*255.)*gain;light=mat4(power(a.rgb),power(b.rgb),power(c.rgb),power(e.rgb));\n"
" vec2 q=vec2(r.x+float(gl_InstanceID)+p.x,r.y+p.y*r.w);v=q;gl_Position=vec4(q.x/s.x*2.-1.,1.-q.y/s.y*2.,0,1);}\n";
static const char FS_RGB_FAR[] =
GLSL "uniform float cy,deep,dim;uniform vec4 w;uniform int head;in vec2 v;flat in vec4 h;flat in mat4 light;out vec4 o;\n"
"void main(){float d=abs(v.y-cy);vec4 a=light*(clamp(h-d+.5,0.,1.)*w);\n"
" o=vec4(sqrt(a.rgb/max(a.a,.001)),sqrt(a.a));\n"
COLOR_FINISH;
#undef COLOR_FINISH
/* Only for an attenuated lane. The original two/four taps still
 * interpolate light. Read peak bytes as unnormalised vertex attributes:
 * one quotient per tap per vertex, none per fragment or CPU frame.
 * full is the original silhouette, independent of the four weights. */
#define STEM_VERTEX \
"uniform vec4 weights;uniform vec4 r;uniform vec2 s;uniform float gain;out vec2 v;\n" \
"float share(vec4 p){float all=dot(p,vec4(1));if(all==0.)return 1.;\n" \
" return min(256.,floor((dot(p,weights)+floor(all*.5))/all))/256.;}\n" \
"void place(vec2 p){vec2 q=vec2(r.x+float(gl_InstanceID)+p.x,r.y+p.y*r.w);v=q;gl_Position=vec4(q.x/s.x*2.-1.,1.-q.y/s.y*2.,0,1);}\n"
/* Over the grey silhouette in one pass, including fractional edge
 * coverage. Never tint a pixel whose height didn't change. */
#define STEM_OVER \
"vec4 overGrey(vec4 ink,float full){float g=max(0.,full-ink.a);float a=ink.a+g;\n" \
" return vec4((ink.rgb*ink.a+vec3(62.,70.,84.)*(g/255.))/max(a,.00001),a);}\n"
static const char VS_STEM[] =
GLSL "layout(location=0)in vec2 p;layout(location=1)in vec4 a;layout(location=2)in vec4 b;\n"
"layout(location=3)in vec4 e;layout(location=4)in vec4 f;flat out vec4 h0;flat out vec4 h1;\n"
STEM_VERTEX
"vec4 heights(vec3 c,vec4 peaks){vec3 h=c*(255.*gain);return vec4(h*share(peaks),max(h.r,max(h.g,h.b)));}\n"
"void main(){h0=heights(a.rgb,e);h1=heights(b.rgb,f);place(p);}\n";
static const char FS_STEM[] =
GLSL "uniform float cy,w,deep;uniform int head;in vec2 v;flat in vec4 h0;flat in vec4 h1;out vec4 o;\n"
WAVE_FN STEM_OVER
"void main(){float d=abs(v.y-cy),q=clamp(d/deep,0.,1.);vec4 a=ink(clamp(h0.rgb-d+.5,0.,1.),q);\n"
" vec2 g=clamp(vec2(h0.a,h1.a)-d+.5,0.,1.);if(w<0.)o=overGrey(a,g.x);else{\n"
" vec4 b=ink(clamp(h1.rgb-d+.5,0.,1.),q);float t=mix(a.a,b.a,w);\n"
" o=overGrey(vec4(sqrt(mix(a.rgb*a.a*a.rgb,b.rgb*b.a*b.rgb,w)/max(t,.001)),sqrt(t)),sqrt(mix(g.x,g.y,w)));}\n"
" if(int(floor(v.x))<head)o.rgb*=.80;}\n";
static const char VS_STEM_RGB[] =
GLSL "layout(location=0)in vec2 p;layout(location=1)in vec4 a;layout(location=2)in vec4 b;layout(location=3)in vec4 c;layout(location=4)in vec4 e;\n"
"layout(location=5)in vec4 i;layout(location=6)in vec4 j;layout(location=7)in vec4 k;layout(location=8)in vec4 l;\n"
"flat out vec4 h;flat out vec4 full;flat out mat4 light;\n"
STEM_VERTEX
"vec4 power(vec3 ink){return vec4(ink*ink,1.);}\n"
"void main(){full=round(vec4(a.a,b.a,c.a,e.a)*255.)*gain;h=full*vec4(share(i),share(j),share(k),share(l));\n"
" light=mat4(power(a.rgb),power(b.rgb),power(c.rgb),power(e.rgb));place(p);}\n";
static const char FS_STEM_RGB[] =
GLSL "uniform float cy,deep,dim;uniform vec4 w;uniform int head;in vec2 v;flat in vec4 h;flat in vec4 full;flat in mat4 light;out vec4 o;\n"
STEM_OVER
"void main(){float d=abs(v.y-cy);vec4 a=light*(clamp(h-d+.5,0.,1.)*w);\n"
" float shade=1.-dim+(dim+.10)*min(d/deep,1.);\n"
" o=overGrey(vec4(sqrt(a.rgb/max(a.a,.001))*shade,sqrt(a.a)),sqrt(dot(clamp(full-d+.5,0.,1.),w)));\n"
" if(int(floor(v.x))<head)o.rgb*=.80;}\n";
#undef STEM_VERTEX
#undef STEM_OVER
/* every shape and letter */
static const char VS_SHAPE[] =
GLSL "layout(location=0)in vec4 a;layout(location=1)in vec4 b;layout(location=2)in vec2 r;layout(location=3)in vec4 c0;layout(location=4)in vec4 c1;layout(location=5)in vec4 e;uniform vec2 s;\n"
"out vec2 l;flat out vec4 g;flat out vec4 ex;out vec4 k0;out vec4 k1;\n"
"void main(){vec2 p=mix(a.xy,a.zw,vec2(gl_VertexID&1,gl_VertexID>>1));l=p-b.xy;g=vec4(b.zw,r);ex=e;k0=c0;k1=c1;gl_Position=vec4(p.x/s.x*2.-1.,1.-p.y/s.y*2.,0,1);}\n";
static const char FS_SHAPE[] =
GLSL "uniform sampler2D t;in vec2 l;flat in vec4 g;flat in vec4 ex;in vec4 k0;in vec4 k1;out vec4 o;\n"
"void main(){int k=int(g.w+.5);\n"
" if(k==1){ivec2 q=ivec2(floor(l));if(ex.z>0.)q.x=int(ex.z)-1-q.x;\n"
"  if(ex.w>0.){int W=int(g.x+.5);float s=q.x<0?0.:texelFetch(t,ivec2(ex.xy)+q,0).r,u=q.x+1<W?texelFetch(t,ivec2(ex.xy)+q+ivec2(1,0),0).r:0.;o=vec4(k0.rgb,k0.a*mix(s,u,ex.w));return;}\n"
"  o=vec4(k0.rgb,k0.a*texelFetch(t,ivec2(ex.xy)+q,0).r);return;}\n"
" if(k==2){float r=length(l),w=atan(l.x,-l.y),m=(ex.z+ex.w)*.5;w=abs(mod(w-m+3.14159265,6.2831853)-3.14159265)-(ex.w-ex.z)*.5;\n"
"  o=vec4(k0.rgb,k0.a*clamp(.5-max(abs(r-ex.x)-ex.y*.5,w*r),0.,1.));return;}\n"
/* the needle: thick in the middle (g.y is half its length), a dark line beside it and a soft shadow to the left, all gone at the ends; tests/needle_gl.c */
" if(k==5){float u=abs(l.y)/g.y,s=1.-smoothstep(0.,1.,u),b=.35*clamp((1.-u)*g.y/22.,0.,1.)+2.15*s,q=abs(l.x)-b;\n"
"  float a=clamp(min(l.x+.5,b)-max(l.x-.5,-b),0.,1.),n=min(abs(l.x)/2.5,1.),f=1.-clamp((abs(l.x+1.)-b)/9.,0.,1.),h=.65*s*f*f;\n"
"  h=mix(h,max(h,.9*s),clamp(2.5-q,0.,1.));float al=a+(1.-a)*h;\n"
"  o=vec4(k0.rgb*(1.-.25*s*n*n)*a/max(al,.0001),k0.a*al);return;}\n"
" vec2 d=abs(l)-g.xy+g.z;float e=length(max(d,0.))+min(max(d.x,d.y),0.)-g.z;\n"
" if(k==3){float q=clamp(e/ex.x,0.,1.);o=vec4(k0.rgb,k0.a*(1.-q)*(1.-q));return;}\n"
" if(k==4){o=vec4(k0.rgb,k0.a*clamp(.5+e,0.,1.));return;}\n"
" vec4 c=mix(k0,k1,clamp(l.y/g.y*.5+.5,0.,1.));o=vec4(c.rgb,c.a*clamp(.5-e,0.,1.));}\n";
/* a picture made by the processor (the INFO panel), pixel for pixel; its bytes are B, G, R */
static const char FS_PIC[] =
GLSL "uniform sampler2D t;uniform vec2 at;in vec2 v;out vec4 o;void main(){o=texelFetch(t,ivec2(v-at),0).bgra;}\n"; /* its fourth byte counts only where it is blended (BEAT FX) */
#endif
