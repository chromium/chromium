// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_browser_agent.h"

#import <memory>
#import <optional>

#import "base/memory/raw_ptr.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "components/actor/core/task_source_info.h"
#import "components/sessions/core/session_id.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/actor_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {
using actor::ActorControlState;
}  // namespace

class ActorBrowserAgentTest : public PlatformTest {
 public:
  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    ConfigureProfileBuilder(builder);
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    mock_actor_overlay_handler_ =
        OCMProtocolMock(@protocol(ActorOverlayCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_actor_overlay_handler_
                     forProtocol:@protocol(ActorOverlayCommands)];

    ActorBrowserAgent::CreateForBrowser(browser_.get());
    agent_ = ActorBrowserAgent::FromBrowser(browser_.get());
  }

  // Appends a `WebState` with an `ActorTabHelper` to the `WebStateList`.
  web::FakeWebState* AppendActiveWebState() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web::FakeWebState* appended_web_state = web_state.get();
    ActorTabHelper::CreateForWebState(appended_web_state);
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    return appended_web_state;
  }

  // Activates the `WebState` at `index` and verifies that no overlay commands
  // are dispatched. Calls are counted rather than rejected because rejections
  // would also fire during teardown.
  void ActivateWebStateAndExpectNoOverlayCommands(int index) {
    __block int command_count = 0;
    void (^count_command)(NSInvocation*) = ^(NSInvocation*) {
      ++command_count;
    };
    OCMStub([mock_actor_overlay_handler_ hideActorOverlay])
        .andDo(count_command);
    OCMStub([mock_actor_overlay_handler_ showActorOverlayWithScrim])
        .andDo(count_command);
    OCMStub([mock_actor_overlay_handler_ showActorOverlayWithoutScrim])
        .andDo(count_command);
    browser_->GetWebStateList()->ActivateWebStateAt(index);
    EXPECT_EQ(0, command_count);
  }

 protected:
  // Allows subclasses to register testing factories before the profile is
  // built.
  virtual void ConfigureProfileBuilder(TestProfileIOS::Builder& builder) {
    // No-op.
  }

  // Task environment to support asynchronous runs.
  web::WebTaskEnvironment task_environment_;
  // Profile used for testing.
  std::unique_ptr<TestProfileIOS> profile_;
  // The `TestBrowser` instance used for testing.
  std::unique_ptr<TestBrowser> browser_;
  // Mock handler used to verify dispatched `ActorOverlayCommands`.
  id<ActorOverlayCommands> mock_actor_overlay_handler_;
  // The `ActorBrowserAgent` instance under test.
  raw_ptr<ActorBrowserAgent> agent_;
};

// Test that changing the active `WebState` updates the tab helper observation,
// and triggers the hide command.
TEST_F(ActorBrowserAgentTest, ActiveWebStateChange) {
  // 1. Appending the first `WebState` (inactive).
  web::FakeWebState* web_state1 = AppendActiveWebState();

  // 2. Setting it to actor-controlled.
  // Expect it to show.
  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithScrim]);
  ActorTabHelper::FromWebState(web_state1)
      ->SetControlState(ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  // 3. Appending a second `WebState` (inactive).
  // Expect it to hide the first one's UI.
  OCMExpect([mock_actor_overlay_handler_ hideActorOverlay]);
  web::FakeWebState* web_state2 = AppendActiveWebState();
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  // 4. Setting the second `WebState` to actor-controlled.
  // Expect it to show.
  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithScrim]);
  ActorTabHelper::FromWebState(web_state2)
      ->SetControlState(ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  // 5. Switching back to the first `WebState` (which is actor-controlled).
  // Expect no command since the control state is unchanged.
  ActivateWebStateAndExpectNoOverlayCommands(0);
}

// Tests that switching active tabs between `kActorControlled` and
// `kUserControlled` updates the scrim state, while switching between two
// `kUserControlled` tabs dispatches no command.
TEST_F(ActorBrowserAgentTest,
       ActiveWebStateChangeBetweenActorControlledAndUserControlled) {
  web::FakeWebState* web_state1 = AppendActiveWebState();
  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithScrim]);
  ActorTabHelper::FromWebState(web_state1)
      ->SetControlState(ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  OCMExpect([mock_actor_overlay_handler_ hideActorOverlay]);
  web::FakeWebState* web_state2 = AppendActiveWebState();
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithoutScrim]);
  ActorTabHelper::FromWebState(web_state2)
      ->SetControlState(ActorControlState::kUserControlled);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  // Switching from `kUserControlled` to `kActorControlled` shows scrim.
  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithScrim]);
  browser_->GetWebStateList()->ActivateWebStateAt(0);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  // Switching from `kActorControlled` to `kUserControlled` hides scrim.
  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithoutScrim]);
  browser_->GetWebStateList()->ActivateWebStateAt(1);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  // Append a third `WebState` and set it to `kUserControlled`.
  OCMExpect([mock_actor_overlay_handler_ hideActorOverlay]);
  web::FakeWebState* web_state3 = AppendActiveWebState();
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithoutScrim]);
  ActorTabHelper::FromWebState(web_state3)
      ->SetControlState(ActorControlState::kUserControlled);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  // Switching between two `kUserControlled` tabs dispatches no command.
  ActivateWebStateAndExpectNoOverlayCommands(1);
}

// Test that when the observed `ActorTabHelper` changes its control state, the
// browser agent dispatches the corresponding commands.
TEST_F(ActorBrowserAgentTest, TabHelperControlStateChange) {
  web::FakeWebState* web_state = AppendActiveWebState();

  // Test start control.
  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithScrim]);
  ActorTabHelper::FromWebState(web_state)->SetControlState(
      ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  // Test stop control.
  OCMExpect([mock_actor_overlay_handler_ hideActorOverlay]);
  ActorTabHelper::FromWebState(web_state)->SetControlState(
      ActorControlState::kInactive);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);
}

// Tests that `kUserControlled` transitions dispatch
// `-showActorOverlayWithoutScrim` and hide the overlay when returning to
// `kInactive`.
TEST_F(ActorBrowserAgentTest, TabHelperUserControlledTransitions) {
  web::FakeWebState* web_state = AppendActiveWebState();
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state);

  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithoutScrim]);
  tab_helper->SetControlState(ActorControlState::kUserControlled);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithScrim]);
  tab_helper->SetControlState(ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithoutScrim]);
  tab_helper->SetControlState(ActorControlState::kUserControlled);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  OCMExpect([mock_actor_overlay_handler_ hideActorOverlay]);
  tab_helper->SetControlState(ActorControlState::kInactive);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);
}

// Test that closing the active actor-controlled `WebState` correctly hides the
// UI.
TEST_F(ActorBrowserAgentTest, CloseActiveWebState) {
  web::FakeWebState* web_state = AppendActiveWebState();

  // Activate actor control.
  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithScrim]);
  ActorTabHelper::FromWebState(web_state)->SetControlState(
      ActorControlState::kActorControlled);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  // Close the active `WebState`.
  OCMExpect([mock_actor_overlay_handler_ hideActorOverlay]);
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kDefault);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);
}

// Tests that closing the active user-controlled `WebState` hides the overlay.
TEST_F(ActorBrowserAgentTest, CloseActiveUserControlledWebState) {
  web::FakeWebState* web_state = AppendActiveWebState();

  OCMExpect([mock_actor_overlay_handler_ showActorOverlayWithoutScrim]);
  ActorTabHelper::FromWebState(web_state)->SetControlState(
      ActorControlState::kUserControlled);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);

  OCMExpect([mock_actor_overlay_handler_ hideActorOverlay]);
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kDefault);
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler_);
}

// Fixture creating actor tasks, to test that they end when their tab closes.
class ActorBrowserAgentTaskTest : public ActorBrowserAgentTest {
 public:
  void SetUp() override {
    feature_list_.InitWithFeatures({kPageActionMenu, kActorTools, kGeminiActor},
                                   {});
    ActorBrowserAgentTest::SetUp();
    actor_service_ = actor::ActorServiceFactory::GetForProfile(profile_.get());
  }

  void TearDown() override {
    actor_service_ = nullptr;
    ActorBrowserAgentTest::TearDown();
  }

 protected:
  void ConfigureProfileBuilder(TestProfileIOS::Builder& builder) override {
    builder.AddTestingFactory(actor::ActorServiceFactory::GetInstance(),
                              actor::ActorServiceFactory::GetDefaultFactory());
  }

 public:
  // Appends a `WebState` controlled by a new task and waits until attached.
  web::FakeWebState* AppendControlledWebState() {
    web::FakeWebState* web_state = AppendActiveWebState();
    const actor::ActorTaskId task_id =
        actor_service_->CreateTask(actor::ActorTaskOptions(
            "Test Task",
            actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kTest,
                                  /*id=*/std::nullopt),
            policy_checker_.GetWeakPtr()));
    actor_service_->AddControlledWebState(task_id, web_state);
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return ActorTabHelper::FromWebState(web_state)->GetControlState() ==
             ActorControlState::kActorControlled;
    }));
    return web_state;
  }

  // Returns whether a task is active.
  bool HasActiveTask() {
    return actor_service_->GetActiveTaskState().has_value();
  }

  base::test::ScopedFeatureList feature_list_;
  actor::NullEnterprisePolicyChecker policy_checker_;
  raw_ptr<actor::ActorService> actor_service_;
};

// Tests that closing a tab ends the task controlling it, be it closed by the
// user or not.
TEST_F(ActorBrowserAgentTaskTest, ClosingControlledWebStateStopsTask) {
  ASSERT_TRUE(actor_service_);
  AppendControlledWebState();
  ASSERT_TRUE(HasActiveTask());

  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);

  ASSERT_TRUE(base::test::RunUntil([&]() { return !HasActiveTask(); }));

  AppendControlledWebState();
  ASSERT_TRUE(HasActiveTask());

  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kDefault);

  EXPECT_TRUE(base::test::RunUntil([&]() { return !HasActiveTask(); }));
}

// Tests that a task keeps running when it closes a tab it controls itself.
TEST_F(ActorBrowserAgentTaskTest, ClosingWebStateByTaskKeepsTask) {
  ASSERT_TRUE(actor_service_);
  web::FakeWebState* web_state = AppendControlledWebState();
  ActorTabHelper::FromWebState(web_state)->SetClosedByTask();

  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);
  actor::FlushCurrentSequence();

  EXPECT_TRUE(HasActiveTask());
}

// Tests that closing another tab, or detaching the controlled tab without
// closing it, leaves the task running.
TEST_F(ActorBrowserAgentTaskTest, OtherChangesKeepTask) {
  ASSERT_TRUE(actor_service_);
  AppendControlledWebState();
  AppendActiveWebState();

  browser_->GetWebStateList()->CloseWebStateAt(
      1, WebStateList::ClosingReason::kUserAction);
  std::unique_ptr<web::WebState> detached_web_state =
      browser_->GetWebStateList()->DetachWebStateAt(0);
  actor::FlushCurrentSequence();

  EXPECT_TRUE(HasActiveTask());
}

// Tests that `browser_id()` returns a valid, unique, and stable SessionID.
TEST_F(ActorBrowserAgentTest, BrowserId) {
  EXPECT_TRUE(agent_->browser_id().is_valid());

  // Test stability (multiple calls return same ID).
  SessionID initial_id = agent_->browser_id();
  EXPECT_EQ(initial_id, agent_->browser_id());

  // Test uniqueness with another regular browser.
  std::unique_ptr<TestBrowser> other_browser =
      std::make_unique<TestBrowser>(profile_.get());
  ActorBrowserAgent::CreateForBrowser(other_browser.get());
  ActorBrowserAgent* other_agent =
      ActorBrowserAgent::FromBrowser(other_browser.get());
  EXPECT_TRUE(other_agent->browser_id().is_valid());
  EXPECT_NE(agent_->browser_id(), other_agent->browser_id());

  // Test uniqueness with an inactive browser.
  Browser* inactive_browser = browser_->CreateInactiveBrowser();
  ActorBrowserAgent::CreateForBrowser(inactive_browser);
  ActorBrowserAgent* inactive_agent =
      ActorBrowserAgent::FromBrowser(inactive_browser);
  EXPECT_TRUE(inactive_agent->browser_id().is_valid());
  EXPECT_NE(agent_->browser_id(), inactive_agent->browser_id());

  // Test uniqueness with a temporary browser.
  std::unique_ptr<TestBrowser> temporary_browser =
      std::make_unique<TestBrowser>(
          profile_.get(), nil, std::make_unique<FakeWebStateListDelegate>(),
          Browser::Type::kTemporary);
  ActorBrowserAgent::CreateForBrowser(temporary_browser.get());
  ActorBrowserAgent* temporary_agent =
      ActorBrowserAgent::FromBrowser(temporary_browser.get());
  EXPECT_TRUE(temporary_agent->browser_id().is_valid());
  EXPECT_NE(agent_->browser_id(), temporary_agent->browser_id());
}
