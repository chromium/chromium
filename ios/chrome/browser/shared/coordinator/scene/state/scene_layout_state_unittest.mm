// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"

#import "base/run_loop.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_test_passkey_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_transition_coordinating.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace {

using layout_state::LayoutStateTestPassKeyFactory;

// Helper functions to return domain-level passkeys used to mutate the layout
// state in tests.
inline LayoutStateScenePassKey ScenePassKey() {
  return LayoutStateTestPassKeyFactory::CreateSceneKey();
}
inline LayoutStateAssistantPassKey AssistantPassKey() {
  return LayoutStateTestPassKeyFactory::CreateAssistantKey();
}

// Tests for SceneLayoutState.
class LayoutStateTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    layout_state_ = [[SceneLayoutState alloc] init];
  }

  base::test::TaskEnvironment task_environment_;
  SceneLayoutState* layout_state_;
};

// Tests that adding an observer works and it receives updates.
TEST_F(LayoutStateTest, AddObserver) {
  id mock_observer = OCMProtocolMock(@protocol(SceneLayoutStateObserver));
  [layout_state_ addObserver:mock_observer];

  OCMExpect([mock_observer layoutState:layout_state_
             willChangeContainedLayout:YES
             withTransitionCoordinator:nil]);

  [layout_state_ setContainedLayoutActive:YES scenePassKey:ScenePassKey()];

  [mock_observer verify];

  OCMExpect([mock_observer layoutState:layout_state_
             willChangeContainedLayout:NO
             withTransitionCoordinator:nil]);

  [layout_state_ setContainedLayoutActive:NO
                         assistantPassKey:AssistantPassKey()];

  [mock_observer verify];
}

// Tests that willChangeContainedLayout is called with the provided coordinator.
TEST_F(LayoutStateTest, WillChangeWithCoordinator) {
  id mock_observer = OCMProtocolMock(@protocol(SceneLayoutStateObserver));
  [layout_state_ addObserver:mock_observer];

  id mock_coordinator =
      OCMProtocolMock(@protocol(LayoutTransitionCoordinating));

  OCMExpect([mock_observer layoutState:layout_state_
             willChangeContainedLayout:YES
             withTransitionCoordinator:mock_coordinator]);

  [layout_state_ setContainedLayoutActive:YES
                withTransitionCoordinator:mock_coordinator
                             scenePassKey:ScenePassKey()];

  [mock_observer verify];

  OCMExpect([mock_observer layoutState:layout_state_
             willChangeContainedLayout:NO
             withTransitionCoordinator:mock_coordinator]);

  [layout_state_ setContainedLayoutActive:NO
                withTransitionCoordinator:mock_coordinator
                         assistantPassKey:AssistantPassKey()];

  [mock_observer verify];
}

// Tests that containedLayoutSupported updates observers.
TEST_F(LayoutStateTest, ContainedLayoutSupported) {
  id mock_observer = OCMProtocolMock(@protocol(SceneLayoutStateObserver));
  [layout_state_ addObserver:mock_observer];

  OCMExpect([mock_observer layoutState:layout_state_
      didChangeContainedLayoutSupported:YES]);

  [layout_state_ setContainedLayoutSupported:YES passKey:ScenePassKey()];

  [mock_observer verify];
}

// Tests that windowedMode updates observers.
TEST_F(LayoutStateTest, WindowedMode) {
  id mock_observer = OCMProtocolMock(@protocol(SceneLayoutStateObserver));
  [layout_state_ addObserver:mock_observer];

  OCMExpect([mock_observer layoutState:layout_state_
                 didChangeWindowedMode:YES]);

  [layout_state_ setWindowedMode:YES passKey:ScenePassKey()];

  [mock_observer verify];
}

// Tests that appBarPosition updates observers.
TEST_F(LayoutStateTest, AppBarPosition) {
  id mock_observer = OCMProtocolMock(@protocol(SceneLayoutStateObserver));
  [layout_state_ addObserver:mock_observer];

  OCMExpect([mock_observer layoutState:layout_state_
               didChangeAppBarPosition:AppBarPosition::kBottom]);

  [layout_state_ setAppBarPosition:AppBarPosition::kBottom
                           passKey:ScenePassKey()];

  [mock_observer verify];
}

// Tests that assistantContainerCutoutRadius updates observers.
TEST_F(LayoutStateTest, CutoutRadius) {
  id mock_observer = OCMProtocolMock(@protocol(SceneLayoutStateObserver));
  [layout_state_ addObserver:mock_observer];

  OCMExpect([mock_observer layoutState:layout_state_
      didChangeAssistantContainerCutoutRadius:10.0]);

  [layout_state_ setAssistantContainerCutoutRadius:10.0
                                           passKey:AssistantPassKey()];

  EXPECT_EQ(layout_state_.assistantContainerCutoutRadius, 10.0);

  [mock_observer verify];
}

// Tests that assistantContainerInvoked updates observers.
TEST_F(LayoutStateTest, AssistantContainerInvoked) {
  id mock_observer = OCMProtocolMock(@protocol(SceneLayoutStateObserver));
  [layout_state_ addObserver:mock_observer];

  OCMExpect([mock_observer layoutState:layout_state_
      didChangeAssistantContainerInvoked:YES]);

  [layout_state_ setAssistantContainerInvoked:YES passKey:AssistantPassKey()];

  EXPECT_TRUE(layout_state_.assistantContainerInvoked);

  [mock_observer verify];
}

// Tests that geminiFloatyInvoked updates observers.
TEST_F(LayoutStateTest, GeminiFloatyInvoked) {
  id mock_observer = OCMProtocolMock(@protocol(SceneLayoutStateObserver));
  [layout_state_ addObserver:mock_observer];

  OCMExpect([mock_observer layoutState:layout_state_
          didChangeGeminiFloatyInvoked:YES]);

  [layout_state_ setGeminiFloatyInvoked:YES passKey:AssistantPassKey()];

  EXPECT_TRUE(layout_state_.geminiFloatyInvoked);

  [mock_observer verify];
}

// Tests that the App Bar is never shown on iPhone Duo: folded, in portrait or
// landscape, where the vertical sidebar hosts its buttons, nor in the
// Regular-Compact size classes that UIKit briefly reports while unfolding from
// landscape.
TEST_F(LayoutStateTest, NoAppBarOnDuo) {
  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  ASSERT_TRUE(window.windowScene);
  UIView* view = [[UIView alloc] init];
  [window addSubview:view];
  view.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  view.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  [view updateTraitsIfNeeded];
  if (!IsDuoVerticalBarSupported()) {
    // Without the iPhone Duo layout, a compact-width portrait window shows the
    // App Bar at the bottom.
    [layout_state_ updateAppBarPositionWithView:view
                                    coordinator:nil
                                        passKey:ScenePassKey()];
    EXPECT_EQ(AppBarPosition::kBottom, layout_state_.appBarPosition);
  }

  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  for (UIUserInterfaceSizeClass horizontal_size_class :
       {UIUserInterfaceSizeClassCompact, UIUserInterfaceSizeClassRegular}) {
    for (UIUserInterfaceSizeClass vertical_size_class :
         {UIUserInterfaceSizeClassRegular, UIUserInterfaceSizeClassCompact}) {
      view.traitOverrides.horizontalSizeClass = horizontal_size_class;
      view.traitOverrides.verticalSizeClass = vertical_size_class;
      [view updateTraitsIfNeeded];
      [layout_state_ updateAppBarPositionWithView:view
                                      coordinator:nil
                                          passKey:ScenePassKey()];
      EXPECT_EQ(AppBarPosition::kNone, layout_state_.appBarPosition);
    }
  }
}

}  // namespace
