#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#pragma warning(push)
#pragma warning(disable: 4201)
#include <msctf.h>
#pragma warning(pop)
#include <imm.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <wtsapi32.h>
#include <stdint.h>
#include "resource.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "wtsapi32.lib")

#ifndef IMC_GETCONVERSIONMODE
#define IMC_GETCONVERSIONMODE 0x0001
#endif
#ifndef IMC_SETCONVERSIONMODE
#define IMC_SETCONVERSIONMODE 0x0002
#endif
#ifndef IMC_GETOPENSTATUS
#define IMC_GETOPENSTATUS     0x0005
#endif
#ifndef IMC_SETOPENSTATUS
#define IMC_SETOPENSTATUS     0x0006
#endif

#define LANG_KOREAN_ID        0x0412
#define INJECTED_TAG          ((ULONG_PTR)0x41484E47UL) /* 'AHNG' */

#define WM_APP_TRAY           (WM_APP + 1)
#define WM_APP_SWITCH_TRIGGER (WM_APP + 2)
#define WM_APP_MONITOR_NOW    (WM_APP + 3)
#define WM_APP_CANCEL_PENDING (WM_APP + 4)
#define WM_APP_QUIT_SIGNAL    (WM_APP + 5)
#define WM_APP_RALT_SWITCH    (WM_APP + 6)
#define WM_APP_RELOAD_CONFIG  (WM_APP + 7)

#define TIMER_MONITOR         1
#define TIMER_TRAY_RETRY      2
#define TIMER_DELAYED_MONITOR 3
#define MONITOR_INTERVAL_MS   2
#define MONITOR_DURATION_MS   250
#define FALLBACK_MIN_ELAPSED  45
#define CHROMIUM_SETTLE_MS    20
#define TRAY_RETRY_MS         1000
#define TRAY_RETRY_MAX        30

#define ID_TRAY_ICON          1001
#define ID_MENU_ENABLE        2001
#define ID_MENU_RALT_SWITCH   2002
#define ID_MENU_STARTUP       2003
#define ID_MENU_EXIT          2004

static const wchar_t CLASS_NAME[]        = L"AutoHangulHiddenWnd";
static const wchar_t MUTEX_NAME[]        = L"Local\\AutoHangulSingleInstance";
static const wchar_t RUN_KEY_PATH[]      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t APPROVED_KEY_PATH[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
static const wchar_t THEME_KEY_PATH[]    = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
static const wchar_t CONFIG_KEY_PATH[]   = L"Software\\AutoHangul";
static const wchar_t RUN_VAL_NAME[]      = L"AutoHangul";
static const wchar_t CFG_RALT_VAL_NAME[] = L"RightAltSwitchLang";

static HINSTANCE       g_hInst             = NULL;
static HWND            g_hwnd              = NULL;
static HHOOK           g_kbHook            = NULL;
static UINT            g_msgTaskbar        = 0;
static BOOL            g_enabled           = TRUE;
static BOOL            g_rightAltSwitch    = FALSE;
static BOOL            g_trayAdded         = FALSE;
static int             g_trayRetries       = 0;
static HICON           g_iconActive        = NULL;
static HICON           g_iconPaused        = NULL;
static NOTIFYICONDATAW g_nid               = {0};
static ITfInputProcessorProfileMgr *g_profileMgr = NULL;

/* Low-level keyboard hook state (main thread only, zero blocking calls) */
static BOOL            g_laltDown        = FALSE;
static BOOL            g_shiftDown       = FALSE;
static BOOL            g_winDown         = FALSE;
static BOOL            g_comboArmed      = FALSE;
static BOOL            g_comboPolluted   = FALSE;
static BOOL            g_raltSwallowing  = FALSE;

/* Active language-switch monitoring state */
static BOOL            g_monitoring      = FALSE;
static BOOL            g_hiResTimerOn    = FALSE;
static ULONGLONG       g_switchStartMs   = 0;
static BOOL            g_sawKorean       = FALSE;
static BOOL            g_hangulConfirmed = FALSE;
static BOOL            g_sentFallback    = FALSE;

typedef struct {
    HWND   fg;
    HWND   focus;
    HKL    hkl;
    LANGID lang;
} FocusInfo;

static void StartMonitoring(void);
static void StopMonitoring(void);

static void ResetHookState(void) {
    g_laltDown       = FALSE;
    g_shiftDown      = FALSE;
    g_winDown        = FALSE;
    g_comboArmed     = FALSE;
    g_comboPolluted  = FALSE;
    g_raltSwallowing = FALSE;
    StopMonitoring();
}

static void GetActiveFocusInfo(FocusInfo *info) {
    ZeroMemory(info, sizeof(*info));
    HWND fg = GetForegroundWindow();
    info->fg = fg;
    info->focus = fg;

    GUITHREADINFO gti;
    gti.cbSize = sizeof(gti);
    /* Passing 0 resolves real focused control across multi-thread / UWP CoreWindow boundaries */
    if (GetGUIThreadInfo(0, &gti) && gti.hwndFocus) {
        info->focus = gti.hwndFocus;
    } else if (fg) {
        DWORD fgTid = GetWindowThreadProcessId(fg, NULL);
        if (GetGUIThreadInfo(fgTid, &gti) && gti.hwndFocus) {
            info->focus = gti.hwndFocus;
        }
    }

    if (info->focus) {
        DWORD focusTid = GetWindowThreadProcessId(info->focus, NULL);
        info->hkl = GetKeyboardLayout(focusTid);
        info->lang = (LANGID)LOWORD((ULONG_PTR)info->hkl);
    }
    if (info->lang == 0 && fg) {
        DWORD fgTid = GetWindowThreadProcessId(fg, NULL);
        info->hkl = GetKeyboardLayout(fgTid);
        info->lang = (LANGID)LOWORD((ULONG_PTR)info->hkl);
    }
}

static HWND GetTargetImeWnd(const FocusInfo *info) {
    HWND imeWnd = info->focus ? ImmGetDefaultIMEWnd(info->focus) : NULL;
    if (!imeWnd && info->fg && info->fg != info->focus) {
        imeWnd = ImmGetDefaultIMEWnd(info->fg);
    }
    return imeWnd;
}

static BOOL QueryImeConversion(HWND imeWnd, DWORD_PTR *outConv) {
    if (!imeWnd || !outConv) return FALSE;
    DWORD_PTR res = 0;
    if (!SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_GETCONVERSIONMODE, 0,
                             SMTO_ABORTIFHUNG | SMTO_NORMAL, 35, &res)) {
        return FALSE;
    }
    *outConv = res;
    return TRUE;
}

static void SendHangulKey(HKL hkl) {
    INPUT inputs[2];
    ZeroMemory(inputs, sizeof(inputs));

    WORD scan = (WORD)MapVirtualKeyExW(VK_HANGUL, MAPVK_VK_TO_VSC, hkl);
    DWORD extFlag = 0;
    if (scan == 0x38) {
        /* 101-key Type 1 (kbd101a.dll): Right Alt (E0 38) maps to VK_HANGUL */
        extFlag = KEYEVENTF_EXTENDEDKEY;
    } else if (scan == 0) {
        scan = 0xF2;
    }

    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_HANGUL;
    inputs[0].ki.wScan = scan;
    inputs[0].ki.dwFlags = extFlag;
    inputs[0].ki.dwExtraInfo = INJECTED_TAG;

    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = VK_HANGUL;
    inputs[1].ki.wScan = scan;
    inputs[1].ki.dwFlags = extFlag | KEYEVENTF_KEYUP;
    inputs[1].ki.dwExtraInfo = INJECTED_TAG;

    SendInput(2, inputs, sizeof(INPUT));
}

static BOOL IsChromiumWindow(HWND hwnd) {
    if (!hwnd) return FALSE;
    wchar_t cls[32] = {0};
    if (GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) <= 0) return FALSE;
    /* Matches Chrome, Edge, Brave, Electron, VS Code, Discord, Slack, etc. */
    static const wchar_t kPrefix[] = L"Chrome_WidgetWin_";
    for (int i = 0; kPrefix[i] != L'\0'; i++) {
        if (cls[i] != kPrefix[i]) return FALSE;
    }
    return TRUE;
}

static void SendLeftAltShiftBurst(void) {
    INPUT inputs[4];
    ZeroMemory(inputs, sizeof(inputs));

    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_LSHIFT;
    inputs[0].ki.wScan = 0x2A;
    inputs[0].ki.dwExtraInfo = INJECTED_TAG;

    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = VK_LMENU;
    inputs[1].ki.wScan = 0x38;
    inputs[1].ki.dwExtraInfo = INJECTED_TAG;

    inputs[2].type = INPUT_KEYBOARD;
    inputs[2].ki.wVk = VK_LMENU;
    inputs[2].ki.wScan = 0x38;
    inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[2].ki.dwExtraInfo = INJECTED_TAG;

    inputs[3].type = INPUT_KEYBOARD;
    inputs[3].ki.wVk = VK_LSHIFT;
    inputs[3].ki.wScan = 0x2A;
    inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[3].ki.dwExtraInfo = INJECTED_TAG;

    SendInput(4, inputs, sizeof(INPUT));
}

static BOOL ProfilesEqual(const TF_INPUTPROCESSORPROFILE *a, const TF_INPUTPROCESSORPROFILE *b) {
    if (a->dwProfileType != b->dwProfileType || a->langid != b->langid) {
        return FALSE;
    }
    if (a->dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR) {
        return IsEqualGUID(&a->clsid, &b->clsid) && IsEqualGUID(&a->guidProfile, &b->guidProfile);
    }
    return (a->hkl == b->hkl);
}

static BOOL IsAltShiftHotkeyEnabled(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Keyboard Layout\\Toggle", 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return TRUE; /* Windows default is Left Alt + Shift ("1") */
    }
    wchar_t val[16] = {0};
    DWORD type = 0, bytes = sizeof(val);
    LONG rc = RegQueryValueExW(hKey, L"Language Hotkey", NULL, &type, (LPBYTE)val, &bytes);
    if (rc != ERROR_SUCCESS) {
        bytes = sizeof(val);
        rc = RegQueryValueExW(hKey, L"Hotkey", NULL, &type, (LPBYTE)val, &bytes);
    }
    RegCloseKey(hKey);
    if (rc != ERROR_SUCCESS) return TRUE;
    return (val[0] == L'1');
}

/*
 * Switch active input language cleanly across every Windows 10/11 app:
 * - Chromium/Electron (Chrome_WidgetWin_*): uses native Left Alt+Shift pipeline so Chromium's
 *   TSFBridgeImpl syncs IME conversion mode cleanly.
 * - Win32 / RichEdit / Office / UWP: uses official TSF ITfInputProcessorProfileMgr::ActivateProfile
 *   (0 ms, zero synthetic keystrokes, zero Alt-menu flicker).
 */
static void SwitchToNextLanguageProfile(void) {
    if (!g_enabled) return;

    FocusInfo info;
    GetActiveFocusInfo(&info);

    if (IsChromiumWindow(info.fg) && IsAltShiftHotkeyEnabled()) {
        SendLeftAltShiftBurst();
        if (g_hwnd) {
            SetTimer(g_hwnd, TIMER_DELAYED_MONITOR, CHROMIUM_SETTLE_MS, NULL);
        } else {
            StartMonitoring();
        }
        return;
    }

    if (!g_profileMgr) {
        SendLeftAltShiftBurst();
        StartMonitoring();
        return;
    }

    TF_INPUTPROCESSORPROFILE list[32];
    int count = 0;
    IEnumTfInputProcessorProfiles *en = NULL;
    if (SUCCEEDED(ITfInputProcessorProfileMgr_EnumProfiles(g_profileMgr, 0, &en)) && en) {
        TF_INPUTPROCESSORPROFILE batch[16];
        ULONG fetched = 0;
        while (SUCCEEDED(IEnumTfInputProcessorProfiles_Next(en, 16, batch, &fetched)) && fetched > 0) {
            for (ULONG i = 0; i < fetched && count < 32; i++) {
                if ((batch[i].dwFlags & TF_IPP_FLAG_ENABLED) &&
                    IsEqualGUID(&batch[i].catid, &GUID_TFCAT_TIP_KEYBOARD)) {
                    list[count++] = batch[i];
                }
            }
        }
        IEnumTfInputProcessorProfiles_Release(en);
    }

    if (count < 2) {
        SendLeftAltShiftBurst();
        StartMonitoring();
        return;
    }

    TF_INPUTPROCESSORPROFILE active;
    ZeroMemory(&active, sizeof(active));
    BOOL hasActive = SUCCEEDED(ITfInputProcessorProfileMgr_GetActiveProfile(
        g_profileMgr, &GUID_TFCAT_TIP_KEYBOARD, &active));

    int curIdx = -1;
    if (info.lang != 0) {
        for (int i = 0; i < count; i++) {
            if (list[i].langid == info.lang) {
                if (hasActive && ProfilesEqual(&list[i], &active)) {
                    curIdx = i;
                    break;
                }
                if (curIdx < 0) curIdx = i;
            }
        }
    }
    if (curIdx < 0 && hasActive) {
        for (int i = 0; i < count; i++) {
            if (ProfilesEqual(&list[i], &active)) {
                curIdx = i;
                break;
            }
        }
    }
    if (curIdx < 0) {
        for (int i = 0; i < count; i++) {
            if (list[i].dwFlags & TF_IPP_FLAG_ACTIVE) {
                curIdx = i;
                break;
            }
        }
    }
    if (curIdx < 0) curIdx = 0;

    int nextIdx = (curIdx + 1) % count;
    const TF_INPUTPROCESSORPROFILE *next = &list[nextIdx];

    HRESULT hr = ITfInputProcessorProfileMgr_ActivateProfile(
        g_profileMgr,
        next->dwProfileType,
        next->langid,
        &next->clsid,
        &next->guidProfile,
        next->hkl,
        TF_IPPMF_FORSESSION | TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE);

    if (FAILED(hr)) {
        SendLeftAltShiftBurst();
        StartMonitoring();
        return;
    }

    if (next->langid == LANG_KOREAN_ID) {
        StartMonitoring();
    } else {
        StopMonitoring();
    }
}

static BOOL AreSwitchModifiersDown(void) {
    return ((GetAsyncKeyState(VK_LMENU)  & 0x8000) != 0) ||
           ((GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0) ||
           ((GetAsyncKeyState(VK_RSHIFT) & 0x8000) != 0);
}

static void StopMonitoring(void) {
    g_monitoring      = FALSE;
    g_sawKorean       = FALSE;
    g_hangulConfirmed = FALSE;
    g_sentFallback    = FALSE;
    if (g_hwnd) {
        KillTimer(g_hwnd, TIMER_MONITOR);
        KillTimer(g_hwnd, TIMER_DELAYED_MONITOR);
    }
    if (g_hiResTimerOn) {
        timeEndPeriod(1);
        g_hiResTimerOn = FALSE;
    }
}

static void MonitorStep(void) {
    if (!g_enabled || !g_monitoring) {
        StopMonitoring();
        return;
    }

    ULONGLONG elapsed = GetTickCount64() - g_switchStartMs;
    FocusInfo info;
    GetActiveFocusInfo(&info);

    if (info.lang == LANG_KOREAN_ID) {
        g_sawKorean = TRUE;
        HWND imeWnd = GetTargetImeWnd(&info);
        if (imeWnd) {
            DWORD_PTR conv = 0;
            BOOL gotConv = QueryImeConversion(imeWnd, &conv);

            /*
             * Microsoft Korean IME conversion bits:
             *   0x0 -> English (Alphanumeric 'A')
             *   0x1 -> Hangul  (IME_CMODE_NATIVE, half-width)
             * Always force clean IME_CMODE_NATIVE (0x1) and clear any stray FULLSHAPE bit.
             */
            if (gotConv && (((conv & IME_CMODE_NATIVE) == 0) || ((conv & IME_CMODE_FULLSHAPE) != 0))) {
                DWORD_PTR dummy = 0;
                SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_SETCONVERSIONMODE,
                                    (LPARAM)IME_CMODE_NATIVE, SMTO_ABORTIFHUNG | SMTO_NORMAL, 35, &dummy);
                SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_SETOPENSTATUS,
                                    1, SMTO_ABORTIFHUNG | SMTO_NORMAL, 35, &dummy);

                DWORD_PTR convAfter = 0;
                if (QueryImeConversion(imeWnd, &convAfter)) {
                    if ((convAfter & IME_CMODE_NATIVE) != 0) {
                        g_hangulConfirmed = TRUE;
                    } else if (!g_sentFallback && elapsed >= FALLBACK_MIN_ELAPSED && !AreSwitchModifiersDown()) {
                        SendHangulKey(info.hkl);
                        g_sentFallback = TRUE;
                    }
                }
            } else if (gotConv) {
                g_hangulConfirmed = TRUE;
            }
        }
    } else if (info.lang != 0 && g_sawKorean) {
        /* Switched away from Korean to another input language -> stop immediately */
        StopMonitoring();
        return;
    }

    if (elapsed >= MONITOR_DURATION_MS) {
        StopMonitoring();
    }
}

static void StartMonitoring(void) {
    if (!g_enabled) return;

    g_monitoring      = TRUE;
    g_switchStartMs   = GetTickCount64();
    g_sawKorean       = FALSE;
    g_hangulConfirmed = FALSE;
    g_sentFallback    = FALSE;

    if (!g_hiResTimerOn) {
        if (timeBeginPeriod(1) == TIMERR_NOERROR) {
            g_hiResTimerOn = TRUE;
        }
    }

    /* Run first pass immediately (0 ms) and poll at 2 ms only during transition */
    MonitorStep();
    if (g_monitoring && g_hwnd) {
        SetTimer(g_hwnd, TIMER_MONITOR, MONITOR_INTERVAL_MS, NULL);
    }
}

static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_enabled) {
        const KBDLLHOOKSTRUCT *kb = (const KBDLLHOOKSTRUCT *)lParam;
        if (kb->dwExtraInfo != INJECTED_TAG) {
            BOOL isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
            BOOL isUp   = (wParam == WM_KEYUP   || wParam == WM_SYSKEYUP);
            DWORD vk    = kb->vkCode;

            if (vk == VK_LMENU) {
                if (isDown) {
                    if (!g_laltDown && !g_shiftDown) {
                        g_comboPolluted = FALSE;
                    }
                    g_laltDown = TRUE;
                    if (g_shiftDown && !g_comboPolluted) {
                        g_comboArmed = TRUE;
                    }
                } else if (isUp) {
                    if (g_comboArmed && !g_comboPolluted) {
                        g_comboArmed = FALSE;
                        PostMessageW(g_hwnd, WM_APP_SWITCH_TRIGGER, 0, 0);
                    }
                    g_laltDown = FALSE;
                    if (!g_shiftDown) {
                        g_comboPolluted = FALSE;
                        g_comboArmed = FALSE;
                    }
                }
            } else if (vk == VK_LSHIFT || vk == VK_RSHIFT) {
                if (isDown) {
                    if (!g_laltDown && !g_shiftDown) {
                        g_comboPolluted = FALSE;
                    }
                    g_shiftDown = TRUE;
                    if (g_laltDown && !g_comboPolluted) {
                        g_comboArmed = TRUE;
                    }
                } else if (isUp) {
                    if (g_comboArmed && !g_comboPolluted) {
                        g_comboArmed = FALSE;
                        PostMessageW(g_hwnd, WM_APP_SWITCH_TRIGGER, 0, 0);
                    }
                    g_shiftDown = FALSE;
                    if (!g_laltDown) {
                        g_comboPolluted = FALSE;
                        g_comboArmed = FALSE;
                    }
                }
            } else if (vk == VK_LWIN || vk == VK_RWIN) {
                if (isDown) g_winDown = TRUE;
                else if (isUp) g_winDown = FALSE;
            } else if (vk == VK_SPACE && g_winDown) {
                if (isUp) {
                    PostMessageW(g_hwnd, WM_APP_SWITCH_TRIGGER, 0, 0);
                }
            } else if (vk == VK_HANGUL || vk == VK_RMENU) {
                if (g_rightAltSwitch) {
                    /* Do not hijack Ctrl+RightAlt (AltGr / system shortcuts) */
                    BOOL ctrlDown = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
                    if (isDown) {
                        if (!g_raltSwallowing && !ctrlDown && !g_laltDown && !g_shiftDown && !g_winDown) {
                            g_raltSwallowing = TRUE;
                            PostMessageW(g_hwnd, WM_APP_RALT_SWITCH, 0, 0);
                            return 1;
                        }
                        if (g_raltSwallowing) {
                            /* Eat key auto-repeat while Right Alt is held */
                            return 1;
                        }
                    } else if (isUp && g_raltSwallowing) {
                        g_raltSwallowing = FALSE;
                        return 1;
                    }
                } else {
                    /* Default mode: Right Alt manually toggles Hangul <-> English */
                    if (isDown && g_monitoring) {
                        PostMessageW(g_hwnd, WM_APP_CANCEL_PENDING, 0, 0);
                    }
                    if (g_laltDown || g_shiftDown) {
                        g_comboPolluted = TRUE;
                        g_comboArmed = FALSE;
                    }
                }
            } else {
                if (isDown && (g_laltDown || g_shiftDown)) {
                    g_comboPolluted = TRUE;
                    g_comboArmed = FALSE;
                } else if (isDown && g_monitoring && ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))) {
                    if (g_hangulConfirmed) {
                        PostMessageW(g_hwnd, WM_APP_CANCEL_PENDING, 0, 0);
                    } else {
                        PostMessageW(g_hwnd, WM_APP_MONITOR_NOW, 0, 0);
                    }
                }
            }
        }
    }
    return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
}

/* ============================================================================
 * Persistent User Preferences (HKCU\Software\AutoHangul)
 * ============================================================================ */

static BOOL LoadRightAltSwitchPref(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, CONFIG_KEY_PATH, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return FALSE;
    }
    DWORD val = 0, type = 0, size = sizeof(val);
    LONG rc = RegQueryValueExW(hKey, CFG_RALT_VAL_NAME, NULL, &type, (LPBYTE)&val, &size);
    RegCloseKey(hKey);
    return (rc == ERROR_SUCCESS && type == REG_DWORD && val != 0);
}

static BOOL SaveRightAltSwitchPref(BOOL enable) {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, CONFIG_KEY_PATH, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) != ERROR_SUCCESS) {
        return FALSE;
    }
    DWORD val = enable ? 1 : 0;
    LONG rc = RegSetValueExW(hKey, CFG_RALT_VAL_NAME, 0, REG_DWORD, (const BYTE *)&val, sizeof(val));
    RegCloseKey(hKey);
    return (rc == ERROR_SUCCESS);
}

/* ============================================================================
 * Windows Startup Management (Run + Task Manager StartupApproved + Path Sync)
 * ============================================================================ */

static BOOL GetQuotedSelfPath(wchar_t *outBuf, DWORD cap) {
    wchar_t raw[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, raw, MAX_PATH);
    if (len == 0 || len >= MAX_PATH || len + 3 > cap) {
        return FALSE;
    }
    outBuf[0] = L'"';
    CopyMemory(outBuf + 1, raw, len * sizeof(wchar_t));
    outBuf[len + 1] = L'"';
    outBuf[len + 2] = L'\0';
    return TRUE;
}

static void UnquotePath(const wchar_t *src, wchar_t *dst, DWORD cap) {
    if (!src || !dst || cap == 0) return;
    while (*src == L' ' || *src == L'\t') src++;
    if (*src == L'"') {
        src++;
        DWORD i = 0;
        while (*src && *src != L'"' && i + 1 < cap) {
            dst[i++] = *src++;
        }
        dst[i] = L'\0';
    } else {
        lstrcpynW(dst, src, (int)cap);
    }
}

static BOOL IsStartupApprovedInTaskManager(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, APPROVED_KEY_PATH, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return TRUE; /* No override -> approved by default */
    }
    BYTE data[32];
    DWORD type = 0, size = sizeof(data);
    LONG rc = RegQueryValueExW(hKey, RUN_VAL_NAME, NULL, &type, data, &size);
    RegCloseKey(hKey);

    if (rc != ERROR_SUCCESS || type != REG_BINARY || size < 1) {
        return TRUE;
    }
    /* Windows StartupApproved: even first byte (0x02/0x06) = Enabled, odd (0x03/0x01) = Disabled */
    return ((data[0] & 0x01) == 0);
}

static BOOL ReadStartupRunValue(wchar_t *outVal, DWORD cap) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY_PATH, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return FALSE;
    }
    DWORD type = 0;
    DWORD bytes = cap * sizeof(wchar_t);
    LONG rc = RegQueryValueExW(hKey, RUN_VAL_NAME, NULL, &type, (LPBYTE)outVal, &bytes);
    RegCloseKey(hKey);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || bytes < sizeof(wchar_t)) {
        return FALSE;
    }
    outVal[cap - 1] = L'\0';
    return TRUE;
}

static BOOL IsStartupEnabled(void) {
    wchar_t val[MAX_PATH + 16];
    if (!ReadStartupRunValue(val, ARRAYSIZE(val))) {
        return FALSE;
    }
    return IsStartupApprovedInTaskManager();
}

static BOOL SetStartupEnabled(BOOL enable) {
    HKEY hRun = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_KEY_PATH, 0, NULL, 0, KEY_SET_VALUE, NULL, &hRun, NULL) != ERROR_SUCCESS) {
        return FALSE;
    }

    LONG rc;
    if (enable) {
        wchar_t quoted[MAX_PATH + 4];
        if (!GetQuotedSelfPath(quoted, ARRAYSIZE(quoted))) {
            RegCloseKey(hRun);
            return FALSE;
        }
        DWORD bytes = (DWORD)((lstrlenW(quoted) + 1) * sizeof(wchar_t));
        rc = RegSetValueExW(hRun, RUN_VAL_NAME, 0, REG_SZ, (const BYTE *)quoted, bytes);
    } else {
        rc = RegDeleteValueW(hRun, RUN_VAL_NAME);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(hRun);

    /* Sync Windows Task Manager StartupApproved state so toggling always works reliably */
    HKEY hApp = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, APPROVED_KEY_PATH, 0, NULL, 0, KEY_SET_VALUE, NULL, &hApp, NULL) == ERROR_SUCCESS) {
        if (enable) {
            static const BYTE kApprovedEnabled[12] = { 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
            RegSetValueExW(hApp, RUN_VAL_NAME, 0, REG_BINARY, kApprovedEnabled, sizeof(kApprovedEnabled));
        } else {
            RegDeleteValueW(hApp, RUN_VAL_NAME);
        }
        RegCloseKey(hApp);
    }

    return (rc == ERROR_SUCCESS);
}

static void SyncStartupPathIfNeeded(void) {
    wchar_t stored[MAX_PATH + 16];
    if (!ReadStartupRunValue(stored, ARRAYSIZE(stored))) {
        return;
    }
    if (!IsStartupApprovedInTaskManager()) {
        return; /* Respect explicit Task Manager disable */
    }
    wchar_t storedPath[MAX_PATH];
    wchar_t selfPath[MAX_PATH];
    UnquotePath(stored, storedPath, ARRAYSIZE(storedPath));
    if (GetModuleFileNameW(NULL, selfPath, ARRAYSIZE(selfPath)) == 0) {
        return;
    }
    /* If portable exe was moved to a new location and old file no longer exists, update Run path */
    if (lstrcmpiW(storedPath, selfPath) != 0 &&
        GetFileAttributesW(storedPath) == INVALID_FILE_ATTRIBUTES) {
        SetStartupEnabled(TRUE);
    }
}

/* ============================================================================
 * DPI-Aware System Tray Icon & Menu
 * ============================================================================ */

static BOOL IsSystemUsingLightTaskbar(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, THEME_KEY_PATH, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return FALSE; /* Default to Dark Taskbar (white Fluent icon) */
    }
    DWORD val = 0, type = 0, size = sizeof(val);
    LONG rc = RegQueryValueExW(hKey, L"SystemUsesLightTheme", NULL, &type, (LPBYTE)&val, &size);
    RegCloseKey(hKey);
    return (rc == ERROR_SUCCESS && type == REG_DWORD && val != 0);
}

static void LoadTrayIcons(void) {
    int cx = GetSystemMetrics(SM_CXSMICON);
    int cy = GetSystemMetrics(SM_CYSMICON);
    if (cx <= 0) cx = 16;
    if (cy <= 0) cy = 16;

    if (g_iconActive) { DestroyIcon(g_iconActive); g_iconActive = NULL; }
    if (g_iconPaused) { DestroyIcon(g_iconPaused); g_iconPaused = NULL; }

    BOOL lightTaskbar = IsSystemUsingLightTaskbar();
    WORD activeId = lightTaskbar ? IDI_APP_ACTIVE_DARK : IDI_APP_ACTIVE_WHITE;
    WORD pausedId = lightTaskbar ? IDI_APP_PAUSED_DARK : IDI_APP_PAUSED_WHITE;

    g_iconActive = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(activeId),
                                     IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR);
    g_iconPaused = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(pausedId),
                                     IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR);
    if (!g_iconActive) g_iconActive = LoadIconW(NULL, IDI_APPLICATION);
    if (!g_iconPaused) g_iconPaused = g_iconActive;
}

static void AddOrRefreshTrayIcon(HWND hwnd) {
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = ID_TRAY_ICON;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon = g_enabled ? g_iconActive : g_iconPaused;
    lstrcpynW(g_nid.szTip,
              g_enabled ? L"AutoHangul: Active (Always Hangul)" : L"AutoHangul: Paused",
              ARRAYSIZE(g_nid.szTip));

    if (Shell_NotifyIconW(NIM_ADD, &g_nid)) {
        g_trayAdded = TRUE;
        g_trayRetries = 0;
        KillTimer(hwnd, TIMER_TRAY_RETRY);
    } else if (!g_trayAdded && g_trayRetries < TRAY_RETRY_MAX) {
        /* Early Windows login: Explorer tray may not be ready yet -> retry cleanly */
        g_trayRetries++;
        SetTimer(hwnd, TIMER_TRAY_RETRY, TRAY_RETRY_MS, NULL);
    }
}

static void UpdateTrayState(void) {
    if (!g_trayAdded) return;
    g_nid.uFlags = NIF_ICON | NIF_TIP;
    g_nid.hIcon = g_enabled ? g_iconActive : g_iconPaused;
    lstrcpynW(g_nid.szTip,
              g_enabled ? L"AutoHangul: Active (Always Hangul)" : L"AutoHangul: Paused",
              ARRAYSIZE(g_nid.szTip));
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void ShowTrayMenu(HWND hwnd) {
    POINT pt;
    GetCursorPos(&pt);

    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    AppendMenuW(hMenu, MF_STRING | (g_enabled ? MF_CHECKED : MF_UNCHECKED),
                ID_MENU_ENABLE, L"Active (Auto Hangul)");
    AppendMenuW(hMenu, MF_STRING | (g_rightAltSwitch ? MF_CHECKED : MF_UNCHECKED),
                ID_MENU_RALT_SWITCH, L"Right Alt switches language");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING | (IsStartupEnabled() ? MF_CHECKED : MF_UNCHECKED),
                ID_MENU_STARTUP, L"Start with Windows");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, ID_MENU_EXIT, L"Exit");

    SetForegroundWindow(hwnd);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, NULL);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(hMenu);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_msgTaskbar && g_msgTaskbar != 0) {
        g_trayAdded = FALSE;
        g_trayRetries = 0;
        LoadTrayIcons();
        AddOrRefreshTrayIcon(hwnd);
        return 0;
    }

    switch (msg) {
    case WM_APP_SWITCH_TRIGGER:
        StartMonitoring();
        return 0;

    case WM_APP_RALT_SWITCH:
        SwitchToNextLanguageProfile();
        return 0;

    case WM_APP_RELOAD_CONFIG:
        g_rightAltSwitch = LoadRightAltSwitchPref();
        g_raltSwallowing = FALSE;
        return 0;

    case WM_APP_MONITOR_NOW:
        if (g_monitoring) {
            MonitorStep();
        }
        return 0;

    case WM_APP_CANCEL_PENDING:
        StopMonitoring();
        return 0;

    case WM_APP_QUIT_SIGNAL:
        DestroyWindow(hwnd);
        return 0;

    case WM_SETTINGCHANGE:
        if (lParam && lstrcmpiW((LPCWSTR)lParam, L"ImmersiveColorSet") == 0) {
            LoadTrayIcons();
            UpdateTrayState();
        }
        return 0;

    case WM_POWERBROADCAST:
        if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
            ResetHookState();
        }
        return TRUE;

    case WM_WTSSESSION_CHANGE:
        if (wParam == WTS_SESSION_LOCK || wParam == WTS_SESSION_UNLOCK) {
            ResetHookState();
        }
        return 0;

    case WM_TIMER:
        if (wParam == TIMER_MONITOR) {
            MonitorStep();
            return 0;
        }
        if (wParam == TIMER_DELAYED_MONITOR) {
            KillTimer(hwnd, TIMER_DELAYED_MONITOR);
            StartMonitoring();
            return 0;
        }
        if (wParam == TIMER_TRAY_RETRY) {
            AddOrRefreshTrayIcon(hwnd);
            return 0;
        }
        break;

    case WM_APP_TRAY:
        if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
            ShowTrayMenu(hwnd);
        } else if (lParam == WM_LBUTTONDBLCLK) {
            g_enabled = !g_enabled;
            if (!g_enabled) StopMonitoring();
            UpdateTrayState();
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case ID_MENU_ENABLE:
            g_enabled = !g_enabled;
            if (!g_enabled) ResetHookState();
            UpdateTrayState();
            break;
        case ID_MENU_RALT_SWITCH:
            g_rightAltSwitch = !g_rightAltSwitch;
            g_raltSwallowing = FALSE;
            SaveRightAltSwitchPref(g_rightAltSwitch);
            break;
        case ID_MENU_STARTUP:
            SetStartupEnabled(!IsStartupEnabled());
            break;
        case ID_MENU_EXIT:
            DestroyWindow(hwnd);
            break;
        }
        return 0;

    case WM_DESTROY:
        StopMonitoring();
        KillTimer(hwnd, TIMER_TRAY_RETRY);
        WTSUnRegisterSessionNotification(hwnd);
        if (g_trayAdded) {
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            g_trayAdded = FALSE;
        }
        if (g_iconActive) { DestroyIcon(g_iconActive); g_iconActive = NULL; }
        if (g_iconPaused && g_iconPaused != g_iconActive) { DestroyIcon(g_iconPaused); g_iconPaused = NULL; }
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR lpCmdLine, int nCmdShow) {
    (void)hPrevInstance;
    (void)lpCmdLine;
    (void)nCmdShow;
    g_hInst = hInstance;

    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1) {
        int rc = -1;
        for (int i = 1; i < argc; i++) {
            if (lstrcmpiW(argv[i], L"--stop") == 0) {
                HWND existing = FindWindowW(CLASS_NAME, NULL);
                if (existing) {
                    PostMessageW(existing, WM_APP_QUIT_SIGNAL, 0, 0);
                }
                rc = 0;
            } else if (lstrcmpiW(argv[i], L"--status") == 0) {
                rc = FindWindowW(CLASS_NAME, NULL) ? 0 : 1;
            } else if (lstrcmpiW(argv[i], L"--install-startup") == 0) {
                rc = SetStartupEnabled(TRUE) ? 0 : 1;
            } else if (lstrcmpiW(argv[i], L"--remove-startup") == 0) {
                rc = SetStartupEnabled(FALSE) ? 0 : 1;
            } else if (lstrcmpiW(argv[i], L"--enable-ralt-switch") == 0) {
                rc = SaveRightAltSwitchPref(TRUE) ? 0 : 1;
                HWND existing = FindWindowW(CLASS_NAME, NULL);
                if (existing) PostMessageW(existing, WM_APP_RELOAD_CONFIG, 0, 0);
            } else if (lstrcmpiW(argv[i], L"--disable-ralt-switch") == 0) {
                rc = SaveRightAltSwitchPref(FALSE) ? 0 : 1;
                HWND existing = FindWindowW(CLASS_NAME, NULL);
                if (existing) PostMessageW(existing, WM_APP_RELOAD_CONFIG, 0, 0);
            }
        }
        LocalFree(argv);
        if (rc >= 0) return rc;
    } else if (argv) {
        LocalFree(argv);
    }

    HANDLE hMutex = CreateMutexW(NULL, TRUE, MUTEX_NAME);
    if (!hMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    SyncStartupPathIfNeeded();
    g_rightAltSwitch = LoadRightAltSwitchPref();
    g_msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");

    HRESULT hrCom = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hrCom)) {
        CoCreateInstance(&CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_INPROC_SERVER,
                         &IID_ITfInputProcessorProfileMgr, (void **)&g_profileMgr);
    }

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ACTIVE_WHITE));
    wc.lpszClassName = CLASS_NAME;
    if (!RegisterClassExW(&wc)) {
        CloseHandle(hMutex);
        return 1;
    }

    g_hwnd = CreateWindowExW(0, CLASS_NAME, L"AutoHangul", WS_OVERLAPPED,
                             0, 0, 0, 0, NULL, NULL, hInstance, NULL);
    if (!g_hwnd) {
        CloseHandle(hMutex);
        return 1;
    }

    WTSRegisterSessionNotification(g_hwnd, NOTIFY_FOR_THIS_SESSION);
    LoadTrayIcons();
    AddOrRefreshTrayIcon(g_hwnd);

    g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, hInstance, 0);
    if (!g_kbHook) {
        DestroyWindow(g_hwnd);
        CloseHandle(hMutex);
        return 1;
    }

    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    UnhookWindowsHookEx(g_kbHook);
    if (g_profileMgr) {
        ITfInputProcessorProfileMgr_Release(g_profileMgr);
        g_profileMgr = NULL;
    }
    if (SUCCEEDED(hrCom)) {
        CoUninitialize();
    }
    CloseHandle(hMutex);
    return 0;
}
