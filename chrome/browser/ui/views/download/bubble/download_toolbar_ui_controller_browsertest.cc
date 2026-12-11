// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/download/bubble/download_toolbar_ui_controller.h"

#include "base/files/file_path.h"
#include "base/test/run_until.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/download/download_browsertest_utils.h"
#include "chrome/browser/download/offline_item_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/download/bubble/download_bubble_contents_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_test_accessor.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_test_helper.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_view.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/safe_browsing/buildflags.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "content/public/browser/download_manager.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "content/public/test/slow_download_http_response.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/image_view.h"

// This tests the download button view in the toolbar.
// TODO(chlily): Add more tests to cover all functionality.
class DownloadToolbarUIControllerBrowserTest : public DownloadTestBase {
 public:
  DownloadToolbarUIControllerBrowserTest() = default;

  DownloadToolbarUIController* controller(BrowserWindowInterface* browser) {
    return DownloadToolbarUIController::From(browser);
  }

  void SetUp() override { DownloadTestBase::SetUp(); }

  void SetUpOnMainThread() override {
    // OS integration is needed to be able to launch web applications. This
    // override ensures OS integration doesn't leave any traces.
    override_registration_ =
        web_app::OsIntegrationTestOverrideImpl::OverrideForTesting();
    DownloadTestBase::SetUpOnMainThread();
  }

  void TearDownOnMainThread() override {
    for (Profile* profile :
         g_browser_process->profile_manager()->GetLoadedProfiles()) {
      web_app::test::UninstallAllWebApps(profile);
    }
    override_registration_.reset();
    DownloadTestBase::TearDownOnMainThread();
  }

  PinnedActionTestAccessor download_button(BrowserWindowInterface* browser) {
    return PinnedActionTestAccessor(browser, kActionShowDownloads);
  }

  WebAppFrameToolbarTestHelper& toolbar_helper() {
    return web_app_frame_toolbar_helper_;
  }

 protected:
  // OS integration is needed to be able to launch web applications. This
  // override ensures OS integration doesn't leave any traces.
  std::unique_ptr<web_app::OsIntegrationTestOverrideImpl::BlockingRegistration>
      override_registration_;
  WebAppFrameToolbarTestHelper web_app_frame_toolbar_helper_;
};

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest, ShowHide) {
  EXPECT_FALSE(download_button(browser()).GetVisible());
  controller(browser())->Show();
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(download_button(browser()).GetVisible());
  controller(browser())->Hide();
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_FALSE(download_button(browser()).GetVisible());
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       FullscreenQueriesAfterWindowTeardown) {
  auto* toolbar_controller = controller(browser());
  ASSERT_TRUE(toolbar_controller);
  toolbar_controller->TearDownPreBrowserWindowDestruction();

  EXPECT_FALSE(toolbar_controller->IsFullscreenWithParentViewHidden());
  EXPECT_FALSE(toolbar_controller->ShouldShowExclusiveAccessBubble());

  CloseBrowserSynchronously(browser());
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       HideDoesNotRemoveButtonIfPinned) {
  EXPECT_FALSE(download_button(browser()).GetVisible());
  PinnedToolbarActionsModel* const actions_model =
      PinnedToolbarActionsModel::Get(browser()->GetProfile());
  actions_model->UpdatePinnedState(kActionShowDownloads, true);
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(download_button(browser()).GetVisible());
  // Verify calling Hide does not change the visibility of the button when
  // pinned.
  controller(browser())->Hide();
  EXPECT_TRUE(download_button(browser()).GetVisible());
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       ControllerUpdatesButtonEnabledState) {
  // Pin downloads to the toolbar.
  EXPECT_FALSE(download_button(browser()).GetVisible());
  PinnedToolbarActionsModel* const actions_model =
      PinnedToolbarActionsModel::Get(browser()->GetProfile());
  actions_model->UpdatePinnedState(kActionShowDownloads, true);
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(download_button(browser()).GetVisible());
  EXPECT_TRUE(download_button(browser()).GetEnabled());
  // Disable the via the controller and verify the button's enabled state.
  controller(browser())->Disable();
  EXPECT_FALSE(download_button(browser()).GetEnabled());
  // Enable the via the controller and verify the button's enabled state.
  controller(browser())->Enable();
  EXPECT_TRUE(download_button(browser()).GetEnabled());
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       ButtonShowsForDownloadingItems) {
  EXPECT_FALSE(download_button(browser()).GetVisible());
  // Download a file and verify the download button appears after the download.
  ui_test_utils::DownloadURL(
      browser(), chrome_test_utils::GetTestUrl(
                     base::FilePath().AppendASCII("downloads"),
                     base::FilePath().AppendASCII("a_zip_file.zip")));
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(download_button(browser()).GetVisible());
  // Verify calling Hide does change the visibility of the button.
  controller(browser())->Hide();
  EXPECT_FALSE(download_button(browser()).GetVisible());
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       ButtonShowsInNewBrowserWithRecentDownload) {
  EXPECT_FALSE(download_button(browser()).GetVisible());
  // Download a file and verify the download button appears after the download.
  ui_test_utils::DownloadURL(
      browser(), chrome_test_utils::GetTestUrl(
                     base::FilePath().AppendASCII("downloads"),
                     base::FilePath().AppendASCII("a_zip_file.zip")));
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(download_button(browser()).GetVisible());
  // Create another browser and set it as active so the button becomes dormant.
  BrowserWindowInterface* extra_browser =
      CreateBrowser(browser()->GetProfile());
  PinnedActionTestAccessor::WaitForAnimation(extra_browser);
  ui_test_utils::DeprecatedFakeActivateBrowser(extra_browser);
  EXPECT_TRUE(download_button(extra_browser).GetVisible());
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       ButtonPressWithNoRecentDownloads) {
  // Pin the downloads button so it is available to press.
  PinnedToolbarActionsModel* const actions_model =
      PinnedToolbarActionsModel::Get(browser()->GetProfile());
  actions_model->UpdatePinnedState(kActionShowDownloads, true);
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(download_button(browser()).GetVisible());
  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    download_button(browser()).Click();
    observer.Wait();
  }
  EXPECT_EQ(GURL(chrome::kChromeUIDownloadsURL),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       ButtonPressWithRecentDownloads) {
  ui_test_utils::DownloadURL(
      browser(), chrome_test_utils::GetTestUrl(
                     base::FilePath().AppendASCII("downloads"),
                     base::FilePath().AppendASCII("a_zip_file.zip")));
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(download_button(browser()).GetVisible());
  download_button(browser()).Click();
  EXPECT_EQ(controller(browser())->bubble_contents_for_testing()->VisiblePage(),
            DownloadBubbleContentsView::Page::kPrimary);
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       DownloadsAppearsinWebAppWithRecentDownload) {
  const GURL app_url("https://example.com/");
  // Create a web app, download from the web app, and verify the downloads
  // button appears.
  auto web_app_info =
      web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->scope = GURL();

  webapps::AppId app_id = web_app::test::InstallWebApp(
      browser()->GetProfile(), std::move(web_app_info),
      /*overwrite_existing_manifest_fields=*/false,
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON);
  BrowserWindowInterface* app_browser =
      web_app::LaunchWebAppBrowserAndWait(browser()->GetProfile(), app_id);
  ui_test_utils::DownloadURL(
      app_browser, chrome_test_utils::GetTestUrl(
                       base::FilePath().AppendASCII("downloads"),
                       base::FilePath().AppendASCII("a_zip_file.zip")));
  PinnedActionTestAccessor::WaitForAnimation(app_browser);
  EXPECT_TRUE(download_button(app_browser).GetVisible());
  // Close web app.
  CloseBrowserSynchronously(app_browser);

  // Reopen web app and verify download button appears.
  BrowserWindowInterface* app_browser2 =
      web_app::LaunchWebAppBrowserAndWait(browser()->GetProfile(), app_id);
  PinnedActionTestAccessor::WaitForAnimation(app_browser2);
  EXPECT_TRUE(download_button(app_browser2).GetVisible());

  // Click the button and verify the bubble opens.
  download_button(app_browser2).Click();
  EXPECT_EQ(
      controller(app_browser2)->bubble_contents_for_testing()->VisiblePage(),
      DownloadBubbleContentsView::Page::kPrimary);
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       DialogAutoCloses) {
  ui_test_utils::DownloadURL(
      browser(), chrome_test_utils::GetTestUrl(
                     base::FilePath().AppendASCII("downloads"),
                     base::FilePath().AppendASCII("a_zip_file.zip")));
  PinnedActionTestAccessor::WaitForAnimation(browser());
  controller(browser())->ShowDetails();
  controller(browser())->OpenPrimaryDialog();
  EXPECT_EQ(controller(browser())->bubble_contents_for_testing()->VisiblePage(),
            DownloadBubbleContentsView::Page::kPrimary);
  controller(browser())
      ->auto_close_bubble_timer_for_testing()
      ->user_task()
      .Run();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return controller(browser())->bubble_contents_for_testing() == nullptr;
  }));
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       AutoCloseDelayDefaultAndAccessibility) {
  // Verify the default auto-close delay.
  EXPECT_EQ(controller(browser())->GetAutoCloseDelayForTesting(),
            base::Seconds(5));

  {
    // Non-screen-reader accessibility modes (e.g. kNativeAPIs) should not
    // disable the auto-close delay.
    content::ScopedAccessibilityModeOverride ax_mode_override(
        ui::AXMode::kNativeAPIs);
    EXPECT_EQ(controller(browser())->GetAutoCloseDelayForTesting(),
              base::Seconds(5));
  }

  {
    // Verify the auto-close delay when accessibility mode is enabled.
    content::ScopedAccessibilityModeOverride ax_mode_override(
        ui::AXMode::kScreenReader);
    EXPECT_TRUE(controller(browser())->GetAutoCloseDelayForTesting().is_max());
  }

  // Verify that the auto-close delay returns to the default value after
  // accessibility mode is disabled.
  EXPECT_EQ(controller(browser())->GetAutoCloseDelayForTesting(),
            base::Seconds(5));
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       OpenPrimaryDialog) {
  ui_test_utils::DownloadURL(
      browser(), chrome_test_utils::GetTestUrl(
                     base::FilePath().AppendASCII("downloads"),
                     base::FilePath().AppendASCII("a_zip_file.zip")));
  PinnedActionTestAccessor::WaitForAnimation(browser());
  controller(browser())->ShowDetails();
  controller(browser())->OpenPrimaryDialog();
  EXPECT_EQ(controller(browser())->bubble_contents_for_testing()->VisiblePage(),
            DownloadBubbleContentsView::Page::kPrimary);
}

// In windows without a toolbar (e.g. --app windows), the bubble should be shown
// inside the window rather than anchored to the hidden download button.
IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       BubbleInsideWindowWithoutToolbar) {
  BrowserWindowInterface* const app_browser =
      CreateBrowserForApp("test_app", browser()->GetProfile());
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(app_browser);
  ASSERT_FALSE(browser_view->IsToolbarVisible());

  ui_test_utils::DownloadURL(
      app_browser, chrome_test_utils::GetTestUrl(
                       base::FilePath().AppendASCII("downloads"),
                       base::FilePath().AppendASCII("a_zip_file.zip")));
  controller(app_browser)->ShowDetails();
  DownloadBubbleContentsView* const bubble_contents =
      controller(app_browser)->bubble_contents_for_testing();
  ASSERT_TRUE(bubble_contents);

  const gfx::Rect bubble_bounds =
      bubble_contents->GetWidget()->GetWindowBoundsInScreen();
  const gfx::Rect contents_bounds =
      browser_view->contents_container()->GetBoundsInScreen();
  EXPECT_GE(bubble_bounds.x(), contents_bounds.x());
  EXPECT_TRUE(contents_bounds.Contains(bubble_bounds.CenterPoint()))
      << "bubble: " << bubble_bounds.ToString()
      << ", contents: " << contents_bounds.ToString();
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       OpenSecurityDialog) {
  // Disable SafeBrowsing and make a download dangerous so that showing the
  // security view is valid.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnabled,
                                                  false);
  embedded_test_server()->ServeFilesFromDirectory(GetTestDataDirectory());
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL download_url =
      embedded_test_server()->GetURL(DownloadTestBase::kDangerousMockFilePath);

  std::unique_ptr<content::DownloadTestObserver> dangerous_observer(
      DangerousDownloadWaiter(
          browser(), 1,
          content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_QUIT));
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), download_url,
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  dangerous_observer->WaitForFinished();
  // Only keep the ContentId around: the DISCARD command below deletes the
  // download item, so no pointer to it may outlive this scope.
  offline_items_collection::ContentId content_id;
  {
    content::DownloadManager::DownloadVector download_items;
    GetDownloads(browser(), &download_items);
    ASSERT_EQ(1UL, download_items.size());
    content_id =
        OfflineItemUtils::GetContentIdForDownload(download_items[0].get());
  }
  PinnedActionTestAccessor::WaitForAnimation(browser());

  controller(browser())->OpenSecuritySubpage(content_id);
  EXPECT_EQ(controller(browser())->bubble_contents_for_testing()->VisiblePage(),
            DownloadBubbleContentsView::Page::kSecurity);
  EXPECT_EQ(controller(browser())
                ->bubble_contents_for_testing()
                ->security_view_for_testing()
                ->content_id(),
            content_id);
  controller(browser())
      ->bubble_contents_for_testing()
      ->ProcessSecuritySubpageButtonPress(content_id,
                                          DownloadCommands::Command::DISCARD);
}
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       ProgressRingVisibleDuringDownload) {
  controller(browser())->Show();
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(download_button(browser()).GetVisible());
  EXPECT_FALSE(
      controller(browser())->IsProgressRingInDownloadingStateForTesting());
  download::DownloadItem* download_item = CreateSlowTestDownload();
  EXPECT_TRUE(
      controller(browser())->IsProgressRingInDownloadingStateForTesting());
  download_item->Cancel(true);
  EXPECT_FALSE(
      controller(browser())->IsProgressRingInDownloadingStateForTesting());
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       ProgressRingDormantState) {
  EXPECT_FALSE(controller(browser())->IsProgressRingInDormantStateForTesting());
  download::DownloadItem* download_item = CreateSlowTestDownload();
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(download_button(browser()).GetVisible());
  EXPECT_FALSE(controller(browser())->IsProgressRingInDormantStateForTesting());
  // Create another browser and set it as active so the button becomes dormant.
  BrowserWindowInterface* extra_browser =
      CreateBrowser(browser()->GetProfile());
  PinnedActionTestAccessor::WaitForAnimation(extra_browser);
  ui_test_utils::DeprecatedFakeActivateBrowser(extra_browser);

  EXPECT_TRUE(controller(browser())->IsProgressRingInDormantStateForTesting());
  download_item->Cancel(true);
  EXPECT_FALSE(controller(browser())->IsProgressRingInDormantStateForTesting());
}

IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       ImageBadgeDoesNotShowForSingleDownload) {
  download::DownloadItem* download_item = CreateSlowTestDownload();
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(download_button(browser()).GetVisible());
  if (!features::IsWebUIPinnedToolbarActionsEnabled()) {
    // TODO(https://crbug.com/474063115): Verify the badge in the WebUI toolbar
    // once implemented.
    EXPECT_TRUE(controller(browser())
                    ->GetImageBadgeForTesting()
                    ->GetImageModel()
                    .IsEmpty());
  }
  download_item->Cancel(true);
}

// https://crbug.com/402616838: Test is flaky, disabled for investigation.
IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       DISABLED_ImageBadgeShowsForMultipleDownloads) {
  controller(browser())->Show();
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(download_button(browser()).GetVisible());

  content::DownloadManager* manager = DownloadManagerForBrowser(browser());

  std::unique_ptr<content::DownloadTestObserver> observer =
      std::make_unique<content::DownloadTestObserverInProgress>(manager, 2);
  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      &content::SlowDownloadHttpResponse::HandleSlowDownloadRequest));
  EXPECT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL(
      content::SlowDownloadHttpResponse::kKnownSizeUrl);

  // Start two slow in progress downloads.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);

  observer->WaitForFinished();

  // Verify the image badge shows when there are two in progress downloads.
  EXPECT_EQ(2u, observer->NumDownloadsSeenInState(
                    download::DownloadItem::IN_PROGRESS));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    auto* image_badge = controller(browser())->GetImageBadgeForTesting();
    return image_badge && !image_badge->GetImageModel().IsEmpty();
  }));

  content::DownloadManager::DownloadVector items;
  manager->GetAllDownloads(&items);
  for (download::DownloadItem* item : items) {
    item->Cancel(true);
  }
}

// Asserts that when a browser is closed with an open download bubble the
// browser does not crash.
IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       ClosingBrowserWithOpenBubbleDoesNotCrash) {
  ui_test_utils::DownloadURL(
      browser(), chrome_test_utils::GetTestUrl(
                     base::FilePath().AppendASCII("downloads"),
                     base::FilePath().AppendASCII("a_zip_file.zip")));
  PinnedActionTestAccessor::WaitForAnimation(browser());
  controller(browser())->ShowDetails();
  controller(browser())->OpenPrimaryDialog();
  EXPECT_EQ(controller(browser())->bubble_contents_for_testing()->VisiblePage(),
            DownloadBubbleContentsView::Page::kPrimary);
  CloseBrowserSynchronously(browser());
}

// Downloads completed while an undocked DevTools window is active should show
// the bubble in the inspected browser window, not in the DevTools window, which
// has no visible toolbar (https://crbug.com/469466897).
IN_PROC_BROWSER_TEST_F(DownloadToolbarUIControllerBrowserTest,
                       UndockedDevToolsShowsBubbleInInspectedBrowser) {
  download::DownloadItem* download_item = CreateSlowTestDownload();
  ASSERT_TRUE(download_item);

  DevToolsWindow* devtools_window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(browser(),
                                                    /*is_docked=*/false);
  BrowserWindowInterface* devtools_browser =
      DevToolsWindowTesting::Get(devtools_window)->browser();
  ASSERT_NE(devtools_browser, browser());
  ASSERT_TRUE(controller(devtools_browser));
  ui_test_utils::DeprecatedFakeActivateBrowser(devtools_browser);

  // Finish the download without activating `browser()`.
  std::unique_ptr<content::DownloadTestObserver> observer(
      CreateWaiter(browser(), 1));
  ASSERT_TRUE(content::ExecJs(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      content::JsReplace(
          "fetch($1, {mode: 'no-cors'})",
          embedded_test_server()->GetURL(
              content::SlowDownloadHttpResponse::kFinishSlowResponseUrl))));
  observer->WaitForFinished();
  ASSERT_EQ(download::DownloadItem::COMPLETE, download_item->GetState());
  ASSERT_EQ(devtools_browser,
            ProfileBrowserCollection::GetForProfile(browser()->GetProfile())
                ->GetLastActiveBrowser());

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return controller(browser())->bubble_contents_for_testing() != nullptr;
  }));
  EXPECT_EQ(controller(devtools_browser)->bubble_contents_for_testing(),
            nullptr);

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools_window);
}
