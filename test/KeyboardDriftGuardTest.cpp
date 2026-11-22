//
// Headless tests for the keyboard-drift guard (KeyboardDriftGuard.h): when a
// keyboard "open" observation made while the IME is disabled must be answered
// with a re-asserted closed state, and when it must be left alone.
//
#include "utils/KeyboardDriftGuard.h"

#include <gtest/gtest.h>

using Ime::KeyboardDrift::ShouldReassertClosedKeyboard;

TEST(KeyboardDriftGuard, open_observed_while_disabled_reasserts_closed)
{
    // The reported drift: the user renames a file on the desktop (the Explorer
    // session opens the IME globally), switches back to the game, and Windows
    // re-applies the remembered input method — the keyboard is open again
    // although the IME was disabled before leaving the game.
    EXPECT_TRUE(ShouldReassertClosedKeyboard(true, true, false, 1));
    EXPECT_TRUE(ShouldReassertClosedKeyboard(true, true, false, 0xFFFFFFFFu));
}

TEST(KeyboardDriftGuard, closed_or_enabled_states_never_reassert)
{
    // Closed keyboard: nothing drifted, nothing to re-assert.
    EXPECT_FALSE(ShouldReassertClosedKeyboard(true, true, false, 0));
    // An enabled session's open keyboard is the point of the session.
    EXPECT_FALSE(ShouldReassertClosedKeyboard(true, false, true, 1));
    EXPECT_FALSE(ShouldReassertClosedKeyboard(true, false, false, 1));
}

TEST(KeyboardDriftGuard, focused_service_means_our_own_session_start_push)
{
    // DoEnable focuses the text service BEFORE SetSessionImeEnabled(true)
    // publishes open=1; that observation belongs to the enable, not to drift.
    EXPECT_FALSE(ShouldReassertClosedKeyboard(true, true, true, 1));
}

TEST(KeyboardDriftGuard, disabled_mod_leaves_the_users_input_method_alone)
{
    // Same gate as the WM_INPUTLANGCHANGE watchdog: with the mod off the
    // keyboard is the user's own input method and must not be fought.
    EXPECT_FALSE(ShouldReassertClosedKeyboard(false, true, false, 1));
}
