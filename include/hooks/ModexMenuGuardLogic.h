#pragma once

#include <atomic>
#include <cstdint>

// Pure decision logic for the Modex IMenu guard, extracted so it can be tested
// without SKSE / Windows headers (the .cpp owns the vtable hook).
namespace Hooks::ModexMenuGuardLogic
{
/// A GFx `Escape` key message can be delivered a frame or two after the
/// physical key press that already ended SimpleIME's text session. Keep such
/// stale key events local until the release tail has passed; a fresh, ordinary
/// Escape press clears the fence immediately so Modex can still act on it.
class EscapeFence
{
public:
    static constexpr std::uint64_t kConsumedHoldMs = 2000;
    static constexpr std::uint64_t kReleaseHoldMs  = 100;

    void Observe(const bool up, const bool consumed, const std::uint64_t now) noexcept
    {
        if (!up)
        {
            m_until.store(consumed ? now + kConsumedHoldMs : 0, std::memory_order_release);
            return;
        }
        if (m_until.load(std::memory_order_acquire) != 0)
        {
            m_until.store(now + kReleaseHoldMs, std::memory_order_release);
        }
    }

    [[nodiscard]] auto Blocks(const std::uint64_t now) const noexcept -> bool { return now < m_until.load(std::memory_order_acquire); }

    void Clear() noexcept { m_until.store(0, std::memory_order_release); }

private:
    std::atomic<std::uint64_t> m_until{0};
};

/// Whether one Modex menu message must stay local while a text entry is live
/// (or its Escape tail is still open). Only the GFx Escape key shape is
/// swallowed: it is what makes ImGui's InputText revert the buffer. The
/// `Cancel` user event is deliberately passed through, because that is the
/// path Modex uses to leave the input/window state; swallowing it made ESC a
/// no-op after the first fix.
[[nodiscard]] inline auto ShouldSwallowMessage(
    const bool textEntryActive, const bool fenceActive, const bool /*isCancelUserEvent*/, const bool isEscapeKeyEvent
) noexcept -> bool
{
    if (!textEntryActive && !fenceActive)
    {
        return false;
    }
    return isEscapeKeyEvent;
}
} // namespace Hooks::ModexMenuGuardLogic
