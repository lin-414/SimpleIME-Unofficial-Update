//
// Registry of self-drawn text hosts attached through the public InputHost
// contract (include/sdk/SimpleIMEContract.h).
//
// The registry owns everything the host used to have to guess at: which surface
// currently has a text field, whether it can receive committed text, and whether
// it is still alive. Callbacks never run on the IME thread - the composition ends
// there, so text is queued and delivered from the per-frame game-thread drain
// (ImeMenu::PostDisplay), the same discipline the engine-queue route uses.
//
#pragma once

#include "hooks/HostRegistryLogic.h"
#include "sdk/SimpleIMEContract.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace Hooks::HostRegistry
{
/// Latch the registry at plugin load (logs the contract revision once).
/// Nothing is detected here: hosts announce themselves.
void Initialize();

// ---- host -> SimpleIME (the exported API forwards straight here) ----------

/// >0 token on success; 0 refused. `desc` must stay valid for the duration of
/// the call only: the string it points at is copied.
auto Attach(const SimpleIMEHostDesc *desc) -> std::uint32_t;
/// Idempotent; a token from another build, or an already-detached one, is ignored.
void Detach(std::uint32_t token);
/// Announce focus state and caret rectangle (screen pixels; 0,0 = unknown).
/// Called by the host from its own render path (game thread).
void Tick(std::uint32_t token, std::int32_t focused, std::int32_t caretX, std::int32_t caretY);
/// Replace the capability bits of a live attachment.
void Refresh(std::uint32_t token, std::uint32_t caps);

// ---- SimpleIME -> host ---------------------------------------------------

/// IME thread: queue committed UTF-16 text for the focused host. Returns false
/// when no host wants it, so the caller falls through to the engine routes.
auto RouteText(std::wstring_view text) -> bool;

/// Game thread, every frame (ImeMenu::PostDisplay): hand queued text to the
/// host commit callback.
void DrainPending();

/// Any thread: is some attached host presenting a focused text field? Used by
/// the diagnostics line today; the lease work (T6) will consume it too.
[[nodiscard]] auto AnyFocusedHost() -> bool;

/// Does an attached host whose module name matches declare
/// SIMPLEIME_HOST_CAP_OWNS_TEXT_ENTRY? Ignored focus and liveness on purpose: the
/// counter it leaks outlives the host, so the answer must survive host death.
[[nodiscard]] auto DeclaresTextEntryOwnership(const std::string &moduleLeaf) -> bool;

/// The channel a matching host declared. False when no attached host matches.
[[nodiscard]] auto DeclaredChannel(const std::string &moduleLeaf, int &channelOut) -> bool;

/// Render-thread read of the focused host caret rectangle, if it declared
/// SIMPLEIME_HOST_CAP_PROVIDES_CARET and reported one.
[[nodiscard]] auto FocusedCaret(std::int32_t &x, std::int32_t &y) -> bool;

/// One line for the settings window diagnostics clipboard, e.g.
/// InputHost: 1 attached, focused MyUi.dll caps=0x3.
[[nodiscard]] auto DiagnosticsLine() -> std::string;

/// The exported table, or nullptr when the caller asks for a revision this
/// build does not implement.
[[nodiscard]] auto Api(std::uint32_t requestedVersion) -> const SimpleIMEHostApi *;
} // namespace Hooks::HostRegistry
