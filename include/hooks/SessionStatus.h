//
// Process-wide record of the active text session (which bridge holds the
// keyboard, how long, how fresh). Feeds the diagnostics clipboard; it never
// drives a decision.
//
#pragma once

#include "hooks/SessionStatusLogic.h"

#include <cstdint>

namespace Hooks::SessionStatus
{
struct Snapshot
{
    SessionStatusLogic::Owner     owner{SessionStatusLogic::Owner::None};
    SessionStatusLogic::EndReason lastEnd{SessionStatusLogic::EndReason::None};
    std::uint64_t                 activeMs{0};  ///< 0 when no session is active
    std::uint64_t                 beatAgeMs{0}; ///< since the last heartbeat of the active owner
};

void Acquire(SessionStatusLogic::Owner owner);
void Beat(SessionStatusLogic::Owner owner);
void Release(SessionStatusLogic::Owner owner, SessionStatusLogic::EndReason reason);

/// Any thread. Returns true while a session is active (activeMs > 0).
[[nodiscard]] auto Get(Snapshot &out) -> bool;
} // namespace Hooks::SessionStatus
