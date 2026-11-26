#pragma once

#include "hooks/SupportState.h"

#include <array>
#include <string>
#include <string_view>

namespace NL::CEF
{
class IBrowser;
}

namespace Hooks::UIPlatformBridge
{
/// Latch the config gate for the UIPlatform (CEF) input bridge. The API
/// negotiation and the focus observer belong to NirnLabBridge; this unit owns
/// the session machinery that turns a focused browser into IME input.
/// Safe to call when NirnLabUIPlatform is not installed at all.
/// Runs on the main thread (SKSE kDataLoaded).
void Install();
/// Stop routing text and accepting focus events (teardown).
void Uninstall();

/// A UIPlatform browser currently holds focus (atomic; written from the
/// host's focus detour on the game thread, readable from any thread).
[[nodiscard]] bool HasFocus();

/// True when committed text should go to the focused browser's DOM instead of
/// the Scaleform menu stack. Called from the IME thread (SendUiString).
[[nodiscard]] bool ShouldRoute();

/// True while the bridge's in-DOM overlay is the active composition/candidate
/// surface (a browser is focused and its text field captured). The ImGui
/// candidate window yields to it — drawn into the game's swap chain it would
/// sit underneath the host's own CEF composition, blurred and flickering.
/// Readable from any thread.
[[nodiscard]] bool OwnsCandidateUi();

/// Hand UTF-16 text over to the focused browser. Called from the IME thread
/// (composition end / WM_CHAR / paste); the text is queued and flushed to the
/// field's DOM from the game thread in Tick().
void QueueText(std::wstring_view text);

/// Game-thread per-frame work (called from ImeMenu::PostDisplay, and from
/// ImeApp::PresentHook on the render thread while that fallback frame driver
/// is active): capture the focused DOM text field, flush queued text, validate
/// focus is still alive. Single-flight — overlapping callers from the two
/// frame drivers are collapsed to one running body.
void Tick();

/// Ask for one capture probe on the next Tick and drop the current capture.
/// Called from the game thread when the host calls AllowTextInput(true) — the
/// moment its DOM text field gains focus. At browser-focus time the field is
/// not focused yet (the probe reports no-field), so this is the earliest point
/// where the DOM leak baseline can be established, before the first keystroke.
void RequestCapture();

// ---- UIPlatform backend hooks (called by NirnLabBridge) ---------------

/// A UIPlatform browser took the keyboard (IBrowser::SetBrowserFocused(true)
/// detour, game thread): session state is reset, a capture probe is scheduled
/// and the IME decision re-evaluated.
void OnBrowserFocused(NL::CEF::IBrowser *browser);
/// The browser lost the keyboard (SetBrowserFocused(false) detour, or its
/// last host reference was released) — tear the session down. Game thread.
void OnBrowserFocusGone(NL::CEF::IBrowser *browser);
/// Listener payload from the UIPlatform page→host callback channel
/// (SimpleIME.result in the page). Runs on the host's CEF callback thread;
/// the payload is already JSON-decoded and uses the `<id>:<status>` protocol.
void OnBackendListenerPayload(const char *payload);

/// Resolved colors/geometry of the ImGui candidate window's M3 theme, for the
/// DOM panel to mirror (the panel must look like the normal candidate window,
/// and the M3 palette is user-themeable at runtime).
struct UiThemePalette
{
    std::array<float, 4> windowBg;         ///< ImGuiCol_WindowBg (M3-themed)
    std::array<float, 4> text;             ///< ColorRole::onSurface (composition line + word)
    std::array<float, 4> caret;            ///< ColorRole::primary (caret)
    std::array<float, 4> divider;          ///< ColorRole::outlineVariant
    std::array<float, 4> numberText;       ///< ColorRole::onSurfaceVariant (dim candidate digit)
    std::array<float, 4> chipHoverBg;      ///< ColorRole::surfaceContainerHigh (hovered candidate)
    std::array<float, 4> chipSelectedBg;   ///< ColorRole::primary (selected candidate pill)
    std::array<float, 4> chipSelectedText; ///< ColorRole::onPrimary
    std::array<float, 4> rowSelectedBg;    ///< ColorRole::primary (vertical-mode selected row, same pill as the horizontal row)
    std::array<float, 4> rowSelectedText;  ///< ColorRole::onPrimary
    float                windowRounding;   ///< ImGui style window rounding (px)
    float                scale;            ///< M3 dp→px scale (DPI × user zoom)
    std::string          primaryFontPath;  ///< UTF-8 path of the effective primary font (empty = none)
};

/// Request a theme snapshot; consumed by the next render-thread frame (the M3
/// styles are not thread-safe, so the read must happen where ImGui renders).
void RequestUiThemeRefresh();
/// Render-thread only (call from ImeWnd::Draw). Returns false if no refresh
/// was pending; true when the request should be fulfilled now via
/// ConsumeUiThemeRefresh.
bool ConsumeUiThemeRefreshRequested();
/// Render-thread only: store the snapshot for the bridge to push to the panel.
void ConsumeUiThemeRefresh(const UiThemePalette &palette);
} // namespace Hooks::UIPlatformBridge
