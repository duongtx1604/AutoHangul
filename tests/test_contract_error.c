#include "test_framework.h"
#include "core.h"

static void test_null_pointers_never_crash(void) {
    AhHook_Reset(NULL);
    AhMonitor_Reset(NULL);

    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent ev = {0};
    AhHookResult r1 = AhHook_ProcessKey(NULL, &ev, TRUE, TRUE, TRUE);
    AhHookResult r2 = AhHook_ProcessKey(&st, NULL, TRUE, TRUE, TRUE);
    TF_ASSERT_EQ(r1.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r1.action, AH_ACT_NONE);
    TF_ASSERT_EQ(r2.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r2.action, AH_ACT_NONE);

    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = {0};
    TF_ASSERT_EQ(AhMonitor_Step(NULL, &obs), AH_IME_DONE);
    TF_ASSERT_EQ(AhMonitor_Step(&ms, NULL), AH_IME_DONE);

    AhLayoutChoice lc = AhLayout_SelectNext(NULL, 2, NULL, 0);
    TF_ASSERT(!lc.found);

    TF_ASSERT_EQ(AhCli_ParseArgs(0, NULL), AH_CLI_RUN);
    TF_ASSERT_EQ(AhCli_ParseArgs(2, NULL), AH_CLI_RUN);
    TF_ASSERT(!AhPath_GetParentDir(NULL, NULL, 0));
    TF_ASSERT(!AhPath_BuildSiblingFile(NULL, NULL, NULL, 0));
}

static void test_layout_invalid_counts_contract(void) {
    HKL one[1] = { (HKL)(ULONG_PTR)0x04120412 };
    TF_ASSERT(!AhLayout_SelectNext(one, 0, one[0], 0x0412).found);
    TF_ASSERT(!AhLayout_SelectNext(one, 1, one[0], 0x0412).found);
    TF_ASSERT(!AhLayout_SelectNext(one, -5, one[0], 0x0412).found);
}

static void test_hung_ime_window_terminates_cleanly(void) {
    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = {0};
    obs.lang = AH_LANG_KOREAN;
    obs.gotConv = FALSE; /* Simulates hung/non-responsive IME window */

    AhImeDecision last = AH_IME_WAIT;
    for (ULONGLONG t = 0; t <= 300; t += 10) {
        obs.elapsedMs = t;
        last = AhMonitor_Step(&ms, &obs);
        if (last == AH_IME_DONE) break;
    }
    TF_ASSERT_EQ(last, AH_IME_DONE);
    TF_ASSERT(!ms.sentFallback); /* Never blindly sends VK_HANGUL into hung window */
}

static void test_path_buffer_boundary_contracts(void) {
    wchar_t tiny[4];
    TF_ASSERT(!AhPath_GetParentDir(L"D:\\Folder\\AutoHangul.exe", tiny, 4));
    TF_ASSERT(!AhPath_GetParentDir(L"NoSlash.exe", tiny, 4));
    TF_ASSERT(!AhPath_GetParentDir(L"", tiny, 4));

    wchar_t buf[32];
    TF_ASSERT(!AhPath_BuildSiblingFile(L"NoSlash.exe", L"a.ini", buf, 32));
    TF_ASSERT(!AhPath_BuildSiblingFile(L"C:\\a.exe", L"", buf, 32));
    /* Exact fit: "C:\a.ini" = 8 chars + NUL = 9 */
    TF_ASSERT(!AhPath_BuildSiblingFile(L"C:\\x.exe", L"a.ini", buf, 8));
    TF_ASSERT(AhPath_BuildSiblingFile(L"C:\\x.exe", L"a.ini", buf, 9));
    TF_ASSERT_WSTR_EQ(buf, L"C:\\a.ini");
}

static void test_corrupt_ini_defaults_safely_to_off(void) {
    wchar_t tmpDir[MAX_PATH], iniPath[MAX_PATH];
    GetTempPathW(MAX_PATH, tmpDir);
    wsprintfW(iniPath, L"%sautohangul_contract_corrupt.ini", tmpDir);

    HANDLE hf = CreateFileW(iniPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    TF_ASSERT(hf != INVALID_HANDLE_VALUE);
    if (hf != INVALID_HANDLE_VALUE) {
        const char *garbage = "[Settings]\r\nRightAltSwitchLang=not_a_number\r\n@@@###\r\n";
        DWORD written = 0;
        WriteFile(hf, garbage, (DWORD)lstrlenA(garbage), &written, NULL);
        CloseHandle(hf);
    }

    UINT val = GetPrivateProfileIntW(L"Settings", L"RightAltSwitchLang", 0, iniPath);
    TF_ASSERT_EQ(val, 0);
    DeleteFileW(iniPath);

    /* Missing file also defaults to 0 */
    UINT missingVal = GetPrivateProfileIntW(L"Settings", L"RightAltSwitchLang", 0, iniPath);
    TF_ASSERT_EQ(missingVal, 0);
}

static void test_cli_null_and_empty_slots(void) {
    const wchar_t *arr[] = { L"AutoHangul.exe", L"", NULL, L"--status" };
    TF_ASSERT_EQ(AhCli_ParseArgs(4, arr), AH_CLI_STATUS);

    const wchar_t *emptyOnly[] = { L"AutoHangul.exe", L"", NULL };
    TF_ASSERT_EQ(AhCli_ParseArgs(3, emptyOnly), AH_CLI_RUN);
}

int main(void) {
    printf("\n=== LAYER 2: ERROR HANDLING & CONTRACT TESTS ===\n");
    TF_RUN(test_null_pointers_never_crash);
    TF_RUN(test_layout_invalid_counts_contract);
    TF_RUN(test_hung_ime_window_terminates_cleanly);
    TF_RUN(test_path_buffer_boundary_contracts);
    TF_RUN(test_corrupt_ini_defaults_safely_to_off);
    TF_RUN(test_cli_null_and_empty_slots);
    return TfSummary("ERROR HANDLING & CONTRACT TESTS");
}
