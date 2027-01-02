#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <imm.h>
#include <richedit.h>
#include <stdio.h>
#include "e2e_guard.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "imm32.lib")

#ifndef IMC_GETCONVERSIONMODE
#define IMC_GETCONVERSIONMODE 0x0001
#endif
#ifndef IMC_GETOPENSTATUS
#define IMC_GETOPENSTATUS     0x0005
#endif

static void PumpMs(int ms) {
    DWORD end = GetTickCount() + ms;
    while ((int)(end - GetTickCount()) > 0) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(2);
    }
}

static void SendKey(WORD vk, WORD scan, DWORD extFlag) {
    INPUT in[2];
    ZeroMemory(in, sizeof(in));
    in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = vk; in[0].ki.wScan = scan; in[0].ki.dwFlags = extFlag;
    in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = vk; in[1].ki.wScan = scan; in[1].ki.dwFlags = extFlag | KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

/* Realistic human language-switch press (Left Alt+Shift or Ctrl+Shift per Windows setting) */
static void PressLeftAltShift(int releaseAltFirst) {
    BOOL useCtrl = E2eUsesCtrlShift();
    WORD modVk   = useCtrl ? VK_LCONTROL : VK_LMENU;
    WORD modScan = useCtrl ? 0x1D : 0x38;
    INPUT in;
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; SendInput(1, &in, sizeof(in));
    PumpMs(25);
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; SendInput(1, &in, sizeof(in));
    PumpMs(25);
    if (releaseAltFirst) {
        ZeroMemory(&in, sizeof(in));
        in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in));
        PumpMs(25);
        ZeroMemory(&in, sizeof(in));
        in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in));
    } else {
        ZeroMemory(&in, sizeof(in));
        in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in));
        PumpMs(25);
        ZeroMemory(&in, sizeof(in));
        in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in));
    }
}

/* Realistic human Shift-first language-switch press */
static void PressLeftShiftAlt(void) {
    BOOL useCtrl = E2eUsesCtrlShift();
    WORD modVk   = useCtrl ? VK_LCONTROL : VK_LMENU;
    WORD modScan = useCtrl ? 0x1D : 0x38;
    INPUT in;
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; SendInput(1, &in, sizeof(in));
    PumpMs(25);
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; SendInput(1, &in, sizeof(in));
    PumpMs(25);
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in));
    PumpMs(25);
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in));
}

/* Win+Space, releasing either key first */
static void PressWinSpace(int releaseWinFirst) {
    const WORD vk[4]   = { VK_LWIN, VK_SPACE, releaseWinFirst ? VK_LWIN : VK_SPACE, releaseWinFirst ? VK_SPACE : VK_LWIN };
    for (int i = 0; i < 4; i++) {
        INPUT in;
        ZeroMemory(&in, sizeof(in));
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = vk[i];
        in.ki.wScan = (vk[i] == VK_LWIN) ? 0x5B : 0x39;
        in.ki.dwFlags = (i >= 2 ? KEYEVENTF_KEYUP : 0) | (vk[i] == VK_LWIN ? KEYEVENTF_EXTENDEDKEY : 0);
        SendInput(1, &in, sizeof(in));
        PumpMs(40);
    }
}

static void PressRightAlt(void) {
    SendKey(VK_HANGUL, 0x38, KEYEVENTF_EXTENDEDKEY);
}

static void TypeKeys(HWND hEdit, const char *keys, wchar_t *outBuf, int outCap) {
    RequireForeground(GetAncestor(hEdit, GA_ROOT), NULL);
    SetWindowTextW(hEdit, L"");
    PumpMs(25);
    for (const char *p = keys; *p; p++) {
        SHORT vk = VkKeyScanA(*p);
        WORD scan = (WORD)MapVirtualKeyA((UINT)(vk & 0xFF), MAPVK_VK_TO_VSC);
        SendKey((WORD)(vk & 0xFF), scan, 0);
        PumpMs(15);
    }
    /* Commit any Hangul/VIE composition reliably across both EDIT and RichEdit50W */
    SendKey(VK_SPACE, 0x39, 0);
    /* TSF controls insert text asynchronously: wait for the trailing space, not a fixed time */
    int len = 0;
    DWORD t0 = GetTickCount();
    do {
        PumpMs(40);
        outBuf[0] = 0;
        len = GetWindowTextW(hEdit, outBuf, outCap - 1);
    } while ((len == 0 || outBuf[len - 1] != L' ') && GetTickCount() - t0 < 1000);
    if (GetTickCount() - t0 > 500) printf("    (text took %lu ms, len=%d)\n", GetTickCount() - t0, len);
}

static int IsHangul(const wchar_t *s) {
    for (int i = 0; s[i]; i++) {
        if (s[i] >= 0xAC00 && s[i] <= 0xD7A3) return 1;
        if (s[i] >= 0x3131 && s[i] <= 0x318E) return 1;
    }
    return 0;
}

static int IsVietnamese(const wchar_t *s) {
    for (int i = 0; s[i]; i++) {
        if (s[i] == 0x00E2) return 1; /* 'â' from "aa" */
    }
    return 0;
}

static void PrintText(const char *tag, const wchar_t *s) {
    printf("    %s: [", tag);
    for (int i = 0; s[i]; i++) {
        if (s[i] >= 0x20 && s[i] < 0x7F) putchar((char)s[i]);
        else printf("U+%04X", (unsigned)s[i]);
    }
    printf("]\n");
}

static LANGID GetCurLang(HWND h) {
    return (LANGID)LOWORD((ULONG_PTR)GetKeyboardLayout(GetWindowThreadProcessId(h, NULL)));
}

static void EnsureMode(HWND hEdit, int wantLang, int wantHangul) {
    wchar_t buf[64];
    for (int tries = 0; tries < 4; tries++) {
        if (wantLang == 0x042A) {
            TypeKeys(hEdit, "aa", buf, 64);
            if (IsVietnamese(buf)) return;
            PressLeftAltShift(0);
            PumpMs(150);
        } else {
            TypeKeys(hEdit, "aa", buf, 64);
            if (IsVietnamese(buf)) {
                PressLeftAltShift(0);
                PumpMs(150);
            }
            TypeKeys(hEdit, "gks", buf, 64);
            int isH = IsHangul(buf);
            if ((wantHangul && isH) || (!wantHangul && !isH)) return;
            PressRightAlt();
            PumpMs(120);
        }
    }
}

static int g_pass = 0, g_fail = 0;

static HWND g_curEdit = NULL;
static void Assert(const char *name, int cond, const wchar_t *got) {
    if (cond) {
        g_pass++;
        printf("  [PASS] %s\n", name);
    } else {
        g_fail++;
        HWND ime = g_curEdit ? ImmGetDefaultIMEWnd(g_curEdit) : NULL;
        DWORD_PTR c = 0xDEAD, o = 0xDEAD;
        if (ime) {
            SendMessageTimeoutW(ime, WM_IME_CONTROL, IMC_GETCONVERSIONMODE, 0, 2, 50, &c);
            SendMessageTimeoutW(ime, WM_IME_CONTROL, IMC_GETOPENSTATUS, 0, 2, 50, &o);
        }
        printf("  [FAIL] %s (fg=%d foc=%d HKL=0x%04X conv=0x%llX open=0x%llX)\n", name,
               g_curEdit && GetForegroundWindow() == GetParent(g_curEdit),
               g_curEdit && GetFocus() == g_curEdit,
               g_curEdit ? (unsigned)GetCurLang(g_curEdit) : 0,
               (unsigned long long)c, (unsigned long long)o);
        PrintText("Got", got);
        PrintHeldModifiers();
    }
    fflush(stdout);
}

static void RunSuiteOnControl(const char *suiteName, HWND hEdit) {
    g_curEdit = hEdit;
    wchar_t buf[64];
    printf("\n=== E2E Suite: %s ===\n", suiteName);

    /* Case 1: KOR(A) -> LeftAlt+Shift -> VIE -> type -> LeftAlt+Shift -> MUST BE HANGUL */
    EnsureMode(hEdit, 0x0412, 0); /* KOR in A mode */
    PressLeftAltShift(0);         /* -> VIE */
    PumpMs(120);
    TypeKeys(hEdit, "aa", buf, 64);
    Assert("1a. KOR(A) -> VIE types Vietnamese", IsVietnamese(buf), buf);
    PressLeftAltShift(0);         /* -> KOR */
    PumpMs(60);                   /* fast human typing right after switch! */
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("1b. VIE -> KOR (from prior A) auto-switches to Hangul", IsHangul(buf), buf);

    /* Case 2: KOR(A) -> LeftAlt+Shift -> VIE (NO typing!) -> LeftAlt+Shift -> MUST BE HANGUL */
    EnsureMode(hEdit, 0x0412, 0); /* KOR in A mode */
    PressLeftAltShift(0);         /* -> VIE without typing */
    PumpMs(150);
    PressLeftAltShift(0);         /* -> KOR immediately */
    PumpMs(60);
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("2. KOR(A) -> VIE (no typing) -> KOR auto-switches to Hangul", IsHangul(buf), buf);

    /* Case 3: KOR(Hangul) -> RightAlt -> MUST STAY ENGLISH (A)! */
    EnsureMode(hEdit, 0x0412, 1); /* KOR in Hangul */
    PressRightAlt();
    PumpMs(100);
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("3. KOR(Hangul) -> RightAlt stays English (A)", !IsHangul(buf) && buf[0] == L'g', buf);

    /* Case 4: KOR(A) -> RightAlt -> MUST SWITCH TO HANGUL */
    EnsureMode(hEdit, 0x0412, 0); /* KOR in A */
    PressRightAlt();
    PumpMs(100);
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("4. KOR(A) -> RightAlt switches back to Hangul", IsHangul(buf), buf);

    /* Case 5: KOR(A) -> VIE -> KOR releasing Alt BEFORE Shift */
    EnsureMode(hEdit, 0x0412, 0);
    PressLeftAltShift(1);         /* release Alt first -> VIE */
    PumpMs(120);
    TypeKeys(hEdit, "aa", buf, 64);
    PressLeftAltShift(1);         /* release Alt first -> KOR */
    PumpMs(60);
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("5. VIE -> KOR (Alt released before Shift) auto-switches to Hangul", IsHangul(buf), buf);

    /* Case 6: KOR(A) -> VIE -> KOR pressing Shift BEFORE Alt */
    EnsureMode(hEdit, 0x0412, 0);
    PressLeftShiftAlt();          /* -> VIE */
    PumpMs(120);
    TypeKeys(hEdit, "aa", buf, 64);
    PressLeftShiftAlt();          /* -> KOR */
    PumpMs(60);
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("6. VIE -> KOR (Shift pressed before Alt) auto-switches to Hangul", IsHangul(buf), buf);

    /* Case 7: Ultra-fast typing (only 15ms after LeftAlt+Shift release!) */
    EnsureMode(hEdit, 0x0412, 0);
    PressLeftAltShift(0);         /* -> VIE */
    PumpMs(120);
    TypeKeys(hEdit, "aa", buf, 64);
    PressLeftAltShift(0);         /* -> KOR */
    PumpMs(15);                   /* ultra-fast! */
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("7. Ultra-fast typing (15ms after switch) auto-switches to Hangul", IsHangul(buf), buf);

    /* Case 8: KOR(Hangul) -> VIE -> KOR stays Hangul (no double-toggle to A!) */
    EnsureMode(hEdit, 0x0412, 1); /* KOR in Hangul */
    PressLeftAltShift(0);         /* -> VIE */
    PumpMs(120);
    TypeKeys(hEdit, "aa", buf, 64);
    PressLeftAltShift(0);         /* -> KOR */
    PumpMs(60);
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("8. KOR(Hangul) -> VIE -> KOR stays Hangul (no double toggle)", IsHangul(buf), buf);

    /* Case 9: Rapid back-and-forth 3x (KOR(A) -> VIE -> KOR -> VIE -> KOR) */
    EnsureMode(hEdit, 0x0412, 0);
    PressLeftAltShift(0); PumpMs(120); /* VIE */
    PressLeftAltShift(0); PumpMs(120); /* KOR (should become Hangul) */
    PressRightAlt();      PumpMs(80);  /* force back to A */
    PressLeftAltShift(0); PumpMs(120); /* VIE */
    PressLeftAltShift(0); PumpMs(60);  /* KOR */
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("9. Rapid multi-cycle KOR(A)->VIE->KOR->A->VIE->KOR ends in Hangul", IsHangul(buf), buf);

    /* Case 10: Shortcut pollution (Mod + Shift + F) should NOT falsely trigger Hangul when in A mode */
    EnsureMode(hEdit, 0x0412, 0); /* KOR in A mode */
    {
        BOOL useCtrl = E2eUsesCtrlShift();
        WORD modVk   = useCtrl ? VK_LCONTROL : VK_LMENU;
        WORD modScan = useCtrl ? 0x1D : 0x38;
        INPUT in;
        ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; SendInput(1, &in, sizeof(in)); PumpMs(15);
        ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; SendInput(1, &in, sizeof(in)); PumpMs(15);
        SendKey('F', 0x21, 0); PumpMs(15);
        ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in)); PumpMs(15);
        ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in));
    }
    PumpMs(100);
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("10. Polluted shortcut (Alt+Shift+F) in KOR(A) stays in A", !IsHangul(buf) && buf[0] == L'g', buf);

    /* Case 11: Win11 Korean IME English mode (conv=1, open=0) -> VIE -> LeftAlt+Shift -> KOR forces Hangul */
    EnsureMode(hEdit, 0x0412, 1);
    {
        HIMC himc = ImmGetContext(hEdit);
        if (himc) {
            ImmSetConversionStatus(himc, IME_CMODE_NATIVE, 0);
            ImmSetOpenStatus(himc, FALSE);
            ImmReleaseContext(hEdit, himc);
        }
    }
    PumpMs(40);
    PressLeftAltShift(0); PumpMs(120); /* -> VIE */
    PressLeftAltShift(0); PumpMs(80);  /* -> KOR (MUST force open=1 Hangul!) */
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("11. KOR(conv=1,open=0 English) -> VIE -> LeftAlt+Shift -> KOR forces Hangul", IsHangul(buf), buf);

    /*
     * Case 12: Win+Space away from and back to Korean, releasing Space first and Win first.
     * Leaving with Left Alt+Shift would already fix the IME on the way out and hide a failure.
     */
    for (int winFirst = 0; winFirst < 2; winFirst++) {
        EnsureMode(hEdit, 0x0412, 0);
        PressWinSpace(winFirst); PumpMs(300); /* -> VIE */
        PressWinSpace(winFirst); PumpMs(200); /* -> KOR */
        TypeKeys(hEdit, "gks", buf, 64);
        Assert(winFirst ? "12b. VIE -> Win+Space (Win released first) -> KOR forces Hangul"
                        : "12a. VIE -> Win+Space (Space released first) -> KOR forces Hangul", IsHangul(buf), buf);
    }
}

static LRESULT CALLBACK TestHostProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_SYSCOMMAND && (wParam & 0xFFF0) == SC_KEYMENU) return 0;
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void ClickWindowCenter(HWND h) {
    RECT r;
    GetWindowRect(h, &r);
    SetCursorPos((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
}

int main(void) {
    HINSTANCE hInst = GetModuleHandleW(NULL);
    HMODULE hRich = LoadLibraryW(L"Msftedit.dll");

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = TestHostProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"E2ETestHost";
    RegisterClassW(&wc);

    /* 1. Classic Win32 EDIT */
    HWND h1 = CreateWindowExW(WS_EX_TOPMOST, L"E2ETestHost", L"E2E Edit",
                              WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              120, 120, 420, 120, NULL, NULL, hInst, NULL);
    HWND e1 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                              WS_CHILD | WS_VISIBLE | ES_LEFT | ES_AUTOHSCROLL,
                              10, 10, 380, 40, h1, NULL, hInst, NULL);
    SetForegroundWindow(h1);
    ClickWindowCenter(e1);
    SetFocus(e1);
    PumpMs(200);
    RunSuiteOnControl("Win32 EDIT (IMM32)", e1);

    /* 2. RichEdit50W (TSF-enabled modern edit control!) - create BEFORE destroying h1 to keep foreground */
    if (hRich) {
        HWND h2 = CreateWindowExW(WS_EX_TOPMOST, L"E2ETestHost", L"E2E RichEdit (TSF)",
                                  WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  120, 120, 420, 120, NULL, NULL, hInst, NULL);
        HWND e2 = CreateWindowExW(WS_EX_CLIENTEDGE, L"RICHEDIT50W", L"",
                                  WS_CHILD | WS_VISIBLE | ES_LEFT | ES_AUTOHSCROLL,
                                  10, 10, 380, 40, h2, NULL, hInst, NULL);
        SetForegroundWindow(h2);
        DestroyWindow(h1);
        PumpMs(50);
        ClickWindowCenter(e2);
        SetForegroundWindow(h2);
        SetFocus(e2);
        PumpMs(150);
        RunSuiteOnControl("RichEdit50W (TSF)", e2);
        DestroyWindow(h2);
        PumpMs(100);
    } else {
        DestroyWindow(h1);
    }

    printf("\n==============================\n");
    printf("TOTAL: %d PASSED, %d FAILED\n", g_pass, g_fail);
    printf("==============================\n");
    return g_fail ? 1 : 0;
}
