#include "hooks/ModexMenuGuard.h"

#include "RE/ControlMap.h"
#include "core/State.h"
#include "hooks/ModexMenuGuardLogic.h"
#include "log.h"

#include <RE/B/BSUIMessageData.h>
#include <RE/B/BSUIScaleformData.h>
#include <RE/G/GFxEvent.h>
#include <RE/I/IMenu.h>
#include <RE/U/UI.h>
#include <RE/U/UIMessage.h>
#include <RE/U/UserEvents.h>
#include <Windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace Hooks::ModexMenuGuard
{
namespace
{
using ProcessMessageFn = RE::UI_MESSAGE_RESULTS (*)(RE::IMenu *, RE::UIMessage &);

/// BSUIMessageData is declared with an out-of-line virtual destructor that
/// CommonLib does not import. Modex only reads `fixedStr` from the data of a
/// kUserEvent message, so a layout-compatible local is enough and avoids a
/// link-time dependency on the engine's destructor.
struct SyntheticUserEventData
{
    void                           *vtable{nullptr};
    std::uint16_t                   unk08{};
    std::uint16_t                   pad0A{};
    std::uint32_t                   pad0C{};
    void                           *str{nullptr};
    RE::BSFixedString               fixedStr;
    union
    {
        bool          b;
        std::uint32_t u;
        float         f;
        void         *p;
    } data{};
};
static_assert(sizeof(SyntheticUserEventData) == 0x28, "BSUIMessageData layout changed");

/// IMenu vtable: ~IMenu 00, Accept 01, PostCreate 02, Unk_03 03, ProcessMessage 04.
constexpr std::ptrdiff_t kProcessMessageSlot = 4;

std::atomic<ProcessMessageFn>         s_previous{nullptr};
std::atomic<void **>                  s_patchedSlot{nullptr};
std::atomic<bool>                     s_menuOpen{false};
std::atomic<bool>                s_pendingCancel{false};
ModexMenuGuardLogic::EscapeFence s_escapeFence;
std::mutex                       s_installMutex;

auto NowMs() -> std::uint64_t
{
    return GetTickCount64();
}

/// Game thread only: the field's lifetime, not just the IME session's. Modex
/// toggles this count from ImGuiIO::WantTextInput every frame, so it stays true
/// while the InputText remains active even after SimpleIME turns its IME off.
auto TextEntryActive() -> bool
{
    auto *controlMap = Ime::ControlMap::GetSingleton();
    return s_menuOpen.load(std::memory_order_acquire) && controlMap != nullptr && controlMap->HasTextEntry();
}

/// Modex links Dear ImGui statically, so entry points resolved in Modex.dll
/// operate on Modex's own GImGui/context rather than SimpleIME's. The RVAs are
/// from the shipped Modex build (PDB: GetCurrentContext 0x180138860,
/// ClearActiveID 0x180134460); an unknown build returns false and the caller
/// keeps the old Cancel fallback.
auto ClearModexImGuiActiveId() -> bool
{
    const HMODULE modex = GetModuleHandleW(L"Modex.dll");
    if (modex == nullptr)
    {
        return false;
    }
    const auto base = reinterpret_cast<std::uintptr_t>(modex);
    using GetContextFn    = void *(*)();
    using ClearActiveIdFn = void (*)();
    const auto getContext    = reinterpret_cast<GetContextFn>(base + 0x138860);
    const auto clearActiveId = reinterpret_cast<ClearActiveIdFn>(base + 0x134460);

    // Guard the hard-coded RVAs: a Modex update can move these functions, and
    // calling a random address inside the module would crash the game.
    const auto *getContextCode    = reinterpret_cast<const std::uint8_t *>(getContext);
    const auto *clearActiveIdCode = reinterpret_cast<const std::uint8_t *>(clearActiveId);
    if (getContextCode[0] != 0x48 || getContextCode[1] != 0x8B || getContextCode[2] != 0x05 || getContextCode[7] != 0xC3 ||
        clearActiveIdCode[0] != 0x33 || clearActiveIdCode[1] != 0xD2 || clearActiveIdCode[2] != 0x33 ||
        clearActiveIdCode[3] != 0xC9 || clearActiveIdCode[4] != 0xE9)
    {
        return false;
    }
    if (getContext() == nullptr)
    {
        return false;
    }
    clearActiveId();
    return true;
}

auto IsEscapeKeyEvent(const RE::GFxEvent *a_event) -> bool
{
    if (a_event == nullptr)
    {
        return false;
    }
    const auto type = a_event->type.get();
    if (type != RE::GFxEvent::EventType::kKeyDown && type != RE::GFxEvent::EventType::kKeyUp)
    {
        return false;
    }
    return static_cast<const RE::GFxKeyEvent *>(a_event)->keyCode == RE::GFxKey::kEscape;
}

auto ProcessMessage(RE::IMenu *a_menu, RE::UIMessage &a_message) -> RE::UI_MESSAGE_RESULTS
{
    bool       cancelUserEvent = false;
    bool       escapeKeyEvent  = false;
    const auto type            = a_message.type.get();
    if (type == RE::UI_MESSAGE_TYPE::kUserEvent && a_message.data != nullptr)
    {
        const auto *data       = static_cast<const RE::BSUIMessageData *>(a_message.data);
        const auto *userEvents = RE::UserEvents::GetSingleton();
        cancelUserEvent        = userEvents != nullptr && data->fixedStr == userEvents->cancel;
    }
    else if (type == RE::UI_MESSAGE_TYPE::kScaleformEvent && a_message.data != nullptr)
    {
        const auto *data = static_cast<const RE::BSUIScaleformData *>(a_message.data);
        escapeKeyEvent   = IsEscapeKeyEvent(data->scaleformEvent);
    }

    if (ModexMenuGuardLogic::ShouldSwallowMessage(TextEntryActive(), s_escapeFence.Blocks(NowMs()), cancelUserEvent, escapeKeyEvent))
    {
        logger::debug("Modex guard kept an Escape key event local while a text entry owns the field");
        return RE::UI_MESSAGE_RESULTS::kHandled;
    }

    const auto previous = s_previous.load(std::memory_order_acquire);
    if (previous == nullptr)
    {
        return RE::UI_MESSAGE_RESULTS::kPassOn;
    }
    return previous(a_menu, a_message);
}

auto TryInstall() -> void
{
    if (s_patchedSlot.load(std::memory_order_acquire) != nullptr)
    {
        return;
    }

    auto *ui = RE::UI::GetSingleton();
    if (ui == nullptr)
    {
        return;
    }
    auto menu = ui->GetMenu(MenuName);
    if (!menu)
    {
        return;
    }
    void **vtable = *reinterpret_cast<void ***>(menu.get());
    if (vtable == nullptr)
    {
        return;
    }
    void **slot = vtable + kProcessMessageSlot;
    if (*slot == reinterpret_cast<void *>(&ProcessMessage))
    {
        s_patchedSlot.store(slot, std::memory_order_release);
        return;
    }

    HMODULE modex = GetModuleHandleW(L"Modex.dll");
    if (modex == nullptr)
    {
        return;
    }
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(*slot, &info, sizeof(info)) == 0 || info.AllocationBase != modex)
    {
        return;
    }
    if ((info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) == 0)
    {
        return;
    }
    if (VirtualQuery(slot, &info, sizeof(info)) == 0 || info.AllocationBase != modex)
    {
        return;
    }

    std::lock_guard lock(s_installMutex);
    if (s_patchedSlot.load(std::memory_order_acquire) != nullptr)
    {
        return;
    }
    DWORD oldProtect = 0;
    if (VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &oldProtect) == 0)
    {
        return;
    }
    s_previous.store(reinterpret_cast<ProcessMessageFn>(*slot), std::memory_order_release);
    *slot         = reinterpret_cast<void *>(&ProcessMessage);
    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void *), oldProtect, &ignored);
    s_patchedSlot.store(slot, std::memory_order_release);
    logger::info("Modex IMenu Esc/Cancel guard installed (ProcessMessage slot)");
}
} // namespace

void Refresh()
{
    auto *ui = RE::UI::GetSingleton();
    if (ui == nullptr)
    {
        s_menuOpen.store(false, std::memory_order_release);
        return;
    }
    const bool open = ui->IsMenuOpen(MenuName);
    s_menuOpen.store(open, std::memory_order_release);
    if (!open)
    {
        s_pendingCancel.store(false, std::memory_order_release);
    }
    TryInstall();

    // ImeWnd cannot hand the physical Escape to Modex: while the IME owns the
    // Win32 focus Modex never sees the key, and its field stays active with the
    // IME off (the reported English-only state). Modex's own Cancel path is not
    // usable here: UIManager::PopWindow() returns early while ImGui reports
    // WantCaptureKeyboard, which is exactly true while an InputText is focused.
    // End the edit directly in Modex's statically linked ImGui context instead:
    // ClearActiveID() drops the active InputText without ImGui's Escape revert,
    // so the text buffer stays intact; Modex then releases AllowTextInput on
    // the next frame and the IME closes normally.
    if (s_pendingCancel.exchange(false, std::memory_order_acq_rel))
    {
        if (TextEntryActive())
        {
            if (ClearModexImGuiActiveId())
            {
                logger::info("Modex ESC: cleared the active ImGui field; text preserved");
            }
            else
            {
                const auto previous = s_previous.load(std::memory_order_acquire);
                auto       menu     = ui->GetMenu(MenuName);
                auto      *events   = RE::UserEvents::GetSingleton();
                if (previous != nullptr && menu && events != nullptr && TextEntryActive())
                {
                    RE::UIMessage message{};
                    message.menu = RE::BSFixedString(MenuName.data());
                    message.type = RE::UI_MESSAGE_TYPE::kUserEvent;
                    SyntheticUserEventData data{};
                    data.fixedStr = events->cancel;
                    message.data  = reinterpret_cast<RE::IUIMessageData *>(&data);
                    logger::info("Modex ESC: ImGui entry point unavailable; falling back to the Cancel user event");
                    (void)previous(menu.get(), message);
                }
                else
                {
                    // The guard was not installed yet when the key arrived; retry
                    // on the next frame instead of dropping the leave request.
                    s_pendingCancel.store(true, std::memory_order_release);
                }
            }
        }
    }
}

auto IsTextEntryActive() -> bool
{
    return TextEntryActive();
}

auto IsImeSessionActive() -> bool
{
    const auto &state = Ime::Core::State::GetInstance();
    return s_menuOpen.load(std::memory_order_acquire) && !state.ImeDisabled() && state.TsfFocus();
}

void NoteEscapePressed()
{
    s_escapeFence.Observe(false, true, NowMs());
}

void NoteEscapeReleased()
{
    s_escapeFence.Observe(true, true, NowMs());
}

void RequestEscapeLeave()
{
    s_pendingCancel.store(true, std::memory_order_release);
}

void Uninstall()
{
    auto *slot = s_patchedSlot.exchange(nullptr, std::memory_order_acq_rel);
    if (slot != nullptr && *slot == reinterpret_cast<void *>(&ProcessMessage))
    {
        DWORD oldProtect = 0;
        if (VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &oldProtect) != 0)
        {
            *slot         = reinterpret_cast<void *>(s_previous.load(std::memory_order_acquire));
            DWORD ignored = 0;
            VirtualProtect(slot, sizeof(void *), oldProtect, &ignored);
        }
    }
    s_previous.store(nullptr, std::memory_order_release);
    s_menuOpen.store(false, std::memory_order_release);
    s_pendingCancel.store(false, std::memory_order_release);
    s_escapeFence.Clear();
}
} // namespace Hooks::ModexMenuGuard
