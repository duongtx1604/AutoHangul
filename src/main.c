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

#define WM_APP_TRAY           (WM_APP + 1)
#define WM_APP_QUIT_SIGNAL    (WM_APP + 2)
#define WM_APP_RELOAD_CONFIG  (WM_APP + 3)

#define TIMER_TRAY_RETRY      1
#define TRAY_RETRY_MS         1000
#define TRAY_RETRY_MAX        30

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

static const wchar_t CLASS_NAME[]          = L"AutoHangulHiddenWnd";
static const wchar_t MUTEX_NAME[]          = L"Local\\AutoHangulSingleInstance";
static const wchar_t THEME_KEY_PATH[]      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
static const wchar_t STARTUP_APPR_KEY[]    = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";
static const wchar_t STARTUP_LNK_NAME[]    = L"AutoHangul.lnk";
static const wchar_t INI_FILE_NAME[]       = L"AutoHangul.ini";
static const wchar_t INI_SECTION[]         = L"Settings";
static const wchar_t INI_KEY_RALT_SWITCH[] = L"RightAltSwitchLang";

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
static HANDLE          g_hWorkEvent       = NULL;
static HANDLE          g_hWorkerThread    = NULL;

/* Hook-thread-only state (NEVER touched from Worker Thread) */
static AhHookState     g_hookState        = {0};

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
    AhHook_Reset(&g_hookState);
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

static BOOL QueryImeStatus(HWND imeWnd, DWORD_PTR *outConv, BOOL *outGotOpen, DWORD_PTR *outOpen) {
    if (!imeWnd || !outConv) return FALSE;
    DWORD_PTR conv = 0;
    if (!SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_GETCONVERSIONMODE, 0,
                             SMTO_ABORTIFHUNG | SMTO_NORMAL, 35, &conv)) {
        return FALSE;
    }
    *outConv = conv;

    if (outGotOpen && outOpen) {
        DWORD_PTR openSt = 0;
        if (SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_GETOPENSTATUS, 0,
                                SMTO_ABORTIFHUNG | SMTO_NORMAL, 35, &openSt)) {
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

static BOOL AreSwitchModifiersDown(void) {
    return ((GetAsyncKeyState(VK_LMENU)  & 0x8000) != 0) ||
           ((GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0) ||
           ((GetAsyncKeyState(VK_RSHIFT) & 0x8000) != 0);
}

static LANGID SwitchToNextLayoutNonBlocking(FocusInfo *outInitialInfo, HKL *outNextHkl) {
    FocusInfo info;
    GetActiveFocusInfo(&info);
    if (outInitialInfo) *outInitialInfo = info;
    if (outNextHkl) *outNextHkl = NULL;

    HWND target = info.focus ? info.focus : info.fg;
    if (!target) return 0;

    HKL list[32];
    int count = GetKeyboardLayoutList(ARRAYSIZE(list), list);
    AhLayoutChoice choice = AhLayout_SelectNext(list, count, info.hkl, info.lang);
    if (!choice.found) {
        PostMessageW(target, WM_INPUTLANGCHANGEREQUEST, INPUTLANGCHANGE_FORWARD, 0);
        return AH_LANG_KOREAN;
    }

    if (outNextHkl) *outNextHkl = choice.nextHkl;
    PostMessageW(target, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)choice.nextHkl);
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
            SetEvent(g_hWorkEvent);
            break;
        }

        ULONGLONG elapsed = GetTickCount64() - startMs;
        FocusInfo info;
        GetActiveFocusInfo(&info);

        /* If child focus didn't switch HKL within 20 ms after WM_INPUTLANGCHANGEREQUEST, notify fg */
        if (retryFgHkl && !retriedFg && elapsed >= 20 &&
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
        if (dec == AH_IME_SET_IMM && imeWnd) {
            DWORD_PTR dummy = 0;
            /* Open IME FIRST, then set native Hangul conversion mode */
            SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_SETOPENSTATUS,
                                1, SMTO_ABORTIFHUNG | SMTO_NORMAL, 35, &dummy);
            SendMessageTimeoutW(imeWnd, WM_IME_CONTROL, IMC_SETCONVERSIONMODE,
                                (LPARAM)IME_CMODE_NATIVE, SMTO_ABORTIFHUNG | SMTO_NORMAL, 35, &dummy);
        } else if (dec == AH_IME_SEND_VK_HANGUL) {
            SendHangulKey(info.hkl);
        } else if (dec == AH_IME_DONE) {
            break;
        }

        WaitForSingleObject(g_hWorkEvent, AH_MONITOR_INTERVAL_MS);
    }

    if (hiRes) {
        timeEndPeriod(1);
    }
    InterlockedExchange(&g_workerMonitoring, 0);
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

            if (nextLang == AH_LANG_KOREAN) {
                RunHangulMonitor(TRUE, nextHkl, initInfo.fg, initTarget);
            } else if (nextHkl && initInfo.fg && initInfo.fg != initTarget) {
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

        AhKeyEvent ev;
        ev.vkCode             = kb->vkCode;
        ev.extraInfo          = kb->dwExtraInfo;
        ev.isDown             = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        ev.isUp               = (wParam == WM_KEYUP   || wParam == WM_SYSKEYUP);
        ev.osLAltDown         = ((GetAsyncKeyState(VK_LMENU)   & 0x8000) != 0);
        ev.osShiftDown        = ((GetAsyncKeyState(VK_LSHIFT)  & 0x8000) != 0) ||
                                ((GetAsyncKeyState(VK_RSHIFT)  & 0x8000) != 0);
        ev.osWinDown          = ((GetAsyncKeyState(VK_LWIN)    & 0x8000) != 0) ||
                                ((GetAsyncKeyState(VK_RWIN)    & 0x8000) != 0);
        ev.osCtrlDown         = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
        ev.timeMs             = kb->time;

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

static BOOL IsStartupApprovedInTaskManager(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, STARTUP_APPR_KEY, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return TRUE;
    }
    BYTE data[32];
    DWORD type = 0, size = sizeof(data);
    LONG rc = RegQueryValueExW(hKey, STARTUP_LNK_NAME, NULL, &type, data, &size);
    RegCloseKey(hKey);

    if (rc != ERROR_SUCCESS || type != REG_BINARY || size < 1) {
        return TRUE;
    }
    return ((data[0] & 0x01) == 0);
}

static BOOL IsStartupEnabled(void) {
    wchar_t lnkPath[MAX_PATH];
    if (!GetStartupShortcutPath(lnkPath, ARRAYSIZE(lnkPath))) {
        return FALSE;
    }
    if (GetFileAttributesW(lnkPath) == INVALID_FILE_ATTRIBUTES) {
        return FALSE;
    }
    return IsStartupApprovedInTaskManager();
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
    if (GetModuleFileNameW(NULL, selfPath, ARRAYSIZE(selfPath)) == 0) return;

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
        lstrcmpiW(targetPath, selfPath) != 0 &&
        GetFileAttributesW(targetPath) == INVALID_FILE_ATTRIBUTES) {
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
        g_hookState.raltSwallowing = FALSE;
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
            g_hookState.raltSwallowing = FALSE;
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
            return SetStartupEnabled(TRUE) ? 0 : 1;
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
