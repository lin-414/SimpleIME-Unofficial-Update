#include "utils/CharEchoRegistry.h"

#include "utils/CharEchoLogic.h"

namespace Ime::Skyrim
{
namespace
{
/// Both the producer (ImeMenu::PostDisplay -> DrainPendingCommittedText) and the
/// consumer (the input dispatch thunk) run on the game thread: the commits are
/// drained per frame on that thread, and the batch the engine polled is
/// dispatched on it too. A mutex here would only add a lock to a per-frame path
/// that is already single-threaded.
Ime::CharDelivery::InjectedCharEcho g_injected;
} // namespace

void NoteInjectedChar(const std::uint32_t codePoint)
{
    g_injected.Note(codePoint);
}

auto TakeInjectedChar(const std::uint32_t codePoint) -> bool
{
    return g_injected.Take(codePoint);
}

void ClearInjectedChars()
{
    g_injected.Clear();
}

auto HasInjectedChars() -> bool
{
    return !g_injected.Empty();
}
} // namespace Ime::Skyrim
