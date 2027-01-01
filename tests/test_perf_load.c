#include "test_framework.h"
#include "core.h"
#include <psapi.h>

#pragma comment(lib, "psapi.lib")

static void test_hook_hotpath_1m_events_latency(void) {
    AhHookState st; AhHook_Reset(&st);
    const int N = 1000000;
    AhKeyEvent ev = { 'A', 0, TRUE, FALSE, FALSE, FALSE, FALSE, FALSE, 0 };

    double t0 = TfNowMs();
    volatile int sink = 0;
    for (int i = 0; i < N; i++) {
        ev.vkCode = (DWORD)('A' + (i % 26));
        ev.isDown = (i & 1) == 0;
        ev.isUp   = !ev.isDown;
        AhHookResult r = AhHook_ProcessKey(&st, &ev, TRUE, TRUE, FALSE);
        sink += (int)r.action + (int)r.disposition;
    }
    double dt = TfNowMs() - t0;
    double nsPerEvent = (dt * 1e6) / (double)N;
    printf("    1,000,000 hook events in %.2f ms (%.1f ns/event)\n", dt, nsPerEvent);
    TF_ASSERT(dt < 250.0);       /* Must process 1M events well under 250 ms */
    TF_ASSERT(nsPerEvent < 250); /* < 250 ns per keystroke (0.00025 ms!) */
    (void)sink;
}

static void test_monitor_and_layout_100k_load(void) {
    HKL hkls[3] = { (HKL)(ULONG_PTR)0x04120412, (HKL)(ULONG_PTR)0x0409042A, (HKL)(ULONG_PTR)0x04110411 };
    const int N = 100000;

    double t0 = TfNowMs();
    volatile int actions = 0;
    for (int i = 0; i < N; i++) {
        AhLayoutChoice ch = AhLayout_SelectNext(hkls, 3, hkls[i % 3], (LANGID)LOWORD((ULONG_PTR)hkls[i % 3]));
        AhMonitorState ms; AhMonitor_Reset(&ms);
        AhImeObservation obs = { ch.nextLang, TRUE, 0x0, TRUE, 0, 4, FALSE, FALSE, FALSE };
        actions += (int)AhMonitor_Step(&ms, &obs);
        obs.conv = 0x1; obs.openStatus = 1; obs.elapsedMs = 8; obs.userTyped = TRUE;
        actions += (int)AhMonitor_Step(&ms, &obs);
    }
    double dt = TfNowMs() - t0;
    printf("    100,000 switch+monitor cycles in %.2f ms (%.2f us/cycle)\n", dt, (dt * 1000.0) / N);
    TF_ASSERT(dt < 200.0);
    (void)actions;
}

static void test_zero_memory_and_handle_leak_under_load(void) {
    HANDLE self = GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS_EX pmcBefore = { sizeof(pmcBefore) };
    PROCESS_MEMORY_COUNTERS_EX pmcAfter  = { sizeof(pmcAfter) };
    DWORD hBefore = 0, hAfter = 0;

    /* Warmup */
    wchar_t tmpDir[MAX_PATH], iniPath[MAX_PATH];
    GetTempPathW(MAX_PATH, tmpDir);
    wsprintfW(iniPath, L"%sautohangul_perf_leak.ini", tmpDir);
    WritePrivateProfileStringW(L"Settings", L"RightAltSwitchLang", L"0", iniPath);

    GetProcessMemoryInfo(self, (PROCESS_MEMORY_COUNTERS *)&pmcBefore, sizeof(pmcBefore));
    GetProcessHandleCount(self, &hBefore);

    AhHookState st; AhHook_Reset(&st);
    for (int i = 0; i < 50000; i++) {
        AhKeyEvent e = { VK_HANGUL, 0, (i & 1) == 0, (i & 1) != 0, FALSE, FALSE, FALSE, FALSE, (DWORD)(i * 10) };
        AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    }
    for (int i = 0; i < 200; i++) {
        WritePrivateProfileStringW(L"Settings", L"RightAltSwitchLang", (i & 1) ? L"1" : L"0", iniPath);
        (void)GetPrivateProfileIntW(L"Settings", L"RightAltSwitchLang", 0, iniPath);
    }
    DeleteFileW(iniPath);

    GetProcessMemoryInfo(self, (PROCESS_MEMORY_COUNTERS *)&pmcAfter, sizeof(pmcAfter));
    GetProcessHandleCount(self, &hAfter);

    SSIZE_T memDeltaKB = (SSIZE_T)(pmcAfter.PrivateUsage - pmcBefore.PrivateUsage) / 1024;
    int handleDelta = (int)hAfter - (int)hBefore;
    printf("    Memory delta: %lld KB | Handle delta: %d\n", (long long)memDeltaKB, handleDelta);
    TF_ASSERT(memDeltaKB < 128);
    TF_ASSERT(handleDelta <= 2);
}

int main(void) {
    printf("\n=== LAYER 4: PERFORMANCE & LOAD TESTS ===\n");
    TF_RUN(test_hook_hotpath_1m_events_latency);
    TF_RUN(test_monitor_and_layout_100k_load);
    TF_RUN(test_zero_memory_and_handle_leak_under_load);
    return TfSummary("PERFORMANCE & LOAD TESTS");
}
