// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/url_loading/model/scene_url_loading_service.h"

#import <memory>
#import <optional>
#import <vector>

#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

@interface FakeSceneURLLoadingServiceDelegate
    : NSObject <SceneURLLoadingServiceDelegate>

@property(nonatomic, assign) Browser* mainBrowser;
@property(nonatomic, assign) Browser* incognitoBrowser;
@property(nonatomic, assign) Browser* currentBrowser;

@property(nonatomic, assign) int setCurrentInterfaceCallCount;
@property(nonatomic, assign) std::optional<ApplicationMode> lastSetMode;

@property(nonatomic, assign) int openSelectedTabCallCount;
@property(nonatomic, assign) std::optional<ApplicationModeForTabOpening>
    lastOpenedMode;
@property(nonatomic, assign) std::optional<UrlLoadParams> lastOpenedParams;

@end

@implementation FakeSceneURLLoadingServiceDelegate

- (Browser*)currentBrowserForURLLoading {
  return self.currentBrowser;
}

- (void)setCurrentInterfaceForMode:(ApplicationMode)mode {
  self.setCurrentInterfaceCallCount++;
  self.lastSetMode = mode;
  self.currentBrowser = (mode == ApplicationMode::INCOGNITO)
                            ? self.incognitoBrowser
                            : self.mainBrowser;
}

- (void)openSelectedTabInMode:(ApplicationModeForTabOpening)targetMode
            withUrlLoadParams:(const UrlLoadParams&)urlLoadParams
                   completion:(ProceduralBlock)completion {
  self.openSelectedTabCallCount++;
  self.lastOpenedMode = targetMode;
  self.lastOpenedParams = urlLoadParams;
}

- (void)openMultipleTabsWithURLs:(const std::vector<GURL>&)URLs
                 inIncognitoMode:(BOOL)incognitoMode
                      completion:(ProceduralBlock)completion {
}

- (void)openNewTabFromOriginPoint:(CGPoint)originPoint
                     focusOmnibox:(BOOL)focusOmnibox
                    inheritOpener:(BOOL)inheritOpener {
}

- (UrlLoadingBrowserAgent*)browserAgentForIncognito:(BOOL)incognito {
  return nullptr;
}

@end

namespace {

constexpr char kTestURL[] = "https://example.test/";

class SceneUrlLoadingServiceTest : public PlatformTest {
 protected:
  SceneUrlLoadingServiceTest() {
    profile_ = TestProfileIOS::Builder().Build();
    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));

    main_browser_ = CreateConfiguredBrowser(profile_.get());
    incognito_browser_ =
        CreateConfiguredBrowser(profile_->GetOffTheRecordProfile());

    delegate_ = [[FakeSceneURLLoadingServiceDelegate alloc] init];
    delegate_.mainBrowser = main_browser_.get();
    delegate_.incognitoBrowser = incognito_browser_.get();
    delegate_.currentBrowser = main_browser_.get();

    service_ = std::make_unique<SceneUrlLoadingService>();
    service_->SetDelegate(delegate_);
  }

  ~SceneUrlLoadingServiceTest() override {
    EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  }

  std::unique_ptr<TestBrowser> CreateConfiguredBrowser(ProfileIOS* profile) {
    auto browser = std::make_unique<TestBrowser>(profile);
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser.get());
    FakeUrlLoadingBrowserAgent::InjectForBrowser(browser.get());
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];
    return browser;
  }

  void DestroyIncognitoBrowserAndProfile() {
    delegate_.incognitoBrowser = nullptr;
    delegate_.currentBrowser = nullptr;
    incognito_browser_.reset();
    profile_->DestroyOffTheRecordProfile();
  }

  // Calls `LoadUrlInNewTab()` and returns the completion block passed to
  // `dismissModalDialogsWithCompletion:` without invoking it.
  ProceduralBlock LoadUrlAndCaptureDismissalCompletion(
      bool from_chrome,
      bool in_incognito = false) {
    __block ProceduralBlock captured = nil;
    OCMExpect([mock_scene_handler_
        dismissModalDialogsWithCompletion:[OCMArg checkWithBlock:^BOOL(
                                                      ProceduralBlock block) {
          captured = [block copy];
          return block != nil;
        }]]);

    UrlLoadParams params = UrlLoadParams::InNewTab(GURL(kTestURL));
    params.from_chrome = from_chrome;
    params.in_incognito = in_incognito;
    service_->LoadUrlInNewTab(params);
    return captured;
  }

  void ExpectNoLoads() {
    EXPECT_EQ(delegate_.openSelectedTabCallCount, 0);
    EXPECT_EQ(delegate_.setCurrentInterfaceCallCount, 0);
    EXPECT_EQ(MainUrlLoader()->load_new_tab_call_count, 0);
    if (incognito_browser_) {
      EXPECT_EQ(IncognitoUrlLoader()->load_new_tab_call_count, 0);
    }
  }

  FakeUrlLoadingBrowserAgent* MainUrlLoader() {
    return FakeUrlLoadingBrowserAgent::FromUrlLoadingBrowserAgent(
        UrlLoadingBrowserAgent::FromBrowser(main_browser_.get()));
  }

  FakeUrlLoadingBrowserAgent* IncognitoUrlLoader() {
    return FakeUrlLoadingBrowserAgent::FromUrlLoadingBrowserAgent(
        UrlLoadingBrowserAgent::FromBrowser(incognito_browser_.get()));
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  id mock_scene_handler_ = nil;
  std::unique_ptr<TestBrowser> main_browser_;
  std::unique_ptr<TestBrowser> incognito_browser_;
  FakeSceneURLLoadingServiceDelegate* delegate_ = nil;
  std::unique_ptr<SceneUrlLoadingService> service_;
};

// Parameterized fixture over `UrlLoadParams::from_chrome` for asynchronous
// modal-dismissal lifetime tests.
class SceneUrlLoadingServiceDismissalLifetimeTest
    : public SceneUrlLoadingServiceTest,
      public testing::WithParamInterface<bool> {};

// Tests that `LoadUrlInNewTab()` safely no-ops if no current browser is active.
TEST_F(SceneUrlLoadingServiceTest, LoadUrlInNewTabWithNullBrowserNoOps) {
  delegate_.currentBrowser = nullptr;
  service_->LoadUrlInNewTab(UrlLoadParams::InNewTab(GURL(kTestURL)));

  ExpectNoLoads();
}

// Tests that `LoadUrlInNewTab()` with `from_chrome` opens the selected tab in
// the requested mode once modal dismissal completes.
TEST_F(SceneUrlLoadingServiceTest, LoadUrlInNewTabFromChromeOpensSelectedTab) {
  const struct {
    bool in_incognito;
    ApplicationModeForTabOpening expected_mode;
  } kTestCases[] = {
      {false, ApplicationModeForTabOpening::NORMAL},
      {true, ApplicationModeForTabOpening::INCOGNITO},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.in_incognito);
    delegate_.openSelectedTabCallCount = 0;

    ProceduralBlock completion = LoadUrlAndCaptureDismissalCompletion(
        /*from_chrome=*/true, /*in_incognito=*/test_case.in_incognito);
    ASSERT_TRUE(completion);
    completion();

    EXPECT_EQ(delegate_.openSelectedTabCallCount, 1);
    EXPECT_EQ(delegate_.lastOpenedMode, test_case.expected_mode);
    ASSERT_TRUE(delegate_.lastOpenedParams.has_value());
    EXPECT_EQ(delegate_.lastOpenedParams->web_params.url, GURL(kTestURL));
    EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
        delegate_.lastOpenedParams->web_params.transition_type,
        ui::PAGE_TRANSITION_TYPED));
  }
}

// Tests that `LoadUrlInNewTab()` without `from_chrome` switches the active mode
// and loads the URL via the post-switch browser's `UrlLoadingBrowserAgent`.
TEST_F(SceneUrlLoadingServiceTest,
       LoadUrlInNewTabSwitchesModeAndLoadsOnTargetBrowser) {
  ProceduralBlock completion = LoadUrlAndCaptureDismissalCompletion(
      /*from_chrome=*/false, /*in_incognito=*/true);
  ASSERT_TRUE(completion);
  completion();

  EXPECT_EQ(delegate_.setCurrentInterfaceCallCount, 1);
  EXPECT_EQ(delegate_.lastSetMode, ApplicationMode::INCOGNITO);
  EXPECT_EQ(MainUrlLoader()->load_new_tab_call_count, 0);
  EXPECT_EQ(IncognitoUrlLoader()->load_new_tab_call_count, 1);
  EXPECT_EQ(IncognitoUrlLoader()->last_params.web_params.url, GURL(kTestURL));
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      IncognitoUrlLoader()->last_params.web_params.transition_type,
      ui::PAGE_TRANSITION_TYPED));
}

// Tests that `LoadUrlInNewTab()` without `from_chrome` safely no-ops if
// switching interfaces leaves no active browser.
TEST_F(SceneUrlLoadingServiceTest,
       LoadUrlInNewTabNoOpsWhenPostSwitchBrowserIsNull) {
  delegate_.incognitoBrowser = nullptr;

  ProceduralBlock completion = LoadUrlAndCaptureDismissalCompletion(
      /*from_chrome=*/false, /*in_incognito=*/true);
  ASSERT_TRUE(completion);
  completion();

  EXPECT_EQ(delegate_.setCurrentInterfaceCallCount, 1);
  EXPECT_EQ(MainUrlLoader()->load_new_tab_call_count, 0);
  EXPECT_EQ(IncognitoUrlLoader()->load_new_tab_call_count, 0);
}

// Tests that destroying the Incognito browser and OTR profile before modal
// dismissal completes does not crash or load when no current browser remains.
TEST_P(SceneUrlLoadingServiceDismissalLifetimeTest,
       DestroyBrowserAndOTRProfileBeforeDismissalCompletionNoOps) {
  delegate_.currentBrowser = incognito_browser_.get();

  ProceduralBlock completion = LoadUrlAndCaptureDismissalCompletion(
      /*from_chrome=*/GetParam(), /*in_incognito=*/true);
  ASSERT_TRUE(completion);

  DestroyIncognitoBrowserAndProfile();
  completion();

  ExpectNoLoads();
}

// Tests that destroying and recreating the Incognito browser and OTR profile
// before modal dismissal completes safely loads using the recreated browser.
TEST_P(SceneUrlLoadingServiceDismissalLifetimeTest,
       RecreateBrowserAndOTRProfileBeforeDismissalCompletionLoads) {
  const bool from_chrome = GetParam();
  delegate_.currentBrowser = incognito_browser_.get();

  ProceduralBlock completion = LoadUrlAndCaptureDismissalCompletion(
      /*from_chrome=*/from_chrome, /*in_incognito=*/true);
  ASSERT_TRUE(completion);

  // Simulate `OTRPRofileDestroyerProfileAgent` tearing down and rebuilding the
  // OTR profile and browser while modal dismissal is pending.
  DestroyIncognitoBrowserAndProfile();
  incognito_browser_ =
      CreateConfiguredBrowser(profile_->GetOffTheRecordProfile());
  delegate_.incognitoBrowser = incognito_browser_.get();
  delegate_.currentBrowser = incognito_browser_.get();

  completion();

  if (from_chrome) {
    EXPECT_EQ(delegate_.openSelectedTabCallCount, 1);
    EXPECT_EQ(delegate_.lastOpenedMode,
              ApplicationModeForTabOpening::INCOGNITO);
    ASSERT_TRUE(delegate_.lastOpenedParams.has_value());
    EXPECT_EQ(delegate_.lastOpenedParams->web_params.url, GURL(kTestURL));
  } else {
    EXPECT_EQ(delegate_.setCurrentInterfaceCallCount, 1);
    EXPECT_EQ(IncognitoUrlLoader()->load_new_tab_call_count, 1);
    EXPECT_EQ(IncognitoUrlLoader()->last_params.web_params.url, GURL(kTestURL));
  }
}

// Tests that destroying `SceneUrlLoadingService` before modal dismissal
// completes does not crash or call the delegate.
TEST_P(SceneUrlLoadingServiceDismissalLifetimeTest,
       DestroyServiceBeforeDismissalCompletionNoOps) {
  ProceduralBlock completion =
      LoadUrlAndCaptureDismissalCompletion(/*from_chrome=*/GetParam());
  ASSERT_TRUE(completion);

  service_.reset();
  completion();

  ExpectNoLoads();
}

// Tests that clearing the delegate before modal dismissal completes does not
// crash or load.
TEST_P(SceneUrlLoadingServiceDismissalLifetimeTest,
       ClearDelegateBeforeDismissalCompletionNoOps) {
  ProceduralBlock completion =
      LoadUrlAndCaptureDismissalCompletion(/*from_chrome=*/GetParam());
  ASSERT_TRUE(completion);

  service_->SetDelegate(nil);
  completion();

  ExpectNoLoads();
}

INSTANTIATE_TEST_SUITE_P(All,
                         SceneUrlLoadingServiceDismissalLifetimeTest,
                         testing::Bool());

}  // namespace
