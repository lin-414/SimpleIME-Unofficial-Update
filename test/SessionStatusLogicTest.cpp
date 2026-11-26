//
// Headless tests for the session-status decisions (SessionStatusLogic.h).
//
#include "hooks/SessionStatusLogic.h"

#include <gtest/gtest.h>

using namespace Hooks::SessionStatusLogic;

TEST(SessionStatusBeat, only_the_owning_bridge_can_beat)
{
    EXPECT_FALSE(AcceptsBeat(Owner::None, Owner::UiPlatform));
    EXPECT_FALSE(AcceptsBeat(Owner::Prisma, Owner::UiPlatform));
    EXPECT_TRUE(AcceptsBeat(Owner::Prisma, Owner::Prisma));
    EXPECT_TRUE(AcceptsBeat(Owner::SkseMenuFramework, Owner::SkseMenuFramework));
}

TEST(SessionStatusBeat, a_new_owner_restarts_the_clock)
{
    EXPECT_TRUE(ShouldRestart(Owner::None, Owner::Prisma));
    EXPECT_TRUE(ShouldRestart(Owner::UiPlatform, Owner::Prisma));
    EXPECT_FALSE(ShouldRestart(Owner::Prisma, Owner::Prisma));
}

TEST(SessionStatusText, every_owner_and_reason_has_text)
{
    EXPECT_STRNE(OwnerText(Owner::None), "unknown");
    EXPECT_STRNE(OwnerText(Owner::UiPlatform), "unknown");
    EXPECT_STRNE(OwnerText(Owner::Prisma), "unknown");
    EXPECT_STRNE(OwnerText(Owner::SkseMenuFramework), "unknown");
    EXPECT_STRNE(OwnerText(Owner::InputHost), "unknown");

    EXPECT_STRNE(EndReasonText(EndReason::None), "unknown");
    EXPECT_STRNE(EndReasonText(EndReason::FocusLost), "unknown");
    EXPECT_STRNE(EndReasonText(EndReason::Stalled), "unknown");
    EXPECT_STRNE(EndReasonText(EndReason::Released), "unknown");
    EXPECT_STRNE(EndReasonText(EndReason::LoadTransition), "unknown");
    EXPECT_STRNE(EndReasonText(EndReason::Uninstalled), "unknown");
}
