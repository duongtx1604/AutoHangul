#include "test_framework.h"
#include "core.h"
#include <shlobj.h>

/* --- Integration Test 1: Real 2-Thread Hook -> Event -> Worker Pipeline --- */
static HANDLE g_ev = NULL;
static volatile LONG g_flags = 0;
static volatile LONG g_immCalls = 0;
static volatile LONG g_vkCalls = 0;
static volatile LONG g_workerDoneCount = 0;
static volatile LONG g_mockConv = 0;

static DWORD WINAPI MockWorker(LPVOID param) {
    (void)param;
    for (;;) {
        WaitForSingleObject(g_ev, INFINITE);
        LONG f = InterlockedExchange(&g_flags, 0);
        if (f & 0x10) break;
        if (f & 0x01) {
            AhMonitorState ms; AhMonitor_Reset(&ms);
            ULONGLONG t0 = GetTickCount64();
            for (;;) {
                ULONGLONG dt = GetTickCount64() - t0;
                AhImeObservation obs = {0};
                obs.lang = AH_LANG_KOREAN;
                obs.gotConv = TRUE;
                obs.conv = (DWORD_PTR)g_mockConv;
                obs.gotOpen = TRUE;
                obs.openStatus = (DWORD_PTR)g_mockConv;
                obs.elapsedMs = dt;
                obs.modifiersDown = FALSE;
                AhImeDecision dec = AhMonitor_Step(&ms, &obs);
                if (dec == AH_IME_SET_IMM) {
                    InterlockedIncrement(&g_immCalls);
                    InterlockedExchange(&g_mockConv, 1); /* App accepts IMM */
                } else if (dec == AH_IME_SEND_VK_HANGUL) {
                    InterlockedIncrement(&g_vkCalls);
                    InterlockedExchange(&g_mockConv, 1);
                } else if (dec == AH_IME_CONFIRMED || dec == AH_IME_DONE) {
                    break;
                }
                if (WaitForSingleObject(g_ev, 2) == WAIT_OBJECT_0) {
                    LONG p = InterlockedExchange(&g_flags, 0);
                    if (p & 0x18) {
                        if (p & 0x10) InterlockedOr(&g_flags, 0x10);
                        break;
                    }
                }
            }
            InterlockedIncrement(&g_workerDoneCount);
        }
    }
    return 0;
}

static void test_two_thread_lockfree_pipeline(void) {
    g_flags = 0; g_immCalls = 0; g_vkCalls = 0; g_workerDoneCount = 0;
    g_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    TF_ASSERT(g_ev != NULL);
    HANDLE th = CreateThread(NULL, 0, MockWorker, NULL, 0, NULL);
    TF_ASSERT(th != NULL);

    AhHookState st; AhHook_Reset(&st);
    for (int i = 0; i < 20; i++) {
        InterlockedExchange(&g_mockConv, 0);
        AhKeyEvent d1 = { VK_LMENU,  0, TRUE,  FALSE, TRUE,  FALSE, FALSE, FALSE, 100 };
        AhKeyEvent d2 = { VK_LSHIFT, 0, TRUE,  FALSE, TRUE,  TRUE,  FALSE, FALSE, 110 };
        AhKeyEvent u2 = { VK_LSHIFT, 0, FALSE, TRUE,  TRUE,  FALSE, FALSE, FALSE, 120 };
        AhKeyEvent u1 = { VK_LMENU,  0, FALSE, TRUE,  FALSE, FALSE, FALSE, FALSE, 130 };
        AhHook_ProcessKey(&st, &d1, TRUE, FALSE, FALSE);
        AhHook_ProcessKey(&st, &d2, TRUE, FALSE, FALSE);
        AhHookResult r = AhHook_ProcessKey(&st, &u2, TRUE, FALSE, FALSE);
        TF_ASSERT_EQ(r.action, AH_ACT_LANG_SWITCH);
        InterlockedOr(&g_flags, 0x01);
        SetEvent(g_ev);
        AhHook_ProcessKey(&st, &u1, TRUE, FALSE, FALSE);

        DWORD deadline = GetTickCount() + 500;
        while (g_workerDoneCount < i + 1 && GetTickCount() < deadline) Sleep(1);
    }

    InterlockedOr(&g_flags, 0x10);
    SetEvent(g_ev);
    TF_ASSERT_EQ(WaitForSingleObject(th, 2000), WAIT_OBJECT_0);
    CloseHandle(th);
    CloseHandle(g_ev);

    TF_ASSERT_EQ(g_workerDoneCount, 20);
    TF_ASSERT_EQ(g_immCalls, 20);
    TF_ASSERT_EQ(g_vkCalls, 0);
}

/* --- Integration Test 2: Real AutoHangul.exe CLI + Startup .lnk + Zero-Registry Contract --- */

static DWORD RunExeWait(const wchar_t *exe, const wchar_t *args) {
    wchar_t cmd[MAX_PATH * 2];
    if (args && args[0]) wsprintfW(cmd, L"\"%s\" %s", exe, args);
    else wsprintfW(cmd, L"\"%s\"", exe);

    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {0};
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        return 999;
    }
    WaitForSingleObject(pi.hProcess, 5000);
    DWORD code = 998;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code;
}

static BOOL RegValueExists(const wchar_t *subKey, const wchar_t *valName) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return FALSE;
    DWORD type = 0, size = 0;
    BOOL ok = (RegQueryValueExW(hKey, valName, NULL, &type, NULL, &size) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return ok;
}

static void test_cli_startup_shortcut_and_zero_registry(void) {
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    wchar_t ahExe[MAX_PATH];
    TF_ASSERT(AhPath_BuildSiblingFile(exePath, L"AutoHangul.exe", ahExe, MAX_PATH));
    TF_ASSERT(GetFileAttributesW(ahExe) != INVALID_FILE_ATTRIBUTES);

    /* Unknown CLI arg contract -> returns exit code 2 */
    TF_ASSERT_EQ(RunExeWait(ahExe, L"--not-a-valid-flag"), 2);

    /* Save existing startup lnk & ini state so integration test leaves system untouched */
    wchar_t startupDir[MAX_PATH], lnkPath[MAX_PATH], iniPath[MAX_PATH];
    SHGetFolderPathW(NULL, CSIDL_STARTUP, NULL, SHGFP_TYPE_CURRENT, startupDir);
    wsprintfW(lnkPath, L"%s\\AutoHangul.lnk", startupDir);
    AhPath_BuildSiblingFile(ahExe, L"AutoHangul.ini", iniPath, MAX_PATH);

    BOOL hadLnk = (GetFileAttributesW(lnkPath) != INVALID_FILE_ATTRIBUTES);
    UINT oldRalt = GetPrivateProfileIntW(L"Settings", L"RightAltSwitchLang", 0, iniPath);

    /* Test --install-startup -> creates AutoHangul.lnk */
    TF_ASSERT_EQ(RunExeWait(ahExe, L"--install-startup"), 0);
    TF_ASSERT(GetFileAttributesW(lnkPath) != INVALID_FILE_ATTRIBUTES);

    /* Test --remove-startup -> deletes AutoHangul.lnk */
    TF_ASSERT_EQ(RunExeWait(ahExe, L"--remove-startup"), 0);
    TF_ASSERT(GetFileAttributesW(lnkPath) == INVALID_FILE_ATTRIBUTES);

    /* Test --enable-ralt-switch & --disable-ralt-switch via INI */
    TF_ASSERT_EQ(RunExeWait(ahExe, L"--enable-ralt-switch"), 0);
    TF_ASSERT_EQ(GetPrivateProfileIntW(L"Settings", L"RightAltSwitchLang", 0, iniPath), 1);

    TF_ASSERT_EQ(RunExeWait(ahExe, L"--disable-ralt-switch"), 0);
    TF_ASSERT_EQ(GetPrivateProfileIntW(L"Settings", L"RightAltSwitchLang", 1, iniPath), 0);

    /* STRICT ZERO-REGISTRY AUDIT */
    HKEY hCfg = NULL;
    TF_ASSERT(RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\AutoHangul", 0, KEY_READ, &hCfg) != ERROR_SUCCESS);
    if (hCfg) RegCloseKey(hCfg);
    TF_ASSERT(!RegValueExists(L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"AutoHangul"));
    TF_ASSERT(!RegValueExists(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run", L"AutoHangul"));

    /* Restore user's prior state */
    if (hadLnk) RunExeWait(ahExe, L"--install-startup");
    RunExeWait(ahExe, oldRalt ? L"--enable-ralt-switch" : L"--disable-ralt-switch");
}

int main(void) {
    printf("\n=== LAYER 3: INTEGRATION TESTS ===\n");
    TF_RUN(test_two_thread_lockfree_pipeline);
    TF_RUN(test_cli_startup_shortcut_and_zero_registry);
    return TfSummary("INTEGRATION TESTS");
}
