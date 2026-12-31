/* SPDX-License-Identifier: GPL-3.0-only
 * The text of the columns that show a field, from the live list and the stick's library. */
#ifndef NS_BRVALS_H
#define NS_BRVALS_H
#include <stdio.h>
#include <string.h>
#include "brmodel.h"
static inline int bv_wanted(const br_model *m)
{
    for (int i = 0; m->view == BV_LIST && i < m->ncol; i++) if (m->field[i]) return 1;
    return 0;
}
/* Keep zero distinct from a missing, partial or malformed cell. */
static inline void bv_parse(int field, const char *name, const char *s, char *out)
{
    if (field == BF_COUNT && !strcmp(name, "DJ Play Count")) {
        size_t n = strspn(s, "0123456789");
        if (n && n <= 9 && !s[n]) memcpy(out, s, n+1);
    } else if (field == BF_RATING && !strcmp(name, "Rating")) {
        int stars = 0;
        for (int j = 0; j < 5; j++) {
            if (j && *s++ != ' ') return;
            if (j == stars && !strncmp(s, "★", 3)) stars++;
            else if (strncmp(s, "☆", 3)) return;
            s += 3;
        }
        if (!*s) snprintf(out, LF_TEXT, "%d/5", stars);
    }
}
/* Core 1.2.9 g_b2c. A rendered string is keyed by content id, title
 * hash and field, exactly as in bf_paint. Never dereference jstr. */
typedef struct {
    uint32_t cid, hash;
    uint8_t field, state, made, pad;
    int32_t kind;
    int64_t used;
    char text[256];
    uint64_t jstr;
} bv_entry;
_Static_assert(sizeof(bv_entry)==288, "Column Edit cache stride");
static inline uint32_t bv_hash(const char *s)
{
    uint32_t h=2166136261u;
    while (*s) h=(h ^ (unsigned char)*s++) * 16777619u;
    return h ? h : 1;
}
static inline int bv_number(int field) { return field==BF_RATING ? 4 : field==BF_COUNT ? 13 : field==LF_ADDED ? 14 : 0; }
static inline int bv_date(const char *s)
{
    return strlen(s)==10 && strspn(s,"0123456789")==4 && s[4]=='-' &&
        strspn(s+5,"0123456789")==2 && s[7]=='-' && strspn(s+8,"0123456789")==2;
}
static inline void bv_cached(br_model *m, uint64_t base)
{
    static bv_entry cache[512];
    int read = 0;
    if (m->view != BV_LIST) return;
    for (int i=0;i<m->ncol;i++) {
        const int at=br_fslot(m->col[i].id), field=bv_number(m->field[i]);
        if (at<0 || !field) continue;
        for (int k=0;k<m->l[0].n;k++) {
            const br_row *r=&m->l[0].row[k];
            char *out=m->val[k][at];
            if (!r->held || !r->id || !*r->title) continue;
            /* Core B2_ADDED is the player's content.dateAdded. Prefer it
             * to the export when available, as the two can diverge. */
            if (m->field[i]==LF_ADDED) {
                if (m->info.on && m->info.have && m->info.id==r->id &&
                    !strcmp(r->title,m->info.title) && bv_date(m->info.added)) {
                    strcpy(out,m->info.added);
                    continue;
                }
            } else if (strcmp(out,"-")) continue;
            if (!base) continue;
            if (!read && !br_rd(base,cache,sizeof cache)) return;
            read=1;
            const uint32_t h=r->ep_hash ? r->ep_hash : bv_hash(r->title);
            for (int j=0;j<512;j++) {
                const bv_entry *e=cache+j;
                if (e->cid!=r->id || e->hash!=h || e->field!=field || e->state!=2 ||
                    !e->made || !e->jstr || !memchr(e->text,0,sizeof e->text)) continue;
                /* Recheck the entry after the bulk read. LRU time may change. */
                bv_entry again;
                if (br_rd(base+j*sizeof *e,&again,sizeof again) && !memcmp(e,&again,16) &&
                    e->jstr==again.jstr && !memcmp(e->text,again.text,sizeof e->text)) {
                    if (m->field[i]!=LF_ADDED) bv_parse(m->field[i],m->col[i].name,e->text,out);
                    else if (bv_date(e->text)) strcpy(out,e->text);
                }
                break;
            }
        }
    }
}
/* Native second column, or INFO's record (media and id checked by
 * chosen). Neither export.pdb nor the played flag tells today's value.
 * Use n/5 even in a narrow column where five stars would be cut short. */
static inline void bv_live(const br_model *m, const br_row *r, int field, char *out)
{
    strcpy(out, "-");
    if (field == BF_RATING && m->info.on && m->info.have && r->id && r->id == m->info.id &&
        r->title[0] && !strcmp(r->title, m->info.title) && m->info.stars >= 0 && m->info.stars <= 5) {
        snprintf(out, LF_TEXT, "%d/5", m->info.stars);
        return;
    }
    for (int i = 0; i < m->ncol; i++) if (m->col[i].id == BC_SUB) {
        const char *s = r->sub;
        bv_parse(field, m->col[i].name, s, out);
        return;
    }
}
/* 1: every row that is here has its values. s: the library of m's stick, NULL none. why: at least 96 bytes */
static inline int bv_fill(br_model *m, const pdb_store *s, char *why)
{
    memset(m->val, 0, sizeof m->val), memset(m->vdot, 0, sizeof m->vdot);
    if (!bv_wanted(m)) return 1;
    for (int k = 0; k < m->l[0].n; k++) {
        const br_row *r = &m->l[0].row[k];
        if (!r->held) continue;
        for (int i = 0; i < m->ncol; i++) {
            const br_col *c = &m->col[i];
            const int at = br_fslot(c->id);
            if (at >= 0 && (m->field[i] == BF_RATING || m->field[i] == BF_COUNT)) {
                bv_live(m, r, m->field[i], m->val[k][at]);
                continue;
            }
            if (m->field[i] && (at < 0 || !pdb_value(s, r->id, r->title, m->field[i], m->val[k][at], &m->vdot[k][at]))) return snprintf(why, 96, "column %d: no value for track %u", c->id, r->id), 0;
        }
    }
    return 1;
}
#endif
