#ifndef MFS_DIAG_H
#define MFS_DIAG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float    nt;
    float    mag;
    float    true_z;
    float    azimuth;
    float    elevation;
    bool     is_pin;
    float    bat_v;
    uint32_t slew_drops;
    uint32_t drdy_timeouts;
    uint32_t sample_count;
} MfsLiveTelemetry_t;

typedef struct {
    TaskHandle_t sensor_h;
    TaskHandle_t audio_h;
    TaskHandle_t display_h;
    TaskHandle_t battery_h;
    TaskHandle_t pwr_h;
} MfsTaskHandles_t;

void     mfs_diag_early_init(void);
int      mfs_printf(const char *fmt, ...);
bool     mfs_sd_get_space_bytes(uint64_t *total_bytes_out, uint64_t *free_bytes_out);
bool     mfs_sd_get_space_bytes_locked(uint64_t *total_bytes_out, uint64_t *free_bytes_out);
bool     mfs_touch_log_enabled(void);
void     mfs_diag_sync_tz(void);
void     mfs_diag_note_boot_rtc_sync(void);
void     mfs_note_remote_cmd_rx(void);
uint32_t mfs_get_last_remote_cmd_rx_ms(void);

void     mfs_diag_init_router(const MfsTaskHandles_t *tasks);
void     mfs_diag_poll_serial(void);
void     mfs_diag_update_telemetry(const MfsLiveTelemetry_t *t);
void     mfs_diag_get_telemetry(MfsLiveTelemetry_t *out);
void     mfs_diag_note_slew_drop(void);
void     mfs_diag_note_drdy_timeout(void);

#ifdef __cplusplus
}
#endif

#endif // MFS_DIAG_H
