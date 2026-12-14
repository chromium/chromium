// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/coordinator/auto_deletion/auto_deletion_coordinator.h"

#import <UIKit/UIKit.h>

#import <optional>
#import <string_view>

#import "base/apple/foundation_util.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/run_loop.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/ios/wait_util.h"
#import "base/test/run_until.h"
#import "base/values.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/download/coordinator/auto_deletion/auto_deletion_coordinator_delegate.h"
#import "ios/chrome/browser/download/model/auto_deletion/auto_deletion_service.h"
#import "ios/chrome/browser/download/model/download_directory_util.h"
#import "ios/chrome/browser/download/model/download_manager_tab_helper.h"
#import "ios/chrome/browser/download/ui/auto_deletion/auto_deletion_promo_commands.h"
#import "ios/chrome/browser/download/ui/auto_deletion/auto_deletion_promo_mutator.h"
#import "ios/chrome/browser/download/ui/auto_deletion/auto_deletion_promo_view_controller.h"
#import "ios/chrome/browser/download/ui/auto_deletion/constants.h"
#import "ios/chrome/browser/drive/model/drive_tab_helper.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

// Test fixture for `AutoDeletionCoordinator`.
class AutoDeletionCoordinatorTest : public PlatformTest {
 protected:
  AutoDeletionCoordinatorTest() {
    profile_ = TestProfileIOS::Builder().Build();
    base_view_controller_ = [[UIViewController alloc] init];
    scoped_key_window_.Get().rootViewController = base_view_controller_;
    delegate_mock_ =
        OCMStrictProtocolMock(@protocol(AutoDeletionCoordinatorDelegate));
  }

  ~AutoDeletionCoordinatorTest() override {
    @autoreleasepool {
      [coordinator_ stop];
      coordinator_ = nil;
    }
    // Lets any modal dismissal triggered by `-stop` finish before the key
    // window is torn down.
    EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^{
      return base_view_controller_.presentedViewController == nil;
    }));
    EXPECT_OCMOCK_VERIFY(delegate_mock_);
  }

  // Returns the testing local state `PrefService`.
  PrefService* local_state() {
    return GetApplicationContext()->GetLocalState();
  }

  // Creates a coordinator backed by a regular or incognito `TestBrowser` owned
  // by this fixture so that `browser_` outlives `coordinator_`. The coordinator
  // presents from `base_view_controller` if non-nil, and from
  // `base_view_controller_` otherwise.
  AutoDeletionCoordinator* CreateCoordinator(
      bool incognito = false,
      UIViewController* base_view_controller = nil,
      web::DownloadTask* download_task = nullptr) {
    ProfileIOS* profile =
        incognito ? profile_->GetOffTheRecordProfile() : profile_.get();
    browser_ = std::make_unique<TestBrowser>(profile);
    if (!download_task) {
      download_task_ = std::make_unique<web::FakeDownloadTask>(
          GURL("https://example.test/"), "application/pdf");
      download_task = download_task_.get();
    }
    coordinator_ = [[AutoDeletionCoordinator alloc]
        initWithBaseViewController:base_view_controller ?: base_view_controller_
                           browser:browser_.get()
                      downloadTask:download_task];
    coordinator_.delegate = delegate_mock_;
    return coordinator_;
  }

  // Waits until `base_view_controller_` presents a view controller of class
  // `view_controller_class` and its presentation transition has finished.
  // Returns whether this happened before the timeout.
  bool WaitForPresentedViewControllerOfClass(Class view_controller_class) {
    return WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^{
      UIViewController* presented_view_controller =
          base_view_controller_.presentedViewController;
      return [presented_view_controller isKindOfClass:view_controller_class] &&
             !presented_view_controller.beingPresented;
    });
  }

  // Starts an incognito coordinator, which always satisfies the promo
  // eligibility check, and returns the promo view controller once its sheet is
  // fully presented. Returns nil if the promo wasn't presented in time.
  AutoDeletionPromoViewController* StartCoordinatorPresentingPromo(
      web::DownloadTask* download_task = nullptr) {
    local_state()->SetBoolean(prefs::kDownloadAutoDeletionEnabled, false);
    local_state()->SetBoolean(prefs::kDownloadAutoDeletionIPHShown, false);
    [CreateCoordinator(/*incognito=*/true, /*base_view_controller=*/nil,
                       download_task) start];
    if (!WaitForPresentedViewControllerOfClass(
            [UINavigationController class])) {
      return nil;
    }
    UINavigationController* navigation_controller =
        base::apple::ObjCCastStrict<UINavigationController>(
            base_view_controller_.presentedViewController);
    return base::apple::ObjCCastStrict<AutoDeletionPromoViewController>(
        navigation_controller.topViewController);
  }

  // Invokes the destructive primary action handler on the currently presented
  // `UIAlertController` and dismisses it, because invoking the handler directly
  // bypasses UIKit's automatic dismissal after `AlertCoordinator` clears its
  // internal reference to the alert controller.
  void ConfirmPresentedActionSheet() {
    UIAlertController* alert_controller =
        base::apple::ObjCCastStrict<UIAlertController>(
            base_view_controller_.presentedViewController);
    UIAlertAction* primary_action = nil;
    for (UIAlertAction* action in alert_controller.actions) {
      if (action.style == UIAlertActionStyleDestructive) {
        primary_action = action;
        break;
      }
    }
    ASSERT_NE(nil, primary_action);
    void (^handler)(UIAlertAction*) = [primary_action valueForKey:@"handler"];
    ASSERT_NE(nil, handler);
    handler(primary_action);
    [base_view_controller_ dismissViewControllerAnimated:NO completion:nil];
  }

  // Flushes pending `ThreadPool` tasks and main-sequence replies across two
  // waves to drain chained async file operations.
  void FlushPendingTasks() {
    constexpr int kAsyncTaskWaves = 2;
    for (int wave = 0; wave < kAsyncTaskWaves; ++wave) {
      base::ThreadPoolInstance::Get()->FlushForTesting();
      base::RunLoop run_loop;
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, run_loop.QuitClosure());
      run_loop.Run();
    }
  }

  // Holds temporary storage, a fake WebState with `DownloadManagerTabHelper`,
  // and its active download task for end-to-end file-move tests. Declaration
  // order ensures non-owning pointers are cleared before `web_state` destroys
  // the tab helper and task, and before `temp_dir` is removed.
  struct PromoDownloadContext {
    base::ScopedTempDir temp_dir;
    base::ScopedClosureRunner reset_downloads_dir;
    web::FakeWebState web_state;
    raw_ptr<DownloadManagerTabHelper> tab_helper = nullptr;
    raw_ptr<web::FakeDownloadTask> task = nullptr;
  };

  // Configures `context` with an isolated Downloads directory, an OTR
  // `FakeWebState`, and an active `FakeDownloadTask` started with a source path
  // inside `context.temp_dir` (written on disk iff `create_source_file` is
  // true). Leaves auto-deletion disabled so the download can finish before
  // registration.
  void SetUpPromoDownload(PromoDownloadContext& context,
                          bool create_source_file) {
    ASSERT_TRUE(context.temp_dir.CreateUniqueTempDir());
    test::SetDownloadsDirectoryForTesting(&context.temp_dir.GetPath());
    context.reset_downloads_dir = base::ScopedClosureRunner(base::BindOnce([] {
      base::ThreadPoolInstance::Get()->FlushForTesting();
      test::SetDownloadsDirectoryForTesting(nullptr);
    }));

    const base::FilePath source_path = context.temp_dir.GetPath().Append(
        create_source_file ? "source.txt" : "missing_source.txt");
    if (create_source_file) {
      ASSERT_TRUE(base::WriteFile(source_path, "downloaded_content"));
    }

    context.web_state.SetBrowserState(profile_->GetOffTheRecordProfile());
    DriveTabHelper::CreateForWebState(&context.web_state);
    DownloadManagerTabHelper::CreateForWebState(&context.web_state);
    context.tab_helper =
        DownloadManagerTabHelper::FromWebState(&context.web_state);

    local_state()->SetBoolean(prefs::kDownloadAutoDeletionEnabled, false);
    auto task = std::make_unique<web::FakeDownloadTask>(
        GURL("https://example.test/file.txt"), "text/plain");
    context.task = task.get();
    context.task->SetWebState(&context.web_state);
    context.task->SetIdentifier(@"test_id");
    context.task->SetGeneratedFileName(base::FilePath("test.txt"));
    context.task->Start(source_path);
    context.tab_helper->SetCurrentDownload(std::move(task));
  }

  // Confirms the currently presented enrollment action sheet, expects the
  // delegate stop request, and flushes pending async tasks.
  void ConfirmActionSheetAndExpectStopped() {
    __block BOOL stopped = NO;
    OCMExpect(
        [delegate_mock_ autoDeletionCoordinatorWantsToBeStopped:coordinator_])
        .andDo(^(NSInvocation*) {
          [coordinator_ stop];
          stopped = YES;
        });
    ASSERT_NO_FATAL_FAILURE(ConfirmPresentedActionSheet());
    EXPECT_TRUE(stopped);
    FlushPendingTasks();
  }

  // Asserts that `prefs::kDownloadAutoDeletionScheduledFiles` contains exactly
  // one entry matching `expected_path`.
  void ExpectSingleScheduledPath(const base::FilePath& expected_path) {
    const base::ListValue& scheduled_files =
        local_state()->GetList(prefs::kDownloadAutoDeletionScheduledFiles);
    ASSERT_EQ(1u, scheduled_files.size());
    const std::optional<std::string_view> scheduled_path =
        scheduled_files[0].GetDict().FindStr("path");
    ASSERT_TRUE(scheduled_path.has_value());
    EXPECT_EQ(expected_path.AsUTF8Unsafe(), *scheduled_path);
  }

  // Declaration order matters: `task_environment_` and `profile_` / `browser_`
  // must outlive `coordinator_`, and `download_task_` must be destroyed before
  // `scoped_testing_local_state_` resets `AutoDeletionService`.
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  std::unique_ptr<web::FakeDownloadTask> download_task_;
  ScopedKeyWindow scoped_key_window_;
  UIViewController* base_view_controller_;
  id delegate_mock_;
  AutoDeletionCoordinator* coordinator_;
};

// Tests that starting the coordinator when auto-deletion is enabled claims
// an idle tracking slot and presents the enrollment action sheet.
TEST_F(AutoDeletionCoordinatorTest, PresentsActionSheetWhenEnabled) {
  local_state()->SetBoolean(prefs::kDownloadAutoDeletionEnabled, true);
  AutoDeletionCoordinator* coordinator = CreateCoordinator();
  auto_deletion::AutoDeletionService* service =
      GetApplicationContext()->GetAutoDeletionService();
  ASSERT_FALSE(service->IsTrackingTask(download_task_.get()));

  [coordinator start];

  EXPECT_TRUE(service->IsTrackingTask(download_task_.get()));
  ASSERT_TRUE(WaitForPresentedViewControllerOfClass([UIAlertController class]));
  EXPECT_NSEQ(kAutoDeletionActionSheetAccessibilityIdentifier,
              base_view_controller_.presentedViewController.view
                  .accessibilityIdentifier);
}

// Tests that the coordinator notifies the delegate to stop it when the action
// sheet can't be presented because the base view controller isn't in a window.
TEST_F(AutoDeletionCoordinatorTest, StopsWhenActionSheetCannotBePresented) {
  local_state()->SetBoolean(prefs::kDownloadAutoDeletionEnabled, true);
  UIViewController* detached_view_controller = [[UIViewController alloc] init];
  AutoDeletionCoordinator* coordinator = CreateCoordinator(
      /*incognito=*/false, detached_view_controller);

  OCMExpect(
      [delegate_mock_ autoDeletionCoordinatorWantsToBeStopped:coordinator]);
  [coordinator start];
  EXPECT_EQ(nil, detached_view_controller.presentedViewController);
}

// Tests that stopping the coordinator while the action sheet is presented
// without a button tap releases the tracked task without re-entering dismiss.
TEST_F(AutoDeletionCoordinatorTest,
       StoppingWithoutInteractionReleasesTrackedTask) {
  local_state()->SetBoolean(prefs::kDownloadAutoDeletionEnabled, true);
  AutoDeletionCoordinator* coordinator = CreateCoordinator();
  auto_deletion::AutoDeletionService* service =
      GetApplicationContext()->GetAutoDeletionService();
  service->SetDownloadTask(download_task_.get());

  [coordinator start];
  ASSERT_TRUE(WaitForPresentedViewControllerOfClass([UIAlertController class]));
  ASSERT_TRUE(service->IsTrackingTask(download_task_.get()));

  [coordinator stop];
  EXPECT_FALSE(service->IsTrackingTask(download_task_.get()));
}

// Tests that stopping the coordinator after the action sheet fails to present
// releases the tracked task without requesting dismissal a second time.
TEST_F(AutoDeletionCoordinatorTest,
       FailedActionSheetPresentationReleasesTrackedTask) {
  local_state()->SetBoolean(prefs::kDownloadAutoDeletionEnabled, true);
  UIViewController* detached_view_controller = [[UIViewController alloc] init];
  AutoDeletionCoordinator* coordinator = CreateCoordinator(
      /*incognito=*/false, detached_view_controller);
  auto_deletion::AutoDeletionService* service =
      GetApplicationContext()->GetAutoDeletionService();
  service->SetDownloadTask(download_task_.get());

  OCMExpect(
      [delegate_mock_ autoDeletionCoordinatorWantsToBeStopped:coordinator])
      .andDo(^(NSInvocation*) {
        [coordinator stop];
      });
  [coordinator start];
  EXPECT_EQ(nil, detached_view_controller.presentedViewController);
  EXPECT_FALSE(service->IsTrackingTask(download_task_.get()));
}

// Tests that starting the coordinator when another download task is already
// tracked suppresses the action sheet, preserves the first task, and notifies
// the delegate to stop immediately.
TEST_F(AutoDeletionCoordinatorTest, StopsImmediatelyWhenAnotherTaskIsTracked) {
  local_state()->SetBoolean(prefs::kDownloadAutoDeletionEnabled, true);
  auto first_task = std::make_unique<web::FakeDownloadTask>(
      GURL("https://example.test/first"), "application/pdf");
  auto_deletion::AutoDeletionService* service =
      GetApplicationContext()->GetAutoDeletionService();
  service->SetDownloadTask(first_task.get());

  AutoDeletionCoordinator* coordinator = CreateCoordinator();

  OCMExpect(
      [delegate_mock_ autoDeletionCoordinatorWantsToBeStopped:coordinator])
      .andDo(^(NSInvocation*) {
        [coordinator stop];
      });
  [coordinator start];
  EXPECT_EQ(nil, base_view_controller_.presentedViewController);
  EXPECT_TRUE(service->IsTrackingTask(first_task.get()));
  EXPECT_FALSE(service->IsTrackingTask(download_task_.get()));
}

// Tests that starting the coordinator when auto-deletion is disabled and the
// promo has already been shown notifies the delegate to stop immediately.
TEST_F(AutoDeletionCoordinatorTest, StopsImmediatelyWhenDisabledAndPromoShown) {
  local_state()->SetBoolean(prefs::kDownloadAutoDeletionEnabled, false);
  local_state()->SetBoolean(prefs::kDownloadAutoDeletionIPHShown, true);
  AutoDeletionCoordinator* coordinator = CreateCoordinator();

  OCMExpect(
      [delegate_mock_ autoDeletionCoordinatorWantsToBeStopped:coordinator]);
  [coordinator start];
  EXPECT_EQ(nil, base_view_controller_.presentedViewController);
}

// Tests that enabling auto-deletion from the promo registers the download task,
// dismisses the promo, and presents the enrollment action sheet.
TEST_F(AutoDeletionCoordinatorTest, EnablingFromPromoTransitionsToActionSheet) {
  AutoDeletionPromoViewController* promo_view_controller =
      StartCoordinatorPresentingPromo();
  ASSERT_NE(nil, promo_view_controller);
  EXPECT_TRUE(local_state()->GetBoolean(prefs::kDownloadAutoDeletionIPHShown));

  auto_deletion::AutoDeletionService* service =
      GetApplicationContext()->GetAutoDeletionService();
  EXPECT_FALSE(service->IsTrackingTask(download_task_.get()));

  [promo_view_controller.mutator enableAutoDeletion];
  EXPECT_TRUE(local_state()->GetBoolean(prefs::kDownloadAutoDeletionEnabled));

  EXPECT_TRUE(WaitForPresentedViewControllerOfClass([UIAlertController class]));
  EXPECT_TRUE(service->IsTrackingTask(download_task_.get()));
}

// Tests that dismissing the promo notifies the delegate to stop the
// coordinator.
TEST_F(AutoDeletionCoordinatorTest, DismissingPromoStopsCoordinator) {
  AutoDeletionPromoViewController* promo_view_controller =
      StartCoordinatorPresentingPromo();
  ASSERT_NE(nil, promo_view_controller);

  OCMExpect(
      [delegate_mock_ autoDeletionCoordinatorWantsToBeStopped:coordinator_]);
  [promo_view_controller.autoDeletionPromoHandler dismissAutoDeletion];
}

// Tests that enabling auto-deletion from the promo does not present the action
// sheet and stops the coordinator if another download task is already tracked.
TEST_F(AutoDeletionCoordinatorTest,
       EnablingFromPromoStopsWhenAnotherTaskIsTracked) {
  AutoDeletionPromoViewController* promo_view_controller =
      StartCoordinatorPresentingPromo();
  ASSERT_NE(nil, promo_view_controller);

  auto first_task = std::make_unique<web::FakeDownloadTask>(
      GURL("https://example.test/first"), "application/pdf");
  auto_deletion::AutoDeletionService* service =
      GetApplicationContext()->GetAutoDeletionService();
  service->SetDownloadTask(first_task.get());

  __block BOOL stopped = NO;
  OCMExpect(
      [delegate_mock_ autoDeletionCoordinatorWantsToBeStopped:coordinator_])
      .andDo(^(NSInvocation*) {
        [coordinator_ stop];
        stopped = YES;
      });
  [promo_view_controller.mutator enableAutoDeletion];

  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^{
    return stopped;
  }));
  EXPECT_EQ(nil, base_view_controller_.presentedViewController);
  EXPECT_TRUE(service->IsTrackingTask(first_task.get()));
  EXPECT_FALSE(service->IsTrackingTask(download_task_.get()));
}

// Tests that enabling auto-deletion from the promo stops the coordinator
// without crashing or presenting the action sheet if the download task is
// destroyed before promo dismissal completes.
TEST_F(AutoDeletionCoordinatorTest,
       EnablingFromPromoStopsWhenDownloadTaskIsDestroyed) {
  AutoDeletionPromoViewController* promo_view_controller =
      StartCoordinatorPresentingPromo();
  ASSERT_NE(nil, promo_view_controller);

  download_task_.reset();

  __block BOOL stopped = NO;
  OCMExpect(
      [delegate_mock_ autoDeletionCoordinatorWantsToBeStopped:coordinator_])
      .andDo(^(NSInvocation*) {
        [coordinator_ stop];
        stopped = YES;
      });
  [promo_view_controller.mutator enableAutoDeletion];

  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^{
    return stopped;
  }));
  EXPECT_EQ(nil, base_view_controller_.presentedViewController);
}

// Tests that swiping down the promo sheet notifies the delegate to stop the
// coordinator.
TEST_F(AutoDeletionCoordinatorTest, SwipingDownPromoStopsCoordinator) {
  AutoDeletionPromoViewController* promo_view_controller =
      StartCoordinatorPresentingPromo();
  ASSERT_NE(nil, promo_view_controller);
  UIPresentationController* presentation_controller =
      promo_view_controller.navigationController.presentationController;
  ASSERT_NE(nil, presentation_controller.delegate);

  OCMExpect(
      [delegate_mock_ autoDeletionCoordinatorWantsToBeStopped:coordinator_]);
  [presentation_controller.delegate
      presentationControllerDidDismiss:presentation_controller];
}

// Tests that enabling auto-deletion from the promo after the download has
// already finished moving forwards the confirmed final path to
// `AutoDeletionService`, so confirming the action sheet schedules the file and
// clears the active slot.
TEST_F(AutoDeletionCoordinatorTest,
       EnablingFromPromoForwardsConfirmedMovedPath) {
  PromoDownloadContext context;
  ASSERT_NO_FATAL_FAILURE(
      SetUpPromoDownload(context, /*create_source_file=*/true));

  AutoDeletionPromoViewController* promo_view_controller =
      StartCoordinatorPresentingPromo(context.task);
  ASSERT_NE(nil, promo_view_controller);

  // Complete the download and let the file move finish while the promo is
  // visible and auto-deletion is still disabled.
  context.task->SetDone(true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !context.tab_helper->GetDownloadTaskFinalFilePath().empty();
  }));
  const base::FilePath moved_path =
      context.tab_helper->GetDownloadTaskFinalFilePath();
  ASSERT_TRUE(base::PathExists(moved_path));

  auto_deletion::AutoDeletionService* service =
      GetApplicationContext()->GetAutoDeletionService();
  EXPECT_FALSE(service->IsTrackingTask(context.task));

  [promo_view_controller.mutator enableAutoDeletion];
  ASSERT_TRUE(WaitForPresentedViewControllerOfClass([UIAlertController class]));
  EXPECT_TRUE(service->IsTrackingTask(context.task));

  // Forwarding the path must not schedule the file before enrollment is
  // confirmed in the action sheet.
  FlushPendingTasks();
  EXPECT_TRUE(local_state()
                  ->GetList(prefs::kDownloadAutoDeletionScheduledFiles)
                  .empty());

  ASSERT_NO_FATAL_FAILURE(ConfirmActionSheetAndExpectStopped());
  ASSERT_NO_FATAL_FAILURE(ExpectSingleScheduledPath(moved_path));
  EXPECT_FALSE(service->IsTrackingTask(context.task));
}

// Tests that enabling auto-deletion from the promo before the file move has
// completed leaves the final path empty, and confirming the action sheet waits
// until `SetDownloadPath()` delivers the confirmed path.
TEST_F(AutoDeletionCoordinatorTest,
       EnablingFromPromoWaitsWhenMoveHasNotCompleted) {
  PromoDownloadContext context;
  ASSERT_NO_FATAL_FAILURE(
      SetUpPromoDownload(context, /*create_source_file=*/false));

  AutoDeletionPromoViewController* promo_view_controller =
      StartCoordinatorPresentingPromo(context.task);
  ASSERT_NE(nil, promo_view_controller);

  context.task->SetDone(true);
  FlushPendingTasks();
  ASSERT_TRUE(context.tab_helper->GetDownloadTaskFinalFilePath().empty());

  [promo_view_controller.mutator enableAutoDeletion];
  ASSERT_TRUE(WaitForPresentedViewControllerOfClass([UIAlertController class]));

  auto_deletion::AutoDeletionService* service =
      GetApplicationContext()->GetAutoDeletionService();
  EXPECT_TRUE(service->IsTrackingTask(context.task));

  ASSERT_NO_FATAL_FAILURE(ConfirmActionSheetAndExpectStopped());
  EXPECT_TRUE(service->IsTrackingTask(context.task));
  EXPECT_TRUE(local_state()
                  ->GetList(prefs::kDownloadAutoDeletionScheduledFiles)
                  .empty());

  const base::FilePath confirmed_path =
      context.temp_dir.GetPath().Append("confirmed.txt");
  ASSERT_TRUE(base::WriteFile(confirmed_path, "confirmed_content"));
  service->SetDownloadPath(context.task, confirmed_path);
  FlushPendingTasks();

  ASSERT_NO_FATAL_FAILURE(ExpectSingleScheduledPath(confirmed_path));
  EXPECT_FALSE(service->IsTrackingTask(context.task));
}

// Tests that starting the coordinator when auto-deletion is already enabled for
// a download that has already completed and moved also forwards the confirmed
// final path via the shared registration path.
TEST_F(AutoDeletionCoordinatorTest, StartForwardsConfirmedMovedPath) {
  PromoDownloadContext context;
  ASSERT_NO_FATAL_FAILURE(
      SetUpPromoDownload(context, /*create_source_file=*/true));

  context.task->SetDone(true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !context.tab_helper->GetDownloadTaskFinalFilePath().empty();
  }));
  const base::FilePath moved_path =
      context.tab_helper->GetDownloadTaskFinalFilePath();
  ASSERT_TRUE(base::PathExists(moved_path));

  local_state()->SetBoolean(prefs::kDownloadAutoDeletionEnabled, true);
  AutoDeletionCoordinator* coordinator = CreateCoordinator(
      /*incognito=*/true, /*base_view_controller=*/nil, context.task);
  [coordinator start];

  auto_deletion::AutoDeletionService* service =
      GetApplicationContext()->GetAutoDeletionService();
  EXPECT_TRUE(service->IsTrackingTask(context.task));
  ASSERT_TRUE(WaitForPresentedViewControllerOfClass([UIAlertController class]));

  ASSERT_NO_FATAL_FAILURE(ConfirmActionSheetAndExpectStopped());
  ASSERT_NO_FATAL_FAILURE(ExpectSingleScheduledPath(moved_path));
  EXPECT_FALSE(service->IsTrackingTask(context.task));
}
