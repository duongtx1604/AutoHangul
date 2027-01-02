#include "test_framework.h"
#include "core.h"

static AhKeyEvent MakeKey(DWORD vk, BOOL down, BOOL osLAlt, BOOL osShift, BOOL osWin, BOOL osCtrl, DWORD timeMs) {
    AhKeyEvent e;
    ZeroMemory(&e, sizeof(e));
    e.vkCode = vk;
    e.isDown = down;
    e.isUp   = !down;
    e.osLAltDown = osLAlt;
    e.osShiftDown = osShift;
    e.osWinDown = osWin;
    e.osCtrlDown = osCtrl;
    e.timeMs = timeMs;
    return e;
}

/* --- Hook State Machine Unit Tests --- */

static void test_lalt_shift_alt_first(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    e = MakeKey(VK_LMENU, TRUE, TRUE, FALSE, FALSE, FALSE, FALSE);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);

    e = MakeKey(VK_LSHIFT, TRUE, TRUE, TRUE, FALSE, FALSE, FALSE);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
    TF_ASSERT(st.comboArmed);

    e = MakeKey(VK_LSHIFT, FALSE, TRUE, FALSE, FALSE, FALSE, FALSE);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_LANG_SWITCH);

    e = MakeKey(VK_LMENU, FALSE, FALSE, FALSE, FALSE, FALSE, FALSE);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
}

static void test_lalt_shift_shift_first_and_alt_released_first(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    e = MakeKey(VK_LSHIFT, TRUE, FALSE, TRUE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_LMENU, TRUE, TRUE, TRUE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_LMENU, FALSE, FALSE, TRUE, FALSE, FALSE, FALSE);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_LANG_SWITCH);

    e = MakeKey(VK_LSHIFT, FALSE, FALSE, FALSE, FALSE, FALSE, FALSE);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
}

static void test_lalt_rshift_also_triggers(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    e = MakeKey(VK_LMENU, TRUE, TRUE, FALSE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_RSHIFT, TRUE, TRUE, TRUE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_RSHIFT, FALSE, TRUE, FALSE, FALSE, FALSE, FALSE);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_LANG_SWITCH);
}

static void test_win_space_triggers(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    e = MakeKey(VK_LWIN, TRUE, FALSE, FALSE, TRUE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_SPACE, TRUE, FALSE, FALSE, TRUE, FALSE, FALSE);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
    e = MakeKey(VK_SPACE, FALSE, FALSE, FALSE, TRUE, FALSE, FALSE);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_LANG_SWITCH);
}

static void test_win_space_win_released_first(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    e = MakeKey(VK_LWIN, TRUE, FALSE, FALSE, FALSE, FALSE, 0);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_SPACE, TRUE, FALSE, FALSE, TRUE, FALSE, 50);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_LWIN, FALSE, FALSE, FALSE, TRUE, FALSE, 80);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_LANG_SWITCH);
    e = MakeKey(VK_SPACE, FALSE, FALSE, FALSE, FALSE, FALSE, 100);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);

    /* Win used without Space must not trigger anything */
    e = MakeKey(VK_LWIN, TRUE, FALSE, FALSE, FALSE, FALSE, 200);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_LWIN, FALSE, FALSE, FALSE, TRUE, FALSE, 250);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
}

static void test_ralt_passed_press_is_never_half_swallowed(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    /* Ctrl+RightAlt passes through, Ctrl is released, Right Alt keeps repeating */
    e = MakeKey(VK_RMENU, TRUE, FALSE, FALSE, FALSE, TRUE, 50);
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    e = MakeKey(VK_RMENU, TRUE, FALSE, FALSE, FALSE, FALSE, 550);
    e.osSelfDown = TRUE;
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
    e = MakeKey(VK_RMENU, FALSE, FALSE, FALSE, FALSE, FALSE, 600);
    e.osSelfDown = TRUE;
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS); /* else Right Alt stays stuck down system-wide */

    /* The next plain press switches as usual */
    e = MakeKey(VK_RMENU, TRUE, FALSE, FALSE, FALSE, FALSE, 900);
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_SWALLOW);
    TF_ASSERT_EQ(r.action, AH_ACT_RALT_SWITCH);
}

/* Right Alt on an AltGr layout: fake LCtrl down, RMENU down [, other key], fake LCtrl up, RMENU up */
static AhHookAction AltGrPress(AhHookState *st, BOOL realCtrl, DWORD otherKey, DWORD holdMs) {
    AhKeyEvent e = MakeKey(VK_LCONTROL, TRUE, FALSE, FALSE, FALSE, realCtrl, 1000);
    e.isAltGrCtrl = TRUE;
    AhHookResult r = AhHook_ProcessKey(st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    e = MakeKey(VK_RMENU, TRUE, FALSE, FALSE, FALSE, TRUE, 1000);
    r = AhHook_ProcessKey(st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
    if (otherKey) {
        e = MakeKey(otherKey, TRUE, FALSE, FALSE, FALSE, TRUE, 1040);
        TF_ASSERT_EQ(AhHook_ProcessKey(st, &e, TRUE, TRUE, FALSE).disposition, AH_HOOK_PASS);
    }
    e = MakeKey(VK_LCONTROL, FALSE, FALSE, FALSE, FALSE, TRUE, 1000 + holdMs);
    e.isAltGrCtrl = TRUE;
    AhHook_ProcessKey(st, &e, TRUE, TRUE, FALSE);
    e = MakeKey(VK_RMENU, FALSE, FALSE, FALSE, FALSE, realCtrl, 1000 + holdMs);
    r = AhHook_ProcessKey(st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    return r.action;
}

static void test_altgr_layout_lone_tap_switches(void) {
    AhHookState st; AhHook_Reset(&st);
    TF_ASSERT_EQ(AltGrPress(&st, FALSE, 0,   80),  AH_ACT_RALT_SWITCH);
    TF_ASSERT_EQ(AltGrPress(&st, FALSE, 'Q', 80),  AH_ACT_NONE); /* AltGr+Q types '@' */
    TF_ASSERT_EQ(AltGrPress(&st, FALSE, 0,   900), AH_ACT_NONE); /* held, then abandoned */
    TF_ASSERT_EQ(AltGrPress(&st, TRUE,  0,   80),  AH_ACT_NONE); /* real Ctrl + Right Alt */
    TF_ASSERT_EQ(AltGrPress(&st, FALSE, 0,   80),  AH_ACT_RALT_SWITCH);
}

static void test_polluted_shortcut_alt_shift_f_ignored(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    e = MakeKey(VK_LMENU, TRUE, TRUE, FALSE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_LSHIFT, TRUE, TRUE, TRUE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey('F', TRUE, TRUE, TRUE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey('F', FALSE, TRUE, TRUE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_LSHIFT, FALSE, TRUE, FALSE, FALSE, FALSE, FALSE);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
    e = MakeKey(VK_LMENU, FALSE, FALSE, FALSE, FALSE, FALSE, FALSE);
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
}

static void test_injected_keys_always_ignored(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e = MakeKey(VK_HANGUL, TRUE, FALSE, FALSE, FALSE, FALSE, TRUE);
    e.extraInfo = AH_INJECTED_TAG;
    AhHookResult r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
}

static void test_disabled_mode_passes_everything(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e = MakeKey(VK_HANGUL, TRUE, FALSE, FALSE, FALSE, FALSE, TRUE);
    AhHookResult r = AhHook_ProcessKey(&st, &e, FALSE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
}

static void test_ralt_default_off_never_swallows(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e = MakeKey(VK_HANGUL, TRUE, FALSE, FALSE, FALSE, FALSE, TRUE);
    AhHookResult r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);

    /* Cancels active monitor if user manually presses Right Alt */
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, TRUE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r.action, AH_ACT_CANCEL);
}

static void test_ralt_1key_swallows_repeat_and_vk_flip(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    /* Press Right Alt in VIE (VK_RMENU) */
    e = MakeKey(VK_RMENU, TRUE, FALSE, FALSE, FALSE, FALSE, 1000);
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_SWALLOW);
    TF_ASSERT_EQ(r.action, AH_ACT_RALT_SWITCH);

    /* Key auto-repeat while held (+30ms, +60ms, +500ms) -> swallowed, NO second switch */
    e.timeMs = 1030;
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_SWALLOW);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
    e.timeMs = 1500;
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_SWALLOW);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);

    /* Release arrives as VK_HANGUL because layout switched mid-press -> STILL swallowed! */
    e = MakeKey(VK_HANGUL, FALSE, FALSE, FALSE, FALSE, FALSE, 1550);
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_SWALLOW);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
    TF_ASSERT(!st.raltSwallowing);

    /* Missed KEYUP (e.g. UAC prompt) self-heals after >1500 ms gap */
    e = MakeKey(VK_HANGUL, TRUE, FALSE, FALSE, FALSE, FALSE, 2000);
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_RALT_SWITCH);
    e = MakeKey(VK_HANGUL, TRUE, FALSE, FALSE, FALSE, FALSE, 4000);
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_SWALLOW);
    TF_ASSERT_EQ(r.action, AH_ACT_RALT_SWITCH);
}

static void test_ralt_1key_allows_shift_overlap_preserves_ctrl_altgr(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    /* Shift held (typing Korean double consonant) + Right Alt -> MUST trigger switch */
    e = MakeKey(VK_LSHIFT, TRUE, FALSE, TRUE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    e = MakeKey(VK_HANGUL, TRUE, FALSE, TRUE, FALSE, FALSE, TRUE);
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_SWALLOW);
    TF_ASSERT_EQ(r.action, AH_ACT_RALT_SWITCH);
    e = MakeKey(VK_HANGUL, FALSE, FALSE, TRUE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    e = MakeKey(VK_LSHIFT, FALSE, FALSE, FALSE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);

    /* Ctrl + Right Alt (AltGr) -> MUST NOT be swallowed */
    e = MakeKey(VK_RMENU, TRUE, FALSE, FALSE, FALSE, TRUE, TRUE);
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
}

static void test_stuck_modifier_self_healing(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    /* Simulate LAlt DOWN + Tab DOWN (Alt+Tab into elevated window), missed LAlt UP! */
    e = MakeKey(VK_LMENU, TRUE, TRUE, FALSE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    e = MakeKey(VK_TAB, TRUE, TRUE, FALSE, FALSE, FALSE, FALSE);
    AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT(st.laltDown && st.comboPolluted);

    /* Later, OS reports LAlt is physically UP -> Right Alt MUST self-heal and work! */
    e = MakeKey(VK_HANGUL, TRUE, FALSE, FALSE, FALSE, FALSE, TRUE);
    r = AhHook_ProcessKey(&st, &e, TRUE, TRUE, FALSE);
    TF_ASSERT(!st.laltDown);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_SWALLOW);
    TF_ASSERT_EQ(r.action, AH_ACT_RALT_SWITCH);
}

/* --- IME Decision Engine Unit Tests --- */

static void test_ime_korean_english_triggers_imm_then_confirms(void) {
    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = {0};

    obs.lang = AH_LANG_KOREAN; obs.gotConv = TRUE; obs.conv = 0x0; obs.gotOpen = TRUE; obs.openStatus = 0; obs.elapsedMs = 4;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SET_IMM);

    /* Next tick: conv is 0x1 AND openStatus is 1 -> CONFIRMED */
    obs.conv = 0x1; obs.openStatus = 1; obs.elapsedMs = 8;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_CONFIRMED);
    TF_ASSERT(ms.hangulConfirmed);

    /* User starts typing -> DONE immediately */
    obs.userTyped = TRUE; obs.elapsedMs = 20;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_DONE);
}

static void test_ime_korean_conv_1_with_open_0_forces_open_and_escalates(void) {
    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = {0};

    /* Windows 11 Korean IME English mode: conv=0x1, openStatus=0 -> MUST NOT falsely confirm! */
    obs.lang = AH_LANG_KOREAN; obs.gotConv = TRUE; obs.conv = 0x1; obs.gotOpen = TRUE; obs.openStatus = 0; obs.elapsedMs = 4;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SET_IMM);

    /* If app keeps openStatus=0 after 50ms -> MUST escalate to VK_HANGUL */
    obs.elapsedMs = 50; obs.modifiersDown = FALSE;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SEND_VK_HANGUL);

    /* Once openStatus becomes 1 -> CONFIRMED */
    obs.openStatus = 1; obs.elapsedMs = 60;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_CONFIRMED);
}

static void test_ime_excel_0xfbb_preserved_as_valid_hangul(void) {
    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = {0};

    obs.lang = AH_LANG_KOREAN; obs.gotConv = TRUE; obs.conv = 0x0FBB; obs.gotOpen = TRUE; obs.openStatus = 1; obs.elapsedMs = 10;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_CONFIRMED);
    TF_ASSERT_EQ(ms.imcAttempts, 0); /* NEVER clobbers Excel custom mask */
}

static void test_ime_stale_vie_0x9_triggers_clean_imm(void) {
    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = {0};

    obs.lang = AH_LANG_KOREAN; obs.gotConv = TRUE; obs.conv = 0x9; obs.elapsedMs = 6;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SET_IMM);
}

static void test_ime_reverted_imm_escalates_to_vk_hangul(void) {
    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = {0};

    /* Attempt 1 at t=4ms */
    obs.lang = AH_LANG_KOREAN; obs.gotConv = TRUE; obs.conv = 0x0; obs.elapsedMs = 4; obs.modifiersDown = TRUE;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SET_IMM);

    /* Still 0 at t=20ms -> retry IMM once */
    obs.elapsedMs = 20;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SET_IMM);

    /* Still 0 at t=50ms while modifiers STILL down -> wait (never inject Alt+Hangul) */
    obs.elapsedMs = 50; obs.modifiersDown = TRUE;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_WAIT);

    /* Modifiers released at t=55ms -> escalate ONCE to VK_HANGUL */
    obs.elapsedMs = 55; obs.modifiersDown = FALSE;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_SEND_VK_HANGUL);

    /* Never double-sends VK_HANGUL */
    obs.elapsedMs = 65;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_WAIT);
}

static void test_ime_switches_away_to_vietnamese_stops(void) {
    AhMonitorState ms; AhMonitor_Reset(&ms);
    AhImeObservation obs = {0};

    obs.lang = AH_LANG_KOREAN; obs.gotConv = TRUE; obs.conv = 0x1; obs.elapsedMs = 2;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_CONFIRMED);

    obs.lang = 0x042A; obs.elapsedMs = 20; obs.requireSawChange = FALSE;
    TF_ASSERT_EQ(AhMonitor_Step(&ms, &obs), AH_IME_DONE);
}

/* --- Layout Cycling, CLI, and Path Helpers Unit Tests --- */

static void test_layout_cycling_2_and_3_languages(void) {
    HKL two[2] = { (HKL)(ULONG_PTR)0x04120412, (HKL)(ULONG_PTR)0x0409042A };
    AhLayoutChoice c = AhLayout_SelectNext(two, 2, two[0], 0x0412);
    TF_ASSERT(c.found);
    TF_ASSERT_EQ(c.nextLang, 0x042A);

    c = AhLayout_SelectNext(two, 2, two[1], 0x042A);
    TF_ASSERT(c.found);
    TF_ASSERT_EQ(c.nextLang, 0x0412);

    HKL three[3] = { (HKL)(ULONG_PTR)0x04120412, (HKL)(ULONG_PTR)0x0409042A, (HKL)(ULONG_PTR)0x04110411 };
    c = AhLayout_SelectNext(three, 3, NULL, 0x042A);
    TF_ASSERT(c.found);
    TF_ASSERT_EQ(c.nextLang, 0x0411);
    c = AhLayout_SelectNext(three, 3, three[2], 0x0411);
    TF_ASSERT_EQ(c.nextLang, 0x0412);

    /* Several queued presses advance several steps and wrap around */
    TF_ASSERT_EQ(AhLayout_SelectNth(two, 2, two[0], 0x0412, 2).nextLang, 0x0412);
    TF_ASSERT_EQ(AhLayout_SelectNth(three, 3, three[0], 0x0412, 2).nextLang, 0x0411);
    TF_ASSERT_EQ(AhLayout_SelectNth(three, 3, three[0], 0x0412, 4).nextLang, 0x042A);
    TF_ASSERT(!AhLayout_SelectNth(three, 3, three[0], 0x0412, 0).found);
}

static void test_ctrl_shift_switch_both_orders_and_pollution(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    /* Ctrl-first, Shift-second, Shift released first (ctrlShiftSwitch = TRUE) */
    e = MakeKey(VK_LCONTROL, TRUE, FALSE, FALSE, FALSE, TRUE, 100); e.ctrlShiftSwitch = TRUE;
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
    e = MakeKey(VK_LSHIFT, TRUE, FALSE, TRUE, FALSE, TRUE, 120); e.ctrlShiftSwitch = TRUE;
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT(st.ctrlComboArmed);
    e = MakeKey(VK_LSHIFT, FALSE, FALSE, FALSE, FALSE, TRUE, 140); e.ctrlShiftSwitch = TRUE;
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_LANG_SWITCH);
    e = MakeKey(VK_LCONTROL, FALSE, FALSE, FALSE, FALSE, FALSE, 160); e.ctrlShiftSwitch = TRUE;
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);

    /* Shift-first, Ctrl-second, Ctrl released first (ctrlShiftSwitch = TRUE) */
    e = MakeKey(VK_RSHIFT, TRUE, FALSE, TRUE, FALSE, FALSE, 200); e.ctrlShiftSwitch = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_RCONTROL, TRUE, FALSE, TRUE, FALSE, TRUE, 220); e.ctrlShiftSwitch = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_RCONTROL, FALSE, FALSE, TRUE, FALSE, FALSE, 240); e.ctrlShiftSwitch = TRUE;
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_LANG_SWITCH);
    e = MakeKey(VK_RSHIFT, FALSE, FALSE, FALSE, FALSE, FALSE, 260); e.ctrlShiftSwitch = TRUE;
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);

    /* Polluted Ctrl+Shift+C / F / P must NEVER trigger */
    e = MakeKey(VK_LCONTROL, TRUE, FALSE, FALSE, FALSE, TRUE, 300); e.ctrlShiftSwitch = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_LSHIFT, TRUE, FALSE, TRUE, FALSE, TRUE, 310); e.ctrlShiftSwitch = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey('C', TRUE, FALSE, TRUE, FALSE, TRUE, 320); e.ctrlShiftSwitch = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey('C', FALSE, FALSE, TRUE, FALSE, TRUE, 330); e.ctrlShiftSwitch = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_LSHIFT, FALSE, FALSE, FALSE, FALSE, TRUE, 340); e.ctrlShiftSwitch = TRUE;
    TF_ASSERT_EQ(AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE).action, AH_ACT_NONE);
    e = MakeKey(VK_LCONTROL, FALSE, FALSE, FALSE, FALSE, FALSE, 350); e.ctrlShiftSwitch = TRUE;
    TF_ASSERT_EQ(AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE).action, AH_ACT_NONE);

    /* Disabled when Windows hotkey is NOT Ctrl+Shift (ctrlShiftSwitch = FALSE) */
    e = MakeKey(VK_LCONTROL, TRUE, FALSE, FALSE, FALSE, TRUE, 400);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_LSHIFT, TRUE, FALSE, TRUE, FALSE, TRUE, 410);
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_LSHIFT, FALSE, FALSE, FALSE, FALSE, TRUE, 420);
    TF_ASSERT_EQ(AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE).action, AH_ACT_NONE);
    e = MakeKey(VK_LCONTROL, FALSE, FALSE, FALSE, FALSE, FALSE, 430);
    TF_ASSERT_EQ(AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE).action, AH_ACT_NONE);

    /* Stuck Ctrl self-heals when OS reports Ctrl UP */
    e = MakeKey(VK_LCONTROL, TRUE, FALSE, FALSE, FALSE, TRUE, 500); e.ctrlShiftSwitch = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT(st.ctrlDown);
    e = MakeKey('A', TRUE, FALSE, FALSE, FALSE, FALSE, 550); e.ctrlShiftSwitch = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT(!st.ctrlDown);
}

static void test_grave_accent_switch_when_enabled(void) {
    AhHookState st; AhHook_Reset(&st);
    AhKeyEvent e; AhHookResult r;

    /* Disabled by default (graveSwitch = FALSE) */
    e = MakeKey(VK_OEM_3, TRUE, FALSE, FALSE, FALSE, FALSE, 100);
    TF_ASSERT_EQ(AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE).action, AH_ACT_NONE);
    e = MakeKey(VK_OEM_3, FALSE, FALSE, FALSE, FALSE, FALSE, 120);
    TF_ASSERT_EQ(AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE).action, AH_ACT_NONE);

    /* Enabled (graveSwitch = TRUE) with no modifiers -> triggers on release, never swallowed */
    e = MakeKey(VK_OEM_3, TRUE, FALSE, FALSE, FALSE, FALSE, 200); e.graveSwitch = TRUE;
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r.action, AH_ACT_NONE);
    e = MakeKey(VK_OEM_3, FALSE, FALSE, FALSE, FALSE, FALSE, 220); e.graveSwitch = TRUE;
    r = AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    TF_ASSERT_EQ(r.disposition, AH_HOOK_PASS);
    TF_ASSERT_EQ(r.action, AH_ACT_LANG_SWITCH);

    /* Shift+~ or Ctrl+` must NOT trigger language switch */
    e = MakeKey(VK_LSHIFT, TRUE, FALSE, TRUE, FALSE, FALSE, 300); e.graveSwitch = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_OEM_3, TRUE, FALSE, TRUE, FALSE, FALSE, 310); e.graveSwitch = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
    e = MakeKey(VK_OEM_3, FALSE, FALSE, TRUE, FALSE, FALSE, 320); e.graveSwitch = TRUE;
    TF_ASSERT_EQ(AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE).action, AH_ACT_NONE);
    e = MakeKey(VK_LSHIFT, FALSE, FALSE, FALSE, FALSE, FALSE, 330); e.graveSwitch = TRUE;
    AhHook_ProcessKey(&st, &e, TRUE, FALSE, FALSE);
}

static void test_cli_parser_all_flags(void) {
    const wchar_t *a0[] = { L"AutoHangul.exe" };
    const wchar_t *a1[] = { L"AutoHangul.exe", L"--stop" };
    const wchar_t *a2[] = { L"AutoHangul.exe", L"--STATUS" };
    const wchar_t *a3[] = { L"AutoHangul.exe", L"--install-startup" };
    const wchar_t *a4[] = { L"AutoHangul.exe", L"--remove-startup" };
    const wchar_t *a5[] = { L"AutoHangul.exe", L"--enable-ralt-switch" };
    const wchar_t *a6[] = { L"AutoHangul.exe", L"--disable-ralt-switch" };
    const wchar_t *a7[] = { L"AutoHangul.exe", L"--diag" };
    const wchar_t *a8[] = { L"AutoHangul.exe", L"--bogus" };

    TF_ASSERT_EQ(AhCli_ParseArgs(1, a0), AH_CLI_RUN);
    TF_ASSERT_EQ(AhCli_ParseArgs(2, a1), AH_CLI_STOP);
    TF_ASSERT_EQ(AhCli_ParseArgs(2, a2), AH_CLI_STATUS);
    TF_ASSERT_EQ(AhCli_ParseArgs(2, a3), AH_CLI_INSTALL_STARTUP);
    TF_ASSERT_EQ(AhCli_ParseArgs(2, a4), AH_CLI_REMOVE_STARTUP);
    TF_ASSERT_EQ(AhCli_ParseArgs(2, a5), AH_CLI_ENABLE_RALT);
    TF_ASSERT_EQ(AhCli_ParseArgs(2, a6), AH_CLI_DISABLE_RALT);
    TF_ASSERT_EQ(AhCli_ParseArgs(2, a7), AH_CLI_DIAG);
    TF_ASSERT_EQ(AhCli_ParseArgs(2, a8), AH_CLI_UNKNOWN);
}

static void test_path_helpers(void) {
    wchar_t out[MAX_PATH];
    TF_ASSERT(AhPath_BuildSiblingFile(L"D:\\Tools\\AutoHangul.exe", L"AutoHangul.ini", out, MAX_PATH));
    TF_ASSERT_WSTR_EQ(out, L"D:\\Tools\\AutoHangul.ini");

    TF_ASSERT(AhPath_GetParentDir(L"D:\\Tools\\AutoHangul.exe", out, MAX_PATH));
    TF_ASSERT_WSTR_EQ(out, L"D:\\Tools");

    TF_ASSERT(AhPath_GetParentDir(L"C:\\AutoHangul.exe", out, MAX_PATH));
    TF_ASSERT_WSTR_EQ(out, L"C:\\");
}

int main(void) {
    printf("\n=== LAYER 1: UNIT TESTS ===\n");
    TF_RUN(test_lalt_shift_alt_first);
    TF_RUN(test_lalt_shift_shift_first_and_alt_released_first);
    TF_RUN(test_lalt_rshift_also_triggers);
    TF_RUN(test_win_space_triggers);
    TF_RUN(test_win_space_win_released_first);
    TF_RUN(test_ralt_passed_press_is_never_half_swallowed);
    TF_RUN(test_altgr_layout_lone_tap_switches);
    TF_RUN(test_polluted_shortcut_alt_shift_f_ignored);
    TF_RUN(test_injected_keys_always_ignored);
    TF_RUN(test_disabled_mode_passes_everything);
    TF_RUN(test_ralt_default_off_never_swallows);
    TF_RUN(test_ralt_1key_swallows_repeat_and_vk_flip);
    TF_RUN(test_ralt_1key_allows_shift_overlap_preserves_ctrl_altgr);
    TF_RUN(test_stuck_modifier_self_healing);
    TF_RUN(test_ime_korean_english_triggers_imm_then_confirms);
    TF_RUN(test_ime_korean_conv_1_with_open_0_forces_open_and_escalates);
    TF_RUN(test_ime_excel_0xfbb_preserved_as_valid_hangul);
    TF_RUN(test_ime_stale_vie_0x9_triggers_clean_imm);
    TF_RUN(test_ime_reverted_imm_escalates_to_vk_hangul);
    TF_RUN(test_ime_switches_away_to_vietnamese_stops);
    TF_RUN(test_layout_cycling_2_and_3_languages);
    TF_RUN(test_ctrl_shift_switch_both_orders_and_pollution);
    TF_RUN(test_grave_accent_switch_when_enabled);
    TF_RUN(test_cli_parser_all_flags);
    TF_RUN(test_path_helpers);
    return TfSummary("UNIT TESTS");
}
