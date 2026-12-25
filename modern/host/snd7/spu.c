// Host build: the DS sound hardware in software. 16 channels (PCM8, PCM16, IMA-ADPCM on all; square waves on 8-13,
// noise on 14-15), each stepped by its own timer at 16.76 MHz; a mixer with per-channel volume, divider and pan,
// the master volume and the output selectors; two capture units that record the mixer into memory (the effects
// that play back through channels 1 and 3). The output is a stereo sample every 1024 bus cycles (32728 Hz).
//
// Channel samples are held between timer steps (no interpolation), as on the DS. Sample data is read from DS
// memory at mix time, so the game's buffers must stay valid while a channel plays them, as on the DS.

#include <string.h>

#include "snd7.h"

#define SAMPLE_CYCLES 1024u  // bus cycles per output sample
#define TIMER_STEP 512u      // the channel timers' ticks (16.76 MHz) per output sample

#ifdef __vita__
#define VITA_TMR_SHIFT   12
#define VITA_TMR_LIMIT   (0x10000u << VITA_TMR_SHIFT)
#define VITA_TIMER_STEP  1429930u  // round((16756991.0 / 48000.0) * 4096.0)
#define VITA_DECLICK_LEN 32
extern volatile int g_vita_audio_mono;
#endif

SpuChannelRegs spu_ch[16];
u16 spu_soundcnt;
u8 spu_capcnt[2];
uintptr_t spu_capdad[2];
u16 spu_caplen[2];

typedef struct {
    u32 timer;      // counts up from tmr to 0x10000: the next sample
    s32 pos;        // samples (nibbles for ADPCM, header included) since the start; negative: the start delay
    s32 cur;        // the sample being output
    s32 adpcm, adpcm_idx, loop_adpcm, loop_adpcm_idx;
    u16 lfsr;
#ifdef __vita__
    float hist[4];
    float c0, c1, c2, c3;
    float last_l, last_r;
    float declick_l, declick_r;
    int declick_rem;
#endif
} ChState;
static ChState sCh[16];

static struct {
    u32 timer;
    u32 pos;  // bytes written
} sCap[2];

#ifndef __vita__
static u64 sMixed;  // bus cycle the output has been generated up to
#endif

static const s8 kAdpcmIndex[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
static const u16 kAdpcmStep[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
#ifndef __vita__
static const u8 kVolShift[4] = {4, 3, 2, 0};  // the divider: /1, /2, /4, /16 of a sample shifted up by 4
#endif

// sample data: the channel's buffer, from SOUNDxSAD to the end of its loop ((SOUNDxPNT + SOUNDxLEN) words; the
// IMA-ADPCM header at least); anything else (no buffer, past the end) reads as silence
static inline int readable(const SpuChannelRegs *r, u32 off, u32 n) {
    u32 extent = (u32)r->pnt * 4 + r->len * 4;
    return r->sad && off + n <= (extent < 4 ? 4 : extent);
}
static inline s8 rd8(const SpuChannelRegs *r, u32 off) { return readable(r, off, 1) ? *(const s8 *)(r->sad + off) : 0; }
static inline s16 rd16(const SpuChannelRegs *r, u32 off) { return readable(r, off, 2) ? *(const s16 *)(r->sad + off) : 0; }

static inline u32 format_of(int ch) { return spu_ch[ch].cnt >> 29 & 3; }
static inline u32 repeat_of(int ch) { return spu_ch[ch].cnt >> 27 & 3; }
static inline void stop(int ch) { spu_ch[ch].cnt &= ~0x80000000u; }

#ifdef __vita__
static inline void vita_trigger_declick(ChState *s) {
    if (s->last_l != 0.0f || s->last_r != 0.0f) {
        s->declick_l = s->last_l;
        s->declick_r = s->last_r;
        s->declick_rem = VITA_DECLICK_LEN;
        s->last_l = 0.0f;
        s->last_r = 0.0f;
    }
}
#endif

void spu_cnt_written(int ch, u32 old) {
#ifdef __vita__
    ChState *s = &sCh[ch];
    if ((old & 0x80000000u) && !(spu_ch[ch].cnt & 0x80000000u)) {
        vita_trigger_declick(s);
    }
    if (!(old & 0x80000000u) && (spu_ch[ch].cnt & 0x80000000u)) {
        s->timer = (u32)spu_ch[ch].tmr << VITA_TMR_SHIFT;
        s->pos = format_of(ch) == 3 ? -1 : -3;
        s->cur = 0;
        s->lfsr = 0x7fff;
        s->hist[0] = s->hist[1] = s->hist[2] = s->hist[3] = 0.0f;
        s->c0 = s->c1 = s->c2 = s->c3 = 0.0f;
        s->last_l = 0.0f;
        s->last_r = 0.0f;
    }
#else
    if (!(old & 0x80000000u) && (spu_ch[ch].cnt & 0x80000000u)) {
        ChState *s = &sCh[ch];
        s->timer = spu_ch[ch].tmr;
        s->pos = format_of(ch) == 3 ? -1 : -3;
        s->cur = 0;
        s->lfsr = 0x7fff;
    }
#endif
}

void spu_capcnt_written(int idx, u8 old) {
    if (!(old & 0x80) && (spu_capcnt[idx] & 0x80)) {
        sCap[idx].timer = spu_ch[idx * 2 + 1].tmr;  // capture 0 runs on channel 1's timer, capture 1 on channel 3's
        sCap[idx].pos = 0;
    }
}

// the end of the data: loop or stop; returns 0 when the channel stopped
static int at_end(int ch) {
    if (repeat_of(ch) & 1) return 1;  // loop (the caller rewinds)
#ifdef __vita__
    vita_trigger_declick(&sCh[ch]);
#endif
    stop(ch);
    return 0;
}

static inline void next_sample(int ch) {
    SpuChannelRegs *r = &spu_ch[ch];
    ChState *s = &sCh[ch];
    u32 loop_bytes = (u32)r->pnt * 4, total_bytes = loop_bytes + r->len * 4;
    s->pos++;
    if (s->pos < 0) return;
    switch (format_of(ch)) {
    case 0:  // PCM8
        if ((u32)s->pos >= total_bytes) {
            if (!at_end(ch)) return;
            s->pos = (s32)loop_bytes;
        }
        s->cur = rd8(r, (u32)s->pos) << 8;
        break;
    case 1:  // PCM16
        if ((u32)s->pos * 2 >= total_bytes) {
            if (!at_end(ch)) return;
            s->pos = (s32)(loop_bytes / 2);
        }
        s->cur = rd16(r, (u32)s->pos * 2);
        break;
    case 2: {  // IMA-ADPCM: a 4-byte header (first value, step index), then 4-bit codes, low nibble first
        if (s->pos < 8) {
            if (s->pos == 0) {
                s->adpcm = rd16(r, 0);
                s->adpcm_idx = (u8)rd8(r, 2) & 0x7f;
                if (s->adpcm_idx > 88) s->adpcm_idx = 88;
                s->loop_adpcm = s->adpcm;
                s->loop_adpcm_idx = s->adpcm_idx;
            }
            return;
        }
        if ((u32)s->pos >= total_bytes * 2) {
            if (!at_end(ch)) return;
            s->pos = (s32)(loop_bytes * 2);
            s->adpcm = s->loop_adpcm;
            s->adpcm_idx = s->loop_adpcm_idx;
        } else if ((u32)s->pos == loop_bytes * 2) {
            s->loop_adpcm = s->adpcm;
            s->loop_adpcm_idx = s->adpcm_idx;
        }
        u32 code = (u8)rd8(r, (u32)s->pos >> 1);
        if (s->pos & 1) code >>= 4;
        u32 step = kAdpcmStep[s->adpcm_idx];
        s32 diff = (s32)(step >> 3);
        if (code & 1) diff += (s32)(step >> 2);
        if (code & 2) diff += (s32)(step >> 1);
        if (code & 4) diff += (s32)step;
        if (code & 8) {
            s->adpcm -= diff;
            if (s->adpcm < -0x7fff) s->adpcm = -0x7fff;
        } else {
            s->adpcm += diff;
            if (s->adpcm > 0x7fff) s->adpcm = 0x7fff;
        }
        s->adpcm_idx += kAdpcmIndex[code & 7];
        if (s->adpcm_idx < 0) s->adpcm_idx = 0;
        else if (s->adpcm_idx > 88) s->adpcm_idx = 88;
        s->cur = s->adpcm;
        break;
    }
    case 3:
        if (ch >= 8 && ch <= 13) {  // square wave: duty (n+1)/8 high, 7 = always low
            u32 duty = r->cnt >> 24 & 7;
            s->cur = duty != 7 && (u32)(7 - (s->pos & 7)) <= duty ? 0x7fff : -0x7fff;
        } else if (ch >= 14) {  // noise: a 15-bit LFSR
            if (s->lfsr & 1) {
                s->lfsr = (u16)(s->lfsr >> 1 ^ 0x6000);
                s->cur = -0x7fff;
            } else {
                s->lfsr >>= 1;
                s->cur = 0x7fff;
            }
        } else {
            s->cur = 0;
        }
        break;
    }
#ifdef __vita__
    if (format_of(ch) < 3) {
        s->hist[0] = s->hist[1];
        s->hist[1] = s->hist[2];
        s->hist[2] = s->hist[3];
        s->hist[3] = (float)s->cur;
        float y0 = s->hist[0], y1 = s->hist[1], y2 = s->hist[2], y3 = s->hist[3];
        s->c0 = y1;
        s->c1 = 0.5f * (y2 - y0);
        s->c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        s->c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    }
#endif
}

enum { BLOCK = 512 };

#ifdef __vita__
u32 g_vita_spu_clips = 0;
u32 g_vita_cap_clips = 0;

static float sDcXL = 0.0f, sDcYL = 0.0f;
static float sDcXR = 0.0f, sDcYR = 0.0f;
static float sLp1L = 0.0f, sLp2L = 0.0f;
static float sLp1R = 0.0f, sLp2R = 0.0f;

static void vita_dsp_reset(void) {
    sDcXL = sDcYL = sDcXR = sDcYR = 0.0f;
    sLp1L = sLp2L = sLp1R = sLp2R = 0.0f;
}

static inline float vita_soft_limit(float x) {
    float ax = x < 0.0f ? -x : x;
    if (ax <= 0.80f) return x;
    g_vita_spu_clips++;
    float d = (ax - 0.80f) * 5.0f;
    float y = 0.80f + 0.195f * (d / (1.0f + d));
    return x < 0.0f ? -y : y;
}

static void mix_block_vita(s16 *out, u32 n) {
    static const float kVolDivF[4] = {1.0f, 0.5f, 0.25f, 0.0625f};
    static float acc_l[BLOCK];
    static float acc_r[BLOCK];
    memset(acc_l, 0, n * sizeof(float));
    memset(acc_r, 0, n * sizeof(float));

    const int to1 = !(spu_soundcnt & 0x1000);
    const int to3 = !(spu_soundcnt & 0x2000);

    for (int ch = 0; ch < 16; ch++) {
        ChState *s = &sCh[ch];
        SpuChannelRegs *r = &spu_ch[ch];

        if (s->declick_rem > 0) {
            for (u32 i = 0; i < n && s->declick_rem > 0; i++) {
                float w = (float)s->declick_rem * (1.0f / (float)VITA_DECLICK_LEN);
                acc_l[i] += s->declick_l * w;
                acc_r[i] += s->declick_r * w;
                s->declick_rem--;
            }
        }

        if ((ch == 1 && !to1) || (ch == 3 && !to3)) continue;
        const u32 fmt = format_of(ch);
        if (!(r->cnt & 0x80000000u) || (fmt != 3 && ((u32)r->pnt + r->len) * 4 < 16)) {
            continue;
        }

        const float vol_gain = kVolDivF[r->cnt >> 8 & 3] * ((float)(r->cnt & 0x7f) * (1.0f / 128.0f));
        const s32 pan = (s32)(r->cnt >> 16 & 0x7f);
        const float gain_l = vol_gain * ((float)(128 - pan) * (1.0f / 128.0f));
        const float gain_r = vol_gain * ((float)pan * (1.0f / 128.0f));
        const u32 reload = (u32)r->tmr << VITA_TMR_SHIFT;
        const u32 period = VITA_TMR_LIMIT - reload;
        const float inv_period = period > 0 ? (1.0f / (float)period) : 0.0f;

        u32 timer = s->timer;
        float last_l = s->last_l;
        float last_r = s->last_r;
        u32 stopped_at = n;

        if (fmt < 3) {
            for (u32 i = 0; i < n; i++) {
                timer += VITA_TIMER_STEP;
                if (timer >= VITA_TMR_LIMIT) {
                    s->timer = timer;
                    do {
                        timer = reload + (timer - VITA_TMR_LIMIT);
                        next_sample(ch);
                        if (!(r->cnt & 0x80000000u)) break;
                    } while (timer >= VITA_TMR_LIMIT);
                    if (!(r->cnt & 0x80000000u)) {
                        stopped_at = i;
                        break;
                    }
                }
                float t = (timer > reload) ? (float)(timer - reload) * inv_period : 0.0f;
                if (t > 1.0f) t = 1.0f;
                float smp = ((s->c3 * t + s->c2) * t + s->c1) * t + s->c0;
                float vl = smp * gain_l;
                float vr = smp * gain_r;
                acc_l[i] += vl;
                acc_r[i] += vr;
                last_l = vl;
                last_r = vr;
            }
        } else {
            for (u32 i = 0; i < n; i++) {
                timer += VITA_TIMER_STEP;
                if (timer >= VITA_TMR_LIMIT) {
                    s->timer = timer;
                    do {
                        timer = reload + (timer - VITA_TMR_LIMIT);
                        next_sample(ch);
                        if (!(r->cnt & 0x80000000u)) break;
                    } while (timer >= VITA_TMR_LIMIT);
                    if (!(r->cnt & 0x80000000u)) {
                        stopped_at = i;
                        break;
                    }
                }
                float smp = (float)s->cur;
                float vl = smp * gain_l;
                float vr = smp * gain_r;
                acc_l[i] += vl;
                acc_r[i] += vr;
                last_l = vl;
                last_r = vr;
            }
        }
        s->timer = timer;
        s->last_l = last_l;
        s->last_r = last_r;

        if (stopped_at < n && s->declick_rem > 0) {
            for (u32 i = stopped_at; i < n && s->declick_rem > 0; i++) {
                float w = (float)s->declick_rem * (1.0f / (float)VITA_DECLICK_LEN);
                acc_l[i] += s->declick_l * w;
                acc_r[i] += s->declick_r * w;
                s->declick_rem--;
            }
        }
    }

    const float mv_scale = (float)(spu_soundcnt & 0x7f) * (1.0f / (128.0f * 32768.0f));
    const int mono = g_vita_audio_mono;
    // 2nd-order Butterworth LPF at fc=16.5 kHz, fs=48 kHz
    const float b0 = 0.48980831f, b1 = 0.97961662f, b2 = 0.48980831f;
    const float a1 = 0.69973808f, a2 = 0.25949518f;
    const float master_gain = 1.45f;

    float dcXL = sDcXL, dcYL = sDcYL;
    float dcXR = sDcXR, dcYR = sDcYR;
    float lp1L = sLp1L, lp2L = sLp2L;
    float lp1R = sLp1R, lp2R = sLp2R;

    for (u32 i = 0; i < n; i++) {
        float l = acc_l[i] * mv_scale;
        float r = acc_r[i] * mv_scale;
        if (mono) {
            float m = 0.5f * (l + r);
            l = m;
            r = m;
        }

        float dcl = l - dcXL + 0.9976f * dcYL;
        dcXL = l;
        dcYL = dcl;
        float dcr = r - dcXR + 0.9976f * dcYR;
        dcXR = r;
        dcYR = dcr;

        float lpl = b0 * dcl + lp1L;
        lp1L = b1 * dcl - a1 * lpl + lp2L;
        lp2L = b2 * dcl - a2 * lpl;

        float lpr = b0 * dcr + lp1R;
        lp1R = b1 * dcr - a1 * lpr + lp2R;
        lp2R = b2 * dcr - a2 * lpr;

        float sl = vita_soft_limit(lpl * master_gain) * 32767.0f;
        float sr = vita_soft_limit(lpr * master_gain) * 32767.0f;
        out[2 * i] = (s16)(sl >= 0.0f ? sl + 0.5f : sl - 0.5f);
        out[2 * i + 1] = (s16)(sr >= 0.0f ? sr + 0.5f : sr - 0.5f);
    }
    sDcXL = dcXL; sDcYL = dcYL;
    sDcXR = dcXR; sDcYR = dcYR;
    sLp1L = lp1L; sLp2L = lp2L;
    sLp1R = lp1R; sLp2R = lp2R;
}

void spu_mix_until(u64 cycles) {
    static u64 sMixedSamples = 0;
    s16 buf[BLOCK * 2];
    u64 q = cycles / 16756991ULL;
    u64 r = cycles % 16756991ULL;
    u64 target = q * 24000ULL + (r * 24000ULL) / 16756991ULL;
    while (sMixedSamples < target) {
        u32 n = (u32)(target - sMixedSamples);
        if (n > BLOCK) n = BLOCK;
        if (!(spu_soundcnt & 0x8000)) {
            memset(buf, 0, (size_t)n * 4);
            vita_dsp_reset();
        } else {
            mix_block_vita(buf, n);
        }
        sMixedSamples += n;
        snd7_output(buf, n);
    }
}
#else
// one output sample's worth of a channel: its output before pan (sample << shift * volume), 0 when off
static s32 run_channel(int ch) {
    SpuChannelRegs *r = &spu_ch[ch];
    if (!(r->cnt & 0x80000000u)) return 0;
    if (format_of(ch) != 3 && ((u32)r->pnt + r->len) * 4 < 16) return 0;
    ChState *s = &sCh[ch];
    s->timer += TIMER_STEP;
    while (s->timer >= 0x10000) {
        s->timer = r->tmr + (s->timer - 0x10000);
        next_sample(ch);
        if (!(r->cnt & 0x80000000u)) break;
    }
    return (s->cur << kVolShift[r->cnt >> 8 & 3]) * (s32)(r->cnt & 0x7f);
}

static inline void pan_out(int ch, s32 v, s64 *l, s64 *r) {
    s32 pan = (s32)(spu_ch[ch].cnt >> 16 & 0x7f);
    *l += ((s64)v * (128 - pan)) >> 10;
    *r += ((s64)v * pan) >> 10;
}

static inline s32 clamp16(s64 v) { return v < -0x8000 ? -0x8000 : v > 0x7fff ? 0x7fff : (s32)v; }

static void capture(int idx, s32 v) {
    if (!(spu_capcnt[idx] & 0x80)) return;
    sCap[idx].timer += TIMER_STEP;
    u32 len = (u32)(spu_caplen[idx] ? spu_caplen[idx] : 1) * 4;
    while (sCap[idx].timer >= 0x10000) {
        sCap[idx].timer = spu_ch[idx * 2 + 1].tmr + (sCap[idx].timer - 0x10000);
        // (the capture buffer: SNDCAPxDAD, SNDCAPxLEN words)
        uintptr_t a = spu_capdad[idx] + sCap[idx].pos;
        if (spu_capcnt[idx] & 8) {  // PCM8
            if (spu_capdad[idx] && sCap[idx].pos + 1 <= len) *(s8 *)a = (s8)(v >> 8);
            sCap[idx].pos += 1;
        } else {
            if (spu_capdad[idx] && sCap[idx].pos + 2 <= len) *(s16 *)a = (s16)v;
            sCap[idx].pos += 2;
        }
        if (sCap[idx].pos >= len) {
            sCap[idx].pos = 0;
            if (spu_capcnt[idx] & 4) {  // one-shot
                spu_capcnt[idx] &= ~0x80;
                break;
            }
        }
    }
}

static void mix_one(s16 out[2]) {
    if (!(spu_soundcnt & 0x8000)) {
        out[0] = out[1] = 0;
        return;
    }
    s64 l = 0, r = 0;
    s32 v[16];
    for (int i = 0; i < 16; i++) v[i] = run_channel(i);
    pan_out(0, v[0], &l, &r);
    pan_out(2, v[2], &l, &r);
    if (!(spu_soundcnt & 0x1000)) pan_out(1, v[1], &l, &r);
    if (!(spu_soundcnt & 0x2000)) pan_out(3, v[3], &l, &r);
    for (int i = 4; i < 16; i++) pan_out(i, v[i], &l, &r);
    // capture: the mixer (or channel 0 / 2 alone), 16 bits
    capture(0, spu_capcnt[0] & 2 ? clamp16(v[0] >> 11) : clamp16(l >> 8));
    capture(1, spu_capcnt[1] & 2 ? clamp16(v[2] >> 11) : clamp16(r >> 8));
    s64 lo = 0, ro = 0, dummy = 0;
    switch (spu_soundcnt >> 8 & 3) {
    case 0: lo = l; break;
    case 1: pan_out(1, v[1], &lo, &dummy); break;
    case 2: pan_out(3, v[3], &lo, &dummy); break;
    case 3: pan_out(1, v[1], &lo, &dummy); pan_out(3, v[3], &lo, &dummy); break;
    }
    switch (spu_soundcnt >> 10 & 3) {
    case 0: ro = r; break;
    case 1: pan_out(1, v[1], &dummy, &ro); break;
    case 2: pan_out(3, v[3], &dummy, &ro); break;
    case 3: pan_out(1, v[1], &dummy, &ro); pan_out(3, v[3], &dummy, &ro); break;
    }
    s32 mv = spu_soundcnt & 0x7f;
    out[0] = (s16)clamp16((lo * mv >> 7) >> 8);
    out[1] = (s16)clamp16((ro * mv >> 7) >> 8);
}

// n output samples a channel at a time (as mix_one's, sample for sample: the registers don't change within a call,
// each channel's state is its own, and the sums are the same terms; a channel that is off is passed over, where
// mix_one ran all 16 for every sample). While a capture unit records (the game's reverb: nearly always), the
// channels that read its buffer depend on what it writes sample by sample: those, and the capture, go sample by
// sample after the others' block, in mix_one's order (each sample's channels before its capture).
static int overlaps(const SpuChannelRegs *r, int idx) {
    u32 extent = (u32)r->pnt * 4 + r->len * 4, len = (u32)(spu_caplen[idx] ? spu_caplen[idx] : 1) * 4;
    if (extent < 4) extent = 4;
    return spu_capdad[idx] && r->sad < spu_capdad[idx] + len && spu_capdad[idx] < r->sad + extent;
}
static inline void add_terms(int ch, s32 v, s32 (*acc)[2][BLOCK], u32 i) {
    s32 pan = (s32)(spu_ch[ch].cnt >> 16 & 0x7f), g = ch == 1 ? 1 : ch == 3 ? 2 : 0;
    acc[g][0][i] += (s32)(((s64)v * (128 - pan)) >> 10);
    acc[g][1][i] += (s32)(((s64)v * pan) >> 10);
}
static void mix_block(s16 *out, u32 n) {
    static s32 acc[3][2][BLOCK];  // the mixer, channel 1, channel 3: left, right
    static s32 val[2][BLOCK];     // channels 0 and 2 as they are (a capture of one channel)
    memset(acc, 0, sizeof acc);
    int capturing = (spu_capcnt[0] & 0x80) || (spu_capcnt[1] & 0x80);
    u32 dependent = 0;
    for (int ch = 0; ch < 16; ch++) {
        SpuChannelRegs *r = &spu_ch[ch];
        if (!(r->cnt & 0x80000000u) || (format_of(ch) != 3 && ((u32)r->pnt + r->len) * 4 < 16)) {
            if (ch == 0 || ch == 2) memset(val[ch / 2], 0, n * sizeof(s32));
            continue;
        }
        if (capturing && format_of(ch) != 3 && ((spu_capcnt[0] & 0x80 && overlaps(r, 0)) || (spu_capcnt[1] & 0x80 && overlaps(r, 1)))) {
            dependent |= 1u << ch;
            continue;
        }
        s32 pan = (s32)(r->cnt >> 16 & 0x7f), g = ch == 1 ? 1 : ch == 3 ? 2 : 0;
        s32 *l = acc[g][0], *rr = acc[g][1];
        for (u32 i = 0; i < n; i++) {
            s32 v = run_channel(ch);  // (the pan read once: run_channel changes only the enable bit)
            l[i] += (s32)(((s64)v * (128 - pan)) >> 10);
            rr[i] += (s32)(((s64)v * pan) >> 10);
            if (ch == 0 || ch == 2) val[ch / 2][i] = v;
        }
    }
    int to1 = !(spu_soundcnt & 0x1000), to3 = !(spu_soundcnt & 0x2000);
    u32 selL = spu_soundcnt >> 8 & 3, selR = spu_soundcnt >> 10 & 3;
    s32 mv = spu_soundcnt & 0x7f;
    for (u32 i = 0; i < n; i++) {
        for (u32 d = dependent; d; d &= d - 1) {
            int ch = __builtin_ctz(d);
            s32 v = run_channel(ch);
            add_terms(ch, v, acc, i);
            if (ch == 0 || ch == 2) val[ch / 2][i] = v;
        }
        s32 l = acc[0][0][i] + (to1 ? acc[1][0][i] : 0) + (to3 ? acc[2][0][i] : 0);
        s32 r = acc[0][1][i] + (to1 ? acc[1][1][i] : 0) + (to3 ? acc[2][1][i] : 0);
        if (capturing) {
            capture(0, spu_capcnt[0] & 2 ? clamp16(val[0][i] >> 11) : clamp16(l >> 8));
            capture(1, spu_capcnt[1] & 2 ? clamp16(val[1][i] >> 11) : clamp16(r >> 8));
        }
        s32 lo = selL == 0 ? l : (selL & 1 ? acc[1][0][i] : 0) + (selL & 2 ? acc[2][0][i] : 0);
        s32 ro = selR == 0 ? r : (selR & 1 ? acc[1][1][i] : 0) + (selR & 2 ? acc[2][1][i] : 0);
        out[2 * i] = (s16)clamp16(((s64)lo * mv >> 7) >> 8);
        out[2 * i + 1] = (s16)clamp16(((s64)ro * mv >> 7) >> 8);
    }
}

void spu_mix_until(u64 cycles) {
    s16 buf[BLOCK * 2];
    while (sMixed + SAMPLE_CYCLES <= cycles) {
        u32 n = (u32)((cycles - sMixed) / SAMPLE_CYCLES);
        if (n > BLOCK) n = BLOCK;
        if (!(spu_soundcnt & 0x8000)) {
            for (u32 i = 0; i < n; i++) mix_one(&buf[i * 2]);
        } else {
            mix_block(buf, n);
        }
        sMixed += (u64)n * SAMPLE_CYCLES;
        snd7_output(buf, n);
    }
}
#endif
