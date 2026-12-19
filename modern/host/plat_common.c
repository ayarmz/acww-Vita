// Host build runtime: the platform services that plain C covers on every system (plat.h).

#include <stdio.h>
#include <stdlib.h>
#ifdef __vita__
#include <psp2/io/fcntl.h>
#endif

#include "plat.h"

// (stdio, not a mapping: the ROM is read once at start-up, 16 MB)
void *host_plat_read_file(const char *path, size_t *size) {
#ifdef __vita__
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return 0;
    SceOff len = sceIoLseek(fd, 0, SCE_SEEK_END);
    if (len < 0 || sceIoLseek(fd, 0, SCE_SEEK_SET) < 0) { sceIoClose(fd); return 0; }
    size_t alloc_sz = len ? (size_t)len : 1;
    unsigned char *buf = malloc(alloc_sz);
    if (!buf) { sceIoClose(fd); return 0; }
    size_t off = 0;
    while (off < (size_t)len) {
        size_t chunk = (size_t)len - off;
        if (chunk > 65536) chunk = 65536;
        int got = sceIoRead(fd, buf + off, (SceSize)chunk);
        if (got <= 0) break;
        off += (size_t)got;
    }
    sceIoClose(fd);
    *size = off;
    return buf;
#else
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char *buf = 0;
    size_t len = 0, cap = 0;
    for (;;) {
        if (len == cap) {
            size_t ncap = cap ? cap * 2 : 1 << 20;
            unsigned char *nb = realloc(buf, ncap);
            if (!nb) { free(buf); fclose(f); return 0; }
            buf = nb;
            cap = ncap;
        }
        size_t got = fread(buf + len, 1, cap - len, f);
        len += got;
        if (got == 0) break;
    }
    int err = ferror(f);
    fclose(f);
    if (err) { free(buf); return 0; }
    *size = len;
    return buf;
#endif
}
