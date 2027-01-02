<div align="center">

# AutoHangul

**Always start Windows Korean IME in Hangul (`가`) mode when switching languages.**
Pure Win32 C · ~165 KB Portable EXE · 0% Idle CPU · < 2 ms Switch · Win11 Fluent Tray Icon · 100% Offline

[![Latest release](https://img.shields.io/github/v/release/duongtx1604/AutoHangul?sort=semver&label=download)](https://github.com/duongtx1604/AutoHangul/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/duongtx1604/AutoHangul/total)](https://github.com/duongtx1604/AutoHangul/releases)
![Windows 10/11](https://img.shields.io/badge/Windows-10%20%2F%2011-0078d4)
![Pure Win32 C](https://img.shields.io/badge/built%20with-Pure%20Win32%20C-555555)
![Idle CPU](https://img.shields.io/badge/idle%20CPU-0%25-success)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

[**⬇ Download AutoHangul.exe**](https://github.com/duongtx1604/AutoHangul/releases/latest) · [All releases](https://github.com/duongtx1604/AutoHangul/releases) · [How it works](#how-it-works) · [Build from source](#build-from-source) · [Tiếng Việt](README.vi.md)

![AutoHangul — Always start Windows Korean IME in Hangul mode when switching languages](docs/hero.png)

</div>

---

## The Problem: Why Korean IME Keeps Resetting to English (`A`)

If you use **Windows 10 or Windows 11 with Korean (`한국어`) plus another input language** — such as **Vietnamese (Telex/VNI), Japanese, Chinese, English, Russian, or any European layout** — you have hit this daily annoyance:

1. You are typing Korean, tap **`Right Alt` (`한/영`)** to type an English word (`A` mode).
2. You press **`Left Alt + Shift`** (or **`Win + Space`**) to switch to Vietnamese / Japanese / Chinese / English.
3. You press **`Left Alt + Shift`** again to come back to Korean…
4. **Windows leaves Microsoft Korean IME stuck in English (`A`) mode instead of Hangul (`가`).** You start typing `gksrmf` instead of `한글`, backspace everything, and tap `Right Alt` yet again.

Windows 10/11 provides **no built-in setting** to remove the English (`A`) sub-mode from Microsoft Korean IME or force Korean IME to start in Hangul (`가`) mode on language switch.

---

## The Solution: AutoHangul

**AutoHangul** is a tiny, zero-dependency native **Win32 C** tray utility built specifically for **multilingual Windows users who type Korean alongside other input methods**.

- **Instant Hangul on language switch:** Whenever you switch to Korean via **`Left Alt + Shift`**, **`Ctrl + Shift`** (auto-detected from Windows settings), or **`Win + Space`**, AutoHangul automatically forces Microsoft Korean IME into **Hangul (`가`)** mode within **< 2 ms** — imperceptible even for fast typists.
- **`Right Alt` (`한/영`) — your choice of two modes:**
  - **Default mode:** `Right Alt` toggles `가 ↔ A` inside Korean normally (AutoHangul never interferes).
  - **Optional 1-Key Language Switch mode (*Right Alt switches language*, off by default):** Repurposes `Right Alt` (`한/영`) into a single-key language switcher — tap `Right Alt` once to flip directly between **Korean (`가`) ↔ Vietnamese / Japanese / Chinese / English** using non-blocking `WM_INPUTLANGCHANGEREQUEST` (zero synthetic `Alt` keys, zero menu-bar focus loss, zero screen stutter). Works across Win32, TSF, and Chromium/Electron (`Chrome`, `Edge`, `VS Code`).
- **Zero shortcut interference:** Chorded shortcuts like `Alt + Shift + F` (format code in VS Code) and `Ctrl + Right Alt` (`AltGr`) are preserved and never misfire.
- **Works everywhere on Windows 10 & 11:** Tested across classic Win32 controls, modern TSF (`RichEdit50W`, Word, Notepad), Chromium & Electron apps (`Chrome`, `Edge`, `VS Code`, `Discord`, `Slack`, `Notion`), and UWP apps (`CoreWindow`).
- **Native Windows 11 Fluent tray icon:** Crisp flat `가` glyph matching Windows 11's native taskbar icons (Wi-Fi, Volume, Battery), with a blue accent underline so it is never confused with Windows' own `가` IME indicator. Adapts to light taskbars; when paused, the underline turns gray and a Fluent diagonal slash appears.
- **100% Zero-Registry & Portable:** Stores optional settings in a plain `AutoHangul.ini` right beside `AutoHangul.exe`, and manages **Start with Windows** via a standard Startup folder shortcut (`%APPDATA%\...\Startup\AutoHangul.lnk`) — never writes to the Windows Registry (it only deletes the entries left behind by v1.0–1.2), auto-updates if you move the folder, retries on early logon, and recovers cleanly after sleep/wake or lock/unlock.
- **100% offline & private:** Zero network calls, zero keystroke logging, zero telemetry, zero external runtimes.

---

## Quick Start

1. Download **`AutoHangul.exe`** (or `AutoHangul-windows-x64.zip`) from the [**Latest Release**](https://github.com/duongtx1604/AutoHangul/releases/latest).
2. Put `AutoHangul.exe` anywhere you keep portable tools (e.g., `D:\Tools\AutoHangul\AutoHangul.exe`) and double-click it.
3. Right-click the **`가`** icon with the blue underline in the Windows system tray:
   - **Active (Auto Hangul)** — pause or resume anytime (double-click the tray icon for a quick toggle).
   - **Right Alt switches language** — optional 1-key mode: pressing `Right Alt` (`한/영`) switches input languages (e.g., `Korean (가)` ↔ `Vietnamese`) instead of `가 ↔ A`. On layouts with `AltGr` (German, French…), a quick tap on its own switches, and `AltGr` combinations still type their characters.
   - **Start with Windows** — launch automatically at every Windows login. If AutoHangul was turned off in Task Manager, Windows keeps blocking it; AutoHangul then opens **Settings > Apps > Startup** so you can turn it back on.
   - **Exit** — unhook cleanly and exit.

### Command-Line Options

For scripting or automated setups:

```powershell
AutoHangul.exe --install-startup      # Create Windows Startup folder shortcut (exit code 3: blocked in Task Manager)
AutoHangul.exe --remove-startup       # Remove AutoHangul.lnk from Startup folder
AutoHangul.exe --enable-ralt-switch   # Enable optional 1-key Right Alt language switching (in AutoHangul.ini)
AutoHangul.exe --disable-ralt-switch  # Restore default Right Alt (가 ↔ A) behavior (in AutoHangul.ini)
AutoHangul.exe --stop                 # Gracefully exit a running instance
AutoHangul.exe --status               # Exit code 0 if running, 1 if not running
AutoHangul.exe --diag                 # Print local hotkey, HKL, timer and hook benchmark diagnostics
```

AutoHangul is a windowed app, so PowerShell does not wait for it or set `$LASTEXITCODE`. To read an exit code:

```powershell
(Start-Process .\AutoHangul.exe --status -Wait -PassThru).ExitCode
```

---

## Measured, Not Claimed — 6-Layer Automated Test Suite

Unlike brittle scripts that break silently across Windows updates or apps, AutoHangul separates its core logic (`src/core.c`) from the Win32 shell (`src/main.c`) and tests it in **6 layers**. Layers 1–5 run in GitHub Actions on every push (`scripts\test_all.bat`); layer 6 types real keys, so it is run by hand on a PC with the Korean and Vietnamese keyboards installed (`scripts\test.bat`):

| Test Layer | Suite | Coverage & Measured Results |
|---|---|---|
| **1. Unit** | `tests/test_unit.c` | **23/23 PASS** — hook state machine, `Win + Space` in either release order, stuck-modifier self-healing, `Right Alt` auto-repeat suppression, lone `AltGr` taps, `Shift+RightAlt` overlap, `Ctrl+RightAlt` AltGr preservation, `IMC_GETOPENSTATUS == 0` (`conv=1, open=0`) detection, Excel `0x0FBB`, layout cycling, CLI & path helpers |
| **2. Error & Contract** | `tests/test_contract_error.c` | **6/6 PASS** — `NULL` guards, invalid counts, hung IME window timeout, path buffer boundaries, corrupt/missing INI fallback |
| **3. Integration** | `tests/test_shell_sim.c`, `tests/test_integration.c` | **11/11 PASS** — the real worker, tray and startup code from `main.c` on a simulated desktop (lost wake-ups, queued presses, slow apps), then the real EXE: CLI exit codes, Startup `.lnk` lifecycle, **Zero-Registry** audit, cleanup of v1.0–1.2 registry entries |
| **4. Performance & Load** | `tests/test_perf_load.c` | **3/3 PASS** — **1,000,000 hook events in ~5 ms (~5 ns/event)**, 100,000 switch cycles in ~1.7 ms, **0 KB memory leak / 0 handle leak** |
| **5. Smoke & Regression** | `tests/test_smoke_regression.c` | **9/9 PASS** — locks down all 8 historical bugs + live `AutoHangul.exe` lifecycle, single-instance mutex & Private RAM budget |
| **6. End-to-End (E2E)** | `tests/e2e_*.c` | Real `SendInput` typing (`gks` → `한`, `aa` → `â`) in **Win32 `EDIT`** and **RichEdit50W (TSF)** with `RightAlt=OFF` (28 cases) and `RightAlt=ON` (20 cases), and in **Edge / Chrome** with `RightAlt=OFF` (8 cases) |

| Metric | AutoHangul (`v1.4.1`) |
|---|---|
| Language & Runtime | Pure Win32 C (zero external DLLs / zero .NET / zero AHK) |
| Binary Size | ~165 KB (includes 4 multi-DPI 16–256 px Fluent icons & PerMonitorV2 manifest) |
| Private RAM Usage | **~2.6 MB** (Working Set - Private) |
| Idle CPU Usage | **0.0%** (100% event-driven `WH_KEYBOARD_LL`) |
| Hook Decision Logic | **~4–5 ns/event** (pure logic in `core.c`, not counting Windows' own hook dispatch; the hook has its own thread and makes no blocking calls) |
| Registry Writes | **0** (only deletes v1.0–1.2 leftovers; 100% portable `AutoHangul.ini` + Startup `.lnk`) |

---

## How It Works

1. **Zero-overhead keyboard hook (`WH_KEYBOARD_LL`):** Tracks only clean `Left Alt + Shift` and `Win + Space` transitions without blocking any keystrokes (returns `CallNextHookEx` in microseconds). The hook runs on its own thread, so tray, disk or shell work can never delay your typing.
2. **Accurate multi-thread focus resolution:** Uses `GetGUIThreadInfo(0, &gti)` to find the true focused child window and input thread — essential for UWP (`ApplicationFrameWindow` → `CoreWindow`) and Chromium/Electron apps.
3. **2 ms transition monitor:** On a clean language switch, temporarily enables 2 ms polling for up to 250 ms (releasing `timeEndPeriod(1)` immediately afterward so battery and idle CPU are untouched).
4. **Clean Hangul enforcement + hardware fallback:**
   - Queries `ImmGetDefaultIMEWnd` via `WM_IME_CONTROL` (`IMC_GETCONVERSIONMODE`).
   - As soon as the focused thread switches to Korean (`0x0412`) in English (`A`) mode (or carries a stale full-width bit), sends `IMC_SETCONVERSIONMODE(IME_CMODE_NATIVE)` + `IMC_SETOPENSTATUS(1)` — works immediately even while `Left Alt` is still physically held down.
   - If an app ignores `WM_IME_CONTROL`, waits for all modifier keys to be released and injects the exact hardware-mapped `VK_HANGUL` scancode (`MapVirtualKeyExW`, supporting `kbd101a.dll` `E0 38`).
   - Stops monitoring immediately once Hangul is confirmed and you begin typing, or the instant you press `Right Alt` — so it never disrupts active Hangul composition.

---

## Works Great With Any Multilingual Setup

AutoHangul works with **Korean (`한국어` — Microsoft IME)** paired with any number of other Windows input methods:

- **Korean + Vietnamese** (Windows Vietnamese Telex / VNI, or UniKey / EVKey)
- **Korean + English** (US / UK / Dvorak / Colemak)
- **Korean + Japanese** (Microsoft Japanese IME)
- **Korean + Chinese** (Microsoft Pinyin / Bopomofo / Cangjie)
- **Korean + European / Cyrillic layouts** (Russian, German, French, Spanish, etc.)

---

## Build From Source

Exit AutoHangul first if it is running from `build\`. Requires **Visual Studio 2019 / 2022** (or Build Tools for Visual Studio with the C++ x64 workload).

```bat
git clone https://github.com/duongtx1604/AutoHangul.git
cd AutoHangul
scripts\build.bat
```

Output binary: `build\AutoHangul.exe` (compiled with `/W4 /WX /O2 /GL /MT /LTCG`).

To run the 6-layer automated test suite:

```bat
scripts\test_all.bat             :: Layers 1–5 (isolated: a running AutoHangul is not touched)
scripts\test_all.bat --with-e2e  :: Layers 1–6
scripts\test.bat                 :: Layer 6 only
```

Layer 6 sends real keystrokes and mouse clicks: exit AutoHangul first and do not use the PC while it runs.

---

## Project Structure

```text
AutoHangul/
├── .github/workflows/build.yml   # GitHub Actions CI & automated release builds
├── assets/                       # Multi-DPI Windows 11 Fluent monochrome .ico assets
├── docs/                         # README visual assets
├── scripts/
│   ├── build.bat                 # MSVC x64 release build script
│   ├── msvc_env.bat              # Finds and loads the MSVC toolchain
│   ├── test_all.bat              # Layers 1–5 (CI), plus layer 6 with --with-e2e
│   ├── test.bat                  # Layer 6: real-keyboard E2E runner
│   └── generate_assets.py        # Reproducible icon & banner generator
├── src/
│   ├── core.h / core.c           # Pure, deterministic hook & IME decision engine
│   ├── main.c                    # 3-thread Win32 shell (UI/Tray + Hook + Worker, INI, Startup)
│   ├── resource.h                # Resource IDs & version constants
│   ├── app.rc                    # Embedded icons, version info, manifest
│   └── app.manifest              # PerMonitorV2 DPI awareness & Windows 10/11 support
├── tests/
│   ├── test_unit.c               # Layer 1: Unit tests (23 cases)
│   ├── test_contract_error.c     # Layer 2: Error handling & contract tests (6 cases)
│   ├── test_shell_sim.c          # Layer 3a: real main.c code on a simulated desktop
│   ├── test_integration.c        # Layer 3b: real EXE, CLI, Zero-Registry audit & legacy cleanup
│   ├── test_perf_load.c          # Layer 4: 1M-event latency, 100k load & leak tests
│   ├── test_smoke_regression.c   # Layer 5: 8 regression locks + live EXE smoke test
│   ├── e2e_win32_tsf.c           # Layer 6a: 28-case Win32 EDIT + RichEdit50W (RightAlt=OFF)
│   ├── e2e_right_alt_switch.c    # Layer 6b: 20-case Win32 EDIT + RichEdit50W (RightAlt=ON)
│   ├── e2e_chromium.c            # Layer 6c: 8-case Chromium (Chrome/Edge TSF) suite
│   ├── ime_test_page.html        # Page used by the Chromium suite
│   └── e2e_guard.h               # Stops the E2E suites if the test window loses focus
├── CHANGELOG.md
├── LICENSE
├── README.md
└── README.vi.md
```

---

## FAQ

<details>
<summary><strong>Does AutoHangul log my keystrokes or connect to the internet?</strong></summary>

No. AutoHangul has **zero networking code** (does not link WinHTTP, WinINet, or Winsock) and never records or inspects typed text. The low-level hook looks for modifier/trigger keys (`Left Alt`, `Shift`, `Win`, `Space`, `Right Alt`). For up to 250 ms after a language switch it also checks *whether* a letter or digit was pressed, so it can stop adjusting the IME once you start typing; which key it was is never stored or passed on. The entire implementation is in two small, auditable C files: [`src/core.c`](src/core.c) and [`src/main.c`](src/main.c).

</details>

<details>
<summary><strong>Does it work in administrator (elevated) windows like Task Manager?</strong></summary>

By default, AutoHangul runs as a standard user (no UAC prompt required). Windows UIPI prevents standard-user processes from sending IME messages to elevated (Administrator) windows. Normal apps (Chrome, Edge, VS Code, Office, Notepad, Explorer, Discord, Slack, KakaoTalk, Zalo) all work out of the box.

</details>

<details>
<summary><strong>Why does Windows Defender SmartScreen sometimes warn on new open-source EXEs?</strong></summary>

`AutoHangul.exe` is an unsigned indie open-source binary built directly via GitHub Actions from this repository. You can inspect [`src/core.c`](src/core.c) and [`src/main.c`](src/main.c), verify SHA-256 hashes from the GitHub Actions log, or compile it yourself in 2 seconds with `scripts\build.bat`.

</details>

<details>
<summary><strong>How do I completely uninstall AutoHangul?</strong></summary>

Right-click the tray icon → uncheck **Start with Windows** → click **Exit** (or run `AutoHangul.exe --remove-startup` then `AutoHangul.exe --stop`), and delete `AutoHangul.exe`. Zero leftover files or registry keys.

</details>

---

## More Tools by Duong Truong

- [**System-Font-Switcher**](https://github.com/duongtx1604/System-Font-Switcher) — Unified Windows 10/11 system font switcher for English, Vietnamese, Korean, Japanese & Chinese.
- [**modern-ditto**](https://github.com/duongtx1604/modern-ditto) — Modern Windows 11 portable clipboard manager with 34 themes and dark mode.
- [**Jboard**](https://github.com/duongtx1604/Jboard) — Fast, private offline Android keyboard for English, Vietnamese (Telex/VNI) and Korean.

## License

MIT License — see [LICENSE](LICENSE). Made by **Duong Truong** ([@duongtx1604](https://github.com/duongtx1604)).
