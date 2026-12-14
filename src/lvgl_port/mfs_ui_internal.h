#ifndef MFS_UI_INTERNAL_H
#define MFS_UI_INTERNAL_H

#include "lvgl_port.h"

#ifdef __cplusplus
extern "C" {
#endif

extern lv_obj_t * mfs_title_label;
extern lv_obj_t * mfs_bg_arc_left;
extern lv_obj_t * mfs_bg_arc_right;
extern lv_obj_t * mfs_mag_arc;
extern lv_obj_t * mfs_compass_label_n;
extern lv_obj_t * mfs_compass_label_e;
extern lv_obj_t * mfs_compass_label_s;
extern lv_obj_t * mfs_compass_label_w;
extern lv_obj_t * mfs_compass_label_ne;
extern lv_obj_t * mfs_compass_label_se;
extern lv_obj_t * mfs_compass_label_sw;
extern lv_obj_t * mfs_compass_label_nw;
extern lv_obj_t * mfs_crosshair_dot;
extern lv_obj_t * mfs_mag_label;
extern lv_obj_t * mfs_declination_label;
extern lv_obj_t * mfs_elevation_label;
extern lv_obj_t * mfs_polarity_label;
extern lv_obj_t * mfs_nt_label;
extern lv_obj_t * mfs_scan_btn;
extern lv_obj_t * mfs_ip_label;
extern lv_obj_t * mfs_scan_label;
extern lv_obj_t * mfs_mute_btn;
extern lv_obj_t * mfs_mute_label;
extern lv_obj_t * mfs_wave_btn;
extern lv_obj_t * mfs_wave_label;
extern lv_obj_t * mfs_tare_btn;
extern lv_obj_t * mfs_tare_label;
extern lv_obj_t * mfs_wifi_btn;
extern lv_obj_t * mfs_wifi_label;
extern lv_obj_t * mfs_cc_label;
extern lv_obj_t * mfs_batt_label;
extern lv_obj_t * mfs_sd_label;
extern lv_obj_t * mfs_tile_main;
extern lv_obj_t * mfs_tile_sys;
extern lv_obj_t * mfs_tile_cal;
extern lv_obj_t * mfs_cc_btn;
extern lv_obj_t * mfs_log_btn;
extern lv_obj_t * mfs_log_label;
extern lv_obj_t * mfs_diag_log_btn;
extern lv_obj_t * mfs_diag_log_label;
extern lv_obj_t * mfs_bright_slider;
extern lv_obj_t * mfs_vol_slider;
extern lv_obj_t * mfs_gain_slider;
extern lv_obj_t * mfs_rem_border_frame;
extern lv_obj_t * mfs_rem_pill;
extern lv_obj_t * mfs_rem_pill_label;
extern lv_obj_t * mfs_bat_warn_banner;
extern lv_obj_t * mfs_bat_warn_label;
extern bool       mfs_is_calibrating;

void mfs_flush_pending_wifi_status(void);
void mfs_flush_pending_sd_label(void);
void mfs_drain_pending_ui_actions(void);
void mfs_update_rem_indicator(void);

#ifdef __cplusplus
}
#endif

#endif // MFS_UI_INTERNAL_H
