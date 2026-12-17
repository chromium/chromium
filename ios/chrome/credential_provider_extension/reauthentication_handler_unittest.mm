// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/reauthentication_handler.h"

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#import "base/apple/bundle_locations.h"
#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/extension_open_url.h"
#import "ios/chrome/common/ui/reauthentication/fake_reauthentication_module.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "ios/chrome/credential_provider_extension/generated_localized_strings.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// Fake responder implementing the iOS 18+ `openURL:options:completionHandler:`
// selector (and intentionally not the deprecated `openURL:` selector).
@interface FakeURLOpeningResponder : UIResponder

// Most recent URL passed to `-openURL:options:completionHandler:`.
@property(nonatomic, strong) NSURL* openedURL;

// Number of times `-openURL:options:completionHandler:` was invoked.
@property(nonatomic, assign) NSInteger openCallCount;

// Completion block captured from the most recent open call.
@property(nonatomic, copy) BlockWithBoolean lastCompletion;

@end

@implementation FakeURLOpeningResponder

- (void)openURL:(NSURL*)URL
              options:(NSDictionary*)options
    completionHandler:(BlockWithBoolean)completion {
  self.openedURL = URL;
  self.openCallCount += 1;
  self.lastCompletion = completion;
}

@end

// `UIViewController` subclass that captures presented view controllers
// synchronously and exposes a controllable `nextResponder`.
@interface FakePresentingViewController : UIViewController

// Responder returned from `-nextResponder`.
@property(nonatomic, weak) UIResponder* customNextResponder;

// Most recent view controller passed to
// `-presentViewController:animated:completion:`.
@property(nonatomic, strong) UIViewController* capturedPresentedViewController;

// Number of times `-presentViewController:animated:completion:` was invoked.
@property(nonatomic, assign) int presentCallCount;

// Value returned from `-isBeingPresented`.
@property(nonatomic, assign) BOOL shouldSimulateBeingPresented;

// Value returned from `-isBeingDismissed`.
@property(nonatomic, assign) BOOL shouldSimulateBeingDismissed;

// View controller returned from `-presentedViewController`.
@property(nonatomic, strong) UIViewController* stubbedPresentedViewController;

// Transition coordinator returned from `-transitionCoordinator`.
@property(nonatomic, strong) id<UIViewControllerTransitionCoordinator>
    stubbedTransitionCoordinator;

@end

@implementation FakePresentingViewController

- (UIResponder*)nextResponder {
  return self.customNextResponder;
}

- (BOOL)isBeingPresented {
  return self.shouldSimulateBeingPresented;
}

- (BOOL)isBeingDismissed {
  return self.shouldSimulateBeingDismissed;
}

- (UIViewController*)presentedViewController {
  return self.stubbedPresentedViewController ?: [super presentedViewController];
}

- (id<UIViewControllerTransitionCoordinator>)transitionCoordinator {
  return self.stubbedTransitionCoordinator ?: [super transitionCoordinator];
}

- (void)presentViewController:(UIViewController*)viewControllerToPresent
                     animated:(BOOL)flag
                   completion:(ProceduralBlock)completion {
  self.presentCallCount += 1;
  self.capturedPresentedViewController = viewControllerToPresent;
  if (completion) {
    completion();
  }
}

@end

// Records invocations of `ReauthenticationResultBlock` for test assertions.
@interface ReauthResultRecorder : NSObject

// Number of times `-recordResult:` has been called.
@property(nonatomic, assign) int callCount;

// Most recent `ReauthenticationResult` passed to `-recordResult:`.
@property(nonatomic, assign) ReauthenticationResult lastResult;

// Records `result` and increments `callCount`.
- (void)recordResult:(ReauthenticationResult)result;

@end

@implementation ReauthResultRecorder

- (void)recordResult:(ReauthenticationResult)result {
  self.callCount += 1;
  self.lastResult = result;
}

@end

// Captured arguments from a mocked `openURL:options:completionHandler:` call.
@interface OpenURLCapture : NSObject

// URL passed to `-openURL:options:completionHandler:`.
@property(nonatomic, strong) NSURL* URL;

// Completion block passed to `-openURL:options:completionHandler:`.
@property(nonatomic, copy) BlockWithBoolean completion;

@end

@implementation OpenURLCapture
@end

namespace {

using AlertActionHandler = void (^)(UIAlertAction*);

NSString* const kExpectedAppGroupCommandURL =
    @"googlechrome://x-callback-url/app-group-command";

NSString* AppGroupCommandPreferenceKey() {
  return base::SysUTF8ToNSString(app_group::kChromeAppGroupCommandPreference);
}

// Simulates a tap on `action`. `UIAlertAction` has no public API to trigger
// its handler, so this reads it through key-value coding.
void TapAlertAction(UIAlertAction* action) {
  AlertActionHandler handler = [action valueForKey:@"handler"];
  ASSERT_TRUE(handler);
  handler(action);
}

// Captures the URL and completion block arguments from an
// `openURL:options:completionHandler:` invocation into `capture`.
void CaptureOpenURLInvocation(NSInvocation* invocation,
                              OpenURLCapture* capture) {
  __unsafe_unretained NSURL* url = nil;
  [invocation getArgument:&url atIndex:2];
  capture.URL = url;
  __unsafe_unretained BlockWithBoolean completion = nil;
  [invocation getArgument:&completion atIndex:4];
  capture.completion = completion;
}

// Returns the first connected `UIWindowScene`, or `nil` if none is connected.
UIWindowScene* FindConnectedWindowScene() {
  for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
    if (UIWindowScene* window_scene =
            base::apple::ObjCCast<UIWindowScene>(scene)) {
      return window_scene;
    }
  }
  return nil;
}

class ReauthenticationHandlerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    [app_group::GetGroupUserDefaults()
        removeObjectForKey:AppGroupCommandPreferenceKey()];

    mock_bundle_ = OCMClassMock([NSBundle class]);
    OCMStub([mock_bundle_ objectForInfoDictionaryKey:@"KSChannelChromeScheme"])
        .andReturn(@"googlechrome");
    base::apple::SetOverrideFrameworkBundle(mock_bundle_);

    reauth_module_ = [[FakeReauthenticationModule alloc] init];
    reauth_module_.canAttempt = NO;
    handler_ = [[ReauthenticationHandler alloc]
        initWithReauthenticationModule:reauth_module_];
    responder_ = [[FakeURLOpeningResponder alloc] init];
    view_controller_ = [[FakePresentingViewController alloc] init];
    view_controller_.customNextResponder = responder_;
    window_scene_ = FindConnectedWindowScene();
    previous_key_window_ = window_scene_.keyWindow;
    window_ = window_scene_
                  ? [[UIWindow alloc] initWithWindowScene:window_scene_]
                  : [[UIWindow alloc] init];
    window_.rootViewController = view_controller_;
    [window_ makeKeyAndVisible];
    [view_controller_ loadViewIfNeeded];
    recorder_ = [[ReauthResultRecorder alloc] init];
  }

  void TearDown() override {
    [window_.rootViewController dismissViewControllerAnimated:NO
                                                   completion:nil];
    window_.rootViewController = nil;
    window_.hidden = YES;
    window_.windowScene = nil;
    [previous_key_window_ makeKeyAndVisible];
    window_ = nil;
    previous_key_window_ = nil;
    base::apple::SetOverrideFrameworkBundle(nil);
    [(OCMockObject*)mock_bundle_ stopMocking];
    [app_group::GetGroupUserDefaults()
        removeObjectForKey:AppGroupCommandPreferenceKey()];
    PlatformTest::TearDown();
  }

  // Triggers reauthentication on `presenter`, recording the result into
  // `recorder_`.
  void VerifyUserOnViewController(UIViewController* presenter) {
    __weak ReauthResultRecorder* weak_recorder = recorder_;
    [handler_ verifyUserToAccessPasskeys:NO
                   withCompletionHandler:^(ReauthenticationResult result) {
                     [weak_recorder recordResult:result];
                   }
         presentReminderOnViewController:presenter];
  }

  // Triggers the "Set Up Screen Lock" alert on `presenter` and returns it.
  UIAlertController* PresentSetPasscodeAlert(
      FakePresentingViewController* presenter) {
    VerifyUserOnViewController(presenter);
    return base::apple::ObjCCastStrict<UIAlertController>(
        presenter.capturedPresentedViewController);
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
  NSBundle* mock_bundle_;
  FakeReauthenticationModule* reauth_module_;
  ReauthenticationHandler* handler_;
  FakeURLOpeningResponder* responder_;
  FakePresentingViewController* view_controller_;
  UIWindowScene* window_scene_;
  UIWindow* previous_key_window_;
  UIWindow* window_;
  ReauthResultRecorder* recorder_;
};

// Tests that the "Set Up Screen Lock" alert is presented when reauth is
// unavailable and tapping OK completes with failure without opening a URL.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserPresentsSetPasscodeAlertWhenCannotAttemptReauth) {
  UIAlertController* alert = PresentSetPasscodeAlert(view_controller_);
  ASSERT_TRUE(alert);
  EXPECT_EQ(alert.preferredStyle, UIAlertControllerStyleAlert);
  EXPECT_NSEQ(alert.title, CredentialProviderSetUpScreenlockTitleString());
  EXPECT_NSEQ(alert.message, CredentialProviderSetUpScreenlockContentString());
  NSArray<UIAlertAction*>* actions = alert.actions;
  ASSERT_EQ(actions.count, 2u);
  EXPECT_NSEQ(actions[0].title,
              CredentialProviderSetUpScreenlockLearnHowString());
  EXPECT_NSEQ(actions[1].title, CredentialProviderOkString());
  EXPECT_EQ(alert.preferredAction, actions[1]);

  TapAlertAction(actions[1]);
  EXPECT_EQ(responder_.openCallCount, 0);
  EXPECT_FALSE([app_group::GetGroupUserDefaults()
      dictionaryForKey:AppGroupCommandPreferenceKey()]);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that tapping "Learn How" writes the passcode article app group command,
// invokes `openURL:options:completionHandler:`, and defers the failure
// completion handler until the URL-open completion block fires.
TEST_F(ReauthenticationHandlerTest,
       LearnHowOpensPasscodeArticleAndDefersCompletionUntilOpenFinishes) {
  UIAlertController* alert = PresentSetPasscodeAlert(view_controller_);
  ASSERT_TRUE(alert);
  NSArray<UIAlertAction*>* actions = alert.actions;
  ASSERT_EQ(actions.count, 2u);

  TapAlertAction(actions[0]);

  EXPECT_EQ(responder_.openCallCount, 1);
  EXPECT_NSEQ(responder_.openedURL,
              [NSURL URLWithString:kExpectedAppGroupCommandURL]);

  NSDictionary* command = [app_group::GetGroupUserDefaults()
      dictionaryForKey:AppGroupCommandPreferenceKey()];
  ASSERT_TRUE(command);
  EXPECT_NSEQ(command[base::SysUTF8ToNSString(
                  app_group::kChromeAppGroupCommandAppPreference)],
              app_group::kOpenCommandSourceCredentialsExtension);
  EXPECT_NSEQ(
      command[base::SysUTF8ToNSString(
          app_group::kChromeAppGroupCommandCommandPreference)],
      base::SysUTF8ToNSString(app_group::kChromeAppGroupOpenURLCommand));
  EXPECT_NSEQ(command[base::SysUTF8ToNSString(
                  app_group::kChromeAppGroupCommandTextPreference)],
              base::SysUTF8ToNSString(kPasscodeArticleURL));

  // Completion must wait until the async URL-open callback fires so callers do
  // not tear down the extension before iOS finishes dispatching the URL.
  EXPECT_EQ(recorder_.callCount, 0);
  BlockWithBoolean completion = responder_.lastCompletion;
  ASSERT_TRUE(completion);

  completion(YES);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that tapping "Learn How" invokes the completion handler exactly once
// with failure if no responder handles `openURL:options:completionHandler:`.
TEST_F(ReauthenticationHandlerTest,
       LearnHowWithoutURLOpeningResponderCallsCompletionWithFailure) {
  UIResponder* plain_responder = [[UIResponder alloc] init];
  view_controller_.customNextResponder = plain_responder;

  UIAlertController* alert = PresentSetPasscodeAlert(view_controller_);
  ASSERT_TRUE(alert);
  NSArray<UIAlertAction*>* actions = alert.actions;
  ASSERT_EQ(actions.count, 2u);

  TapAlertAction(actions[0]);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that tapping "Learn How" invokes the completion handler exactly once
// with failure if the app URL scheme is unavailable and `AppGroupCommand` does
// not dispatch.
TEST_F(ReauthenticationHandlerTest,
       LearnHowWithoutChromeSchemeCallsCompletionWithFailure) {
  NSBundle* empty_bundle = OCMClassMock([NSBundle class]);
  base::ScopedClosureRunner stop_mocking(base::BindOnce(
      [](NSBundle* bundle) {
        base::apple::SetOverrideFrameworkBundle(nil);
        [(OCMockObject*)bundle stopMocking];
      },
      empty_bundle));
  base::apple::SetOverrideFrameworkBundle(empty_bundle);

  UIAlertController* alert = PresentSetPasscodeAlert(view_controller_);
  ASSERT_TRUE(alert);
  NSArray<UIAlertAction*>* actions = alert.actions;
  ASSERT_EQ(actions.count, 2u);

  TapAlertAction(actions[0]);
  EXPECT_EQ(responder_.openCallCount, 0);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that the "Learn How" alert action does not retain
// `ReauthenticationHandler` and still opens the URL and completes cleanly when
// tapped while the presenting view controller is alive.
TEST_F(ReauthenticationHandlerTest,
       LearnHowAfterHandlerDeallocatedDoesNotRetainHandler) {
  __weak ReauthenticationHandler* weak_handler = nil;
  UIAlertController* alert = nil;
  @autoreleasepool {
    weak_handler = handler_;
    alert = PresentSetPasscodeAlert(view_controller_);
    handler_ = nil;
  }

  EXPECT_FALSE(weak_handler);
  ASSERT_TRUE(alert);
  NSArray<UIAlertAction*>* actions = alert.actions;
  ASSERT_EQ(actions.count, 2u);

  TapAlertAction(actions[0]);
  EXPECT_EQ(responder_.openCallCount, 1);
  EXPECT_EQ(recorder_.callCount, 0);
  BlockWithBoolean completion = responder_.lastCompletion;
  ASSERT_TRUE(completion);

  completion(YES);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that tapping "Learn How" after the presenting view controller has been
// deallocated does not queue a stale app group command or crash.
TEST_F(ReauthenticationHandlerTest,
       LearnHowAfterPresentingViewControllerDeallocatedDoesNotWriteCommand) {
  __weak FakePresentingViewController* weak_view_controller = nil;
  UIAlertController* alert = nil;
  @autoreleasepool {
    FakePresentingViewController* transient_view_controller =
        [[FakePresentingViewController alloc] init];
    transient_view_controller.customNextResponder = responder_;
    UIView* transient_view = transient_view_controller.view;
    [window_ addSubview:transient_view];
    weak_view_controller = transient_view_controller;
    alert = PresentSetPasscodeAlert(transient_view_controller);
    transient_view_controller.capturedPresentedViewController = nil;
    [transient_view removeFromSuperview];
  }

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        return weak_view_controller == nil;
      }));
  ASSERT_TRUE(alert);
  NSArray<UIAlertAction*>* actions = alert.actions;
  ASSERT_EQ(actions.count, 2u);

  TapAlertAction(actions[0]);
  EXPECT_EQ(responder_.openCallCount, 0);
  EXPECT_FALSE([app_group::GetGroupUserDefaults()
      dictionaryForKey:AppGroupCommandPreferenceKey()]);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that requesting reauth without a presenting view controller when reauth
// is unavailable completes immediately with failure.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserWithNilViewControllerCallsCompletionWithFailure) {
  VerifyUserOnViewController(nil);
  EXPECT_FALSE(view_controller_.capturedPresentedViewController);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that requesting reauth while the presenting view controller is still
// being presented retries once and presents the alert after the transition
// completes.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserWhileBeingPresentedRetriesAndPresentsAlert) {
  view_controller_.shouldSimulateBeingPresented = YES;
  VerifyUserOnViewController(view_controller_);
  EXPECT_FALSE(view_controller_.capturedPresentedViewController);
  EXPECT_EQ(recorder_.callCount, 0);

  view_controller_.shouldSimulateBeingPresented = NO;
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        return view_controller_.capturedPresentedViewController != nil;
      }));
  UIAlertController* alert = base::apple::ObjCCastStrict<UIAlertController>(
      view_controller_.capturedPresentedViewController);
  ASSERT_EQ(alert.actions.count, 2u);
  TapAlertAction(alert.actions[1]);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that requesting reauth while the presenting view controller remains
// being presented after retry completes with failure instead of dropping the
// completion handler.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserWhileBeingPresentedFailsWhenStillTransitioning) {
  view_controller_.shouldSimulateBeingPresented = YES;
  VerifyUserOnViewController(view_controller_);
  EXPECT_FALSE(view_controller_.capturedPresentedViewController);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        return recorder_.callCount == 1;
      }));
  EXPECT_FALSE(view_controller_.capturedPresentedViewController);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that requesting reauth while the presenting view controller is being
// dismissed retries once and completes with failure if it is still dismissing.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserWhileBeingDismissedRetriesAndFailsIfStillDismissing) {
  view_controller_.shouldSimulateBeingDismissed = YES;
  VerifyUserOnViewController(view_controller_);
  EXPECT_FALSE(view_controller_.capturedPresentedViewController);
  EXPECT_EQ(recorder_.callCount, 0);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        return recorder_.callCount == 1;
      }));
  EXPECT_FALSE(view_controller_.capturedPresentedViewController);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that requesting reauth while the presenting view controller has a
// presented child that is mid-dismissal retries once and presents the alert
// once the dismissal completes.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserWhilePresentedChildIsBeingDismissedRetriesAndPresentsAlert) {
  FakePresentingViewController* dismissing_modal =
      [[FakePresentingViewController alloc] init];
  dismissing_modal.shouldSimulateBeingDismissed = YES;
  view_controller_.stubbedPresentedViewController = dismissing_modal;

  VerifyUserOnViewController(view_controller_);
  EXPECT_FALSE(view_controller_.capturedPresentedViewController);
  EXPECT_FALSE(dismissing_modal.capturedPresentedViewController);
  EXPECT_EQ(recorder_.callCount, 0);

  view_controller_.stubbedPresentedViewController = nil;
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        return view_controller_.capturedPresentedViewController != nil;
      }));
  EXPECT_FALSE(dismissing_modal.capturedPresentedViewController);
  UIAlertController* alert = base::apple::ObjCCastStrict<UIAlertController>(
      view_controller_.capturedPresentedViewController);
  ASSERT_EQ(alert.actions.count, 2u);
  TapAlertAction(alert.actions[1]);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that if the handler is deallocated while a transition retry is pending,
// the completion handler is still invoked with failure.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserWhileBeingPresentedDeallocatedHandlerCallsCompletion) {
  view_controller_.shouldSimulateBeingPresented = YES;
  @autoreleasepool {
    VerifyUserOnViewController(view_controller_);
    handler_ = nil;
  }

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        return recorder_.callCount == 1;
      }));
  EXPECT_FALSE(view_controller_.capturedPresentedViewController);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that when a presented child modal is dismissing with an active
// transition coordinator, presentation prefers the child's coordinator and
// waits until its completion block fires.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserWhileTransitioningDefersUntilTransitionCoordinatorCompletes) {
  using TransitionCompletion =
      void (^)(id<UIViewControllerTransitionCoordinatorContext>);
  __block TransitionCompletion captured_completion = nil;

  id child_coordinator =
      OCMProtocolMock(@protocol(UIViewControllerTransitionCoordinator));
  OCMStub([child_coordinator animateAlongsideTransition:nil
                                             completion:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained TransitionCompletion completion = nil;
        [invocation getArgument:&completion atIndex:3];
        captured_completion = [completion copy];
      })
      .andReturn(YES);

  id parent_coordinator =
      OCMProtocolMock(@protocol(UIViewControllerTransitionCoordinator));
  OCMReject([parent_coordinator animateAlongsideTransition:[OCMArg any]
                                                completion:[OCMArg any]]);

  FakePresentingViewController* dismissing_modal =
      [[FakePresentingViewController alloc] init];
  dismissing_modal.shouldSimulateBeingDismissed = YES;
  dismissing_modal.stubbedTransitionCoordinator = child_coordinator;
  view_controller_.stubbedPresentedViewController = dismissing_modal;
  view_controller_.stubbedTransitionCoordinator = parent_coordinator;

  VerifyUserOnViewController(view_controller_);
  ASSERT_TRUE(captured_completion);

  // Spin the runloop before the coordinator completes; presentation must stay
  // deferred.
  base::test::ios::SpinRunLoopWithMinDelay(base::Milliseconds(50));
  EXPECT_FALSE(view_controller_.capturedPresentedViewController);
  EXPECT_EQ(recorder_.callCount, 0);

  view_controller_.stubbedPresentedViewController = nil;
  view_controller_.stubbedTransitionCoordinator = nil;
  captured_completion(nil);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        return view_controller_.capturedPresentedViewController != nil;
      }));
  UIAlertController* alert = base::apple::ObjCCastStrict<UIAlertController>(
      view_controller_.capturedPresentedViewController);
  ASSERT_EQ(alert.actions.count, 2u);
  TapAlertAction(alert.actions[1]);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
  EXPECT_OCMOCK_VERIFY(parent_coordinator);
}

// Tests that if `animateAlongsideTransition:nil completion:` returns NO and
// still invokes `completion`, the retry executes only once.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserWhileTransitionCoordinatorReturnsNoRunsRetryOnlyOnce) {
  using TransitionCompletion =
      void (^)(id<UIViewControllerTransitionCoordinatorContext>);
  __block TransitionCompletion captured_completion = nil;

  id coordinator =
      OCMProtocolMock(@protocol(UIViewControllerTransitionCoordinator));
  OCMStub([coordinator animateAlongsideTransition:nil completion:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained TransitionCompletion completion = nil;
        [invocation getArgument:&completion atIndex:3];
        captured_completion = [completion copy];
      })
      .andReturn(NO);

  view_controller_.shouldSimulateBeingPresented = YES;
  view_controller_.stubbedTransitionCoordinator = coordinator;

  VerifyUserOnViewController(view_controller_);
  ASSERT_TRUE(captured_completion);

  view_controller_.shouldSimulateBeingPresented = NO;
  view_controller_.stubbedTransitionCoordinator = nil;
  captured_completion(nil);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        return view_controller_.capturedPresentedViewController != nil;
      }));
  base::test::ios::SpinRunLoopWithMinDelay(base::Milliseconds(50));
  EXPECT_EQ(view_controller_.presentCallCount, 1);
  EXPECT_EQ(recorder_.callCount, 0);

  UIAlertController* alert = base::apple::ObjCCastStrict<UIAlertController>(
      view_controller_.capturedPresentedViewController);
  ASSERT_EQ(alert.actions.count, 2u);
  TapAlertAction(alert.actions[1]);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that if the presenting view controller is deallocated while a
// transition retry is pending, the completion handler is still called with
// failure.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserWhileTransitioningDeallocatedPresenterCallsCompletion) {
  __weak FakePresentingViewController* weak_presenter = nil;
  @autoreleasepool {
    FakePresentingViewController* transient_presenter =
        [[FakePresentingViewController alloc] init];
    transient_presenter.shouldSimulateBeingPresented = YES;
    UIView* transient_view = transient_presenter.view;
    [window_ addSubview:transient_view];
    weak_presenter = transient_presenter;
    VerifyUserOnViewController(transient_presenter);
    [transient_view removeFromSuperview];
  }

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        return weak_presenter == nil && recorder_.callCount == 1;
      }));
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that requesting reauth with a view controller not attached to a window
// completes immediately with failure without forcing its view to load.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserWithDetachedViewControllerCallsCompletionWithFailure) {
  FakePresentingViewController* detached_view_controller =
      [[FakePresentingViewController alloc] init];
  UIAlertController* alert = PresentSetPasscodeAlert(detached_view_controller);
  EXPECT_FALSE(alert);
  EXPECT_FALSE(detached_view_controller.viewIfLoaded);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that tapping "Learn How" from a real window-hosted view controller
// walks UIKit's responder chain to the scene or application responder, opens
// the expected URL, and defers completion until the open callback fires.
TEST_F(ReauthenticationHandlerTest,
       LearnHowWithRealWindowResponderChainInvokesCompletion) {
  UIViewController* presenter = [[UIViewController alloc] init];
  window_.rootViewController = presenter;
  [presenter loadViewIfNeeded];

  OpenURLCapture* capture = [[OpenURLCapture alloc] init];
  UIResponder* target_responder =
      window_scene_ ?: UIApplication.sharedApplication;
  ASSERT_TRUE([target_responder
      respondsToSelector:@selector(openURL:options:completionHandler:)]);
  id mock_responder = OCMPartialMock(target_responder);
  OCMStub([mock_responder openURL:[OCMArg any]
                          options:[OCMArg any]
                completionHandler:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        CaptureOpenURLInvocation(invocation, capture);
      });
  base::ScopedClosureRunner stop_mocking(base::BindOnce(
      [](id responder_mock) { [(OCMockObject*)responder_mock stopMocking]; },
      mock_responder));

  VerifyUserOnViewController(presenter);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        UIViewController* presented = presenter.presentedViewController;
        return presented != nil && !presented.beingPresented;
      }));
  UIAlertController* alert = base::apple::ObjCCastStrict<UIAlertController>(
      presenter.presentedViewController);
  ASSERT_EQ(alert.actions.count, 2u);

  TapAlertAction(alert.actions[0]);

  EXPECT_NSEQ(capture.URL, [NSURL URLWithString:kExpectedAppGroupCommandURL]);
  EXPECT_EQ(recorder_.callCount, 0);
  EXPECT_TRUE([app_group::GetGroupUserDefaults()
      dictionaryForKey:AppGroupCommandPreferenceKey()]);
  ASSERT_TRUE(capture.completion);

  capture.completion(YES);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

// Tests that when the requested presenting view controller is already
// presenting a modal view controller, the passcode reminder alert walks up to
// the topmost presented view controller instead of being silently dropped.
TEST_F(ReauthenticationHandlerTest,
       VerifyUserPresentsSetPasscodeAlertOnTopmostPresentedViewController) {
  UIViewController* root_view_controller = [[UIViewController alloc] init];
  window_.rootViewController = root_view_controller;
  [root_view_controller loadViewIfNeeded];

  UIViewController* modal_view_controller = [[UIViewController alloc] init];
  __block bool modal_presented = false;
  [root_view_controller presentViewController:modal_view_controller
                                     animated:NO
                                   completion:^{
                                     modal_presented = true;
                                   }];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        return modal_presented && modal_view_controller.view.window != nil &&
               !modal_view_controller.beingPresented;
      }));

  VerifyUserOnViewController(root_view_controller);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^bool {
        UIViewController* presented =
            modal_view_controller.presentedViewController;
        return presented != nil && !presented.beingPresented;
      }));
  UIAlertController* alert = base::apple::ObjCCastStrict<UIAlertController>(
      modal_view_controller.presentedViewController);
  ASSERT_EQ(alert.actions.count, 2u);

  TapAlertAction(alert.actions[1]);
  EXPECT_EQ(recorder_.callCount, 1);
  EXPECT_EQ(recorder_.lastResult, ReauthenticationResult::kFailure);
}

}  // namespace
