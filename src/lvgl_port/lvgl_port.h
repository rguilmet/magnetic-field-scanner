#ifndef LVGL_PORT_H
#define LVGL_PORT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>
#include <lvgl.h>

typedef struct {
    float mag;
    float nt;
    float gradX;
    float gradY;
    float trueZ;
    float azimuth;
    float elevation;
    bool is_pin;
    bool tare_active;
    bool auto_tare_on;
    float battery_voltage;
    uint8_t battery_pct;
    bool battery_usb;
    bool battery_low_warn;
    bool battery_crit_warn;
    int cal_progress;
} UIData;

extern lv_obj_t * ui_date_label;
extern lv_obj_t * ui_time_label;

extern lv_obj_t * cal_progress_bar;
extern lv_obj_t * cal_status_label;
extern lv_obj_t * full_cal_btn;
extern lv_obj_t * full_cal_label;
extern lv_obj_t * main_tv;

void create_detector_ui(void);
void update_detector_ui(const UIData *data);
void update_wifi_ip_label(const char * ip_str);
void show_calibration_result_msg(bool success);
bool mfs_lvgl_lock(int timeout_ms);
void mfs_lvgl_unlock(void);

typedef enum {
    MFS_UI_ACT_NONE = 0,
    MFS_UI_ACT_SCAN,
    MFS_UI_ACT_MUTE,
    MFS_UI_ACT_WAVE,
    MFS_UI_ACT_TARE,
    MFS_UI_ACT_CC,
    MFS_UI_ACT_LOG,
    MFS_UI_ACT_DIAGLOG,
    MFS_UI_ACT_CAL,
    MFS_UI_ACT_VOL,
    MFS_UI_ACT_GAIN,
    MFS_UI_ACT_BRIGHT
} MfsUiAction_t;

uint8_t mfs_get_active_tile_index(void);
bool    mfs_select_tile_index(uint8_t idx);
bool    mfs_queue_ui_action(MfsUiAction_t act, int32_t arg);
int     mfs_get_tare_mode(void);
void    mfs_ui_service_tick(void);
void    mfs_ui_set_sd_space(bool mounted, uint32_t free_mb, uint32_t total_mb);

#ifdef __cplusplus
}
#endif

#endif
