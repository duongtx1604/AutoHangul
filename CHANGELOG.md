# Changelog

All notable changes to **AutoHangul** will be documented in this file.

## [1.3.0] - 2026-01-01

### Changed
- **100% Zero-Registry Portable Architecture:** AutoHangul no longer writes any keys or values to the Windows Registry.
  - User preferences (such as the optional `RightAltSwitchLang` toggle, off by default) are now stored in a plain, human-readable `AutoHangul.ini` file right beside `AutoHangul.exe`.
  - **Start with Windows** now uses a standard Windows Startup folder shortcut (`%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\AutoHangul.lnk`) instead of modifying `HKCU\...\Run` or `StartupApproved`.
  - Deleting the `AutoHangul` folder leaves zero residue in the Windows Registry.

## [1.2.0] - 2026-01-01

### Fixed (Critical)
- **Eliminated screen stutter / keyboard freeze:** Moved all cross-process IME (`SendMessageTimeoutW`) and language-switching work off the `WH_KEYBOARD_LL` hook thread onto a dedicated background worker thread signaled via a lock-free `Event`. The low-level keyboard hook now performs zero blocking syscalls and always returns in < 1 µs.
- **Eliminated cursor focus loss & menu-bar activation:** Replaced synthetic `Left Alt + Shift` and synchronous `TF_IPPMF_FORSESSION` COM RPC with non-blocking `PostMessageW(..., WM_INPUTLANGCHANGEREQUEST, 0, nextHkl)`. Because no `Alt` keystrokes are ever injected, Chromium/Electron/VS Code/Win32 menu bars can never be triggered or steal text-box focus.
- **Fixed accidental switch to English (`A`) when typing Korean double consonants (`Shift` + `Right Alt`):** Right Alt quick-switch now cleanly swallows `Right Alt` even if `Shift` is still momentarily held (while still preserving `Ctrl + Right Alt` / `AltGr`).
- Removed unnecessary `ole32.lib` / COM dependency for an even lighter footprint.

## [1.1.0] - 2026-01-01

### Added
- **Optional 1-Key `Right Alt` Language Switching** (`Right Alt switches language` toggle in system tray menu, persisted in `HKCU\Software\AutoHangul\RightAltSwitchLang`):
  - Repurposes `Right Alt` (`VK_HANGUL` / `VK_RMENU`) to switch directly between input languages (e.g., `Korean (가)` ↔ `Vietnamese`) just like `Left Alt + Shift`.
  - Hybrid zero-glitch switching engine: uses official Windows TSF COM (`ITfInputProcessorProfileMgr::ActivateProfile` with `TF_IPPMF_FORSESSION`) for Win32 / RichEdit / Office / UWP (0 ms, zero menu-bar flicker) and Windows' native `Shift+Alt` pipeline for Chromium / Electron (`Chrome`, `Edge`, `VS Code`).
  - Automatically suppresses key auto-repeat while holding `Right Alt` and preserves `Ctrl + Right Alt` (`AltGr` / system shortcuts).
- New CLI flags: `--enable-ralt-switch` and `--disable-ralt-switch` (live-reloads running instance).
- Automated 24-case E2E test suite (`tests/e2e_right_alt_switch.c` + Chromium suite) covering `Right Alt` language switching.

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
