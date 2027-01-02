#include "test_framework.h"
#include "core.h"
#include <psapi.h>

#pragma comment(lib, "psapi.lib")

/* Every historical bug permanently locked down as a regression test */

static void reg001_kor_a_to_vie_no_typing_to_kor_must_force_hangul(void) {
    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = {0};

    /* Even if HKL initially lags at 0x0412 or transitions 0x042A -> 0x0412 with conv=0x0 */
    obs.lang = 0x042A; obs.elapsedMs = 10;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_WAIT);

    obs.lang = AH_LANG_KOREAN; obs.gotConv = TRUE; obs.conv = 0x0; obs.elapsedMs = 35;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SET_IMM);
}

static void reg002_stuck_lalt_after_elevated_window_must_self_heal(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e = {0};
    e.vkCode = VK_LMENU; e.isDown = TRUE; e.osLAltDown = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e.vkCode = 'F'; e.isDown = TRUE; e.osLAltDown = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    /* Missed LAlt UP! Next fresh Left Alt + Shift MUST still work! */
    AhKeyEvent d1 = { VK_LMENU,  0, TRUE,  FALSE, TRUE,  FALSE, FALSE, FALSE, 100 };
    AhKeyEvent d2 = { VK_LSHIFT, 0, TRUE,  FALSE, TRUE,  TRUE,  FALSE, FALSE, 110 };
    AhKeyEvent u2 = { VK_LSHIFT, 0, FALSE, TRUE,  TRUE,  FALSE, FALSE, FALSE, 120 };
    /* First release event when OS reports LAlt=FALSE heals state before next press */
    AhKeyEvent any = { 'A', 0, TRUE, FALSE, FALSE, FALSE, FALSE, FALSE, 90 };
    AhHook_ProcessKey(&st, &any, TRUE, FALSE, FALSE);
    TF_ASSERT(!st.laltDown && !st.comboPolluted);

    AhHook_ProcessKey(&st, &d1, TRUE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &d2, TRUE, FALSE, FALSE);
    AhHookResult r = AhHook_ProcessKey(&st, &u2, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_LANG_SWITCH);
}

static void reg003_excel_0xfbb_must_not_trigger_overwrite(void) {
    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = { AH_LANG_KOREAN, TRUE, 0x0FBB, TRUE, 1, 10, FALSE, FALSE, FALSE };
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_CONFIRMED);
    TF_ASSERT_EQ(ms.imcAttempts, 0);
}

static void reg004_tsf_shadow_revert_must_escalate_to_vk_hangul(void) {
    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = { AH_LANG_KOREAN, TRUE, 0x0, TRUE, 0, 4, FALSE, FALSE, FALSE };
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SET_IMM);
    /* App briefly echoed 1, then reverted to 0 at t=50ms -> MUST escalate to VK_HANGUL */
    obs.elapsedMs = 50;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SEND_VK_HANGUL);
}

static void reg005_korean_double_consonant_shift_plus_ralt_no_leak(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent sh = { VK_LSHIFT, 0, TRUE, FALSE, FALSE, TRUE, FALSE, FALSE, 100 };
    AhHook_ProcessKey(&st, &sh, TRUE, TRUE, FALSE);
    AhKeyEvent ra = { VK_HANGUL, 0, TRUE, FALSE, FALSE, TRUE, FALSE, FALSE, 110 };
    AhHookResult r = AhHook_ProcessKey(&st, &ra, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_SWALLOW);
    TF_ASSERT_EQ(r.action, AH_ACT_RALT_SWITCH);
}

static void reg006_ralt_off_mode_never_interferes_with_right_alt(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent dn = { VK_HANGUL, 0, TRUE,  FALSE, FALSE, FALSE, FALSE, FALSE, 100 };
    AhKeyEvent up = { VK_HANGUL, 0, FALSE, TRUE,  FALSE, FALSE, FALSE, FALSE, 120 };
    AhHookResult r1 = AhHook_ProcessKey(&st, &dn, TRUE, FALSE, FALSE);
    AhHookResult r2 = AhHook_ProcessKey(&st, &up, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r1.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r1.action, AH_ACT_NONE);
    TF_ASSERT_EQ(r2.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r2.action, AH_ACT_NONE);
}

static void reg007_korean_conv_1_open_0_must_force_hangul(void) {
    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = { AH_LANG_KOREAN, TRUE, 0x1, TRUE, 0, 4, FALSE, FALSE, FALSE };
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SET_IMM);
    obs.elapsedMs = 50;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SEND_VK_HANGUL);
}

static void reg008_held_ralt_repeat_must_never_double_trigger(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent d1 = { VK_HANGUL, 0, TRUE,  FALSE, FALSE, FALSE, FALSE, FALSE, 500 };
    AhKeyEvent d2 = { VK_HANGUL, 0, TRUE,  FALSE, FALSE, FALSE, FALSE, FALSE, 530 };
    AhKeyEvent d3 = { VK_HANGUL, 0, TRUE,  FALSE, FALSE, FALSE, FALSE, FALSE, 560 };
    AhKeyEvent u1 = { VK_HANGUL, 0, FALSE, TRUE,  FALSE, FALSE, FALSE, FALSE, 600 };
    TF_ASSERT_EQ(AhHook_ProcessKey(&st, &d1, TRUE, TRUE, FALSE).action, AH_ACT_RALT_SWITCH);
    TF_ASSERT_EQ(AhHook_ProcessKey(&st, &d2, TRUE, TRUE, FALSE).action, AH_ACT_NONE);
    TF_ASSERT_EQ(AhHook_ProcessKey(&st, &d3, TRUE, TRUE, FALSE).action, AH_ACT_NONE);
    AhHookResult ru = AhHook_ProcessKey(&st, &u1, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(ru.disposition, AH_HOOK_SWALLOW);
    TF_ASSERT_EQ(ru.action, AH_ACT_NONE);
}

static DWORD RunWait(const wchar_t *exe, const wchar_t *args) {
    wchar_t cmd[MAX_PATH * 2];
    if (args && args[0]) wsprintfW(cmd, L"\"%s\" %s", exe, args);
    else wsprintfW(cmd, L"\"%s\"", exe);
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {0};
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return 999;
    WaitForSingleObject(pi.hProcess, 5000);
    DWORD code = 998;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code;
}

static void smoke_exe_lifecycle_and_memory_budget(void) {
    wchar_t selfPath[MAX_PATH], ahExe[MAX_PATH];
    GetModuleFileNameW(NULL, selfPath, MAX_PATH);
    TF_ASSERT(AhPath_BuildSiblingFile(selfPath, L"AutoHangulTest.exe", ahExe, MAX_PATH));

    /* Isolated test instance: the user's own AutoHangul keeps running. Ensure no leftover one. */
    RunWait(ahExe, L"--stop");
    Sleep(200);
    TF_ASSERT_EQ(RunWait(ahExe, L"--status "), 1); /* Also tests REG-008 trailing space! */

    /* Launch fresh instance */
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {0};
    wchar_t cmd[MAX_PATH + 4];
    wsprintfW(cmd, L"\"%s\"", ahExe);
    TF_ASSERT(CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi));
    Sleep(300);

    TF_ASSERT_EQ(RunWait(ahExe, L"--status"), 0);

    /* Single-instance check: 2nd launch must exit immediately with 0 */
    TF_ASSERT_EQ(RunWait(ahExe, L""), 0);

    /* Verify Private RAM budget < 12 MB */
    PROCESS_MEMORY_COUNTERS_EX pmc = { sizeof(pmc) };
    if (GetProcessMemoryInfo(pi.hProcess, (PROCESS_MEMORY_COUNTERS *)&pmc, sizeof(pmc))) {
        SIZE_T privMB = pmc.PrivateUsage / (1024 * 1024);
        printf("    Live AutoHangulTest.exe PrivateUsage = %llu MB\n", (unsigned long long)privMB);
        TF_ASSERT(privMB < 12);
    }

    /* Graceful shutdown via --stop, without hitting the 1000 ms thread-join timeouts */
    double t0 = TfNowMs();
    TF_ASSERT_EQ(RunWait(ahExe, L"--stop"), 0);
    TF_ASSERT_EQ(WaitForSingleObject(pi.hProcess, 3000), WAIT_OBJECT_0);
    TF_ASSERT(TfNowMs() - t0 < 900.0);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    TF_ASSERT_EQ(RunWait(ahExe, L"--status"), 1);
}

int main(void) {
    printf("\n=== LAYER 5: SMOKE & REGRESSION TESTS ===\n");
    TF_RUN(reg001_kor_a_to_vie_no_typing_to_kor_must_force_hangul);
    TF_RUN(reg002_stuck_lalt_after_elevated_window_must_self_heal);
    TF_RUN(reg003_excel_0xfbb_must_not_trigger_overwrite);
    TF_RUN(reg004_tsf_shadow_revert_must_escalate_to_vk_hangul);
    TF_RUN(reg005_korean_double_consonant_shift_plus_ralt_no_leak);
    TF_RUN(reg006_ralt_off_mode_never_interferes_with_right_alt);
    TF_RUN(reg007_korean_conv_1_open_0_must_force_hangul);
    TF_RUN(reg008_held_ralt_repeat_must_never_double_trigger);
    TF_RUN(smoke_exe_lifecycle_and_memory_budget);
    return TfSummary("SMOKE & REGRESSION TESTS");
}
