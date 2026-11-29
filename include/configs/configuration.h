//
// Created by jamie on 2026/3/8.
//

#pragma once

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace Ime
{
//! @brief Temp struct to hold the configuration data loaded from or to be saved to the configuration file.
//! This struct is designed to be easily serializable and deserializable to and from the configuration file,
//! and should not contain any logic or data that is not directly related to the configuration file.
struct Configuration
{
    static constexpr std::uint32_t INVALID_COLOR = std::numeric_limits<uint32_t>::max();

    struct Logging
    {
        std::string level;
        std::string flushLevel;
    };

    struct Resources
    {
        std::string              translationDir;
        std::vector<std::string> fontPathList;
    };

    struct Appearance
    {
        /// Theme palette style: "default" (curated static palette) or "material" (dynamic color from themeSourceColor).
        /// The pre-rename spelling "boutique" is still accepted when loading.
        std::string themeStyle;
        uint32_t    themeSourceColor;
        double      themeContrastLevel;
        bool        themeDarkMode;
        std::string language;
        float       zoom;
        int         errorDisplayDuration;
        bool        verticalCandidateList;
        bool        autoToggleLanguageBar;
    };

    struct Input
    {
        bool        enableUnicodePaste;

        /// Keep the console's command history across sessions: on open the entries
        /// from SimpleIMEConsoleHistory.txt are pushed into the console's own
        /// Commands array, on close that array is written back (last N entries).
        bool        consoleHistory;
        /// How many entries survive that round trip.
        std::int32_t consoleHistoryLimit;
        bool        keepImeOpen;
        std::string posUpdatePolicy;
        /// IME input support for NirnLabUIPlatform (CEF) interfaces (e.g. SkipQuestNG).
        bool        uiPlatformSupport;
        /// Stand down while a Prisma UI (Ultralight, native IME) owns the keyboard.
        bool        prismaAvoidance;
        /// IME input support for SKSE Menu Framework (ImGui) text fields.
        bool        skseMenuFrameworkSupport;
        /// Deliver committed text through the engine's own input queue when the
        /// text target is an ImGui menu that is NOT ours to feed AND does not
        /// consume Scaleform char events (Tailor 3.x reads RE::InputEvents,
        /// ModExplorerMenu forwards GFx char events into its own ImGui). Those
        /// surfaces have no Scaleform field, so the Scaleform route would
        /// silently drop the text. Which of the two a surface is gets probed.
        bool        imguiSurfaceInput;
        /// Pause the game while the settings (tool) window is on screen. Off by
        /// default: RE::UI::numPausesGame is what host-side "is my menu still
        /// alive?" watchdogs read, so turning this on can close mod menus that
        /// treat a paused game as focus loss. Applied live, only while that window
        /// is up, and yielded while a mod surface owns the keyboard (see
        /// ToolWindowMenu::SyncSettingsWindowPause).
        bool        pauseGameWhileSettingsOpen;
        /// Mute the engine's input stream while a text entry owns the keyboard:
        /// BSInputDeviceManager::PollInputDevices is not called at all, so the
        /// frame generates no InputEvent and PgUp/PgDn & other plugins' hotkeys
        /// cannot fire mid-typing. Stands in for the external "Typing Mode" mod.
        /// The IME keeps receiving keys through ImeWnd's Win32 focus. On by
        /// default: without it every hotkey in the load order fires while typing.
        bool        suppressInputWhileTyping;
        /// Runtime cache, NOT a preference: the last 中/英 (native) state observed
        /// in-game, stamped by the mod on every config save. Seeds the next
        /// session's first text-field entry — IMEs like WeChat publish no
        /// conversion compartment, so without this the first entry has no
        /// information at all to display.
        ///
        /// Kept for configurations written before lastConversionMode existed:
        /// the full mode below supersedes it, this only carries the 中/英 bit.
        bool        lastNativeConversion;
        /// Runtime cache, NOT a preference: the full conversion mode last
        /// confirmed in-game (State::GetRememberedConversionMode), e.g. 0x9 for
        /// ひらがな or 0x8 for 全角英数. -1 means "nothing recorded yet" — the
        /// boolean above cannot tell 0x0 (半角英数) from "unset", and it drops
        /// FULLSHAPE/ROMAN, which is how a Japanese session used to start in
        /// NATIVE-only (0x1) instead of the mode the user actually typed in.
        std::int32_t lastConversionMode;
    };

    std::string shortcut;
    bool        enableMod;
    bool        enableTsf;
    bool        fixInconsistentTextEntryCount;
    bool        autoToggleKeyboard;
    /// Disable the IME by activating the English keyboard profile (the old
    /// behavior) instead of leaving the user's input method selected and putting
    /// it in its English state. Guaranteed to hand the game raw keys, but the
    /// profile switch lands on the session-wide input locale: the taskbar shows
    /// ENG and keeps showing it after the game exits, because no process
    /// restores another process's input locale.
    bool        switchEnglishLayoutOnDisable;
    /// The input method to select on every game start and every time the IME is
    /// enabled. Empty / "auto" / "system" / "none" keeps the old behavior (the
    /// input method is never touched). Any other value is an identity string
    /// parsed by utils/InputMethodIdentity.h — "tip:{CLSID}/{GUID}[/{langid}]"
    /// selects that TIP, a plain name matches the profile's display name.
    std::string defaultInputMethod;
    /// Re-apply `defaultInputMethod` on every IME enable (default true). When
    /// false it is only applied on game start (and on a settings reload), so a
    /// profile the player picked from the language bar afterwards sticks.
    /// Meaningless while `defaultInputMethod` is empty.
    bool        reapplyDefaultInputMethodOnEnable;
    /// Declare per-monitor-v2 DPI awareness for the whole game process at load
    /// time. Skyrim ships DPI-unaware, so Windows bitmap-stretches the frame on
    /// scaled desktops and every in-game UI (SimpleIME's included) blurs.
    bool        forceDpiAwareness;
    Logging     logging;
    Resources   resources;
    Appearance  appearance;
    Input       input;
};

// The default configuration values intentionally set to invalid and only promise some important scalar value valid.
// These invalid value should be overridden by settings_converter later.
constexpr auto GetDefaultConfiguration() -> Configuration
{
    return Configuration{
        .shortcut                      = "",
        .enableMod                     = true,
        .enableTsf                     = true,
        .fixInconsistentTextEntryCount = true,
        .autoToggleKeyboard            = false,
        .switchEnglishLayoutOnDisable  = false,
        .defaultInputMethod            = "",
        .reapplyDefaultInputMethodOnEnable = true,
        .forceDpiAwareness             = true,
        .logging                       = {.level = "", .flushLevel = ""},
        .resources                     = {.translationDir = "", .fontPathList = {}},
        .appearance =
            {.themeStyle           = "default",
                                          .themeSourceColor      = Configuration::INVALID_COLOR,
                                          .themeContrastLevel    = 0.0,
                                          .themeDarkMode         = false,
                                          .language              = "",
                                          .zoom                  = -1.0F,
                                          .errorDisplayDuration  = 10,
                                          .verticalCandidateList = false,
                                          .autoToggleLanguageBar = true},
        .input = {.enableUnicodePaste = true, .consoleHistory = true, .consoleHistoryLimit = 50, .keepImeOpen = false, .posUpdatePolicy = "", .uiPlatformSupport = true, .prismaAvoidance = true, .skseMenuFrameworkSupport = true, .imguiSurfaceInput = true, .pauseGameWhileSettingsOpen = false, .suppressInputWhileTyping = true, .lastNativeConversion = true, .lastConversionMode = -1}
    };
}

} // namespace Ime
