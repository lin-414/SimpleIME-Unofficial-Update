//
// Pure logic for the engine-echo arbitration (see InputDispatchHook and
// DrainPendingCommittedText).
//
// The engine generates a RE::CharEvent from the physical keyboard before any
// IME consumes the key, so every printable key the IME handles also exists once
// in the engine's input queue. Meanwhile the committed text is itself pushed
// into that same queue as CharEvents (DrainPendingCommittedText), because a host
// that reads RE::InputEvents cannot be reached any other way.
//
// At the dispatch hook the two are indistinguishable by shape, so the injected
// ones are registered here when they are pushed and consumed when the batch
// arrives: what is left is an engine echo of a key the IME already handled and
// is zeroed. Everything is game-thread, hence no locking.
//
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Ime::CharDelivery
{
/// CharEvents a host would turn into visible text. Control characters are
/// excluded on purpose: ImGui's InputText ignores them, and the composition
/// Enter is already handled as a ButtonEvent (NeutralizeCompositionCommitKey).
[[nodiscard]] constexpr auto IsVisibleCharCode(const std::uint32_t code) -> bool
{
    return code >= 0x20U && code != 0x7FU;
}

/// FIFO of the code points we pushed into the engine queue ourselves. Order is
/// preserved because the engine drains that queue in order, so a repeated
/// letter ("aa") still matches one-for-one.
class InjectedCharEcho
{
public:
    static constexpr std::size_t CAPACITY = 128;

    /// Register one code point pushed into the engine queue. A full ring drops
    /// the OLDEST entry: a batch that never arrives (paused game, menu that
    /// stops polling) must not block every later commit from being delivered.
    constexpr void Note(const std::uint32_t codePoint)
    {
        if (m_count == CAPACITY)
        {
            m_head = (m_head + 1) % CAPACITY;
            --m_count;
        }
        m_ring[(m_head + m_count) % CAPACITY] = codePoint;
        ++m_count;
    }

    /// Consume a matching entry. On a hit, every entry up to and including the
    /// match is dropped: those belong to commits the engine already consumed
    /// (or swallowed when its ring was full), and keeping them would make a
    /// later echo of the same letter look injected.
    constexpr auto Take(const std::uint32_t codePoint) -> bool
    {
        for (std::size_t i = 0; m_count != 0 && i < m_count; ++i)
        {
            const auto index = (m_head + i) % CAPACITY;
            if (m_ring[index] == codePoint)
            {
                m_count -= (i + 1);
                m_head = (m_head + i + 1) % CAPACITY;
                return true;
            }
        }
        return false;
    }

    constexpr void Clear()
    {
        m_head  = 0;
        m_count = 0;
    }

    [[nodiscard]] constexpr auto Empty() const -> bool { return m_count == 0; }

    [[nodiscard]] constexpr auto Size() const -> std::size_t { return m_count; }

private:
    std::array<std::uint32_t, CAPACITY> m_ring{};
    std::size_t                         m_head{0};
    std::size_t                         m_count{0};
};

/// What the dispatch hook must do with one visible CharEvent.
enum class CharEchoAction : std::uint8_t
{
    Keep,        ///< ours (registered when pushed) — the host must receive it
    Neutralize,  ///< an engine echo of a key the IME already handled
    PassThrough, ///< the IME does not own the keyboard; touch nothing
};

[[nodiscard]] constexpr auto DecideCharEcho(const bool ownsKeyboard, const bool injected) -> CharEchoAction
{
    if (!ownsKeyboard)
    {
        return CharEchoAction::PassThrough;
    }
    return injected ? CharEchoAction::Keep : CharEchoAction::Neutralize;
}
} // namespace Ime::CharDelivery
