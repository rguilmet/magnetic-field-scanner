# Plan 1: Field_Instrument_Core v1.3.2 Generalized Observability, FICLOG L1 & Remote Control (`v6.1.0`)

> [!NOTE]
> **Status:** COMPLETE (`v6.1.0`, Verified on `COM7` & `ci_compile_all.ps1 -Target All` December 13, 2026)  
> **Document Version:** `1.1.0`  
> **Target Release:** `Magnetic_Field_Scanner v6.1.0` (`v6.0.1 -> v6.1.0`, `Field_Instrument_Core >= v1.3.2`)  
> **Completed Reference Templates:** `RTK_Rover v0.15.2` (`COM3` verified, Plan 4) | `Differential_Pressure_Meter v0.2.1` (`COM5` verified)  
> **Bench Target:** `COM7` (Waveshare ESP32-S3-Touch-LCD-3.49 v3, `172 x 640` portrait QSPI LCD, SPI MicroSD + FFat)  
> **Core Specification:** [`../../../libraries/Field_Instrument_Core/docs/fic_observability_remote_control.md`](../../../libraries/Field_Instrument_Core/docs/fic_observability_remote_control.md) (**Spec `v1.1`**)

---

## 1. Executive Summary, Baseline Audit (`v6.0.1`) & Bench Lessons

### 1.1 Architectural Objective
Migrate `Magnetic_Field_Scanner` (`v6.0.1 -> v6.1.0`) onto `Field_Instrument_Core v1.3.2` generalized observability (`FICLOG L1`), three-layer Birth & Life forensics (`fic_device_life`), transport-agnostic CLI/HTTP command routing (`fic_cmd_router`), virtual UI action/touch simulation (`fic_ui_sim`), on-screen `REM` armed indicator, `60 s` aggregated KPIs (`FIC_LOG_AGG`), and VFS-backed SD Free/Total capacity reporting via `fic_fs_get_space_bytes("/sdcard", ...)`.

This completes the three-instrument rollout (`DPM` -> `RTK_Rover` -> `MFS`) onto one uniform structured logging, telemetry, and remote-control contract for automated regression testing, AI-assisted diagnostics, and bench/field troubleshooting.

### 1.2 Baseline Audit Findings (`Magnetic_Field_Scanner v6.0.1`)
1. **Resource Headroom (`v6.0.1` Baseline):** Flash `~52%`, static `DRAM0` `~16-17%` (`~55 KB`, large margin under the `<= 25%` / `80 KB` gate), internal free heap `~162 KB`. No BLE stack (Wi-Fi Portal only, auto-started on boot via `fic_web_portal_start()`).
2. **USB-CDC Truncation Hazard (`Magnetic_Field_Scanner.ino:724`):** Currently calls `Serial.setTxTimeoutMs(0)`, which drops/truncates ESP32-S3 USB-HWCDC writes `> 256 B` (`HEALTH`, `LIFE`, `HELP`, `LOGDUMP`, `LS`).
3. **Loop & Task Stack Margins (`Magnetic_Field_Scanner.ino:534, 919-922`):**
   * Missing `SET_LOOP_TASK_STACK_SIZE(10 * 1024)` (still on default `8 KB` `loopTask` stack).
   * `task_audio_alert` (`"AudioTask"`, Priority `4`, `4,096 B` stack) allocates `int16_t stream_buf[1024]` (`2,048 B`) on the stack; `task_sensor_read` (`"SensorTask"`, `4,096 B`) calls `log_data()` with `char buffer[512]` + `char ts[64]`; `task_battery_monitor` (`"BatteryTask"`) has `2,048 B`. All task handles must be captured and audited via `STACK` (`>= 1,024 B` HWM gate).
4. **Caller-Stack `mfs_printf` & Unstructured `Serial.print*` (`Magnetic_Field_Scanner.ino:50-58`):** `mfs_printf()` currently allocates `char buf[256]` on caller stacks instead of zero-stack `fic_log_ctrl_vwrite_raw(fmt, args)`, and ~30 diagnostic `Serial.print*` calls across `.ino`, `settings_manager.cpp`, `data_logger.cpp`, and `SensorFusion.cpp` bypass `FICLOG L1`.
5. **High-Rate Raw CSV Stream Flood on USB Serial (`data_logger.cpp:280-288`, `settings_manager.cpp:39`):**
   * `current_settings.enable_serial_logging` defaults to `true` in `settings_manager.cpp` (conflicting with `settings.json` `false`), flooding `75-150 Hz` raw CSV onto USB-CDC when no `settings.json` is present.
   * Even when `false`, `log_data()` unconditionally dumps the first 10 raw CSV frames on boot. Both corrupt `FICLOG L1` + `fic_debug_cli.py` parsing and violate the FIC Three-Class Data Model.
6. **SPI SD VFS Mountpoint Mismatch (`"/sd"` vs `"/sdcard"`) & Missing Capacity Query (`Magnetic_Field_Scanner.ino:799-815, 836, 852`):**
   * `SD.begin(MFS_PIN_SD_CS, SPI, 4000000)` defaults the VFS mountpoint to `"/sd"` (and `sd_h.vfs_mount_path` / `wcfg.primary_vfs_path` pass `"/sd"`). Mounting explicitly at `"/sdcard"` aligns MFS with `RTK_Rover` and `DPM` so `fic_fs_get_space_bytes("/sdcard", &tot_b, &free_b)` works cleanly.
   * Also fix line `804`: if `SD.cardType() == CARD_NONE`, clear `sd_card_mounted = false` instead of leaving it `true`.
7. **`DisplayTask` Indefinite Block & Missing Tile Tracking (`Magnetic_Field_Scanner.ino:519`, `mfs_ui_create.c:297, 496, 540`):**
   * `task_display_update` blocks on `xQueueReceive(gradientQueue, &ui_data, portMAX_DELAY)`, starving UI updates, `REM` status, and pending remote actions whenever `is_scanning == false` or RM3100 `DRDY` times out on the bench.
   * `lv_tileview` tile columns are `col 0 = Main Detector HUD`, `col 1 = System & Hardware`, `col 2 = Calibration` (note: created in order `tile1 (0,0)`, `tile2 (2,0)`, `tile3 (1,0)` in `mfs_ui_create.c`), with no `LV_EVENT_VALUE_CHANGED` tracker or `fic_device_life_note_tile()` updates.
8. **Critical Battery Power Latch Order (`Magnetic_Field_Scanner.ino:727-751`):** `I2C0` init and `TCA9554` `MFS_EXIO_PIN_SYS_EN = 1` MUST remain at the very top of `setup()` (before any `3000 ms` `Serial` wait or NVS/logger work) so battery users do not have to hold the power button.
9. **Narrow Portrait `172 x 640` UI Layout & Auto-Start Wi-Fi Portal (`Magnetic_Field_Scanner.ino:874`):**
   * No shared top status bar exists; each tile starts its title at `y = 20`, leaving `y = 0..19` open on `lv_layer_top()` for a compact non-clickable top-right `REM` pill (`~38 x 16 px`) plus a `2 px` magenta (`#E040FB`) perimeter frame.
   * Tile 1 (`System & Hardware`) has open vertical space at `y = 114` between `mfs_batt_label` (`y = 90`) and `bright_label` (`y = 140`) for an `mfs_sd_label` (`SD: Free/Total`).
   * Because MFS auto-starts `fic_web_portal_start()` on boot, `remote_cmd_enabled` MUST default to `false` so boot-time HTTP stays read-only (`GET /api/health` -> `200`, `POST /api/cmd` -> `403`, `REM` frame/pill hidden) until explicitly enabled in `/settings.json`.
10. **Minor Redundancies & Hygiene:** `setup()` calls `load_settings()` twice (`init_wifi_logger()` line `817` + line `818`); `wcfg.on_set_time_cb` calls `fic_rtc_set_time` directly (missing `fic_log_ctrl_note_clock_sync("NTP")`); `take_screenshot_to_sd()` passes `free_kb_cb = nullptr`; empty leftover `src/esp_codec_dev/.vscode` directory remains from `v6.0.0`.

### 1.3 Mandatory `RTK_Rover v0.15.x` Bench Lessons Incorporated
1. **Bounded USB-CDC TX Timeout (`Serial.setTxTimeoutMs(20)`):** Replace `Serial.setTxTimeoutMs(0)` at the top of `setup()` so multi-line CLI/JSON responses (`> 256 B`) never truncate on ESP32-S3 USB-HWCDC while remaining bounded and non-blocking on battery disconnect.
2. **`10 KB` `loopTask` Stack + Real Audio/Task HWM Lookup (`"FicAudio"` Lesson):** Declare `SET_LOOP_TASK_STACK_SIZE(10 * 1024);` at file scope in `Magnetic_Field_Scanner.ino` for `fic_cmd_poll_serial()` + `fic_web_portal_handle()` + `fic_log_ctrl_flush()` + `ArduinoJson` persistence. In `RTK_Rover` v0.15.0, querying `"RoverAudio"` instead of Core's `"FicAudio"` caused `audio=0`; in MFS, audio runs in its own continuous synthesizer task `"AudioTask"` (not `fic_audio_beeper`), so save explicit `TaskHandle_t` handles for `SensorTask`, `AudioTask`, `DisplayTask`, `BatteryTask`, and `mfs_button_pwr_task`, look up `"LVGL"` (and fallback `"FicAudio"` if `"AudioTask"` handle is ever null), and verify every task HWM `>= 1,024 B` (increasing `AudioTask` stack from `4,096` to `6,144 B` if `stream_buf[1024]` leaves `< 1,024 B`).
3. **Priority-2 UI Pending-Action Dispatch:** Never block Priority-1 `loop()` CLI/HTTP handlers on `mfs_lvgl_lock(-1)` against Priority-3 `LVGL` / Priority-2 `DisplayTask`. Post tile switches (`s_pending_tile_idx`) and UI widget/control actions (`s_pending_ui_action`) into volatile slots drained by Priority-2 `DisplayTask` under `mfs_lvgl_lock()`, and change `task_display_update`'s `xQueueReceive(gradientQueue, &ui_data, pdMS_TO_TICKS(50))` (never `portMAX_DELAY`) so UI actions, Wi-Fi status, and `REM` border/pill updates drain within `<= 50 ms` even when `is_scanning == false` or `DRDY` is idle.
4. **VFS-Backed SD Free/Total via `fic_fs_get_space_bytes("/sdcard", ...)`:** Mount SPI SD explicitly at `"/sdcard"` (`SD.begin(MFS_PIN_SD_CS, SPI, 4000000, "/sdcard")`, setting `sd_h.vfs_mount_path = "/sdcard"` and `wcfg.primary_vfs_path = "/sdcard"`) and query SD capacity strictly via `Field_Instrument_Core v1.3.2` `fic_fs_get_space_bytes("/sdcard", &tot_b, &free_b)` (`esp_vfs_fat_info`) rather than `SD.totalBytes()`/`SD.usedBytes()` (or `SD_MMC.totalBytes()`/`usedBytes()`), feeding boot logs, `sd_free_mb_cb` (`64 MB` pause guard), `HEALTH`/`STATUS`, `take_screenshot_to_sd()` `free_kb_cb`, and Tile 1 SD Free/Total UI.

### 1.4 Mandatory Pre-Flight Reading List (Workspace Relative Paths)
1. **Rules & Continuity:** `AGENTS.md`, `Magnetic_Field_Scanner/GEMINI.md`, `Magnetic_Field_Scanner/.agents/session_handoff.md`
2. **Core Specification:** `libraries/Field_Instrument_Core/docs/fic_observability_remote_control.md` (`v1.1` & Section 7 Adoption Checklist)
3. **Reference Implementations (`v1.3.2`):**
   * `RTK_Rover/src/diag/rover_diag.{h,cpp}`
   * `RTK_Rover/src/lvgl_port/{ui_header_nav.c,ui_overlays.c,ui_tile0_guidance.c}`
   * `RTK_Rover/RTK_Rover.ino` (`v0.15.2` early-boot, `SET_LOOP_TASK_STACK_SIZE`, `Serial.setTxTimeoutMs(20)`, `FIC_LOG_AGG`)
4. **MFS Baseline Targets (`v6.0.1`):**
   * `Magnetic_Field_Scanner/Magnetic_Field_Scanner.ino` and `Magnetic_Field_Scanner/user_config.h`
   * `Magnetic_Field_Scanner/src/settings_manager/settings_manager.{h,cpp}`
   * `Magnetic_Field_Scanner/src/data_logger/data_logger.{h,cpp}`
   * `Magnetic_Field_Scanner/src/lvgl_port/{lvgl_port.h,mfs_ui_internal.h,mfs_ui_create.c,mfs_ui_update.c}`
   * `Magnetic_Field_Scanner/src/mfs_api.h` and `Magnetic_Field_Scanner/src/sensor_fusion/SensorFusion.cpp`

---

## 2. Phased Implementation Roadmap

### 2.0 Orchestrator Model & Effort Checkpoint Protocol
* **Starting Tier:** Start **Phase 1.1** on **`Orchestrator Neon (High)`** (`gemini-4-neon` planner + `gemini-4-hydrogen` executor).
* **Phase-Transition Switch Checkpoints:** At the end of **Phase 1.3** (before starting **Phase 1.4**), **stop calling tools**, print the `[MODEL / EFFORT CHECKPOINT]` banner recommending `Orchestrator Neon (Medium)` (or `claude-sonnet-5-5`), and wait for user confirmation before continuing.
* **2-Strike Escalation Rule:** If any build, stack/heap gate, or live `COM7` check fails twice during a `Medium` or `claude-sonnet-5-5` phase, halt execution and print a reverse `[MODEL / EFFORT CHECKPOINT]` banner recommending `Orchestrator Neon (High)` -- or **`Orchestrator Carbon`** / **`Orchestrator Opus`** if `Orchestrator Neon (High)` stalls twice on an RTOS/I2C/memory/UI fault.

---

### Phase 1.1 -- Early-Boot Identity, Battery-Latch-Safe `fic_log_ctrl`, SD `"/sdcard"` Mount & UTC Alignment
**Model / Effort:** `Orchestrator Neon (High)` (`gemini-4-neon`) | **Escalate (2-strike):** `Orchestrator Carbon` or `Orchestrator Opus` (SYS_EN power-latch timing, zero-stack `va_list` logging, SPI SD `"/sdcard"` VFS alignment, UTC sync paths)  
**Primary Targets:** `user_config.h`, `Magnetic_Field_Scanner.ino`, new `src/diag/mfs_diag.{h,cpp}`, `src/data_logger/data_logger.cpp`, `src/sensor_fusion/SensorFusion.cpp`, `src/settings_manager/settings_manager.cpp`

1. **Version & Identity Defines (`user_config.h`):**
   * Bump `MFS_FIRMWARE_VERSION` to `"v6.1.0"`, define `MFS_APP_ID "MFS"` and `MFS_FW_SEMVER "6.1.0"`, and add `SET_LOOP_TASK_STACK_SIZE(10 * 1024);` at file scope in `Magnetic_Field_Scanner.ino`.
2. **Battery-Latch-Safe Stage-1 Early Boot (`Magnetic_Field_Scanner.ino` `setup()`):**
   * Start with `Serial.begin(921600); Serial.setTxTimeoutMs(20);` (Bench Lesson #1) and `pinMode(0, INPUT_PULLUP);`.
   * **Immediately** initialize `I2C0` (`fic_i2c_init_from_board(&s_board_cfg)`) and latch `TCA9554` `MFS_EXIO_PIN_SYS_EN = 1` (`< 5 ms`, before any `Serial` wait).
   * After the `3000 ms` USB-CDC wait, call:
     * `fic_device_life_init(MFS_APP_ID, MFS_FW_SEMVER);`
     * `fic_device_life_set_defer_nvs(true);` (zero NVS Flash stalls during live RM3100/ES8311 audio streaming)
     * `mfs_diag_early_init();` (configures `FicLogCtrlCfg_t` with `32 KB` PSRAM history ring + `32 KB` PSRAM SD ring, attaches `&Serial`, sets `sd_free_mb_cb`, maps `FIC_CAT_APP0..APP5`: `APP0="RM3100"`, `APP1="FUSION"`, `APP2="CAL"`, `APP3="AUDIO"`, `APP4="CSV"`, `APP5="PWR"`)
     * `fic_device_life_emit_boot_records();`
     * Bind `fic_i2c_set_log_callback(mfs_printf);`.
3. **Zero-Stack `mfs_printf` & Structured Diagnostic Logging:**
   * Replace the `char buf[256]` stack buffer inside `mfs_printf()` with direct `va_list` forwarding to `fic_log_ctrl_vwrite_raw(fmt, args)` (with `Serial` fallback only before `fic_log_ctrl_early_init()`).
   * Route diagnostic `Serial.print*` calls in `Magnetic_Field_Scanner.ino`, `settings_manager.cpp`, `data_logger.cpp`, and `SensorFusion.cpp` through `FIC_LOG_EVT` / `FIC_LOG_FLT` / `FIC_LOG_RL` / `mfs_printf`.
   * **Raw CSV Console Guard (`data_logger.cpp`, `settings_manager.cpp`):** Change default `current_settings.enable_serial_logging` from `true` to `false` and remove the 10-line unconditional boot CSV burst when `enable_serial_logging == false` so `FICLOG L1` + `fic_debug_cli.py` is never flooded. Preserve opt-in raw CSV streaming when `enable_serial_logging == true` and preserve Class-3 SD CSV files (`/log_*.csv`, `/calibration_*.csv`) untouched.
4. **SPI SD `"/sdcard"` Mount, `fic_fs_get_space_bytes` & SD Session Activation:**
   * Mount SPI SD at `"/sdcard"` via `SD.begin(MFS_PIN_SD_CS, SPI, 4000000, "/sdcard")`, fix `CARD_NONE` to clear `sd_card_mounted = false`, and update `sd_h.vfs_mount_path = "/sdcard"` and `wcfg.primary_vfs_path = "/sdcard"`.
   * Add `mfs_sd_get_space_bytes(uint64_t *tot_out, uint64_t *free_out)` delegating strictly to `fic_fs_get_space_bytes("/sdcard", tot_out, free_out)` (Bench Lesson #4). Wire `mfs_sd_free_mb_cb` to `fic_log_ctrl` (`64 MB` pause guard) and `mfs_shot_free_kb_cb` to `take_screenshot_to_sd()`.
   * Remove duplicate `load_settings()` call at `setup()` line `818` (keep single load inside `init_wifi_logger()`), call `fic_log_ctrl_set_tz(current_settings.minutesOffsetToUTC, current_settings.timezone_label)` on load/change, and activate SD session logging strictly when `sd_card_mounted` via `fic_log_ctrl_activate_sd("/logs")` (zero continuous `FFat` logging).
5. **Canonical UTC Alignment (Both MFS Clock Sync Paths):**
   * **Boot `"RTC"` sync:** After `fic_rtc_init()` + `load_settings()`, call `fic_rtc_get_time()`; if `year >= 2025` and `time(NULL) >= 1735689600L`, call `fic_log_ctrl_note_clock_sync("RTC")` and `fic_device_life_note_utc_valid((uint32_t)time(NULL))`.
   * **Wi-Fi `"NTP"` sync:** Wrap `wcfg.on_set_time_cb` in `mfs_on_ntp_set_time_cb()` calling `fic_rtc_set_time(...)`, `fic_log_ctrl_note_clock_sync("NTP")`, and `fic_device_life_note_utc_valid((uint32_t)time(NULL))`.
   * Call `fic_log_ctrl_flush()` and `fic_log_ctrl_tick()` on Priority-1 `loop()`.

---

### Phase 1.2 -- Birth & Life Forensics (`fic_device_life`), `settings.json` Remote Keys & Portal Guardrails
**Model / Effort:** `Orchestrator Neon (High)` (`gemini-4-neon`) | **Escalate (2-strike):** `Orchestrator Carbon` or `Orchestrator Opus` (lifecycle forensics, auto-start portal security guardrails, screenshot/calibration instrumentation)  
**Primary Targets:** `Magnetic_Field_Scanner.ino`, `src/settings_manager/settings_manager.{h,cpp}`, `settings.json`, `src/data_logger/data_logger.cpp`

1. **Lifecycle & Forensic Instrumentation (`fic_device_life`):**
   * Record `I2C0`/`I2C1` hardware genealogy mask via `fic_device_life_note_i2c_mask(hw_mask)` after bus probe:
     `bit0=TCA9554(0x20)`, `bit1=PCF85063(0x51)`, `bit2=QMI8658(0x6B)`, `bit3=ES8311(0x18)`, `bit4=RM3100_TIP(0x23)`, `bit5=RM3100_REF(0x21)`, `bit6=RM3100_NEAR(0x22)`, `bit7=TOUCH(0x3B)`.
   * Call `fic_device_life_note_phase("RUN")` at the end of `setup()`, plus transient phase tags `"CAL"` (during on-wand calibration), `"SHOT"` (around screenshot capture), and `"WIFI"` (while portal is starting/active if desired, or keep `"CAL"`/`"SHOT"`/`"RUN"` cleanly prioritized since Wi-Fi auto-starts on boot).
   * Call `fic_device_life_tick_runtime(now_ms / 1000U, dram_free)` once per `1 s` on `loop()`, `fic_device_life_note_tile(active_tile_col)` on tile changes, `fic_device_life_note_calibration((uint32_t)time(NULL), "RM3100_3K")` on `process_calibration_file()` success, `fic_device_life_note_shot()` + `FIC_LOG_EVT(FIC_CAT_DISP, ...)` on `take_screenshot_to_sd()` success (`330,294 B` for `172 x 640 x 3 + 54`), `fic_device_life_note_rec()` on `start_logging()`, and `fic_device_life_note_fault()` on RM3100 lockup/DRDY timeout (`FIC_LOG_RL` rate-limited).
2. **Settings Schema & Auto-Start Portal Remote-Control Guardrails (`settings_manager.{h,cpp}`, `settings.json`):**
   * Add `bool remote_cmd_enabled` (default `false`) and `char remote_cmd_token[64]` (default `""`) to `SystemSettings`, `apply_settings_doc()`, `save_settings()`, and sample `settings.json`.
   * Wire `is_remote_cmd_enabled_cb`, `get_remote_cmd_token_cb`, and `on_remote_cmd_rx_cb` in `FicWebPortalCfg_t` (relying on Core's `fic_web_portal_diag_register()` for `GET /api/health` and `POST /api/cmd`).
   * **CRITICAL SECURITY GUARDRAIL:** Because MFS auto-starts Wi-Fi on boot, `remote_cmd_enabled` MUST default to `false` (leaving `POST /api/cmd` -> `HTTP 403` and `REM` hidden unless explicitly enabled), and `remote_cmd_token` MUST never be printed in plaintext logs (auto-redacted by `FICLOG L1`).
   * On `/upload` of `settings.json` in `mfs_web_file_uploaded_cb()`, also call `fic_log_ctrl_set_tz(current_settings.minutesOffsetToUTC, current_settings.timezone_label)`.

---

### Phase 1.3 -- Portrait `172x640` `REM` Indicator, Priority-2 UI Pending-Action Dispatch, `fic_cmd_router` & `fic_ui_sim`
**Model / Effort:** `Orchestrator Neon (High)` (`gemini-4-neon`) | **Escalate (2-strike):** `Orchestrator Carbon` or `Orchestrator Opus` (LVGL 9 `LV_USE_FLOAT = 0` top-layer overlay on `172 x 640`, Priority-2 non-blocking pending-action dispatch, CLI router + virtual UI actions)  
**Primary Targets:** `src/lvgl_port/{lvgl_port.h,mfs_ui_internal.h,mfs_ui_create.c,mfs_ui_update.c}`, `src/diag/mfs_diag.{h,cpp}`, `Magnetic_Field_Scanner.ino`

1. **Portrait `172 x 640` On-Screen `REM` Armed Indicator (`mfs_ui_create.c`, `mfs_ui_update.c`):**
   * Create two non-clickable `lv_layer_top()` widgets (honoring `LV_USE_FLOAT = 0`):
     1. **`mfs_rem_border_frame`:** `172 x 640` transparent container with `2 px` magenta (`#E040FB`) border, hidden unless `fic_web_portal_is_remote_cmd_armed()` is `true`.
     2. **`mfs_rem_pill` + label `"REM"`:** Compact `38 x 16 px` pill aligned `LV_ALIGN_TOP_RIGHT (-4, 3)` (`montserrat_12`/`14` white bold on `#E040FB`, flashing `#FFFFFF` / bright magenta for `400 ms` on `mfs_note_remote_cmd_rx()`), positioned cleanly above all `y = 20` tile titles.
2. **Tile Tracking & Priority-2 Pending-Action Dispatch (Bench Lesson #3):**
   * Store `tile_main` (`col 0`), `tile_sys` (`col 1`), `tile_cal` (`col 2`) handles and `volatile uint8_t active_tile_col = 0`, attach `LV_EVENT_VALUE_CHANGED` on `main_tv` -> updates `active_tile_col` and calls `fic_device_life_note_tile(active_tile_col)`.
   * Add volatile pending slots (`s_pending_tile_idx`, `s_pending_ui_action`, `s_pending_ui_arg`) plus `mfs_select_tile_index(uint8_t idx)` and `mfs_queue_ui_action(...)` matching `RTK_Rover`'s non-blocking pattern: try `mfs_lvgl_lock(30)` or enqueue and wait up to `20 x 20 ms` for Priority-2 `DisplayTask` to drain.
   * Change `task_display_update` (`Magnetic_Field_Scanner.ino:519`) from `xQueueReceive(gradientQueue, &ui_data, portMAX_DELAY)` to `xQueueReceive(gradientQueue, &ui_data, pdMS_TO_TICKS(50))`, calling `mfs_ui_service_tick()` on timeout so pending tile switches, UI actions, Wi-Fi status, and `REM` border/pill updates ALWAYS drain within `<= 50 ms` even when `is_scanning == false` or `DRDY` times out.
3. **Command Router (`fic_cmd_router`) & Virtual UI Control (`fic_ui_sim`) in `src/diag/mfs_diag.{h,cpp}`:**
   * Initialize `fic_cmd_init(&hooks)` with:
     * `get_health_ext_json_cb`: JSON object reporting `nt`, `mag`, `trueZ`, `az`, `el`, `pin`, `cc`, `scan`, `tare`, `auto_tare`, `mute`, `vol`, `gain`, `wave`, `cal`, `csv_log`, `bat_v`, `sd`, `sd_free_mb`, `sd_tot_mb`, `wifi`, `ap`, `rem`, `slew_drops`, `drdy_to`.
     * `get_tasks_hwm_cb`: Reports real high-water marks for `loop`, `lvgl`, `sensor`, `display`, `audio` (from saved `"AudioTask"` handle, falling back to `xTaskGetHandle("FicAudio")`), `batt`, and `pwr`.
     * `select_tile_cb` (`0..2`, `MAIN`/`HUD`/`DETECT`, `SYS`/`HW`/`SET`, `CAL`), `get_active_tile_cb`, `request_shot_cb` (returns path, `330294 B`, elapsed ms), `i2c_scan_cb` (`I2C0`: `TCA 0x20`, `RTC 0x51`, `IMU 0x6B`, `ES 0x18`, `TIP 0x23`, `REF 0x21`, `NEAR 0x22`), `list_dir_cb` (`/`, `/logs`, `/screenshots` under `log_mux`), `on_pre_reboot_cb` (stops CSV logging, flushes `settings_dirty`, commits `fic_device_life_commit_nvs()`, flushes `fic_log_ctrl_flush()`), `on_remote_cmd_rx_cb`.
   * Register Flash-resident MFS extension commands (`fic_cmd_register_ext`): `STATUS`, `MAG`, `CC [200|400|800|1600|3200]`, `SCAN [ON|OFF]`, `TARE [RAW|TARE|AUTO]`, `AUDIO [MUTE|UNMUTE|VOL|GAIN|WAVE]`, `LOG [START|STOP]`, `CSVSTREAM [ON|OFF]`, `WIFI [ON|OFF]`, `TILE <0..2|name>`.
   * Register logical UI actions (`fic_ui_sim_register_actions`): `NEXT`, `PREV`, `TILE`, `SCAN`, `MUTE`, `WAVE`, `TARE`, `CC`, `LOG`, `CAL [START|STOP]`, `WIFI`, `SHOT` (all widget mutations routed through Priority-2 pending dispatch!).
   * Poll `fic_cmd_poll_serial(&Serial)` and `fic_cmd_tick()` on Priority-1 `loop()`. (Note: MFS has no `#define Serial` macro override.)

> [!IMPORTANT]
> **`[MODEL / EFFORT CHECKPOINT -- High -> Medium / Sonnet]`**  
> Upon completing Phase 1.3, **stop calling tools** and print the following banner in chat, waiting for the user's reply before starting Phase 1.4:
> ```text
> ================================================================
> [MODEL / EFFORT CHECKPOINT] Phase 1.3 complete.
> Recommended setting for Phases 1.4-1.5:
>   Orchestrator Neon (Medium) (or claude-sonnet-5-5)
> Switch the model/effort picker now if desired, then reply "proceed".
> ================================================================
> ```

---

### Phase 1.4 -- Tile 1 SD Free/Total UI, Legacy Cleanup & Stack/Resource Gates
**Model / Effort:** `Orchestrator Neon (Medium)` (or `claude-sonnet-5-5`) | **Escalate (2-strike):** `Orchestrator Neon (High)` -> `Orchestrator Carbon` / `Orchestrator Opus` *(pause with a reverse `[MODEL / EFFORT CHECKPOINT]` banner if any task stack or `DRAM0` audit hits regressions)*  
**Primary Targets:** `src/lvgl_port/{mfs_ui_internal.h,mfs_ui_create.c,mfs_ui_update.c}`, `Magnetic_Field_Scanner.ino`, `src/esp_codec_dev/`

1. **Tile 1 (`System & Hardware`) SD Free/Total Capacity Display:**
   * Add `mfs_sd_label` at `LV_ALIGN_TOP_MID, 0, 114` (`montserrat_14`, `#94A3B8`) between `mfs_batt_label` (`y = 90`) and `bright_label` (`y = 140`).
   * Refresh cached `sd_free_mb` / `sd_total_mb` via `fic_fs_get_space_bytes("/sdcard", &tot_b, &free_b)` at boot and every `10 s` on Priority-1 `loop()` (never calling VFS inside LVGL callbacks or `DisplayTask`), rendering `"SD: 14.2/14.8GB"` (or `"SD: <N>/<M>MB"` when `< 1 GB`, or `"SD: NONE (FFat)"` when unmounted).
2. **Legacy Cleanup & Stack Margin Hardening:**
   * Remove the empty leftover `Magnetic_Field_Scanner/src/esp_codec_dev/.vscode` directory from `v6.0.0`.
   * Proactively size `AudioTask` stack (`4,096 -> 6,144 B`) and `BatteryTask` (`2,048 -> 3,072 B`) if needed so `AudioTask`'s `2,048 B` `stream_buf` leaves `>= 1,024 B` free stack margin, and verify `SensorTask` (`4,096 B`) HWM under live `STACK` inspection.
3. **Hard Resource Decision Gates:**
   * **Static `DRAM0 <= 25%` (`< 80 KB`):** Expected `~18-19%` (`~60-63 KB`); run `xtensa-esp32s3-elf-size -A` if `>= 23%` (`> 75 KB`).
   * **Task Stack `< 1,024 B` Free Margin Trigger (`fic_debug_cli.py STACK`):** Bump task stack or move large local buffers off stack before sign-off.

---

### Phase 1.5 -- `60 s` Aggregated KPIs (`FIC_LOG_AGG`), Build/`DRAM0` Gate, Live `COM7` Verification & `v6.1.0` Release
**Model / Effort:** `Orchestrator Neon (Medium)` (or `claude-sonnet-5-5`) | **Escalate (2-strike):** `Orchestrator Neon (High)` -> `Orchestrator Carbon` / `Orchestrator Opus` *(pause with a reverse `[MODEL / EFFORT CHECKPOINT]` banner if any live `COM7` gate fails twice or exposes a mutex/heap/stack fault)*  
**Primary Targets:** `Magnetic_Field_Scanner.ino`, `CHANGELOG.md`, `README.md`, `docs/project_overview.md`, `docs/user_manual.md`, `.agents/session_handoff.md`, `libraries/Field_Instrument_Core/docs/fic_observability_remote_control.md`, `COM7` + `fic_debug_cli.py`

1. **`60 s` Aggregated KPIs (`FIC_LOG_AGG`):**
   * Maintain `FicStatAgg_t` accumulators (`s_agg_dram_60s`, `s_agg_nt_60s`) plus per-window `slew_drops` and `drdy_timeouts` counters, emitting once every `60 s` on `loop()`:
     ```text
     FIC_LOG_AGG(FIC_CAT_SYS, "win_s=60;n=%lu;dram=%lu;dram_min=%lu;i2c0_err=%lu;i2c1_err=%lu;cc=%u;nt_mean=%.1f;nt_max=%.1f;slew=%lu;drdy_to=%lu;bat_v=%.2f", ...)
     ```
2. **Build, Dual-Compile & `DRAM0` Gate:**
   * Compile MFS cleanly with `--warnings default` (`0` warnings, `0` errors, static `DRAM0 <= 25%`):
     ```powershell
     & "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" compile --fqbn esp32:esp32:esp32s3:UploadSpeed=921600,USBMode=hwcdc,CDCOnBoot=cdc,PSRAM=opi,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB Magnetic_Field_Scanner --warnings default
     ```
   * Run full ecosystem CI: `.\libraries\Field_Instrument_Core\extras\ci_compile_all.ps1 -Target All`.
   * Run secret scan across `Magnetic_Field_Scanner` (`python RTK_Rover/scripts/check_secrets.py` or `libraries/Field_Instrument_Core/scripts/check_secrets.py` pointed at MFS, verifying `[PASS] 100% CLEAN`).
3. **Live Hardware Acceptance Gates (`COM7` + `fic_debug_cli.py`):**
   * Flash `v6.1.0` to `COM7` and verify via `python libraries/Field_Instrument_Core/extras/tools/fic_debug_cli.py --port COM7 --baud 921600 ...`:
     * **Gate M1 (Battery-Latch Boot, UTC, SD `"/sdcard"` & Clean Console):** Cold boot captures `LIFE` + `HDR` `BOOT_SYNC`, `/logs/session_*.log` + `/logs/lifecycle.log` written strictly to MicroSD (zero continuous `FFat` logging), `sd_free_mb` / `sd_tot_mb` match real card capacity via `fic_fs_get_space_bytes("/sdcard", ...)`, and zero unsolicited raw CSV floods on USB Serial.
     * **Gate M2 (Serial CLI + Priority-2 `UI` Sim + `STACK` HWM):** Verify `VER`, `HEALTH` (valid non-truncated JSON), `LIFE`, `STACK` (every task `>= 1,024 B`, `audio > 0`), `LOGDUMP`, `STATUS`, `MAG`, `UI LIST`, `UI TILE 1` / `UI TILE 2` / `UI TILE 0` (both while scanning ON and while `SCAN OFF`), `UI ACT MUTE` / `WAVE` / `TARE` / `CC`, `UI TAP` / `UI SWIPE`, `SHOT` (`330,294 B`), and `LS`.
     * **Gate M3 (Auto-Start Wi-Fi Portal HTTP Diagnostics & `172x640` `REM` Frame):**
       * With default `remote_cmd_enabled=false`: confirm `GET /api/health` returns HTTP `200`, `POST /api/cmd` returns HTTP `403`, and no `REM` border/pill is visible.
       * With `remote_cmd_enabled=true` + token: confirm HTTP `401` on bad/missing `X-FIC-Token`, HTTP `200` on valid token, visible `2 px` magenta perimeter frame + top-right `REM` pill flash without overlapping `y = 20` tile titles, then restore `remote_cmd_enabled=false`.
     * **Gate M4 (`60 s` `FIC_LOG_AGG` & Audio Continuity):** Wait `>= 65 s` and confirm `AGG` record appears cleanly in `LOGDUMP` and `/logs/session_*.log`, while continuous ES8311 audio remains crisp and unchopped across tile switches and Wi-Fi HTTP traffic.
4. **Tiered Minor Release Sync (`v6.1.0`) & Git Push:**
   * Synchronize `CHANGELOG.md`, `README.md`, `docs/project_overview.md`, `docs/user_manual.md`, `.agents/session_handoff.md`, and mark Plan 1 `COMPLETE` with verification results (and update status row in `libraries/Field_Instrument_Core/docs/fic_observability_remote_control.md`).
   * Atomic Git commit & push (`v6.1.0: Adopt Field_Instrument_Core v1.3.2 FICLOG L1, device life, CLI router & virtual UI`).

### Verification Results (`v6.1.0`, December 13, 2026)
* **Build (`--warnings default`):** `0` compiler warnings, Flash `1,695,384 B (53%)`, static `DRAM0` `57,120 B (17%)` (well under `<= 25%` / `80 KB` gate).
* **`ci_compile_all.ps1 -Target All`:** `[PASS] CI verification complete (All)` across `CoreSmoke_35B` (`54%`/`17%`), `RTK_Rover` (`66%`/`22%`), `Magnetic_Field_Scanner` (`53%`/`17%`), and `Differential_Pressure_Meter` (`56%`/`16%`), plus `check_secrets.py` (`100% CLEAN` on Core) and `run_tests.py` (`4/4` + C++17 syntax pass).
* **`check_secrets.py` (`Magnetic_Field_Scanner`):** `0` issues across all `v6.1.0` modified/added files (`18` pre-existing legacy hits remain in `characterization/v3.6.27/{active_settings.json,file_list.txt}` and `characterization/v5.1.3 & v5.1.4/settings.json`).
* **Live `COM7` (`fic_debug_cli.py v1.0.0 --serial COM7 --baud 921600`):**
  * `health`: `[PASS] Health thresholds clean.` (`fw=6.1.0`, `fic=1.3.2`, `dev=2884859091D0`, `dram_free=130,424 B`, `dram_largest=79,860 B`, `i2c0_err=0`, `i2c1_err=0`, `sd_free_mb=30413`, `sd_tot_mb=30417`, `wifi=1`, `rem=0`).
  * `STACK` (after bumping `SensorTask` from `4,096` to `6,144 B`, `AudioTask` to `6,144 B`, and `BatteryTask` to `3,072 B`): `loop=5468 lvgl=3072 sensor=2616 display=6012 audio=3100 batt=2116 pwr=3384` (all tasks `>= 2,116 B` free stack).
  * `VER`, `LIFE` (`i2c_mask=0xBF`), `STATUS`, `MAG`, `LS` (`/logs/session_20261214_031409.log`, `/logs/lifecycle.log`), `UI LIST` (`12` actions), `UI TILE 1/2/0`, `SCAN OFF` + `UI TILE 1/0` + `SCAN ON`, `UI ACT MUTE/WAVE`, `UI TAP 86 320`, `SHOT` (`330,294 B`, `3,540 ms`), and `60 s` `FIC_LOG_AGG` (`L1|41|...|AGG|INFO|SYS|win_s=60;n=55;dram=129940;dram_min=121160;i2c0_err=0;i2c1_err=0;cc=800;nt_mean=42072.5;nt_max=42888.6;slew=0;drdy_to=0;bat_v=3.59`) all passed.
  * `WIFI` confirmed STA active (`wifi=ON ap=0 ip=192.168.1.228 rem=0`); direct LAN IP HTTP Gate `M3` (`http://192.168.1.228/api/health` and `/api/cmd`) was blocked by the host environment proxy (`HTTP 400: Direct IP access is not allowed`).

---

## 3. MFS-Specific Engineering Risks & Guardrails

| Risk / Hazard | Impact if Unhandled | Plan 1 Guardrail |
| :--- | :--- | :--- |
| **`SYS_EN` Battery Latch Delayed** | User must hold power button `> 3 s` when booting on battery | Keep `I2C0` init + `TCA9554` `MFS_EXIO_PIN_SYS_EN = 1` at the very top of `setup()` before USB wait or NVS/log init. |
| **`Serial.setTxTimeoutMs(0)` Truncation** | USB-HWCDC silently drops bytes `> 256 B` on `HEALTH`/`LIFE`/`LOGDUMP` | Set `Serial.setTxTimeoutMs(20)` immediately after `Serial.begin(921600)` (Bench Lesson #1). |
| **`75-150 Hz` Raw CSV Flooding Serial** | Corrupts `FICLOG L1` framing and breaks `fic_debug_cli.py` JSON parsing | Default `enable_serial_logging = false`, drop the 10-line boot CSV dump, expose opt-in `CSVSTREAM [ON|OFF]`. |
| **SPI SD Default `"/sd"` vs `"/sdcard"`** | `fic_fs_get_space_bytes("/sdcard", ...)` returns `false` (`0 MB`) and trips `64 MB` pause guard | Explicitly call `SD.begin(MFS_PIN_SD_CS, SPI, 4000000, "/sdcard")` and set `sd_h.vfs_mount_path = wcfg.primary_vfs_path = "/sdcard"` (Bench Lesson #4). |
| **`DisplayTask` `portMAX_DELAY` Starvation** | `UI TILE` / `UI ACT` / `REM` freeze whenever `SCAN OFF` or RM3100 `DRDY` times out | Use `xQueueReceive(gradientQueue, &ui_data, pdMS_TO_TICKS(50))` and drain pending UI actions + `REM` on Priority-2 every `<= 50 ms` (Bench Lesson #3). |
| **`loopTask` `8 KB` & `AudioTask` `2 KB` Stack Buf** | Stack canary panic under HTTP `/api/cmd` + JSON save + `stream_buf[1024]` | Declare `SET_LOOP_TASK_STACK_SIZE(10 * 1024)`, save real `"AudioTask"` handle (`"FicAudio"` fallback), bump `AudioTask` stack to `6,144 B` if needed, verify `STACK >= 1,024 B` (Bench Lesson #2). |
| **Auto-Start Wi-Fi + Mutating `/api/cmd`** | Unintended open remote control on boot | Default `remote_cmd_enabled = false` (`POST /api/cmd` -> `403`, `REM` hidden) and never log `remote_cmd_token` in plaintext. |
| **Narrow `172 x 640` Screen & `LV_USE_FLOAT = 0`** | `REM` badge overlaps `y = 20` titles or `%f` in `lv_label_set_text_fmt()` crashes | Place `38 x 16 px` `REM` pill at `LV_ALIGN_TOP_RIGHT (-4, 3)` on `lv_layer_top()`, place `mfs_sd_label` at `y = 114` on Tile 1, and format all floats via `snprintf()`. |
| **Caller-Stack `256 B` Buffer in `mfs_printf`** | Stack overflow inside compact ESP-IDF `arduino_events` / `sys_evt` callbacks | Forward `va_list` directly to zero-stack `fic_log_ctrl_vwrite_raw(fmt, args)`. |
