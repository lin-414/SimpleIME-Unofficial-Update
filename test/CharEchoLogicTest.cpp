//
// Headless tests for the engine-echo arbitration (CharEchoLogic.h): the FIFO
// that remembers which code points SimpleIME pushed into the engine's own input
// queue, and the per-event decision the dispatch hook derives from it.
//
#include "utils/CharEchoLogic.h"

#include <gtest/gtest.h>

using namespace Ime::CharDelivery;

TEST(CharEchoVisibleCode, rejects_control_characters)
{
    EXPECT_FALSE(IsVisibleCharCode(0x00));
    EXPECT_FALSE(IsVisibleCharCode(0x08)); // backspace
    EXPECT_FALSE(IsVisibleCharCode(0x0D)); // enter
    EXPECT_FALSE(IsVisibleCharCode(0x1B)); // escape
    EXPECT_FALSE(IsVisibleCharCode(0x1F));
    EXPECT_FALSE(IsVisibleCharCode(0x7F)); // delete
    EXPECT_TRUE(IsVisibleCharCode(0x20));  // space
    EXPECT_TRUE(IsVisibleCharCode(L'a'));
    EXPECT_TRUE(IsVisibleCharCode(0x4E2D)); // 中
    EXPECT_TRUE(IsVisibleCharCode(0x1F600)); // emoji (supplementary plane)
}

TEST(CharEchoDecision, only_an_owning_ime_judges)
{
    // Not in a text field: the batch must reach the game untouched.
    EXPECT_EQ(DecideCharEcho(false, false), CharEchoAction::PassThrough);
    EXPECT_EQ(DecideCharEcho(false, true), CharEchoAction::PassThrough);
    // Owning the keyboard: an unregistered printable event is an echo.
    EXPECT_EQ(DecideCharEcho(true, false), CharEchoAction::Neutralize);
    // ...and a registered one is the commit we pushed ourselves.
    EXPECT_EQ(DecideCharEcho(true, true), CharEchoAction::Keep);
}

TEST(CharEchoRegistry, consumes_a_registration_once)
{
    InjectedCharEcho echo;
    EXPECT_TRUE(echo.Empty());

    echo.Note(L'a');
    EXPECT_EQ(echo.Size(), 1U);
    EXPECT_TRUE(echo.Take(L'a'));
    // The second look at the same letter is an engine echo, not our commit.
    EXPECT_FALSE(echo.Take(L'a'));
    EXPECT_TRUE(echo.Empty());
}

TEST(CharEchoRegistry, preserves_order_for_repeated_characters)
{
    InjectedCharEcho echo;
    echo.Note(L'a');
    echo.Note(L'a');
    echo.Note(0x4E2D);

    EXPECT_TRUE(echo.Take(L'a'));
    EXPECT_TRUE(echo.Take(L'a'));
    EXPECT_TRUE(echo.Take(0x4E2D));
    EXPECT_FALSE(echo.Take(L'a'));
}

TEST(CharEchoRegistry, a_hit_drops_the_entries_before_it)
{
    // The engine may swallow a batch (paused game) or a host may stop polling,
    // so an older registration can never be matched; it must not survive to
    // swallow a later physical keystroke of the same letter.
    InjectedCharEcho echo;
    echo.Note(L'x');
    echo.Note(L'y');

    EXPECT_TRUE(echo.Take(L'y'));
    EXPECT_TRUE(echo.Empty());
    EXPECT_FALSE(echo.Take(L'x'));
}

TEST(CharEchoRegistry, a_miss_changes_nothing)
{
    InjectedCharEcho echo;
    echo.Note(0x4E2D);

    EXPECT_FALSE(echo.Take(L'a'));
    EXPECT_EQ(echo.Size(), 1U);
    EXPECT_TRUE(echo.Take(0x4E2D));
}

TEST(CharEchoRegistry, a_full_ring_drops_the_oldest_entry)
{
    InjectedCharEcho echo;
    for (std::size_t i = 0; i < InjectedCharEcho::CAPACITY; ++i)
    {
        echo.Note(static_cast<std::uint32_t>(0x4E00U + i));
    }
    EXPECT_EQ(echo.Size(), InjectedCharEcho::CAPACITY);

    echo.Note(0x9F98); // one past full: the first entry goes
    EXPECT_EQ(echo.Size(), InjectedCharEcho::CAPACITY);
    EXPECT_FALSE(echo.Take(0x4E00));
    EXPECT_TRUE(echo.Take(0x4E01));
    EXPECT_TRUE(echo.Take(0x9F98));
}

TEST(CharEchoRegistry, clear_forgets_everything)
{
    InjectedCharEcho echo;
    echo.Note(L'a');
    echo.Note(L'b');
    echo.Clear();
    EXPECT_TRUE(echo.Empty());
    EXPECT_FALSE(echo.Take(L'a'));
}
