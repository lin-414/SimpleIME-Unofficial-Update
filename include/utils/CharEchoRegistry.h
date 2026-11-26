//
// Game-thread registry of the code points SimpleIME pushed into the engine's
// own input queue. Declared separately from CharEchoLogic.h so the producer
// (DrainPendingCommittedText, Utils.cpp) and the consumer (the input dispatch
// thunk) share one instance without pulling Windows/SKSE headers into the
// headless test build.
//
#pragma once

#include <cstdint>

namespace Ime::Skyrim
{
/// DrainPendingCommittedText: one call per code point handed to
/// BSInputEventQueue::AddCharEvent. Game thread only.
void NoteInjectedChar(std::uint32_t codePoint);

/// Input dispatch hook: consume the matching registration. False means the
/// event is an engine echo of a key the IME already handled. Game thread only.
[[nodiscard]] auto TakeInjectedChar(std::uint32_t codePoint) -> bool;

/// The IME no longer owns the keyboard: the registrations can never be matched
/// any more, and a stale one would let a later physical keystroke through.
void ClearInjectedChars();

/// Cheap enough to call every batch; lets the dispatch filter skip the walk
/// when no commit is in flight.
[[nodiscard]] auto HasInjectedChars() -> bool;
} // namespace Ime::Skyrim
