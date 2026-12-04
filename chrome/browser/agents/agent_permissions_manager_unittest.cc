// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_permissions_manager.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/gtest_util.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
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
  base::test::TaskEnvironment task_environment_;
  AgentPermissionsManager manager_;
};

// Registering a session gives it an empty granted ACL, and unregistering
// removes it.
TEST_F(AgentPermissionsManagerTest, RegisterAndUnregisterSession) {
  const AgentPermissionsManager::SessionId session_id =
      manager_.RegisterSession();
  EXPECT_FALSE(session_id.is_null());

  const std::optional<Acl> granted_acl =
      manager_.GetGrantedAclForTesting(session_id);
  ASSERT_TRUE(granted_acl.has_value());
  EXPECT_TRUE(granted_acl->IsEmpty());
  EXPECT_EQ(*granted_acl, Acl{});

  manager_.UnregisterSession(session_id);
  EXPECT_EQ(manager_.GetGrantedAclForTesting(session_id), std::nullopt);
}

// `RequestAcl()` replies asynchronously, prunes empty entries, denies all
// remaining entries with `kAccessDeniedReason`, and grants nothing.
TEST_F(AgentPermissionsManagerTest,
       RequestAclDeniesDefaultAndPerNavigableEntries) {
  const AgentPermissionsManager::SessionId session_id =
      manager_.RegisterSession();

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
  manager_.RequestAcl(session_id, std::move(requested), "take screenshot",
                      future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  RequestAclResult result = future.Take();
  EXPECT_EQ(result.acl, Acl{});
  ASSERT_TRUE(result.denied.has_value());
  EXPECT_EQ(result.denied->acl, expected_denied);
  EXPECT_EQ(result.denied->reason, kAccessDeniedReason);

  const std::optional<Acl> granted =
      manager_.GetGrantedAclForTesting(session_id);
  ASSERT_TRUE(granted.has_value());
  EXPECT_TRUE(granted->IsEmpty());
}

// Requesting an empty ACL (or one with only empty `per_navigable` entries)
// omits `denied` from the result.
TEST_F(AgentPermissionsManagerTest, RequestAclEmptyRequestHasNoDeniedField) {
  const AgentPermissionsManager::SessionId session_id =
      manager_.RegisterSession();

  {
    base::test::TestFuture<RequestAclResult> future;
    manager_.RequestAcl(session_id, Acl{}, "retract all", future.GetCallback());
    RequestAclResult result = future.Take();
    EXPECT_EQ(result.acl, Acl{});
    EXPECT_FALSE(result.denied.has_value());
  }

  {
    Acl only_empty_entries;
    only_empty_entries.per_navigable["nav-1"] = AclEntry{};
    base::test::TestFuture<RequestAclResult> future;
    manager_.RequestAcl(session_id, std::move(only_empty_entries), std::nullopt,
                        future.GetCallback());
    RequestAclResult result = future.Take();
    EXPECT_EQ(result.acl, Acl{});
    EXPECT_FALSE(result.denied.has_value());
  }
}

// Unregistering a session drops its pending `RequestAcl()` callback without
// affecting other active sessions.
TEST_F(AgentPermissionsManagerTest, UnregisterDropsPendingCallback) {
  const AgentPermissionsManager::SessionId unregistered_id =
      manager_.RegisterSession();
  const AgentPermissionsManager::SessionId active_id =
      manager_.RegisterSession();

  Acl requested;
  requested.per_navigable["nav-1"] =
      AclEntry{.commands = {"browsingContext.captureScreenshot"}};

  bool unregistered_callback_called = false;
  bool unregistered_callback_destroyed = false;
  manager_.RequestAcl(unregistered_id, requested, std::nullopt,
                      MakeTrackedCallback(&unregistered_callback_called,
                                          &unregistered_callback_destroyed));

  base::test::TestFuture<RequestAclResult> active_future;
  manager_.RequestAcl(active_id, requested, std::nullopt,
                      active_future.GetCallback());

  manager_.UnregisterSession(unregistered_id);

  ASSERT_TRUE(
      base::test::RunUntil([&] { return unregistered_callback_destroyed; }));
  EXPECT_FALSE(unregistered_callback_called);

  RequestAclResult active_result = active_future.Take();
  EXPECT_EQ(active_result.acl, Acl{});
  ASSERT_TRUE(active_result.denied.has_value());
  EXPECT_EQ(active_result.denied->acl, requested);
  EXPECT_EQ(active_result.denied->reason, kAccessDeniedReason);
}

// Destroying the manager drops pending callbacks.
TEST_F(AgentPermissionsManagerTest, DestructionDropsPendingCallback) {
  auto manager = std::make_unique<AgentPermissionsManager>();
  const AgentPermissionsManager::SessionId session_id =
      manager->RegisterSession();

  Acl requested;
  requested.per_navigable["nav-1"] =
      AclEntry{.commands = {"browsingContext.captureScreenshot"}};

  bool callback_called = false;
  bool callback_destroyed = false;
  manager->RequestAcl(
      session_id, std::move(requested), std::nullopt,
      MakeTrackedCallback(&callback_called, &callback_destroyed));

  manager.reset();

  ASSERT_TRUE(base::test::RunUntil([&] { return callback_destroyed; }));
  EXPECT_FALSE(callback_called);
}

// `RequestAcl()` CHECK-fails for an unregistered session.
TEST(AgentPermissionsManagerDeathTest,
     RequestAclForUnregisteredSessionCrashes) {
  AgentPermissionsManager manager;
  const AgentPermissionsManager::SessionId session_id =
      manager.RegisterSession();
  manager.UnregisterSession(session_id);

  EXPECT_CHECK_DEATH(
      manager.RequestAcl(session_id, Acl{}, std::nullopt, base::DoNothing()));
}

}  // namespace
}  // namespace agents
