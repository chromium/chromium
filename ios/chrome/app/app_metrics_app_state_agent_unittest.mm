// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/app_metrics_app_state_agent.h"

#import <UIKit/UIKit.h>

#import "base/test/metrics/histogram_tester.h"
#import "base/test/task_environment.h"
#import "ios/chrome/app/application_delegate/app_init_stage_test_utils.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/fake_startup_information.h"
#import "ios/chrome/app/application_delegate/metrics_mediator.h"
#import "ios/chrome/app/deferred_initialization_runner.h"
#import "ios/chrome/browser/metrics/model/duo_layout_metrics.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// A fake that allows overriding connectedScenes.
@interface FakeAppState : AppState
@property(nonatomic, strong) NSArray<SceneState*>* connectedScenes;
// Init stage that will be returned by the initStage getter when testing.
@property(nonatomic, assign) AppInitStage initStageForTesting;
@end

@implementation FakeAppState

- (AppInitStage)initStage {
  return self.initStageForTesting;
}

@end

namespace {

// Name of the histogram recording the iPhone Duo layout on scene activation.
constexpr char kDuoLayoutOnActivationHistogram[] =
    "IOS.Duo.Layout.OnActivation";

}  // namespace

AppInitStage GetMinimalInitStageThatAllowsLogging() {
  return AppInitStage::kBrowserObjectsForBackgroundHandlers;
}

AppInitStage GetMaximalInitStageThatDontAllowLogging() {
  return PreviousAppInitStage(GetMinimalInitStageThatAllowsLogging());
}

class AppMetricsAppStateAgentTest : public PlatformTest {
 protected:
  AppMetricsAppStateAgentTest() {
    agent_ = [[AppMetricsAppStateAgent alloc] init];

    startup_information_ = [[FakeStartupInformation alloc] init];
    app_state_ =
        [[FakeAppState alloc] initWithStartupInformation:startup_information_];
  }

  void SetUp() override {
    PlatformTest::SetUp();
    app_state_.initStageForTesting = GetMinimalInitStageThatAllowsLogging();
    [agent_ setAppState:app_state_];
  }

  void TearDown() override {
    [app_state_.deferredRunner cancelAllBlocks];
    PlatformTest::TearDown();
  }

  void SimulateTransitionToCurrentStage() {
    AppInitStage previousStage =
        app_state_.initStage == AppInitStage::kStart
            ? AppInitStage::kStart
            : PreviousAppInitStage(app_state_.initStage);
    [agent_ appState:app_state_ didTransitionFromInitStage:previousStage];
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  FakeStartupInformation* startup_information_;
  AppMetricsAppStateAgent* agent_;
  FakeAppState* app_state_;
};

// Tests that -logStartupDuration: and -createStartupTrackingTask are called
// once and in the right order for a regular startup (no safe mode).
TEST_F(AppMetricsAppStateAgentTest, LogStartupDuration) {
  id metricsMediator = [OCMockObject mockForClass:[MetricsMediator class]];

  [[metricsMediator expect] createStartupTrackingTask];
  [[metricsMediator expect] logStartupDuration:startup_information_];
  [metricsMediator setExpectationOrderMatters:YES];

  SceneState* sceneA = [[SceneState alloc] init];
  SceneState* sceneB = [[SceneState alloc] init];
  app_state_.connectedScenes = @[ sceneA, sceneB ];
  [agent_ appState:app_state_ sceneConnected:sceneA];
  [agent_ appState:app_state_ sceneConnected:sceneB];

  // Simulate transitioning to the current app init stage before scenes going on
  // the foreground.
  AppInitStage previousInitStage = PreviousAppInitStage(app_state_.initStage);
  [agent_ appState:app_state_ didTransitionFromInitStage:previousInitStage];

  // Should not log startup duration until the scene is active.
  sceneA.activationLevel = SceneActivationLevelForegroundInactive;
  sceneB.activationLevel = SceneActivationLevelForegroundInactive;

  // Should only log startup once when the first scene becomes active.
  sceneA.activationLevel = SceneActivationLevelForegroundActive;
  sceneB.activationLevel = SceneActivationLevelForegroundActive;

  // Should not log startup when scene becomes active again.
  sceneA.activationLevel = SceneActivationLevelBackground;
  sceneB.activationLevel = SceneActivationLevelBackground;
  sceneA.activationLevel = SceneActivationLevelForegroundActive;
  sceneB.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_OCMOCK_VERIFY(metricsMediator);
}

// Tests that the `TakeStartupMemorySnapshot` deferred block captures the
// physical memory footprint in `StartupInformation` and logs to UMA.
TEST_F(AppMetricsAppStateAgentTest, CapturesStartupMemoryFootprint) {
  base::HistogramTester histogram_tester;

  SceneState* scene = [[SceneState alloc] init];
  app_state_.connectedScenes = @[ scene ];
  [agent_ appState:app_state_ sceneConnected:scene];

  AppInitStage previousInitStage = PreviousAppInitStage(app_state_.initStage);
  [agent_ appState:app_state_ didTransitionFromInitStage:previousInitStage];

  scene.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_EQ(startup_information_.startupMemoryFootprintBytes, 0u);
  histogram_tester.ExpectTotalCount("Memory.Browser.MemoryFootprint.Startup",
                                    0);

  [app_state_.deferredRunner runBlockNamed:kTakeStartupMemorySnapshot];
  EXPECT_GT(startup_information_.startupMemoryFootprintBytes, 0u);
  histogram_tester.ExpectTotalCount("Memory.Browser.MemoryFootprint.Startup",
                                    1);
}

// Tests that -logStartupDuration: and  and -createStartupTrackingTask are not
// called when there is safe mode during startup.
TEST_F(AppMetricsAppStateAgentTest, LogStartupDurationWhenSafeMode) {
  id metricsMediator = [OCMockObject mockForClass:[MetricsMediator class]];

  [[metricsMediator reject] createStartupTrackingTask];
  [[metricsMediator reject] logStartupDuration:startup_information_];

  app_state_.initStageForTesting = GetMaximalInitStageThatDontAllowLogging();

  SceneState* sceneA = [[SceneState alloc] init];
  app_state_.connectedScenes = @[ sceneA ];
  [agent_ appState:app_state_ sceneConnected:sceneA];

  // Simulate transitioning to the current app init stage before scenes going on
  // the foreground.
  AppInitStage previousInitStage = PreviousAppInitStage(app_state_.initStage);
  [agent_ appState:app_state_ didTransitionFromInitStage:previousInitStage];

  // This would normally log startup information, but not when in safe mode.
  sceneA.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_OCMOCK_VERIFY(metricsMediator);
}

// Tests that on iPhone Duo, the window's layout is recorded each time a scene
// becomes foreground and active, from the first activation at startup on.
TEST_F(AppMetricsAppStateAgentTest, RecordsDuoLayoutOnActivation) {
  ScopedDuoVerticalBarSupportedForTesting duo_vertical_bar_supported;
  base::HistogramTester histogram_tester;
  // Without a window scene, the window is neither windowed nor landscape.
  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 400, 800)];
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  [window updateTraitsIfNeeded];
  SceneState* scene = [[SceneState alloc] init];
  scene.window = window;
  app_state_.connectedScenes = @[ scene ];
  [agent_ appState:app_state_ sceneConnected:scene];

  scene.activationLevel = SceneActivationLevelForegroundInactive;
  histogram_tester.ExpectTotalCount(kDuoLayoutOnActivationHistogram, 0);
  scene.activationLevel = SceneActivationLevelForegroundActive;
  histogram_tester.ExpectUniqueSample(kDuoLayoutOnActivationHistogram,
                                      DuoLayout::kFoldedPortrait, 1);

  // Coming back to the scene records it again, in the new layout.
  scene.activationLevel = SceneActivationLevelBackground;
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  [window updateTraitsIfNeeded];
  scene.activationLevel = SceneActivationLevelForegroundActive;
  histogram_tester.ExpectBucketCount(kDuoLayoutOnActivationHistogram,
                                     DuoLayout::kFoldedPortrait, 1);
  histogram_tester.ExpectBucketCount(kDuoLayoutOnActivationHistogram,
                                     DuoLayout::kUnfoldedPortrait, 1);
}

// Tests that the layout isn't recorded on other devices than iPhone Duo.
TEST_F(AppMetricsAppStateAgentTest, SkipsDuoLayoutOnOtherDevices) {
  if (IsDuoVerticalBarSupported()) {
    GTEST_SKIP() << "Requires a non-Duo simulator.";
  }
  base::HistogramTester histogram_tester;
  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 400, 800)];
  SceneState* scene = [[SceneState alloc] init];
  scene.window = window;
  app_state_.connectedScenes = @[ scene ];
  [agent_ appState:app_state_ sceneConnected:scene];
  scene.activationLevel = SceneActivationLevelForegroundActive;
  histogram_tester.ExpectTotalCount(kDuoLayoutOnActivationHistogram, 0);
}

// Tests that on iPhone Duo, the layout of a scene that became active before
// histograms can be persisted is only recorded once they can.
TEST_F(AppMetricsAppStateAgentTest, DefersDuoLayoutUntilBrowserObjects) {
  ScopedDuoVerticalBarSupportedForTesting duo_vertical_bar_supported;
  base::HistogramTester histogram_tester;
  app_state_.initStageForTesting = GetMaximalInitStageThatDontAllowLogging();
  // Without a window scene, the window is neither windowed nor landscape.
  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 400, 800)];
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  [window updateTraitsIfNeeded];
  SceneState* active_scene = [[SceneState alloc] init];
  active_scene.window = window;
  SceneState* background_scene = [[SceneState alloc] init];
  background_scene.window = window;
  app_state_.connectedScenes = @[ active_scene, background_scene ];
  [agent_ appState:app_state_ sceneConnected:active_scene];
  [agent_ appState:app_state_ sceneConnected:background_scene];

  active_scene.activationLevel = SceneActivationLevelForegroundActive;
  background_scene.activationLevel = SceneActivationLevelBackground;
  histogram_tester.ExpectTotalCount(kDuoLayoutOnActivationHistogram, 0);

  // Only the scene that is still active is recorded.
  app_state_.initStageForTesting = GetMinimalInitStageThatAllowsLogging();
  SimulateTransitionToCurrentStage();
  histogram_tester.ExpectUniqueSample(kDuoLayoutOnActivationHistogram,
                                      DuoLayout::kFoldedPortrait, 1);
}
