// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/commands/install_migrate_to_app_command.h"

#include <memory>
#include <utility>

#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/web_applications/locks/app_lock.h"
#include "chrome/browser/web_applications/locks/shared_web_contents_with_app_lock.h"
#include "chrome/browser/web_applications/locks/web_app_lock_manager.h"
#include "chrome/browser/web_applications/proto/web_app_install_state.pb.h"
#include "chrome/browser/web_applications/scheduler/install_migrate_to_app_result.h"
#include "chrome/browser/web_applications/test/fake_web_app_origin_association_manager.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/fake_web_contents_manager.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_proto_utils.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "components/sync/model/entity_change.h"
#include "components/sync/model/metadata_change_list.h"
#include "components/sync/protocol/entity_data.h"
#include "components/webapps/browser/features.h"
#include "components/webapps/browser/installable/installable_logging.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/browser/web_contents/web_app_url_loader.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/mojom/manifest/manifest.mojom.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/image/image_unittest_util.h"

namespace web_app {

class InstallMigrateToAppCommandTest : public WebAppTest {
 public:
  const GURL kSourceUrl = GURL("https://app.com/source");
  const webapps::ManifestId kSourceManifestId =
      webapps::ManifestId(GURL("https://app.com/source/id"));
  const GURL kTargetUrl = GURL("https://app.com/target");
  const webapps::ManifestId kTargetManifestId =
      webapps::ManifestId(GURL("https://app.com/target/id"));
  const GURL kTargetInstallUrl = GURL("https://app.com/target/install");

  InstallMigrateToAppCommandTest() = default;

  void SetUp() override {
    WebAppTest::SetUp();
    fake_provider().SetWebContentsManager(
        std::make_unique<FakeWebContentsManager>());
    auto origin_association_manager =
        std::make_unique<FakeWebAppOriginAssociationManager>(*profile());
    origin_association_manager->set_pass_through(true);
    fake_provider().SetOriginAssociationManager(
        std::move(origin_association_manager));
    test::AwaitStartWebAppProviderAndSubsystems(profile());
  }

  FakeWebContentsManager& web_contents_manager() {
    return static_cast<FakeWebContentsManager&>(
        fake_provider().web_contents_manager());
  }

  webapps::AppId InstallSourceApp() {
    auto web_app_install_info =
        WebAppInstallInfo::CreateWithStartUrlForTesting(kSourceUrl);
    web_app_install_info->title = u"Source App";
    web_app_install_info->SetManifestIdAndStartUrl(kSourceManifestId,
                                                   kSourceUrl);
    return test::InstallWebApp(profile(), std::move(web_app_install_info));
  }

  void SetupTargetPageState(const GURL& manifest_id,
                            const GURL& migrate_from_id) {
    auto& page_state =
        web_contents_manager().GetOrCreatePageState(kTargetInstallUrl);
    page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
    page_state.valid_manifest_for_web_app = true;
    page_state.error_code = webapps::InstallableStatusCode::NO_ERROR_DETECTED;

    blink::Manifest::MigrateFrom migrate_from;
    migrate_from.id = migrate_from_id;

    page_state.manifest_url = kTargetUrl;
    page_state.opt_manifest =
        blink::Manifest::Builder(kTargetUrl, manifest_id,
                                 blink::Manifest::GetDefaultScope(kTargetUrl))
            .SetName(u"Target App")
            .SetManifestUrl(kTargetUrl)
            .SetMigrateFrom({std::move(migrate_from)})
            .BuildChecked();
  }

  InstallMigrateToAppResult ScheduleCommandAndWait(
      const webapps::ManifestId& source_manifest_id,
      const webapps::ManifestId& target_manifest_id,
      const GURL& target_install_url) {
    base::test::TestFuture<InstallMigrateToAppResult> future;
    fake_provider().scheduler().ScheduleInstallMigrateToApp(
        source_manifest_id, target_manifest_id, target_install_url,
        future.GetCallback());
    return future.Get();
  }

  base::HistogramTester histogram_tester_;
};

TEST_F(InstallMigrateToAppCommandTest, SuccessInstall) {
  InstallSourceApp();
  SetupTargetPageState(kTargetManifestId.value(), kSourceManifestId.value());

  EXPECT_EQ(ScheduleCommandAndWait(kSourceManifestId, kTargetManifestId,
                                   kTargetInstallUrl),
            InstallMigrateToAppResult::kSuccessNewInstall);

  webapps::AppId target_app_id = GenerateAppIdFromManifestId(kTargetManifestId);
  EXPECT_TRUE(fake_provider()
                  .registrar_unsafe()
                  .GetInstallState(target_app_id)
                  .has_value());
  EXPECT_EQ(fake_provider().registrar_unsafe().GetInstallState(target_app_id),
            proto::InstallState::SUGGESTED_FROM_MIGRATION);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.InstallMigrateToApp.Result",
      InstallMigrateToAppResult::kSuccessNewInstall, 1);
}

TEST_F(InstallMigrateToAppCommandTest, SuccessUpdate) {
  InstallSourceApp();
  SetupTargetPageState(kTargetManifestId.value(), kSourceManifestId.value());

  // Pre-install the target app.
  auto web_app_install_info =
      WebAppInstallInfo::CreateWithStartUrlForTesting(kTargetUrl);
  web_app_install_info->title = u"Target App";
  web_app_install_info->SetManifestIdAndStartUrl(kTargetManifestId, kTargetUrl);
  webapps::AppId target_app_id =
      test::InstallWebApp(profile(), std::move(web_app_install_info));

  EXPECT_EQ(ScheduleCommandAndWait(kSourceManifestId, kTargetManifestId,
                                   kTargetInstallUrl),
            InstallMigrateToAppResult::kSuccessAlreadyInstalled);

  EXPECT_TRUE(fake_provider()
                  .registrar_unsafe()
                  .GetInstallState(target_app_id)
                  .has_value());
  histogram_tester_.ExpectUniqueSample(
      "WebApp.InstallMigrateToApp.Result",
      InstallMigrateToAppResult::kSuccessAlreadyInstalled, 1);
}

TEST_F(InstallMigrateToAppCommandTest, SuccessUpdateSuggested) {
  InstallSourceApp();
  webapps::AppId target_app_id = GenerateAppIdFromManifestId(kTargetManifestId);
  SetupTargetPageState(kTargetManifestId.value(), kSourceManifestId.value());

  // Pre-install the target app as suggested-from-another-device.
  syncer::EntityData entity_data;
  entity_data.specifics.mutable_web_app()->set_name("Target App");
  entity_data.specifics.mutable_web_app()->set_start_url(kTargetUrl.spec());
  entity_data.specifics.mutable_web_app()->set_relative_manifest_id(
      RelativeManifestIdPath(kTargetManifestId));

  WebAppSyncBridge& sync_bridge = fake_provider().sync_bridge_unsafe();

  syncer::EntityChangeList entity_changes;
  entity_changes.push_back(syncer::EntityChange::CreateAdd(
      GenerateAppIdFromManifestId(kTargetManifestId), std::move(entity_data)));
  sync_bridge.ApplyIncrementalSyncChanges(
      sync_bridge.CreateMetadataChangeList(), std::move(entity_changes));
  fake_provider().command_manager().AwaitAllCommandsCompleteForTesting();

  proto::InstallState expected_install_state =
      AreAppsLocallyInstalledBySync()
          ? proto::InstallState::INSTALLED_WITH_OS_INTEGRATION
          : proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE;
  auto install_state =
      fake_provider().registrar_unsafe().GetInstallState(target_app_id);
  ASSERT_TRUE(install_state.has_value());
  EXPECT_EQ(install_state, expected_install_state);

  // Update target page state with a new name to verify identity update.
  auto& page_state =
      web_contents_manager().GetOrCreatePageState(kTargetInstallUrl);
  page_state.opt_manifest = page_state.opt_manifest->ToBuilder()
                                .SetName(u"New Target Name")
                                .BuildChecked();

  EXPECT_EQ(ScheduleCommandAndWait(kSourceManifestId, kTargetManifestId,
                                   kTargetInstallUrl),
            InstallMigrateToAppResult::kSuccessAlreadyInstalled);

  EXPECT_EQ(fake_provider()
                .registrar_unsafe()
                .GetAppById(target_app_id)
                ->untranslated_name(),
            "Target App");
  histogram_tester_.ExpectUniqueSample(
      "WebApp.InstallMigrateToApp.Result",
      InstallMigrateToAppResult::kSuccessAlreadyInstalled, 1);
}

TEST_F(InstallMigrateToAppCommandTest, UrlLoadFailure) {
  InstallSourceApp();
  auto& page_state =
      web_contents_manager().GetOrCreatePageState(kTargetInstallUrl);
  page_state.url_load_result =
      webapps::WebAppUrlLoaderResult::kFailedUnknownReason;

  EXPECT_EQ(ScheduleCommandAndWait(kSourceManifestId, kTargetManifestId,
                                   kTargetInstallUrl),
            InstallMigrateToAppResult::kUrlLoadFailed);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.InstallMigrateToApp.Result",
      InstallMigrateToAppResult::kUrlLoadFailed, 1);
}

TEST_F(InstallMigrateToAppCommandTest, ManifestIdMismatch) {
  InstallSourceApp();
  SetupTargetPageState(GURL("https://app.com/wrong-id"), kSourceManifestId.value());

  EXPECT_EQ(ScheduleCommandAndWait(kSourceManifestId, kTargetManifestId,
                                   kTargetInstallUrl),
            InstallMigrateToAppResult::kManifestIdMismatch);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.InstallMigrateToApp.Result",
      InstallMigrateToAppResult::kManifestIdMismatch, 1);
}

TEST_F(InstallMigrateToAppCommandTest, MigrateFromMismatch) {
  InstallSourceApp();
  SetupTargetPageState(kTargetManifestId.value(), GURL("https://app.com/wrong-source"));

  EXPECT_EQ(ScheduleCommandAndWait(kSourceManifestId, kTargetManifestId,
                                   kTargetInstallUrl),
            InstallMigrateToAppResult::kMigrateFromMismatch);
  histogram_tester_.ExpectUniqueSample(
      "WebApp.InstallMigrateToApp.Result",
      InstallMigrateToAppResult::kMigrateFromMismatch, 1);
}

TEST_F(InstallMigrateToAppCommandTest, SuccessInstallSameSiteCrossOrigin) {
  const GURL kSourceUrl = GURL("https://a.app.com/source");
  const webapps::ManifestId kSourceManifestId =
      webapps::ManifestId(GURL("https://a.app.com/source/id"));
  const GURL kTargetUrl = GURL("https://b.app.com/target");
  const webapps::ManifestId kTargetManifestId =
      webapps::ManifestId(GURL("https://b.app.com/target/id"));
  const GURL kTargetInstallUrl = GURL("https://b.app.com/target/install");

  // Install Source App at a.app.com
  auto web_app_install_info =
      WebAppInstallInfo::CreateWithStartUrlForTesting(kSourceUrl);
  web_app_install_info->title = u"Source App";
  web_app_install_info->SetManifestIdAndStartUrl(kSourceManifestId, kSourceUrl);
  test::InstallWebApp(profile(), std::move(web_app_install_info));

  // Setup Target App at b.app.com with migrate_from pointing to a.app.com
  auto& page_state =
      web_contents_manager().GetOrCreatePageState(kTargetInstallUrl);
  page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  page_state.valid_manifest_for_web_app = true;
  page_state.error_code = webapps::InstallableStatusCode::NO_ERROR_DETECTED;

  blink::Manifest::MigrateFrom migrate_from;
  migrate_from.id = kSourceManifestId.value();

  page_state.manifest_url = kTargetUrl;
  page_state.opt_manifest =
      blink::Manifest::Builder(kTargetUrl, kTargetManifestId.value(),
                               blink::Manifest::GetDefaultScope(kTargetUrl))
          .SetName(u"Target App")
          .SetManifestUrl(kTargetUrl)
          .SetMigrateFrom({std::move(migrate_from)})
          .BuildChecked();

  EXPECT_EQ(ScheduleCommandAndWait(kSourceManifestId, kTargetManifestId,
                                   kTargetInstallUrl),
            InstallMigrateToAppResult::kSuccessNewInstall);

  webapps::AppId target_app_id = GenerateAppIdFromManifestId(kTargetManifestId);
  EXPECT_TRUE(fake_provider()
                  .registrar_unsafe()
                  .GetInstallState(target_app_id)
                  .has_value());
  EXPECT_EQ(fake_provider().registrar_unsafe().GetInstallState(target_app_id),
            proto::InstallState::SUGGESTED_FROM_MIGRATION);
}

class InstallMigrateToAppCommandThrottleDisabledTest
    : public InstallMigrateToAppCommandTest {
 public:
  InstallMigrateToAppCommandThrottleDisabledTest() {
    disable_throttle_.InitAndDisableFeature(
        webapps::features::kWebAppSharedWebContentsNavigationThrottle);
  }

 private:
  base::test::ScopedFeatureList disable_throttle_;
};

TEST_F(InstallMigrateToAppCommandThrottleDisabledTest,
       PrimaryPageChangedDuringLockUpgrade) {
  InstallSourceApp();
  webapps::AppId target_app_id = GenerateAppIdFromManifestId(kTargetManifestId);
  SetupTargetPageState(kTargetManifestId.value(), kSourceManifestId.value());

  const GURL kTargetIconUrl("https://victim.example/action?delete=1");
  blink::Manifest::ImageResource icon;
  icon.src = kTargetIconUrl;
  icon.sizes = {{144, 144}};
  icon.purpose = {blink::mojom::ManifestImageResource_Purpose::ANY};
  auto& page_state =
      web_contents_manager().GetOrCreatePageState(kTargetInstallUrl);
  page_state.opt_manifest =
      page_state.opt_manifest->ToBuilder().SetIcons({icon}).BuildChecked();

  bool icon_fetched = false;
  auto& icon_state =
      web_contents_manager().GetOrCreateIconState(kTargetIconUrl);
  icon_state.bitmaps = {gfx::test::CreateBitmap(144, SK_ColorRED)};
  icon_state.on_icon_fetched =
      base::BindLambdaForTesting([&]() { icon_fetched = true; });

  auto app_lock = std::make_unique<AppLock>();
  base::test::TestFuture<void> lock_acquired_future;
  fake_provider().command_manager().lock_manager().AcquireLock(
      AppLockDescription(target_app_id), *app_lock,
      lock_acquired_future.GetCallback(), FROM_HERE);
  ASSERT_TRUE(lock_acquired_future.Wait());

  base::test::TestFuture<void> manifest_fetched_future;
  page_state.on_manifest_fetch = manifest_fetched_future.GetCallback();

  base::test::TestFuture<InstallMigrateToAppResult> result_future;
  fake_provider().scheduler().ScheduleInstallMigrateToApp(
      kSourceManifestId, kTargetManifestId, kTargetInstallUrl,
      result_future.GetCallback());

  ASSERT_TRUE(manifest_fetched_future.Wait());

  // Flush the posted OnManifestFetched task so the command executes through
  // UpgradeAndAcquireLock and parks waiting on `app_lock`.
  base::test::TestFuture<void> flush_future;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_future.GetCallback());
  ASSERT_TRUE(flush_future.Wait());
  EXPECT_TRUE(fake_provider()
                  .command_manager()
                  .lock_manager()
                  .HasQueuedAppLockRequestForTesting(target_app_id));
  EXPECT_FALSE(result_future.IsReady());

  content::WebContents* shared_web_contents =
      fake_provider().command_manager().web_contents_for_testing();
  ASSERT_TRUE(shared_web_contents);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      shared_web_contents, GURL("https://victim.example/landing.html"));

  ASSERT_TRUE(result_future.Wait());
  app_lock.reset();

  EXPECT_EQ(result_future.Get(), InstallMigrateToAppResult::kUserNavigated);
  EXPECT_FALSE(icon_fetched);
  EXPECT_FALSE(fake_provider()
                   .registrar_unsafe()
                   .GetInstallState(target_app_id)
                   .has_value());
  histogram_tester_.ExpectUniqueSample(
      "WebApp.InstallMigrateToApp.Result",
      InstallMigrateToAppResult::kUserNavigated, 1);
}

TEST_F(InstallMigrateToAppCommandThrottleDisabledTest,
       CrossOriginCommittedOriginOnLoadRejected) {
  InstallSourceApp();
  webapps::AppId target_app_id = GenerateAppIdFromManifestId(kTargetManifestId);
  SetupTargetPageState(kTargetManifestId.value(), kSourceManifestId.value());

  const GURL kTargetIconUrl("https://victim.example/action?delete=1");
  blink::Manifest::ImageResource icon;
  icon.src = kTargetIconUrl;
  icon.sizes = {{144, 144}};
  icon.purpose = {blink::mojom::ManifestImageResource_Purpose::ANY};
  auto& page_state =
      web_contents_manager().GetOrCreatePageState(kTargetInstallUrl);
  page_state.opt_manifest =
      page_state.opt_manifest->ToBuilder().SetIcons({icon}).BuildChecked();

  bool manifest_fetched = false;
  page_state.on_manifest_fetch =
      base::BindLambdaForTesting([&]() { manifest_fetched = true; });

  bool icon_fetched = false;
  auto& icon_state =
      web_contents_manager().GetOrCreateIconState(kTargetIconUrl);
  icon_state.bitmaps = {gfx::test::CreateBitmap(144, SK_ColorRED)};
  icon_state.on_icon_fetched =
      base::BindLambdaForTesting([&]() { icon_fetched = true; });

  web_contents_manager().TrackLoadUrlCalls(base::BindLambdaForTesting(
      [&](content::NavigationController::LoadURLParams& load_url_params,
          content::WebContents* web_contents,
          webapps::WebAppUrlLoader::UrlComparison url_comparison) {
        content::NavigationSimulator::NavigateAndCommitFromBrowser(
            web_contents, GURL("https://victim.example/landing.html"));
      }));

  EXPECT_EQ(ScheduleCommandAndWait(kSourceManifestId, kTargetManifestId,
                                   kTargetInstallUrl),
            InstallMigrateToAppResult::kUserNavigated);
  EXPECT_FALSE(manifest_fetched);
  EXPECT_FALSE(icon_fetched);
  EXPECT_FALSE(fake_provider()
                   .registrar_unsafe()
                   .GetInstallState(target_app_id)
                   .has_value());
  histogram_tester_.ExpectUniqueSample(
      "WebApp.InstallMigrateToApp.Result",
      InstallMigrateToAppResult::kUserNavigated, 1);
}

TEST_F(InstallMigrateToAppCommandThrottleDisabledTest,
       PrimaryPageChangedDuringMigrationTargetInstallJob) {
  InstallSourceApp();
  webapps::AppId target_app_id = GenerateAppIdFromManifestId(kTargetManifestId);
  SetupTargetPageState(kTargetManifestId.value(), kSourceManifestId.value());

  const GURL kTargetIconUrl("https://app.com/target/icon.png");
  blink::Manifest::ImageResource icon;
  icon.src = kTargetIconUrl;
  icon.sizes = {{144, 144}};
  icon.purpose = {blink::mojom::ManifestImageResource_Purpose::ANY};
  auto& page_state =
      web_contents_manager().GetOrCreatePageState(kTargetInstallUrl);
  page_state.opt_manifest =
      page_state.opt_manifest->ToBuilder().SetIcons({icon}).BuildChecked();

  base::test::TestFuture<InstallMigrateToAppResult> result_future;
  bool icon_fetched = false;
  auto& icon_state =
      web_contents_manager().GetOrCreateIconState(kTargetIconUrl);
  icon_state.bitmaps = {gfx::test::CreateBitmap(144, SK_ColorRED)};
  icon_state.on_icon_fetched = base::BindLambdaForTesting([&]() {
    icon_fetched = true;
    content::WebContents* shared_web_contents =
        fake_provider().command_manager().web_contents_for_testing();
    ASSERT_TRUE(shared_web_contents);
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        shared_web_contents, GURL("https://victim.example/landing.html"));
    // Because InstallMigrateToAppCommand handed off observation via
    // Observe(nullptr) before starting MigrationTargetInstallJob, this
    // navigation does not complete the command synchronously.
    EXPECT_FALSE(result_future.IsReady());
  });

  fake_provider().scheduler().ScheduleInstallMigrateToApp(
      kSourceManifestId, kTargetManifestId, kTargetInstallUrl,
      result_future.GetCallback());

  ASSERT_TRUE(result_future.Wait());
  EXPECT_TRUE(icon_fetched);
  EXPECT_EQ(result_future.Get(), InstallMigrateToAppResult::kUserNavigated);
  EXPECT_FALSE(fake_provider()
                   .registrar_unsafe()
                   .GetInstallState(target_app_id)
                   .has_value());
  histogram_tester_.ExpectUniqueSample(
      "WebApp.InstallMigrateToApp.Result",
      InstallMigrateToAppResult::kUserNavigated, 1);
}

TEST_F(InstallMigrateToAppCommandTest, UserNavigatedDuringManifestFetch) {
  InstallSourceApp();
  webapps::AppId target_app_id = GenerateAppIdFromManifestId(kTargetManifestId);
  auto& page_state =
      web_contents_manager().GetOrCreatePageState(kTargetInstallUrl);
  page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  page_state.opt_manifest = std::nullopt;
  page_state.valid_manifest_for_web_app = false;
  page_state.error_code = webapps::InstallableStatusCode::USER_NAVIGATED;

  EXPECT_EQ(ScheduleCommandAndWait(kSourceManifestId, kTargetManifestId,
                                   kTargetInstallUrl),
            InstallMigrateToAppResult::kUserNavigated);
  EXPECT_FALSE(fake_provider()
                   .registrar_unsafe()
                   .GetInstallState(target_app_id)
                   .has_value());
  histogram_tester_.ExpectUniqueSample(
      "WebApp.InstallMigrateToApp.Result",
      InstallMigrateToAppResult::kUserNavigated, 1);
}

TEST_F(InstallMigrateToAppCommandTest,
       IneligibleInstallUrlSchemeFailsBeforeLoad) {
  InstallSourceApp();
  int load_url_calls = 0;
  web_contents_manager().TrackLoadUrlCalls(base::BindLambdaForTesting(
      [&](content::NavigationController::LoadURLParams&, content::WebContents*,
          webapps::WebAppUrlLoader::UrlComparison) { ++load_url_calls; }));
  webapps::AppId target_app_id = GenerateAppIdFromManifestId(kTargetManifestId);
  for (const char* url :
       {"filesystem:https://app.com/temporary/install.html",
        "blob:https://app.com/1234", "data:text/html,hello",
        "chrome://password-manager/", "http://example.com:9999999"}) {
    SCOPED_TRACE(url);
    GURL bad_url(url);
    auto& page_state = web_contents_manager().GetOrCreatePageState(bad_url);
    page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
    EXPECT_EQ(
        ScheduleCommandAndWait(kSourceManifestId, kTargetManifestId, bad_url),
        InstallMigrateToAppResult::kUrlLoadFailed);
  }
  EXPECT_EQ(load_url_calls, 0);
  EXPECT_FALSE(fake_provider()
                   .registrar_unsafe()
                   .GetInstallState(target_app_id)
                   .has_value());
  histogram_tester_.ExpectUniqueSample(
      "WebApp.InstallMigrateToApp.Result",
      InstallMigrateToAppResult::kUrlLoadFailed, 5);
}

}  // namespace web_app
