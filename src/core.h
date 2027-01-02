#ifndef AUTOHANGUL_CORE_H
#define AUTOHANGUL_CORE_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AH_LANG_KOREAN          ((LANGID)0x0412)
#define AH_INJECTED_TAG         ((ULONG_PTR)0x41484E47UL) /* 'AHNG' */
#define AH_MONITOR_INTERVAL_MS  2
#define AH_MONITOR_DURATION_MS  250
#define AH_FALLBACK_MIN_MS      30
#define AH_ALTGR_TAP_MAX_MS     500

#ifndef IME_CMODE_NATIVE
#define IME_CMODE_NATIVE        0x0001
#endif
#ifndef IME_CMODE_FULLSHAPE
#define IME_CMODE_FULLSHAPE     0x0008
#endif

/* ============================================================================
 * 1. Low-Level Keyboard Hook State Machine (Pure, Deterministic, Self-Healing)
 * ============================================================================ */

typedef enum {
    AH_HOOK_PASS    = 0,
    AH_HOOK_SWALLOW = 1
} AhHookDisposition;

typedef enum {
    AH_ACT_NONE        = 0,
    AH_ACT_LANG_SWITCH = 1,
    AH_ACT_RALT_SWITCH = 2,
    AH_ACT_KEY_TYPED   = 3,
    AH_ACT_CANCEL      = 4
} AhHookAction;

typedef struct {
    DWORD     vkCode;
    ULONG_PTR extraInfo;
    BOOL      isDown;
    BOOL      isUp;
    /* Live OS physical key states (from GetAsyncKeyState) for self-healing missed KEYUPs */
    BOOL      osLAltDown;
    BOOL      osShiftDown;
    BOOL      osWinDown;
    BOOL      osCtrlDown;
    DWORD     timeMs;            /* Event timestamp (kb->time) for repeat vs missed-KEYUP detection */
    BOOL      osSelfDown;        /* OS already saw THIS key go down (i.e. this is a repeat of a passed press) */
    BOOL      isAltGrCtrl;       /* Fake Left Ctrl that Windows inserts before Right Alt on AltGr layouts */
    BOOL      ctrlShiftSwitch;   /* Windows Toggle hotkey is set to Ctrl+Shift ("2") */
    BOOL      graveSwitch;       /* Windows Toggle hotkey is set to Grave Accent ~ ("4") */
} AhKeyEvent;

typedef struct {
    BOOL  laltDown;
    BOOL  shiftDown;
    BOOL  winDown;
    BOOL  ctrlDown;
    BOOL  comboArmed;
    BOOL  comboPolluted;
    BOOL  ctrlComboArmed;
    BOOL  ctrlComboPolluted;
    BOOL  raltSwallowing;
    DWORD raltDownTimeMs;
    BOOL  winSpaceArmed;         /* Space was pressed during the current Win hold */
    BOOL  altGrFresh;            /* Fake AltGr Ctrl just went down with no real Ctrl held */
    BOOL  altGrTap;              /* Lone AltGr press in progress (no other key pressed since) */
} AhHookState;

typedef struct {
    AhHookDisposition disposition;
    AhHookAction      action;
} AhHookResult;

void         AhHook_Reset(AhHookState *st);
AhHookResult AhHook_ProcessKey(AhHookState *st,
                               const AhKeyEvent *ev,
                               BOOL enabled,
                               BOOL rightAltSwitch,
                               BOOL workerMonitoring);

/* ============================================================================
 * 2. IME Conversion Decision Engine (Handles Win32, TSF, Chromium, Excel 0xFBB)
 * ============================================================================ */

typedef enum {
    AH_IME_WAIT            = 0,
    AH_IME_SET_IMM         = 1, /* Send IMC_SETCONVERSIONMODE(1) + IMC_SETOPENSTATUS(1) */
    AH_IME_SEND_VK_HANGUL  = 2, /* Escalate to hardware VK_HANGUL when IMM was ignored/reverted */
    AH_IME_CONFIRMED       = 3, /* Confirmed in Hangul mode */
    AH_IME_DONE            = 4  /* Stop monitoring immediately */
} AhImeDecision;

typedef struct {
    BOOL      sawKorean;
    BOOL      hangulConfirmed;
    int       imcAttempts;
    BOOL      sentFallback;
} AhMonitorState;

typedef struct {
    LANGID    lang;
    BOOL      gotConv;
    DWORD_PTR conv;
    BOOL      gotOpen;
    DWORD_PTR openStatus;        /* IMC_GETOPENSTATUS: 0 = English/closed even if conv bit 0 == 1! */
    ULONGLONG elapsedMs;
    BOOL      modifiersDown;
    BOOL      userTyped;
    BOOL      requireSawChange;
} AhImeObservation;

void          AhMonitor_Reset(AhMonitorState *ms);
AhImeDecision AhMonitor_Step(AhMonitorState *ms, const AhImeObservation *obs);

/* ============================================================================
 * 3. Keyboard Layout Selection (Deterministic Multi-Language Cycling)
 * ============================================================================ */

typedef struct {
    HKL    nextHkl;
    LANGID nextLang;
    BOOL   found;
} AhLayoutChoice;

AhLayoutChoice AhLayout_SelectNext(const HKL *list, int count, HKL curHkl, LANGID curLang);
/* Same, but advances by `steps` presses at once (used when presses queued up). */
AhLayoutChoice AhLayout_SelectNth(const HKL *list, int count, HKL curHkl, LANGID curLang, int steps);

/* ============================================================================
 * 4. CLI Argument Parser & Path Helpers (Pure, Contract-Tested)
 * ============================================================================ */

typedef enum {
    AH_CLI_RUN             = 0,
    AH_CLI_STOP            = 1,
    AH_CLI_STATUS          = 2,
    AH_CLI_INSTALL_STARTUP = 3,
    AH_CLI_REMOVE_STARTUP  = 4,
    AH_CLI_ENABLE_RALT     = 5,
    AH_CLI_DISABLE_RALT    = 6,
    AH_CLI_DIAG            = 7,
    AH_CLI_UNKNOWN         = 8
} AhCliCommand;

AhCliCommand AhCli_ParseArgs(int argc, const wchar_t *const *argv);
BOOL         AhPath_BuildSiblingFile(const wchar_t *exePath, const wchar_t *fileName,
                                     wchar_t *outBuf, DWORD cap);
BOOL         AhPath_GetParentDir(const wchar_t *filePath, wchar_t *outBuf, DWORD cap);

#ifdef __cplusplus
}
#endif

#endif /* AUTOHANGUL_CORE_H */
