# Magnetic Field Scanner (`MFS`) Scripts

Instrument-specific analysis, calibration, visualization, and security-gate utilities for `Magnetic_Field_Scanner`.

## Local Scripts Index

| Script | Version | Purpose |
| :--- | :--- | :--- |
| `analyze_log.py` | `v2.0.0` | Inspects recorded CSV scan logs and summary telemetry. |
| `analyze_scan.py` | `v2.0.0` | Evaluates scan sweeps and gradient response metrics. |
| `calibrate_wand.py` | `v2.0.0` | Computes 9-parameter ellipsoidal calibration parameters from sweep CSVs. |
| `calibration_analysis.py` | `v1.0.1` | Evaluates calibration residuals and axis alignment checks. |
| `characterize_system.py` | `v2.2.0` | Runs system noise-floor and cycle-count characterization analysis. |
| `generate_plots.py` | `v1.1.1` | Generates characterization plots from MFS bench datasets. |
| `plot_cc_tradeoff.py` | `v1.0.0` | Plots RM3100 cycle-count vs. bandwidth and noise-floor tradeoff curve. |
| `plot_detection_depth.py` | `v1.0.0` | Plots theoretical monopole/dipole detection range curves. |
| `plot_saturation_3200.py` | `v1.0.0` | Plots CC=3200 flat vs. 45/45 deg angled saturation case-study traces. |
| `visualize_3d.py` | `v1.0.1` | Renders 3D magnetometer vector/calibration visualization plots. |
| `check_secrets.py` | `v1.2.0` | Scans tracked files for secrets, tokens, private paths, and credentials. |
| `install_git_hooks.py` | `v1.2.0` | Installs `.git/hooks/pre-push` to enforce `check_secrets.py` before push. |

## Shared Ecosystem Tools (`Field_Instrument_Core`)

Cross-project utilities live in [`../libraries/Field_Instrument_Core/extras/tools/README.md`](../../libraries/Field_Instrument_Core/extras/tools/README.md), including:

- `md_to_pdf.py` -- Markdown-to-PDF manual compiler (`--out-dir`, `--repo-url`).
- `scale_images.py` -- Asset image resizer (`--dir`, `--max-size`, `--threshold-mb`, `--no-backup`).
- `fic_debug_cli.py` -- USB-Serial and HTTP/Portal diagnostic runner (`HEALTH`, `STACK`, `LOGDUMP`, `UI`, `SHOT`).
- `ci_compile_all.ps1` (`extras/`) -- Multi-target secret scan, unit test, and `arduino-cli` build gate.
