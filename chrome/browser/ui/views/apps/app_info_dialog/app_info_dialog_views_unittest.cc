// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/apps/app_info_dialog/app_info_dialog_views.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/test_extension_environment.h"
#include "chrome/browser/ui/views/apps/app_info_dialog/app_info_footer_panel.h"
#include "chrome/browser/ui/views/apps/app_info_dialog/app_info_header_panel.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/app_constants/constants.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/dialog_delegate.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/public/cpp/shelf_model.h"
#include "chrome/browser/ash/app_list/arc/arc_app_list_prefs.h"
#include "chrome/browser/ash/app_list/arc/arc_app_test.h"
#include "chrome/browser/ash/app_list/arc/arc_app_utils.h"
#include "chrome/browser/ash/browser_delegate/browser_controller_impl.h"
#include "chrome/browser/ash/login/users/scoped_account_id_annotator.h"
#include "chrome/browser/ui/ash/shelf/chrome_shelf_controller.h"
#include "chrome/browser/ui/ash/shelf/shelf_controller_helper.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chromeos/ash/components/browser_context_helper/annotated_account_id.h"
#include "chromeos/ash/experiences/arc/app/arc_app_constants.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"  // nogncheck
#include "components/services/app_service/public/cpp/app_service_registry.h"
#include "components/user_manager/user_manager.h"
#include "google_apis/gaia/gaia_id.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

const char kTestExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
const char kTestOtherExtensionId[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

#if BUILDFLAG(IS_CHROMEOS)
constexpr char kOtherProfileEmail[] = "other_profile@gmail.com";
constexpr AccountId::Literal kOtherAccountId =
    AccountId::Literal::FromUserEmailGaiaId(kOtherProfileEmail,
                                            GaiaId::Literal("2345678901"));

std::vector<arc::mojom::AppInfoPtr> GetArcSettingsAppInfo() {
  std::vector<arc::mojom::AppInfoPtr> apps;
  arc::mojom::AppInfoPtr app(arc::mojom::AppInfo::New());
  app->name = "settings";
  app->package_name = "com.android.settings";
  app->activity = "com.android.settings.Settings";
  app->sticky = false;
  apps.push_back(std::move(app));
  return apps;
}
#endif

}  // namespace

class AppInfoDialogViewsTest : public ChromeViewsTestBase,
                               public views::WidgetObserver {
 public:
  AppInfoDialogViewsTest() = default;

  AppInfoDialogViewsTest(const AppInfoDialogViewsTest&) = delete;
  AppInfoDialogViewsTest& operator=(const AppInfoDialogViewsTest&) = delete;

  void SetUp() override {
#if BUILDFLAG(IS_CHROMEOS)
    arc_app_test_ =
        std::make_unique<ArcAppTest>(ArcAppTest::UserManagerMode::kCreate);
    // Users need to be registered before logging in.
    arc_app_test_->AddAdditionalUser(kOtherAccountId);
    arc_app_test_->PreProfileSetUp();
#endif

    ChromeViewsTestBase::SetUp();

#if BUILDFLAG(IS_CHROMEOS)
    // Create the profile annotated with the AccountId, so that the
    // AppServiceProxy created together with the profile is registered to
    // the AppServiceRegistry.
    profile_manager_.emplace(TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());
    {
      ash::ScopedAccountIdAnnotator annotator(
          profile_manager_->profile_manager(),
          arc_app_test_->user()->GetAccountId());
      extension_environment_.SetProfile(profile_manager_->CreateTestingProfile(
          TestingProfile::kDefaultProfileUserName));
    }
    arc_app_test_->PostProfileSetUp(extension_environment_.profile());

    shelf_model_ = std::make_unique<ash::ShelfModel>();
    browser_controller_.emplace();
    chrome_shelf_controller_ = std::make_unique<ChromeShelfController>(
        extension_environment_.profile(), shelf_model_.get());
    chrome_shelf_controller_->SetProfileForTest(
        extension_environment_.profile());
    chrome_shelf_controller_->SetShelfControllerHelperForTest(
        std::make_unique<ShelfControllerHelper>(
            extension_environment_.profile()));
    chrome_shelf_controller_->Init();
#endif
    extension_ = extension_environment_.MakePackagedApp(kTestExtensionId, true);
    chrome_app_ = extension_environment_.MakePackagedApp(
        app_constants::kChromeAppId, true);
  }

  void TearDown() override {
    CloseAppInfo();
    extension_ = nullptr;
    chrome_app_ = nullptr;
#if BUILDFLAG(IS_CHROMEOS)
    chrome_shelf_controller_.reset();
    browser_controller_.reset();
    shelf_model_.reset();
    CHECK(arc_app_test_);
    arc_app_test_->PreProfileTearDown();
#endif  // BUILDFLAG(IS_CHROMEOS)

    extension_environment_.DeleteProfile();
#if BUILDFLAG(IS_CHROMEOS)
    profile_manager_.reset();
#endif  // BUILDFLAG(IS_CHROMEOS)

    ChromeViewsTestBase::TearDown();

#if BUILDFLAG(IS_CHROMEOS)
    arc_app_test_->PostProfileTearDown();
    arc_app_test_.reset();
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

 protected:
  void ShowAppInfo(const std::string& app_id) {
    ShowAppInfoForProfile(app_id, extension_environment_.profile());
  }

  void ShowAppInfoForProfile(const std::string& app_id, Profile* profile) {
    const extensions::Extension* extension =
        extensions::ExtensionRegistry::Get(profile)
            ->enabled_extensions()
            .GetByID(app_id);
    DCHECK(extension);

    DCHECK(!widget_);
    widget_ = views::DialogDelegate::CreateDialogWidget(
        new views::DialogDelegateView(), GetContext(), gfx::NativeView());
    widget_->AddObserver(this);
    dialog_ = widget_->GetContentsView()->AddChildView(
        std::make_unique<AppInfoDialog>(profile, extension));
    widget_->Show();
  }

  void CloseAppInfo() {
    if (widget_) {
      widget_->CloseNow();
    }
    base::RunLoop().RunUntilIdle();
    DCHECK(!widget_);
  }

  // Overridden from views::WidgetObserver:
  void OnWidgetDestroyed(views::Widget* widget) override {
    widget_->RemoveObserver(this);
    widget_ = nullptr;
  }

  void UninstallApp(const std::string& app_id) {
    extensions::ExtensionRegistrar::Get(extension_environment_.profile())
        ->UninstallExtension(
            app_id, extensions::UninstallReason::UNINSTALL_REASON_FOR_TESTING,
            nullptr);
  }

  raw_ptr<views::Widget> widget_ = nullptr;
  raw_ptr<AppInfoDialog, AcrossTasksDanglingUntriaged> dialog_ =
      nullptr;  // Owned by |widget_|'s views hierarchy.
  scoped_refptr<const extensions::Extension> extension_;
  scoped_refptr<const extensions::Extension> chrome_app_;
#if BUILDFLAG(IS_CHROMEOS)
  // Must outlive the profiles.
  apps::AppServiceRegistry app_service_registry_;
  std::optional<TestingProfileManager> profile_manager_;
#endif
  extensions::TestExtensionEnvironment extension_environment_{
      extensions::TestExtensionEnvironment::Type::
          kInheritExistingTaskEnvironment,
#if BUILDFLAG(IS_CHROMEOS)
      // The profile is created in SetUp().
      extensions::TestExtensionEnvironment::ProfileCreationType::kNoCreate,
      extensions::TestExtensionEnvironment::OSSetupType::kNoSetUp,
#else
      extensions::TestExtensionEnvironment::ProfileCreationType::kCreate,
#endif
  };
#if BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<ash::ShelfModel> shelf_model_;
  std::optional<ash::BrowserControllerImpl> browser_controller_;
  std::unique_ptr<ChromeShelfController> chrome_shelf_controller_;
  std::unique_ptr<ArcAppTest> arc_app_test_;
#endif
};

// Tests that the dialog closes when the current app is uninstalled.
// TODO(crbug.com/573033441): Flaky on ChromeOS ASan/LSan.
#if BUILDFLAG(IS_CHROMEOS) && defined(ADDRESS_SANITIZER)
#define MAYBE_UninstallingAppClosesDialog DISABLED_UninstallingAppClosesDialog
#else
#define MAYBE_UninstallingAppClosesDialog UninstallingAppClosesDialog
#endif
TEST_F(AppInfoDialogViewsTest, MAYBE_UninstallingAppClosesDialog) {
  ShowAppInfo(kTestExtensionId);
  ASSERT_TRUE(widget_);
  EXPECT_FALSE(widget_->IsClosed());
  UninstallApp(kTestExtensionId);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(widget_);
}

// Tests that the dialog does not close when a different app is uninstalled.
TEST_F(AppInfoDialogViewsTest, UninstallingOtherAppDoesNotCloseDialog) {
  ShowAppInfo(kTestExtensionId);
  extension_environment_.MakePackagedApp(kTestOtherExtensionId, true);
  ASSERT_TRUE(widget_);
  EXPECT_FALSE(widget_->IsClosed());
  UninstallApp(kTestOtherExtensionId);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(widget_);
}

#if !BUILDFLAG(IS_CHROMEOS)
// Exclude the test from ChromeOS because profile destruction does not happen
// on ChromeOS in production.
//
// Tests that the dialog closes when the current profile is destroyed.
TEST_F(AppInfoDialogViewsTest, DestroyedProfileClosesDialog) {
  ShowAppInfo(kTestExtensionId);
  ASSERT_TRUE(widget_);
  EXPECT_FALSE(widget_->IsClosed());

  // Delete the profile.
  extension_environment_.DeleteProfile();
  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(widget_);
}

// Tests that the dialog does not close when a different profile is destroyed.
TEST_F(AppInfoDialogViewsTest, DestroyedOtherProfileDoesNotCloseDialog) {
  ShowAppInfo(kTestExtensionId);
  std::unique_ptr<TestingProfile> other_profile(new TestingProfile);
  extension_environment_.CreateExtensionServiceForProfile(other_profile.get());

  scoped_refptr<const extensions::Extension> other_app =
      extension_environment_.MakePackagedApp(kTestOtherExtensionId, false);
  extensions::ExtensionRegistrar::Get(other_profile.get())
      ->AddExtension(other_app.get());

  ASSERT_TRUE(widget_);
  EXPECT_FALSE(widget_->IsClosed());
  other_profile.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(widget_);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(AppInfoDialogViewsTest, ArcAppInfoLinks) {
  ShowAppInfo(app_constants::kChromeAppId);
  EXPECT_FALSE(widget_->IsClosed());
  // App Info should not have ARC App info links section because ARC Settings
  // app is not available yet.
  EXPECT_FALSE(dialog_->arc_app_info_links_for_test());

  // Re-show App Info but with ARC Settings app enabled.
  CloseAppInfo();
  ArcAppListPrefs* arc_prefs =
      ArcAppListPrefs::Get(extension_environment_.profile());
  ASSERT_TRUE(arc_prefs);
  arc::mojom::AppHost* app_host = arc_prefs;
  app_host->OnAppListRefreshed(GetArcSettingsAppInfo());
  EXPECT_TRUE(arc_prefs->IsRegistered(arc::kSettingsAppId));
  ShowAppInfo(app_constants::kChromeAppId);
  EXPECT_FALSE(widget_->IsClosed());
  EXPECT_TRUE(dialog_->arc_app_info_links_for_test());

  // Re-show App Info but for non-primary profile.
  CloseAppInfo();
  ASSERT_TRUE(user_manager::UserManager::Get()->FindUser(kOtherAccountId));

  TestingProfile* other_profile = nullptr;
  {
    ash::ScopedAccountIdAnnotator annotator(profile_manager_->profile_manager(),
                                            kOtherAccountId);
    other_profile = profile_manager_->CreateTestingProfile(kOtherProfileEmail);
  }

  extension_environment_.CreateExtensionServiceForProfile(other_profile);
  // We're adding the extension to the second profile, so don't install it
  // automatically in the profile from `extension_environment_`.
  const bool install = false;
  scoped_refptr<const extensions::Extension> other_app =
      extension_environment_.MakePackagedApp(app_constants::kChromeAppId,
                                             install);
  extensions::ExtensionRegistrar::Get(other_profile)
      ->AddExtension(other_app.get());
  ShowAppInfoForProfile(app_constants::kChromeAppId, other_profile);
  EXPECT_FALSE(widget_->IsClosed());
  // The ARC App info links are not available if ARC is not allowed for
  // secondary profile.
  EXPECT_FALSE(dialog_->arc_app_info_links_for_test());
  CloseAppInfo();
}

// Tests that the pin/unpin button is focused after unpinning/pinning. This is
// to verify regression in crbug.com/41140316 is fixed.
TEST_F(AppInfoDialogViewsTest, PinButtonsAreFocusedAfterPinUnpin) {
  ShowAppInfo(kTestExtensionId);
  AppInfoFooterPanel* dialog_footer =
      static_cast<AppInfoFooterPanel*>(dialog_->dialog_footer_);
  views::View* pin_button = dialog_footer->pin_to_shelf_button_;
  views::View* unpin_button = dialog_footer->unpin_from_shelf_button_;

  pin_button->RequestFocus();
  EXPECT_TRUE(pin_button->GetVisible());
  EXPECT_FALSE(unpin_button->GetVisible());
  EXPECT_TRUE(pin_button->HasFocus());

  // Avoid attempting to use sync, it's not initialized in this test.
  auto sync_disabler = chrome_shelf_controller_->GetScopedPinSyncDisabler();

  dialog_footer->SetPinnedToShelf(true);
  EXPECT_FALSE(pin_button->GetVisible());
  EXPECT_TRUE(unpin_button->GetVisible());
  EXPECT_TRUE(unpin_button->HasFocus());

  dialog_footer->SetPinnedToShelf(false);
  EXPECT_TRUE(pin_button->GetVisible());
  EXPECT_FALSE(unpin_button->GetVisible());
  EXPECT_TRUE(pin_button->HasFocus());
}
#endif
