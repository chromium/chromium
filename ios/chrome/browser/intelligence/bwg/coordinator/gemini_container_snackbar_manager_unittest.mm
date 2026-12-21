// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_snackbar_manager.h"

#import <memory>
#import <utility>

#import "base/functional/bind.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Dismisses the most recently shown snackbar if one is active, clearing and
// invoking its completion handler. Used by the mock `showSnackbarMessage:` stub
// to mirror `SnackbarCoordinator`'s synchronous replacement dismissal.
void DismissActiveSnackbarIfPresent(
    NSMutableArray<SnackbarMessage*>* shown_messages,
    bool dismissed_by_user) {
  SnackbarMessage* active_message = shown_messages.lastObject;
  if (!active_message.completionHandler) {
    return;
  }
  void (^completion)(BOOL) = active_message.completionHandler;
  active_message.completionHandler = nil;
  completion(dismissed_by_user ? YES : NO);
}

// Enables all feature flags required for migration startup snackbars.
void EnableRequiredFeatures(base::test::ScopedFeatureList& feature_list) {
  feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});
}

class GeminiContainerSnackbarManagerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    scene_state_ = [[SceneState alloc] init];
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
    auth_service_ = AuthenticationServiceFactory::GetForProfile(profile_.get());
    mock_snackbar_handler_ = OCMProtocolMock(@protocol(SnackbarCommands));
    shown_messages_ = [NSMutableArray array];
    NSMutableArray<SnackbarMessage*>* shown_messages = shown_messages_;
    OCMStub([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]])
        .andDo(^(NSInvocation* invocation) {
          CFTypeRef raw_message = nullptr;
          [invocation getArgument:&raw_message atIndex:2];
          SnackbarMessage* message = (__bridge SnackbarMessage*)raw_message;
          // Mirror `SnackbarCoordinator`: presenting a new snackbar
          // synchronously dismisses any active snackbar before showing the new
          // one.
          DismissActiveSnackbarIfPresent(shown_messages,
                                         /*dismissed_by_user=*/false);
          if (message) {
            [shown_messages addObject:message];
          }
        });
    manager_ =
        [[GeminiContainerSnackbarManager alloc] initWithBrowser:browser_.get()
                                          authenticationService:auth_service_];
    manager_.snackbarHandler = mock_snackbar_handler_;
    [manager_ setContainerExpanded:YES];
  }

  void TearDown() override {
    [manager_ disconnect];
    manager_ = nil;
    browser_.reset();
    scene_state_ = nil;
    PlatformTest::TearDown();
  }

  // Drains tasks already posted to the current sequence without using
  // `RunUntilIdle()`.
  void FlushPostedTasks() {
    base::test::TestFuture<void> future;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  // Asserts that the most recently shown snackbar has an active completion
  // handler and invokes it as a user dismissal.
  void DismissActiveSnackbar() {
    SnackbarMessage* active_message = shown_messages_.lastObject;
    ASSERT_NE(nil, active_message);
    ASSERT_NE(nil, active_message.completionHandler);
    DismissActiveSnackbarIfPresent(shown_messages_,
                                   /*dismissed_by_user=*/true);
  }

  void SignInFakeIdentity() {
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager())
        ->AddIdentity(identity);

    signin::AccountAvailabilityOptionsBuilder builder;
    builder.WithGaiaId(identity.gaiaId)
        .AsPrimary(signin::ConsentLevel::kSignin);
    signin::MakeAccountAvailable(
        IdentityManagerFactory::GetForProfile(profile_.get()),
        builder.Build(base::SysNSStringToUTF8(identity.userEmail)));

    auth_service_->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
  }

  GeminiStartupState* CreateStartupState(bool mismatched_account,
                                         gemini::EntryPoint entry_point) {
    GeminiStartupState* startup_state =
        [[GeminiStartupState alloc] initWithEntryPoint:entry_point];
    startup_state.isMismatchedAccount = mismatched_account ? YES : NO;
    return startup_state;
  }

  GeminiStartupState* CreateAppSwitcherStartupState(bool mismatched_account) {
    return CreateStartupState(mismatched_account,
                              gemini::EntryPoint::AppSwitcherAISummarization);
  }

  NSString* PageLoadingSnackbarTitle() {
    return l10n_util::GetNSString(IDS_IOS_GEMINI_PAGE_LOADING_SNACKBAR);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  // `scene_state_` must outlive `browser_` (destroyed in reverse order).
  SceneState* scene_state_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<AuthenticationService> auth_service_ = nullptr;
  id<SnackbarCommands> mock_snackbar_handler_;
  NSMutableArray<SnackbarMessage*>* shown_messages_;
  GeminiContainerSnackbarManager* manager_;
};

// Tests that the mismatched-account identity snackbar is shown when the
// required features are enabled and the user is signed in.
TEST_F(GeminiContainerSnackbarManagerTest,
       TestShowsAccountSnackbarWhenMismatched) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableRequiredFeatures(scoped_feature_list);
  SignInFakeIdentity();

  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/true)];

  ASSERT_EQ(1u, shown_messages_.count);
  EXPECT_NSEQ([FakeSystemIdentity fakeIdentity1].userEmail,
              shown_messages_[0].subtitle);
}

// Tests that no snackbar is shown when bottom sheet migration is disabled.
TEST_F(GeminiContainerSnackbarManagerTest,
       TestDoesNotShowSnackbarsWhenMigrationDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kAssistantContainer},
                                       {kIOSGeminiBottomSheetMigration});
  SignInFakeIdentity();
  [manager_ setPageContextPending:YES];

  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/true)];
  EXPECT_EQ(0u, shown_messages_.count);
}

// Tests that no snackbar is shown when runtime preconditions are not met or
// after `disconnect`.
TEST_F(GeminiContainerSnackbarManagerTest,
       TestDoesNotShowSnackbarsWhenPreconditionsFail) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableRequiredFeatures(scoped_feature_list);
  [manager_ setPageContextPending:YES];

  // Not signed in with a non-AppSwitcher entry point.
  [manager_ showSnackbarsForStartupState:CreateStartupState(
                                             /*mismatched_account=*/true,
                                             gemini::EntryPoint::AIHub)];
  EXPECT_EQ(0u, shown_messages_.count);

  SignInFakeIdentity();

  // Non-AppSwitcher entry point, nil startup state, or disconnected manager.
  [manager_ showSnackbarsForStartupState:CreateStartupState(
                                             /*mismatched_account=*/false,
                                             gemini::EntryPoint::AIHub)];
  [manager_ showSnackbarsForStartupState:nil];
  [manager_ disconnect];
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/true)];
  EXPECT_EQ(0u, shown_messages_.count);
}

// Tests that when `isMismatchedAccount` is YES but no primary identity is
// signed in, the manager falls through to showing the page-loading snackbar.
TEST_F(GeminiContainerSnackbarManagerTest,
       TestFallsBackToPageLoadingSnackbarWhenSignedOut) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableRequiredFeatures(scoped_feature_list);

  [manager_ setPageContextPending:YES];
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/true)];

  ASSERT_EQ(1u, shown_messages_.count);
  EXPECT_NSEQ(PageLoadingSnackbarTitle(), shown_messages_[0].title);
}

// Tests that the page-loading snackbar is shown at most once per invocation
// while page context extraction is pending and the container is expanded.
TEST_F(GeminiContainerSnackbarManagerTest,
       TestShowsPageLoadingSnackbarOnceWhenPageContextPending) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableRequiredFeatures(scoped_feature_list);

  [manager_ setPageContextPending:YES];
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/false)];

  ASSERT_EQ(1u, shown_messages_.count);
  EXPECT_NSEQ(PageLoadingSnackbarTitle(), shown_messages_[0].title);

  // Subsequent pending updates or container expansions do not show it again.
  [manager_ setPageContextPending:YES];
  [manager_ setContainerExpanded:YES];
  EXPECT_EQ(1u, shown_messages_.count);
}

// Tests that opening while page context extraction is not pending does not
// enqueue the page-loading snackbar for later pending updates (even while an
// account snackbar is showing).
TEST_F(GeminiContainerSnackbarManagerTest,
       TestDoesNotShowPageLoadingSnackbarWhenPageContextNotPending) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableRequiredFeatures(scoped_feature_list);
  SignInFakeIdentity();

  [manager_ setPageContextPending:NO];
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/false)];
  EXPECT_EQ(0u, shown_messages_.count);

  [manager_ setPageContextPending:YES];
  [manager_ setContainerExpanded:YES];
  EXPECT_EQ(0u, shown_messages_.count);

  // Opening while not pending with an account snackbar also does not enqueue
  // the page-loading snackbar if the user later navigates to a loading page.
  [manager_ setPageContextPending:NO];
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/true)];
  ASSERT_EQ(1u, shown_messages_.count);

  [manager_ setPageContextPending:YES];
  DismissActiveSnackbar();
  FlushPostedTasks();
  EXPECT_EQ(1u, shown_messages_.count);
}

// Tests that the mismatched-account snackbar suppresses the page-loading
// snackbar while showing and while the container is minimized, then shows it
// upon re-expanding if page context extraction is still pending.
TEST_F(GeminiContainerSnackbarManagerTest,
       TestDefersPageLoadingSnackbarAfterAccountSnackbarAndMinimized) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableRequiredFeatures(scoped_feature_list);
  SignInFakeIdentity();

  [manager_ setPageContextPending:YES];
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/true)];

  ASSERT_EQ(1u, shown_messages_.count);
  EXPECT_NSNE(PageLoadingSnackbarTitle(), shown_messages_[0].title);

  // Minimize before the account snackbar dismisses; page-loading snackbar
  // should wait until re-expanded.
  [manager_ setContainerExpanded:NO];
  DismissActiveSnackbar();
  FlushPostedTasks();
  EXPECT_EQ(1u, shown_messages_.count);

  // Re-expanding while page context extraction is still pending shows the
  // page-loading snackbar.
  [manager_ setContainerExpanded:YES];
  ASSERT_EQ(2u, shown_messages_.count);
  EXPECT_NSEQ(PageLoadingSnackbarTitle(), shown_messages_[1].title);
}

// Tests that if page context extraction finishes before the account snackbar
// dismisses, the deferred page-loading snackbar is canceled even if a later
// navigation becomes pending.
TEST_F(GeminiContainerSnackbarManagerTest,
       TestSkipsDeferredPageLoadingSnackbarIfPageContextFinishes) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableRequiredFeatures(scoped_feature_list);
  SignInFakeIdentity();

  [manager_ setPageContextPending:YES];
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/true)];
  ASSERT_EQ(1u, shown_messages_.count);

  [manager_ setPageContextPending:NO];
  [manager_ setPageContextPending:YES];
  DismissActiveSnackbar();
  FlushPostedTasks();
  EXPECT_EQ(1u, shown_messages_.count);
}

// Tests that replacing an active account snackbar ignores the dismissed
// snackbar's synchronous completion callback so the page-loading snackbar waits
// for the replacement account snackbar to dismiss.
TEST_F(GeminiContainerSnackbarManagerTest,
       TestReplacingActiveAccountSnackbarIgnoresStaleCompletion) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableRequiredFeatures(scoped_feature_list);
  SignInFakeIdentity();

  [manager_ setPageContextPending:YES];
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/true)];
  ASSERT_EQ(1u, shown_messages_.count);

  // Presenting a second account snackbar synchronously fires the first
  // snackbar's completion handler, which must not trigger the page-loading
  // snackbar. Live expanded and page-context signals remain intact across
  // invocations.
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/true)];
  FlushPostedTasks();
  ASSERT_EQ(2u, shown_messages_.count);
  EXPECT_NSNE(PageLoadingSnackbarTitle(), shown_messages_[1].title);

  // Dismissing the replacement account snackbar presents the page-loading
  // snackbar once.
  DismissActiveSnackbar();
  FlushPostedTasks();
  ASSERT_EQ(3u, shown_messages_.count);
  EXPECT_NSEQ(PageLoadingSnackbarTitle(), shown_messages_[2].title);
}

// Tests that a subsequent non-AppSwitcher invocation clears any deferred
// page-loading snackbar from an earlier minimized invocation before expanding.
TEST_F(GeminiContainerSnackbarManagerTest,
       TestSubsequentInvocationClearsDeferredPageLoadingSnackbar) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableRequiredFeatures(scoped_feature_list);

  [manager_ setContainerExpanded:NO];
  [manager_ setPageContextPending:YES];
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/false)];
  EXPECT_EQ(0u, shown_messages_.count);

  // Re-invoking from a non-AppSwitcher entry point clears the stale queue so
  // expanding afterwards does not flush the old page-loading snackbar.
  [manager_ showSnackbarsForStartupState:CreateStartupState(
                                             /*mismatched_account=*/false,
                                             gemini::EntryPoint::AIHub)];
  [manager_ setContainerExpanded:YES];
  EXPECT_EQ(0u, shown_messages_.count);
}

// Tests that `reset` clears pending snackbars, live signals, and invalidates
// in-flight snackbar completion callbacks.
TEST_F(GeminiContainerSnackbarManagerTest,
       TestResetInvalidatesPendingSnackbars) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableRequiredFeatures(scoped_feature_list);
  SignInFakeIdentity();

  [manager_ setPageContextPending:YES];
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/true)];
  ASSERT_EQ(1u, shown_messages_.count);

  [manager_ reset];
  DismissActiveSnackbar();
  FlushPostedTasks();
  EXPECT_EQ(1u, shown_messages_.count);
}

// Tests that disconnecting and releasing the manager while a follow-up snackbar
// task is in flight does not present the queued snackbar.
TEST_F(GeminiContainerSnackbarManagerTest,
       TestDisconnectCancelsInFlightFollowUpTask) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableRequiredFeatures(scoped_feature_list);
  SignInFakeIdentity();

  [manager_ setPageContextPending:YES];
  [manager_ showSnackbarsForStartupState:CreateAppSwitcherStartupState(
                                             /*mismatched_account=*/true)];
  ASSERT_EQ(1u, shown_messages_.count);

  // Dismissing the account snackbar posts the follow-up task; disconnecting
  // before the task executes must prevent the page-loading snackbar from
  // presenting.
  DismissActiveSnackbar();
  [manager_ disconnect];
  manager_ = nil;
  FlushPostedTasks();
  EXPECT_EQ(1u, shown_messages_.count);
}

}  // namespace
