// mwcc-flags: -nothumb -O4,p
// RC_020f0dec: autoload_2 0x020f0dec-0x020f0fb4 (8 functions) + bss 0x021f5b80-0x021f5bf8 (autoload_3) + main .init
// 0x020c6080-0x020c6094 / .ctor 0x020d1f50-0x020d1f54 (its __sinit). mwcc 1.2/base, C++, ARM, -O4,p.
// REAL-CLASS shape: the sound/BGM manager SndMgr and its one object gSndMgr, a
// file-scope object with an out-of-line constructor, which mwcc builds in the file's __sinit (main .init 0x020c6080: a tail call of
// the C1 constructor 0x020f0f70; the C2 is unreferenced and dead-stripped). Every member keeps its symbols.txt name (aliases.txt).
// Extent: the text and the 0x78-byte object are certain; the 4-byte bss words before it (0x021f5b48-0x021f5b7c, used only by
// SndMgr_PlayTalkVoice and G006 0x020ef150-0x020f0dec) are equal-or-smaller objects, so they may belong to this file too (then G006, and
// perhaps SndMgr_PlayTalkVoice, are this file's first part); nothing in the data decides it, so the unit takes only what is proven.
#include "types.h"
#include "snd/SndMgr.h"
#include "proto/autoload_2/unk_020ed8cc.h"
#include "proto/autoload_2/unk_020ef150.h"
#include "proto/autoload_2/unk_020f0dec.h"
#include "proto/autoload_2/unk_0210b1b0.h"
#include "proto/itcm/unk_01ffa4a0.h"
#include "proto/main/unk_0206d49c.h"


// the sound manager (C linkage name as in symbols.txt; other files use gSndBgmHandle / bc0 / be0 = members at +0x3c / +0x40 / +0x60,
// recorded as linker-script names by renames.txt)
SndMgr gSndMgr;

extern "C" {
void *NNS_SndHeapCreate(void *a, u32 b);
u32 CARD_GetThreadPriority(void);
void NNS_SndCaptureCreateThread(u32 a);
void NNS_SndSetMasterVolume(u32 a);
void NNS_SndArcStrmInit(u32 a, void *b);
void NNS_SndStrmHandleInit(void *p);
void NNS_SndCaptureChangeOutputEffect(u32 a);
}

SndMgr::SndMgr() {
    randState = OS_GetTick();
    randMul = 0x5d588b65;
    randAdd = 0x00269ec3;
    seDisabled = 0;
    menuDuck = 0;
    keepHeap = 0;
}

#ifdef __vita__
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "nnsys/snd_arc.h"
extern "C" {
void *malloc(size_t n);
void free(void *p);
void host_boot_log(const char *msg);
int Port_LangEur(void);
int vita_config_get_boot_ds_lang(void);
void *NNS_SndArcGetCurrent(void);
void *NNS_SndArcGetSeqArcInfo(s32 idx);
void *NNS_SndArcGetBankInfo(s32 idx);
void *NNS_SndArcGetWaveArcInfo(s32 idx);
void *NNS_SndArcGetSeqInfo(s32 idx);
void *NNS_SndArcGetGroupInfo(s32 idx);
void *NNS_SndArcGetFileAddress(u32 idx);
u32 NNS_SndArcGetFileSize(u32 idx);
s32 NNS_SndArcReadFile(u32 idx, void *buf, u32 len, u32 offset);
BOOL NNS_SndArcLoadSeqArc(u32 id, void *heap);
BOOL NNS_SndArcLoadBank(u32 id, void *heap);
BOOL FS_SeekFile(FSFile *file, s32 pos, u32 origin);
s32 FS_ReadFile(FSFile *file, void *dst, s32 len);
u8 gVitaVoiceReady = 0;
u16 gVitaVoiceArc[3] = {4, 5, 6};
u16 gVitaVoiceBase[3] = {0, 0, 0};
u16 gVitaVoiceBank[3] = {133, 134, 135};
u16 gVitaVoiceLen[3] = {59, 59, 69};
u16 gVitaHouseWaveArc = 9;
u16 gVitaKeySeArc = 3;
u16 gVitaKeySeBase = 0;
u16 gVitaKeySeModeOff = 36;
u16 gVitaBankOutdoor = 143;
u16 gVitaBankHouse = 144;
u16 gVitaBankEvent = 178;
u16 gVitaExtraOutdoorBanks[4] = {0xffff, 0xffff, 0xffff, 0xffff};
u16 gVitaExtraHouseBanks[4] = {0xffff, 0xffff, 0xffff, 0xffff};
}

static u32 vita_read_ssar_count(s32 arcId) {
    const u32 *rec = (const u32 *)NNS_SndArcGetSeqArcInfo(arcId);
    if (!rec) return 0;
    u32 fsz = NNS_SndArcGetFileSize(rec[0]);
    if (fsz < 0x20u) return 0;
    u8 hdr[0x20];
    if (NNS_SndArcReadFile(rec[0], hdr, sizeof(hdr), 0) < (s32)sizeof(hdr)) return 0;
    return *(const u32 *)(hdr + 0x1cu);
}

static int vita_read_ssar_entry(s32 arcId, u32 idx, s32 *outBank, s32 *outPlayer) {
    *outBank = -1;
    *outPlayer = -1;
    const u32 *rec = (const u32 *)NNS_SndArcGetSeqArcInfo(arcId);
    if (!rec) return 0;
    u32 fsz = NNS_SndArcGetFileSize(rec[0]);
    u32 off = 0x20u + idx * 12u;
    if (off + 12u > fsz) return 0;
    u8 e[12];
    if (NNS_SndArcReadFile(rec[0], e, sizeof(e), off) < (s32)sizeof(e)) return 0;
    if (*(const u32 *)e == 0xffffffffu) return 0;
    *outBank = (s32)(*(const u16 *)(e + 4));
    *outPlayer = (s32)e[9];
    return 1;
}

static int vita_group_has_bank(u32 grpId, u32 bankId) {
    struct VitaGrpEnt { u8 type; u8 flags; u16 pad; u32 id; };
    struct VitaGrpRec { u32 count; struct VitaGrpEnt ent[1]; };
    const struct VitaGrpRec *g = (const struct VitaGrpRec *)NNS_SndArcGetGroupInfo((s32)grpId);
    if (!g) return 0;
    for (u32 i = 0; i < g->count; i++) {
        if (g->ent[i].type == 1 && g->ent[i].id == bankId) return 1;
    }
    return 0;
}

static u8 *vita_load_symb_tmp(u32 *outSize) {
    *outSize = 0;
    NNSSndArc *arc = (NNSSndArc *)NNS_SndArcGetCurrent();
    if (!arc || !arc->fromFile || !arc->symbOff || arc->symbSize <= 0x20u || arc->symbSize > 0x100000u) {
        return 0;
    }
    u8 *buf = (u8 *)malloc(arc->symbSize);
    if (!buf) return 0;
    if (!FS_SeekFile(&arc->file, (s32)arc->symbOff, 0) ||
        FS_ReadFile(&arc->file, buf, (s32)arc->symbSize) != (s32)arc->symbSize) {
        free(buf);
        return 0;
    }
    *outSize = arc->symbSize;
    return buf;
}

static const char *vita_symb_cstr(const u8 *symb, u32 sz, u32 off) {
    if (!symb || off == 0 || off >= sz) return 0;
    u32 maxLen = sz - off;
    if (maxLen > 128u) maxLen = 128u;
    const char *s = (const char *)(symb + off);
    for (u32 i = 0; i < maxLen; i++) {
        if (s[i] == '\0') return s;
    }
    return 0;
}

static const char *vita_symb_seqarc_name(const u8 *symb, u32 sz, u32 id) {
    if (!symb || sz < 0x20u) return 0;
    u32 tblOff = *(const u32 *)(symb + 0x0cu);
    if (tblOff == 0 || tblOff + 4u > sz) return 0;
    u32 cnt = *(const u32 *)(symb + tblOff);
    if (id >= cnt || tblOff + 4u + (id + 1u) * 8u > sz) return 0;
    u32 nameOff = *(const u32 *)(symb + tblOff + 4u + id * 8u);
    return vita_symb_cstr(symb, sz, nameOff);
}

static const char *vita_symb_bank_name(const u8 *symb, u32 sz, u32 id) {
    if (!symb || sz < 0x20u) return 0;
    u32 tblOff = *(const u32 *)(symb + 0x10u);
    if (tblOff == 0 || tblOff + 4u > sz) return 0;
    u32 cnt = *(const u32 *)(symb + tblOff);
    if (id >= cnt || tblOff + 4u + (id + 1u) * 4u > sz) return 0;
    u32 nameOff = *(const u32 *)(symb + tblOff + 4u + id * 4u);
    return vita_symb_cstr(symb, sz, nameOff);
}

static char vita_upper(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

static int vita_contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] && vita_upper(hay[i + j]) == vita_upper(needle[j])) {
            j++;
        }
        if (!needle[j]) return 1;
    }
    return 0;
}

static int vita_ends_with_ci(const char *hay, const char *suffix) {
    if (!hay || !suffix || !suffix[0]) return 0;
    size_t hlen = strlen(hay);
    size_t slen = strlen(suffix);
    if (hlen < slen) return 0;
    const char *tail = hay + (hlen - slen);
    for (size_t i = 0; i < slen; i++) {
        if (vita_upper(tail[i]) != vita_upper(suffix[i])) return 0;
    }
    return 1;
}

static int vita_name_matches_lang(const char *name, int langIdx) {
    static const char *const kTags3[5][3] = {
        {"ENG", 0, 0},
        {"FRN", "FRE", "FRA"},
        {"GER", "DEU", 0},
        {"ITA", 0, 0},
        {"SPN", "SPA", "ESP"},
    };
    static const char *const kTags2[5][2] = {
        {"EN", 0},
        {"FR", 0},
        {"GE", "DE"},
        {"IT", 0},
        {"SP", "ES"},
    };
    if (!name || langIdx < 0 || langIdx >= 5) return 0;
    for (int i = 0; i < 3 && kTags3[langIdx][i]; i++) {
        if (vita_contains_ci(name, kTags3[langIdx][i])) return 1;
    }
    for (int i = 0; i < 2 && kTags2[langIdx][i]; i++) {
        char us[4] = {'_', kTags2[langIdx][i][0], kTags2[langIdx][i][1], '\0'};
        if (vita_contains_ci(name, us) || vita_ends_with_ci(name, kTags2[langIdx][i])) return 1;
    }
    return 0;
}

static void vita_add_extra_bank(u16 list[4], u16 primary, s32 bk) {
    if (bk < 0 || bk > 0xffff) return;
    u16 b = (u16)bk;
    if (b == primary) return;
    for (int i = 0; i < 4; i++) {
        if (list[i] == b) return;
        if (list[i] == 0xffffu) {
            list[i] = b;
            return;
        }
    }
}

static void vita_detect_eur_voices(const u8 *symb, u32 symbSz) {
    int dsLang = vita_config_get_boot_ds_lang();
    int langIdx = (dsLang >= 1 && dsLang <= 5) ? (dsLang - 1) : 0;

    char msg[224];
    snprintf(msg, sizeof(msg), "[snd] eur symbSize=%u lang=%d", (unsigned)symbSz, dsLang);
    host_boot_log(msg);

    u16 arcs[3] = {4, 5, 6};
    int matchedCount = 0;

    if (symb && symbSz > 0x20u) {
        char listBuf[224];
        int pos = snprintf(listBuf, sizeof(listBuf), "[snd] eur ssar4..18:");
        for (u32 a = 4; a <= 18; a++) {
            const char *nm = vita_symb_seqarc_name(symb, symbSz, a);
            if (nm && pos < (int)sizeof(listBuf) - 16) {
                pos += snprintf(listBuf + pos, sizeof(listBuf) - (size_t)pos, " %u:%s", (unsigned)a, nm);
            }
            if (nm && matchedCount < 3 && vita_name_matches_lang(nm, langIdx)) {
                arcs[matchedCount++] = (u16)a;
            }
        }
        host_boot_log(listBuf);
    }

    if (matchedCount < 3) {
        u16 cand[3] = {
            (u16)(4 + langIdx * 3 + 0),
            (u16)(4 + langIdx * 3 + 1),
            (u16)(4 + langIdx * 3 + 2),
        };
        if (vita_read_ssar_count(cand[0]) > 0 &&
            vita_read_ssar_count(cand[1]) > 0 &&
            vita_read_ssar_count(cand[2]) > 0) {
            arcs[0] = cand[0];
            arcs[1] = cand[1];
            arcs[2] = cand[2];
        } else {
            arcs[0] = 4;
            arcs[1] = 5;
            arcs[2] = 6;
        }
    }

    for (int k = 0; k < 3; k++) {
        u16 arc = arcs[k];
        u16 bank = (u16)(133 + k);
        u16 len = (k == 2) ? 69 : 59;
        u32 cnt = vita_read_ssar_count(arc);
        if (cnt > 0 && cnt <= 2048u) {
            len = (u16)cnt;
        }
        for (u32 i = 0; i < 16u; i++) {
            s32 bk = -1, pl = -1;
            if (vita_read_ssar_entry(arc, i, &bk, &pl) && bk >= 0) {
                bank = (u16)bk;
                break;
            }
        }
        const u32 *rec = (const u32 *)NNS_SndArcGetSeqArcInfo(arc);
        if (rec && !NNS_SndArcGetFileAddress(rec[0])) {
            NNS_SndArcLoadSeqArc(arc, Snd_GetHeap());
        }
        gVitaVoiceArc[k] = arc;
        gVitaVoiceBase[k] = 0;
        gVitaVoiceBank[k] = bank;
        gVitaVoiceLen[k] = len;
    }
    gVitaVoiceReady = 1;

    // Detect Keyboard KeySe (SSAR 3 or SYMB-matched KeySe arc)
    gVitaKeySeArc = 3;
    gVitaKeySeBase = 0;
    gVitaKeySeModeOff = 36;
    u32 cnt3 = vita_read_ssar_count(3);
    if (cnt3 >= 360u) {
        gVitaKeySeBase = (u16)(langIdx * 72);
        gVitaKeySeModeOff = 36;
    } else if (cnt3 >= 180u) {
        gVitaKeySeBase = (u16)(langIdx * 36);
        gVitaKeySeModeOff = 0;
    }
    if (symb && symbSz > 0x20u) {
        for (u32 a = 0; a < 32u; a++) {
            const char *nm = vita_symb_seqarc_name(symb, symbSz, a);
            if (nm && (vita_contains_ci(nm, "KEY") || vita_contains_ci(nm, "KBD")) &&
                vita_name_matches_lang(nm, langIdx)) {
                gVitaKeySeArc = (u16)a;
                gVitaKeySeBase = 0;
                gVitaKeySeModeOff = 36;
                const u32 *rec = (const u32 *)NNS_SndArcGetSeqArcInfo((s32)a);
                if (rec && !NNS_SndArcGetFileAddress(rec[0])) {
                    NNS_SndArcLoadSeqArc(a, Snd_GetHeap());
                }
                break;
            }
        }
    }

    snprintf(msg, sizeof(msg),
             "[snd] eur voice: lang=%d (a=%u,0+%u,b=%u) (a=%u,0+%u,b=%u) (a=%u,0+%u,b=%u) key=(a=%u,base=%u,cnt3=%u)",
             dsLang,
             (unsigned)gVitaVoiceArc[0], (unsigned)gVitaVoiceLen[0], (unsigned)gVitaVoiceBank[0],
             (unsigned)gVitaVoiceArc[1], (unsigned)gVitaVoiceLen[1], (unsigned)gVitaVoiceBank[1],
             (unsigned)gVitaVoiceArc[2], (unsigned)gVitaVoiceLen[2], (unsigned)gVitaVoiceBank[2],
             (unsigned)gVitaKeySeArc, (unsigned)gVitaKeySeBase, (unsigned)cnt3);
    host_boot_log(msg);
}

static int vita_read_ssar_banks(s32 arcId, s32 *outB0, s32 *outB1) {
    *outB0 = -1;
    *outB1 = -1;
    s32 pl = -1;
    int ok0 = vita_read_ssar_entry(arcId, 0, outB0, &pl);
    int ok1 = vita_read_ssar_entry(arcId, 1, outB1, &pl);
    return ok0 || ok1;
}

static void vita_probe_eur_sdat(const u8 *symb, u32 symbSz) {
    s32 b207_0 = -1, b207_1 = -1;
    s32 b209_0 = -1, b209_1 = -1;
    vita_read_ssar_banks(207, &b207_0, &b207_1);
    vita_read_ssar_banks(209, &b209_0, &b209_1);

    if (b207_1 >= 0) {
        const u8 *brec = (const u8 *)NNS_SndArcGetBankInfo(b207_1);
        if (brec) {
            u16 wa0 = *(const u16 *)(brec + 4);
            if (wa0 != 0xffffu) {
                const u32 *wrec = (const u32 *)NNS_SndArcGetWaveArcInfo((s32)wa0);
                if (wrec && ((wrec[0] >> 24) & 1u)) {
                    gVitaHouseWaveArc = wa0;
                }
            }
        }
    }

    // Discover Outdoor bank (US 143) from SSAR 2 tool/action entries
    for (int i = 0; i < 4; i++) {
        gVitaExtraOutdoorBanks[i] = 0xffffu;
        gVitaExtraHouseBanks[i] = 0xffffu;
    }
    int foundOut = 0;
    static const u32 kToolIdx[] = {6, 7, 9, 12, 16, 18, 26, 76, 106, 127};
    for (u32 i = 0; i < (u32)(sizeof(kToolIdx) / sizeof(kToolIdx[0])); i++) {
        s32 bk = -1, pl = -1;
        if (vita_read_ssar_entry(2, kToolIdx[i], &bk, &pl) && bk >= 0) {
            if (!vita_group_has_bank(0, (u32)bk) && !vita_group_has_bank(1, (u32)bk)) {
                if (!foundOut) {
                    gVitaBankOutdoor = (u16)bk;
                    foundOut = 1;
                } else {
                    vita_add_extra_bank(gVitaExtraOutdoorBanks, gVitaBankOutdoor, bk);
                }
            }
        }
    }
    u32 cnt2 = vita_read_ssar_count(2);
    if (cnt2 > 256u) cnt2 = 256u;
    for (u32 i = 0; i < cnt2; i++) {
        s32 bk = -1, pl = -1;
        if (vita_read_ssar_entry(2, i, &bk, &pl) && bk >= 0) {
            if (pl != 0 && pl != 11 && pl != 12 && pl != 13 &&
                !vita_group_has_bank(0, (u32)bk) && !vita_group_has_bank(1, (u32)bk)) {
                if (!foundOut) {
                    gVitaBankOutdoor = (u16)bk;
                    foundOut = 1;
                } else {
                    vita_add_extra_bank(gVitaExtraOutdoorBanks, gVitaBankOutdoor, bk);
                }
            }
        }
    }

    // Discover House bank (US 144) from SSAR 1 furniture pickup/rotate/grab entries
    int foundHouse = 0;
    static const u32 kHouseIdx[] = {221, 222, 225, 227, 228, 229, 235};
    for (u32 i = 0; i < (u32)(sizeof(kHouseIdx) / sizeof(kHouseIdx[0])); i++) {
        s32 bk = -1, pl = -1;
        if (vita_read_ssar_entry(1, kHouseIdx[i], &bk, &pl) && bk >= 0) {
            if (!vita_group_has_bank(0, (u32)bk) && !vita_group_has_bank(5, (u32)bk)) {
                if (!foundHouse) {
                    gVitaBankHouse = (u16)bk;
                    foundHouse = 1;
                } else {
                    vita_add_extra_bank(gVitaExtraHouseBanks, gVitaBankHouse, bk);
                }
            }
        }
    }
    u32 cnt1 = vita_read_ssar_count(1);
    if (cnt1 > 300u) cnt1 = 300u;
    for (u32 i = 0; i < cnt1; i++) {
        s32 bk = -1, pl = -1;
        if (vita_read_ssar_entry(1, i, &bk, &pl) && bk >= 0) {
            if (pl != 0 && pl != 4 && pl != 5 && pl != 6 && pl != 12 &&
                pl != 17 && pl != 18 && pl != 19 &&
                !vita_group_has_bank(0, (u32)bk) && !vita_group_has_bank(5, (u32)bk)) {
                if (!foundHouse) {
                    gVitaBankHouse = (u16)bk;
                    foundHouse = 1;
                } else {
                    vita_add_extra_bank(gVitaExtraHouseBanks, gVitaBankHouse, bk);
                }
            }
        }
    }

    // Event bank (US 178) shifted by same delta as Outdoor bank if shifted
    if (gVitaBankOutdoor != 143u) {
        s32 delta = (s32)gVitaBankOutdoor - 143;
        s32 cand = 178 + delta;
        if (cand >= 0 && NNS_SndArcGetBankInfo(cand) != 0) {
            gVitaBankEvent = (u16)cand;
        }
    }

    int bk143 = NNS_SndArcGetBankInfo(143) != 0 ? 1 : 0;
    int bk144 = NNS_SndArcGetBankInfo(144) != 0 ? 1 : 0;
    int bk178 = NNS_SndArcGetBankInfo(178) != 0 ? 1 : 0;
    int sq22 = NNS_SndArcGetSeqInfo(22) != 0 ? 1 : 0;
    int sq45 = NNS_SndArcGetSeqInfo(45) != 0 ? 1 : 0;
    int sq176 = NNS_SndArcGetSeqInfo(176) != 0 ? 1 : 0;
    int sq245 = NNS_SndArcGetSeqInfo(245) != 0 ? 1 : 0;

    char msg[224];
    snprintf(msg, sizeof(msg),
             "[snd] eur sdat: houseWA=%u ssar207=%d/%d ssar209=%d bk143/144/178=%d/%d/%d seq22/45/176/245=%d/%d/%d/%d",
             (unsigned)gVitaHouseWaveArc, (int)b207_0, (int)b207_1, (int)b209_1,
             bk143, bk144, bk178, sq22, sq45, sq176, sq245);
    host_boot_log(msg);

    const char *nOut = vita_symb_bank_name(symb, symbSz, gVitaBankOutdoor);
    const char *nHse = vita_symb_bank_name(symb, symbSz, gVitaBankHouse);
    const char *nEvt = vita_symb_bank_name(symb, symbSz, gVitaBankEvent);
    snprintf(msg, sizeof(msg),
             "[snd] eur banks: out=%u(%s,extra=%d,%d) house=%u(%s,extra=%d,%d) evt=%u(%s)",
             (unsigned)gVitaBankOutdoor, nOut ? nOut : "-",
             gVitaExtraOutdoorBanks[0] == 0xffffu ? -1 : (int)gVitaExtraOutdoorBanks[0],
             gVitaExtraOutdoorBanks[1] == 0xffffu ? -1 : (int)gVitaExtraOutdoorBanks[1],
             (unsigned)gVitaBankHouse, nHse ? nHse : "-",
             gVitaExtraHouseBanks[0] == 0xffffu ? -1 : (int)gVitaExtraHouseBanks[0],
             gVitaExtraHouseBanks[1] == 0xffffu ? -1 : (int)gVitaExtraHouseBanks[1],
             (unsigned)gVitaBankEvent, nEvt ? nEvt : "-");
    host_boot_log(msg);
}
#else
extern "C" void host_boot_log(const char *msg);
#endif

// heap: the sound heap's memory (size bytes); its first 0x339c bytes become the manager's own sub-heap, the rest the sound
// system's heap. arcPath: the sound archive's file name.
void SndMgr::init(void *heap, u32 size, const char *arcPath) {
    subHeap = NULL;
    if (subHeap != NULL) Fatal_Trap();
#ifdef __vita__
    const u32 subHeapSize = 0x10000;
#else
    const u32 subHeapSize = 0x339c;
#endif
    subHeap = NNS_SndHeapCreate(heap, subHeapSize);
    if (subHeap == NULL) Fatal_Trap();
    host_boot_log("[boot] SndMgr: Snd_InitSystem");
    Snd_InitSystem((u8 *)heap + subHeapSize, size - subHeapSize, arcPath, NULL);
    host_boot_log("[boot] SndMgr: CaptureThread");
    NNS_SndCaptureCreateThread(CARD_GetThreadPriority() - 1);
    outputMode = 1;
    host_boot_log("[boot] SndMgr: startOutputEffect");
    startOutputEffect();
    NNS_SndSetMasterVolume(127);
    NNS_SndArcStrmInit(10, Snd_GetHeap());
    NNS_SndStrmHandleInit(&strmHandle);
#ifdef __vita__
    if (Port_LangEur()) {
        u32 symbSz = 0;
        u8 *symb = vita_load_symb_tmp(&symbSz);
        vita_detect_eur_voices(symb, symbSz);
        vita_probe_eur_sdat(symb, symbSz);
        if (symb) free(symb);
        if (gVitaVoiceReady) {
            for (int k = 0; k < 3; k++) {
                if (!vita_group_has_bank(0, gVitaVoiceBank[k])) {
                    NNS_SndArcLoadBank(gVitaVoiceBank[k], Snd_GetHeap());
                }
            }
        }
    }
#endif
    host_boot_log("[boot] SndMgr: Snd_LoadGroup(0)");
    Snd_LoadGroup(0);
    host_boot_log("[boot] SndMgr: done");
    Snd_InitHandle(&voiceHandle);
    Snd_InitHandle(&seHandle);
    Snd_InitHandle(&bgmHandle);
    Snd_InitHandle(&auxSeHandle);
    beatSync = 0;
    trackMask = 0;
    strmTotalTime = 0;
    variantTimer = -1;
    crossTrackMask = 0;
    pan = 0;
    keySeMode = 0;
}

void SndMgr::update() {
    Snd_Main();
    SndMgr_UpdateVoice(this);
    SndMgr_UpdateTrackRamps(this);
    SndMgr_UpdateVolumeRamps(this);
}

void SndMgr::volumeOff() {
    NNS_SndSetMasterVolume(0);
}

void SndMgr::volumeOn() {
    NNS_SndSetMasterVolume(127);
}

void SndMgr::setOutputMode(u32 v) {
    outputMode = v;
    NNS_SndCaptureChangeOutputEffect(outputMode);
}

void SndMgr::startOutputEffect() {
    Snd_StartOutputEffect(outputMode);
}

void SndMgr::stopAll() {
    NNS_SndCaptureStopEffect();
}

// ---- labels inside this unit's variables (generated: tools/host_labels.py) ----
#include "host_labels.h"

HOST_LABEL_DEFINE(data_021f5be0, (char *)&gSndMgr.menuDuck);
HOST_LABEL_DEFINE(gSndBgmHandle, (char *)&gSndMgr.bgmHandle.p);
