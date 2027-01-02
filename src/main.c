#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <imm.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <wtsapi32.h>
#include <stdint.h>
#include <stdio.h>
#include "core.h"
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
#ifndef HSHELL_LANGUAGE
#define HSHELL_LANGUAGE       8
#endif

#define WM_APP_TRAY           (WM_APP + 1)
#define WM_APP_QUIT_SIGNAL    (WM_APP + 2)
#define WM_APP_RELOAD_CONFIG  (WM_APP + 3)
#define WM_HOOK_RESET         (WM_APP + 4) /* Posted to the hook thread; wParam = reinstall hook */

#define TIMER_TRAY_RETRY      1
#define TRAY_RETRY_MS         1000
#define TRAY_RETRY_MAX        30
#define PENDING_SWITCH_MS        200  /* How long an app may take to apply a requested layout */
#define IME_MSG_TIMEOUT_MS       15   /* Short timeout so busy/TSF apps cannot stall polling */
#define AH_CONFIRMED_INTERVAL_MS 16   /* Relaxed polling interval once Hangul is confirmed */
#define FG_RETRY_MS              10   /* Delay before retrying layout switch on top-level fg window */

#define EXIT_STARTUP_BLOCKED  3    /* --install-startup: shortcut created but disabled in Task Manager */

/*
 * Identity of this instance. Automated tests build with AH_TEST_INSTANCE so they never
 * touch the user's running AutoHangul, Startup shortcut, INI file or registry leftovers.
 */
#ifdef AH_TEST_INSTANCE
#define AH_APP_ID             L"AutoHangulTest"
#else
#define AH_APP_ID             L"AutoHangul"
#endif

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

static const wchar_t CLASS_NAME[]          = AH_APP_ID L"HiddenWnd";
static const wchar_t MUTEX_NAME[]          = L"Local\\" AH_APP_ID L"SingleInstance";
static const wchar_t THEME_KEY_PATH[]      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
static const wchar_t TOGGLE_HOTKEY_KEY[]   = L"Keyboard Layout\\Toggle";
static const wchar_t STARTUP_APPR_KEY[]    = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";
static const wchar_t STARTUP_LNK_NAME[]    = AH_APP_ID L".lnk";
static const wchar_t INI_FILE_NAME[]       = AH_APP_ID L".ini";
static const wchar_t INI_SECTION[]         = L"Settings";
static const wchar_t INI_KEY_RALT_SWITCH[] = L"RightAltSwitchLang";

/* Written by v1.0 - v1.2 only; current versions just clean these up (see MigrateLegacyRegistry) */
static const wchar_t LEGACY_RUN_KEY[]      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t LEGACY_RUN_APPR_KEY[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
static const wchar_t LEGACY_CONFIG_KEY[]   = L"Software\\" AH_APP_ID;
static const wchar_t LEGACY_RUN_VALUE[]    = AH_APP_ID;

static HINSTANCE       g_hInst            = NULL;
static HWND            g_hwnd             = NULL;
static HHOOK           g_kbHook           = NULL;
static UINT            g_msgTaskbar       = 0;
static UINT            g_msgShellHook     = 0;
static BOOL            g_trayAdded        = FALSE;
static int             g_trayRetries      = 0;
static HICON           g_iconActive       = NULL;
static HICON           g_iconPaused       = NULL;
static NOTIFYICONDATAW g_nid              = {0};

/*
 * Threads: UI (tray, settings, shortcut and INI I/O), Hook (keyboard hook only, never blocks)
 * and Worker (cross-process IME/layout calls). Shared lock-free state:
 */
static volatile LONG   g_enabled          = 1;
static volatile LONG   g_rightAltSwitch   = 0; /* Off by default */
static volatile LONG   g_ctrlShiftHotkey  = 0; /* Auto-detected from HKCU\Keyboard Layout\Toggle */
static volatile LONG   g_graveHotkey      = 0; /* Auto-detected from HKCU\Keyboard Layout\Toggle ("4") */
static volatile LONG   g_workFlags        = 0;
static volatile LONG   g_raltPresses      = 0; /* Right Alt presses not yet handled by the worker */
static volatile LONG   g_workerMonitoring = 0;
static HANDLE          g_hWorkEvent       = NULL;
static HANDLE          g_hWorkerThread    = NULL;
static HANDLE          g_hHookThread      = NULL;
static DWORD           g_hookThreadId     = 0;

/* Hook-thread-only state (other threads post WM_HOOK_RESET instead of touching it) */
static AhHookState     g_hookState        = {0};

typedef struct {
    HWND   fg;
    HWND   focus;
    HKL    hkl;
    LANGID lang;
} FocusInfo;

static __forceinline void SignalWorker(LONG flag) {
    /* The most recent request wins: a cancel drops queued switches, a new switch drops a stale cancel */
    if (flag == WORK_CANCEL) {
        InterlockedAnd(&g_workFlags, ~(WORK_LANG_SWITCH | WORK_RALT_SWITCH | WORK_KEY_TYPED));
        InterlockedExchange(&g_raltPresses, 0);
    } else if (flag == WORK_RALT_SWITCH || flag == WORK_LANG_SWITCH) {
        InterlockedAnd(&g_workFlags, ~WORK_CANCEL);
        if (flag == WORK_RALT_SWITCH) InterlockedIncrement(&g_raltPresses);
    }
    InterlockedOr(&g_workFlags, flag);
    if (g_hWorkEvent) {
        SetEvent(g_hWorkEvent);
    }
}

static void PostHookReset(BOOL reinstall) {
    if (g_hookThreadId) {
        PostThreadMessageW(g_hookThreadId, WM_HOOK_RESET, (WPARAM)reinstall, 0);
    }
}

static void ResetHookState(BOOL reinstall) {
    PostHookReset(reinstall);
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

static BOOL ToggleValueEquals(HKEY hKey, const wchar_t *valueName, const wchar_t *expected) {
    wchar_t buf[16];
    DWORD type = 0, size = sizeof(buf);
    LONG rc = RegQueryValueExW(hKey, valueName, NULL, &type, (LPBYTE)buf, &size);
    if (rc != ERROR_SUCCESS || type != REG_SZ || size < sizeof(wchar_t)) {
        return FALSE;
    }
    buf[ARRAYSIZE(buf) - 1] = L'\0';
    return (CompareStringOrdinal(buf, -1, expected, -1, FALSE) == CSTR_EQUAL);
}

static void RefreshWindowsHotkeys(void) {
    BOOL ctrlShift = FALSE;
    BOOL grave     = FALSE;
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, TOGGLE_HOTKEY_KEY, 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        ctrlShift = ToggleValueEquals(hKey, L"Language Hotkey", L"2") ||
                    ToggleValueEquals(hKey, L"Hotkey",          L"2") ||
                    ToggleValueEquals(hKey, L"Layout Hotkey",   L"2");
        grave     = ToggleValueEquals(hKey, L"Language Hotkey", L"4") ||
                    ToggleValueEquals(hKey, L"Hotkey",          L"4") ||
                    ToggleValueEquals(hKey, L"Layout Hotkey",   L"4");
        RegCloseKey(hKey);
    }
    InterlockedExchange(&g_ctrlShiftHotkey, ctrlShift ? 1 : 0);
    InterlockedExchange(&g_graveHotkey,     grave     ? 1 : 0);
}

static void NotifyShellLanguageChanged(HKL hkl) {
    if (g_msgShellHook != 0) {
        PostMessageW(HWND_BROADCAST, g_msgShellHook, (WPARAM)HSHELL_LANGUAGE, (LPARAM)hkl);
    }
}

static BOOL QueryImeStatus(HWND imeWnd, DWORD_PTR *outConv, BOOL *outGotOpen, DWORD_PTR *outOpen) {
    if (!imeWnd || !outConv) return FALSE;
    DWORD_PTR conv = 0;
    if (!SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_GETCONVERSIONMODE, 0,
                             SMTO_ABORTIFHUNG | SMTO_NORMAL, IME_MSG_TIMEOUT_MS, &conv)) {
        return FALSE;
    }
    *outConv = conv;

    if (outGotOpen && outOpen) {
        /* Skip the second cross-process message when conversion mode is already non-Hangul */
        if ((conv & IME_CMODE_NATIVE) == 0 || conv == (IME_CMODE_NATIVE | IME_CMODE_FULLSHAPE)) {
            *outGotOpen = FALSE;
            *outOpen = 0;
            return TRUE;
        }
        DWORD_PTR openSt = 0;
        if (SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_GETOPENSTATUS, 0,
                                SMTO_ABORTIFHUNG | SMTO_NORMAL, IME_MSG_TIMEOUT_MS, &openSt)) {
            *outGotOpen = TRUE;
            *outOpen = openSt;
        } else {
            *outGotOpen = FALSE;
            *outOpen = 1;
        }
    }
    return TRUE;
}

static void SendHangulKey(HKL hkl) {
    /* Re-verify foreground is STILL Korean right before injecting VK_HANGUL */
    FocusInfo verify;
    GetActiveFocusInfo(&verify);
    if (verify.lang != AH_LANG_KOREAN) {
        return;
    }

    INPUT inputs[2];
    ZeroMemory(inputs, sizeof(inputs));

    WORD scan = (WORD)MapVirtualKeyExW(VK_HANGUL, MAPVK_VK_TO_VSC, hkl);
    DWORD extFlag = 0;
    if (scan == 0x38) {
        extFlag = KEYEVENTF_EXTENDEDKEY;
    } else if (scan == 0) {
        scan = 0xF2;
    }

    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_HANGUL;
    inputs[0].ki.wScan = scan;
    inputs[0].ki.dwFlags = extFlag;
    inputs[0].ki.dwExtraInfo = AH_INJECTED_TAG;

    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = VK_HANGUL;
    inputs[1].ki.wScan = scan;
    inputs[1].ki.dwFlags = extFlag | KEYEVENTF_KEYUP;
    inputs[1].ki.dwExtraInfo = AH_INJECTED_TAG;

    SendInput(2, inputs, sizeof(INPUT));
}

/* Any held modifier would turn an injected VK_HANGUL into a shortcut (Win+Hangul, Ctrl+Hangul...) */
static BOOL AreSwitchModifiersDown(void) {
    static const int keys[] = { VK_LMENU, VK_RMENU, VK_LSHIFT, VK_RSHIFT,
                                VK_LCONTROL, VK_RCONTROL, VK_LWIN, VK_RWIN };
    for (int i = 0; i < (int)ARRAYSIZE(keys); i++) {
        if (GetAsyncKeyState(keys[i]) & 0x8000) return TRUE;
    }
    return FALSE;
}

/* Last layout request (worker thread only), so presses made before a slow app applies it still count */
typedef struct {
    HWND      target;
    HKL       fromHkl;
    HKL       toHkl;
    ULONGLONG atMs;
} LastSwitch;
static LastSwitch g_lastSwitch = {0};

static LANGID SwitchLayoutNonBlocking(LONG presses, FocusInfo *outInitialInfo, HKL *outNextHkl) {
    FocusInfo info;
    GetActiveFocusInfo(&info);
    if (outInitialInfo) *outInitialInfo = info;
    if (outNextHkl) *outNextHkl = NULL;

    HWND target = info.focus ? info.focus : info.fg;
    if (!target) return 0;

    HKL list[32];
    int count = GetKeyboardLayoutList(ARRAYSIZE(list), list);
    HKL    baseHkl  = info.hkl;
    LANGID baseLang = info.lang;
    BOOL pending = g_lastSwitch.toHkl && g_lastSwitch.target == target &&
                   g_lastSwitch.fromHkl == info.hkl &&
                   GetTickCount64() - g_lastSwitch.atMs < PENDING_SWITCH_MS;
    if (pending) {
        baseHkl  = g_lastSwitch.toHkl;
        baseLang = (LANGID)LOWORD((ULONG_PTR)baseHkl);
    }
    AhLayoutChoice choice = AhLayout_SelectNth(list, count, baseHkl, baseLang, (int)presses);
    if (!choice.found) {
        PostMessageW(target, WM_INPUTLANGCHANGEREQUEST, INPUTLANGCHANGE_FORWARD, 0);
        return AH_LANG_KOREAN;
    }

    if (outNextHkl) *outNextHkl = choice.nextHkl;
    if (pending || choice.nextHkl != info.hkl) { /* An even number of queued presses cancels out */
        SetLastError(0);
        if (!PostMessageW(target, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)choice.nextHkl)) {
            DWORD err = GetLastError();
            if (err == ERROR_ACCESS_DENIED) {
                /* UIPI blocked posting to an elevated/Admin window; do not poison g_lastSwitch */
                return 0;
            }
            if (!info.fg || info.fg == target ||
                !PostMessageW(info.fg, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)choice.nextHkl)) {
                return 0;
            }
        }
        g_lastSwitch.target  = target;
        g_lastSwitch.fromHkl = info.hkl;
        g_lastSwitch.toHkl   = choice.nextHkl;
        g_lastSwitch.atMs    = GetTickCount64();
    }
    return choice.nextLang;
}

static void RunHangulMonitor(BOOL requireSawChange, HKL retryFgHkl, HWND retryFgHwnd, HWND initialTarget) {
    if (!InterlockedCompareExchange(&g_enabled, 1, 1)) return;

    InterlockedExchange(&g_workerMonitoring, 1);

    AhMonitorState ms;
    AhMonitor_Reset(&ms);

    BOOL hiRes = (timeBeginPeriod(1) == TIMERR_NOERROR);
    ULONGLONG startMs = GetTickCount64();
    BOOL retriedFg = FALSE;
    BOOL notifiedShell = FALSE;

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
            InterlockedOr(&g_workFlags, pending & (WORK_RALT_SWITCH | WORK_LANG_SWITCH));
            break;
        }

        ULONGLONG elapsed = GetTickCount64() - startMs;
        FocusInfo info;
        GetActiveFocusInfo(&info);

        /* If child focus didn't switch HKL within FG_RETRY_MS after WM_INPUTLANGCHANGEREQUEST, notify fg */
        if (retryFgHkl && !retriedFg && elapsed >= FG_RETRY_MS &&
            retryFgHwnd && retryFgHwnd != initialTarget &&
            info.lang != (LANGID)LOWORD((ULONG_PTR)retryFgHkl)) {
            PostMessageW(retryFgHwnd, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)retryFgHkl);
            retriedFg = TRUE;
        }

        AhImeObservation obs;
        ZeroMemory(&obs, sizeof(obs));
        obs.lang             = info.lang;
        obs.elapsedMs        = elapsed;
        obs.modifiersDown    = AreSwitchModifiersDown();
        obs.userTyped        = ((pending & WORK_KEY_TYPED) != 0);
        obs.requireSawChange = requireSawChange;

        HWND imeWnd = NULL;
        if (info.lang == AH_LANG_KOREAN) {
            imeWnd = GetTargetImeWnd(&info);
            if (imeWnd) {
                obs.gotConv = QueryImeStatus(imeWnd, &obs.conv, &obs.gotOpen, &obs.openStatus);
            }
        }

        AhImeDecision dec = AhMonitor_Step(&ms, &obs);
        DWORD waitMs = AH_MONITOR_INTERVAL_MS;
        if (dec == AH_IME_SET_IMM && imeWnd) {
            DWORD_PTR dummy = 0;
            notifiedShell = FALSE;
            /* Open IME FIRST, then set native Hangul conversion mode */
            SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_SETOPENSTATUS,
                                1, SMTO_ABORTIFHUNG | SMTO_NORMAL, IME_MSG_TIMEOUT_MS, &dummy);
            SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_SETCONVERSIONMODE,
                                (LPARAM)IME_CMODE_NATIVE, SMTO_ABORTIFHUNG | SMTO_NORMAL, IME_MSG_TIMEOUT_MS, &dummy);
        } else if (dec == AH_IME_SEND_VK_HANGUL) {
            notifiedShell = FALSE;
            SendHangulKey(info.hkl);
        } else if (dec == AH_IME_DONE) {
            if (ms.hangulConfirmed && !notifiedShell) {
                NotifyShellLanguageChanged(info.hkl);
                notifiedShell = TRUE;
            }
            break;
        } else if (dec == AH_IME_CONFIRMED || (info.lang == AH_LANG_KOREAN && !obs.gotConv)) {
            if (dec == AH_IME_CONFIRMED && !notifiedShell) {
                NotifyShellLanguageChanged(info.hkl);
                notifiedShell = TRUE;
            }
            /* Hangul confirmed or IME window unresponsive: release high-res timer early & poll gently */
            if (hiRes) {
                timeEndPeriod(1);
                hiRes = FALSE;
            }
            waitMs = AH_CONFIRMED_INTERVAL_MS;
        }

        WaitForSingleObject(g_hWorkEvent, waitMs);
    }

    if (hiRes) {
        timeEndPeriod(1);
    }
    InterlockedExchange(&g_workerMonitoring, 0);
}

static DWORD WINAPI WorkerThreadProc(LPVOID param) {
    (void)param;
    for (;;) {
        /*
         * Always drain the flags BEFORE sleeping. The waits inside the handlers below may have
         * consumed the auto-reset event while its flag is still pending.
         */
        LONG flags = InterlockedExchange(&g_workFlags, 0);
        if (flags == 0) {
            WaitForSingleObject(g_hWorkEvent, INFINITE);
            continue;
        }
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
            LONG presses = InterlockedExchange(&g_raltPresses, 0);
            if (presses <= 0) continue;

            FocusInfo initInfo;
            HKL nextHkl = NULL;
            LANGID nextLang = SwitchLayoutNonBlocking(presses, &initInfo, &nextHkl);
            HWND initTarget = initInfo.focus ? initInfo.focus : initInfo.fg;

            if (nextLang == AH_LANG_KOREAN) {
                RunHangulMonitor(TRUE, nextHkl, initInfo.fg, initTarget);
            } else if (nextLang != 0) {
                ULONGLONG tStart = GetTickCount64();
                BOOL retriedFg = FALSE;
                for (;;) {
                    FocusInfo check;
                    GetActiveFocusInfo(&check);
                    if (check.lang == nextLang) {
                        NotifyShellLanguageChanged(check.hkl);
                        break;
                    }
                    ULONGLONG elapsed = GetTickCount64() - tStart;
                    if (!retriedFg && elapsed >= FG_RETRY_MS &&
                        nextHkl && initInfo.fg && initInfo.fg != initTarget) {
                        PostMessageW(initInfo.fg, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)nextHkl);
                        retriedFg = TRUE;
                    }
                    if (elapsed >= 60) {
                        break;
                    }
                    if (WaitForSingleObject(g_hWorkEvent, 4) == WAIT_OBJECT_0) {
                        break;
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
 * Ultra-Fast Low-Level Keyboard Hook (dedicated thread -- ZERO blocking calls!)
 * ============================================================================ */

/* Scan code Windows reports for the fake Left Ctrl it inserts before AltGr */
#define SC_ALTGR_FAKE_LCTRL   0x21D

static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_enabled) {
        const KBDLLHOOKSTRUCT *kb = (const KBDLLHOOKSTRUCT *)lParam;
        if (kb->dwExtraInfo == AH_INJECTED_TAG) {
            return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
        }

        DWORD vk = kb->vkCode;
        BOOL isTrackedKey = (vk == VK_LMENU    || vk == VK_LSHIFT   || vk == VK_RSHIFT   ||
                             vk == VK_LCONTROL || vk == VK_RCONTROL ||
                             vk == VK_LWIN     || vk == VK_RWIN     ||
                             vk == VK_SPACE    || vk == VK_HANGUL   || vk == VK_RMENU    ||
                             (g_graveHotkey && vk == VK_OEM_3));
        BOOL stateIdle = (!g_hookState.laltDown && !g_hookState.shiftDown &&
                          !g_hookState.winDown  && !g_hookState.ctrlDown  &&
                          !g_hookState.altGrFresh && !g_hookState.altGrTap);
        /* Zero-syscall fast path for ordinary typing */
        if (!isTrackedKey && stateIdle && !g_workerMonitoring) {
            return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
        }

        BOOL isAltGrCtrl = (vk == VK_LCONTROL && kb->scanCode == SC_ALTGR_FAKE_LCTRL);
        BOOL isRAltKey   = (vk == VK_HANGUL || vk == VK_RMENU);
        BOOL needCtrl    = (g_hookState.ctrlDown || isAltGrCtrl || (g_rightAltSwitch && isRAltKey));
        BOOL needSelf    = (g_rightAltSwitch && isRAltKey && !g_hookState.raltSwallowing);

        AhKeyEvent ev;
        ev.vkCode          = vk;
        ev.extraInfo       = kb->dwExtraInfo;
        ev.isDown          = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        ev.isUp            = (wParam == WM_KEYUP   || wParam == WM_SYSKEYUP);
        ev.osLAltDown      = g_hookState.laltDown  ? ((GetAsyncKeyState(VK_LMENU) & 0x8000) != 0) : FALSE;
        ev.osShiftDown     = g_hookState.shiftDown ? (((GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0) ||
                                                      ((GetAsyncKeyState(VK_RSHIFT) & 0x8000) != 0)) : FALSE;
        ev.osWinDown       = g_hookState.winDown   ? (((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
                                                      ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0)) : FALSE;
        ev.osCtrlDown      = needCtrl              ? ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) : FALSE;
        ev.timeMs          = kb->time;
        ev.osSelfDown      = needSelf              ? ((GetAsyncKeyState((int)vk) & 0x8000) != 0) : FALSE;
        ev.isAltGrCtrl     = isAltGrCtrl;
        ev.ctrlShiftSwitch = (g_ctrlShiftHotkey != 0);
        ev.graveSwitch     = (g_graveHotkey != 0);

        AhHookResult r = AhHook_ProcessKey(&g_hookState, &ev,
                                           g_enabled != 0,
                                           g_rightAltSwitch != 0,
                                           g_workerMonitoring != 0);

        if (r.action == AH_ACT_LANG_SWITCH)      SignalWorker(WORK_LANG_SWITCH);
        else if (r.action == AH_ACT_RALT_SWITCH) SignalWorker(WORK_RALT_SWITCH);
        else if (r.action == AH_ACT_KEY_TYPED)   SignalWorker(WORK_KEY_TYPED);
        else if (r.action == AH_ACT_CANCEL)      SignalWorker(WORK_CANCEL);

        if (r.disposition == AH_HOOK_SWALLOW) {
            return 1;
        }
    }
    return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
}

/*
 * Owns the hook and does nothing else, so slow tray, disk or shell calls on the UI thread can
 * never delay keystrokes or make Windows drop the hook for exceeding LowLevelHooksTimeout.
 */
static DWORD WINAPI HookThreadProc(LPVOID param) {
    HANDLE hReady = (HANDLE)param;
    MSG msg;
    PeekMessageW(&msg, NULL, WM_USER, WM_USER, PM_NOREMOVE); /* Create the message queue */
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, g_hInst, 0);
    BOOL ok = (g_kbHook != NULL);
    SetEvent(hReady); /* hReady may be closed by the UI thread from here on */
    if (!ok) return 1;

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.hwnd == NULL && msg.message == WM_HOOK_RESET) {
            AhHook_Reset(&g_hookState);
            if (msg.wParam) {
                /* Windows gives no notice when it drops a hook; renew it after sleep or unlock */
                HHOOK renewed = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, g_hInst, 0);
                if (renewed) {
                    UnhookWindowsHookEx(g_kbHook);
                    g_kbHook = renewed;
                }
            }
            continue;
        }
        DispatchMessageW(&msg);
    }
    UnhookWindowsHookEx(g_kbHook);
    g_kbHook = NULL;
    return 0;
}

static BOOL StartHookThread(void) {
    HANDLE hReady = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!hReady) return FALSE;
    g_hHookThread = CreateThread(NULL, 0, HookThreadProc, hReady, 0, &g_hookThreadId);
    if (g_hHookThread) {
        WaitForSingleObject(hReady, INFINITE);
    }
    CloseHandle(hReady);
    return g_hHookThread != NULL && g_kbHook != NULL;
}

static void StopThreads(void) {
    if (g_hHookThread) {
        PostThreadMessageW(g_hookThreadId, WM_QUIT, 0, 0);
        WaitForSingleObject(g_hHookThread, 1000);
        CloseHandle(g_hHookThread);
        g_hHookThread = NULL;
    }
    if (g_hWorkerThread) {
        SignalWorker(WORK_QUIT);
        WaitForSingleObject(g_hWorkerThread, 1000);
        CloseHandle(g_hWorkerThread);
        g_hWorkerThread = NULL;
    }
}

/* ============================================================================
 * 100% Portable INI Preferences (AutoHangul.ini beside EXE -- ZERO Registry!)
 * ============================================================================ */

static BOOL GetIniPath(wchar_t *outBuf, DWORD cap) {
    wchar_t exePath[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return FALSE;
    return AhPath_BuildSiblingFile(exePath, INI_FILE_NAME, outBuf, cap);
}

static BOOL LoadRightAltSwitchPref(void) {
    wchar_t iniPath[MAX_PATH];
    if (!GetIniPath(iniPath, ARRAYSIZE(iniPath))) {
        return FALSE;
    }
    return (GetPrivateProfileIntW(INI_SECTION, INI_KEY_RALT_SWITCH, 0, iniPath) != 0);
}

static BOOL SaveRightAltSwitchPref(BOOL enable) {
    wchar_t iniPath[MAX_PATH];
    if (!GetIniPath(iniPath, ARRAYSIZE(iniPath))) {
        return FALSE;
    }
    return WritePrivateProfileStringW(INI_SECTION, INI_KEY_RALT_SWITCH,
                                      enable ? L"1" : L"0", iniPath);
}

/* ============================================================================
 * Zero-Registry Windows Startup (Standard Startup Folder AutoHangul.lnk)
 * ============================================================================ */

static BOOL GetStartupShortcutPath(wchar_t *outBuf, DWORD cap) {
    wchar_t dir[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_STARTUP, NULL, SHGFP_TYPE_CURRENT, dir))) {
        return FALSE;
    }
    DWORD dirLen = (DWORD)lstrlenW(dir);
    BOOL needSlash = (dirLen > 0 && dir[dirLen - 1] != L'\\');
    if (dirLen + (needSlash ? 1 : 0) + (DWORD)lstrlenW(STARTUP_LNK_NAME) + 1 > cap) {
        return FALSE;
    }
    lstrcpynW(outBuf, dir, (int)cap);
    if (needSlash) lstrcatW(outBuf, L"\\");
    lstrcatW(outBuf, STARTUP_LNK_NAME);
    return TRUE;
}

static BOOL IsApprovedByTaskManager(const wchar_t *approvedKey, const wchar_t *valueName) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, approvedKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return TRUE;
    }
    BYTE data[32];
    DWORD type = 0, size = sizeof(data);
    LONG rc = RegQueryValueExW(hKey, valueName, NULL, &type, data, &size);
    RegCloseKey(hKey);

    if (rc != ERROR_SUCCESS || type != REG_BINARY || size < 1) {
        return TRUE;
    }
    return ((data[0] & 0x01) == 0);
}

static BOOL IsStartupApprovedInTaskManager(void) {
    return IsApprovedByTaskManager(STARTUP_APPR_KEY, STARTUP_LNK_NAME);
}

static BOOL StartupShortcutExists(void) {
    wchar_t lnkPath[MAX_PATH];
    return GetStartupShortcutPath(lnkPath, ARRAYSIZE(lnkPath)) &&
           GetFileAttributesW(lnkPath) != INVALID_FILE_ATTRIBUTES;
}

static BOOL IsStartupEnabled(void) {
    return StartupShortcutExists() && IsStartupApprovedInTaskManager();
}

static BOOL SetStartupEnabled(BOOL enable) {
    wchar_t lnkPath[MAX_PATH];
    if (!GetStartupShortcutPath(lnkPath, ARRAYSIZE(lnkPath))) {
        return FALSE;
    }

    if (!enable) {
        if (DeleteFileW(lnkPath)) return TRUE;
        return (GetLastError() == ERROR_FILE_NOT_FOUND);
    }

    wchar_t selfPath[MAX_PATH];
    wchar_t workDir[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, selfPath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return FALSE;
    if (!AhPath_GetParentDir(selfPath, workDir, ARRAYSIZE(workDir))) return FALSE;

    HRESULT hrInit = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    BOOL needUninit = SUCCEEDED(hrInit);
    if (FAILED(hrInit) && hrInit != RPC_E_CHANGED_MODE) {
        return FALSE;
    }

    BOOL ok = FALSE;
    IShellLinkW *pLink = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                   &IID_IShellLinkW, (void **)&pLink)) && pLink) {
        IShellLinkW_SetPath(pLink, selfPath);
        IShellLinkW_SetWorkingDirectory(pLink, workDir);
        IShellLinkW_SetDescription(pLink, L"AutoHangul - Always start Korean IME in Hangul mode");

        IPersistFile *pFile = NULL;
        if (SUCCEEDED(IShellLinkW_QueryInterface(pLink, &IID_IPersistFile, (void **)&pFile)) && pFile) {
            ok = SUCCEEDED(IPersistFile_Save(pFile, lnkPath, TRUE));
            IPersistFile_Release(pFile);
        }
        IShellLinkW_Release(pLink);
    }

    if (needUninit) CoUninitialize();
    return ok;
}

static void SyncStartupPathIfNeeded(void) {
    wchar_t lnkPath[MAX_PATH];
    if (!GetStartupShortcutPath(lnkPath, ARRAYSIZE(lnkPath))) return;
    if (GetFileAttributesW(lnkPath) == INVALID_FILE_ATTRIBUTES) return;
    if (!IsStartupApprovedInTaskManager()) return;

    wchar_t selfPath[MAX_PATH];
    DWORD selfLen = GetModuleFileNameW(NULL, selfPath, ARRAYSIZE(selfPath));
    if (selfLen == 0 || selfLen >= ARRAYSIZE(selfPath)) return;

    HRESULT hrInit = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    BOOL needUninit = SUCCEEDED(hrInit);
    if (FAILED(hrInit) && hrInit != RPC_E_CHANGED_MODE) return;

    wchar_t targetPath[MAX_PATH] = {0};
    IShellLinkW *pLink = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                   &IID_IShellLinkW, (void **)&pLink)) && pLink) {
        IPersistFile *pFile = NULL;
        if (SUCCEEDED(IShellLinkW_QueryInterface(pLink, &IID_IPersistFile, (void **)&pFile)) && pFile) {
            if (SUCCEEDED(IPersistFile_Load(pFile, lnkPath, STGM_READ))) {
                IShellLinkW_GetPath(pLink, targetPath, ARRAYSIZE(targetPath), NULL, 0);
            }
            IPersistFile_Release(pFile);
        }
        IShellLinkW_Release(pLink);
    }
    if (needUninit) CoUninitialize();

    if (targetPath[0] != L'\0' &&
        CompareStringOrdinal(targetPath, -1, selfPath, -1, TRUE) != CSTR_EQUAL &&
        GetFileAttributesW(targetPath) == INVALID_FILE_ATTRIBUTES) {
        SetStartupEnabled(TRUE);
    }
}

/*
 * v1.0 - v1.2 stored autostart and the Right Alt option in the registry. Move them to the
 * Startup shortcut / INI file and delete them, otherwise the old Run entry keeps starting
 * AutoHangul even when "Start with Windows" is off. Nothing is ever written to the registry.
 */
static void MigrateLegacyRegistry(void) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, LEGACY_RUN_KEY, LEGACY_RUN_VALUE,
                     RRF_RT_REG_SZ, NULL, NULL, &size) == ERROR_SUCCESS) {
        BOOL wanted = IsApprovedByTaskManager(LEGACY_RUN_APPR_KEY, LEGACY_RUN_VALUE);
        if (!wanted || StartupShortcutExists() || SetStartupEnabled(TRUE)) {
            RegDeleteKeyValueW(HKEY_CURRENT_USER, LEGACY_RUN_KEY, LEGACY_RUN_VALUE);
            RegDeleteKeyValueW(HKEY_CURRENT_USER, LEGACY_RUN_APPR_KEY, LEGACY_RUN_VALUE);
        }
    }

    DWORD ralt = 0;
    size = sizeof(ralt);
    if (RegGetValueW(HKEY_CURRENT_USER, LEGACY_CONFIG_KEY, INI_KEY_RALT_SWITCH,
                     RRF_RT_REG_DWORD, NULL, &ralt, &size) == ERROR_SUCCESS) {
        wchar_t iniPath[MAX_PATH];
        BOOL haveIni = GetIniPath(iniPath, ARRAYSIZE(iniPath)) &&
                       GetFileAttributesW(iniPath) != INVALID_FILE_ATTRIBUTES;
        if (haveIni || SaveRightAltSwitchPref(ralt != 0)) {
            RegDeleteKeyValueW(HKEY_CURRENT_USER, LEGACY_CONFIG_KEY, INI_KEY_RALT_SWITCH);
            RegDeleteKeyW(HKEY_CURRENT_USER, LEGACY_CONFIG_KEY);
        }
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

static void DestroyTrayIcons(void) {
    if (g_iconActive) { DestroyIcon(g_iconActive); g_iconActive = NULL; }
    if (g_iconPaused) { DestroyIcon(g_iconPaused); g_iconPaused = NULL; }
}

static void LoadTrayIcons(void) {
    int cx = GetSystemMetrics(SM_CXSMICON);
    int cy = GetSystemMetrics(SM_CYSMICON);
    if (cx <= 0) cx = 16;
    if (cy <= 0) cy = 16;

    DestroyTrayIcons();

    BOOL lightTaskbar = IsSystemUsingLightTaskbar();
    WORD activeId = lightTaskbar ? IDI_APP_ACTIVE_DARK : IDI_APP_ACTIVE_WHITE;
    WORD pausedId = lightTaskbar ? IDI_APP_PAUSED_DARK : IDI_APP_PAUSED_WHITE;

    g_iconActive = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(activeId),
                                     IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR);
    g_iconPaused = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(pausedId),
                                     IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR);
    /* Fallbacks are copies, so each handle is owned and destroyed exactly once */
    if (!g_iconActive) g_iconActive = CopyIcon(LoadIconW(NULL, IDI_APPLICATION));
    if (!g_iconPaused && g_iconActive) g_iconPaused = CopyIcon(g_iconActive);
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

    /* NIM_ADD can time out at logon although the icon was added; NIM_MODIFY tells the two apart */
    if (Shell_NotifyIconW(NIM_ADD, &g_nid) || Shell_NotifyIconW(NIM_MODIFY, &g_nid)) {
        g_trayAdded = TRUE;
        g_trayRetries = 0;
        KillTimer(hwnd, TIMER_TRAY_RETRY);
    } else if (!g_trayAdded && g_trayRetries < TRAY_RETRY_MAX) {
        g_trayRetries++;
        SetTimer(hwnd, TIMER_TRAY_RETRY, TRAY_RETRY_MS, NULL);
    } else {
        /* Give up; the TaskbarCreated broadcast starts over when Explorer comes back */
        KillTimer(hwnd, TIMER_TRAY_RETRY);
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

static void ShowTrayNotice(const wchar_t *text) {
    if (!g_trayAdded) return;
    NOTIFYICONDATAW nid = g_nid;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_WARNING;
    lstrcpynW(nid.szInfoTitle, L"AutoHangul", ARRAYSIZE(nid.szInfoTitle));
    lstrcpynW(nid.szInfo, text, ARRAYSIZE(nid.szInfo));
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void ToggleEnabled(void) {
    LONG nextVal = g_enabled ? 0 : 1;
    InterlockedExchange(&g_enabled, nextVal);
    if (!nextVal) ResetHookState(FALSE);
    UpdateTrayState();
}

static void ToggleStartup(HWND hwnd) {
    if (IsStartupEnabled()) {
        if (!SetStartupEnabled(FALSE)) {
            ShowTrayNotice(L"Could not remove the shortcut from the Startup folder.");
        }
    } else if (!SetStartupEnabled(TRUE)) {
        ShowTrayNotice(L"Could not create the shortcut in the Startup folder.");
    } else if (!IsStartupApprovedInTaskManager()) {
        /* Only the user can undo this: the switch is stored in the registry by Windows */
        ShowTrayNotice(L"Windows is blocking AutoHangul at startup. Turn it on in Settings > Apps > Startup.");
        ShellExecuteW(hwnd, L"open", L"ms-settings:startupapps", NULL, NULL, SW_SHOWNORMAL);
    }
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
    BOOL startupBlocked = StartupShortcutExists() && !IsStartupApprovedInTaskManager();
    AppendMenuW(hMenu, MF_STRING | (IsStartupEnabled() ? MF_CHECKED : MF_UNCHECKED),
                ID_MENU_STARTUP, startupBlocked ? L"Start with Windows (blocked in Task Manager)"
                                                : L"Start with Windows");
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
        RefreshWindowsHotkeys();
        PostHookReset(FALSE);
        return 0;

    case WM_APP_QUIT_SIGNAL:
        DestroyWindow(hwnd);
        return 0;

    case WM_SETTINGCHANGE:
        RefreshWindowsHotkeys();
        if (lParam && lstrcmpiW((LPCWSTR)lParam, L"ImmersiveColorSet") == 0) {
            LoadTrayIcons();
            UpdateTrayState();
        }
        return 0;

    case WM_POWERBROADCAST:
        if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
            RefreshWindowsHotkeys();
            ResetHookState(TRUE);
        }
        return TRUE;

    case WM_WTSSESSION_CHANGE:
        if (wParam == WTS_SESSION_LOCK || wParam == WTS_SESSION_UNLOCK) {
            if (wParam == WTS_SESSION_UNLOCK) {
                RefreshWindowsHotkeys();
            }
            ResetHookState(wParam == WTS_SESSION_UNLOCK);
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
            ToggleEnabled();
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case ID_MENU_ENABLE:
            ToggleEnabled();
            break;
        case ID_MENU_RALT_SWITCH: {
            LONG nextVal = g_rightAltSwitch ? 0 : 1;
            InterlockedExchange(&g_rightAltSwitch, nextVal);
            PostHookReset(FALSE);
            if (!SaveRightAltSwitchPref(nextVal != 0)) {
                ShowTrayNotice(L"Could not save this setting next to AutoHangul.exe (read-only folder?). "
                               L"It will be lost when AutoHangul exits.");
            }
            break;
        }
        case ID_MENU_STARTUP:
            ToggleStartup(hwnd);
            break;
        case ID_MENU_EXIT:
            DestroyWindow(hwnd);
            break;
        }
        return 0;

    case WM_DESTROY:
        ResetHookState(FALSE);
        KillTimer(hwnd, TIMER_TRAY_RETRY);
        WTSUnRegisterSessionNotification(hwnd);
        if (g_trayAdded) {
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            g_trayAdded = FALSE;
        }
        DestroyTrayIcons();
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

typedef LONG (NTAPI *PFN_NtQueryTimerResolution)(ULONG *, ULONG *, ULONG *);

static void DiagWrite(HANDLE hOut, const char *s) {
    if (!hOut || hOut == INVALID_HANDLE_VALUE || !s) return;
    DWORD written = 0;
    WriteFile(hOut, s, (DWORD)lstrlenA(s), &written, NULL);
}

static int RunDiagnostics(void) {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    BOOL attached = FALSE;
    if (!hOut || hOut == INVALID_HANDLE_VALUE || GetFileType(hOut) == FILE_TYPE_UNKNOWN) {
        attached = AttachConsole(ATTACH_PARENT_PROCESS);
        if (attached) {
            hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        }
    }

    char line[512];
    DiagWrite(hOut, "=== AutoHangul Diagnostics ===\r\n");

    _snprintf_s(line, sizeof(line), _TRUNCATE, "AppID        : %ls\r\n", AH_APP_ID);
    DiagWrite(hOut, line);
    _snprintf_s(line, sizeof(line), _TRUNCATE, "Running      : %s\r\n",
                FindWindowW(CLASS_NAME, NULL) ? "YES" : "NO");
    DiagWrite(hOut, line);

    wchar_t iniPath[MAX_PATH] = {0};
    BOOL haveIni = GetIniPath(iniPath, ARRAYSIZE(iniPath));
    _snprintf_s(line, sizeof(line), _TRUNCATE, "INI Path     : %ls (%s)\r\n",
                haveIni ? iniPath : L"(unavailable)",
                (haveIni && GetFileAttributesW(iniPath) != INVALID_FILE_ATTRIBUTES) ? "exists" : "not found");
    DiagWrite(hOut, line);
    _snprintf_s(line, sizeof(line), _TRUNCATE, "RightAltMode : %s\r\n",
                LoadRightAltSwitchPref() ? "ON (1-key language switch)" : "OFF (default Hangul toggle)");
    DiagWrite(hOut, line);

    BOOL lnkExists = StartupShortcutExists();
    BOOL approved  = IsStartupApprovedInTaskManager();
    _snprintf_s(line, sizeof(line), _TRUNCATE, "Startup .lnk : %s (TaskManagerApproved=%s)\r\n",
                lnkExists ? "present" : "absent", approved ? "YES" : "NO");
    DiagWrite(hOut, line);

    RefreshWindowsHotkeys();
    BOOL ctrlShift = (g_ctrlShiftHotkey != 0);
    BOOL grave     = (g_graveHotkey != 0);
    UINT shellMsg  = RegisterWindowMessageW(L"SHELLHOOK");
    _snprintf_s(line, sizeof(line), _TRUNCATE, "ToggleHotkey : %s\r\n",
                (ctrlShift && grave) ? "Ctrl+Shift + Grave(~) detected (supported)" :
                ctrlShift            ? "Ctrl+Shift detected (supported)" :
                grave                ? "Grave Accent(~) detected (supported)" :
                                       "Left Alt+Shift / Win+Space");
    DiagWrite(hOut, line);
    _snprintf_s(line, sizeof(line), _TRUNCATE, "ShellHookMsg : 0x%X (HSHELL_LANGUAGE sync %s)\r\n",
                shellMsg, shellMsg ? "ready" : "unavailable");
    DiagWrite(hOut, line);

    HKL list[32];
    int count = GetKeyboardLayoutList(ARRAYSIZE(list), list);
    _snprintf_s(line, sizeof(line), _TRUNCATE, "HKL Count    : %d\r\n", count);
    DiagWrite(hOut, line);
    for (int i = 0; i < count; i++) {
        LANGID lid = (LANGID)LOWORD((ULONG_PTR)list[i]);
        UINT scHangul = MapVirtualKeyExW(VK_HANGUL, MAPVK_VK_TO_VSC, list[i]);
        UINT scRMenu  = MapVirtualKeyExW(VK_RMENU,  MAPVK_VK_TO_VSC, list[i]);
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "  HKL[%d]     : 0x%p (LANGID=0x%04X, VK_HANGUL vsc=0x%X, VK_RMENU vsc=0x%X)\r\n",
                    i, (void *)list[i], (unsigned)lid, scHangul, scRMenu);
        DiagWrite(hOut, line);
    }

    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    if (hNtdll) {
        PFN_NtQueryTimerResolution pQuery =
            (PFN_NtQueryTimerResolution)GetProcAddress(hNtdll, "NtQueryTimerResolution");
        if (pQuery) {
            ULONG tMin = 0, tMax = 0, tCur = 0;
            if (pQuery(&tMin, &tMax, &tCur) == 0) {
                _snprintf_s(line, sizeof(line), _TRUNCATE,
                            "TimerRes     : min=%.3f ms, max=%.3f ms, current=%.3f ms\r\n",
                            tMin / 10000.0, tMax / 10000.0, tCur / 10000.0);
                DiagWrite(hOut, line);
            }
        }
    }

    /* Micro-benchmark: idle fast-path (0 syscalls) vs modifier path (GetAsyncKeyState) */
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    const int N_FAST = 100000;
    const int N_MOD  = 10000;
    volatile int sink = 0;

    QueryPerformanceCounter(&t0);
    for (int i = 0; i < N_FAST; i++) {
        DWORD vk = (DWORD)('A' + (i % 26));
        BOOL isTracked = (vk == VK_LMENU || vk == VK_LSHIFT || vk == VK_RSHIFT ||
                          vk == VK_LCONTROL || vk == VK_RCONTROL ||
                          vk == VK_LWIN || vk == VK_RWIN ||
                          vk == VK_SPACE || vk == VK_HANGUL || vk == VK_RMENU);
        if (!isTracked) sink++;
    }
    QueryPerformanceCounter(&t1);
    double fastNs = ((double)(t1.QuadPart - t0.QuadPart) * 1e9) / (double)freq.QuadPart / N_FAST;

    QueryPerformanceCounter(&t0);
    for (int i = 0; i < N_MOD; i++) {
        sink += (GetAsyncKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
    }
    QueryPerformanceCounter(&t1);
    double mod1Us = ((double)(t1.QuadPart - t0.QuadPart) * 1e6) / (double)freq.QuadPart / N_MOD;

    QueryPerformanceCounter(&t0);
    for (int i = 0; i < N_MOD; i++) {
        sink += (GetAsyncKeyState(VK_LMENU)   & 0x8000) ? 1 : 0;
        sink += (GetAsyncKeyState(VK_LSHIFT)  & 0x8000) ? 1 : 0;
        sink += (GetAsyncKeyState(VK_RSHIFT)  & 0x8000) ? 1 : 0;
        sink += (GetAsyncKeyState(VK_LWIN)    & 0x8000) ? 1 : 0;
        sink += (GetAsyncKeyState(VK_RWIN)    & 0x8000) ? 1 : 0;
        sink += (GetAsyncKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
        sink += (GetAsyncKeyState('A')        & 0x8000) ? 1 : 0;
    }
    QueryPerformanceCounter(&t1);
    double old7Us = ((double)(t1.QuadPart - t0.QuadPart) * 1e6) / (double)freq.QuadPart / N_MOD;

    _snprintf_s(line, sizeof(line), _TRUNCATE,
                "Bench Fast   : %.1f ns/key (0 syscalls, ordinary typing)\r\n"
                "Bench Mod1   : %.3f us/key (1 GetAsyncKeyState)\r\n"
                "Bench Old7   : %.3f us/key (old 7x GetAsyncKeyState)\r\n",
                fastNs, mod1Us, old7Us);
    DiagWrite(hOut, line);
    (void)sink;

    if (attached) FreeConsole();
    return 0;
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR lpCmdLine, int nCmdShow) {
    (void)hPrevInstance;
    (void)lpCmdLine;
    (void)nCmdShow;
    g_hInst = hInstance;

    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1) {
        AhCliCommand cmd = AhCli_ParseArgs(argc, (const wchar_t *const *)argv);
        LocalFree(argv);

        if (cmd == AH_CLI_STOP) {
            HWND existing = FindWindowW(CLASS_NAME, NULL);
            if (existing) PostMessageW(existing, WM_APP_QUIT_SIGNAL, 0, 0);
            return 0;
        }
        if (cmd == AH_CLI_STATUS) {
            return FindWindowW(CLASS_NAME, NULL) ? 0 : 1;
        }
        if (cmd == AH_CLI_INSTALL_STARTUP) {
            if (!SetStartupEnabled(TRUE)) return 1;
            return IsStartupApprovedInTaskManager() ? 0 : EXIT_STARTUP_BLOCKED;
        }
        if (cmd == AH_CLI_REMOVE_STARTUP) {
            return SetStartupEnabled(FALSE) ? 0 : 1;
        }
        if (cmd == AH_CLI_ENABLE_RALT) {
            int ok = SaveRightAltSwitchPref(TRUE) ? 0 : 1;
            HWND existing = FindWindowW(CLASS_NAME, NULL);
            if (existing) PostMessageW(existing, WM_APP_RELOAD_CONFIG, 0, 0);
            return ok;
        }
        if (cmd == AH_CLI_DISABLE_RALT) {
            int ok = SaveRightAltSwitchPref(FALSE) ? 0 : 1;
            HWND existing = FindWindowW(CLASS_NAME, NULL);
            if (existing) PostMessageW(existing, WM_APP_RELOAD_CONFIG, 0, 0);
            return ok;
        }
        if (cmd == AH_CLI_DIAG) {
            return RunDiagnostics();
        }
        if (cmd == AH_CLI_UNKNOWN) {
            return 2;
        }
    } else if (argv) {
        LocalFree(argv);
    }

    HANDLE hMutex = CreateMutexW(NULL, TRUE, MUTEX_NAME);
    if (!hMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    MigrateLegacyRegistry();
    SyncStartupPathIfNeeded();
    InterlockedExchange(&g_rightAltSwitch, LoadRightAltSwitchPref() ? 1 : 0);
    RefreshWindowsHotkeys();
    g_msgTaskbar   = RegisterWindowMessageW(L"TaskbarCreated");
    g_msgShellHook = RegisterWindowMessageW(L"SHELLHOOK");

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

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ACTIVE_WHITE));
    wc.lpszClassName = CLASS_NAME;
    if (!RegisterClassExW(&wc)) {
        StopThreads();
        CloseHandle(g_hWorkEvent);
        CloseHandle(hMutex);
        return 1;
    }

    g_hwnd = CreateWindowExW(0, CLASS_NAME, L"AutoHangul", WS_OVERLAPPED,
                             0, 0, 0, 0, NULL, NULL, hInstance, NULL);
    if (!g_hwnd) {
        StopThreads();
        CloseHandle(g_hWorkEvent);
        CloseHandle(hMutex);
        return 1;
    }

    WTSRegisterSessionNotification(g_hwnd, NOTIFY_FOR_THIS_SESSION);
    LoadTrayIcons();
    AddOrRefreshTrayIcon(g_hwnd);

    if (!StartHookThread()) {
        DestroyWindow(g_hwnd);
        StopThreads();
        CloseHandle(g_hWorkEvent);
        CloseHandle(hMutex);
        return 1;
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    StopThreads();
    CloseHandle(g_hWorkEvent);
    CloseHandle(hMutex);
    return 0;
}
