# Changelog

All notable changes to **AutoHangul** will be documented in this file.

## [1.0.0] - 2026-01-01

### Added
- Native Win32 C background utility (`AutoHangul.exe`, ~100 KB, zero external dependencies).
- Automatic switch to Hangul (`가`) mode whenever switching to Korean IME via `Left Alt + Shift` or `Win + Space` from any other input method (Vietnamese, Japanese, Chinese, English, Russian, etc.).
- Dynamic 2 ms transition monitor (`timeBeginPeriod(1)` active only during the brief 250 ms switch window; 0% idle CPU).
- Full cross-app support: Win32 (`EDIT`), modern TSF (`RichEdit50W`), Chromium/Electron (`Chrome`, `Edge`, `VS Code`, `Discord`), and UWP (`CoreWindow`).
- Hardware-matched `VK_HANGUL` scancode fallback (`kbd101a.dll` / `E0 38`) if an app ignores `WM_IME_CONTROL`.
- Custom multi-DPI embedded icons (`Active` cobalt blue `가` and `Paused` slate gray `가`) with `PerMonitorV2` DPI manifest.
- Hardened Windows startup support (`HKCU\...\Run` + Task Manager `StartupApproved` sync + automatic portable path relocation sync + early-logon tray retry).
- Sleep/wake (`WM_POWERBROADCAST`) and session lock/unlock (`WM_WTSSESSION_CHANGE`) modifier state recovery.
- CLI flags (`--install-startup`, `--remove-startup`, `--stop`, `--status`).
- Automated 30-case E2E test suite covering Win32 EDIT, RichEdit50W (TSF), and Chromium.
