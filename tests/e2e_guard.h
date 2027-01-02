#ifndef AUTOHANGUL_E2E_GUARD_H
#define AUTOHANGUL_E2E_GUARD_H

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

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
