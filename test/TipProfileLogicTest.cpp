//
// Headless tests for the TIP capability table (TipProfileLogic.h).
//
#include "ime/TipProfileLogic.h"

#include <gtest/gtest.h>

using namespace Ime::TipProfiles;

TEST(TipProfileBuiltin, finds_the_confirmed_entry)
{
    const auto *entry = FindBuiltin("{81D4E9C9-1D3B-41BC-9E6C-4B40BF79E35E}");
    ASSERT_NE(entry, nullptr);
    EXPECT_STREQ(entry->name, "Microsoft Pinyin");
    // Microsoft Pinyin publishes its own conversion mode, so the composition
    // inference must stand down for it.
    EXPECT_FALSE(entry->caps.inferFromComposition);
    EXPECT_FALSE(entry->caps.nativeFullShapeOnKana);
}

TEST(TipProfileInference, a_declared_tip_can_only_narrow_the_language_gate)
{
    const Capabilities publishing{.inferFromComposition = false};
    const Capabilities inferring{.inferFromComposition = true};
    // The language gate says no (a Chinese TIP): nothing a declaration says can
    // turn the inference back on. This is the 3.4.0/3.4.1 regression — a declared
    // Microsoft Pinyin ran the ASCII-is-English inference over a live pinyin
    // composition and the language bar flipped to 英 while the user typed Chinese.
    EXPECT_FALSE(ShouldInferFromComposition(false, true, inferring));
    EXPECT_FALSE(ShouldInferFromComposition(false, false, inferring));
    // The language gate says yes (Japanese): the declaration still decides.
    EXPECT_TRUE(ShouldInferFromComposition(true, true, inferring));
    EXPECT_FALSE(ShouldInferFromComposition(true, true, publishing));
    // Unknown TIPs keep the language gate alone, exactly as before the table.
    EXPECT_TRUE(ShouldInferFromComposition(true, false, publishing));
    EXPECT_FALSE(ShouldInferFromComposition(false, false, publishing));
}

TEST(TipProfileBuiltin, matches_case_insensitively_and_rejects_unknowns)
{
    const auto *lower = FindBuiltin("{81d4e9c9-1d3b-41bc-9e6c-4b40bf79e35e}");
    ASSERT_NE(lower, nullptr);
    EXPECT_EQ(FindBuiltin("{A3F4CDED-B1E9-41EE-9CA6-35E440B2B8C2}"), nullptr);
    EXPECT_EQ(FindBuiltin(""), nullptr);
}

TEST(TipProfileLine, parses_a_full_row)
{
    Entry entry;
    EXPECT_EQ(ParseLine("{A3F4CDED-B1E9-41EE-9CA6-35E440B2B8C2} | no | no | no | Google Japanese", entry),
              LineVerdict::Ok);
    EXPECT_EQ(entry.clsid, "{A3F4CDED-B1E9-41EE-9CA6-35E440B2B8C2}");
    EXPECT_FALSE(entry.caps.inferFromComposition);
    EXPECT_FALSE(entry.caps.nativeFullShapeOnKana);
    EXPECT_FALSE(entry.caps.compositionLessInsert);
    EXPECT_EQ(entry.name, "Google Japanese");
}

TEST(TipProfileLine, defaults_the_unstated_fields)
{
    Entry entry;
    EXPECT_EQ(ParseLine("{X}", entry), LineVerdict::Ok);
    EXPECT_EQ(entry.clsid, "{X}");
    EXPECT_TRUE(entry.caps.inferFromComposition);
    EXPECT_TRUE(entry.caps.nativeFullShapeOnKana);
    EXPECT_FALSE(entry.caps.compositionLessInsert);
}

TEST(TipProfileLine, ignores_comments_and_blanks_and_rejects_garbage)
{
    Entry entry;
    EXPECT_EQ(ParseLine("", entry), LineVerdict::Blank);
    EXPECT_EQ(ParseLine("   ", entry), LineVerdict::Blank);
    EXPECT_EQ(ParseLine("# note", entry), LineVerdict::Comment);
    EXPECT_EQ(ParseLine("| yes", entry), LineVerdict::Invalid);
    EXPECT_EQ(ParseLine("{X} | maybe", entry), LineVerdict::Invalid);
    EXPECT_EQ(ParseLine("{X} | yes | maybe", entry), LineVerdict::Invalid);
}
