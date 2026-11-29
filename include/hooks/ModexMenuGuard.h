#pragma once

#include <string_view>

namespace Hooks::ModexMenuGuard
{
/// Modex's single IMenu. Its ImGui IO receives Escape through Scaleform key
/// events; that path is kept local because ImGui's InputText reverts the focused
/// buffer to its pre-edit text. Its ProcessMessage also handles a "Cancel" user
/// event, but UIManager::PopWindow is gated on ImGuiIO::WantCaptureKeyboard, so
/// it cannot leave an active InputText. The guard clears Modex's active ImGui ID
/// directly instead, preserving the buffer; the Cancel event remains a fallback.
inline constexpr std::string_view MenuName = "ModexGUIMenu";

/// Game thread, once per frame (ImeMenu::PostDisplay) and on menu open/close:
/// refresh the open flag and install the ProcessMessage guard when Modex appears.
void Refresh();

/// Restore the patched vtable slot before the plugin unloads.
void Uninstall();

/// Game thread: whether Modex currently owns a text entry (AllowTextInput count).
/// This is the lifetime of the ImGui field, wider than the IME session itself.
[[nodiscard]] auto IsTextEntryActive() -> bool;

/// Any thread: whether SimpleIME's IME currently owns a focused Modex field.
[[nodiscard]] auto IsImeSessionActive() -> bool;

/// Remember that the physical Escape press is being consumed by SimpleIME, so
/// queued GFx Escape key events cannot reach Modex's ImGui InputText.
void NoteEscapePressed();
void NoteEscapeReleased();

/// Record that Escape asked Modex to leave its text field. On the next game
/// frame the guard clears the active ImGui ID in Modex's own context, ending
/// the edit without ImGui's Escape buffer revert; Modex then releases its
/// AllowTextInput claim and the IME closes normally.
void RequestEscapeLeave();
} // namespace Hooks::ModexMenuGuard
