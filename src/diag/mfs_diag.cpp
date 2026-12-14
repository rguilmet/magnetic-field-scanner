#include "mfs_diag.h"
#include "../../user_config.h"
#include "../settings_manager/settings_manager.h"
#include "../data_logger/data_logger.h"
#include "../lvgl_port/lvgl_port.h"
#include <Field_Instrument_Core.h>
#include <Arduino.h>
#include <FS.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

extern bool sd_card_mounted;
extern SemaphoreHandle_t log_mux;
extern volatile bool is_scanning;
extern volatile bool is_muted;
extern volatile float current_audio_gain;
extern uint16_t current_cycle_count;
extern volatile bool is_calibrating;
extern volatile float current_battery_voltage;
extern volatile uint8_t current_battery_pct;
extern volatile bool current_battery_usb;

fs::FS& get_active_fs();
extern "C" bool mfs_take_screenshot_to(char *out_path, size_t out_path_sz);
extern "C" void mfs_pre_reboot_flush(void);

static bool s_log_inited = false;
static volatile uint32_t s_last_remote_cmd_rx_ms = 0U;
static volatile bool s_touch_dbg_enabled = false;
static MfsTaskHandles_t s_tasks = {};
static portMUX_TYPE s_telem_mux = portMUX_INITIALIZER_UNLOCKED;
static MfsLiveTelemetry_t s_telem = {};
static volatile uint32_t s_slew_drops = 0U;
static volatile uint32_t s_drdy_timeouts = 0U;

extern "C" bool mfs_sd_get_space_bytes(uint64_t *total_bytes_out, uint64_t *free_bytes_out)
{
    if (!sd_card_mounted) {
        return false;
    }
    return fic_fs_get_space_bytes("/sdcard", total_bytes_out, free_bytes_out);
}

extern "C" bool mfs_sd_get_space_bytes_locked(uint64_t *total_bytes_out, uint64_t *free_bytes_out)
{
    if (!sd_card_mounted) {
        return false;
    }
    if (log_mux && xSemaphoreTake(log_mux, pdMS_TO_TICKS(50)) != pdTRUE) {
        return false;
    }
    bool ok = mfs_sd_get_space_bytes(total_bytes_out, free_bytes_out);
    if (log_mux) {
        xSemaphoreGive(log_mux);
    }
    return ok;
}

extern "C" bool mfs_touch_log_enabled(void)
{
    return s_touch_dbg_enabled;
}

// Called by fic_log_sd.cpp while log_mux is already held; never re-take log_mux here.
static bool mfs_sd_free_mb_cb(uint64_t *free_mb_out)
{
    if (free_mb_out == nullptr) {
        return false;
    }
    uint64_t free_b = 0ULL;
    if (!mfs_sd_get_space_bytes(nullptr, &free_b)) {
        return false;
    }
    *free_mb_out = free_b / (1024ULL * 1024ULL);
    return true;
}

extern "C" void mfs_diag_early_init(void)
{
    if (s_log_inited) {
        return;
    }
    fic_log_ctrl_attach_stream(&Serial);

    FicLogCtrlCfg_t cfg = {};
    cfg.app_id            = MFS_APP_ID;
    cfg.fw_ver            = MFS_FW_SEMVER;
    cfg.board_name        = "ws349v3";
    cfg.logs_dir          = "/logs";
    cfg.hist_ring_bytes   = 32768U;
    cfg.sd_ring_bytes     = 32768U;
    cfg.flush_interval_ms = 500U;
    cfg.capture_esp_log   = true;
    cfg.serial_level      = FIC_LVL_INFO;
    cfg.serial_mask       = FIC_CAT_MASK_ALL;
    cfg.sd_level          = FIC_LVL_INFO;
    cfg.sd_mask           = FIC_CAT_MASK_ALL;
    cfg.sd_free_mb_cb     = mfs_sd_free_mb_cb;
    fic_log_ctrl_early_init(&cfg);

    fic_log_ctrl_set_cat_name(FIC_CAT_APP0, "RM3100");
    fic_log_ctrl_set_cat_name(FIC_CAT_APP1, "FUSION");
    fic_log_ctrl_set_cat_name(FIC_CAT_APP2, "CAL");
    fic_log_ctrl_set_cat_name(FIC_CAT_APP3, "AUDIO");
    fic_log_ctrl_set_cat_name(FIC_CAT_APP4, "CSV");
    fic_log_ctrl_set_cat_name(FIC_CAT_APP5, "PWR");

    s_log_inited = true;
}

extern "C" int mfs_printf(const char *fmt, ...)
{
    if (fmt == nullptr) {
        return 0;
    }
    va_list args;
    va_start(args, fmt);
    int n = fic_log_ctrl_vwrite_raw(fmt, args);
    va_end(args);
    return n;
}

extern "C" void mfs_diag_sync_tz(void)
{
    fic_log_ctrl_set_tz(current_settings.minutesOffsetToUTC, current_settings.timezone_label);
}

extern "C" void mfs_diag_note_boot_rtc_sync(void)
{
    if (!fic_rtc_is_online()) {
        return;
    }
    FicRtcTime_t boot_rtc = fic_rtc_get_time();
    time_t boot_utc = time(NULL);
    if (boot_rtc.year >= 2025U && boot_utc >= 1735689600L) {
        fic_log_ctrl_note_clock_sync("RTC");
        fic_device_life_note_utc_valid((uint32_t)boot_utc);
    }
}

extern "C" void mfs_note_remote_cmd_rx(void)
{
    s_last_remote_cmd_rx_ms = (uint32_t)(esp_timer_get_time() / 1000ULL);
}

extern "C" uint32_t mfs_get_last_remote_cmd_rx_ms(void)
{
    return s_last_remote_cmd_rx_ms;
}

extern "C" void mfs_diag_note_slew_drop(void)
{
    taskENTER_CRITICAL(&s_telem_mux);
    s_slew_drops = s_slew_drops + 1U;
    taskEXIT_CRITICAL(&s_telem_mux);
}

extern "C" void mfs_diag_note_drdy_timeout(void)
{
    taskENTER_CRITICAL(&s_telem_mux);
    s_drdy_timeouts = s_drdy_timeouts + 1U;
    taskEXIT_CRITICAL(&s_telem_mux);
}

extern "C" void mfs_diag_update_telemetry(const MfsLiveTelemetry_t *t)
{
    if (t == nullptr) {
        return;
    }
    taskENTER_CRITICAL(&s_telem_mux);
    s_telem = *t;
    s_telem.slew_drops    = s_slew_drops;
    s_telem.drdy_timeouts = s_drdy_timeouts;
    taskEXIT_CRITICAL(&s_telem_mux);
}

extern "C" void mfs_diag_get_telemetry(MfsLiveTelemetry_t *out)
{
    if (out == nullptr) {
        return;
    }
    taskENTER_CRITICAL(&s_telem_mux);
    *out = s_telem;
    out->slew_drops    = s_slew_drops;
    out->drdy_timeouts = s_drdy_timeouts;
    out->bat_v         = current_battery_voltage;
    taskEXIT_CRITICAL(&s_telem_mux);
}

static const char *wave_name_str(uint8_t w)
{
    switch (w) {
        case 0: return "SQR";
        case 1: return "TRI";
        case 2: return "SIN";
        default: return "GCM";
    }
}

static const char *tare_mode_str(int m)
{
    switch (m) {
        case 1: return "TARE";
        case 2: return "AUTO";
        default: return "RAW";
    }
}

static int parse_tile_arg(int tile_idx, const char *tile_name)
{
    if (tile_idx >= 0 && tile_idx < 3) {
        return tile_idx;
    }
    if (!tile_name || tile_name[0] == '\0') {
        return -1;
    }
    if (tile_name[0] >= '0' && tile_name[0] <= '2' && tile_name[1] == '\0') {
        return (int)(tile_name[0] - '0');
    }
    if (strcasecmp(tile_name, "MAIN") == 0 || strcasecmp(tile_name, "HUD") == 0 ||
        strcasecmp(tile_name, "DETECT") == 0) {
        return 0;
    }
    if (strcasecmp(tile_name, "SYS") == 0 || strcasecmp(tile_name, "HW") == 0 ||
        strcasecmp(tile_name, "SET") == 0) {
        return 1;
    }
    if (strncasecmp(tile_name, "CAL", 3) == 0) {
        return 2;
    }
    return -1;
}

static size_t mfs_health_ext_json_cb(char *out, size_t out_sz)
{
    MfsLiveTelemetry_t t = {};
    mfs_diag_get_telemetry(&t);

    uint64_t tot_b = 0ULL;
    uint64_t free_b = 0ULL;
    bool sp_ok = mfs_sd_get_space_bytes_locked(&tot_b, &free_b);
    uint32_t sd_free_mb = sp_ok ? (uint32_t)(free_b / (1024ULL * 1024ULL)) : 0U;
    uint32_t sd_tot_mb  = sp_ok ? (uint32_t)(tot_b / (1024ULL * 1024ULL)) : 0U;

    int n = snprintf(
        out, out_sz,
        "{\"nt\":%.2f,\"mag\":%.1f,\"trueZ\":%.2f,\"az\":%.1f,\"el\":%.1f,\"pin\":%d,"
        "\"cc\":%u,\"scan\":%d,\"tare\":\"%s\",\"auto_tare\":%d,"
        "\"mute\":%d,\"vol\":%u,\"gain\":%u,\"wave\":\"%s\","
        "\"cal\":%d,\"csv_log\":%d,\"bat_v\":%.2f,\"bat_pct\":%u,\"bat_usb\":%d,"
        "\"sd\":%d,\"sd_free_mb\":%lu,\"sd_tot_mb\":%lu,"
        "\"wifi\":%d,\"ap\":%d,\"rem\":%d,\"slew_drops\":%lu,\"drdy_to\":%lu}",
        (double)t.nt,
        (double)t.mag,
        (double)t.true_z,
        (double)t.azimuth,
        (double)t.elevation,
        t.is_pin ? 1 : 0,
        (unsigned)current_cycle_count,
        is_scanning ? 1 : 0,
        tare_mode_str(mfs_get_tare_mode()),
        current_settings.auto_tare_on ? 1 : 0,
        is_muted ? 1 : 0,
        (unsigned)current_settings.volume,
        (unsigned)current_settings.audio_gain,
        wave_name_str(current_settings.audio_waveform),
        is_calibrating ? 1 : 0,
        mfs_is_csv_logging() ? 1 : 0,
        (double)t.bat_v,
        (unsigned)current_battery_pct,
        current_battery_usb ? 1 : 0,
        sd_card_mounted ? 1 : 0,
        (unsigned long)sd_free_mb,
        (unsigned long)sd_tot_mb,
        fic_web_portal_is_active() ? 1 : 0,
        fic_web_portal_is_softap() ? 1 : 0,
        fic_web_portal_is_remote_cmd_armed() ? 1 : 0,
        (unsigned long)t.slew_drops,
        (unsigned long)t.drdy_timeouts);
    return (n > 0) ? (((size_t)n < out_sz) ? (size_t)n : (out_sz - 1U)) : 0U;
}

static size_t mfs_tasks_hwm_cb(char *out, size_t out_sz)
{
    TaskHandle_t lvgl_h = NULL;
    TaskHandle_t audio_h = s_tasks.audio_h;
#if (INCLUDE_xTaskGetHandle == 1)
    lvgl_h = xTaskGetHandle("LVGL");
    if (audio_h == NULL) {
        audio_h = xTaskGetHandle("FicAudio");
    }
#endif
    int n = snprintf(
        out, out_sz,
        "loop=%lu lvgl=%lu sensor=%lu display=%lu audio=%lu batt=%lu pwr=%lu",
        (unsigned long)uxTaskGetStackHighWaterMark(NULL),
        lvgl_h ? (unsigned long)uxTaskGetStackHighWaterMark(lvgl_h) : 0UL,
        s_tasks.sensor_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_tasks.sensor_h) : 0UL,
        s_tasks.display_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_tasks.display_h) : 0UL,
        audio_h ? (unsigned long)uxTaskGetStackHighWaterMark(audio_h) : 0UL,
        s_tasks.battery_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_tasks.battery_h) : 0UL,
        s_tasks.pwr_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_tasks.pwr_h) : 0UL);
    return (n > 0) ? (((size_t)n < out_sz) ? (size_t)n : (out_sz - 1U)) : 0U;
}

static bool mfs_select_tile_cb(int tile_idx, const char *tile_name)
{
    int idx = parse_tile_arg(tile_idx, tile_name);
    if (idx < 0 || idx >= 3) {
        return false;
    }
    return mfs_select_tile_index((uint8_t)idx);
}

static int mfs_get_active_tile_cb(void)
{
    return (int)mfs_get_active_tile_index();
}

static bool mfs_request_shot_cb(char *path_out, size_t path_sz, uint32_t *bytes_out, uint32_t *ms_out)
{
    char local_path[96] = {0};
    const uint32_t t0 = millis();
    bool ok = mfs_take_screenshot_to(local_path, sizeof(local_path));
    const uint32_t dt = millis() - t0;

    if (path_out && path_sz > 0U) {
        snprintf(path_out, path_sz, "%s", local_path);
    }
    if (bytes_out) {
        *bytes_out = ok ? ((uint32_t)MFS_LCD_H_RES * (uint32_t)MFS_LCD_V_RES * 3U + 54U) : 0UL;
    }
    if (ms_out) {
        *ms_out = dt;
    }
    return ok;
}

static size_t mfs_i2c_scan_cb(char *out, size_t out_sz)
{
    int n = snprintf(
        out, out_sz,
        "I2C0: TCA(0x20)=%s RTC(0x51)=%s IMU(0x6B)=%s ES(0x18)=%s TIP(0x23)=%s REF(0x21)=%s NEAR(0x22)=%s | "
        "I2C1: TP(0x3B)=%s",
        fic_i2c_probe_addr(0x20) ? "OK" : "--",
        fic_i2c_probe_addr(0x51) ? "OK" : "--",
        fic_i2c_probe_addr(0x6B) ? "OK" : "--",
        fic_i2c_probe_optional_addr(0x18) ? "OK" : "--",
        fic_i2c_probe_addr(0x23) ? "OK" : "--",
        fic_i2c_probe_addr(0x21) ? "OK" : "--",
        fic_i2c_probe_optional_addr(0x22) ? "OK" : "--",
        fic_i2c_probe_optional_addr_port(1U, I2C_TOUCH_ADDR) ? "OK" : "--");
    return (n > 0) ? (((size_t)n < out_sz) ? (size_t)n : (out_sz - 1U)) : 0U;
}

static size_t mfs_list_dir_cb(const char *dir_path, char *out, size_t out_sz)
{
    fs::FS &fs = get_active_fs();
    if (!log_mux || xSemaphoreTake(log_mux, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return (size_t)snprintf(out, out_sz, "FS mutex busy");
    }
    const char *dirs[3] = { dir_path ? dir_path : "/", "/logs", "/screenshots" };
    size_t n_dirs = (dir_path && strcmp(dir_path, "/") != 0) ? 1U : 3U;
    size_t w = 0U;
    for (size_t i = 0U; i < n_dirs && (w + 32U) < out_sz; i++) {
        File d = fs.open(dirs[i]);
        if (!d || !d.isDirectory()) {
            if (d) d.close();
            w += (size_t)snprintf(out + w, out_sz - w, "[LS] %s (missing)\n", dirs[i]);
            continue;
        }
        w += (size_t)snprintf(out + w, out_sz - w, "[LS] %s:\n", dirs[i]);
        File f = d.openNextFile();
        while (f && (w + 64U) < out_sz) {
            w += (size_t)snprintf(out + w, out_sz - w, "  %s%s (%lu B)\n",
                                  f.name(), f.isDirectory() ? "/" : "", (unsigned long)f.size());
            f.close();
            f = d.openNextFile();
        }
        if (f) f.close();
        d.close();
    }
    xSemaphoreGive(log_mux);
    return w;
}

static void mfs_on_pre_reboot_cb(void)
{
    mfs_pre_reboot_flush();
}

static void mfs_on_remote_cmd_rx_cb(const char *src)
{
    (void)src;
    mfs_note_remote_cmd_rx();
}

static bool ext_cmd_status(const char *args, char *out, size_t out_sz)
{
    (void)args;
    MfsLiveTelemetry_t t = {};
    mfs_diag_get_telemetry(&t);

    uint64_t tot_b = 0ULL;
    uint64_t free_b = 0ULL;
    bool sp_ok = mfs_sd_get_space_bytes_locked(&tot_b, &free_b);

    char tasks_buf[160] = "";
    (void)mfs_tasks_hwm_cb(tasks_buf, sizeof(tasks_buf));

    snprintf(
        out, out_sz,
        "[STATUS] FW=%s FIC=v%s up=%lus I2C0_err=%lu I2C1_err=%lu tile=%u\n"
        "[MAG] nT=%.2f mag=%.1f trueZ=%.2f az=%.1f el=%.1f pin=%d cc=%u scan=%d tare=%s\n"
        "[AUDIO] mute=%d vol=%u gain=%u wave=%s | cal=%d csv=%d\n"
        "[PWR/IO] VBAT=%.2fV (%u%%%s) SD=%d (%llu/%llu MB) WIFI=%d AP=%d REM=%d slew=%lu drdy_to=%lu\n"
        "[MEM] DRAM0 free=%lu B (largest=%lu B) | PSRAM free=%lu B\n"
        "[STACK] %s",
        MFS_FIRMWARE_VERSION, FIC_CORE_VERSION_STR, (unsigned long)(millis() / 1000U),
        (unsigned long)fic_i2c_get_bus_err_count(0U), (unsigned long)fic_i2c_get_bus_err_count(1U),
        (unsigned)mfs_get_active_tile_index(),
        (double)t.nt, (double)t.mag, (double)t.true_z, (double)t.azimuth, (double)t.elevation,
        t.is_pin ? 1 : 0, (unsigned)current_cycle_count, is_scanning ? 1 : 0,
        tare_mode_str(mfs_get_tare_mode()),
        is_muted ? 1 : 0, (unsigned)current_settings.volume, (unsigned)current_settings.audio_gain,
        wave_name_str(current_settings.audio_waveform),
        is_calibrating ? 1 : 0, mfs_is_csv_logging() ? 1 : 0,
        (double)t.bat_v, (unsigned)current_battery_pct, current_battery_usb ? ",USB" : "", sd_card_mounted ? 1 : 0,
        (unsigned long long)(sp_ok ? (free_b / (1024ULL * 1024ULL)) : 0ULL),
        (unsigned long long)(sp_ok ? (tot_b / (1024ULL * 1024ULL)) : 0ULL),
        fic_web_portal_is_active() ? 1 : 0, fic_web_portal_is_softap() ? 1 : 0,
        fic_web_portal_is_remote_cmd_armed() ? 1 : 0,
        (unsigned long)t.slew_drops, (unsigned long)t.drdy_timeouts,
        (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
        tasks_buf);
    return true;
}

static bool ext_cmd_mag(const char *args, char *out, size_t out_sz)
{
    (void)args;
    MfsLiveTelemetry_t t = {};
    mfs_diag_get_telemetry(&t);
    snprintf(
        out, out_sz,
        "nt=%.2f mag=%.1f trueZ=%.2f az=%.1f el=%.1f pin=%d cc=%u tare=%s scan=%d",
        (double)t.nt, (double)t.mag, (double)t.true_z, (double)t.azimuth, (double)t.elevation,
        t.is_pin ? 1 : 0, (unsigned)current_cycle_count,
        tare_mode_str(mfs_get_tare_mode()), is_scanning ? 1 : 0);
    return true;
}

static bool ext_cmd_cc(const char *args, char *out, size_t out_sz)
{
    if (!args || args[0] == '\0') {
        snprintf(out, out_sz, "cc=%u", (unsigned)current_cycle_count);
        return true;
    }
    int cc = atoi(args);
    if (cc != 200 && cc != 400 && cc != 800 && cc != 1600 && cc != 3200) {
        snprintf(out, out_sz, "usage: CC [200|400|800|1600|3200]");
        return false;
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_CC, (int32_t)cc);
    snprintf(out, out_sz, "cc=%u", (unsigned)current_settings.cycle_count);
    return ok;
}

static bool ext_cmd_scan(const char *args, char *out, size_t out_sz)
{
    int32_t arg = -1;
    if (!args || args[0] == '\0') {
        snprintf(out, out_sz, "scan=%s", is_scanning ? "ON" : "OFF");
        return true;
    }
    if (strcasecmp(args, "ON") == 0 || strcmp(args, "1") == 0) arg = 1;
    else if (strcasecmp(args, "OFF") == 0 || strcmp(args, "0") == 0) arg = 0;
    else {
        snprintf(out, out_sz, "usage: SCAN [ON|OFF]");
        return false;
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_SCAN, arg);
    snprintf(out, out_sz, "scan=%s", is_scanning ? "ON" : "OFF");
    return ok;
}

static bool ext_cmd_tare(const char *args, char *out, size_t out_sz)
{
    if (!args || args[0] == '\0') {
        snprintf(out, out_sz, "tare=%s", tare_mode_str(mfs_get_tare_mode()));
        return true;
    }
    int32_t arg = -1;
    if (strcasecmp(args, "RAW") == 0) arg = 0;
    else if (strcasecmp(args, "TARE") == 0) arg = 1;
    else if (strcasecmp(args, "AUTO") == 0) arg = 2;
    else {
        snprintf(out, out_sz, "usage: TARE [RAW|TARE|AUTO]");
        return false;
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_TARE, arg);
    snprintf(out, out_sz, "tare=%s", tare_mode_str(mfs_get_tare_mode()));
    return ok;
}

static bool ext_cmd_audio(const char *args, char *out, size_t out_sz)
{
    if (!args || args[0] == '\0') {
        snprintf(out, out_sz, "mute=%d vol=%u gain=%u wave=%s",
                 is_muted ? 1 : 0, (unsigned)current_settings.volume,
                 (unsigned)current_settings.audio_gain,
                 wave_name_str(current_settings.audio_waveform));
        return true;
    }
    if (strcasecmp(args, "MUTE") == 0) {
        bool ok = mfs_queue_ui_action(MFS_UI_ACT_MUTE, 1);
        snprintf(out, out_sz, "mute=%d", is_muted ? 1 : 0);
        return ok;
    }
    if (strcasecmp(args, "UNMUTE") == 0) {
        bool ok = mfs_queue_ui_action(MFS_UI_ACT_MUTE, 0);
        snprintf(out, out_sz, "mute=%d", is_muted ? 1 : 0);
        return ok;
    }
    if (strncasecmp(args, "VOL ", 4) == 0) {
        int v = atoi(args + 4);
        if (v < 0 || v > 100) {
            snprintf(out, out_sz, "vol range 0..100");
            return false;
        }
        bool ok = mfs_queue_ui_action(MFS_UI_ACT_VOL, v);
        snprintf(out, out_sz, "vol=%u", (unsigned)current_settings.volume);
        return ok;
    }
    if (strncasecmp(args, "GAIN ", 5) == 0) {
        int g = atoi(args + 5);
        if (g < 1 || g > 100) {
            snprintf(out, out_sz, "gain range 1..100");
            return false;
        }
        bool ok = mfs_queue_ui_action(MFS_UI_ACT_GAIN, g);
        snprintf(out, out_sz, "gain=%u", (unsigned)current_settings.audio_gain);
        return ok;
    }
    if (strncasecmp(args, "WAVE ", 5) == 0) {
        const char *w = args + 5;
        while (*w == ' ') w++;
        int32_t widx = -1;
        if (strcasecmp(w, "SQR") == 0 || strcmp(w, "0") == 0) widx = 0;
        else if (strcasecmp(w, "TRI") == 0 || strcmp(w, "1") == 0) widx = 1;
        else if (strcasecmp(w, "SIN") == 0 || strcmp(w, "2") == 0) widx = 2;
        else if (strcasecmp(w, "GCM") == 0 || strcmp(w, "3") == 0) widx = 3;
        else {
            snprintf(out, out_sz, "usage: AUDIO WAVE <SQR|TRI|SIN|GCM>");
            return false;
        }
        bool ok = mfs_queue_ui_action(MFS_UI_ACT_WAVE, widx);
        snprintf(out, out_sz, "wave=%s", wave_name_str(current_settings.audio_waveform));
        return ok;
    }
    snprintf(out, out_sz, "usage: AUDIO [MUTE|UNMUTE|VOL <0..100>|GAIN <1..100>|WAVE <SQR|TRI|SIN|GCM>]");
    return false;
}

static bool ext_cmd_log(const char *args, char *out, size_t out_sz)
{
    if (!args || args[0] == '\0') {
        snprintf(out, out_sz, "csv_log=%s pts=%lu",
                 mfs_is_csv_logging() ? "ON" : "OFF",
                 (unsigned long)mfs_get_csv_sample_count());
        return true;
    }
    int32_t arg = -1;
    if (strcasecmp(args, "START") == 0 || strcasecmp(args, "ON") == 0) arg = 1;
    else if (strcasecmp(args, "STOP") == 0 || strcasecmp(args, "OFF") == 0) arg = 0;
    else {
        snprintf(out, out_sz, "usage: LOG [START|STOP]");
        return false;
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_LOG, arg);
    snprintf(out, out_sz, "csv_log=%s", mfs_is_csv_logging() ? "ON" : "OFF");
    return ok;
}

static bool ext_cmd_csvstream(const char *args, char *out, size_t out_sz)
{
    if (!args || args[0] == '\0') {
        snprintf(out, out_sz, "csvstream=%s", current_settings.enable_serial_logging ? "ON" : "OFF");
        return true;
    }
    if (strcasecmp(args, "ON") == 0 || strcmp(args, "1") == 0) {
        current_settings.enable_serial_logging = true;
    } else if (strcasecmp(args, "OFF") == 0 || strcmp(args, "0") == 0) {
        current_settings.enable_serial_logging = false;
    } else {
        snprintf(out, out_sz, "usage: CSVSTREAM [ON|OFF]");
        return false;
    }
    last_settings_change_ms = millis();
    settings_dirty = true;
    snprintf(out, out_sz, "csvstream=%s", current_settings.enable_serial_logging ? "ON" : "OFF");
    return true;
}

static bool ext_cmd_wifi(const char *args, char *out, size_t out_sz)
{
    if (!args || args[0] == '\0') {
        snprintf(out, out_sz, "wifi=%s ap=%d ip=%s rem=%d",
                 fic_web_portal_is_active() ? "ON" : (fic_web_portal_is_starting() ? "STARTING" : "OFF"),
                 fic_web_portal_is_softap() ? 1 : 0,
                 fic_web_portal_get_ip(),
                 fic_web_portal_is_remote_cmd_armed() ? 1 : 0);
        return true;
    }
    if (strcasecmp(args, "ON") == 0 || strcmp(args, "1") == 0) {
        if (fic_web_portal_is_busy()) {
            snprintf(out, out_sz, "wifi portal busy");
            return false;
        }
        fic_web_portal_start();
        snprintf(out, out_sz, "wifi=STARTING");
        return true;
    }
    if (strcasecmp(args, "OFF") == 0 || strcmp(args, "0") == 0) {
        fic_web_portal_stop();
        snprintf(out, out_sz, "wifi=STOPPED");
        return true;
    }
    snprintf(out, out_sz, "usage: WIFI [ON|OFF]");
    return false;
}

static bool ext_cmd_tile(const char *args, char *out, size_t out_sz)
{
    if (!args || args[0] == '\0') {
        snprintf(out, out_sz, "tile=%u", (unsigned)mfs_get_active_tile_index());
        return true;
    }
    int idx = parse_tile_arg(-1, args);
    if (idx < 0 || !mfs_select_tile_index((uint8_t)idx)) {
        snprintf(out, out_sz, "usage: TILE <0..2|MAIN|SYS|CAL>");
        return false;
    }
    snprintf(out, out_sz, "tile=%d", idx);
    return true;
}

static bool ext_cmd_touchdbg(const char *args, char *out, size_t out_sz)
{
    if (!args || args[0] == '\0') {
        snprintf(out, out_sz, "touchdbg=%s", s_touch_dbg_enabled ? "ON" : "OFF");
        return true;
    }
    if (strcasecmp(args, "ON") == 0 || strcmp(args, "1") == 0) {
        s_touch_dbg_enabled = true;
    } else if (strcasecmp(args, "OFF") == 0 || strcmp(args, "0") == 0) {
        s_touch_dbg_enabled = false;
    } else {
        snprintf(out, out_sz, "usage: TOUCHDBG [ON|OFF]");
        return false;
    }
    FIC_LOG_EVT(FIC_CAT_DISP, "touch_dbg=%d", s_touch_dbg_enabled ? 1 : 0);
    snprintf(out, out_sz, "touchdbg=%s", s_touch_dbg_enabled ? "ON" : "OFF");
    return true;
}

static const FicCmdDef_t kMfsExtCmds[] = {
    { "STATUS",    "STATUS",                                                ext_cmd_status },
    { "MAG",       "MAG",                                                   ext_cmd_mag },
    { "CC",        "CC [200|400|800|1600|3200]",                            ext_cmd_cc },
    { "SCAN",      "SCAN [ON|OFF]",                                         ext_cmd_scan },
    { "TARE",      "TARE [RAW|TARE|AUTO]",                                  ext_cmd_tare },
    { "AUDIO",     "AUDIO [MUTE|UNMUTE|VOL <0..100>|GAIN <1..100>|WAVE]",    ext_cmd_audio },
    { "LOG",       "LOG [START|STOP]",                                      ext_cmd_log },
    { "CSVSTREAM", "CSVSTREAM [ON|OFF]",                                    ext_cmd_csvstream },
    { "WIFI",      "WIFI [ON|OFF]",                                         ext_cmd_wifi },
    { "TILE",      "TILE <0..2|MAIN|SYS|CAL>",                              ext_cmd_tile },
    { "TOUCHDBG",  "TOUCHDBG [ON|OFF]",                                     ext_cmd_touchdbg },
};

static bool ui_act_next(const char *a, char *out, size_t sz)
{
    (void)a;
    uint8_t n = (uint8_t)((mfs_get_active_tile_index() + 1U) % 3U);
    bool ok = mfs_select_tile_index(n);
    snprintf(out, sz, "tile=%u", (unsigned)n);
    return ok;
}

static bool ui_act_prev(const char *a, char *out, size_t sz)
{
    (void)a;
    uint8_t n = (uint8_t)((mfs_get_active_tile_index() + 2U) % 3U);
    bool ok = mfs_select_tile_index(n);
    snprintf(out, sz, "tile=%u", (unsigned)n);
    return ok;
}

static bool ui_act_tile(const char *a, char *out, size_t sz)
{
    int idx = parse_tile_arg(-1, a);
    if (idx >= 0 && mfs_select_tile_index((uint8_t)idx)) {
        snprintf(out, sz, "tile=%d", idx);
        return true;
    }
    snprintf(out, sz, "invalid tile");
    return false;
}

static bool ui_act_scan(const char *a, char *out, size_t sz)
{
    int32_t arg = -1;
    if (a && a[0] != '\0') {
        if (strcasecmp(a, "ON") == 0 || strcmp(a, "1") == 0) arg = 1;
        else if (strcasecmp(a, "OFF") == 0 || strcmp(a, "0") == 0) arg = 0;
        else { snprintf(out, sz, "usage: UI ACT SCAN [ON|OFF]"); return false; }
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_SCAN, arg);
    snprintf(out, sz, "scan=%s", is_scanning ? "ON" : "OFF");
    return ok;
}

static bool ui_act_mute(const char *a, char *out, size_t sz)
{
    int32_t arg = -1;
    if (a && a[0] != '\0') {
        if (strcasecmp(a, "ON") == 0 || strcasecmp(a, "MUTE") == 0 || strcmp(a, "1") == 0) arg = 1;
        else if (strcasecmp(a, "OFF") == 0 || strcasecmp(a, "UNMUTE") == 0 || strcmp(a, "0") == 0) arg = 0;
        else { snprintf(out, sz, "usage: UI ACT MUTE [ON|OFF]"); return false; }
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_MUTE, arg);
    snprintf(out, sz, "mute=%d", is_muted ? 1 : 0);
    return ok;
}

static bool ui_act_wave(const char *a, char *out, size_t sz)
{
    int32_t arg = -1;
    if (a && a[0] != '\0') {
        if (strcasecmp(a, "SQR") == 0 || strcmp(a, "0") == 0) arg = 0;
        else if (strcasecmp(a, "TRI") == 0 || strcmp(a, "1") == 0) arg = 1;
        else if (strcasecmp(a, "SIN") == 0 || strcmp(a, "2") == 0) arg = 2;
        else if (strcasecmp(a, "GCM") == 0 || strcmp(a, "3") == 0) arg = 3;
        else { snprintf(out, sz, "usage: UI ACT WAVE [SQR|TRI|SIN|GCM]"); return false; }
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_WAVE, arg);
    snprintf(out, sz, "wave=%s", wave_name_str(current_settings.audio_waveform));
    return ok;
}

static bool ui_act_tare(const char *a, char *out, size_t sz)
{
    int32_t arg = -1;
    if (a && a[0] != '\0') {
        if (strcasecmp(a, "RAW") == 0) arg = 0;
        else if (strcasecmp(a, "TARE") == 0) arg = 1;
        else if (strcasecmp(a, "AUTO") == 0) arg = 2;
        else { snprintf(out, sz, "usage: UI ACT TARE [RAW|TARE|AUTO]"); return false; }
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_TARE, arg);
    snprintf(out, sz, "tare=%s", tare_mode_str(mfs_get_tare_mode()));
    return ok;
}

static bool ui_act_cc(const char *a, char *out, size_t sz)
{
    int32_t arg = -1;
    if (a && a[0] != '\0') {
        int cc = atoi(a);
        if (cc != 200 && cc != 400 && cc != 800 && cc != 1600 && cc != 3200) {
            snprintf(out, sz, "usage: UI ACT CC [200|400|800|1600|3200]");
            return false;
        }
        arg = (int32_t)cc;
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_CC, arg);
    snprintf(out, sz, "cc=%u", (unsigned)current_settings.cycle_count);
    return ok;
}

static bool ui_act_log(const char *a, char *out, size_t sz)
{
    int32_t arg = -1;
    if (a && a[0] != '\0') {
        if (strcasecmp(a, "START") == 0 || strcasecmp(a, "ON") == 0) arg = 1;
        else if (strcasecmp(a, "STOP") == 0 || strcasecmp(a, "OFF") == 0) arg = 0;
        else { snprintf(out, sz, "usage: UI ACT LOG [START|STOP]"); return false; }
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_LOG, arg);
    snprintf(out, sz, "csv_log=%s", mfs_is_csv_logging() ? "ON" : "OFF");
    return ok;
}

static bool ui_act_diaglog(const char *a, char *out, size_t sz)
{
    int32_t arg = -1;
    if (a && a[0] != '\0') {
        if (strcasecmp(a, "ON") == 0 || strcasecmp(a, "START") == 0 || strcmp(a, "1") == 0) arg = 1;
        else if (strcasecmp(a, "OFF") == 0 || strcasecmp(a, "STOP") == 0 || strcmp(a, "0") == 0) arg = 0;
        else { snprintf(out, sz, "usage: UI ACT DIAGLOG [ON|OFF]"); return false; }
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_DIAGLOG, arg);
    snprintf(out, sz, "diag_log=%s", current_settings.enable_sd_session_log ? "ON" : "OFF");
    return ok;
}

static bool ui_act_cal(const char *a, char *out, size_t sz)
{
    int32_t arg = -1;
    if (a && a[0] != '\0') {
        if (strcasecmp(a, "START") == 0) arg = 1;
        else if (strcasecmp(a, "STOP") == 0) arg = 0;
        else { snprintf(out, sz, "usage: UI ACT CAL [START|STOP]"); return false; }
    }
    bool ok = mfs_queue_ui_action(MFS_UI_ACT_CAL, arg);
    snprintf(out, sz, "cal=%s", is_calibrating ? "CAPTURING" : "IDLE");
    return ok;
}

static bool ui_act_wifi(const char *a, char *out, size_t sz)
{
    (void)a;
    if (fic_web_portal_is_active() || fic_web_portal_is_starting()) {
        fic_web_portal_stop();
        snprintf(out, sz, "wifi=STOPPED");
        return true;
    }
    if (fic_web_portal_is_busy()) {
        snprintf(out, sz, "wifi=BUSY");
        return false;
    }
    fic_web_portal_start();
    snprintf(out, sz, "wifi=STARTING");
    return true;
}

static bool ui_act_shot(const char *a, char *out, size_t sz)
{
    (void)a;
    char p[96] = {0};
    uint32_t bytes = 0U;
    uint32_t ms = 0U;
    bool ok = mfs_request_shot_cb(p, sizeof(p), &bytes, &ms);
    snprintf(out, sz, ok ? "shot=%s bytes=%lu ms=%lu" : "shot failed",
             p, (unsigned long)bytes, (unsigned long)ms);
    return ok;
}

static const FicUiActionDef_t kMfsUiActions[] = {
    { "NEXT", "Next screen tile",                       ui_act_next },
    { "PREV", "Previous screen tile",                   ui_act_prev },
    { "TILE", "Jump to tile 0..2 or MAIN|SYS|CAL",      ui_act_tile },
    { "SCAN", "Toggle or set scanning [ON|OFF]",        ui_act_scan },
    { "MUTE", "Toggle or set audio mute [ON|OFF]",      ui_act_mute },
    { "WAVE", "Cycle or set audio waveform",            ui_act_wave },
    { "TARE", "Cycle or set RAW|TARE|AUTO mode",        ui_act_tare },
    { "CC",   "Cycle or set RM3100 cycle count",        ui_act_cc },
    { "LOG",     "Toggle or set CSV data log [START|STOP]", ui_act_log },
    { "DIAGLOG", "Toggle SD diagnostic session log [ON|OFF]", ui_act_diaglog },
    { "CAL",     "Start or stop on-wand calibration",      ui_act_cal },
    { "WIFI", "Toggle Wi-Fi Web Portal",                ui_act_wifi },
    { "SHOT", "Capture 24-bit BMP screenshot",          ui_act_shot },
};

extern "C" void mfs_diag_init_router(const MfsTaskHandles_t *tasks)
{
    if (tasks != nullptr) {
        s_tasks = *tasks;
    }

    FicCmdHooks_t h = {};
    h.app_id                 = MFS_APP_ID;
    h.fw_ver                 = MFS_FW_SEMVER;
    h.get_health_ext_json_cb = mfs_health_ext_json_cb;
    h.get_tasks_hwm_cb       = mfs_tasks_hwm_cb;
    h.select_tile_cb         = mfs_select_tile_cb;
    h.get_active_tile_cb     = mfs_get_active_tile_cb;
    h.request_shot_cb        = mfs_request_shot_cb;
    h.i2c_scan_cb            = mfs_i2c_scan_cb;
    h.list_dir_cb            = mfs_list_dir_cb;
    h.on_pre_reboot_cb       = mfs_on_pre_reboot_cb;
    h.on_remote_cmd_rx_cb    = mfs_on_remote_cmd_rx_cb;
    fic_cmd_init(&h);
    fic_cmd_register_ext(kMfsExtCmds, sizeof(kMfsExtCmds) / sizeof(kMfsExtCmds[0]));
    fic_ui_sim_register_actions(kMfsUiActions, sizeof(kMfsUiActions) / sizeof(kMfsUiActions[0]));
}

extern "C" void mfs_diag_poll_serial(void)
{
    fic_cmd_poll_serial(&Serial);
}
