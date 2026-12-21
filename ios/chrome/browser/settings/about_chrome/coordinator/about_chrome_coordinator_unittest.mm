// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/about_chrome/coordinator/about_chrome_coordinator.h"

#import <optional>

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/settings/about_chrome/coordinator/about_chrome_coordinator_delegate.h"
#import "ios/chrome/browser/settings/about_chrome/ui/about_chrome_mutator.h"
#import "ios/chrome/browser/settings/about_chrome/ui/about_chrome_table_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/test/fakes/fake_ui_navigation_controller.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// Fake delegate recording removal callbacks from `AboutChromeCoordinator`.
@interface FakeAboutChromeCoordinatorDelegate
    : NSObject <AboutChromeCoordinatorDelegate>
// Coordinator passed to the most recent removal callback.
@property(nonatomic, weak) AboutChromeCoordinator* removedCoordinator;
@end

@implementation FakeAboutChromeCoordinatorDelegate

#pragma mark - AboutChromeCoordinatorDelegate

- (void)aboutChromeCoordinatorViewControllerWasRemoved:
    (AboutChromeCoordinator*)coordinator {
  self.removedCoordinator = coordinator;
}

@end

namespace {

// Test fixture for `AboutChromeCoordinator`.
class AboutChromeCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(PasteboardServiceFactory::GetInstance(),
                              fake_pasteboard_.GetTestingFactory());
    profile_ = std::move(builder).Build();
    browser_.emplace(profile_.get());
    navigation_controller_ = [[FakeUINavigationController alloc] init];

    mock_scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    mock_snackbar_handler_ = OCMStrictProtocolMock(@protocol(SnackbarCommands));
    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mock_scene_handler_
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher startDispatchingToTarget:mock_snackbar_handler_
                             forProtocol:@protocol(SnackbarCommands)];
    coordinator_ = [[AboutChromeCoordinator alloc]
        initWithBaseNavigationController:navigation_controller_
                                 browser:&browser_.value()];
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
    EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
    PlatformTest::TearDown();
  }

  // Returns the top view controller cast to `AboutChromeTableViewController`.
  AboutChromeTableViewController* TopAboutChromeViewController() {
    return base::apple::ObjCCastStrict<AboutChromeTableViewController>(
        navigation_controller_.topViewController);
  }

  web::WebTaskEnvironment task_environment_;
  // Declared before `profile_` so it outlives `PasteboardService`.
  FakePasteboard fake_pasteboard_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::optional<TestBrowser> browser_;
  FakeUINavigationController* navigation_controller_;
  OCMockObject<SceneCommands>* mock_scene_handler_;
  OCMockObject<SnackbarCommands>* mock_snackbar_handler_;
  AboutChromeCoordinator* coordinator_;
};

// Tests that starting the coordinator pushes `AboutChromeTableViewController`
// and wires its handlers, mutator, and presentation delegate.
TEST_F(AboutChromeCoordinatorTest, StartPushesViewControllerAndWiresMutator) {
  [coordinator_ start];

  ASSERT_EQ(1u, navigation_controller_.viewControllers.count);
  AboutChromeTableViewController* view_controller =
      TopAboutChromeViewController();
  EXPECT_TRUE(view_controller.sceneHandler);
  EXPECT_TRUE(view_controller.snackbarHandler);
  ASSERT_TRUE(view_controller.mutator);
  EXPECT_TRUE(view_controller.presentationDelegate);

  [view_controller.mutator copyText:@"test_version"];

  EXPECT_EQ(1u, fake_pasteboard_.write_count());
  EXPECT_NSEQ(@"test_version", fake_pasteboard_.StoredText());
}

// Tests that `-stop` disconnects the mediator and clears view controller
// references.
TEST_F(AboutChromeCoordinatorTest, StopDisconnectsMediatorAndClearsReferences) {
  [coordinator_ start];

  AboutChromeTableViewController* view_controller =
      TopAboutChromeViewController();
  id<AboutChromeMutator> mutator = view_controller.mutator;
  ASSERT_TRUE(mutator);

  [coordinator_ stop];

  EXPECT_FALSE(view_controller.mutator);
  EXPECT_FALSE(view_controller.presentationDelegate);

  [mutator copyText:@"test_version"];

  EXPECT_EQ(0u, fake_pasteboard_.write_count());
}

// Tests that removing the view controller notifies the coordinator delegate.
TEST_F(AboutChromeCoordinatorTest, RemovingViewControllerNotifiesDelegate) {
  FakeAboutChromeCoordinatorDelegate* delegate =
      [[FakeAboutChromeCoordinatorDelegate alloc] init];
  coordinator_.delegate = delegate;
  [coordinator_ start];

  AboutChromeTableViewController* view_controller =
      TopAboutChromeViewController();
  [view_controller didMoveToParentViewController:nil];

  EXPECT_EQ(coordinator_, delegate.removedCoordinator);
}

}  // namespace
