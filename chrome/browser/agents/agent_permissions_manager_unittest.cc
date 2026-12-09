// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_permissions_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/gtest_util.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chrome/browser/agents/agent.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace agents {
namespace {

// Returns a callback that sets `*called` if it runs, and `*destroyed` once it
// is destroyed, whether or not it ran.
AgentPermissionsManager::RequestAclCallback MakeTrackedCallback(
    bool* called,
    bool* destroyed) {
  return base::BindOnce(
      [](bool* called, base::ScopedClosureRunner, RequestAclResult) {
        *called = true;
      },
      called,
      base::ScopedClosureRunner(base::BindOnce(
          [](bool* destroyed) { *destroyed = true; }, destroyed)));
}

class AgentPermissionsManagerTest : public testing::Test {
 protected:
  const Agent::Conversation* FindConversation(std::string_view id) const {
    auto it = std::ranges::find(conversations_, id, &Agent::Conversation::id);
    return it == conversations_.end() ? nullptr : &*it;
  }

  AgentPermissionsManager::ConversationLookup MakeLookup() {
    return base::BindRepeating(&AgentPermissionsManagerTest::FindConversation,
                               base::Unretained(this));
  }

  void AddConversation(std::string id) {
    Agent::Conversation conversation;
    conversation.id = std::move(id);
    conversations_.push_back(std::move(conversation));
  }

  base::test::TaskEnvironment task_environment_;
  std::vector<Agent::Conversation> conversations_;
  AgentPermissionsManager manager_{MakeLookup()};
};

// Registering a session gives it an empty granted ACL, and unregistering
// removes it.
TEST_F(AgentPermissionsManagerTest, RegisterAndUnregisterSession) {
  EXPECT_TRUE(manager_.RegisterSession("session-1"));

  const std::optional<Acl> granted_acl =
      manager_.GetGrantedAclForTesting("session-1");
  ASSERT_TRUE(granted_acl.has_value());
  EXPECT_TRUE(granted_acl->IsEmpty());
  EXPECT_EQ(*granted_acl, Acl{});

  manager_.UnregisterSession("session-1");
  EXPECT_EQ(manager_.GetGrantedAclForTesting("session-1"), std::nullopt);
}

// `RegisterSession()` rejects empty and duplicate IDs without resetting an
// existing session, and allows re-registering an ID after unregistering it.
TEST_F(AgentPermissionsManagerTest, RegisterSessionRejectsEmptyAndDuplicate) {
  EXPECT_FALSE(manager_.RegisterSession(""));
  EXPECT_EQ(manager_.GetGrantedAclForTesting(""), std::nullopt);

  AddConversation("conv-1");
  AddConversation("conv-2");
  ASSERT_TRUE(manager_.RegisterSession("session-1"));
  ASSERT_TRUE(manager_.AttachSession("session-1", "conv-1"));

  EXPECT_FALSE(manager_.RegisterSession("session-1"));
  EXPECT_EQ(manager_.GetGrantedAclForTesting("session-1"), Acl{});
  // Still attached, so a second attach must fail.
  EXPECT_FALSE(manager_.AttachSession("session-1", "conv-2"));

  manager_.UnregisterSession("session-1");
  EXPECT_TRUE(manager_.RegisterSession("session-1"));
  EXPECT_EQ(manager_.GetGrantedAclForTesting("session-1"), Acl{});
}

// `AttachSession()` requires a registered, unattached session and an existing
// conversation, allows multiple sessions to attach to the same conversation,
// and allows attaching each session at most once until unregistered.
TEST_F(AgentPermissionsManagerTest, AttachSession) {
  AddConversation("conv-1");
  AddConversation("conv-2");

  EXPECT_FALSE(manager_.AttachSession("missing-session", "conv-1"));

  ASSERT_TRUE(manager_.RegisterSession("session-1"));
  EXPECT_FALSE(manager_.AttachSession("session-1", "missing-conv"));

  EXPECT_TRUE(manager_.AttachSession("session-1", "conv-1"));
  EXPECT_FALSE(manager_.AttachSession("session-1", "conv-1"));
  EXPECT_FALSE(manager_.AttachSession("session-1", "conv-2"));

  ASSERT_TRUE(manager_.RegisterSession("session-2"));
  EXPECT_TRUE(manager_.AttachSession("session-2", "conv-1"));

  manager_.UnregisterSession("session-1");
  ASSERT_TRUE(manager_.RegisterSession("session-1"));
  EXPECT_TRUE(manager_.AttachSession("session-1", "conv-2"));
}

// `RequestAcl()` replies asynchronously, prunes empty entries, denies all
// remaining entries with `kAccessDeniedReason`, and grants nothing.
TEST_F(AgentPermissionsManagerTest,
       RequestAclDeniesDefaultAndPerNavigableEntries) {
  constexpr char kSessionId[] = "session-1";
  ASSERT_TRUE(manager_.RegisterSession(kSessionId));

  Acl requested;
  requested.default_entry =
      AclEntry{.commands = {"browsingContext.getTree"},
               .events = {"browsingContext.contextCreated"}};
  requested.per_navigable["nav-1"] = AclEntry{
      .commands = {"browsingContext.captureScreenshot", "input.performActions"},
      .events = {"browsingContext.navigationCommitted"}};
  requested.per_navigable["nav-2"] = AclEntry{.events = {"log.entryAdded"}};

  Acl expected_denied = requested;
  requested.per_navigable["nav-empty"] = AclEntry{};

  base::test::TestFuture<RequestAclResult> future;
  manager_.RequestAcl(kSessionId, std::move(requested), "take screenshot",
                      future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  RequestAclResult result = future.Take();
  EXPECT_EQ(result.acl, Acl{});
  ASSERT_TRUE(result.denied.has_value());
  EXPECT_EQ(result.denied->acl, expected_denied);
  EXPECT_EQ(result.denied->reason, kAccessDeniedReason);

  const std::optional<Acl> granted =
      manager_.GetGrantedAclForTesting(kSessionId);
  ASSERT_TRUE(granted.has_value());
  EXPECT_TRUE(granted->IsEmpty());
}

// Requesting an empty ACL (or one with only empty `per_navigable` entries)
// omits `denied` from the result.
TEST_F(AgentPermissionsManagerTest, RequestAclEmptyRequestHasNoDeniedField) {
  constexpr char kSessionId[] = "session-1";
  ASSERT_TRUE(manager_.RegisterSession(kSessionId));

  {
    base::test::TestFuture<RequestAclResult> future;
    manager_.RequestAcl(kSessionId, Acl{}, "retract all", future.GetCallback());
    RequestAclResult result = future.Take();
    EXPECT_EQ(result.acl, Acl{});
    EXPECT_FALSE(result.denied.has_value());
  }

  {
    Acl only_empty_entries;
    only_empty_entries.per_navigable["nav-1"] = AclEntry{};
    base::test::TestFuture<RequestAclResult> future;
    manager_.RequestAcl(kSessionId, std::move(only_empty_entries), std::nullopt,
                        future.GetCallback());
    RequestAclResult result = future.Take();
    EXPECT_EQ(result.acl, Acl{});
    EXPECT_FALSE(result.denied.has_value());
  }
}

// Unregistering a session drops its pending `RequestAcl()` callback without
// affecting other active sessions.
TEST_F(AgentPermissionsManagerTest, UnregisterDropsPendingCallback) {
  constexpr char kUnregisteredId[] = "unregistered-session";
  constexpr char kActiveId[] = "active-session";
  ASSERT_TRUE(manager_.RegisterSession(kUnregisteredId));
  ASSERT_TRUE(manager_.RegisterSession(kActiveId));

  Acl requested;
  requested.per_navigable["nav-1"] =
      AclEntry{.commands = {"browsingContext.captureScreenshot"}};

  bool unregistered_callback_called = false;
  bool unregistered_callback_destroyed = false;
  manager_.RequestAcl(kUnregisteredId, requested, std::nullopt,
                      MakeTrackedCallback(&unregistered_callback_called,
                                          &unregistered_callback_destroyed));

  base::test::TestFuture<RequestAclResult> active_future;
  manager_.RequestAcl(kActiveId, requested, std::nullopt,
                      active_future.GetCallback());

  manager_.UnregisterSession(kUnregisteredId);

  ASSERT_TRUE(
      base::test::RunUntil([&] { return unregistered_callback_destroyed; }));
  EXPECT_FALSE(unregistered_callback_called);

  RequestAclResult active_result = active_future.Take();
  EXPECT_EQ(active_result.acl, Acl{});
  ASSERT_TRUE(active_result.denied.has_value());
  EXPECT_EQ(active_result.denied->acl, requested);
  EXPECT_EQ(active_result.denied->reason, kAccessDeniedReason);
}

// Re-registering the same session ID after unregistering still drops pending
// `RequestAcl()` callbacks from the old session while delivering replies for
// the new session.
TEST_F(AgentPermissionsManagerTest,
       ReregisterWithSameIdDropsOldPendingCallback) {
  constexpr char kSessionId[] = "session-1";
  ASSERT_TRUE(manager_.RegisterSession(kSessionId));

  Acl first_requested;
  first_requested.per_navigable["nav-1"] =
      AclEntry{.commands = {"browsingContext.captureScreenshot"}};

  bool first_callback_called = false;
  bool first_callback_destroyed = false;
  manager_.RequestAcl(
      kSessionId, std::move(first_requested), std::nullopt,
      MakeTrackedCallback(&first_callback_called, &first_callback_destroyed));

  manager_.UnregisterSession(kSessionId);
  ASSERT_TRUE(manager_.RegisterSession(kSessionId));

  Acl second_requested;
  second_requested.per_navigable["nav-2"] =
      AclEntry{.commands = {"input.performActions"}};

  base::test::TestFuture<RequestAclResult> second_future;
  manager_.RequestAcl(kSessionId, second_requested, std::nullopt,
                      second_future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([&] { return first_callback_destroyed; }));
  EXPECT_FALSE(first_callback_called);

  RequestAclResult second_result = second_future.Take();
  EXPECT_EQ(second_result.acl, Acl{});
  ASSERT_TRUE(second_result.denied.has_value());
  EXPECT_EQ(second_result.denied->acl, second_requested);
  EXPECT_EQ(second_result.denied->reason, kAccessDeniedReason);
}

// Destroying the manager drops pending callbacks.
TEST_F(AgentPermissionsManagerTest, DestructionDropsPendingCallback) {
  auto manager = std::make_unique<AgentPermissionsManager>(MakeLookup());
  constexpr char kSessionId[] = "session-1";
  ASSERT_TRUE(manager->RegisterSession(kSessionId));

  Acl requested;
  requested.per_navigable["nav-1"] =
      AclEntry{.commands = {"browsingContext.captureScreenshot"}};

  bool callback_called = false;
  bool callback_destroyed = false;
  manager->RequestAcl(
      kSessionId, std::move(requested), std::nullopt,
      MakeTrackedCallback(&callback_called, &callback_destroyed));

  manager.reset();

  ASSERT_TRUE(base::test::RunUntil([&] { return callback_destroyed; }));
  EXPECT_FALSE(callback_called);
}

// `RequestAcl()` CHECK-fails for an unregistered session.
TEST(AgentPermissionsManagerDeathTest,
     RequestAclForUnregisteredSessionCrashes) {
  AgentPermissionsManager manager(base::BindRepeating(
      [](std::string_view) -> const Agent::Conversation* { return nullptr; }));
  constexpr char kSessionId[] = "session-1";
  ASSERT_TRUE(manager.RegisterSession(kSessionId));
  manager.UnregisterSession(kSessionId);

  EXPECT_CHECK_DEATH(
      manager.RequestAcl(kSessionId, Acl{}, std::nullopt, base::DoNothing()));
}

}  // namespace
}  // namespace agents
