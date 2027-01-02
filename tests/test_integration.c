#include "test_framework.h"
#include "core.h"
#include <shlobj.h>

/* The worker pipeline is covered by test_shell_sim.c, which runs the real code from main.c */

/* --- Real EXE: CLI + Startup .lnk + Zero-Registry contract + legacy cleanup (isolated test instance) --- */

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
    TF_ASSERT(AhPath_BuildSiblingFile(exePath, L"AutoHangulTest.exe", ahExe, MAX_PATH));
    TF_ASSERT(GetFileAttributesW(ahExe) != INVALID_FILE_ATTRIBUTES);

    /* Unknown CLI arg contract -> returns exit code 2 */
    TF_ASSERT_EQ(RunExeWait(ahExe, L"--not-a-valid-flag"), 2);

    /* The test instance has its own shortcut and INI names, so the user's files are never touched */
    wchar_t startupDir[MAX_PATH], lnkPath[MAX_PATH], iniPath[MAX_PATH];
    SHGetFolderPathW(NULL, CSIDL_STARTUP, NULL, SHGFP_TYPE_CURRENT, startupDir);
    wsprintfW(lnkPath, L"%s\\AutoHangulTest.lnk", startupDir);
    AhPath_BuildSiblingFile(ahExe, L"AutoHangulTest.ini", iniPath, MAX_PATH);

    /* Test --install-startup -> creates the shortcut */
    TF_ASSERT_EQ(RunExeWait(ahExe, L"--install-startup"), 0);
    TF_ASSERT(GetFileAttributesW(lnkPath) != INVALID_FILE_ATTRIBUTES);

    /* Test --remove-startup -> deletes the shortcut */
    TF_ASSERT_EQ(RunExeWait(ahExe, L"--remove-startup"), 0);
    TF_ASSERT(GetFileAttributesW(lnkPath) == INVALID_FILE_ATTRIBUTES);

    /* Test --enable-ralt-switch & --disable-ralt-switch via INI */
    TF_ASSERT_EQ(RunExeWait(ahExe, L"--enable-ralt-switch"), 0);
    TF_ASSERT_EQ(GetPrivateProfileIntW(L"Settings", L"RightAltSwitchLang", 0, iniPath), 1);

    TF_ASSERT_EQ(RunExeWait(ahExe, L"--disable-ralt-switch"), 0);
    TF_ASSERT_EQ(GetPrivateProfileIntW(L"Settings", L"RightAltSwitchLang", 1, iniPath), 0);

    /* STRICT ZERO-REGISTRY AUDIT */
    HKEY hCfg = NULL;
    TF_ASSERT(RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\AutoHangulTest", 0, KEY_READ, &hCfg) != ERROR_SUCCESS);
    if (hCfg) RegCloseKey(hCfg);
    TF_ASSERT(!RegValueExists(L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"AutoHangulTest"));
    TF_ASSERT(!RegValueExists(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run", L"AutoHangulTest"));

    DeleteFileW(iniPath);
}

/* v1.0 - v1.2 leftovers must move to the shortcut + INI and disappear from the registry */
static void test_legacy_registry_is_migrated_and_removed(void) {
    static const wchar_t RUN[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    static const wchar_t CFG[] = L"Software\\AutoHangulTest";
    static const wchar_t OLD[] = L"\"C:\\Old\\AutoHangul.exe\"";
    wchar_t selfPath[MAX_PATH], ahExe[MAX_PATH], iniPath[MAX_PATH], startupDir[MAX_PATH], lnkPath[MAX_PATH];
    GetModuleFileNameW(NULL, selfPath, MAX_PATH);
    AhPath_BuildSiblingFile(selfPath, L"AutoHangulTest.exe", ahExe, MAX_PATH);
    AhPath_BuildSiblingFile(selfPath, L"AutoHangulTest.ini", iniPath, MAX_PATH);
    SHGetFolderPathW(NULL, CSIDL_STARTUP, NULL, SHGFP_TYPE_CURRENT, startupDir);
    wsprintfW(lnkPath, L"%s\\AutoHangulTest.lnk", startupDir);
    DeleteFileW(iniPath);

    DWORD one = 1;
    TF_ASSERT_EQ(RegSetKeyValueW(HKEY_CURRENT_USER, RUN, L"AutoHangulTest", REG_SZ, OLD, sizeof(OLD)), 0);
    TF_ASSERT_EQ(RegSetKeyValueW(HKEY_CURRENT_USER, CFG, L"RightAltSwitchLang", REG_DWORD, &one, sizeof(one)), 0);

    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {0};
    wchar_t cmd[MAX_PATH + 4];
    wsprintfW(cmd, L"\"%s\"", ahExe);
    TF_ASSERT(CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi));
    for (int i = 0; i < 50 && RunExeWait(ahExe, L"--status") != 0; i++) Sleep(50);

    TF_ASSERT(!RegValueExists(RUN, L"AutoHangulTest"));
    TF_ASSERT(!RegValueExists(CFG, L"RightAltSwitchLang"));
    TF_ASSERT_EQ(GetPrivateProfileIntW(L"Settings", L"RightAltSwitchLang", 0, iniPath), 1);
    TF_ASSERT(GetFileAttributesW(lnkPath) != INVALID_FILE_ATTRIBUTES);

    RunExeWait(ahExe, L"--stop");
    TF_ASSERT_EQ(WaitForSingleObject(pi.hProcess, 3000), WAIT_OBJECT_0);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    RunExeWait(ahExe, L"--remove-startup");
    DeleteFileW(iniPath);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, L"AutoHangulTest");
    RegDeleteKeyW(HKEY_CURRENT_USER, CFG);
}

int main(void) {
    printf("\n=== LAYER 3: INTEGRATION TESTS ===\n");
    TF_RUN(test_cli_startup_shortcut_and_zero_registry);
    TF_RUN(test_legacy_registry_is_migrated_and_removed);
    return TfSummary("INTEGRATION TESTS");
}
