/* SPDX-License-Identifier: GPL-3.0-only
 * Read-only compatibility with specific loaded AArch64 builds. No loader
 * handles or files. Accept only the exact GNU build ID and a complete
 * object in a readable data segment. Libraries live until EP147 exits. */
#ifndef NS_IMAGE_H
#define NS_IMAGE_H
#include <stdint.h>
#include <string.h>
#ifdef __linux__
#include <link.h>
static inline uintptr_t ns_segment(const struct dl_phdr_info *lib, uintptr_t off, size_t len, unsigned flags)
{
    for (unsigned i=0; i<lib->dlpi_phnum; i++) {
        const ElfW(Phdr) *p = lib->dlpi_phdr+i;
        if (p->p_type == PT_LOAD && (p->p_flags & flags) == flags && off >= p->p_vaddr &&
            len <= p->p_memsz && off-p->p_vaddr <= p->p_memsz-len)
            return lib->dlpi_addr+off;
    }
    return 0;
}
static inline int ns_build(const struct dl_phdr_info *lib, char id[41])
{
    static const char digits[] = "0123456789abcdef";
    for (unsigned i=0; i<lib->dlpi_phnum; i++) {
        const ElfW(Phdr) *p = lib->dlpi_phdr+i;
        if (p->p_type != PT_NOTE) continue;
        const unsigned char *a = (const unsigned char *)ns_segment(lib,p->p_vaddr,p->p_filesz,PF_R);
        for (size_t n=p->p_filesz; a && n>=16;) {
            ElfW(Nhdr) h;
            memcpy(&h,a,sizeof h);
            size_t len=12+(((size_t)h.n_namesz+3)&~3ull)+(((size_t)h.n_descsz+3)&~3ull);
            if (len>n) break;
            if (h.n_type==NT_GNU_BUILD_ID && h.n_namesz==4 && h.n_descsz==20 && !memcmp(a+12,"GNU",4)) {
                for (int j=0;j<20;j++) id[2*j]=digits[a[16+j]>>4], id[2*j+1]=digits[a[16+j]&15];
                id[40]=0;
                return 1;
            }
            n-=len;
            a+=len;
        }
    }
    return 0;
}
#endif
#endif
