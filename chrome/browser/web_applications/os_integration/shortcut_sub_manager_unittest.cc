// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/web_applications/os_integration/os_integration_manager.h"
#include "chrome/browser/web_applications/proto/web_app_os_integration_state.pb.h"
#include "chrome/browser/web_applications/scheduler/manifest_silent_update_result.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/fake_web_contents_manager.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/test/web_app_test_utils.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_icon_generator.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_install_params.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/common/chrome_features.h"
#include "components/services/app_service/public/cpp/file_handler.h"
#include "components/sync/base/time.h"
#include "components/webapps/browser/install_result_code.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_LINUX)
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut_linux.h"
#endif  // BUILDFLAG(IS_LINUX)

namespace web_app {

using ::testing::Eq;
using ::testing::IsFalse;

namespace {

class ShortcutSubManagerTestBase : public WebAppTest {
 public:
  const GURL kWebAppUrl = GURL("https://example.com/path/index.html");
  const int kTotalIconSizes = 9;

  ShortcutSubManagerTestBase() = default;
  ~ShortcutSubManagerTestBase() override = default;

  void SetUp() override {
    WebAppTest::SetUp();
    auto file_handler_manager =
        std::make_unique<WebAppFileHandlerManager>(profile());
    auto protocol_handler_manager =
        std::make_unique<WebAppProtocolHandlerManager>(profile());
    auto os_integration_manager = std::make_unique<OsIntegrationManager>(
        profile(), std::move(file_handler_manager),
        std::move(protocol_handler_manager));

    fake_provider().SetOsIntegrationManager(std::move(os_integration_manager));
    test::AwaitStartWebAppProviderAndSubsystems(profile());
  }

  void TearDown() override {
    // Blocking required due to file operations in the shortcut override
    // destructor.
    test::UninstallAllWebApps(profile());
    WebAppTest::TearDown();
  }

  webapps::AppId InstallWebAppWithShortcuts(OrderedSizeToBitmap icon_map,
                                            bool skip_trusted_icons = false) {
    std::unique_ptr<WebAppInstallInfo> info =
        WebAppInstallInfo::CreateWithStartUrlForTesting(kWebAppUrl);
    info->title = u"Test App";
    info->user_display_mode = web_app::mojom::UserDisplayMode::kStandalone;
    info->icon_bitmaps.any = icon_map;
    if (!skip_trusted_icons) {
      info->trusted_icon_bitmaps.any = icon_map;
    }
    base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
        result;
    fake_provider().scheduler().InstallFromInfoWithParams(
        std::move(info), /*overwrite_existing_manifest_fields=*/true,
        webapps::WebappInstallSource::EXTERNAL_POLICY, result.GetCallback(),
        WebAppInstallParams());
    bool success = result.Wait();
    EXPECT_TRUE(success);
    if (!success) {
      return webapps::AppId();
    }
    EXPECT_EQ(result.Get<webapps::InstallResultCode>(),
              webapps::InstallResultCode::kSuccessNewInstall);
    return result.Get<webapps::AppId>();
  }

 protected:
  SkBitmap CreateSolidColorIcon(int size, SkColor color) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(size, size);
    bitmap.eraseColor(color);
    return bitmap;
  }
};

class ShortcutSubManagerConfigureTest : public ShortcutSubManagerTestBase {
 public:
  ShortcutSubManagerConfigureTest() = default;
};

TEST_F(ShortcutSubManagerConfigureTest, ConfigureAppInstall) {
  OrderedSizeToBitmap icon_map;
  icon_map[icon_size::k16] = CreateSolidColorIcon(icon_size::k16, SK_ColorBLUE);
  icon_map[icon_size::k24] = CreateSolidColorIcon(icon_size::k24, SK_ColorRED);
  icon_map[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorGREEN);
  icon_map[icon_size::k512] =
      CreateSolidColorIcon(icon_size::k512, SK_ColorYELLOW);
  const webapps::AppId& app_id = InstallWebAppWithShortcuts(icon_map);

  auto state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_TRUE(state.has_value());

  ASSERT_THAT(state.value().shortcut().title(), testing::Eq("Test App"));

  // kTotalIconSizes icons will be added, as this is a policy (trusted) install.
  ASSERT_THAT(state.value().shortcut().icon_data_any_size(),
              testing::Eq(kTotalIconSizes));

  for (const proto::os_state::ShortcutIconData& icon_time_map_data :
       state.value().shortcut().icon_data_any()) {
    ASSERT_THAT(
        syncer::ProtoTimeToTime(icon_time_map_data.timestamp()).is_null(),
        testing::IsFalse());
  }
}

TEST_F(ShortcutSubManagerConfigureTest, FallbackToManifestIconsNoTrusted) {
  OrderedSizeToBitmap icon_map;
  icon_map[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorGREEN);
  icon_map[icon_size::k512] =
      CreateSolidColorIcon(icon_size::k512, SK_ColorYELLOW);
  const webapps::AppId& app_id =
      InstallWebAppWithShortcuts(icon_map, /*skip_trusted_icons=*/true);

  auto state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_TRUE(state.has_value());

  // Instead of the specific trusted icons of 2 sizes being used, the test will
  // use all possible sizes that are used by the manifest icons (AKA
  // `web_app::kSizesToGenerate` + one size of `k512`).
  ASSERT_THAT(state.value().shortcut().title(), testing::Eq("Test App"));
  EXPECT_EQ(7, state.value().shortcut().icon_data_any_size());

  for (const proto::os_state::ShortcutIconData& icon_time_map_data :
       state.value().shortcut().icon_data_any()) {
    ASSERT_THAT(
        syncer::ProtoTimeToTime(icon_time_map_data.timestamp()).is_null(),
        testing::IsFalse());
  }
}

TEST_F(ShortcutSubManagerConfigureTest, ConfigureAppUninstall) {
  OrderedSizeToBitmap icon_map;
  icon_map[icon_size::k16] = CreateSolidColorIcon(icon_size::k16, SK_ColorBLUE);
  icon_map[icon_size::k24] = CreateSolidColorIcon(icon_size::k24, SK_ColorRED);
  icon_map[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorGREEN);
  icon_map[icon_size::k512] =
      CreateSolidColorIcon(icon_size::k512, SK_ColorYELLOW);
  const webapps::AppId& app_id =
      InstallWebAppWithShortcuts(std::move(icon_map));

  test::UninstallAllWebApps(profile());
  auto state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_FALSE(state.has_value());
}

class ShortcutSubManagerExecuteTest : public ShortcutSubManagerTestBase {
 public:
  ShortcutSubManagerExecuteTest() = default;

  bool HasShortcutsOsIntegration() {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
    return true;
#else
    return false;
#endif
  }

  bool HasShortcutsPinnedToTaskBar() {
#if BUILDFLAG(IS_WIN)
    return true;
#else
    return false;
#endif  // BUILDFLAG(IS_WIN)
  }

  SkColor GetShortcutColor(const webapps::AppId& app_id,
                           const std::string& app_name) {
    if (!HasShortcutsOsIntegration()) {
      return SK_ColorTRANSPARENT;
    }

#if BUILDFLAG(IS_WIN)
    std::optional<SkColor> application_menu_icon_color =
        fake_os_integration().GetShortcutIconTopLeftColor(
            profile(), fake_os_integration().application_menu(), app_id,
            app_name);
    if (!application_menu_icon_color) {
      ADD_FAILURE() << "Could not get shortcut icon color";
      return SK_ColorTRANSPARENT;
    }
    return application_menu_icon_color.value();
#elif BUILDFLAG(IS_MAC)
    std::optional<SkColor> icon_color =
        fake_os_integration().GetShortcutIconTopLeftColor(
            profile(), fake_os_integration().chrome_apps_folder(), app_id,
            app_name);
    if (!icon_color) {
      ADD_FAILURE() << "Could not get shortcut icon color";
      return SK_ColorTRANSPARENT;
    }
    return icon_color.value();
#elif BUILDFLAG(IS_LINUX)
    std::optional<SkColor> icon_color =
        fake_os_integration().GetShortcutIconTopLeftColor(
            profile(), fake_os_integration().desktop(), app_id, app_name,
            kLauncherIconSize);
    if (!icon_color) {
      ADD_FAILURE() << "Could not get shortcut icon color";
      return SK_ColorTRANSPARENT;
    }
    return icon_color.value();
#else
    NOTREACHED() << "Shortcuts not supported for other OS";
#endif
  }

  webapps::AppId UpdateInstalledWebAppWithNewIcons(
      OrderedSizeToBitmap updated_icons) {
    auto& manager = static_cast<FakeWebContentsManager&>(
        fake_provider().web_contents_manager());
    manager.SetUrlLoaded(web_contents(), kWebAppUrl);

    // Page state.
    auto& page_state = manager.GetOrCreatePageState(kWebAppUrl);
    page_state.valid_manifest_for_web_app = true;
    page_state.has_service_worker = true;
    page_state.url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
    page_state.error_code = webapps::InstallableStatusCode::NO_ERROR_DETECTED;

    // Create fake manifest.
    std::vector<blink::Manifest::ImageResource> icons;
    for (const auto& [size, bitmap] : updated_icons) {
      blink::Manifest::ImageResource icon;
      icon.src =
          kWebAppUrl.Resolve("icon" + base::NumberToString(size) + ".png");
      icon.sizes.push_back(gfx::Size(size, size));
      icon.purpose.push_back(blink::mojom::ManifestImageResource_Purpose::ANY);
      manager.GetOrCreateIconState(icon.src).bitmaps = {bitmap};
      icons.push_back(std::move(icon));
    }
    page_state.opt_manifest = blink::Manifest::Builder(kWebAppUrl)
                                  .SetName(u"New App")
                                  .SetIcons(std::move(icons))
                                  .BuildChecked();

    base::test::TestFuture<ManifestSilentUpdateCompletionInfo> update_future;
    fake_provider().scheduler().ScheduleManifestSilentUpdate(
        *web_contents(), std::nullopt, update_future.GetCallback());

    EXPECT_TRUE(update_future.Wait());
    EXPECT_TRUE(update_future.Take().result ==
                ManifestSilentUpdateCheckResult::kAppSilentlyUpdated);
    return GenerateAppId(std::nullopt, kWebAppUrl);
  }

  webapps::AppId InstallWebAppNoIntegration(OrderedSizeToBitmap icon_map) {
    std::unique_ptr<WebAppInstallInfo> info =
        WebAppInstallInfo::CreateWithStartUrlForTesting(kWebAppUrl);
    info->title = u"Test App";
    info->user_display_mode = web_app::mojom::UserDisplayMode::kStandalone;
    info->icon_bitmaps.any = icon_map;
    info->trusted_icon_bitmaps.any = icon_map;

    base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
        result;
    // InstallFromInfoNoIntegrationForTesting() does not trigger OS integration.
    fake_provider().scheduler().InstallFromInfoNoIntegrationForTesting(
        std::move(info), /*overwrite_existing_manifest_fields=*/true,
        webapps::WebappInstallSource::EXTERNAL_POLICY, result.GetCallback());
    bool success = result.Wait();
    EXPECT_TRUE(success);
    if (!success) {
      return webapps::AppId();
    }
    EXPECT_EQ(result.Get<webapps::InstallResultCode>(),
              webapps::InstallResultCode::kSuccessNewInstall);
    return result.Get<webapps::AppId>();
  }
};

TEST_F(ShortcutSubManagerExecuteTest, InstallAppVerifyCorrectShortcuts) {
  OrderedSizeToBitmap icon_map;
  icon_map[icon_size::k16] = CreateSolidColorIcon(icon_size::k16, SK_ColorBLUE);
  icon_map[icon_size::k24] = CreateSolidColorIcon(icon_size::k24, SK_ColorRED);
  icon_map[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorGREEN);
  const webapps::AppId& app_id =
      InstallWebAppWithShortcuts(std::move(icon_map));

  auto state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_TRUE(state.has_value());

  if (HasShortcutsOsIntegration()) {
    EXPECT_TRUE(fake_os_integration().IsShortcutCreated(
        profile(), app_id,
        fake_provider().registrar_unsafe().GetAppShortName(app_id)));

    EXPECT_EQ(fake_os_integration().IsAppPinnedToTaskbar(app_id),
              HasShortcutsPinnedToTaskBar());
    // On all desktop platforms, the shortcut icon that is used for the
    // launcher is icon_size::k128, which should be GREEN as per the icon_map
    // being used above.
    EXPECT_THAT(
        GetShortcutColor(
            app_id, fake_provider().registrar_unsafe().GetAppShortName(app_id)),
        testing::Eq(SK_ColorGREEN));
  }
}

TEST_F(ShortcutSubManagerExecuteTest, UpdateAppVerifyCorrectShortcuts) {
  OrderedSizeToBitmap icon_map;
  icon_map[icon_size::k24] = CreateSolidColorIcon(icon_size::k24, SK_ColorRED);
  icon_map[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorYELLOW);
  const webapps::AppId& app_id =
      InstallWebAppWithShortcuts(std::move(icon_map));

  auto state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_TRUE(state.has_value());

  if (HasShortcutsOsIntegration()) {
    EXPECT_TRUE(fake_os_integration().IsShortcutCreated(
        profile(), app_id,
        fake_provider().registrar_unsafe().GetAppShortName(app_id)));
    EXPECT_EQ(fake_os_integration().IsAppPinnedToTaskbar(app_id),
              HasShortcutsPinnedToTaskBar());
    EXPECT_THAT(
        GetShortcutColor(
            app_id, fake_provider().registrar_unsafe().GetAppShortName(app_id)),
        testing::Eq(SK_ColorYELLOW));
  }

  OrderedSizeToBitmap updated_icon_map;
  updated_icon_map[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorBLUE);
  const webapps::AppId& updated_app_id =
      UpdateInstalledWebAppWithNewIcons(std::move(updated_icon_map));
  EXPECT_EQ(updated_app_id, app_id);

  auto updated_state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          updated_app_id);
  ASSERT_TRUE(updated_state.has_value());

  if (HasShortcutsOsIntegration()) {
    // Verify shortcut changes for both name and color.
    EXPECT_TRUE(fake_os_integration().IsShortcutCreated(
        profile(), app_id,
        fake_provider().registrar_unsafe().GetAppShortName(app_id)));
    EXPECT_EQ(fake_os_integration().IsAppPinnedToTaskbar(app_id),
              HasShortcutsPinnedToTaskBar());
    EXPECT_THAT(
        GetShortcutColor(
            app_id, fake_provider().registrar_unsafe().GetAppShortName(app_id)),
        testing::Eq(SK_ColorBLUE));
  }
}

TEST_F(ShortcutSubManagerExecuteTest,
       TwoConsecutiveInstallsUpdateShortcutLocations) {
  // Install an app with icons but no shortcuts.
  OrderedSizeToBitmap icon_map;
  icon_map[icon_size::k24] = CreateSolidColorIcon(icon_size::k24, SK_ColorRED);
  const webapps::AppId& app_id =
      InstallWebAppNoIntegration(std::move(icon_map));

  std::string app_name =
      fake_provider().registrar_unsafe().GetAppShortName(app_id);

  // Call synchronize with empty options to set up the current_states, but
  // without any shortcut locations defined.
  test::SynchronizeOsIntegration(profile(), app_id, SynchronizeOsOptions());

  auto os_integration_state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_TRUE(os_integration_state.has_value());
  EXPECT_FALSE(os_integration_state->has_shortcut());

  if (HasShortcutsOsIntegration()) {
    EXPECT_FALSE(
        fake_os_integration().IsShortcutCreated(profile(), app_id, app_name));
    EXPECT_FALSE(fake_os_integration().IsAppPinnedToTaskbar(app_id));
  }

  // This should trigger the application to become fully installed, but does not
  // create taskbar entries on Windows.
  base::test::TestFuture<void> future;
  fake_provider().scheduler().SetUserDisplayMode(
      app_id, mojom::UserDisplayMode::kStandalone, future.GetCallback());
  ASSERT_TRUE(future.Wait());

  os_integration_state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_TRUE(os_integration_state.has_value());
  EXPECT_TRUE(os_integration_state->has_shortcut());

  if (HasShortcutsOsIntegration()) {
    EXPECT_TRUE(
        fake_os_integration().IsShortcutCreated(profile(), app_id, app_name));
    EXPECT_THAT(
        GetShortcutColor(
            app_id, fake_provider().registrar_unsafe().GetAppShortName(app_id)),
        testing::Eq(SK_ColorRED));
  }

  // Mimic a 2nd installation with updated icons so that the update flow gets
  // triggered.
  OrderedSizeToBitmap new_icons;
  new_icons[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorYELLOW);
  const webapps::AppId& expected_app_id =
      InstallWebAppWithShortcuts(std::move(new_icons));
  ASSERT_EQ(expected_app_id, app_id);

  os_integration_state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          expected_app_id);
  ASSERT_TRUE(os_integration_state.has_value());

  // Shortcuts should be created now.
  if (HasShortcutsOsIntegration()) {
    EXPECT_TRUE(os_integration_state->has_shortcut());
// TODO(crbug.com/339024222): The color doesn't correctly update to yellow on
// windows.
#if !BUILDFLAG(IS_WIN)
    EXPECT_TRUE(fake_os_integration().IsShortcutCreated(
        profile(), expected_app_id,
        fake_provider().registrar_unsafe().GetAppShortName(expected_app_id)));
    EXPECT_THAT(GetShortcutColor(expected_app_id, app_name),
                testing::Eq(SK_ColorYELLOW));
#endif
  }
}

TEST_F(ShortcutSubManagerExecuteTest, UninstallAppRemovesShortcuts) {
  OrderedSizeToBitmap icon_map;
  icon_map[icon_size::k16] =
      CreateSolidColorIcon(icon_size::k16, SK_ColorYELLOW);
  icon_map[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorRED);
  const webapps::AppId& app_id =
      InstallWebAppWithShortcuts(std::move(icon_map));

  auto state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_TRUE(state.has_value());

  if (HasShortcutsOsIntegration()) {
    EXPECT_TRUE(OsIntegrationTestOverrideImpl::Get()->IsShortcutCreated(
        profile(), app_id,
        fake_provider().registrar_unsafe().GetAppShortName(app_id)));
    EXPECT_EQ(fake_os_integration().IsAppPinnedToTaskbar(app_id),
              HasShortcutsPinnedToTaskBar());
    EXPECT_THAT(
        GetShortcutColor(
            app_id, fake_provider().registrar_unsafe().GetAppShortName(app_id)),
        testing::Eq(SK_ColorRED));
  }

  test::UninstallAllWebApps(profile());
  if (HasShortcutsOsIntegration()) {
    EXPECT_FALSE(OsIntegrationTestOverrideImpl::Get()->IsShortcutCreated(
        profile(), app_id,
        fake_provider().registrar_unsafe().GetAppShortName(app_id)));
    EXPECT_FALSE(fake_os_integration().IsAppPinnedToTaskbar(app_id));
  }
}

TEST_F(ShortcutSubManagerExecuteTest, ForceUnregisterAppInRegistry) {
  OrderedSizeToBitmap icon_map;
  icon_map[icon_size::k16] = CreateSolidColorIcon(icon_size::k16, SK_ColorBLUE);
  icon_map[icon_size::k24] = CreateSolidColorIcon(icon_size::k24, SK_ColorRED);
  icon_map[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorGREEN);
  const webapps::AppId& app_id =
      InstallWebAppWithShortcuts(std::move(icon_map));
  const std::string& app_name =
      fake_provider().registrar_unsafe().GetAppShortName(app_id);

  auto state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_TRUE(state.has_value());

  if (HasShortcutsOsIntegration()) {
    EXPECT_TRUE(
        fake_os_integration().IsShortcutCreated(profile(), app_id, app_name));
    EXPECT_EQ(fake_os_integration().IsAppPinnedToTaskbar(app_id),
              HasShortcutsPinnedToTaskBar());
  }

  SynchronizeOsOptions options;
  options.force_unregister_os_integration = true;
  test::SynchronizeOsIntegration(profile(), app_id, options);

  if (HasShortcutsOsIntegration()) {
    ASSERT_FALSE(
        fake_os_integration().IsShortcutCreated(profile(), app_id, app_name));
    EXPECT_FALSE(fake_os_integration().IsAppPinnedToTaskbar(app_id));
  }
}

TEST_F(ShortcutSubManagerExecuteTest, ForceUnregisterAppNotInRegistry) {
  OrderedSizeToBitmap icon_map;
  icon_map[icon_size::k16] = CreateSolidColorIcon(icon_size::k16, SK_ColorBLUE);
  icon_map[icon_size::k24] = CreateSolidColorIcon(icon_size::k24, SK_ColorRED);
  icon_map[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorGREEN);
  const webapps::AppId& app_id =
      InstallWebAppWithShortcuts(std::move(icon_map));
  const std::string& app_name =
      fake_provider().registrar_unsafe().GetAppShortName(app_id);

  auto state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_TRUE(state.has_value());

  if (HasShortcutsOsIntegration()) {
    EXPECT_TRUE(
        fake_os_integration().IsShortcutCreated(profile(), app_id, app_name));
    EXPECT_EQ(fake_os_integration().IsAppPinnedToTaskbar(app_id),
              HasShortcutsPinnedToTaskBar());
  }

  test::UninstallAllWebApps(profile());
  if (HasShortcutsOsIntegration()) {
    EXPECT_FALSE(
        fake_os_integration().IsShortcutCreated(profile(), app_id, app_name));
    EXPECT_FALSE(fake_os_integration().IsAppPinnedToTaskbar(app_id));
  }
  EXPECT_FALSE(
      fake_provider().registrar_unsafe().GetInstallState(app_id).has_value());

  // Force unregister shouldn't change anything.
  SynchronizeOsOptions options;
  options.force_unregister_os_integration = true;
  test::SynchronizeOsIntegration(profile(), app_id, options);
  if (HasShortcutsOsIntegration()) {
    EXPECT_FALSE(
        fake_os_integration().IsShortcutCreated(profile(), app_id, app_name));
    EXPECT_FALSE(fake_os_integration().IsAppPinnedToTaskbar(app_id));
  }
}

TEST_F(ShortcutSubManagerExecuteTest,
       UpdateFileHandlersUpdatesShortcutsOnLinuxAndMac) {
  apps::FileHandler file_handler;
  file_handler.action = GURL("https://example.com/path/open-foo");
  file_handler.display_name = u"Foo opener";
  apps::FileHandler::AcceptEntry accept_entry;
  accept_entry.mime_type = "application/foo";
  accept_entry.file_extensions.insert(".foo");
  file_handler.accept.push_back(accept_entry);

  OrderedSizeToBitmap icon_map;
  icon_map[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorGREEN);

  std::unique_ptr<WebAppInstallInfo> info =
      WebAppInstallInfo::CreateWithStartUrlForTesting(kWebAppUrl);
  info->title = u"Test App";
  info->user_display_mode = web_app::mojom::UserDisplayMode::kStandalone;
  info->icon_bitmaps.any = icon_map;
  info->trusted_icon_bitmaps.any = icon_map;
  info->file_handlers.push_back(file_handler);

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      install_result;
  fake_provider().scheduler().InstallFromInfoWithParams(
      std::move(info), /*overwrite_existing_manifest_fields=*/true,
      webapps::WebappInstallSource::EXTERNAL_POLICY,
      install_result.GetCallback(), WebAppInstallParams());
  ASSERT_TRUE(install_result.Wait());
  EXPECT_EQ(install_result.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kSuccessNewInstall);
  const webapps::AppId app_id = install_result.Get<webapps::AppId>();

  auto state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_TRUE(state.has_value());
  ASSERT_TRUE(state->has_file_handling());

  base::HistogramTester histogram_tester;

  // 1. Disallow file handling so `has_file_handling()` changes from true to
  // false without changing `shortcut()`.
  {
    base::test::TestFuture<void> future;
    fake_provider().scheduler().PersistFileHandlersUserChoice(
        app_id, /*allowed=*/false, future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  state = fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
      app_id);
  ASSERT_TRUE(state.has_value());
  EXPECT_FALSE(state->has_file_handling());

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
  EXPECT_THAT(histogram_tester.GetAllSamples("WebApp.Shortcuts.Update.Result"),
              testing::ElementsAre(base::Bucket(true, 1)));
#else
  EXPECT_THAT(histogram_tester.GetAllSamples("WebApp.Shortcuts.Update.Result"),
              testing::IsEmpty());
#endif

  // 2. Re-enable file handling so `has_file_handling()` changes from false to
  // true.
  {
    base::test::TestFuture<void> future;
    fake_provider().scheduler().PersistFileHandlersUserChoice(
        app_id, /*allowed=*/true, future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  state = fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
      app_id);
  ASSERT_TRUE(state.has_value());
  EXPECT_TRUE(state->has_file_handling());

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
  EXPECT_THAT(histogram_tester.GetAllSamples("WebApp.Shortcuts.Update.Result"),
              testing::ElementsAre(base::Bucket(true, 2)));
#else
  EXPECT_THAT(histogram_tester.GetAllSamples("WebApp.Shortcuts.Update.Result"),
              testing::IsEmpty());
#endif

  // 3. Modify the file handlers in-place so `file_handling()` changes while
  // both `current_state.has_file_handling()` and
  // `desired_state.has_file_handling()` are true and `shortcut()` is unchanged.
  {
    ScopedRegistryUpdate update =
        fake_provider().sync_bridge_unsafe().BeginUpdate();
    WebApp* app_to_update = update->UpdateApp(app_id);
    ASSERT_NE(app_to_update, nullptr);

    apps::FileHandler updated_handler = file_handler;
    updated_handler.accept[0].mime_type = "application/bar";
    updated_handler.accept[0].file_extensions = {".bar"};
    app_to_update->SetFileHandlers({updated_handler});
  }
  test::SynchronizeOsIntegration(profile(), app_id);

  state = fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
      app_id);
  ASSERT_TRUE(state.has_value());
  ASSERT_TRUE(state->has_file_handling());
  ASSERT_EQ(state->file_handling().file_handlers_size(), 1);
  ASSERT_EQ(state->file_handling().file_handlers(0).accept_size(), 1);
  EXPECT_EQ(state->file_handling().file_handlers(0).accept(0).mimetype(),
            "application/bar");

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
  EXPECT_THAT(histogram_tester.GetAllSamples("WebApp.Shortcuts.Update.Result"),
              testing::ElementsAre(base::Bucket(true, 3)));
#else
  EXPECT_THAT(histogram_tester.GetAllSamples("WebApp.Shortcuts.Update.Result"),
              testing::IsEmpty());
#endif
}

#if BUILDFLAG(IS_LINUX)
TEST_F(ShortcutSubManagerExecuteTest,
       ReinstallWithPortalTokenRecreatesVisibleShortcut) {
  OrderedSizeToBitmap icon_map;
  icon_map[icon_size::k128] =
      CreateSolidColorIcon(icon_size::k128, SK_ColorGREEN);
  const webapps::AppId app_id = InstallWebAppWithShortcuts(std::move(icon_map));

  auto state =
      fake_provider().registrar_unsafe().GetAppCurrentOsIntegrationState(
          app_id);
  ASSERT_TRUE(state.has_value());
  ASSERT_TRUE(state->has_shortcut());

  std::string installed_desktop_contents;
  base::ScopedClosureRunner reset_xdg_hook(base::BindOnce(
      &SetLaunchXdgUtilityForTesting, LaunchXdgUtilityForTesting()));
  SetLaunchXdgUtilityForTesting(base::BindLambdaForTesting(
      [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
        if (argv.size() >= 2 && argv[0] == "xdg-desktop-menu" &&
            argv[1] == "install") {
          EXPECT_TRUE(base::ReadFileToString(base::FilePath(argv.back()),
                                             &installed_desktop_contents));
        }
        *exit_code = 0;
        return true;
      }));

  base::HistogramTester histogram_tester;
  SynchronizeOsOptions options;
  options.add_shortcut_to_desktop = true;
  options.portal_token = "portal-token-123";
  test::SynchronizeOsIntegration(profile(), app_id, options);

  EXPECT_THAT(
      histogram_tester.GetAllSamples("WebApp.Shortcuts.Creation.Result"),
      testing::ElementsAre(base::Bucket(0 /* kSuccess */, 1)));
  EXPECT_THAT(histogram_tester.GetAllSamples("WebApp.Shortcuts.Update.Result"),
              testing::IsEmpty());
  EXPECT_FALSE(installed_desktop_contents.empty());
  EXPECT_EQ(installed_desktop_contents.find("NoDisplay=true"),
            std::string::npos);
}
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace
}  // namespace web_app
