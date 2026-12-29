// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/commands/fetch_manifest_and_update_command.h"

#include <memory>
#include <optional>
#include <vector>

#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/web_applications/commands/fetch_manifest_and_update_result.h"
#include "chrome/browser/web_applications/commands/manifest_silent_update_command.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/browser/web_applications/locks/app_lock.h"
#include "chrome/browser/web_applications/locks/web_app_lock_manager.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/fake_web_contents_manager.h"
#include "chrome/browser/web_applications/test/test_file_utils.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/test/web_app_test_observers.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_icon_manager.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_contents/web_contents_manager.h"
#include "components/webapps/browser/features.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/browser/web_contents/web_app_url_loader.h"
#include "components/webapps/isolated_web_apps/types/iwa_version.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/mojom/manifest/manifest.mojom.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/test/sk_gmock_support.h"
#include "url/gurl.h"

namespace web_app {
namespace {
using ::testing::Contains;
using ::testing::Pair;

static constexpr std::string_view kInstallUrl =
    "https://example.com/install.html";
static constexpr std::string_view kStartUrl =
    "https://example.com/path/app.html";
static constexpr std::string_view kManifestUrl =
    "https://www.otherorigin.com/path/manifest.json";

class FetchManifestAndUpdateTest : public WebAppTest {
 public:
  void SetUp() override {
    WebAppTest::SetUp();
    test::AwaitStartWebAppProviderAndSubsystems(profile());
  }

  FakeWebContentsManager& web_contents_manager() {
    return static_cast<FakeWebContentsManager&>(
        provider().web_contents_manager());
  }

  const blink::Manifest& GetPageManifest() {
    return *web_contents_manager()
                .GetOrCreatePageState(GURL(kInstallUrl))
                .opt_manifest;
  }

  void UpdatePageManifest(
      base::FunctionRef<void(blink::Manifest::Builder&)> update_fn) {
    auto& page_state =
        web_contents_manager().GetOrCreatePageState(GURL(kInstallUrl));
    CHECK(page_state.opt_manifest.has_value());
    blink::Manifest::Builder builder = page_state.opt_manifest->ToBuilder();
    update_fn(builder);
    page_state.opt_manifest = std::move(builder).BuildChecked();
  }

  std::optional<webapps::AppId> InstallApp() {
    const webapps::AppId app_id =
        web_contents_manager().CreateBasicInstallPageState(
            GURL(kInstallUrl), GURL(kManifestUrl), GURL(kStartUrl));

    web_contents_manager().SetUrlLoaded(web_contents(), GURL(kInstallUrl));

    const webapps::AppId installed_app_id = test::InstallForWebContents(
        profile(), web_contents(),
        webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON);
    return app_id == installed_app_id ? std::optional<webapps::AppId>(app_id)
                                      : std::nullopt;
  }

  std::optional<FetchManifestAndUpdateResult> RunUpdate(
      bool force_trusted_silent_update = true) {
    base::test::TestFuture<FetchManifestAndUpdateCompletionInfo> future;
    provider().scheduler().FetchManifestAndUpdate(
        GURL(kInstallUrl), GenerateManifestIdFromStartUrlOnly(GURL(kStartUrl)),
        /*previous_time_for_silent_icon_update=*/std::nullopt,
        force_trusted_silent_update, future.GetCallback());
    EXPECT_TRUE(future.Wait());
    if (!future.IsReady()) {
      return std::nullopt;
    }
    return future.Get().result;
  }

 protected:
  static constexpr std::string_view kNonSquareIconUrl =
      "https://example.com/path/non_square.png";
  static constexpr std::string_view kMonochromeIconUrl =
      "https://example.com/path/monochrome.png";

  // Replaces the manifest icons with a single non-square "any" icon. If
  // `add_square_monochrome_icon` is true, also adds a square monochrome icon.
  void SetNonSquareAnyIconInManifest(bool add_square_monochrome_icon) {
    blink::Manifest::ImageResource non_square_icon;
    non_square_icon.src = GURL(kNonSquareIconUrl);
    non_square_icon.sizes = {{192, 144}};
    non_square_icon.purpose = {
        blink::mojom::ManifestImageResource_Purpose::ANY};
    std::vector<blink::Manifest::ImageResource> icons = {non_square_icon};
    web_contents_manager()
        .GetOrCreateIconState(GURL(kNonSquareIconUrl))
        .bitmaps = {gfx::test::CreateBitmap(192, 144, SK_ColorRED)};
    if (add_square_monochrome_icon) {
      blink::Manifest::ImageResource monochrome_icon;
      monochrome_icon.src = GURL(kMonochromeIconUrl);
      monochrome_icon.sizes = {{192, 192}};
      monochrome_icon.purpose = {
          blink::mojom::ManifestImageResource_Purpose::MONOCHROME};
      icons.push_back(monochrome_icon);
      web_contents_manager()
          .GetOrCreateIconState(GURL(kMonochromeIconUrl))
          .bitmaps = {gfx::test::CreateBitmap(192, SK_ColorBLACK)};
    }
    UpdatePageManifest([&](blink::Manifest::Builder& builder) {
      builder.SetIcons(std::move(icons));
    });
  }

  // Verifies the app still has the icon from
  // FakeWebContentsManager::CreateBasicInstallPageState(), both in the
  // registry and on disk, and that nothing was queued.
  void ExpectInstalledIconsUnchanged(const webapps::AppId& app_id) {
    const WebApp* app = provider().registrar_unsafe().GetAppById(app_id);
    ASSERT_TRUE(app);
    ASSERT_EQ(app->trusted_icons().size(), 1u);
    EXPECT_EQ(app->trusted_icons()[0].url,
              GURL(FakeWebContentsManager::kBasicInstallIconUrl));
    EXPECT_EQ(app->trusted_icons()[0].purpose, apps::IconInfo::Purpose::kAny);
    EXPECT_FALSE(app->is_generated_icon());
    EXPECT_FALSE(app->pending_update_info().has_value());

    base::test::TestFuture<WebAppIconManager::WebAppBitmaps> future;
    provider().icon_manager().ReadAllIcons(app_id, future.GetCallback());
    ASSERT_TRUE(future.Wait());
    EXPECT_THAT(future.Get().trusted_icons.any,
                Contains(Pair(FakeWebContentsManager::kBasicInstallIconSize,
                              gfx::test::EqualsBitmap(gfx::test::CreateBitmap(
                                  FakeWebContentsManager::kBasicInstallIconSize,
                                  SK_ColorBLUE)))));
  }

  base::HistogramTester histogram_tester_;
};

TEST_F(FetchManifestAndUpdateTest, NameUpdate) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  UpdatePageManifest(
      [](blink::Manifest::Builder& builder) { builder.SetName(u"New Name"); });

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kSuccess);
  EXPECT_EQ(provider().registrar_unsafe().GetAppShortName(app_id), "New Name");

  ASSERT_OK_AND_ASSIGN(result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kSuccessNoUpdateDetected);
}

TEST_F(FetchManifestAndUpdateTest, NoUpdateAfterInstall) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  ASSERT_EQ(result, FetchManifestAndUpdateResult::kSuccessNoUpdateDetected);
}

TEST_F(FetchManifestAndUpdateTest, ClearsPendingUpdateInfo) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  UpdatePageManifest(
      [](blink::Manifest::Builder& builder) { builder.SetName(u"New Name"); });

  {
    base::test::TestFuture<ManifestSilentUpdateCompletionInfo> future;
    provider().scheduler().ScheduleManifestSilentUpdate(
        *web_contents(),
        /*previous_time_for_silent_icon_update=*/std::nullopt,
        future.GetCallback());
    EXPECT_TRUE(future.Wait());
  }

  EXPECT_TRUE(provider()
                  .registrar_unsafe()
                  .GetAppById(app_id)
                  ->pending_update_info()
                  .has_value());

  WebAppTestRegistryObserverAdapter observer(profile());
  base::test::TestFuture<const webapps::AppId&, bool> future;
  observer.SetWebAppPendingUpdateChangedDelegate(future.GetRepeatingCallback());

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kSuccess);
  EXPECT_EQ(provider().registrar_unsafe().GetAppShortName(app_id), "New Name");

  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>(), app_id);
  EXPECT_FALSE(future.Get<1>());
  EXPECT_FALSE(provider()
                   .registrar_unsafe()
                   .GetAppById(app_id)
                   ->pending_update_info()
                   .has_value());
}

TEST_F(FetchManifestAndUpdateTest, NoUpdate_IconFetchCallbackNotCalled) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  // This icon URL is defined and used by
  // FakeWebContentsManager::CreateBasicInstallPageState.
  const GURL kIconUrl(FakeWebContentsManager::kBasicInstallIconUrl);
  bool icon_fetched_callback_called = false;
  web_contents_manager().GetOrCreateIconState(kIconUrl).on_icon_fetched =
      base::BindLambdaForTesting(
          [&]() { icon_fetched_callback_called = true; });

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kSuccessNoUpdateDetected);
  EXPECT_FALSE(icon_fetched_callback_called);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kSuccessNoUpdateDetected, 1);
}

TEST_F(FetchManifestAndUpdateTest, IconUpdate) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  const GURL kNewIconUrl("https://www.example.com/new_icon.png");
  UpdatePageManifest([&](blink::Manifest::Builder& builder) {
    auto icons = GetPageManifest().icons();
    ASSERT_FALSE(icons.empty());
    icons[0].src = kNewIconUrl;
    builder.SetIcons(std::move(icons));
  });
  web_contents_manager().GetOrCreateIconState(kNewIconUrl).bitmaps = {
      gfx::test::CreateBitmap(144, SK_ColorRED)};

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kSuccess);

  base::test::TestFuture<WebAppIconManager::WebAppBitmaps> future;
  provider().icon_manager().ReadAllIcons(app_id, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  WebAppIconManager::WebAppBitmaps icon_bitmaps = future.Get();

  EXPECT_THAT(
      icon_bitmaps.trusted_icons.any,
      Contains(Pair(144, gfx::test::EqualsBitmap(
                             gfx::test::CreateBitmap(144, SK_ColorRED)))));
}

TEST_F(FetchManifestAndUpdateTest, UrlLoadFailure) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  web_contents_manager()
      .GetOrCreatePageState(GURL(kInstallUrl))
      .url_load_result = webapps::WebAppUrlLoaderResult::kFailedUnknownReason;

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kUrlLoadingError);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kUrlLoadingError, 1);
}

TEST_F(FetchManifestAndUpdateTest, UrlRedirectFailure) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  web_contents_manager()
      .GetOrCreatePageState(GURL(kInstallUrl))
      .url_load_result = webapps::WebAppUrlLoaderResult::kRedirectedUrlLoaded;

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kUrlLoadingError);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kUrlLoadingError, 1);
}

TEST_F(FetchManifestAndUpdateTest, PrimaryPageChangedDuringIconFetch) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  const GURL kNewIconUrl("https://www.example.com/new_icon.png");
  UpdatePageManifest([&](blink::Manifest::Builder& builder) {
    auto icons = GetPageManifest().icons();
    ASSERT_FALSE(icons.empty());
    icons[0].src = kNewIconUrl;
    builder.SetIcons(std::move(icons));
  });
  auto& icon_state = web_contents_manager().GetOrCreateIconState(kNewIconUrl);
  icon_state.bitmaps = {gfx::test::CreateBitmap(144, SK_ColorRED)};
  icon_state.trigger_primary_page_changed_if_fetched = true;

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kPrimaryPageChanged);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kPrimaryPageChanged, 1);
}

class FetchManifestAndUpdateThrottleDisabledTest
    : public FetchManifestAndUpdateTest {
 public:
  FetchManifestAndUpdateThrottleDisabledTest() {
    disable_throttle_.InitAndDisableFeature(
        webapps::features::kWebAppSharedWebContentsNavigationThrottle);
  }

 private:
  base::test::ScopedFeatureList disable_throttle_;
};

TEST_F(FetchManifestAndUpdateThrottleDisabledTest,
       PrimaryPageChangedBeforeIconFetch) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  const GURL kNewIconUrl("https://victim.example/action?delete=1");
  UpdatePageManifest([&](blink::Manifest::Builder& builder) {
    auto icons = GetPageManifest().icons();
    ASSERT_FALSE(icons.empty());
    icons[0].src = kNewIconUrl;
    builder.SetIcons(std::move(icons));
  });
  bool icon_fetched_callback_called = false;
  auto& icon_state = web_contents_manager().GetOrCreateIconState(kNewIconUrl);
  icon_state.bitmaps = {gfx::test::CreateBitmap(144, SK_ColorRED)};
  icon_state.on_icon_fetched = base::BindLambdaForTesting(
      [&]() { icon_fetched_callback_called = true; });

  // Simulate the install_url page navigating the shared WebContents
  // cross-origin immediately after the manifest is retrieved (before icon
  // downloading begins).
  auto& page_state =
      web_contents_manager().GetOrCreatePageState(GURL(kInstallUrl));
  page_state.on_manifest_fetch = base::BindLambdaForTesting([&]() {
    content::WebContents* shared_web_contents =
        provider().command_manager().web_contents_for_testing();
    ASSERT_TRUE(shared_web_contents);
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        shared_web_contents, GURL("https://victim.example/landing.html"));
  });

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kPrimaryPageChanged);
  EXPECT_FALSE(icon_fetched_callback_called);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kPrimaryPageChanged, 1);
  ExpectInstalledIconsUnchanged(app_id);
}

TEST_F(FetchManifestAndUpdateThrottleDisabledTest,
       PrimaryPageChangedDuringLockUpgrade) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  const GURL kNewIconUrl("https://victim.example/action?delete=1");
  UpdatePageManifest([&](blink::Manifest::Builder& builder) {
    auto icons = GetPageManifest().icons();
    ASSERT_FALSE(icons.empty());
    icons[0].src = kNewIconUrl;
    builder.SetIcons(std::move(icons));
  });
  bool icon_fetched_callback_called = false;
  auto& icon_state = web_contents_manager().GetOrCreateIconState(kNewIconUrl);
  icon_state.bitmaps = {gfx::test::CreateBitmap(144, SK_ColorRED)};
  icon_state.on_icon_fetched = base::BindLambdaForTesting(
      [&]() { icon_fetched_callback_called = true; });

  // Hold the AppLock so FetchManifestAndUpdateCommand suspends in
  // UpgradeAndAcquireLock after retrieving the manifest.
  auto app_lock = std::make_unique<AppLock>();
  base::test::TestFuture<void> lock_acquired_future;
  provider().command_manager().lock_manager().AcquireLock(
      AppLockDescription(app_id), *app_lock, lock_acquired_future.GetCallback(),
      FROM_HERE);
  ASSERT_TRUE(lock_acquired_future.Wait());

  base::test::TestFuture<void> manifest_fetched_future;
  web_contents_manager()
      .GetOrCreatePageState(GURL(kInstallUrl))
      .on_manifest_fetch = manifest_fetched_future.GetCallback();

  base::test::TestFuture<FetchManifestAndUpdateCompletionInfo> update_future;
  provider().scheduler().FetchManifestAndUpdate(
      GURL(kInstallUrl), GenerateManifestIdFromStartUrlOnly(GURL(kStartUrl)),
      /*previous_time_for_silent_icon_update=*/std::nullopt,
      /*force_trusted_silent_update=*/true, update_future.GetCallback());

  ASSERT_TRUE(manifest_fetched_future.Wait());

  // Flush the posted OnManifestRetrieved task so the command executes through
  // UpgradeAndAcquireLock and parks waiting on `app_lock`.
  base::test::TestFuture<void> flush_future;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_future.GetCallback());
  ASSERT_TRUE(flush_future.Wait());
  EXPECT_TRUE(provider()
                  .command_manager()
                  .lock_manager()
                  .HasQueuedAppLockRequestForTesting(app_id));
  EXPECT_FALSE(update_future.IsReady());

  // Navigate the shared WebContents cross-origin while the command is parked
  // in UpgradeAndAcquireLock.
  content::WebContents* shared_web_contents =
      provider().command_manager().web_contents_for_testing();
  ASSERT_TRUE(shared_web_contents);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      shared_web_contents, GURL("https://victim.example/landing.html"));

  ASSERT_TRUE(update_future.Wait());
  app_lock.reset();
  EXPECT_EQ(update_future.Get().result,
            FetchManifestAndUpdateResult::kPrimaryPageChanged);
  EXPECT_FALSE(icon_fetched_callback_called);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kPrimaryPageChanged, 1);
  ExpectInstalledIconsUnchanged(app_id);
}

TEST_F(FetchManifestAndUpdateThrottleDisabledTest,
       PrimaryPageChangedDuringManifestUpdateJob) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  const GURL kNewIconUrl("https://victim.example/action?delete=1");
  UpdatePageManifest([&](blink::Manifest::Builder& builder) {
    auto icons = GetPageManifest().icons();
    ASSERT_FALSE(icons.empty());
    icons[0].src = kNewIconUrl;
    builder.SetIcons(std::move(icons));
  });
  bool icon_fetched_callback_called = false;
  auto& icon_state = web_contents_manager().GetOrCreateIconState(kNewIconUrl);
  icon_state.bitmaps = {gfx::test::CreateBitmap(144, SK_ColorRED)};
  icon_state.on_icon_fetched = base::BindLambdaForTesting(
      [&]() { icon_fetched_callback_called = true; });

  // Hold the AppLock so FetchManifestAndUpdateCommand suspends in
  // UpgradeAndAcquireLock after retrieving the manifest.
  auto app_lock = std::make_unique<AppLock>();
  base::test::TestFuture<void> lock_acquired_future;
  provider().command_manager().lock_manager().AcquireLock(
      AppLockDescription(app_id), *app_lock, lock_acquired_future.GetCallback(),
      FROM_HERE);
  ASSERT_TRUE(lock_acquired_future.Wait());

  base::test::TestFuture<void> manifest_fetched_future;
  web_contents_manager()
      .GetOrCreatePageState(GURL(kInstallUrl))
      .on_manifest_fetch = manifest_fetched_future.GetCallback();

  base::test::TestFuture<FetchManifestAndUpdateCompletionInfo> update_future;
  provider().scheduler().FetchManifestAndUpdate(
      GURL(kInstallUrl), GenerateManifestIdFromStartUrlOnly(GURL(kStartUrl)),
      /*previous_time_for_silent_icon_update=*/std::nullopt,
      /*force_trusted_silent_update=*/true, update_future.GetCallback());

  ASSERT_TRUE(manifest_fetched_future.Wait());

  // Flush the posted OnManifestRetrieved task so the command executes through
  // UpgradeAndAcquireLock and parks waiting on `app_lock`.
  base::test::TestFuture<void> flush_upgrade_future;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_upgrade_future.GetCallback());
  ASSERT_TRUE(flush_upgrade_future.Wait());
  EXPECT_TRUE(provider()
                  .command_manager()
                  .lock_manager()
                  .HasQueuedAppLockRequestForTesting(app_id));
  EXPECT_FALSE(update_future.IsReady());

  // Release `app_lock`, which posts `OnAppLockAcquired`. Flushing one task
  // ensures `OnAppLockAcquired` runs (calling `Observe(nullptr)` and creating
  // `ManifestUpdateJob`), while `ManifestUpdateJob`'s deferred
  // `OnWebAppInfoCreated` callback is still queued behind
  // `flush_handoff_future`.
  app_lock.reset();
  base::test::TestFuture<void> flush_handoff_future;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_handoff_future.GetCallback());
  ASSERT_TRUE(flush_handoff_future.Wait());
  EXPECT_FALSE(update_future.IsReady());

  // Navigate cross-origin after `Observe(nullptr)` has already been called.
  // Because `FetchManifestAndUpdateCommand` is no longer observing
  // `WebContents`, the navigation does not complete the command synchronously;
  // `ManifestUpdateJob::IsPrimaryPageChanged()` catches it once
  // `OnWebAppInfoCreated` runs.
  content::WebContents* shared_web_contents =
      provider().command_manager().web_contents_for_testing();
  ASSERT_TRUE(shared_web_contents);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      shared_web_contents, GURL("https://victim.example/landing.html"));
  EXPECT_FALSE(update_future.IsReady());

  ASSERT_TRUE(update_future.Wait());
  EXPECT_EQ(update_future.Get().result,
            FetchManifestAndUpdateResult::kPrimaryPageChanged);
  EXPECT_FALSE(icon_fetched_callback_called);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kPrimaryPageChanged, 1);
  EXPECT_EQ(provider().registrar_unsafe().GetAppShortName(app_id),
            "Basic app name");
  ExpectInstalledIconsUnchanged(app_id);
}

TEST_F(FetchManifestAndUpdateThrottleDisabledTest,
       CrossOriginCommittedOriginOnLoadRejected) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  bool manifest_fetched = false;
  web_contents_manager()
      .GetOrCreatePageState(GURL(kInstallUrl))
      .on_manifest_fetch =
      base::BindLambdaForTesting([&]() { manifest_fetched = true; });

  web_contents_manager().TrackLoadUrlCalls(base::BindLambdaForTesting(
      [&](content::NavigationController::LoadURLParams& load_url_params,
          content::WebContents* web_contents,
          webapps::WebAppUrlLoader::UrlComparison url_comparison) {
        content::NavigationSimulator::NavigateAndCommitFromBrowser(
            web_contents, GURL("https://victim.example/landing.html"));
      }));

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kPrimaryPageChanged);
  EXPECT_FALSE(manifest_fetched);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kPrimaryPageChanged, 1);
  ExpectInstalledIconsUnchanged(app_id);
}

TEST_F(FetchManifestAndUpdateTest, IconDownloadError) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  const GURL kNewIconUrl("https://www.example.com/new_icon.png");
  UpdatePageManifest([&](blink::Manifest::Builder& builder) {
    auto icons = GetPageManifest().icons();
    ASSERT_FALSE(icons.empty());
    icons[0].src = kNewIconUrl;
    builder.SetIcons(std::move(icons));
  });
  // Not setting any icon state for kNewIconUrl, so it will fail to download.

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kIconDownloadError);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kIconDownloadError, 1);
}

TEST_F(FetchManifestAndUpdateTest, InstallationError) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());

  UpdatePageManifest(
      [](blink::Manifest::Builder& builder) { builder.SetName(u"New Name"); });

  provider().file_utils()->AsTestFileUtils()->SetRemainingDiskSpaceSize(0);

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result, RunUpdate());
  EXPECT_EQ(result, FetchManifestAndUpdateResult::kInstallationError);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kInstallationError, 1);
}

// Regression test for https://crbug.com/553479924. This command doesn't run
// the InstallableEvaluator. The only "any" icon is non-square, so no trusted
// icon can be found and the update fails before any icon is downloaded.
TEST_F(FetchManifestAndUpdateTest, NonSquareAnyIconOnly_UntrustedUpdate_Fails) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());
  SetNonSquareAnyIconInManifest(/*add_square_monochrome_icon=*/false);

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result,
                       RunUpdate(/*force_trusted_silent_update=*/false));
  EXPECT_EQ(result,
            FetchManifestAndUpdateResult::kManifestToWebAppInstallInfoFailed);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kManifestToWebAppInstallInfoFailed, 1);
  ExpectInstalledIconsUnchanged(app_id);
}

// Same as above, but for the trusted update path used by preinstalled apps,
// which silently updates the app identity.
TEST_F(FetchManifestAndUpdateTest, NonSquareAnyIconOnly_TrustedUpdate_Fails) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());
  SetNonSquareAnyIconInManifest(/*add_square_monochrome_icon=*/false);

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result,
                       RunUpdate(/*force_trusted_silent_update=*/true));
  EXPECT_EQ(result,
            FetchManifestAndUpdateResult::kManifestToWebAppInstallInfoFailed);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kManifestToWebAppInstallInfoFailed, 1);
  ExpectInstalledIconsUnchanged(app_id);
}

// A monochrome icon can never be a trusted icon, so it must not replace the
// app's existing icons, even on the trusted update path.
TEST_F(FetchManifestAndUpdateTest,
       NonSquareAnyIconWithMonochrome_TrustedUpdate_Fails) {
  ASSERT_OK_AND_ASSIGN(webapps::AppId app_id, InstallApp());
  SetNonSquareAnyIconInManifest(/*add_square_monochrome_icon=*/true);

  ASSERT_OK_AND_ASSIGN(FetchManifestAndUpdateResult result,
                       RunUpdate(/*force_trusted_silent_update=*/true));
  EXPECT_EQ(result,
            FetchManifestAndUpdateResult::kManifestToWebAppInstallInfoFailed);
  ExpectInstalledIconsUnchanged(app_id);
}

class FetchManifestAndUpdateIwaTest : public FetchManifestAndUpdateTest {
 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kIsolatedWebApps};
};

TEST_F(FetchManifestAndUpdateIwaTest, IsolatedWebAppNotUpdated) {
  std::unique_ptr<ScopedBundledIsolatedWebApp> bundle =
      IsolatedWebAppBuilder(
          ManifestBuilder().SetName("Original IWA").SetVersion("1.0.0"))
          .BuildBundle();
  ASSERT_OK_AND_ASSIGN(IsolatedWebAppUrlInfo url_info,
                       bundle->Install(profile()));

  const GURL iwa_root_url = url_info.origin().GetURL();
  const GURL update_page_url = iwa_root_url.Resolve("/alternate_update.html");
  int load_url_calls = 0;
  web_contents_manager().TrackLoadUrlCalls(base::BindLambdaForTesting(
      [&](content::NavigationController::LoadURLParams&, content::WebContents*,
          webapps::WebAppUrlLoader::UrlComparison) { ++load_url_calls; }));

  for (bool force_trusted_silent_update : {false, true}) {
    base::test::TestFuture<FetchManifestAndUpdateCompletionInfo> future;
    provider().scheduler().FetchManifestAndUpdate(
        update_page_url, webapps::ManifestId(iwa_root_url),
        /*previous_time_for_silent_icon_update=*/std::nullopt,
        force_trusted_silent_update, future.GetCallback());
    ASSERT_TRUE(future.Wait());
    EXPECT_EQ(future.Get().result,
              FetchManifestAndUpdateResult::kUrlLoadingError);
  }
  EXPECT_EQ(load_url_calls, 0);

  const WebApp* app =
      provider().registrar_unsafe().GetAppById(url_info.app_id());
  ASSERT_TRUE(app);
  EXPECT_EQ(app->untranslated_name(), "Original IWA");
  EXPECT_EQ(app->start_url(), iwa_root_url);
  EXPECT_FALSE(app->pending_update_info().has_value());
  ASSERT_TRUE(app->isolation_data().has_value());
  EXPECT_EQ(app->isolation_data()->version(), *IwaVersion::Create("1.0.0"));
}

TEST_F(FetchManifestAndUpdateTest, IneligibleInstallUrlSchemeFails) {
  ASSERT_TRUE(InstallApp().has_value());

  int load_url_calls = 0;
  web_contents_manager().TrackLoadUrlCalls(base::BindLambdaForTesting(
      [&](content::NavigationController::LoadURLParams&, content::WebContents*,
          webapps::WebAppUrlLoader::UrlComparison) { ++load_url_calls; }));

  for (const char* url :
       {"filesystem:https://example.com/temporary/install.html",
        "blob:https://example.com/1234", "data:text/html,hello",
        "chrome://password-manager/", "http://example.com:9999999"}) {
    SCOPED_TRACE(url);
    GURL bad_url(url);
    web_contents_manager().GetOrCreatePageState(bad_url).url_load_result =
        webapps::WebAppUrlLoaderResult::kUrlLoaded;
    base::test::TestFuture<FetchManifestAndUpdateCompletionInfo> future;
    provider().scheduler().FetchManifestAndUpdate(
        bad_url, GenerateManifestIdFromStartUrlOnly(GURL(kStartUrl)),
        /*previous_time_for_silent_icon_update=*/std::nullopt,
        /*force_trusted_silent_update=*/false, future.GetCallback());
    ASSERT_TRUE(future.Wait());
    EXPECT_EQ(future.Get().result,
              FetchManifestAndUpdateResult::kUrlLoadingError);
  }
  EXPECT_EQ(load_url_calls, 0);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.FetchManifestAndUpdate.Result",
      FetchManifestAndUpdateResult::kUrlLoadingError, 5);
}

}  // namespace
}  // namespace web_app
