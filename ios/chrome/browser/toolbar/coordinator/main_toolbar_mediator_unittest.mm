// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/coordinator/main_toolbar_mediator.h"

#import <optional>

#import "base/test/scoped_feature_list.h"
#import "components/omnibox/browser/omnibox_pref_names.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/testing_pref_service.h"
#import "ios/chrome/browser/find_in_page/model/find_tab_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/browser_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_test_passkey_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

@interface MainToolbarMediator (Testing) <ReaderModeBrowserAgentObserving>
- (BOOL)isBottomOmniboxPrefEnabled;
- (void)observeFindTabHelper:(FindTabHelper*)helper;
@end

class MainToolbarMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    feature_list_.InitAndEnableFeature(kChromeNextIa);
    prefs_ = std::make_unique<TestingPrefServiceSimple>();
    prefs_->registry()->RegisterBooleanPref(omnibox::kIsOmniboxInBottomPosition,
                                            false);

    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    browser_layout_state_ = browser_->GetBrowserLayoutState();

    mediator_ = [[MainToolbarMediator alloc]
           initWithPrefService:prefs_.get()
            browserLayoutState:browser_layout_state_
                  webStateList:browser_->GetWebStateList()
        readerModeBrowserAgent:nullptr];
  }

  void TearDown() override {
    [mediator_ disconnect];
    PlatformTest::TearDown();
  }

  // Inserts a `FakeWebState` with a `FindTabHelper` wired to a mock
  // `FullscreenCommands` handler and returns the helper.
  FindTabHelper* InsertWebStateWithFindHelper(bool activate) {
    auto web_state = std::make_unique<web::FakeWebState>();
    FindTabHelper::CreateForWebState(web_state.get());
    FindTabHelper* find_tab_helper =
        FindTabHelper::FromWebState(web_state.get());
    id mock_fullscreen_handler = OCMProtocolMock(@protocol(FullscreenCommands));
    find_tab_helper->SetFullscreenHandler(mock_fullscreen_handler);

    WebStateList::InsertionParams params =
        WebStateList::InsertionParams::Automatic();
    if (activate) {
      params.Activate();
    }
    browser_->GetWebStateList()->InsertWebState(std::move(web_state), params);
    return find_tab_helper;
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestingPrefServiceSimple> prefs_;
  std::unique_ptr<TestBrowser> browser_;
  __weak BrowserLayoutState* browser_layout_state_;
  MainToolbarMediator* mediator_;
  base::test::ScopedFeatureList feature_list_;
};

// Tests that the mediator correctly reports the omnibox position and updates
// the browser layout state when it changes.
TEST_F(MainToolbarMediatorTest, TestPrefChangeUpdatesLayoutState) {
  EXPECT_FALSE([mediator_ isBottomOmniboxPrefEnabled]);
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);

  prefs_->SetBoolean(omnibox::kIsOmniboxInBottomPosition, true);

  EXPECT_EQ(browser_layout_state_.toolbarPosition,
            IsBottomOmniboxAvailable() ? ToolbarPosition::kBottom
                                       : ToolbarPosition::kTop);
  EXPECT_TRUE([mediator_ isBottomOmniboxPrefEnabled] ||
              !IsBottomOmniboxAvailable());
}

// Tests that showing the tab strip forces the toolbar position to kTop even
// when the bottom omnibox preference is enabled.
TEST_F(MainToolbarMediatorTest, TestTabStripVisibilityUpdatesLayoutState) {
  prefs_->SetBoolean(omnibox::kIsOmniboxInBottomPosition, true);
  EXPECT_EQ(browser_layout_state_.toolbarPosition,
            IsBottomOmniboxAvailable() ? ToolbarPosition::kBottom
                                       : ToolbarPosition::kTop);

  [browser_layout_state_
      setTabStripVisible:YES
                 passKey:layout_state::LayoutStateTestPassKeyFactory::
                             CreateBrowserKey()];
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);

  [browser_layout_state_
      setTabStripVisible:NO
                 passKey:layout_state::LayoutStateTestPassKeyFactory::
                             CreateBrowserKey()];
  EXPECT_EQ(browser_layout_state_.toolbarPosition,
            IsBottomOmniboxAvailable() ? ToolbarPosition::kBottom
                                       : ToolbarPosition::kTop);
}

// Tests that activating Find in Page on the active tab moves the toolbar to
// `kTop` so the collapsed origin stays visible, and deactivating restores
// `kBottom`.
TEST_F(MainToolbarMediatorTest,
       TestFindInPageMovesToolbarToTopAndRestoresBottom) {
  if (!IsBottomOmniboxAvailable()) {
    GTEST_SKIP() << "Bottom omnibox is not available on iPad.";
  }

  prefs_->SetBoolean(omnibox::kIsOmniboxInBottomPosition, true);
  ASSERT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kBottom);

  FindTabHelper* find_tab_helper =
      InsertWebStateWithFindHelper(/*activate=*/true);
  ASSERT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kBottom);

  find_tab_helper->SetFindUIActive(true);
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);

  find_tab_helper->SetFindUIActive(false);
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kBottom);
}

// Tests that switching away from a tab with Find in Page active restores the
// bottom toolbar position.
TEST_F(MainToolbarMediatorTest,
       TestSwitchingTabsUpdatesToolbarPositionForFindInPage) {
  if (!IsBottomOmniboxAvailable()) {
    GTEST_SKIP() << "Bottom omnibox is not available on iPad.";
  }

  prefs_->SetBoolean(omnibox::kIsOmniboxInBottomPosition, true);

  FindTabHelper* first_find_helper =
      InsertWebStateWithFindHelper(/*activate=*/true);
  InsertWebStateWithFindHelper(/*activate=*/false);

  first_find_helper->SetFindUIActive(true);
  ASSERT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);

  browser_->GetWebStateList()->ActivateWebStateAt(1);
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kBottom);

  // Switching back to the tab with Find in Page active moves the toolbar back
  // to the top.
  browser_->GetWebStateList()->ActivateWebStateAt(0);
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);
}

// Tests that closing the active tab while Find in Page is active restores the
// bottom toolbar position for the newly active tab.
TEST_F(MainToolbarMediatorTest, TestClosingFindActiveTabRestoresBottom) {
  if (!IsBottomOmniboxAvailable()) {
    GTEST_SKIP() << "Bottom omnibox is not available on iPad.";
  }

  prefs_->SetBoolean(omnibox::kIsOmniboxInBottomPosition, true);

  FindTabHelper* find_helper = InsertWebStateWithFindHelper(/*activate=*/true);
  InsertWebStateWithFindHelper(/*activate=*/false);

  find_helper->SetFindUIActive(true);
  ASSERT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);

  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kBottom);
}

// Tests that Reader Mode transitions update `toolbarPosition` based on the
// Reader Mode or tab `FindTabHelper` state.
TEST_F(MainToolbarMediatorTest,
       TestReaderModeTransitionsUpdateToolbarPositionForFindInPage) {
  if (!IsBottomOmniboxAvailable()) {
    GTEST_SKIP() << "Bottom omnibox is not available on iPad.";
  }

  prefs_->SetBoolean(omnibox::kIsOmniboxInBottomPosition, true);
  FindTabHelper* tab_find_helper =
      InsertWebStateWithFindHelper(/*activate=*/true);

  // Simulates Reader Mode content being shown in a separate `WebState` that is
  // not part of the `WebStateList`.
  web::FakeWebState reader_mode_web_state;
  FindTabHelper::CreateForWebState(&reader_mode_web_state);
  FindTabHelper* reader_mode_find_helper =
      FindTabHelper::FromWebState(&reader_mode_web_state);
  id mock_fullscreen_handler = OCMProtocolMock(@protocol(FullscreenCommands));
  reader_mode_find_helper->SetFullscreenHandler(mock_fullscreen_handler);
  [mediator_ observeFindTabHelper:reader_mode_find_helper];

  reader_mode_find_helper->SetFindUIActive(true);
  ASSERT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);

  // Hiding Reader Mode uses the tab's own `FindTabHelper`, whose Find UI is
  // inactive.
  [mediator_ readerModeBrowserAgent:nullptr didHideModeContent:NO];
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kBottom);

  tab_find_helper->SetFindUIActive(true);
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);

  // The Reader Mode `FindTabHelper` no longer affects the toolbar position.
  reader_mode_find_helper->SetFindUIActive(false);
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);
}

// Tests that destroying the observed `FindTabHelper` while Find in Page is
// active restores the bottom toolbar position.
TEST_F(MainToolbarMediatorTest,
       TestDestroyingObservedFindTabHelperRestoresBottom) {
  if (!IsBottomOmniboxAvailable()) {
    GTEST_SKIP() << "Bottom omnibox is not available on iPad.";
  }

  prefs_->SetBoolean(omnibox::kIsOmniboxInBottomPosition, true);
  InsertWebStateWithFindHelper(/*activate=*/true);

  // Simulates a Reader Mode `WebState`, which is not part of the
  // `WebStateList`, being destroyed while it is observed.
  std::optional<web::FakeWebState> reader_mode_web_state;
  reader_mode_web_state.emplace();
  FindTabHelper::CreateForWebState(&*reader_mode_web_state);
  FindTabHelper* reader_mode_find_helper =
      FindTabHelper::FromWebState(&*reader_mode_web_state);
  id mock_fullscreen_handler = OCMProtocolMock(@protocol(FullscreenCommands));
  reader_mode_find_helper->SetFullscreenHandler(mock_fullscreen_handler);
  [mediator_ observeFindTabHelper:reader_mode_find_helper];

  reader_mode_find_helper->SetFindUIActive(true);
  ASSERT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);

  reader_mode_web_state.reset();
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kBottom);
}

// Tests that a top omnibox user stays at `kTop` when Find in Page is opened
// and closed.
TEST_F(MainToolbarMediatorTest, TestTopOmniboxStaysTopForFindInPage) {
  ASSERT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);

  FindTabHelper* find_helper = InsertWebStateWithFindHelper(/*activate=*/true);
  find_helper->SetFindUIActive(true);
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);

  find_helper->SetFindUIActive(false);
  EXPECT_EQ(browser_layout_state_.toolbarPosition, ToolbarPosition::kTop);
}
