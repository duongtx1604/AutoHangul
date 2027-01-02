#ifndef AUTOHANGUL_E2E_GUARD_H
#define AUTOHANGUL_E2E_GUARD_H

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#pragma comment(lib, "advapi32.lib")

static BOOL E2eToggleIsCtrlShift(HKEY hKey, const wchar_t *valueName) {
    wchar_t buf[16];
    DWORD type = 0, size = sizeof(buf);
    LONG rc = RegQueryValueExW(hKey, valueName, NULL, &type, (LPBYTE)buf, &size);
    if (rc != ERROR_SUCCESS || type != REG_SZ || size < sizeof(wchar_t)) return FALSE;
    buf[(sizeof(buf) / sizeof(buf[0])) - 1] = L'\0';
    return (CompareStringOrdinal(buf, -1, L"2", -1, FALSE) == CSTR_EQUAL);
}

static BOOL E2eUsesCtrlShift(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Keyboard Layout\\Toggle", 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return FALSE;
    }
    BOOL yes = E2eToggleIsCtrlShift(hKey, L"Language Hotkey") ||
               E2eToggleIsCtrlShift(hKey, L"Hotkey")          ||
               E2eToggleIsCtrlShift(hKey, L"Layout Hotkey");
    RegCloseKey(hKey);
    return yes;
}

/* Modifiers the OS currently considers held. A stuck one explains "typed nothing" failures. */
static void PrintHeldModifiers(void) {
    static const struct { int vk; const char *name; } keys[] = {
        { VK_LMENU, "LAlt" }, { VK_RMENU, "RAlt" }, { VK_LSHIFT, "LShift" }, { VK_RSHIFT, "RShift" },
        { VK_LCONTROL, "LCtrl" }, { VK_RCONTROL, "RCtrl" }, { VK_LWIN, "LWin" }, { VK_RWIN, "RWin" },
    };
    printf("    Held modifiers:");
    int n = 0;
    for (int i = 0; i < (int)(sizeof(keys) / sizeof(keys[0])); i++) {
        if (GetAsyncKeyState(keys[i].vk) & 0x8000) { printf(" %s", keys[i].name); n++; }
    }
    printf("%s\n", n ? "" : " none");
}

/*
 * Keys go to whatever window is in front, so stop at once if that is no longer the test window
 * (someone clicked elsewhere, a popup took focus) instead of typing into another app.
 */
static void RequireForeground(HWND testWindow, const wchar_t *titlePart) {
    HWND fg = GetForegroundWindow();
    wchar_t title[256] = {0};
    if (fg) GetWindowTextW(fg, title, 255);
    if (fg == testWindow && (!titlePart || wcsstr(title, titlePart))) return;
    printf("  [ABORT] The test window lost focus; no more keys are sent. Run the suite again\n"
           "          without touching the PC.\n");
    fflush(stdout);
    exit(3);
}

#endif /* AUTOHANGUL_E2E_GUARD_H */
