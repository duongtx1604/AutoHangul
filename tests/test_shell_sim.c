/*
 * Runs the real worker, tray and startup code from main.c in-process, with the Win32 input, IME,
 * tray and registry calls replaced by fakes. No keys are sent and no user setting is touched.
 */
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
#include <limits.h>
#include "test_framework.h"

#define KOR    ((HKL)(ULONG_PTR)0x04120412)
#define VIE    ((HKL)(ULONG_PTR)0x0409042A)
#define FG     ((HWND)0x100)
#define FOCUS  ((HWND)0x200)
#define IMEWND ((HWND)0x300)

/* --- Fake desktop: one foreground app with a focused child control --- */
static HKL volatile  f_hkl;          /* Layout of the focused thread */
static BOOL volatile f_appliesPost;  /* App applies WM_INPUTLANGCHANGEREQUEST at once */
static BOOL volatile f_acceptsImm;   /* App honours WM_IME_CONTROL */
static BOOL volatile f_postDenied;   /* Simulate UIPI ERROR_ACCESS_DENIED on PostMessageW */
static LONG volatile f_conv, f_posts, f_inputs, f_shellNotifies;
static BYTE volatile f_keys[256];
static BOOL f_addOk, f_modifyOk;     /* Explorer's answers to Shell_NotifyIcon */
static int  f_adds, f_killTimers;
static BOOL f_startupBlocked;        /* Startup entry switched off in Task Manager */
static wchar_t f_startupDir[MAX_PATH];

static HWND WINAPI F_GetForegroundWindow(void) { return FG; }
static BOOL WINAPI F_GetGUIThreadInfo(DWORD tid, PGUITHREADINFO gti) { (void)tid; gti->hwndFocus = FOCUS; return TRUE; }
static DWORD WINAPI F_GetWindowThreadProcessId(HWND h, LPDWORD pid) { (void)h; (void)pid; return 1; }
static HKL WINAPI F_GetKeyboardLayout(DWORD tid) { (void)tid; return f_hkl; }
static int WINAPI F_GetKeyboardLayoutList(int n, HKL *list) { (void)n; list[0] = KOR; list[1] = VIE; return 2; }
static HWND WINAPI F_ImmGetDefaultIMEWnd(HWND h) { (void)h; return IMEWND; }
static SHORT WINAPI F_GetAsyncKeyState(int vk) { return f_keys[vk] ? SHRT_MIN : 0; }
static UINT WINAPI F_SendInput(UINT n, LPINPUT in, int cb) { (void)in; (void)cb; InterlockedIncrement(&f_inputs); return n; }

static BOOL WINAPI F_PostMessageW(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (h == HWND_BROADCAST && msg != 0 && wp == 8 /* HSHELL_LANGUAGE */) {
        InterlockedIncrement(&f_shellNotifies);
        return TRUE;
    }
    if (f_postDenied && msg == WM_INPUTLANGCHANGEREQUEST) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (h == FOCUS && msg == WM_INPUTLANGCHANGEREQUEST) {
        if (f_appliesPost) f_hkl = (HKL)lp;
        InterlockedIncrement(&f_posts);
    }
    return TRUE;
}

static LRESULT WINAPI F_SendMessageTimeoutW(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT fl, UINT ms, PDWORD_PTR out) {
    (void)h; (void)msg; (void)lp; (void)fl; (void)ms;
    if (wp == 0x0001 /* IMC_GETCONVERSIONMODE */ || wp == 0x0005 /* IMC_GETOPENSTATUS */) *out = (DWORD_PTR)f_conv;
    else if (f_acceptsImm) f_conv = 1;
    return 1;
}

static BOOL WINAPI F_Shell_NotifyIconW(DWORD op, PNOTIFYICONDATAW nid) {
    (void)nid;
    if (op == NIM_ADD) { f_adds++; return f_addOk; }
    return f_modifyOk;
}
static UINT_PTR WINAPI F_SetTimer(HWND h, UINT_PTR id, UINT ms, TIMERPROC p) { (void)h; (void)ms; (void)p; return id; }
static BOOL WINAPI F_KillTimer(HWND h, UINT_PTR id) { (void)h; (void)id; f_killTimers++; return TRUE; }

static HRESULT WINAPI F_SHGetFolderPathW(HWND h, int id, HANDLE tok, DWORD fl, LPWSTR out) {
    (void)h; (void)id; (void)tok; (void)fl;
    lstrcpyW(out, f_startupDir);
    return S_OK;
}
static LSTATUS WINAPI F_RegOpenKeyExW(HKEY r, LPCWSTR k, DWORD o, REGSAM s, PHKEY out) {
    (void)r; (void)k; (void)o; (void)s;
    *out = (HKEY)(ULONG_PTR)1;
    return f_startupBlocked ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND;
}
static LSTATUS WINAPI F_RegCloseKey(HKEY k) { (void)k; return ERROR_SUCCESS; }
static LSTATUS WINAPI F_RegQueryValueExW(HKEY k, LPCWSTR v, LPDWORD r, LPDWORD type, LPBYTE data, LPDWORD size) {
    (void)k; (void)v; (void)r;
    ZeroMemory(data, 12);
    data[0] = 0x03;
    *type = REG_BINARY;
    *size = 12;
    return ERROR_SUCCESS;
}

#define GetForegroundWindow      F_GetForegroundWindow
#define GetGUIThreadInfo         F_GetGUIThreadInfo
#define GetWindowThreadProcessId F_GetWindowThreadProcessId
#define GetKeyboardLayout        F_GetKeyboardLayout
#define GetKeyboardLayoutList    F_GetKeyboardLayoutList
#define ImmGetDefaultIMEWnd      F_ImmGetDefaultIMEWnd
#define GetAsyncKeyState         F_GetAsyncKeyState
#define SendInput                F_SendInput
#define PostMessageW             F_PostMessageW
#define SendMessageTimeoutW      F_SendMessageTimeoutW
#define Shell_NotifyIconW        F_Shell_NotifyIconW
#define SetTimer                 F_SetTimer
#define KillTimer                F_KillTimer
#define SHGetFolderPathW         F_SHGetFolderPathW
#define RegOpenKeyExW            F_RegOpenKeyExW
#define RegCloseKey              F_RegCloseKey
#define RegQueryValueExW         F_RegQueryValueExW
#include "../src/main.c"

/* --- Helpers --- */
static void ResetWorld(HKL hkl, LONG conv) {
    f_hkl = hkl; f_conv = conv; f_appliesPost = TRUE; f_acceptsImm = TRUE; f_postDenied = FALSE;
    f_posts = f_inputs = f_shellNotifies = 0;
    g_msgShellHook = WM_APP + 99;
    for (int i = 0; i < 256; i++) f_keys[i] = 0;
    ZeroMemory(&g_lastSwitch, sizeof(g_lastSwitch));
    g_workFlags = 0; g_raltPresses = 0; g_enabled = 1;
    g_hWorkEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
}
static void StartWorker(void) { g_hWorkerThread = CreateThread(NULL, 0, WorkerThreadProc, NULL, 0, NULL); }
static void StopWorker(void) {
    SignalWorker(WORK_QUIT);
    TF_ASSERT_EQ(WaitForSingleObject(g_hWorkerThread, 800), WAIT_OBJECT_0);
    CloseHandle(g_hWorkerThread); g_hWorkerThread = NULL;
    CloseHandle(g_hWorkEvent);    g_hWorkEvent = NULL;
}
static BOOL WaitLong(volatile LONG *v, LONG want, DWORD ms) {
    for (DWORD t = GetTickCount(); GetTickCount() - t < ms; Sleep(1)) if (*v == want) return TRUE;
    return *v == want;
}

/* --- Worker --- */
static void sim_lang_switch_forces_hangul(void) {
    ResetWorld(KOR, 0); StartWorker();
    for (int i = 0; i < 10; i++) {
        f_conv = 0;
        SignalWorker(WORK_LANG_SWITCH);
        TF_ASSERT(WaitLong(&f_conv, 1, 200));
    }
    TF_ASSERT_EQ(f_inputs, 0); /* No synthetic key needed when the app accepts WM_IME_CONTROL */
    StopWorker();
}

static void sim_second_switch_right_after_first_is_not_lost(void) {
    ResetWorld(KOR, 1); StartWorker();
    SignalWorker(WORK_RALT_SWITCH);
    TF_ASSERT(WaitLong(&f_posts, 1, 200));
    Sleep(5); /* Worker is now inside its 20 ms settle wait */
    SignalWorker(WORK_RALT_SWITCH);
    TF_ASSERT(WaitLong(&f_posts, 2, 300));
    TF_ASSERT(f_hkl == KOR);
    StopWorker();
}

static void sim_presses_queued_while_busy_are_all_counted(void) {
    ResetWorld(KOR, 1);
    SignalWorker(WORK_RALT_SWITCH); SignalWorker(WORK_RALT_SWITCH); SignalWorker(WORK_RALT_SWITCH);
    StartWorker();
    Sleep(100);
    TF_ASSERT(f_hkl == VIE); /* 3 presses = KOR -> VIE -> KOR -> VIE */
    StopWorker();

    ResetWorld(KOR, 1);
    SignalWorker(WORK_RALT_SWITCH); SignalWorker(WORK_RALT_SWITCH);
    StartWorker();
    Sleep(100);
    TF_ASSERT(f_hkl == KOR);
    TF_ASSERT_EQ(f_posts, 0);
    StopWorker();
}

static void sim_press_before_slow_app_applies_layout(void) {
    ResetWorld(KOR, 1); f_appliesPost = FALSE; StartWorker();
    FocusInfo info; HKL next = NULL;
    TF_ASSERT_EQ(SwitchLayoutNonBlocking(1, &info, &next), 0x042A);
    TF_ASSERT_EQ(SwitchLayoutNonBlocking(1, &info, &next), 0x0412); /* counted from the pending VIE */
    TF_ASSERT(next == KOR);
    TF_ASSERT_EQ(f_posts, 2);
    Sleep(PENDING_SWITCH_MS + 50); /* App ignored the requests: start again from the real layout */
    TF_ASSERT_EQ(SwitchLayoutNonBlocking(1, &info, &next), 0x042A);
    StopWorker();
}

static void sim_shell_hook_notified_on_switch(void) {
    ResetWorld(KOR, 1); StartWorker();
    SignalWorker(WORK_RALT_SWITCH); /* KOR -> VIE */
    TF_ASSERT(WaitLong(&f_shellNotifies, 1, 200));
    TF_ASSERT(f_hkl == VIE);
    f_conv = 0;
    SignalWorker(WORK_RALT_SWITCH); /* VIE -> KOR (forces Hangul, then notifies shell) */
    TF_ASSERT(WaitLong(&f_shellNotifies, 2, 300));
    TF_ASSERT(f_hkl == KOR);
    TF_ASSERT_EQ(f_conv, 1);
    StopWorker();
}

static void sim_uipi_denied_post_does_not_poison_last_switch(void) {
    ResetWorld(KOR, 1); f_postDenied = TRUE;
    FocusInfo info; HKL next = NULL;
    TF_ASSERT_EQ(SwitchLayoutNonBlocking(1, &info, &next), 0);
    TF_ASSERT(g_lastSwitch.toHkl == NULL);
    TF_ASSERT_EQ(f_posts, 0);
    CloseHandle(g_hWorkEvent); g_hWorkEvent = NULL;
}

static void sim_quit_during_monitor_is_immediate(void) {
    ResetWorld(KOR, 1); StartWorker();
    SignalWorker(WORK_LANG_SWITCH);
    TF_ASSERT(WaitLong(&g_workerMonitoring, 1, 200));
    double t0 = TfNowMs();
    StopWorker();
    TF_ASSERT(TfNowMs() - t0 < 150.0);
}

static void sim_newest_request_wins(void) {
    ResetWorld(KOR, 0);
    SignalWorker(WORK_CANCEL); SignalWorker(WORK_LANG_SWITCH); /* stale cancel must not eat the switch */
    StartWorker();
    TF_ASSERT(WaitLong(&f_conv, 1, 200));
    StopWorker();

    ResetWorld(KOR, 1);
    SignalWorker(WORK_RALT_SWITCH); SignalWorker(WORK_CANCEL);
    StartWorker();
    Sleep(60);
    TF_ASSERT_EQ(f_posts, 0);
    StopWorker();
}

static void sim_no_vk_hangul_while_win_or_ctrl_held(void) {
    const int keys[] = { VK_LWIN, VK_RCONTROL };
    for (int i = 0; i < 2; i++) {
        ResetWorld(KOR, 0); f_acceptsImm = FALSE; f_keys[keys[i]] = 1; StartWorker();
        SignalWorker(WORK_LANG_SWITCH);
        Sleep(120);
        TF_ASSERT_EQ(f_inputs, 0);
        f_keys[keys[i]] = 0;
        TF_ASSERT(WaitLong(&f_inputs, 1, 100)); /* sent once the key is released */
        StopWorker();
    }
}

/* --- Tray and startup --- */
static void sim_tray_retry_stops_and_detects_late_success(void) {
    f_addOk = f_modifyOk = FALSE; f_adds = f_killTimers = 0;
    g_trayAdded = FALSE; g_trayRetries = 0;
    for (int i = 0; i < TRAY_RETRY_MAX; i++) AddOrRefreshTrayIcon(FG);
    TF_ASSERT_EQ(f_killTimers, 0);
    AddOrRefreshTrayIcon(FG);
    TF_ASSERT_EQ(f_killTimers, 1);

    f_modifyOk = TRUE; /* NIM_ADD had timed out, but the icon is there */
    g_trayRetries = 0;
    AddOrRefreshTrayIcon(FG);
    TF_ASSERT(g_trayAdded);
    g_trayAdded = FALSE;
}

static void sim_startup_blocked_in_task_manager_is_detected(void) {
    GetTempPathW(MAX_PATH, f_startupDir);
    lstrcatW(f_startupDir, L"autohangul_sim_startup");
    CreateDirectoryW(f_startupDir, NULL);

    f_startupBlocked = FALSE;
    TF_ASSERT(SetStartupEnabled(TRUE));
    TF_ASSERT(IsStartupEnabled());
    f_startupBlocked = TRUE;
    TF_ASSERT(StartupShortcutExists());
    TF_ASSERT(!IsStartupApprovedInTaskManager());
    TF_ASSERT(!IsStartupEnabled());

    TF_ASSERT(SetStartupEnabled(FALSE));
    TF_ASSERT(!StartupShortcutExists());
    RemoveDirectoryW(f_startupDir);
}

int main(void) {
    printf("\n=== LAYER 3a: REAL WORKER / TRAY / STARTUP CODE ON A SIMULATED DESKTOP ===\n");
    TF_RUN(sim_lang_switch_forces_hangul);
    TF_RUN(sim_second_switch_right_after_first_is_not_lost);
    TF_RUN(sim_presses_queued_while_busy_are_all_counted);
    TF_RUN(sim_press_before_slow_app_applies_layout);
    TF_RUN(sim_shell_hook_notified_on_switch);
    TF_RUN(sim_uipi_denied_post_does_not_poison_last_switch);
    TF_RUN(sim_quit_during_monitor_is_immediate);
    TF_RUN(sim_newest_request_wins);
    TF_RUN(sim_no_vk_hangul_while_win_or_ctrl_held);
    TF_RUN(sim_tray_retry_stops_and_detects_late_success);
    TF_RUN(sim_startup_blocked_in_task_manager_is_detected);
    return TfSummary("SIMULATED DESKTOP TESTS");
}
