//
// Created by jamie on 2025/5/21.
//
#pragma once

#include "imgui.h"
#include "imguiex/m3/colors.h"
#include "utils/AtomicBool.h"

#include <algorithm>
#include <cstdint>
#include <spdlog/common.h>
#include <string>

namespace Ime
{

struct Settings
{
    enum class WindowPosUpdatePolicy : std::uint16_t
    {
        NONE = 0,
        BASED_ON_CURSOR,
        BASED_ON_CARET
    };
    static constexpr std::wstring_view DEFAULT_EMOJI_FONT_FAMILY  = L"Segoe UI Emoji";
    static constexpr std::wstring_view DEFAULT_SYMBOL_FONT_FAMILY = L"Segoe UI Symbol";
    /// System CJK fonts merged into the UI font chain so the Languages combo
    /// can always render 中文 / 日本語 / 한국어 even when the primary font
    /// (e.g. a Latin or simplified-Chinese one) lacks Hangul or Kana glyphs.
    static constexpr std::wstring_view DEFAULT_KOREAN_FONT_FAMILY      = L"Malgun Gothic";
    static constexpr std::wstring_view DEFAULT_JAPANESE_FONT_FAMILY    = L"Yu Gothic";
    static constexpr std::wstring_view DEFAULT_JAPANESE_FALLBACK_FAMILY = L"MS Gothic";
    static constexpr std::string_view  ICON_FILE                    = "lucide-icons.ttf";
    static constexpr auto              ZOOM_MAX                   = 2.0F;
    static constexpr auto              ZOOM_MIN                   = 0.5F;
    static constexpr int               ZOOM_STEP_PERCENT          = 25;

    //! UI layer is immediate mode(ImGui), no event callback, no commpoent search. So we need a way to present the UI layer state.
    //! This struct is for that.
    //!
    //! Thread ownership: the request* flags below cross the IME thread → render
    //! thread boundary (ImeManager runs on the IME thread, ImeOverlay consumes
    //! them during the ImGui frame), so they are atomics. Fields typed
    //! AtomicBool below are additionally written at runtime on the render
    //! thread (ImGui checkboxes) and read off it (IME/game thread) — the
    //! wrapper keeps the reads/writes well-defined without giving up the
    //! aggregate. A new runtime cross-thread bool must be an AtomicBool; a
    //! plain bool must be owned by one thread.
    struct RuntimeData
    {
        bool requestCloseTopWindow = false; ///< Render thread only: request to close the current top-level UI window on the next frame.
        bool requestMonitorScale    = false; ///< Render thread only: reapply the current monitor DPI after selecting the follow-monitor zoom mode.
        /// Render thread only: one-frame latch armed by the Behaviour panel's shortcut-capture widget.
        /// ImeWnd::Draw consumes it at the top of the next frame to suppress both global overlay-toggle chord
        /// checks (they run before the capture widget, which must receive every key while armed, including a
        /// re-press of the currently-bound chord). Consumed via std::exchange, so it self-clears if the widget
        /// stops being drawn.
        bool swallowShortcutToggle = false;
        std::atomic_bool requestShowOverlay = false; ///< IME thread → render thread: show the overlay on the next frame.
        std::atomic_bool requestHideOverlay = false; ///< IME thread → render thread: hide the overlay on the next frame (if not pinned).

        bool overlayPinned     = false; ///< Render thread only: overlay was pinned by the user and should not auto-hide.
        bool overlayShowing    = false; ///< Render thread only: overlay is currently visible/rendered in this frame.
        bool toolWindowShowing = false; ///< Render thread only: auxiliary tool/settings window is currently visible.
        /// Render thread only: GetTickCount64() at the frame the overlay became visible. The bar
        /// pops up right under the cursor (or the caret), and a mod menu drawn with its own ImGui
        /// context cannot arbitrate that click with us, so the bar ignores mouse input until the
        /// grace window expires — otherwise the click meant for the host's text field opens our
        /// settings window instead.
        unsigned long long overlayShownAtMs = 0;

        RuntimeData() = default;
        // The atomics are not copyable, but Settings is copied when it is loaded
        // from disk. These are transient one-frame requests, so a copy carries
        // the current value across.
        RuntimeData(const RuntimeData &other) :
            requestCloseTopWindow(other.requestCloseTopWindow),
            requestMonitorScale(other.requestMonitorScale),
            swallowShortcutToggle(other.swallowShortcutToggle),
            requestShowOverlay(other.requestShowOverlay.load()),
            requestHideOverlay(other.requestHideOverlay.load()),
            overlayPinned(other.overlayPinned),
            overlayShowing(other.overlayShowing),
            toolWindowShowing(other.toolWindowShowing),
            overlayShownAtMs(other.overlayShownAtMs)
        {
        }
        auto operator=(const RuntimeData &other) -> RuntimeData &
        {
            if (this != &other)
            {
                requestCloseTopWindow = other.requestCloseTopWindow;
                requestMonitorScale = other.requestMonitorScale;
                swallowShortcutToggle = other.swallowShortcutToggle;
                requestShowOverlay.store(other.requestShowOverlay.load());
                requestHideOverlay.store(other.requestHideOverlay.load());
                overlayPinned     = other.overlayPinned;
                overlayShowing    = other.overlayShowing;
                toolWindowShowing = other.toolWindowShowing;
                overlayShownAtMs  = other.overlayShownAtMs;
            }
            return *this;
        }
    } runtimeData;

    //! Shortcut: support combination of Ctrl, Shift, Alt and a normal key. e.g. "ctrl+shift+f1", "alt+f2", "f3"...
    //! The named key is can't combine by bitwise operation, g.g. "F2 | A" will become to "F3".
    ImGuiKeyChord shortcut;
    AtomicBool    enableMod                     = true; ///< written by the render thread (settings UI); read on the game thread (ApplySettings).
    bool          enableTsf                     = true;
    bool          fixInconsistentTextEntryCount = true; ///< modify in ToolWindow(ImeMenu). no need sync because ImeMenu is the topmost menu;
    /// Read once during plugin load (see plugin.cpp): declares per-monitor-v2
    /// process DPI awareness so the game frame (and with it every ImGui surface)
    /// renders 1:1 on scaled desktops instead of being stretched by DWM.
    bool          forceDpiAwareness             = true;
    /// Mirrors Configuration::autoToggleKeyboard and the shipped SimpleIME.toml.
    /// The TOML value wins on load, so this default only applies when the config
    /// is missing or unreadable — it must not disagree with them.
    AtomicBool    autoToggleKeyboard            = false; ///< render-thread write; read on the IME thread (ImeManager).
    /// Mirrors Configuration::switchEnglishLayoutOnDisable. False keeps the
    /// user's input method selected when the IME is disabled (only its 中/英
    /// state moves), so the session input locale — and the taskbar's ENG
    /// indicator — is never touched.
    AtomicBool    switchEnglishLayoutOnDisable  = false; ///< written at config load; read on the IME and game threads.
    /// Mirrors Configuration::defaultInputMethod: the input method to select on
    /// every game start and every IME enable. Owned by the render thread only —
    /// the IME thread keeps its own copy (InputMethodManager::m_configuredProfile)
    /// because a std::string must never be shared across threads here.
    std::string   defaultInputMethod;
    /// Mirrors Configuration::reapplyDefaultInputMethodOnEnable: apply
    /// `defaultInputMethod` on every IME enable (true) or only on game start /
    /// settings reload (false), so a language-bar pick survives.
    bool          reapplyDefaultInputMethodOnEnable = true;

    struct Logging
    {
        spdlog::level::level_enum level;
        spdlog::level::level_enum flushLevel;
    } logging;

    struct Resources
    {
        std::string              translationDir;
        std::vector<std::string> fontPathList;
    } resources;

    struct Appearance
    {
        ImGuiEx::M3::SchemeConfig schemeConfig; ///< modify in runtime by AppearancePanel; read once on Mod launch by ImeApp;
        std::string               language;
        float                     zoom; ///< modify in runtime by AppearancePanel; read once on Mod launch by ImeApp;
        int                       errorDisplayDuration;
        AtomicBool                verticalCandidateList; ///< render-thread write; read by ImeWindow (render) and the UIPlatform bridge (CEF thread).
        AtomicBool                autoToggleLanguageBar; ///< render-thread write; read on the IME thread (ImeManager).
    } appearance;

    struct Input
    {
        AtomicBool            enableUnicodePaste; ///< render-thread write; read on the game thread (ImeMenu paste).

        /// Console command history cache (own file, own switch). Read on the game
        /// thread by console/ConsoleHistory.cpp, written by the settings page.
        AtomicBool            consoleHistory;
        /// Entries kept across sessions (0 or less = the 50-entry fallback).
        AtomicInt             consoleHistoryLimit;
        AtomicBool            keepImeOpen; ///< render-thread write; read on the IME thread (ImeController/ImeManager).
        WindowPosUpdatePolicy posUpdatePolicy;
        /// Read once at bridge install time (game thread, SKSE messaging); the
        /// bridges re-publish the decision through their own atomics.
        AtomicBool            uiPlatformSupport; ///< render-thread write; read on the IME thread (ShouldKeepImeOpen) and by the bridges.
        AtomicBool            prismaAvoidance; ///< render-thread write; read on the IME thread (ImeManager) and PrismaBridge.
        AtomicBool            skseMenuFrameworkSupport; ///< render-thread write; read by the SKSE Menu Framework bridge sync.
        /// Read by the commit routing on the IME thread; written only at config
        /// load. Gates the engine-input-queue delivery used for mod menus that
        /// draw with a private Dear ImGui context (no Scaleform field to feed).
        AtomicBool            imguiSurfaceInput;
        /// Applied by ImeMenu::PostDisplay (game thread) every frame: the pause is
        /// held only while the settings window is on screen, so a flip in the panel
        /// is live. Yields while a mod surface owns the keyboard — see
        /// ToolWindowMenu::SyncSettingsWindowPause.
        AtomicBool            pauseGameWhileSettingsOpen;
        /// Mute the engine's input stream while a text entry owns the keyboard
        /// (BSInputDeviceManager::PollInputDevices skipped → no InputEvent, so
        /// other plugins' hotkeys cannot fire mid-typing). Read on the game
        /// thread by the input hook every frame; written only by the settings
        /// UI/config load. Aligned bool, same no-tear tolerance as keepImeOpen.
        AtomicBool            suppressInputWhileTyping;
        /// Runtime cache: the last in-game observed native (中) conversion
        /// state. Stamped from State on every config save (game/render thread,
        /// aligned bool — same no-tear tolerance doctrine as above) and seeded
        /// into State at startup so the next session's FIRST text-field entry
        /// shows the remembered mode instead of a guess.
        ///
        /// Superseded by lastConversionMode (the full value); kept so a config
        /// written by an older build still carries its 中/英 bit.
        bool                  lastNativeConversion = true;
        /// Runtime cache: the full conversion mode last confirmed in-game, e.g.
        /// 0x9 (ひらがな) or 0x8 (全角英数). -1 = nothing recorded yet. Restoring
        /// the full value is what keeps a Japanese session from starting in
        /// NATIVE-only 0x1 and losing FULLSHAPE/ROMAN.
        std::int32_t          lastConversionMode = -1;
    } input;
};

inline auto GetDefaultSettings() -> Settings
{
    return {
        .runtimeData                   = {},
        .shortcut                      = ImGuiKey_F2,
        .enableMod                     = true,
        .enableTsf                     = true,
        .fixInconsistentTextEntryCount = true,
        .forceDpiAwareness             = true,
        .autoToggleKeyboard            = false,
        .switchEnglishLayoutOnDisable  = false,
        .defaultInputMethod            = "",
        .reapplyDefaultInputMethodOnEnable = true,
        .logging                       = {.level = spdlog::level::info, .flushLevel = spdlog::level::info},
        .resources                     = {.translationDir = "Data/interface/SimpleIME", .fontPathList = {}},
        // language = "auto" follows the OS UI language at load time; any other value
        // names a translate_<name>.toml file explicitly (utils/LanguagePreference.h).
        .appearance =
            {.schemeConfig          = ImGuiEx::M3::GetDefaultSchemeConfig(false), // default theme: light
                                          .language              = "auto",
                                          .zoom                  = -1.0F,
                                          .errorDisplayDuration  = 10,
                                          .verticalCandidateList = false,
                                          .autoToggleLanguageBar = true},
        .input = {.enableUnicodePaste = true, .consoleHistory = true, .consoleHistoryLimit = 50, .keepImeOpen = false, .posUpdatePolicy = Settings::WindowPosUpdatePolicy::BASED_ON_CARET, .uiPlatformSupport = true, .prismaAvoidance = true, .skseMenuFrameworkSupport = true, .imguiSurfaceInput = true, .pauseGameWhileSettingsOpen = false, .suppressInputWhileTyping = true, .lastNativeConversion = true, .lastConversionMode = -1}
    };
}

} // namespace Ime
