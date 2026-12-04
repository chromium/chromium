// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/commands/install_from_sync_command.h"

#include <memory>
#include <optional>
#include <ostream>
#include <utility>

#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/web_applications/locks/web_app_lock_manager.h"
#include "chrome/browser/web_applications/test/fake_os_integration_manager.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/fake_web_contents_manager.h"
#include "chrome/browser/web_applications/test/web_app_icon_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/test/web_app_test_observers.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "chrome/browser/web_applications/web_contents/web_app_data_retriever.h"
#include "components/services/app_service/public/cpp/icon_info.h"
#include "components/webapps/browser/features.h"
#include "components/webapps/browser/install_result_code.h"
#include "components/webapps/browser/installable/installable_logging.h"
#include "components/webapps/browser/installable/installable_manager.h"
#include "components/webapps/common/web_app_id.h"
#include "components/webapps/common/web_page_metadata.mojom.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_observer_test_utils.h"
#include "net/http/http_status_code.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace apps {
// Required for gmock matchers.
void PrintTo(const IconInfo& info, std::ostream* os) {
  *os << info.AsDebugValue().DebugString();
}
}  // namespace apps

namespace web_app {
namespace {

using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::Eq;

class InstallFromSyncTest : public WebAppTest {
 public:
  const int kIconSize = 96;
  const GURL kWebAppStartUrl = GURL("https://example.com/path/index.html");
  const webapps::ManifestId kWebAppManifestId =
      webapps::ManifestId(GURL("https://example.com/path/index.html"));

  const GURL kOtherWebAppStartUrl =
      GURL("https://example.com/path2/index.html");
  const webapps::ManifestId kOtherWebAppManifestId =
      webapps::ManifestId(GURL("https://example.com/path2/index.html"));

  const std::u16string kManifestName = u"Manifest Name";
  const GURL kWebAppManifestUrl =
      GURL("https://example.com/path/manifest.json");
  const GURL kManifestIconUrl =
      GURL("https://example.com/path/manifest_icon.png");
  const SkColor kManifestIconColor = SK_ColorCYAN;

  const std::string kFallbackTitle = "Fallback Title";
  const GURL kFallbackIconUrl =
      GURL("https://example.com/path/fallback_icon.png");
  const SkColor kFallbackIconColor = SK_ColorBLUE;

  const GURL kTrustedIconUrl =
      GURL("https://example.com/path/trusted_icon.png");
  const SkColor kTrustedIconColor = SK_ColorYELLOW;
  const int kTrustedIconSize = 128;

  const std::u16string kDocumentTitle = u"Document Title";
  const GURL kDocumentIconUrl =
      GURL("https://example.com/path/document_icon.png");
  const SkColor kDocumentIconColor = SK_ColorRED;

  InstallFromSyncTest() = default;
  ~InstallFromSyncTest() override = default;

  void SetUp() override {
    WebAppTest::SetUp();
    test::AwaitStartWebAppProviderAndSubsystems(profile());
  }

  void TearDown() override {
    provider()->Shutdown();
    WebAppTest::TearDown();
  }

 protected:
  struct InstallResult {
    bool callback_triggered = false;
    webapps::AppId installed_app_id;
    webapps::InstallResultCode install_code;
    std::optional<webapps::InstallResultCode> install_code_before_fallback;
  };

  // On ChromeOS, even with trusted icons enabled, sync installs always fetch
  // the manifest.
  bool UseFallbackModeForTrustedInstalls() {
#if BUILDFLAG(IS_CHROMEOS)
    return false;
#else
    return true;
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  InstallFromSyncCommand::Params CreateParams(
      webapps::AppId app_id,
      webapps::ManifestId manifest_id,
      GURL start_url,
      std::optional<webapps::ManifestId> migrated_from_manifest_id =
          std::nullopt) {
    // In production, trusted icons are a subset of manifest icons, so mimic
    // that behavior here.
    return InstallFromSyncCommand::Params(
        app_id, manifest_id, start_url, kFallbackTitle,
        start_url.GetWithoutFilename(), /*theme_color=*/std::nullopt,
        mojom::UserDisplayMode::kStandalone,
        /*manifest_icons=*/
        {apps::IconInfo(kFallbackIconUrl, kIconSize)},
        /*trusted_icons=*/
        {apps::IconInfo(kTrustedIconUrl, kTrustedIconSize)},
        migrated_from_manifest_id);
  }

  InstallResult InstallFromSyncAndWait(
      GURL start_url,
      webapps::ManifestId manifest_id,
      std::optional<webapps::ManifestId> migrated_from_manifest_id =
          std::nullopt) {
    const webapps::AppId app_id = GenerateAppIdFromManifestId(manifest_id);
    InstallResult result;
    base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
        future;
    std::unique_ptr<InstallFromSyncCommand> command =
        std::make_unique<InstallFromSyncCommand>(
            profile(),
            CreateParams(app_id, manifest_id, start_url,
                         migrated_from_manifest_id),
            future.GetCallback());
    command->SetFallbackTriggeredForTesting(
        base::BindLambdaForTesting([&](webapps::InstallResultCode code) {
          result.install_code_before_fallback = code;
        }));
    command_manager().ScheduleCommand(std::move(command));
    result.callback_triggered = future.Wait();
    if (!result.callback_triggered) {
      return result;
    }
    result.installed_app_id = future.Get<webapps::AppId>();
    result.install_code = future.Get<webapps::InstallResultCode>();
    return result;
  }

  WebAppProvider* provider() { return WebAppProvider::GetForTest(profile()); }

  WebAppCommandManager& command_manager() {
    return provider()->command_manager();
  }

  WebAppRegistrar& registrar() { return provider()->registrar_unsafe(); }

  FakeWebContentsManager& web_contents_manager() {
    return static_cast<FakeWebContentsManager&>(
        provider()->web_contents_manager());
  }

  blink::Manifest CreateManifest(GURL start_url,
                                 webapps::ManifestId manifest_id,
                                 bool icons) {
    auto builder =
        blink::Manifest::Builder(start_url, manifest_id.value(),
                                 blink::Manifest::GetDefaultScope(start_url));
    builder.SetName(kManifestName);
    if (icons) {
      blink::Manifest::ImageResource primary_icon;
      primary_icon.type = u"image/png";
      primary_icon.sizes.emplace_back(kIconSize, kIconSize);
      primary_icon.purpose.push_back(
          blink::mojom::ManifestImageResource_Purpose::ANY);
      primary_icon.src = GURL(kManifestIconUrl);
      builder.SetIcons({primary_icon});
    }
    return builder.BuildChecked();
  }

  std::u16string GetAppName(const webapps::AppId& app_id) {
    return base::UTF8ToUTF16(registrar().GetAppShortName(app_id));
  }
};

TEST_F(InstallFromSyncTest, MigrationFromSourceApp) {
  const webapps::AppId source_app_id =
      GenerateAppIdFromManifestId(kOtherWebAppManifestId);
  const webapps::AppId target_app_id =
      GenerateAppIdFromManifestId(kWebAppManifestId);

  // Install source app with OS integration (simulated)
  test::InstallWebApp(
      profile(),
      WebAppInstallInfo::CreateWithStartUrlForTesting(kOtherWebAppStartUrl),
      /*overwrite_existing_manifest_fields=*/true,
      webapps::WebappInstallSource::SYNC);
  {
    ScopedRegistryUpdate update =
        provider()->sync_bridge_unsafe().BeginUpdate();
    WebApp* source_app = update->UpdateApp(source_app_id);
    source_app->SetInstallState(
        proto::InstallState::INSTALLED_WITH_OS_INTEGRATION);
  }

  // Setup fake OS integration data
  auto* fake_os_manager =
      provider()->os_integration_manager().AsTestOsIntegrationManager();
  ShortcutLocations locations;
  locations.on_desktop = true;
  locations.in_quick_launch_bar = true;
  fake_os_manager->SetAppExistingShortcuts(kOtherWebAppStartUrl, locations);
  fake_os_manager->SetShortcutInfoForApp(source_app_id,
                                         std::make_unique<ShortcutInfo>());

  // Page setup for target app
  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  fake_page_state.opt_metadata =
      FakeWebContentsManager::CreateMetadataWithIconAndTitle(
          kDocumentTitle, kDocumentIconUrl, kIconSize);
  fake_page_state.opt_manifest =
      CreateManifest(kWebAppStartUrl, kWebAppManifestId, /*icons=*/true);

  // Icons
  web_contents_manager().GetOrCreateIconState(kManifestIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kManifestIconColor)};
  web_contents_manager().GetOrCreateIconState(kTrustedIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kTrustedIconSize, kTrustedIconColor)};

  base::test::TestFuture<const webapps::AppId&, const webapps::AppId&> future;
  WebAppInstallManagerObserverAdapter observer(&provider()->install_manager());
  observer.SetWebAppMigratedDelegate(future.GetRepeatingCallback());

  // Install target app from sync with migration
  InstallResult result = InstallFromSyncAndWait(
      kWebAppStartUrl, kWebAppManifestId, kOtherWebAppManifestId);
  ASSERT_TRUE(result.callback_triggered);
  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall,
            result.install_code);

  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>(), source_app_id);
  EXPECT_EQ(future.Get<1>(), target_app_id);

  // Verify target app installed with OS integration
  EXPECT_EQ(registrar().GetInstallState(target_app_id),
            proto::InstallState::INSTALLED_WITH_OS_INTEGRATION);
}

TEST_F(InstallFromSyncTest, MigrationFromSourceAppNotInstalledLocally) {
  const webapps::AppId source_app_id =
      GenerateAppIdFromManifestId(kOtherWebAppManifestId);
  const webapps::AppId target_app_id =
      GenerateAppIdFromManifestId(kWebAppManifestId);

  // Install source app WITHOUT OS integration (simulated sync suggested app)
  test::InstallWebApp(
      profile(),
      WebAppInstallInfo::CreateWithStartUrlForTesting(kOtherWebAppStartUrl),
      /*overwrite_existing_manifest_fields=*/true,
      webapps::WebappInstallSource::SYNC);
  {
    ScopedRegistryUpdate update =
        provider()->sync_bridge_unsafe().BeginUpdate();
    WebApp* source_app = update->UpdateApp(source_app_id);
    source_app->SetInstallState(
        proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE);
  }

  // Setup page setup for target app
  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  fake_page_state.opt_metadata =
      FakeWebContentsManager::CreateMetadataWithIconAndTitle(
          kDocumentTitle, kDocumentIconUrl, kIconSize);
  fake_page_state.opt_manifest =
      CreateManifest(kWebAppStartUrl, kWebAppManifestId, /*icons=*/true);

  // Icons
  web_contents_manager().GetOrCreateIconState(kManifestIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kManifestIconColor)};
  web_contents_manager().GetOrCreateIconState(kTrustedIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kTrustedIconSize, kTrustedIconColor)};

  // Install target app from sync with migration
  InstallResult result = InstallFromSyncAndWait(
      kWebAppStartUrl, kWebAppManifestId, kOtherWebAppManifestId);
  ASSERT_TRUE(result.callback_triggered);
  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall,
            result.install_code);

  // Verify target app is NOT fully installed (matching source app state)
  // unless AreAppsLocallyInstalledBySync() is true (ChromeOS).
  EXPECT_EQ(registrar().GetInstallState(target_app_id),
            AreAppsLocallyInstalledBySync()
                ? proto::InstallState::INSTALLED_WITH_OS_INTEGRATION
                : proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE);
}

TEST_F(InstallFromSyncTest, SuccessWithManifest) {
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  // Page with manifest.
  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  fake_page_state.opt_metadata =
      FakeWebContentsManager::CreateMetadataWithIconAndTitle(
          kDocumentTitle, kDocumentIconUrl, kIconSize);
  fake_page_state.opt_manifest =
      CreateManifest(kWebAppStartUrl, kWebAppManifestId, /*icons=*/true);

  // Icon state.
  web_contents_manager().GetOrCreateIconState(kManifestIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kManifestIconColor)};
  web_contents_manager().GetOrCreateIconState(kTrustedIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kTrustedIconSize, kTrustedIconColor)};

  InstallResult result =
      InstallFromSyncAndWait(kWebAppStartUrl, kWebAppManifestId);
  ASSERT_TRUE(result.callback_triggered);

  if (UseFallbackModeForTrustedInstalls()) {
    EXPECT_EQ(webapps::InstallResultCode::kFallbackInstallUsingTrustedIcons,
              result.install_code_before_fallback);
  }
  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall,
            result.install_code);
  EXPECT_EQ(result.installed_app_id, app_id);
  EXPECT_EQ(registrar().GetInstallState(app_id),
            AreAppsLocallyInstalledBySync()
                ? proto::InstallState::INSTALLED_WITH_OS_INTEGRATION
                : proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE);

  // Check that the manifest info was installed.
  SkColor icon_color = IconManagerReadAppIconPixel(provider()->icon_manager(),
                                                   app_id, kIconSize);
  if (UseFallbackModeForTrustedInstalls()) {
    EXPECT_THAT(GetAppName(app_id), Eq(base::UTF8ToUTF16(kFallbackTitle)));
    EXPECT_THAT(registrar().GetAppIconInfos(app_id),
                ElementsAre(apps::IconInfo(kFallbackIconUrl, kIconSize)));
    EXPECT_THAT(icon_color, Eq(kTrustedIconColor));
  } else {
    EXPECT_THAT(GetAppName(app_id), Eq(kManifestName));
    EXPECT_THAT(registrar().GetAppIconInfos(app_id),
                ElementsAre(apps::IconInfo(kManifestIconUrl, kIconSize)));
    EXPECT_THAT(icon_color, Eq(kManifestIconColor));
  }
}

TEST_F(InstallFromSyncTest, SuccessWithoutManifest) {
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  // Page without manifest.
  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  fake_page_state.opt_metadata =
      FakeWebContentsManager::CreateMetadataWithIconAndTitle(
          kDocumentTitle, kDocumentIconUrl, kIconSize);

  // Icon state.
  web_contents_manager().GetOrCreateIconState(kDocumentIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kDocumentIconColor)};
  web_contents_manager().GetOrCreateIconState(kTrustedIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kTrustedIconSize, kTrustedIconColor)};

  InstallResult result =
      InstallFromSyncAndWait(kWebAppStartUrl, kWebAppManifestId);
  ASSERT_TRUE(result.callback_triggered);

  if (UseFallbackModeForTrustedInstalls()) {
    EXPECT_EQ(webapps::InstallResultCode::kFallbackInstallUsingTrustedIcons,
              result.install_code_before_fallback);
  }
  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall,
            result.install_code);
  EXPECT_EQ(result.installed_app_id, app_id);
  EXPECT_EQ(registrar().GetInstallState(app_id),
            AreAppsLocallyInstalledBySync()
                ? proto::InstallState::INSTALLED_WITH_OS_INTEGRATION
                : proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE

  );

  // Check that the document & fallback info was installed.
  EXPECT_THAT(registrar().GetAppShortName(app_id), Eq(kFallbackTitle));
  SkColor icon_color = IconManagerReadAppIconPixel(provider()->icon_manager(),
                                                   app_id, kIconSize);
  if (UseFallbackModeForTrustedInstalls()) {
    EXPECT_THAT(registrar().GetAppIconInfos(app_id),
                ElementsAre(apps::IconInfo(kFallbackIconUrl, kIconSize)));
    EXPECT_THAT(icon_color, Eq(kTrustedIconColor));
  } else {
    EXPECT_THAT(registrar().GetAppIconInfos(app_id),
                ElementsAre(apps::IconInfo(kDocumentIconUrl, kIconSize)));
    EXPECT_THAT(icon_color, Eq(kDocumentIconColor));
  }
}

TEST_F(InstallFromSyncTest, SuccessManifestNoIcons) {
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  // Page with manifest, no icons.
  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  fake_page_state.opt_metadata =
      FakeWebContentsManager::CreateMetadataWithIconAndTitle(
          kDocumentTitle, kDocumentIconUrl, kIconSize);
  fake_page_state.opt_manifest =
      CreateManifest(kWebAppStartUrl, kWebAppManifestId, /*icons=*/false);

  // Document icon state.
  web_contents_manager().GetOrCreateIconState(kDocumentIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kDocumentIconColor)};
  web_contents_manager().GetOrCreateIconState(kFallbackIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kFallbackIconColor)};
  web_contents_manager().GetOrCreateIconState(kTrustedIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kTrustedIconSize, kTrustedIconColor)};

  InstallResult result =
      InstallFromSyncAndWait(kWebAppStartUrl, kWebAppManifestId);
  ASSERT_TRUE(result.callback_triggered);

  if (UseFallbackModeForTrustedInstalls()) {
    EXPECT_EQ(webapps::InstallResultCode::kFallbackInstallUsingTrustedIcons,
              result.install_code_before_fallback);
  }
  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall,
            result.install_code);
  EXPECT_EQ(result.installed_app_id, app_id);
  EXPECT_EQ(registrar().GetInstallState(app_id),
            AreAppsLocallyInstalledBySync()
                ? proto::InstallState::INSTALLED_WITH_OS_INTEGRATION
                : proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE

  );

  SkColor icon_color = IconManagerReadAppIconPixel(provider()->icon_manager(),
                                                   app_id, kIconSize);
  if (UseFallbackModeForTrustedInstalls()) {
    EXPECT_THAT(GetAppName(app_id), Eq(base::UTF8ToUTF16(kFallbackTitle)));
    EXPECT_THAT(registrar().GetAppIconInfos(app_id),
                ElementsAre(apps::IconInfo(kFallbackIconUrl, kIconSize)));
    EXPECT_THAT(icon_color, Eq(kTrustedIconColor));
  } else {
    // Check that the manifest was used & document icons were used.
    EXPECT_THAT(GetAppName(app_id), Eq(kManifestName));
    EXPECT_THAT(registrar().GetAppIconInfos(app_id),
                ElementsAre(apps::IconInfo(kDocumentIconUrl, kIconSize)));
    EXPECT_THAT(icon_color, Eq(kDocumentIconColor));
  }
}

TEST_F(InstallFromSyncTest, UrlRedirectUseFallback) {
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  // Page redirects.
  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result =
      webapps::WebAppUrlLoaderResult::kRedirectedUrlLoaded;

  // Fallback icon state.
  web_contents_manager().GetOrCreateIconState(kFallbackIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kFallbackIconColor)};
  if (UseFallbackModeForTrustedInstalls()) {
    web_contents_manager().GetOrCreateIconState(kTrustedIconUrl).bitmaps = {
        gfx::test::CreateBitmap(kTrustedIconSize, kTrustedIconColor)};
  }

  InstallResult result =
      InstallFromSyncAndWait(kWebAppStartUrl, kWebAppManifestId);
  ASSERT_TRUE(result.callback_triggered);

  webapps::InstallResultCode fallback_result_code =
      UseFallbackModeForTrustedInstalls()
          ? webapps::InstallResultCode::kFallbackInstallUsingTrustedIcons
          : webapps::InstallResultCode::kInstallURLRedirected;
  EXPECT_EQ(fallback_result_code, result.install_code_before_fallback.value());
  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall,
            result.install_code);
  EXPECT_EQ(result.installed_app_id, app_id);
  EXPECT_EQ(registrar().GetInstallState(app_id),
            AreAppsLocallyInstalledBySync()
                ? proto::InstallState::INSTALLED_WITH_OS_INTEGRATION
                : proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE
  );

  // Check that the fallback info was installed.
  EXPECT_THAT(registrar().GetAppShortName(app_id), Eq(kFallbackTitle));
  EXPECT_THAT(registrar().GetAppIconInfos(app_id),
              ElementsAre(apps::IconInfo(kFallbackIconUrl, kIconSize)));
  SkColor icon_color = IconManagerReadAppIconPixel(provider()->icon_manager(),
                                                   app_id, kIconSize);
  SkColor expected_icon_color = UseFallbackModeForTrustedInstalls()
                                    ? kTrustedIconColor
                                    : kFallbackIconColor;
  EXPECT_THAT(icon_color, Eq(expected_icon_color));

  // Trusted app icons are also obtained, at least as part of the fallback
  // installation flow.
  EXPECT_THAT(registrar().GetTrustedAppIconsMetadata(app_id),
              ElementsAre(apps::IconInfo(kTrustedIconUrl, kTrustedIconSize)));
}

TEST_F(InstallFromSyncTest, FallbackWebAppInstallInfo) {
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  // Page redirects.
  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  fake_page_state.return_null_info = true;

  // Fallback icon state.
  web_contents_manager().GetOrCreateIconState(kFallbackIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kFallbackIconColor)};

  // Force the test to use the fallback icon since the trusted icons won't
  // exist.
  if (UseFallbackModeForTrustedInstalls()) {
    web_contents_manager().GetOrCreateIconState(kTrustedIconUrl).bitmaps = {
        gfx::test::CreateBitmap(kTrustedIconSize, kTrustedIconColor)};
  }

  InstallResult result =
      InstallFromSyncAndWait(kWebAppStartUrl, kWebAppManifestId);
  ASSERT_TRUE(result.callback_triggered);

  webapps::InstallResultCode fallback_result_code =
      UseFallbackModeForTrustedInstalls()
          ? webapps::InstallResultCode::kFallbackInstallUsingTrustedIcons
          : webapps::InstallResultCode::kGetWebAppInstallInfoFailed;

  ASSERT_TRUE(result.install_code_before_fallback.has_value());
  EXPECT_EQ(fallback_result_code, result.install_code_before_fallback.value());
  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall,
            result.install_code);
  EXPECT_EQ(result.installed_app_id, app_id);
  EXPECT_EQ(registrar().GetInstallState(app_id),
            AreAppsLocallyInstalledBySync()
                ? proto::InstallState::INSTALLED_WITH_OS_INTEGRATION
                : proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE

  );

  // Check that the fallback info was installed.
  EXPECT_THAT(registrar().GetAppShortName(app_id), Eq(kFallbackTitle));
  EXPECT_THAT(registrar().GetAppIconInfos(app_id),
              ElementsAre(apps::IconInfo(kFallbackIconUrl, kIconSize)));
  SkColor icon_color = IconManagerReadAppIconPixel(provider()->icon_manager(),
                                                   app_id, kIconSize);

  SkColor expected_icon_color = UseFallbackModeForTrustedInstalls()
                                    ? kTrustedIconColor
                                    : kFallbackIconColor;
  EXPECT_THAT(icon_color, Eq(expected_icon_color));

  // Trusted app icons are also obtained, at least as part of the fallback
  // installation flow.
  EXPECT_THAT(registrar().GetTrustedAppIconsMetadata(app_id),
              ElementsAre(apps::IconInfo(kTrustedIconUrl, kTrustedIconSize)));
}

TEST_F(InstallFromSyncTest, FallbackManifestIdMismatch) {
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  // Page with manifest.
  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  fake_page_state.opt_metadata =
      FakeWebContentsManager::CreateMetadataWithIconAndTitle(
          kDocumentTitle, kDocumentIconUrl, kIconSize);
  fake_page_state.opt_manifest =
      CreateManifest(kWebAppStartUrl, kOtherWebAppManifestId, /*icons=*/true);

  // Icon state.
  web_contents_manager().GetOrCreateIconState(kDocumentIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kDocumentIconColor)};

  // Force the test to use the document icon when the fallback icon and the
  // trusted icons do not exist.
  if (UseFallbackModeForTrustedInstalls()) {
    web_contents_manager().GetOrCreateIconState(kFallbackIconUrl).bitmaps = {
        gfx::test::CreateBitmap(kIconSize, kFallbackIconColor)};
    web_contents_manager().GetOrCreateIconState(kTrustedIconUrl).bitmaps = {
        gfx::test::CreateBitmap(kTrustedIconSize, kTrustedIconColor)};
  }

  InstallResult result =
      InstallFromSyncAndWait(kWebAppStartUrl, kWebAppManifestId);
  ASSERT_TRUE(result.callback_triggered);

  webapps::InstallResultCode fallback_result_code =
      UseFallbackModeForTrustedInstalls()
          ? webapps::InstallResultCode::kFallbackInstallUsingTrustedIcons
          : webapps::InstallResultCode::kExpectedAppIdCheckFailed;

  ASSERT_TRUE(result.install_code_before_fallback.has_value());
  EXPECT_EQ(fallback_result_code, result.install_code_before_fallback.value());
  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall,
            result.install_code);
  EXPECT_EQ(result.installed_app_id, app_id);
  EXPECT_EQ(registrar().GetInstallState(app_id),
            AreAppsLocallyInstalledBySync()
                ? proto::InstallState::INSTALLED_WITH_OS_INTEGRATION
                : proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE

  );

  // Check that the fallback info was installed.
  EXPECT_THAT(registrar().GetAppShortName(app_id), Eq(kFallbackTitle));

  SkColor icon_color = IconManagerReadAppIconPixel(provider()->icon_manager(),
                                                   app_id, kIconSize);
  if (UseFallbackModeForTrustedInstalls()) {
    EXPECT_THAT(registrar().GetAppIconInfos(app_id),
                ElementsAre(apps::IconInfo(kFallbackIconUrl, kIconSize)));
    EXPECT_THAT(icon_color, Eq(kTrustedIconColor));
  } else {
    EXPECT_THAT(registrar().GetAppIconInfos(app_id),
                ElementsAre(apps::IconInfo(kDocumentIconUrl, kIconSize)));
    EXPECT_THAT(icon_color, Eq(kDocumentIconColor));
  }

  // Trusted app icons are also obtained, at least as part of the fallback
  // installation flow.
  EXPECT_THAT(registrar().GetTrustedAppIconsMetadata(app_id),
              ElementsAre(apps::IconInfo(kTrustedIconUrl, kTrustedIconSize)));
}

TEST_F(InstallFromSyncTest, TwoInstalls) {
  const webapps::AppId app_id1 = GenerateAppIdFromManifestId(kWebAppManifestId);
  const webapps::AppId app_id2 =
      GenerateAppIdFromManifestId(kOtherWebAppManifestId);

  // No need to set up our FakeWebContentsManager state, as the sync
  // installation will succeed even if the network is down.

  base::RunLoop loop1;
  base::RunLoop loop2;
  enum class Event {
    kApp1Installed,
    kNotifyApp1Installed,
    kNotifyApp1InstalledWithHooks,
    kApp2Installed,
    kNotifyApp2Installed,
    kNotifyApp2InstalledWithHooks,
  };

  std::vector<Event> events;
  std::vector<webapps::InstallResultCode> codes;
  WebAppInstallManagerObserverAdapter observer(&provider()->install_manager());
  observer.SetWebAppInstalledDelegate(
      base::BindLambdaForTesting([&](const webapps::AppId& app_id) {
        if (app_id == app_id1) {
          events.push_back(Event::kNotifyApp1Installed);
        } else {
          DCHECK_EQ(app_id, app_id2);
          events.push_back(Event::kNotifyApp2Installed);
        }
      }));
  observer.SetWebAppInstalledWithOsHooksDelegate(
      base::BindLambdaForTesting([&](const webapps::AppId& app_id) {
        if (app_id == app_id1) {
          events.push_back(Event::kNotifyApp1InstalledWithHooks);
        } else {
          DCHECK_EQ(app_id, app_id2);
          events.push_back(Event::kNotifyApp2InstalledWithHooks);
        }
      }));

  std::unique_ptr<InstallFromSyncCommand> command =
      std::make_unique<InstallFromSyncCommand>(
          profile(), CreateParams(app_id1, kWebAppManifestId, kWebAppStartUrl),
          base::BindLambdaForTesting(
              [&](const webapps::AppId& id, webapps::InstallResultCode code) {
                events.push_back(Event::kApp1Installed);
                codes.push_back(code);
                loop1.Quit();
              }));
  command_manager().ScheduleCommand(std::move(command));
  command = std::make_unique<InstallFromSyncCommand>(
      profile(),
      CreateParams(app_id2, kOtherWebAppManifestId, kOtherWebAppStartUrl),
      base::BindLambdaForTesting(
          [&](const webapps::AppId& id, webapps::InstallResultCode code) {
            events.push_back(Event::kApp2Installed);
            codes.push_back(code);
            loop2.Quit();
          }));
  command_manager().ScheduleCommand(std::move(command));
  loop1.Run();
  EXPECT_TRUE(command_manager().web_contents_for_testing());
  loop2.Run();
  content::WebContents* web_contents =
      command_manager().web_contents_for_testing();
  EXPECT_TRUE(web_contents);
  // Wait for web contents to be destroyed.
  content::WebContentsDestroyedWatcher web_contents_obserser(web_contents);
  web_contents_obserser.Wait();
  EXPECT_FALSE(command_manager().web_contents_for_testing());
  EXPECT_EQ(registrar().GetInstallState(app_id1),
            AreAppsLocallyInstalledBySync()
                ? proto::InstallState::INSTALLED_WITH_OS_INTEGRATION
                : proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE

  );
  EXPECT_EQ(registrar().GetInstallState(app_id2),
            AreAppsLocallyInstalledBySync()
                ? proto::InstallState::INSTALLED_WITH_OS_INTEGRATION
                : proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE

  );
  std::vector<Event> expected;
  if (AreAppsLocallyInstalledBySync()) {
    expected = {
        Event::kNotifyApp1Installed,
        Event::kApp1Installed,
        Event::kNotifyApp1InstalledWithHooks,
        Event::kNotifyApp2Installed,
        Event::kApp2Installed,
        Event::kNotifyApp2InstalledWithHooks,
    };
  } else {
    expected = {
        Event::kNotifyApp1Installed,
        Event::kApp1Installed,
        Event::kNotifyApp2Installed,
        Event::kApp2Installed,
    };
  }
  EXPECT_THAT(events, ElementsAreArray(expected));
  EXPECT_THAT(codes,
              ElementsAre(webapps::InstallResultCode::kSuccessNewInstall,
                          webapps::InstallResultCode::kSuccessNewInstall));
}

TEST_F(InstallFromSyncTest, Shutdown) {
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  // Page with manifest, but have the manifest fetch cause the system to shut
  // down.
  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  fake_page_state.opt_metadata =
      FakeWebContentsManager::CreateMetadataWithIconAndTitle(
          kDocumentTitle, kDocumentIconUrl, kIconSize);
  fake_page_state.opt_manifest =
      CreateManifest(kWebAppStartUrl, kWebAppManifestId, /*icons=*/true);
  fake_page_state.on_manifest_fetch =
      base::BindLambdaForTesting([&]() { command_manager().Shutdown(); });

  FakeWebContentsManager::FakeIconState& trusted_icon_state =
      web_contents_manager().GetOrCreateIconState(kTrustedIconUrl);
  trusted_icon_state.bitmaps = {
      gfx::test::CreateBitmap(kTrustedIconSize, kTrustedIconColor)};
  trusted_icon_state.on_icon_fetched =
      base::BindLambdaForTesting([&]() { command_manager().Shutdown(); });

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      future;
  std::unique_ptr<InstallFromSyncCommand> command =
      std::make_unique<InstallFromSyncCommand>(
          profile(), CreateParams(app_id, kWebAppManifestId, kWebAppStartUrl),
          future.GetCallback());
  command_manager().ScheduleCommand(std::move(command));
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kCancelledOnWebAppProviderShuttingDown);
  EXPECT_FALSE(registrar().GetInstallState(app_id).has_value());
}

TEST_F(InstallFromSyncTest, TrustedIconInstallsFromFallback) {
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  // Set the page states so that even if the feature flag is enabled, CrOS can
  // still do a sync install flow by fetching from the manifest.
  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  fake_page_state.opt_metadata =
      FakeWebContentsManager::CreateMetadataWithIconAndTitle(
          kDocumentTitle, kDocumentIconUrl, kIconSize);
  fake_page_state.opt_manifest =
      CreateManifest(kWebAppStartUrl, kWebAppManifestId, /*icons=*/true);

  // Set all icon states.
  web_contents_manager().GetOrCreateIconState(kManifestIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kManifestIconColor)};
  web_contents_manager().GetOrCreateIconState(kFallbackIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kManifestIconColor)};
  web_contents_manager().GetOrCreateIconState(kTrustedIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kTrustedIconSize, kTrustedIconColor)};

  InstallResult result =
      InstallFromSyncAndWait(kWebAppStartUrl, kWebAppManifestId);
  ASSERT_TRUE(result.callback_triggered);

  if (UseFallbackModeForTrustedInstalls()) {
    EXPECT_EQ(webapps::InstallResultCode::kFallbackInstallUsingTrustedIcons,
              result.install_code_before_fallback);
  }
  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall,
            result.install_code);
  EXPECT_EQ(result.installed_app_id, app_id);
  EXPECT_EQ(registrar().GetInstallState(app_id),
            AreAppsLocallyInstalledBySync()
                ? proto::InstallState::INSTALLED_WITH_OS_INTEGRATION
                : proto::InstallState::SUGGESTED_FROM_ANOTHER_DEVICE);

  SkColor icon_color = IconManagerReadAppIconPixel(provider()->icon_manager(),
                                                   app_id, kIconSize);
  if (UseFallbackModeForTrustedInstalls()) {
    EXPECT_THAT(registrar().GetAppShortName(app_id), Eq(kFallbackTitle));
    EXPECT_THAT(registrar().GetAppIconInfos(app_id),
                ElementsAre(apps::IconInfo(kFallbackIconUrl, kIconSize)));
    EXPECT_THAT(registrar().GetTrustedAppIconsMetadata(app_id),
                ElementsAre(apps::IconInfo(kTrustedIconUrl, kTrustedIconSize)));
    EXPECT_THAT(icon_color, Eq(kTrustedIconColor));
  } else {
    // On ChromeOS, sync installs always happen from the manifest provided
    // entries.
    EXPECT_THAT(GetAppName(app_id), Eq(kManifestName));
    EXPECT_THAT(registrar().GetAppIconInfos(app_id),
                ElementsAre(apps::IconInfo(kManifestIconUrl, kIconSize)));
    EXPECT_THAT(registrar().GetTrustedAppIconsMetadata(app_id),
                ElementsAre(apps::IconInfo(kManifestIconUrl, kIconSize)));
    EXPECT_THAT(icon_color, Eq(kManifestIconColor));
  }
}

TEST_F(InstallFromSyncTest, FallbackWithEmptyParamsTitleUsesStartUrl) {
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  // Page redirects so fallback install path is always used.
  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result =
      webapps::WebAppUrlLoaderResult::kRedirectedUrlLoaded;

  web_contents_manager().GetOrCreateIconState(kFallbackIconUrl).bitmaps = {
      gfx::test::CreateBitmap(kIconSize, kFallbackIconColor)};
  if (UseFallbackModeForTrustedInstalls()) {
    web_contents_manager().GetOrCreateIconState(kTrustedIconUrl).bitmaps = {
        gfx::test::CreateBitmap(kTrustedIconSize, kTrustedIconColor)};
  }

  InstallFromSyncCommand::Params params(
      app_id, kWebAppManifestId, kWebAppStartUrl, /*title=*/"",
      kWebAppStartUrl.GetWithoutFilename(), /*theme_color=*/std::nullopt,
      mojom::UserDisplayMode::kStandalone,
      /*manifest_icons=*/{apps::IconInfo(kFallbackIconUrl, kIconSize)},
      /*trusted_icons=*/{apps::IconInfo(kTrustedIconUrl, kTrustedIconSize)},
      /*migrated_from_manifest_id=*/std::nullopt);

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      future;
  command_manager().ScheduleCommand(std::make_unique<InstallFromSyncCommand>(
      profile(), params, future.GetCallback()));
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kSuccessNewInstall);
  EXPECT_EQ(future.Get<webapps::AppId>(), app_id);
  EXPECT_EQ(registrar().GetAppShortName(app_id), kWebAppStartUrl.spec());
}

// `PrepareForLoad()` runs twice on all platforms: once in
// `WebAppCommandManager::StartCommand()` and once in `InstallFallback()`
// (`FakeUrlLoader::LoadUrl()` does not call `PrepareForLoad()`).
class InstallFromSyncFallbackPrepareForLoadTest : public WebAppTest {
 public:
  static constexpr int kIconSize = 96;
  static constexpr int kTrustedIconSize = 128;
  const GURL kWebAppStartUrl = GURL("https://example.com/path/index.html");
  const webapps::ManifestId kWebAppManifestId =
      webapps::ManifestId(GURL("https://example.com/path/index.html"));
  const GURL kFallbackIconUrl =
      GURL("https://example.com/path/fallback_icon.png");
  const GURL kTrustedIconUrl =
      GURL("https://example.com/path/trusted_icon.png");

  void SetUp() override {
    WebAppTest::SetUp();
    test::AwaitStartWebAppProviderAndSubsystems(profile());
  }

  void TearDown() override {
    provider()->Shutdown();
    WebAppTest::TearDown();
  }

 protected:
  WebAppProvider* provider() { return WebAppProvider::GetForTest(profile()); }
  WebAppCommandManager& command_manager() {
    return provider()->command_manager();
  }
  WebAppRegistrar& registrar() { return provider()->registrar_unsafe(); }

  InstallFromSyncCommand::Params CreateParams(const GURL& start_url,
                                              const webapps::ManifestId& id) {
    return InstallFromSyncCommand::Params(
        GenerateAppIdFromManifestId(id), id, start_url, "Fallback Title",
        start_url.GetWithoutFilename(), /*theme_color=*/std::nullopt,
        mojom::UserDisplayMode::kStandalone,
        /*manifest_icons=*/{apps::IconInfo(kFallbackIconUrl, kIconSize)},
        /*trusted_icons=*/{apps::IconInfo(kTrustedIconUrl, kTrustedIconSize)},
        /*migrated_from_manifest_id=*/std::nullopt);
  }
};

class InstallFromSyncFallbackThrottleDisabledTest
    : public InstallFromSyncFallbackPrepareForLoadTest {
 public:
  InstallFromSyncFallbackThrottleDisabledTest() {
    disable_throttle_.InitAndDisableFeature(
        webapps::features::kWebAppSharedWebContentsNavigationThrottle);
  }

 private:
  base::test::ScopedFeatureList disable_throttle_;
};

// Disable the persistent shared-WebContents navigation throttle so
// `NavigationSimulator` can commit explicit `about:blank` pages inside
// `PrepareForLoad()` callbacks.
TEST_F(InstallFromSyncFallbackThrottleDisabledTest,
       InstallFallbackFetchesIconsWhenPrepareForLoadSucceeds) {
  base::HistogramTester histogram_tester;
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  auto& page_state =
      fake_web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  page_state.url_load_result =
      webapps::WebAppUrlLoaderResult::kRedirectedUrlLoaded;

  bool fallback_icon_fetched = false;
  auto& fallback_icon_state =
      fake_web_contents_manager().GetOrCreateIconState(kFallbackIconUrl);
  fallback_icon_state.bitmaps = {
      gfx::test::CreateBitmap(kIconSize, SK_ColorBLUE)};
  fallback_icon_state.on_icon_fetched =
      base::BindLambdaForTesting([&]() { fallback_icon_fetched = true; });

  bool trusted_icon_fetched = false;
  auto& trusted_icon_state =
      fake_web_contents_manager().GetOrCreateIconState(kTrustedIconUrl);
  trusted_icon_state.bitmaps = {
      gfx::test::CreateBitmap(kTrustedIconSize, SK_ColorYELLOW)};
  trusted_icon_state.on_icon_fetched =
      base::BindLambdaForTesting([&]() { trusted_icon_fetched = true; });

  int prepare_for_load_calls = 0;
  fake_web_contents_manager().SetPrepareForLoadCallback(
      base::BindLambdaForTesting([&](content::WebContents* web_contents) {
        ++prepare_for_load_calls;
        if (prepare_for_load_calls == 2) {
          content::NavigationSimulator::NavigateAndCommitFromBrowser(
              web_contents, GURL(url::kAboutBlankURL));
          EXPECT_EQ(web_contents->GetLastCommittedURL(),
                    GURL(url::kAboutBlankURL));
          EXPECT_TRUE(web_contents->GetPrimaryMainFrame()
                          ->GetLastCommittedOrigin()
                          .opaque());
        }
        return webapps::WebAppUrlLoaderResult::kUrlLoaded;
      }));

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      future;
  command_manager().ScheduleCommand(std::make_unique<InstallFromSyncCommand>(
      profile(), CreateParams(kWebAppStartUrl, kWebAppManifestId),
      future.GetCallback()));

  ASSERT_TRUE(future.Wait());
  fake_web_contents_manager().SetPrepareForLoadCallback({});
  EXPECT_EQ(prepare_for_load_calls, 2);
  EXPECT_EQ(future.Get<webapps::AppId>(), app_id);
  EXPECT_EQ(future.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kSuccessNewInstall);
  EXPECT_TRUE(fallback_icon_fetched);
  EXPECT_TRUE(trusted_icon_fetched);
  const WebApp* app = registrar().GetAppById(app_id);
  ASSERT_TRUE(app);
  EXPECT_FALSE(app->is_generated_icon());
  histogram_tester.ExpectUniqueSample("WebApp.Icon.DownloadedResultOnSync",
                                      IconsDownloadedResult::kCompleted, 1);
}

TEST_F(InstallFromSyncFallbackPrepareForLoadTest,
       InstallFallbackAbortsWhenWebContentsDestroyedDuringPrepareForLoad) {
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  auto& page_state =
      fake_web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  page_state.url_load_result =
      webapps::WebAppUrlLoaderResult::kRedirectedUrlLoaded;

  bool icon_fetched = false;
  auto& fallback_icon_state =
      fake_web_contents_manager().GetOrCreateIconState(kFallbackIconUrl);
  fallback_icon_state.bitmaps = {
      gfx::test::CreateBitmap(kIconSize, SK_ColorBLUE)};
  fallback_icon_state.on_icon_fetched =
      base::BindLambdaForTesting([&]() { icon_fetched = true; });
  auto& trusted_icon_state =
      fake_web_contents_manager().GetOrCreateIconState(kTrustedIconUrl);
  trusted_icon_state.bitmaps = {
      gfx::test::CreateBitmap(kTrustedIconSize, SK_ColorYELLOW)};
  trusted_icon_state.on_icon_fetched =
      base::BindLambdaForTesting([&]() { icon_fetched = true; });

  int prepare_for_load_calls = 0;
  fake_web_contents_manager().SetPrepareForLoadCallback(
      base::BindLambdaForTesting([&](content::WebContents*) {
        ++prepare_for_load_calls;
        return prepare_for_load_calls == 1
                   ? webapps::WebAppUrlLoaderResult::kUrlLoaded
                   : webapps::WebAppUrlLoaderResult::
                         kFailedWebContentsDestroyed;
      }));

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      future;
  command_manager().ScheduleCommand(std::make_unique<InstallFromSyncCommand>(
      profile(), CreateParams(kWebAppStartUrl, kWebAppManifestId),
      future.GetCallback()));

  ASSERT_TRUE(future.Wait());
  fake_web_contents_manager().SetPrepareForLoadCallback({});
  EXPECT_EQ(prepare_for_load_calls, 2);
  EXPECT_EQ(future.Get<webapps::AppId>(), app_id);
  EXPECT_EQ(future.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kWebContentsDestroyed);
  EXPECT_FALSE(icon_fetched);
  EXPECT_FALSE(registrar().GetAppById(app_id));
}

TEST_F(InstallFromSyncFallbackPrepareForLoadTest,
       InstallFallbackSkipsGetIconsWhenPrepareForLoadFails) {
  const std::vector<webapps::WebAppUrlLoaderResult> failure_results = {
      webapps::WebAppUrlLoaderResult::kFailedErrorPageLoaded,
      webapps::WebAppUrlLoaderResult::kRedirectedUrlLoaded,
  };

  for (size_t i = 0; i < failure_results.size(); ++i) {
    const webapps::WebAppUrlLoaderResult failure_result = failure_results[i];
    SCOPED_TRACE(base::ToString(failure_result));
    base::HistogramTester histogram_tester;
    const GURL start_url("https://example.com/fallback_" +
                         base::NumberToString(i) + ".html");
    const webapps::ManifestId manifest_id(start_url);
    const webapps::AppId app_id = GenerateAppIdFromManifestId(manifest_id);

    auto& page_state =
        fake_web_contents_manager().GetOrCreatePageState(start_url);
    page_state.url_load_result =
        webapps::WebAppUrlLoaderResult::kRedirectedUrlLoaded;

    bool icon_fetched = false;
    auto& fallback_icon_state =
        fake_web_contents_manager().GetOrCreateIconState(kFallbackIconUrl);
    fallback_icon_state.bitmaps = {
        gfx::test::CreateBitmap(kIconSize, SK_ColorBLUE)};
    fallback_icon_state.on_icon_fetched =
        base::BindLambdaForTesting([&]() { icon_fetched = true; });
    auto& trusted_icon_state =
        fake_web_contents_manager().GetOrCreateIconState(kTrustedIconUrl);
    trusted_icon_state.bitmaps = {
        gfx::test::CreateBitmap(kTrustedIconSize, SK_ColorYELLOW)};
    trusted_icon_state.on_icon_fetched =
        base::BindLambdaForTesting([&]() { icon_fetched = true; });

    int prepare_for_load_calls = 0;
    fake_web_contents_manager().SetPrepareForLoadCallback(
        base::BindLambdaForTesting([&](content::WebContents*) {
          ++prepare_for_load_calls;
          return prepare_for_load_calls == 1
                     ? webapps::WebAppUrlLoaderResult::kUrlLoaded
                     : failure_result;
        }));

    base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
        future;
    command_manager().ScheduleCommand(std::make_unique<InstallFromSyncCommand>(
        profile(), CreateParams(start_url, manifest_id), future.GetCallback()));

    ASSERT_TRUE(future.Wait());
    fake_web_contents_manager().SetPrepareForLoadCallback({});
    fallback_icon_state.on_icon_fetched.Reset();
    trusted_icon_state.on_icon_fetched.Reset();

    EXPECT_EQ(prepare_for_load_calls, 2);
    EXPECT_EQ(future.Get<webapps::AppId>(), app_id);
    EXPECT_EQ(future.Get<webapps::InstallResultCode>(),
              webapps::InstallResultCode::kSuccessNewInstall);
    EXPECT_FALSE(icon_fetched);
    const WebApp* app = registrar().GetAppById(app_id);
    ASSERT_TRUE(app);
    EXPECT_TRUE(app->is_generated_icon());
    histogram_tester.ExpectUniqueSample(
        "WebApp.Icon.DownloadedResultOnSync",
        IconsDownloadedResult::kPrimaryPageChanged, 1);
  }
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(InstallFromSyncTest,
       ManifestIconFetchPrimaryPageChangedFallsBackToAboutBlank) {
  base::HistogramTester histogram_tester;
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  auto& fake_page_state =
      web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  fake_page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  fake_page_state.opt_metadata =
      FakeWebContentsManager::CreateMetadataWithIconAndTitle(
          kDocumentTitle, kDocumentIconUrl, kIconSize);
  fake_page_state.opt_manifest =
      CreateManifest(kWebAppStartUrl, kWebAppManifestId, /*icons=*/true);

  web_contents_manager()
      .GetOrCreateIconState(kManifestIconUrl)
      .trigger_primary_page_changed_if_fetched = true;

  InstallResult result =
      InstallFromSyncAndWait(kWebAppStartUrl, kWebAppManifestId);
  ASSERT_TRUE(result.callback_triggered);
  EXPECT_EQ(result.install_code_before_fallback,
            webapps::InstallResultCode::kCancelledDueToMainFrameNavigation);
  EXPECT_EQ(result.install_code,
            webapps::InstallResultCode::kSuccessNewInstall);
  EXPECT_EQ(result.installed_app_id, app_id);
  EXPECT_THAT(registrar().GetAppShortName(app_id), Eq(kFallbackTitle));
  histogram_tester.ExpectBucketCount("WebApp.Icon.DownloadedResultOnCreate",
                                     IconsDownloadedResult::kPrimaryPageChanged,
                                     1);
}

TEST_F(InstallFromSyncFallbackPrepareForLoadTest,
       WebContentsDestroyedDuringUrlLoadDoesNotTriggerFallback) {
  const webapps::AppId app_id = GenerateAppIdFromManifestId(kWebAppManifestId);

  auto& page_state =
      fake_web_contents_manager().GetOrCreatePageState(kWebAppStartUrl);
  page_state.url_load_result =
      webapps::WebAppUrlLoaderResult::kFailedWebContentsDestroyed;

  int prepare_for_load_calls = 0;
  fake_web_contents_manager().SetPrepareForLoadCallback(
      base::BindLambdaForTesting([&](content::WebContents*) {
        ++prepare_for_load_calls;
        return webapps::WebAppUrlLoaderResult::kUrlLoaded;
      }));

  bool fallback_triggered = false;
  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      future;
  auto command = std::make_unique<InstallFromSyncCommand>(
      profile(), CreateParams(kWebAppStartUrl, kWebAppManifestId),
      future.GetCallback());
  command->SetFallbackTriggeredForTesting(base::BindLambdaForTesting(
      [&](webapps::InstallResultCode) { fallback_triggered = true; }));
  command_manager().ScheduleCommand(std::move(command));

  ASSERT_TRUE(future.Wait());
  fake_web_contents_manager().SetPrepareForLoadCallback({});
  EXPECT_EQ(prepare_for_load_calls, 1);
  EXPECT_FALSE(fallback_triggered);
  EXPECT_EQ(future.Get<webapps::AppId>(), app_id);
  EXPECT_EQ(future.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kWebContentsDestroyed);
  EXPECT_FALSE(registrar().GetAppById(app_id));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace
}  // namespace web_app
