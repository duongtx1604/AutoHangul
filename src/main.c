#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <imm.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <wtsapi32.h>
#include <stdint.h>
#include "resource.h"

#pragma comment(lib, "user32.lib")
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
#define WM_APP_QUIT_SIGNAL    (WM_APP + 2)
#define WM_APP_RELOAD_CONFIG  (WM_APP + 3)

#define TIMER_TRAY_RETRY      1
#define TRAY_RETRY_MS         1000
#define TRAY_RETRY_MAX        30

#define MONITOR_INTERVAL_MS   2
#define MONITOR_DURATION_MS   250
#define FALLBACK_MIN_ELAPSED  45

/* Lock-free work flags passed from Hook Thread -> Dedicated Worker Thread */
#define WORK_LANG_SWITCH      0x0001L
#define WORK_RALT_SWITCH      0x0002L
#define WORK_KEY_TYPED        0x0004L
#define WORK_CANCEL           0x0008L
#define WORK_QUIT             0x0010L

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

static HINSTANCE       g_hInst            = NULL;
static HWND            g_hwnd             = NULL;
static HHOOK           g_kbHook           = NULL;
static UINT            g_msgTaskbar       = 0;
static BOOL            g_trayAdded        = FALSE;
static int             g_trayRetries      = 0;
static HICON           g_iconActive       = NULL;
static HICON           g_iconPaused       = NULL;
static NOTIFYICONDATAW g_nid              = {0};

/* Shared lock-free state between Hook Thread (Thread 1) and Worker Thread (Thread 2) */
static volatile LONG   g_enabled          = 1;
static volatile LONG   g_rightAltSwitch   = 0; /* Off by default */
static volatile LONG   g_workFlags        = 0;
static volatile LONG   g_workerMonitoring = 0;
static volatile LONG   g_hangulConfirmed  = 0;
static HANDLE          g_hWorkEvent       = NULL;
static HANDLE          g_hWorkerThread    = NULL;

/* Hook-thread-only state (NEVER touched from Worker Thread) */
static BOOL            g_laltDown         = FALSE;
static BOOL            g_shiftDown        = FALSE;
static BOOL            g_winDown          = FALSE;
static BOOL            g_comboArmed       = FALSE;
static BOOL            g_comboPolluted    = FALSE;
static BOOL            g_raltSwallowing   = FALSE;

typedef struct {
    HWND   fg;
    HWND   focus;
    HKL    hkl;
    LANGID lang;
} FocusInfo;

static __forceinline void SignalWorker(LONG flag) {
    InterlockedOr(&g_workFlags, flag);
    if (g_hWorkEvent) {
        SetEvent(g_hWorkEvent);
    }
}

static void ResetHookState(void) {
    g_laltDown       = FALSE;
    g_shiftDown      = FALSE;
    g_winDown        = FALSE;
    g_comboArmed     = FALSE;
    g_comboPolluted  = FALSE;
    g_raltSwallowing = FALSE;
    SignalWorker(WORK_CANCEL);
}

/* ============================================================================
 * Worker Thread Operations (ALL cross-process Win32 calls live off hook thread!)
 * ============================================================================ */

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

static BOOL AreSwitchModifiersDown(void) {
    return ((GetAsyncKeyState(VK_LMENU)  & 0x8000) != 0) ||
           ((GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0) ||
           ((GetAsyncKeyState(VK_RSHIFT) & 0x8000) != 0);
}

/*
 * Zero-Alt, non-blocking language switch via WM_INPUTLANGCHANGEREQUEST:
 * - Never injects VK_LMENU / VK_RMENU -> impossible to trigger menu bars or steal cursor focus.
 * - Never blocks on cross-process COM RPC -> impossible to freeze or stutter the screen.
 * Returns the target LANGID so the worker knows whether to enforce Hangul.
 */
static LANGID SwitchToNextLayoutNonBlocking(FocusInfo *outInitialInfo, HKL *outNextHkl) {
    FocusInfo info;
    GetActiveFocusInfo(&info);
    if (outInitialInfo) *outInitialInfo = info;
    if (outNextHkl) *outNextHkl = NULL;

    HWND target = info.focus ? info.focus : info.fg;
    if (!target) return 0;

    HKL list[32];
    int count = GetKeyboardLayoutList(ARRAYSIZE(list), list);
    if (count < 2) {
        PostMessageW(target, WM_INPUTLANGCHANGEREQUEST, INPUTLANGCHANGE_FORWARD, 0);
        return LANG_KOREAN_ID; /* Monitor conservatively */
    }

    int curIdx = -1;
    for (int i = 0; i < count; i++) {
        if (list[i] == info.hkl) {
            curIdx = i;
            break;
        }
    }
    if (curIdx < 0 && info.lang != 0) {
        for (int i = 0; i < count; i++) {
            if ((LANGID)LOWORD((ULONG_PTR)list[i]) == info.lang) {
                curIdx = i;
                break;
            }
        }
    }
    if (curIdx < 0) curIdx = 0;

    HKL nextHkl = list[(curIdx + 1) % count];
    if (outNextHkl) *outNextHkl = nextHkl;

    PostMessageW(target, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)nextHkl);
    return (LANGID)LOWORD((ULONG_PTR)nextHkl);
}

static void RunHangulMonitor(BOOL requireSawChange, HKL retryFgHkl, HWND retryFgHwnd, HWND initialTarget) {
    if (!InterlockedCompareExchange(&g_enabled, 1, 1)) return;

    InterlockedExchange(&g_workerMonitoring, 1);
    InterlockedExchange(&g_hangulConfirmed, 0);

    BOOL hiRes = (timeBeginPeriod(1) == TIMERR_NOERROR);
    ULONGLONG startMs = GetTickCount64();
    BOOL sawKorean = FALSE;
    BOOL sentFallback = FALSE;
    BOOL retriedFg = FALSE;

    for (;;) {
        if (!InterlockedCompareExchange(&g_enabled, 1, 1)) break;

        LONG pending = InterlockedExchange(&g_workFlags, 0);
        if (pending & (WORK_QUIT | WORK_CANCEL)) {
            if (pending & WORK_QUIT) {
                InterlockedOr(&g_workFlags, WORK_QUIT);
            }
            break;
        }
        if (pending & (WORK_RALT_SWITCH | WORK_LANG_SWITCH)) {
            /* A newer switch arrived while monitoring -> re-queue and exit this loop immediately */
            InterlockedOr(&g_workFlags, pending & (WORK_RALT_SWITCH | WORK_LANG_SWITCH));
            SetEvent(g_hWorkEvent);
            break;
        }
        BOOL userTyped = ((pending & WORK_KEY_TYPED) != 0);

        ULONGLONG elapsed = GetTickCount64() - startMs;
        FocusInfo info;
        GetActiveFocusInfo(&info);

        /* If WM_INPUTLANGCHANGEREQUEST to child focus didn't switch HKL within 20ms, also notify fg */
        if (retryFgHkl && !retriedFg && elapsed >= 20 &&
            retryFgHwnd && retryFgHwnd != initialTarget &&
            info.lang != (LANGID)LOWORD((ULONG_PTR)retryFgHkl)) {
            PostMessageW(retryFgHwnd, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)retryFgHkl);
            retriedFg = TRUE;
        }

        if (info.lang == LANG_KOREAN_ID) {
            sawKorean = TRUE;
            HWND imeWnd = GetTargetImeWnd(&info);
            if (imeWnd) {
                DWORD_PTR conv = 0;
                BOOL gotConv = QueryImeConversion(imeWnd, &conv);

                if (gotConv && (((conv & IME_CMODE_NATIVE) == 0) || ((conv & IME_CMODE_FULLSHAPE) != 0))) {
                    DWORD_PTR dummy = 0;
                    SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_SETCONVERSIONMODE,
                                        (LPARAM)IME_CMODE_NATIVE, SMTO_ABORTIFHUNG | SMTO_NORMAL, 35, &dummy);
                    SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_SETOPENSTATUS,
                                        1, SMTO_ABORTIFHUNG | SMTO_NORMAL, 35, &dummy);

                    DWORD_PTR convAfter = 0;
                    if (QueryImeConversion(imeWnd, &convAfter)) {
                        if ((convAfter & IME_CMODE_NATIVE) != 0) {
                            InterlockedExchange(&g_hangulConfirmed, 1);
                        } else if (!sentFallback && elapsed >= FALLBACK_MIN_ELAPSED && !AreSwitchModifiersDown()) {
                            SendHangulKey(info.hkl);
                            sentFallback = TRUE;
                        }
                    }
                } else if (gotConv) {
                    InterlockedExchange(&g_hangulConfirmed, 1);
                    if (userTyped) {
                        /* Confirmed Hangul and user is actively typing -> stop touching IME immediately */
                        break;
                    }
                }
            }
        } else if (info.lang != 0 && sawKorean && !requireSawChange) {
            /* Switched away from Korean to another language -> done */
            break;
        }

        if (elapsed >= MONITOR_DURATION_MS) {
            break;
        }

        WaitForSingleObject(g_hWorkEvent, MONITOR_INTERVAL_MS);
    }

    if (hiRes) {
        timeEndPeriod(1);
    }
    InterlockedExchange(&g_workerMonitoring, 0);
    InterlockedExchange(&g_hangulConfirmed, 0);
}

static DWORD WINAPI WorkerThreadProc(LPVOID param) {
    (void)param;
    for (;;) {
        WaitForSingleObject(g_hWorkEvent, INFINITE);

        LONG flags = InterlockedExchange(&g_workFlags, 0);
        if (flags & WORK_QUIT) {
            break;
        }
        if (flags & WORK_CANCEL) {
            continue;
        }
        if (!InterlockedCompareExchange(&g_enabled, 1, 1)) {
            continue;
        }

        if (flags & WORK_RALT_SWITCH) {
            FocusInfo initInfo;
            HKL nextHkl = NULL;
            LANGID nextLang = SwitchToNextLayoutNonBlocking(&initInfo, &nextHkl);
            HWND initTarget = initInfo.focus ? initInfo.focus : initInfo.fg;

            if (nextLang == LANG_KOREAN_ID) {
                RunHangulMonitor(TRUE, nextHkl, initInfo.fg, initTarget);
            } else if (nextHkl && initInfo.fg && initInfo.fg != initTarget) {
                /* Brief non-blocking check if child control didn't forward to parent window */
                if (WaitForSingleObject(g_hWorkEvent, 20) == WAIT_TIMEOUT) {
                    FocusInfo check;
                    GetActiveFocusInfo(&check);
                    if (check.lang != nextLang) {
                        PostMessageW(initInfo.fg, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)nextHkl);
                    }
                }
            }
        } else if (flags & WORK_LANG_SWITCH) {
            RunHangulMonitor(FALSE, NULL, NULL, NULL);
        }
    }
    return 0;
}

/* ============================================================================
 * Ultra-Fast Low-Level Keyboard Hook (Thread 1 ONLY -- ZERO blocking calls!)
 * ============================================================================ */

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
                        SignalWorker(WORK_LANG_SWITCH);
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
                        SignalWorker(WORK_LANG_SWITCH);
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
                    SignalWorker(WORK_LANG_SWITCH);
                }
            } else if (vk == VK_HANGUL || vk == VK_RMENU) {
                if (g_rightAltSwitch) {
                    /*
                     * Optional 1-key mode: swallow Right Alt cleanly (even if Shift was just
                     * held while typing Korean double consonants!), preserving only Ctrl+RightAlt (AltGr).
                     */
                    BOOL ctrlDown = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
                    if (isDown) {
                        if (!g_raltSwallowing && !ctrlDown && !g_laltDown && !g_winDown) {
                            g_raltSwallowing = TRUE;
                            SignalWorker(WORK_RALT_SWITCH);
                            return 1;
                        }
                        if (g_raltSwallowing) {
                            return 1; /* Suppress auto-repeat while held */
                        }
                    } else if (isUp && g_raltSwallowing) {
                        g_raltSwallowing = FALSE;
                        return 1; /* Swallow UP even if VK flipped RMENU <-> HANGUL mid-press */
                    }
                } else {
                    /* Default mode: Right Alt manually toggles Hangul <-> English */
                    if (isDown && g_workerMonitoring) {
                        SignalWorker(WORK_CANCEL);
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
                } else if (isDown && g_workerMonitoring && ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))) {
                    SignalWorker(WORK_KEY_TYPED);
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
        return FALSE; /* Off by default */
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
        return TRUE;
    }
    BYTE data[32];
    DWORD type = 0, size = sizeof(data);
    LONG rc = RegQueryValueExW(hKey, RUN_VAL_NAME, NULL, &type, data, &size);
    RegCloseKey(hKey);

    if (rc != ERROR_SUCCESS || type != REG_BINARY || size < 1) {
        return TRUE;
    }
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
        return;
    }
    wchar_t storedPath[MAX_PATH];
    wchar_t selfPath[MAX_PATH];
    UnquotePath(stored, storedPath, ARRAYSIZE(storedPath));
    if (GetModuleFileNameW(NULL, selfPath, ARRAYSIZE(selfPath)) == 0) {
        return;
    }
    if (lstrcmpiW(storedPath, selfPath) != 0 &&
        GetFileAttributesW(storedPath) == INVALID_FILE_ATTRIBUTES) {
        SetStartupEnabled(TRUE);
    }
}

/* ============================================================================
 * Windows 11 Fluent DPI-Aware System Tray Icon & Menu
 * ============================================================================ */

static BOOL IsSystemUsingLightTaskbar(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, THEME_KEY_PATH, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return FALSE;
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
    case WM_APP_RELOAD_CONFIG:
        InterlockedExchange(&g_rightAltSwitch, LoadRightAltSwitchPref() ? 1 : 0);
        g_raltSwallowing = FALSE;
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
        if (wParam == TIMER_TRAY_RETRY) {
            AddOrRefreshTrayIcon(hwnd);
            return 0;
        }
        break;

    case WM_APP_TRAY:
        if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
            ShowTrayMenu(hwnd);
        } else if (lParam == WM_LBUTTONDBLCLK) {
            LONG nextVal = g_enabled ? 0 : 1;
            InterlockedExchange(&g_enabled, nextVal);
            if (!nextVal) ResetHookState();
            UpdateTrayState();
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case ID_MENU_ENABLE: {
            LONG nextVal = g_enabled ? 0 : 1;
            InterlockedExchange(&g_enabled, nextVal);
            if (!nextVal) ResetHookState();
            UpdateTrayState();
            break;
        }
        case ID_MENU_RALT_SWITCH: {
            LONG nextVal = g_rightAltSwitch ? 0 : 1;
            InterlockedExchange(&g_rightAltSwitch, nextVal);
            g_raltSwallowing = FALSE;
            SaveRightAltSwitchPref(nextVal != 0);
            break;
        }
        case ID_MENU_STARTUP:
            SetStartupEnabled(!IsStartupEnabled());
            break;
        case ID_MENU_EXIT:
            DestroyWindow(hwnd);
            break;
        }
        return 0;

    case WM_DESTROY:
        ResetHookState();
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
    InterlockedExchange(&g_rightAltSwitch, LoadRightAltSwitchPref() ? 1 : 0);
    g_msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");

    g_hWorkEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!g_hWorkEvent) {
        CloseHandle(hMutex);
        return 1;
    }

    g_hWorkerThread = CreateThread(NULL, 0, WorkerThreadProc, NULL, 0, NULL);
    if (!g_hWorkerThread) {
        CloseHandle(g_hWorkEvent);
        CloseHandle(hMutex);
        return 1;
    }
    SetThreadPriority(g_hWorkerThread, THREAD_PRIORITY_ABOVE_NORMAL);

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ACTIVE_WHITE));
    wc.lpszClassName = CLASS_NAME;
    if (!RegisterClassExW(&wc)) {
        SignalWorker(WORK_QUIT);
        WaitForSingleObject(g_hWorkerThread, 1000);
        CloseHandle(g_hWorkerThread);
        CloseHandle(g_hWorkEvent);
        CloseHandle(hMutex);
        return 1;
    }

    g_hwnd = CreateWindowExW(0, CLASS_NAME, L"AutoHangul", WS_OVERLAPPED,
                             0, 0, 0, 0, NULL, NULL, hInstance, NULL);
    if (!g_hwnd) {
        SignalWorker(WORK_QUIT);
        WaitForSingleObject(g_hWorkerThread, 1000);
        CloseHandle(g_hWorkerThread);
        CloseHandle(g_hWorkEvent);
        CloseHandle(hMutex);
        return 1;
    }

    WTSRegisterSessionNotification(g_hwnd, NOTIFY_FOR_THIS_SESSION);
    LoadTrayIcons();
    AddOrRefreshTrayIcon(g_hwnd);

    g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, hInstance, 0);
    if (!g_kbHook) {
        DestroyWindow(g_hwnd);
        SignalWorker(WORK_QUIT);
        WaitForSingleObject(g_hWorkerThread, 1000);
        CloseHandle(g_hWorkerThread);
        CloseHandle(g_hWorkEvent);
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
    SignalWorker(WORK_QUIT);
    WaitForSingleObject(g_hWorkerThread, 1000);
    CloseHandle(g_hWorkerThread);
    CloseHandle(g_hWorkEvent);
    CloseHandle(hMutex);
    return 0;
}
