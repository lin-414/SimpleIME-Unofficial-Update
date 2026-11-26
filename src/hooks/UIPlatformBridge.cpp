//
// NirnLabUIPlatform (CEF) text-input bridge.
//
// UIPlatform-based mod UIs render through CEF and live entirely outside
// Skyrim's menu stack, so Scaleform char-event injection never reaches their
// DOM text fields. NirnLabBridge negotiates IUIPlatformAPI over SKSE
// messaging, tracks browsers via AddOrGetBrowser and reports SetBrowserFocused
// events into this unit; the focused browser is captured here and committed
// IME text is delivered into its DOM field via ExecuteJavaScript +
// document.execCommand, which emits the native `input` events the web UI
// listens for.
//
#include "hooks/UIPlatformBridge.h"

#include "ime/CandidateLabels.h"

#include "hooks/SessionStatus.h"

#include "ImeApp.h"
#include "ImeWnd.hpp"
#include "core/State.h"
#include "hooks/BridgeGate.h"
#include "hooks/NirnLabApi.h"
#include "hooks/NirnLabBridge.h"
#include "hooks/ScopeFlag.h"
#include "hooks/UIPlatformBridgeLogic.h"
#include "hooks/UIPlatformBridgeScript.h"
#include "ime/ImeController.h"
#include "log.h"
#include "NirnLabUIPlatform/API.h"

#include <Windows.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <string>

namespace Hooks::UIPlatformBridge
{
namespace
{


// ---- state ------------------------------------------------------------
// The UIPlatform API calls happen inside the hooks (game thread) and inside
// Tick, which has TWO callers: ImeMenu::PostDisplay (game thread) and
// ImeApp::PresentHook (render thread, the fallback frame driver). Tick is
// written for a single execution at a time — the single-flight guard at its
// top makes the second caller skip while one Tick body runs, so the two
// frame drivers never interleave capture/flush/overlay work. The JS listener
// callback arrives on the host's CEF thread and only touches atomics; the
// IME thread only appends to the mutex-guarded pending queue.
std::atomic<bool>       s_captureReady{false};
std::atomic<bool>       s_enabled{false};    ///< config gate, latched at Install
std::atomic<std::uint64_t> s_sequence{0};    ///< session id; validated in every listener payload
std::atomic<std::uint64_t> s_lastCaptureAttemptMs{0};
std::atomic<bool>       s_listenerAlive{true};
std::atomic<std::uint32_t> s_silentCaptureAttempts{0};
std::atomic<bool>       s_warnedNoField{false};
std::atomic<bool>       s_tickInFlight{false};   ///< single-flight guard: one Tick body at a time

::NL::CEF::IBrowser *   s_callbackBrowser = nullptr; ///< Tick body only (single-flight guard in Tick)
std::mutex              s_pendingMutex;
std::deque<char16_t>    s_pending;               ///< UTF-16 units awaiting the DOM
// Tick-thread only (single-flight guard in Tick): when the session's final
// (empty) push last ran. The commit
// keystroke's own char is forwarded right after the composition cleared (the
// WM_CHAR gate is open again by then) and lands as a separate one-space chunk
// within milliseconds — dropped inside this window, kept for later deliberate
// spaces. The DOM leak-strip pass in the empty push handles the space when the
// host's own leak path delivered it first.
std::uint64_t           s_lastCompositionEndMs = 0;
constexpr std::uint64_t TRAIL_SPACE_DROP_MS = 300;
// Set when a UIPlatform browser gains focus: one capture probe right away, so the
// DOM leak baseline exists before the user's first keystroke (the first
// composition otherwise races the capture round-trip and its first leaked
// character escapes the strip).
std::atomic<bool>       s_initialCapturePending{false};
// Written by FlushPending (game thread) and acknowledged/failed from the CEF
// listener thread — every access is guarded by s_pendingMutex. A commit with
// no "inserted" acknowledgment inside COMMIT_ACK_TIMEOUT_MS is dropped and
// the field re-captured (the SessionGate-style deadline from Skyrim-Text-
// Bridge: a lost callback must never wedge the queue).
std::u16string          s_inFlight;              ///< commit sent, unacknowledged
std::uint64_t           s_inFlightMs = 0;        ///< 0 = nothing in flight
constexpr std::size_t   MAX_PENDING_UNITS  = 8192;
constexpr std::size_t   MAX_COMMIT_UNITS   = 1024;
constexpr std::uint64_t CAPTURE_RETRY_MS   = 250;
constexpr std::uint64_t COMMIT_ACK_TIMEOUT_MS = 2000;
constexpr std::uint32_t LISTENER_SILENCE_LIMIT = 4; ///< capture attempts before re-registering

// Composition/candidate overlay state. Tick has two callers (game-thread
// PostDisplay, render-thread present hook) kept single-flight by the guard in
// Tick, and the overlay bookkeeping additionally gets its own mutex so a
// transition-frame overlap can never race the push cache.
// s_lastUiScript doubles as the change detector: the freshly built script for
// the current composition/candidate state is compared against it, and the DOM
// is only touched when they differ. s_lastUiActive says the panel is showing
// content, so Tick keeps pushing after the composition ends — until the empty
// script lands once and hides it.
std::mutex        s_uiMutex;
std::string       s_lastUiScript;
std::atomic<bool> s_lastUiActive{false};
constexpr char    UI_CLEAR_SCRIPT[] = "if(window.__simpleIME)window.__simpleIME.ui(\"\",[],-1);";

// M3 theme mirror for the DOM panel. The ImGui/M3 styles live on the render
// thread only; ImeWnd::Draw consumes the request and stores the CSS here, and
// Tick pushes it once per session (and whenever the theme/scale changes).
std::atomic<bool> s_themeRefreshPending{false};
std::string       s_themeCss;
std::string       s_themeCssPushed;

// The text never becomes code: JsString() (UIPlatformBridgeLogic.h) emits every
// UTF-16 unit as a \uXXXX escape, so the payload is a plain JS string literal
// regardless of its content.

// The focused browser (NirnLabBridge owns its lifetime: a focused browser is
// pinned with a host reference, so the pointer stays valid for as long as it
// is stored here — see NirnLabBridge.cpp). Focus changes are reported by the
// UIPlatform backend; there is no second focus source.
std::atomic<::NL::CEF::IBrowser *> s_focusedBrowser{nullptr};

// The session target: the browser that currently holds focus.
struct Target
{
    ::NL::CEF::IBrowser *browser = nullptr;

    [[nodiscard]] bool Valid() const { return browser != nullptr; }
};

Target ResolveTarget()
{
    return Target{.browser = s_focusedBrowser.load(std::memory_order_acquire)};
}

// Run one script on the target. UIPlatform ExecuteJavaScript is
// fire-and-forget (the host caches scripts until the page has loaded and
// replays them), so a stalled delivery is covered by the session deadline
// backstop in Tick instead of a return value here.
bool ExecuteJs(const Target &target, const char *script)
{
    if (target.browser == nullptr)
    {
        return false;
    }
    target.browser->ExecuteJavaScript(script);
    return true;
}

// Backstop: is the target still alive and focused? Reads the host's focus
// flag (a plain bool under the host's own mutex).
bool TargetAlive(const Target &target)
{
    return target.browser != nullptr && target.browser->IsBrowserFocused();
}



// ---- focus tracking ---------------------------------------------------

// Defined in the CEF-thread listener section below; the page→host callback
// (SimpleIME.result args) and the candidate-pick channel converge here.
void OnListenerPayload(const char *payload);

// Re-evaluate the IME decision on the IME thread: IsShouldEnableIme() now
// includes UIPlatform focus, so a sync enables the IME when a browser gains
// focus and disables it when it loses it (unless a Scaleform text entry or
// keepImeOpen keeps it on).
void RequestImeSync()
{
    Ime::ImeController::GetInstance()->SyncImeStateIfReady();
}

/// Arm the capture probe and the theme re-push for a target about to
/// (re)start a session. Deliberately does NOT touch the DOM panel caches —
/// BeginSession adds that on top; RequestCapture must not churn a live panel.
void ArmCapture()
{
    s_captureReady          = false;
    s_initialCapturePending = true;
    s_themeRefreshPending   = true;
}

/// Reset the per-session pieces a new focus target starts from: the capture
/// probe is re-armed, the DOM panel anchor dropped and the theme mirror is
/// pushed again once the snapshot is in (the new session may live in a fresh
/// document).
void BeginSession()
{
    ArmCapture();
    std::lock_guard lock(s_uiMutex);
    s_themeCssPushed.clear();
}

/// Drop everything a live session owns: queued text, the unacknowledged
/// commit, the DOM overlay cache. Called when a target goes away.
void ClearSessionState()
{
    s_captureReady = false;
    {
        std::lock_guard lock(s_pendingMutex);
        s_inFlight.clear();
        s_inFlightMs = 0;
        s_pending.clear();
    }
    {
        std::lock_guard lock(s_uiMutex);
        s_lastUiScript.clear();
    }
    s_lastUiActive = false;
}

/// Focus-gained transition: enable gate, same-target early-exit, session
/// begin, IME sync.
void HandleFocusGained(::NL::CEF::IBrowser *browser)
{
    SessionStatus::Acquire(SessionStatusLogic::Owner::UiPlatform);
    // NirnLabBridge's hooks are never removed, so after Uninstall (app
    // teardown) they keep firing: a late focus event must not resurrect
    // session state or spam IME-sync tasks into a shutting-down controller.
    if (!s_enabled.load() || browser == nullptr)
    {
        return;
    }
    // SetBrowserFocused repeated for the already-focused browser (a UI
    // re-asserting focus): the session state for it is live and re-arming it
    // (capture probe, theme push, IME sync) would only churn.
    if (s_focusedBrowser.load() == browser)
    {
        return;
    }
    s_focusedBrowser = browser;
    BeginSession();
    logger::info("UIPlatform browser {:x} gained focus, IME sync requested",
                 reinterpret_cast<std::uintptr_t>(browser));
    RequestImeSync();
}

/// Focus-lost transition: owner CAS, session state teardown, DOM panel clear,
/// IME sync. A stale or duplicate report for a session that already ended
/// leaves everything untouched.
void HandleFocusLost(::NL::CEF::IBrowser *browser)
{
    if (browser == nullptr)
    {
        return;
    }
    NL::CEF::IBrowser *expected = browser;
    if (!s_focusedBrowser.compare_exchange_strong(expected, nullptr))
    {
        return;
    }
    ClearSessionState();
    // Best effort: the pin (NirnLabBridge) keeps the browser pointer valid
    // through this call. Either way the DOM panel must not survive the session
    // into a later focus of the same browser.
    ExecuteJs(Target{.browser = browser}, UI_CLEAR_SCRIPT);
    logger::info("UIPlatform browser {:x} lost focus, IME sync requested",
                 reinterpret_cast<std::uintptr_t>(browser));
    SessionStatus::Release(SessionStatusLogic::Owner::UiPlatform, SessionStatusLogic::EndReason::FocusLost);
    RequestImeSync();
}

// The UIPlatform focus entry points (OnBrowserFocused / OnBrowserFocusGone /
// OnBackendListenerPayload) are public namespace functions defined right after
// this anonymous namespace — NirnLabBridge calls them across translation-unit
// boundaries, and the anonymous-namespace helpers they use (BeginSession,
// ClearSessionState, ExecuteJs, OnListenerPayload) stay file-local.

// ---- CEF-thread listener ---------------------------------------------

void OnListenerPayload(const char *payload)
{
    using UIPlatformBridgeLogic::ListenerOutcome;
    const auto seq = s_sequence.load();
    // Candidate picks (<id>:pick:<n> from the DOM overlay) must be matched
    // before the generic status parse, which would classify them as Failed
    // and churn a pointless re-capture.
    std::uint32_t pickIndex = 0;
    if (UIPlatformBridgeLogic::TryParsePickPayload(seq, payload, pickIndex))
    {
        std::lock_guard lock(s_pendingMutex);
        s_silentCaptureAttempts = 0;
        s_listenerAlive         = true;
        // CommitCandidate marshals to the IME thread via AddTask (task queue
        // + PostMessage), so calling it from this CEF callback thread is safe;
        // AddTask touches none of this section's locks.
        if (const auto result = Ime::ImeController::GetInstance()->CommitCandidate(pickIndex);
            !Ime::IImeModule::IsSuccess(result))
        {
            logger::error("UIPlatform candidate pick {} was not dispatched", pickIndex);
        }
        return;
    }
    int pageDelta = 0;
    if (UIPlatformBridgeLogic::TryParsePagePayload(seq, payload, pageDelta))
    {
        std::lock_guard lock(s_pendingMutex);
        s_silentCaptureAttempts = 0;
        s_listenerAlive         = true;
        // Same marshalling rule as the candidate pick: the controller queues the
        // request onto the IME thread.
        Ime::ImeController::GetInstance()->ChangeCandidatePage(pageDelta);
        logger::debug("UIPlatform page control: committed a page change of {}", pageDelta);
        return;
    }
    ListenerOutcome outcome = ListenerOutcome::Ignore;
    {
        // ParseListenerPayload is pure and lock-free; the lock only covers the
        // inFlight bookkeeping, which the CEF thread and the game thread both
        // touch.
        std::lock_guard lock(s_pendingMutex);
        outcome = UIPlatformBridgeLogic::ParseListenerPayload(seq, payload);
        if (outcome == ListenerOutcome::Ignore)
        {
            return; // stale session (listener outlives captures)
        }
        // Any answer proves the listener is alive; payloads are status words
        // only — typed text never crosses this boundary, so nothing is logged
        // or stored here.
        s_silentCaptureAttempts = 0;
        s_listenerAlive         = true;
        switch (outcome)
        {
            case ListenerOutcome::Ready:
                s_captureReady = true;
                {
                    // A fresh capture gave the DOM panel its anchor: any ui()
                    // pushed before this was a no-op (no state in JS). Clear
                    // the cache so the very next Tick pushes the current
                    // composition state for real. s_uiMutex nests inside
                    // s_pendingMutex here; no path takes them the other way.
                    std::lock_guard lock(s_uiMutex);
                    s_lastUiScript.clear();
                }
                logger::debug("UIPlatform capture session {} ready", seq);
                break;
            case ListenerOutcome::Inserted:
                s_inFlight.clear();
                s_inFlightMs = 0;
                break;
            case ListenerOutcome::NoField:
                s_captureReady = false;
                break;
            case ListenerOutcome::Failed:
            default:
                // stale-field / insert-rejected / capture-error / insert-error:
                // the in-flight chunk was not delivered — put it back at the
                // front of the queue and re-capture on the next Tick.
                s_captureReady = false;
                if (!s_inFlight.empty())
                {
                    s_pending.insert(s_pending.begin(), s_inFlight.begin(), s_inFlight.end());
                    s_inFlight.clear();
                    s_inFlightMs = 0;
                }
                break;
        }
    }
    if (outcome == ListenerOutcome::NoField)
    {
        if (!s_warnedNoField.exchange(true))
        {
            logger::info("UIPlatform browser has no focused text field; committed text is dropped until one is focused");
        }
    }
    else if (outcome == ListenerOutcome::Failed)
    {
        logger::debug("UIPlatform capture session {} reported a failure; re-capturing", seq);
    }
}

// ---- game-thread Tick helpers ----------------------------------------

// The page→host channel is one process-wide JS binding (SimpleIME.result)
// per browser. Registration is idempotent on the host, and the
// silence-detector in TryCapture re-registers whenever payloads stop arriving
// (a binding can die with a destroyed browser or a page navigation that
// cleared the callbacks).

bool EnsureBrowserListenerRegistered(NL::CEF::IBrowser *browser)
{
    if (s_callbackBrowser == browser && s_listenerAlive.load())
    {
        return true;
    }
    ::NL::JS::JSFuncInfo info{};
    info.objectName                      = NirnLabBridge::FUNCTION_OBJECT_NAME;
    info.funcName                        = NirnLabBridge::FUNCTION_RESULT_NAME;
    info.callbackData.callback           = [](const char **args, const int argCount) {
        if (args == nullptr || argCount < 1 || args[0] == nullptr)
        {
            return;
        }
        // NirnLab serializes each JS argument as a JSON value; our payload is
        // the string literal inside it.
        std::string decoded;
        if (!UIPlatformBridgeLogic::TryDecodeJsonStringArg(args[0], decoded))
        {
            return;
        }
        OnListenerPayload(decoded.c_str());
    };
    info.callbackData.executeInGameThread = false; // the page→host callback thread
    info.callbackData.isEventFunction     = false;
    browser->AddFunctionCallback(info);
    s_callbackBrowser = browser;
    return true;
}


void TryCapture(const Target &target, const std::uint64_t now)
{
    const auto last = s_lastCaptureAttemptMs.load();
    if (now - last < CAPTURE_RETRY_MS)
    {
        return;
    }
    s_lastCaptureAttemptMs = now;
    if (!EnsureBrowserListenerRegistered(target.browser))
    {
        return;
    }
    const auto id = ++s_sequence;
    std::string script(BridgeScript);
    script += ";window.__simpleIME.capture(" + std::to_string(id) + ");";
    if (ExecuteJs(target, script.c_str()))
    {
        logger::debug("UIPlatform capture requested (session {})", id);
        // If no status ever arrives, the listener binding is dead: re-register.
        if (++s_silentCaptureAttempts >= LISTENER_SILENCE_LIMIT)
        {
            s_silentCaptureAttempts = 0;
            s_listenerAlive         = false;
        }
    }
    else
    {
        logger::warn("UIPlatform ExecuteJavaScript(capture) failed for browser {:x}",
                      reinterpret_cast<std::uintptr_t>(target.browser));
    }
}

void FlushPending(const Target &target, const std::uint64_t now)
{
    {
        std::lock_guard lock(s_pendingMutex);
        if (!s_inFlight.empty())
        {
            return; // previous commit still unacknowledged
        }
    }
    std::u16string chunk;
    {
        std::lock_guard lock(s_pendingMutex);
        while (!s_pending.empty() && chunk.size() < MAX_COMMIT_UNITS)
        {
            chunk.push_back(s_pending.front());
            s_pending.pop_front();
        }
        // Never split a surrogate pair across two commits: a long paste cut at
        // the chunk limit between the two halves of a character would enter the
        // DOM as a lone surrogate (U+FFFD) with the other half starting the
        // next chunk. Only step back when the boundary really cuts a pair.
        if (chunk.size() == MAX_COMMIT_UNITS && !s_pending.empty() &&
            (chunk.back() & 0xFC00) == 0xD800 && (s_pending.front() & 0xFC00) == 0xDC00)
        {
            s_pending.push_front(chunk.back());
            chunk.pop_back();
        }
    }
    if (chunk.empty())
    {
        return;
    }
    // The commit keystroke's own char is forwarded right after the composition
    // cleared (the WM_CHAR gate is open again by then): a one-space chunk
    // arriving just after a session's final push is the commit trail, not text.
    if (chunk == u" " && now - s_lastCompositionEndMs <= TRAIL_SPACE_DROP_MS)
    {
        logger::debug("Dropped the commit-trail space after a UIPlatform composition");
        return;
    }
    const std::string script = "if(window.__simpleIME)window.__simpleIME.commit(" + std::to_string(s_sequence.load()) +
                               "," + UIPlatformBridgeLogic::JsString(chunk) + ");";
    {
        // Arm in-flight BEFORE the send: the CEF ack (OnListenerPayload) can
        // land between ExecuteJavaScript returning and a later lock being
        // taken. A commit armed only after the send looked unacknowledged, so
        // the 2 s ack timeout re-sent it — a duplicate delivery.
        std::lock_guard lock(s_pendingMutex);
        s_inFlight   = chunk;
        s_inFlightMs = now;
    }
    if (!ExecuteJs(target, script.c_str()))
    {
        logger::warn("UIPlatform ExecuteJavaScript(commit) failed for browser {:x}",
                     reinterpret_cast<std::uintptr_t>(target.browser));
        std::lock_guard lock(s_pendingMutex);
        s_captureReady = false; // re-capture; the chunk goes back on failure report
        // The script never ran, so no ack will come for it: un-arm the chunk
        // queued above and put it back at the head.
        s_inFlight.clear();
        s_inFlightMs = 0;
        s_pending.insert(s_pending.begin(), chunk.begin(), chunk.end());
        return;
    }
}

// ---- game-thread overlay push -----------------------------------------

std::string JsStringOf(const std::wstring &text)
{
    static_assert(sizeof(wchar_t) == sizeof(char16_t));
    const auto *const data = reinterpret_cast<const char16_t *>(text.data());
    return UIPlatformBridgeLogic::JsString({data, data + text.size()});
}

std::string JsStringOf(const std::string &utf8)
{
    if (utf8.empty())
    {
        return UIPlatformBridgeLogic::JsString({});
    }
    const int wideLength = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (wideLength <= 0)
    {
        return UIPlatformBridgeLogic::JsString({});
    }
    std::wstring wide(static_cast<std::size_t>(wideLength), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), wideLength);
    return JsStringOf(wide);
}

/// Build the `__simpleIME.ui(...)` script for one composition/candidate
/// snapshot. The script doubles as the change-detector key: identical state
/// produces an identical script, and pushing the empty-state script is what
/// hides the DOM panel when the composition ends.
std::string BuildUiScript(const Ime::CompositionInfo &composition, const Ime::CandidateUi &candidates, const bool vertical)
{
    std::string script = "if(window.__simpleIME&&window.__simpleIME.ui)window.__simpleIME.ui(";
    script += JsStringOf(composition.documentText);
    // Items carry the split halves instead of the baked "{n}. {word}" label: the
    // split now exists once, in Ime::CandidateLabels, and the page-side half no
    // longer needs a regular expression that could drift from it.
    script += ",[";
    const auto &list = candidates.CandidateList();
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        if (i != 0)
        {
            script += ',';
        }
        const auto parts = Ime::CandidateLabels::SplitNumber(list[i]);
        script += "{\"n\":";
        script += JsStringOf(std::string(parts.number));
        script += ",\"w\":";
        script += JsStringOf(std::string(parts.word));
        script += "}";
    }
    script += "],";
    script += std::to_string(candidates.Selection());
    script += ',';
    script += vertical ? "true" : "false";
    script += ',';
    // Page geometry: the DOM panel never had a page control (a UIPlatform session
    // could not turn pages at all), and the ImGui window already shows one from the
    // same CandidateUi fields.
    if (candidates.PageCount() > 1)
    {
        script += "{\"i\":";
        script += std::to_string(candidates.CurrentPage());
        script += ",\"c\":";
        script += std::to_string(candidates.PageCount());
        script += "}";
    }
    else
    {
        script += "null";
    }
    script += ");";
    return script;
}

/// Percent-encode a UTF-8 path into a file:// URL (CEF loads local font files
/// through it for the panel's @font-face; spaces/CJK become %XX sequences).
std::string FileUrlFromUtf8Path(const std::string &utf8Path)
{
    constexpr char hex[] = "0123456789ABCDEF";
    std::string url = "file:///";
    for (const unsigned char c : utf8Path)
    {
        const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                                c == '-' || c == '_' || c == '.' || c == '~' || c == '/' || c == ':';
        if (unreserved)
        {
            url += static_cast<char>(c);
        }
        else
        {
            url += '%';
            url += hex[c >> 4];
            url += hex[c & 15];
        }
    }
    return url;
}

/// Font stack for the panel: the configured primary font (via @font-face,
/// matching the ImGui atlas) with the Microsoft YaHei default as fallback —
/// the same family the ImGui candidate window renders with out of the box.
std::string FontFamilyChain(const std::string &primaryFontPath)
{
    std::string chain;
    if (!primaryFontPath.empty())
    {
        chain += "'SimpleIME Primary',";
    }
    chain += "'Microsoft YaHei','Segoe UI',sans-serif";
    return chain;
}

void PushCandidateOverlay(const Target &target)
{
    // ImeWnd::GetTextService null-guards its own teardown latch; the snapshot
    // locks the service mutex, so running next to the render thread's frame
    // copy is safe. Never touches UpdateIfDirty/GetCompositionInfo — those are
    // the render thread's unlocked, sole-owner copies.
    auto *service = Ime::ImeApp::GetInstance().GetImeWnd().GetTextService();
    if (service == nullptr)
    {
        return;
    }
    Ime::CompositionInfo composition;
    Ime::CandidateUi     candidates;
    service->SnapshotCompositionAndCandidates(composition, candidates);
    const bool panelWanted = !composition.documentText.empty() || !candidates.empty();
    // Follow the mod's horizontal/vertical candidate setting (read like the
    // other appearance fields the UI thread owns — benign torn-free bool).
    const bool vertical = Ime::ImeApp::GetInstance().GetSettings().appearance.verticalCandidateList;
    const std::string script = BuildUiScript(composition, candidates, vertical);
    std::lock_guard   lock(s_uiMutex);
    if (script == s_lastUiScript)
    {
        return;
    }
    if (ExecuteJs(target, script.c_str()))
    {
        s_lastUiScript = script;
        s_lastUiActive = panelWanted;
        if (!panelWanted)
        {
            // The strip pass inside this push ran last for the session; the
            // commit keystroke's own space (forwarded as a separate chunk) is
            // suppressed from here on.
            s_lastCompositionEndMs = GetTickCount64();
        }
    }
    // On an ExecuteJavaScript failure the cache stays stale, so the push is
    // retried on the next Tick until it lands or the state changes.
}
} // namespace

// ---- UIPlatform backend entry points (see NirnLabBridge.cpp) ----------
// Public: the UIPlatform focus events drive the session machinery. Only the
// session state (atomics above) is shared; everything they touch lives in the
// anonymous namespace.

void OnBrowserFocused(NL::CEF::IBrowser *browser)
{
    HandleFocusGained(browser);
}

void OnBrowserFocusGone(NL::CEF::IBrowser *browser)
{
    HandleFocusLost(browser);
}

void OnBackendListenerPayload(const char *payload)
{
    // The UIPlatform JS binding outlives our teardown: a result callback that
    // lands after Uninstall must not touch session state.
    if (!s_enabled.load(std::memory_order_acquire))
    {
        return;
    }
    OnListenerPayload(payload);
}

void Install()
{
    s_enabled = Ime::ImeApp::GetInstance().GetSettings().input.uiPlatformSupport;
    if (!BridgeGate::ConfigOpen(s_enabled.load(), "UIPlatform input support"))
    {
        return;
    }
    // Nothing is hooked here: NirnLabBridge negotiates the host interface and
    // owns the focus observer, so this unit only has to latch the config gate
    // and arm the session machinery. Prisma avoidance is unaffected (its
    // bridge is independent and read-only towards this one).
    logger::debug("UIPlatform input bridge enabled; focus events arrive from the NirnLabUIPlatform backend ({})",
                  static_cast<int>(NirnLabBridge::State()));
}

void Uninstall()
{
    // A live focus target must go through the full focus-lost spine (session
    // clear, DOM panel clear, IME sync, NirnLab unpin) instead of being
    // nulled directly: that leaked the browser pin and left the injected DOM
    // panel and the SimpleIME.result binding active after teardown.
    if (const auto browser = s_focusedBrowser.load(); browser != nullptr)
    {
        OnBrowserFocusGone(browser);
    }
    s_enabled         = false;
    s_focusedBrowser  = nullptr;
    s_captureReady    = false;
    s_callbackBrowser = nullptr;
    ClearSessionState();
    {
        std::lock_guard lock(s_uiMutex);
        s_themeCssPushed.clear();
    }
}

bool HasFocus()
{
    return s_focusedBrowser.load() != nullptr;
}

bool ShouldRoute()
{
    return s_enabled.load() && HasFocus();
}

void RequestCapture()
{
    ArmCapture();
}

void RequestUiThemeRefresh()
{
    s_themeRefreshPending = true;
}

bool ConsumeUiThemeRefreshRequested()
{
    return s_themeRefreshPending.exchange(false);
}

void ConsumeUiThemeRefresh(const UiThemePalette &palette)
{
    const auto rgba = [](const std::array<float, 4> &c) {
        return std::format("rgba({},{},{},{:.3f})", static_cast<int>(c[0] * 255.0F + 0.5F), static_cast<int>(c[1] * 255.0F + 0.5F),
                           static_cast<int>(c[2] * 255.0F + 0.5F), c[3]);
    };
    // Mirrors the ImGui candidate window's styling (see ImeWindow.cpp's
    // DrawCandidates / DrawVerticalCandidates, matched against the Win11-style
    // row): window background + rounding, LabelLarge 14px text on a 20px line,
    // caret in the primary color, 1px outlineVariant divider, a single row of
    // border-less candidates (dim digit with a small gap before the word;
    // hovered = surfaceContainerHigh, selected = primary pill with onPrimary
    // text), or the vertical menu-item list (44px rows, same primary pill
    // selection) following the mod's vertical setting. The primary font is
    // loaded via file URL so the panel matches the configured ImGui font; if
    // the browser refuses local fonts the family chain falls back to Microsoft
    // YaHei. --simpleime-scale carries the M3 dp→px factor (DPI × user zoom) so the
    // panel rescales with the game UI.
    std::string css;
    css += ":root{--simpleime-scale:" + std::format("{:.4f}", palette.scale) + ";";
    css += "--simpleime-bg:" + rgba(palette.windowBg) + ";";
    css += "--simpleime-text:" + rgba(palette.text) + ";";
    css += "--simpleime-caret:" + rgba(palette.caret) + ";";
    css += "--simpleime-divider:" + rgba(palette.divider) + ";";
    css += "--simpleime-number:" + rgba(palette.numberText) + ";";
    css += "--simpleime-chip-hover:" + rgba(palette.chipHoverBg) + ";";
    css += "--simpleime-chip-sel-bg:" + rgba(palette.chipSelectedBg) + ";";
    css += "--simpleime-chip-sel-text:" + rgba(palette.chipSelectedText) + ";";
    css += "--simpleime-row-sel-bg:" + rgba(palette.rowSelectedBg) + ";";
    css += "--simpleime-row-sel-text:" + rgba(palette.rowSelectedText) + ";}";
    if (!palette.primaryFontPath.empty())
    {
        css += "@font-face{font-family:'SimpleIME Primary';src:url(\"" + FileUrlFromUtf8Path(palette.primaryFontPath) + "\")}";
    }
    css += ".simpleime-panel{position:fixed;z-index:2147483647;box-sizing:border-box;width:max-content;"
           "background:var(--simpleime-bg);color:var(--simpleime-text);user-select:none;pointer-events:auto;"
           "font-family:" + FontFamilyChain(palette.primaryFontPath) + ";font-size:calc(14px*var(--simpleime-scale));"
           "border-radius:calc(" + std::format("{:.1f}", palette.windowRounding) + "px*var(--simpleime-scale));overflow:hidden;}";
    css += ".simpleime-comp{padding:calc(4px*var(--simpleime-scale)) calc(12px*var(--simpleime-scale));"
           "line-height:calc(20px*var(--simpleime-scale));white-space:pre-wrap;}";
    css += ".simpleime-caret{display:inline-block;vertical-align:text-bottom;width:1px;"
           "height:calc(16px*var(--simpleime-scale));background:var(--simpleime-caret);margin-left:1px;"
           "animation:simpleime-blink 1.2s step-end infinite;}";
    css += "@keyframes simpleime-blink{0%,66%{opacity:1}67%,100%{opacity:0}}";
    css += ".simpleime-divider{height:1px;background:var(--simpleime-divider);margin:0 calc(12px*var(--simpleime-scale));}";
    css += ".simpleime-chips{display:flex;flex-wrap:nowrap;gap:calc(10px*var(--simpleime-scale));"
           "padding:calc(8px*var(--simpleime-scale)) calc(12px*var(--simpleime-scale));}";
    // Candidate row: 28px (20px line + 2×4dp padding) border-less items, dim
    // digit with a small gap before the word; hovered = surfaceContainerHigh,
    // selected = primary pill. Same geometry as the ImGui window's
    // InvisibleButton items.
    css += ".simpleime-chip{box-sizing:border-box;display:inline-flex;align-items:center;"
           "height:calc(28px*var(--simpleime-scale));padding:0 calc(8px*var(--simpleime-scale));"
           "border-radius:calc(8px*var(--simpleime-scale));"
           "color:var(--simpleime-text);cursor:pointer;white-space:nowrap;background:transparent;}";
    css += ".simpleime-chip .simpleime-num{color:var(--simpleime-number);margin-right:calc(6px*var(--simpleime-scale));}";
    css += ".simpleime-chip:hover{background:var(--simpleime-chip-hover);}";
    css += ".simpleime-chip.simpleime-sel{background:var(--simpleime-chip-sel-bg);color:var(--simpleime-chip-sel-text);}";
    css += ".simpleime-chip.simpleime-sel .simpleime-num{color:var(--simpleime-chip-sel-text);}";
    // Vertical mode (settings.appearance.verticalCandidateList): full-width
    // 44px menu-item rows — the selected row uses the same primary pill as the
    // horizontal chip row (see ImeWindow.cpp DrawVerticalCandidates), full
    // "{n}. {word}" label (no digit split).
    css += ".simpleime-vert{min-width:calc(160px*var(--simpleime-scale));}";
    css += ".simpleime-vert .simpleime-chips{flex-direction:column;gap:calc(2px*var(--simpleime-scale));"
           "padding:calc(8px*var(--simpleime-scale)) calc(4px*var(--simpleime-scale));align-items:stretch;}";
    css += ".simpleime-vert .simpleime-chip{width:100%;height:calc(44px*var(--simpleime-scale));"
           "display:block;line-height:calc(44px*var(--simpleime-scale));padding:0 calc(12px*var(--simpleime-scale));"
           "border-radius:calc(4px*var(--simpleime-scale));"
           "color:var(--simpleime-text);text-align:left;}";
    css += ".simpleime-vert .simpleime-chip.simpleime-sel{background:var(--simpleime-row-sel-bg);color:var(--simpleime-row-sel-text);"
           "border-radius:calc(8px*var(--simpleime-scale));}";
    std::lock_guard lock(s_uiMutex);
    s_themeCss = std::move(css);
}

bool OwnsCandidateUi()
{
    // Only while a text field is actually captured: a session without a field
    // (capture reporting no-field) keeps the ImGui candidate window as the
    // fallback surface, matching how committed text is dropped without a
    // field anyway.
    return s_enabled.load() && s_focusedBrowser.load() != nullptr && s_captureReady.load();
}

void QueueText(const std::wstring_view text)
{
    if (text.empty())
    {
        return;
    }
    std::lock_guard lock(s_pendingMutex);
    for (const wchar_t c : text)
    {
        if (s_pending.size() >= MAX_PENDING_UNITS)
        {
            logger::warn("UIPlatform text queue overflow; dropping the rest of this commit");
            break;
        }
        s_pending.push_back(static_cast<char16_t>(c));
    }
}

void Tick()
{
    if (HasFocus())
    {
        SessionStatus::Beat(SessionStatusLogic::Owner::UiPlatform);
    }
    if (!s_enabled.load() || s_focusedBrowser.load() == nullptr)
    {
        return;
    }
    // Single-flight: Tick's state below (s_callbackBrowser,
    // s_lastCompositionEndMs, the capture/flush throttles) is written for one
    // execution at a time. The two frame drivers (game-thread PostDisplay,
    // render-thread present hook) can overlap around a session transition; the
    // second caller skips and the running one does that frame's work. RAII
    // reset so an exception can never wedge the flag and permanently kill the
    // tick.
    const ScopeFlag tickInFlight(s_tickInFlight);
    if (!tickInFlight.owned())
    {
        return;
    }
    const Target target = ResolveTarget();
    if (!target.Valid())
    {
        // No UIPlatform browser focused: nothing may survive into a later
        // session.
        {
            std::lock_guard lock(s_pendingMutex);
            s_pending.clear();
        }
        {
            std::lock_guard lock(s_uiMutex);
            s_lastUiScript.clear();
        }
        s_lastUiActive = false;
        return;
    }
    // Backstop for a browser that lost focus or was destroyed without notice.
    if (!TargetAlive(target))
    {
        logger::info("UIPlatform browser {:x} is gone; cleaning up session",
                     reinterpret_cast<std::uintptr_t>(target.browser));
        OnBrowserFocusGone(target.browser);
        return;
    }
    const auto now = GetTickCount64();
    {
        // Deadline discipline (SessionGate-style): a commit whose "inserted"
        // acknowledgment never arrived must not wedge the queue forever.
        // Drop the chunk conservatively (it may or may not have landed) and
        // re-capture, so later text keeps flowing.
        std::lock_guard lock(s_pendingMutex);
        if (s_inFlightMs != 0 && now - s_inFlightMs >= COMMIT_ACK_TIMEOUT_MS)
        {
            logger::warn(
                "UIPlatform commit acknowledgment timed out ({} characters may not have been delivered); forcing re-capture",
                s_inFlight.size());
            s_inFlight.clear();
            s_inFlightMs = 0;
            s_captureReady = false;
        }
    }
    // Composition/candidate overlay: push while a composition is active, and
    // keep pushing after it ends until the empty script has landed once (that
    // is what hides the DOM panel). Runs before the capture branch so a
    // capture retry never starves the panel updates; without a captured field
    // the JS side no-ops.
    const bool composing = Ime::Core::State::GetInstance().IsImeInputting();
    if (composing || s_lastUiActive.load())
    {
        PushCandidateOverlay(target);
    }
    // Theme mirror: push the candidate window's M3 styling to the panel once
    // per session (and whenever the snapshot changed on the render thread).
    {
        std::lock_guard lock(s_uiMutex);
        if (s_captureReady.load() && !s_themeCss.empty() && s_themeCss != s_themeCssPushed)
        {
            const std::string script = "if(window.__simpleIME)window.__simpleIME.theme(" +
                                       JsStringOf(s_themeCss) + ");";
            if (ExecuteJs(target, script.c_str()))
            {
                s_themeCssPushed = s_themeCss;
            }
        }
    }
    if (!s_captureReady.load())
    {
        // Capture when there is something to deliver, while a composition is
        // active (the DOM panel needs its anchor before the first commit, and
        // the ImGui candidate window is suppressed for the whole session), or
        // once right after a focus gain so the DOM leak baseline exists before
        // the user's first keystroke. Avoids injecting a probe script every
        // frame while the user browses the view without typing. The first
        // commit after a focus gain pays a ~1 frame capture round-trip (CEF
        // thread) before it is flushed.
        const bool initialCapture = s_initialCapturePending.exchange(false);
        {
            std::lock_guard lock(s_pendingMutex);
            if (s_pending.empty() && !composing && !initialCapture)
            {
                return;
            }
        }
        TryCapture(target, now);
        return;
    }
    FlushPending(target, now);
}
} // namespace Hooks::UIPlatformBridge
