// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/commands/fetch_manifest_and_update_command.h"

#include <atomic>
#include <memory>

#include "base/check.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/web_applications/commands/fetch_manifest_and_update_result.h"
#include "chrome/browser/web_applications/locks/app_lock.h"
#include "chrome/browser/web_applications/locks/web_app_lock_manager.h"
#include "chrome/browser/web_applications/proto/web_app.pb.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/webapps/browser/features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image_unittest_util.h"

namespace web_app {

class FetchManifestAndUpdateCommandTest : public WebAppBrowserTestBase {
 public:
  void SetUp() override {
    embedded_https_test_server().RegisterRequestMonitor(
        base::BindLambdaForTesting(
            [this](const net::test_server::HttpRequest& request) {
              if (request.relative_url == "/web_apps/uncached-icon-192.png") {
                uncached_icon_requested_.store(true);
              }
            }));
    embedded_https_test_server().RegisterRequestHandler(
        base::BindLambdaForTesting(
            [](const net::test_server::HttpRequest& request)
                -> std::unique_ptr<net::test_server::HttpResponse> {
              // Serve a valid PNG because this file does not exist on disk.
              // PrimaryPageNavigationCanceledByPersistentPolicy cancels the
              // cross-origin navigation instead of aborting before icon fetch,
              // so the update downloads this icon and asserts kSuccess.
              if (request.relative_url == "/web_apps/uncached-icon-192.png") {
                std::optional<std::vector<uint8_t>> png_bytes =
                    gfx::PNGCodec::EncodeBGRASkBitmap(
                        gfx::test::CreateBitmap(192, SK_ColorBLUE),
                        /*discard_transparency=*/false);
                CHECK(png_bytes);
                auto response =
                    std::make_unique<net::test_server::BasicHttpResponse>();
                response->set_code(net::HTTP_OK);
                response->set_content_type("image/png");
                response->set_content(
                    std::string(png_bytes->begin(), png_bytes->end()));
                return response;
              }
              if (request.relative_url !=
                  "/web_apps/uncached_icon_manifest.json") {
                return nullptr;
              }
              auto response =
                  std::make_unique<net::test_server::BasicHttpResponse>();
              response->set_code(net::HTTP_OK);
              response->set_content_type("application/json");
              response->set_content(R"({
                "name": "Basic web app 2",
                "icons": [
                  {
                    "src": "uncached-icon-192.png",
                    "sizes": "192x192",
                    "type": "image/png"
                  }
                ],
                "start_url": "basic.html",
                "display": "standalone"
              })");
              return response;
            }));
    WebAppBrowserTestBase::SetUp();
  }

 protected:
  std::atomic<bool> uncached_icon_requested_{false};
};

IN_PROC_BROWSER_TEST_F(FetchManifestAndUpdateCommandTest, BasicUpdate) {
  webapps::ManifestId manifest_id = GenerateManifestIdFromStartUrlOnly(
      embedded_https_test_server().GetURL("/web_apps/basic.html"));
  GURL app_url = embedded_https_test_server().GetURL("/web_apps/basic.html");
  webapps::AppId app_id = InstallWebAppInNewTabAndClose(browser(), app_url);

  EXPECT_EQ("Basic web app",
            provider().registrar_unsafe().GetAppShortName(app_id));

  base::test::TestFuture<FetchManifestAndUpdateCompletionInfo> future;
  provider().scheduler().FetchManifestAndUpdate(
      embedded_https_test_server().GetURL(
          "/web_apps/get_manifest.html?basic_new_name.json"),
      manifest_id, /*previous_time_for_silent_icon_update=*/std::nullopt,
      /*force_trusted_silent_update=*/true, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(FetchManifestAndUpdateResult::kSuccess, future.Get().result);
  EXPECT_EQ("Basic web app 2",
            provider().registrar_unsafe().GetAppShortName(app_id));
}

IN_PROC_BROWSER_TEST_F(FetchManifestAndUpdateCommandTest,
                       PrimaryPageNavigationCanceledByPersistentPolicy) {
  GURL app_url = embedded_https_test_server().GetURL("/web_apps/basic.html");
  GURL install_url = embedded_https_test_server().GetURL(
      "/web_apps/get_manifest.html?uncached_icon_manifest.json");
  webapps::ManifestId manifest_id = GenerateManifestIdFromStartUrlOnly(app_url);
  webapps::AppId app_id = InstallWebAppInNewTabAndClose(browser(), app_url);

  // Hold AppLock so FetchManifestAndUpdateCommand suspends in
  // UpgradeAndAcquireLock after retrieving the manifest.
  auto app_lock = std::make_unique<AppLock>();
  base::test::TestFuture<void> lock_acquired_future;
  provider().command_manager().lock_manager().AcquireLock(
      AppLockDescription(app_id), *app_lock, lock_acquired_future.GetCallback(),
      FROM_HERE);
  ASSERT_TRUE(lock_acquired_future.Wait());

  base::test::TestFuture<FetchManifestAndUpdateCompletionInfo> update_future;
  provider().scheduler().FetchManifestAndUpdate(
      install_url, manifest_id,
      /*previous_time_for_silent_icon_update=*/std::nullopt,
      /*force_trusted_silent_update=*/true, update_future.GetCallback());

  // Wait until FetchManifestAndUpdateCommand has run OnUrlLoaded, retrieved the
  // manifest, and parked in UpgradeAndAcquireLock waiting on `app_lock`.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return provider()
        .command_manager()
        .lock_manager()
        .HasQueuedAppLockRequestForTesting(app_id);
  }));

  content::WebContents* shared_web_contents =
      provider().command_manager().web_contents_for_testing();
  ASSERT_TRUE(shared_web_contents);
  EXPECT_FALSE(update_future.IsReady());
  GURL cross_origin_url =
      embedded_https_test_server().GetURL("b.test", "/title1.html");
  content::TestNavigationManager nav_manager(shared_web_contents,
                                             cross_origin_url);
  content::ExecuteScriptAsyncWithoutUserGesture(
      shared_web_contents,
      content::JsReplace("location.replace($1);", cross_origin_url));
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  // Persistent navigation policy cancels the post-load navigation uncommitted,
  // allowing the command to complete cleanly on the original page once the lock
  // is released.
  EXPECT_FALSE(nav_manager.was_committed());
  EXPECT_EQ(install_url, shared_web_contents->GetLastCommittedURL());
  EXPECT_FALSE(update_future.IsReady());

  app_lock.reset();

  ASSERT_TRUE(update_future.Wait());
  EXPECT_EQ(FetchManifestAndUpdateResult::kSuccess, update_future.Get().result);
  EXPECT_TRUE(uncached_icon_requested_.load());
  EXPECT_EQ("Basic web app 2",
            provider().registrar_unsafe().GetAppShortName(app_id));
}

class FetchManifestAndUpdateCommandThrottleDisabledTest
    : public FetchManifestAndUpdateCommandTest {
 public:
  FetchManifestAndUpdateCommandThrottleDisabledTest() {
    feature_list_.InitAndDisableFeature(
        webapps::features::kWebAppSharedWebContentsNavigationThrottle);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    FetchManifestAndUpdateCommandThrottleDisabledTest,
    PrimaryPageNavigationAbortsBeforeIconDownload_ThrottleDisabled) {
  GURL app_url = embedded_https_test_server().GetURL("/web_apps/basic.html");
  GURL install_url = embedded_https_test_server().GetURL(
      "/web_apps/get_manifest.html?uncached_icon_manifest.json");
  webapps::ManifestId manifest_id = GenerateManifestIdFromStartUrlOnly(app_url);
  webapps::AppId app_id = InstallWebAppInNewTabAndClose(browser(), app_url);

  auto app_lock = std::make_unique<AppLock>();
  base::test::TestFuture<void> lock_acquired_future;
  provider().command_manager().lock_manager().AcquireLock(
      AppLockDescription(app_id), *app_lock, lock_acquired_future.GetCallback(),
      FROM_HERE);
  ASSERT_TRUE(lock_acquired_future.Wait());

  base::test::TestFuture<FetchManifestAndUpdateCompletionInfo> update_future;
  provider().scheduler().FetchManifestAndUpdate(
      install_url, manifest_id,
      /*previous_time_for_silent_icon_update=*/std::nullopt,
      /*force_trusted_silent_update=*/true, update_future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return provider()
        .command_manager()
        .lock_manager()
        .HasQueuedAppLockRequestForTesting(app_id);
  }));

  content::WebContents* shared_web_contents =
      provider().command_manager().web_contents_for_testing();
  ASSERT_TRUE(shared_web_contents);
  EXPECT_FALSE(update_future.IsReady());
  GURL cross_origin_url =
      embedded_https_test_server().GetURL("b.test", "/title1.html");
  content::ExecuteScriptAsyncWithoutUserGesture(
      shared_web_contents,
      content::JsReplace("location.replace($1);", cross_origin_url));

  ASSERT_TRUE(update_future.Wait());
  app_lock.reset();

  EXPECT_EQ(FetchManifestAndUpdateResult::kPrimaryPageChanged,
            update_future.Get().result);
  EXPECT_FALSE(uncached_icon_requested_.load());
  EXPECT_EQ("Basic web app",
            provider().registrar_unsafe().GetAppShortName(app_id));
}

class FetchManifestAndUpdateCommandMigrationTest
    : public FetchManifestAndUpdateCommandTest {};

IN_PROC_BROWSER_TEST_F(FetchManifestAndUpdateCommandMigrationTest,
                       CheckMigrateFromTriggersUpdate) {
  BrowserWindowInterface* app_browser = InstallWebAppFromPageGetBrowser(
      browser(), embedded_https_test_server().GetURL(
                     "/web_apps/migration/migrate_from/suggest.html"));
  webapps::AppId app_a_id = AppBrowserController::From(app_browser)->app_id();

  GURL app_b_url = embedded_https_test_server().GetURL(
      "/web_apps/migration/migrate_to/update_trigger_no_update.html");

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(app_browser, app_b_url));
  test::WaitForLoadCompleteAndMaybeManifestSeen(
      *app_browser->tab_strip_model()->GetActiveWebContents());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  // We expect success (no update detected, as App A hasn't changed).
  EXPECT_GE(histogram_tester.GetBucketCount(
                "WebApp.FetchManifestAndUpdate.Result",
                FetchManifestAndUpdateResult::kSuccessNoUpdateDetected),
            1);

  const WebApp* app_a = provider().registrar_unsafe().GetAppById(app_a_id);
  EXPECT_FALSE(app_a->pending_update_info().has_value());
}

IN_PROC_BROWSER_TEST_F(FetchManifestAndUpdateCommandMigrationTest,
                       CheckMigrateFromTriggersUpdate_WithUpdate) {
  BrowserWindowInterface* app_browser = InstallWebAppFromPageGetBrowser(
      browser(), embedded_https_test_server().GetURL(
                     "/web_apps/migration/migrate_from/suggest.html"));
  webapps::AppId app_a_id = AppBrowserController::From(app_browser)->app_id();

  GURL app_b_url = embedded_https_test_server().GetURL(
      "/web_apps/migration/migrate_to/update_trigger_with_update.html");

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(app_browser, app_b_url));
  test::WaitForLoadCompleteAndMaybeManifestSeen(
      *app_browser->tab_strip_model()->GetActiveWebContents());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  // We expect success. Since force_trusted_silent_update is false, the identity
  // change (name change) should be recorded as a pending update instead of
  // being applied immediately.
  EXPECT_GE(
      histogram_tester.GetBucketCount("WebApp.FetchManifestAndUpdate.Result",
                                      FetchManifestAndUpdateResult::kSuccess),
      1);

  EXPECT_EQ("Migrate From",
            provider().registrar_unsafe().GetAppShortName(app_a_id));
  const WebApp* app_a = provider().registrar_unsafe().GetAppById(app_a_id);
  ASSERT_TRUE(app_a->pending_update_info().has_value());
  EXPECT_EQ(app_a->pending_update_info()->name(), "Migrate From Updated Name");
}

}  // namespace web_app
