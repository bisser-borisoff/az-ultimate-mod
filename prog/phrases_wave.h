/* Three-band phrase estimator, C99. Include in one translation unit.
 * Task 59: confidence scores heard places. Define PW_ANY_START before
 * inclusion for any PSSI boundary. Drop confidence is independent of this
 * choice. See the PW_*_CUT macros in the weights file. Rebuild scratch
 * allocations using sizeof(pw_work).
 * See README.md for data provenance, limits and scoring conventions. */
#ifndef PHRASES_WAVE_H
#define PHRASES_WAVE_H
#include <stdint.h>
#include "phrases_wave_weights.h"

#include "wave_types.h"

/* The caller provides one per bar plus one sentinel. */
typedef struct {
    float bin[16][3], out[11], hidden[24], contrast;
    double level[12]; /* prefix sums, including quiet passages late in a track */
    int prev, next;
    float sum[7], best[7];
    uint16_t start[7];
    uint8_t before[7];
} pw_work;

static inline int pw_clamp(int i, int n) { return i<0 ? 0 : (i>n ? n : i); }
static inline float pw_abs(float x) { return x < 0 ? -x : x; }
static inline float pw_relu(float x) { return x > 0 ? x : 0; }

/* Sum PWV7 in sixteenth notes. Round edges to nearest column, ties up. */
static inline int pw_measure(pw_work *s, const uint8_t *wave, int cols,
                              const uint32_t *ms, int nb, int first, int n, pw_cancel cancel)
{
    float scale[3]={1,1,1};
    for (int i=0; i<n; ++i) {
        if (pw_stopped(cancel)) return 0;
        pw_work *r=s+i;
        int from=pw_clamp((ms[first+4*i]*3+10)/20,cols), begin=from;
        int flux[3]={0};
        for (int q=0; q<16; ++q) {
            int b=first+4*i+q/4;
            int dt=b+1<nb ? (int)(ms[b+1]-ms[b]) : (int)(ms[b]-ms[b-1]);
            int to=pw_clamp(((ms[b]*4 + dt*(1+q%4))*3+40)/80,cols);
            int total[3]={0};
            for (int j=from; j<to; ++j) {
                if (!(j%1024) && pw_stopped(cancel)) return 0;
                for (int k=0;k<3;++k) {
                    int v=wave[3*j+k];
                    total[k]+=v;
                    int d=v-wave[3*(j==begin ? j : j-1)+k];
                    flux[k]+=d<0 ? -d : d;
                }
            }
            float inv=1.f/(to>from ? to-from : 1);
            for (int k=0;k<3;++k) r->bin[q][k]=total[k]*inv;
            from=to;
        }
        for (int k=0;k<3;++k) {
            float sum=0, peak=0, hit=0;
            for (int q=0;q<16;q+=4) {
                float top=0;
                for (int h=0;h<4;++h) {
                    float v=r->bin[q+h][k];
                    sum+=v;
                    if (v>top) top=v;
                }
                peak+=top;
                hit+=r->bin[q][k]-r->bin[q+3][k];
            }
            r->level[k]=sum/16;
            r->level[k+3]=peak/4-sum/16;
            r->level[k+6]=hit/4;
            r->level[k+9]=(float)flux[k]/(from>begin ? from-begin : 1);
            if (i>=3) {
                float a=(s[i-3].level[k]+s[i-2].level[k]+s[i-1].level[k]+r->level[k])/4;
                if (a>scale[k]) scale[k]=a;
            }
        }
    }
    for (int k=0;k<3;++k) s[n].bin[0][k]=scale[k];
    int last=-1000;
    for (int i=0;i<n;++i)
        for (int j=0;j<12;++j) s[i].level[j]/=scale[j%3];
    for (int i=0;i<n;++i) {
        float a=0,b=0;
        int m=n-i<4 ? n-i : 4;
        for (int j=i;j<i+m;++j) a+=s[j].level[0], b+=s[j].level[2];
        if (a>.75f*m && b>.65f*m) last=i;
        s[i].prev=last;
    }
    for (int i=n-1,next=2000;i>=0;--i) {
        if (s[i].prev==i) next=i;
        s[i].next=next;
    }
    /* Store inclusive sums in the level array for arbitrary windows. */
    for (int i=1;i<n;++i)
        for (int j=0;j<12;++j) s[i].level[j]+=s[i-1].level[j];
    return 1;
}

static inline void pw_profile(const pw_work *s, int n, float *profile)
{
    const float *scale=s[n].bin[0];
    for (int k=0;k<12;++k) {
        float avg=s[n-1].level[k]/n,dev=0;
        for (int i=0;i<n;++i)
            dev+=pw_abs(s[i].level[k]-(i?s[i-1].level[k]:0)-avg);
        profile[k]=avg;
        profile[12+k]=dev/n;
    }
    int p=24;
    for (int lag=4;lag<=32;lag*=2) {
        float sum[3]={0};
        for (int i=lag;i<n;++i)
            for (int q=0;q<16;++q)
                for (int k=0;k<3;++k)
                    sum[k]+=pw_abs(s[i].bin[q][k]-s[i-lag].bin[q][k]);
        for (int k=0;k<3;++k)
            profile[p++]=n>lag ? sum[k]/(16*scale[k]*(n-lag)) : 0;
    }
}

static inline void pw_features(const pw_work *s, int i, int n, float tempo, const float *profile, float *x)
{
    static const int8_t windows[][2]={{0,1},{-1,0},{0,4},{-4,0},{4,8},{-8,-4},
                                        {8,16},{-16,-8},{16,32},{-32,-16}};
    static const int8_t delta[][2]={{0,1},{2,3},{4,2},{3,5}};
    int p=0;
    const float *scale=s[n].bin[0];
    for (int w=0;w<10;++w) {
        int a=pw_clamp(i+windows[w][0],n), b=pw_clamp(i+windows[w][1],n);
        for (int k=0;k<(w<6?12:6);++k)
            x[p++]=a==b ? 0 : (s[b-1].level[k]-(a?s[a-1].level[k]:0))/(b-a);
    }
    for (int w=0;w<4;++w)
        for (int k=0;k<6;++k) x[p++]=x[12*delta[w][0]+k]-x[12*delta[w][1]+k];
    for (int lag=4;lag<=32;lag*=2) {
        for (int j=i-lag;j<=i+lag;j+=2*lag) {
            for (int k=0;k<3;++k) {
                float d=0;
                if (j>=0 && j<n)
                    for (int q=0;q<16;++q) d+=pw_abs(s[i].bin[q][k]-s[j].bin[q][k]);
                x[p++]=d/(16*scale[k]);
            }
        }
    }
    x[p++]=(float)i/n;
    for (int side=0;side<2;++side)
        for (int w=8;w<=64;w*=2) x[p++]=pw_relu(1.f-(float)(side?n-i:i)/w);
    x[p++]=pw_clamp(i-s[i].prev,32)/32.f;
    x[p++]=pw_clamp(s[i].next-i,32)/32.f;
    x[p++]=s[i].prev>=0;
    x[p++]=s[i].next<n;
    for (int w=4;w<=32;w*=2) x[p++]=i%w==0;
    x[p++]=tempo;
    x[p++]=n/200.f;
    for (int k=0;k<3;++k) x[p++]=scale[k]/128;
    for (int k=0;k<3;++k) x[p++]=x[k]-s[n-1].level[k]/n;
    for (int k=0;k<3;++k) x[p++]=(s[i].bin[0][k]-(i?s[i-1].bin[15][k]:0))/scale[k];
    for (int k=0;k<36;++k) x[p++]=profile[k];
    for (int k=0;k<3;++k) {
        float prev=0,edge=0,half=0,mag=0;
        for (int q=0;q<16;++q) {
            float v=s[i].bin[q][k];
            prev+=pw_abs(v-(i?s[i-1].bin[q][k]:0));
            if (q<4) {
                float d=v-(i?s[i-1].bin[12+q][k]:0);
                edge+=d;
                mag+=pw_abs(d);
            }
            if (q<8) half+=pw_abs(v-s[i].bin[8+q][k]);
        }
        x[p+k]=prev/(16*scale[k]);
        x[p+3+k]=edge/(4*scale[k]);
        x[p+6+k]=half/(8*scale[k]);
        x[p+9+k]=mag/(4*scale[k]);
    }
}

static inline float pw_min(float x,float y) { return x<y?x:y; }
static inline float pw_max(float x,float y) { return x>y?x:y; }

static inline float pw_mean(const pw_work *s,int a,int b,int k)
{
    return a==b?0:(float)((s[b-1].level[k]-(a?s[a-1].level[k]:0))/(b-a));
}

/* Until the context layer, out stores the 1/4/8-bar pattern distances.
 * stats holds four-bar minima, ranges, and peak maxima. */
static inline void pw_local(pw_work *s,int n,float *stats)
{
    for (int k=0;k<3;++k) {
        stats[k]=1e20f;
        stats[k+3]=.01f;
        stats[k+6]=.1f;
    }
    const int periods[]={1,4,8};
    for (int i=0;i<n;++i) {
        for (int k=0;k<3;++k) {
            if (i+4<=n) {
                float v=pw_mean(s,i,i+4,k);
                stats[k]=pw_min(stats[k],v);
                stats[k+3]=pw_max(stats[k+3],v);
                stats[k+6]=pw_max(stats[k+6],v+pw_mean(s,i,i+4,k+3));
            }
            for (int j=0;j<3;++j) {
                float d=0;
                int a=i-periods[j];
                if (a>=0)
                    for (int q=0;q<16;++q)
                        d+=pw_abs(s[i].bin[q][k]-s[a].bin[q][k]);
                s[i].out[3*j+k]=d/(16*s[n].bin[0][k]);
            }
        }
    }
    for (int k=0;k<3;++k) stats[k+3]=pw_max(.1f,stats[k+3]-stats[k]);
}

static inline float pw_pattern(const pw_work *s,int n,int a,int b,int k)
{
    float v=0;
    a=pw_clamp(a,n);
    b=pw_clamp(b,n);
    for (int h=a;h<b;++h) v+=s[h].out[k];
    return a==b?0:v/(b-a);
}

static inline void pw_places(const pw_work *s,int i,int n,const float *stats,float *x)
{
    const float *scale=s[n].bin[0];
    const int periods[]={1,4,8};
    for (int k=0;k<6;++k) {
        x[220+k]=pw_mean(s,pw_clamp(i-2,n),i,k);
        x[226+k]=pw_mean(s,i,pw_clamp(i+2,n),k);
        x[232+k]=x[30+k]-x[42+k];
    }
    for (int k=0;k<3;++k) {
        for (int h=0;h<4;++h) {
            int b=i-1+h/2;
            float v=0;
            if (b>=0)
                for (int q=0;q<8;++q) v+=s[b].bin[(h%2)*8+q][k];
            x[238+h*3+k]=v/(8*scale[k]);
        }
        float d=0,attack=0,tail=0;
        for (int q=0;q<4;++q) {
            float a=s[i].bin[q][k];
            d+=a-(i?s[i-1].bin[q][k]:0);
            attack=pw_max(attack,a);
            if (i) tail=pw_max(tail,s[i-1].bin[q+12][k]);
        }
        x[250+k]=d/(4*scale[k]);
        x[253+k]=(attack-tail)/scale[k];
        for (int j=0;j<3;++j) {
            int lag=periods[j],p=256+6*j+k;
            x[p]=pw_pattern(s,n,i,i+lag,3*j+k);
            x[p+3]=x[p]-.5f*(pw_pattern(s,n,i-lag,i,3*j+k)
                              +pw_pattern(s,n,i+lag,i+2*lag,3*j+k));
        }
        for (int j=0;j<4;++j) {
            int lag=2<<j;
            for (int side=0;side<2;++side) {
                int b=i-1+side*lag;
                float v=0;
                if (b>=lag && b<n)
                    for (int q=0;q<16;++q)
                        v+=pw_abs(s[b].bin[q][k]-s[b-lag].bin[q][k]);
                x[274+6*j+3*side+k]=v/(16*scale[k]);
            }
        }
    }
    for (int j=0;j<4;++j) {
        int base=24+12*j, p=298+3*j+(j>=2?18:0);
        for (int k=0;k<3;++k) {
            x[p+k]=(x[base+k]-stats[k])/stats[3+k];
            if (j<2) {
                x[310+3*j+k]=(x[base+k]+x[base+3+k])/stats[k+6];
                x[316+3*j+k]=pw_min(x[p+k],.8f)*1.25f;
            }
        }
        x[p+6]=x[p]*x[p+2];
        x[p+7]=pw_min(x[p],x[p+2]);
        x[p+8]=pw_min(x[p+7],x[p+1]);
    }
}

static inline void pw_embed(const float *x,float *hidden)
{
    float h[56];
    for (int k=0;k<56;++k) h[k]=pw_b1[k];
    for (int i=0;i<334;++i) {
        float z=(x[i]-pw_mu[i])*pw_inv[i];
        for (int k=0;k<56;++k) h[k]+=z*pw_w1[i*56+k];
    }
    for (int k=0;k<24;++k) hidden[k]=pw_b2[k];
    for (int i=0;i<56;++i) {
        float z=pw_relu(h[i]);
        for (int k=0;k<24;++k) hidden[k]+=z*pw_w2[i*24+k];
    }
    for (int k=0;k<24;++k) hidden[k]=pw_relu(hidden[k]);
}

static inline void pw_context(pw_work *s,int n,int i)
{
    static const int8_t delta[]={0,-1,1,-2,2,-4,4,-8,8,-16,16};
    float layer[48];
    for (int k=0;k<48;++k) layer[k]=pw_b3[k];
    for (int d=0;d<11;++d) {
        int b=i+delta[d];
        if (b<0 || b>=n) continue;
        for (int j=0;j<24;++j) {
            float v=s[b].hidden[j];
            for (int k=0;k<48;++k) layer[k]+=v*pw_w3[(d*24+j)*48+k];
        }
    }
    for (int k=0;k<11;++k) s[i].out[k]=pw_b4[k];
    for (int j=0;j<48;++j) {
        float v=pw_relu(layer[j]);
        for (int k=0;k<11;++k) s[i].out[k]+=v*pw_w4[j*11+k];
    }
}

static inline int pw_is_drop(int a,int k)
{
    return (a==PW_UP || a==PW_DOWN) && k==PW_CHORUS;
}

/* At each possible start, maximise over predecessor labels just once.
 * best also subtracts the emission prefix at the start of the new run. */
static inline int pw_decode(pw_work *s,int n,pw_run *runs,int cap,pw_cancel cancel)
{
    /* Anchor the meter at the preceding strong event, excluding this bar.
     * Save the following anchor for confidence only. */
    for (int i=0,last=-1;i<n;++i) {
        s[i].prev=last<0?1001:i-last;
        if (i && s[i].out[7]>=2.75f) last=i;
    }
    for (int i=n-1,next=n;i>=0;--i) {
        s[i].next=next==n?1001:next-i;
        if (s[i].out[7]>=2.75f) next=i;
    }
    for (int k=0;k<7;++k) {
        s[0].sum[k]=0;
        s[0].best[k]=pw_cfg[5]*pw_first[k];
    }
    int label=0;
    float high=-1e30f;
    for (int e=1;e<=n;++e) {
        if (!(e%8) && pw_stopped(cancel)) return -1;
        float best[7];
        for (int k=0;k<7;++k) {
            s[e].sum[k]=s[e-1].sum[k]+pw_cfg[0]*s[e-1].out[k];
            best[k]=-1e30f;
        }
        for (int d=1;d<=96 && d<=e;++d) {
            for (int k=0;k<7;++k) {
                float v=pw_cfg[4]*pw_length[d*7+k];
                float z=s[e-d].best[k]+(e==n?.05f*v:v);
                if (z>best[k]) {
                    best[k]=z;
                    s[e].start[k]=(uint16_t)(e-d);
                }
            }
        }
        for (int k=0;k<7;++k) best[k]+=s[e].sum[k];
        if (e==n) {
            for (int k=0;k<7;++k) {
                float z=best[k]+pw_cfg[5]*pw_last[k];
                if (z>high) high=z,label=k;
            }
            break;
        }
        int gap=s[e].prev;
        float phase=gap>32?0:(gap%8==0)+.5f*(gap%16==0)-.5f;
        float heard=pw_min(6,pw_max(-3,s[e].out[10]));
        float edge=s[e].out[7]*pw_cfg[1]+heard*pw_cfg[8]-pw_cfg[6]+pw_cfg[7]*phase;
        for (int k=0;k<7;++k) {
            float top=-1e30f;
            for (int a=0;a<7;++a) {
                float v=pw_trans[a*7+k]*pw_cfg[5]+edge;
                if (k!=a) v+=s[e].out[8]*pw_cfg[2];
                if (pw_is_drop(a,k)) v+=s[e].out[9]*pw_cfg[3];
                float z=best[a]+v;
                if (z>top) top=z,s[e].before[k]=(uint8_t)a;
            }
            s[e].best[k]=top-s[e].sum[k];
        }
    }
    int count=0;
    for (int e=n;e>0;) {
        if (count>=cap) return -1;
        int from=s[e].start[label];
        runs[count++]=(pw_run){from,e,label,0,0};
        if (from) label=s[from].before[label];
        e=from;
    }
    for (int i=0;i<count/2;++i) {
        pw_run tmp=runs[i];
        runs[i]=runs[count-i-1];
        runs[count-i-1]=tmp;
    }
    return count;
}

static inline float pw_margin(const pw_work *s,int a,int b,int k)
{
    float chosen=0,alt=-1e30f;
    for (int l=0;l<7;++l) {
        float v=0;
        for (int j=a;j<b;++j) v+=s[j].out[l];
        if (l==k) chosen=v;
        else if (v>alt) alt=v;
    }
    return (chosen-alt)/(b-a);
}

static inline float pw_conf(const float *w,const float *x)
{
    double v=0;
    for (int i=0;i<49;++i) v+=(double)w[i]*x[i];
    double q=1-(v<0?-v:v)/1024;
    if (v>32 || v< -32) return v>0 ? 1 : 0;
    for (int i=0;i<10;++i) q*=q;
    return (float)((v>=0?1:q)/(1+q));
}

static inline float pw_around(const pw_work *s,int n,int a,int b,int drop)
{
    a=pw_clamp(a,n);
    b=pw_clamp(b,n);
    double sum=0;
    for (int j=a;j<b;++j) {
        const float *z=s[j].out;
        sum+=drop ? pw_relu(z[9]) : z[3]-pw_max(z[1],z[2]);
    }
    return a==b?0:(float)(sum/(b-a));
}

static inline int pw_confidences(const pw_work *s,int n,pw_run *runs,int count,pw_cancel cancel)
{
    double other=0,area=0;
    float peak=-1e30f;
    int anchors=0;
    for (int i=0;i<n;++i) {
        const float *z=s[i].out;
        other+=pw_max(z[5],z[6]);
        peak=pw_max(peak,z[9]);
        area+=pw_relu(z[9]);
        anchors+=(z[7]>2.75f);
    }
    for (int j=1;j<count;++j) {
        if (!(j%8) && pw_stopped(cancel)) return 0;
        int i=runs[j].beat, l=runs[j-1].beat, r=runs[j].end;
        int a=runs[j-1].label,k=runs[j].label;
        int change=a!=k && !((a==1 || a==2) && (k==1 || k==2));
        int strong=s[i].contrast>=.15f;
        const float *z=s[i].out;
        float x[49]={1,z[7],z[8],z[9],z[10],change,pw_is_drop(a,k),strong,strong||change,
                     pw_margin(s,i-l>4?i-4:l,i,a),pw_margin(s,i,r-i>4?i+4:r,k)};
        const int gap[]={i-l,r-i,s[i].prev,s[i].next};
        for (int m=0;m<4;++m) {
            int d=gap[m];
            x[11+4*m]=d<=32 && d%4==0;
            x[12+4*m]=d<=32 && d%8==0;
            x[13+4*m]=d==8;
            x[14+4*m]=d==16;
        }
        x[27]=l==0;
        x[28]=r==n;
        const int distance[]={1,4,8,4,8};
        for (int m=0;m<5;++m) {
            int d=distance[m],col=m<3?7:9;
            float v=-12;
            if (i-d>0) v=pw_max(v,s[i-d].out[col]);
            if (i+d<n) v=pw_max(v,s[i+d].out[col]);
            x[29+m]=v;
        }
        x[34]=(float)(other/n);
        x[35]=peak;
        x[36]=(float)(area/n);
        x[37]=pw_around(s,n,i-16,i-4,0);
        x[38]=pw_around(s,n,i-4,i,0);
        x[39]=pw_around(s,n,i,i+4,0);
        x[40]=pw_around(s,n,i+4,i+16,0);
        x[41]=pw_around(s,n,i-24,i,1);
        x[42]=pw_around(s,n,i+1,i+25,1);
        x[43]=pw_min(4,pw_max(-4,z[7]-z[10]));
        x[44]=pw_min(4,pw_max(-4,z[9]-z[8]));
        x[45]=s[i].contrast;
        x[46]=pw_relu(z[7]-3);
        x[47]=pw_relu(z[9]-3);
        x[48]=anchors*8.f/n;
#ifdef PW_ANY_START
        runs[j].confidence=pw_conf(pw_any,x);
#else
        runs[j].confidence=pw_conf(pw_sure,x);
#endif
        if (pw_is_drop(a,k)) runs[j].drop=pw_conf(pw_safe,x);
    }
    return 1;
}

/* Whole, verified SW_BANDS / PWV7 (low,mid,high at 150 Hz) and grid.
 * Caller owns scratch and output. nb/4+1 work items and nb/4 runs suffice.
 * Returns number of runs, 0 for unusable input, -1 on cancellation or short buffers.
 * The initial pickup and trailing partial bar belong to their adjacent runs.
 * Ignore all outputs unless the result is positive. */
static inline int phrases_wave(const uint8_t *wave,int cols,const uint32_t *ms,
                               const uint8_t *bar,int nb,pw_work *s,int size,
                               pw_run *runs,int cap,pw_cancel cancel)
{
    if (!wave || !ms || !bar || !s || !runs || cols<1 || cols>540000 || nb<64 || nb>4102)
        return 0;
    int first=-1;
    for (int b=0;b<nb;++b) {
        if (ms[b]>3600000 || (b && ms[b]<=ms[b-1])) return 0;
        if (bar[b]==1 && first<0) first=b;
        if (first>=0 && bar[b]!=(b-first)%4+1) return 0;
    }
    if (first<0 || first>3 || (int)ms[nb-1]*3>cols*20+15000 ||
        (int)ms[nb-1]*3<cols*20-15000) return 0;
    int n=(nb-first)/4;
    if (n<16 || n>1024) return 0;
    if (size<=n || cap<1) return -1;
    if (!pw_measure(s,wave,cols,ms,nb,first,n,cancel)) return -1;
    float profile[36];
    pw_profile(s,n,profile);
    float tempo=(ms[first+4*(n-1)]-ms[first])/((n-1)*2000.f);
    if (s[n].bin[0][0]+s[n].bin[0][1]+s[n].bin[0][2]<=3) return 0;
    float stats[9];
    pw_local(s,n,stats);
    for (int i=0;i<n;++i) {
        if (!(i%4) && pw_stopped(cancel)) return -1;
        float x[334];
        pw_features(s,i,n,tempo,profile,x);
        pw_places(s,i,n,stats,x);
        s[i].contrast=pw_max(pw_abs(x[102]),pw_max(pw_abs(x[103]),pw_abs(x[104])));
        pw_embed(x,s[i].hidden);
    }
    for (int i=0;i<n;++i) {
        if (!(i%8) && pw_stopped(cancel)) return -1;
        pw_context(s,n,i);
    }
    int count=pw_decode(s,n,runs,cap,cancel);
    if (count<=0) return count;
    if (!pw_confidences(s,n,runs,count,cancel)) return -1;
    for (int j=0;j<count;++j) {
        runs[j].beat=j ? first+4*runs[j].beat : 0;
        runs[j].end=j+1==count ? nb : first+4*runs[j].end;
    }
    return count;
}
#endif
