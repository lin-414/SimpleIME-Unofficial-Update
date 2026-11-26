//
// Headless tests for the InputHost registry decisions (HostRegistryLogic.h):
// version gating, descriptor validation, liveness and the commit predicate.
//
#include "hooks/HostRegistryLogic.h"

#include <gtest/gtest.h>

using namespace Hooks::HostRegistryLogic;

namespace
{
constexpr std::uint32_t kDescSize = 56;
constexpr std::uint32_t kCbSize   = 32;
constexpr char          kModule[] = "MyUi.dll";
} // namespace

TEST(HostRegistryValidate, accepts_a_matching_descriptor)
{
    EXPECT_EQ(ValidateAttach(API_VERSION, kDescSize, kDescSize, kCbSize, kCbSize, kModule, 0, false, 0),
              AttachVerdict::Ok);
    EXPECT_EQ(ValidateAttach(API_VERSION, kDescSize + 8, kDescSize, kCbSize, kCbSize, kModule, CAP_ACCEPTS_COMMIT, true, 3),
              AttachVerdict::Ok);
}

TEST(HostRegistryValidate, rejects_a_newer_contract_but_accepts_this_one)
{
    EXPECT_EQ(ValidateAttach(API_VERSION, kDescSize, kDescSize, kCbSize, kCbSize, kModule, 0, false, 0),
              AttachVerdict::Ok);
    // A newer host carries fields this build would silently drop.
    EXPECT_EQ(ValidateAttach(API_VERSION + 1, kDescSize, kDescSize, kCbSize, kCbSize, kModule, 0, false, 0),
              AttachVerdict::VersionUnsupported);
    // Version 0 is not a contract.
    EXPECT_EQ(ValidateAttach(0, kDescSize, kDescSize, kCbSize, kCbSize, kModule, 0, false, 0),
              AttachVerdict::VersionUnsupported);
}

TEST(HostRegistryValidate, rejects_a_smaller_descriptor_or_callback_block)
{
    EXPECT_EQ(ValidateAttach(API_VERSION, kDescSize - 1, kDescSize, kCbSize, kCbSize, kModule, 0, false, 0),
              AttachVerdict::StructTooSmall);
    EXPECT_EQ(ValidateAttach(API_VERSION, kDescSize, kDescSize, kCbSize - 1, kCbSize, kModule, 0, false, 0),
              AttachVerdict::StructTooSmall);
}

TEST(HostRegistryValidate, requires_a_module_name)
{
    EXPECT_EQ(ValidateAttach(API_VERSION, kDescSize, kDescSize, kCbSize, kCbSize, nullptr, 0, false, 0),
              AttachVerdict::MissingModuleName);
    EXPECT_EQ(ValidateAttach(API_VERSION, kDescSize, kDescSize, kCbSize, kCbSize, "", 0, false, 0),
              AttachVerdict::MissingModuleName);
}

TEST(HostRegistryValidate, requires_a_commit_callback_when_it_claims_to_accept_text)
{
    EXPECT_EQ(ValidateAttach(API_VERSION, kDescSize, kDescSize, kCbSize, kCbSize, kModule, CAP_ACCEPTS_COMMIT, false, 0),
              AttachVerdict::MissingCommit);
    EXPECT_EQ(ValidateAttach(API_VERSION, kDescSize, kDescSize, kCbSize, kCbSize, kModule, 0, false, 0),
              AttachVerdict::Ok);
}

TEST(HostRegistryValidate, rejects_when_every_slot_is_taken)
{
    EXPECT_EQ(ValidateAttach(API_VERSION, kDescSize, kDescSize, kCbSize, kCbSize, kModule, 0, false, MAX_HOSTS),
              AttachVerdict::TableFull);
}

TEST(HostRegistryLiveness, requires_a_loaded_module_and_a_recent_tick)
{
    constexpr std::uint64_t now = 10'000;
    EXPECT_FALSE(IsAlive(now, 0, true));                        // attached but never ticked
    EXPECT_FALSE(IsAlive(now, now, false));                     // module gone
    EXPECT_TRUE(IsAlive(now, now, true));                       // ticked this frame
    EXPECT_TRUE(IsAlive(now, now - HEARTBEAT_TIMEOUT_MS, true)); // exactly at the edge
    EXPECT_FALSE(IsAlive(now, now - HEARTBEAT_TIMEOUT_MS - 1, true));
    EXPECT_FALSE(IsAlive(now, now + 1, true));                  // clock went backwards
}

TEST(HostRegistryOwnership, only_the_declared_bit_claims_the_counter)
{
    EXPECT_TRUE(DeclaresTextEntryOwnership(CAP_OWNS_TEXT_ENTRY));
    EXPECT_FALSE(DeclaresTextEntryOwnership(CAP_ACCEPTS_COMMIT));
    EXPECT_FALSE(DeclaresTextEntryOwnership(0));
    EXPECT_TRUE(DeclaresTextEntryOwnership(CAP_OWNS_TEXT_ENTRY | CAP_ACCEPTS_COMMIT));
}

TEST(HostRegistryChannel, engine_queue_bit_selects_the_channel)
{
    EXPECT_EQ(ChannelForHost(CAP_ENGINE_QUEUE), HostChannel::EngineEvents);
    EXPECT_EQ(ChannelForHost(0), HostChannel::Scaleform);
    EXPECT_EQ(ChannelForHost(CAP_ACCEPTS_COMMIT | CAP_PROVIDES_CARET), HostChannel::Scaleform);
}

TEST(HostRegistryModuleName, compares_case_insensitively)
{
    EXPECT_TRUE(EqualsIgnoreCaseAscii("Quickslot.dll", "quickslot.DLL"));
    EXPECT_TRUE(EqualsIgnoreCaseAscii("a", "A"));
    EXPECT_FALSE(EqualsIgnoreCaseAscii("quickslot.dll", "quickslot64.dll"));
    EXPECT_FALSE(EqualsIgnoreCaseAscii("tailor.dll", "fuck.dll"));
    EXPECT_FALSE(EqualsIgnoreCaseAscii(nullptr, "x"));
    EXPECT_FALSE(EqualsIgnoreCaseAscii("x", nullptr));
}

TEST(HostRegistryCommit, needs_focus_aliveness_and_the_capability)
{
    EXPECT_TRUE(WantsCommit(CAP_ACCEPTS_COMMIT, true, true));
    EXPECT_FALSE(WantsCommit(CAP_ACCEPTS_COMMIT, false, true));
    EXPECT_FALSE(WantsCommit(CAP_ACCEPTS_COMMIT, true, false));
    EXPECT_FALSE(WantsCommit(CAP_DROPS_PREEDIT, true, true));
}

TEST(HostRegistryVerdict, every_verdict_has_text)
{
    EXPECT_STRNE(VerdictText(AttachVerdict::Ok), "unknown");
    EXPECT_STRNE(VerdictText(AttachVerdict::VersionUnsupported), "unknown");
    EXPECT_STRNE(VerdictText(AttachVerdict::StructTooSmall), "unknown");
    EXPECT_STRNE(VerdictText(AttachVerdict::MissingModuleName), "unknown");
    EXPECT_STRNE(VerdictText(AttachVerdict::MissingCommit), "unknown");
    EXPECT_STRNE(VerdictText(AttachVerdict::TableFull), "unknown");
}
