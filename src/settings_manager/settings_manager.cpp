#include "settings_manager.h"
#include <ArduinoJson.h>
#include <SD.h>
#include <FFat.h>
#include <Field_Instrument_Core.h>

extern SemaphoreHandle_t log_mux;

fs::FS& get_active_fs() {
    if (sd_card_mounted) {
        return SD;
    }
    return FFat;
}

CalibrationConfig cal_config = {
    {24.10f, -9.20f, -32.84f},
    {{0.9890f, 0.0214f, -0.1652f}, {-0.0385f, 1.0030f, 0.0006f}, {0.1710f, -0.0272f, 0.9793f}},
    {59.28f, 80.59f, -11.78f},
    {{1.0163f, -0.0080f, 0.0049f}, {-0.0080f, 0.9941f, 0.0048f}, {0.0049f, 0.0048f, 0.9902f}},
    60.0f,
    {0.0f, 0.0f, 0.0f}
};

struct SystemSettings current_settings = {
    0,      // minutesOffsetToUTC
    50,     // brightness
    50,     // volume
    50,     // audio_gain
    200,    // cycle_count
    false,  // is_muted
    false,  // auto_tare_on
    40.0f,  // audio_base_freq
    2500.0f,// audio_max_freq
    20.0f,  // audio_min_range_nT
    0,      // audio_waveform (0=Square)
    "Your_SSID",      // wifi_ssid
    "Your_PASSWORD",  // wifi_password
    false,            // enable_serial_logging
    "UTC",            // timezone_label
    0.0f,             // mag_declination_deg
    false,            // remote_cmd_enabled
    "",               // remote_cmd_token
    1.0f,             // bat_cal_factor
    3000U,            // battery_capacity_mah
    false             // enable_sd_session_log
};

volatile bool settings_dirty = false;
volatile uint32_t last_settings_change_ms = 0;

static void apply_settings_doc(const JsonDocument &doc) {
    if (!doc["minutesOffsetToUTC"].isNull()) current_settings.minutesOffsetToUTC = doc["minutesOffsetToUTC"];
    if (!doc["brightness"].isNull()) current_settings.brightness = doc["brightness"];
    if (!doc["volume"].isNull()) current_settings.volume = doc["volume"];
    if (!doc["audio_gain"].isNull()) current_settings.audio_gain = doc["audio_gain"];
    if (!doc["cycle_count"].isNull()) current_settings.cycle_count = doc["cycle_count"];
    if (!doc["is_muted"].isNull()) current_settings.is_muted = doc["is_muted"];
    if (!doc["auto_tare_on"].isNull()) current_settings.auto_tare_on = doc["auto_tare_on"];
    if (!doc["audio_base_freq"].isNull()) current_settings.audio_base_freq = doc["audio_base_freq"];
    if (!doc["audio_max_freq"].isNull()) current_settings.audio_max_freq = doc["audio_max_freq"];
    if (!doc["audio_min_range_nT"].isNull()) current_settings.audio_min_range_nT = doc["audio_min_range_nT"];
    if (!doc["audio_waveform"].isNull()) current_settings.audio_waveform = doc["audio_waveform"];
    if (!doc["wifi_ssid"].isNull()) {
        strncpy(current_settings.wifi_ssid, doc["wifi_ssid"] | "", sizeof(current_settings.wifi_ssid) - 1);
        current_settings.wifi_ssid[sizeof(current_settings.wifi_ssid) - 1] = '\0';
    }
    if (!doc["wifi_password"].isNull()) {
        strncpy(current_settings.wifi_password, doc["wifi_password"] | "", sizeof(current_settings.wifi_password) - 1);
        current_settings.wifi_password[sizeof(current_settings.wifi_password) - 1] = '\0';
    }
    if (!doc["enable_serial_logging"].isNull()) current_settings.enable_serial_logging = doc["enable_serial_logging"];
    const char *tz = doc["timezonelabel"] | (doc["timezone_label"] | (const char *)NULL);
    if (tz != NULL) {
        strncpy(current_settings.timezone_label, tz, sizeof(current_settings.timezone_label) - 1);
        current_settings.timezone_label[sizeof(current_settings.timezone_label) - 1] = '\0';
    }
    if (!doc["mag_declination_deg"].isNull()) current_settings.mag_declination_deg = doc["mag_declination_deg"];
    if (doc["remote_cmd_enabled"].is<bool>()) current_settings.remote_cmd_enabled = doc["remote_cmd_enabled"].as<bool>();
    if (doc["remote_cmd_token"].is<const char *>()) {
        strncpy(current_settings.remote_cmd_token, doc["remote_cmd_token"].as<const char *>(), sizeof(current_settings.remote_cmd_token) - 1U);
        current_settings.remote_cmd_token[sizeof(current_settings.remote_cmd_token) - 1U] = '\0';
    }
    if (!doc["bat_cal_factor"].isNull()) {
        float cal = doc["bat_cal_factor"].as<float>();
        if (cal < 0.70f) cal = 0.70f;
        if (cal > 1.30f) cal = 1.30f;
        current_settings.bat_cal_factor = cal;
    }
    if (!doc["battery_capacity_mah"].isNull()) {
        long mah = doc["battery_capacity_mah"].as<long>();
        if (mah < 200L) mah = 200L;
        if (mah > 20000L) mah = 20000L;
        current_settings.battery_capacity_mah = (uint16_t)mah;
    }
    if (doc["enable_sd_session_log"].is<bool>()) {
        current_settings.enable_sd_session_log = doc["enable_sd_session_log"].as<bool>();
    }
}

extern "C" void load_settings(void) {
    if (log_mux) xSemaphoreTake(log_mux, portMAX_DELAY);
    JsonDocument doc;
    bool loaded = false;
    if (sd_card_mounted) {
        loaded = fic_json_load_with_recovery(SD, "/settings.json", "/settings.json.bak", "/settings.json.tmp", doc, NULL);
    }
    if (!loaded) {
        loaded = fic_json_load_with_recovery(FFat, "/settings.json", "/settings.json.bak", "/settings.json.tmp", doc, NULL);
        if (loaded && sd_card_mounted) {
            FIC_LOG_EVT(FIC_CAT_STOR, "settings_src=FFAT_FALLBACK");
        }
    }
    if (log_mux) xSemaphoreGive(log_mux);

    if (!loaded) {
        FIC_LOG_EVT(FIC_CAT_STOR, "settings_src=DEFAULTS");
        fic_log_ctrl_set_tz(current_settings.minutesOffsetToUTC, current_settings.timezone_label);
        return;
    }
    apply_settings_doc(doc);
    fic_log_ctrl_set_tz(current_settings.minutesOffsetToUTC, current_settings.timezone_label);
}

extern "C" void save_settings(void) {
    JsonDocument doc;
    doc["minutesOffsetToUTC"] = current_settings.minutesOffsetToUTC;
    doc["brightness"] = current_settings.brightness;
    doc["volume"] = current_settings.volume;
    doc["audio_gain"] = current_settings.audio_gain;
    doc["cycle_count"] = current_settings.cycle_count;
    doc["is_muted"] = current_settings.is_muted;
    doc["auto_tare_on"] = current_settings.auto_tare_on;
    doc["audio_base_freq"] = current_settings.audio_base_freq;
    doc["audio_max_freq"] = current_settings.audio_max_freq;
    doc["audio_min_range_nT"] = current_settings.audio_min_range_nT;
    doc["audio_waveform"] = current_settings.audio_waveform;
    doc["wifi_ssid"] = current_settings.wifi_ssid;
    doc["wifi_password"] = current_settings.wifi_password;
    doc["enable_serial_logging"] = current_settings.enable_serial_logging;
    doc["timezonelabel"] = current_settings.timezone_label;
    doc["mag_declination_deg"] = current_settings.mag_declination_deg;
    doc["remote_cmd_enabled"] = current_settings.remote_cmd_enabled;
    doc["remote_cmd_token"] = current_settings.remote_cmd_token;
    doc["bat_cal_factor"] = current_settings.bat_cal_factor;
    doc["battery_capacity_mah"] = current_settings.battery_capacity_mah;
    doc["enable_sd_session_log"] = current_settings.enable_sd_session_log;

    String output;
    serializeJson(doc, output);

    if (log_mux) xSemaphoreTake(log_mux, portMAX_DELAY);
    bool sd_ok = false;
    if (sd_card_mounted) {
        sd_ok = fic_json_write_atomic(SD, "/settings.json", "/settings.json.bak", "/settings.json.tmp", output, NULL);
    }
    // Mirror to FFat so internal storage always retains latest settings
    fic_json_write_atomic(FFat, "/settings.json", "/settings.json.bak", "/settings.json.tmp", output, NULL);
    if (log_mux) xSemaphoreGive(log_mux);

    if (sd_card_mounted && sd_ok) {
        FIC_LOG_EVT(FIC_CAT_STOR, "settings_save=SD");
    } else {
        FIC_LOG_EVT(FIC_CAT_STOR, "settings_save=FFAT");
    }
}

extern "C" void init_wifi_logger(void) {
    if (log_mux == NULL) {
        log_mux = xSemaphoreCreateMutex();
    }
    fic_fs_set_mutex(log_mux);
    load_settings();
}

extern "C" void load_calibration(void) {
    if (log_mux) xSemaphoreTake(log_mux, portMAX_DELAY);
    JsonDocument doc;
    bool loaded = false;
    if (sd_card_mounted) {
        loaded = fic_json_load_with_recovery(SD, "/calibration.json", "/calibration.json.bak", "/calibration.json.tmp", doc, NULL);
    }
    if (!loaded) {
        loaded = fic_json_load_with_recovery(FFat, "/calibration.json", "/calibration.json.bak", "/calibration.json.tmp", doc, NULL);
        if (loaded && sd_card_mounted) {
            FIC_LOG_EVT(FIC_CAT_STOR, "cal_src=FFAT_FALLBACK");
        }
    }
    if (log_mux) xSemaphoreGive(log_mux);

    if (!loaded) {
        FIC_LOG_EVT(FIC_CAT_STOR, "cal_src=DEFAULTS");
        return;
    }

    if (doc["ref_hard"].is<JsonArray>()) {
        JsonArray arr = doc["ref_hard"].as<JsonArray>();
        for (int i = 0; i < 3; i++) cal_config.ref_hard[i] = arr[i];
    }
    if (doc["ref_soft"].is<JsonArray>()) {
        JsonArray arr = doc["ref_soft"].as<JsonArray>();
        for (int i = 0; i < 3; i++) {
            JsonArray row = arr[i].as<JsonArray>();
            for (int j = 0; j < 3; j++) cal_config.ref_soft[i][j] = row[j];
        }
    }
    if (doc["tip_hard"].is<JsonArray>()) {
        JsonArray arr = doc["tip_hard"].as<JsonArray>();
        for (int i = 0; i < 3; i++) cal_config.tip_hard[i] = arr[i];
    }
    if (doc["gyr_offset"].is<JsonArray>()) {
        JsonArray arr = doc["gyr_offset"].as<JsonArray>();
        for (int i = 0; i < 3; i++) cal_config.gyr_offset[i] = arr[i];
    }
    if (doc["tip_soft"].is<JsonArray>()) {
        JsonArray arr = doc["tip_soft"].as<JsonArray>();
        for (int i = 0; i < 3; i++) {
            JsonArray row = arr[i].as<JsonArray>();
            for (int j = 0; j < 3; j++) cal_config.tip_soft[i][j] = row[j];
        }
    }
    if (!doc["imu_rotation_deg"].isNull()) {
        cal_config.imu_rotation_deg = doc["imu_rotation_deg"];
    }
}

extern "C" void save_calibration(float ref_hard[3], float ref_soft[3][3], float tip_hard[3], float tip_soft[3][3]) {
    JsonDocument doc;
    doc["calibration_type"] = "Magneto 1.2";
    doc["calibration_date_ms"] = millis();

    extern void get_formatted_timestamp(char* buffer, size_t max_len, bool include_ms);
    char time_str[64];
    get_formatted_timestamp(time_str, sizeof(time_str), false);
    doc["calibration_date"] = time_str;
    doc["matrix_version"] = "2.0";

    JsonArray rh = doc["ref_hard"].to<JsonArray>();
    for (int i = 0; i < 3; i++) rh.add(ref_hard[i]);

    JsonArray rs = doc["ref_soft"].to<JsonArray>();
    for (int i = 0; i < 3; i++) {
        JsonArray row = rs.add<JsonArray>();
        for (int j = 0; j < 3; j++) row.add(ref_soft[i][j]);
    }

    JsonArray th = doc["tip_hard"].to<JsonArray>();
    for (int i = 0; i < 3; i++) th.add(tip_hard[i]);

    doc["tip_soft_note"] = "Matrix includes Kabsch rotational alignment to match the Reference sensor.";

    JsonArray go = doc["gyr_offset"].to<JsonArray>();
    for (int i = 0; i < 3; i++) go.add(cal_config.gyr_offset[i]);

    JsonArray ts = doc["tip_soft"].to<JsonArray>();
    for (int i = 0; i < 3; i++) {
        JsonArray row = ts.add<JsonArray>();
        for (int j = 0; j < 3; j++) row.add(tip_soft[i][j]);
    }

    doc["imu_rotation_deg"] = cal_config.imu_rotation_deg;

    String output;
    serializeJson(doc, output);

    if (log_mux) xSemaphoreTake(log_mux, portMAX_DELAY);
    bool wrote = false;
    if (sd_card_mounted) {
        wrote = fic_json_write_atomic(SD, "/calibration.json", "/calibration.json.bak", "/calibration.json.tmp", output, NULL);
    }
    if (fic_json_write_atomic(FFat, "/calibration.json", "/calibration.json.bak", "/calibration.json.tmp", output, NULL)) {
        wrote = true;
    }
    if (log_mux) xSemaphoreGive(log_mux);

    if (wrote) {
        FIC_LOG_EVT(FIC_CAT_STOR, "cal_save=OK");
    } else {
        FIC_LOG_FLT(FIC_LVL_WARN, FIC_CAT_STOR, "err=CAL_SAVE_FAIL");
    }
}

extern "C" bool settings_is_remote_cmd_enabled(void) {
    return current_settings.remote_cmd_enabled;
}

extern "C" bool settings_get_remote_cmd_token(char *token_out, size_t token_sz) {
    if (token_out == nullptr || token_sz == 0U) {
        return false;
    }
    snprintf(token_out, token_sz, "%s", current_settings.remote_cmd_token);
    return (token_out[0] != '\0');
}
