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
#include <stdio.h>
extern "C" {
void host_boot_log(const char *msg);
int Port_LangEur(void);
void *NNS_SndArcGetSeqArcInfo(s32 idx);
void *NNS_SndArcGetBankInfo(s32 idx);
void *NNS_SndArcGetWaveArcInfo(s32 idx);
void *NNS_SndArcGetSeqInfo(s32 idx);
void *NNS_SndArcGetFileAddress(u32 idx);
u32 NNS_SndArcGetFileSize(u32 idx);
s32 NNS_SndArcReadFile(u32 idx, void *buf, u32 len, u32 offset);
BOOL NNS_SndArcLoadSeqArc(u32 id, void *heap);
u8 gVitaVoiceReady = 0;
u16 gVitaVoiceArc[3] = {4, 5, 6};
u16 gVitaVoiceBase[3] = {0, 0, 0};
u16 gVitaVoiceBank[3] = {133, 134, 135};
u16 gVitaVoiceLen[3] = {59, 59, 69};
u16 gVitaHouseWaveArc = 9;
}

static void vita_detect_eur_voices(void) {
    static const u16 kEurVoiceArc[3] = {4, 5, 6};
    static const u16 kEurVoiceBank[3] = {133, 134, 135};
    static const u16 kEurVoiceLen[3] = {59, 59, 69};

    for (int k = 0; k < 3; k++) {
        u16 arc = kEurVoiceArc[k];
        u16 bank = kEurVoiceBank[k];
        u16 len = kEurVoiceLen[k];
        const u32 *rec = (const u32 *)NNS_SndArcGetSeqArcInfo(arc);
        if (rec) {
            u32 fsz = NNS_SndArcGetFileSize(rec[0]);
            if (fsz >= 0x20u + 12u) {
                u8 buf[0x20 + 12];
                if (NNS_SndArcReadFile(rec[0], buf, sizeof(buf), 0) >= (s32)sizeof(buf)) {
                    u32 cnt = *(const u32 *)(buf + 0x1cu);
                    if (cnt > 0 && cnt <= 2048u) {
                        len = (u16)cnt;
                    }
                    const u8 *e0 = buf + 0x20u;
                    if (*(const u32 *)e0 != 0xffffffffu) {
                        bank = *(const u16 *)(e0 + 4);
                    }
                }
            }
            if (!NNS_SndArcGetFileAddress(rec[0])) {
                NNS_SndArcLoadSeqArc(arc, Snd_GetHeap());
            }
        }
        gVitaVoiceArc[k] = arc;
        gVitaVoiceBase[k] = 0;
        gVitaVoiceBank[k] = bank;
        gVitaVoiceLen[k] = len;
    }
    gVitaVoiceReady = 1;

    char msg[160];
    snprintf(msg, sizeof(msg),
             "[snd] eur voice: (a=4,0+%u,b=%u) (a=5,0+%u,b=%u) (a=6,0+%u,b=%u)",
             (unsigned)gVitaVoiceLen[0], (unsigned)gVitaVoiceBank[0],
             (unsigned)gVitaVoiceLen[1], (unsigned)gVitaVoiceBank[1],
             (unsigned)gVitaVoiceLen[2], (unsigned)gVitaVoiceBank[2]);
    host_boot_log(msg);
}

static int vita_read_ssar_banks(s32 arcId, s32 *outB0, s32 *outB1) {
    *outB0 = -1;
    *outB1 = -1;
    const u32 *rec = (const u32 *)NNS_SndArcGetSeqArcInfo(arcId);
    if (!rec) return 0;
    u32 fsz = NNS_SndArcGetFileSize(rec[0]);
    if (fsz < 0x20u + 24u) return 0;
    u8 buf[0x20 + 24];
    if (NNS_SndArcReadFile(rec[0], buf, sizeof(buf), 0) < (s32)sizeof(buf)) return 0;
    u32 cnt = *(const u32 *)(buf + 0x1c);
    if (cnt < 2u) return 0;
    const u8 *e0 = buf + 0x20;
    const u8 *e1 = buf + 0x20 + 12;
    if (*(const u32 *)e0 != 0xffffffffu) *outB0 = (s32)(*(const u16 *)(e0 + 4));
    if (*(const u32 *)e1 != 0xffffffffu) *outB1 = (s32)(*(const u16 *)(e1 + 4));
    return 1;
}

static void vita_probe_eur_sdat(void) {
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

    int bk143 = NNS_SndArcGetBankInfo(143) != 0 ? 1 : 0;
    int bk144 = NNS_SndArcGetBankInfo(144) != 0 ? 1 : 0;
    int bk178 = NNS_SndArcGetBankInfo(178) != 0 ? 1 : 0;
    int sq22 = NNS_SndArcGetSeqInfo(22) != 0 ? 1 : 0;
    int sq45 = NNS_SndArcGetSeqInfo(45) != 0 ? 1 : 0;
    int sq176 = NNS_SndArcGetSeqInfo(176) != 0 ? 1 : 0;
    int sq245 = NNS_SndArcGetSeqInfo(245) != 0 ? 1 : 0;

    char msg[192];
    snprintf(msg, sizeof(msg),
             "[snd] eur sdat: houseWA=%u ssar207=%d/%d ssar209=%d bk143/144/178=%d/%d/%d seq22/45/176/245=%d/%d/%d/%d",
             (unsigned)gVitaHouseWaveArc, (int)b207_0, (int)b207_1, (int)b209_1,
             bk143, bk144, bk178, sq22, sq45, sq176, sq245);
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
        vita_detect_eur_voices();
        vita_probe_eur_sdat();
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
