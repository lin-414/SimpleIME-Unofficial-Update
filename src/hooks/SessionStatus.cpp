#include "hooks/SessionStatus.h"

#include "log.h"

#include <Windows.h>

#include <mutex>

namespace Hooks::SessionStatus
{
namespace
{
std::mutex g_mutex;

struct Record
{
    SessionStatusLogic::Owner     owner{SessionStatusLogic::Owner::None};
    SessionStatusLogic::EndReason lastEnd{SessionStatusLogic::EndReason::None};
    std::uint64_t                 activeSince{0};
    std::uint64_t                 lastBeat{0};
};

Record g_record;
} // namespace

void Acquire(const SessionStatusLogic::Owner owner)
{
    std::lock_guard lock(g_mutex);
    const std::uint64_t now = GetTickCount64();
    if (SessionStatusLogic::ShouldRestart(g_record.owner, owner))
    {
        if (g_record.owner != SessionStatusLogic::Owner::None)
        {
            logger::info("Session handed over: {} -> {} (previous start {} ms ago)", SessionStatusLogic::OwnerText(g_record.owner),
                         SessionStatusLogic::OwnerText(owner), now - g_record.activeSince);
        }
        g_record.owner       = owner;
        g_record.activeSince = now;
    }
    g_record.lastBeat = now;
}

void Beat(const SessionStatusLogic::Owner owner)
{
    std::lock_guard lock(g_mutex);
    if (!SessionStatusLogic::AcceptsBeat(g_record.owner, owner))
    {
        return;
    }
    g_record.lastBeat = GetTickCount64();
}

void Release(const SessionStatusLogic::Owner owner, const SessionStatusLogic::EndReason reason)
{
    std::lock_guard lock(g_mutex);
    if (g_record.owner == SessionStatusLogic::Owner::None || g_record.owner != owner)
    {
        return; // a stale release from a previous owner changes nothing
    }
    const std::uint64_t now = GetTickCount64();
    logger::info("Session ended: {} ({}) after {} ms", SessionStatusLogic::OwnerText(owner),
                 SessionStatusLogic::EndReasonText(reason), now - g_record.activeSince);
    g_record.owner       = SessionStatusLogic::Owner::None;
    g_record.activeSince = 0;
    g_record.lastBeat    = 0;
    g_record.lastEnd     = reason;
}

auto Get(Snapshot &out) -> bool
{
    std::lock_guard lock(g_mutex);
    out.owner  = g_record.owner;
    out.lastEnd = g_record.lastEnd;
    if (g_record.owner == SessionStatusLogic::Owner::None || g_record.activeSince == 0)
    {
        out.activeMs  = 0;
        out.beatAgeMs = 0;
        return false;
    }
    const std::uint64_t now = GetTickCount64();
    out.activeMs  = now - g_record.activeSince;
    out.beatAgeMs = g_record.lastBeat != 0 ? now - g_record.lastBeat : out.activeMs;
    return true;
}
} // namespace Hooks::SessionStatus
