//
// Pure decisions for the shared session-status record. The three bridges each own
// their session lifecycle (and their timing was calibrated in game); what they now
// share is the answer to "who is holding the keyboard right now, and for how long".
// That is observability, not control: nothing here can end a session.
//
#pragma once

#include <cstdint>

namespace Hooks::SessionStatusLogic
{
enum class Owner : std::uint8_t
{
    None = 0,
    UiPlatform,
    Prisma,
    SkseMenuFramework,
    InputHost,
};

enum class EndReason : std::uint8_t
{
    None = 0,
    FocusLost,
    Stalled,
    Released,
    LoadTransition,
    Uninstalled,
};

[[nodiscard]] constexpr auto OwnerText(const Owner owner) -> const char *
{
    switch (owner)
    {
        case Owner::None:
            return "none";
        case Owner::UiPlatform:
            return "ui-platform";
        case Owner::Prisma:
            return "prisma";
        case Owner::SkseMenuFramework:
            return "skse-menu-framework";
        case Owner::InputHost:
            return "input-host";
    }
    return "unknown";
}

[[nodiscard]] constexpr auto EndReasonText(const EndReason reason) -> const char *
{
    switch (reason)
    {
        case EndReason::None:
            return "none";
        case EndReason::FocusLost:
            return "focus lost";
        case EndReason::Stalled:
            return "stalled";
        case EndReason::Released:
            return "released";
        case EndReason::LoadTransition:
            return "load transition";
        case EndReason::Uninstalled:
            return "uninstalled";
    }
    return "unknown";
}

/// A heartbeat only counts while that owner actually holds the session: a late
/// callback from the previous owner must not keep the new session looking fresh.
[[nodiscard]] constexpr auto AcceptsBeat(const Owner current, const Owner who) -> bool
{
    return current != Owner::None && current == who;
}

/// New owner wins over an old one; a repeated acquire from the same owner keeps
/// the original start time so the age stays meaningful.
[[nodiscard]] constexpr auto ShouldRestart(const Owner current, const Owner who) -> bool
{
    return current != who;
}
} // namespace Hooks::SessionStatusLogic
