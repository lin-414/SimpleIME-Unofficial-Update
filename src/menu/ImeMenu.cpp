//
// Created by jamie on 2026/1/1.
//

#include "menu/ImeMenu.h"

#include "ImeApp.h"
#include "RE/G/GFxEvent.h"
#include "RE/U/UI.h"
#include "RE/U/UIMessage.h"
#include "core/EventHandler.h"
#include "core/State.h"
#include "dev/MockHost.h"
#include "hooks/HostRegistry.h"
#include "hooks/UIPlatformBridge.h"
#include "hooks/PrismaBridge.h"
#include "hooks/SkseMenuFrameworkBridge.h"
#include "hooks/SkseMenuFrameworkBridgeLogic.h"
#include "hooks/ScaleformHook.h"
#include "ime/ImeController.h"
#include "log.h"
#include "menu/MenuNames.h"
#include "menu/ToolWindowMenu.h"
#include "ui/Settings.h"
#include "utils/Utils.h"

#include <unordered_map>

namespace Ime
{
namespace
{
auto ImeMenuCreator() -> RE::IMenu *
{
    using flags = RE::UI_MENU_FLAGS;
    auto *pMenu = new ImeMenu();
    pMenu->menuFlags.set(flags::kCustomRendering);
    pMenu->menuFlags.set(flags::kAlwaysOpen, flags::kAllowSaving);
    pMenu->depthPriority = 13;

    return pMenu;
}

const std::unordered_map<RE::GFxKey::Code, ImGuiKey> GFxCodeToImGuiKeyTable = {
    {RE::GFxKey::kAlt,          ImGuiMod_Alt           },
    {RE::GFxKey::kControl,      ImGuiMod_Ctrl          },
    {RE::GFxKey::kShift,        ImGuiMod_Shift         },
    {RE::GFxKey::kCapsLock,     ImGuiKey_CapsLock      },
    // {RE::GFxKey::kTab,          ImGuiKey_Tab
    {RE::GFxKey::kHome,         ImGuiKey_Home          },
    {RE::GFxKey::kEnd,          ImGuiKey_End           },
    {RE::GFxKey::kPageUp,       ImGuiKey_PageUp        },
    {RE::GFxKey::kPageDown,     ImGuiKey_PageDown      },
    {RE::GFxKey::kComma,        ImGuiKey_Comma         },
    {RE::GFxKey::kPeriod,       ImGuiKey_Period        },
    {RE::GFxKey::kSlash,        ImGuiKey_Slash         },
    {RE::GFxKey::kBackslash,    ImGuiKey_Backslash     },
    {RE::GFxKey::kQuote,        ImGuiKey_Apostrophe    },
    {RE::GFxKey::kBracketLeft,  ImGuiKey_LeftBracket   },
    {RE::GFxKey::kBracketRight, ImGuiKey_RightBracket  },
    {RE::GFxKey::kReturn,       ImGuiKey_Enter         },
    {RE::GFxKey::kEqual,        ImGuiKey_Equal         },
    {RE::GFxKey::kMinus,        ImGuiKey_Minus         },
    {RE::GFxKey::kEscape,       ImGuiKey_Escape        },
    {RE::GFxKey::kLeft,         ImGuiKey_LeftArrow     },
    {RE::GFxKey::kUp,           ImGuiKey_UpArrow       },
    {RE::GFxKey::kRight,        ImGuiKey_RightArrow    },
    {RE::GFxKey::kDown,         ImGuiKey_DownArrow     },
    {RE::GFxKey::kSpace,        ImGuiKey_Space         },
    {RE::GFxKey::kBackspace,    ImGuiKey_Backspace     },
    {RE::GFxKey::kDelete,       ImGuiKey_Delete        },
    {RE::GFxKey::kInsert,       ImGuiKey_Insert        },
    {RE::GFxKey::kKP_Multiply,  ImGuiKey_KeypadMultiply},
    {RE::GFxKey::kKP_Add,       ImGuiKey_KeypadAdd     },
    {RE::GFxKey::kKP_Enter,     ImGuiKey_KeypadEnter   },
    {RE::GFxKey::kKP_Subtract,  ImGuiKey_KeypadSubtract},
    {RE::GFxKey::kKP_Decimal,   ImGuiKey_KeypadDecimal },
    {RE::GFxKey::kKP_Divide,    ImGuiKey_KeypadDivide  },
    {RE::GFxKey::kVoidSymbol,   ImGuiKey_None          }
};

auto ImGui_ImplWin32_GetMouseSourceFromMessageExtraInfo() -> ImGuiMouseSource
{
    const LPARAM extra_info = GetMessageExtraInfo();
    if ((extra_info & 0xFFFFFF80) == 0xFF515700) return ImGuiMouseSource_Pen;         // NOLINT(*-magic-numbers)
    if ((extra_info & 0xFFFFFF80) == 0xFF515780) return ImGuiMouseSource_TouchScreen; // NOLINT(*-magic-numbers)
    return ImGuiMouseSource_Mouse;
}

/**
 * @brief Release ctrl key
 * If we support Unicode paste, we must prevent other menu handling paste by ctrl+v, otherwise the pasted text will be injected into the game twice.
 * So we need to release ctrl key manually after paste. At the same time, console will ignore character input when ctrl is held down.
 * @return true if successfully released, false otherwise
 */
auto ReleaseCtrl() -> bool
{
    const auto *interfaceStrings = RE::InterfaceStrings::GetSingleton();
    const auto *factoryManager   = RE::MessageDataFactoryManager::GetSingleton();
    if ((interfaceStrings == nullptr) || (factoryManager == nullptr))
    {
        return false;
    }
    if (const auto *pFactory = factoryManager->GetCreator<RE::BSUIScaleformData>(interfaceStrings->bsUIScaleformData))
    {
        if (auto *pScaleFormMessageData = pFactory->Create())
        {
            auto *pEvent                          = new RE::GFxKeyEvent();
            pEvent->type                          = static_cast<RE::GFxEvent::EventType>(GFxEventTypeEx::kImeKeyUp);
            pEvent->keyCode                       = RE::GFxKey::kControl;
            pScaleFormMessageData->scaleformEvent = pEvent;

            RE::UIMessageQueue::GetSingleton()->AddMessage(interfaceStrings->topMenu, RE::UI_MESSAGE_TYPE::kScaleformEvent, pScaleFormMessageData);
            return true;
        }
    }

    return false;
}

auto MapToImGuiKey(const RE::GFxKey::Code keyCode) -> ImGuiKey
{
    ImGuiKey imGuiKey = ImGuiKey_None;

    if (keyCode >= RE::GFxKey::kA && keyCode <= RE::GFxKey::kZ)
    {
        imGuiKey = static_cast<ImGuiKey>(keyCode - RE::GFxKey::kA + ImGuiKey_A);
    }
    else if (keyCode >= RE::GFxKey::kF1 && keyCode <= RE::GFxKey::kF15)
    {
        imGuiKey = static_cast<ImGuiKey>(keyCode - RE::GFxKey::kF1 + ImGuiKey_F1);
    }
    else if (keyCode >= RE::GFxKey::kNum0 && keyCode <= RE::GFxKey::kNum9)
    {
        imGuiKey = static_cast<ImGuiKey>(keyCode - RE::GFxKey::kNum0 + ImGuiKey_0);
    }
    else if (keyCode >= RE::GFxKey::kKP_0 && keyCode <= RE::GFxKey::kKP_9)
    {
        imGuiKey = static_cast<ImGuiKey>(keyCode - RE::GFxKey::kKP_0 + ImGuiKey_Keypad0);
    }
    else
    {
        auto foundIt = GFxCodeToImGuiKeyTable.find(keyCode);
        if (foundIt != GFxCodeToImGuiKeyTable.end())
        {
            imGuiKey = foundIt->second;
        }
    }
    return imGuiKey;
}

void SendKeyEventToImGui(const RE::GFxKeyEvent *keyEvent, const bool down)
{
    const auto imGuiKey = MapToImGuiKey(keyEvent->keyCode);
    ImGui::GetIO().AddKeyEvent(imGuiKey, down);
}

auto IsEnabledPaste() -> bool
{
    return ImeApp::GetInstance().GetSettings().input.enableUnicodePaste;
}

/**
 * We only handle @c CF_UNICODETEXT here. If the clipboard only provides @ CF_TEXT (ANSI), let the game handle paste
 * natively. This avoids incorrect Unicode injection and preserves vanilla behavior.
 */
auto Paste() -> bool
{
    if (OpenClipboard(nullptr) == FALSE)
    {
        return false;
    }

    if (IsClipboardFormatAvailable(CF_UNICODETEXT) == FALSE)
    {
        CloseClipboard();
        return false;
    }

    bool sent = false;
    if (HANDLE handle = GetClipboardData(CF_UNICODETEXT); handle != nullptr)
    {
        if (auto *const textData = static_cast<LPTSTR>(GlobalLock(handle)); textData != nullptr)
        {
            Skyrim::SendUiString(std::wstring(textData));

            GlobalUnlock(handle);
            sent = true;
        }
    }
    CloseClipboard();
    // Report what actually happened: claiming success after a failed read
    // would swallow the paste key with nothing injected, while false lets the
    // caller pass the key on to the game's native paste path.
    return sent;
}

auto OnMouseEvent(RE::GFxEvent *event, const bool down) -> RE::UI_MESSAGE_RESULTS
{
    const auto &mouseSource = ImGui_ImplWin32_GetMouseSourceFromMessageExtraInfo();
    const auto *mouseEvent  = reinterpret_cast<RE::GFxMouseEvent *>(event);
    auto       &io          = ImGui::GetIO();

    io.AddMouseSourceEvent(mouseSource);
    io.AddMouseButtonEvent(static_cast<int>(mouseEvent->button), down);

    // While a Prisma view owns input, a left press pins the field anchor to
    // the click: a click on a text field IS the field, and the mouse wandering
    // off afterwards must not drag the anchor away. The engine input-event
    // sink (EventHandler) observes the same presses for every surface —
    // including PMCM, whose kModal FocusMenu swallows Scaleform mouse events
    // before they ever reach this menu — so this path is only a redundant
    // mirror for menus where ImeMenu does observe clicks. NotifyLeftPress
    // refuses presses made while a composition is showing, so clicks consumed
    // by the IME window itself (candidate selection) never move the anchor
    // by the IME window itself (candidate selection) never move the anchor
    // onto the candidate window.
    if (down && mouseEvent->button == 0 && !io.WantCaptureMouse)
    {
        Hooks::PrismaBridge::NotifyLeftPress();
    }

    if (Core::State::GetInstance().IsImeInputting())
    {
        if (!io.WantCaptureMouse)
        {
            // abort ime when click area is not ImeMenu when inputting;
            ImeApp::GetInstance().GetImeWnd().AbortIme();
        }
        return RE::UI_MESSAGE_RESULTS::kHandled; // avoid underlying menu losing input focus;
    }
    return RE::UI_MESSAGE_RESULTS::kPassOn;
}

auto OnMouseWheelEvent(RE::GFxEvent *event) -> RE::UI_MESSAGE_RESULTS
{
    const auto *mouseEvent = reinterpret_cast<RE::GFxMouseEvent *>(event);
    ImGui::GetIO().AddMouseWheelEvent(0, mouseEvent->scrollDelta);
    return RE::UI_MESSAGE_RESULTS::kPassOn;
}

void SendCharEventToImGuiIfWant(const GFxCharEvent *charEvent)
{
    if (auto &io = ImGui::GetIO(); io.WantTextInput)
    {
        io.AddInputCharacter(charEvent->wcharCode);
    }
}

} // namespace

void ImeMenu::PostDisplay()
{
    for (RE::GFxEvent *gfxEvent : m_imeCharEvents)
    {
        RE::GMemory::Free(gfxEvent);
    }
    m_imeCharEvents.clear();
    auto &imeApp = ImeApp::GetInstance();

    // Game thread, every frame: is the text target a mod menu with no Scaleform
    // field (private Dear ImGui)? The answer decides where the next commit goes,
    // and the probe itself invokes into Scaleform, so it must not run elsewhere.
    Skyrim::PollExternalImGuiSurface();
    // Game thread, every frame: publish/refresh the composition handshake the host
    // UI reads, and pick up its "I handle external composition myself" flag.
    Skyrim::PublishCompositionState();
    // Game thread, every frame: deliver queued commits as engine input events
    // (the ring buffers they land in are per-frame, hence the batching).
    Skyrim::DrainPendingCommittedText();
    // Game thread, every frame: hand text queued by RouteText (IME thread) to the
    // attached InputHost callback. Same frame discipline as the engine route.
    Hooks::HostRegistry::DrainPending();
    // Debug switch (SIMPLEIME_MOCK_HOST): drives a stand-in host through the same
    // attach / tick / commit path a real mod uses, so the contract is testable
    // without a game UI. No-op when the variable is absent.
    Ime::Dev::MockHost::Frame();

    // Game thread, every frame: repair a leaked text-entry counter even when no
    // menu event fires after the leak (see Events::PollTextEntryCountConsistency).
    Events::PollTextEntryCountConsistency();
    // Game thread, every frame: commit an IME enable that the re-enable
    // debounce deferred (bridge lease re-acquired right after a watchdog
    // force-end, PMCM-style field churn) — without this the enable would be
    // lost until the user re-clicks the field.
    Hooks::Scaleform::CommitPendingTextEntryEnable();

    // Game thread, every frame: refresh the cached Prisma focus state (its
    // query may wait on Ultralight, so it must never run inside a window
    // procedure) and drive the UIPlatform DOM commit queue.
    Hooks::PrismaBridge::Refresh();
    Hooks::UIPlatformBridge::Tick();
    // SKSEMF session watchdog: its render loop goes silent when the last
    // framework window closes, which would otherwise leave the text-entry
    // lease (and the IME) stuck on.
    Hooks::SkseMenuFrameworkBridge::Tick();

    const auto oldToolWindowShowing = imeApp.GetSettings().runtimeData.toolWindowShowing;

    imeApp.Draw();

    // Push MenuMode input context if ToolWindow showing.
    // This can make language bar open at the top of other menus but allow pass all user events to
    // the underlying menu. Only block user events when ToolWindow showing.
    // (The settings window's own pause is a held counter, applied further down —
    // the bar alone never pauses the game.)
    if (oldToolWindowShowing != imeApp.GetSettings().runtimeData.toolWindowShowing)
    {
        ToggleMenuModeContextIfNeed(imeApp.GetSettings().runtimeData.toolWindowShowing);
    }

    // Game thread, every frame, evaluated AFTER the frame that may have toggled the
    // settings window: hold the engine pause exactly while that window is on screen
    // (see ToolWindowMenu::SyncSettingsWindowPause for why the pause is a counter
    // hold and not a menu flag). The host check keeps a mod surface that owns the
    // keyboard out of it: pausing then is pointless — the settings window cannot be
    // what the player is typing into — and it is what closes such UIs (Tailor 3.x
    // reads the pause as focus loss; SKSE Menu Framework fields deactivate).
    const auto &settings           = imeApp.GetSettings();
    const bool  hostOwnsText       = Hooks::SkseMenuFrameworkBridge::SessionActive() || Skyrim::IsExternalImGuiSurface() ||
                              Hooks::HostRegistry::AnyFocusedHost();
    const bool  settingsWindowOpen = settings.runtimeData.overlayShowing && settings.runtimeData.toolWindowShowing;
    ToolWindowMenu::SyncSettingsWindowPause(settings.input.pauseGameWhileSettingsOpen && settingsWindowOpen && !hostOwnsText);
}

auto ImeMenu::ProcessMessage(RE::UIMessage &a_message) -> RE::UI_MESSAGE_RESULTS
{
    auto &imeApp = ImeApp::GetInstance();
    if (!imeApp.GetState().IsInitialized())
    {
        return RE::UI_MESSAGE_RESULTS::kPassOn;
    }
    RE::UI_MESSAGE_RESULTS results = RE::UI_MESSAGE_RESULTS::kPassOn;
    switch (a_message.type.get())
    {
        case RE::UI_MESSAGE_TYPE::kShow: {
            OnShow();
            results = RE::UI_MESSAGE_RESULTS::kHandled;
            break;
        }
        case RE::UI_MESSAGE_TYPE::kHide: {
            OnHide();
            results = RE::UI_MESSAGE_RESULTS::kHandled;
            break;
        }
        case RE::UI_MESSAGE_TYPE::kScaleformEvent: {
            const auto *scaleformData = reinterpret_cast<RE::BSUIScaleformData *>(a_message.data);
            if (scaleformData != nullptr && scaleformData->scaleformEvent != nullptr)
            {
                results = ProcessScaleformEvent(scaleformData);
            }

            if (imeApp.GetSettings().runtimeData.toolWindowShowing)
            {
                results = RE::UI_MESSAGE_RESULTS::kHandled;
            }
            break;
        }
        default:
            break;
    }
    return results;
}

void ImeMenu::OnShow()
{
    logger::trace("ImeMenu: Show");
}

void ImeMenu::OnHide()
{
    logger::trace("ImeMenu: Hide");
    if (!ImeApp::GetInstance().SaveSettings())
    {
        logger::error("ImeMenu: settings were not saved on hide");
    }
}

auto ImeMenu::ProcessScaleformEvent(const RE::BSUIScaleformData *data) -> RE::UI_MESSAGE_RESULTS
{
    RE::UI_MESSAGE_RESULTS results = RE::UI_MESSAGE_RESULTS::kPassOn;
    switch (auto *fxEvent = data->scaleformEvent; fxEvent->type.get())
    {
        case RE::GFxEvent::EventType::kKeyDown: {
            results = OnKeyEvent(fxEvent, true);
            break;
        }
        case RE::GFxEvent::EventType::kKeyUp: {
            results = OnKeyEvent(fxEvent, false);
            break;
        }
        case RE::GFxEvent::EventType::kMouseDown: {
            results = OnMouseEvent(fxEvent, true);
            break;
        }
        case RE::GFxEvent::EventType::kMouseUp: {
            results = OnMouseEvent(fxEvent, false);
            break;
        }
        case RE::GFxEvent::EventType::kMouseWheel: {
            results = OnMouseWheelEvent(fxEvent);
            break;
        }
        case RE::GFxEvent::EventType::kCharEvent: {
            const auto *charEvent = reinterpret_cast<GFxCharEvent *>(fxEvent);
            results               = OnCharEvent(charEvent);
            break;
        }
        case static_cast<RE::GFxEvent::EventType>(GFxEventTypeEx::kImeKeyUp): {
            auto *keyEvent = reinterpret_cast<RE::GFxKeyEvent *>(fxEvent);
            m_imeCharEvents.push_back(keyEvent);
            keyEvent->type = RE::GFxEvent::EventType::kKeyUp;
            break;
        }
        case static_cast<RE::GFxEvent::EventType>(GFxEventTypeEx::kImeCharEvent): {
            // This cast is safe, but it's a bit hacky, since `kImeCharEvent` is not a real GFxEvent type, but we can use it to distinguish from
            // normal CharEvent.  THIS is key design that ensures our system functions properly and safety. The logic:
            // 1. intercept all the `kCharEvent` type events when IME activated. And call `Skyrim::SendUiString` when received `WM_CHAR` message.
            // 2. Pass all `GFxEventTypeEx::kImeCharEvent` event except for ToolWindowMenu is showing.
            // 3. Record these event and release it in `PostDisplay` to avoid memory leak.
            auto *charEvent = reinterpret_cast<GFxCharEvent *>(fxEvent);
            fxEvent->type   = RE::GFxEvent::EventType::kCharEvent;
            m_imeCharEvents.push_back(charEvent);
            SendCharEventToImGuiIfWant(charEvent);
            break;
        }
        default:
            break;
    }
    return results;
}

auto ImeMenu::OnKeyEvent(RE::GFxEvent *event, const bool down) -> RE::UI_MESSAGE_RESULTS
{
    const auto *keyEvent = reinterpret_cast<RE::GFxKeyEvent *>(event);
    SendKeyEventToImGui(keyEvent, down);
    if (keyEvent->keyCode == RE::GFxKey::kControl)
    {
        m_ctrlDown = down;
    }
    const auto &state = Core::State::GetInstance();
    // Only swallow keys while the IME is actually enabled AND composing.
    // If the IME was disabled (e.g. the user left a mod input window) but a
    // stale composition flag is still set (IMM32 path does not always clear
    // IN_COMPOSING on focus loss), keys must pass through to the game.
    if (!state.ImeDisabled() && state.IsImeInputting())
    {
        return RE::UI_MESSAGE_RESULTS::kHandled;
    }
    return RE::UI_MESSAGE_RESULTS::kPassOn;
}

auto ImeMenu::OnCharEvent(const GFxCharEvent *charEvent) const -> RE::UI_MESSAGE_RESULTS
{
    const auto &state = Core::State::GetInstance();
    // While the IME owns the keyboard — a composition is active, or the
    // keyboard is open in native conversion mode (the commit keystroke's own
    // echo races in after IN_COMPOSING cleared) — the game's printable
    // CharEvents are DirectInput echoes of keys the IME already consumed at
    // the Win32 level (round-17 log: during composition ImeWnd itself never
    // sees the keys). The committed string reaches ImGui separately as
    // kImeCharEvents, so forwarding the echoes here double-types the raw
    // pinyin into the field next to its translation (observed as
    // "ailisi 爱丽丝" in the ToolWindow font search). Same decision rule the
    // SKSEMF bridge applies to its sessions; the ToolWindow "session" is
    // simply an ImGui field wanting text.
    const bool imeOwnsKeyboard = Hooks::SkseMenuFrameworkBridgeLogic::ShouldNeutralizeAscii(
        /*sessionActive=*/ImGui::GetIO().WantTextInput,
        state.IsImeInputting(),
        state.ImeDisabled(),
        state.IsKeyboardOpen(),
        state.GetConversionMode().IsNative());
    if (!imeOwnsKeyboard)
    {
        SendCharEventToImGuiIfWant(charEvent);
    }
    if (!ImeController::GetInstance()->IsModEnabled())
    {
        return RE::UI_MESSAGE_RESULTS::kPassOn;
    }

    if (IsPaste(charEvent))
    {
        return IsEnabledPaste() && ReleaseCtrl() && Paste() ? RE::UI_MESSAGE_RESULTS::kHandled : RE::UI_MESSAGE_RESULTS::kPassOn;
    }

    if (!state.ImeDisabled() && state.Has(Core::State::INPUT_PROCESSOR_ACTIVATED))
    {
        return RE::UI_MESSAGE_RESULTS::kHandled;
    }
    return RE::UI_MESSAGE_RESULTS::kPassOn;
}

auto ImeMenu::IsPaste(const GFxCharEvent *charEvent) const -> bool
{
    return charEvent->wcharCode == 'v' && m_ctrlDown;
}

void ImeMenu::ToggleMenuModeContextIfNeed(bool push)
{
    if (RE::ControlMap *controlMap = RE::ControlMap::GetSingleton(); controlMap != nullptr)
    {
        if (push)
        {
            if (!m_isPushedMenuContext)
            {
                controlMap->PushInputContext(RE::UserEvents::INPUT_CONTEXT_ID::kMenuMode);
            }
        }
        else if (m_isPushedMenuContext)
        {
            controlMap->PopInputContext(RE::UserEvents::INPUT_CONTEXT_ID::kMenuMode);
        }
        m_isPushedMenuContext = push;
    }
}

void ImeMenu::RegisterMenu()
{
    logger::info("Registering ToolWindowMenu...");
    if (auto *ui = RE::UI::GetSingleton(); ui != nullptr)
    {
        ui->Register(ImeMenuName, ImeMenuCreator);
    }
}

ImeMenu::~ImeMenu()
{
    ToggleMenuModeContextIfNeed(false);
}
} // namespace Ime
