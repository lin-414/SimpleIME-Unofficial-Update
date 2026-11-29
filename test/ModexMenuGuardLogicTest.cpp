// Headless tests for the Modex guard's pure decision logic.
#include "hooks/ModexMenuGuardLogic.h"

#include <gtest/gtest.h>

using namespace Hooks::ModexMenuGuardLogic;

TEST(ModexMenuGuardLogic, escape_fence_holds_a_consumed_press_through_release)
{
    EscapeFence fence;
    EXPECT_FALSE(fence.Blocks(0));
    fence.Observe(false, true, 1000); // consumed Escape key-down
    EXPECT_TRUE(fence.Blocks(1000));
    EXPECT_TRUE(fence.Blocks(2999));
    EXPECT_FALSE(fence.Blocks(3000));

    fence.Observe(true, true, 1500); // paired key-up extends the tail by 100 ms
    EXPECT_TRUE(fence.Blocks(1550));
    EXPECT_FALSE(fence.Blocks(1600));
}

TEST(ModexMenuGuardLogic, escape_fence_clears_on_a_fresh_ordinary_press)
{
    EscapeFence fence;
    fence.Observe(false, true, 1000);
    EXPECT_TRUE(fence.Blocks(1200));
    fence.Observe(false, false, 1300); // a real second Escape belongs to Modex
    EXPECT_FALSE(fence.Blocks(1300));
}

TEST(ModexMenuGuardLogic, keeps_only_the_escape_key_shape_local)
{
    // A live text entry: the Cancel user event must pass through so Modex can
    // leave its input/window state; the GFx Escape key event is what would
    // revert the InputText buffer, so only that one stays local.
    EXPECT_FALSE(ShouldSwallowMessage(true, false, true, false));
    EXPECT_TRUE(ShouldSwallowMessage(true, false, false, true));
    // Ordinary messages/keys still reach Modex.
    EXPECT_FALSE(ShouldSwallowMessage(true, false, false, false));
    EXPECT_FALSE(ShouldSwallowMessage(false, false, true, false));
    EXPECT_FALSE(ShouldSwallowMessage(false, false, false, true));
}

TEST(ModexMenuGuardLogic, escape_tail_covers_queued_escape_key_after_text_entry_ends)
{
    EXPECT_FALSE(ShouldSwallowMessage(false, true, true, false));
    EXPECT_TRUE(ShouldSwallowMessage(false, true, false, true));
    EXPECT_FALSE(ShouldSwallowMessage(false, false, true, false));
}
