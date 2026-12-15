# Magnetic Field Scanner (MFS) - User Manual

**Document Version:** `v6.2.1`
**Last Updated:** December 14, 2026
**Firmware Target:** `v6.2.1` (`Field_Instrument_Core v1.4.0`)
**Python Ecosystem Target:** `v1.0.0`

Welcome to the User Manual for the Magnetic Field Scanner (MFS). This guide will walk you through the user interface, calibration process, data logging capabilities, and web server connectivity.

---

## 1. User Interface Overview

The MFS features a touchscreen interface driven by LVGL. The interface is designed for rapid field use and zero-latency feedback.

### Main Dashboard
| ![RAW Mode](images/Magnetic%20Field%20Scanner%20-%20Main%20Screen%20-%20RAW%20-%20v5.1.13.png) | ![TARE Mode](images/Magnetic%20Field%20Scanner%20-%20Main%20Screen%20-%20TARE%20-%20v5.1.13.png) | ![AUTO Mode](images/Magnetic%20Field%20Scanner%20-%20Main%20Screen%20-%20AUTO%20-%20v5.1.13.png) |
|:---:|:---:|:---:|

* **Polargraphic Display:** A logarithmic sweeping arc that dynamically tracks the spatial gradient from 0 to over 1,000,000 nT without pegging. 
* **True Vertical Gradient (trueZ):** The UI intelligently isolates the vertical component of the magnetic field from the wand's tilt.
  * **Negative Halo (Left/Blue Arc):** Indicates the wand is sweeping the return-path field lines (the "halo") just off to the side of a vertical property pin.
  * **Positive Peak (Right/Red Arc):** Indicates the wand is dead-center over a South pole (top of a property pin), triggering the "FERROUS PIN" identification label.
* **Live Telemetry:** The central labels display the precise absolute magnitude in NanoTeslas (nT), cleanly formatted with thousands separators.
* **Battery & Storage:** Status labels in the `System & Hardware` tab show eFuse-calibrated battery voltage (`Bat: X.XXV (YY%)` or `(USB)`), `LOW BAT` (`<= 3.55 V`) / `CRIT BAT` (`<= 3.40 V`, triggers a `5 s` sustained log/NVS flush) top-layer warnings, MicroSD Free/Total capacity (`SD: Free/Total`), plus active logging and Wi-Fi IP status. Battery calibration (`bat_cal_factor`) and capacity (`battery_capacity_mah`) can be tuned in `settings.json`.
* **Remote Armed Indicator (`REM`):** When `"remote_cmd_enabled": true` is configured in `settings.json` and the Wi-Fi portal is active, the screen displays a `2 px` magenta border and a top-right `REM` pill (flashing on incoming HTTP commands). By default (`"remote_cmd_enabled": false`), HTTP remote control is disarmed and only read-only `/api/health` is active.

### Calibration & Tracking (Tare Operations)
| ![Ready](images/Magnetic%20Field%20Scanner%20-%20Calibration%20Screen%20-%20Ready%20-%20v5.1.13.png) | ![Capturing Data](images/Magnetic%20Field%20Scanner%20-%20%20Calibration%20Screen%20-%20Capturing%20Data.png) | ![Stopped](images/Magnetic%20Field%20Scanner%20-%20Calibration%20Screen%20-Stopped.png) |
|:---:|:---:|:---:|

The Wand employs a dual-strategy for zeroing out environmental magnetic interference:
* **Manual Tare:** Memorizes the current environmental gradient shadow (e.g., standing near a car) and subtracts it from all future readings. Tap the Tare button on the screen when standing in a magnetically "clean" area before beginning your sweep.
* **Auto-Tare:** Implements an invisible low-pass filter (multiplier `0.005`) that slowly pulls the baseline back to zero over time to combat temperature drift. Crucially, it **only engages if the gradient jumps by less than 150 nT**. This eats away slow drift while completely ignoring the sharp spikes of a buried utility pipe!

### System & Hardware (Settings Menu)
![System & Hardware](images/Magnetic%20Field%20Scanner%20-%20System%20%26%20Hardware%20-%20800%20CC%20-%20v5.1.13..png)

* **Audio Toggle:** Mutes or enables the variable-pitch audio feedback. The PWM audio frequency dynamically scales with the spatial gradient magnitude, allowing eyes-free locating.
* **Cycle Count (CC):** Allows you to adjust the internal RM3100 Cycle Count (default `400`). Note: Because the `v5.x` architecture normalizes all raw measurements to physical nanoTeslas (`nT`), the calibration matrix is dimensionless and truly universal. You can change CC seamlessly in the field without drifting!
* **Logging Toggle (`Start Log` / `Stop Log`):** Starts or stops CSV survey data logging (`/log_*.csv`) to the active filesystem.
* **Diagnostic Session Log Toggle (`Diag Log: OFF` / `Diag Log: ON`):** Controls structured `FICLOG L1` MicroSD session logging (`/logs/session_*.txt`, default `OFF`) so session logs never grow unintentionally when left powered on. Persisted via `enable_sd_session_log` in `settings.json` across reboots (also controllable via `UI ACT DIAGLOG [ON|OFF]` or `LOGCFG sd on|off`).
* **USB-CDC CLI & Diagnostics (`fic_debug_cli.py`):** Connect via USB-CDC (`921600` baud) to run structured `FICLOG L1` diagnostics (`HEALTH`, `LIFE`, `STACK`, `LOGDUMP`, `STATUS`, `MAG`, `UI LIST`, `UI TILE`, `UI ACT`, `SHOT`, `LS`). Raw high-rate CSV console streaming is disabled by default (`enable_serial_logging: false`) and can be toggled with `CSVSTREAM ON|OFF`.
* **Wi-Fi Settings:** Displays the current IP address for Web Server access.

---

## 2. Web Server & Log Management

The MFS hosts a local web server allowing you to wirelessly manage logs and configuration files without removing the SD card.

1. Ensure the MFS is connected to your local Wi-Fi network.
2. Open a web browser on your PC or smartphone and navigate to **`http://mfs.local/`** (via mDNS) or the IP address displayed on the MFS screen (e.g., `http://192.168.1.xxx`).

### Web Interface Features (Portal v2)
*(Please place a screenshot of the web UI here)*
![Web Interface](images/Magnetic%20Field%20Scanner%20-%20Web%20Interface.png)

* **Files Tab (Dual-Drive & Batch Delete):** Switch between the **SD Card** and internal **FFat** flash, view Free/Total storage capacity, filter/sort files, download logs or PNG-converted screenshots, and select multiple files with checkboxes (`Select All`, `Select Logs`, `Select Images`) for single-confirm batch deletion. Active session logs (`LOCK`) and `settings.json` (`CFG`) are protected, and mutations are locked (`HTTP 423`) while CSV survey logging or calibration is active.
* **Diagnostics & Logs Tab:** View live `/api/health` metrics (`DRAM0`, `PSRAM`, `I2C` errors, `boot_n`/`abn_n`, task stack HWMs) and filter live `FICLOG L1` logs.
* **Firmware OTA Tab:** Select a compiled `.ino.bin` image to run a client-side `FIC_APP_TAG` compatibility check (`APP=MFS;BOARD=ws349v3`) before streaming a dual-layer validated Wi-Fi OTA update (`POST /api/ota` or `fic_ota_push.py`).
* **Remote Console Tab:** Run diagnostic commands (`VER`, `HEALTH`, `LIFE`, `STACK`, `I2C SCAN`, `LOGDUMP`) when `"remote_cmd_enabled": true` is set in `settings.json`.

---

## 3. Data Output Format

When logging is active (polling at 400Hz), the MFS generates a `.csv` file (`_log.csv`). To visualize this file, use the companion Python script `analyze_log.py`. The columns are formatted exactly as follows:

| Column(s) | Description |
| :--- | :--- |
| `time_ms` | CPU uptime in milliseconds |
| `timestamp` | Human-readable date and time |
| `version` | Firmware version (e.g., v5.1.x) |
| `voltage` | Battery voltage level (float) |
| `audio_gain` | UI audio gain multiplier setting |
| `cc` | RM3100 Cycle Count (e.g., 400) |
| `refX_raw` -> `tipZ_raw` | Uncalibrated raw axes for Reference and Tip sensors |
| `refX_cal` -> `tipZ_cal` | Hard/Soft iron corrected and Kabsch-aligned axes |
| `calOffsetX` -> `calOffsetZ` | The active Manual Tare offsets currently being applied |
| `gradX, gradY, gradZ` | Spatial gradient vectors (Tip - Ref) |
| `mag` | Total spatial gradient magnitude (The primary detection metric) |
| `nT` | NanoTesla conversion of magnitude |
| `accX, accY, accZ` | IMU Accelerometer data (Gs) |
| `gyrX, gyrY, gyrZ` | IMU Gyroscope data (Degrees per Second) - Maps your physical sweep |
| `freq` | The PWM Audio frequency being output to the speaker (Hz) |
| `is_muted` | Boolean flag indicating if the UI speaker is muted |
| `QW, QX, QY, QZ` | Madgwick 9-DOF Sensor Fusion Quaternions (True 3D Spatial Orientation, Anchored to Magnetic North) |
| `Azimuth, Elevation, Declination` | Real-world Euler angles derived from the quaternions |
| `imu_temp` | Internal temperature reading from the IMU ( degC) |

---

## 4. Hardware Calibration

Magnetometers are highly sensitive to local ferromagnetic interference (such as the LCD shield, battery, and screws). To achieve precision gradiometry, the device must perfectly align the magnetic spheres of the Tip and Reference sensors.

**On-Device DSP Calibration:**
Unlike earlier prototypes, **v5.1.x does not require a PC for calibration.** The ESP32-S3 performs all mathematics locally. With calibrate_wand.py as a backup to create calibration.json file.
1. Tap the "Calibrate" button in the UI.
2. Tumbel the wand smoothly in a "Figure-8" pattern through all 3D axes (Pitch, Roll, Yaw) for approximately 30-45 seconds.
3. The device will run a native 9x9 Jacobi Eigenvalue solver to extract the Hard Iron center offsets and Soft Iron 3x3 scaling matrices.
4. It then applies a **Kabsch Rotational Alignment** to mathematically "un-bend" the ~9.4-degree physical flex of the wand's internal fiberglass and board seating on the carrier.
5. The device will automatically save this to `calibration.json` and apply it to all real-time readings.



