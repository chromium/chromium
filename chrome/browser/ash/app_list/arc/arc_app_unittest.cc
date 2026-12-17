// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ash/constants/ash_paths.h"
#include "ash/constants/ash_switches.h"
#include "ash/public/cpp/app_list/app_list_config.h"
#include "ash/public/cpp/shelf_model.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/numerics/safe_conversions.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/values.h"
#include "chrome/browser/apps/app_service/app_icon/app_icon_decoder.h"
#include "chrome/browser/apps/app_service/app_icon/app_icon_factory.h"
#include "chrome/browser/apps/app_service/app_icon/app_icon_util.h"
#include "chrome/browser/apps/app_service/app_icon/dip_px_util.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/apps/app_service/publishers/arc_apps.h"
#include "chrome/browser/apps/app_service/publishers/arc_apps_factory.h"
#include "chrome/browser/ash/app_list/app_service/app_service_app_icon_loader.h"
#include "chrome/browser/ash/app_list/app_service/app_service_app_item.h"
#include "chrome/browser/ash/app_list/app_service/app_service_app_model_builder.h"
#include "chrome/browser/ash/app_list/arc/arc_app_icon.h"
#include "chrome/browser/ash/app_list/arc/arc_app_launcher.h"
#include "chrome/browser/ash/app_list/arc/arc_app_list_prefs.h"
#include "chrome/browser/ash/app_list/arc/arc_app_list_prefs_factory.h"
#include "chrome/browser/ash/app_list/arc/arc_app_test.h"
#include "chrome/browser/ash/app_list/arc/arc_app_utils.h"
#include "chrome/browser/ash/app_list/arc/arc_fast_app_reinstall_starter.h"
#include "chrome/browser/ash/app_list/arc/arc_package_syncable_service.h"
#include "chrome/browser/ash/app_list/arc/arc_package_syncable_service_factory.h"
#include "chrome/browser/ash/app_list/arc/arc_pai_starter.h"
#include "chrome/browser/ash/app_list/arc/intent.h"
#include "chrome/browser/ash/app_list/arc/mock_arc_app_list_prefs_observer.h"
#include "chrome/browser/ash/app_list/chrome_app_list_item.h"
#include "chrome/browser/ash/app_list/test/fake_app_list_model_updater.h"
#include "chrome/browser/ash/app_list/test/test_app_list_controller_delegate.h"
#include "chrome/browser/ash/arc/arc_optin_uma.h"
#include "chrome/browser/ash/arc/arc_support_host.h"
#include "chrome/browser/ash/arc/arc_util.h"
#include "chrome/browser/ash/arc/session/arc_session_manager.h"
#include "chrome/browser/ash/browser_delegate/browser_controller_impl.h"
#include "chrome/browser/ash/login/session/user_session_manager.h"
#include "chrome/browser/ash/login/users/scoped_account_id_annotator.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/extension_service_test_base.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/ash/shelf/arc_app_shelf_id.h"
#include "chrome/browser/ui/ash/shelf/chrome_shelf_controller.h"
#include "chrome/browser/ui/ash/shelf/shelf_controller_helper.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chromeos/ash/components/login/session/session_termination_manager.h"
#include "chromeos/ash/experiences/arc/app/arc_app_constants.h"
#include "chromeos/ash/experiences/arc/arc_features.h"
#include "chromeos/ash/experiences/arc/arc_prefs.h"
#include "chromeos/ash/experiences/arc/arc_util.h"
#include "chromeos/ash/experiences/arc/metrics/arc_metrics_constants.h"
#include "chromeos/ash/experiences/arc/mojom/app.mojom.h"
#include "chromeos/ash/experiences/arc/mojom/compatibility_mode.mojom.h"
#include "chromeos/ash/experiences/arc/session/arc_service_manager.h"
#include "chromeos/ash/experiences/arc/test/arc_util_test_support.h"
#include "chromeos/ash/experiences/arc/test/fake_app_instance.h"
#include "chromeos/ash/experiences/arc/test/fake_intent_helper_instance.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/services/app_service/public/cpp/app_registry_cache.h"
#include "components/services/app_service/public/cpp/app_service_registry.h"
#include "components/services/app_service/public/cpp/app_types.h"
#include "components/services/app_service/public/cpp/app_update.h"
#include "components/services/app_service/public/cpp/icon_effects.h"
#include "components/services/app_service/public/cpp/icon_types.h"
#include "components/services/app_service/public/cpp/intent.h"
#include "components/services/app_service/public/cpp/intent_util.h"
#include "components/services/app_service/public/cpp/stub_icon_loader.h"
#include "components/session_manager/core/session.h"
#include "components/sync/base/client_tag_hash.h"
#include "components/sync/model/sync_data.h"
#include "components/sync/protocol/arc_package_specifics.pb.h"
#include "components/sync/protocol/entity_specifics.pb.h"
#include "components/sync/service/sync_service_impl.h"
#include "components/sync/test/fake_sync_change_processor.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_system.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest_constants.h"
#include "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/display/test/test_screen.h"
#include "ui/display/types/display_constants.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/image/image_unittest_util.h"

namespace {

constexpr char kTestPackageName[] = "fake.package.name2";
constexpr char kTestPackageName4[] = "fake.package.name4";
constexpr char kFrameworkPackageName[] = "android";

constexpr int kFrameworkNycVersion = 25;
constexpr int kFrameworkPiVersion = 28;

constexpr int kDefaultIconUpdateCount = 1;

void InitAppPosition(ChromeAppListItem* new_item) {
  if (new_item->position().IsValid())
    return;

  new_item->SetChromePosition(new_item->CalculateDefaultPositionForTest());
}

class FakeAppIconLoaderDelegate : public AppIconLoaderDelegate {
 public:
  FakeAppIconLoaderDelegate() = default;
  FakeAppIconLoaderDelegate(const FakeAppIconLoaderDelegate&) = delete;
  FakeAppIconLoaderDelegate& operator=(const FakeAppIconLoaderDelegate&) =
      delete;
  ~FakeAppIconLoaderDelegate() override = default;

  bool ValidateImageIsFullyLoaded(const gfx::ImageSkia& image) {
    if (size_in_dip_ != image.width() || size_in_dip_ != image.height())
      return false;

    const std::vector<ui::ResourceScaleFactor>& scale_factors =
        ui::GetSupportedResourceScaleFactors();
    for (const auto scale_factor : scale_factors) {
      const float scale = ui::GetScaleForResourceScaleFactor(scale_factor);
      if (!image.HasRepresentation(scale))
        return false;

      const gfx::ImageSkiaRep& representation = image.GetRepresentation(scale);
      if (representation.is_null() ||
          representation.pixel_width() !=
              base::ClampCeil(size_in_dip_ * scale) ||
          representation.pixel_height() !=
              base::ClampCeil(size_in_dip_ * scale)) {
        return false;
      }
    }

    return true;
  }

  void OnAppImageUpdated(
      const std::string& app_id,
      const gfx::ImageSkia& image,
      bool is_placeholder_icon,
      const std::optional<gfx::ImageSkia>& badge_image) override {
    app_id_ = app_id;
    image_ = image;

    const std::vector<ui::ResourceScaleFactor>& scale_factors =
        ui::GetSupportedResourceScaleFactors();
    for (const auto scale_factor : scale_factors) {
      // Force the icon to be loaded.
      image_.GetRepresentation(
          ui::GetScaleForResourceScaleFactor(scale_factor));
    }

    images_[app_id] = image;
    ++update_image_count_;
    if (update_image_count_ == expected_update_image_count_ &&
        !icon_updated_callback_.is_null()) {
      std::move(icon_updated_callback_).Run();
    }
    if (icon_loaded_callback_) {
      if (ValidateImageIsFullyLoaded(image))
        app_ids_.erase(app_id);
      if (app_ids_.empty())
        std::move(icon_loaded_callback_).Run();
    }
  }

  void WaitForIconUpdates(size_t expected_updates) {
    if (update_image_count_ == expected_updates)
      return;

    base::RunLoop run_loop;
    expected_update_image_count_ = expected_updates;
    icon_updated_callback_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void WaitForIconLoaded(std::vector<std::string>& app_ids, int size_in_dip) {
    base::RunLoop run_loop;
    for (const auto& app_id : app_ids)
      app_ids_.insert(app_id);
    size_in_dip_ = size_in_dip;
    icon_loaded_callback_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  size_t update_image_count() const { return update_image_count_; }

  const std::string& app_id() const { return app_id_; }

  const gfx::ImageSkia& image() { return image_; }

  std::map<std::string, gfx::ImageSkia>& images() { return images_; }

 private:
  size_t update_image_count_ = 0;
  size_t expected_update_image_count_ = 0;
  std::string app_id_;
  gfx::ImageSkia image_;
  std::map<std::string, gfx::ImageSkia> images_;
  int size_in_dip_;
  std::set<std::string> app_ids_;
  base::OnceClosure icon_updated_callback_;
  base::OnceClosure icon_loaded_callback_;
};



ArcAppIconDescriptor GetAppListIconDescriptor(
    ui::ResourceScaleFactor scale_factor) {
  return ArcAppIconDescriptor(
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      scale_factor);
}

bool IsIconCreated(Profile* profile,
                   ArcAppListPrefs* prefs,
                   const std::string& app_id,
                   int dip_size,
                   ui::ResourceScaleFactor scale_factor) {
  // The AppService saves the adaptive icon with the foreground and background
  // icon files, so we need to check the foreground and background icon files in
  // the AppService directory.
  DCHECK(profile);

  auto foreground_path = apps::GetForegroundIconPath(
      profile->GetPath(), app_id,
      apps_util::ConvertDipToPxForScale(dip_size, scale_factor));
  auto background_path = apps::GetBackgroundIconPath(
      profile->GetPath(), app_id,
      apps_util::ConvertDipToPxForScale(dip_size, scale_factor));
  return apps::IsAdaptiveIcon(foreground_path, background_path);
}

void WaitForIconCreation(Profile* profile,
                         ArcAppListPrefs* prefs,
                         const std::string& app_id,
                         int dip_size,
                         ui::ResourceScaleFactor scale_factor) {
  // Process pending tasks. This performs multiple thread hops, so we need
  // to run it continuously until it is resolved.
  do {
    content::RunAllTasksUntilIdle();
  } while (!IsIconCreated(profile, prefs, app_id, dip_size, scale_factor));
}

void WaitForIconUpdates(Profile* profile,
                        const std::string& app_id,
                        int expected_update_count = kDefaultIconUpdateCount) {
  FakeAppIconLoaderDelegate delegate;
  AppServiceAppIconLoader icon_loader(
      profile,
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      &delegate);

  icon_loader.FetchImage(app_id);
  delegate.WaitForIconUpdates(expected_update_count);
}

void VerifyIcon(const gfx::ImageSkia& src, const gfx::ImageSkia& dst) {
  ASSERT_FALSE(src.isNull());
  ASSERT_FALSE(dst.isNull());

  const std::vector<ui::ResourceScaleFactor>& scale_factors =
      ui::GetSupportedResourceScaleFactors();
  ASSERT_EQ(2U, scale_factors.size());

  for (const auto scale_factor : scale_factors) {
    const float scale = ui::GetScaleForResourceScaleFactor(scale_factor);
    ASSERT_TRUE(src.HasRepresentation(scale));
    ASSERT_TRUE(dst.HasRepresentation(scale));
    ASSERT_TRUE(
        gfx::test::AreBitmapsEqual(src.GetRepresentation(scale).GetBitmap(),
                                   dst.GetRepresentation(scale).GetBitmap()));
  }
}

enum class ArcState {
  // By default, ARC is non-persistent and Play Store is unmanaged.
  ARC_PLAY_STORE_UNMANAGED,
  // ARC is non-persistent and Play Store is managed and enabled.
  ARC_PLAY_STORE_MANAGED_AND_ENABLED,
  // ARC is non-persistent and Play Store is managed and disabled.
  ARC_PLAY_STORE_MANAGED_AND_DISABLED,
  // ARC is persistent but without Play Store UI support.
  ARC_WITHOUT_PLAY_STORE,
};

constexpr ArcState kManagedArcStates[] = {
    ArcState::ARC_PLAY_STORE_MANAGED_AND_ENABLED,
    ArcState::ARC_PLAY_STORE_MANAGED_AND_DISABLED,
};

constexpr ArcState kUnmanagedArcStates[] = {
    ArcState::ARC_PLAY_STORE_UNMANAGED,
    ArcState::ARC_WITHOUT_PLAY_STORE,
};

void OnPaiStartedCallback(bool* started_flag) {
  *started_flag = true;
}

int GetAppListIconDimensionForScaleFactor(
    ui::ResourceScaleFactor scale_factor) {
  switch (scale_factor) {
    case ui::k100Percent:
      return ash::SharedAppListConfig::instance().default_grid_icon_dimension();
    case ui::k200Percent:
      return ash::SharedAppListConfig::instance()
                 .default_grid_icon_dimension() *
             2;
    default:
      NOTREACHED();
  }
}

ArcAppListPrefs::AppInfo GetAppInfoExpectation(const arc::mojom::AppInfo& app,
                                               bool launchable) {
  return ArcAppListPrefs::AppInfo(
      app.name, app.package_name, app.activity, std::string() /* intent_uri */,
      std::string() /* icon_resource_id */, app.version_name,
      base::Time() /* last_launch_time */, base::Time() /* install_time */,
      app.sticky, app.notifications_enabled,
      arc::mojom::ArcResizeLockState::UNDEFINED,
      true /* resize_lock_needs_confirmation */,
      ArcAppListPrefs::WindowLayout(), true /* ready */, false /* suspended */,
      launchable /* show_in_launcher*/, false /* shortcut */, launchable,
      false /* need_fixup */, std::nullopt /* app_size */,
      std::nullopt /* data_size */, app.app_category);
}

MATCHER_P(ArcPackageInfoIs, package, "") {
  return arg.Equals(*package);
}

// For testing purposes, we want to pretend there are only ARC apps on the
// system. This method removes the others.
void RemoveNonArcApps(Profile* profile,
                      FakeAppListModelUpdater* model_updater) {
  apps::AppServiceProxy* proxy =
      apps::AppServiceProxyFactory::GetForProfile(profile);
  proxy->AppRegistryCache().ForEachApp(
      [&model_updater](const apps::AppUpdate& update) {
        if (update.AppType() != apps::AppType::kArc) {
          model_updater->RemoveItem(update.AppId(), /*is_uninstall=*/true);
        }
      });
  base::RunLoop().RunUntilIdle();
}

// Remove all ARC apps.
void RemoveArcApps(Profile* profile, FakeAppListModelUpdater* model_updater) {
  apps::AppServiceProxyFactory::GetForProfile(profile)
      ->AppRegistryCache()
      .ForEachApp([&model_updater](const apps::AppUpdate& update) {
        if (update.AppType() == apps::AppType::kArc) {
          model_updater->RemoveItem(update.AppId(), /*is_uninstall=*/true);
        }
      });
  base::RunLoop().RunUntilIdle();
}

}  // namespace

class ArcAppModelBuilderTest : public extensions::ExtensionServiceTestBase,
                               public ::testing::WithParamInterface<ArcState> {
 public:
  ArcAppModelBuilderTest() = default;
  ArcAppModelBuilderTest(const ArcAppModelBuilderTest&) = delete;
  ArcAppModelBuilderTest& operator=(const ArcAppModelBuilderTest&) = delete;
  ~ArcAppModelBuilderTest() override = default;

  void SetUp() override {
    TestingBrowserProcess::GetGlobal()->SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());

    if (GetArcState() == ArcState::ARC_WITHOUT_PLAY_STORE) {
      arc::SetArcAlwaysStartWithoutPlayStoreForTesting();
    }

    browser_controller_.emplace();
    model_ = std::make_unique<ash::ShelfModel>();

    user_session_manager_ = std::make_unique<ash::UserSessionManager>(
        TestingBrowserProcess::GetGlobal()->local_state(),
        TestingBrowserProcess::GetGlobal()
            ->GetFeatures()
            ->application_locale_storage(),
        TestingBrowserProcess::GetGlobal()->shared_url_loader_factory(),
        TestingBrowserProcess::GetGlobal()
            ->platform_part()
            ->browser_policy_connector_ash(),
        TestingBrowserProcess::GetGlobal()
            ->platform_part()
            ->component_manager_ash());

    arc_app_test_.set_initialize_real_intent_helper_bridge(true);
    arc_app_test_.PreProfileSetUp();

    extensions::ExtensionServiceTestBase::SetUp();
    {
      ash::ScopedAccountIdAnnotator annotator(
          testing_profile_manager()->profile_manager(),
          session_manager::SessionManager::Get()
              ->GetPrimarySession()
              ->account_id());
      InitializeExtensionService(ExtensionServiceInitParams());
    }
    service()->Init();

    OnBeforeArcTestSetup();

    arc_app_test_.PostProfileSetUp(profile());

    web_app::FakeWebAppProvider::Get(profile())->Start();
    CreateBuilder();

    CreateShelfController();

    // Validating decoded content does not fit well for unit tests.
    ArcAppIcon::DisableSafeDecodingForTesting();
  }

  void TearDown() override {
    user_session_manager_->Shutdown();
    shelf_controller_.reset();
    model_.reset();
    arc_app_test_.PreProfileTearDown();
    ResetBuilder();
    extensions::ExtensionServiceTestBase::TearDown();
    arc_app_test_.PostProfileTearDown();
    user_session_manager_.reset();
    browser_controller_.reset();

    TestingBrowserProcess::GetGlobal()->SetSharedURLLoaderFactory(nullptr);
  }

  ArcState GetArcState() const { return GetParam(); }

  ChromeShelfController* CreateShelfController() {
    shelf_controller_ =
        std::make_unique<ChromeShelfController>(profile(), model_.get());
    shelf_controller_->SetProfileForTest(profile());
    shelf_controller_->SetShelfControllerHelperForTest(
        std::make_unique<ShelfControllerHelper>(profile()));
    shelf_controller_->Init();
    return shelf_controller_.get();
  }

 protected:
  // Notifies that initial preparation is done, profile is ready and it is time
  // to initialize ARC subsystem.
  virtual void OnBeforeArcTestSetup() {}

  // Creates a new builder, destroying any existing one.
  void CreateBuilder() {
    ResetBuilder();  // Destroy any existing builder in the correct order.

    model_updater_ = std::make_unique<FakeAppListModelUpdater>(
        /*profile=*/nullptr, /*reorder_delegate=*/nullptr);
    controller_ = std::make_unique<test::TestAppListControllerDelegate>();
    builder_ = std::make_unique<AppServiceAppModelBuilder>(
        controller_.get(),
        &apps::AppServiceProxyFactory::GetForProfile(profile())
             ->AppRegistryCache());
    scoped_callback_ = std::make_unique<
        AppServiceAppModelBuilder::ScopedAppPositionInitCallbackForTest>(
        builder_.get(), base::BindRepeating(&InitAppPosition));
    builder_->Initialize(nullptr, profile(), model_updater_.get());
    RemoveNonArcApps(profile(), model_updater_.get());
  }

  void ResetBuilder() {
    scoped_callback_.reset();
    builder_.reset();
    controller_.reset();
    model_updater_.reset();
  }

  size_t GetArcItemCount() const {
    size_t arc_count = 0;
    const size_t count = model_updater_->ItemCount();
    for (size_t i = 0; i < count; ++i) {
      ChromeAppListItem* item = model_updater_->ItemAtForTest(i);
      if (item->GetItemType() == AppServiceAppItem::kItemType) {
        ++arc_count;
      }
    }
    return arc_count;
  }

  AppServiceAppItem* GetArcItem(size_t index) const {
    size_t arc_count = 0;
    const size_t count = model_updater_->ItemCount();
    AppServiceAppItem* arc_item = nullptr;
    for (size_t i = 0; i < count; ++i) {
      ChromeAppListItem* item = model_updater_->ItemAtForTest(i);
      if (item->GetItemType() == AppServiceAppItem::kItemType) {
        if (arc_count++ == index) {
          arc_item = static_cast<AppServiceAppItem*>(item);
          break;
        }
      }
    }
    EXPECT_NE(nullptr, arc_item);
    return arc_item;
  }

  AppServiceAppItem* FindArcItem(const std::string& id) const {
    const size_t count = GetArcItemCount();
    AppServiceAppItem* found_item = nullptr;
    for (size_t i = 0; i < count; ++i) {
      AppServiceAppItem* item = GetArcItem(i);
      if (item && item->id() == id) {
        DCHECK(!found_item);
        found_item = item;
      }
    }
    return found_item;
  }

  // Validate that prefs and model have right content.
  void ValidateHaveApps(const std::vector<arc::mojom::AppInfoPtr>& apps) {
    ValidateHaveAppsAndShortcuts(apps, std::vector<arc::mojom::ShortcutInfo>());
  }

  void ValidateHaveShortcuts(
      const std::vector<arc::mojom::ShortcutInfo>& shortcuts) {
    ValidateHaveAppsAndShortcuts(std::vector<arc::mojom::AppInfoPtr>(),
                                 shortcuts);
  }

  void ValidateHaveAppsAndShortcuts(
      const std::vector<arc::mojom::AppInfoPtr>& apps,
      const std::vector<arc::mojom::ShortcutInfo>& shortcuts) {
    ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
    ASSERT_NE(nullptr, prefs);
    const std::vector<std::string> ids = prefs->GetAppIds();
    ASSERT_EQ(apps.size() + shortcuts.size(), ids.size());
    ASSERT_EQ(apps.size() + shortcuts.size(), GetArcItemCount());
    // In principle, order of items is not defined.
    for (const auto& app : apps) {
      const std::string id = ArcAppTest::GetAppId(*app);
      EXPECT_TRUE(std::ranges::contains(ids, id));
      std::unique_ptr<ArcAppListPrefs::AppInfo> app_info = prefs->GetApp(id);
      ASSERT_NE(nullptr, app_info.get());
      EXPECT_EQ(app->name, app_info->name);
      EXPECT_EQ(app->package_name, app_info->package_name);
      EXPECT_EQ(app->activity, app_info->activity);

      const AppServiceAppItem* app_item = FindArcItem(id);
      ASSERT_NE(nullptr, app_item);
      EXPECT_EQ(app->name, app_item->name());
    }

    for (auto& shortcut : shortcuts) {
      const std::string id = ArcAppTest::GetAppId(shortcut);
      EXPECT_TRUE(std::ranges::contains(ids, id));
      std::unique_ptr<ArcAppListPrefs::AppInfo> app_info = prefs->GetApp(id);
      ASSERT_NE(nullptr, app_info.get());
      EXPECT_EQ(shortcut.name, app_info->name);
      EXPECT_EQ(shortcut.package_name, app_info->package_name);
      EXPECT_EQ(shortcut.intent_uri, app_info->intent_uri);

      const AppServiceAppItem* app_item = FindArcItem(id);
      ASSERT_NE(nullptr, app_item);
      EXPECT_EQ(shortcut.name, app_item->name());
    }
  }

  // Validate that prefs have right packages.
  void ValidateHavePackages(
      const std::vector<arc::mojom::ArcPackageInfoPtr>& packages) {
    ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
    ASSERT_NE(nullptr, prefs);
    const std::vector<std::string> pref_packages =
        prefs->GetPackagesFromPrefs();
    ASSERT_EQ(packages.size(), pref_packages.size());
    for (const auto& package : packages) {
      const std::string& package_name = package->package_name;
      std::unique_ptr<ArcAppListPrefs::PackageInfo> package_info =
          prefs->GetPackage(package_name);
      ASSERT_NE(nullptr, package_info.get());
      EXPECT_EQ(package->last_backup_android_id,
                package_info->last_backup_android_id);
      EXPECT_EQ(package->last_backup_time, package_info->last_backup_time);
      EXPECT_EQ(package->sync, package_info->should_sync);
      EXPECT_EQ(package->vpn_provider, package_info->vpn_provider);
      EXPECT_EQ(package->preinstalled, package_info->preinstalled);
      EXPECT_EQ(package->game_controls_opt_out,
                package_info->game_controls_opt_out);
      EXPECT_EQ(package->permission_states, package_info->permissions);
      EXPECT_EQ(package->web_app_info.is_null(),
                package_info->web_app_info.is_null());
      if (!package->web_app_info.is_null() &&
          !package_info->web_app_info.is_null()) {
        EXPECT_EQ(package->web_app_info->title,
                  package_info->web_app_info->title);
        EXPECT_EQ(package->web_app_info->start_url,
                  package_info->web_app_info->start_url);
        EXPECT_EQ(package->web_app_info->scope_url,
                  package_info->web_app_info->scope_url);
        EXPECT_EQ(package->web_app_info->theme_color,
                  package_info->web_app_info->theme_color);
        EXPECT_EQ(package->web_app_info->is_web_only_twa,
                  package_info->web_app_info->is_web_only_twa);
        EXPECT_EQ(package->web_app_info->certificate_sha256_fingerprint,
                  package_info->web_app_info->certificate_sha256_fingerprint);
      }
      EXPECT_EQ(package->locale_info.is_null(),
                package_info->locale_info.is_null());
      if (!package->locale_info.is_null() &&
          !package_info->locale_info.is_null()) {
        EXPECT_EQ(package->locale_info->supported_locales,
                  package_info->locale_info->supported_locales);
        EXPECT_EQ(package->locale_info->selected_locale,
                  package_info->locale_info->selected_locale);
      }
    }
  }

  // Validate that requested apps have required ready state and other apps have
  // opposite state.
  void ValidateAppReadyState(const std::vector<arc::mojom::AppInfoPtr>& apps,
                             bool ready) {
    ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
    ASSERT_NE(nullptr, prefs);

    std::vector<std::string> ids = prefs->GetAppIds();
    EXPECT_EQ(ids.size(), GetArcItemCount());

    // Process requested apps.
    for (auto& app : apps) {
      const std::string id = ArcAppTest::GetAppId(*app);
      std::vector<std::string>::iterator it_id = std::ranges::find(ids, id);
      ASSERT_NE(it_id, ids.end());
      ids.erase(it_id);

      std::unique_ptr<ArcAppListPrefs::AppInfo> app_info = prefs->GetApp(id);
      ASSERT_NE(nullptr, app_info.get());
      EXPECT_EQ(ready, app_info->ready);
    }

    // Process the rest of the apps.
    for (auto& id : ids) {
      std::unique_ptr<ArcAppListPrefs::AppInfo> app_info = prefs->GetApp(id);
      ASSERT_NE(nullptr, app_info.get());
      EXPECT_NE(ready, app_info->ready);
    }
  }

  // Validate that requested shortcuts have required ready state
  void ValidateShortcutReadyState(
      const std::vector<arc::mojom::ShortcutInfo>& shortcuts,
      bool ready) {
    ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
    ASSERT_NE(nullptr, prefs);
    std::vector<std::string> ids = prefs->GetAppIds();
    EXPECT_EQ(ids.size(), GetArcItemCount());

    // Process requested apps.
    for (auto& shortcut : shortcuts) {
      const std::string id = ArcAppTest::GetAppId(shortcut);
      std::vector<std::string>::iterator it_id = std::ranges::find(ids, id);
      ASSERT_NE(it_id, ids.end());
      ids.erase(it_id);

      std::unique_ptr<ArcAppListPrefs::AppInfo> app_info = prefs->GetApp(id);
      ASSERT_NE(nullptr, app_info.get());
      EXPECT_EQ(ready, app_info->ready);
    }
  }

  // Validates that provided image is acceptable as ARC app icon.
  void ValidateIcon(const gfx::ImageSkia& image, int icon_dimension) {
    EXPECT_EQ(icon_dimension, image.width());
    EXPECT_EQ(icon_dimension, image.height());

    const std::vector<ui::ResourceScaleFactor>& scale_factors =
        ui::GetSupportedResourceScaleFactors();
    for (const auto scale_factor : scale_factors) {
      const float scale = ui::GetScaleForResourceScaleFactor(scale_factor);
      EXPECT_TRUE(image.HasRepresentation(scale));
      const gfx::ImageSkiaRep& representation = image.GetRepresentation(scale);
      EXPECT_FALSE(representation.is_null());
      EXPECT_EQ(base::ClampCeil(icon_dimension * scale),
                representation.pixel_width());
      EXPECT_EQ(base::ClampCeil(icon_dimension * scale),
                representation.pixel_height());
    }
  }

  // Removes icon request record and allowd re-sending icon request.
  void MaybeRemoveIconRequestRecord(const std::string& app_id) {
    ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
    ASSERT_NE(nullptr, prefs);

    prefs->MaybeRemoveIconRequestRecord(app_id);
  }

  arc::mojom::ArcPackageInfoPtr CreatePackage(const std::string& package_name) {
    return CreatePackageWithVersion(package_name, 1 /* package_version */);
  }

  arc::mojom::ArcPackageInfoPtr CreatePackageWithVersion(
      const std::string& package_name,
      int package_version) {
    base::flat_map<arc::mojom::AppPermission, arc::mojom::PermissionStatePtr>
        permissions;
    permissions.emplace(arc::mojom::AppPermission::CAMERA,
                        arc::mojom::PermissionState::New(false /* granted */,
                                                         false /* managed */));
    permissions.emplace(arc::mojom::AppPermission::LOCATION,
                        arc::mojom::PermissionState::New(true /* granted */,
                                                         false /* managed */));
    return arc::mojom::ArcPackageInfo::New(
        package_name, package_version, 1 /* last_backup_android_id */,
        1 /* last_backup_time */, true /* sync */, false /* system */,
        false /* vpn_provider */, nullptr /* web_app_info */, std::nullopt,
        std::move(permissions) /* permission states */);
  }

  void AddPackage(const arc::mojom::ArcPackageInfoPtr& package) {
    arc_app_test_.AddPackage(package->Clone());
    app_instance()->SendPackageAdded(package->Clone());
  }

  void UpdateTestPackage(const arc::mojom::ArcPackageInfoPtr& package) {
    arc_app_test_.UpdatePackage(package->Clone());
  }

  void UpdatePackage(const arc::mojom::ArcPackageInfoPtr& package) {
    arc_app_test_.UpdatePackage(package->Clone());
    app_instance()->SendPackageModified(package->Clone());
  }

  void RemovePackage(const std::string& package_name) {
    arc_app_test_.RemovePackage(package_name);
    app_instance()->SendPackageUninstalled(package_name);
  }

  void SendRefreshAppList(const std::vector<arc::mojom::AppInfoPtr>& apps) {
    app_instance()->SendRefreshAppList(apps);
  }

  void SendInstallShortcuts(
      const std::vector<arc::mojom::ShortcutInfo>& shortcuts) {
    app_instance()->SendInstallShortcuts(shortcuts);
  }

  void SendInstallShortcut(const arc::mojom::ShortcutInfo& shortcut) {
    app_instance()->SendInstallShortcut(shortcut);
  }

  void SendInstallationStarted(const std::string& package_name) {
    app_instance()->SendInstallationStarted(package_name);
  }

  void SendInstallationFinished(const std::string& package_name, bool success) {
    app_instance()->SendInstallationFinished(package_name, success);
  }

  void SendUninstallShortcut(const std::string& package_name,
                             const std::string& intent_uri) {
    app_instance()->SendUninstallShortcut(package_name, intent_uri);
  }

  void SendPackageUninstalled(const std::string& package_name) {
    app_instance()->SendPackageUninstalled(package_name);
  }

  void SendPackageAppListRefreshed(
      const std::string& package_name,
      const std::vector<arc::mojom::AppInfoPtr>& apps) {
    app_instance()->SendPackageAppListRefreshed(package_name, apps);
  }

  void SetArcPlayStoreEnabledForProfile(Profile* profile, bool enabled) {
    arc::SetArcPlayStoreEnabledForProfile(profile, enabled);
    if (!enabled && GetArcState() != ArcState::ARC_WITHOUT_PLAY_STORE) {
      // Wait for the asynchronous ArcAppListPrefs::RemoveAllAppsAndPackages to
      // be called.
      base::RunLoop run_loop;
      ArcAppListPrefs::Get(profile)->SetRemoveAllCallbackForTesting(
          run_loop.QuitClosure());
      run_loop.Run();
    }
  }

  void SimulateDefaultAppAvailabilityTimeoutForTesting(ArcAppListPrefs* prefs) {
    prefs->SimulateDefaultAppAvailabilityTimeoutForTesting();
  }

  AppListControllerDelegate* controller() { return controller_.get(); }

  ArcAppTest* arc_app_test() { return &arc_app_test_; }

  const std::vector<arc::mojom::AppInfoPtr>& fake_apps() const {
    return arc_app_test_.fake_apps();
  }

  const std::vector<arc::mojom::AppInfoPtr>& fake_default_apps() const {
    return arc_app_test_.fake_default_apps();
  }

  const std::vector<arc::mojom::ArcPackageInfoPtr>& fake_packages() const {
    return arc_app_test_.fake_packages();
  }

  const std::vector<arc::mojom::ShortcutInfo>& fake_shortcuts() const {
    return arc_app_test_.fake_shortcuts();
  }

  arc::FakeAppInstance* app_instance() { return arc_app_test_.app_instance(); }

  arc::FakeIntentHelperInstance* intent_helper_instance() {
    return arc_app_test_.intent_helper_instance();
  }

  FakeAppListModelUpdater* model_updater() { return model_updater_.get(); }

 private:
  network::TestURLLoaderFactory test_url_loader_factory_;

  apps::AppServiceRegistry app_service_registry_;
  ash::SessionTerminationManager session_termination_manager_;
  ArcAppTest arc_app_test_;
  std::unique_ptr<ash::UserSessionManager> user_session_manager_;
  display::test::TestScreen test_screen_{/*create_dispay=*/true,
                                         /*register_screen=*/true};
  std::unique_ptr<FakeAppListModelUpdater> model_updater_;
  std::unique_ptr<test::TestAppListControllerDelegate> controller_;
  std::unique_ptr<AppServiceAppModelBuilder> builder_;
  std::unique_ptr<
      AppServiceAppModelBuilder::ScopedAppPositionInitCallbackForTest>
      scoped_callback_;
  std::unique_ptr<ChromeShelfController> shelf_controller_;
  std::unique_ptr<ash::ShelfModel> model_;
  std::optional<ash::BrowserControllerImpl> browser_controller_;
};

class ArcAppModelBuilderRecreate : public ArcAppModelBuilderTest {
 public:
  ArcAppModelBuilderRecreate() = default;
  ArcAppModelBuilderRecreate(const ArcAppModelBuilderRecreate&) = delete;
  ArcAppModelBuilderRecreate& operator=(const ArcAppModelBuilderRecreate&) =
      delete;
  ~ArcAppModelBuilderRecreate() override = default;

 protected:
  // Simulates ARC restart.
  void RestartArc() {
    StopArc();
    StartArc();
  }

  void StartArc() {
    ArcAppListPrefsFactory::GetInstance()->RecreateServiceInstanceForTesting(
        profile());
    // TODO(crbug.com/454468678): This should be called before profile is
    // created.
    arc_app_test()->PreProfileSetUp();
    arc_app_test()->PostProfileSetUp(profile());
    CreateBuilder();
  }

  void StopArc() {
    arc_app_test()->PreProfileTearDown();
    RemoveArcApps(profile(), model_updater());
    // TODO(crbug.com/454468678): This should be called after profile is
    // deleted.
    arc_app_test()->PostProfileTearDown();
    ResetBuilder();
  }

  // ArcAppModelBuilderTest:
  void OnBeforeArcTestSetup() override {
    arc::ArcPackageSyncableServiceFactory::GetInstance()->SetTestingFactory(
        profile(), BrowserContextKeyedServiceFactory::TestingFactory());
  }
};

class ArcAppModelIconTest : public ArcAppModelBuilderRecreate,
                            public ArcAppListPrefs::Observer {
 public:
  ArcAppModelIconTest() = default;
  ArcAppModelIconTest(const ArcAppModelIconTest&) = delete;
  ArcAppModelIconTest& operator=(const ArcAppModelIconTest&) = delete;
  ~ArcAppModelIconTest() override = default;

  void SetUp() override {
    ArcAppModelBuilderRecreate::SetUp();

    scoped_supported_scale_factors_ =
        std::make_unique<ui::test::ScopedSetSupportedResourceScaleFactors>(
            std::vector<ui::ResourceScaleFactor>{ui::k100Percent,
                                                 ui::k200Percent});
  }

  void TearDown() override {
    // Clean up any observers added in StartApp(). This is a no-op if we didn't
    // add an observer.
    arc_app_test()->arc_app_list_prefs()->RemoveObserver(this);
    icon_updated_count_ = 0;
    scoped_supported_scale_factors_.reset();
    ArcAppModelBuilderRecreate::TearDown();
  }

 protected:
  // Simulates one test app is ready in the system.
  std::string StartApp(int package_version) {
    DCHECK(!fake_apps().empty());

    ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
    DCHECK(prefs);

    icon_updated_count_ = 0;
    arc_app_test()->arc_app_list_prefs()->AddObserver(this);

    std::vector<arc::mojom::AppInfoPtr> apps;
    apps.emplace_back(test_app());
    const std::string app_id = ArcAppTest::GetAppId(*apps[0]);

    SendRefreshAppList(apps);
    AddPackage(
        CreatePackageWithVersion(apps[0]->package_name, package_version));
    return app_id;
  }

  // Wait the icon to be updated twice for the 2 scales separately.
  void WaitForIconUpdate() {
    if (icon_updated_count_ < 2) {
      run_loop_ = std::make_unique<base::RunLoop>();
      icon_update_callback_ = run_loop_->QuitClosure();
      run_loop_->Run();
    }
  }

  // Simulates package of the test app is updated.
  void UpdatePackage(int package_version) {
    std::vector<arc::mojom::AppInfoPtr> apps;
    apps.emplace_back(test_app());
    auto package =
        CreatePackageWithVersion(apps[0]->package_name, package_version);
    SendPackageAppListRefreshed(package->package_name, apps);
    app_instance()->SendPackageModified(std::move(package));
  }

  // Ensures that icons for the test app were updated for each scale factor.
  void EnsureIconsUpdated(int expected_update_count = kDefaultIconUpdateCount) {
    std::vector<arc::mojom::AppInfoPtr> apps;
    apps.emplace_back(test_app());
    const std::string app_id = ArcAppTest::GetAppId(*apps[0]);

    const std::vector<std::unique_ptr<arc::FakeAppInstance::IconRequest>>&
        icon_requests = app_instance()->icon_requests();
    // There are 4 requests triggered (2 from restart recovery + 2 from
    // invalidation).
    ASSERT_EQ(4u, icon_requests.size());
    // Verify the two most recent requests.
    size_t last_idx = icon_requests.size() - 1;
    size_t prev_idx = icon_requests.size() - 2;
    ASSERT_TRUE(icon_requests[prev_idx]->IsForApp(*apps[0]));
    ASSERT_TRUE(icon_requests[last_idx]->IsForApp(*apps[0]));

    // testing::UnorderedElementsAre because icon requests could be out of order
    // when going through  base::ThreadPool::PostTaskAndReplyWithResult in
    // ArcAppIcon::LoadForScaleFactor.
    const std::vector<int> requested_dims = {
        icon_requests[prev_idx]->dimension(),
        icon_requests[last_idx]->dimension()};
    ASSERT_THAT(requested_dims,
                testing::UnorderedElementsAre(
                    GetAppListIconDimensionForScaleFactor(ui::k100Percent),
                    GetAppListIconDimensionForScaleFactor(ui::k200Percent)));

    WaitForIconUpdates(profile(), app_id, expected_update_count);
  }

  // ArcAppListPrefs::Observer overrides.
  void OnAppIconUpdated(const std::string& app_id,
                        const ArcAppIconDescriptor& descriptor) override {
    icon_updated_count_++;
    // The icon should be updated twice for the 2 scales separately.
    if (icon_updated_count_ >= 2) {
      if (icon_update_callback_)
        std::move(icon_update_callback_).Run();
      ArcAppListPrefs::Get(profile())->RemoveObserver(this);
    }
  }

  std::string InstallExtraPackage(int id) {
    arc::mojom::AppInfo app;
    app.name = base::StringPrintf("Fake App %d", id);
    app.package_name = base::StringPrintf("fake.app.%d", id);
    app.activity = base::StringPrintf("fake.app.%d.activity", id);
    app.sticky = false;
    app_instance()->SendAppAdded(app);

    app_instance()->SendPackageAdded(arc::mojom::ArcPackageInfo::New(
        base::StringPrintf("fake.package.%d", id) /* package_name */,
        id /* package_version */, id /* last_backup_android_id */,
        0 /* last_backup_time */, false /* sync */));

    return ArcAppTest::GetAppId(app);
  }

  void LoadIconWithIconLoader(const std::string& app_id,
                              AppServiceAppIconLoader& icon_loader,
                              FakeAppIconLoaderDelegate& delegate) {
    int current_count = delegate.update_image_count();
    icon_loader.FetchImage(app_id);
    delegate.WaitForIconUpdates(current_count + 1);
    content::RunAllTasksUntilIdle();

    // Validate loaded image.
    ValidateIcon(delegate.images()[app_id],
                 extension_misc::EXTENSION_ICON_MEDIUM);
  }

  void CreateFakeApps(int total_count, std::vector<std::string>& app_ids) {
    FakeAppIconLoaderDelegate delegate;
    AppServiceAppIconLoader icon_loader(
        profile(), extension_misc::EXTENSION_ICON_MEDIUM, &delegate);

    int current_count = 0;
    while (current_count < total_count) {
      // The id should start from 3 to avoid duplicate with the 3 existing fake
      // icons.
      std::string app_id = InstallExtraPackage(3 + current_count);
      app_ids.emplace_back(app_id);

      // Trigger icon loading. This is needed because icon loading is triggered
      // when AppServiceAppItem is added to UI but there is no UI in unit tests.
      model_updater()->LoadAppIcon(app_id);

      // Wait AppServiceAppItem to finish loading icon.
      model_updater()->WaitForIconUpdates(1);
      content::RunAllTasksUntilIdle();

      size_t index;
      EXPECT_TRUE(model_updater()->FindItemIndexForTest(app_id, &index));
      ChromeAppListItem* item = model_updater()->ItemAtForTest(index);
      ASSERT_NE(nullptr, item);
      ValidateIcon(
          item->icon(),
          ash::SharedAppListConfig::instance().default_grid_icon_dimension());

      LoadIconWithIconLoader(app_id, icon_loader, delegate);

      // There could be 2 more updates for model_updater(), because fetch
      // the icon image for the size extension_misc::EXTENSION_ICON_MEDIUM.
      content::RunAllTasksUntilIdle();

      current_count++;
    }
  }

  void CreateFakeAppsWithBadIcons(int total_count,
                                  int start_id,
                                  std::vector<std::string>& app_ids) {
    app_instance()->set_icon_response_type(
        arc::FakeAppInstance::IconResponseType::ICON_RESPONSE_SEND_BAD);

    FakeAppIconLoaderDelegate delegate;
    AppServiceAppIconLoader icon_loader(
        profile(), extension_misc::EXTENSION_ICON_MEDIUM, &delegate);

    const std::vector<ui::ResourceScaleFactor>& scale_factors =
        ui::GetSupportedResourceScaleFactors();
    int current_count = 0;
    while (current_count < total_count) {
      std::string app_id = InstallExtraPackage(start_id + current_count);
      app_ids.emplace_back(app_id);

      // Trigger icon loading. This is needed because icon loading is triggered
      // when AppServiceAppItem is added to UI but there is no UI in unit tests.
      model_updater()->LoadAppIcon(app_id);

      icon_loader.FetchImage(app_id);

      // Wait AppServiceAppItem to generate the bad icon image files.
      for (const auto scale_factor : scale_factors) {
        // Force the icon to be loaded.
        WaitForIconCreation(
            profile(), ArcAppListPrefs::Get(profile()), app_id,
            ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
            scale_factor);
      }

      // Wait AppServiceAppIconLoader to generate the bad icon image files.
      for (const auto scale_factor : scale_factors) {
        // Force the icon to be loaded.
        WaitForIconCreation(profile(), ArcAppListPrefs::Get(profile()), app_id,
                            extension_misc::EXTENSION_ICON_MEDIUM,
                            scale_factor);
      }

      current_count++;
    }
  }

  void LoadIconsWithIconLoader(std::vector<std::string>& app_ids,
                               size_t update_count) {
    FakeAppIconLoaderDelegate delegate;
    AppServiceAppIconLoader icon_loader(
        profile(), extension_misc::EXTENSION_ICON_MEDIUM, &delegate);
    EXPECT_EQ(0UL, delegate.update_image_count());
    for (auto& app_id : app_ids) {
      icon_loader.FetchImage(app_id);
    }
    EXPECT_EQ(0UL, delegate.update_image_count());
    delegate.WaitForIconUpdates(update_count);

    // Validate loaded image.
    EXPECT_EQ(update_count, delegate.update_image_count());
    for (const auto& app_id : app_ids) {
      ValidateIcon(delegate.images()[app_id],
                   extension_misc::EXTENSION_ICON_MEDIUM);
    }

    // No more updates are expected.
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ(update_count, delegate.update_image_count());
  }

  void RemoveAppsFromIconLoader(std::vector<std::string>& app_ids) {
    // Update the icon key to fetch the new icon and avoid icon catch,
    std::vector<apps::AppPtr> apps;
    for (const auto& app_id : app_ids) {
      auto app = std::make_unique<apps::App>(apps::AppType::kArc, app_id);
      app->icon_key =
          apps::IconKey(/*raw_icon_updated=*/true, apps::IconEffects::kNone);
      apps.push_back(std::move(app));
    }

    apps::AppServiceProxyFactory::GetForProfile(profile())->OnApps(
        std::move(apps), apps::AppType::kArc,
        false /* should_notify_initialized */);
  }

  arc::mojom::AppInfoPtr test_app() const { return fake_apps()[0]->Clone(); }

 private:
  data_decoder::test::InProcessDataDecoder in_process_data_decoder_;
  std::unique_ptr<ui::test::ScopedSetSupportedResourceScaleFactors>
      scoped_supported_scale_factors_;
  std::unique_ptr<base::RunLoop> run_loop_;
  base::OnceClosure icon_update_callback_;
  int icon_updated_count_;
};

class ArcDefaultAppTest : public ArcAppModelBuilderRecreate {
 public:
  ArcDefaultAppTest() = default;
  ArcDefaultAppTest(const ArcDefaultAppTest&) = delete;
  ArcDefaultAppTest& operator=(const ArcDefaultAppTest&) = delete;
  ~ArcDefaultAppTest() override = default;

  void SetUp() override {
    ArcAppModelBuilderRecreate::SetUp();
    app_instance()->set_icon_response_type(
        arc::FakeAppInstance::IconResponseType::ICON_RESPONSE_SKIP);
  }

 protected:
  // ArcAppModelBuilderTest:
  void OnBeforeArcTestSetup() override {
    base::FilePath test_data_dir;
    ASSERT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir));
    arc_default_apps_dir_override_.emplace(
        ash::DIR_ARC_DEFAULT_APPS,
        test_data_dir.AppendASCII("arc_default_apps"));
    arc_app_test()->set_wait_default_apps(IsWaitDefaultAppsNeeded());
    ArcAppModelBuilderRecreate::OnBeforeArcTestSetup();
  }

  // Returns true if test needs to wait for default apps on setup.
  virtual bool IsWaitDefaultAppsNeeded() const { return true; }

  void GetImageSkia(std::map<int, base::FilePath>& file_paths,
                    gfx::ImageSkia& output_image_skia) {
    int size_in_dip =
        ash::SharedAppListConfig::instance().default_grid_icon_dimension();
    for (const auto scale_factor : ui::GetSupportedResourceScaleFactors()) {
      base::FilePath file_path = file_paths[scale_factor];
      ASSERT_TRUE(base::PathExists(file_path));

      std::optional<std::vector<uint8_t>> unsafe_icon_data =
          base::ReadFileToBytes(file_path);
      ASSERT_TRUE(unsafe_icon_data);
      SkBitmap bitmap = gfx::PNGCodec::Decode(unsafe_icon_data.value());

      float scale = ui::GetScaleForResourceScaleFactor(scale_factor);
      if (bitmap.width() != roundf(size_in_dip * scale) ||
          bitmap.height() != roundf(size_in_dip * scale)) {
        SkBitmap dst;
        float kAndroidAdaptiveIconPaddingPercentage = 1.0f / 8.0f;
        int padding = bitmap.width() * kAndroidAdaptiveIconPaddingPercentage;
        ASSERT_TRUE(bitmap.extractSubset(
            &dst, RectToSkIRect(gfx::Rect(padding, padding,
                                          bitmap.width() - 2 * padding,
                                          bitmap.height() - 2 * padding))));
        bitmap = dst;
      }

      const SkBitmap resized = skia::ImageOperations::Resize(
          bitmap, skia::ImageOperations::RESIZE_LANCZOS3,
          roundf(size_in_dip * scale), roundf(size_in_dip * scale));
      output_image_skia.AddRepresentation(gfx::ImageSkiaRep(resized, scale));
    }
  }

  void GenerateAppIcon(gfx::ImageSkia& output_image_skia) {
    base::FilePath base_path;
    const bool valid_path =
        base::PathService::Get(chrome::DIR_TEST_DATA, &base_path);
    DCHECK(valid_path);

    int size_in_dip =
        ash::SharedAppListConfig::instance().default_grid_icon_dimension();
    std::map<int, base::FilePath> foreground_paths;
    std::map<int, base::FilePath> background_paths;
    std::map<float, int> scale_to_size;
    for (const auto scale_factor : ui::GetSupportedResourceScaleFactors()) {
      foreground_paths[scale_factor] =
          base_path.Append("arc_default_apps")
              .Append("test_app1")
              .Append(ArcAppIconDescriptor(size_in_dip, scale_factor)
                          .GetForegroundIconName());
      background_paths[scale_factor] =
          base_path.Append("arc_default_apps")
              .Append("test_app1")
              .Append(ArcAppIconDescriptor(size_in_dip, scale_factor)
                          .GetBackgroundIconName());

      float scale = ui::GetScaleForResourceScaleFactor(scale_factor);
      scale_to_size[ui::GetScaleForResourceScaleFactor(scale_factor)] =
          roundf(size_in_dip * scale);
    }

    gfx::ImageSkia foreground;
    GetImageSkia(foreground_paths, foreground);

    gfx::ImageSkia background;
    GetImageSkia(background_paths, background);

    output_image_skia = gfx::ImageSkiaOperations::CreateMaskedImage(
        gfx::ImageSkiaOperations::CreateSuperimposedImage(background,
                                                          foreground),
        apps::LoadMaskImage(scale_to_size));

    for (const auto scale_factor : ui::GetSupportedResourceScaleFactors()) {
      // Force the icon to be loaded.
      output_image_skia.GetRepresentation(
          ui::GetScaleForResourceScaleFactor(scale_factor));
    }
  }

 private:
  std::optional<base::ScopedPathOverride> arc_default_apps_dir_override_;
};

class ArcAppLauncherForDefaultAppTest : public ArcDefaultAppTest {
 public:
  ArcAppLauncherForDefaultAppTest() = default;
  ArcAppLauncherForDefaultAppTest(const ArcAppLauncherForDefaultAppTest&) =
      delete;
  ArcAppLauncherForDefaultAppTest& operator=(
      const ArcAppLauncherForDefaultAppTest&) = delete;
  ~ArcAppLauncherForDefaultAppTest() override = default;

  void SetUp() override { ArcDefaultAppTest::SetUp(); }

 protected:
  // ArcDefaultAppTest:
  bool IsWaitDefaultAppsNeeded() const override { return false; }
};

class ArcPlayStoreAppTest : public ArcDefaultAppTest {
 public:
  ArcPlayStoreAppTest() = default;
  ArcPlayStoreAppTest(const ArcPlayStoreAppTest&) = delete;
  ArcPlayStoreAppTest& operator=(const ArcPlayStoreAppTest&) = delete;
  ~ArcPlayStoreAppTest() override = default;

 protected:
  // ArcAppModelBuilderTest:
  void OnBeforeArcTestSetup() override {
    ArcDefaultAppTest::OnBeforeArcTestSetup();

    base::DictValue manifest;
    manifest.Set(extensions::manifest_keys::kName, "Play Store");
    manifest.Set(extensions::manifest_keys::kVersion, "1");
    manifest.Set(extensions::manifest_keys::kManifestVersion, 2);
    manifest.Set(extensions::manifest_keys::kDescription,
                 "Play Store for testing");

    std::u16string error;
    arc_support_host_ = extensions::Extension::Create(
        base::FilePath(), extensions::mojom::ManifestLocation::kUnpacked,
        manifest, extensions::Extension::NO_FLAGS, arc::kPlayStoreAppId,
        &error);

    registrar()->AddExtension(arc_support_host_.get());
  }

  void SendPlayStoreApp() {
    std::vector<arc::mojom::AppInfoPtr> apps;
    apps.emplace_back(arc::mojom::AppInfo::New(
        "Play Store", arc::kPlayStorePackage, arc::kPlayStoreActivity,
        GetArcState() != ArcState::ARC_WITHOUT_PLAY_STORE));
    SendRefreshAppList(apps);
  }

 private:
  scoped_refptr<extensions::Extension> arc_support_host_;
};

class ArcPlayStoreManagedUserAppTest : public ArcPlayStoreAppTest {
 public:
  ArcPlayStoreManagedUserAppTest() = default;
  ArcPlayStoreManagedUserAppTest(const ArcPlayStoreManagedUserAppTest&) =
      delete;
  ArcPlayStoreManagedUserAppTest& operator=(
      const ArcPlayStoreManagedUserAppTest&) = delete;
  ~ArcPlayStoreManagedUserAppTest() override = default;

 protected:
  bool IsEnabledByPolicy() const {
    switch (GetArcState()) {
      case ArcState::ARC_PLAY_STORE_MANAGED_AND_ENABLED:
        return true;
      case ArcState::ARC_PLAY_STORE_MANAGED_AND_DISABLED:
      case ArcState::ARC_WITHOUT_PLAY_STORE:
        return false;
      default:
        NOTREACHED();
    }
  }

  // ArcPlayStoreAppTest:
  void OnBeforeArcTestSetup() override {
    policy::ProfilePolicyConnector* const connector =
        profile()->GetProfilePolicyConnector();
    connector->OverrideIsManagedForTesting(true);
    testing_profile()->GetTestingPrefService()->SetManagedPref(
        arc::prefs::kArcEnabled,
        std::make_unique<base::Value>(IsEnabledByPolicy()));

    ArcPlayStoreAppTest::OnBeforeArcTestSetup();
  }
};

TEST_P(ArcAppModelBuilderTest, ArcPackagePref) {
  ValidateHavePackages({});
  app_instance()->SendRefreshPackageList(
      ArcAppTest::ClonePackages(fake_packages()));
  ValidateHavePackages(fake_packages());

  RemovePackage(kTestPackageName);
  ValidateHavePackages(fake_packages());

  auto package =
      CreatePackageWithVersion(kTestPackageName, 2 /* package_version */);
  package->last_backup_android_id = 2;
  package->last_backup_time = 2;
  package->preinstalled = true;
  package->game_controls_opt_out = true;
  AddPackage(package);
  ValidateHavePackages(fake_packages());

  // Update web_app_info of the last package to null.
  UpdatePackage(CreatePackage(kTestPackageName4));
  ValidateHavePackages(fake_packages());
}

TEST_P(ArcAppModelBuilderTest, ArcPackagePref_PerAppLanguageFlagDisabled) {
  ValidateHavePackages({});
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(arc::kPerAppLanguage);

  app_instance()->SendRefreshPackageList(
      ArcAppTest::ClonePackages(fake_packages()));

  // Update fake_packages to be used as validation.
  // Even if package was initially sent with localeInfo, the resulting saved
  // package should not contain localeInfo.
  // fake_packages[4] is the test package with localeInfo.
  arc::mojom::ArcPackageInfoPtr updated_package = fake_packages()[4]->Clone();
  updated_package->locale_info = nullptr;
  UpdateTestPackage(updated_package);

  ValidateHavePackages(fake_packages());
}

TEST_P(ArcAppModelBuilderTest, SetAppLocale) {
  // Setup.
  SendRefreshAppList(fake_apps());
  app_instance()->SendRefreshPackageList(
      ArcAppTest::ClonePackages(fake_packages()));
  ValidateHavePackages(fake_packages());

  // Update fake_packages to be used as validation.
  // fake_packages[4] is the test package with localeInfo.
  arc::mojom::ArcPackageInfoPtr updated_package = fake_packages()[4]->Clone();
  updated_package->locale_info->selected_locale = "ja";
  UpdateTestPackage(updated_package);

  // Run.
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);
  prefs->SetAppLocale(fake_packages()[4]->package_name,
                      fake_packages()[4]->locale_info->selected_locale);

  // Assert.
  ValidateHavePackages(fake_packages());
}

TEST_P(ArcAppModelBuilderTest,
       ArcPackagePref_RejectsArcLocaleUpdateOnMismatch) {
  // This test simulates changing app locale from ChromeOS settings
  // (SetAppLocale), and ARC sends outdated package info
  // (SendRefreshPackageList).
  // Setup.
  std::vector<arc::mojom::ArcPackageInfoPtr> outdated_fake_packages =
      ArcAppTest::ClonePackages(fake_packages());
  // Update fake_packages to match modified app-locale.
  // fake_packages[4] is the test package with localeInfo.
  arc::mojom::ArcPackageInfoPtr updated_package = fake_packages()[4]->Clone();
  updated_package->locale_info->selected_locale = "ja";
  UpdateTestPackage(updated_package);

  // App locale should be set to "en".
  SendRefreshAppList(fake_apps());
  app_instance()->SendRefreshPackageList(
      ArcAppTest::ClonePackages(outdated_fake_packages));
  ValidateHavePackages(outdated_fake_packages);

  // Run.
  // App locale modified to "ja".
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);
  prefs->SetAppLocale(updated_package->package_name,
                      updated_package->locale_info->selected_locale);
  // Re-sends ARC outdated package info
  app_instance()->SendRefreshPackageList(
      ArcAppTest::ClonePackages(outdated_fake_packages));

  // Assert.
  // Outdated package info is rejected, and app locale is still set to "ja".
  ValidateHavePackages(fake_packages());
  ASSERT_EQ(1ul, app_instance()->selected_locales().size());
  ASSERT_EQ(updated_package->locale_info->selected_locale,
            app_instance()->selected_locale(updated_package->package_name));
}

TEST_P(ArcAppModelBuilderTest,
       ArcPackagePref_DontRejectArcLocaleUpdateOnPackageModified) {
  // Setup.
  // App locale should be set to "en".
  SendRefreshAppList(fake_apps());
  app_instance()->SendRefreshPackageList(
      ArcAppTest::ClonePackages(fake_packages()));
  ValidateHavePackages(fake_packages());

  // Run.
  // App locale modified to "ja".
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);
  // fake_packages[4] is the test package with localeInfo.
  prefs->SetAppLocale(fake_packages()[4]->package_name,
                      fake_packages()[4]->locale_info->selected_locale);
  // Update fake_packages to be used as ARC-modified package and validation.
  arc::mojom::ArcPackageInfoPtr updated_package = fake_packages()[4]->Clone();
  updated_package->locale_info->selected_locale = "fr";
  UpdateTestPackage(updated_package);
  app_instance()->SendPackageModified(updated_package->Clone());

  // Assert.
  // ChromeOS set-locale "ja" is overridden by ARC modified-locale "fr".
  ValidateHavePackages(fake_packages());
  ASSERT_TRUE(app_instance()->selected_locales().empty());
}

TEST_P(ArcAppModelBuilderTest, ArcPackagePref_RejectMaliciousAppLocaleTag) {
  // Setup.
  SendRefreshAppList(fake_apps());
  std::vector<arc::mojom::ArcPackageInfoPtr> packages =
      ArcAppTest::ClonePackages(fake_packages());
  // Update fake_packages to use malicious locale tag.
  // fake_packages[4] is the test package with localeInfo.
  arc::mojom::ArcPackageInfoPtr updated_package = fake_packages()[4]->Clone();
  updated_package->locale_info->supported_locales.clear();
  // Add malicious locale tag.
  updated_package->locale_info->supported_locales.push_back(
      "+!@#$%^&*()[]{};'");
  UpdateTestPackage(updated_package);

  // Run.
  app_instance()->SendRefreshPackageList(
      ArcAppTest::ClonePackages(fake_packages()));

  // Assert.
  // Since supported locales will be rejected, we'll have to clear that from the
  // fake_packages.
  std::vector<arc::mojom::ArcPackageInfoPtr> expected_packages =
      ArcAppTest::ClonePackages(fake_packages());
  arc::mojom::ArcPackageInfoPtr expected_package = fake_packages()[4]->Clone();
  expected_package->locale_info->supported_locales.clear();
  UpdateTestPackage(expected_package);
  ValidateHavePackages(fake_packages());
}

TEST_P(ArcAppModelBuilderTest, RefreshAllFillsContent) {
  ValidateHaveApps({});
  SendRefreshAppList(fake_apps());
  ValidateHaveApps(fake_apps());
}

TEST_P(ArcAppModelBuilderTest, InstallUninstallShortcut) {
  ValidateHaveApps({});

  std::vector<arc::mojom::ShortcutInfo> shortcuts = fake_shortcuts();
  ASSERT_GE(shortcuts.size(), 2U);

  // Adding package is required to safely call SendPackageUninstalled.
  AddPackage(CreatePackage(shortcuts[1].package_name));

  SendInstallShortcuts(shortcuts);
  ValidateHaveShortcuts(shortcuts);

  // Uninstall first shortcut and validate it was removed.
  const std::string package_name = shortcuts[0].package_name;
  const std::string intent_uri = shortcuts[0].intent_uri;
  shortcuts.erase(shortcuts.begin());
  SendUninstallShortcut(package_name, intent_uri);
  ValidateHaveShortcuts(shortcuts);

  // Requests to uninstall non-existing shortcuts should be just ignored.
  EXPECT_NE(package_name, shortcuts[0].package_name);
  EXPECT_NE(intent_uri, shortcuts[0].intent_uri);
  SendUninstallShortcut(package_name, shortcuts[0].intent_uri);
  SendUninstallShortcut(shortcuts[0].package_name, intent_uri);
  ValidateHaveShortcuts(shortcuts);

  // Removing package should also remove associated shortcuts.
  SendPackageUninstalled(shortcuts[0].package_name);
  shortcuts.erase(shortcuts.begin());
  ValidateHaveShortcuts(shortcuts);
}

TEST_P(ArcAppModelBuilderTest, RefreshAllPreservesShortcut) {
  ValidateHaveApps(std::vector<arc::mojom::AppInfoPtr>());
  SendRefreshAppList(fake_apps());
  ValidateHaveApps(fake_apps());

  SendInstallShortcuts(fake_shortcuts());
  ValidateHaveAppsAndShortcuts(fake_apps(), fake_shortcuts());

  SendRefreshAppList(fake_apps());
  ValidateHaveAppsAndShortcuts(fake_apps(), fake_shortcuts());
}

TEST_P(ArcAppModelBuilderTest, MultipleRefreshAll) {
  ValidateHaveApps(std::vector<arc::mojom::AppInfoPtr>());

  // Send info about all fake apps except last.
  std::vector<arc::mojom::AppInfoPtr> apps1;
  for (size_t i = 0; i < fake_apps().size() - 1; i++)
    apps1.emplace_back(fake_apps()[i]->Clone());
  SendRefreshAppList(apps1);
  // At this point all apps (except last) should exist and be ready.
  ValidateHaveApps(apps1);
  ValidateAppReadyState(apps1, true);

  // Send info about all fake apps except first.
  std::vector<arc::mojom::AppInfoPtr> apps2;
  for (size_t i = 1; i < fake_apps().size(); i++)
    apps2.emplace_back(fake_apps()[i]->Clone());
  SendRefreshAppList(apps2);
  // At this point all apps should exist but first one should be non-ready.
  ValidateHaveApps(apps2);
  ValidateAppReadyState(apps2, true);

  // Send info about all fake apps.
  SendRefreshAppList(fake_apps());
  // At this point all apps should exist and be ready.
  ValidateHaveApps(fake_apps());
  ValidateAppReadyState(fake_apps(), true);

  // Send info no app available.
  std::vector<arc::mojom::AppInfoPtr> no_apps;
  SendRefreshAppList(no_apps);
  // At this point no app should exist.
  ValidateHaveApps(no_apps);
}

TEST_P(ArcAppModelBuilderTest, StopStartServicePreserveApps) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  EXPECT_EQ(0u, GetArcItemCount());
  EXPECT_EQ(0u, prefs->GetAppIds().size());

  SendRefreshAppList(fake_apps());
  std::vector<std::string> ids = prefs->GetAppIds();
  EXPECT_EQ(fake_apps().size(), ids.size());
  ValidateAppReadyState(fake_apps(), true);

  // Stopping service does not delete items. It makes them non-ready.
  arc_app_test()->StopArcInstance();
  // Ids should be the same.
  EXPECT_EQ(ids, prefs->GetAppIds());
  ValidateAppReadyState(fake_apps(), false);

  // Ids should be the same.
  EXPECT_EQ(ids, prefs->GetAppIds());
  ValidateAppReadyState(fake_apps(), false);

  // Refreshing app list makes apps available.
  arc_app_test()->RestartArcInstance();
  SendRefreshAppList(fake_apps());
  EXPECT_EQ(ids, prefs->GetAppIds());
  ValidateAppReadyState(fake_apps(), true);
}

TEST_P(ArcAppModelBuilderTest, StopStartServicePreserveShortcuts) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  EXPECT_EQ(0u, GetArcItemCount());
  EXPECT_EQ(0u, prefs->GetAppIds().size());

  SendInstallShortcuts(fake_shortcuts());
  std::vector<std::string> ids = prefs->GetAppIds();
  EXPECT_EQ(fake_shortcuts().size(), ids.size());
  ValidateShortcutReadyState(fake_shortcuts(), true);

  // Stopping service does not delete items. It makes them non-ready.
  arc_app_test()->StopArcInstance();
  // Ids should be the same.
  EXPECT_EQ(ids, prefs->GetAppIds());
  ValidateShortcutReadyState(fake_shortcuts(), false);

  // Ids should be the same.
  EXPECT_EQ(ids, prefs->GetAppIds());
  ValidateShortcutReadyState(fake_shortcuts(), false);

  // Refreshing app list makes apps available.
  arc_app_test()->RestartArcInstance();
  SendRefreshAppList(std::vector<arc::mojom::AppInfoPtr>());
  EXPECT_EQ(ids, prefs->GetAppIds());
  ValidateShortcutReadyState(fake_shortcuts(), true);
}

TEST_P(ArcAppModelBuilderTest, RestartPreserveApps) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  // Start from scratch and fill with apps.
  SendRefreshAppList(fake_apps());
  std::vector<std::string> ids = prefs->GetAppIds();
  EXPECT_EQ(fake_apps().size(), ids.size());
  ValidateAppReadyState(fake_apps(), true);

  // This recreates model and ARC apps will be read from prefs.
  arc_app_test()->StopArcInstance();
  CreateBuilder();
  ValidateAppReadyState(fake_apps(), false);
}

TEST_P(ArcAppModelBuilderTest, MetricsIncremented) {
  const std::string package_name = "com.fakepackage.name";
  const std::string install_histogram = "Arc.AppInstalledReason";
  const std::string uninstall_histogram = "Arc.AppUninstallReason";
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  base::HistogramTester histogram_tester;
  app_instance()->SendInstallationStarted(package_name);
  histogram_tester.ExpectTotalCount(install_histogram, 0);

  app_instance()->SendInstallationFinished(package_name, true /* success */);
  histogram_tester.ExpectTotalCount(install_histogram, 1);

  // Uninstalls checked similarly.
  histogram_tester.ExpectTotalCount(uninstall_histogram, 0);
  SendPackageUninstalled(package_name);
  histogram_tester.ExpectTotalCount(uninstall_histogram, 1);
}

TEST_P(ArcAppModelBuilderTest, RestartPreserveShortcuts) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  // Start from scratch and install shortcuts.
  SendInstallShortcuts(fake_shortcuts());
  std::vector<std::string> ids = prefs->GetAppIds();
  EXPECT_EQ(fake_apps().size(), ids.size());
  ValidateShortcutReadyState(fake_shortcuts(), true);

  // This recreates model and ARC apps and shortcuts will be read from prefs.
  arc_app_test()->StopArcInstance();
  CreateBuilder();
  ValidateShortcutReadyState(fake_shortcuts(), false);
}

TEST_P(ArcAppModelBuilderTest, LaunchApps) {
  // Disable attempts to dismiss app launcher view.
  ChromeAppListItem::OverrideAppListControllerDelegateForTesting(controller());

  auto apps = ArcAppTest::CloneApps(fake_apps());
  ASSERT_GE(apps.size(), 3U);

  apps[2]->suspended = true;

  SendRefreshAppList(apps);

  // Simulate item activate.
  AppServiceAppItem* item1 = FindArcItem(ArcAppTest::GetAppId(*apps[0]));
  AppServiceAppItem* item2 = FindArcItem(ArcAppTest::GetAppId(*apps[1]));
  AppServiceAppItem* item3 = FindArcItem(ArcAppTest::GetAppId(*apps[2]));
  ASSERT_TRUE(item1);
  ASSERT_TRUE(item2);
  ASSERT_TRUE(item3);
  item1->PerformActivate(0);
  item2->PerformActivate(0);
  item1->PerformActivate(0);

  const std::vector<std::unique_ptr<arc::FakeAppInstance::Request>>&
      launch_requests = app_instance()->launch_requests();
  ASSERT_EQ(3u, launch_requests.size());
  EXPECT_TRUE(launch_requests[0]->IsForApp(*apps[0]));
  EXPECT_TRUE(launch_requests[1]->IsForApp(*apps[1]));
  EXPECT_TRUE(launch_requests[2]->IsForApp(*apps[0]));

  // Test an attempt to launch suspended app. It should be blocked.
  item3->PerformActivate(0);
  EXPECT_EQ(3u, app_instance()->launch_requests().size());

  // Test an attempt to launch of a not-ready app. Number of launch requests
  // should be the same, indicating that launch request was blocked.
  arc_app_test()->StopArcInstance();
  item1 = FindArcItem(ArcAppTest::GetAppId(*apps[0]));
  ASSERT_TRUE(item1);
  item1->PerformActivate(0);
  EXPECT_EQ(3u, app_instance()->launch_requests().size());
}

TEST_P(ArcAppModelBuilderTest, LaunchShortcuts) {
  // Disable attempts to dismiss app launcher view.
  ChromeAppListItem::OverrideAppListControllerDelegateForTesting(controller());

  SendInstallShortcuts(fake_shortcuts());

  // Simulate item activate.
  ASSERT_GE(fake_shortcuts().size(), 2U);
  const arc::mojom::ShortcutInfo& app_first = fake_shortcuts()[0];
  const arc::mojom::ShortcutInfo& app_last = fake_shortcuts()[1];
  AppServiceAppItem* item_first = FindArcItem(ArcAppTest::GetAppId(app_first));
  AppServiceAppItem* item_last = FindArcItem(ArcAppTest::GetAppId(app_last));
  ASSERT_NE(nullptr, item_first);
  ASSERT_NE(nullptr, item_last);
  item_first->PerformActivate(0);
  item_last->PerformActivate(0);
  item_first->PerformActivate(0);

  const std::vector<std::string>& launch_intents =
      app_instance()->launch_intents();
  ASSERT_EQ(3u, launch_intents.size());
  EXPECT_EQ(app_first.intent_uri, launch_intents[0]);
  EXPECT_EQ(app_last.intent_uri, launch_intents[1]);
  EXPECT_EQ(app_first.intent_uri, launch_intents[2]);

  // Test an attempt to launch of a not-ready shortcut.
  arc_app_test()->StopArcInstance();
  item_first = FindArcItem(ArcAppTest::GetAppId(app_first));
  ASSERT_NE(nullptr, item_first);
  size_t launch_request_count_before = app_instance()->launch_intents().size();
  item_first->PerformActivate(0);
  // Number of launch requests must not change.
  EXPECT_EQ(launch_request_count_before,
            app_instance()->launch_intents().size());
}

TEST_P(ArcAppModelBuilderTest, RequestIcons) {
  // Make sure we are on UI thread.
  ASSERT_TRUE(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));

  SendRefreshAppList(fake_apps());

  // Validate that no icon exists at the beginning and request icon for
  // each supported scale factor. This will start asynchronous loading.
  std::set<int> expected_dimensions;
  const std::vector<ui::ResourceScaleFactor>& scale_factors =
      ui::GetSupportedResourceScaleFactors();
  for (const auto scale_factor : scale_factors) {
    expected_dimensions.insert(
        GetAppListIconDimensionForScaleFactor(scale_factor));
    for (auto& app : fake_apps()) {
      AppServiceAppItem* app_item = FindArcItem(ArcAppTest::GetAppId(*app));
      ASSERT_NE(nullptr, app_item);

      // Explicitly load icon. Cast because LoadIcon is private in
      // AppServiceAppItem.
      static_cast<ChromeAppListItem*>(app_item)->LoadIcon();

      const float scale = ui::GetScaleForResourceScaleFactor(scale_factor);
      app_item->icon().GetRepresentation(scale);

      // This does not result in an icon being loaded, so WaitForIconUpdates
      // cannot be used.
      content::RunAllTasksUntilIdle();
    }
  }

  const size_t expected_size = scale_factors.size() * fake_apps().size();

  // At this moment we should receive all requests for icon loading.
  const std::vector<std::unique_ptr<arc::FakeAppInstance::IconRequest>>&
      icon_requests = app_instance()->icon_requests();
  EXPECT_EQ(expected_size, icon_requests.size());
  std::map<std::string, std::set<int>> app_dimensions;
  for (size_t i = 0; i < icon_requests.size(); ++i) {
    const arc::FakeAppInstance::IconRequest* icon_request =
        icon_requests[i].get();
    const std::string id = ArcAppListPrefs::GetAppId(
        icon_request->package_name(), icon_request->activity());
    // Make sure no double requests. Dimension is stepped by 16.
    EXPECT_EQ(0U, app_dimensions[id].count(icon_request->dimension()));
    app_dimensions[id].insert(icon_request->dimension());
  }

  // Validate that we have a request for each icon for each supported scale
  // factor.
  EXPECT_EQ(fake_apps().size(), app_dimensions.size());
  for (auto& app : fake_apps()) {
    const std::string id = ArcAppTest::GetAppId(*app);
    ASSERT_NE(app_dimensions.find(id), app_dimensions.end());
    EXPECT_EQ(app_dimensions[id], expected_dimensions);
  }
}

TEST_P(ArcAppModelBuilderTest, RequestShortcutIcons) {
  // Make sure we are on UI thread.
  ASSERT_TRUE(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));

  const arc::mojom::ShortcutInfo& shortcut = fake_shortcuts()[0];
  SendInstallShortcut(shortcut);

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  // Icons representations loading is done asynchronously and is started once
  // the AppServiceAppItem is created. Wait for icons for all supported scales
  // to be loaded.
  std::set<int> expected_dimensions;
  AppServiceAppItem* app_item = FindArcItem(ArcAppTest::GetAppId(shortcut));
  ASSERT_NE(nullptr, app_item);
  WaitForIconUpdates(profile(), app_item->id());

  const std::vector<ui::ResourceScaleFactor>& scale_factors =
      ui::GetSupportedResourceScaleFactors();
  for (const auto scale_factor : scale_factors) {
    expected_dimensions.insert(
        GetAppListIconDimensionForScaleFactor(scale_factor));
    EXPECT_TRUE(IsIconCreated(
        profile(), prefs, ArcAppTest::GetAppId(shortcut),
        ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
        scale_factor));
  }

  // At this moment we should receive all requests for icon loading.
  const size_t expected_size = scale_factors.size();
  const std::vector<std::unique_ptr<arc::FakeAppInstance::ShortcutIconRequest>>&
      icon_requests = app_instance()->shortcut_icon_requests();
  EXPECT_EQ(expected_size, icon_requests.size());
  std::set<int> shortcut_dimensions;
  for (size_t i = 0; i < icon_requests.size(); ++i) {
    const arc::FakeAppInstance::ShortcutIconRequest* icon_request =
        icon_requests[i].get();
    EXPECT_EQ(shortcut.icon_resource_id, icon_request->icon_resource_id());

    // Make sure no double requests.
    EXPECT_EQ(0U, shortcut_dimensions.count(icon_request->dimension()));
    shortcut_dimensions.insert(icon_request->dimension());
  }

  // Validate that we have a request for each icon for each supported scale
  // factor.
  EXPECT_EQ(shortcut_dimensions, expected_dimensions);

  // Validate all icon files are installed.
  for (const auto scale_factor : scale_factors) {
    EXPECT_TRUE(IsIconCreated(
        profile(), prefs, ArcAppTest::GetAppId(shortcut),
        ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
        scale_factor));
  }
}

// Verifies that if required flag is provided then ARC app icons are
// automatically cached for the set of dpi and supported scale factors.
TEST_P(ArcAppModelBuilderTest, ForceCacheIcons) {
  // Make sure we are on UI thread.
  ASSERT_TRUE(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));

  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      ash::switches::kArcGeneratePlayAutoInstall);

  const std::string app_id = ArcAppTest::GetAppId(*fake_apps()[0]);

  std::vector<arc::mojom::AppInfoPtr> one_app_list;
  one_app_list.emplace_back(fake_apps()[0]->Clone());
  SendRefreshAppList(one_app_list);

  // Number of requests per size in pixels.
  std::map<int, int> requests_expectation;
  const std::vector<int> expected_dip_sizes({16, 32, 48, 64});
  for (const auto scale_factor : ui::GetSupportedResourceScaleFactors()) {
    for (int dip_size : expected_dip_sizes) {
      const int size_in_pixels =
          ArcAppIconDescriptor(dip_size, scale_factor).GetSizeInPixels();
      requests_expectation[size_in_pixels]++;
    }
  }

  const std::vector<std::unique_ptr<arc::FakeAppInstance::IconRequest>>&
      icon_requests = app_instance()->icon_requests();

  EXPECT_EQ(
      ui::GetSupportedResourceScaleFactors().size() * expected_dip_sizes.size(),
      icon_requests.size());

  for (size_t i = 0; i < icon_requests.size(); ++i) {
    const arc::FakeAppInstance::IconRequest* icon_request =
        icon_requests[i].get();
    const std::string request_app_id = ArcAppListPrefs::GetAppId(
        icon_request->package_name(), icon_request->activity());
    EXPECT_EQ(app_id, request_app_id);
    EXPECT_GE(--requests_expectation[icon_request->dimension()], 0);
  }
}

TEST_P(ArcAppModelBuilderTest, InstallIcon) {
  // Make sure we are on UI thread.
  ASSERT_TRUE(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));

  std::vector<arc::mojom::AppInfoPtr> apps;
  apps.emplace_back(fake_apps()[0]->Clone());
  app_instance()->SendRefreshAppList(apps);
  const arc::mojom::AppInfo& app = *apps[0];

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  const ui::ResourceScaleFactor scale_factor =
      ui::GetSupportedResourceScaleFactors()[0];
  const float scale = ui::GetScaleForResourceScaleFactor(scale_factor);
  const std::string app_id = ArcAppTest::GetAppId(app);

  // The AppService saves the adaptive icon with the foreground and background
  // icon files, so we check the foreground icon file in the AppService
  // directory, not the icon path in the ARC directory.
  const base::FilePath icon_path = apps::GetForegroundIconPath(
      profile()->GetPath(), app_id,
      apps_util::ConvertDipToPxForScale(
          ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
          scale_factor));
  EXPECT_FALSE(IsIconCreated(
      profile(), prefs, app_id,
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      scale_factor));

  const AppServiceAppItem* app_item = FindArcItem(app_id);
  EXPECT_NE(nullptr, app_item);
  // This initiates async loading.
  app_item->icon().GetRepresentation(scale);

  WaitForIconUpdates(profile(), app_id);

  // Validate that icons are installed, have right content and icon is
  // refreshed for ARC app item.
  EXPECT_TRUE(IsIconCreated(
      profile(), prefs, app_id,
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      scale_factor));

  std::string png_data;
  EXPECT_TRUE(app_instance()->GetIconResponse(
      GetAppListIconDimensionForScaleFactor(scale_factor), &png_data));

  std::string icon_data;
  // Read the file from disk and compare with reference data.
  EXPECT_TRUE(base::ReadFileToString(icon_path, &icon_data));
  ASSERT_EQ(icon_data, png_data);
}

TEST_P(ArcAppModelBuilderTest, RemoveAppCleanUpFolder) {
  // Make sure we are on UI thread.
  ASSERT_TRUE(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  std::vector<arc::mojom::AppInfoPtr> apps;
  apps.emplace_back(fake_apps()[0]->Clone());

  const arc::mojom::AppInfo& app = *apps[0];
  const std::string app_id = ArcAppTest::GetAppId(app);
  const ui::ResourceScaleFactor scale_factor =
      ui::GetSupportedResourceScaleFactors()[0];

  // No app folder by default.
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(IsIconCreated(
      profile(), prefs, app_id,
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      scale_factor));

  SendRefreshAppList(apps);
  const base::FilePath app_path = prefs->GetAppPath(app_id);

  // Now send generated icon for the app.
  WaitForIconUpdates(profile(), app_id);
  EXPECT_TRUE(IsIconCreated(
      profile(), prefs, app_id,
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      scale_factor));

  // Send empty app list. This will delete app and its folder.
  SendRefreshAppList(std::vector<arc::mojom::AppInfoPtr>());
  // Process pending tasks. This performs multiple thread hops, so we need
  // to run it continuously until it is resolved.
  do {
    content::RunAllTasksUntilIdle();
  } while (IsIconCreated(
      profile(), prefs, app_id,
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      scale_factor));
}

TEST_P(ArcAppModelBuilderTest, LastLaunchTime) {
  // Make sure we are on UI thread.
  ASSERT_TRUE(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));
  ASSERT_GE(fake_apps().size(), 3U);

  SendRefreshAppList(fake_apps());
  const arc::mojom::AppInfo& app1 = *fake_apps()[0];
  const arc::mojom::AppInfo& app2 = *fake_apps()[1];
  const arc::mojom::AppInfo& app3 = *fake_apps()[2];
  const std::string id1 = ArcAppTest::GetAppId(app1);
  const std::string id2 = ArcAppTest::GetAppId(app2);
  const std::string id3 = ArcAppTest::GetAppId(app3);

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  std::unique_ptr<ArcAppListPrefs::AppInfo> app_info = prefs->GetApp(id1);
  ASSERT_NE(nullptr, app_info.get());

  EXPECT_EQ(base::Time(), app_info->last_launch_time);

  // Test direct setting last launch time.
  const base::Time before_time = base::Time::Now();
  prefs->SetLastLaunchTime(id1);

  app_info = prefs->GetApp(id1);
  ASSERT_NE(nullptr, app_info.get());
  EXPECT_GE(app_info->last_launch_time, before_time);

  // Test setting last launch time via LaunchApp.
  app_info = prefs->GetApp(id2);
  ASSERT_NE(nullptr, app_info.get());
  EXPECT_EQ(base::Time(), app_info->last_launch_time);

  base::Time time_before = base::Time::Now();
  arc::LaunchApp(TestingBrowserProcess::GetGlobal()->local_state(), profile(),
                 id2, ui::EF_NONE,
                 arc::UserInteractionType::NOT_USER_INITIATED);
  const base::Time time_after = base::Time::Now();

  app_info = prefs->GetApp(id2);
  ASSERT_NE(nullptr, app_info.get());
  ASSERT_LE(time_before, app_info->last_launch_time);
  ASSERT_GE(time_after, app_info->last_launch_time);

  // Test last launch time when app is started externally, not from App
  // Launcher.
  app_info = prefs->GetApp(id3);
  ASSERT_NE(nullptr, app_info.get());
  EXPECT_EQ(base::Time(), app_info->last_launch_time);
  time_before = base::Time::Now();
  app_instance()->SendTaskCreated(0, *fake_apps()[2], std::string());
  app_info = prefs->GetApp(id3);
  ASSERT_NE(nullptr, app_info.get());
  EXPECT_GE(app_info->last_launch_time, time_before);
}

// Makes sure that install time is set.
TEST_P(ArcAppModelBuilderTest, InstallTime) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  ASSERT_TRUE(fake_apps().size());

  const std::string app_id = ArcAppTest::GetAppId(*fake_apps()[0]);
  EXPECT_FALSE(prefs->GetApp(app_id));

  SendRefreshAppList(fake_apps());

  std::unique_ptr<ArcAppListPrefs::AppInfo> app_info = prefs->GetApp(app_id);
  ASSERT_TRUE(app_info);
  EXPECT_NE(base::Time(), app_info->install_time);
  EXPECT_LE(app_info->install_time, base::Time::Now());
}

TEST_P(ArcAppModelBuilderTest, AppLifeCycleEventsOnOptOut) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  arc::ConnectionObserver<arc::mojom::AppInstance>* const connection_observer =
      prefs;

  arc::MockArcAppListPrefsObserver observer;
  std::vector<arc::mojom::AppInfoPtr> apps;
  apps.emplace_back(fake_apps()[0]->Clone());
  const std::string app_id = ArcAppTest::GetAppId(*apps[0]);

  prefs->AddObserver(&observer);

  ArcAppListPrefs::AppInfo::SetIgnoreCompareInstallTimeForTesting(true);
  const ArcAppListPrefs::AppInfo expected_app_info_registered =
      GetAppInfoExpectation(*apps[0], true /* launchable */);

  ArcAppListPrefs::AppInfo expected_app_info_disabled =
      GetAppInfoExpectation(*apps[0], true /* launchable */);
  expected_app_info_disabled.ready = false;

  EXPECT_CALL(observer, OnAppRegistered(app_id, testing::_))
      .WillOnce([&](const std::string& app_id,
                    const ArcAppListPrefs::AppInfo& app_info) {
        EXPECT_EQ(app_info, expected_app_info_registered);
      });
  EXPECT_CALL(observer, OnAppStatesChanged(app_id, testing::_))
      .WillOnce(
          [&](const std::string& id, const ArcAppListPrefs::AppInfo& app_info) {
            EXPECT_EQ(app_info, expected_app_info_disabled);
          });
  EXPECT_CALL(observer, OnAppRemoved(app_id))
      .Times(arc::ShouldArcAlwaysStart() ? 0 : 1);
  EXPECT_CALL(observer, OnAppIconUpdated(testing::_, testing::_)).Times(0);
  EXPECT_CALL(observer, OnAppNameUpdated(testing::_, testing::_)).Times(0);
  EXPECT_CALL(observer, OnAppLastLaunchTimeUpdated(testing::_)).Times(0);

  app_instance()->SendRefreshAppList(apps);

  // On Opt-out ARC app instance is disconnected first and only then
  // notification that ARC is disabled called.
  connection_observer->OnConnectionClosed();
  SetArcPlayStoreEnabledForProfile(profile(), false);

  prefs->RemoveObserver(&observer);
}

TEST_P(ArcAppModelBuilderTest, AppLifeCycleEventsOnPackageListRefresh) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  arc::MockArcAppListPrefsObserver observer;
  prefs->AddObserver(&observer);

  // Refreshing the package list with hithero unseen packages should call
  // OnPackageInstalled.
  EXPECT_CALL(observer, OnPackageInstalled(testing::Field(
                            &arc::mojom::ArcPackageInfo::package_name,
                            fake_packages()[0]->package_name)))
      .Times(1);
  EXPECT_CALL(observer, OnPackageInstalled(testing::Field(
                            &arc::mojom::ArcPackageInfo::package_name,
                            fake_packages()[1]->package_name)))
      .Times(1);
  EXPECT_CALL(observer, OnPackageInstalled(testing::Field(
                            &arc::mojom::ArcPackageInfo::package_name,
                            fake_packages()[2]->package_name)))
      .Times(1);
  EXPECT_CALL(observer, OnPackageInstalled(testing::Field(
                            &arc::mojom::ArcPackageInfo::package_name,
                            fake_packages()[3]->package_name)))
      .Times(1);
  EXPECT_CALL(observer, OnPackageInstalled(testing::Field(
                            &arc::mojom::ArcPackageInfo::package_name,
                            fake_packages()[4]->package_name)))
      .Times(1);
  app_instance()->SendRefreshPackageList(
      ArcAppTest::ClonePackages(fake_packages()));

  // Refreshing the package list and omitting previously seen packages should
  // call OnPackageRemoved for the omitted packages only.
  EXPECT_CALL(observer,
              OnPackageRemoved(fake_packages()[0]->package_name, false))
      .Times(0);
  EXPECT_CALL(observer,
              OnPackageRemoved(fake_packages()[1]->package_name, false))
      .Times(1);
  EXPECT_CALL(observer,
              OnPackageRemoved(fake_packages()[2]->package_name, false))
      .Times(1);
  EXPECT_CALL(observer,
              OnPackageRemoved(fake_packages()[3]->package_name, false))
      .Times(1);
  EXPECT_CALL(observer,
              OnPackageRemoved(fake_packages()[4]->package_name, false))
      .Times(1);

  std::vector<arc::mojom::ArcPackageInfoPtr> packages;
  packages.push_back(fake_packages()[0].Clone());
  app_instance()->SendRefreshPackageList(std::move(packages));
  prefs->RemoveObserver(&observer);
}

TEST_P(ArcAppModelBuilderTest, ArcPackagesIsUpToDate) {
  const std::string package_name = "com.fakepackage.name";
  const arc::mojom::ArcPackageInfoPtr package = CreatePackage(package_name);

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  // kArcPackagesIsUpToDate is true by default.
  EXPECT_TRUE(
      profile()->GetPrefs()->GetBoolean(arc::prefs::kArcPackagesIsUpToDate));

  // kArcPackagesIsUpToDate is still true when the package list is refreshed.
  std::vector<arc::mojom::ArcPackageInfoPtr> packages;
  packages.push_back(package->Clone());
  app_instance()->SendRefreshPackageList(std::move(packages));
  EXPECT_TRUE(
      profile()->GetPrefs()->GetBoolean(arc::prefs::kArcPackagesIsUpToDate));

  // kArcPackagesIsUpToDate is set to false when installation starts.
  app_instance()->SendInstallationStarted(package_name);
  EXPECT_FALSE(
      profile()->GetPrefs()->GetBoolean(arc::prefs::kArcPackagesIsUpToDate));

  // kArcPackagesIsUpToDate is still false after installation finishes.
  app_instance()->SendInstallationFinished(package_name, true /* success */);
  EXPECT_FALSE(
      profile()->GetPrefs()->GetBoolean(arc::prefs::kArcPackagesIsUpToDate));

  // kArcPackagesIsUpToDate is set to true after the installed package is added.
  AddPackage(CreatePackage(package_name));
  EXPECT_TRUE(
      profile()->GetPrefs()->GetBoolean(arc::prefs::kArcPackagesIsUpToDate));
}

TEST_P(ArcAppModelBuilderRecreate, AppModelRestart) {
  // No apps on initial start.
  ValidateHaveApps(std::vector<arc::mojom::AppInfoPtr>());

  // Send info about all fake apps except last.
  std::vector<arc::mojom::AppInfoPtr> apps1;
  for (size_t i = 0; i < fake_apps().size() - 1; i++)
    apps1.emplace_back(fake_apps()[i]->Clone());
  SendRefreshAppList(apps1);
  // Model has refreshed apps.
  ValidateHaveApps(apps1);
  EXPECT_EQ(apps1.size(), GetArcItemCount());

  // Simulate restart.
  RestartArc();

  // On restart new model contains last apps.
  ValidateHaveApps(apps1);
  EXPECT_EQ(apps1.size(), GetArcItemCount());

  // Now refresh old apps with new one.
  SendRefreshAppList(fake_apps());
  ValidateHaveApps(fake_apps());
  EXPECT_EQ(fake_apps().size(), GetArcItemCount());
}

TEST_P(ArcAppModelBuilderRecreate, AppsNotReportedNextSessionDisabled) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  // Register one app first.
  std::vector<arc::mojom::AppInfoPtr> apps;
  apps.emplace_back(fake_apps()[0]->Clone());
  const std::string app_id = ArcAppTest::GetAppId(*apps[0]);
  SendRefreshAppList(apps);

  // We will wait for default apps manually once observer is set.
  arc_app_test()->set_wait_default_apps(false);
  arc_app_test()->set_activate_arc_on_start(false);
  StopArc();
  // Disable ARC in between sessions. Use Prefs directly to avoid DCHECK in
  // SetArcPlayStoreEnabledForProfile because StopArc() tears down user mapping.
  profile()->GetPrefs()->SetBoolean(arc::prefs::kArcEnabled, false);
  StartArc();

  prefs = ArcAppListPrefs::Get(profile());

  arc::MockArcAppListPrefsObserver observer;
  prefs->AddObserver(&observer);
  EXPECT_CALL(observer, OnAppRegistered(app_id, testing::_)).Times(0);
  EXPECT_CALL(observer, OnAppRemoved(app_id)).Times(0);

  arc_app_test()->WaitForDefaultApps();
  prefs->RemoveObserver(&observer);
}

TEST_P(ArcPlayStoreAppTest, PlayStore) {
  ASSERT_TRUE(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  std::unique_ptr<ArcAppListPrefs::AppInfo> app_info =
      prefs->GetApp(arc::kPlayStoreAppId);
  if (GetArcState() != ArcState::ARC_WITHOUT_PLAY_STORE) {
    // Make sure PlayStore is available.
    ASSERT_TRUE(app_info);
    EXPECT_FALSE(app_info->ready);
  } else {
    // By default Play Store is not available in case no Play Store mode. But
    // explicitly adding it makes it appear as an ordinal app.
    EXPECT_FALSE(app_info);
  }

  SendPlayStoreApp();

  app_info = prefs->GetApp(arc::kPlayStoreAppId);
  ASSERT_TRUE(app_info);
  EXPECT_TRUE(app_info->ready);

  // TODO(victorhsieh): Opt-out on Persistent ARC is special.  Skip until
  // implemented.
  if (arc::ShouldArcAlwaysStart())
    return;
  SetArcPlayStoreEnabledForProfile(profile(), false);

  app_info = prefs->GetApp(arc::kPlayStoreAppId);
  ASSERT_TRUE(app_info);
  EXPECT_FALSE(app_info->ready);

  arc::LaunchApp(TestingBrowserProcess::GetGlobal()->local_state(), profile(),
                 arc::kPlayStoreAppId, ui::EF_NONE,
                 arc::UserInteractionType::NOT_USER_INITIATED);
  EXPECT_TRUE(arc::IsArcPlayStoreEnabledForProfile(profile()));
}

TEST_P(ArcPlayStoreAppTest, PaiStarter) {
  ASSERT_TRUE(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  bool pai_started = false;

  arc::ArcPaiStarter starter1(profile());
  EXPECT_FALSE(starter1.started());
  EXPECT_EQ(app_instance()->start_pai_request_count(), 0);

  starter1.AddOnStartCallback(
      base::BindOnce(&OnPaiStartedCallback, &pai_started));
  EXPECT_FALSE(pai_started);

  arc::ArcSessionManager* session_manager = arc::ArcSessionManager::Get();
  ASSERT_TRUE(session_manager);

  // PAI starter is not expected for ARC without the Play Store.
  if (GetArcState() == ArcState::ARC_WITHOUT_PLAY_STORE) {
    EXPECT_FALSE(session_manager->pai_starter());
    return;
  }

  ASSERT_TRUE(session_manager->pai_starter());
  EXPECT_FALSE(session_manager->pai_starter()->started());

  SendPlayStoreApp();

  EXPECT_TRUE(starter1.started());
  EXPECT_TRUE(pai_started);

  // Test that callback is called immediately in case PAI was already started.
  pai_started = false;
  starter1.AddOnStartCallback(
      base::BindOnce(&OnPaiStartedCallback, &pai_started));
  EXPECT_TRUE(pai_started);

  EXPECT_TRUE(session_manager->pai_starter()->started());
  EXPECT_EQ(app_instance()->start_pai_request_count(), 2);

  arc::ArcPaiStarter starter2(profile());
  EXPECT_TRUE(starter2.started());
  EXPECT_EQ(app_instance()->start_pai_request_count(), 3);
}

// Validates that PAI is started on the next session start if it was not started
// during the previous sessions for some reason.
TEST_P(ArcPlayStoreAppTest, StartPaiOnNextRun) {
  if (GetArcState() == ArcState::ARC_WITHOUT_PLAY_STORE)
    return;

  arc::ArcSessionManager* session_manager = arc::ArcSessionManager::Get();
  ASSERT_TRUE(session_manager);

  arc::ArcPaiStarter* pai_starter = session_manager->pai_starter();
  ASSERT_TRUE(pai_starter);
  EXPECT_FALSE(pai_starter->started());

  // Session ended without PAI starts.
  session_manager->Shutdown();

  // Simulate ARC restart.
  RestartArc();

  // PAI was not started during the previous session due the lock status and
  // should be available now.
  session_manager = arc::ArcSessionManager::Get();
  pai_starter = session_manager->pai_starter();
  ASSERT_TRUE(pai_starter);

  SendPlayStoreApp();
  EXPECT_TRUE(pai_starter->started());

  // Simulate the next ARC restart.
  RestartArc();

  // PAI was started during the previous session and should not be available
  // now.
  session_manager = arc::ArcSessionManager::Get();
  pai_starter = session_manager->pai_starter();
  EXPECT_FALSE(pai_starter);
}

// Validates that PAI is not started in case it is explicitly disabled.
TEST_P(ArcPlayStoreAppTest, StartPaiDisabled) {
  if (GetArcState() == ArcState::ARC_WITHOUT_PLAY_STORE)
    return;

  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      ash::switches::kArcDisablePlayAutoInstall);

  arc::ArcSessionManager* session_manager = arc::ArcSessionManager::Get();
  ASSERT_TRUE(session_manager);

  arc::ArcPaiStarter* pai_starter = session_manager->pai_starter();
  ASSERT_TRUE(pai_starter);
  EXPECT_FALSE(pai_starter->started());
  SendPlayStoreApp();
  EXPECT_FALSE(pai_starter->started());
}

TEST_P(ArcPlayStoreAppTest, PaiStarterOnError) {
  // No PAI starter without Play Store.
  if (GetArcState() == ArcState::ARC_WITHOUT_PLAY_STORE)
    return;

  arc::ArcSessionManager* const session_manager = arc::ArcSessionManager::Get();
  ASSERT_NE(nullptr, session_manager);
  arc::ArcPaiStarter* const pai_starter = session_manager->pai_starter();
  ASSERT_NE(nullptr, pai_starter);
  EXPECT_FALSE(pai_starter->started());

  app_instance()->set_pai_state_response(arc::mojom::PaiFlowState::NO_APPS);

  SendPlayStoreApp();

  EXPECT_FALSE(pai_starter->started());
  int pai_request_expected = 1;
  EXPECT_EQ(pai_request_expected, app_instance()->start_pai_request_count());

  // Verify retry and all possible errors.
  for (int error_state = static_cast<int>(arc::mojom::PaiFlowState::UNKNOWN);
       error_state <= static_cast<int>(arc::mojom::PaiFlowState::kMaxValue);
       ++error_state) {
    app_instance()->set_pai_state_response(
        static_cast<arc::mojom::PaiFlowState>(error_state));
    pai_starter->TriggerRetryForTesting();
    EXPECT_FALSE(pai_starter->started());
    EXPECT_EQ(++pai_request_expected,
              app_instance()->start_pai_request_count());
  }

  // Now return success and verify it is started.
  app_instance()->set_pai_state_response(arc::mojom::PaiFlowState::SUCCEEDED);
  pai_starter->TriggerRetryForTesting();
  EXPECT_TRUE(pai_starter->started());
  EXPECT_EQ(++pai_request_expected, app_instance()->start_pai_request_count());
}

TEST_P(ArcPlayStoreAppTest, PaiStarterResetsPendingOnDisconnect) {
  if (GetArcState() == ArcState::ARC_WITHOUT_PLAY_STORE) {
    return;
  }

  arc::ArcSessionManager* const session_manager = arc::ArcSessionManager::Get();
  ASSERT_NE(nullptr, session_manager);
  arc::ArcPaiStarter* const pai_starter = session_manager->pai_starter();
  ASSERT_NE(nullptr, pai_starter);
  EXPECT_FALSE(pai_starter->started());

  bool pai_started = false;
  pai_starter->AddOnStartCallback(
      base::BindOnce(&OnPaiStartedCallback, &pai_started));

  // Simulate an in-flight PAI request whose response is dropped when ARC shuts
  // down (e.g. post-OOBE ARCVM shutdown on 4GB devices).
  app_instance()->set_defer_pai_response(true);
  SendPlayStoreApp();
  EXPECT_FALSE(pai_starter->started());
  EXPECT_FALSE(pai_started);
  EXPECT_EQ(1, app_instance()->start_pai_request_count());

  // A duplicate Play Store ready event while the request is in flight must not
  // send a second PAI request.
  SendPlayStoreApp();
  EXPECT_EQ(1, app_instance()->start_pai_request_count());

  // Disconnecting ARC clears `pending_` and invalidates the in-flight callback.
  // A late response from the closed instance must be ignored rather than
  // hitting CHECK(pending_) or marking PAI as started.
  arc_app_test()->StopArcInstance();
  auto stale_callback = app_instance()->TakePendingPaiCallback();
  ASSERT_FALSE(stale_callback.is_null());
  std::move(stale_callback).Run(arc::mojom::PaiFlowState::SUCCEEDED);
  EXPECT_FALSE(pai_starter->started());
  EXPECT_FALSE(pai_started);

  // Reconnecting ARC and making Play Store ready again should retry PAI on the
  // new AppInstance rather than staying stuck in the pending state.
  arc_app_test()->RestartArcInstance();
  SendPlayStoreApp();
  EXPECT_TRUE(pai_starter->started());
  EXPECT_TRUE(pai_started);
  EXPECT_EQ(1, app_instance()->start_pai_request_count());
}

TEST_P(ArcPlayStoreAppTest, PaiStarterStopsRetryTimerOnDisconnect) {
  if (GetArcState() == ArcState::ARC_WITHOUT_PLAY_STORE) {
    return;
  }

  arc::ArcSessionManager* const session_manager = arc::ArcSessionManager::Get();
  ASSERT_NE(nullptr, session_manager);
  arc::ArcPaiStarter* const pai_starter = session_manager->pai_starter();
  ASSERT_NE(nullptr, pai_starter);

  app_instance()->set_pai_state_response(arc::mojom::PaiFlowState::NO_APPS);
  SendPlayStoreApp();
  EXPECT_FALSE(pai_starter->started());
  EXPECT_TRUE(pai_starter->IsRetryScheduledForTesting());

  // Disconnecting while waiting for retry stops `retry_timer_` even when
  // `pending_` is false.
  arc_app_test()->StopArcInstance();
  EXPECT_FALSE(pai_starter->IsRetryScheduledForTesting());

  arc_app_test()->RestartArcInstance();
  SendPlayStoreApp();
  EXPECT_TRUE(pai_starter->started());
  EXPECT_EQ(1, app_instance()->start_pai_request_count());
}

TEST_P(ArcPlayStoreAppTest,
       PaiStarterResetsPendingOnDisconnectAfterPlayStoreNotReady) {
  if (GetArcState() == ArcState::ARC_WITHOUT_PLAY_STORE) {
    return;
  }

  ArcAppListPrefs* const prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);
  arc::ArcSessionManager* const session_manager = arc::ArcSessionManager::Get();
  ASSERT_NE(nullptr, session_manager);
  arc::ArcPaiStarter* const pai_starter = session_manager->pai_starter();
  ASSERT_NE(nullptr, pai_starter);

  app_instance()->set_defer_pai_response(true);
  SendPlayStoreApp();
  EXPECT_EQ(1, app_instance()->start_pai_request_count());

  // An app list refresh omitting Play Store clears `ready_apps_` without
  // notifying OnAppStatesChanged() because Play Store is a default app.
  SendRefreshAppList({});
  std::unique_ptr<ArcAppListPrefs::AppInfo> play_store =
      prefs->GetApp(arc::kPlayStoreAppId);
  ASSERT_NE(nullptr, play_store);
  EXPECT_FALSE(play_store->ready);

  arc_app_test()->StopArcInstance();
  auto stale_callback = app_instance()->TakePendingPaiCallback();
  ASSERT_FALSE(stale_callback.is_null());
  std::move(stale_callback).Run(arc::mojom::PaiFlowState::SUCCEEDED);
  EXPECT_FALSE(pai_starter->started());

  arc_app_test()->RestartArcInstance();
  SendPlayStoreApp();
  EXPECT_TRUE(pai_starter->started());
  EXPECT_EQ(1, app_instance()->start_pai_request_count());
}

TEST_P(ArcPlayStoreAppTest,
       FastAppReinstallStarterUserFinishesSelectionBeforePlayStore) {
  ASSERT_TRUE(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  arc::ArcFastAppReinstallStarter starter1(profile(), profile()->GetPrefs());
  EXPECT_FALSE(starter1.started());
  EXPECT_EQ(0, app_instance()->start_fast_app_reinstall_request_count());

  arc::ArcSessionManager* session_manager = arc::ArcSessionManager::Get();
  ASSERT_TRUE(session_manager);

  // Fast App Reinstall starter is not expected for ARC without the Play Store.
  if (GetArcState() == ArcState::ARC_WITHOUT_PLAY_STORE) {
    EXPECT_FALSE(session_manager->fast_app_resintall_starter());
    return;
  }

  ASSERT_TRUE(session_manager->fast_app_resintall_starter());
  EXPECT_FALSE(session_manager->fast_app_resintall_starter()->started());

  // Fast App Reinstall is not expected to start when the user finishes
  // selection without the Play Store.
  base::ListValue package_list;
  package_list.Append("fake_package_name");
  profile()->GetPrefs()->SetList(arc::prefs::kArcFastAppReinstallPackages,
                                 std::move(package_list));
  starter1.OnAppsSelectionFinished();
  EXPECT_FALSE(starter1.started());
  EXPECT_EQ(0, app_instance()->start_fast_app_reinstall_request_count());

  SendPlayStoreApp();

  EXPECT_TRUE(starter1.started());
  EXPECT_EQ(2, app_instance()->start_fast_app_reinstall_request_count());

  arc::ArcFastAppReinstallStarter starter2(profile(), profile()->GetPrefs());
  EXPECT_TRUE(starter2.started());
  EXPECT_EQ(3, app_instance()->start_fast_app_reinstall_request_count());
}

TEST_P(ArcPlayStoreAppTest,
       FastAppReinstallStarterUserFinishesSelectionAfterPlayStore) {
  ASSERT_TRUE(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  arc::ArcFastAppReinstallStarter starter1(profile(), profile()->GetPrefs());
  EXPECT_FALSE(starter1.started());
  EXPECT_EQ(0, app_instance()->start_fast_app_reinstall_request_count());

  arc::ArcSessionManager* session_manager = arc::ArcSessionManager::Get();
  ASSERT_TRUE(session_manager);

  // Fast App Reinstall starter is not expected for ARC without the Play Store.
  if (GetArcState() == ArcState::ARC_WITHOUT_PLAY_STORE) {
    EXPECT_FALSE(session_manager->fast_app_resintall_starter());
    return;
  }

  ASSERT_TRUE(session_manager->fast_app_resintall_starter());
  EXPECT_FALSE(session_manager->fast_app_resintall_starter()->started());

  SendPlayStoreApp();

  // Fast App Reinstall is not expected to start when the user has not finished
  // selection.
  EXPECT_FALSE(starter1.started());
  EXPECT_EQ(0, app_instance()->start_fast_app_reinstall_request_count());

  base::ListValue package_list;
  package_list.Append("fake_package_name");
  profile()->GetPrefs()->SetList(arc::prefs::kArcFastAppReinstallPackages,
                                 std::move(package_list));
  starter1.OnAppsSelectionFinished();
  // Fast App Reinstall is expected to start right after user finishes selection
  // after Play Store is ready.
  EXPECT_TRUE(starter1.started());
  EXPECT_EQ(1, app_instance()->start_fast_app_reinstall_request_count());

  arc::ArcFastAppReinstallStarter starter2(profile(), profile()->GetPrefs());
  EXPECT_TRUE(starter2.started());
  EXPECT_EQ(2, app_instance()->start_fast_app_reinstall_request_count());
}

// Test that icon is correctly extracted for shelf group.
TEST_P(ArcAppModelBuilderTest, IconLoaderForShelfGroup) {
  std::vector<arc::mojom::AppInfoPtr> apps;
  apps.emplace_back(fake_apps()[0]->Clone());
  const std::string app_id = ArcAppTest::GetAppId(*apps[0]);

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  SendRefreshAppList(apps);
  // Trigger icon loading. This is needed because icon loading is triggered
  // when AppServiceAppItem is added to UI but there is no UI in unit tests.
  model_updater()->LoadAppIcon(app_id);
  content::RunAllTasksUntilIdle();

  // Store number of requests generated during the App List item creation. Same
  // request will not be re-sent without clearing the request record in
  // ArcAppListPrefs.
  const size_t initial_icon_request_count =
      app_instance()->icon_requests().size();

  std::vector<arc::mojom::ShortcutInfo> shortcuts =
      arc_app_test()->fake_shortcuts();
  shortcuts.resize(1);
  shortcuts[0].intent_uri +=
      ";S.org.chromium.arc.shelf_group_id=arc_app_test_shelf_group;end";
  SendInstallShortcuts(shortcuts);
  const std::string shortcut_id = ArcAppTest::GetAppId(shortcuts[0]);
  content::RunAllTasksUntilIdle();

  const std::string id_shortcut_exist =
      arc::ArcAppShelfId("arc_app_test_shelf_group", app_id).ToString();
  const std::string id_shortcut_absent =
      arc::ArcAppShelfId("arc_app_test_shelf_group_absent", app_id).ToString();

  FakeAppIconLoaderDelegate delegate;
  AppServiceAppIconLoader icon_loader(
      profile(),
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      &delegate);
  EXPECT_EQ(0UL, delegate.update_image_count());

  // Fetch original app icon.
  icon_loader.FetchImage(app_id);
  delegate.WaitForIconUpdates(1);
  EXPECT_EQ(app_id, delegate.app_id());
  const gfx::ImageSkia app_icon = delegate.image();

  // Shortcut exists, icon is requested from shortcut.
  icon_loader.FetchImage(id_shortcut_exist);
  // Icon was sent on request and loader should be updated.
  delegate.WaitForIconUpdates(2);
  EXPECT_EQ(id_shortcut_exist, delegate.app_id());

  // Validate that fetched shortcut icon for existing shortcut does not match
  // referenced app icon.
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(gfx::test::AreBitmapsEqual(
      app_icon.GetRepresentation(1.0f).GetBitmap(),
      delegate.image().GetRepresentation(1.0f).GetBitmap()));

  content::RunAllTasksUntilIdle();
  const size_t shortcut_request_count =
      app_instance()->shortcut_icon_requests().size();
  EXPECT_NE(0U, shortcut_request_count);
  EXPECT_EQ(initial_icon_request_count, app_instance()->icon_requests().size());
  for (const auto& request : app_instance()->shortcut_icon_requests())
    EXPECT_EQ(shortcuts[0].icon_resource_id, request->icon_resource_id());

  // Fallback when shortcut is not found for shelf group id, use app id instead.
  // Remove the IconRequestRecord for |app_id| to observe the icon request for
  // |app_id| is re-sent.
  MaybeRemoveIconRequestRecord(app_id);
  icon_loader.FetchImage(id_shortcut_absent);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(shortcut_request_count,
            app_instance()->shortcut_icon_requests().size());

  // Validate that fetched shortcut icon for absent shortcut contains referenced
  // app icon.
  EXPECT_TRUE(gfx::test::AreBitmapsEqual(
      app_icon.GetRepresentation(1.0f).GetBitmap(),
      delegate.image().GetRepresentation(1.0f).GetBitmap()));
}

// Test that icon is correctly updated for suspended/non-suspended app.
TEST_P(ArcAppModelBuilderTest, IconLoaderForSuspendedApps) {
  std::vector<arc::mojom::AppInfoPtr> apps;
  apps.emplace_back(fake_apps()[0]->Clone());
  const std::string app_id = ArcAppTest::GetAppId(*apps[0]);

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  FakeAppIconLoaderDelegate delegate;
  AppServiceAppIconLoader icon_loader(
      profile(),
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      &delegate);

  SendRefreshAppList(apps);
  content::RunAllTasksUntilIdle();

  icon_loader.FetchImage(app_id);
  delegate.WaitForIconUpdates(1);

  const gfx::ImageSkia app_normal_icon = delegate.image();

  const size_t update_count = delegate.update_image_count();
  // Now switch to suspended mode. Image is updated inline because primary icon
  // is loaded and we only apply gray effect.
  apps[0]->suspended = true;
  SendPackageAppListRefreshed(apps[0]->package_name, apps);
  // One more update as suspended app icon turned grey.
  delegate.WaitForIconUpdates(update_count + 1);

  // We should have different icons.
  EXPECT_FALSE(gfx::test::AreBitmapsEqual(
      app_normal_icon.GetRepresentation(1.0f).GetBitmap(),
      delegate.image().GetRepresentation(1.0f).GetBitmap()));

  // Now switch back to normal mode.
  apps[0]->suspended = false;
  SendPackageAppListRefreshed(apps[0]->package_name, apps);
  // One more update as the app icon turned back to normal.
  delegate.WaitForIconUpdates(update_count + 2);

  // Wait to verify no more icon updates.
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(update_count + 2, delegate.update_image_count());

  // Icon should be restored to normal
  EXPECT_TRUE(gfx::test::AreBitmapsEqual(
      app_normal_icon.GetRepresentation(1.0f).GetBitmap(),
      delegate.image().GetRepresentation(1.0f).GetBitmap()));
}

// If the cached icon file is corrupted, we expect send request to ARC for a new
// icon.
TEST_P(ArcAppModelBuilderTest, IconLoaderWithBadIcon) {
  std::vector<arc::mojom::AppInfoPtr> apps;
  apps.emplace_back(fake_apps()[0]->Clone());
  const std::string app_id = ArcAppTest::GetAppId(*apps[0]);

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  app_instance()->set_icon_response_type(
      arc::FakeAppInstance::IconResponseType::ICON_RESPONSE_SEND_BAD);

  // When calling SendRefreshAppList to add the fake apps, AppServiceAppItem
  // could load the icon by calling ArcAppIcon, so override the icon loader
  // temporarily to avoid calling ArcAppIcon. Otherwise, it might affect
  // the test result when calling AppServiceAppIconLoader to load the icon.
  apps::AppServiceProxy* proxy =
      apps::AppServiceProxyFactory::GetForProfile(profile());
  apps::StubIconLoader stub_icon_loader;
  apps::IconLoader* old_icon_loader =
      proxy->OverrideInnerIconLoaderForTesting(&stub_icon_loader);

  SendRefreshAppList(apps);
  content::RunAllTasksUntilIdle();
  proxy->OverrideInnerIconLoaderForTesting(old_icon_loader);

  // Store number of requests generated during the App List item creation. Same
  // request will not be re-sent without clearing the request record in
  // ArcAppListPrefs.
  const size_t initial_icon_request_count =
      app_instance()->icon_requests().size();

  FakeAppIconLoaderDelegate delegate;
  AppServiceAppIconLoader icon_loader(
      profile(),
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      &delegate);
  icon_loader.FetchImage(app_id);

  // So far Icon update is not expected because of bad icon.
  EXPECT_EQ(delegate.update_image_count(), 0U);

  MaybeRemoveIconRequestRecord(app_id);

  // Install Bad image.
  const std::vector<ui::ResourceScaleFactor>& scale_factors =
      ui::GetSupportedResourceScaleFactors();
  AppServiceAppItem* app_item = FindArcItem(app_id);
  for (const auto scale_factor : scale_factors) {
    // Force the icon to be loaded.
    app_item->icon().GetRepresentation(
        ui::GetScaleForResourceScaleFactor(scale_factor));
    WaitForIconCreation(
        profile(), prefs, app_id,
        ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
        scale_factor);
  }

  // After clear request record related to |app_id|, when bad icon is installed,
  // decoding failure will trigger re-sending new icon request to ARC.
  EXPECT_TRUE(app_instance()->icon_requests().size() >
              initial_icon_request_count);
  for (size_t i = initial_icon_request_count;
       i < app_instance()->icon_requests().size(); ++i) {
    const auto& request = app_instance()->icon_requests()[i];
    EXPECT_TRUE(request->IsForApp(*apps[0]));
  }

  // Icon update is not expected because of bad icon.
  EXPECT_EQ(delegate.update_image_count(), 0U);
}

TEST_P(ArcAppModelBuilderTest, IconLoader) {
  std::vector<arc::mojom::AppInfoPtr> apps;
  apps.emplace_back(fake_apps()[0]->Clone());
  const std::string app_id = ArcAppTest::GetAppId(*apps[0]);

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  app_instance()->SendRefreshAppList(apps);

  model_updater()->LoadAppIcon(app_id);

  // Wait AppServiceAppItem to finish loading icon, otherwise, the test result
  // could be flaky, because the update image count could include the icon
  // updates by AppServiceAppItem.
  model_updater()->WaitForIconUpdates(1);

  FakeAppIconLoaderDelegate delegate;
  AppServiceAppIconLoader icon_loader(
      profile(),
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      &delegate);
  EXPECT_EQ(0UL, delegate.update_image_count());
  icon_loader.FetchImage(app_id);

  delegate.WaitForIconUpdates(1);

  // Validate loaded image.
  EXPECT_EQ(app_id, delegate.app_id());
  ValidateIcon(
      delegate.image(),
      ash::SharedAppListConfig::instance().default_grid_icon_dimension());
}

TEST_P(ArcDefaultAppTest, LoadAdaptiveIcon) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  const std::string app_id = ArcAppTest::GetAppId(*fake_default_apps()[0]);

  SendRefreshAppList(fake_default_apps());

  // Trigger icon loading. This is needed because icon loading is triggered when
  // AppServiceAppItem is added to UI but there is no UI in unit tests.
  model_updater()->LoadAppIcon(app_id);
  model_updater()->WaitForIconUpdates(1);

  gfx::ImageSkia src_image_skia;
  GenerateAppIcon(src_image_skia);

  VerifyIcon(src_image_skia, model_updater()->FindItem(app_id)->icon());
}

TEST_P(ArcAppModelIconTest, LoadManyIcons) {
  // Remove ARC apps installed as default to avoid test flaky due to update
  // those default app icons.
  RemoveArcApps(profile(), model_updater());

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  int app_count = 500;
  std::vector<std::string> app_ids;
  CreateFakeApps(app_count, app_ids);

  // Remove ArcAppIcon cache From apps::ArcIconOnceLoader to re-load all icons
  // to simulate the system reboot case.
  RemoveAppsFromIconLoader(app_ids);

  LoadIconsWithIconLoader(app_ids, app_count);
}

TEST_P(ArcAppModelIconTest, LoadManyIconsWithSomeBadIcons) {
  // Remove ARC apps installed as default to avoid test flaky due to update
  // those default app icons.
  RemoveArcApps(profile(), model_updater());

  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  int app_count = 500;
  std::vector<std::string> app_ids;
  CreateFakeApps(app_count, app_ids);

  int bad_icon_app_count = 10;
  // The app_id should start at the end, after 3 fake apps, and |app_count|
  // apps.
  CreateFakeAppsWithBadIcons(bad_icon_app_count, fake_apps().size() + app_count,
                             app_ids);

  // Remove ArcAppIcon cache From apps::ArcIconOnceLoader to re-load all icons
  // to simulate the system reboot case.
  RemoveAppsFromIconLoader(app_ids);

  app_instance()->set_icon_response_type(
      arc::FakeAppInstance::IconResponseType::ICON_RESPONSE_SEND_GOOD);

  for (size_t i = app_count; i < app_ids.size(); i++)
    MaybeRemoveIconRequestRecord(app_ids[i]);

  FakeAppIconLoaderDelegate delegate;
  AppServiceAppIconLoader icon_loader(
      profile(), extension_misc::EXTENSION_ICON_MEDIUM, &delegate);
  for (auto& app_id : app_ids)
    icon_loader.FetchImage(app_id);
  delegate.WaitForIconLoaded(app_ids, extension_misc::EXTENSION_ICON_MEDIUM);
}

TEST_P(ArcAppModelBuilderTest, IconLoaderCompressed) {
  std::vector<arc::mojom::AppInfoPtr> apps;
  apps.emplace_back(fake_apps()[0]->Clone());
  const std::string app_id = ArcAppTest::GetAppId(*apps[0]);
  const int icon_size =
      ash::SharedAppListConfig::instance().default_grid_icon_dimension();

  SendRefreshAppList(apps);

  base::RunLoop run_loop;

  apps::AppServiceProxy* proxy =
      apps::AppServiceProxyFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, proxy);

  proxy->LoadIcon(
      app_id, apps::IconType::kCompressed, icon_size,
      false /*allow_placeholder_icon*/,
      base::BindLambdaForTesting([&](apps::IconValuePtr icon_value) {
        EXPECT_EQ(apps::IconType::kCompressed, icon_value->icon_type);
        std::vector<uint8_t> png_data = icon_value->compressed;
        std::string compressed(png_data.begin(), png_data.end());
        // Check that |compressed| starts with the 8-byte PNG magic string.
        EXPECT_EQ(compressed.substr(0, 8), "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a");
        run_loop.Quit();
      }));
  run_loop.Run();
}

TEST_P(ArcAppModelIconTest, IconInvalidation) {
  ArcAppListPrefs* const prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  const std::string app_id = StartApp(1 /* package_version */);
  WaitForIconUpdates(profile(), app_id);

  // Simulate ARC restart.
  RestartArc();
  StartApp(1 /* package_version */);

  // No icon update requests on restart. Icons were not invalidated.
  EXPECT_TRUE(app_instance()->icon_requests().empty());
  // Force the system to display the icons for all supported scale factors (100%
  // and 200%). This triggers 2 requests.
  WaitForIconUpdates(profile(), app_id);

  // Send new apps for the package. This should invalidate package icons. This
  // call also triggers an additional 2 requests.
  UpdatePackage(2 /* package_version */);

  // UpdatePackage(2) triggers an asynchronous invalidation of the on-disk icon
  // cache. We must wait for these background cleanup tasks to complete.
  // Otherwise, the subsequent LoadAppIcon call might see an inconsistent cache
  // state and trigger redundant Mojo requests, causing a flake in the following
  // call to EnsureIconsUpdated(), in which 6 requests are counted instead of 4.
  content::RunAllTasksUntilIdle();

  model_updater()->LoadAppIcon(app_id);
  WaitForIconUpdate();

  // All in all 2 + 2 = 4 requests were triggered so far.
  EnsureIconsUpdated();

  // Simulate ARC restart again.
  RestartArc();
  StartApp(2 /* package_version */);

  // No new icon update requests on restart. Icons were invalidated and updated.
  EXPECT_TRUE(app_instance()->icon_requests().empty());
}

// TODO(crbug.com/40853365): Flaky.
TEST_P(ArcAppModelIconTest, DISABLED_IconInvalidationOnFrameworkUpdate) {
  ArcAppListPrefs* const prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  std::vector<arc::mojom::AppInfoPtr> apps;
  apps.emplace_back(test_app());
  const std::string app_id = ArcAppTest::GetAppId(*apps[0]);
  SendRefreshAppList(apps);

  std::vector<arc::mojom::ArcPackageInfoPtr> packages;
  packages.emplace_back(CreatePackage(apps[0]->package_name));
  packages.emplace_back(
      CreatePackageWithVersion(kFrameworkPackageName, kFrameworkNycVersion));
  app_instance()->SendRefreshPackageList(std::move(packages));

  const std::vector<ui::ResourceScaleFactor>& scale_factors =
      ui::GetSupportedResourceScaleFactors();
  WaitForIconUpdates(profile(), app_id,
                     scale_factors.size() + kDefaultIconUpdateCount);

  RestartArc();

  SendRefreshAppList(apps);

  // Framework is the same, no update.
  packages.emplace_back(CreatePackage(apps[0]->package_name));
  packages.emplace_back(
      CreatePackageWithVersion(kFrameworkPackageName, kFrameworkNycVersion));
  app_instance()->SendRefreshPackageList(std::move(packages));

  EXPECT_TRUE(app_instance()->icon_requests().empty());

  RestartArc();

  SendRefreshAppList(apps);

  // Framework was updated, app icons should be updated even app's package is
  // the same.
  packages.emplace_back(CreatePackage(apps[0]->package_name));
  packages.emplace_back(
      CreatePackageWithVersion(kFrameworkPackageName, kFrameworkPiVersion));
  app_instance()->SendRefreshPackageList(std::move(packages));

  model_updater()->LoadAppIcon(app_id);
  content::RunAllTasksUntilIdle();

  EXPECT_FALSE(app_instance()->icon_requests().empty());
  EnsureIconsUpdated();
}

// This verifies that app icons are invalidated in case icon version was
// changed which means ARC sends icons using updated processing.
// TODO(crbug.com/40865778): Flaky.
TEST_P(ArcAppModelIconTest, DISABLED_IconInvalidationOnIconVersionUpdate) {
  ArcAppListPrefs* const prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  const std::string app_id = StartApp(1 /* package_version */);

  // Trigger icon loading. This is needed because icon loading is triggered
  // when AppServiceAppItem is added to UI but there is no UI in unit tests.
  model_updater()->LoadAppIcon(app_id);
  WaitForIconUpdate();

  // Simulate ARC restart.
  RestartArc();
  // Simulate new icons version.
  ArcAppListPrefs::UprevCurrentIconsVersionForTesting();
  StartApp(1 /* package_version */);

  model_updater()->LoadAppIcon(app_id);
  WaitForIconUpdate();

  // Requests to reload icons are issued for all supported scales.
  EnsureIconsUpdated();

  // Next start should be without invalidation.
  RestartArc();
  StartApp(1 /* package_version */);

  // No new icon update requests on restart. Icons were invalidated and updated.
  EXPECT_TRUE(app_instance()->icon_requests().empty());
}

// TODO(crbug.com/1005069) Disabled on Chrome OS due to flake
TEST_P(ArcAppModelIconTest, DISABLED_IconLoadNonSupportedScales) {
  ArcAppListPrefs* const prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  const std::string app_id = StartApp(1 /* package_version */);

  FakeAppIconLoaderDelegate delegate;
  AppServiceAppIconLoader icon_loader(
      profile(),
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      &delegate);
  icon_loader.FetchImage(app_id);
  // Expected 1 update with default image and 2 representations should be
  // allocated.
  EXPECT_EQ(1U, delegate.update_image_count());
  gfx::ImageSkia app_icon = delegate.image();
  EXPECT_EQ(2U, app_icon.image_reps().size());
  EXPECT_TRUE(app_icon.HasRepresentation(1.0f));
  EXPECT_TRUE(app_icon.HasRepresentation(2.0f));

  // Request non-supported scales. Cached supported representations with
  // default image should be used. 1.0 is used to scale 1.15 and
  // 2.0 is used to scale 1.25.
  app_icon.GetRepresentation(1.15f);
  app_icon.GetRepresentation(1.25f);
  EXPECT_EQ(1U, delegate.update_image_count());
  EXPECT_EQ(4U, app_icon.image_reps().size());
  EXPECT_TRUE(app_icon.HasRepresentation(1.0f));
  EXPECT_TRUE(app_icon.HasRepresentation(2.0f));
  EXPECT_TRUE(app_icon.HasRepresentation(1.15f));
  EXPECT_TRUE(app_icon.HasRepresentation(1.25f));

  // Keep default images for reference.
  const SkBitmap bitmap_1_0 = app_icon.GetRepresentation(1.0f).GetBitmap();
  const SkBitmap bitmap_1_15 = app_icon.GetRepresentation(1.15f).GetBitmap();
  const SkBitmap bitmap_1_25 = app_icon.GetRepresentation(1.25f).GetBitmap();
  const SkBitmap bitmap_2_0 = app_icon.GetRepresentation(2.0f).GetBitmap();

  delegate.WaitForIconUpdates(1);

  EXPECT_FALSE(gfx::test::AreBitmapsEqual(
      app_icon.GetRepresentation(1.0f).GetBitmap(), bitmap_1_0));
  EXPECT_FALSE(gfx::test::AreBitmapsEqual(
      app_icon.GetRepresentation(1.15f).GetBitmap(), bitmap_1_15));
  EXPECT_TRUE(gfx::test::AreBitmapsEqual(
      app_icon.GetRepresentation(1.25f).GetBitmap(), bitmap_1_25));
  EXPECT_TRUE(gfx::test::AreBitmapsEqual(
      app_icon.GetRepresentation(2.0f).GetBitmap(), bitmap_2_0));

  // Send icon image for 200P. 2.0 and 1.25 should be updated.
  delegate.WaitForIconUpdates(1);

  EXPECT_FALSE(gfx::test::AreBitmapsEqual(
      app_icon.GetRepresentation(1.0f).GetBitmap(), bitmap_1_0));
  EXPECT_FALSE(gfx::test::AreBitmapsEqual(
      app_icon.GetRepresentation(1.15f).GetBitmap(), bitmap_1_15));
  EXPECT_FALSE(gfx::test::AreBitmapsEqual(
      app_icon.GetRepresentation(1.25f).GetBitmap(), bitmap_1_25));
  EXPECT_FALSE(gfx::test::AreBitmapsEqual(
      app_icon.GetRepresentation(2.0f).GetBitmap(), bitmap_2_0));
}

TEST_P(ArcAppModelBuilderTest, AppLauncher) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  // App1 is called in deferred mode, after refreshing apps.
  // App2 is never called since app is not avaialble.
  // App3 is never called immediately because app is available already.
  const arc::mojom::AppInfo& app1 = *fake_apps()[0];
  const arc::mojom::AppInfo& app2 = *fake_apps()[1];
  const arc::mojom::AppInfo& app3 = *fake_apps()[2];
  const std::string id1 = ArcAppTest::GetAppId(app1);
  const std::string id2 = ArcAppTest::GetAppId(app2);
  const std::string id3 = ArcAppTest::GetAppId(app3);

  {
    ArcAppLauncher launcher1(profile(), id1, nullptr, false,
                             display::kInvalidDisplayId,
                             apps::LaunchSource::kFromChromeInternal);
    EXPECT_FALSE(launcher1.app_launched());
    EXPECT_TRUE(prefs->HasObserver(&launcher1));

    ArcAppLauncher launcher3(profile(), id3, nullptr, false,
                             display::kInvalidDisplayId,
                             apps::LaunchSource::kFromChromeInternal);
    EXPECT_FALSE(launcher1.app_launched());
    EXPECT_TRUE(prefs->HasObserver(&launcher1));
    EXPECT_FALSE(launcher3.app_launched());
    EXPECT_TRUE(prefs->HasObserver(&launcher3));

    EXPECT_EQ(0u, intent_helper_instance()->handled_intents().size());

    std::vector<arc::mojom::AppInfoPtr> apps;
    for (int i = 0; i < 2; i++)
      apps.emplace_back(fake_apps()[i]->Clone());
    SendRefreshAppList(apps);

    EXPECT_TRUE(launcher1.app_launched());
    EXPECT_FALSE(prefs->HasObserver(&launcher1));
    EXPECT_TRUE(prefs->HasObserver(&launcher3));
    EXPECT_FALSE(launcher3.app_launched());
  }

  ASSERT_EQ(1u, app_instance()->launch_requests().size());
  EXPECT_TRUE(app_instance()->launch_requests()[0]->IsForApp(app1));

  const std::string launch_intent2_str = arc::GetLaunchIntent(
      app2.package_name, app2.activity,
      std::vector<std::string>{"S.org.chromium.arc.start_type=initialStart"});
  {
    auto launch_intent2 = apps_util::MakeIntentForActivity(
        app2.activity, arc::kInitialStartParam, arc::kCategoryLauncher);
    ArcAppLauncher launcher2(profile(), id2, std::move(launch_intent2), false,
                             display::kInvalidDisplayId,
                             apps::LaunchSource::kFromChromeInternal);
    EXPECT_TRUE(launcher2.app_launched());
    EXPECT_FALSE(prefs->HasObserver(&launcher2));
  }

  EXPECT_EQ(1u, app_instance()->launch_requests().size());
  ASSERT_EQ(1u, app_instance()->launch_intents().size());
  EXPECT_EQ(app_instance()->launch_intents()[0], launch_intent2_str);
}

// Suspended app cannot be triggered from app launcher.
TEST_P(ArcAppModelBuilderTest, AppLauncherForSuspendedApp) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  std::vector<arc::mojom::AppInfoPtr> apps;
  apps.emplace_back(fake_apps()[0]->Clone())->suspended = true;
  const std::string app_id = ArcAppTest::GetAppId(*apps[0]);

  ArcAppLauncher launcher(profile(), app_id, nullptr, false,
                          display::kInvalidDisplayId,
                          apps::LaunchSource::kFromChromeInternal);
  EXPECT_FALSE(launcher.app_launched());

  // Register app, however it is suspended.
  SendRefreshAppList(apps);
  EXPECT_FALSE(launcher.app_launched());
  EXPECT_TRUE(app_instance()->launch_requests().empty());

  // Update app with non-suspended state.
  apps[0]->suspended = false;
  SendPackageAppListRefreshed(apps[0]->package_name, apps);
  EXPECT_TRUE(launcher.app_launched());

  ASSERT_EQ(1u, app_instance()->launch_requests().size());
  EXPECT_TRUE(app_instance()->launch_requests()[0]->IsForApp(*apps[0]));
}

// Validates an app that have no launchable flag.
TEST_P(ArcAppModelBuilderTest, NonLaunchableApp) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  ValidateHaveApps(std::vector<arc::mojom::AppInfoPtr>());
  // Send all except first.
  std::vector<arc::mojom::AppInfoPtr> apps;
  for (size_t i = 1; i < fake_apps().size(); i++)
    apps.emplace_back(fake_apps()[i]->Clone());
  SendRefreshAppList(apps);
  ValidateHaveApps(apps);

  const std::string app_id = ArcAppTest::GetAppId(*fake_apps()[0]);

  EXPECT_FALSE(prefs->IsRegistered(app_id));
  EXPECT_FALSE(FindArcItem(app_id));
  app_instance()->SendTaskCreated(0, *fake_apps()[0], std::string());
  // App should not appear now in the model but should be registered.
  EXPECT_FALSE(FindArcItem(app_id));
  EXPECT_TRUE(prefs->IsRegistered(app_id));
}

TEST_P(ArcAppModelBuilderTest, ArcAppsAndShortcutsOnPackageChange) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  auto apps = ArcAppTest::CloneApps(fake_apps());
  ASSERT_GE(apps.size(), 3U);
  const std::string& test_package_name = apps[2]->package_name;
  apps[0]->package_name = test_package_name;
  apps[1]->package_name = test_package_name;

  std::vector<arc::mojom::ShortcutInfo> shortcuts = fake_shortcuts();
  for (auto& shortcut : shortcuts)
    shortcut.package_name = test_package_name;

  // Second app should be preserved after update.
  std::vector<arc::mojom::AppInfoPtr> apps1, apps2;
  for (int i = 0; i < 2; i++)
    apps1.emplace_back(apps[i]->Clone());
  for (int i = 1; i < 3; i++)
    apps2.emplace_back(apps[i]->Clone());

  // Adding package is required to safely call SendPackageUninstalled.
  AddPackage(CreatePackage(test_package_name));

  SendRefreshAppList(apps1);
  SendInstallShortcuts(shortcuts);

  ValidateHaveAppsAndShortcuts(apps1, shortcuts);

  const std::string app_id = ArcAppTest::GetAppId(*apps[1]);
  const base::Time time_before = base::Time::Now();
  prefs->SetLastLaunchTime(app_id);
  std::unique_ptr<ArcAppListPrefs::AppInfo> app_info_before =
      prefs->GetApp(app_id);
  ASSERT_TRUE(app_info_before);
  EXPECT_GE(base::Time::Now(), time_before);

  SendPackageAppListRefreshed(test_package_name, apps2);
  ValidateHaveAppsAndShortcuts(apps2, shortcuts);

  std::unique_ptr<ArcAppListPrefs::AppInfo> app_info_after =
      prefs->GetApp(app_id);
  ASSERT_TRUE(app_info_after);
  EXPECT_EQ(app_info_before->last_launch_time,
            app_info_after->last_launch_time);

  RemovePackage(test_package_name);
  ValidateHaveAppsAndShortcuts(std::vector<arc::mojom::AppInfoPtr>(),
                               std::vector<arc::mojom::ShortcutInfo>());
}

// This validates that runtime apps are not removed on package change event.
TEST_P(ArcAppModelBuilderTest, DontRemoveRuntimeAppOnPackageChange) {
  ArcAppListPrefs::AppInfo::SetIgnoreCompareInstallTimeForTesting(true);
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  arc::MockArcAppListPrefsObserver observer;

  ASSERT_GE(fake_apps().size(), 2U);

  // Second app should be preserved after the package update.
  std::vector<arc::mojom::AppInfoPtr> apps;
  for (int i = 0; i < 2; i++)
    apps.emplace_back(fake_apps()[i]->Clone());
  apps[0]->package_name = apps[1]->package_name;

  const std::string app_id1 = ArcAppTest::GetAppId(*apps[0]);
  const std::string app_id2 = ArcAppTest::GetAppId(*apps[1]);

  arc::mojom::ArcPackageInfoPtr package = CreatePackage(apps[0]->package_name);

  prefs->AddObserver(&observer);

  EXPECT_CALL(observer, OnPackageInstalled(ArcPackageInfoIs(package.get())))
      .Times(1);
  EXPECT_CALL(observer, OnAppRegistered(app_id1, testing::_))
      .WillOnce([&](const std::string& app_id,
                    const ArcAppListPrefs::AppInfo& app_info) {
        EXPECT_EQ(app_info,
                  GetAppInfoExpectation(*apps[0], true /* launchable */));
      });
  EXPECT_CALL(observer, OnAppRegistered(app_id2, testing::_))
      .WillOnce([&](const std::string& app_id,
                    const ArcAppListPrefs::AppInfo& app_info) {
        EXPECT_EQ(app_info,
                  GetAppInfoExpectation(*apps[1], true /* launchable */));
      });

  AddPackage(package);

  SendRefreshAppList(apps);

  // Send a task for non-existing lauchable app. That would register new runtime
  // app.
  arc::mojom::AppInfoPtr app_runtime = apps[0]->Clone();
  app_runtime->activity += "_runtime";
  // Runtime apps have notifications_enabled and sticky false.
  app_runtime->notifications_enabled = false;
  app_runtime->sticky = false;
  const std::string app_id3 = ArcAppTest::GetAppId(*app_runtime);

  EXPECT_CALL(observer, OnAppRegistered(app_id3, testing::_))
      .WillOnce([&](const std::string& app_id,
                    const ArcAppListPrefs::AppInfo& app_info) {
        EXPECT_EQ(app_info,
                  GetAppInfoExpectation(*app_runtime, false /* launchable */));
      });
  EXPECT_CALL(observer,
              OnTaskCreated(1 /* task_id */, app_runtime->package_name,
                            app_runtime->activity, std::string() /* name */,
                            0 /* session_id */))
      .Times(1);

  app_instance()->SendTaskCreated(1, *app_runtime, std::string());

  // Simulate package update when first launchable app is removed. This should
  // trigger app removing for it but not for the runtime app.
  EXPECT_CALL(observer, OnAppRemoved(app_id1)).Times(1);
  EXPECT_CALL(observer, OnAppRemoved(app_id2)).Times(0);
  EXPECT_CALL(observer, OnAppRemoved(app_id3)).Times(0);

  apps.erase(apps.begin());
  SendPackageAppListRefreshed(apps[0]->package_name, apps);

  prefs->RemoveObserver(&observer);
}

TEST_P(ArcAppModelBuilderTest, PackageSyncableServiceEnabled) {
  EXPECT_TRUE(
      SyncServiceFactory::GetAsSyncServiceImplForProfileForTesting(profile())
          ->GetRegisteredDataTypesForTest()
          .Has(syncer::ARC_PACKAGE));
}

TEST_P(ArcAppModelBuilderTest, PackageSyncableServiceDisabled) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      ash::switches::kArcDisableAppSync);
  EXPECT_FALSE(
      SyncServiceFactory::GetAsSyncServiceImplForProfileForTesting(profile())
          ->GetRegisteredDataTypesForTest()
          .Has(syncer::ARC_PACKAGE));
}

TEST_P(ArcDefaultAppTest, DefaultApps) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  ValidateHaveApps(fake_default_apps());

  // Start normal apps. We should have apps from 2 subsets.
  SendRefreshAppList(fake_apps());

  auto all_apps = ArcAppTest::CloneApps(fake_default_apps());
  for (size_t i = 0; i < fake_apps().size(); i++)
    all_apps.emplace_back(fake_apps()[i]->Clone());
  ValidateHaveApps(all_apps);

  // However default apps are still not ready.
  for (const auto& default_app : fake_default_apps()) {
    std::unique_ptr<ArcAppListPrefs::AppInfo> app_info =
        prefs->GetApp(ArcAppTest::GetAppId(*default_app));
    ASSERT_TRUE(app_info);
    EXPECT_FALSE(app_info->ready);
    EXPECT_NE(base::Time(), app_info->install_time);
  }

  // Install default apps.
  for (const auto& default_app : fake_default_apps()) {
    std::vector<arc::mojom::AppInfoPtr> package_apps;
    package_apps.push_back(default_app->Clone());
    SendPackageAppListRefreshed(default_app->package_name, package_apps);

    std::unique_ptr<ArcAppListPrefs::AppInfo> app_info =
        prefs->GetApp(ArcAppTest::GetAppId(*default_app));
    ASSERT_TRUE(app_info);
    EXPECT_NE(base::Time(), app_info->install_time);
  }

  // And now default apps are ready.
  std::map<std::string, bool> oem_states;
  for (const auto& default_app : fake_default_apps()) {
    const std::string app_id = ArcAppTest::GetAppId(*default_app);
    std::unique_ptr<ArcAppListPrefs::AppInfo> app_info = prefs->GetApp(app_id);
    ASSERT_TRUE(app_info);
    EXPECT_TRUE(app_info->ready);
    oem_states[app_id] = prefs->IsOem(app_id);
  }

  // Uninstall first default package. Default app should go away.
  SendPackageUninstalled(all_apps[0]->package_name);
  all_apps.erase(all_apps.begin());
  ValidateHaveApps(all_apps);

  // OptOut and default apps should exist minus first.
  // TODO(victorhsieh): Opt-out on Persistent ARC is special.  Skip until
  // implemented.
  if (arc::ShouldArcAlwaysStart())
    return;
  SetArcPlayStoreEnabledForProfile(profile(), false);

  all_apps = ArcAppTest::CloneApps(fake_default_apps());
  all_apps.erase(all_apps.begin());
  ValidateHaveApps(all_apps);

  // Sign-out and sign-in again. Removed default app should not appear.
  RestartArc();

  // Prefs are changed.
  prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);
  ValidateHaveApps(all_apps);

  // Install deleted default app again.
  std::vector<arc::mojom::AppInfoPtr> package_apps;
  package_apps.push_back(fake_default_apps()[0]->Clone());
  SendPackageAppListRefreshed(fake_default_apps()[0]->package_name,
                              package_apps);
  ValidateHaveApps(fake_default_apps());

  // Validate that OEM state is preserved.
  for (const auto& default_app : fake_default_apps()) {
    const std::string app_id = ArcAppTest::GetAppId(*default_app);
    EXPECT_TRUE(prefs->IsDefault(app_id));
    EXPECT_EQ(oem_states[app_id], prefs->IsOem(app_id));
  }
}

// Test that validates disabling default app removes app from the list and this
// is persistent in next sessions.
TEST_P(ArcDefaultAppTest, DisableDefaultApps) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  ValidateHaveApps(fake_default_apps());

  // Install default app.
  const auto& default_app = fake_default_apps()[0];
  const std::string app_id = ArcAppTest::GetAppId(*default_app);
  std::vector<arc::mojom::AppInfoPtr> package_apps;
  package_apps.push_back(default_app->Clone());
  SendPackageAppListRefreshed(default_app->package_name, package_apps);
  std::unique_ptr<ArcAppListPrefs::AppInfo> app_info = prefs->GetApp(app_id);
  ASSERT_TRUE(app_info);
  EXPECT_TRUE(app_info->ready);
  EXPECT_TRUE(prefs->IsDefault(app_id));

  // Disable default app. In this case list of apps for package is empty.
  package_apps.clear();
  SendPackageAppListRefreshed(default_app->package_name, package_apps);
  EXPECT_FALSE(prefs->GetApp(app_id));

  // Sign-out and sign-in again. Disabled default app should not appear.
  RestartArc();

  prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);
  EXPECT_FALSE(prefs->GetApp(app_id));
}

// TODO(crbug.com/40709649): Flaky.
TEST_P(ArcAppLauncherForDefaultAppTest, DISABLED_AppIconUpdated) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  ASSERT_FALSE(fake_default_apps().empty());
  const arc::mojom::AppInfo& app = *fake_default_apps()[0];
  const std::string app_id = ArcAppTest::GetAppId(app);

  EXPECT_FALSE(prefs->GetApp(app_id));
  EXPECT_TRUE(prefs
                  ->MaybeGetIconPathForDefaultApp(
                      app_id, GetAppListIconDescriptor(ui::k100Percent))
                  .empty());
  arc_app_test()->WaitForDefaultApps();
  EXPECT_TRUE(prefs->GetApp(app_id));
  EXPECT_FALSE(prefs
                   ->MaybeGetIconPathForDefaultApp(
                       app_id, GetAppListIconDescriptor(ui::k100Percent))
                   .empty());

  // Icon can be only fetched after app is registered in the system.
  FakeAppIconLoaderDelegate icon_delegate;
  std::unique_ptr<AppServiceAppIconLoader> icon_loader =
      std::make_unique<AppServiceAppIconLoader>(
          profile(),
          ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
          &icon_delegate);
  icon_loader->FetchImage(app_id);
  icon_delegate.WaitForIconUpdates(1);
  icon_loader.reset();

  // Restart ARC to validate default app icon can be loaded next session.
  RestartArc();
  prefs = ArcAppListPrefs::Get(profile());

  FakeAppIconLoaderDelegate icon_delegate2;
  icon_loader = std::make_unique<AppServiceAppIconLoader>(
      profile(),
      ash::SharedAppListConfig::instance().default_grid_icon_dimension(),
      &icon_delegate2);
  icon_loader->FetchImage(app_id);
  // Default app icon becomes available once default apps loaded
  // (asynchronously).
  EXPECT_TRUE(prefs
                  ->MaybeGetIconPathForDefaultApp(
                      app_id, GetAppListIconDescriptor(ui::k100Percent))
                  .empty());
  icon_delegate2.WaitForIconUpdates(1);
  EXPECT_FALSE(prefs
                   ->MaybeGetIconPathForDefaultApp(
                       app_id, GetAppListIconDescriptor(ui::k100Percent))
                   .empty());
  icon_loader.reset();
}

// Validates that default app icon can be loaded for non-default dips, that do
// not exist in Chrome image.
TEST_P(ArcAppLauncherForDefaultAppTest, AppIconNonDefaultDip) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  ASSERT_FALSE(fake_default_apps().empty());
  const arc::mojom::AppInfo& app = *fake_default_apps()[0];
  const std::string app_id = ArcAppTest::GetAppId(app);

  // Icon can be only fetched after app is registered in the system.
  arc_app_test()->WaitForDefaultApps();

  FakeAppIconLoaderDelegate icon_delegate;
  // 17 should never be a default dip size.
  std::unique_ptr<AppServiceAppIconLoader> icon_loader =
      std::make_unique<AppServiceAppIconLoader>(profile(), 17, &icon_delegate);
  icon_loader->FetchImage(app_id);
  icon_delegate.WaitForIconUpdates(1);
  icon_loader.reset();
}

// Validates that default app icon can be loaded for the single icon file
// generated when the adaptive icon feature is disabled.
TEST_P(ArcAppLauncherForDefaultAppTest, AppIconMigration) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  ASSERT_EQ(3u, fake_default_apps().size());
  const arc::mojom::AppInfo& app = *fake_default_apps()[2];
  const std::string app_id = ArcAppTest::GetAppId(app);

  // Icon can be only fetched after app is registered in the system.
  arc_app_test()->WaitForDefaultApps();

  FakeAppIconLoaderDelegate icon_delegate;
  std::unique_ptr<AppServiceAppIconLoader> icon_loader =
      std::make_unique<AppServiceAppIconLoader>(profile(), 64, &icon_delegate);
  icon_loader->FetchImage(app_id);
  icon_delegate.WaitForIconUpdates(1);
  icon_loader.reset();
}

TEST_P(ArcAppLauncherForDefaultAppTest, AppLauncherForDefaultApps) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  ASSERT_GE(fake_default_apps().size(), 2U);
  const arc::mojom::AppInfo& app1 = *fake_default_apps()[0];
  const arc::mojom::AppInfo& app2 = *fake_default_apps()[1];
  const std::string id1 = ArcAppTest::GetAppId(app1);
  const std::string id2 = ArcAppTest::GetAppId(app2);

  // Launch when app is registered and ready.
  ArcAppLauncher launcher1(profile(), id1, nullptr, false,
                           display::kInvalidDisplayId,
                           apps::LaunchSource::kFromChromeInternal);

  // Launch when app is registered.
  ArcAppLauncher launcher2(profile(), id2, nullptr, true,
                           display::kInvalidDisplayId,
                           apps::LaunchSource::kFromChromeInternal);

  EXPECT_FALSE(launcher1.app_launched());

  arc_app_test()->WaitForDefaultApps();

  // Only second app is expected to be launched.
  EXPECT_FALSE(launcher1.app_launched());
  EXPECT_TRUE(launcher2.app_launched());

  SendRefreshAppList(fake_default_apps());

  // Default apps are ready now and it is expected that first app was launched
  // now.
  EXPECT_TRUE(launcher1.app_launched());
}

TEST_P(ArcDefaultAppTest, DefaultAppsNotAvailable) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  ValidateHaveApps(fake_default_apps());

  const std::vector<arc::mojom::AppInfoPtr> empty_app_list;

  SendRefreshAppList(empty_app_list);

  auto expected_apps = ArcAppTest::CloneApps(fake_default_apps());
  ValidateHaveApps(expected_apps);

  if (GetArcState() == ArcState::ARC_WITHOUT_PLAY_STORE) {
    SimulateDefaultAppAvailabilityTimeoutForTesting(prefs);
    ValidateHaveApps(std::vector<arc::mojom::AppInfoPtr>());
    return;
  }

  // PAI was not started and we should not have any active timer for default
  // apps.
  SimulateDefaultAppAvailabilityTimeoutForTesting(prefs);
  ValidateHaveApps(expected_apps);

  arc::ArcSessionManager* arc_session_manager = arc::ArcSessionManager::Get();
  ASSERT_TRUE(arc_session_manager);

  arc::ArcPaiStarter* pai_starter = arc_session_manager->pai_starter();
  ASSERT_TRUE(pai_starter);

  EXPECT_FALSE(pai_starter->started());

  // Play store app triggers PAI.
  auto app = arc::mojom::AppInfo::New("Play Store", arc::kPlayStorePackage,
                                      arc::kPlayStoreActivity);

  std::vector<arc::mojom::AppInfoPtr> only_play_store;
  only_play_store.emplace_back(app->Clone());
  SendRefreshAppList(only_play_store);
  expected_apps.push_back(app->Clone());

  // Timer was set to detect not available default apps.
  ValidateHaveApps(expected_apps);

  // Active installation blocks default app not available detection.
  app_instance()->SendInstallationStarted("some_package");
  SimulateDefaultAppAvailabilityTimeoutForTesting(prefs);
  ValidateHaveApps(expected_apps);

  // Finishing last installation triggers default app not available detection
  // but not immideately.
  app_instance()->SendInstallationFinished("some_package", true);
  ValidateHaveApps(expected_apps);

  SimulateDefaultAppAvailabilityTimeoutForTesting(prefs);
  // No default app installation and already installed packages.
  ValidateHaveApps(only_play_store);
}

TEST_P(ArcDefaultAppTest, DefaultAppsInstallation) {
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);

  const std::vector<arc::mojom::AppInfoPtr> empty_app_list;

  ValidateHaveApps(fake_default_apps());

  SendRefreshAppList(empty_app_list);

  ValidateHaveApps(fake_default_apps());

  // Notify that default installations have been started.
  for (const auto& fake_app : fake_default_apps())
    SendInstallationStarted(fake_app->package_name);

  // Timeout does not affect default app availability because all installations
  // for default apps have been started.
  // prefs->SimulateDefaultAppAvailabilityTimeoutForTesting();
  SimulateDefaultAppAvailabilityTimeoutForTesting(prefs);
  ValidateHaveApps(fake_default_apps());

  const arc::mojom::AppInfo& app_last = *fake_default_apps().back();
  auto available_apps = ArcAppTest::CloneApps(fake_default_apps());
  available_apps.pop_back();

  for (const auto& fake_app : available_apps)
    SendInstallationFinished(fake_app->package_name, true);

  // So far we have all default apps available because not all installations
  // completed.
  ValidateHaveApps(fake_default_apps());

  // Last default app installation failed.
  SendInstallationFinished(app_last.package_name, false);

  // We should have all default apps except last.
  ValidateHaveApps(available_apps);
}

TEST_P(ArcDefaultAppTest, DefaultAppInstallMetrics) {
  const std::string install_histogram = "Arc.AppInstalledReason";
  ArcAppListPrefs* prefs = ArcAppListPrefs::Get(profile());
  ASSERT_NE(nullptr, prefs);
  base::HistogramTester histogram_tester;

  // Test app 1 is an OEM app.
  const std::string package_name = fake_default_apps()[0]->package_name;
  app_instance()->SendInstallationStarted(package_name);
  app_instance()->SendInstallationFinished(package_name, true /* success */);
  histogram_tester.ExpectBucketCount(
      install_histogram, /* InstallationCounterReasonEnum::OEM */ 2, 1);

  // Test app 2 is a non-OEM default app.
  const std::string package_name2 = fake_default_apps()[1]->package_name;
  app_instance()->SendInstallationStarted(package_name2);
  app_instance()->SendInstallationFinished(package_name2, true /* success */);
  histogram_tester.ExpectBucketCount(
      install_histogram, /* InstallationCounterReasonEnum::DEFAULT */ 1, 1);
}

TEST_P(ArcPlayStoreManagedUserAppTest, DefaultAppsForManagedUser) {
  const ArcAppListPrefs* const prefs = ArcAppListPrefs::Get(profile());
  ASSERT_TRUE(prefs);

  // There is no default app for managed users except Play Store
  for (const auto& app : fake_default_apps()) {
    const std::string app_id = ArcAppTest::GetAppId(*app);
    EXPECT_FALSE(prefs->IsRegistered(app_id));
    EXPECT_FALSE(prefs->GetApp(app_id));
  }

  // PlayStor exists for managed and enabled state.
  std::unique_ptr<ArcAppListPrefs::AppInfo> app_info =
      prefs->GetApp(arc::kPlayStoreAppId);
  if (IsEnabledByPolicy()) {
    ASSERT_TRUE(app_info);
    EXPECT_FALSE(app_info->ready);
  } else {
    EXPECT_FALSE(prefs->IsRegistered(arc::kPlayStoreAppId));
    EXPECT_FALSE(app_info);
  }
}

TEST_P(ArcPlayStoreManagedUserAppTest, PaiDisabledForManagedUser) {
  arc::ArcSessionManager* const session_manager = arc::ArcSessionManager::Get();
  ASSERT_TRUE(session_manager);
  EXPECT_FALSE(session_manager->pai_starter());
}

INSTANTIATE_TEST_SUITE_P(All,
                         ArcAppModelBuilderTest,
                         ::testing::ValuesIn(kUnmanagedArcStates));
INSTANTIATE_TEST_SUITE_P(All,
                         ArcDefaultAppTest,
                         ::testing::ValuesIn(kUnmanagedArcStates));
INSTANTIATE_TEST_SUITE_P(All,
                         ArcAppLauncherForDefaultAppTest,
                         ::testing::ValuesIn(kUnmanagedArcStates));
INSTANTIATE_TEST_SUITE_P(All,
                         ArcPlayStoreManagedUserAppTest,
                         ::testing::ValuesIn(kManagedArcStates));
INSTANTIATE_TEST_SUITE_P(All,
                         ArcPlayStoreAppTest,
                         ::testing::ValuesIn(kUnmanagedArcStates));
INSTANTIATE_TEST_SUITE_P(All,
                         ArcAppModelBuilderRecreate,
                         ::testing::ValuesIn(kUnmanagedArcStates));
INSTANTIATE_TEST_SUITE_P(All,
                         ArcAppModelIconTest,
                         ::testing::ValuesIn(kUnmanagedArcStates));
