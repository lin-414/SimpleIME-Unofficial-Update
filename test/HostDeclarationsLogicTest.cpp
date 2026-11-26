//
// Headless tests for hosts.toml decisions (HostDeclarationsLogic.h): channel words,
// case-insensitive module matching, and first-row-wins lookup.
//
#include "hooks/HostDeclarationsLogic.h"

#include <gtest/gtest.h>

using namespace Hooks::HostDeclarationsLogic;

TEST(HostDeclarationsChannel, accepts_the_documented_words)
{
    int channel = 0;
    EXPECT_TRUE(ParseChannel("engine", channel));
    EXPECT_EQ(channel, 0);
    EXPECT_TRUE(ParseChannel("Engine-Events", channel));
    EXPECT_EQ(channel, 0);
    EXPECT_TRUE(ParseChannel("QUEUE", channel));
    EXPECT_EQ(channel, 0);
    EXPECT_TRUE(ParseChannel("gfx", channel));
    EXPECT_EQ(channel, 1);
    EXPECT_TRUE(ParseChannel("Scaleform", channel));
    EXPECT_EQ(channel, 1);
    // Empty means "not stated", not "engine".
    EXPECT_TRUE(ParseChannel("", channel));
    EXPECT_EQ(channel, -1);
}

TEST(HostDeclarationsChannel, rejects_unknown_words)
{
    int channel = 0;
    EXPECT_FALSE(ParseChannel("flash", channel));
    EXPECT_FALSE(ParseChannel("scaleform2", channel));
    EXPECT_FALSE(ParseChannel("0", channel));
}

TEST(HostDeclarationsFind, matches_module_names_case_insensitively)
{
    const std::vector<Entry> entries = {
        {"quickslot.dll", 0, 1},
        {"MyUi.dll", -1, -1},
    };
    const auto *found = Find(entries, "QUICKSLOT.DLL");
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found->channel, 0);
    EXPECT_EQ(found->ownsTextEntry, 1);

    const auto *second = Find(entries, "myui.dll");
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(second->channel, -1);

    EXPECT_EQ(Find(entries, "tailor.dll"), nullptr);
}

TEST(HostDeclarationsFind, first_row_wins)
{
    const std::vector<Entry> entries = {
        {"dup.dll", 1, 0},
        {"dup.dll", 0, 1},
    };
    const auto *found = Find(entries, "dup.dll");
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found->channel, 1);
    EXPECT_EQ(found->ownsTextEntry, 0);
}


TEST(HostDeclarationsLine, parses_rows_and_ignores_noise)
{
    Entry entry;

    EXPECT_EQ(ParseLine("", entry), LineVerdict::Blank);
    EXPECT_EQ(ParseLine("   ", entry), LineVerdict::Blank);
    EXPECT_EQ(ParseLine("# comment", entry), LineVerdict::Comment);

    EXPECT_EQ(ParseLine("QuickSlot.dll | engine | true", entry), LineVerdict::Ok);
    EXPECT_EQ(entry.moduleLeaf, "quickslot.dll");
    EXPECT_EQ(entry.channel, 0);
    EXPECT_EQ(entry.ownsTextEntry, 1);

    // Channel-only row: ownership stays unstated.
    Entry partial;
    EXPECT_EQ(ParseLine("myui.dll|gfx", partial), LineVerdict::Ok);
    EXPECT_EQ(partial.channel, 1);
    EXPECT_EQ(partial.ownsTextEntry, -1);

    // Module-only row.
    Entry moduleOnly;
    EXPECT_EQ(ParseLine("tailor.dll", moduleOnly), LineVerdict::Ok);
    EXPECT_EQ(moduleOnly.channel, -1);
    EXPECT_EQ(moduleOnly.ownsTextEntry, -1);
}

TEST(HostDeclarationsLine, rejects_bad_rows)
{
    Entry entry;
    EXPECT_EQ(ParseLine("| engine | true", entry), LineVerdict::Invalid);
    EXPECT_EQ(ParseLine("mod.dll | flash |", entry), LineVerdict::Invalid);
    EXPECT_EQ(ParseLine("mod.dll | engine | maybe", entry), LineVerdict::Invalid);
}

TEST(HostDeclarationsEquals, compares_only_same_length_ascii)
{
    EXPECT_TRUE(EqualsIgnoreCase("abc", "ABC"));
    EXPECT_FALSE(EqualsIgnoreCase("abc", "abcd"));
    EXPECT_FALSE(EqualsIgnoreCase("abc", "abd"));
    EXPECT_TRUE(EqualsIgnoreCase("", ""));
}
