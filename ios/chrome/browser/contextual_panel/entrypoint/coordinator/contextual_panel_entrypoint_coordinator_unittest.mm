// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/contextual_panel/entrypoint/coordinator/contextual_panel_entrypoint_coordinator.h"

#import <memory>

#import "base/test/task_environment.h"
#import "ios/chrome/browser/contextual_panel/entrypoint/coordinator/contextual_panel_entrypoint_mediator_delegate.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// Test fixture for ContextualPanelEntrypointCoordinator.
class ContextualPanelEntrypointCoordinatorTest : public PlatformTest {
 protected:
  ContextualPanelEntrypointCoordinatorTest()
      : profile_(TestProfileIOS::Builder().Build()), browser_(profile_.get()) {
    mock_fullscreen_handler_ =
        OCMStrictProtocolMock(@protocol(FullscreenCommands));
    [browser_.GetCommandDispatcher()
        startDispatchingToTarget:mock_fullscreen_handler_
                     forProtocol:@protocol(FullscreenCommands)];
    coordinator_ = [[ContextualPanelEntrypointCoordinator alloc]
        initWithBaseViewController:nil
                           browser:&browser_];
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  TestBrowser browser_;
  id mock_fullscreen_handler_;
  ContextualPanelEntrypointCoordinator* coordinator_;
};

// Tests that disabling fullscreen through the entrypoint coordinator passes
// `kDisabledByContextualPanel` and reenables fullscreen on enable or IPH
// dismissal.
TEST_F(ContextualPanelEntrypointCoordinatorTest,
       DisableFullscreenRecordsContextualPanelTrigger) {
  id<ContextualPanelEntrypointMediatorDelegate> mediator_delegate =
      static_cast<id>(coordinator_);

  OCMExpect([mock_fullscreen_handler_
      disableFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                       kDisabledByContextualPanel
                          animated:YES]);
  [mediator_delegate disableFullscreen];
  EXPECT_OCMOCK_VERIFY(mock_fullscreen_handler_);

  OCMExpect([mock_fullscreen_handler_ reenableFullscreen]);
  [mediator_delegate enableFullscreen];
  EXPECT_OCMOCK_VERIFY(mock_fullscreen_handler_);

  OCMExpect([mock_fullscreen_handler_
      disableFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                       kDisabledByContextualPanel
                          animated:YES]);
  [mediator_delegate disableFullscreen];
  EXPECT_OCMOCK_VERIFY(mock_fullscreen_handler_);

  OCMExpect([mock_fullscreen_handler_ reenableFullscreen]);
  [coordinator_ notifyContextualPanelEntrypointIPHDismissed];
  EXPECT_OCMOCK_VERIFY(mock_fullscreen_handler_);
}
