#include "core.h"

/* ============================================================================
 * 1. Low-Level Keyboard Hook State Machine
 * ============================================================================ */

void AhHook_Reset(AhHookState *st) {
    if (!st) return;
    st->laltDown          = FALSE;
    st->shiftDown         = FALSE;
    st->winDown           = FALSE;
    st->ctrlDown          = FALSE;
    st->comboArmed        = FALSE;
    st->comboPolluted     = FALSE;
    st->ctrlComboArmed    = FALSE;
    st->ctrlComboPolluted = FALSE;
    st->raltSwallowing    = FALSE;
    st->raltDownTimeMs    = 0;
    st->winSpaceArmed     = FALSE;
    st->altGrFresh        = FALSE;
    st->altGrTap          = FALSE;
}

AhHookResult AhHook_ProcessKey(AhHookState *st,
                               const AhKeyEvent *ev,
                               BOOL enabled,
                               BOOL rightAltSwitch,
                               BOOL workerMonitoring) {
    AhHookResult res;
    res.disposition = AH_HOOK_PASS;
    res.action      = AH_ACT_NONE;

    if (!st || !ev || !enabled) {
        return res;
    }

    /* Never process our own injected keystrokes */
    if (ev->extraInfo == AH_INJECTED_TAG) {
        return res;
    }

    DWORD vk = ev->vkCode;

    /*
     * Self-heal any missed KEYUP (e.g. after switching to an elevated/UAC window or Alt+Tab):
     * If a tracked modifier is marked down in state, yet the OS reports it physically UP
     * and the current event is not its own KEYUP, clear the stale bit immediately.
     */
    if (st->laltDown && !ev->osLAltDown && !(vk == VK_LMENU && ev->isUp)) {
        st->laltDown = FALSE;
        if (!st->shiftDown) {
            st->comboArmed    = FALSE;
            st->comboPolluted = FALSE;
        }
    }
    if (st->shiftDown && !ev->osShiftDown && !((vk == VK_LSHIFT || vk == VK_RSHIFT) && ev->isUp)) {
        st->shiftDown = FALSE;
        if (!st->laltDown) {
            st->comboArmed    = FALSE;
            st->comboPolluted = FALSE;
        }
    }
    if (st->winDown && !ev->osWinDown && !((vk == VK_LWIN || vk == VK_RWIN) && ev->isUp)) {
        st->winDown       = FALSE;
        st->winSpaceArmed = FALSE;
    }
    if (st->ctrlDown && !ev->osCtrlDown && !((vk == VK_LCONTROL || vk == VK_RCONTROL) && ev->isUp)) {
        st->ctrlDown = FALSE;
        if (!st->shiftDown) {
            st->ctrlComboArmed    = FALSE;
            st->ctrlComboPolluted = FALSE;
        }
    }
    /*
     * NOTE: NEVER clear st->raltSwallowing using GetAsyncKeyState!
     * Because WH_KEYBOARD_LL swallows Right Alt (return 1), Windows never updates
     * its async key-state table for that key. Stale raltSwallowing is healed via
     * event timestamps (> 1500 ms) inside the Right Alt handler below.
     */

    /*
     * AltGr layouts (German, French, ...): Windows reports Right Alt as a fake Left Ctrl
     * followed by VK_RMENU. Remember whether that pair started without a real Ctrl held.
     */
    if (ev->isAltGrCtrl) {
        if (ev->isDown) st->altGrFresh = !ev->osCtrlDown;
        return res;
    }
    if (ev->isDown && vk != VK_RMENU && vk != VK_HANGUL) {
        st->altGrTap = FALSE; /* AltGr is being used to type a character, not as a switch key */
    }

    if (vk == VK_LCONTROL || vk == VK_RCONTROL) {
        if (ev->isDown) {
            if (!st->ctrlDown && !st->shiftDown) {
                st->ctrlComboPolluted = FALSE;
            }
            st->ctrlDown = TRUE;
            if (st->laltDown || st->shiftDown) {
                st->comboPolluted = TRUE;
                st->comboArmed    = FALSE;
            }
            if (st->laltDown || st->winDown) {
                st->ctrlComboPolluted = TRUE;
                st->ctrlComboArmed    = FALSE;
            } else if (st->shiftDown && !st->ctrlComboPolluted) {
                st->ctrlComboArmed = TRUE;
            }
        } else if (ev->isUp) {
            if (ev->ctrlShiftSwitch && st->ctrlComboArmed && !st->ctrlComboPolluted) {
                st->ctrlComboArmed = FALSE;
                res.action = AH_ACT_LANG_SWITCH;
            }
            st->ctrlDown = FALSE;
            if (!st->shiftDown) {
                st->ctrlComboPolluted = FALSE;
                st->ctrlComboArmed    = FALSE;
            }
        }
        return res;
    }

    if (vk == VK_LMENU) {
        if (ev->isDown) {
            if (!st->laltDown && !st->shiftDown) {
                st->comboPolluted = FALSE;
            }
            st->laltDown = TRUE;
            if (st->ctrlDown || st->shiftDown) {
                st->ctrlComboPolluted = TRUE;
                st->ctrlComboArmed    = FALSE;
            }
            if (st->shiftDown && !st->ctrlDown && !st->winDown && !st->comboPolluted) {
                st->comboArmed = TRUE;
            }
        } else if (ev->isUp) {
            if (st->comboArmed && !st->comboPolluted) {
                st->comboArmed = FALSE;
                res.action = AH_ACT_LANG_SWITCH;
            }
            st->laltDown = FALSE;
            if (!st->shiftDown) {
                st->comboPolluted = FALSE;
                st->comboArmed    = FALSE;
            }
        }
        return res;
    }

    if (vk == VK_LSHIFT || vk == VK_RSHIFT) {
        if (ev->isDown) {
            if (!st->laltDown && !st->shiftDown) {
                st->comboPolluted = FALSE;
            }
            if (!st->ctrlDown && !st->shiftDown) {
                st->ctrlComboPolluted = FALSE;
            }
            st->shiftDown = TRUE;
            if (st->laltDown && !st->ctrlDown && !st->winDown && !st->comboPolluted) {
                st->comboArmed = TRUE;
            }
            if (st->ctrlDown && !st->laltDown && !st->winDown && !st->ctrlComboPolluted) {
                st->ctrlComboArmed = TRUE;
            }
        } else if (ev->isUp) {
            if (st->comboArmed && !st->comboPolluted) {
                st->comboArmed = FALSE;
                res.action = AH_ACT_LANG_SWITCH;
            } else if (ev->ctrlShiftSwitch && st->ctrlComboArmed && !st->ctrlComboPolluted) {
                st->ctrlComboArmed = FALSE;
                res.action = AH_ACT_LANG_SWITCH;
            }
            st->shiftDown = FALSE;
            if (!st->laltDown) {
                st->comboPolluted = FALSE;
                st->comboArmed    = FALSE;
            }
            if (!st->ctrlDown) {
                st->ctrlComboPolluted = FALSE;
                st->ctrlComboArmed    = FALSE;
            }
        }
        return res;
    }

    if (vk == VK_LWIN || vk == VK_RWIN) {
        if (ev->isDown) {
            st->winDown           = TRUE;
            st->comboPolluted     = TRUE;
            st->comboArmed        = FALSE;
            st->ctrlComboPolluted = TRUE;
            st->ctrlComboArmed    = FALSE;
        } else if (ev->isUp) {
            /*
             * Windows may only commit the Win+Space choice when Win is released, and Win is
             * often released before Space: always re-check the IME at this point.
             */
            if (st->winSpaceArmed) {
                res.action = AH_ACT_LANG_SWITCH;
            }
            st->winDown       = FALSE;
            st->winSpaceArmed = FALSE;
        }
        return res;
    }

    if (vk == VK_SPACE && st->winDown) {
        if (ev->isDown) {
            st->winSpaceArmed = TRUE;
        } else if (ev->isUp) {
            res.action = AH_ACT_LANG_SWITCH;
        }
        return res;
    }

    if (vk == VK_HANGUL || vk == VK_RMENU) {
        if (rightAltSwitch) {
            /*
             * Optional 1-key mode: swallow Right Alt cleanly (even if Shift is still
             * momentarily held after typing Korean double consonants!), preserving only
             * Ctrl+RightAlt (AltGr), LAlt+RightAlt, and Win+RightAlt.
             */
            if (ev->isDown) {
                /*
                 * Self-heal only if a KEYUP was genuinely missed (e.g. UAC prompt appeared mid-press).
                 * Windows maximum keyboard repeat delay is 1000 ms, so > 1500 ms gap guarantees
                 * this is a fresh press rather than an OS key auto-repeat.
                 */
                if (st->raltSwallowing && (DWORD)(ev->timeMs - st->raltDownTimeMs) > 1500) {
                    st->raltSwallowing = FALSE;
                }
                /*
                 * Windows already saw this key go down (press passed through with Ctrl/LAlt/Win,
                 * or the mode was enabled mid-press). Swallowing now would also swallow the
                 * KEYUP and leave Right Alt stuck down in every app, so keep passing it.
                 */
                if (!st->raltSwallowing && ev->osSelfDown) {
                    return res;
                }
                if (!st->raltSwallowing && !ev->osCtrlDown && !st->laltDown && !st->winDown) {
                    st->raltSwallowing = TRUE;
                    st->raltDownTimeMs = ev->timeMs;
                    res.disposition = AH_HOOK_SWALLOW;
                    res.action      = AH_ACT_RALT_SWITCH;
                    return res;
                }
                if (st->raltSwallowing) {
                    st->raltDownTimeMs = ev->timeMs;
                    res.disposition = AH_HOOK_SWALLOW;
                    return res;
                }
                /* AltGr layout: pass the press so AltGr characters work; a lone tap switches on release */
                if (st->altGrFresh && !st->laltDown && !st->shiftDown && !st->winDown) {
                    st->altGrTap       = TRUE;
                    st->raltDownTimeMs = ev->timeMs;
                }
                st->altGrFresh = FALSE;
            } else if (ev->isUp && st->raltSwallowing) {
                st->raltSwallowing = FALSE;
                res.disposition = AH_HOOK_SWALLOW;
                return res;
            } else if (ev->isUp && st->altGrTap) {
                st->altGrTap = FALSE;
                if ((DWORD)(ev->timeMs - st->raltDownTimeMs) <= AH_ALTGR_TAP_MAX_MS) {
                    res.action = AH_ACT_RALT_SWITCH;
                }
            }
            return res;
        }

        /* Default mode (rightAltSwitch == FALSE): NEVER swallow Right Alt */
        if (ev->isDown && workerMonitoring) {
            res.action = AH_ACT_CANCEL;
        }
        if (st->laltDown || st->shiftDown) {
            st->comboPolluted = TRUE;
            st->comboArmed    = FALSE;
        }
        if (st->ctrlDown || st->shiftDown) {
            st->ctrlComboPolluted = TRUE;
            st->ctrlComboArmed    = FALSE;
        }
        return res;
    }

    /* Windows Grave Accent (~) language toggle when enabled and no modifiers are held */
    if (vk == VK_OEM_3 && ev->graveSwitch &&
        !st->laltDown && !st->shiftDown && !st->winDown && !st->ctrlDown) {
        if (ev->isUp) {
            res.action = AH_ACT_LANG_SWITCH;
        }
        return res;
    }

    /* Any other key */
    if (ev->isDown && (st->laltDown || st->shiftDown || st->ctrlDown)) {
        if (st->laltDown || st->shiftDown) {
            st->comboPolluted = TRUE;
            st->comboArmed    = FALSE;
        }
        if (st->ctrlDown || st->shiftDown) {
            st->ctrlComboPolluted = TRUE;
            st->ctrlComboArmed    = FALSE;
        }
    } else if (ev->isDown && workerMonitoring &&
               ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))) {
        res.action = AH_ACT_KEY_TYPED;
    }

    return res;
}

/* ============================================================================
 * 2. IME Conversion Decision Engine
 * ============================================================================ */

void AhMonitor_Reset(AhMonitorState *ms) {
    if (!ms) return;
    ms->sawKorean       = FALSE;
    ms->hangulConfirmed = FALSE;
    ms->imcAttempts     = 0;
    ms->sentFallback    = FALSE;
}

AhImeDecision AhMonitor_Step(AhMonitorState *ms, const AhImeObservation *obs) {
    if (!ms || !obs) return AH_IME_DONE;

    if (obs->lang == AH_LANG_KOREAN) {
        ms->sawKorean = TRUE;

        if (!obs->gotConv) {
            if (obs->elapsedMs >= AH_MONITOR_DURATION_MS) return AH_IME_DONE;
            return AH_IME_WAIT;
        }

        /*
         * Exact 0x0009 (NATIVE | FULLSHAPE) is Vietnamese Telex's transient mask
         * before Korean IME finishes activating; do not treat it as confirmed Korean yet.
         * Note: Excel reports 0x0FBB (bit 0 = 1, high bits = 0xFB0) which IS valid Hangul.
         * CRITICAL (Windows 11 Korean IME): English (A) mode can report conv=0x1 with
         * IMC_GETOPENSTATUS == 0 (closed)! Both isNative AND isOpen must hold for Hangul.
         */
        BOOL isStaleVieMask = (obs->conv == (IME_CMODE_NATIVE | IME_CMODE_FULLSHAPE));
        BOOL isNative       = ((obs->conv & IME_CMODE_NATIVE) != 0) && !isStaleVieMask;
        BOOL isOpen         = (!obs->gotOpen) || (obs->openStatus != 0);

        if (!isNative || !isOpen) {
            ms->hangulConfirmed = FALSE;

            /* First try non-intrusive IMM32 IMC_SETCONVERSIONMODE(1) */
            if (ms->imcAttempts == 0) {
                ms->imcAttempts = 1;
                return AH_IME_SET_IMM;
            }

            /*
             * If IMM32 was ignored or reverted by a TSF app (e.g. Excel / stubborn UWP)
             * after FALLBACK_MIN_MS and switch modifiers are released, escalate ONCE to VK_HANGUL.
             */
            if (!ms->sentFallback && obs->elapsedMs >= AH_FALLBACK_MIN_MS && !obs->modifiersDown) {
                ms->sentFallback = TRUE;
                return AH_IME_SEND_VK_HANGUL;
            }

            /* Retry IMM32 once more early (e.g. TSF settled after t=0ms) */
            if (ms->imcAttempts == 1 && obs->elapsedMs >= 12) {
                ms->imcAttempts = 2;
                return AH_IME_SET_IMM;
            }

            if (obs->elapsedMs >= AH_MONITOR_DURATION_MS) return AH_IME_DONE;
            return AH_IME_WAIT;
        }

        /* Native Hangul is confirmed! */
        ms->hangulConfirmed = TRUE;
        if (obs->userTyped || obs->elapsedMs >= AH_MONITOR_DURATION_MS) {
            return AH_IME_DONE;
        }
        return AH_IME_CONFIRMED;
    }

    /* Non-Korean language active */
    if (obs->lang != 0 && ms->sawKorean && !obs->requireSawChange) {
        return AH_IME_DONE;
    }

    if (obs->elapsedMs >= AH_MONITOR_DURATION_MS) {
        return AH_IME_DONE;
    }
    return AH_IME_WAIT;
}

/* ============================================================================
 * 3. Keyboard Layout Selection
 * ============================================================================ */

AhLayoutChoice AhLayout_SelectNext(const HKL *list, int count, HKL curHkl, LANGID curLang) {
    return AhLayout_SelectNth(list, count, curHkl, curLang, 1);
}

AhLayoutChoice AhLayout_SelectNth(const HKL *list, int count, HKL curHkl, LANGID curLang, int steps) {
    AhLayoutChoice ch;
    ch.nextHkl  = NULL;
    ch.nextLang = 0;
    ch.found    = FALSE;

    if (!list || count < 2 || steps < 1) {
        return ch;
    }

    int curIdx = -1;
    if (curHkl != NULL) {
        for (int i = 0; i < count; i++) {
            if (list[i] == curHkl) {
                curIdx = i;
                break;
            }
        }
    }
    if (curIdx < 0 && curLang != 0) {
        for (int i = 0; i < count; i++) {
            if ((LANGID)LOWORD((ULONG_PTR)list[i]) == curLang) {
                curIdx = i;
                break;
            }
        }
    }
    if (curIdx < 0) curIdx = 0;

    HKL next = list[(curIdx + steps % count) % count];
    ch.nextHkl  = next;
    ch.nextLang = (LANGID)LOWORD((ULONG_PTR)next);
    ch.found    = TRUE;
    return ch;
}

/* ============================================================================
 * 4. CLI Argument Parser & Path Helpers
 * ============================================================================ */

/* Ordinal compare: unlike lstrcmpiW, not affected by the user's locale (e.g. Turkish I) */
static BOOL ArgEquals(const wchar_t *arg, const wchar_t *flag) {
    return CompareStringOrdinal(arg, -1, flag, -1, TRUE) == CSTR_EQUAL;
}

AhCliCommand AhCli_ParseArgs(int argc, const wchar_t *const *argv) {
    if (!argv || argc <= 1) {
        return AH_CLI_RUN;
    }
    for (int i = 1; i < argc; i++) {
        if (!argv[i] || argv[i][0] == L'\0') continue;
        if (ArgEquals(argv[i], L"--stop"))                return AH_CLI_STOP;
        if (ArgEquals(argv[i], L"--status"))              return AH_CLI_STATUS;
        if (ArgEquals(argv[i], L"--install-startup"))     return AH_CLI_INSTALL_STARTUP;
        if (ArgEquals(argv[i], L"--remove-startup"))      return AH_CLI_REMOVE_STARTUP;
        if (ArgEquals(argv[i], L"--enable-ralt-switch"))  return AH_CLI_ENABLE_RALT;
        if (ArgEquals(argv[i], L"--disable-ralt-switch")) return AH_CLI_DISABLE_RALT;
        if (ArgEquals(argv[i], L"--diag"))                return AH_CLI_DIAG;
        return AH_CLI_UNKNOWN;
    }
    return AH_CLI_RUN;
}

BOOL AhPath_GetParentDir(const wchar_t *filePath, wchar_t *outBuf, DWORD cap) {
    if (!filePath || !outBuf || cap < 2) return FALSE;
    int len = lstrlenW(filePath);
    if (len <= 0) return FALSE;

    int lastSlash = -1;
    for (int i = 0; i < len; i++) {
        if (filePath[i] == L'\\' || filePath[i] == L'/') {
            lastSlash = i;
        }
    }
    if (lastSlash <= 0) return FALSE;

    /* Preserve trailing slash for root paths like "C:\" */
    DWORD copyLen = (lastSlash == 2 && filePath[1] == L':') ? 3 : (DWORD)lastSlash;
    if (copyLen + 1 > cap) return FALSE;

    CopyMemory(outBuf, filePath, copyLen * sizeof(wchar_t));
    outBuf[copyLen] = L'\0';
    return TRUE;
}

BOOL AhPath_BuildSiblingFile(const wchar_t *exePath, const wchar_t *fileName,
                             wchar_t *outBuf, DWORD cap) {
    if (!exePath || !fileName || !outBuf || cap < 4) return FALSE;
    if (fileName[0] == L'\0') return FALSE;

    int len = lstrlenW(exePath);
    int lastSlash = -1;
    for (int i = 0; i < len; i++) {
        if (exePath[i] == L'\\' || exePath[i] == L'/') {
            lastSlash = i;
        }
    }
    if (lastSlash < 0) return FALSE;

    DWORD dirPrefix = (DWORD)(lastSlash + 1);
    DWORD nameLen   = (DWORD)lstrlenW(fileName);
    if (dirPrefix + nameLen + 1 > cap) return FALSE;

    CopyMemory(outBuf, exePath, dirPrefix * sizeof(wchar_t));
    CopyMemory(outBuf + dirPrefix, fileName, (nameLen + 1) * sizeof(wchar_t));
    return TRUE;
}
