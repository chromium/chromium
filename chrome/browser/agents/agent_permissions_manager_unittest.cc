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

#include "base/containers/flat_map.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/gtest_util.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chrome/browser/agents/agent.h"
#include "components/tabs/public/tab_interface.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace agents {
namespace {

Acl DefaultAcl(std::vector<std::string> commands,
               std::vector<std::string> events = {}) {
  return Acl{.default_entry = {.commands = std::move(commands),
                               .events = std::move(events)}};
}

Acl NavigableAcl(std::string navigable_id,
                 std::vector<std::string> commands,
                 std::vector<std::string> events = {}) {
  Acl acl;
  acl.per_navigable.emplace(
      std::move(navigable_id),
      AclEntry{.commands = std::move(commands), .events = std::move(events)});
  return acl;
}

// Returns a callback that sets `*called` if it runs, and `*destroyed` once it
// is destroyed, whether or not it ran.
AgentPermissionsManager::RequestAclCallback MakeTrackedCallback(
    bool* called,
    bool* destroyed) {
  return base::BindOnce(
      [](bool* called, base::ScopedClosureRunner, Acl) { *called = true; },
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

  std::optional<NavigableInfo> ResolveNavigable(
      std::string_view navigable_id) const {
    const NavigableInfo* info = base::FindOrNull(navigables_, navigable_id);
    return info ? std::optional<NavigableInfo>(*info) : std::nullopt;
  }

  AgentPermissionsManager::NavigableResolver MakeResolver() {
    return base::BindRepeating(&AgentPermissionsManagerTest::ResolveNavigable,
                               base::Unretained(this));
  }

  Agent::Conversation& AddConversation(std::string id) {
    Agent::Conversation conversation;
    conversation.id = std::move(id);
    return conversations_.emplace_back(std::move(conversation));
  }

  Agent::Conversation::Task& AddConversationWithTask(std::string id) {
    return AddConversation(std::move(id)).active_task.emplace();
  }

  void RegisterAndAttach(std::string_view session_id,
                         std::string_view conversation_id) {
    ASSERT_TRUE(manager_.RegisterSession(session_id, MakeResolver()));
    ASSERT_TRUE(manager_.AttachSession(session_id, conversation_id));
  }

  Acl RequestAcl(std::string_view session_id, const Acl& requested) {
    base::test::TestFuture<Acl> future;
    manager_.RequestAcl(session_id, requested, std::nullopt,
                        future.GetCallback());
    return future.Take();
  }

  base::test::TaskEnvironment task_environment_;
  std::vector<Agent::Conversation> conversations_;
  base::flat_map<std::string, NavigableInfo> navigables_;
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

TEST_F(AgentPermissionsManagerTest, UnattachedSessionGetsOnlyGetTree) {
  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};
  ASSERT_TRUE(manager_.RegisterSession("session-1", MakeResolver()));

  Acl requested{
      .default_entry = {.commands = {"browsingContext.getTree",
                                     "browsingContext.create"},
                        .events = {"browsingContext.contextCreated"}},
      .per_navigable = {
          {"nav-1", {.commands = {"browsingContext.captureScreenshot"}}},
          {"nav-empty", {}}}};

  base::test::TestFuture<Acl> future;
  manager_.RequestAcl("session-1", requested, "take screenshot",
                      future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  const Acl expected = DefaultAcl({"browsingContext.getTree"});
  EXPECT_EQ(future.Take(), expected);
  EXPECT_EQ(manager_.GetGrantedAclForTesting("session-1"), expected);
}

TEST_F(AgentPermissionsManagerTest,
       AttachedSessionWithoutActiveTaskGetsOnlyGetTree) {
  AddConversation("conv-1");
  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};
  RegisterAndAttach("session-1", "conv-1");

  Acl requested{
      .default_entry = {.commands = {"browsingContext.create",
                                     "browsingContext.getTree"}},
      .per_navigable = {
          {"nav-1", {.commands = {"browsingContext.captureScreenshot"}}}}};
  EXPECT_EQ(RequestAcl("session-1", requested),
            DefaultAcl({"browsingContext.getTree"}));
}

TEST_F(AgentPermissionsManagerTest, DefaultEntryWithActiveTask) {
  AddConversationWithTask("conv-1");
  RegisterAndAttach("session-1", "conv-1");

  Acl requested = DefaultAcl({"browsingContext.create", "input.performActions",
                              "browsingContext.getTree", "unknown.command"},
                             {"browsingContext.contextCreated"});
  EXPECT_EQ(RequestAcl("session-1", requested),
            DefaultAcl({"browsingContext.create", "browsingContext.getTree"}));
}

TEST_F(AgentPermissionsManagerTest, ReadTabGrantsReadCommandsAndEvents) {
  AddConversationWithTask("conv-1").permissions.allowed_read_tabs = {
      tabs::TabHandle(1)};
  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};
  RegisterAndAttach("session-1", "conv-1");

  Acl requested = NavigableAcl(
      "nav-1",
      {"goog:browsingContext.getAccessibilityTree", "browsingContext.close",
       "browsingContext.handleUserPrompt", "browsingContext.captureScreenshot",
       "browsingContext.navigate", "browsingContext.reload",
       "browsingContext.traverseHistory", "browsingContext.locateNodes",
       "input.performActions", "input.releaseActions", "script.callFunction",
       "script.evaluate", "browsingContext.getTree", "browsingContext.create",
       "unknown.command"},
      {"log.entryAdded", "unknown.event", "browsingContext.contextCreated",
       "browsingContext.contextDestroyed", "browsingContext.fragmentNavigated",
       "browsingContext.historyUpdated", "browsingContext.navigationCommitted",
       "browsingContext.userPromptClosed", "browsingContext.userPromptOpened"});
  Acl expected = NavigableAcl(
      "nav-1",
      {"goog:browsingContext.getAccessibilityTree",
       "browsingContext.captureScreenshot", "browsingContext.locateNodes"},
      {"log.entryAdded", "browsingContext.contextCreated",
       "browsingContext.contextDestroyed", "browsingContext.fragmentNavigated",
       "browsingContext.historyUpdated", "browsingContext.navigationCommitted",
       "browsingContext.userPromptClosed", "browsingContext.userPromptOpened"});
  EXPECT_EQ(RequestAcl("session-1", requested), expected);
}

TEST_F(AgentPermissionsManagerTest, WriteTabGrantsReadWriteCommandsAndEvents) {
  Agent::Conversation::Task& task = AddConversationWithTask("conv-1");
  task.permissions.allowed_read_tabs = {tabs::TabHandle(2)};
  task.permissions.allowed_write_tabs = {tabs::TabHandle(1),
                                         tabs::TabHandle(2)};
  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};
  navigables_["nav-2"] = {.tab = tabs::TabHandle(2)};
  RegisterAndAttach("session-1", "conv-1");

  Acl expected = NavigableAcl(
      "nav-1",
      {"browsingContext.captureScreenshot", "browsingContext.locateNodes",
       "goog:browsingContext.getAccessibilityTree", "browsingContext.close",
       "browsingContext.handleUserPrompt", "browsingContext.navigate",
       "browsingContext.reload", "browsingContext.traverseHistory",
       "input.performActions", "input.releaseActions", "script.callFunction",
       "script.evaluate"},
      {"browsingContext.contextCreated", "browsingContext.contextDestroyed",
       "browsingContext.fragmentNavigated", "browsingContext.historyUpdated",
       "browsingContext.navigationCommitted",
       "browsingContext.userPromptClosed", "browsingContext.userPromptOpened",
       "log.entryAdded"});
  expected.per_navigable["nav-2"] = {.commands = {"input.performActions"}};

  Acl requested = expected;
  requested.per_navigable["nav-1"].commands.push_back("browsingContext.create");
  requested.per_navigable["nav-1"].commands.push_back("unknown.command");
  requested.per_navigable["nav-1"].events.push_back("unknown.event");
  EXPECT_EQ(RequestAcl("session-1", requested), expected);
}

TEST_F(AgentPermissionsManagerTest,
       RefusesUnlistedTabUnknownNavigableAndMissingResolver) {
  AddConversationWithTask("conv-1").permissions.allowed_write_tabs = {
      tabs::TabHandle(1)};
  navigables_["listed"] = {.tab = tabs::TabHandle(1)};
  navigables_["unlisted"] = {.tab = tabs::TabHandle(2)};
  RegisterAndAttach("with-resolver", "conv-1");

  EXPECT_EQ(RequestAcl("with-resolver",
                       NavigableAcl("unlisted",
                                    {"browsingContext.captureScreenshot"})),
            Acl{});
  EXPECT_EQ(RequestAcl(
                "with-resolver",
                NavigableAcl("missing", {"browsingContext.captureScreenshot"})),
            Acl{});

  ASSERT_TRUE(manager_.RegisterSession("without-resolver"));
  ASSERT_TRUE(manager_.AttachSession("without-resolver", "conv-1"));
  EXPECT_EQ(
      RequestAcl("without-resolver",
                 NavigableAcl("listed", {"browsingContext.captureScreenshot"})),
      Acl{});
}

TEST_F(AgentPermissionsManagerTest, RefusesNullTabHandle) {
  AddConversationWithTask("conv-1").permissions.allowed_write_tabs = {
      tabs::TabHandle::Null()};
  navigables_["null-tab"] = NavigableInfo{};
  RegisterAndAttach("session-1", "conv-1");

  EXPECT_EQ(RequestAcl("session-1",
                       NavigableAcl("null-tab",
                                    {"browsingContext.captureScreenshot"})),
            Acl{});
}

TEST_F(AgentPermissionsManagerTest, SecondRequestReplacesGrantedAcl) {
  AddConversationWithTask("conv-1").permissions.allowed_read_tabs = {
      tabs::TabHandle(1), tabs::TabHandle(2)};
  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};
  navigables_["nav-2"] = {.tab = tabs::TabHandle(2)};
  RegisterAndAttach("session-1", "conv-1");

  Acl first{
      .default_entry = {.commands = {"browsingContext.getTree",
                                     "browsingContext.create"}},
      .per_navigable = {
          {"nav-1", {.commands = {"browsingContext.captureScreenshot"}}}}};
  EXPECT_EQ(RequestAcl("session-1", first), first);

  Acl second = NavigableAcl("nav-2", {"browsingContext.locateNodes"});
  EXPECT_EQ(RequestAcl("session-1", second), second);
  EXPECT_EQ(manager_.GetGrantedAclForTesting("session-1"), second);
}

// Unregistering a session drops its pending `RequestAcl()` callback without
// affecting other active sessions.
TEST_F(AgentPermissionsManagerTest, UnregisterDropsPendingCallback) {
  constexpr char kUnregisteredId[] = "unregistered-session";
  constexpr char kActiveId[] = "active-session";
  ASSERT_TRUE(manager_.RegisterSession(kUnregisteredId));
  ASSERT_TRUE(manager_.RegisterSession(kActiveId));

  const Acl requested =
      NavigableAcl("nav-1", {"browsingContext.captureScreenshot"});

  bool unregistered_callback_called = false;
  bool unregistered_callback_destroyed = false;
  manager_.RequestAcl(kUnregisteredId, requested, std::nullopt,
                      MakeTrackedCallback(&unregistered_callback_called,
                                          &unregistered_callback_destroyed));

  base::test::TestFuture<Acl> active_future;
  manager_.RequestAcl(kActiveId, requested, std::nullopt,
                      active_future.GetCallback());

  manager_.UnregisterSession(kUnregisteredId);

  ASSERT_TRUE(
      base::test::RunUntil([&] { return unregistered_callback_destroyed; }));
  EXPECT_FALSE(unregistered_callback_called);
  EXPECT_EQ(active_future.Take(), Acl{});
}

// Re-registering the same session ID after unregistering still drops pending
// `RequestAcl()` callbacks from the old session while delivering replies for
// the new session.
TEST_F(AgentPermissionsManagerTest,
       ReregisterWithSameIdDropsOldPendingCallback) {
  constexpr char kSessionId[] = "session-1";
  ASSERT_TRUE(manager_.RegisterSession(kSessionId));

  bool first_callback_called = false;
  bool first_callback_destroyed = false;
  manager_.RequestAcl(
      kSessionId, NavigableAcl("nav-1", {"browsingContext.captureScreenshot"}),
      std::nullopt,
      MakeTrackedCallback(&first_callback_called, &first_callback_destroyed));

  manager_.UnregisterSession(kSessionId);
  ASSERT_TRUE(manager_.RegisterSession(kSessionId));

  base::test::TestFuture<Acl> second_future;
  manager_.RequestAcl(kSessionId,
                      NavigableAcl("nav-2", {"input.performActions"}),
                      std::nullopt, second_future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([&] { return first_callback_destroyed; }));
  EXPECT_FALSE(first_callback_called);
  EXPECT_EQ(second_future.Take(), Acl{});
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
      kSessionId, requested, std::nullopt,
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
