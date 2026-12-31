/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef PILOT_GUARD_H
#define PILOT_GUARD_H
#include <stdatomic.h>
#include <string.h>
#include "../ns_image.h"
static inline int pilot_other(const char *path)
{
    const char *p = strrchr(path, '/');
    p = p ? p + 1 : path;
    return !strcmp(p, "phrase-pilot.so") || !strcmp(p, "phrase-jump.so");
}
/* row_lookup exposes stock settings only. Read the same atomic switch as
 * enabled_now in the resident mod. Neither a saved preference nor the
 * labels heartbeat says who handles the next press. The old releases
 * predate the label file. Their two label arrays are UI-thread only. */
typedef struct {
    int loaded, ipc;
    const atomic_int *settings;
    const void *labels;
    const int *has;
} pilot_peer;
static inline int pilot_owns(const pilot_peer *p)
{
    return p->loaded && (!p->settings || atomic_load(p->settings)!=0);
}
#ifdef NS_HOST_PAGE
#include <dlfcn.h>
/* The host fixture exports its addresses instead of an ELF ID. */
static inline void pilot_fixture(const char *name, pilot_peer *p)
{
    void *lib=dlopen(name,RTLD_NOLOAD|RTLD_LOCAL|RTLD_LAZY);
    if (!lib) return;
    void (*get)(pilot_peer *)=(void (*)(pilot_peer *))dlsym(lib,"reference_peer");
    if (get) get(p);
    dlclose(lib);
}
#endif
#if defined(__linux__)
static int other_mod(struct dl_phdr_info *lib, size_t n, void *arg)
{
    (void)n;
    if (!lib->dlpi_name || !pilot_other(lib->dlpi_name)) return 0;
    pilot_peer *peer=arg;
    int another=peer->loaded;
    *peer=(pilot_peer){.loaded=1,.ipc=1};
#ifdef NS_HOST_PAGE
    if (!another) pilot_fixture(lib->dlpi_name,peer);
    return 1;
#else
    char id[41];
    if (another || !ns_build(lib,id)) return 1; /* ambiguous: leave both filters alone */
    /* g_set, s_lb, s_lb_has from the shipped 1.1/1.2 ELFs, stick builds
     * and label-sharing build. The last array immediately follows s_lb. */
    static const struct { const char *id; uint32_t set, lb; int ipc; } known[] = {
        { "1203eba8340d5a6ec3bc0246e211dc367b2e0e18", 0x48800, 0x4a4e8, 0 },
        { "8554443a63f00594c70b1821a1f884028fdc1d94", 0x49800, 0x4b4e8, 0 },
        { "1d080b8141606b97e50930c5df575dcf453eb0af", 0x49800, 0x4b510, 0 },
        { "87ccf03bd740ce6e64faabbfcc6d9362cf003086", 0x4a800, 0x4c510, 0 },
        { "28e81fd7c26eb7b341b9afd7c87ebae04ce5c4e2", 0x4e948, 0x50798, 0 },
        { "431d019d5be8a951fe79e10ca876677584f2ceff", 0x4f948, 0x51798, 0 },
        { "308be4bf680657f1c9659093c1689626a57bb2f6", 0x5bf18, 0x5dfa8, 0 },
        { "eaf0fdc66f546d2d8608bb59e6aefa88f3e5f082", 0x65f88, 0x68058, 0 },
        { "3fbd7688d10ac2682b5b8cdc4816c93a6bfae794", 0x67f98, 0x6a148, 0 },
        { "1dd7cfb3b0c4ffcc4c33b148e771e801999b1a02", 0x709d0, 0x72fa8, 0 },
        { "523f99ee5f256f45705d5e66c2da7471198f20de", 0x74890, 0x77008, 0 },
        { "2a60be01e40fb965a200631f308a5fba6e6eff68", 0x79540, 0x7bc58, 0 },
        { "eddaad227f1e052fb2f768116f83839294e56398", 0x7a568, 0x7cc90, 0 },
        { "02356b3f3f43da76e64c5c9bead5900358b6c2f7", 0x7b580, 0x7dca8, 1 },
    };
    for (unsigned i=0;i<sizeof known/sizeof *known;i++) if (!strcmp(id,known[i].id)) {
        uintptr_t set=ns_segment(lib,known[i].set,20,PF_R|PF_W);
        uintptr_t labels=ns_segment(lib,known[i].lb,288+16,PF_R|PF_W);
        if (!set || !labels) return 1;
        peer->settings=(const atomic_int *)set;
        peer->labels=(const void *)labels;
        peer->has=(const int *)(labels+288);
        peer->ipc=known[i].ipc;
        break;
    }
    return 0;
#endif
}
static inline pilot_peer pilot_find(void)
{
    pilot_peer p={0};
    dl_iterate_phdr(other_mod,&p);
    return p;
}
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
static inline pilot_peer pilot_find(void)
{
    pilot_peer p={0};
    for (uint32_t i=0;i<_dyld_image_count();i++) {
        const char *name=_dyld_get_image_name(i);
        if (!pilot_other(name)) continue;
        p.loaded=1;
#ifdef NS_HOST_PAGE
        pilot_fixture(name,&p);
#endif
        break;
    }
    return p;
}
#else
static inline pilot_peer pilot_find(void) { return (pilot_peer){.loaded=1,.ipc=1}; }
#endif
#endif
