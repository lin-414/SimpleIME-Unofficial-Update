//
// Headless tests for the shared candidate-label split (CandidateLabels.h), the one
// place the digit is separated from the word for both renderers.
//
#include "ime/CandidateLabels.h"

#include <gtest/gtest.h>

using namespace Ime::CandidateLabels;

TEST(CandidateLabelsSplit, separates_a_numbered_label)
{
    const auto split = SplitNumber("1. 轻甲");
    EXPECT_EQ(split.number, "1");
    EXPECT_EQ(split.word, "轻甲");
}

TEST(CandidateLabelsSplit, keeps_a_label_without_a_number_whole)
{
    const auto split = SplitNumber("爱丽丝");
    EXPECT_TRUE(split.number.empty());
    EXPECT_EQ(split.word, "爱丽丝");
}

TEST(CandidateLabelsSplit, keeps_a_trailing_space_word)
{
    // The IME writes the separator itself; the word may legitimately be empty.
    const auto split = SplitNumber("12. ");
    EXPECT_EQ(split.number, "12");
    EXPECT_TRUE(split.word.empty());
}

TEST(CandidateLabelsSplit, only_the_first_separator_counts)
{
    // A word that itself contains ". " keeps it: the split is prefix-only.
    const auto split = SplitNumber("3. v1. 2");
    EXPECT_EQ(split.number, "3");
    EXPECT_EQ(split.word, "v1. 2");
}

TEST(CandidateLabelsSplit, handles_empty_input)
{
    const auto split = SplitNumber("");
    EXPECT_TRUE(split.number.empty());
    EXPECT_TRUE(split.word.empty());
}
