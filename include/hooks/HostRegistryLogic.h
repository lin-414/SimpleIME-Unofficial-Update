//
// Pure decisions for the InputHost registry (include/sdk/SimpleIMEContract.h).
// Header-only and free of Windows/SKSE dependencies so the headless suite covers
// version gating, capability parsing and liveness without a game.
//
#pragma once

#include <cstddef>
#include <cstdint>

namespace Hooks::HostRegistryLogic
{
/// Slots are few on purpose: more than a handful of simultaneously attached
/// self-drawn text hosts does not exist in practice, and a fixed table keeps the
/// per-frame walk allocation-free.
constexpr std::size_t MAX_HOSTS = 8;

/// Contract revision shared with the SDK header.
constexpr std::uint32_t API_VERSION = 1U;

/// A host that stops ticking is treated as gone. One frame at 60 fps is ~16 ms;
/// 500 ms covers a hitch, an alt-tab or a menu that is closing, without letting
/// a crashed UI keep a stale callback alive.
constexpr std::uint64_t HEARTBEAT_TIMEOUT_MS = 500;

enum Caps : std::uint32_t
{
    CAP_ACCEPTS_COMMIT = 1U << 0U,
    CAP_DROPS_PREEDIT  = 1U << 1U,
    CAP_ENGINE_QUEUE   = 1U << 2U,
    CAP_PROVIDES_CARET = 1U << 3U,
    CAP_OWNS_TEXT_ENTRY = 1U << 4U,
};

/// Delivery channel a host declared, with the same numbering as
/// Ime::Skyrim::ImGuiHostChannel (kept independent so this header stays free of
/// the Windows/SKSE includes that one needs).
enum class HostChannel : int
{
    EngineEvents = 0,
    Scaleform    = 1,
};

[[nodiscard]] constexpr auto DeclaresTextEntryOwnership(const std::uint32_t caps) -> bool
{
    return (caps & CAP_OWNS_TEXT_ENTRY) != 0U;
}

[[nodiscard]] constexpr auto ChannelForHost(const std::uint32_t caps) -> HostChannel
{
    return (caps & CAP_ENGINE_QUEUE) != 0U ? HostChannel::EngineEvents : HostChannel::Scaleform;
}

/// Windows module names compare case-insensitively, and a host reports the name it
/// was loaded under (any case). ASCII folding is enough: SKSE module names are ASCII.
[[nodiscard]] constexpr auto EqualsIgnoreCaseAscii(const char *const a, const char *const b) -> bool
{
    if (a == nullptr || b == nullptr)
    {
        return false;
    }
    for (std::size_t i = 0;; ++i)
    {
        const char ca = a[i];
        const char cb = b[i];
        if (ca == 0 || cb == 0)
        {
            return ca == cb;
        }
        const auto fold = [](const char c) constexpr -> char {
            return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        };
        if (fold(ca) != fold(cb))
        {
            return false;
        }
    }
}

enum class AttachVerdict : std::uint8_t
{
    Ok,
    VersionUnsupported, ///< apiVersion != API_VERSION
    StructTooSmall,     ///< structSize below what this build reads
    MissingModuleName,  ///< moduleName is null or empty
    MissingCommit,      ///< ACCEPTS_COMMIT declared without a commit callback
    TableFull,          ///< every slot is taken by a live host
};

/// Validation that runs before a slot is handed out.
[[nodiscard]] constexpr auto ValidateAttach(const std::uint32_t apiVersion,
                                            const std::uint32_t structSize,
                                            const std::uint32_t expectedSize,
                                            const std::uint32_t callbacksSize,
                                            const std::uint32_t expectedCallbacksSize,
                                            const char *const moduleName,
                                            const std::uint32_t caps,
                                            const bool hasCommit,
                                            const std::size_t usedSlots) -> AttachVerdict
{
    // An older host is accepted: its descriptor is the prefix this build reads.
    // A NEWER host is not, because its extra fields would be silently dropped.
    if (apiVersion == 0 || apiVersion > API_VERSION)
    {
        return AttachVerdict::VersionUnsupported;
    }
    // A newer host may pass a larger struct; this build only reads the prefix it
    // knows, so larger is fine and smaller is not.
    if (structSize < expectedSize || callbacksSize < expectedCallbacksSize)
    {
        return AttachVerdict::StructTooSmall;
    }
    if (moduleName == nullptr || moduleName[0] == '\0')
    {
        return AttachVerdict::MissingModuleName;
    }
    if ((caps & CAP_ACCEPTS_COMMIT) != 0U && !hasCommit)
    {
        return AttachVerdict::MissingCommit;
    }
    if (usedSlots >= MAX_HOSTS)
    {
        return AttachVerdict::TableFull;
    }
    return AttachVerdict::Ok;
}

/// Liveness: the host ticked recently AND its module is still mapped. The module
/// check is what makes a host that crashed mid-frame harmless — its callback
/// pointer dies with the image.
[[nodiscard]] constexpr auto IsAlive(const std::uint64_t nowMs,
                                     const std::uint64_t lastTickMs,
                                     const bool moduleLoaded) -> bool
{
    if (!moduleLoaded)
    {
        return false;
    }
    if (lastTickMs == 0)
    {
        return false; // attached but never ticked: nothing to route yet
    }
    return nowMs >= lastTickMs && (nowMs - lastTickMs) <= HEARTBEAT_TIMEOUT_MS;
}

/// Whether committed text belongs to this host right now.
[[nodiscard]] constexpr auto WantsCommit(const std::uint32_t caps, const bool focused, const bool alive) -> bool
{
    return alive && focused && (caps & CAP_ACCEPTS_COMMIT) != 0U;
}

/// Human-readable verdict for the diagnostic string.
[[nodiscard]] constexpr auto VerdictText(const AttachVerdict verdict) -> const char *
{
    switch (verdict)
    {
        case AttachVerdict::Ok:
            return "ok";
        case AttachVerdict::VersionUnsupported:
            return "unsupported api version";
        case AttachVerdict::StructTooSmall:
            return "descriptor struct too small";
        case AttachVerdict::MissingModuleName:
            return "missing module name";
        case AttachVerdict::MissingCommit:
            return "accepts commit without a callback";
        case AttachVerdict::TableFull:
            return "host table full";
    }
    return "unknown";
}
} // namespace Hooks::HostRegistryLogic
