// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/apps/app_service/app_install/app_install_service_ash.h"

#include <memory>
#include <optional>

#include "ash/constants/ash_switches.h"
#include "ash/constants/webui_url_constants.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "chrome/browser/apps/app_service/app_install/app_install.pb.h"
#include "chrome/browser/apps/app_service/app_install/test_app_install_server.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/webui/ash/app_install/app_install_dialog_test_helpers.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/services/app_service/public/cpp/package_id.h"
#include "components/user_manager/user_names.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/http/http_status_code.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tracker.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget.h"
#include "ui/wm/core/transient_window_manager.h"
#include "ui/wm/core/window_util.h"

namespace apps {

class AppInstallServiceAshBrowserTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    ASSERT_TRUE(app_install_server_.SetUp());
  }

  TestAppInstallServer* app_install_server() { return &app_install_server_; }

 private:
  TestAppInstallServer app_install_server_;
};

IN_PROC_BROWSER_TEST_F(AppInstallServiceAshBrowserTest,
                       InstallArcAppOpensPlayStore) {
  GURL play_install_url(
      "https://play.google.com/store/apps/details?id=com.android.chrome");
  app_install_server()->SetUpInstallUrlResponse(
      PackageId(PackageType::kArc, "com.android.chrome"), play_install_url);

  base::HistogramTester histogram_tester;

  content::TestNavigationObserver navigation_observer(play_install_url);
  navigation_observer.StartWatchingNewWebContents();

  AppServiceProxyFactory::GetForProfile(browser()->GetProfile())
      ->AppInstallService()
      .InstallApp(AppInstallSurface::kAppInstallUriUnknown,
                  PackageId(PackageType::kArc, "com.android.chrome"),
                  /*anchor_window=*/std::nullopt, base::DoNothing());

  navigation_observer.Wait();

  AppInstallResult expected_result = AppInstallResult::kUnknown;
  histogram_tester.ExpectUniqueSample("Apps.AppInstallService.AppInstallResult",
                                      expected_result, 1);
  histogram_tester.ExpectUniqueSample(
      "Apps.AppInstallService.AppInstallResult.AppInstallUriUnknown",
      expected_result, 1);
}

IN_PROC_BROWSER_TEST_F(AppInstallServiceAshBrowserTest, InstallGfnAppOpensGfn) {
  GURL gfn_install_url("https://play.geforcenow.com/games?game-id=test");
  app_install_server()->SetUpInstallUrlResponse(
      PackageId(PackageType::kGeForceNow, "test"), gfn_install_url);

  base::HistogramTester histogram_tester;

  content::TestNavigationObserver navigation_observer(gfn_install_url);
  navigation_observer.StartWatchingNewWebContents();

  AppServiceProxyFactory::GetForProfile(browser()->GetProfile())
      ->AppInstallService()
      .InstallApp(AppInstallSurface::kAppInstallUriUnknown,
                  PackageId(PackageType::kGeForceNow, "test"),
                  /*anchor_window=*/std::nullopt, base::DoNothing());

  navigation_observer.Wait();

  AppInstallResult expected_result = AppInstallResult::kUnknown;
  histogram_tester.ExpectUniqueSample("Apps.AppInstallService.AppInstallResult",
                                      expected_result, 1);
  histogram_tester.ExpectUniqueSample(
      "Apps.AppInstallService.AppInstallResult.AppInstallUriUnknown",
      expected_result, 1);
}

IN_PROC_BROWSER_TEST_F(AppInstallServiceAshBrowserTest,
                       InstallAndroidWithNoInstallUrlShowsError) {
  std::string test_package_id = "android:com.android.chrome";
  base::HistogramTester histograms;

  // Set up an invalid payload -- an Android app response with no Install URL.
  proto::AppInstallResponse response;
  proto::AppInstallResponse_AppInstance& instance =
      *response.mutable_app_instance();
  instance.set_package_id(test_package_id);
  instance.set_name("Test app");

  app_install_server()->SetUpResponse(test_package_id, response);

  base::test::TestFuture<void> completion_future;

  content::TestNavigationObserver navigation_observer_dialog(
      (GURL(ash::kChromeUIAppInstallDialogURL)));
  navigation_observer_dialog.StartWatchingNewWebContents();

  AppServiceProxyFactory::GetForProfile(browser()->GetProfile())
      ->AppInstallService()
      .InstallApp(AppInstallSurface::kAppInstallUriUnknown,
                  PackageId::FromString(test_package_id).value(),
                  /*anchor_window=*/std::nullopt,
                  completion_future.GetCallback());

  navigation_observer_dialog.Wait();
  content::WebContents* contents = ash::app_install::GetWebContentsFromDialog();
  ASSERT_TRUE(contents);
  EXPECT_EQ(ash::app_install::GetDialogTitle(contents), "App not available");

  ASSERT_TRUE(completion_future.Wait());
  histograms.ExpectUniqueSample(
      "Apps.AppInstallService.AppInstallResult.AppInstallUriUnknown",
      AppInstallResult::kAppDataCorrupted, 1);
}

IN_PROC_BROWSER_TEST_F(AppInstallServiceAshBrowserTest,
                       InstallWebsiteShowsInstallDialog) {
  auto [app_id, package_id] = app_install_server()->SetUpWebsiteResponse();

  content::TestNavigationObserver navigation_observer(
      (GURL(ash::kChromeUIAppInstallDialogURL)));
  navigation_observer.StartWatchingNewWebContents();

  AppServiceProxyFactory::GetForProfile(browser()->GetProfile())
      ->AppInstallService()
      .InstallApp(AppInstallSurface::kAppInstallUriMall, package_id,
                  /*anchor_window=*/std::nullopt, base::DoNothing());

  navigation_observer.Wait();

  EXPECT_THAT(ash::app_install::GetDialogTitle(
                  ash::app_install::GetWebContentsFromDialog()),
              testing::StartsWith("Install app"));
}

IN_PROC_BROWSER_TEST_F(AppInstallServiceAshBrowserTest,
                       InstallWebsiteFindsInstalledWebApp) {
  auto [app_id, package_id] = app_install_server()->SetUpWebsiteResponse();

  web_app::test::InstallDummyWebApp(browser()->GetProfile(), "Test app",
                                    GURL(package_id.identifier()));

  content::TestNavigationObserver navigation_observer(
      (GURL(ash::kChromeUIAppInstallDialogURL)));
  navigation_observer.StartWatchingNewWebContents();

  AppServiceProxyFactory::GetForProfile(browser()->GetProfile())
      ->AppInstallService()
      .InstallApp(AppInstallSurface::kAppInstallUriMall, package_id,
                  /*anchor_window=*/std::nullopt, base::DoNothing());

  navigation_observer.Wait();

  content::WebContents* web_contents =
      ash::app_install::GetWebContentsFromDialog();

  // The dialog should recognize that the app is already installed, even though
  // the installed app is an "app", and we are requesting to install a
  // "shortcut".
  EXPECT_EQ(ash::app_install::GetDialogTitle(web_contents),
            "App is already installed");
}

IN_PROC_BROWSER_TEST_F(
    AppInstallServiceAshBrowserTest,
    ConnectionErrorRetryAfterAnchorWindowDestroyedBeforeDialog) {
  auto [app_id, package_id] = app_install_server()->SetUpWebAppResponse();
  app_install_server()->SetUpResponseCode(package_id,
                                          net::HTTP_INTERNAL_SERVER_ERROR);

  auto anchor_widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.context = browser()->GetWindow()->GetNativeWindow();
  params.bounds = gfx::Rect(100, 100, 400, 300);
  anchor_widget->Init(std::move(params));
  anchor_widget->Show();

  base::test::TestFuture<void> completion_future;
  content::TestNavigationObserver error_dialog_observer(
      (GURL(ash::kChromeUIAppInstallDialogURL)));
  error_dialog_observer.StartWatchingNewWebContents();

  aura::WindowTracker anchor_window_tracker({anchor_widget->GetNativeWindow()});

  AppServiceProxyFactory::GetForProfile(browser()->GetProfile())
      ->AppInstallService()
      .InstallApp(AppInstallSurface::kAppInstallUriUnknown, package_id,
                  anchor_widget->GetNativeWindow(),
                  completion_future.GetCallback());

  // Synchronously destroy the anchor window while the Almanac request is still
  // in flight.
  anchor_widget->CloseNow();
  anchor_widget.reset();
  ASSERT_TRUE(anchor_window_tracker.windows().empty());

  error_dialog_observer.Wait();
  ASSERT_TRUE(completion_future.Wait());
  content::WebContents* error_contents =
      ash::app_install::GetWebContentsFromDialog();
  ASSERT_TRUE(error_contents);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return ash::app_install::GetDialogActionButton(error_contents) ==
           "Try again";
  }));
  EXPECT_EQ(ash::app_install::GetDialogTitle(error_contents),
            "Can't install app");

  // Re-arm a valid Almanac response and click "Try again". This must not
  // dereference the destroyed anchor window.
  app_install_server()->SetUpWebAppResponse();
  content::WebContentsDestroyedWatcher error_dialog_destroyed(error_contents);
  content::TestNavigationObserver retry_dialog_observer(
      (GURL(ash::kChromeUIAppInstallDialogURL)));
  retry_dialog_observer.StartWatchingNewWebContents();

  EXPECT_TRUE(ash::app_install::ClickDialogActionButton(error_contents));

  error_dialog_destroyed.Wait();
  retry_dialog_observer.Wait();
  content::WebContents* retry_contents =
      ash::app_install::GetWebContentsFromDialog();
  ASSERT_TRUE(retry_contents);
  EXPECT_THAT(ash::app_install::GetDialogTitle(retry_contents),
              testing::StartsWith("Install app"));
  EXPECT_EQ(wm::GetTransientParent(retry_contents->GetTopLevelNativeWindow()),
            nullptr);
}

IN_PROC_BROWSER_TEST_F(
    AppInstallServiceAshBrowserTest,
    ConnectionErrorRetryAfterAnchorWindowDestroyedWhileDialogOpen) {
  auto [app_id, package_id] = app_install_server()->SetUpWebAppResponse();
  app_install_server()->SetUpResponseCode(package_id,
                                          net::HTTP_INTERNAL_SERVER_ERROR);

  auto anchor_widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.context = browser()->GetWindow()->GetNativeWindow();
  params.bounds = gfx::Rect(100, 100, 400, 300);
  anchor_widget->Init(std::move(params));
  anchor_widget->Show();

  base::test::TestFuture<void> completion_future;
  content::TestNavigationObserver error_dialog_observer(
      (GURL(ash::kChromeUIAppInstallDialogURL)));
  error_dialog_observer.StartWatchingNewWebContents();

  AppServiceProxyFactory::GetForProfile(browser()->GetProfile())
      ->AppInstallService()
      .InstallApp(AppInstallSurface::kAppInstallUriUnknown, package_id,
                  anchor_widget->GetNativeWindow(),
                  completion_future.GetCallback());

  error_dialog_observer.Wait();
  ASSERT_TRUE(completion_future.Wait());
  content::WebContents* error_contents =
      ash::app_install::GetWebContentsFromDialog();
  ASSERT_TRUE(error_contents);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return ash::app_install::GetDialogActionButton(error_contents) ==
           "Try again";
  }));

  aura::Window* error_dialog_window = error_contents->GetTopLevelNativeWindow();
  ASSERT_EQ(wm::GetTransientParent(error_dialog_window),
            anchor_widget->GetNativeWindow());

  // Decouple transient lifetime so the dialog remains open when the anchor
  // window is destroyed, then synchronously destroy the anchor window before
  // retrying.
  aura::WindowTracker anchor_window_tracker({anchor_widget->GetNativeWindow()});
  wm::TransientWindowManager::GetOrCreate(error_dialog_window)
      ->set_parent_controls_lifetime(false);
  anchor_widget->CloseNow();
  anchor_widget.reset();
  ASSERT_TRUE(anchor_window_tracker.windows().empty());

  app_install_server()->SetUpWebAppResponse();
  content::WebContentsDestroyedWatcher error_dialog_destroyed(error_contents);
  content::TestNavigationObserver retry_dialog_observer(
      (GURL(ash::kChromeUIAppInstallDialogURL)));
  retry_dialog_observer.StartWatchingNewWebContents();

  EXPECT_TRUE(ash::app_install::ClickDialogActionButton(error_contents));

  error_dialog_destroyed.Wait();
  retry_dialog_observer.Wait();
  content::WebContents* retry_contents =
      ash::app_install::GetWebContentsFromDialog();
  ASSERT_TRUE(retry_contents);
  EXPECT_THAT(ash::app_install::GetDialogTitle(retry_contents),
              testing::StartsWith("Install app"));
  EXPECT_EQ(wm::GetTransientParent(retry_contents->GetTopLevelNativeWindow()),
            nullptr);
}

IN_PROC_BROWSER_TEST_F(AppInstallServiceAshBrowserTest,
                       ConnectionErrorRetryPreservesLiveAnchorWindow) {
  auto [app_id, package_id] = app_install_server()->SetUpWebAppResponse();
  app_install_server()->SetUpResponseCode(package_id,
                                          net::HTTP_INTERNAL_SERVER_ERROR);

  auto anchor_widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.context = browser()->GetWindow()->GetNativeWindow();
  params.bounds = gfx::Rect(100, 100, 400, 300);
  anchor_widget->Init(std::move(params));
  anchor_widget->Show();

  base::test::TestFuture<void> completion_future;
  content::TestNavigationObserver error_dialog_observer(
      (GURL(ash::kChromeUIAppInstallDialogURL)));
  error_dialog_observer.StartWatchingNewWebContents();

  AppServiceProxyFactory::GetForProfile(browser()->GetProfile())
      ->AppInstallService()
      .InstallApp(AppInstallSurface::kAppInstallUriUnknown, package_id,
                  anchor_widget->GetNativeWindow(),
                  completion_future.GetCallback());

  error_dialog_observer.Wait();
  ASSERT_TRUE(completion_future.Wait());
  content::WebContents* error_contents =
      ash::app_install::GetWebContentsFromDialog();
  ASSERT_TRUE(error_contents);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return ash::app_install::GetDialogActionButton(error_contents) ==
           "Try again";
  }));
  EXPECT_EQ(wm::GetTransientParent(error_contents->GetTopLevelNativeWindow()),
            anchor_widget->GetNativeWindow());

  app_install_server()->SetUpWebAppResponse();
  content::WebContentsDestroyedWatcher error_dialog_destroyed(error_contents);
  content::TestNavigationObserver retry_dialog_observer(
      (GURL(ash::kChromeUIAppInstallDialogURL)));
  retry_dialog_observer.StartWatchingNewWebContents();

  EXPECT_TRUE(ash::app_install::ClickDialogActionButton(error_contents));

  error_dialog_destroyed.Wait();
  retry_dialog_observer.Wait();
  content::WebContents* retry_contents =
      ash::app_install::GetWebContentsFromDialog();
  ASSERT_TRUE(retry_contents);
  EXPECT_THAT(ash::app_install::GetDialogTitle(retry_contents),
              testing::StartsWith("Install app"));
  EXPECT_EQ(wm::GetTransientParent(retry_contents->GetTopLevelNativeWindow()),
            anchor_widget->GetNativeWindow());
}

class AppInstallServiceAshGuestBrowserTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  static std::string ParamToString(testing::TestParamInfo<bool> param) {
    return param.param ? "Guest" : "NonGuest";
  }

  AppInstallServiceAshGuestBrowserTest() = default;

  bool is_guest() const { return GetParam(); }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);

    if (is_guest()) {
      command_line->AppendSwitch(::switches::kIncognito);
      command_line->AppendSwitch(ash::switches::kGuestSession);
      command_line->AppendSwitchASCII(ash::switches::kLoginProfile, "user");
      command_line->AppendSwitchASCII(ash::switches::kLoginUser,
                                      user_manager::kGuestUserName);
    }
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         AppInstallServiceAshGuestBrowserTest,
                         testing::Bool(),
                         AppInstallServiceAshGuestBrowserTest::ParamToString);

IN_PROC_BROWSER_TEST_P(AppInstallServiceAshGuestBrowserTest, InstallApp) {
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  AppServiceProxyFactory::GetForProfile(browser()->GetProfile())
      ->AppInstallService()
      .InstallApp(AppInstallSurface::kAppInstallUriUnknown,
                  PackageId(PackageType::kWeb, "test"),
                  /*anchor_window=*/std::nullopt, run_loop.QuitClosure());
  run_loop.Run();

  AppInstallResult expected_result =
      is_guest() ? AppInstallResult::kUserTypeNotPermitted
                 // Check that the install is attempted and not discarded for
                 // the non-guest user. No Almanac mock has been set up so it
                 // will fail at the app data fetching stage.
                 : AppInstallResult::kAlmanacFetchFailed;
  histogram_tester.ExpectUniqueSample("Apps.AppInstallService.AppInstallResult",
                                      expected_result, 1);
  histogram_tester.ExpectUniqueSample(
      "Apps.AppInstallService.AppInstallResult.AppInstallUriUnknown",
      expected_result, 1);
}

}  // namespace apps
