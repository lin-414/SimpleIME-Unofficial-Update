#include "ime/ImeManager.h"

#include "FakeDirectInputDevice.h"
#include "ImeWnd.hpp"
#include "RE/ControlMap.h"
#include "hooks/HostRegistry.h"
#include "hooks/InputDispatchHook.h"
#include "hooks/UIPlatformBridge.h"
#include "hooks/PrismaBridge.h"
#include "hooks/ScaleformHook.h"
#include "imguiex/ErrorNotifier.h"
#include "log.h"

#include <processthreadsapi.h>
#include <utility>
#include <windows.h>

namespace Ime
{

auto ImeManager::Focus(const HWND hwnd) -> bool
{
    auto        hwndThread      = GetWindowThreadProcessId(hwnd, nullptr);
    const DWORD currentThreadId = GetCurrentThreadId();
    bool        success         = true;
    if (hwndThread != currentThreadId)
    {
        success = AttachThreadInput(hwndThread, currentThreadId, TRUE) != FALSE;
        if (success)
        {
            SetFocus(hwnd);
            // Always detach, even if SetFocus throws or returns early.
            AttachThreadInput(hwndThread, currentThreadId, FALSE);
        }
    }
    else
    {
        SetFocus(hwnd);
    }
    return success;
}

auto ImeManager::ForceEnglishKeyboardOnGameThread() const -> void
{
    // TSF profile activation and ActivateKeyboardLayout(KLF_SETFORPROCESS)
    // (both done in ActivateKeyboardEng on the IME thread) never change the
    // layout of the already-running game main thread: keyboard layouts are
    // per-thread, and keystrokes for the game window are translated on the
    // thread that owns it. AttachThreadInput does not help either — it only
    // shares focus/capture state, not layouts. The documented way to switch
    // another thread's layout is to ask the window itself: DefWindowProc
    // handles WM_INPUTLANGCHANGEREQUEST by activating the layout on the
    // owning thread (the same thing the taskbar language bar does). The game
    // window is foreground at this point (the disable path restored focus),
    // and our hooked MainWndProc forwards the message to the original
    // WndProc/DefWindowProc, so this reaches the game thread.
    if (m_gameHwnd == nullptr)
    {
        return;
    }
    const DWORD gameThreadId = GetWindowThreadProcessId(m_gameHwnd, nullptr);
    if (gameThreadId == 0)
    {
        return;
    }
    // Load (without activating — ActivateKeyboardEng already activated it on
    // the IME thread) to get a valid HKL. "00000409" is the en-US layout,
    // present on practically every system; it is installed if missing.
    const HKL hklEnglish = LoadKeyboardLayout(L"00000409", 0);
    if (hklEnglish == nullptr)
    {
        logger::warn("ForceEnglishKeyboardOnGameThread: LoadKeyboardLayout failed, error {}", GetLastError());
        return;
    }
    const auto layoutBefore = GetKeyboardLayout(gameThreadId);
    if (layoutBefore == hklEnglish)
    {
        logger::debug("Game thread ({}) already uses the English layout {:p}", gameThreadId, static_cast<void *>(hklEnglish));
        return;
    }
    if (PostMessageW(m_gameHwnd, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(hklEnglish)) == FALSE)
    {
        logger::warn("ForceEnglishKeyboardOnGameThread: PostMessage(WM_INPUTLANGCHANGEREQUEST) failed, error {}", GetLastError());
        return;
    }
    logger::info(
        "Requested English layout {:p} for the game thread {} (was {:p}); WM_INPUTLANGCHANGE in the log confirms the switch",
        static_cast<void *>(hklEnglish),
        gameThreadId,
        static_cast<void *>(layoutBefore)
    );
}

auto ImeManager::EnableIme(bool enable) -> Result
{
    logger::debug("ImeManager::{} {}", __func__, enable ? "enable" : "disable");

    // Consume the force flag up front: the early returns below must not leave
    // it armed, or the next sync of ANY state would force-run the whole body —
    // including the disable path's AbortIme + English-profile + focus dance.
    const bool forceUpdate = std::exchange(m_isForceUpdate, false);

    // Prisma UI coordination. When a Prisma view (PMCM, Outfit Wheeler, ...)
    // holds input capture, SimpleIME TAKES OVER text entry: the enable below
    // moves the Win32 focus to our ImeWnd (the candidate window shows, the
    // composition runs on our TSF document), committed text is delivered
    // through the game window's WM_CHAR stream (PrismaUI's subclass feeds the
    // focused view — see PrismaBridge::QueueText), and the disable path
    // returns the focus so Prisma's own associated IME context serves any
    // further native typing. The two pipelines never hold the keyboard at the
    // same time. The one remaining stand-down is the fail-safe: PrismaUI is
    // present but its public V1 API failed to negotiate — no polling, so no
    // takeover trigger for its views. While the association handshake says a
    // Prisma session is live, Prisma's own native IME pipeline keeps the
    // keyboard and our IME stays off (previously this suppressed the IME for
    // the WHOLE game session on such installs, killing the mod everywhere).
    if (enable && m_settings.input.prismaAvoidance && Hooks::PrismaBridge::OwnsInput() &&
        !Hooks::PrismaBridge::ShouldRoute())
    {
        logger::info("IME enable suppressed: a Prisma session is live but its V1 API is unavailable; Prisma's native IME pipeline keeps the keyboard");
        return Result::SUCCESS;
    }

    // Do nothing if caller want to disable IME.
    if (enable)
    {
        // Wait out a physically held button first. The focus move itself is what
        // breaks the field that is opening: the game window loses the focus, the
        // host's WndProc clears ImGui's key/mouse state, and the engine replays the
        // still-held button as a fresh press — a replayed Enter validates the
        // InputText and a replayed mouse press counts as "clicked outside the
        // field". The temporary numeric field a mod menu opens from a Drag/Slider
        // then dies in the frame it appeared (in-game 2026-10-21: the first
        // Ctrl+click on a value field only flashed, the second one worked).
        //
        // The held state MUST come from the OS: after the IME window owns the Win32
        // focus DirectInput stops reporting releases, so the engine's own held-key
        // set goes stale and a gate built on it churns forever (measured in-game:
        // stuck at 3-4 keys for a whole menu session). A release comes after ~100 ms
        // of click, or at the end of a drag; the ceiling keeps a long drag from
        // holding the IME off.
        if (!Hooks::Scaleform::ConsumeFocusGrabDeferBypass() && Hooks::Scaleform::ShouldDeferEnableForFocusGrab())
        {
            Hooks::Scaleform::DeferTextEntryEnableForFocusGrab();
            logger::info(
                "IME enable deferred: a pointer button or Enter is still physically down; moving the focus now would replay it into the host's ImGui field and close the field it just opened"
            );
            return Result::SUCCESS;
        }
        if (const auto result = TryFocusIme(); IImeModule::IsFailed(result))
        {
            ErrorNotifier::GetInstance().Error("Can't focus to IME thread. IME can't work!");
            return result;
        }
        // Focus-grab hazard, handled at the dispatch layer instead of by waiting
        // for the keyboard to go idle. Moving the Win32 focus to our IME window
        // makes the game window's WndProc call ImGui's ClearInputKeys() and
        // ClearInputMouse(), and the engine's next DirectInput poll re-delivers
        // whatever the user still holds as *fresh* presses: a replayed Enter
        // validates an InputText and a replayed mouse press counts as "clicked
        // outside the field". Either one closes the temporary numeric field a mod
        // menu opens from a Drag/Slider in the frame it appeared (the field only
        // flashes). Waiting for "no key held" cannot fix that — the game window
        // has lost the focus, so DirectInput stops reporting releases and the
        // held set never drains (observed in-game 2026-10-21: stuck at 3-4 keys,
        // the IME churned through defer/force pairs). The dispatch hook scrubs
        // those replays for a short window after this timestamp instead.
        Hooks::InputDispatchHook::NoteFocusMoved();
    }

    auto &state = State::GetInstance();
    if (forceUpdate || (state.Has(State::IME_DISABLED) && enable) || (state.NotHas(State::IME_DISABLED) && !enable))
    {

        // Drive the language-bar overlay from THIS single funnel: every
        // enable/disable path (text-entry count hook, WM_NCACTIVATE sync,
        // FixInconsistentTextEntryCount, mod toggle, ToolWindowMenu close) ends up
        // here. The requests used to live in ImeController::DoEnableIme, which the
        // SyncImeState paths bypass — a disable following an enable (the ESC-close
        // enable/disable churn) could then leave the overlay stuck visible with the
        // pausing ToolWindowMenu shown: language bar stuck on screen and the game
        // paused ("keys do not respond"). Writes happen on the IME thread, which is
        // the documented writer of these runtime fields.
        if (m_settings.appearance.autoToggleLanguageBar)
        {
            if (enable)
            {
                m_settings.runtimeData.requestShowOverlay = true;
                m_settings.runtimeData.requestHideOverlay = false;
            }
            else
            {
                m_settings.runtimeData.requestShowOverlay = false;
                m_settings.runtimeData.requestHideOverlay = true;
            }
        }

        const bool success = enable ? DoEnable() : DoDisable();

        if (m_settings.autoToggleKeyboard)
        {
            logger::debug("Toggle the keyboard state...");
            m_imeWnd->ToggleKeyboard(enable);
        }

        if (!success)
        {
            state.Set(State::IME_DISABLED);
            logger::error("Enable IME failed! last error {}", GetLastError());
        }

        return ToResult(success);
    }
    return Result::SUCCESS;
}

/// The enable arm of EnableIme: clear IME_DISABLED, focus the TSF document
/// and restore the input method the user was on (or pick the user's own IME
/// when nothing was remembered — see the branch comments).
auto ImeManager::DoEnable() -> bool
{
    auto &state   = State::GetInstance();
    bool  success = false;
    logger::info("IME enabled: focusing TSF and restoring the remembered mode");
    success = m_imeWnd->FocusTextService(true);
    if (!m_settings.switchEnglishLayoutOnDisable)
    {
        // The disable path never switched the profile away — it only closed the
        // user's input method. Open it back up; that needs no session write.
        //
        // Order matters: publish the remembered mode while IME_DISABLED still
        // stands. The conversion-mode sink stays guarded then
        // (UpdateConversionMode returns early), so the IME's own default —
        // which some Chinese IMEs republish as soon as the document regains
        // focus (0x9 for a 英全角 session) — cannot land in State first and
        // get mirrored. SetSessionImeEnabled(true) freezes m_restoreTargetMode
        // and arms the one-shot re-assert; clearing IME_DISABLED afterwards
        // lets that IME default through, where MaybeReassertRememberedMode
        // puts the remembered 0x8 back (in-game report, 2026-10-17: 英全角
        // sometimes flipped to 中全角 after reopening the console).
        (void)m_imeWnd->SetSessionImeEnabled(true);
        state.Clear(State::IME_DISABLED);
        RestoreInputMethodOnEnable();
        return success;
    }
    // Same ordering as the branch above: arm the restore while the conversion
    // sink is still guarded, so the default mode the profile activation below
    // republishes lands through MaybeReassertRememberedMode instead of into
    // State. Without this, a 英全角 session reopened with
    // switchEnglishLayoutOnDisable on still came back as 中全角 (review
    // follow-up, 2026-10-17).
    (void)m_imeWnd->SetSessionImeEnabled(true);
    state.Clear(State::IME_DISABLED);
    RestoreInputMethodOnEnable();
    return success;
}

/// Both enable arms end up here: put the user back on what they were typing
/// with, then let the configured default win over it.
///
/// The memory is kept by the TSF activation sink (InputMethodManager), not
/// sampled at disable time, so it survives every path — including the default
/// switch_english_layout_on_disable = false arm, which returns from DoDisable
/// before any profile switch and therefore had nothing to sample.
void ImeManager::RestoreInputMethodOnEnable()
{
    bool restored = false;
    // Covers keyboard layouts too: "I switched to 美式键盘 and closed the
    // console" must come back as 美式键盘, not as some IME picked by
    // enumeration order. That was the whole point of tracking the pick.
    if (m_imeWnd->HasRememberedInputMethod())
    {
        if (SUCCEEDED(m_imeWnd->RestoreRememberedInputMethod()))
        {
            restored = true;
        }
        else
        {
            // The remembered method is gone (uninstalled). The manager has
            // already forgotten it; fall through to the heuristic below.
            logger::warn("Failed to restore the input method the user last picked; falling back");
        }
    }
    if (restored)
    {
        // The configured default still wins over the remembered pick when the
        // re-apply policy is on — that is the user's explicit choice.
        ApplyConfiguredInputMethod();
        return;
    }

    if (m_imeWnd->GetActiveLangProfile().dwProfileType != TF_PROFILETYPE_INPUTPROCESSOR)
    {
        // Nothing remembered and no TIP active: either a fresh session (the
        // boot-time WM_NCACTIVATE churn disables the IME before the user ever
        // typed with a Chinese TIP, so the sink never captured one) or an
        // English-only session. Keeping the keyboard layout silently made the
        // first enable of a session type English only (no composition, no
        // candidate window), so fall back to the user's own IME.
        if (FAILED(m_imeWnd->ActivatePreferredImeProfile()))
        {
            logger::debug("No input method remembered and no non-English TIP available, keeping the current one");
        }
    }
    // The user's configured default input method wins over both the restored
    // pick and the heuristic above.
    ApplyConfiguredInputMethod();
}

void ImeManager::ApplyConfiguredInputMethod()
{
    if (m_imeWnd == nullptr || !m_imeWnd->HasConfiguredInputMethod())
    {
        return; // not configured: never touch the input method (the old behavior)
    }
    if (!m_imeWnd->ShouldApplyConfiguredInputMethod())
    {
        return; // game-start-only policy: keep whatever the language bar picked
    }
    if (m_imeWnd->IsConfiguredInputMethodActive())
    {
        return; // already selected: DoEnable is called on every forced sync
    }
    if (SUCCEEDED(m_imeWnd->ActivateConfiguredInputMethod()))
    {
        return;
    }

    // Unusable value (not installed / not enabled for this process). Match the
    // startup policy (ImeWnd::OnCreated): keep whatever input method the steps
    // above already arranged — the restored remembered profile, a kept TIP —
    // instead of overriding it with the first enumerated non-English TIP, which
    // once replaced a successfully restored IME with one the user never picked
    // (ActivatePreferredImeProfile is enumeration order, not a user choice).
    // The recovery still runs when no TIP is active at all: a failed restore
    // then left the bare English keyboard, and typing would produce English only.
    // The unavailable value itself is surfaced in-game by the manager (one
    // toast per configured value), so only the log speaks here.
    if (m_imeWnd->GetActiveLangProfile().dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR)
    {
        logger::warn("Configured default input method is unavailable; keeping the current input method");
        return;
    }
    logger::warn("Configured default input method is unavailable and no input processor is active, falling back to the user's preferred IME");
    (void)m_imeWnd->ActivatePreferredImeProfile();
}

/// The disable arm of EnableIme: abort the composition, clear TSF focus,
/// hand the Win32 focus back to the game window and switch the system TIP
/// to the English keyboard (WASD must reach the game raw).
auto ImeManager::DoDisable() -> bool
{
    auto &state   = State::GetInstance();
    bool  success = false;
    logger::info("IME disabled: setting IME_DISABLED, clearing TSF focus");
    // Explicitly abort any active composition/candidate UI BEFORE clearing
    // TSF focus. This is the same cleanup the status bar click performs
    // (ImeMenu::OnMouseEvent -> AbortIme): without it, EnableIme(false)
    // relied solely on the TSF composition-end callback chain, which does
    // not reliably fire when WeChat/Microsoft Pinyin own the composition,
    // leaving the candidate window up and IN_COMPOSING set ("still typing"
    // after ESC). SendNotifyMessage to our own IME window dispatches
    // synchronously, so m_textService->AbortIme() runs inline here.
    m_imeWnd->AbortIme();
    state.Set(State::IME_DISABLED);
    success = m_imeWnd->FocusTextService(false);
    // Return the Win32 focus to the game window — but only when the game
    // window IS the foreground window. A disable can land while the user is on
    // the desktop: the SKSEMF watchdog force-ends a stalled session and drops
    // its lease, the count hook / leak healer follow, and this same
    // EnableIme(false) still runs to completion. Focus() would then
    // AttachThreadInput + SetFocus the backgrounded game window anyway — the
    // one pair that bypasses the foreground lock SetForegroundWindow respects —
    // activating the game and pulling the keyboard off whatever the user is
    // doing. Nothing needs returning in that state: deactivation already
    // cleared the queue's focus, so the "hidden ImeWnd keeps the focus" hazard
    // below cannot exist, and when the user comes back the WM_NCACTIVATE(TRUE)
    // sync re-runs this disable path with the game foreground again.
    if (GetForegroundWindow() == m_gameHwnd)
    {
        // EnableIme(true) always focuses the ImeWnd via TryFocusIme(); the
        // disable path must be symmetric, otherwise the hidden 0x0 ImeWnd
        // keeps the keyboard focus and the game never receives WM_CHAR again
        // ("keyboard stuck").
        Focus(m_gameHwnd);
        // Same replay hazard in the returning direction: the game window's WndProc
        // clears the host's ImGui mouse state on WM_SETFOCUS-adjacent frames, and the
        // engine re-delivers the still-held buttons as new presses. Left alone, the
        // host keeps believing a button is down after the user released it, and the
        // NEXT click on a mod menu field reads as "clicked outside the field" — the
        // field then flashes once and only the click after it works (in-game
        // 2026-10-21: after an Enter commit, the first Ctrl+click always flashed).
        Hooks::InputDispatchHook::NoteFocusMoved();
    }

    // The system input method (e.g. WeChat/Microsoft Pinyin) follows the
    // Win32 focus back to the game window and intercepts WASD/keys there,
    // popping its candidate window or swallowing input, so handing the keys
    // back means making that TIP stop.
    //
    // Do it WITHOUT changing the session's language profile: the user's input
    // method stays selected and only moves to its English (closed) state. A
    // profile switch is not process-local the way TF_IPPMF_FORPROCESS makes the
    // TSF call look — the Imm32-level ActivateKeyboardLayout(KLF_SETFORPROCESS)
    // and the WM_INPUTLANGCHANGEREQUEST that follows it are the same route the
    // taskbar language bar uses, and Windows keeps no "restore when the process
    // dies": the game's last layout survived as the desktop input method,
    // showing ENG after the game closed.
    if (!m_settings.switchEnglishLayoutOnDisable && m_imeWnd->SetSessionImeEnabled(false))
    {
        return success;
    }
    // The English-profile route: what the user opted into with
    // switch_english_layout_on_disable, and the fallback when there is no
    // global-compartment channel (Imm32 backend, or TSF init failed). Uses the
    // real English keyboard profile from the TSF enumeration (with actual
    // CLSID/GUID), not the stub DEFAULT_LANG_PROFILE which may fail to activate.
    //
    // Nothing is remembered here on purpose: InputMethodManager's activation
    // sink records every pick the user makes (TIP or keyboard layout) and never
    // records this function's own English switch. Sampling the active profile at
    // this point would only ever read the English keyboard the previous disable
    // left behind, and the default policy returns long before this line anyway.
    if (FAILED(m_imeWnd->ActivateEnglishProfile()))
    {
        logger::warn("Failed to switch back to the English keyboard after disabling IME");
    }
    // ActivateKeyboardLayout(KLF_SETFORPROCESS) inside ActivateEnglishProfile
    // only affects the IME thread; ask the game window to switch its own
    // thread's layout (its keyboard state is what the game window uses).
    ForceEnglishKeyboardOnGameThread();
    return success;
}

auto ImeManager::ForceFocusIme() -> Result
{
    logger::debug("ImeManager::{}", __func__);
    m_imeWnd->Focus();
    return Result::SUCCESS;
}

auto ImeManager::SyncImeState() -> Result
{
    logger::debug("ImeManager::{}", __func__);
    m_isForceUpdate = true;
    return EnableIme(IsShouldEnableIme());
}

auto ImeManager::TryFocusIme() -> Result
{
    logger::debug("ImeManager::{}", __func__);

    // FIX: promote the game's TOP-LEVEL window to foreground first.
    // SetCooperativeLevel(NONEXCLUSIVE|BACKGROUND) fails silently
    // (GetLastError() == 0) unless the target window belongs to the
    // foreground process. SetForegroundWindow promotes it, so the
    // AttachThreadInput / SetFocus in Focus() actually take effect.
    // (Focus() itself is static and only receives the hidden WS_CHILD ImeWnd
    // handle, so the foreground promotion must happen here.)
    // Note: SetForegroundWindow may legitimately return FALSE (e.g. when
    // another process owns the foreground lock) - that is not fatal by
    // itself, so we proceed but log it for diagnosability.
    if (FALSE == SetForegroundWindow(m_gameHwnd))
    {
        logger::debug("SetForegroundWindow(game {:p}) returned FALSE; continuing anyway", static_cast<void *>(m_gameHwnd));
    }

    m_imeWnd->NoteFocusExpected();
    return ToResult(Focus(m_imeWnd->GetHWND()));
}

auto ImeManager::IsShouldEnableIme() const -> bool
{
    // A focused UIPlatform browser (CEF) is a text-input target exactly like a
    // Scaleform text entry: NirnLabBridge watches the host's public
    // SetBrowserFocused slot and the bridge's HasFocus() reflects it.
    // A focused Prisma view (PMCM, Outfit Wheeler, ...) likewise: SimpleIME
    // has TAKEN OVER text entry for it (the takeover triggers on the focus
    // transition, because PMCM never leases the text-entry counter), and
    // every WM_NCACTIVATE-style sync must not kill that session just because
    // the counter is closed.
    if (m_settings.input.prismaAvoidance && Hooks::PrismaBridge::OwnsInput() && !Hooks::PrismaBridge::ShouldRoute())
    {
        // Handshake-only Prisma session (V1 API unavailable): Prisma's own
        // native IME pipeline owns the keyboard, so nothing here may re-enable
        // over it — not even keepImeOpen.
        return false;
    }
    // A host attached through the InputHost contract makes the same statement a
    // Scaleform text entry does: its frame tick says "a text field has focus".
    // It needs no AllowTextInput call of its own, and the answer decays on its own
    // (500 ms without a tick, or the module unloading), so a dead host cannot keep
    // the IME on.
    if (Hooks::HostRegistry::AnyFocusedHost())
    {
        return true;
    }
    return m_settings.input.keepImeOpen || ControlMap::GetSingleton()->HasTextEntry() ||
           (m_settings.input.uiPlatformSupport && Hooks::UIPlatformBridge::HasFocus()) ||
           (m_settings.input.prismaAvoidance && Hooks::PrismaBridge::ShouldRoute());
}

} // namespace Ime
