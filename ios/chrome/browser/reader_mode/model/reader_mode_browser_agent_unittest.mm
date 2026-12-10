// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent.h"

#import <initializer_list>

#import "components/web_distiller/core/eligibility/reader_mode_eligibility.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent_delegate.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_test.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/contextual_panel_entrypoint_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_side_swipe_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_chip_commands.h"
#import "ios/chrome/browser/tabs/model/tabs_dependency_installer.h"
#import "ios/chrome/browser/tabs/model/tabs_dependency_installer_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {
constexpr char kTestURL[] = "https://www.example.com";

class MockReaderModeTabsDependencyInstaller : public TabsDependencyInstaller {
 public:
  MockReaderModeTabsDependencyInstaller() = default;
  ~MockReaderModeTabsDependencyInstaller() override = default;

  MOCK_METHOD(void,
              OnWebStateInserted,
              (web::WebState * web_state),
              (override));
  MOCK_METHOD(void, OnWebStateRemoved, (web::WebState * web_state), (override));
  MOCK_METHOD(void, OnWebStateDeleted, (web::WebState * web_state), (override));
  MOCK_METHOD(void,
              OnActiveWebStateChanged,
              (web::WebState * old_active, web::WebState* new_active),
              (override));
};
}  // namespace

// Test suite for ReaderModeBrowserAgent.
class ReaderModeBrowserAgentTest : public ReaderModeTest {
 public:
  void SetUp() override {
    ReaderModeTest::SetUp();

    test_browser_ = std::make_unique<TestBrowser>(profile());
    TabsDependencyInstallerManager::CreateForBrowser(test_browser_.get());
    ReaderModeBrowserAgent::CreateForBrowser(test_browser_.get());

    delegate_ = OCMProtocolMock(@protocol(ReaderModeBrowserAgentDelegate));
    GetReaderModeBrowserAgent()->SetDelegate(delegate_);

    side_swipe_handler_ = OCMProtocolMock(@protocol(PageSideSwipeCommands));
    [test_browser_->GetCommandDispatcher()
        startDispatchingToTarget:side_swipe_handler_
                     forProtocol:@protocol(PageSideSwipeCommands)];

    fake_reader_mode_chip_handler_ =
        OCMProtocolMock(@protocol(ReaderModeChipCommands));
    [test_browser_->GetCommandDispatcher()
        startDispatchingToTarget:fake_reader_mode_chip_handler_
                     forProtocol:@protocol(ReaderModeChipCommands)];

    contextual_panel_entrypoint_handler_ =
        OCMProtocolMock(@protocol(ContextualPanelEntrypointCommands));
    [test_browser_->GetCommandDispatcher()
        startDispatchingToTarget:contextual_panel_entrypoint_handler_
                     forProtocol:@protocol(ContextualPanelEntrypointCommands)];

    // Initialize the WebStateList.
    InsertWebState();
    InsertWebState();
    InsertWebState();
    InsertWebState();
    GetWebStateList()->ActivateWebStateAt(0);

    bool success;
    EnableReaderMode(GetWebStateList()->GetWebStateAt(1),
                     ReaderModeAccessPoint::kContextualChip);
    success = WaitForAvailableReaderModeContentInWebState(
        GetWebStateList()->GetWebStateAt(1));
    DCHECK(success);

    EnableReaderMode(GetWebStateList()->GetWebStateAt(3),
                     ReaderModeAccessPoint::kContextualChip);
    success = WaitForAvailableReaderModeContentInWebState(
        GetWebStateList()->GetWebStateAt(3));
    DCHECK(success);
  }

  void TearDown() override {
    if (ReaderModeBrowserAgent* agent = GetReaderModeBrowserAgent()) {
      agent->SetDelegate(nil);
    }
  }

  // Inserts a FakeWebState with a ReaderModeTabHelper in the WebStateList.
  void InsertWebState() {
    std::unique_ptr<web::FakeWebState> web_state = CreateWebState();
    GURL test_url = GURL(kTestURL);
    web_state->SetCurrentURL(test_url);
    SetReaderModeState(
        web_state.get(), test_url,
        web_distiller::ReaderModeEligibility::kReaderModeEligible, "content");

    GetWebStateList()->InsertWebState(std::move(web_state));
  }

  // Returns the browser's WebStateList.
  WebStateList* GetWebStateList() { return test_browser_->GetWebStateList(); }

  // Returns the active WebState.
  web::WebState* GetActiveWebState() {
    return GetWebStateList()->GetActiveWebState();
  }

  // Returns the ReaderModeBrowserAgent.
  ReaderModeBrowserAgent* GetReaderModeBrowserAgent() {
    return ReaderModeBrowserAgent::FromBrowser(test_browser_.get());
  }

  // Activates a web state that expects Reader mode to be displayed.
  void ActivateWebStateWithReaderModeAt(int index) {
    GetWebStateList()->ActivateWebStateAt(index);
    bool success = WaitForAvailableReaderModeContentInWebState(
        GetWebStateList()->GetWebStateAt(index));
    DCHECK(success);
  }

  // Returns the Reader mode WebState for the tab at `index`.
  web::WebState* GetReaderModeWebStateAt(int index) {
    return ReaderModeTabHelper::FromWebState(
               GetWebStateList()->GetWebStateAt(index))
        ->GetReaderModeWebState();
  }

  // Registers `installer` with the browser's `TabsDependencyInstallerManager`
  // and verifies initial installation for the fixture's active Reader mode
  // WebStates (tabs 1 and 3).
  void AddReaderModeDependencyInstaller(
      MockReaderModeTabsDependencyInstaller& installer) {
    web::WebState* reader_mode_web_state_1 = GetReaderModeWebStateAt(1);
    web::WebState* reader_mode_web_state_3 = GetReaderModeWebStateAt(3);
    ASSERT_TRUE(reader_mode_web_state_1);
    ASSERT_TRUE(reader_mode_web_state_3);
    EXPECT_CALL(installer, OnWebStateInserted(reader_mode_web_state_1));
    EXPECT_CALL(installer, OnWebStateInserted(reader_mode_web_state_3));
    TabsDependencyInstallerManager::FromBrowser(test_browser_.get())
        ->AddInstaller(&installer);
    testing::Mock::VerifyAndClearExpectations(&installer);
  }

  // Unregisters `installer` from the browser's
  // `TabsDependencyInstallerManager`, expecting `OnWebStateRemoved` for each
  // WebState in `remaining_web_states`.
  void RemoveReaderModeDependencyInstaller(
      MockReaderModeTabsDependencyInstaller& installer,
      std::initializer_list<web::WebState*> remaining_web_states) {
    for (web::WebState* web_state : remaining_web_states) {
      EXPECT_CALL(installer, OnWebStateRemoved(web_state));
    }
    TabsDependencyInstallerManager::FromBrowser(test_browser_.get())
        ->RemoveInstaller(&installer);
  }

 protected:
  std::unique_ptr<TestBrowser> test_browser_;
  id fake_reader_mode_chip_handler_;
  id side_swipe_handler_;
  id contextual_panel_entrypoint_handler_;
  id delegate_;
};

// Tests that the Reader mode UI is shown/dismissed when changing the current
// active WebState in the WebStateList.
TEST_F(ReaderModeBrowserAgentTest, ChangingActiveWebState) {
  OCMExpect([delegate_ readerModeBrowserAgent:GetReaderModeBrowserAgent()
                          showContentAnimated:NO]);
  OCMExpect([fake_reader_mode_chip_handler_ showReaderModeChip]);
  OCMExpect([contextual_panel_entrypoint_handler_
      cancelContextualPanelEntrypointLoudMoment]);
  ActivateWebStateWithReaderModeAt(1);
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);
  EXPECT_OCMOCK_VERIFY(contextual_panel_entrypoint_handler_);

  OCMExpect([delegate_ readerModeBrowserAgent:GetReaderModeBrowserAgent()
                          hideContentAnimated:NO]);
  OCMExpect([fake_reader_mode_chip_handler_ hideReaderModeChip]);
  GetWebStateList()->ActivateWebStateAt(0);
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);

  OCMExpect([delegate_ readerModeBrowserAgent:GetReaderModeBrowserAgent()
                          showContentAnimated:NO]);
  OCMExpect([fake_reader_mode_chip_handler_ showReaderModeChip]);
  OCMExpect([contextual_panel_entrypoint_handler_
      cancelContextualPanelEntrypointLoudMoment]);
  ActivateWebStateWithReaderModeAt(3);
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);
  EXPECT_OCMOCK_VERIFY(contextual_panel_entrypoint_handler_);

  OCMExpect([delegate_ readerModeBrowserAgent:GetReaderModeBrowserAgent()
                          hideContentAnimated:NO]);
  OCMExpect([fake_reader_mode_chip_handler_ hideReaderModeChip]);
  GetWebStateList()->ActivateWebStateAt(WebStateList::kInvalidIndex);
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);
}

// Tests that the Reader mode UI is not dismissed when moving the active
// WebState while the Reader mode UI is presented.
TEST_F(ReaderModeBrowserAgentTest, MovingActiveWebState) {
  OCMExpect([delegate_ readerModeBrowserAgent:GetReaderModeBrowserAgent()
                          showContentAnimated:NO]);
  OCMExpect([fake_reader_mode_chip_handler_ showReaderModeChip]);
  OCMExpect([contextual_panel_entrypoint_handler_
      cancelContextualPanelEntrypointLoudMoment]);
  ActivateWebStateWithReaderModeAt(1);
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);
  EXPECT_OCMOCK_VERIFY(contextual_panel_entrypoint_handler_);

  // No call to `hideReaderMode` is expected.
  GetWebStateList()->MoveWebStateAt(1, 0);
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);
  EXPECT_OCMOCK_VERIFY(contextual_panel_entrypoint_handler_);
}

// Tests that the Reader mode UI is shown/dismissed when Reader mode is
// activated/deactivated in the currently active WebState.
TEST_F(ReaderModeBrowserAgentTest, ChangingReaderModeStatus) {
  OCMExpect([delegate_ readerModeBrowserAgent:GetReaderModeBrowserAgent()
                          showContentAnimated:YES]);
  OCMExpect([fake_reader_mode_chip_handler_ showReaderModeChip]);
  OCMExpect([contextual_panel_entrypoint_handler_
      cancelContextualPanelEntrypointLoudMoment]);
  EnableReaderMode(GetActiveWebState(), ReaderModeAccessPoint::kContextualChip);
  EXPECT_TRUE(WaitForAvailableReaderModeContentInWebState(GetActiveWebState()));
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);
  EXPECT_OCMOCK_VERIFY(contextual_panel_entrypoint_handler_);

  OCMExpect([delegate_ readerModeBrowserAgent:GetReaderModeBrowserAgent()
                          hideContentAnimated:YES]);
  OCMExpect([fake_reader_mode_chip_handler_ hideReaderModeChip]);
  DisableReaderMode(GetActiveWebState());
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);
}

// Tests that the Reader mode UI is hidden when a navigation occurs in the
// active WebState.
TEST_F(ReaderModeBrowserAgentTest, NavigationInActiveWebState) {
  // Show reader mode.
  OCMExpect([delegate_ readerModeBrowserAgent:GetReaderModeBrowserAgent()
                          showContentAnimated:NO]);
  OCMExpect([fake_reader_mode_chip_handler_ showReaderModeChip]);
  OCMExpect([contextual_panel_entrypoint_handler_
      cancelContextualPanelEntrypointLoudMoment]);
  GetWebStateList()->ActivateWebStateAt(1);
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);
  EXPECT_OCMOCK_VERIFY(contextual_panel_entrypoint_handler_);

  // Expect reader mode to be hidden without animation.
  OCMExpect([delegate_ readerModeBrowserAgent:GetReaderModeBrowserAgent()
                          hideContentAnimated:NO]);
  OCMExpect([fake_reader_mode_chip_handler_ hideReaderModeChip]);

  // Navigate to a new page.
  LoadWebpage(static_cast<web::FakeWebState*>(GetActiveWebState()), GURL());

  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);
}

// Tests that ObserverBridge receives notifications when Reader mode is shown or
// hidden.
TEST_F(ReaderModeBrowserAgentTest, ObserverBridgeNotifications) {
  id observer_mock =
      OCMProtocolMock(@protocol(ReaderModeBrowserAgentObserving));
  auto bridge =
      std::make_unique<ReaderModeBrowserAgentObserverBridge>(observer_mock);
  base::ScopedObservation<ReaderModeBrowserAgent,
                          ReaderModeBrowserAgent::Observer>
      scoped_observation{bridge.get()};
  scoped_observation.Observe(GetReaderModeBrowserAgent());

  OCMExpect([observer_mock readerModeBrowserAgent:GetReaderModeBrowserAgent()
                               didShowModeContent:YES]);
  EnableReaderMode(GetActiveWebState(), ReaderModeAccessPoint::kContextualChip);
  EXPECT_TRUE(WaitForAvailableReaderModeContentInWebState(GetActiveWebState()));
  EXPECT_OCMOCK_VERIFY(observer_mock);

  OCMExpect([observer_mock readerModeBrowserAgent:GetReaderModeBrowserAgent()
                               didHideModeContent:YES]);
  DisableReaderMode(GetActiveWebState());
  EXPECT_OCMOCK_VERIFY(observer_mock);
}

// Tests that closing a tab with active Reader mode by user action uninstalls
// and purges the Reader mode WebState dependencies.
TEST_F(ReaderModeBrowserAgentTest, PurgesReaderModeDependenciesOnUserClose) {
  web::WebState* reader_mode_web_state_1 = GetReaderModeWebStateAt(1);
  web::WebState* reader_mode_web_state_3 = GetReaderModeWebStateAt(3);

  testing::StrictMock<MockReaderModeTabsDependencyInstaller> installer;
  AddReaderModeDependencyInstaller(installer);

  {
    testing::InSequence seq;
    EXPECT_CALL(installer, OnWebStateRemoved(reader_mode_web_state_1));
    EXPECT_CALL(installer, OnWebStateDeleted(reader_mode_web_state_1));
  }
  GetWebStateList()->CloseWebStateAt(1,
                                     WebStateList::ClosingReason::kUserAction);
  testing::Mock::VerifyAndClearExpectations(&installer);

  RemoveReaderModeDependencyInstaller(installer, {reader_mode_web_state_3});
}

// Tests that closing a tab with active Reader mode via tabs cleanup uninstalls
// and purges the Reader mode WebState dependencies.
TEST_F(ReaderModeBrowserAgentTest, PurgesReaderModeDependenciesOnTabsCleanup) {
  web::WebState* reader_mode_web_state_1 = GetReaderModeWebStateAt(1);
  web::WebState* reader_mode_web_state_3 = GetReaderModeWebStateAt(3);

  testing::StrictMock<MockReaderModeTabsDependencyInstaller> installer;
  AddReaderModeDependencyInstaller(installer);

  {
    testing::InSequence seq;
    EXPECT_CALL(installer, OnWebStateRemoved(reader_mode_web_state_1));
    EXPECT_CALL(installer, OnWebStateDeleted(reader_mode_web_state_1));
  }
  GetWebStateList()->CloseWebStateAt(1,
                                     WebStateList::ClosingReason::kTabsCleanup);
  testing::Mock::VerifyAndClearExpectations(&installer);

  RemoveReaderModeDependencyInstaller(installer, {reader_mode_web_state_3});
}

// Tests that closing the active tab with Reader mode by user action purges
// Reader mode dependencies and hides Reader mode UI.
TEST_F(ReaderModeBrowserAgentTest,
       PurgesReaderModeDependenciesOnActiveTabUserClose) {
  OCMExpect([delegate_ readerModeBrowserAgent:GetReaderModeBrowserAgent()
                          showContentAnimated:NO]);
  OCMExpect([fake_reader_mode_chip_handler_ showReaderModeChip]);
  OCMExpect([contextual_panel_entrypoint_handler_
      cancelContextualPanelEntrypointLoudMoment]);
  ActivateWebStateWithReaderModeAt(1);
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);
  EXPECT_OCMOCK_VERIFY(contextual_panel_entrypoint_handler_);

  web::WebState* reader_mode_web_state_1 = GetReaderModeWebStateAt(1);
  web::WebState* reader_mode_web_state_3 = GetReaderModeWebStateAt(3);

  testing::StrictMock<MockReaderModeTabsDependencyInstaller> installer;
  AddReaderModeDependencyInstaller(installer);

  OCMExpect([delegate_ readerModeBrowserAgent:GetReaderModeBrowserAgent()
                          hideContentAnimated:NO]);
  OCMExpect([fake_reader_mode_chip_handler_ hideReaderModeChip]);
  {
    testing::InSequence seq;
    EXPECT_CALL(installer, OnWebStateRemoved(reader_mode_web_state_1));
    EXPECT_CALL(installer, OnWebStateDeleted(reader_mode_web_state_1));
  }
  GetWebStateList()->CloseWebStateAt(1,
                                     WebStateList::ClosingReason::kUserAction);
  testing::Mock::VerifyAndClearExpectations(&installer);
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_OCMOCK_VERIFY(fake_reader_mode_chip_handler_);

  RemoveReaderModeDependencyInstaller(installer, {reader_mode_web_state_3});
}

// Tests that closing a tab by user action still purges its Reader mode WebState
// dependencies even after Reader mode was previously deactivated in that tab.
TEST_F(ReaderModeBrowserAgentTest,
       PurgesReaderModeDependenciesAfterDeactivationOnUserClose) {
  web::WebState* host_web_state_1 = GetWebStateList()->GetWebStateAt(1);
  web::WebState* reader_mode_web_state_1 = GetReaderModeWebStateAt(1);
  web::WebState* reader_mode_web_state_3 = GetReaderModeWebStateAt(3);

  testing::StrictMock<MockReaderModeTabsDependencyInstaller> installer;
  AddReaderModeDependencyInstaller(installer);

  EXPECT_CALL(installer, OnWebStateRemoved(reader_mode_web_state_1));
  DisableReaderMode(host_web_state_1);
  EXPECT_EQ(nullptr, GetReaderModeWebStateAt(1));
  testing::Mock::VerifyAndClearExpectations(&installer);

  EXPECT_CALL(installer, OnWebStateDeleted(reader_mode_web_state_1));
  GetWebStateList()->CloseWebStateAt(1,
                                     WebStateList::ClosingReason::kUserAction);
  testing::Mock::VerifyAndClearExpectations(&installer);

  RemoveReaderModeDependencyInstaller(installer, {reader_mode_web_state_3});
}

// Tests that detaching a tab or closing it with default reason uninstalls
// Reader mode dependencies without purging persisted data.
TEST_F(ReaderModeBrowserAgentTest,
       DoesNotPurgeReaderModeDependenciesOnDefaultCloseOrDetach) {
  web::WebState* reader_mode_web_state_1 = GetReaderModeWebStateAt(1);
  web::WebState* reader_mode_web_state_3 = GetReaderModeWebStateAt(3);

  testing::StrictMock<MockReaderModeTabsDependencyInstaller> installer;
  AddReaderModeDependencyInstaller(installer);

  EXPECT_CALL(installer, OnWebStateRemoved(reader_mode_web_state_1));
  GetWebStateList()->CloseWebStateAt(1, WebStateList::ClosingReason::kDefault);
  testing::Mock::VerifyAndClearExpectations(&installer);

  EXPECT_CALL(installer, OnWebStateRemoved(reader_mode_web_state_3));
  std::unique_ptr<web::WebState> detached =
      GetWebStateList()->DetachWebStateAt(2);
  ASSERT_TRUE(detached);
  testing::Mock::VerifyAndClearExpectations(&installer);

  RemoveReaderModeDependencyInstaller(installer, {});
}

// Tests that closing a tab that never activated Reader mode does not notify
// dependency installers.
TEST_F(ReaderModeBrowserAgentTest,
       DoesNotPurgeWhenClosingTabWithoutReaderMode) {
  web::WebState* reader_mode_web_state_1 = GetReaderModeWebStateAt(1);
  web::WebState* reader_mode_web_state_3 = GetReaderModeWebStateAt(3);

  testing::StrictMock<MockReaderModeTabsDependencyInstaller> installer;
  AddReaderModeDependencyInstaller(installer);

  GetWebStateList()->CloseWebStateAt(2,
                                     WebStateList::ClosingReason::kUserAction);
  testing::Mock::VerifyAndClearExpectations(&installer);

  RemoveReaderModeDependencyInstaller(
      installer, {reader_mode_web_state_1, reader_mode_web_state_3});
}

// Tests that closing an unrealized tab by user action does not crash or notify
// dependency installers.
TEST_F(ReaderModeBrowserAgentTest, ClosingUnrealizedTabDoesNotPurge) {
  auto unrealized_web_state = std::make_unique<web::FakeWebState>();
  unrealized_web_state->SetIsRealized(false);
  const int index =
      GetWebStateList()->InsertWebState(std::move(unrealized_web_state));

  web::WebState* reader_mode_web_state_1 = GetReaderModeWebStateAt(1);
  web::WebState* reader_mode_web_state_3 = GetReaderModeWebStateAt(3);

  testing::StrictMock<MockReaderModeTabsDependencyInstaller> installer;
  AddReaderModeDependencyInstaller(installer);

  GetWebStateList()->CloseWebStateAt(index,
                                     WebStateList::ClosingReason::kUserAction);
  testing::Mock::VerifyAndClearExpectations(&installer);

  RemoveReaderModeDependencyInstaller(
      installer, {reader_mode_web_state_1, reader_mode_web_state_3});
}

// Tests that an installer registered via `StartObserving` (the production path
// used by `PersistTabContextBrowserAgent` and `SnapshotBrowserAgent`) receives
// deletion callbacks for both active and previously deactivated Reader mode
// WebStates on permanent tab close.
TEST_F(ReaderModeBrowserAgentTest,
       PurgesReaderModeDependenciesViaStartObserving) {
  web::WebState* host_web_state_0 = GetWebStateList()->GetWebStateAt(0);
  web::WebState* host_web_state_1 = GetWebStateList()->GetWebStateAt(1);
  web::WebState* host_web_state_2 = GetWebStateList()->GetWebStateAt(2);
  web::WebState* host_web_state_3 = GetWebStateList()->GetWebStateAt(3);
  web::WebState* reader_mode_web_state_1 = GetReaderModeWebStateAt(1);
  web::WebState* reader_mode_web_state_3 = GetReaderModeWebStateAt(3);
  ASSERT_TRUE(reader_mode_web_state_1);
  ASSERT_TRUE(reader_mode_web_state_3);

  testing::StrictMock<MockReaderModeTabsDependencyInstaller> installer;
  EXPECT_CALL(installer, OnWebStateInserted(host_web_state_0));
  EXPECT_CALL(installer, OnWebStateInserted(host_web_state_1));
  EXPECT_CALL(installer, OnWebStateInserted(host_web_state_2));
  EXPECT_CALL(installer, OnWebStateInserted(host_web_state_3));
  EXPECT_CALL(installer, OnWebStateInserted(reader_mode_web_state_1));
  EXPECT_CALL(installer, OnWebStateInserted(reader_mode_web_state_3));
  installer.StartObserving(test_browser_.get());
  testing::Mock::VerifyAndClearExpectations(&installer);

  {
    testing::Sequence reader_mode_seq;
    EXPECT_CALL(installer, OnWebStateRemoved(reader_mode_web_state_1))
        .InSequence(reader_mode_seq);
    EXPECT_CALL(installer, OnWebStateDeleted(reader_mode_web_state_1))
        .InSequence(reader_mode_seq);
    EXPECT_CALL(installer, OnWebStateDeleted(host_web_state_1));
    EXPECT_CALL(installer, OnWebStateRemoved(host_web_state_1));
  }
  GetWebStateList()->CloseWebStateAt(1,
                                     WebStateList::ClosingReason::kUserAction);
  testing::Mock::VerifyAndClearExpectations(&installer);

  EXPECT_CALL(installer, OnWebStateRemoved(reader_mode_web_state_3));
  DisableReaderMode(host_web_state_3);
  testing::Mock::VerifyAndClearExpectations(&installer);

  EXPECT_CALL(installer, OnWebStateDeleted(reader_mode_web_state_3));
  EXPECT_CALL(installer, OnWebStateDeleted(host_web_state_3));
  EXPECT_CALL(installer, OnWebStateRemoved(host_web_state_3));
  GetWebStateList()->CloseWebStateAt(2,
                                     WebStateList::ClosingReason::kUserAction);
  testing::Mock::VerifyAndClearExpectations(&installer);

  EXPECT_CALL(installer, OnWebStateRemoved(host_web_state_0));
  EXPECT_CALL(installer, OnWebStateRemoved(host_web_state_2));
  installer.StopObserving();
}

// Tests that destroying `ReaderModeBrowserAgent` after
// `TabsDependencyInstallerManager` has already been cleared while tabs with
// active Reader mode remain in the `WebStateList` does not crash.
TEST_F(ReaderModeBrowserAgentTest,
       DestroyAfterDependencyManagerClearedDoesNotCrash) {
  GetReaderModeBrowserAgent()->SetDelegate(nil);
  test_browser_->RemoveUserData(TabsDependencyInstallerManager::UserDataKey());
  test_browser_->RemoveUserData(ReaderModeBrowserAgent::UserDataKey());
  EXPECT_EQ(nullptr, GetReaderModeBrowserAgent());
}
