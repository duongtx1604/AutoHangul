#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <imm.h>
#include <stdio.h>
#include "e2e_guard.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "imm32.lib")

static void SendKey(WORD vk, WORD scan, DWORD extFlag) {
    INPUT in[2];
    ZeroMemory(in, sizeof(in));
    in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = vk; in[0].ki.wScan = scan; in[0].ki.dwFlags = extFlag;
    in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = vk; in[1].ki.wScan = scan; in[1].ki.dwFlags = extFlag | KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

static void PressLeftAltShift(int releaseAltFirst) {
    BOOL useCtrl = E2eUsesCtrlShift();
    WORD modVk   = useCtrl ? VK_LCONTROL : VK_LMENU;
    WORD modScan = useCtrl ? 0x1D : 0x38;
    INPUT in;
    ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; SendInput(1, &in, sizeof(in)); Sleep(25);
    ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; SendInput(1, &in, sizeof(in)); Sleep(25);
    if (releaseAltFirst) {
        ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in)); Sleep(25);
        ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in));
    } else {
        ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = VK_LSHIFT; in.ki.wScan = 0x2A; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in)); Sleep(25);
        ZeroMemory(&in, sizeof(in)); in.type = INPUT_KEYBOARD; in.ki.wVk = modVk;     in.ki.wScan = modScan; in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in));
    }
}

static void PressRightAlt(void) {
    SendKey(VK_HANGUL, 0x38, KEYEVENTF_EXTENDEDKEY);
}

static HWND g_target = NULL;

static void TypeAndRead(const char *keys, wchar_t *outBuf, int cap) {
    RequireForeground(g_target, L"IME_TEST_PAGE");
    INPUT ctrlA[4] = {0};
    ctrlA[0].type = INPUT_KEYBOARD; ctrlA[0].ki.wVk = VK_CONTROL; ctrlA[0].ki.wScan = 0x1D;
    ctrlA[1].type = INPUT_KEYBOARD; ctrlA[1].ki.wVk = 'A';        ctrlA[1].ki.wScan = 0x1E;
    ctrlA[2].type = INPUT_KEYBOARD; ctrlA[2].ki.wVk = 'A';        ctrlA[2].ki.wScan = 0x1E; ctrlA[2].ki.dwFlags = KEYEVENTF_KEYUP;
    ctrlA[3].type = INPUT_KEYBOARD; ctrlA[3].ki.wVk = VK_CONTROL; ctrlA[3].ki.wScan = 0x1D; ctrlA[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, ctrlA, sizeof(INPUT)); Sleep(25);
    SendKey(VK_BACK, 0x0E, 0); Sleep(25);

    for (; *keys; keys++) {
        SHORT vk = VkKeyScanA(*keys);
        WORD scan = (WORD)MapVirtualKeyA((UINT)(vk & 0xFF), MAPVK_VK_TO_VSC);
        SendKey((WORD)(vk & 0xFF), scan, 0);
        Sleep(20);
    }
    SendKey(VK_RIGHT, 0x4D, KEYEVENTF_EXTENDEDKEY);
    Sleep(45);

    OpenClipboard(NULL); EmptyClipboard(); CloseClipboard();
    SendInput(4, ctrlA, sizeof(INPUT)); Sleep(30);
    ctrlA[1].ki.wVk = 'C'; ctrlA[1].ki.wScan = 0x2E;
    ctrlA[2].ki.wVk = 'C'; ctrlA[2].ki.wScan = 0x2E;
    SendInput(4, ctrlA, sizeof(INPUT)); Sleep(60);

    outBuf[0] = 0;
    if (OpenClipboard(NULL)) {
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        if (h) {
            const wchar_t *p = (const wchar_t*)GlobalLock(h);
            if (p) { wcsncpy(outBuf, p, cap - 1); outBuf[cap - 1] = 0; GlobalUnlock(h); }
        }
        CloseClipboard();
    }
}

/* The suite reads results through the clipboard; put the user's text back afterwards */
static wchar_t *g_savedClip = NULL;
static void SaveClipboardText(void) {
    if (!OpenClipboard(NULL)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *p = h ? (const wchar_t *)GlobalLock(h) : NULL;
    if (p) { g_savedClip = _wcsdup(p); GlobalUnlock(h); }
    CloseClipboard();
}
static void RestoreClipboardText(void) {
    if (!g_savedClip || !OpenClipboard(NULL)) return;
    SIZE_T bytes = (wcslen(g_savedClip) + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void *dst = GlobalLock(mem);
        if (dst) { memcpy(dst, g_savedClip, bytes); GlobalUnlock(mem); }
        EmptyClipboard();
        if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
    }
    CloseClipboard();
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

static void EnsureEdgeMode(int wantLang, int wantHangul) {
    wchar_t buf[64];
    for (int t = 0; t < 4; t++) {
        if (wantLang == 0x042A) {
            TypeAndRead("aa", buf, 64);
            if (IsVietnamese(buf)) return;
            PressLeftAltShift(0); Sleep(150);
        } else {
            TypeAndRead("aa", buf, 64);
            if (IsVietnamese(buf)) { PressLeftAltShift(0); Sleep(150); }
            TypeAndRead("gks", buf, 64);
            int isH = IsHangul(buf);
            if ((wantHangul && isH) || (!wantHangul && !isH)) return;
            PressRightAlt(); Sleep(120);
        }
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

int main(void) {
    HWND target = NULL;
    for (int i = 0; i < 80; i++) {
        HWND fg = GetForegroundWindow();
        wchar_t title[128] = {0};
        if (fg) GetWindowTextW(fg, title, 127);
        if (wcsstr(title, L"IME_TEST_PAGE")) { target = fg; break; }
        Sleep(100);
    }
    if (!target) { printf("Browser window with tests/ime_test_page.html not found!\n"); return 1; }
    g_target = target;
    Sleep(350);
    SaveClipboardText();
    atexit(RestoreClipboardText); /* also runs when a lost focus aborts the suite */

    RECT r; GetWindowRect(target, &r);
    SetCursorPos((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
    Sleep(200);

    wchar_t buf[64];
    printf("\n=== E2E Suite: Chromium (Chrome / Edge TSF) ===\n");

    /* Exact user bug #1: KOR(가) -> RightAlt(A) -> LeftAlt+Shift(VIE) -> type -> LeftAlt+Shift(KOR) -> MUST BE HANGUL */
    EnsureEdgeMode(0x0412, 1);
    PressRightAlt(); Sleep(100);               /* -> A */
    PressLeftAltShift(0); Sleep(150);          /* -> VIE */
    TypeAndRead("aa", buf, 64);
    Assert("E1a. Edge KOR(A) -> VIE types Vietnamese", IsVietnamese(buf), buf);
    PressLeftAltShift(0); Sleep(80);           /* -> KOR */
    TypeAndRead("gks", buf, 64);
    Assert("E1b. Edge VIE -> KOR (from prior A) auto-switches to Hangul", IsHangul(buf), buf);

    /* Exact user bug #2: KOR(A) -> LeftAlt+Shift(VIE, NO TYPING!) -> LeftAlt+Shift(KOR) -> MUST BE HANGUL */
    EnsureEdgeMode(0x0412, 0);
    PressLeftAltShift(0); Sleep(160);          /* -> VIE without typing */
    PressLeftAltShift(0); Sleep(80);           /* -> KOR */
    TypeAndRead("gks", buf, 64);
    Assert("E2. Edge KOR(A) -> VIE (no typing) -> KOR auto-switches to Hangul", IsHangul(buf), buf);

    /* E3: RightAlt manual toggle still works in Edge */
    EnsureEdgeMode(0x0412, 1);
    PressRightAlt(); Sleep(100);
    TypeAndRead("gks", buf, 64);
    Assert("E3. Edge KOR(Hangul) -> RightAlt stays English (A)", !IsHangul(buf) && buf[0] == L'g', buf);

    /* E4: Alt released before Shift in Edge */
    EnsureEdgeMode(0x0412, 0);
    PressLeftAltShift(1); Sleep(160);          /* -> VIE */
    PressLeftAltShift(1); Sleep(80);           /* -> KOR */
    TypeAndRead("gks", buf, 64);
    Assert("E4. Edge VIE -> KOR (Alt released before Shift) auto-switches to Hangul", IsHangul(buf), buf);

    /* E5: KOR(Hangul) -> VIE -> KOR no double toggle */
    EnsureEdgeMode(0x0412, 1);
    PressLeftAltShift(0); Sleep(160);
    TypeAndRead("aa", buf, 64);
    PressLeftAltShift(0); Sleep(80);
    TypeAndRead("gks", buf, 64);
    Assert("E5. Edge KOR(Hangul) -> VIE -> KOR stays Hangul", IsHangul(buf), buf);

    /* E6: Fast typing (25ms after switch) in Edge */
    EnsureEdgeMode(0x0412, 0);
    PressLeftAltShift(0); Sleep(160);
    PressLeftAltShift(0); Sleep(25);
    TypeAndRead("gks", buf, 64);
    Assert("E6. Edge fast typing (25ms after switch) auto-switches to Hangul", IsHangul(buf), buf);

    /* E7: Rapid multi-cycle in Edge */
    EnsureEdgeMode(0x0412, 0);
    PressLeftAltShift(0); Sleep(140);
    PressLeftAltShift(0); Sleep(100);
    PressRightAlt();      Sleep(80);
    PressLeftAltShift(0); Sleep(140);
    PressLeftAltShift(0); Sleep(80);
    TypeAndRead("gks", buf, 64);
    Assert("E7. Edge rapid multi-cycle KOR(A)->VIE->KOR->A->VIE->KOR ends in Hangul", IsHangul(buf), buf);

    PostMessageW(target, WM_CLOSE, 0, 0);
    printf("EDGE TOTAL: %d PASSED, %d FAILED\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
