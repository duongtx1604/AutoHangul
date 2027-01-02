#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <imm.h>
#include <stdio.h>
#include "e2e_guard.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "imm32.lib")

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

static void PressRightAltHangul(void) {
    SendKey(VK_HANGUL, 0x38, KEYEVENTF_EXTENDEDKEY);
}

static void PressRightAltRMenu(void) {
    SendKey(VK_RMENU, 0x38, KEYEVENTF_EXTENDEDKEY);
}

static void PressRightAltHeldRepeat(void) {
    INPUT in;
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_KEYBOARD; in.ki.wVk = VK_HANGUL; in.ki.wScan = 0x38; in.ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    SendInput(1, &in, sizeof(in)); PumpMs(30);
    SendInput(1, &in, sizeof(in)); PumpMs(30); /* auto-repeat #1 */
    SendInput(1, &in, sizeof(in)); PumpMs(30); /* auto-repeat #2 */
    in.ki.dwFlags = KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP;
    SendInput(1, &in, sizeof(in));
}

static void PressLeftAltShift(void) {
    BOOL useCtrl = E2eUsesCtrlShift();
    WORD modVk   = useCtrl ? VK_LCONTROL : VK_LMENU;
    WORD modScan = useCtrl ? 0x1D : 0x38;
    INPUT in;
    ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; SendInput(1, &in, sizeof(in)); PumpMs(25);
    ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; SendInput(1, &in, sizeof(in)); PumpMs(25);
    ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in)); PumpMs(25);
    ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in));
}

static void TypeKeys(HWND hEdit, const char *keys, wchar_t *outBuf, int cap) {
    RequireForeground(GetAncestor(hEdit, GA_ROOT), NULL);
    SetWindowTextW(hEdit, L"");
    PumpMs(25);
    for (const char *p = keys; *p; p++) {
        SHORT vk = VkKeyScanA(*p);
        WORD scan = (WORD)MapVirtualKeyA((UINT)(vk & 0xFF), MAPVK_VK_TO_VSC);
        SendKey((WORD)(vk & 0xFF), scan, 0);
        PumpMs(15);
    }
    SendKey(VK_SPACE, 0x39, 0);
    /* TSF controls insert text asynchronously: wait for the trailing space, not a fixed time */
    int len = 0;
    DWORD t0 = GetTickCount();
    do {
        PumpMs(40);
        outBuf[0] = 0;
        len = GetWindowTextW(hEdit, outBuf, cap - 1);
    } while ((len == 0 || outBuf[len - 1] != L' ') && GetTickCount() - t0 < 1000);
    if (GetTickCount() - t0 > 500) printf("    (text took %lu ms, len=%d)\n", GetTickCount() - t0, len);
}

static int IsHangul(const wchar_t *s) {
    for (int i = 0; s[i]; i++) {
        if ((s[i] >= 0xAC00 && s[i] <= 0xD7A3) || (s[i] >= 0x3131 && s[i] <= 0x318E)) return 1;
    }
    return 0;
}

static int IsVietnamese(const wchar_t *s) {
    for (int i = 0; s[i]; i++) if (s[i] == 0x00E2) return 1;
    return 0;
}

static void EnsureLang(HWND hEdit, int wantVie) {
    wchar_t buf[64];
    for (int i = 0; i < 4; i++) {
        TypeKeys(hEdit, "aa", buf, 64);
        int isV = IsVietnamese(buf);
        if ((wantVie && isV) || (!wantVie && !isV)) return;
        PressRightAltHangul();
        PumpMs(120);
    }
}

static int g_pass = 0, g_fail = 0;
static void Assert(const char *name, int cond, const wchar_t *got) {
    if (cond) { g_pass++; printf("  [PASS] %s\n", name); }
    else {
        g_fail++;
        printf("  [FAIL] %s | Got: [", name);
        for (int i = 0; got[i]; i++) {
            if (got[i] >= 0x20 && got[i] < 0x7F) putchar((char)got[i]);
            else printf("U+%04X", (unsigned)got[i]);
        }
        printf("]\n");
    }
    fflush(stdout);
}

static void RunRightAltSuite(const char *name, HWND hEdit) {
    wchar_t buf[64];
    printf("\n=== Right Alt Language-Switch Suite: %s ===\n", name);

    /* R1: KOR -> RightAlt(VK_HANGUL) -> VIE */
    EnsureLang(hEdit, 0);
    PressRightAltHangul();
    PumpMs(60);
    TypeKeys(hEdit, "aa", buf, 64);
    Assert("R1. KOR -> RightAlt(VK_HANGUL) switches to Vietnamese", IsVietnamese(buf), buf);

    /* R2: VIE -> RightAlt(VK_HANGUL) -> KOR(Hangul) */
    PressRightAltHangul();
    PumpMs(60);
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("R2. VIE -> RightAlt(VK_HANGUL) switches to Korean Hangul", IsHangul(buf), buf);

    /* R3: KOR -> RightAlt(VK_RMENU) -> VIE, then VIE -> RightAlt(VK_RMENU) -> KOR(Hangul) */
    PressRightAltRMenu();
    PumpMs(60);
    TypeKeys(hEdit, "aa", buf, 64);
    Assert("R3a. KOR -> RightAlt(VK_RMENU) switches to Vietnamese", IsVietnamese(buf), buf);
    PressRightAltRMenu();
    PumpMs(60);
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("R3b. VIE -> RightAlt(VK_RMENU) switches to Korean Hangul", IsHangul(buf), buf);

    /* R4: Fast typing (20ms after RightAlt VIE -> KOR) */
    EnsureLang(hEdit, 1);
    PressRightAltHangul();
    PumpMs(20);
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("R4. Fast typing (20ms after RightAlt VIE->KOR) types Hangul", IsHangul(buf), buf);

    /* R5: Held RightAlt auto-repeat only switches ONCE */
    EnsureLang(hEdit, 0); /* KOR */
    PressRightAltHeldRepeat(); /* should switch ONCE -> VIE */
    PumpMs(80);
    TypeKeys(hEdit, "aa", buf, 64);
    Assert("R5. Held RightAlt (key repeat) switches only ONCE (KOR -> VIE)", IsVietnamese(buf), buf);

    /* R6: Rapid 4x RightAlt (VIE -> KOR -> VIE -> KOR -> VIE -> KOR) */
    EnsureLang(hEdit, 1); /* VIE */
    PressRightAltHangul(); PumpMs(80); /* KOR */
    PressRightAltHangul(); PumpMs(80); /* VIE */
    PressRightAltHangul(); PumpMs(80); /* KOR */
    PressRightAltHangul(); PumpMs(80); /* VIE */
    PressRightAltHangul(); PumpMs(60); /* KOR */
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("R6. Rapid 5x RightAlt toggles cleanly and ends in Hangul", IsHangul(buf), buf);

    /* R7: Mix Left Alt+Shift and Right Alt seamlessly */
    EnsureLang(hEdit, 0); /* KOR */
    PressLeftAltShift(); PumpMs(120); /* -> VIE */
    TypeKeys(hEdit, "aa", buf, 64);
    Assert("R7a. Left Alt+Shift still switches KOR -> VIE", IsVietnamese(buf), buf);
    PressRightAltHangul(); PumpMs(60); /* -> KOR */
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("R7b. Right Alt switches back VIE -> KOR(Hangul)", IsHangul(buf), buf);

    /* R8: Exact Win11 bug! Force KOR into conv=1, open=0 (English A), switch VIE -> KOR via RightAlt */
    EnsureLang(hEdit, 0); /* KOR */
    {
        HIMC himc = ImmGetContext(hEdit);
        if (himc) {
            ImmSetConversionStatus(himc, IME_CMODE_NATIVE, 0);
            ImmSetOpenStatus(himc, FALSE);
            ImmReleaseContext(hEdit, himc);
        }
    }
    PumpMs(40);
    PressRightAltHangul(); PumpMs(80); /* -> VIE */
    PressRightAltHangul(); PumpMs(80); /* -> KOR (MUST force open=1 Hangul!) */
    TypeKeys(hEdit, "gks", buf, 64);
    Assert("R8. KOR(conv=1,open=0 English) -> VIE -> RightAlt -> KOR forces Hangul", IsHangul(buf), buf);
}

static LRESULT CALLBACK HostProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_SYSCOMMAND && (w & 0xFFF0) == SC_KEYMENU) return 0;
    return DefWindowProcW(h, m, w, l);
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
    wc.lpfnWndProc = HostProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"RightAltE2EHost";
    RegisterClassW(&wc);

    HWND h1 = CreateWindowExW(WS_EX_TOPMOST, L"RightAltE2EHost", L"RightAlt E2E Edit",
                              WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              150, 150, 420, 120, NULL, NULL, hInst, NULL);
    HWND e1 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                              WS_CHILD | WS_VISIBLE | ES_LEFT | ES_AUTOHSCROLL,
                              10, 10, 380, 40, h1, NULL, hInst, NULL);
    SetForegroundWindow(h1);
    ClickWindowCenter(e1);
    SetFocus(e1);
    PumpMs(150);
    RunRightAltSuite("Win32 EDIT (IMM32)", e1);

    if (hRich) {
        HWND h2 = CreateWindowExW(WS_EX_TOPMOST, L"RightAltE2EHost", L"RightAlt E2E RichEdit",
                                  WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  150, 150, 420, 120, NULL, NULL, hInst, NULL);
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
        RunRightAltSuite("RichEdit50W (TSF)", e2);
        DestroyWindow(h2);
    } else {
        DestroyWindow(h1);
    }

    printf("\n==============================\n");
    printf("RIGHT-ALT TOTAL: %d PASSED, %d FAILED\n", g_pass, g_fail);
    printf("==============================\n");
    return g_fail ? 1 : 0;
}
