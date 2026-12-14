#include <stdio.h>
#include <Arduino.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <Field_Instrument_Core.h>
#include "../../user_config.h"
#include "../settings_manager/settings_manager.h"
#include "../data_logger/data_logger.h"
#include "../mfs_api.h"
#include "mfs_ui_internal.h"

extern void init_backlight_pwm(void);
extern void set_backlight_pwm(uint8_t brightness);
extern void start_on_wand_calibration(void);
extern void stop_on_wand_calibration(void);

lv_obj_t * mfs_title_label = NULL;
lv_obj_t * mfs_bg_arc_left = NULL;
lv_obj_t * mfs_bg_arc_right = NULL;
lv_obj_t * mfs_mag_arc = NULL;
lv_obj_t * mfs_compass_label_n = NULL;
lv_obj_t * mfs_compass_label_e = NULL;
lv_obj_t * mfs_compass_label_s = NULL;
lv_obj_t * mfs_compass_label_w = NULL;
lv_obj_t * mfs_compass_label_ne = NULL;
lv_obj_t * mfs_compass_label_se = NULL;
lv_obj_t * mfs_compass_label_sw = NULL;
lv_obj_t * mfs_compass_label_nw = NULL;
lv_obj_t * mfs_crosshair_dot = NULL;
lv_obj_t * mfs_mag_label = NULL;
lv_obj_t * mfs_declination_label = NULL;
lv_obj_t * mfs_elevation_label = NULL;
lv_obj_t * mfs_polarity_label = NULL;
lv_obj_t * mfs_nt_label = NULL;
lv_obj_t * mfs_scan_btn = NULL;
lv_obj_t * mfs_ip_label = NULL;
lv_obj_t * mfs_scan_label = NULL;
lv_obj_t * mfs_mute_btn = NULL;
lv_obj_t * mfs_mute_label = NULL;
lv_obj_t * mfs_wave_btn = NULL;
lv_obj_t * mfs_wave_label = NULL;
lv_obj_t * mfs_tare_btn = NULL;
lv_obj_t * mfs_tare_label = NULL;
lv_obj_t * mfs_wifi_btn = NULL;
lv_obj_t * mfs_wifi_label = NULL;
lv_obj_t * mfs_cc_label = NULL;
lv_obj_t * mfs_batt_label = NULL;
lv_obj_t * mfs_sd_label = NULL;
lv_obj_t * mfs_tile_main = NULL;
lv_obj_t * mfs_tile_sys = NULL;
lv_obj_t * mfs_tile_cal = NULL;
lv_obj_t * mfs_cc_btn = NULL;
lv_obj_t * mfs_log_btn = NULL;
lv_obj_t * mfs_log_label = NULL;
lv_obj_t * mfs_diag_log_btn = NULL;
lv_obj_t * mfs_diag_log_label = NULL;
lv_obj_t * mfs_bright_slider = NULL;
lv_obj_t * mfs_vol_slider = NULL;
lv_obj_t * mfs_gain_slider = NULL;
lv_obj_t * mfs_rem_border_frame = NULL;
lv_obj_t * mfs_rem_pill = NULL;
lv_obj_t * mfs_rem_pill_label = NULL;
lv_obj_t * mfs_bat_warn_banner = NULL;
lv_obj_t * mfs_bat_warn_label = NULL;

lv_obj_t * cal_progress_bar = NULL;
lv_obj_t * cal_status_label = NULL;
lv_obj_t * full_cal_btn = NULL;
lv_obj_t * full_cal_label = NULL;
lv_obj_t * ui_date_label = NULL;
lv_obj_t * ui_time_label = NULL;
lv_obj_t * main_tv = NULL;

static int main_tare_state = 0; // 0=RAW, 1=TARE, 2=AUTO
bool mfs_is_calibrating = false;
static lv_timer_t * cal_msg_timer = NULL;
static volatile uint8_t s_active_tile_col = 0;
static volatile int8_t  s_pending_tile_idx = -1;
static volatile int32_t s_pending_act = MFS_UI_ACT_NONE;
static volatile int32_t s_pending_act_arg = -1;

static void mark_settings_dirty(void) {
    last_settings_change_ms = millis();
    settings_dirty = true;
}

static void cal_msg_timer_cb(lv_timer_t * timer) {
    if (cal_status_label) {
        lv_label_set_text(cal_status_label, "Ready for Calibration");
        lv_obj_set_style_text_color(cal_status_label, lv_color_hex(0xffffff), LV_PART_MAIN);
    }
    if (cal_progress_bar) {
        lv_bar_set_value(cal_progress_bar, 0, LV_ANIM_OFF);
    }
    cal_msg_timer = NULL;
    lv_timer_del(timer);
}

static void update_cc_btn_color(lv_obj_t * btn, uint16_t cc) {
    if (!btn) return;
    lv_color_t color;
    if (cc <= 200) color = lv_color_hex(0x00FFFF); // Cyan
    else if (cc <= 400) color = lv_palette_main(LV_PALETTE_BLUE); // Default Blue
    else if (cc <= 800) color = lv_palette_main(LV_PALETTE_PURPLE); // Purple
    else if (cc <= 1600) color = lv_palette_main(LV_PALETTE_ORANGE); // Orange
    else color = lv_palette_main(LV_PALETTE_RED); // Red

    lv_obj_set_style_bg_color(btn, color, 0);
}

static void switch_to_tile_locked(uint8_t idx, lv_anim_enable_t anim) {
    if (!main_tv || idx >= 3U) return;
    lv_obj_t * tiles[3] = { mfs_tile_main, mfs_tile_sys, mfs_tile_cal };
    if (tiles[idx]) {
        if (idx != s_active_tile_col) {
            FIC_LOG_EVT(FIC_CAT_DISP, "tile=%u;src=CMD", (unsigned)idx);
        }
        s_active_tile_col = idx;
        lv_tileview_set_tile(main_tv, tiles[idx], anim);
        fic_device_life_note_tile(idx);
    }
}

uint8_t mfs_get_active_tile_index(void) {
    return s_active_tile_col;
}

bool mfs_select_tile_index(uint8_t idx) {
    if (idx >= 3U) return false;
    if (mfs_lvgl_lock(30)) {
        switch_to_tile_locked(idx, LV_ANIM_OFF);
        mfs_lvgl_unlock();
        return true;
    }
    s_pending_tile_idx = (int8_t)idx;
    for (int i = 0; i < 20 && s_pending_tile_idx >= 0; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return (s_active_tile_col == idx);
}

int mfs_get_tare_mode(void) {
    return main_tare_state;
}

static void main_tv_changed_cb(lv_event_t * e) {
    (void)e;
    if (!main_tv) return;
    lv_obj_t * act = lv_tileview_get_tile_active(main_tv);
    uint8_t col = s_active_tile_col;
    if (act == mfs_tile_main) col = 0;
    else if (act == mfs_tile_sys) col = 1;
    else if (act == mfs_tile_cal) col = 2;
    if (col != s_active_tile_col) {
        s_active_tile_col = col;
        fic_device_life_note_tile(col);
        FIC_LOG_EVT(FIC_CAT_DISP, "tile=%u;src=TOUCH", (unsigned)col);
    }
}

static void apply_vol_locked(int32_t vol) {
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    current_settings.volume = (uint8_t)vol;
    if (mfs_vol_slider && lv_slider_get_value(mfs_vol_slider) != vol) {
        lv_slider_set_value(mfs_vol_slider, vol, LV_ANIM_OFF);
    }
    mark_settings_dirty();
    set_audio_volume((int)vol);
}

static void apply_gain_locked(int32_t gain) {
    if (gain < 1) gain = 1;
    if (gain > 100) gain = 100;
    current_settings.audio_gain = (uint8_t)gain;
    if (mfs_gain_slider && lv_slider_get_value(mfs_gain_slider) != gain) {
        lv_slider_set_value(mfs_gain_slider, gain, LV_ANIM_OFF);
    }
    mark_settings_dirty();
    set_audio_gain((int)gain);
}

static void apply_bright_locked(int32_t percent) {
    if (percent < 1) percent = 1;
    if (percent > 100) percent = 100;
    int duty = 255 - (int)(percent * 255 / 100);
    if (duty > 240) duty = 240;
    if (duty < 0) duty = 0;
    set_backlight_pwm((uint8_t)duty);
    current_settings.brightness = (uint8_t)percent;
    if (mfs_bright_slider && lv_slider_get_value(mfs_bright_slider) != percent) {
        lv_slider_set_value(mfs_bright_slider, percent, LV_ANIM_OFF);
    }
    mark_settings_dirty();
}

static void apply_scan_locked(int32_t arg, const char *src) {
    if (!mfs_scan_btn || !mfs_scan_label) return;
    bool cur = lv_obj_has_state(mfs_scan_btn, LV_STATE_CHECKED);
    bool next = (arg < 0) ? !cur : (arg != 0);
    if (next) {
        lv_obj_add_state(mfs_scan_btn, LV_STATE_CHECKED);
        lv_label_set_text(mfs_scan_label, LV_SYMBOL_PLAY);
    } else {
        lv_obj_clear_state(mfs_scan_btn, LV_STATE_CHECKED);
        lv_label_set_text(mfs_scan_label, LV_SYMBOL_PAUSE);
    }
    toggle_scanning(next);
    FIC_LOG_EVT(FIC_CAT_APP0, "scan=%d;src=%s", next ? 1 : 0, src ? src : "UI");
}

static void apply_mute_locked(int32_t arg, const char *src) {
    if (!mfs_mute_btn || !mfs_mute_label) return;
    bool next = (arg < 0) ? !current_settings.is_muted : (arg != 0);
    current_settings.is_muted = next;
    if (next) {
        lv_obj_add_state(mfs_mute_btn, LV_STATE_CHECKED);
        lv_label_set_text(mfs_mute_label, LV_SYMBOL_MUTE);
    } else {
        lv_obj_clear_state(mfs_mute_btn, LV_STATE_CHECKED);
        lv_label_set_text(mfs_mute_label, LV_SYMBOL_VOLUME_MAX);
    }
    toggle_mute(next);
    mark_settings_dirty();
    FIC_LOG_EVT(FIC_CAT_APP3, "mute=%d;src=%s", next ? 1 : 0, src ? src : "UI");
}

static void apply_wave_locked(int32_t arg, const char *src) {
    uint8_t next = (arg < 0) ? (uint8_t)((current_settings.audio_waveform + 1U) % 4U) : (uint8_t)(arg % 4);
    current_settings.audio_waveform = next;
    if (mfs_wave_label) {
        if (next == 0) lv_label_set_text(mfs_wave_label, "SQR");
        else if (next == 1) lv_label_set_text(mfs_wave_label, "TRI");
        else if (next == 2) lv_label_set_text(mfs_wave_label, "SIN");
        else lv_label_set_text(mfs_wave_label, "GCM");
    }
    mark_settings_dirty();
    FIC_LOG_EVT(FIC_CAT_APP3, "wave=%u;src=%s", (unsigned)next, src ? src : "UI");
}

static void apply_tare_locked(int32_t arg, const char *src) {
    int next = (arg < 0) ? ((main_tare_state + 1) % 3) : (int)(arg % 3);
    if (next == 1) {
        current_settings.auto_tare_on = false;
        set_auto_tare(false);
        trigger_manual_tare();
        mark_settings_dirty();
        main_tare_state = 1;
        if (mfs_tare_label) lv_label_set_text(mfs_tare_label, "TARE");
        if (mfs_tare_btn) lv_obj_set_style_bg_color(mfs_tare_btn, lv_palette_main(LV_PALETTE_RED), 0);
    } else if (next == 2) {
        current_settings.auto_tare_on = true;
        set_auto_tare(true);
        mark_settings_dirty();
        main_tare_state = 2;
        if (mfs_tare_label) lv_label_set_text(mfs_tare_label, "AUTO");
        if (mfs_tare_btn) lv_obj_set_style_bg_color(mfs_tare_btn, lv_palette_main(LV_PALETTE_GREEN), 0);
    } else {
        current_settings.auto_tare_on = false;
        set_auto_tare(false);
        mark_settings_dirty();
        reset_tare();
        main_tare_state = 0;
        if (mfs_tare_label) lv_label_set_text(mfs_tare_label, "RAW");
        if (mfs_tare_btn) lv_obj_set_style_bg_color(mfs_tare_btn, lv_palette_main(LV_PALETTE_BLUE), 0);
    }
    FIC_LOG_EVT(FIC_CAT_APP1, "tare_mode=%d;src=%s", next, src ? src : "UI");
}

static void apply_cc_locked(int32_t arg, const char *src) {
    uint16_t c = current_settings.cycle_count;
    if (arg < 0) {
        if (c < 200) c = 200;
        else if (c == 200) c = 400;
        else if (c == 400) c = 800;
        else if (c == 800) c = 1600;
        else if (c == 1600) c = 3200;
        else c = 200;
    } else if (arg == 200 || arg == 400 || arg == 800 || arg == 1600 || arg == 3200) {
        c = (uint16_t)arg;
    } else {
        return;
    }
    current_settings.cycle_count = c;
    if (mfs_cc_label) {
        char buf[12];
        snprintf(buf, sizeof(buf), "%u", (unsigned int)c);
        lv_label_set_text(mfs_cc_label, buf);
    }
    update_cc_btn_color(mfs_cc_btn, c);
    mark_settings_dirty();
    set_rm3100_cycle_count(c);
    FIC_LOG_EVT(FIC_CAT_APP0, "cc_req=%u;src=%s", (unsigned)c, src ? src : "UI");
}

static void apply_log_locked(int32_t arg) {
    if (!mfs_log_btn || !mfs_log_label) return;
    bool cur = lv_obj_has_state(mfs_log_btn, LV_STATE_CHECKED);
    bool next = (arg < 0) ? !cur : (arg != 0);
    if (next) {
        lv_obj_add_state(mfs_log_btn, LV_STATE_CHECKED);
        start_logging();
        lv_label_set_text(mfs_log_label, "Stop Log");
    } else {
        lv_obj_clear_state(mfs_log_btn, LV_STATE_CHECKED);
        stop_logging();
        lv_label_set_text(mfs_log_label, "Start Log");
    }
}

static void apply_diag_log_locked(int32_t arg, const char *src) {
    (void)src;
    if (!mfs_diag_log_btn || !mfs_diag_log_label) return;
    bool cur = current_settings.enable_sd_session_log;
    bool next = (arg < 0) ? !cur : (arg != 0);
    if (next) {
        lv_obj_add_state(mfs_diag_log_btn, LV_STATE_CHECKED);
        lv_label_set_text(mfs_diag_log_label, "Diag Log: ON");
    } else {
        lv_obj_clear_state(mfs_diag_log_btn, LV_STATE_CHECKED);
        lv_label_set_text(mfs_diag_log_label, "Diag Log: OFF");
    }
    current_settings.enable_sd_session_log = next;
    mark_settings_dirty();
    mfs_request_sd_session_log(next);
}

static void apply_cal_locked(int32_t arg) {
    bool next = (arg < 0) ? !mfs_is_calibrating : (arg != 0);
    if (next == mfs_is_calibrating) return;
    if (next) {
        start_on_wand_calibration();
        mfs_is_calibrating = true;
        if (full_cal_btn && full_cal_label) {
            lv_obj_set_style_bg_color(full_cal_btn, lv_palette_main(LV_PALETTE_RED), 0);
            lv_label_set_text(full_cal_label, "STOP");
        }
        if (cal_status_label) {
            lv_label_set_text(cal_status_label, "Capturing Data: 0%");
            lv_obj_set_style_text_color(cal_status_label, lv_color_hex(0xffffff), LV_PART_MAIN);
        }
        if (cal_progress_bar) lv_bar_set_value(cal_progress_bar, 0, LV_ANIM_OFF);
    } else {
        stop_on_wand_calibration();
        mfs_is_calibrating = false;
        if (full_cal_btn && full_cal_label) {
            lv_obj_set_style_bg_color(full_cal_btn, lv_palette_main(LV_PALETTE_BLUE), 0);
            lv_label_set_text(full_cal_label, "Calibrate");
        }
        if (cal_status_label) {
            lv_label_set_text(cal_status_label, "Stopped");
            lv_obj_set_style_text_color(cal_status_label, lv_color_hex(0xffffff), LV_PART_MAIN);
        }
        if (cal_msg_timer) lv_timer_del(cal_msg_timer);
        cal_msg_timer = lv_timer_create(cal_msg_timer_cb, 3000, NULL);
    }
}

static void apply_ui_action_locked(MfsUiAction_t act, int32_t arg) {
    switch (act) {
        case MFS_UI_ACT_SCAN:   apply_scan_locked(arg, "CMD");   break;
        case MFS_UI_ACT_MUTE:   apply_mute_locked(arg, "CMD");   break;
        case MFS_UI_ACT_WAVE:   apply_wave_locked(arg, "CMD");   break;
        case MFS_UI_ACT_TARE:   apply_tare_locked(arg, "CMD");   break;
        case MFS_UI_ACT_CC:      apply_cc_locked(arg, "CMD");       break;
        case MFS_UI_ACT_LOG:     apply_log_locked(arg);             break;
        case MFS_UI_ACT_DIAGLOG: apply_diag_log_locked(arg, "CMD"); break;
        case MFS_UI_ACT_CAL:     apply_cal_locked(arg);             break;
        case MFS_UI_ACT_VOL:    apply_vol_locked(arg);           break;
        case MFS_UI_ACT_GAIN:   apply_gain_locked(arg);          break;
        case MFS_UI_ACT_BRIGHT: apply_bright_locked(arg);        break;
        default: break;
    }
}

bool mfs_queue_ui_action(MfsUiAction_t act, int32_t arg) {
    if (act == MFS_UI_ACT_NONE) return false;
    if (mfs_lvgl_lock(30)) {
        apply_ui_action_locked(act, arg);
        mfs_lvgl_unlock();
        return true;
    }
    s_pending_act_arg = arg;
    s_pending_act = (int32_t)act;
    for (int i = 0; i < 20 && s_pending_act != (int32_t)MFS_UI_ACT_NONE; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return (s_pending_act == (int32_t)MFS_UI_ACT_NONE);
}

void mfs_drain_pending_ui_actions(void) {
    int8_t pend_tile = s_pending_tile_idx;
    if (pend_tile >= 0 && pend_tile < 3) {
        switch_to_tile_locked((uint8_t)pend_tile, LV_ANIM_OFF);
        s_pending_tile_idx = -1;
    }
    int32_t pend_act = s_pending_act;
    if (pend_act != (int32_t)MFS_UI_ACT_NONE) {
        int32_t arg = s_pending_act_arg;
        apply_ui_action_locked((MfsUiAction_t)pend_act, arg);
        s_pending_act = (int32_t)MFS_UI_ACT_NONE;
    }
}

static void wifi_status_poll_timer_cb(lv_timer_t * timer) {
    (void)timer;
    static bool s_last_sd_active = false;
    static bool s_sd_sync_init = false;
    mfs_drain_pending_ui_actions();
    mfs_flush_pending_wifi_status();
    mfs_flush_pending_sd_label();
    mfs_update_rem_indicator();
    if (mfs_diag_log_btn && mfs_diag_log_label) {
        FicLogStats_t st;
        fic_log_ctrl_get_stats(&st);
        if (!s_sd_sync_init) {
            s_last_sd_active = current_settings.enable_sd_session_log;
            s_sd_sync_init = true;
        }
        if (st.sd_active != s_last_sd_active) {
            s_last_sd_active = st.sd_active;
            if (st.sd_active) {
                lv_obj_add_state(mfs_diag_log_btn, LV_STATE_CHECKED);
                lv_label_set_text(mfs_diag_log_label, "Diag Log: ON");
            } else {
                lv_obj_clear_state(mfs_diag_log_btn, LV_STATE_CHECKED);
                lv_label_set_text(mfs_diag_log_label, "Diag Log: OFF");
            }
        }
    }
}

static void vol_slider_event_cb(lv_event_t * e) {
    lv_obj_t * slider = (lv_obj_t *)lv_event_get_target(e);
    apply_vol_locked(lv_slider_get_value(slider));
}

static void gain_slider_event_cb(lv_event_t * e) {
    lv_obj_t * slider = (lv_obj_t *)lv_event_get_target(e);
    apply_gain_locked(lv_slider_get_value(slider));
}

static void scan_btn_event_cb(lv_event_t * e) {
    (void)e;
    bool next = !lv_obj_has_state(mfs_scan_btn, LV_STATE_CHECKED);
    apply_scan_locked(next ? 1 : 0, "UI");
}

static void wave_btn_event_cb(lv_event_t * e) {
    (void)e;
    apply_wave_locked(-1, "UI");
}

static void mute_btn_event_cb(lv_event_t * e) {
    (void)e;
    apply_mute_locked(-1, "UI");
}

static void cycle_count_event_cb(lv_event_t * e) {
    (void)e;
    apply_cc_locked(-1, "UI");
}

static void log_btn_event_cb(lv_event_t * e) {
    lv_obj_t * btn = (lv_obj_t *)lv_event_get_target(e);
    bool want = lv_obj_has_state(btn, LV_STATE_CHECKED);
    apply_log_locked(want ? 1 : 0);
}

static void diag_log_btn_event_cb(lv_event_t * e) {
    lv_obj_t * btn = (lv_obj_t *)lv_event_get_target(e);
    bool want = lv_obj_has_state(btn, LV_STATE_CHECKED);
    apply_diag_log_locked(want ? 1 : 0, "UI");
}

static void brightness_slider_cb(lv_event_t * e) {
    lv_obj_t * slider = (lv_obj_t *)lv_event_get_target(e);
    apply_bright_locked(lv_slider_get_value(slider));
}

static void wifi_btn_event_cb(lv_event_t * e) {
    lv_obj_t * btn = (lv_obj_t *)lv_event_get_target(e);
    lv_obj_t * label = (lv_obj_t *)lv_obj_get_child(btn, 0);
    if (lv_obj_has_state(btn, LV_STATE_CHECKED)) {
        lv_label_set_text(label, "Stop Wi-Fi");
        fic_web_portal_start();
    } else {
        lv_label_set_text(label, "Start Wi-Fi");
        fic_web_portal_stop();
    }
}

void show_calibration_result_msg(bool success) {
    if (mfs_lvgl_lock(-1)) {
        mfs_is_calibrating = false;
        if (full_cal_btn && full_cal_label) {
            lv_obj_set_style_bg_color(full_cal_btn, lv_palette_main(LV_PALETTE_BLUE), 0);
            lv_label_set_text(full_cal_label, "Calibrate");
        }
        if (cal_status_label) {
            if (success) {
                lv_label_set_text(cal_status_label, "Calibration Complete!");
                lv_obj_set_style_text_color(cal_status_label, lv_color_hex(0x00ff00), LV_PART_MAIN);
            } else {
                lv_label_set_text(cal_status_label, "Math Solver Failed!");
                lv_obj_set_style_text_color(cal_status_label, lv_color_hex(0xff0000), LV_PART_MAIN);
            }
        }

        if (cal_msg_timer) lv_timer_del(cal_msg_timer);
        cal_msg_timer = lv_timer_create(cal_msg_timer_cb, 4000, NULL);

        mfs_lvgl_unlock();
    }
}

static void main_tare_btn_event_cb(lv_event_t * e) {
    (void)e;
    apply_tare_locked(-1, "UI");
}

static void start_cal_event_cb(lv_event_t * e) {
    (void)e;
    apply_cal_locked(-1);
}

void create_detector_ui(void) {
    lv_obj_t * tv = lv_tileview_create(lv_screen_active());
    main_tv = tv;
    lv_obj_set_style_bg_color(tv, lv_color_hex(0x1a1a1a), LV_PART_MAIN);
    lv_obj_set_scrollbar_mode(tv, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(tv, main_tv_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

    // =====================================
    // Tile 1: Main Detector HUD
    // =====================================
    lv_obj_t * tile1 = lv_tileview_add_tile(tv, 0, 0, LV_DIR_RIGHT);
    mfs_tile_main = tile1;
    lv_obj_set_scrollbar_mode(tile1, LV_SCROLLBAR_MODE_OFF);

    mfs_title_label = lv_label_create(tile1);
    lv_label_set_text(mfs_title_label, "Magnetic Field\nScanner");
    lv_obj_set_style_text_color(mfs_title_label, lv_color_hex(0xffffff), LV_PART_MAIN);
    lv_obj_set_style_text_font(mfs_title_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_align(mfs_title_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(mfs_title_label, LV_ALIGN_TOP_MID, 0, 20);

    lv_obj_t * fw_label = lv_label_create(tile1);
    lv_label_set_text(fw_label, "FW: " MFS_FIRMWARE_VERSION);
    lv_obj_set_style_text_color(fw_label, lv_color_hex(0xaaaaaa), LV_PART_MAIN);
    lv_obj_set_style_text_font(fw_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(fw_label, LV_ALIGN_TOP_MID, 0, 60);

    // Background Arc (Left Half - Negative/South)
    mfs_bg_arc_left = lv_arc_create(tile1);
    lv_obj_set_size(mfs_bg_arc_left, 160, 160);
    lv_arc_set_rotation(mfs_bg_arc_left, 0);
    lv_arc_set_bg_angles(mfs_bg_arc_left, 90, 225); // Left side only
    lv_obj_align(mfs_bg_arc_left, LV_ALIGN_TOP_MID, 0, 110);
    lv_obj_set_style_arc_color(mfs_bg_arc_left, lv_color_hex(0x002266), LV_PART_MAIN);
    lv_obj_remove_style(mfs_bg_arc_left, NULL, LV_PART_KNOB);
    lv_obj_remove_style(mfs_bg_arc_left, NULL, LV_PART_INDICATOR);
    lv_obj_set_clickable(mfs_bg_arc_left, false);

    // Background Arc (Right Half - Positive/North)
    mfs_bg_arc_right = lv_arc_create(tile1);
    lv_obj_set_size(mfs_bg_arc_right, 160, 160);
    lv_arc_set_rotation(mfs_bg_arc_right, 0);
    lv_arc_set_bg_angles(mfs_bg_arc_right, 315, 90); // Right side only
    lv_obj_align(mfs_bg_arc_right, LV_ALIGN_TOP_MID, 0, 110);
    lv_obj_set_style_arc_color(mfs_bg_arc_right, lv_color_hex(0x660000), LV_PART_MAIN);
    lv_obj_remove_style(mfs_bg_arc_right, NULL, LV_PART_KNOB);
    lv_obj_remove_style(mfs_bg_arc_right, NULL, LV_PART_INDICATOR);
    lv_obj_set_clickable(mfs_bg_arc_right, false);

    // Main Active Arc
    mfs_mag_arc = lv_arc_create(tile1);
    lv_obj_set_size(mfs_mag_arc, 160, 160);
    lv_arc_set_rotation(mfs_mag_arc, 0);
    lv_arc_set_bg_angles(mfs_mag_arc, 315, 225);
    lv_arc_set_mode(mfs_mag_arc, LV_ARC_MODE_SYMMETRICAL);
    lv_obj_set_style_arc_opa(mfs_mag_arc, 0, LV_PART_MAIN);
    lv_arc_set_range(mfs_mag_arc, -5000, 5000);
    lv_arc_set_value(mfs_mag_arc, 0);
    lv_obj_align(mfs_mag_arc, LV_ALIGN_TOP_MID, 0, 110);
    lv_obj_remove_style(mfs_mag_arc, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(mfs_mag_arc, false);

    // Radar Grid Lines
    lv_obj_t * h_line = lv_obj_create(mfs_mag_arc);
    lv_obj_set_size(h_line, 140, 2);
    lv_obj_set_style_bg_color(h_line, lv_color_hex(0x004400), LV_PART_MAIN);
    lv_obj_set_style_border_width(h_line, 0, LV_PART_MAIN);
    lv_obj_center(h_line);

    lv_obj_t * v_line = lv_obj_create(mfs_mag_arc);
    lv_obj_set_size(v_line, 2, 140);
    lv_obj_set_style_bg_color(v_line, lv_color_hex(0x004400), LV_PART_MAIN);
    lv_obj_set_style_border_width(v_line, 0, LV_PART_MAIN);
    lv_obj_center(v_line);

    // Crosshair Dot
    mfs_crosshair_dot = lv_obj_create(mfs_mag_arc);
    lv_obj_set_size(mfs_crosshair_dot, 10, 10);
    lv_obj_set_style_radius(mfs_crosshair_dot, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(mfs_crosshair_dot, lv_color_hex(0x00ff00), LV_PART_MAIN);
    lv_obj_set_style_border_width(mfs_crosshair_dot, 0, LV_PART_MAIN);
    lv_obj_center(mfs_crosshair_dot);

    // Compass Labels (Minimap)
    mfs_compass_label_n = lv_label_create(mfs_mag_arc);
    lv_label_set_text(mfs_compass_label_n, "N");
    lv_obj_set_style_text_color(mfs_compass_label_n, lv_color_hex(0xff0000), 0);

    mfs_compass_label_e = lv_label_create(mfs_mag_arc);
    lv_label_set_text(mfs_compass_label_e, "E");
    lv_obj_set_style_text_color(mfs_compass_label_e, lv_color_hex(0xffffff), 0);

    mfs_compass_label_s = lv_label_create(mfs_mag_arc);
    lv_label_set_text(mfs_compass_label_s, "S");
    lv_obj_set_style_text_color(mfs_compass_label_s, lv_color_hex(0xffffff), 0);

    mfs_compass_label_w = lv_label_create(mfs_mag_arc);
    lv_label_set_text(mfs_compass_label_w, "W");
    lv_obj_set_style_text_color(mfs_compass_label_w, lv_color_hex(0xffffff), 0);

    // Intercardinal Ticks
    mfs_compass_label_ne = lv_label_create(mfs_mag_arc);
    lv_label_set_text(mfs_compass_label_ne, "NE");
    lv_obj_set_style_text_color(mfs_compass_label_ne, lv_color_hex(0x888888), 0);

    mfs_compass_label_se = lv_label_create(mfs_mag_arc);
    lv_label_set_text(mfs_compass_label_se, "SE");
    lv_obj_set_style_text_color(mfs_compass_label_se, lv_color_hex(0x888888), 0);

    mfs_compass_label_sw = lv_label_create(mfs_mag_arc);
    lv_label_set_text(mfs_compass_label_sw, "SW");
    lv_obj_set_style_text_color(mfs_compass_label_sw, lv_color_hex(0x888888), 0);

    mfs_compass_label_nw = lv_label_create(mfs_mag_arc);
    lv_label_set_text(mfs_compass_label_nw, "NW");
    lv_obj_set_style_text_color(mfs_compass_label_nw, lv_color_hex(0x888888), 0);

    mfs_declination_label = lv_label_create(tile1);
    lv_obj_set_style_text_color(mfs_declination_label, lv_color_hex(0x888888), 0);
    lv_obj_align(mfs_declination_label, LV_ALIGN_TOP_RIGHT, -5, 110);

    mfs_elevation_label = lv_label_create(tile1);
    lv_obj_set_style_text_color(mfs_elevation_label, lv_color_hex(0xffaa00), 0);
    lv_obj_align(mfs_elevation_label, LV_ALIGN_TOP_LEFT, 5, 110);

    // Huge Mag Label
    mfs_mag_label = lv_label_create(tile1);
    lv_obj_set_width(mfs_mag_label, 172);
    lv_obj_set_style_text_align(mfs_mag_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(mfs_mag_label, "0");
    lv_obj_set_style_text_color(mfs_mag_label, lv_color_hex(0xffffff), LV_PART_MAIN);
    lv_obj_set_style_text_font(mfs_mag_label, &lv_font_montserrat_36, LV_PART_MAIN);
    lv_obj_align(mfs_mag_label, LV_ALIGN_TOP_MID, 0, 280);

    // Medium nT Label
    mfs_nt_label = lv_label_create(tile1);
    lv_obj_set_width(mfs_nt_label, 172);
    lv_obj_set_style_text_align(mfs_nt_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(mfs_nt_label, "0.0 nT");
    lv_obj_set_style_text_color(mfs_nt_label, lv_color_hex(0xffffff), LV_PART_MAIN);
    lv_obj_set_style_text_font(mfs_nt_label, &lv_font_montserrat_24, LV_PART_MAIN);
    lv_obj_align(mfs_nt_label, LV_ALIGN_TOP_MID, 0, 340);

    // Polarity Label
    mfs_polarity_label = lv_label_create(tile1);
    lv_obj_set_width(mfs_polarity_label, 172);
    lv_obj_set_style_text_align(mfs_polarity_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(mfs_polarity_label, " ");
    lv_obj_set_style_text_color(mfs_polarity_label, lv_color_hex(0xffa500), LV_PART_MAIN);
    lv_obj_set_style_text_font(mfs_polarity_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(mfs_polarity_label, LV_ALIGN_TOP_MID, 0, 380);

    mfs_mute_btn = lv_button_create(tile1);
    lv_obj_set_size(mfs_mute_btn, 70, 50);
    lv_obj_align(mfs_mute_btn, LV_ALIGN_TOP_MID, -40, 420);
    lv_obj_add_event_cb(mfs_mute_btn, mute_btn_event_cb, LV_EVENT_CLICKED, NULL);
    mfs_mute_label = lv_label_create(mfs_mute_btn);
    if (current_settings.is_muted) {
        lv_obj_add_state(mfs_mute_btn, LV_STATE_CHECKED);
        lv_label_set_text(mfs_mute_label, LV_SYMBOL_MUTE);
    } else {
        lv_label_set_text(mfs_mute_label, LV_SYMBOL_VOLUME_MAX);
    }
    lv_obj_center(mfs_mute_label);

    mfs_wave_btn = lv_button_create(tile1);
    lv_obj_set_size(mfs_wave_btn, 70, 50);
    lv_obj_align(mfs_wave_btn, LV_ALIGN_TOP_MID, 40, 420);
    lv_obj_add_event_cb(mfs_wave_btn, wave_btn_event_cb, LV_EVENT_CLICKED, NULL);
    mfs_wave_label = lv_label_create(mfs_wave_btn);
    if (current_settings.audio_waveform == 0) lv_label_set_text(mfs_wave_label, "SQR");
    else if (current_settings.audio_waveform == 1) lv_label_set_text(mfs_wave_label, "TRI");
    else if (current_settings.audio_waveform == 2) lv_label_set_text(mfs_wave_label, "SIN");
    else lv_label_set_text(mfs_wave_label, "GCM");
    lv_obj_center(mfs_wave_label);

    mfs_scan_btn = lv_button_create(tile1);
    lv_obj_set_size(mfs_scan_btn, 70, 50);
    lv_obj_align(mfs_scan_btn, LV_ALIGN_TOP_MID, -40, 490);
    lv_obj_add_event_cb(mfs_scan_btn, scan_btn_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_state(mfs_scan_btn, LV_STATE_CHECKED);
    mfs_scan_label = lv_label_create(mfs_scan_btn);
    lv_label_set_text(mfs_scan_label, LV_SYMBOL_PLAY);
    lv_obj_center(mfs_scan_label);

    mfs_tare_btn = lv_button_create(tile1);
    lv_obj_set_size(mfs_tare_btn, 70, 50);
    lv_obj_align(mfs_tare_btn, LV_ALIGN_TOP_MID, 40, 490);
    lv_obj_add_event_cb(mfs_tare_btn, main_tare_btn_event_cb, LV_EVENT_CLICKED, NULL);
    mfs_tare_label = lv_label_create(mfs_tare_btn);
    if (current_settings.auto_tare_on) {
        main_tare_state = 2;
        lv_label_set_text(mfs_tare_label, "AUTO");
        lv_obj_set_style_bg_color(mfs_tare_btn, lv_palette_main(LV_PALETTE_GREEN), 0);
        set_auto_tare(true);
    } else {
        main_tare_state = 0;
        lv_label_set_text(mfs_tare_label, "RAW");
        lv_obj_set_style_bg_color(mfs_tare_btn, lv_palette_main(LV_PALETTE_BLUE), 0);
    }
    lv_obj_center(mfs_tare_label);

    // Date/Time Labels
    ui_date_label = lv_label_create(tile1);
    lv_obj_align(ui_date_label, LV_ALIGN_TOP_MID, 0, 560);
    lv_obj_set_style_text_color(ui_date_label, lv_color_hex(0xaaaaaa), 0);
    lv_obj_set_style_text_font(ui_date_label, &lv_font_montserrat_16, 0);
    lv_label_set_text(ui_date_label, "00/00/0000");

    ui_time_label = lv_label_create(tile1);
    lv_obj_align(ui_time_label, LV_ALIGN_TOP_MID, 0, 590);
    lv_obj_set_style_text_color(ui_time_label, lv_color_hex(0xaaaaaa), 0);
    lv_obj_set_style_text_font(ui_time_label, &lv_font_montserrat_16, 0);
    lv_label_set_text(ui_time_label, "00:00:00");

    // =====================================
    // Tile 2: Calibration & Tracking
    // =====================================
    lv_obj_t * tile2 = lv_tileview_add_tile(tv, 2, 0, LV_DIR_LEFT);
    mfs_tile_cal = tile2;
    lv_obj_set_scrollbar_mode(tile2, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t * cal_title = lv_label_create(tile2);
    lv_label_set_text(cal_title, "Calibration");
    lv_obj_set_style_text_align(cal_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(cal_title, lv_color_hex(0xffffff), LV_PART_MAIN);
    lv_obj_set_style_text_font(cal_title, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(cal_title, LV_ALIGN_TOP_MID, 0, 20);

    lv_obj_t * fw_label2 = lv_label_create(tile2);
    lv_label_set_text(fw_label2, "FW: " MFS_FIRMWARE_VERSION);
    lv_obj_set_style_text_color(fw_label2, lv_color_hex(0xaaaaaa), LV_PART_MAIN);
    lv_obj_set_style_text_font(fw_label2, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(fw_label2, LV_ALIGN_TOP_MID, 0, 60);

    cal_status_label = lv_label_create(tile2);
    lv_label_set_long_mode(cal_status_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(cal_status_label, 160);
    lv_obj_set_style_text_align(cal_status_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_label_set_text(cal_status_label, "Ready for Calibration");
    lv_obj_set_style_text_color(cal_status_label, lv_color_hex(0xffffff), LV_PART_MAIN);
    lv_obj_set_style_text_font(cal_status_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(cal_status_label, LV_ALIGN_TOP_MID, 0, 140);

    cal_progress_bar = lv_bar_create(tile2);
    lv_obj_set_size(cal_progress_bar, 140, 20);
    lv_obj_align(cal_progress_bar, LV_ALIGN_TOP_MID, 0, 215);
    lv_bar_set_range(cal_progress_bar, 0, 100);
    lv_bar_set_value(cal_progress_bar, 0, LV_ANIM_OFF);

    full_cal_btn = lv_button_create(tile2);
    lv_obj_set_size(full_cal_btn, 140, 50);
    lv_obj_align(full_cal_btn, LV_ALIGN_TOP_MID, 0, 250);
    lv_obj_set_style_bg_color(full_cal_btn, lv_palette_main(LV_PALETTE_BLUE), 0);
    full_cal_label = lv_label_create(full_cal_btn);
    lv_label_set_text(full_cal_label, "Calibrate");
    lv_obj_add_event_cb(full_cal_btn, start_cal_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_style_text_align(full_cal_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(full_cal_label);

    // =====================================
    // Tile 3: System, Hardware & Data
    // =====================================
    lv_obj_t * tile3 = lv_tileview_add_tile(tv, 1, 0, LV_DIR_LEFT | LV_DIR_RIGHT);
    mfs_tile_sys = tile3;
    lv_obj_set_scrollbar_mode(tile3, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t * sys_title = lv_label_create(tile3);
    mfs_batt_label = lv_label_create(tile3);
    lv_label_set_text(mfs_batt_label, "Bat: --.--V");
    lv_obj_set_style_text_color(mfs_batt_label, lv_color_hex(0xffaa00), LV_PART_MAIN);
    lv_obj_set_style_text_font(mfs_batt_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(mfs_batt_label, LV_ALIGN_TOP_MID, 0, 84);

    mfs_sd_label = lv_label_create(tile3);
    lv_label_set_text(mfs_sd_label, "SD: --");
    lv_obj_set_style_text_color(mfs_sd_label, lv_color_hex(0x94A3B8), LV_PART_MAIN);
    lv_obj_set_style_text_font(mfs_sd_label, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_align(mfs_sd_label, LV_ALIGN_TOP_MID, 0, 106);

    lv_label_set_text(sys_title, "System\n& Hardware");
    lv_obj_set_style_text_align(sys_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(sys_title, lv_color_hex(0xffffff), LV_PART_MAIN);
    lv_obj_set_style_text_font(sys_title, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(sys_title, LV_ALIGN_TOP_MID, 0, 18);

    lv_obj_t * fw_label3 = lv_label_create(tile3);
    lv_label_set_text(fw_label3, "FW: " MFS_FIRMWARE_VERSION);
    lv_obj_set_style_text_color(fw_label3, lv_color_hex(0xaaaaaa), LV_PART_MAIN);
    lv_obj_set_style_text_font(fw_label3, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(fw_label3, LV_ALIGN_TOP_MID, 0, 56);

    lv_obj_t * bright_label = lv_label_create(tile3);
    lv_label_set_text(bright_label, "Brightness");
    lv_obj_set_style_text_color(bright_label, lv_color_hex(0xffffff), LV_PART_MAIN);
    lv_obj_align(bright_label, LV_ALIGN_TOP_MID, 0, 130);

    mfs_bright_slider = lv_slider_create(tile3);
    lv_obj_set_width(mfs_bright_slider, 140);
    lv_obj_align(mfs_bright_slider, LV_ALIGN_TOP_MID, 0, 156);
    lv_slider_set_range(mfs_bright_slider, 1, 100);
    lv_slider_set_value(mfs_bright_slider, current_settings.brightness, LV_ANIM_OFF);
    lv_obj_add_event_cb(mfs_bright_slider, brightness_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t * vol_label = lv_label_create(tile3);
    lv_label_set_text(vol_label, "Volume");
    lv_obj_set_style_text_color(vol_label, lv_color_hex(0xffffff), LV_PART_MAIN);
    lv_obj_align(vol_label, LV_ALIGN_TOP_MID, 0, 190);

    mfs_vol_slider = lv_slider_create(tile3);
    lv_obj_set_width(mfs_vol_slider, 140);
    lv_obj_align(mfs_vol_slider, LV_ALIGN_TOP_MID, 0, 216);
    lv_slider_set_range(mfs_vol_slider, 0, 100);
    lv_slider_set_value(mfs_vol_slider, current_settings.volume, LV_ANIM_OFF);
    lv_obj_add_event_cb(mfs_vol_slider, vol_slider_event_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t * gain_label = lv_label_create(tile3);
    lv_label_set_text(gain_label, "Audio Gain");
    lv_obj_set_style_text_color(gain_label, lv_color_hex(0xffffff), LV_PART_MAIN);
    lv_obj_align(gain_label, LV_ALIGN_TOP_MID, 0, 250);

    mfs_gain_slider = lv_slider_create(tile3);
    lv_obj_set_width(mfs_gain_slider, 140);
    lv_obj_align(mfs_gain_slider, LV_ALIGN_TOP_MID, 0, 276);
    lv_slider_set_range(mfs_gain_slider, 1, 100);
    lv_slider_set_value(mfs_gain_slider, current_settings.audio_gain, LV_ANIM_OFF);
    lv_obj_add_event_cb(mfs_gain_slider, gain_slider_event_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t * roller_label = lv_label_create(tile3);
    lv_label_set_text(roller_label, "Cycle Counts");
    lv_obj_set_style_text_color(roller_label, lv_color_hex(0xffffff), LV_PART_MAIN);
    lv_obj_align(roller_label, LV_ALIGN_TOP_MID, 0, 312);

    mfs_cc_btn = lv_button_create(tile3);
    lv_obj_set_size(mfs_cc_btn, 140, 38);
    lv_obj_align(mfs_cc_btn, LV_ALIGN_TOP_MID, 0, 336);
    lv_obj_add_event_cb(mfs_cc_btn, cycle_count_event_cb, LV_EVENT_CLICKED, NULL);
    mfs_cc_label = lv_label_create(mfs_cc_btn);
    {
        char cc_buf[12];
        snprintf(cc_buf, sizeof(cc_buf), "%u", (unsigned int)current_settings.cycle_count);
        lv_label_set_text(mfs_cc_label, cc_buf);
    }
    lv_obj_center(mfs_cc_label);
    update_cc_btn_color(mfs_cc_btn, current_settings.cycle_count);

    mfs_log_btn = lv_button_create(tile3);
    lv_obj_set_size(mfs_log_btn, 140, 38);
    lv_obj_align(mfs_log_btn, LV_ALIGN_TOP_MID, 0, 390);
    lv_obj_set_checkable(mfs_log_btn, true);
    lv_obj_add_event_cb(mfs_log_btn, log_btn_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    mfs_log_label = lv_label_create(mfs_log_btn);
    lv_label_set_text(mfs_log_label, "Start Log");
    lv_obj_center(mfs_log_label);

    mfs_diag_log_btn = lv_button_create(tile3);
    lv_obj_set_size(mfs_diag_log_btn, 140, 38);
    lv_obj_align(mfs_diag_log_btn, LV_ALIGN_TOP_MID, 0, 442);
    lv_obj_set_checkable(mfs_diag_log_btn, true);
    lv_obj_add_event_cb(mfs_diag_log_btn, diag_log_btn_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    mfs_diag_log_label = lv_label_create(mfs_diag_log_btn);
    if (current_settings.enable_sd_session_log) {
        lv_obj_add_state(mfs_diag_log_btn, LV_STATE_CHECKED);
        lv_label_set_text(mfs_diag_log_label, "Diag Log: ON");
    } else {
        lv_label_set_text(mfs_diag_log_label, "Diag Log: OFF");
    }
    lv_obj_center(mfs_diag_log_label);

    mfs_wifi_btn = lv_button_create(tile3);
    lv_obj_set_size(mfs_wifi_btn, 140, 38);
    lv_obj_align(mfs_wifi_btn, LV_ALIGN_TOP_MID, 0, 494);
    lv_obj_set_checkable(mfs_wifi_btn, true);
    lv_obj_add_event_cb(mfs_wifi_btn, wifi_btn_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    mfs_wifi_label = lv_label_create(mfs_wifi_btn);
    if (fic_web_portal_is_active()) {
        lv_obj_add_state(mfs_wifi_btn, LV_STATE_CHECKED);
        lv_label_set_text(mfs_wifi_label, "Stop Wi-Fi");
    } else {
        lv_label_set_text(mfs_wifi_label, "Start Wi-Fi");
    }
    lv_obj_center(mfs_wifi_label);

    mfs_ip_label = lv_label_create(tile3);
    lv_label_set_text(mfs_ip_label, "IP: Disconnected");
    lv_obj_set_style_text_color(mfs_ip_label, lv_color_hex(0xffffff), LV_PART_MAIN);
    lv_obj_set_style_text_font(mfs_ip_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(mfs_ip_label, LV_ALIGN_TOP_MID, 0, 548);

    mfs_rem_border_frame = lv_obj_create(lv_layer_top());
    lv_obj_set_pos(mfs_rem_border_frame, 0, 0);
    lv_obj_set_size(mfs_rem_border_frame, MFS_LCD_H_RES, MFS_LCD_V_RES);
    lv_obj_set_style_bg_opa(mfs_rem_border_frame, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(mfs_rem_border_frame, lv_color_hex(0xE040FB), 0);
    lv_obj_set_style_border_width(mfs_rem_border_frame, 2, 0);
    lv_obj_set_style_radius(mfs_rem_border_frame, 0, 0);
    lv_obj_set_style_pad_all(mfs_rem_border_frame, 0, 0);
    lv_obj_set_scrollbar_mode(mfs_rem_border_frame, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(mfs_rem_border_frame, false);
    lv_obj_set_clickable(mfs_rem_border_frame, false);
    lv_obj_set_hidden(mfs_rem_border_frame, true);

    mfs_rem_pill = lv_obj_create(lv_layer_top());
    lv_obj_set_size(mfs_rem_pill, 38, 16);
    lv_obj_align(mfs_rem_pill, LV_ALIGN_TOP_RIGHT, -4, 3);
    lv_obj_set_style_bg_color(mfs_rem_pill, lv_color_hex(0xE040FB), 0);
    lv_obj_set_style_bg_opa(mfs_rem_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(mfs_rem_pill, 0, 0);
    lv_obj_set_style_radius(mfs_rem_pill, 4, 0);
    lv_obj_set_style_pad_all(mfs_rem_pill, 0, 0);
    lv_obj_set_scrollbar_mode(mfs_rem_pill, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(mfs_rem_pill, false);
    lv_obj_set_clickable(mfs_rem_pill, false);
    mfs_rem_pill_label = lv_label_create(mfs_rem_pill);
    lv_label_set_text(mfs_rem_pill_label, "REM");
    lv_obj_set_style_text_font(mfs_rem_pill_label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(mfs_rem_pill_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(mfs_rem_pill_label);
    lv_obj_set_hidden(mfs_rem_pill, true);

    mfs_bat_warn_banner = lv_obj_create(lv_layer_top());
    lv_obj_set_size(mfs_bat_warn_banner, 164, 22);
    lv_obj_align(mfs_bat_warn_banner, LV_ALIGN_TOP_MID, 0, 22);
    lv_obj_set_style_bg_color(mfs_bat_warn_banner, lv_color_hex(0xD97706), 0);
    lv_obj_set_style_bg_opa(mfs_bat_warn_banner, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(mfs_bat_warn_banner, 0, 0);
    lv_obj_set_style_radius(mfs_bat_warn_banner, 4, 0);
    lv_obj_set_style_pad_all(mfs_bat_warn_banner, 0, 0);
    lv_obj_set_scrollbar_mode(mfs_bat_warn_banner, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(mfs_bat_warn_banner, false);
    lv_obj_set_clickable(mfs_bat_warn_banner, false);
    mfs_bat_warn_label = lv_label_create(mfs_bat_warn_banner);
    lv_label_set_text(mfs_bat_warn_label, "LOW BAT");
    lv_obj_set_style_text_font(mfs_bat_warn_label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(mfs_bat_warn_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(mfs_bat_warn_label);
    lv_obj_set_hidden(mfs_bat_warn_banner, true);

    lv_timer_create(wifi_status_poll_timer_cb, 250, NULL);

    // Apply loaded settings to hardware on boot
    int duty = 255 - (current_settings.brightness * 255 / 100);
    if (duty > 240) duty = 240;
    if (duty < 0) duty = 0;
    set_backlight_pwm((uint8_t)duty);

    toggle_mute(current_settings.is_muted);
    set_audio_volume(current_settings.volume);
    set_audio_gain(current_settings.audio_gain);
    set_rm3100_cycle_count(current_settings.cycle_count);
}
