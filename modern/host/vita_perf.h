#ifndef ACWW_VITA_PERF_H
#define ACWW_VITA_PERF_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__vita__) && defined(ACWW_VITA_PERF_LOG)

uint64_t vita_perf_now_us(void);

void vita_perf_init(void);
void vita_perf_flush_async(void);
void vita_perf_shutdown(void);

void vita_perf_add_io(uint32_t us, uint32_t bytes);
void vita_perf_add_dl_convert(uint32_t us);
void vita_perf_add_tex_upload(void);
void vita_perf_set_3d_counts(uint32_t cpu_dc, uint32_t gpu_dc, uint32_t npoly);
void vita_perf_add_render(uint32_t r3d_us, uint32_t rblit_us, uint32_t rsw_us);
void vita_perf_add_2d_worker(int worker_idx, uint32_t us);
void vita_perf_add_sky(uint32_t us);
void vita_perf_add_ftr_tick(uint32_t us, uint32_t active_cnt);
void vita_perf_add_ftr_draw(uint32_t us);
void vita_perf_set_acre(int16_t ax, int16_t az);

void vita_perf_on_frame(uint8_t scene_id, uint8_t is_outdoor);

#else

static inline uint64_t vita_perf_now_us(void) { return 0; }
static inline void vita_perf_init(void) {}
static inline void vita_perf_flush_async(void) {}
static inline void vita_perf_shutdown(void) {}
static inline void vita_perf_add_io(uint32_t us, uint32_t bytes) { (void)us; (void)bytes; }
static inline void vita_perf_add_dl_convert(uint32_t us) { (void)us; }
static inline void vita_perf_add_tex_upload(void) {}
static inline void vita_perf_set_3d_counts(uint32_t cpu_dc, uint32_t gpu_dc, uint32_t npoly) {
    (void)cpu_dc; (void)gpu_dc; (void)npoly;
}
static inline void vita_perf_add_render(uint32_t r3d_us, uint32_t rblit_us, uint32_t rsw_us) {
    (void)r3d_us; (void)rblit_us; (void)rsw_us;
}
static inline void vita_perf_add_2d_worker(int worker_idx, uint32_t us) { (void)worker_idx; (void)us; }
static inline void vita_perf_add_sky(uint32_t us) { (void)us; }
static inline void vita_perf_add_ftr_tick(uint32_t us, uint32_t active_cnt) { (void)us; (void)active_cnt; }
static inline void vita_perf_add_ftr_draw(uint32_t us) { (void)us; }
static inline void vita_perf_set_acre(int16_t ax, int16_t az) { (void)ax; (void)az; }
static inline void vita_perf_on_frame(uint8_t scene_id, uint8_t is_outdoor) { (void)scene_id; (void)is_outdoor; }

#endif

#ifdef __cplusplus
}
#endif

#endif
