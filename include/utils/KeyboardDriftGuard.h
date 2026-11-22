//
// Pure decision logic for the keyboard open/close drift guard.
//
// The default disable mode ("close the IME through the cross-process global
// compartments, leave the user's input method selected") publishes the closed
// state ONCE per disable. Anything that re-opens the keyboard afterwards used
// to stick until the next enable/disable cycle: Windows re-applies the window's
// remembered input method on activation changes, and another application's IME
// session (renaming a file on the desktop opens the IME globally) propagates
// back into this thread at the next focus change. The user-visible shape is the
// reported "switch to the desktop, rename a file, switch back, and the IME is
// back — WASD piles up wwww in the composition window".
//
// Header-only and free of Windows/SKSE dependencies, so the headless suite
// covers it.
//

#pragma once

#include <cstdint>

namespace Ime::KeyboardDrift
{
/**
 * True when the thread keyboard open/close compartment was observed OPEN while
 * the IME is supposed to be disabled: the caller must re-assert the closed
 * state (thread + global compartments).
 *
 * Input-by-input:
 *  - modEnabled: with the mod disabled the keyboard is the user's own input
 *    method and must never be fought (same gate as the WM_INPUTLANGCHANGE
 *    watchdog).
 *  - imeDisabled: an open keyboard is the entire point of an enabled session.
 *  - observedOpenClose != 0: the drift this guard exists for.
 *  - !textServiceFocused: keeps our OWN session-start push out of the guard.
 *    DoEnable focuses the text service BEFORE SetSessionImeEnabled(true)
 *    publishes open=1, so a focused service means the observation belongs to a
 *    live (or starting) session, never to drift.
 */
[[nodiscard]] constexpr auto ShouldReassertClosedKeyboard(
    const bool modEnabled, const bool imeDisabled, const bool textServiceFocused, const std::uint32_t observedOpenClose
) -> bool
{
    return modEnabled && imeDisabled && !textServiceFocused && observedOpenClose != 0;
}
} // namespace Ime::KeyboardDrift
