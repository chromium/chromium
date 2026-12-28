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
#include "base/containers/flat_set.h"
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

// Returns a callback that sets `*called` if it runs, and `*destroyed` once it
// is destroyed, whether or not it ran.
AgentPermissionsManager::RequestAccessCallback MakeTrackedCallback(
    bool* called,
    bool* destroyed) {
  return base::BindOnce(
      [](bool* called, base::ScopedClosureRunner, RequestAccessResult) {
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

  bool IsTabPaused(tabs::TabHandle tab) const {
    return paused_tabs_.contains(tab);
  }

  AgentPermissionsManager::TabPausedLookup MakePausedLookup() {
    return base::BindRepeating(&AgentPermissionsManagerTest::IsTabPaused,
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

  RequestAccessResult RequestAccess(std::string_view session_id,
                                    const NavigableAccessLevels& navigables) {
    base::test::TestFuture<RequestAccessResult> future;
    manager_.RequestAccess(session_id, navigables, future.GetCallback());
    return future.Take();
  }

  base::test::TaskEnvironment task_environment_;
  std::vector<Agent::Conversation> conversations_;
  base::flat_map<std::string, NavigableInfo> navigables_;
  base::flat_set<tabs::TabHandle> paused_tabs_;
  AgentPermissionsManager manager_{MakeLookup(), MakePausedLookup()};
};

// Registering a session gives it no access, and unregistering removes it.
TEST_F(AgentPermissionsManagerTest, RegisterAndUnregisterSession) {
  EXPECT_TRUE(manager_.RegisterSession("session-1"));
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            NavigableAccessLevels());

  manager_.UnregisterSession("session-1");
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"), std::nullopt);
}

// `RegisterSession()` rejects empty and duplicate IDs without resetting an
// existing session, and allows re-registering an ID after unregistering it.
TEST_F(AgentPermissionsManagerTest, RegisterSessionRejectsEmptyAndDuplicate) {
  EXPECT_FALSE(manager_.RegisterSession(""));
  EXPECT_EQ(manager_.GetGrantedAccessForTesting(""), std::nullopt);

  AddConversation("conv-1");
  AddConversation("conv-2");
  ASSERT_TRUE(manager_.RegisterSession("session-1"));
  ASSERT_TRUE(manager_.AttachSession("session-1", "conv-1"));

  EXPECT_FALSE(manager_.RegisterSession("session-1"));
  // Still attached, so a second attach must fail.
  EXPECT_FALSE(manager_.AttachSession("session-1", "conv-2"));

  manager_.UnregisterSession("session-1");
  EXPECT_TRUE(manager_.RegisterSession("session-1"));
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            NavigableAccessLevels());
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

// A session needs an attached conversation with an active task to get access.
TEST_F(AgentPermissionsManagerTest, RefusesSessionWithoutActiveTask) {
  AddConversation("conv-1");
  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};
  const NavigableAccessLevels requested = {{"nav-1", TabAccessLevel::kRead}};

  ASSERT_TRUE(manager_.RegisterSession("unattached", MakeResolver()));
  base::test::TestFuture<RequestAccessResult> future;
  manager_.RequestAccess("unattached", requested, future.GetCallback());
  // The reply is asynchronous.
  EXPECT_FALSE(future.IsReady());
  RequestAccessResult result = future.Take();
  EXPECT_FALSE(result.approved);
  EXPECT_TRUE(result.reason.has_value());

  RegisterAndAttach("attached", "conv-1");
  EXPECT_FALSE(RequestAccess("attached", requested).approved);
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("attached"),
            NavigableAccessLevels());
}

// A read tab allows `kRead` only, and a write tab allows both levels.
TEST_F(AgentPermissionsManagerTest, ApprovesLevelsThatTaskAllows) {
  Agent::Conversation::Task& task = AddConversationWithTask("conv-1");
  task.permissions.allowed_read_tabs = {tabs::TabHandle(1)};
  task.permissions.allowed_write_tabs = {tabs::TabHandle(2)};
  navigables_["read-nav"] = {.tab = tabs::TabHandle(1)};
  navigables_["write-nav"] = {.tab = tabs::TabHandle(2)};
  RegisterAndAttach("session-1", "conv-1");

  EXPECT_EQ(RequestAccess("session-1", {{"read-nav", TabAccessLevel::kRead}}),
            RequestAccessResult{.approved = true});
  EXPECT_FALSE(
      RequestAccess("session-1", {{"read-nav", TabAccessLevel::kWrite}})
          .approved);
  EXPECT_TRUE(RequestAccess("session-1", {{"write-nav", TabAccessLevel::kRead}})
                  .approved);
  // A later request raises the granted level and never lowers it.
  EXPECT_TRUE(
      RequestAccess("session-1", {{"write-nav", TabAccessLevel::kWrite}})
          .approved);
  EXPECT_TRUE(RequestAccess("session-1", {{"write-nav", TabAccessLevel::kRead}})
                  .approved);

  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            NavigableAccessLevels({{"read-nav", TabAccessLevel::kRead},
                                   {"write-nav", TabAccessLevel::kWrite}}));
}

// A request is approved or refused as a whole.
TEST_F(AgentPermissionsManagerTest, RefusesWholeRequest) {
  Agent::Conversation::Task& task = AddConversationWithTask("conv-1");
  task.permissions.allowed_read_tabs = {tabs::TabHandle(1)};
  task.permissions.allowed_write_tabs = {tabs::TabHandle(2)};
  navigables_["read-nav"] = {.tab = tabs::TabHandle(1)};
  navigables_["write-nav"] = {.tab = tabs::TabHandle(2)};
  RegisterAndAttach("session-1", "conv-1");

  RequestAccessResult result =
      RequestAccess("session-1", {{"read-nav", TabAccessLevel::kWrite},
                                  {"write-nav", TabAccessLevel::kWrite}});
  EXPECT_FALSE(result.approved);
  EXPECT_TRUE(result.reason.has_value());
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            NavigableAccessLevels());

  // `kNone` is not a level that a session can request.
  EXPECT_FALSE(
      RequestAccess("session-1", {{"write-nav", TabAccessLevel::kNone}})
          .approved);
}

TEST_F(AgentPermissionsManagerTest,
       RefusesUnlistedTabUnknownNavigableAndMissingResolver) {
  AddConversationWithTask("conv-1").permissions.allowed_write_tabs = {
      tabs::TabHandle(1)};
  navigables_["listed"] = {.tab = tabs::TabHandle(1)};
  navigables_["unlisted"] = {.tab = tabs::TabHandle(2)};
  RegisterAndAttach("with-resolver", "conv-1");

  EXPECT_FALSE(
      RequestAccess("with-resolver", {{"unlisted", TabAccessLevel::kRead}})
          .approved);
  EXPECT_FALSE(
      RequestAccess("with-resolver", {{"missing", TabAccessLevel::kRead}})
          .approved);

  ASSERT_TRUE(manager_.RegisterSession("without-resolver"));
  ASSERT_TRUE(manager_.AttachSession("without-resolver", "conv-1"));
  EXPECT_FALSE(
      RequestAccess("without-resolver", {{"listed", TabAccessLevel::kRead}})
          .approved);
}

TEST_F(AgentPermissionsManagerTest, RefusesNullTabHandle) {
  AddConversationWithTask("conv-1").permissions.allowed_write_tabs = {
      tabs::TabHandle::Null()};
  navigables_["null-tab"] = NavigableInfo{};
  RegisterAndAttach("session-1", "conv-1");

  EXPECT_FALSE(RequestAccess("session-1", {{"null-tab", TabAccessLevel::kRead}})
                   .approved);
}

// Unregistering a session drops its pending `RequestAccess()` callback without
// affecting other active sessions.
TEST_F(AgentPermissionsManagerTest, UnregisterDropsPendingCallback) {
  constexpr char kUnregisteredId[] = "unregistered-session";
  constexpr char kActiveId[] = "active-session";
  ASSERT_TRUE(manager_.RegisterSession(kUnregisteredId));
  ASSERT_TRUE(manager_.RegisterSession(kActiveId));

  const NavigableAccessLevels requested = {{"nav-1", TabAccessLevel::kRead}};

  bool unregistered_callback_called = false;
  bool unregistered_callback_destroyed = false;
  manager_.RequestAccess(kUnregisteredId, requested,
                         MakeTrackedCallback(&unregistered_callback_called,
                                             &unregistered_callback_destroyed));

  base::test::TestFuture<RequestAccessResult> active_future;
  manager_.RequestAccess(kActiveId, requested, active_future.GetCallback());

  manager_.UnregisterSession(kUnregisteredId);

  ASSERT_TRUE(
      base::test::RunUntil([&] { return unregistered_callback_destroyed; }));
  EXPECT_FALSE(unregistered_callback_called);
  EXPECT_FALSE(active_future.Take().approved);
}

// Re-registering the same session ID after unregistering still drops pending
// `RequestAccess()` callbacks from the old session while delivering replies for
// the new session.
TEST_F(AgentPermissionsManagerTest,
       ReregisterWithSameIdDropsOldPendingCallback) {
  constexpr char kSessionId[] = "session-1";
  ASSERT_TRUE(manager_.RegisterSession(kSessionId));

  bool first_callback_called = false;
  bool first_callback_destroyed = false;
  manager_.RequestAccess(
      kSessionId, {{"nav-1", TabAccessLevel::kRead}},
      MakeTrackedCallback(&first_callback_called, &first_callback_destroyed));

  manager_.UnregisterSession(kSessionId);
  ASSERT_TRUE(manager_.RegisterSession(kSessionId));

  base::test::TestFuture<RequestAccessResult> second_future;
  manager_.RequestAccess(kSessionId, {{"nav-2", TabAccessLevel::kWrite}},
                         second_future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([&] { return first_callback_destroyed; }));
  EXPECT_FALSE(first_callback_called);
  EXPECT_FALSE(second_future.Take().approved);
}

// If task permissions shrink for one navigable in a multi-navigable request
// before the reply runs, the whole request is refused and `granted_access` is
// not updated for any navigable.
TEST_F(AgentPermissionsManagerTest,
       PartialRevocationBeforeReplyLeavesGrantedAccessEmpty) {
  Agent::Conversation::Task& task = AddConversationWithTask("conv-1");
  task.permissions.allowed_write_tabs = {tabs::TabHandle(1)};
  task.permissions.allowed_read_tabs = {tabs::TabHandle(2)};
  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};
  navigables_["nav-2"] = {.tab = tabs::TabHandle(2)};
  RegisterAndAttach("session-1", "conv-1");

  base::test::TestFuture<RequestAccessResult> future;
  manager_.RequestAccess(
      "session-1",
      {{"nav-1", TabAccessLevel::kWrite}, {"nav-2", TabAccessLevel::kRead}},
      future.GetCallback());
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            NavigableAccessLevels());

  // Revoke tab 2 before the posted reply runs.
  task.permissions.allowed_read_tabs.clear();

  EXPECT_FALSE(future.Take().approved);
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            NavigableAccessLevels());
}

// Destroying the manager drops pending callbacks.
TEST_F(AgentPermissionsManagerTest, DestructionDropsPendingCallback) {
  auto manager = std::make_unique<AgentPermissionsManager>(MakeLookup());
  constexpr char kSessionId[] = "session-1";
  ASSERT_TRUE(manager->RegisterSession(kSessionId));

  bool callback_called = false;
  bool callback_destroyed = false;
  manager->RequestAccess(
      kSessionId, {{"nav-1", TabAccessLevel::kRead}},
      MakeTrackedCallback(&callback_called, &callback_destroyed));

  manager.reset();

  ASSERT_TRUE(base::test::RunUntil([&] { return callback_destroyed; }));
  EXPECT_FALSE(callback_called);
}

// Pausing actuation refuses new and in-flight write requests, caps granted
// access at `kRead` (for both write-only and write+read tabs, since write
// implies read), leaves read-only and unrelated tabs untouched, and permits
// re-requesting write access after resuming.
TEST_F(AgentPermissionsManagerTest, PauseActuationEnforcesAndLowersAccess) {
  const tabs::TabHandle kWriteOnlyTab(1);
  const tabs::TabHandle kWriteAndReadTab(2);
  const tabs::TabHandle kReadOnlyTab(3);
  const tabs::TabHandle kUnpausedTab(4);

  Agent::Conversation::Task& task = AddConversationWithTask("conv-1");
  task.permissions.allowed_write_tabs = {kWriteOnlyTab, kWriteAndReadTab,
                                         kUnpausedTab};
  task.permissions.allowed_read_tabs = {kWriteAndReadTab, kReadOnlyTab};
  navigables_["nav-write-only"] = {.tab = kWriteOnlyTab};
  navigables_["nav-write-read"] = {.tab = kWriteAndReadTab};
  navigables_["nav-read-only"] = {.tab = kReadOnlyTab};
  navigables_["nav-other"] = {.tab = kUnpausedTab};
  RegisterAndAttach("session-1", "conv-1");

  ASSERT_TRUE(
      RequestAccess("session-1", {{"nav-write-only", TabAccessLevel::kWrite},
                                  {"nav-write-read", TabAccessLevel::kWrite},
                                  {"nav-read-only", TabAccessLevel::kRead},
                                  {"nav-other", TabAccessLevel::kWrite}})
          .approved);

  std::vector<std::pair<NavigableAccessLevels, std::optional<std::string>>>
      changes;
  manager_.SetOnAccessChanged(
      "session-1",
      base::BindRepeating(
          [](std::vector<std::pair<NavigableAccessLevels,
                                   std::optional<std::string>>>* out,
             const NavigableAccessLevels& levels,
             std::optional<std::string> reason) {
            out->emplace_back(levels, std::move(reason));
          },
          &changes));

  // Pausing a write-only tab caps it at `kRead` and notifies the listener.
  paused_tabs_.insert(kWriteOnlyTab);
  manager_.OnTabActuationPaused(kWriteOnlyTab);
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_EQ(changes[0].first,
            (NavigableAccessLevels{{"nav-write-only", TabAccessLevel::kRead}}));
  EXPECT_EQ(changes[0].second, "Tab actuation is paused by the user.");
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            (NavigableAccessLevels{{"nav-write-only", TabAccessLevel::kRead},
                                   {"nav-write-read", TabAccessLevel::kWrite},
                                   {"nav-read-only", TabAccessLevel::kRead},
                                   {"nav-other", TabAccessLevel::kWrite}}));

  // New `kRead` requests succeed, while `kWrite` requests are refused with the
  // pause reason.
  EXPECT_TRUE(
      RequestAccess("session-1", {{"nav-write-only", TabAccessLevel::kRead}})
          .approved);
  RequestAccessResult refused =
      RequestAccess("session-1", {{"nav-write-only", TabAccessLevel::kWrite}});
  EXPECT_FALSE(refused.approved);
  EXPECT_EQ(refused.reason, "Tab actuation is paused by the user.");

  // Pausing a tab in both sets behaves identically: lowers to `kRead`, allows
  // `kRead`, and refuses `kWrite` with the pause reason.
  paused_tabs_.insert(kWriteAndReadTab);
  manager_.OnTabActuationPaused(kWriteAndReadTab);
  ASSERT_EQ(changes.size(), 2u);
  EXPECT_EQ(changes[1].first,
            (NavigableAccessLevels{{"nav-write-read", TabAccessLevel::kRead}}));
  EXPECT_EQ(changes[1].second, "Tab actuation is paused by the user.");
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            (NavigableAccessLevels{{"nav-write-only", TabAccessLevel::kRead},
                                   {"nav-write-read", TabAccessLevel::kRead},
                                   {"nav-read-only", TabAccessLevel::kRead},
                                   {"nav-other", TabAccessLevel::kWrite}}));
  EXPECT_TRUE(
      RequestAccess("session-1", {{"nav-write-read", TabAccessLevel::kRead}})
          .approved);
  RequestAccessResult refused_both =
      RequestAccess("session-1", {{"nav-write-read", TabAccessLevel::kWrite}});
  EXPECT_FALSE(refused_both.approved);
  EXPECT_EQ(refused_both.reason, "Tab actuation is paused by the user.");

  // Pausing a tab that is read-only for this task does not notify, keeps
  // `kRead`, and refuses `kWrite` with the normal not-allowed reason.
  paused_tabs_.insert(kReadOnlyTab);
  manager_.OnTabActuationPaused(kReadOnlyTab);
  EXPECT_EQ(changes.size(), 2u);
  EXPECT_TRUE(
      RequestAccess("session-1", {{"nav-read-only", TabAccessLevel::kRead}})
          .approved);
  RequestAccessResult refused_read_only =
      RequestAccess("session-1", {{"nav-read-only", TabAccessLevel::kWrite}});
  EXPECT_FALSE(refused_read_only.approved);
  EXPECT_EQ(refused_read_only.reason,
            "The active task does not allow the requested access.");

  // Calling `OnTabActuationPaused` again when already lowered is a no-op.
  manager_.OnTabActuationPaused(kWriteAndReadTab);
  EXPECT_EQ(changes.size(), 2u);

  // Resuming allows re-granting write access, while an in-flight request
  // paused before its reply executes is refused and stays at `kRead`.
  paused_tabs_.erase(kWriteOnlyTab);
  EXPECT_TRUE(
      RequestAccess("session-1", {{"nav-write-only", TabAccessLevel::kWrite}})
          .approved);

  base::test::TestFuture<RequestAccessResult> in_flight;
  manager_.RequestAccess("session-1",
                         {{"nav-write-only", TabAccessLevel::kWrite}},
                         in_flight.GetCallback());
  paused_tabs_.insert(kWriteOnlyTab);
  manager_.OnTabActuationPaused(kWriteOnlyTab);
  RequestAccessResult in_flight_result = in_flight.Take();
  EXPECT_FALSE(in_flight_result.approved);
  EXPECT_EQ(in_flight_result.reason, "Tab actuation is paused by the user.");
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            (NavigableAccessLevels{{"nav-write-only", TabAccessLevel::kRead},
                                   {"nav-write-read", TabAccessLevel::kRead},
                                   {"nav-read-only", TabAccessLevel::kRead},
                                   {"nav-other", TabAccessLevel::kWrite}}));
}

// Re-entrant `UnregisterSession()` inside an `AccessChangedCallback` skips the
// unregistered session without dereferencing freed state.
TEST_F(AgentPermissionsManagerTest,
       OnTabActuationPausedHandlesReentrantUnregister) {
  const tabs::TabHandle kTab(7);
  AddConversationWithTask("conv-1").permissions.allowed_write_tabs = {kTab};
  navigables_["nav-1"] = {.tab = kTab};
  RegisterAndAttach("session-1", "conv-1");
  RegisterAndAttach("session-2", "conv-1");
  ASSERT_TRUE(
      RequestAccess("session-1", {{"nav-1", TabAccessLevel::kWrite}}).approved);
  ASSERT_TRUE(
      RequestAccess("session-2", {{"nav-1", TabAccessLevel::kWrite}}).approved);

  bool session2_notified = false;
  manager_.SetOnAccessChanged(
      "session-1",
      base::BindRepeating(
          [](AgentPermissionsManager* manager, const NavigableAccessLevels&,
             std::optional<std::string>) {
            manager->UnregisterSession("session-2");
          },
          &manager_));
  manager_.SetOnAccessChanged(
      "session-2",
      base::BindRepeating([](bool* called, const NavigableAccessLevels&,
                             std::optional<std::string>) { *called = true; },
                          &session2_notified));

  paused_tabs_.insert(kTab);
  manager_.OnTabActuationPaused(kTab);
  EXPECT_FALSE(session2_notified);
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-2"), std::nullopt);
}

// `ReconcileSessions()` lowers or clears granted access when task permissions
// shrink or the task stops, notifies only affected sessions, and refuses
// in-flight requests whose target access was lowered.
TEST_F(AgentPermissionsManagerTest, ReconcileSessionsRevokesGrants) {
  AddConversationWithTask("conv-1").permissions.allowed_write_tabs = {
      tabs::TabHandle(1), tabs::TabHandle(2)};
  AddConversationWithTask("conv-2").permissions.allowed_write_tabs = {
      tabs::TabHandle(3)};
  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};
  navigables_["nav-2"] = {.tab = tabs::TabHandle(2)};
  navigables_["nav-3"] = {.tab = tabs::TabHandle(3)};

  RegisterAndAttach("session-1", "conv-1");
  RegisterAndAttach("session-2", "conv-2");

  struct AccessChange {
    NavigableAccessLevels navigables;
    std::optional<std::string> reason;
  };
  std::vector<AccessChange> changes1;
  std::vector<AccessChange> changes2;
  manager_.SetOnAccessChanged(
      "session-1", base::BindRepeating(
                       [](std::vector<AccessChange>* out,
                          const NavigableAccessLevels& navigables,
                          std::optional<std::string> reason) {
                         out->push_back({navigables, std::move(reason)});
                       },
                       &changes1));
  manager_.SetOnAccessChanged(
      "session-2", base::BindRepeating(
                       [](std::vector<AccessChange>* out,
                          const NavigableAccessLevels& navigables,
                          std::optional<std::string> reason) {
                         out->push_back({navigables, std::move(reason)});
                       },
                       &changes2));

  ASSERT_TRUE(RequestAccess("session-1", {{"nav-1", TabAccessLevel::kWrite},
                                          {"nav-2", TabAccessLevel::kWrite}})
                  .approved);
  ASSERT_TRUE(
      RequestAccess("session-2", {{"nav-3", TabAccessLevel::kWrite}}).approved);

  // Reconciling with unchanged or expanded permissions does not notify.
  conversations_[0].active_task->permissions.allowed_read_tabs = {
      tabs::TabHandle(1)};
  manager_.ReconcileSessions("conv-1", "unchanged");
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(changes1.empty());
  EXPECT_TRUE(changes2.empty());

  // Downgrade tab 1 to read-only and remove tab 2 completely. Granted access
  // updates immediately while the listener runs asynchronously.
  conversations_[0].active_task->permissions.allowed_write_tabs.clear();
  conversations_[0].active_task->permissions.allowed_read_tabs = {
      tabs::TabHandle(1)};
  manager_.ReconcileSessions("conv-1", "Task permissions changed.");
  EXPECT_TRUE(changes1.empty());
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            NavigableAccessLevels({{"nav-1", TabAccessLevel::kRead}}));
  task_environment_.RunUntilIdle();
  ASSERT_EQ(changes1.size(), 1u);
  EXPECT_EQ(changes1[0].navigables,
            NavigableAccessLevels({{"nav-1", TabAccessLevel::kRead},
                                   {"nav-2", TabAccessLevel::kNone}}));
  EXPECT_EQ(changes1[0].reason, "Task permissions changed.");
  EXPECT_TRUE(changes2.empty());

  // Start an in-flight RequestAccess on nav-1, then stop the task before the
  // posted reply runs: the in-flight request must be refused and the remaining
  // grant revoked asynchronously.
  base::test::TestFuture<RequestAccessResult> inflight_future;
  manager_.RequestAccess("session-1", {{"nav-1", TabAccessLevel::kRead}},
                         inflight_future.GetCallback());
  conversations_[0].active_task.reset();
  manager_.ReconcileSessions("conv-1", "The task stopped.");
  EXPECT_EQ(changes1.size(), 1u);
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            NavigableAccessLevels());
  RequestAccessResult inflight_result = inflight_future.Take();
  EXPECT_FALSE(inflight_result.approved);
  EXPECT_TRUE(inflight_result.reason.has_value());
  task_environment_.RunUntilIdle();
  ASSERT_EQ(changes1.size(), 2u);
  EXPECT_EQ(changes1[1].navigables,
            NavigableAccessLevels({{"nav-1", TabAccessLevel::kNone}}));
  EXPECT_EQ(changes1[1].reason, "The task stopped.");
  EXPECT_TRUE(changes2.empty());

  // Subsequent actuation pause on the revoked tab emits nothing since
  // `granted_tabs` was cleared along with `granted_access`.
  paused_tabs_.insert(tabs::TabHandle(1));
  manager_.OnTabActuationPaused(tabs::TabHandle(1));
  EXPECT_EQ(changes1.size(), 2u);
}

// `ReconcileSessions(std::nullopt, ...)` delivers notifications asynchronously
// and drops pending notifications for sessions that are unregistered or whose
// listener is cleared before delivery.
TEST_F(AgentPermissionsManagerTest,
       ReconcileSessionsDropsPendingNotificationOnUnregister) {
  AddConversationWithTask("conv-1").permissions.allowed_write_tabs = {
      tabs::TabHandle(1)};
  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};
  RegisterAndAttach("session-1", "conv-1");
  RegisterAndAttach("session-2", "conv-1");
  RegisterAndAttach("session-3", "conv-1");
  ASSERT_TRUE(
      RequestAccess("session-1", {{"nav-1", TabAccessLevel::kWrite}}).approved);
  ASSERT_TRUE(
      RequestAccess("session-2", {{"nav-1", TabAccessLevel::kWrite}}).approved);
  ASSERT_TRUE(
      RequestAccess("session-3", {{"nav-1", TabAccessLevel::kWrite}}).approved);

  bool session1_notified = false;
  bool session2_notified = false;
  bool session3_notified = false;
  auto record = [](bool* notified, const NavigableAccessLevels&,
                   std::optional<std::string>) { *notified = true; };
  manager_.SetOnAccessChanged("session-1",
                              base::BindRepeating(record, &session1_notified));
  manager_.SetOnAccessChanged("session-2",
                              base::BindRepeating(record, &session2_notified));
  manager_.SetOnAccessChanged("session-3",
                              base::BindRepeating(record, &session3_notified));

  conversations_[0].active_task.reset();
  manager_.ReconcileSessions(std::nullopt, "The conversation ended.");
  // Listeners are not invoked synchronously.
  EXPECT_FALSE(session1_notified);
  EXPECT_FALSE(session2_notified);
  EXPECT_FALSE(session3_notified);

  manager_.UnregisterSession("session-2");
  manager_.SetOnAccessChanged("session-3", {});
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(session1_notified);
  EXPECT_FALSE(session2_notified);
  EXPECT_FALSE(session3_notified);
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-2"), std::nullopt);
}

// `DetachSessionsForConversation()` permanently detaches sessions bound to the
// target conversation, revokes their grants asynchronously, rejects
// re-attachment, and prevents regaining access if the conversation ID starts a
// new task later.
TEST_F(AgentPermissionsManagerTest, DetachSessionsForConversation) {
  AddConversationWithTask("task-1").permissions.allowed_write_tabs = {
      tabs::TabHandle(1)};
  AddConversationWithTask("task-2").permissions.allowed_write_tabs = {
      tabs::TabHandle(2)};
  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};
  navigables_["nav-2"] = {.tab = tabs::TabHandle(2)};

  RegisterAndAttach("session-1", "task-1");
  RegisterAndAttach("session-2", "task-2");
  ASSERT_TRUE(
      RequestAccess("session-1", {{"nav-1", TabAccessLevel::kWrite}}).approved);
  ASSERT_TRUE(
      RequestAccess("session-2", {{"nav-2", TabAccessLevel::kWrite}}).approved);

  std::vector<std::pair<NavigableAccessLevels, std::optional<std::string>>>
      changes1;
  bool session2_notified = false;
  manager_.SetOnAccessChanged(
      "session-1",
      base::BindRepeating(
          [](std::vector<std::pair<NavigableAccessLevels,
                                   std::optional<std::string>>>* out,
             const NavigableAccessLevels& navigables,
             std::optional<std::string> reason) {
            out->emplace_back(navigables, std::move(reason));
          },
          &changes1));
  manager_.SetOnAccessChanged(
      "session-2",
      base::BindRepeating([](bool* called, const NavigableAccessLevels&,
                             std::optional<std::string>) { *called = true; },
                          &session2_notified));

  manager_.DetachSessionsForConversation("task-1", "The task stopped.");
  EXPECT_EQ(manager_.GetGrantedAccessForTesting("session-1"),
            NavigableAccessLevels());
  task_environment_.RunUntilIdle();
  ASSERT_EQ(changes1.size(), 1u);
  EXPECT_EQ(changes1[0].first,
            NavigableAccessLevels({{"nav-1", TabAccessLevel::kNone}}));
  EXPECT_EQ(changes1[0].second, "The task stopped.");
  EXPECT_FALSE(session2_notified);

  // Even while task-1 still has an active task (or is restarted with the same
  // ID), the detached session cannot regain access or re-attach to any task.
  EXPECT_FALSE(
      RequestAccess("session-1", {{"nav-1", TabAccessLevel::kWrite}}).approved);
  EXPECT_FALSE(manager_.AttachSession("session-1", "task-1"));
  EXPECT_FALSE(manager_.AttachSession("session-1", "task-2"));

  // Unrelated sessions remain attached and unaffected.
  EXPECT_TRUE(
      RequestAccess("session-2", {{"nav-2", TabAccessLevel::kWrite}}).approved);
}

// `RequestAccess()` CHECK-fails for an unregistered session, and
// `SetOnAccessChanged()` ignores it.
TEST(AgentPermissionsManagerDeathTest,
     RequestAccessForUnregisteredSessionCrashes) {
  AgentPermissionsManager manager(base::BindRepeating(
      [](std::string_view) -> const Agent::Conversation* { return nullptr; }));
  constexpr char kSessionId[] = "session-1";
  ASSERT_TRUE(manager.RegisterSession(kSessionId));
  manager.UnregisterSession(kSessionId);

  manager.SetOnAccessChanged(kSessionId, base::DoNothing());
  EXPECT_CHECK_DEATH(manager.RequestAccess(kSessionId, {}, base::DoNothing()));
}

}  // namespace
}  // namespace agents
