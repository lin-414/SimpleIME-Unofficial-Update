#include "hooks/HostRegistry.h"

#include "log.h"

#include <Windows.h>

#include <array>
#include <atomic>
#include <deque>
#include <format>
#include <mutex>
#include <string>

namespace Hooks::HostRegistry
{
namespace
{
struct Entry
{
    std::uint32_t          token{0};
    std::string            moduleName;
    std::uint32_t          caps{0};
    SimpleIMEHostCallbacks callbacks{};
    std::uint64_t          lastTickMs{0};
    bool                   focused{false};
    std::int32_t           caretX{0};
    std::int32_t           caretY{0};
};

std::mutex                                      g_mutex;
std::array<Entry, HostRegistryLogic::MAX_HOSTS> g_entries{};
std::uint32_t                                   g_nextToken = 1;

/// Fast path for RouteText: it runs on every committed unit (and on every
/// passthrough letter), so the common case — nobody attached — must not take the
/// registry mutex or walk the slots. Written under g_mutex, read lock-free.
std::atomic<bool> g_anyAttached{false};

/// Committed text queued by the IME thread, delivered by DrainPending on the
/// game thread. Bounded: a host that stops draining (its UI closed mid-commit)
/// must not grow this without limit.
std::deque<std::wstring> g_pending;
constexpr std::size_t    MAX_PENDING_TEXTS = 64;

/// UTF-8 module name -> still mapped? A host that crashed keeps its slot but
/// loses its callback target; the check is what makes that harmless.
auto ModuleStillLoaded(const std::string &utf8Name) -> bool
{
    // Module names are ASCII in practice (SKSE loads *.dll); GetModuleHandleA
    // reads them in the ANSI code page, which is identical for that set.
    return GetModuleHandleA(utf8Name.c_str()) != nullptr;
}

auto FindLocked(const std::uint32_t token) -> Entry *
{
    for (auto &entry : g_entries)
    {
        if (entry.token == token)
        {
            return &entry;
        }
    }
    return nullptr;
}

/// Match by module name, not token: the text-entry counter is claimed through
/// AllowTextInput, which knows only the calling module.
auto MatchModuleLocked(const std::string &leaf) -> Entry *
{
    for (auto &entry : g_entries)
    {
        if (entry.token == 0)
        {
            continue;
        }
        if (HostRegistryLogic::EqualsIgnoreCaseAscii(entry.moduleName.c_str(), leaf.c_str()))
        {
            return &entry;
        }
    }
    return nullptr;
}

auto UsedSlotsLocked() -> std::size_t
{
    std::size_t used = 0;
    for (const auto &entry : g_entries)
    {
        if (entry.token != 0)
        {
            ++used;
        }
    }
    return used;
}
} // namespace

void Initialize()
{
    logger::info("InputHost contract v{} ready (registry slots: {})", HostRegistryLogic::API_VERSION,
                 HostRegistryLogic::MAX_HOSTS);
}

auto Attach(const SimpleIMEHostDesc *desc) -> std::uint32_t
{
    if (desc == nullptr)
    {
        return 0;
    }
    const SimpleIMEHostCallbacks &cb = desc->callbacks;
    const bool                    hasCommit = cb.commit != nullptr;

    // Sizes are the END of the callbacks member, not sizeof: a later revision
    // appends fields, and comparing against the then-larger sizeof would reject
    // an older host that only fills the prefix.
    constexpr auto kRequiredDescSize =
        static_cast<std::uint32_t>(offsetof(SimpleIMEHostDesc, callbacks) + sizeof(SimpleIMEHostCallbacks));
    constexpr auto kRequiredCallbackSize =
        static_cast<std::uint32_t>(offsetof(SimpleIMEHostCallbacks, focusChanged) + sizeof(void *));

    std::lock_guard lock(g_mutex);
    const auto      verdict = HostRegistryLogic::ValidateAttach(
        desc->apiVersion,
        desc->structSize,
        kRequiredDescSize,
        cb.structSize,
        kRequiredCallbackSize,
        desc->moduleName,
        desc->caps,
        hasCommit,
        UsedSlotsLocked());
    if (verdict != HostRegistryLogic::AttachVerdict::Ok)
    {
        logger::warn("InputHost attach refused ({}): module={} apiVersion={} caps={:#x}",
                     HostRegistryLogic::VerdictText(verdict),
                     desc->moduleName != nullptr ? desc->moduleName : "<null>",
                     desc->apiVersion,
                     desc->caps);
        return 0;
    }

    for (auto &entry : g_entries)
    {
        if (entry.token != 0)
        {
            continue;
        }
        // Only the fields this build knows are copied: a host compiled against a
        // later header may pass a larger struct, and reading past the prefix
        // would be out of bounds.
        entry.token      = g_nextToken++;
        entry.moduleName = desc->moduleName;
        entry.caps       = desc->caps;
        entry.callbacks  = cb;
        entry.callbacks.structSize = static_cast<std::uint32_t>(sizeof(SimpleIMEHostCallbacks));
        entry.lastTickMs = 0;
        entry.focused    = false;
        entry.caretX     = 0;
        entry.caretY     = 0;
        g_anyAttached.store(true, std::memory_order_release);
        logger::info("InputHost attached: module={} caps={:#x} token={}", entry.moduleName, entry.caps, entry.token);
        return entry.token;
    }
    return 0; // unreachable: ValidateAttach already checked the table
}

void Detach(const std::uint32_t token)
{
    std::lock_guard lock(g_mutex);
    for (auto &entry : g_entries)
    {
        if (entry.token != token)
        {
            continue;
        }
        logger::info("InputHost detached: module={} token={}", entry.moduleName, token);
        entry = Entry{};
        g_anyAttached.store(UsedSlotsLocked() != 0, std::memory_order_release);
        return;
    }
}

void Tick(const std::uint32_t token, const std::int32_t focused, const std::int32_t caretX, const std::int32_t caretY)
{
    std::lock_guard lock(g_mutex);
    Entry          *entry = FindLocked(token);
    if (entry == nullptr)
    {
        return;
    }
    entry->lastTickMs      = GetTickCount64();
    entry->caretX          = caretX;
    entry->caretY          = caretY;
    const bool nowFocused  = focused != 0;
    if (nowFocused != entry->focused)
    {
        logger::info("InputHost {}: focused {}", entry->moduleName, nowFocused ? "gained" : "lost");
        entry->focused = nowFocused;
        if (entry->callbacks.focusChanged != nullptr)
        {
            // Same thread the host ticks from: its own render path.
            entry->callbacks.focusChanged(entry->callbacks.user, focused);
        }
    }
}

void Refresh(const std::uint32_t token, const std::uint32_t caps)
{
    std::lock_guard lock(g_mutex);
    if (Entry *entry = FindLocked(token); entry != nullptr)
    {
        entry->caps = caps;
    }
}

auto RouteText(std::wstring_view text) -> bool
{
    if (text.empty() || !g_anyAttached.load(std::memory_order_acquire))
    {
        return false;
    }
    std::lock_guard     lock(g_mutex);
    const std::uint64_t now = GetTickCount64();
    for (const auto &entry : g_entries)
    {
        if (entry.token == 0)
        {
            continue;
        }
        const bool alive = HostRegistryLogic::IsAlive(now, entry.lastTickMs, ModuleStillLoaded(entry.moduleName));
        if (!HostRegistryLogic::WantsCommit(entry.caps, entry.focused, alive))
        {
            continue;
        }
        if (g_pending.size() >= MAX_PENDING_TEXTS)
        {
            logger::warn("InputHost {}: commit queue full, dropping the oldest committed text", entry.moduleName);
            g_pending.pop_front();
        }
        g_pending.emplace_back(text);
        logger::debug("InputHost {}: queued {} committed unit(s)", entry.moduleName, text.size());
        return true;
    }
    return false;
}

void DrainPending()
{
    std::deque<std::wstring> ready;
    {
        std::lock_guard lock(g_mutex);
        if (g_pending.empty())
        {
            return;
        }
        ready.swap(g_pending);
    }
    for (const auto &text : ready)
    {
        SimpleIMEHostCallbacks callback{};
        {
            std::lock_guard     lock(g_mutex);
            const std::uint64_t now    = GetTickCount64();
            Entry              *target = nullptr;
            for (auto &entry : g_entries)
            {
                if (entry.token == 0)
                {
                    continue;
                }
                const bool alive = HostRegistryLogic::IsAlive(now, entry.lastTickMs, ModuleStillLoaded(entry.moduleName));
                if (HostRegistryLogic::WantsCommit(entry.caps, entry.focused, alive))
                {
                    target = &entry;
                    break;
                }
            }
            if (target == nullptr)
            {
                // Focus was lost (or the host died) between RouteText and this drain.
                logger::debug("InputHost: dropping committed text, no host wants it any more");
                continue;
            }
            callback = target->callbacks;
        }
        // Outside the lock: the callback may re-enter Tick or Refresh.
        if (callback.commit != nullptr)
        {
            callback.commit(callback.user, text.c_str(), static_cast<std::uint32_t>(text.size()));
        }
    }
}

auto AnyFocusedHost() -> bool
{
    std::lock_guard     lock(g_mutex);
    const std::uint64_t now = GetTickCount64();
    for (const auto &entry : g_entries)
    {
        if (entry.token == 0 || !entry.focused)
        {
            continue;
        }
        if (HostRegistryLogic::IsAlive(now, entry.lastTickMs, ModuleStillLoaded(entry.moduleName)))
        {
            return true;
        }
    }
    return false;
}

auto DeclaresTextEntryOwnership(const std::string &moduleLeaf) -> bool
{
    std::lock_guard lock(g_mutex);
    const Entry    *entry = MatchModuleLocked(moduleLeaf);
    return entry != nullptr && HostRegistryLogic::DeclaresTextEntryOwnership(entry->caps);
}

auto DeclaredChannel(const std::string &moduleLeaf, int &channelOut) -> bool
{
    std::lock_guard lock(g_mutex);
    const Entry    *entry = MatchModuleLocked(moduleLeaf);
    if (entry == nullptr)
    {
        return false;
    }
    channelOut = static_cast<int>(HostRegistryLogic::ChannelForHost(entry->caps));
    return true;
}

auto FocusedCaret(std::int32_t &x, std::int32_t &y) -> bool
{
    std::lock_guard     lock(g_mutex);
    const std::uint64_t now = GetTickCount64();
    for (const auto &entry : g_entries)
    {
        if (entry.token == 0 || !entry.focused)
        {
            continue;
        }
        if ((entry.caps & HostRegistryLogic::CAP_PROVIDES_CARET) == 0)
        {
            continue;
        }
        if (!HostRegistryLogic::IsAlive(now, entry.lastTickMs, ModuleStillLoaded(entry.moduleName)))
        {
            continue;
        }
        if (entry.caretX == 0 && entry.caretY == 0)
        {
            return false; // declared the capability but never reported a position
        }
        x = entry.caretX;
        y = entry.caretY;
        return true;
    }
    return false;
}

auto DiagnosticsLine() -> std::string
{
    std::lock_guard     lock(g_mutex);
    const std::uint64_t now      = GetTickCount64();
    std::size_t         attached = 0;
    for (const auto &entry : g_entries)
    {
        if (entry.token == 0)
        {
            continue;
        }
        ++attached;
        const bool alive = HostRegistryLogic::IsAlive(now, entry.lastTickMs, ModuleStillLoaded(entry.moduleName));
        if (alive && entry.focused)
        {
            return std::format("InputHost: {} attached, focused {} caps={:#x}", attached, entry.moduleName, entry.caps);
        }
    }
    if (attached == 0)
    {
        return "InputHost: none";
    }
    return std::format("InputHost: {} attached, none focused", attached);
}

namespace
{
const SimpleIMEHostApi g_api{
    static_cast<std::uint32_t>(sizeof(SimpleIMEHostApi)),
    HostRegistryLogic::API_VERSION,
    [](const SimpleIMEHostDesc *desc) -> std::uint32_t { return Attach(desc); },
    [](const std::uint32_t token) { Detach(token); },
    [](const std::uint32_t token, const std::int32_t focused, const std::int32_t x, const std::int32_t y) { Tick(token, focused, x, y); },
    [](const std::uint32_t token, const std::uint32_t caps) { Refresh(token, caps); },
};
} // namespace

auto Api(const std::uint32_t requestedVersion) -> const SimpleIMEHostApi *
{
    if (requestedVersion == 0 || requestedVersion > HostRegistryLogic::API_VERSION)
    {
        logger::warn("InputHost: caller requested contract v{}, this build implements v{}", requestedVersion,
                     HostRegistryLogic::API_VERSION);
        return nullptr;
    }
    return &g_api;
}
} // namespace Hooks::HostRegistry
