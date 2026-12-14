#ifndef SETTINGS_MANAGER_H
#define SETTINGS_MANAGER_H
#include <Arduino.h>
struct CalibrationConfig { float tip_hard[3]; float tip_soft[3][3]; float ref_hard[3]; float ref_soft[3][3]; float imu_rotation_deg; float gyr_offset[3]; };
struct SystemSettings { int16_t minutesOffsetToUTC; uint8_t brightness; uint8_t volume; uint8_t audio_gain; uint16_t cycle_count; bool is_muted; bool auto_tare_on; float audio_base_freq; float audio_max_freq; float audio_min_range_nT; uint8_t audio_waveform; char wifi_ssid[33]; char wifi_password[65]; bool enable_serial_logging; char timezone_label[16]; float mag_declination_deg; bool remote_cmd_enabled; char remote_cmd_token[64]; float bat_cal_factor; uint16_t battery_capacity_mah; bool enable_sd_session_log; };
extern struct CalibrationConfig cal_config;
extern struct SystemSettings current_settings;
extern volatile bool settings_dirty;
extern volatile uint32_t last_settings_change_ms;
extern bool sd_card_mounted;
#ifdef __cplusplus
extern "C" {
#endif
void load_settings(void);
void save_settings(void);
void load_calibration(void);
void save_calibration(float ref_hard[3], float ref_soft[3][3], float tip_hard[3], float tip_soft[3][3]);
void init_wifi_logger(void);
bool settings_is_remote_cmd_enabled(void);
bool settings_get_remote_cmd_token(char *token_out, size_t token_sz);
#ifdef __cplusplus
}
#endif
#endif


