#ifdef __vita__

#include "nitro/fs.h"
#include "proto/autoload_2/unk_02119020.h"
#include "proto/autoload_2/unk_02119434.h"
#include "vita_config.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

BOOL FS_RegisterArchiveName(FSArc *arc, const char *name, int len);
BOOL FS_LoadArchive(FSArc *arc, uptr base, u32 fat, u32 fat_size, u32 fnt, u32 fnt_size, FSIoFunc rd, FSIoFunc wr);
BOOL FSi_FindPath(FSFile *file, const char *path, FSFileID *id, FSDirPos *pos);

int host_lang_get_mode(void);
int host_lang_get_dual_tables(u32 tab[4]);
void host_lang_read(void *dst, u32 at, u32 n);
void host_lang_dump_fnt(void);
int host_fnt_find_shop_file(const char *cat, const char *shop, const char *suffix, char *out_name, int out_cap);
int host_fnt_exists(const char *path);
void host_boot_log(const char *msg);

#define PORT_LANG_CACHE_SIZE 2048
#define PORT_LANG_CACHE_MASK (PORT_LANG_CACHE_SIZE - 1)
typedef struct {
    uint64_t hash;
    char path[160];
    FSFileID id;
    uint8_t state; // 0=empty, 1=miss, 2=hit
} PortLangCacheEnt;
static PortLangCacheEnt sLangCache[PORT_LANG_CACHE_SIZE];

static uint64_t fnv1a64(const char *s, int *out_len) {
    uint64_t h = 14695981039346656037ULL;
    int len = 0;
    for (; s[len]; len++) {
        h ^= (uint8_t)s[len];
        h *= 1099511628211ULL;
    }
    if (out_len) *out_len = len;
    return h;
}

static int cache_lookup(const char *path, FSFileID *out_id) {
    int len = 0;
    uint64_t h = fnv1a64(path, &len);
    if (len >= (int)sizeof(sLangCache[0].path)) return -1;
    uint32_t base = (uint32_t)h & PORT_LANG_CACHE_MASK;
    for (uint32_t i = 0; i < 16; i++) {
        PortLangCacheEnt *e = &sLangCache[(base + i) & PORT_LANG_CACHE_MASK];
        if (e->state == 0) return -1;
        if (e->hash == h && strcmp(e->path, path) == 0) {
            if (e->state == 2) {
                *out_id = e->id;
                return 1;
            }
            return 0;
        }
    }
    return -1;
}

static void cache_store(const char *path, int hit, const FSFileID *id) {
    int len = 0;
    uint64_t h = fnv1a64(path, &len);
    if (len >= (int)sizeof(sLangCache[0].path)) return;
    uint32_t base = (uint32_t)h & PORT_LANG_CACHE_MASK;
    PortLangCacheEnt *dst = &sLangCache[base];
    for (uint32_t i = 0; i < 16; i++) {
        PortLangCacheEnt *e = &sLangCache[(base + i) & PORT_LANG_CACHE_MASK];
        if (e->state == 0 || (e->hash == h && strcmp(e->path, path) == 0)) {
            dst = e;
            break;
        }
    }
    dst->hash = h;
    memcpy(dst->path, path, (size_t)len + 1);
    if (hit && id) {
        dst->id = *id;
        dst->state = 2;
    } else {
        dst->state = 1;
    }
}

static FSArc sArc;
static int sEurActive = 0;
static int sSinglePal = 0;
static char sLang[4];   // e.g. "GER"
static char sLower[4];  // e.g. "ger"

static int ReadCallback(FSArc *arc, void *dst, u32 at, u32 n) {
    (void)arc;
    host_lang_read(dst, at, n);
    return 0;
}

static int WriteCallback(FSArc *arc, void *src, u32 at, u32 n) {
    (void)arc;
    (void)src;
    (void)at;
    (void)n;
    return 1;
}

void Port_LangInit(void) {
    memset(sLangCache, 0, sizeof(sLangCache));
    int mode = host_lang_get_mode();
    if (mode == 0) {
        sEurActive = 0;
        sSinglePal = 0;
        sLang[0] = 0;
        sLower[0] = 0;
        host_boot_log("[lang] US-only ROM (ADME), lang=ENG");
        return;
    }

    const char *lang = vita_config_get_pal_lang_code();
    for (int i = 0; i < 3; i++) {
        sLang[i] = lang[i];
        sLower[i] = (char)(lang[i] | 0x20);
    }
    sLang[3] = 0;
    sLower[3] = 0;

    if (mode == 1) {
        sEurActive = 1;
        sSinglePal = 1;
        char buf[96];
        snprintf(buf, sizeof(buf), "[lang] single PAL ROM (ADMP), lang=%s", sLang);
        host_boot_log(buf);
        host_lang_dump_fnt();
        return;
    }

    if (mode == 2) {
        u32 t[4];
        if (host_lang_get_dual_tables(t)) {
            FS_InitArchive(&sArc);
            if (FS_RegisterArchiveName(&sArc, "eur", 3) &&
                FS_LoadArchive(&sArc, 0, t[0], t[1], t[2], t[3], ReadCallback, WriteCallback)) {
                sEurActive = 1;
                sSinglePal = 0;
                char buf[96];
                snprintf(buf, sizeof(buf), "[lang] dual ROM (US + lang.nds), lang=%s", sLang);
                host_boot_log(buf);
                host_lang_dump_fnt();
                return;
            }
        }
    }

    sEurActive = 0;
    sSinglePal = 0;
    sLang[0] = 0;
    sLower[0] = 0;
}

int Port_LangEur(void) {
    return sEurActive;
}

int Port_LangIs24h(void) {
    return sEurActive && !(sLang[0] == 'E' && sLang[1] == 'N' && sLang[2] == 'G');
}

static BOOL FindInArc(FSFileID *id, const char *arcPrefix, const char *path, int keep, const char *ins, int len, int skip) {
    char rel[280];
    int rn = 0;
    for (int i = 0; i < keep; i++) {
        if (rn >= (int)sizeof(rel) - 1) return 0;
        rel[rn++] = path[i];
    }
    for (int i = 0; i < len; i++) {
        if (rn >= (int)sizeof(rel) - 1) return 0;
        rel[rn++] = ins[i];
    }
    for (const char *s = path + keep + skip; *s; s++) {
        if (rn >= (int)sizeof(rel) - 1) return 0;
        rel[rn++] = *s;
    }
    rel[rn] = 0;
    if (!host_fnt_exists(rel)) return 0;

    char p[300];
    int n = 0;
    for (int i = 0; arcPrefix[i]; i++) p[n++] = arcPrefix[i];
    for (int i = 0; i < rn; i++) {
        if (n >= (int)sizeof(p) - 1) return 0;
        p[n++] = rel[i];
    }
    p[n] = 0;
    FSFile f;
    FS_InitFile(&f);
    return FSi_FindPath(&f, p, id, 0);
}

static BOOL LangFileIDAbs(FSFileID *id, const char *path);

// Verified against the PAL ROM (ADMP) NitroFS + its overlays: the PAL game ships NO per-language menu assets.
// It loads the very same names as the US code (menu/title/bg_us, bank/f1_bg_us, clock/bg[b-e]_us, han/bg%dE, ...),
// so those must NOT be redirected. The only PAL-specific menu path is the bulletin board, where PAL ov112/ov113
// load "menu/chat2/b_bbs_eur.bsc" instead of the US "b_bbs_us.bsc" (menu/bbs/ and menu/chat2/).
static int MenuSuffixRedirect(FSFileID *id, const char *prefix, const char *path, int n, int slash) {
    (void)slash;
    if (strcmp(path, "/menu/chat2/b_bbs_us.bsc") == 0 || strcmp(path, "/menu/bbs/b_bbs_us.bsc") == 0) {
        static const char eurPath[] = "/menu/chat2/b_bbs_eur.bsc";
        return FindInArc(id, prefix, eurPath, 0, "", 0, 0) ? 1 : 0;
    }
    (void)n;
    return 0;
}

// Normalizes relative paths ("menu/x" -> "/menu/x", "./" and "//" collapsed) and localizes them.
BOOL Port_LangFileID(FSFileID *id, const char *path) {
    if (!sEurActive || !path) return 0;
    if (path[0] == '/' && path[1] != '/' && !(path[1] == '.' && path[2] == '/')) return LangFileIDAbs(id, path);

    int cached = cache_lookup(path, id);
    if (cached >= 0) return cached;

    // Skip a device prefix ("rom:"/"eur:") -> not ours.
    for (const char *q = path; *q && *q != '/'; q++) {
        if (*q == ':') return 0;
    }

    char norm[200];
    int n = 0;
    norm[n++] = '/';
    const char *s = path;
    while (*s) {
        while (*s == '/') s++;
        if (s[0] == '.' && s[1] == '/') {
            s += 2;
            continue;
        }
        if (!*s) break;
        if (n > 1) {
            if (n >= (int)sizeof(norm) - 1) return 0;
            norm[n++] = '/';
        }
        while (*s && *s != '/') {
            if (n >= (int)sizeof(norm) - 1) return 0;
            norm[n++] = *s++;
        }
    }
    norm[n] = 0;

    BOOL ok = LangFileIDAbs(id, norm);
    cache_store(path, ok, ok ? id : 0);
    return ok;
}

static BOOL LangFileIDAbs(FSFileID *id, const char *path) {
    int cached = cache_lookup(path, id);
    if (cached >= 0) return cached;

    if (sSinglePal && (strcmp(path, "/sound_dataENG.sdat") == 0 ||
                       strcmp(path, "sound_dataENG.sdat") == 0 ||
                       strcmp(path, "/sound_data.sdat") == 0 ||
                       strcmp(path, "sound_data.sdat") == 0)) {
        FSFile f;
        FS_InitFile(&f);
        if (FSi_FindPath(&f, "rom:/sound_dataEUR.sdat", id, 0)) {
            static int sLoggedSnd = 0;
            if (!sLoggedSnd) {
                sLoggedSnd = 1;
                host_boot_log("[lang] redirected soundbank -> /sound_dataEUR.sdat");
            }
            cache_store(path, 1, id);
            return 1;
        }
    }

    int n = 0, slash = 0;
    for (; path[n]; n++) {
        if (n >= 200) return 0;
        if (path[n] == '/') slash = n;
    }

    const char *prefix = sSinglePal ? "rom:" : "eur:";

    // 0b. menu assets with US suffixes (_us / E)
    if (MenuSuffixRedirect(id, prefix, path, n, slash)) {
        cache_store(path, 1, id);
        return 1;
    }

    // 0. Redirect PAL shop signs from /str/arc/{12,13,14,15,16}/<fname> to /str/shop/{a,n,l}/{t,0,1,2,3}/...
    if (strncmp(path, "/str/arc/", 9) == 0) {
        const char *num = path + 9;
        int bld = 0;
        const char *p = num;
        while (*p >= '0' && *p <= '9') {
            bld = bld * 10 + (*p - '0');
            p++;
        }
        const char *shop = 0;
        if (*p == '/' && p > num) {
            switch (bld) {
                case 12: shop = "t"; break;
                case 13: shop = "0"; break;
                case 14: shop = "1"; break;
                case 15: shop = "2"; break;
                case 16: shop = "3"; break;
            }
        }
        if (*p == '/' && p > num && bld == 30) {
            const char *fname = p + 1;
            int flen = (int)strlen(fname);
            const char *cat = 0;
            const char *ext = 0;
            if (flen == 10 && strcmp(fname, "str30w.arc") == 0) {
                cat = "a";
                ext = ".arc";
            } else if (flen == 15 && strcmp(fname, "str30w_lt.nsbtx") == 0) {
                cat = "l";
                ext = "_lt.nsbtx";
            } else if (flen == 12 && strcmp(fname, "str30w.nsbtx") == 0) {
                cat = "n";
                ext = ".nsbtx";
            }
            char langChar = 0;
            switch (sLang[0]) {
                case 'F': langChar = 'F'; break;
                case 'G': langChar = 'G'; break;
                case 'I': langChar = 'I'; break;
                case 'S': langChar = 'S'; break;
            }
            if (cat && ext && langChar) {
                char rel[128];
                snprintf(rel, sizeof(rel), "/str/count/%s/obj_cbs0%cw%s", cat, langChar, ext);
                if (FindInArc(id, prefix, rel, 0, "", 0, 0)) {
                    cache_store(path, 1, id);
                    return 1;
                }
            }
        }
        if (shop) {
            const char *fname = p + 1;
            int flen = (int)strlen(fname);
            const char *cat = 0;
            const char *ext = 0;
            if (flen > 4 && strcmp(fname + flen - 4, ".arc") == 0) {
                cat = "a";
                ext = fname + flen - 4;
            } else if (flen > 9 && strcmp(fname + flen - 9, "_lt.nsbtx") == 0) {
                cat = "l";
                ext = fname + flen - 9;
            } else if (flen > 6 && strcmp(fname + flen - 6, ".nsbtx") == 0) {
                cat = "n";
                ext = fname + flen - 6;
            }
            if (cat && ext) {
                char langChar = 'U';
                switch (sLang[0]) {
                    case 'E': langChar = 'U'; break;
                    case 'F': langChar = 'F'; break;
                    case 'G': langChar = 'G'; break;
                    case 'I': langChar = 'I'; break;
                    case 'S': langChar = 'S'; break;
                }
                int stemLen = (int)(ext - fname);
                char season = (stemLen > 0) ? fname[stemLen - 1] : 'w';
                const char *searchCat1 = cat;
                const char *searchCat2 = 0;
                if (strcmp(ext, "_lt.nsbtx") == 0) {
                    searchCat1 = "n";
                    searchCat2 = "l";
                }
                char suffix[32];
                char suffix2[32];
                snprintf(suffix, sizeof(suffix), "%c%c%s", langChar, season, ext);
                snprintf(suffix2, sizeof(suffix2), "%c%s", langChar, ext);
                char foundName[64];
                char fullPath[256];
                int hit = 0;
                const char *usedCat = searchCat1;
                if (host_fnt_find_shop_file(searchCat1, shop, suffix, foundName, sizeof(foundName))) {
                    hit = 1;
                } else if (searchCat2 && host_fnt_find_shop_file(searchCat2, shop, suffix, foundName, sizeof(foundName))) {
                    hit = 1;
                    usedCat = searchCat2;
                } else if (host_fnt_find_shop_file(searchCat1, shop, suffix2, foundName, sizeof(foundName))) {
                    hit = 1;
                    usedCat = searchCat1;
                } else if (searchCat2 && host_fnt_find_shop_file(searchCat2, shop, suffix2, foundName, sizeof(foundName))) {
                    hit = 1;
                    usedCat = searchCat2;
                }
                if (hit) {
                    snprintf(fullPath, sizeof(fullPath), "%s/str/shop/%s/%s/%s", prefix, usedCat, shop, foundName);
                    FSFile f;
                    FS_InitFile(&f);
                    hit = FSi_FindPath(&f, fullPath, id, 0);
                }
                static int s_shop_logs = 0;
                if (s_shop_logs < 2) {
                    s_shop_logs++;
                    char buf[200];
                    snprintf(buf, sizeof(buf), "[lang] shop: %s -> %s", path, hit ? fullPath : "MISS");
                    host_boot_log(buf);
                }
                if (hit) {
                    cache_store(path, 1, id);
                    return 1;
                }
            }
        }
    }

    // 1. "/ENG/" -> "/<LANG>/"
    for (int i = 0; i + 5 <= n; i++) {
        if (path[i] == '/' && path[i + 1] == 'E' && path[i + 2] == 'N' && path[i + 3] == 'G' && path[i + 4] == '/') {
            int ok = FindInArc(id, prefix, path, i + 1, sLang, 3, 3);
            cache_store(path, ok, ok ? id : 0);
            return ok;
        }
    }

    int matched = 0;
    const char *rule = "none";

    // 2. Insert "/<LANG>" at each directory boundary from right to left
    //    (covers "/dir/<LANG>/name" as well as "/str/arc/<LANG>/14/..." or "/str/<LANG>/arc/...")
    char dir[4] = {'/', sLang[0], sLang[1], sLang[2]};
    for (int k = slash; k > 0 && !matched; k--) {
        if (path[k] == '/' && FindInArc(id, prefix, path, k, dir, 4, 0)) {
            matched = 1;
            rule = "dir";
        }
    }

    // 3. "_<lower>" or "_<LANG>" before '_' or '.' in filename (fontC, a_mes_ttl, icon, etc.)
    char suffix[4] = {'_', sLower[0], sLower[1], sLower[2]};
    char usuffix[4] = {'_', sLang[0], sLang[1], sLang[2]};
    const char *alias = 0;
    if (strcmp(sLang, "FRN") == 0) alias = "_fra";
    else if (strcmp(sLang, "SPN") == 0) alias = "_esp";
    int dot = -1;
    for (int k = slash + 1; k < n && !matched; k++) {
        if (path[k] == '.' && dot < 0) dot = k;
        if (path[k] == '_' || path[k] == '.') {
            if (FindInArc(id, prefix, path, k, suffix, 4, 0)) {
                matched = 1;
                rule = "_lower";
            } else if (FindInArc(id, prefix, path, k, usuffix, 4, 0)) {
                matched = 1;
                rule = "_UPPER";
            } else if (alias && FindInArc(id, prefix, path, k, alias, 4, 0)) {
                matched = 1;
                rule = "_alias";
            }
        }
    }

    // 4. Insert "_<lower>" or "_<LANG>" right before the 1-char season suffix before '.' (e.g. str14_gera.nsbtx)
    if (!matched && dot > slash + 2) {
        if (FindInArc(id, prefix, path, dot - 1, suffix, 4, 0)) {
            matched = 1;
            rule = "_lower_pre";
        } else if (FindInArc(id, prefix, path, dot - 1, usuffix, 4, 0)) {
            matched = 1;
            rule = "_UPPER_pre";
        }
    }

    (void)rule;
    cache_store(path, matched, matched ? id : 0);
    return matched;
}

#endif
