// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/task_request_for_window_activity.h"

#import <memory>
#import <optional>

#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "ios/chrome/app/application_mode.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/startup/app_launch_metrics.h"
#import "ios/chrome/app/task_request_user_activity.h"
#import "ios/chrome/browser/intents/model/intents_constants.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_controller.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/snapshots/model/snapshot_browser_agent.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/window_activities/model/window_activity_helpers.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

// Tab opener recording the tab opened with `-openOrReuseTabInMode:...`.
@interface WindowActivityTestTabOpener : SceneController
// Mode and URL of the opened tab, if any.
@property(nonatomic, assign) std::optional<ApplicationMode> openedTabMode;
@property(nonatomic, assign) GURL openedTabURL;
// The completion passed when opening the tab.
@property(nonatomic, copy) ProceduralBlock tabOpenedCompletion;
@end

@implementation WindowActivityTestTabOpener

- (void)openOrReuseTabInMode:(ApplicationMode)targetMode
           withUrlLoadParams:(UrlLoadParams)urlLoadParams
         tabOpenedCompletion:(ProceduralBlock)tabOpenedCompletion {
  _openedTabMode = targetMode;
  _openedTabURL = urlLoadParams.web_params.url;
  self.tabOpenedCompletion = tabOpenedCompletion;
}

@end

// Scene state without browsers, as before its UI is created.
@interface WindowActivityTestSceneStateWithoutBrowsers : FakeSceneState
@end

@implementation WindowActivityTestSceneStateWithoutBrowsers

- (id<BrowserProviderInterface>)browserProviderInterface {
  return nil;
}

@end

// Tests `TaskRequestForWindowActivity`.
class TaskRequestForWindowActivityTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ResetEnableNewStartupFlowEnabledForTesting();
    scoped_feature_list_.InitAndEnableFeature(kEnableNewStartupFlow);
    SaveEnableNewStartupFlowForNextStart();
    profile_ = TestProfileIOS::Builder().Build();
    profile_state_ = [[ProfileState alloc] initWithAppState:nil];
    profile_state_.profile = profile_.get();
    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    scene_state_.profileState = profile_state_;
    tab_opener_ =
        [[WindowActivityTestTabOpener alloc] initWithSceneState:scene_state_];
    scene_state_.controller = tab_opener_;
  }

  void TearDown() override {
    if (source_browser_) {
      BrowserListFactory::GetForProfile(source_browser_->GetProfile())
          ->RemoveBrowser(source_browser_.get());
      source_browser_.reset();
    }
    [scene_state_ shutdown];
    scene_state_ = nil;
    profile_state_ = nil;
    profile_.reset();
    ResetEnableNewStartupFlowEnabledForTesting();
    PlatformTest::TearDown();
  }

  // Creates the task for `activity` with the `TaskRequest` factory.
  TaskRequest* CreateTask(NSUserActivity* activity) {
    return [TaskRequest taskForUserActivity:activity
                                 sceneState:scene_state_
                                isColdStart:YES];
  }

  // Returns the main browser of the scene.
  Browser* MainBrowser() {
    return scene_state_.browserProviderInterface.mainBrowser;
  }

  // Returns the incognito browser of the scene.
  Browser* IncognitoBrowser() {
    return scene_state_.browserProviderInterface.incognitoBrowser;
  }

  // Creates a source browser for `profile` with one tab that can be moved to
  // `target_browser`, and returns the identifier of the tab. The source browser
  // is removed from the browser list in `TearDown()`.
  web::WebStateID InsertTabInSourceBrowser(ProfileIOS* profile,
                                           Browser* target_browser) {
    source_browser_ = std::make_unique<TestBrowser>(profile);
    BrowserListFactory::GetForProfile(profile)->AddBrowser(
        source_browser_.get());
    // Moving a tab also moves its snapshot.
    SnapshotBrowserAgent::CreateForBrowser(source_browser_.get());
    SnapshotBrowserAgent::CreateForBrowser(target_browser);
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile);
    SnapshotTabHelper::CreateForWebState(web_state.get());
    SnapshotSourceTabHelper::CreateForWebState(web_state.get());
    const web::WebStateID tab_id = web_state->GetUniqueIdentifier();
    source_browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    return tab_id;
  }

  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> source_browser_;
  ProfileState* profile_state_;
  FakeSceneState* scene_state_;
  WindowActivityTestTabOpener* tab_opener_;
};

// Tests that the factory creates a `TaskRequestForWindowActivity` for window
// activities only.
TEST_F(TaskRequestForWindowActivityTest, FactoryCreatesWindowActivityTasks) {
  EXPECT_TRUE([CreateTask(
      ActivityToLoadURL(WindowActivityToolsOrigin, GURL("https://example.com")))
      isKindOfClass:[TaskRequestForWindowActivity class]]);
  EXPECT_TRUE([CreateTask(ActivityToMoveTab(web::WebStateID::NewUnique(), NO))
      isKindOfClass:[TaskRequestForWindowActivity class]]);

  TaskRequest* intent_task = CreateTask(
      [[NSUserActivity alloc] initWithActivityType:kSiriShortcutOpenInChrome]);
  EXPECT_FALSE(
      [intent_task isKindOfClass:[TaskRequestForWindowActivity class]]);
  EXPECT_TRUE([intent_task isKindOfClass:[TaskRequestForUserActivity class]]);
}

// Tests that a URL load activity opens its URL in a regular tab, and that the
// execution completes without waiting for the tab opened completion.
TEST_F(TaskRequestForWindowActivityTest, URLLoadOpensTab) {
  const GURL url("https://example.com");
  TaskRequest* task =
      CreateTask(ActivityToLoadURL(WindowActivityContextMenuOrigin, url));

  base::test::TestFuture<void> completion;
  [task executeWithCompletion:completion.GetCallback()];

  ASSERT_TRUE(tab_opener_.openedTabMode.has_value());
  EXPECT_EQ(ApplicationMode::NORMAL, tab_opener_.openedTabMode.value());
  EXPECT_EQ(url, tab_opener_.openedTabURL);
  EXPECT_FALSE(tab_opener_.tabOpenedCompletion);
  EXPECT_TRUE(completion.IsReady());
}

// Tests that an incognito URL load activity opens its URL in an incognito tab.
TEST_F(TaskRequestForWindowActivityTest, IncognitoURLLoadOpensIncognitoTab) {
  const GURL url("https://example.com");
  TaskRequest* task = CreateTask(ActivityToLoadURL(
      WindowActivityContextMenuOrigin, url, web::Referrer(), YES));

  [task executeWithCompletion:base::DoNothing()];

  ASSERT_TRUE(tab_opener_.openedTabMode.has_value());
  EXPECT_EQ(ApplicationMode::INCOGNITO, tab_opener_.openedTabMode.value());
  EXPECT_EQ(url, tab_opener_.openedTabURL);
}

// Tests that a tab move activity moves the tab to the main browser of the scene
// without opening a tab.
TEST_F(TaskRequestForWindowActivityTest, TabMoveMovesTab) {
  const web::WebStateID tab_id =
      InsertTabInSourceBrowser(profile_.get(), MainBrowser());

  base::test::TestFuture<void> completion;
  [CreateTask(ActivityToMoveTab(tab_id, NO))
      executeWithCompletion:completion.GetCallback()];

  EXPECT_TRUE(source_browser_->GetWebStateList()->empty());
  ASSERT_EQ(1, MainBrowser()->GetWebStateList()->count());
  EXPECT_EQ(tab_id, MainBrowser()
                        ->GetWebStateList()
                        ->GetWebStateAt(0)
                        ->GetUniqueIdentifier());
  EXPECT_FALSE(tab_opener_.openedTabMode.has_value());
  EXPECT_TRUE(completion.IsReady());
}

// Tests that an incognito tab move activity moves the tab to the incognito
// browser of the scene.
TEST_F(TaskRequestForWindowActivityTest, IncognitoTabMoveMovesTab) {
  const web::WebStateID tab_id = InsertTabInSourceBrowser(
      profile_->GetOffTheRecordProfile(), IncognitoBrowser());

  [CreateTask(ActivityToMoveTab(tab_id, YES))
      executeWithCompletion:base::DoNothing()];

  EXPECT_TRUE(source_browser_->GetWebStateList()->empty());
  EXPECT_TRUE(MainBrowser()->GetWebStateList()->empty());
  ASSERT_EQ(1, IncognitoBrowser()->GetWebStateList()->count());
  EXPECT_EQ(tab_id, IncognitoBrowser()
                        ->GetWebStateList()
                        ->GetWebStateAt(0)
                        ->GetUniqueIdentifier());
  EXPECT_FALSE(tab_opener_.openedTabMode.has_value());
}

// Tests that a tab move activity opens a new tab page instead of moving the tab
// when the scene has no browser.
TEST_F(TaskRequestForWindowActivityTest, TabMoveWithoutBrowserOpensNTP) {
  const web::WebStateID tab_id =
      InsertTabInSourceBrowser(profile_.get(), MainBrowser());
  FakeSceneState* scene_state_without_browsers =
      [[WindowActivityTestSceneStateWithoutBrowsers alloc]
          initWithProfile:profile_.get()];
  scene_state_without_browsers.profileState = profile_state_;
  scene_state_without_browsers.controller = tab_opener_;

  [[TaskRequest taskForUserActivity:ActivityToMoveTab(tab_id, NO)
                         sceneState:scene_state_without_browsers
                        isColdStart:YES]
      executeWithCompletion:base::DoNothing()];
  [scene_state_without_browsers shutdown];

  EXPECT_EQ(1, source_browser_->GetWebStateList()->count());
  ASSERT_TRUE(tab_opener_.openedTabMode.has_value());
  EXPECT_EQ(ApplicationMode::NORMAL, tab_opener_.openedTabMode.value());
  EXPECT_EQ(GURL(kChromeUINewTabURL), tab_opener_.openedTabURL);
}

// Tests that a tab move activity for a tab that doesn't exist anymore opens a
// new tab page in the mode of the tab.
TEST_F(TaskRequestForWindowActivityTest, TabMoveOfMissingTabOpensNTP) {
  [CreateTask(ActivityToMoveTab(web::WebStateID::NewUnique(), YES))
      executeWithCompletion:base::DoNothing()];

  ASSERT_TRUE(tab_opener_.openedTabMode.has_value());
  EXPECT_EQ(ApplicationMode::INCOGNITO, tab_opener_.openedTabMode.value());
  EXPECT_EQ(GURL(kChromeUINewTabURL), tab_opener_.openedTabURL);
}

// Tests that a tab move activity requires the initial UI in the mode of the
// moved tab.
TEST_F(TaskRequestForWindowActivityTest, TabMoveInitialUIMode) {
  EXPECT_EQ(ApplicationMode::NORMAL,
            CreateTask(ActivityToMoveTab(web::WebStateID::NewUnique(), NO))
                .initialUIMode);
  EXPECT_EQ(ApplicationMode::INCOGNITO,
            CreateTask(ActivityToMoveTab(web::WebStateID::NewUnique(), YES))
                .initialUIMode);
}

// Tests that a URL load activity doesn't require any initial UI mode.
TEST_F(TaskRequestForWindowActivityTest, URLLoadHasNoInitialUIMode) {
  EXPECT_EQ(std::nullopt,
            CreateTask(ActivityToLoadURL(WindowActivityContextMenuOrigin,
                                         GURL("https://example.com"),
                                         web::Referrer(), YES))
                .initialUIMode);
}

// Tests that window activities aren't recorded as external intents.
TEST_F(TaskRequestForWindowActivityTest, DoesNotRecordIntentMetrics) {
  base::HistogramTester histogram_tester;

  [CreateTask(
      ActivityToLoadURL(WindowActivityToolsOrigin, GURL(kChromeUINewTabURL)))
      executeWithCompletion:base::DoNothing()];

  histogram_tester.ExpectTotalCount(kAppLaunchSource, 0);
  histogram_tester.ExpectTotalCount(kUMAMobileSessionStartActionHistogram, 0);
}
