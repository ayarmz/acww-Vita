// Host build: the ARM9's game card registers. The SDK reads the ROM itself (CARD_ReadRom): an 8-byte command at
// 0x040001a8, ROMCTRL (0x040001a4) bit 31 starts it, the data comes 4 bytes at a time from 0x04100010 (by the CPU
// or by DMA in card mode). Command 0xB7 reads 0x200 bytes at a ROM address; the others return 0xffffffff.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "plat.h"
#include "vita_perf.h"

#define ROMCTRL 0x040001a4u
static const char *sRomPath;  // (host_rom_path: pxi7.c's default save file)
static u32 sRomSize;
static u32 sAddr, sLeft, sIsData;

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

enum {
    ROM_CACHE_SHIFT = 14,
    ROM_CACHE_BLK = 1u << ROM_CACHE_SHIFT,  // 16 KB
    ROM_CACHE_SETS = 512,                   // 512 sets x 2 ways x 16 KB = 16 MB
    ROM_CACHE_WAYS = 2
};

static SceUID sRomFd = -1;
static u8 sRomHeader[0x200];
static u8 *sRomTab;
static u32 sRomTabAt, sRomTabEnd;
static u8 *sRomCache;
static u32 sRomCacheTag[ROM_CACHE_SETS][ROM_CACHE_WAYS];
static u8 sRomCacheLru[ROM_CACHE_SETS];     // 1-bit LRU victim way (0 or 1)
static volatile int sRomLock;

static SceUID sLangFd = -1;
static u32 sLangSize;
static u8 *sLangTab;
static u32 sLangTabAt, sLangTabEnd;
static u32 sLangTabInfo[4];
static volatile int sLangLock;
static int sLangMode;  // 0 = US only, 1 = Single PAL (ADMP), 2 = Dual (US + lang.nds)

static u8 sCardBuf[0x4000];
static u32 sCardBufOff, sCardBufLen;

static u32 rd_le32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static u32 sce_pread_all(SceUID fd, void *dst, u32 n, u32 off) {
    u8 *p = (u8 *)dst;
    u32 done = 0;
    while (done < n) {
        int r = sceIoPread(fd, p + done, (SceSize)(n - done), (SceOff)(off + done));
        if (r <= 0) break;
        done += (u32)r;
    }
    return done;
}

static void fd_read_locked(SceUID fd, volatile int *lock, u32 fsize, u32 addr, void *dst, u32 n) {
    u8 *out = (u8 *)dst;
    if (!n) return;
    if (fd < 0 || addr >= fsize) {
        memset(out, 0xff, n);
        return;
    }
    u32 avail = fsize - addr;
    u32 to_read = n < avail ? n : avail;
    while (__atomic_test_and_set(lock, __ATOMIC_ACQUIRE)) {}
#ifdef ACWW_VITA_PERF_LOG
    uint64_t _io_t0 = vita_perf_now_us();
#endif
    u32 got = sce_pread_all(fd, out, to_read, addr);
#ifdef ACWW_VITA_PERF_LOG
    vita_perf_add_io((uint32_t)(vita_perf_now_us() - _io_t0), got);
#endif
    __atomic_clear(lock, __ATOMIC_RELEASE);
    if (got < n) memset(out + got, 0xff, n - got);
}

static void rom_read_bytes(u32 addr, void *dst, u32 n) {
    u8 *out = (u8 *)dst;
    if (!n) return;
    if (addr < sizeof(sRomHeader) && n <= sizeof(sRomHeader) - addr) {
        memcpy(out, sRomHeader + addr, n);
        return;
    }
    if (sRomTab && addr >= sRomTabAt && addr <= sRomTabEnd && n <= sRomTabEnd - addr) {
        memcpy(out, sRomTab + (addr - sRomTabAt), n);
        return;
    }
    if (sRomFd < 0 || addr >= sRomSize) {
        memset(out, 0xff, n);
        return;
    }
    u32 avail = sRomSize - addr;
    u32 rem = n < avail ? n : avail;
    if (rem < n) memset(out + rem, 0xff, n - rem);

    while (__atomic_test_and_set(&sRomLock, __ATOMIC_ACQUIRE)) {}
    if (sRomCache) {
        u32 cur = addr;
        while (rem > 0) {
            u32 blk = cur >> ROM_CACHE_SHIFT;
            u32 set = blk & (ROM_CACHE_SETS - 1u);
            u32 off = cur & (ROM_CACHE_BLK - 1u);
            u32 chunk = ROM_CACHE_BLK - off;
            if (chunk > rem) chunk = rem;
            u32 way;
            u8 *slot_ptr;
            if (sRomCacheTag[set][0] == blk) {
                way = 0;
                sRomCacheLru[set] = 1;
                slot_ptr = sRomCache + (((size_t)set * ROM_CACHE_WAYS) << ROM_CACHE_SHIFT);
            } else if (sRomCacheTag[set][1] == blk) {
                way = 1;
                sRomCacheLru[set] = 0;
                slot_ptr = sRomCache + (((size_t)set * ROM_CACHE_WAYS + 1u) << ROM_CACHE_SHIFT);
            } else {
                way = sRomCacheLru[set];
                sRomCacheLru[set] = (u8)(way ^ 1u);
                slot_ptr = sRomCache + (((size_t)set * ROM_CACHE_WAYS + way) << ROM_CACHE_SHIFT);
                u32 blk_off = blk << ROM_CACHE_SHIFT;
                u32 blk_len = (blk_off < sRomSize) ? (sRomSize - blk_off) : 0;
                if (blk_len > ROM_CACHE_BLK) blk_len = ROM_CACHE_BLK;
#ifdef ACWW_VITA_PERF_LOG
                uint64_t _io_t0 = vita_perf_now_us();
#endif
                u32 got = blk_len ? sce_pread_all(sRomFd, slot_ptr, blk_len, blk_off) : 0;
#ifdef ACWW_VITA_PERF_LOG
                if (blk_len) vita_perf_add_io((uint32_t)(vita_perf_now_us() - _io_t0), got);
#endif
                if (got < ROM_CACHE_BLK) memset(slot_ptr + got, 0xff, ROM_CACHE_BLK - got);
                sRomCacheTag[set][way] = blk;
            }
            memcpy(out, slot_ptr + off, chunk);
            cur += chunk;
            out += chunk;
            rem -= chunk;
        }
    } else {
        u32 got = sce_pread_all(sRomFd, out, rem, addr);
        if (got < rem) memset(out + got, 0xff, rem - got);
    }
    __atomic_clear(&sRomLock, __ATOMIC_RELEASE);
}

static void try_init_dual_lang(void) {
    static const char *const kLangPath = "ux0:data/acww/lang.nds";
    SceUID fd = sceIoOpen(kLangPath, SCE_O_RDONLY, 0);
    if (fd < 0) return;
    SceIoStat st;
    if (sceIoGetstat(kLangPath, &st) < 0 || st.st_size < 0x170 || st.st_size > 0xffffffffLL) {
        sceIoClose(fd);
        return;
    }

    u8 h[0x50];
    if (sce_pread_all(fd, h, sizeof(h), 0) != sizeof(h) || memcmp(h + 0x0c, "ADMP", 4) != 0) {
        sceIoClose(fd);
        return;
    }
    u32 fnt = rd_le32(h + 0x40), fnt_size = rd_le32(h + 0x44);
    u32 fat = rd_le32(h + 0x48), fat_size = rd_le32(h + 0x4c);
    u32 u32_sz = (u32)st.st_size;
    if (fnt > u32_sz || fnt_size > u32_sz - fnt || fat > u32_sz || fat_size > u32_sz - fat) {
        sceIoClose(fd);
        return;
    }
    u32 at = fnt < fat ? fnt : fat;
    u32 end = (fnt + fnt_size > fat + fat_size) ? (fnt + fnt_size) : (fat + fat_size);
    if (end <= at || end - at > (4u << 20)) {
        sceIoClose(fd);
        return;
    }
    u8 *tab = malloc(end - at);
    if (!tab) {
        sceIoClose(fd);
        return;
    }
    if (sce_pread_all(fd, tab, end - at, at) != end - at) {
        free(tab);
        sceIoClose(fd);
        return;
    }
    sLangFd = fd;
    sLangSize = u32_sz;
    sLangTab = tab;
    sLangTabAt = at;
    sLangTabEnd = end;
    sLangTabInfo[0] = fat;
    sLangTabInfo[1] = fat_size;
    sLangTabInfo[2] = fnt;
    sLangTabInfo[3] = fnt_size;
    sLangMode = 2;
}

extern void vita_show_missing_rom_dialog(const char *msg);

void card_init(const char *path) {
    sRomPath = path;
    sRomFd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (sRomFd < 0) {
        vita_show_missing_rom_dialog(
            "Could not open ROM file!\n\n"
            "Please place a valid ROM at:\n"
            "ux0:data/acww/acww.nds\n\n"
            "Supported: USA Rev 1 (ADME) or EUR/PAL (ADMP).");
        host_fatal("cannot open ROM file");
    }
    SceIoStat st;
    if (sceIoGetstat(path, &st) < 0) {
        vita_show_missing_rom_dialog(
            "Could not read ROM file info!\n\n"
            "Please check:\n"
            "ux0:data/acww/acww.nds");
        host_fatal("cannot stat ROM file");
    }
    if (st.st_size < 0x170) {
        vita_show_missing_rom_dialog(
            "ROM file is empty or too small!\n\n"
            "Please place a valid ROM at:\n"
            "ux0:data/acww/acww.nds\n\n"
            "Supported: USA Rev 1 (ADME) or EUR/PAL (ADMP).");
        host_fatal("the ROM file is empty or too small");
    }
    if (st.st_size > 0xffffffffLL) host_fatal("the ROM file is larger than 4 GB");
    sRomSize = (u32)st.st_size;

    if (sce_pread_all(sRomFd, sRomHeader, sizeof(sRomHeader), 0) != sizeof(sRomHeader)) {
        vita_show_missing_rom_dialog(
            "Could not read ROM header!\n\n"
            "Please check or re-copy:\n"
            "ux0:data/acww/acww.nds");
        host_fatal("cannot read ROM header");
    }

    u32 fnt = rd_le32(sRomHeader + 0x40), fnt_size = rd_le32(sRomHeader + 0x44);
    u32 fat = rd_le32(sRomHeader + 0x48), fat_size = rd_le32(sRomHeader + 0x4c);
    if (fnt <= sRomSize && fnt_size <= sRomSize - fnt && fat <= sRomSize && fat_size <= sRomSize - fat) {
        u32 at = fnt < fat ? fnt : fat;
        u32 end = (fnt + fnt_size > fat + fat_size) ? (fnt + fnt_size) : (fat + fat_size);
        if (end > at && end - at <= (4u << 20)) {
            sRomTab = malloc(end - at);
            if (sRomTab) {
                if (sce_pread_all(sRomFd, sRomTab, end - at, at) == end - at) {
                    sRomTabAt = at;
                    sRomTabEnd = end;
                } else {
                    free(sRomTab);
                    sRomTab = 0;
                }
            }
        }
    }

    sRomCache = malloc((size_t)ROM_CACHE_SETS * ROM_CACHE_WAYS * ROM_CACHE_BLK);
    memset(sRomCacheTag, 0xff, sizeof(sRomCacheTag));
    memset(sRomCacheLru, 0, sizeof(sRomCacheLru));

    if (memcmp(sRomHeader + 0x0c, "ADMP", 4) == 0) {
        sLangMode = 1;
    } else {
        sLangMode = 0;
        try_init_dual_lang();
    }
}

const u8 *host_rom(u32 *size) { *size = sRomSize; return sRomHeader; }
const char *host_rom_path(void) { return sRomPath; }

int host_lang_get_mode(void) { return sLangMode; }

int host_lang_get_dual_tables(u32 tab[4]) {
    if (sLangMode != 2) return 0;
    for (int i = 0; i < 4; i++) tab[i] = sLangTabInfo[i];
    return 1;
}

void host_lang_read(void *dst, u32 at, u32 n) {
    if (sLangTab && at >= sLangTabAt && at <= sLangTabEnd && n <= sLangTabEnd - at) {
        memcpy(dst, sLangTab + (at - sLangTabAt), n);
    } else {
        fd_read_locked(sLangFd, &sLangLock, sLangSize, at, dst, n);
    }
}

extern void host_boot_log(const char *msg);

static u16 fnt_find_subdir(const u8 *fnt, u32 fnt_size, u16 dir_idx, const char *name) {
    u32 n_dirs = ((u32)rd_le32(fnt + 4) >> 16) & 0xffffu;
    if (dir_idx >= n_dirs || (u32)(dir_idx * 8 + 8) > fnt_size) return 0xffff;
    u32 off = rd_le32(fnt + dir_idx * 8);
    if (off >= fnt_size) return 0xffff;
    size_t tlen = strlen(name);
    while (off < fnt_size) {
        u8 tag = fnt[off++];
        if (tag == 0) break;
        u32 len = tag & 0x7fu;
        if (off + len > fnt_size) break;
        if (tag & 0x80u) {
            if (off + len + 2 > fnt_size) break;
            if (len == tlen && memcmp(fnt + off, name, len) == 0) {
                return ((u16)fnt[off + len] | ((u16)fnt[off + len + 1] << 8)) & 0x0fffu;
            }
            off += len + 2;
        } else {
            off += len;
        }
    }
    return 0xffff;
}

static void fnt_log_dir(const u8 *fnt, u32 fnt_size, u16 dir_idx, const char *label, int dirs_only) {
    if (dir_idx == 0xffff) return;
    u32 n_dirs = ((u32)rd_le32(fnt + 4) >> 16) & 0xffffu;
    if (dir_idx >= n_dirs || (u32)(dir_idx * 8 + 8) > fnt_size) return;
    u32 off = rd_le32(fnt + dir_idx * 8);
    if (off >= fnt_size) return;
    char line[192];
    int pos = snprintf(line, sizeof(line), "[fnt] %s:", label);
    while (off < fnt_size) {
        u8 tag = fnt[off++];
        if (tag == 0) break;
        u32 len = tag & 0x7fu;
        int is_dir = (tag & 0x80u) != 0;
        if (off + len + (is_dir ? 2u : 0u) > fnt_size) break;
        if (!dirs_only || is_dir) {
            if (pos + (int)len + 4 >= (int)sizeof(line)) {
                host_boot_log(line);
                pos = snprintf(line, sizeof(line), "[fnt] %s(+):", label);
            }
            line[pos++] = ' ';
            memcpy(line + pos, fnt + off, len);
            pos += (int)len;
            if (is_dir) line[pos++] = '/';
            line[pos] = 0;
        }
        off += len + (is_dir ? 2u : 0u);
    }
    host_boot_log(line);
}

static const u8 *host_get_lang_fnt(u32 *out_size) {
    if (sLangMode == 1 && sRomTab) {
        u32 off = rd_le32(sRomHeader + 0x40);
        u32 sz = rd_le32(sRomHeader + 0x44);
        if (off >= sRomTabAt && off + sz <= sRomTabEnd && sz >= 8) {
            *out_size = sz;
            return sRomTab + (off - sRomTabAt);
        }
    } else if (sLangMode == 2 && sLangTab) {
        u32 off = sLangTabInfo[2];
        u32 sz = sLangTabInfo[3];
        if (off >= sLangTabAt && off + sz <= sLangTabEnd && sz >= 8) {
            *out_size = sz;
            return sLangTab + (off - sLangTabAt);
        }
    }
    *out_size = 0;
    return NULL;
}

int host_fnt_find_shop_file(const char *cat, const char *shop, const char *suffix, char *out_name, int out_cap) {
    if (!cat || !shop || !suffix || !out_name || out_cap <= 0) return 0;
    u32 fnt_size = 0;
    const u8 *fnt = host_get_lang_fnt(&fnt_size);
    if (!fnt) return 0;
    u16 dir_id = fnt_find_subdir(fnt, fnt_size, 0, "str");
    if (dir_id != 0xffff) dir_id = fnt_find_subdir(fnt, fnt_size, dir_id, "shop");
    if (dir_id != 0xffff) dir_id = fnt_find_subdir(fnt, fnt_size, dir_id, cat);
    if (dir_id != 0xffff) dir_id = fnt_find_subdir(fnt, fnt_size, dir_id, shop);
    if (dir_id == 0xffff) return 0;
    u32 n_dirs = ((u32)rd_le32(fnt + 4) >> 16) & 0xffffu;
    if (dir_id >= n_dirs || (u32)(dir_id * 8 + 8) > fnt_size) return 0;
    u32 off = rd_le32(fnt + dir_id * 8);
    size_t slen = strlen(suffix);
    while (off < fnt_size) {
        u8 tag = fnt[off++];
        if (tag == 0) break;
        u32 len = tag & 0x7fu;
        int is_dir = (tag & 0x80u) != 0;
        if (off + len + (is_dir ? 2u : 0u) > fnt_size) break;
        if (!is_dir && len >= slen && (int)len < out_cap) {
            if (memcmp(fnt + off + (len - slen), suffix, slen) == 0) {
                memcpy(out_name, fnt + off, len);
                out_name[len] = 0;
                return 1;
            }
        }
        off += len + (is_dir ? 2u : 0u);
    }
    return 0;
}

static int fnt_eq_ci(const u8 *a, const char *b, size_t len) {
    for (size_t i = 0; i < len; i++) {
        u8 ca = a[i];
        u8 cb = (u8)b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (u8)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (u8)(cb + 32);
        if (ca != cb) return 0;
    }
    return 1;
}

int host_fnt_exists(const char *path) {
    if (!path) return 0;
    while (*path == '/' || *path == '\\') path++;
    if (!*path) return 0;
    u32 fnt_size = 0;
    const u8 *fnt = host_get_lang_fnt(&fnt_size);
    if (!fnt) return 0;
    u32 n_dirs = ((u32)rd_le32(fnt + 4) >> 16) & 0xffffu;
    u16 dir_id = 0;
    const char *p = path;
    for (;;) {
        const char *sep = p;
        while (*sep && *sep != '/' && *sep != '\\') sep++;
        size_t clen = (size_t)(sep - p);
        if (dir_id >= n_dirs || (u32)(dir_id * 8 + 8) > fnt_size) return 0;
        u32 off = rd_le32(fnt + dir_id * 8);
        if (off >= fnt_size) return 0;
        if (*sep == '/' || *sep == '\\') {
            if (clen == 0) {
                p = sep + 1;
                continue;
            }
            u16 next_dir = 0xffff;
            while (off < fnt_size) {
                u8 tag = fnt[off++];
                if (tag == 0) break;
                u32 len = tag & 0x7fu;
                int is_dir = (tag & 0x80u) != 0;
                if (off + len + (is_dir ? 2u : 0u) > fnt_size) return 0;
                if (is_dir && len == clen && fnt_eq_ci(fnt + off, p, clen)) {
                    next_dir = ((u16)fnt[off + len] | ((u16)fnt[off + len + 1] << 8)) & 0x0fffu;
                    break;
                }
                off += len + (is_dir ? 2u : 0u);
            }
            if (next_dir == 0xffff) return 0;
            dir_id = next_dir;
            p = sep + 1;
        } else {
            if (clen == 0) return 0;
            while (off < fnt_size) {
                u8 tag = fnt[off++];
                if (tag == 0) break;
                u32 len = tag & 0x7fu;
                int is_dir = (tag & 0x80u) != 0;
                if (off + len + (is_dir ? 2u : 0u) > fnt_size) return 0;
                if (!is_dir && len == clen && fnt_eq_ci(fnt + off, p, clen)) {
                    return 1;
                }
                off += len + (is_dir ? 2u : 0u);
            }
            return 0;
        }
    }
}

void host_lang_dump_fnt(void) {
    (void)fnt_log_dir;
}

void host_card_dma(void);

void card_control_written(u32 ctrl) {
    if (!(ctrl >> 31)) return;
    const u8 *cmd = host_io(0x040001a8);
    u32 blk = ctrl >> 24 & 7;
    sLeft = blk == 0 ? 0 : blk == 7 ? 4 : 0x100u << blk;
    sIsData = cmd[0] == 0xb7;
    sAddr = (u32)cmd[1] << 24 | cmd[2] << 16 | cmd[3] << 8 | cmd[4];
    if (sLeft == 0) { *(u32 *)host_io(ROMCTRL) = ctrl & ~0x80800000u; return; }
    if (sIsData && sAddr >= 0x8000 && sLeft <= sizeof(sCardBuf)) {
        rom_read_bytes(sAddr, sCardBuf, sLeft);
        sCardBufOff = 0;
        sCardBufLen = sLeft;
    } else {
        sCardBufOff = 0;
        sCardBufLen = 0;
    }
    *(u32 *)host_io(ROMCTRL) = ctrl | 0x00800000;  // data ready
    host_card_dma();
}

// CARDi_ReadCard's fast path (HOST): a 512-byte page straight from the streamed ROM
void host_card_read(u32 addr, void *dst, u32 n) {
    rom_read_bytes(addr, dst, n);
}

u32 card_read_data(void) {
    u32 v = 0xffffffff;
    if (sLeft) {
        if (sIsData) {
            if (sCardBufOff + 4 <= sCardBufLen) {
                const u8 *b = sCardBuf + sCardBufOff;
                v = (u32)b[0] | ((u32)b[1] << 8) | ((u32)b[2] << 16) | ((u32)b[3] << 24);
                sCardBufOff += 4;
            } else {
                u8 b[4];
                for (int i = 0; i < 4; i++) {
                    u32 a = sAddr + (u32)i;
                    if (a < 0x8000) a = 0x8000 + (a & 0x1ff);  // secure area reads mirror (unused by the SDK)
                    rom_read_bytes(a, &b[i], 1);
                }
                v = (u32)b[0] | ((u32)b[1] << 8) | ((u32)b[2] << 16) | ((u32)b[3] << 24);
            }
        }
        sAddr += 4;
        sLeft -= 4;
        if (sLeft == 0) {
            u32 c = *(u32 *)host_io(ROMCTRL) & ~0x80800000u;
            *(u32 *)host_io(ROMCTRL) = c;
            if (*(u16 *)host_io(0x040001a0) & 0x4000) host_irq_raise(1u << 19);  // transfer complete
        }
    }
    return v;
}
#else
static const u8 *sRom;

// the whole image in memory (read once; the DS's cards hold at most 512 MB, ACWW's is 16 MB)
void card_init(const char *path) {
    sRomPath = path;
    size_t n;
    sRom = host_plat_read_file(path, &n);
    if (!sRom) { perror(path); exit(1); }
    if (n < 0x170) host_fatal("the ROM file is empty or too small");
    if (n > 0xffffffffu) host_fatal("the ROM file is larger than 4 GB");
    sRomSize = (u32)n;
}

const u8 *host_rom(u32 *size) { *size = sRomSize; return sRom; }
const char *host_rom_path(void) { return sRomPath; }

void host_card_dma(void);

void card_control_written(u32 ctrl) {
    if (!(ctrl >> 31)) return;
    const u8 *cmd = host_io(0x040001a8);
    u32 blk = ctrl >> 24 & 7;
    sLeft = blk == 0 ? 0 : blk == 7 ? 4 : 0x100u << blk;
    sIsData = cmd[0] == 0xb7;
    sAddr = (u32)cmd[1] << 24 | cmd[2] << 16 | cmd[3] << 8 | cmd[4];
    if (sLeft == 0) { *(u32 *)host_io(ROMCTRL) = ctrl & ~0x80800000u; return; }
    *(u32 *)host_io(ROMCTRL) = ctrl | 0x00800000;  // data ready
    host_card_dma();
}

// CARDi_ReadCard's fast path (HOST): a 512-byte page straight from the image
void host_card_read(u32 addr, void *dst, u32 n) {
    for (u32 i = 0; i < n; i++) ((u8 *)dst)[i] = addr + i < sRomSize ? sRom[addr + i] : 0xff;
}

u32 card_read_data(void) {
    u32 v = 0xffffffff;
    if (sLeft) {
        if (sIsData) {
            v = 0;
            for (int i = 0; i < 4; i++) {
                u32 a = sAddr + i;
                if (a < 0x8000) a = 0x8000 + (a & 0x1ff);  // secure area reads mirror (unused by the SDK)
                v |= (a < sRomSize ? sRom[a] : 0xff) << (i * 8);
            }
        }
        sAddr += 4;
        sLeft -= 4;
        if (sLeft == 0) {
            u32 c = *(u32 *)host_io(ROMCTRL) & ~0x80800000u;
            *(u32 *)host_io(ROMCTRL) = c;
            if (*(u16 *)host_io(0x040001a0) & 0x4000) host_irq_raise(1u << 19);  // transfer complete
        }
    }
    return v;
}
#endif
