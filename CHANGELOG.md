# Changelog

All notable changes to **AutoHangul** will be documented in this file.

## [1.4.2] - 2027-01-03

### Added
- **Auto-detected `Ctrl + Shift` and `Grave Accent (~)` language switch support:** Reads Windows' `HKCU\Keyboard Layout\Toggle` setting (zero registry writes) on startup, setting changes, resume, and unlock. Supports `Ctrl + Shift` (`"2"`), `Grave Accent (~)` (`"4"`), `Left Alt + Shift`, `Win + Space`, and optional `Right Alt`.
- **Instant taskbar/shell indicator sync (`HSHELL_LANGUAGE`):** Asynchronously broadcasts `SHELLHOOK` / `HSHELL_LANGUAGE` via non-blocking `PostMessageW(HWND_BROADCAST, ...)` once a switch settles (and after Hangul is confirmed), so Explorer and third-party taskbars/docks (such as Smooth) update their language icon immediately instead of waiting for a 2-second polling tick.
- **`--diag` diagnostic command:** Reports running state, INI path, Startup shortcut approval, detected toggle hotkey, `SHELLHOOK` status, active `HKL`s with `VK_HANGUL`/`VK_RMENU` scancodes, `NtQueryTimerResolution`, and a local hook micro-benchmark.

### Changed
- **Zero-syscall hook fast path:** Ordinary typing skips all `GetAsyncKeyState()` calls when the hook state machine is idle and not monitoring a switch; modifier/key checks are queried lazily only when needed.
- **Lighter, faster IME polling:** Reduced `SendMessageTimeoutW` timeout from 35 ms to 15 ms, skipped `IMC_GETOPENSTATUS` when conversion mode is already non-Hangul, lowered top-level `fg` retry wait (`20 ms` → `10 ms`, non-Korean `12 ms`) and `AH_FALLBACK_MIN_MS` (`45 ms` → `30 ms`, IMM retry `12 ms`), and released `timeEndPeriod(1)` early with relaxed `16 ms` polling once Hangul is confirmed or the IME window is unresponsive.
- **UIPI-safe layout switching:** `SwitchLayoutNonBlocking` stops immediately on `ERROR_ACCESS_DENIED` without poisoning `g_lastSwitch`, and falls back to the top-level window on other `PostMessageW` failures.
- **Balanced scheduling priorities:** Kept the hook thread at `THREAD_PRIORITY_HIGHEST`, but restored default `NORMAL_PRIORITY_CLASS` and `THREAD_PRIORITY_NORMAL` for the process and worker thread.
- **Universal E2E tests:** Layer 6 E2E suites detect whether the test machine uses `Ctrl + Shift` or `Left Alt + Shift`.

## [1.4.1] - 2027-01-02

### Fixed
- **`Right Alt` could stay stuck down system-wide** in *Right Alt switches language* mode: holding `Ctrl + Right Alt` and releasing `Ctrl` first swallowed the `Right Alt` release. A press that Windows has already seen is now always passed through to its release.
- **`Win + Space` did not force Hangul** when `Win` was released before `Space`, or when `Win` was held for more than 250 ms. The IME is now checked again when `Win` is released.
- The `VK_HANGUL` fallback is no longer injected while `Win`, `Ctrl` or `Right Alt` is held.
- **"Start with Windows" could not be turned back on** after being disabled in Task Manager, without any message. AutoHangul now says so and opens Settings; `--install-startup` returns exit code 3 in this case.
- **Lost wake-ups in the worker thread:** a second language switch within 20 ms could wait until the next key press, and exiting during a switch could take 1 second.
- `Right Alt` presses made while an app is slow to respond are all counted.
- `Right Alt` now switches away from `AltGr` layouts (German, French…) with a lone tap; `AltGr` combinations still type their characters.
- The autostart entry and settings that v1.0–1.2 left in the registry are moved to the Startup shortcut and INI file, then deleted. Before, the old entry kept starting AutoHangul.
- A setting that cannot be saved (read-only folder) now shows a notification.
- The tray icon retry now stops after 30 attempts, and recognizes an icon that Explorer added late.

### Changed
- **Tray icon:** the `가` glyph has a blue accent underline, so it is no longer mistaken for Windows' own Korean IME indicator. Paused: gray underline and diagonal slash.
- Icons now really include the 20 px size (125% scaling).
- The keyboard hook has its own thread, so tray, disk and shell calls can no longer delay typing. It is renewed after sleep and unlock.
- DLLs are loaded from System32 only, and the manifest declares `asInvoker`.

### Tests
- `test_all.bat` uses an isolated test instance and no longer stops a running AutoHangul or rewrites its Startup shortcut.
- New `test_shell_sim.c` runs the real worker, tray and startup code; it replaces a test that exercised a copy of the worker.
- `test.bat` now runs all E2E suites, including Chromium (its test page was missing) and new `Win + Space` cases, and refuses to start while AutoHangul is running.
- The E2E suites stop as soon as the test window loses focus, wait for the typed text instead of a fixed 40 ms (false failures in RichEdit), and run the browser in guest mode.

## [1.4.0] - 2027-01-01

### Fixed
- **Windows 11 Korean IME English-mode (`conv=0x1, open=0`) bug:** Fixed the root cause where switching back to Korean via `Left Alt + Shift` or `Right Alt` stayed stuck in English (`A`) mode when Windows 11 reported `IMC_GETCONVERSIONMODE == 0x1` while `IMC_GETOPENSTATUS == 0`. AutoHangul now queries both `IMC_GETCONVERSIONMODE` and `IMC_GETOPENSTATUS`, opens IME first (`IMC_SETOPENSTATUS(1)` -> `IMC_SETCONVERSIONMODE(1)`), and escalates to hardware `VK_HANGUL` if a TSF app reverts it.
- **Held `Right Alt` auto-repeat double-toggle fix:** Replaced broken `GetAsyncKeyState` check on swallowed `Right Alt` keys with event-timestamp (`kb->time`) repeat tracking (self-healing only after > 1500 ms missed `KEYUP`), preventing double-toggles when holding `Right Alt`.
- **Stuck modifier self-healing:** Hook state machine (`src/core.c`) validates tracked modifier states (`LAlt`, `Shift`, `Win`) against live `GetAsyncKeyState`, automatically recovering from missed `KEYUP` events (e.g., after `Alt+Tab` into an elevated/UAC window).
- **Excel / Office compatibility (`0x0FBB`):** Preserves Excel's custom Hangul conversion mask (`0x0FBB`) without clobbering high bits, while still cleaning stale Vietnamese Telex (`0x0009`) masks.

### Added
- Modular, platform-decoupled core engine (`src/core.h`, `src/core.c`) enabling deterministic testing.
- Complete **6-layer automated test suite** (`scripts/test_all.bat`, wired into GitHub Actions CI):
  1. **Unit Tests** (`tests/test_unit.c`) — 20 tests
  2. **Error Handling & Contract Tests** (`tests/test_contract_error.c`) — 6 tests
  3. **Integration Tests** (`tests/test_integration.c`) — 2-thread pipeline, CLI, Startup `.lnk`, Zero-Registry audit
  4. **Performance & Load Tests** (`tests/test_perf_load.c`) — 1M hook events (~5 ns/event), 100k switch cycles, 0 KB / 0 handle leak
  5. **Smoke & Regression Tests** (`tests/test_smoke_regression.c`) — 8 regression locks + live EXE lifecycle & RAM budget
  6. **End-to-End (E2E) System Tests** (`tests/e2e_win32_tsf.c` 24 cases, `tests/e2e_right_alt_switch.c` 20 cases, `tests/e2e_chromium.c` 8 cases)

## [1.3.0] - 2027-01-01

### Changed
- **100% Zero-Registry Portable Architecture:** AutoHangul no longer writes any keys or values to the Windows Registry.
  - User preferences (such as the optional `RightAltSwitchLang` toggle, off by default) are now stored in a plain, human-readable `AutoHangul.ini` file right beside `AutoHangul.exe`.
  - **Start with Windows** now uses a standard Windows Startup folder shortcut (`%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\AutoHangul.lnk`) instead of modifying `HKCU\...\Run` or `StartupApproved`.
  - Deleting the `AutoHangul` folder leaves zero residue in the Windows Registry.

## [1.2.0] - 2027-01-01

### Fixed (Critical)
- **Eliminated screen stutter / keyboard freeze:** Moved all cross-process IME (`SendMessageTimeoutW`) and language-switching work off the `WH_KEYBOARD_LL` hook thread onto a dedicated background worker thread signaled via a lock-free `Event`. The low-level keyboard hook now performs zero blocking syscalls and always returns in < 1 µs.
- **Eliminated cursor focus loss & menu-bar activation:** Replaced synthetic `Left Alt + Shift` and synchronous `TF_IPPMF_FORSESSION` COM RPC with non-blocking `PostMessageW(..., WM_INPUTLANGCHANGEREQUEST, 0, nextHkl)`. Because no `Alt` keystrokes are ever injected, Chromium/Electron/VS Code/Win32 menu bars can never be triggered or steal text-box focus.
- **Fixed accidental switch to English (`A`) when typing Korean double consonants (`Shift` + `Right Alt`):** Right Alt quick-switch now cleanly swallows `Right Alt` even if `Shift` is still momentarily held (while still preserving `Ctrl + Right Alt` / `AltGr`).
- Removed unnecessary `ole32.lib` / COM dependency for an even lighter footprint.

## [1.1.0] - 2027-01-01

### Added
- **Optional 1-Key `Right Alt` Language Switching** (`Right Alt switches language` toggle in system tray menu, persisted in `HKCU\Software\AutoHangul\RightAltSwitchLang`):
  - Repurposes `Right Alt` (`VK_HANGUL` / `VK_RMENU`) to switch directly between input languages (e.g., `Korean (가)` ↔ `Vietnamese`) just like `Left Alt + Shift`.
  - Hybrid zero-glitch switching engine: uses official Windows TSF COM (`ITfInputProcessorProfileMgr::ActivateProfile` with `TF_IPPMF_FORSESSION`) for Win32 / RichEdit / Office / UWP (0 ms, zero menu-bar flicker) and Windows' native `Shift+Alt` pipeline for Chromium / Electron (`Chrome`, `Edge`, `VS Code`).
  - Automatically suppresses key auto-repeat while holding `Right Alt` and preserves `Ctrl + Right Alt` (`AltGr` / system shortcuts).
- New CLI flags: `--enable-ralt-switch` and `--disable-ralt-switch` (live-reloads running instance).
- Automated 24-case E2E test suite (`tests/e2e_right_alt_switch.c` + Chromium suite) covering `Right Alt` language switching.

## [1.0.0] - 2027-01-01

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
