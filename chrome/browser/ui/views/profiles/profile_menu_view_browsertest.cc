// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/profiles/profile_menu_view.h"

#include <stddef.h>

#include <array>
#include <optional>
#include <utility>

#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/version.h"
#include "base/version_info/version_info.h"
#include "build/build_config.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/profiles/batch_upload/batch_upload_service_test_helper.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_metrics.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/mock_signin_ui_delegate.h"
#include "chrome/browser/signin/signin_browser_test_base.h"
#include "chrome/browser/signin/signin_promo.h"
#include "chrome/browser/signin/signin_promo_util.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/sync/account_bookmark_sync_service_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/local_or_syncable_bookmark_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/sync/sync_ui_util.h"
#include "chrome/browser/sync/test/integration/single_client_status_change_checker.h"
#include "chrome/browser/sync/test/integration/status_change_checker.h"
#include "chrome/browser/sync/test/integration/sync_service_impl_harness.h"
#include "chrome/browser/sync/test/integration/sync_test.h"
#include "chrome/browser/themes/test/theme_service_changed_waiter.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/trusted_vault/trusted_vault_encryption_keys_tab_helper.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/initial_webui/initial_webui_window_metrics_manager.h"
#include "chrome/browser/ui/signin/account_preview_utils.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/views/controls/hover_button.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/profiles/profile_menu_coordinator.h"
#include "chrome/browser/ui/views/profiles/profile_menu_view_base.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_test_helper.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_view.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/ui/webui/signin/login_ui_test_utils.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test_utils.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/webauthn/passkey_unlock_error_strings.h"
#include "chrome/browser/webauthn/passkey_unlock_manager.h"
#include "chrome/browser/webauthn/passkey_unlock_manager_factory.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/google/core/common/google_util.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/test_account_preview_data_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/subscription_eligibility/ai_subscription_tier_names.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "components/supervised_user/core/browser/family_link_user_capabilities.h"
#include "components/supervised_user/test_support/supervised_user_signin_test_utils.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_bookmarks/bookmark_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/user_education/common/feature_promo/feature_promo_controller.h"
#include "components/user_education/common/feature_promo/feature_promo_result.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "device/fido/public/features.h"
#include "extensions/browser/extension_registry.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_switches.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/test/embedded_test_server/request_handler_util.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/event_utils.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/account_switching_manager.h"
#include "chrome/browser/signin/account_switching_metrics.h"
#include "chrome/browser/ui/signin/account_switching_switch_back_confirmation_dialog.h"
#include "chrome/browser/ui/webui/signin/signout_confirmation/signout_confirmation_ui.h"
#include "chrome/browser/ui/webui/signin/signout_confirmation/test_signout_confirmation_handler_waiter.h"
#include "ui/events/test/test_event.h"
#include "ui/views/interaction/element_tracker_views.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

namespace {
using signin_ui_util::MockSigninUiDelegate;
using testing::_;
using testing::Eq;
using testing::Pair;
using ::testing::StrictMock;
using testing::UnorderedElementsAre;

constexpr char kTestEmail[] = "foo@example.com";

Profile* CreateAdditionalProfile() {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  size_t starting_number_of_profiles = profile_manager->GetNumberOfProfiles();

  base::FilePath new_path = profile_manager->GenerateNextProfileDirectoryPath();
  Profile& profile =
      profiles::testing::CreateProfileSync(profile_manager, new_path);
  EXPECT_EQ(starting_number_of_profiles + 1,
            profile_manager->GetNumberOfProfiles());
  return &profile;
}

#if !BUILDFLAG(IS_CHROMEOS)

const char kPasswordManagerId[] = "chrome://password-manager/";
const char kPasswordManagerPWAUrl[] = "chrome://password-manager/?source=pwa";

std::unique_ptr<web_app::WebAppInstallInfo> CreatePasswordManagerWebAppInfo() {
  auto web_app_info = std::make_unique<web_app::WebAppInstallInfo>(
      webapps::ManifestId(GURL(kPasswordManagerId)), GURL(kPasswordManagerPWAUrl));
  web_app_info->title = u"Password Manager";
  return web_app_info;
}

#endif

void Click(views::View* clickable_view) {
  // Simulate a mouse click. Note: Buttons are either fired when pressed or
  // when released, so the corresponding methods need to be called.
  clickable_view->OnMousePressed(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
  clickable_view->OnMouseReleased(
      ui::MouseEvent(ui::EventType::kMouseReleased, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
}

void WaitForMenuToBeActive(ProfileMenuViewBase* profile_menu_view) {
  ASSERT_TRUE(profile_menu_view);
  profile_menu_view->set_close_on_deactivate(false);
#if BUILDFLAG(IS_MAC)
  base::RunLoop().RunUntilIdle();
#else
  views::Widget* menu_widget = profile_menu_view->GetWidget();
  ASSERT_TRUE(menu_widget);
  if (menu_widget->CanActivate()) {
    views::test::WaitForWidgetActive(menu_widget, /*active=*/true);
  } else {
    LOG(ERROR) << "menu_widget can not be activated";
  }
#endif
}

void ShowAndWaitForProfileMenu(BrowserWindowInterface* target_browser,
                               bool from_avatar_promo) {
  auto* coordinator = ProfileMenuCoordinator::From(target_browser);
  ASSERT_TRUE(coordinator);

  AvatarToolbarButtonTestAccessor avatar_accessor(target_browser);
  views::test::WidgetVisibleWaiter(avatar_accessor.GetWidget()).Wait();

  // Prevent the menu bubble from auto-closing on window-manager deactivation
  // (e.g., focus competition between parallel browser tests) before the
  // asynchronous show callback or `RunUntil()` completes.
  views::AnyWidgetObserver widget_observer(views::test::AnyWidgetTestPasskey{});
  widget_observer.set_initialized_callback(base::BindLambdaForTesting(
      [coordinator](views::Widget* widget) {
        if (auto* menu = coordinator->GetProfileMenuViewBaseForTesting();
            menu && menu->GetWidget() == widget) {
          menu->set_close_on_deactivate(false);
        }
      }));

  if (from_avatar_promo) {
    coordinator->Show(/*is_source_accelerator=*/false,
                      /*from_avatar_promo=*/true);
  } else {
    ASSERT_TRUE(avatar_accessor.GetEnabled());
    avatar_accessor.Click();
  }

  if (!coordinator->IsShowing()) {
    ASSERT_TRUE(base::test::RunUntil(
        [coordinator]() { return coordinator->IsShowing(); }));
  }
  ASSERT_NO_FATAL_FAILURE(
      WaitForMenuToBeActive(coordinator->GetProfileMenuViewBaseForTesting()));
}

}  // namespace

class ProfileMenuViewTestBase {
 protected:
  explicit ProfileMenuViewTestBase(bool override_testing_factories = true)
      : dependency_manager_subscription_(
            BrowserContextDependencyManager::GetInstance()
                ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                    &ProfileMenuViewTestBase::SetTestingFactories,
                    base::Unretained(this)))),
        override_testing_factories_(override_testing_factories) {}

  void OpenProfileMenu(BrowserWindowInterface* target_browser = nullptr,
                       bool from_avatar_promo = false) {
    if (target_browser == nullptr) {
      target_browser = target_browser_.get();
    }
    ASSERT_NO_FATAL_FAILURE(
        ShowAndWaitForProfileMenu(target_browser, from_avatar_promo));

    // A HoverButton may have focused itself if the mouse happened to be over it
    // when it became visible. Clear the focus now to ensure that we advance to
    // the right item.
    profile_menu_view()->GetFocusManager()->ClearFocus();
  }

  ProfileMenuViewBase* profile_menu_view() {
    if (!target_browser_) {
      return nullptr;
    }
    auto* coordinator = ProfileMenuCoordinator::From(target_browser_.get());
    return coordinator ? coordinator->GetProfileMenuViewBaseForTesting()
                       : nullptr;
  }
  void SetTargetBrowser(BrowserWindowInterface* browser) {
    target_browser_ = browser ? browser->GetWeakPtr() : nullptr;
  }

  BatchUploadServiceTestHelper& batch_upload_test_helper() {
    return batch_upload_test_helper_;
  }

  void ClearAllSignedInDevices() {
    CHECK(override_testing_factories_);
    auto* device_info_service = static_cast<syncer::FakeDeviceInfoSyncService*>(
        DeviceInfoSyncServiceFactory::GetForProfile(
            target_browser_->GetProfile()));
    auto* device_info_tracker = device_info_service->GetDeviceInfoTracker();

    for (const auto& device : device_info_tracker->GetAllDeviceInfo()) {
      device_info_tracker->Remove(device);
    }
  }

  network::TestURLLoaderFactory* test_url_loader_factory() {
    return &test_url_loader_factory_;
  }

 private:
  void SetTestingFactories(content::BrowserContext* context) {
    batch_upload_test_helper_.SetupBatchUploadTestingFactoryInProfile(
        Profile::FromBrowserContext(context));

    if (override_testing_factories_) {
      ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
          context,
          base::BindRepeating(
              [](network::TestURLLoaderFactory* test_url_loader_factory,
                 content::BrowserContext* context)
                  -> std::unique_ptr<KeyedService> {
                Profile* profile = Profile::FromBrowserContext(context);
                auto signin_client =
                    std::make_unique<ChromeSigninClient>(profile);
                signin_client->SetURLLoaderFactoryForTest(
                    test_url_loader_factory->GetSafeWeakWrapper());
                return signin_client;
              },
              test_url_loader_factory()));

      DeviceInfoSyncServiceFactory::GetInstance()->SetTestingFactory(
          context, base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
            auto service =
                std::make_unique<syncer::FakeDeviceInfoSyncService>();
            // Adds a signed in Device to ensure that the Cross-Device sign-in
            // promo is not shown by default. Use `ClearAllSignedInDevices()` to
            // clear this state.
            service->GetDeviceInfoTracker()->Add(
                syncer::TestDeviceInfoBuilder(
                    syncer::DeviceInfo::OsType::kAndroid)
                    .WithGuid("remote_guid")
                    .WithFormFactor(syncer::DeviceInfo::FormFactor::kPhone)
                    .WithLastUpdatedTimestamp(base::Time::Now())
                    .Build());
            return service;
          }));
      // Sync service override is required because of `DeviceInfoSyncService`
      // override.
      SyncServiceFactory::GetInstance()->SetTestingFactory(
          context, base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
            auto service = std::make_unique<syncer::TestSyncService>();
            auto* user_settings = service->GetUserSettings();
            // Disables history by default to allow HistorySync promo to be
            // shown.
            user_settings->SetSelectedType(syncer::UserSelectableType::kHistory,
                                           /*is_type_on=*/false);
            user_settings->SetSelectedType(syncer::UserSelectableType::kTabs,
                                           /*is_type_on=*/false);
            user_settings->SetSelectedType(
                syncer::UserSelectableType::kSavedTabGroups,
                /*is_type_on=*/false);
            return service;
          }));

      AccountPreviewDataServiceFactory::GetInstance()->SetTestingFactory(
          context, base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
            return std::make_unique<signin::TestAccountPreviewDataService>();
          }));
    }
  }

  base::CallbackListSubscription dependency_manager_subscription_;
  // Boolean used to decide whether to override the SyncService and equivalent
  // services with test versions. Overriding is the default behavior, but
  // avoiding to do so may be helpful in tests that require a full Sync Setup,
  // e.g. using `SyncTest` base class.
  bool override_testing_factories_ = true;

  base::WeakPtr<BrowserWindowInterface> target_browser_;

  BatchUploadServiceTestHelper batch_upload_test_helper_;
  network::TestURLLoaderFactory test_url_loader_factory_;
};

class ProfileMenuViewBrowserTest : public ProfileMenuViewTestBase,
                                   public InProcessBrowserTest {
 public:
  // InProcessBrowserTest:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    SetTargetBrowser(browser());
  }

};

IN_PROC_BROWSER_TEST_F(ProfileMenuViewBrowserTest,
                       ProfileMenuDoesNotOutliveBrowser) {
  // Observer that asserts the profile menu widget does not outlive the host
  // browser.
  class WidgetDestroyedObserver : public views::WidgetObserver {
   public:
    WidgetDestroyedObserver(views::Widget* widget,
                            BrowserWindowInterface* host_browser)
        : widget_(widget->GetWeakPtr()),
          host_browser_(host_browser->GetWeakPtr()) {
      widget_->AddObserver(this);
    }
    ~WidgetDestroyedObserver() override { CHECK(!widget_); }

   private:
    // WidgetObserver:
    void OnWidgetDestroyed(views::Widget* widget) override {
      EXPECT_EQ(widget, widget_.get());
      // `widget_` should not outlive its host browser.
      EXPECT_TRUE(host_browser_);
    }

    base::WeakPtr<views::Widget> widget_;
    base::WeakPtr<BrowserWindowInterface> host_browser_;
  };

  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());

  auto* coordinator = ProfileMenuCoordinator::From(browser());
  EXPECT_TRUE(coordinator->IsShowing());

  WidgetDestroyedObserver destroyed_observer(
      coordinator->GetProfileMenuViewBaseForTesting()->GetWidget(), browser());
  CloseBrowserSynchronously(browser());
}

// Regression test for crbug.com/502882736
IN_PROC_BROWSER_TEST_F(ProfileMenuViewBrowserTest,
                       ProfileMenuDoubleOpenBeforeBatchUploadResults) {
  batch_upload_test_helper().SetReturnDescriptionOnRequest(true);
  batch_upload_test_helper().SetReturnDescriptions(syncer::DataType::PASSWORDS,
                                                   /*item_count=*/5);

  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  views::test::WidgetVisibleWaiter(avatar_accessor.GetWidget()).Wait();
  ASSERT_TRUE(avatar_accessor.GetEnabled());

  // Simulates triggering opening the Profile Menu - blocks on first local data
  // request.
  avatar_accessor.Click();
  auto* coordinator = ProfileMenuCoordinator::From(browser());
  // Menu is not shown yet since the data is not returned.
  ASSERT_FALSE(coordinator->IsShowing());
  // Simulates re-triggering opening the Profile Menu before the first request
  // is completed - blocks on second local data request.
  avatar_accessor.Click();

  // Fire first local data return.
  batch_upload_test_helper().FireReturnDescriptionRequest();
  // Profile Menu should show on the result of the first request.
  ASSERT_NO_FATAL_FAILURE(WaitForMenuToBeActive(profile_menu_view()));
  ASSERT_TRUE(coordinator->IsShowing());
  // Fire second local data return - this should be a no-op.
  batch_upload_test_helper().FireReturnDescriptionRequest();
  // Profile menu should still be shown.
  EXPECT_TRUE(coordinator->IsShowing());
}

class ProfileMenuViewAiSubscriptionTierOverrideTest
    : public ProfileMenuViewBrowserTest {
 public:
  ProfileMenuViewAiSubscriptionTierOverrideTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{switches::kEnableAiSubscriptionAvatarRing, {}},
         {subscription_eligibility::kAiSubscriptionTierOverrides,
          {{"ai_tier_overrides", R"({
              "tier_names": {
                "1": {"short_name": "Super 1", "full_name": ""},
                "2": {"short_name": "Super 2", "full_name": "AI Super Two"}
              },
              "excluded_tiers": [3]
            })"}}}},
        /*disabled_features=*/{});
  }

 protected:
  // ProfileMenuViewBrowserTest:
  void SetUpOnMainThread() override {
    ProfileMenuViewBrowserTest::SetUpOnMainThread();
    // Sign in, so that the menu identifies the profile by the account name.
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(browser()->GetProfile());
    AccountInfo account_info = signin::MakePrimaryAccountAvailable(
        identity_manager, kTestEmail, signin::ConsentLevel::kSignin);
    signin::UpdateAccountInfoForAccount(identity_manager,
                                        AccountInfo::Builder(account_info)
                                            .SetFullName("Joe Testing")
                                            .SetGivenName("Joe")
                                            .Build());
  }

  // Opens the profile menu for a profile subscribed to the AI `tier`.
  void OpenProfileMenuForTier(int tier) {
    browser()->GetProfile()->GetPrefs()->SetInteger(
        subscription_eligibility::prefs::kAiSubscriptionTier, tier);
    ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  }

  // Returns the accessible title of the open profile menu, without the common
  // "<menu name>, " prefix.
  std::u16string GetProfileAnnouncement() {
    const std::u16string prefix = l10n_util::GetStringFUTF16(
        IDS_CONCAT_TWO_STRINGS_WITH_COMMA,
        l10n_util::GetStringUTF16(IDS_PROFILES_PROFILE_BUBBLE_ACCESSIBLE_TITLE),
        u"");
    std::u16string title = profile_menu_view()->GetAccessibleWindowTitle();
    EXPECT_TRUE(title.starts_with(prefix));
    return title.substr(prefix.size());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// An empty full name falls back to the generic membership announcement.
IN_PROC_BROWSER_TEST_F(ProfileMenuViewAiSubscriptionTierOverrideTest,
                       EmptyFullNameUsesGenericAnnouncement) {
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenuForTier(1));
  EXPECT_EQ(GetProfileAnnouncement(),
            u"Joe Testing. Google membership, foo@example.com");
}

// An overridden full name is announced.
IN_PROC_BROWSER_TEST_F(ProfileMenuViewAiSubscriptionTierOverrideTest,
                       FullNameOverrideIsAnnounced) {
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenuForTier(2));
  EXPECT_EQ(GetProfileAnnouncement(),
            u"Joe Testing • AI Super Two, foo@example.com");
}

// An excluded tier announces no membership at all.
IN_PROC_BROWSER_TEST_F(ProfileMenuViewAiSubscriptionTierOverrideTest,
                       ExcludedTierHasNoAnnouncement) {
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenuForTier(3));
  EXPECT_EQ(GetProfileAnnouncement(), u"Joe Testing, foo@example.com");
}

class ProfileMenuViewExtensionsTest : public ProfileMenuViewTestBase,
                                      public InteractiveFeaturePromoTestMixin<
                                          extensions::ExtensionBrowserTest> {
 public:
  ProfileMenuViewExtensionsTest()
      : InteractiveFeaturePromoTestMixin(UseDefaultTrackerAllowingPromos(
            {feature_engagement::kIPHProfileSwitchFeature,
             feature_engagement::kIPHSupervisedUserProfileSigninFeature})) {}

  // InteractiveFeaturePromoTestMixin:
  void SetUpOnMainThread() override {
    InteractiveFeaturePromoTestMixin::SetUpOnMainThread();
    SetTargetBrowser(browser());
  }
};

IN_PROC_BROWSER_TEST_F(ProfileMenuViewExtensionsTest, RootViewAccessibleName) {
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());

  // The theme change destroys the avatar button. Make sure the profile chooser
  // widget doesn't try to reference a stale observer during its shutdown.
  test::ThemeServiceChangedWaiter waiter(
      ThemeServiceFactory::GetForProfile(profile()));
  InstallExtension(test_data_dir_.AppendASCII("theme"), 1);
  waiter.WaitForThemeChanged();

  auto* coordinator = ProfileMenuCoordinator::From(browser());
  EXPECT_TRUE(coordinator->IsShowing());

  ui::AXNodeData root_view_data;
  profile_menu_view()
      ->GetWidget()
      ->GetRootView()
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&root_view_data);
  EXPECT_EQ(
      root_view_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
      profile_menu_view()->GetAccessibleWindowTitle());
}

// Make sure nothing bad happens when the browser theme changes while the
// ProfileMenuView is visible. Regression test for crbug.com/41327671
IN_PROC_BROWSER_TEST_F(ProfileMenuViewExtensionsTest, ThemeChanged) {
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());

  // The theme change destroys the avatar button. Make sure the profile chooser
  // widget doesn't try to reference a stale observer during its shutdown.
  test::ThemeServiceChangedWaiter waiter(
      ThemeServiceFactory::GetForProfile(profile()));
  InstallExtension(test_data_dir_.AppendASCII("theme"), 1);
  waiter.WaitForThemeChanged();

  auto* coordinator = ProfileMenuCoordinator::From(browser());
  EXPECT_TRUE(coordinator->IsShowing());
  profile_menu_view()->GetWidget()->Close();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(coordinator->IsShowing());
}

// Profile chooser view should close when a tab is added.
// Regression test for http://crbug.com/40553680
IN_PROC_BROWSER_TEST_F(ProfileMenuViewExtensionsTest, CloseBubbleOnTadAdded) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip->count());
  ASSERT_EQ(0, tab_strip->active_index());

  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  ASSERT_FALSE(AddTabAtIndex(1, GURL("https://test_url.com"),
                             ui::PageTransition::PAGE_TRANSITION_LINK));
  EXPECT_EQ(1, tab_strip->active_index());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(ProfileMenuCoordinator::From(browser())->IsShowing());
}

// Profile chooser view should close when active tab is changed.
// Regression test for http://crbug.com/40553680
IN_PROC_BROWSER_TEST_F(ProfileMenuViewExtensionsTest,
                       CloseBubbleOnActiveTabChanged) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  ASSERT_FALSE(AddTabAtIndex(1, GURL("https://test_url.com"),
                             ui::PageTransition::PAGE_TRANSITION_LINK));
  ASSERT_EQ(2, tab_strip->count());
  ASSERT_EQ(1, tab_strip->active_index());

  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  tab_strip->ActivateTabAt(0);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(ProfileMenuCoordinator::From(browser())->IsShowing());
}

// Profile chooser view should close when active tab is closed.
// Regression test for http://crbug.com/40553680
IN_PROC_BROWSER_TEST_F(ProfileMenuViewExtensionsTest,
                       CloseBubbleOnActiveTabClosed) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  ASSERT_FALSE(AddTabAtIndex(1, GURL("https://test_url.com"),
                             ui::PageTransition::PAGE_TRANSITION_LINK));
  ASSERT_EQ(2, tab_strip->count());
  ASSERT_EQ(1, tab_strip->active_index());

  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  tab_strip->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(ProfileMenuCoordinator::From(browser())->IsShowing());
}

// Profile chooser view should close when the last tab is closed.
// Regression test for http://crbug.com/40553680
IN_PROC_BROWSER_TEST_F(ProfileMenuViewExtensionsTest,
                       CloseBubbleOnLastTabClosed) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip->count());
  ASSERT_EQ(0, tab_strip->active_index());

  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());

  // Wait for browser widget destruction. Below will crash due to raw_ptr
  // detection if the profile bubble outlives the browser.
  tab_strip->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
  views::test::WidgetDestroyedWaiter(
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget())
      .Wait();
}

// Opening the profile menu dismisses any existing IPH.
// Regression test for crbug.com/40180664 (Profile Switch IPH)
// and for crbug.com/378449081 (Supervised User IPH).
class ProfileMenuViewExtensionsIphDismissTest
    : public ProfileMenuViewExtensionsTest,
      public testing::WithParamInterface<base::test::FeatureRef> {
 public:
  const base::Feature& GetIphFeature() { return *GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ProfileMenuViewExtensionsIphDismissTest,
    testing::Values(
        base::test::FeatureRef(feature_engagement::kIPHProfileSwitchFeature),
        base::test::FeatureRef(
            feature_engagement::kIPHSupervisedUserProfileSigninFeature)),
    [](const auto& info) {
      return info.param == feature_engagement::kIPHProfileSwitchFeature
                 ? "_ProfileSwitch"
                 : "_SupervisedUser";
    });

IN_PROC_BROWSER_TEST_P(ProfileMenuViewExtensionsIphDismissTest, CloseIPH) {
  // Display the IPH.
  base::RunLoop run_loop;
  user_education::FeaturePromoParams params(GetIphFeature());
  params.show_promo_result_callback = base::BindLambdaForTesting(
      [&run_loop](user_education::FeaturePromoResult result) {
        ASSERT_TRUE(result);
        run_loop.Quit();
      });
  auto* const user_ed = BrowserUserEducationInterface::From(browser());
  user_ed->MaybeShowFeaturePromo(std::move(params));
  run_loop.Run();
  EXPECT_TRUE(user_ed->IsFeaturePromoActive(GetIphFeature()));

  // Open the menu.
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());

  // Check the IPH is no longer showing.
  EXPECT_FALSE(user_ed->IsFeaturePromoActive(GetIphFeature()));
}

// Test that sets up a primary account (without sync) and simulates a click on
// the signout button.
class ProfileMenuViewSignoutTest : public ProfileMenuViewTestBase,
                                   public SigninBrowserTestBase {
 public:
  ProfileMenuViewSignoutTest() = default;

  CoreAccountId account_id() const { return account_id_; }

  bool Signout() {
    OpenProfileMenu();
    if (HasFatalFailure()) {
      return false;
    }

    std::unique_ptr<content::TestNavigationObserver> observer;

    // Note: the signout dialog is only meant to be shown for DICE enabled
    // users. See SigninViewController::ShowSignoutConfirmationPrompt.
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    auto url = GURL(chrome::kChromeUISignoutConfirmationURL);
    observer = std::make_unique<content::TestNavigationObserver>(url);
    observer->StartWatchingNewWebContents();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

    static_cast<ProfileMenuView*>(profile_menu_view())
        ->OnSignoutButtonClicked();

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    if (observer.get()) {
      observer->Wait();
      auto* signin_view_controller = SigninViewController::From(browser());
      auto* signout_ui = SignoutConfirmationUI::GetForTesting(
          signin_view_controller->GetModalDialogWebContentsForTesting());
      if (!signout_ui) {
        return false;
      }

      // TODO(crbug.com/469344442): Explore using a standard widget observer
      // checking for the widget's visibility, instead of custom ui observer.
      TestSignoutConfirmationHandlerWaiter handler_observer(signout_ui);
      handler_observer.Wait();

      // Click "Sign Out Anyway".
      signout_ui->AcceptDialogForTesting();
    }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

    return true;
  }

  GURL GetExpectedLogoutURL() const {
    return GaiaUrls::GetInstance()->LogOutURLWithContinueURL(GURL());
  }

  // SigninBrowserTestBase:
  void SetUpOnMainThread() override {
    SigninBrowserTestBase::SetUpOnMainThread();
    SetTargetBrowser(GetProfile() == browser()->GetProfile()
                         ? browser()
                         : CreateBrowser(GetProfile()));

    // Add an account (no sync) with cookie.
    signin::AccountAvailabilityOptionsBuilder builder =
        identity_test_env()
            ->CreateAccountAvailabilityOptionsBuilder()
            .AsPrimary(signin::ConsentLevel::kSignin)
            .WithCookie();
    AccountInfo account_info =
        identity_test_env()->MakeAccountAvailable(builder.Build(kTestEmail));
    account_id_ = account_info.GetAccountId();
    ASSERT_TRUE(identity_manager()->HasAccountWithRefreshToken(account_id_));
    identity_test_env()->SetFreshnessOfAccountsInGaiaCookie(true);
  }

 private:
  CoreAccountId account_id_;
};

// Checks that signout opens a new logout tab.
IN_PROC_BROWSER_TEST_F(ProfileMenuViewSignoutTest, OpenLogoutTab) {
  // Start from a page that is not the NTP.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("https://www.google.com")));
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  EXPECT_EQ(1, tab_strip->count());
  EXPECT_EQ(0, tab_strip->active_index());
  EXPECT_NE(chrome::ChromeUINewTabURLAsGURL(),
            tab_strip->GetActiveWebContents()->GetURL());

  // Signout creates a new tab.
  ui_test_utils::TabAddedWaiter tab_waiter(browser());
  ASSERT_TRUE(Signout());
  tab_waiter.Wait();
  EXPECT_EQ(2, tab_strip->count());
  EXPECT_EQ(1, tab_strip->active_index());
  content::WebContents* logout_page = tab_strip->GetActiveWebContents();
  EXPECT_EQ(logout_page->GetURL(), GetExpectedLogoutURL());
  EXPECT_FALSE(IdentityManagerFactory::GetForProfile(browser()->GetProfile())
                   ->HasPrimaryAccount(signin::ConsentLevel::kSignin));
}

// Checks that the NTP is navigated to the logout URL, instead of creating
// another tab.
IN_PROC_BROWSER_TEST_F(ProfileMenuViewSignoutTest, SignoutFromNTP) {
  // Start from the NTP.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           chrome::ChromeUINewTabURLAsGURL()));
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  EXPECT_EQ(1, tab_strip->count());
  EXPECT_EQ(0, tab_strip->active_index());
  EXPECT_EQ(chrome::ChromeUINewTabURLAsGURL(),
            tab_strip->GetActiveWebContents()->GetURL());

  // Signout navigates the current tab.
  ASSERT_TRUE(Signout());
  EXPECT_EQ(1, tab_strip->count());
  content::WebContents* logout_page = tab_strip->GetActiveWebContents();
  EXPECT_EQ(logout_page->GetURL(), GetExpectedLogoutURL());
  EXPECT_FALSE(IdentityManagerFactory::GetForProfile(browser()->GetProfile())
                   ->HasPrimaryAccount(signin::ConsentLevel::kSignin));
}

// Signout test that handles logout requests. The parameter indicates whether
// an error page is generated for the logout request.
// Params of the ProfileMenuViewSignoutTestWithNetwork:
// -- bool has_network_error;
class ProfileMenuViewSignoutTestWithNetwork
    : public ProfileMenuViewSignoutTest,
      public testing::WithParamInterface<bool> {
 public:
  ProfileMenuViewSignoutTestWithNetwork()
      : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &ProfileMenuViewSignoutTestWithNetwork::HandleSignoutURL,
        has_network_error()));
  }

  bool has_network_error() const { return GetParam(); }

  // Handles logout requests, either with success or an error page.
  static std::unique_ptr<net::test_server::HttpResponse> HandleSignoutURL(
      bool has_network_error,
      const net::test_server::HttpRequest& request) {
    if (!net::test_server::ShouldHandle(
            request, GaiaUrls::GetInstance()->service_logout_url().GetPath())) {
      return nullptr;
    }

    if (has_network_error) {
      // Return invalid response, triggers an error page.
      return std::make_unique<net::test_server::RawHttpResponse>("", "");
    } else {
      // Return a dummy successful response.
      return std::make_unique<net::test_server::BasicHttpResponse>();
    }
  }

  // Returns whether the web contents is displaying an error page.
  static bool IsErrorPage(content::WebContents* web_contents) {
    return web_contents->GetController()
               .GetLastCommittedEntry()
               ->GetPageType() == content::PAGE_TYPE_ERROR;
  }

  static std::string GenerateTestSuffix(
      const testing::TestParamInfo<bool>& info) {
    std::string suffix;
    suffix.append("Network");
    suffix.append(info.param ? "Off" : "On");
    return suffix;
  }

  // InProcessBrowserTest:
  void SetUp() override {
    ASSERT_TRUE(https_server_.InitializeAndListen());
    ProfileMenuViewSignoutTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ProfileMenuViewSignoutTest::SetUpCommandLine(command_line);
    const GURL& base_url = https_server_.base_url();
    command_line->AppendSwitchASCII(switches::kGaiaUrl, base_url.spec());
  }

  void SetUpOnMainThread() override {
    https_server_.StartAcceptingConnections();
    ProfileMenuViewSignoutTest::SetUpOnMainThread();
  }

 private:
  net::EmbeddedTestServer https_server_;
  base::test::ScopedFeatureList feature_list_;
};

// Tests that the local signout is performed (tokens are deleted) only if the
// logout tab failed to load.
IN_PROC_BROWSER_TEST_P(ProfileMenuViewSignoutTestWithNetwork, Signout) {
  // The test starts from about://blank, which causes the logout to happen in
  // the current tab.
  ASSERT_TRUE(Signout());
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  content::WebContents* logout_page = tab_strip->GetActiveWebContents();
  EXPECT_EQ(logout_page->GetURL(), GetExpectedLogoutURL());

  // Wait until navigation is finished.
  content::TestNavigationObserver navigation_observer(logout_page);
  navigation_observer.Wait();

  EXPECT_EQ(IsErrorPage(logout_page), has_network_error());
  // If there is a load error, the token is deleted locally, otherwise nothing
  // happens because we rely on Gaia to perform the signout.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  EXPECT_EQ(identity_manager->HasAccountWithRefreshToken(account_id()),
            !has_network_error());
  EXPECT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ProfileMenuViewSignoutTestWithNetwork,
    testing::Bool(),
    &ProfileMenuViewSignoutTestWithNetwork::GenerateTestSuffix);

// Test suite that sets up a primary sync account in an error state and
// simulates a click on the sync error button.
class ProfileMenuViewSyncErrorButtonTest : public ProfileMenuViewTestBase,
                                           public InProcessBrowserTest {
 public:
  ProfileMenuViewSyncErrorButtonTest() = default;

  CoreAccountInfo account_info() const { return account_info_; }

  bool Reauth() {
    OpenProfileMenu();
    if (HasFatalFailure()) {
      return false;
    }
    // This test does not check that the reauth button is displayed in the menu,
    // but this is tested in ProfileMenuClickTest.
    base::HistogramTester histogram_tester;
    static_cast<ProfileMenuView*>(profile_menu_view())
        ->OnSyncErrorButtonClicked(
            syncer::SyncService::UserActionableError::kSignInNeedsUpdate);
    histogram_tester.ExpectUniqueSample(
        "Profile.Menu.ClickedActionableItem",
        ProfileMenuViewBase::ActionableItem::kSyncErrorButton,
        /*expected_bucket_count=*/1);
    return true;
  }

  // InProcessBrowserTest:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    SetTargetBrowser(browser());

    // Add an account.
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(browser()->GetProfile());
    account_info_ =
        signin::MakePrimaryAccountAvailable(identity_manager, kTestEmail,
                                            signin::ConsentLevel::kSync)
            .GetCoreAccountInfo();
    signin::SetInvalidRefreshTokenForPrimaryAccount(identity_manager);
    ASSERT_TRUE(
        identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
            account_info_.account_id));
  }

 private:
  CoreAccountInfo account_info_;
};

IN_PROC_BROWSER_TEST_F(ProfileMenuViewSyncErrorButtonTest, OpenReauthTab) {
  // Start from a page that is not the NTP.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("https://www.google.com")));
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  EXPECT_EQ(1, tab_strip->count());
  EXPECT_EQ(0, tab_strip->active_index());
  EXPECT_NE(chrome::ChromeUINewTabURLAsGURL(),
            tab_strip->GetActiveWebContents()->GetURL());

  // Reauth creates a new tab.
  ui_test_utils::TabAddedWaiter tab_waiter(browser());
  ASSERT_TRUE(Reauth());
  tab_waiter.Wait();
  EXPECT_EQ(2, tab_strip->count());
  EXPECT_EQ(1, tab_strip->active_index());
  content::WebContents* reauth_page = tab_strip->GetActiveWebContents();
  EXPECT_THAT(
      reauth_page->GetURL().spec(),
      testing::StartsWith(GaiaUrls::GetInstance()->add_account_url().spec()));
}

// Test suite that makes the sync service unavailable.
class ProfileMenuViewSyncServiceUnavailableTest
    : public ProfileMenuViewBrowserTest {
 public:
  ProfileMenuViewSyncServiceUnavailableTest() {
    // Register a callback to set the SyncService to null for this test.
    dependency_manager_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &ProfileMenuViewSyncServiceUnavailableTest::SetTestingFactories,
                base::Unretained(this)));
  }

 private:
  void SetTestingFactories(content::BrowserContext* context) {
    // Make SyncService return nullptr for this profile.
    SyncServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return nullptr;
            }));
  }

  base::CallbackListSubscription dependency_manager_subscription_;
};

// Checks that the profile menu does not crash and handles kSyncPaused
// gracefully when the sync service is not available. Regression test for
// crbug.com/436603637.
IN_PROC_BROWSER_TEST_F(ProfileMenuViewSyncServiceUnavailableTest,
                       DoesNotCrashWhenSyncPaused) {
  // Add an account with sync consent.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  CoreAccountInfo account_info =
      signin::MakePrimaryAccountAvailable(identity_manager, kTestEmail,
                                          signin::ConsentLevel::kSync)
          .GetCoreAccountInfo();

  // Set an invalid refresh token to trigger the kSyncPaused state.
  signin::SetInvalidRefreshTokenForPrimaryAccount(identity_manager);

  ASSERT_TRUE(
      identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
          account_info.account_id));

  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());

  // Verify that the menu is showing successfully.
  auto* coordinator = ProfileMenuCoordinator::From(browser());
  EXPECT_TRUE(coordinator->IsShowing());
}

#if !BUILDFLAG(IS_CHROMEOS)

class ProfileMenuViewWebOnlyTest : public ProfileMenuViewTestBase,
                                   public SigninBrowserTestBase {
 public:
  // SigninBrowserTestBase:
  void SetUpOnMainThread() override {
    SigninBrowserTestBase::SetUpOnMainThread();
    SetTargetBrowser(browser());

    // Add an account, not signed in.
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(browser()->GetProfile());
    account_info_ =
        identity_test_env()
            ->MakeAccountAvailable(
                kTestEmail, {.primary_account_consent_level = std::nullopt,
                             .set_cookie = true})
            .GetCoreAccountInfo();

    ASSERT_FALSE(
        identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
    signin::AccountsInCookieJarInfo cookie_info =
        identity_manager->GetAccountsInCookieJar();
    ASSERT_EQ(cookie_info.GetAllAccounts().size(), 1u);

    ASSERT_EQ(identity_manager->GetAccountsWithRefreshTokens().size(), 1u);
  }

  void ClickSigninButton() {
    base::HistogramTester histogram_tester;
    OpenProfileMenu();

    // Select the signin button by advancing the focus.
    profile_menu_view()->GetFocusManager()->AdvanceFocus(/*reverse=*/false);
    auto* focused_item =
        profile_menu_view()->GetFocusManager()->GetFocusedView();
    ASSERT_TRUE(focused_item);
    Click(focused_item);

    histogram_tester.ExpectUniqueSample(
        "Profile.Menu.ClickedActionableItem",
        ProfileMenuViewBase::ActionableItem::kSigninAccountButton,
        /*expected_bucket_count=*/1);
  }

  CoreAccountInfo account_info_;
};

// Checks that the signin flow starts in one click.
IN_PROC_BROWSER_TEST_F(ProfileMenuViewWebOnlyTest, ContinueAs) {
  StrictMock<MockSigninUiDelegate> mock_signin_ui_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_auto_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_signin_ui_delegate);
  base::HistogramTester histogram_tester;
  const signin_metrics::AccessPoint expected_access_point =
      signin_metrics::AccessPoint::kProfileMenuPrimaryButton;

  EXPECT_CALL(
      mock_signin_ui_delegate,
      ShowHistorySyncOptinUI(browser()->GetProfile(), account_info_.account_id,
                             expected_access_point));

  ClickSigninButton();
  EXPECT_EQ(IdentityManagerFactory::GetForProfile(browser()->GetProfile())
                ->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
            account_info_.account_id);

  // `Signin.SyncOptIn.Offered` should NOT be recorded if the sync opt-in is
  // not directly offered from the profile menu.
  histogram_tester.ExpectUniqueSample("Signin.SyncOptIn.Offered",
                                      expected_access_point,
                                      /*expected_bucket_count=*/0);
  // `Signin.SignIn.Offered*` should be recorded if the sign-in is offered from
  // the profile menu.
  histogram_tester.ExpectUniqueSample("Signin.SignIn.Offered",
                                      expected_access_point,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample("Signin.SignIn.Offered.WithDefault",
                                      expected_access_point,
                                      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ProfileMenuViewWebOnlyTest, AccountPreferenceSubtitle) {
  signin::AccountPreviewDataService::AccountPreviewPreference pref{
      .gaia_id = GaiaId(account_info_.gaia),
      .preferred_data_types =
          {
              {syncer::PASSWORDS, signin::SyncDataQuartile::kAboveQ3},
          },
      .other_device_info =
          signin::PreferredDeviceInfo{
              .form_factor = sync_pb::
                  SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
              .enabled_data_types = {syncer::PASSWORDS},
          },
  };

  auto* test_service = static_cast<signin::TestAccountPreviewDataService*>(
      AccountPreviewDataServiceFactory::GetForProfile(browser()->GetProfile()));
  test_service->SetPreferredAccountForSignin(pref);

  OpenProfileMenu();

  std::optional<std::string> expected_subtitle =
      signin::GetAccountPreviewProfileMenuSubtitle(account_info_.email, pref);
  ASSERT_TRUE(expected_subtitle.has_value());

  auto get_labels = [](views::View* root,
                       auto& self) -> std::vector<std::u16string> {
    std::vector<std::u16string> labels;
    for (views::View* child : root->children()) {
      if (auto* label = views::AsViewClass<views::Label>(child)) {
        labels.emplace_back(label->GetText());
      }
      auto child_labels = self(child, self);
      labels.insert(labels.end(), child_labels.begin(), child_labels.end());
    }
    return labels;
  };
  std::vector<std::u16string> labels =
      get_labels(profile_menu_view(), get_labels);
  EXPECT_THAT(labels, testing::Contains(base::UTF8ToUTF16(*expected_subtitle)));
}

// The user has a primary web account that cannot be used to sign in due to a
// policy pattern, but they have a secondary account that can be used. The
// "Continue as" button is shown, and clicking it uses the secondary account.
IN_PROC_BROWSER_TEST_F(ProfileMenuViewWebOnlyTest,
                       SigninPatternDisallowedSecondaryAllowed) {
  // Check that the setup was successful.
  PrefService* local_state = g_browser_process->local_state();
  constexpr char kAccountAllowed[] = "foo@signinallowed.com";
  const CoreAccountInfo& disallowed_account = account_info_;
  ASSERT_TRUE(signin::IsUsernameAllowedByPatternFromPrefs(local_state,
                                                          kAccountAllowed));
  ASSERT_FALSE(signin::IsUsernameAllowedByPatternFromPrefs(
      local_state, disallowed_account.email));

  // Add an account, not signed in, and allowed to sign in.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  AccountInfo allowed_account = signin::MakeAccountAvailable(
      identity_manager,
      signin::AccountAvailabilityOptionsBuilder()
          .WithAccessPoint(signin_metrics::AccessPoint::kWebSignin)
          .Build(kAccountAllowed));
  signin::SetCookieAccounts(
      identity_manager, SigninBrowserTestBase::test_url_loader_factory(),
      {{disallowed_account.email, disallowed_account.gaia},
       {std::string(allowed_account.GetEmail()), allowed_account.GetGaiaId()}});
  ASSERT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(identity_manager->GetAccountsWithRefreshTokens().size(), 2u);
  signin::AccountsInCookieJarInfo cookie_info =
      identity_manager->GetAccountsInCookieJar();
  ASSERT_EQ(cookie_info.GetAllAccounts().size(), 2u);
  // Disallowed account is the first in cookies.
  ASSERT_EQ(cookie_info.GetAllAccounts()[0].email, disallowed_account.email);

  ClickSigninButton();

  EXPECT_EQ(
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
      allowed_account.GetAccountId());
}

IN_PROC_BROWSER_TEST_F(ProfileMenuViewWebOnlyTest,
                       PRE_SigninPatternDisallowedSecondaryAllowed) {
  g_browser_process->local_state()->SetString(
      prefs::kGoogleServicesUsernamePattern, "*@signinallowed.com");
}

class ProfileMenuViewSigninPendingTest : public ProfileMenuViewTestBase,
                                         public InProcessBrowserTest {
 public:
  ProfileMenuViewSigninPendingTest() = default;

  CoreAccountInfo account_info() const { return account_info_; }

  // InProcessBrowserTest:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    SetTargetBrowser(browser());

    // Add an account, non-syncing and in authentication error.
    Profile* profile = browser()->GetProfile();
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    account_info_ =
        signin::MakePrimaryAccountAvailable(identity_manager, kTestEmail,
                                            signin::ConsentLevel::kSignin)
            .GetCoreAccountInfo();
    signin::UpdatePersistentErrorOfRefreshTokenForAccount(
        identity_manager, account_info_.account_id,
        GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
            GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                CREDENTIALS_REJECTED_BY_SERVER));
    ASSERT_TRUE(
        identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
            account_info_.account_id));
    ASSERT_FALSE(
        identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSync));
    ASSERT_TRUE(
        identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  }

  void ClickReauthButton() {
    OpenProfileMenu();
    static_cast<ProfileMenuView*>(profile_menu_view())
        ->OnSigninButtonClicked(
            account_info(),
            ProfileMenuViewBase::ActionableItem::kSigninReauthButton,
            signin_metrics::AccessPoint::kProfileMenuPrimaryButton);
    histogram_tester_.ExpectUniqueSample(
        "Profile.Menu.ClickedActionableItem",
        ProfileMenuViewBase::ActionableItem::kSigninReauthButton,
        /*expected_bucket_count=*/1);
  }

 protected:
  base::HistogramTester histogram_tester_;
  CoreAccountInfo account_info_;
};

IN_PROC_BROWSER_TEST_F(ProfileMenuViewSigninPendingTest, OpenReauthTab) {
  // Start from a page that is not the NTP, so that the reauth opens a new tab.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("https://www.google.com")));

  ui_test_utils::TabAddedWaiter tab_waiter(browser());
  ClickReauthButton();
  content::WebContents* reauth_page = tab_waiter.Wait();
  std::string reauth_url = reauth_page->GetURL().spec();
  // The signin page opens (not the sync page).
  EXPECT_THAT(
      reauth_url,
      testing::StartsWith(GaiaUrls::GetInstance()->add_account_url().spec()));
  // The email is pre-filled.
  EXPECT_THAT(reauth_url, testing::HasSubstr(base::EscapeQueryParamValue(
                              account_info_.email, true)));
  histogram_tester_.ExpectUniqueSample(
      "Signin.SigninPending.Offered",
      signin_metrics::AccessPoint::kProfileMenuPrimaryButton, 1);
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

// This class is used to test the existence, the correct order and the call to
// the correct action of the buttons in the profile menu. This is done by
// advancing the focus to each button and simulating a click. It is expected
// that each button records a histogram sample from
// |ProfileMenuViewBase::ActionableItem|.
//
// Subclasses have to implement |GetExpectedActionableItemAtIndex|. The test
// itself should contain the setup and a call to |RunTest|. Example test suite
// instantiation:
//
// class ProfileMenuClickTest_WithPrimaryAccount : public ProfileMenuClickTest {
//   ...
//   ProfileMenuViewBase::ActionableItem GetExpectedActionableItemAtIndex(
//      size_t index) override {
//     return ...;
//   }
// };
//
// IN_PROC_BROWSER_TEST_P(ProfileMenuClickTest_WithPrimaryAccount,
//  SetupAndRunTest) {
//   ... /* setup primary account */
//   RunTest();
// }
//
// INSTANTIATE_TEST_SUITE_P(
//   ,
//   ProfileMenuClickTest_WithPrimaryAccount,
//   ::testing::Range(0, num_of_actionable_items));
//

class ProfileMenuClickTest : public InProcessBrowserTest,
                             public ProfileMenuViewTestBase,
                             public testing::WithParamInterface<size_t> {
 public:
  ProfileMenuClickTest() = default;

  ProfileMenuClickTest(const ProfileMenuClickTest&) = delete;
  ProfileMenuClickTest& operator=(const ProfileMenuClickTest&) = delete;

  ~ProfileMenuClickTest() override = default;

  // InProcessBrowserTest:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    SetTargetBrowser(browser());
  }

  Profile* GetProfile() { return browser()->GetProfile(); }

  virtual ProfileMenuViewBase::ActionableItem GetExpectedActionableItemAtIndex(
      size_t index) = 0;

  AccountInfo EnableSync() {
    AccountInfo account_info = signin::MakePrimaryAccountAvailable(
        identity_manager(), kTestEmail, signin::ConsentLevel::kSync);
    sync_service()->SetSignedIn(signin::ConsentLevel::kSync,
                                account_info.GetCoreAccountInfo());
    return account_info;
  }

  AccountInfo Signin() {
    AccountInfo account_info = signin::MakePrimaryAccountAvailable(
        identity_manager(), kTestEmail, signin::ConsentLevel::kSignin);
    sync_service()->SetSignedIn(signin::ConsentLevel::kSignin,
                                account_info.GetCoreAccountInfo());
    return account_info;
  }

  syncer::TestSyncService* sync_service() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(GetProfile()));
  }

  signin::IdentityManager* identity_manager() {
    return IdentityManagerFactory::GetForProfile(GetProfile());
  }

  void AdvanceFocus(int count) {
    for (int i = 0; i < count; i++) {
      profile_menu_view()->GetFocusManager()->AdvanceFocus(
          /*reverse=*/false);
    }
  }

  views::View* GetFocusedItem() {
    return profile_menu_view()->GetFocusManager()->GetFocusedView();
  }

  // This should be called in the test body.
  void RunTest(bool from_avatar_promo = false) {
    ASSERT_NO_FATAL_FAILURE(
        OpenProfileMenu(/*target_browser=*/nullptr, from_avatar_promo));

    // These tests don't care about performing the actual menu actions, only
    // about the histogram recorded.
    ASSERT_TRUE(profile_menu_view());
    profile_menu_view()->set_perform_menu_actions_for_testing(false);
    AdvanceFocus(/*count=*/GetParam() + 1);
    ASSERT_TRUE(GetFocusedItem());
    Click(GetFocusedItem());
    LOG(INFO) << "Clicked item at index " << GetParam();
    base::RunLoop().RunUntilIdle();

    histogram_tester_.ExpectUniqueSample(
        "Profile.Menu.ClickedActionableItem",
        GetExpectedActionableItemAtIndex(GetParam()),
        /*expected_bucket_count=*/1);

    if (supervised_user::IsPrimaryAccountSubjectToParentalControls(
            identity_manager()) == signin::Tribool::kTrue) {
      histogram_tester_.ExpectUniqueSample(
          "Profile.Menu.ClickedActionableItem_Supervised",
          GetExpectedActionableItemAtIndex(GetParam()),
          /*expected_bucket_count=*/1);
    } else {
      histogram_tester_.ExpectUniqueSample(
          "Profile.Menu.ClickedActionableItem_Supervised",
          GetExpectedActionableItemAtIndex(GetParam()),
          /*expected_bucket_count=*/0);
    }
  }

  base::HistogramTester histogram_tester_;
};

#define PROFILE_MENU_CLICK_TEST_WITH_FEATURE_STATES_F(                    \
    FixtureClass, actionable_item_list, test_case_name, enabled_features, \
    disabled_features)                                                    \
  class test_case_name : public FixtureClass {                            \
   public:                                                                \
    test_case_name() {                                                    \
      scoped_feature_list_##test_case_name.InitWithFeatures(              \
          enabled_features, disabled_features);                           \
    }                                                                     \
    test_case_name(const test_case_name&) = delete;                       \
    test_case_name& operator=(const test_case_name&) = delete;            \
                                                                          \
    ProfileMenuViewBase::ActionableItem GetExpectedActionableItemAtIndex( \
        size_t index) override {                                          \
      return actionable_item_list[index];                                 \
    }                                                                     \
                                                                          \
   private:                                                               \
    base::test::ScopedFeatureList scoped_feature_list_##test_case_name;   \
  };                                                                      \
                                                                          \
  INSTANTIATE_TEST_SUITE_P(                                               \
      , test_case_name,                                                   \
      ::testing::Range(size_t(0), std::size(actionable_item_list)));      \
                                                                          \
  IN_PROC_BROWSER_TEST_P(test_case_name, test_case_name)

// Specialized variant of `PROFILE_MENU_CLICK_TEST_WITH_FEATURE_STATES_F` with
// no features overrides.
#define PROFILE_MENU_CLICK_TEST_F(FixtureClass, actionable_item_list, \
                                  test_case_name)                     \
  PROFILE_MENU_CLICK_TEST_WITH_FEATURE_STATES_F(                      \
      FixtureClass, actionable_item_list, test_case_name, {}, {})

// Specialized variant of `PROFILE_MENU_CLICK_TEST_WITH_FEATURE_STATES_F` using
// `ProfileMenuClickTest` as `FixtureClass`, and allowing to override features
// states.
#define PROFILE_MENU_CLICK_WITH_FEATURE_TEST(                                  \
    actionable_item_list, test_case_name, enabled_features, disabled_features) \
  PROFILE_MENU_CLICK_TEST_WITH_FEATURE_STATES_F(                               \
      ProfileMenuClickTest, actionable_item_list, test_case_name,              \
      enabled_features, disabled_features)

// Specialized variant of `PROFILE_MENU_CLICK_WITH_FEATURE_TEST` with no
// features overrides, which uses `ProfileMenuClickTest` as fixture class.
#define PROFILE_MENU_CLICK_TEST(actionable_item_list, test_case_name)        \
  PROFILE_MENU_CLICK_WITH_FEATURE_TEST(actionable_item_list, test_case_name, \
                                       {}, {})

class BookmarksLimitExceededChecker : public StatusChangeChecker {
 public:
  explicit BookmarksLimitExceededChecker(syncer::SyncServiceImpl* service)
      : service_(service) {}

  bool IsExitConditionSatisfied(std::ostream* os) override {
    *os << "Waiting for kBookmarksLimitExceeded error";
    return service_->GetUserActionableError() ==
           syncer::SyncService::UserActionableError::kBookmarksLimitExceeded;
  }

 private:
  raw_ptr<syncer::SyncServiceImpl> service_;
};

// TODO(crbug.com/452968646): Consider migrating this test to an
// InProcessBrowserTest to simplify the interaction with Sync.
class ProfileMenuViewBookmarksLimitExceededTest
    : public SyncTest,
      public ProfileMenuViewTestBase,
      public testing::WithParamInterface<SyncTest::SetupSyncMode> {
 public:
  ProfileMenuViewBookmarksLimitExceededTest()
      : SyncTest(SINGLE_CLIENT),
        ProfileMenuViewTestBase(/*override_testing_factories=*/false) {}

  void SetUpOnMainThread() override {
    SyncTest::SetUpOnMainThread();
    ASSERT_TRUE(SetupClients());
    if (GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly) {
      bookmark_sync_service_ =
          AccountBookmarkSyncServiceFactory::GetForProfile(GetProfile(0));
    } else {
      bookmark_sync_service_ =
          LocalOrSyncableBookmarkSyncServiceFactory::GetForProfile(
              GetProfile(0));
    }
  }

  void TearDownOnMainThread() override {
    bookmark_sync_service_ = nullptr;
    ExcludeDataTypesFromCheckForDataTypeFailures({syncer::BOOKMARKS});
    SyncTest::TearDownOnMainThread();
  }

  SyncTest::SetupSyncMode GetSetupSyncMode() const override {
    return GetParam();
  }

  void EnableSync() {
    ASSERT_TRUE(SetupSync());
    SetTargetBrowser(GetBrowser(0));
    GetBrowser(0)->GetWindow()->Show();
    ProfileAttributesEntry* entry =
        g_browser_process->profile_manager()
            ->GetProfileAttributesStorage()
            .GetProfileAttributesWithPath(GetProfile(0)->GetPath());
    ASSERT_TRUE(entry);
    entry->SetLocalProfileName(u"TestName", /*is_default_name=*/false);
  }

  void SimulateBookmarksLimitExceededError() {
    bookmark_sync_service_->SetLocalBookmarksLimitForTesting(0);

    // Add a bookmark to trigger the check.
    bookmarks::BookmarkModel* model =
        BookmarkModelFactory::GetForBrowserContext(GetProfile(0));
    const bookmarks::BookmarkNode* parent_node = model->bookmark_bar_node();
    if (GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly) {
      parent_node = model->account_bookmark_bar_node();
      ASSERT_TRUE(parent_node);
    }
    bookmarks::test::AddNodesFromModelString(model, parent_node, "1 ");

    // Wait for the error to appear in SyncService.
    BookmarksLimitExceededChecker checker(GetSyncService(0));
    ASSERT_TRUE(checker.Wait());
  }

 private:
  raw_ptr<sync_bookmarks::BookmarkSyncService> bookmark_sync_service_ = nullptr;
};

IN_PROC_BROWSER_TEST_P(ProfileMenuViewBookmarksLimitExceededTest,
                       ResolveBookmarksLimitExceededError) {
  EnableSync();
  SimulateBookmarksLimitExceededError();

  OpenProfileMenu();
  ASSERT_TRUE(profile_menu_view());

  // Find the error button in the menu.
  profile_menu_view()->GetFocusManager()->AdvanceFocus(/*reverse=*/false);
  views::View* focused_item =
      profile_menu_view()->GetFocusManager()->GetFocusedView();
  ASSERT_TRUE(focused_item);

  // Store the tab count.
  int tab_count = GetBrowser(0)->GetTabStripModel()->count();

  // Click the focused item (which should be the error button).
  ui_test_utils::TabAddedWaiter tab_waiter(GetBrowser(0));
  Click(focused_item);
  tab_waiter.Wait();

  // Check that a new tab was opened.
  EXPECT_EQ(GetBrowser(0)->GetTabStripModel()->count(), tab_count + 1);
  EXPECT_EQ(GetBrowser(0)
                ->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetVisibleURL(),
            GURL(kBookmarksLimitExceededHelpCenter));

  // Check that the error is cleared.
  EXPECT_NE(GetSyncService(0)->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kBookmarksLimitExceeded);
}

INSTANTIATE_TEST_SUITE_P(,
                         ProfileMenuViewBookmarksLimitExceededTest,
                         GetSyncTestModes(),
                         testing::PrintToStringParamName());

// List of actionable items in the correct order as they appear in the menu. If
// a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_SingleProfileWithCustomName = {
    ProfileMenuViewBase::ActionableItem::kSigninButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kSigninButton};

PROFILE_MENU_CLICK_TEST(kActionableItems_SingleProfileWithCustomName,
                        ProfileMenuClickTest_SingleProfileWithCustomName) {
  profiles::UpdateProfileName(browser()->GetProfile(), u"Custom name");
  RunTest();
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
constexpr std::array kActionableItems_SingleProfileWithCrossDevicePromo = {
    ProfileMenuViewBase::ActionableItem::kHistorySyncButton,
    ProfileMenuViewBase::ActionableItem::kSigninOnPhoneButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
    ProfileMenuViewBase::ActionableItem::kSignoutButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    ProfileMenuViewBase::ActionableItem::kHistorySyncButton};

PROFILE_MENU_CLICK_WITH_FEATURE_TEST(
    kActionableItems_SingleProfileWithCrossDevicePromo,
    ProfileMenuClickTest_SingleProfileWithCrossDevicePromo,
    /*enabled_features=*/{switches::kCrossDeviceSigninFromDesktop},
    /*disabled_features=*/{}) {
  profiles::UpdateProfileName(browser()->GetProfile(), u"Custom name");
  Signin();
  // Clears all the other signed in device to make sure the cross sign-in promo
  // can be shown.
  ClearAllSignedInDevices();
  RunTest();
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// List of actionable items in the correct order as they appear in the menu. If
// a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_ManagedProfile = {
    ProfileMenuViewBase::ActionableItem::kProfileManagementLabel,
    ProfileMenuViewBase::ActionableItem::kSigninButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kProfileManagementLabel};

PROFILE_MENU_CLICK_TEST(kActionableItems_ManagedProfile,
                        ProfileMenuClickTest_ManagedProfile) {
  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      scoped_browser_management_ =
          std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
              policy::ManagementServiceFactory::GetForProfile(
                  browser()->GetProfile()),
              policy::EnterpriseManagementAuthority::CLOUD);
  RunTest();
}

// List of actionable items in the correct order as they appear in the menu. If
// a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_MultipleProfiles = {
    ProfileMenuViewBase::ActionableItem::kSigninButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kExitProfileButton,
    ProfileMenuViewBase::ActionableItem::kOtherProfileButton,
    ProfileMenuViewBase::ActionableItem::kOtherProfileButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kSigninButton};

PROFILE_MENU_CLICK_TEST(kActionableItems_MultipleProfiles,
                        ProfileMenuClickTest_MultipleProfiles) {
  // Add two additional profiles.
  Profile* other_profile = CreateAdditionalProfile();
  CreateAdditionalProfile();
  // Open a browser for another profile, and a second browser for the current
  // profile, so the kExitProfileButton is shown.
  CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(other_profile, /*from_user_gesture=*/true));
  SetTargetBrowser(CreateBrowser(browser()->GetProfile()));
  RunTest();
}

// List of actionable items in the correct order as they appear in the menu. If
// a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_WebOnly = {
    ProfileMenuViewBase::ActionableItem::kSigninAccountButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kSigninAccountButton};

PROFILE_MENU_CLICK_TEST(kActionableItems_WebOnly,
                        ProfileMenuClickTest_WebOnly) {
  // Add an account, not signed in.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  signin::AccountAvailabilityOptionsBuilder builder;
  AccountInfo account_info = signin::MakeAccountAvailable(
      identity_manager,
      builder.WithAccessPoint(signin_metrics::AccessPoint::kWebSignin)
          .Build(kTestEmail));
  signin::SetCookieAccounts(
      identity_manager, test_url_loader_factory(),
      {{std::string(account_info.GetEmail()), account_info.GetGaiaId()}});
  ASSERT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(identity_manager->GetAccountsWithRefreshTokens().size(), 1u);

  RunTest();
}

// List of actionable items in the correct order as they appear in the menu. If
// a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_SyncEnabled = {
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kSyncSettingsButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton};

PROFILE_MENU_CLICK_TEST(kActionableItems_SyncEnabled,
                        ProfileMenuClickTest_SyncEnabled) {
  EnableSync();
  RunTest();
}

// List of actionable items in the correct order as they appear in the menu with
// Sync error. If a new button is added to the menu, it should also be added to
// this list.
constexpr std::array kActionableItems_SyncError = {
    ProfileMenuViewBase::ActionableItem::kSyncErrorButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kSyncSettingsButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kSyncErrorButton};

PROFILE_MENU_CLICK_TEST(kActionableItems_SyncError,
                        ProfileMenuClickTest_SyncError) {
  EnableSync();
  // Triggers SyncError.
  sync_service()->GetUserSettings()->ClearInitialSyncFeatureSetupComplete();
  sync_service()->FireStateChanged();

  RunTest();
}

// List of actionable items in the correct order as they appear in the menu in
// Sync paused. If a new button is added to the menu, it should also be added to
// this list.
constexpr std::array kActionableItems_SyncPaused = {
    ProfileMenuViewBase::ActionableItem::kSyncErrorButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kSyncSettingsButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kSyncErrorButton};

PROFILE_MENU_CLICK_TEST(kActionableItems_SyncPaused,
                        ProfileMenuClickTest_SyncPaused) {
  EnableSync();
  ASSERT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSync));
  signin::SetInvalidRefreshTokenForPrimaryAccount(identity_manager());
  sync_service()->SetPersistentAuthError();
  ASSERT_EQ(syncer::SyncService::TransportState::PAUSED,
            sync_service()->GetTransportState());

  RunTest();
}

// List of actionable items in the correct order as they appear in the menu with
// signin disallowed. If a new button is added to the menu, it should also be
// added to this list.
constexpr std::array kActionableItems_SigninDisallowed = {
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kGoogleServicesSettingsButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton};

PROFILE_MENU_CLICK_TEST(kActionableItems_SigninDisallowed,
                        ProfileMenuClickTest_SigninDisallowed) {
  // Check that the setup was successful.
  ASSERT_FALSE(
      browser()->GetProfile()->GetPrefs()->GetBoolean(prefs::kSigninAllowed));

  RunTest();
}

IN_PROC_BROWSER_TEST_P(ProfileMenuClickTest_SigninDisallowed,
                       PRE_ProfileMenuClickTest_SigninDisallowed) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSigninAllowedOnNextStartup, false);
}

// List of actionable items in the correct order as they appear in the menu when
// the web account is disallowed by pattern. If a new button is added to the
// menu, it should also be added to this list.
constexpr std::array kActionableItems_SigninPatternDisallowed = {
    // Non-personalized signin button.
    ProfileMenuViewBase::ActionableItem::kSigninButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kSigninButton};

// In this test, the user has an account on the web, but this account is not
// allowed to be signed in due to a pattern set by policy.
// The test checks that a generic non-personalized button is shown in the menu
// -- as opposed to a personalized "Continue as" button. This is checked by
// verifying that the first item in the menu is `kSigninButton`, and not
// `kSigninAccountButton`.
PROFILE_MENU_CLICK_TEST(kActionableItems_SigninPatternDisallowed,
                        ProfileMenuClickTest_SigninPatternDisallowed) {
  // Check that the setup was successful.
  PrefService* local_state = g_browser_process->local_state();
  constexpr char kAccountNotAllowed[] = "foo@notallowed.com";
  ASSERT_TRUE(signin::IsUsernameAllowedByPatternFromPrefs(
      local_state, "foo@signinallowed.com"));
  ASSERT_FALSE(signin::IsUsernameAllowedByPatternFromPrefs(local_state,
                                                           kAccountNotAllowed));

  // Add an account, not signed in.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  signin::AccountAvailabilityOptionsBuilder builder;
  AccountInfo account_info = signin::MakeAccountAvailable(
      identity_manager,
      builder.WithAccessPoint(signin_metrics::AccessPoint::kWebSignin)
          .Build(kAccountNotAllowed));
  signin::SetCookieAccounts(
      identity_manager, test_url_loader_factory(),
      {{std::string(account_info.GetEmail()), account_info.GetGaiaId()}});
  ASSERT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(identity_manager->GetAccountsWithRefreshTokens().size(), 1u);

  RunTest();
}

IN_PROC_BROWSER_TEST_P(ProfileMenuClickTest_SigninPatternDisallowed,
                       PRE_ProfileMenuClickTest_SigninPatternDisallowed) {
  g_browser_process->local_state()->SetString(
      prefs::kGoogleServicesUsernamePattern, "*@signinallowed.com");
}

// List of actionable items in the correct order as they appear in the menu when
// the web account is disallowed by pattern, but a secondary account is allowed.
// If a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_SigninPatternDisallowedSecondaryAllowed =
    {
        // Personalized signin button.
        ProfileMenuViewBase::ActionableItem::kSigninAccountButton,
        ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
        ProfileMenuViewBase::ActionableItem::kEditProfileButton,
        ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
        ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
        ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
        // The first button is added again to finish the cycle and test that
        // there are no other buttons at the end.
        ProfileMenuViewBase::ActionableItem::kSigninAccountButton};

// This test is similar to the previous one, but the user has a secondary
// account that is allowed. The first button is now `kSigninAccountButton` which
// is "Continue as". Clicking the button would sign the user in with the allowed
// account, but this test does not actually check that.
PROFILE_MENU_CLICK_TEST(
    kActionableItems_SigninPatternDisallowedSecondaryAllowed,
    ProfileMenuClickTest_SigninPatternDisallowedSecondaryAllowed) {
  // Check that the setup was successful.
  PrefService* local_state = g_browser_process->local_state();
  constexpr char kAccountNotAllowed[] = "foo@notallowed.com";
  constexpr char kAccountAllowed[] = "foo@signinallowed.com";
  ASSERT_TRUE(signin::IsUsernameAllowedByPatternFromPrefs(local_state,
                                                          kAccountAllowed));
  ASSERT_FALSE(signin::IsUsernameAllowedByPatternFromPrefs(local_state,
                                                           kAccountNotAllowed));

  // Add an account, not signed in.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  AccountInfo disallowed_account = signin::MakeAccountAvailable(
      identity_manager,
      signin::AccountAvailabilityOptionsBuilder()
          .WithAccessPoint(signin_metrics::AccessPoint::kWebSignin)
          .Build(kAccountNotAllowed));
  AccountInfo allowed_account = signin::MakeAccountAvailable(
      identity_manager,
      signin::AccountAvailabilityOptionsBuilder()
          .WithAccessPoint(signin_metrics::AccessPoint::kWebSignin)
          .Build(kAccountAllowed));
  signin::SetCookieAccounts(
      identity_manager, test_url_loader_factory(),
      {{std::string(disallowed_account.GetEmail()),
        disallowed_account.GetGaiaId()},
       {std::string(allowed_account.GetEmail()), allowed_account.GetGaiaId()}});
  ASSERT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(identity_manager->GetAccountsWithRefreshTokens().size(), 2u);
  signin::AccountsInCookieJarInfo cookie_info =
      identity_manager->GetAccountsInCookieJar();
  ASSERT_EQ(cookie_info.GetAllAccounts().size(), 2u);
  // Disallowed account is the first in cookies.
  ASSERT_EQ(cookie_info.GetAllAccounts()[0].email, kAccountNotAllowed);

  RunTest();
}

IN_PROC_BROWSER_TEST_P(
    ProfileMenuClickTest_SigninPatternDisallowedSecondaryAllowed,
    PRE_ProfileMenuClickTest_SigninPatternDisallowedSecondaryAllowed) {
  g_browser_process->local_state()->SetString(
      prefs::kGoogleServicesUsernamePattern, "*@signinallowed.com");
}

// List of actionable items in the correct order as they appear in the menu. If
// a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_SignedIn = {
    ProfileMenuViewBase::ActionableItem::kHistorySyncButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
    ProfileMenuViewBase::ActionableItem::kSignoutButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kHistorySyncButton};

PROFILE_MENU_CLICK_TEST(kActionableItems_SignedIn,
                        ProfileMenuClickTest_SignedIn) {
  Signin();
  RunTest();
}

// List of actionable items in the correct order as they appear in the menu. If
// a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_WithBatchUploadPromoButton = {
    ProfileMenuViewBase::ActionableItem::kHistorySyncButton,
    ProfileMenuViewBase::ActionableItem::kBatchUploadButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
    ProfileMenuViewBase::ActionableItem::kSignoutButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kHistorySyncButton};

PROFILE_MENU_CLICK_WITH_FEATURE_TEST(
    kActionableItems_WithBatchUploadPromoButton,
    ProfileMenuClickTest_WithBatchUploadPromoButton,
    /*enabled_features=*/
    {switches::kSigninWindows10DepreciationStateBypassForTesting},
    /*disabled_features=*/{}) {
  Signin();
  // Regular local data type.
  batch_upload_test_helper().SetReturnDescriptions(syncer::PASSWORDS,
                                                   /*item_count=*/5);

  RunTest();
}

// List of actionable items in the correct order as they appear in the menu. If
// a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_WithBatchUploadPrimaryPromoButton = {
    ProfileMenuViewBase::ActionableItem::kBatchUploadAsPrimaryButton,
    ProfileMenuViewBase::ActionableItem::kBatchUploadButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
    ProfileMenuViewBase::ActionableItem::kSignoutButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kBatchUploadAsPrimaryButton};

PROFILE_MENU_CLICK_WITH_FEATURE_TEST(
    kActionableItems_WithBatchUploadPrimaryPromoButton,
    ProfileMenuClickTest_WithBatchUploadPrimaryPromoButton,
    /*enabled_features=*/
    {switches::kSigninWindows10DepreciationStateBypassForTesting},
    /*disabled_features=*/{}) {
  Signin();
  signin_util::EnableHistorySync(sync_service());
  batch_upload_test_helper().SetReturnDescriptions(syncer::PASSWORDS,
                                                   /*item_count=*/5);

  RunTest(/*from_avatar_promo=*/true);
}

// List of actionable items in the correct order as they appear in the menu when
// batch upload is eligible, but the menu is opened normally (outside pill
// expansion). Only the row button to upload data is shown, not the primary
// promo button.
constexpr std::array kActionableItems_WithBatchUploadOnlyRowButton = {
    ProfileMenuViewBase::ActionableItem::kBatchUploadButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
    ProfileMenuViewBase::ActionableItem::kSignoutButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kBatchUploadButton};

PROFILE_MENU_CLICK_WITH_FEATURE_TEST(
    kActionableItems_WithBatchUploadOnlyRowButton,
    ProfileMenuClickTest_WithBatchUploadOnlyRowButton,
    /*enabled_features=*/
    {switches::kSigninWindows10DepreciationStateBypassForTesting},
    /*disabled_features=*/{}) {
  Signin();
  signin_util::EnableHistorySync(sync_service());
  batch_upload_test_helper().SetReturnDescriptions(syncer::PASSWORDS,
                                                   /*item_count=*/5);

  RunTest(/*from_avatar_promo=*/false);
}

// List of actionable items in the correct order as they appear in the menu. If
// a new button is added to the menu, it should also be added to this list.
constexpr std::array
    kActionableItems_WithBatchUploadWindows10DepreciationPrimaryPromoButton = {
        ProfileMenuViewBase::ActionableItem::
            kBatchUploadWindows10DepreciationAsPrimaryButton,
        ProfileMenuViewBase::ActionableItem::kBatchUploadButton,
        ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
        ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
        ProfileMenuViewBase::ActionableItem::kEditProfileButton,
        ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
        ProfileMenuViewBase::ActionableItem::kSignoutButton,
        ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
        ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
        ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
        // The first button is added again to finish the cycle and test that
        // there are no other buttons at the end.
        ProfileMenuViewBase::ActionableItem::
            kBatchUploadWindows10DepreciationAsPrimaryButton};

PROFILE_MENU_CLICK_WITH_FEATURE_TEST(
    kActionableItems_WithBatchUploadWindows10DepreciationPrimaryPromoButton,
    ProfileMenuClickTest_WithBatchUploadWindows10DepreciationPrimaryPromoButton,
    /*enabled_features=*/
    {switches::kSigninWindows10DepreciationStateForTesting},
    /*disabled_features=*/{}) {
  Signin();
  // Any (local/account storage) valid data type.
  batch_upload_test_helper().SetReturnDescriptions(syncer::PASSWORDS,
                                                   /*item_count=*/5);

  RunTest(/*from_avatar_promo=*/true);
}

// List of actionable items in the correct order as they appear in the menu. If
// a new button is added to the menu, it should also be added to this list.
constexpr std::array
    kActionableItems_WithBatchUploadBookmarksPrimaryPromoButton = {
        ProfileMenuViewBase::ActionableItem::
            kBatchUploadWithBookmarksAsPrimaryButton,
        ProfileMenuViewBase::ActionableItem::kBatchUploadButton,
        ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
        ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
        ProfileMenuViewBase::ActionableItem::kEditProfileButton,
        ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
        ProfileMenuViewBase::ActionableItem::kSignoutButton,
        ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
        ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
        ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
        // The first button is added again to finish the cycle and test that
        // there are no other buttons at the end.
        ProfileMenuViewBase::ActionableItem::
            kBatchUploadWithBookmarksAsPrimaryButton};

PROFILE_MENU_CLICK_WITH_FEATURE_TEST(
    kActionableItems_WithBatchUploadBookmarksPrimaryPromoButton,
    ProfileMenuClickTest_WithBatchUploadBookmarksPrimaryPromoButton,
    /*enabled_features=*/
    {switches::kSigninWindows10DepreciationStateBypassForTesting},
    /*disabled_features=*/{}) {
  AccountInfo account_info = Signin();

  // Bookmarks with previously syncing account creates a different type of promo
  // to be shown.
  browser()->GetProfile()->GetPrefs()->SetString(
      prefs::kGoogleServicesLastSyncingGaiaId,
      account_info.GetGaiaId().ToString());
  batch_upload_test_helper().SetReturnDescriptions(syncer::BOOKMARKS,
                                                   /*item_count=*/5);

  RunTest(/*from_avatar_promo=*/true);
}

// List of actionable items in the correct order as they appear in the menu in
// signin pending state. If a new button is added to the menu, it should also be
// added to this list.
constexpr std::array kActionableItems_WithPendingAccount = {
    ProfileMenuViewBase::ActionableItem::kSigninReauthButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
    ProfileMenuViewBase::ActionableItem::kSignoutButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kSigninReauthButton};

PROFILE_MENU_CLICK_TEST(kActionableItems_WithPendingAccount,
                        ProfileMenuClickTest_WithPendingAccount) {
  AccountInfo account_info = Signin();
  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      identity_manager(), account_info.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  RunTest();
}

constexpr std::array
    kActionableItems_GuestProfileButtonNotAvailable_SignedInSupervised = {
        ProfileMenuViewBase::ActionableItem::kProfileManagementLabel,
        ProfileMenuViewBase::ActionableItem::kHistorySyncButton,
        ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
        ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
        ProfileMenuViewBase::ActionableItem::kEditProfileButton,
        ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
        ProfileMenuViewBase::ActionableItem::kSignoutButton,
        ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
        // The kGuestProfileButton entry is not present.
        ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
        // The first button is added again to finish the cycle and test that
        // there are no other buttons at the end.
        ProfileMenuViewBase::ActionableItem::kProfileManagementLabel,
};

PROFILE_MENU_CLICK_TEST(
    kActionableItems_GuestProfileButtonNotAvailable_SignedInSupervised,
    ProfileMenuClickTest_GuestProfileButtonNotAvailable_SignedInSupervised) {
  AccountInfo account_info = Signin();
  supervised_user::UpdateSupervisionStatusForAccount(
      account_info, identity_manager(),
      /*is_subject_to_parental_controls=*/true);

  // Check setup.
  ASSERT_FALSE(profiles::IsGuestModeEnabled(*GetProfile()));

  RunTest();
}

// List of actionable items in the correct order as they appear in the menu.
// If a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_IncognitoProfile = {
    ProfileMenuViewBase::ActionableItem::kExitProfileButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kExitProfileButton};

PROFILE_MENU_CLICK_TEST(kActionableItems_IncognitoProfile,
                        ProfileMenuClickTest_IncognitoProfile) {
  SetTargetBrowser(CreateIncognitoBrowser(browser()->GetProfile()));

  RunTest();
}

class ProfileMenuClickTestEnterpriseIsolated : public ProfileMenuClickTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

// List of actionable items in the correct order as they appear in the menu.
// If a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_EnterpriseIsolatedProfile = {
    ProfileMenuViewBase::ActionableItem::kProfileManagementLabel,
    ProfileMenuViewBase::ActionableItem::kExitProfileButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kProfileManagementLabel};

PROFILE_MENU_CLICK_TEST_F(ProfileMenuClickTestEnterpriseIsolated,
                          kActionableItems_EnterpriseIsolatedProfile,
                          ProfileMenuClickTest_EnterpriseIsolatedProfile) {
  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);
  policy::ScopedManagementServiceOverrideForTesting scoped_browser_management(
      policy::ManagementServiceFactory::GetForProfile(browser()->GetProfile()),
      policy::EnterpriseManagementAuthority::CLOUD);

  BrowserWindowInterface* isolated_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  ASSERT_TRUE(
      isolated_browser->GetProfile()->IsEnterpriseIsolatedModeProfile());
  SetTargetBrowser(isolated_browser);

  RunTest();
}

// List of actionable items in the correct order as they appear in the menu.
// If a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_GuestProfile = {
    ProfileMenuViewBase::ActionableItem::kExitProfileButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    // Note that the test does not rely on the specific order of running test
    // instances, but considers the relative order of the actionable items in
    // this array. So for the last item, it does N+1 steps through the menu (N
    // being the number of items in the menu) and checks if the last item in
    // this array triggers the same action as the first one.
    ProfileMenuViewBase::ActionableItem::kExitProfileButton};

PROFILE_MENU_CLICK_TEST(kActionableItems_GuestProfile,
                        ProfileMenuClickTest_GuestProfile) {
  SetTargetBrowser(CreateGuestBrowser());

  RunTest();
}

class MockPasskeyUnlockManager : public webauthn::PasskeyUnlockManager {
 public:
  MOCK_METHOD(bool, ShouldDisplayErrorUi, (), (const, override));
};

class ProfileMenuClickTestWithPasskeyError : public ProfileMenuClickTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    ProfileMenuClickTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&ProfileMenuClickTestWithPasskeyError::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

 private:
  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    webauthn::PasskeyUnlockManagerFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          auto passkey_unlock_manager =
              std::make_unique<MockPasskeyUnlockManager>();
          ON_CALL(*passkey_unlock_manager, ShouldDisplayErrorUi())
              .WillByDefault(testing::Return(true));
          return passkey_unlock_manager;
        }));
  }

  base::CallbackListSubscription create_services_subscription_;
};

// List of actionable items in the correct order as they appear in the menu with
// Passkey unlock error. If a new button is added to the menu, it should also be
// added to this list.
constexpr std::array kActionableItems_PasskeyUnlockError = {
    ProfileMenuViewBase::ActionableItem::kPasskeyUnlockButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
    ProfileMenuViewBase::ActionableItem::kSignoutButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kPasskeyUnlockButton};

PROFILE_MENU_CLICK_TEST_WITH_FEATURE_STATES_F(
    ProfileMenuClickTestWithPasskeyError,
    kActionableItems_PasskeyUnlockError,
    ProfileMenuClickTest_PasskeyUnlockError,
    /*enabled_features=*/{device::kPasskeyUnlockErrorUi},
    /*disabled_features=*/{device::kPasskeyUnlockIdentityErrorUi}) {
  // For ensuring that the Passkey unlock card will be displayed we need to
  // ensure that we are in signed-in state, and that the sync history is
  // enabled.
  Signin();
  signin_util::EnableHistorySync(sync_service());
  RunTest();
}

// List of actionable items in the correct order as they appear in the menu with
// Passkey unlock error. If a new button is added to the menu, it should also be
// added to this list.
constexpr std::array
    kActionableItems_PasskeyUnlockError_WhenUnconsentedAccountSignedIn = {
        ProfileMenuViewBase::ActionableItem::kPasskeyUnlockButton,
        ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
        ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
        ProfileMenuViewBase::ActionableItem::kEditProfileButton,
        ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
        ProfileMenuViewBase::ActionableItem::kSignoutButton,
        ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
        ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
        ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
        // The first button is added again to finish the cycle and test that
        // there are no other buttons at the end.
        ProfileMenuViewBase::ActionableItem::kPasskeyUnlockButton};

PROFILE_MENU_CLICK_TEST_WITH_FEATURE_STATES_F(
    ProfileMenuClickTestWithPasskeyError,
    kActionableItems_PasskeyUnlockError_WhenUnconsentedAccountSignedIn,
    ProfileMenuClickTest_PasskeyUnlockError_WhenUnconsentedAccountSignedIn,
    /*enabled_features=*/{device::kPasskeyUnlockErrorUi},
    /*disabled_features=*/{device::kPasskeyUnlockIdentityErrorUi}) {
  // Ensuring that we are in the state when sync-the-transport is enabled but
  // sync-the-feature is not enabled. In this case we can already display a
  // passkey promo.
  Signin();
  RunTest();
}

class ProfileMenuViewPasskeyUnlockIdentityErrorTest
    : public ProfileMenuViewBrowserTest {
 public:
  ProfileMenuViewPasskeyUnlockIdentityErrorTest() {
    feature_list_.InitWithFeatures(
        {device::kPasskeyUnlockErrorUi, device::kPasskeyUnlockIdentityErrorUi},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ProfileMenuViewPasskeyUnlockIdentityErrorTest,
                       OpenPasskeyUnlockTab) {
  Profile* profile = browser()->GetProfile();
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  AccountInfo account_info = signin::MakePrimaryAccountAvailable(
      identity_manager, kTestEmail, signin::ConsentLevel::kSignin);
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin,
                            account_info.GetCoreAccountInfo());
  sync_service->SetPasskeysLocked(true);
  ASSERT_EQ(sync_service->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kPasskeysLocked);

  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  ASSERT_TRUE(profile_menu_view());

  // Advance focus to the first actionable item in the menu (the Sync error
  // button) and click it with `perform_menu_actions` enabled.
  profile_menu_view()->GetFocusManager()->AdvanceFocus(/*reverse=*/false);
  views::View* focused_item =
      profile_menu_view()->GetFocusManager()->GetFocusedView();
  ASSERT_TRUE(focused_item);
  auto* error_button = views::AsViewClass<views::LabelButton>(focused_item);
  ASSERT_TRUE(error_button);
  EXPECT_EQ(error_button->GetText(),
            webauthn::GetPasskeyErrorProfileMenuButtonLabel());

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  const int initial_tab_count = tab_strip->count();
  base::HistogramTester histogram_tester;
  ui_test_utils::TabAddedWaiter tab_waiter(browser());
  Click(focused_item);
  content::WebContents* unlock_tab = tab_waiter.Wait();

  EXPECT_EQ(tab_strip->count(), initial_tab_count + 1);
  ASSERT_TRUE(unlock_tab);
  EXPECT_EQ(tab_strip->GetActiveWebContents(), unlock_tab);
  EXPECT_EQ(unlock_tab->GetVisibleURL(),
            GaiaUrls::GetInstance()->SigninChromePasskeyUnlockUrl(
                /*account_index=*/0));
  histogram_tester.ExpectUniqueSample(
      "Profile.Menu.ClickedActionableItem",
      ProfileMenuViewBase::ActionableItem::kSyncErrorButton,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryFlowTriggeredEndpoint",
      trusted_vault::TrustedVaultRecoveryFlowEndpoint::kDesktop,
      /*expected_bucket_count=*/1);
  TrustedVaultEncryptionKeysTabHelper* tab_helper =
      TrustedVaultEncryptionKeysTabHelper::FromWebContents(unlock_tab);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->user_action_trigger(),
            trusted_vault::TrustedVaultUserActionTriggerForUMA::
                kPasskeyUnlockProfileMenu);
}

#if !BUILDFLAG(IS_CHROMEOS)
class ProfileMenuClickTestWebApp : public ProfileMenuClickTest {
 protected:
  void SetUpOnMainThread() override {
    ProfileMenuClickTest::SetUpOnMainThread();

    // OS integration is needed to be able to launch web applications. This
    // override ensures OS integration doesn't leave any traces.
    override_registration_ =
        web_app::OsIntegrationTestOverrideImpl::OverrideForTesting();
  }

  void TearDownOnMainThread() override {
    for (Profile* profile :
         g_browser_process->profile_manager()->GetLoadedProfiles()) {
      web_app::test::UninstallAllWebApps(profile);
    }
    override_registration_.reset();
    ProfileMenuClickTest::TearDownOnMainThread();
  }

  WebAppFrameToolbarTestHelper& toolbar_helper() {
    return web_app_frame_toolbar_helper_;
  }

 private:
  // OS integration is needed to be able to launch web applications. This
  // override ensures OS integration doesn't leave any traces.
  std::unique_ptr<web_app::OsIntegrationTestOverrideImpl::BlockingRegistration>
      override_registration_;
  WebAppFrameToolbarTestHelper web_app_frame_toolbar_helper_;
};

// List of actionable items in the correct order as they appear in the menu.
// If a new button is added to the menu, it should also be added to this list.
constexpr std::array kActionableItems_PasswordManagerWebApp = {
    ProfileMenuViewBase::ActionableItem::kOtherProfileButton};

PROFILE_MENU_CLICK_TEST_F(ProfileMenuClickTestWebApp,
                          kActionableItems_PasswordManagerWebApp,
                          ProfileMenuClickTest_PasswordManagerWebApp) {
  // Add an additional profile.
  CreateAdditionalProfile();

  // Install and launch an application for the first profile.
  toolbar_helper().InstallAndLaunchCustomWebApp(
      browser(), CreatePasswordManagerWebAppInfo(),
      GURL(kPasswordManagerPWAUrl));
  SetTargetBrowser(toolbar_helper().app_browser());
  RunTest();
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
// List of actionable items in the correct order as they appear in the menu.
// If a new button is added to the menu, it should also be added to this list.
// Unfortunately by how Click Tests work we can't verify how many other profile
// buttons are present, so this test merely verifies that at least one exists.
constexpr std::array kActionableItems_RegularWebApp = {
    ProfileMenuViewBase::ActionableItem::kOtherProfileButton};
PROFILE_MENU_CLICK_TEST_F(ProfileMenuClickTestWebApp,
                          kActionableItems_RegularWebApp,
                          ProfileMenuClickTest_RegularWebApp) {
  // Add an additional profile.
  Profile* profile1 = GetProfile();
  Profile* profile2 = CreateAdditionalProfile();

  // Install and launch an application in profile1 and also install the same
  // app in profile2.
  webapps::AppId app_id = toolbar_helper().InstallAndLaunchWebApp(
      profile1, GURL("https://test.org"));
  SetTargetBrowser(toolbar_helper().app_browser());
  EXPECT_EQ(app_id,
            toolbar_helper().InstallWebApp(profile2, GURL("https://test.org")));

  RunTest();
}
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
class ProfileMenuHatsSurveyTest : public ProfileMenuViewTestBase,
                                  public InProcessBrowserTest {
 public:
  ProfileMenuHatsSurveyTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{switches::kChromeIdentitySurveySwitchProfileFromProfileMenu, {}},
         {switches::kChromeIdentitySurveyProfileMenuDismissed, {}},
         {switches::kChromeIdentitySurveyLaunchWithDelay,
          {{switches::kChromeIdentitySurveyLaunchWithDelayDuration.name,
            base::NumberToString(kLaunchDelayDuration.InMilliseconds()) +
                "ms"}}}},
        /*disabled_features=*/{});
  }

  static constexpr base::TimeDelta kLaunchDelayDuration =
      base::Milliseconds(5000);

 private:
  base::test::ScopedFeatureList feature_list_;
};

// List of actionable items in the correct order as they appear in the menu. If
// a new button is added to the menu, it should also be added to this list.
// This list is NOT for setting up a click test, and rather for anchoring the
// "Other Profile" item for selection.
constexpr std::array kActionableItems_WithAnotherProfile = {
    ProfileMenuViewBase::ActionableItem::kSigninButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kOtherProfileButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    // The first button is added again to finish the cycle and test that
    // there are no other buttons at the end.
    ProfileMenuViewBase::ActionableItem::kSigninButton};

// Tests that the HaTS service will attempt to launch a survey when users
// switch profile from the profile menu.
IN_PROC_BROWSER_TEST_F(ProfileMenuHatsSurveyTest,
                       SurveyLaunchedOnSwitchingProfile) {
  // Setup a new profile and its mock HatsService.
  Profile* other_profile = CreateAdditionalProfile();
  MockHatsService* other_profile_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          other_profile, base::BindRepeating(&BuildMockHatsService)));
  CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(other_profile, /*from_user_gesture=*/true));

  // The survey should be launched for the other profile after switching.
  EXPECT_CALL(
      *other_profile_hats_service,
      LaunchDelayedSurvey(
          kHatsSurveyTriggerIdentitySwitchProfileFromProfileMenu,
          kLaunchDelayDuration.InMilliseconds(), _,
          UnorderedElementsAre(
              Pair("Channel", _),
              Pair("Chrome Version", version_info::GetVersion().GetString()),
              Pair("Number of Chrome Profiles", "2"),
              Pair("Number of Google Accounts", "0"),
              Pair("Sign-in Status", "Signed Out"))));

  // Open the profile menu and select the other profile.
  SetTargetBrowser(browser());
  OpenProfileMenu();
  ASSERT_TRUE(profile_menu_view());
  static_cast<ProfileMenuView*>(profile_menu_view())
      ->set_skip_window_active_check_for_testing(true);
  for (const auto& item : kActionableItems_WithAnotherProfile) {
    profile_menu_view()->GetFocusManager()->AdvanceFocus(/*reverse=*/false);
    if (item == ProfileMenuViewBase::ActionableItem::kOtherProfileButton) {
      break;
    }
  }
  views::View* focused_item =
      profile_menu_view()->GetFocusManager()->GetFocusedView();
  ASSERT_TRUE(focused_item);
  Click(focused_item);
  base::RunLoop().RunUntilIdle();
}

// Tests that the HaTS service will attempt to launch a survey when users
// dismiss the profile menu without clicking any buttons.
IN_PROC_BROWSER_TEST_F(ProfileMenuHatsSurveyTest,
                       SurveyLaunchedOnProfileMenuDismissed) {
  MockHatsService* hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          GetProfile(), base::BindRepeating(&BuildMockHatsService)));

  EXPECT_CALL(
      *hats_service,
      LaunchDelayedSurvey(
          kHatsSurveyTriggerIdentityProfileMenuDismissed,
          kLaunchDelayDuration.InMilliseconds(), _,
          UnorderedElementsAre(
              Pair("Channel", _),
              Pair("Chrome Version", version_info::GetVersion().GetString()),
              Pair("Number of Chrome Profiles", "1"),
              Pair("Number of Google Accounts", "0"),
              Pair("Sign-in Status", "Signed Out"))));

  // Open the profile menu.
  SetTargetBrowser(browser());
  OpenProfileMenu();
  ASSERT_TRUE(profile_menu_view());
  static_cast<ProfileMenuView*>(profile_menu_view())
      ->set_skip_window_active_check_for_testing(true);

  // Dismiss the profile menu.
  profile_menu_view()->GetWidget()->Close();
  base::RunLoop().RunUntilIdle();
  auto* coordinator = ProfileMenuCoordinator::From(browser());
  EXPECT_FALSE(coordinator->IsShowing());
}

// Tests that when the number of profiles or accounts is larger than 5, the
// data sent to the HaTS service is bucketed to "5+" for privacy.
IN_PROC_BROWSER_TEST_F(ProfileMenuHatsSurveyTest, SurveyProductDataBucketed) {
  // Create 5 extra profiles.
  CreateAdditionalProfile();
  CreateAdditionalProfile();
  CreateAdditionalProfile();
  CreateAdditionalProfile();
  CreateAdditionalProfile();

  // Add 6 accounts to the current profile.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  signin::MakePrimaryAccountAvailable(identity_manager, kTestEmail,
                                      signin::ConsentLevel::kSignin);
  signin::MakeAccountAvailable(identity_manager, "test1@example.com");
  signin::MakeAccountAvailable(identity_manager, "test2@example.com");
  signin::MakeAccountAvailable(identity_manager, "test3@example.com");
  signin::MakeAccountAvailable(identity_manager, "test4@example.com");
  signin::MakeAccountAvailable(identity_manager, "test5@example.com");

  MockHatsService* hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          GetProfile(), base::BindRepeating(&BuildMockHatsService)));

  EXPECT_CALL(
      *hats_service,
      LaunchDelayedSurvey(
          kHatsSurveyTriggerIdentityProfileMenuDismissed,
          kLaunchDelayDuration.InMilliseconds(), _,
          UnorderedElementsAre(
              Pair("Channel", _),
              Pair("Chrome Version", version_info::GetVersion().GetString()),
              Pair("Number of Chrome Profiles", "5+"),
              Pair("Number of Google Accounts", "5+"),
              Pair("Sign-in Status", "Signed In"))));

  // Open the profile menu.
  SetTargetBrowser(browser());
  OpenProfileMenu();
  ASSERT_TRUE(profile_menu_view());
  static_cast<ProfileMenuView*>(profile_menu_view())
      ->set_skip_window_active_check_for_testing(true);

  // Dismiss the profile menu.
  profile_menu_view()->GetWidget()->Close();
  base::RunLoop().RunUntilIdle();
  auto* coordinator = ProfileMenuCoordinator::From(browser());
  EXPECT_FALSE(coordinator->IsShowing());
}

// Tests that the HaTS service will NOT attempt to launch a survey when a user
// clicks an actionable item within the profile menu, causing it to close.
IN_PROC_BROWSER_TEST_F(ProfileMenuHatsSurveyTest,
                       SurveyNotLaunchedOnActionableItemClick) {
  MockHatsService* hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          GetProfile(), base::BindRepeating(&BuildMockHatsService)));

  // Set up another profile.
  Profile* other_profile = CreateAdditionalProfile();
  CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(other_profile, /*from_user_gesture=*/true));

  // Attempt to select every actionable item in the menu.
  for (const auto& selected_item : kActionableItems_WithAnotherProfile) {
    EXPECT_CALL(*hats_service,
                LaunchDelayedSurvey(
                    kHatsSurveyTriggerIdentityProfileMenuDismissed, _, _, _))
        .Times(0);

    SetTargetBrowser(browser());

    // Open the profile menu.
    OpenProfileMenu();
    ASSERT_TRUE(profile_menu_view());
    static_cast<ProfileMenuView*>(profile_menu_view())
        ->set_skip_window_active_check_for_testing(true);
    profile_menu_view()->set_perform_menu_actions_for_testing(false);

    // Click on the selected item.
    for (const auto& item : kActionableItems_WithAnotherProfile) {
      profile_menu_view()->GetFocusManager()->AdvanceFocus(/*reverse=*/false);
      if (item == selected_item) {
        break;
      }
    }
    views::View* focused_item =
        profile_menu_view()->GetFocusManager()->GetFocusedView();
    ASSERT_TRUE(focused_item);
    Click(focused_item);

    // Make sure that the profile menu is closed.
    profile_menu_view()->GetWidget()->Close();
    base::RunLoop().RunUntilIdle();
    auto* coordinator = ProfileMenuCoordinator::From(browser());
    EXPECT_FALSE(coordinator->IsShowing());
  }
}

#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if !BUILDFLAG(IS_CHROMEOS)
class ProfileMenuViewWebAppTest : public ProfileMenuViewTestBase,
                                  public web_app::WebAppBrowserTestBase {
 protected:
  void TearDownOnMainThread() override {
    for (Profile* profile :
         g_browser_process->profile_manager()->GetLoadedProfiles()) {
      web_app::test::UninstallAllWebApps(profile);
    }
    web_app::WebAppBrowserTestBase::TearDownOnMainThread();
  }

  WebAppFrameToolbarTestHelper& toolbar_helper() {
    return web_app_frame_toolbar_helper_;
  }

 private:
  WebAppFrameToolbarTestHelper web_app_frame_toolbar_helper_;
};

IN_PROC_BROWSER_TEST_F(ProfileMenuViewWebAppTest,
                       SelectingOtherProfilePasswordManager) {
  // Create a second profile.
  Profile* second_profile = CreateAdditionalProfile();
  web_app::test::WaitUntilWebAppProviderAndSubsystemsReady(
      web_app::WebAppProvider::GetForTest(second_profile));
  ASSERT_FALSE(ProfileBrowserCollection::GetForProfile(second_profile)
                   ->GetLastActiveBrowser());

  // Install and launch an application for the first profile.
  toolbar_helper().InstallAndLaunchCustomWebApp(
      browser(), CreatePasswordManagerWebAppInfo(),
      GURL(kPasswordManagerPWAUrl));
  SetTargetBrowser(toolbar_helper().app_browser());

  // Open profile menu.
  OpenProfileMenu(toolbar_helper().GetBrowserView()->browser());

  // Select other profile by advancing the focus one step forward
  profile_menu_view()->GetFocusManager()->AdvanceFocus(/*reverse=*/false);
  auto* focused_item = profile_menu_view()->GetFocusManager()->GetFocusedView();
  ASSERT_TRUE(focused_item);

  // Wait for the new app window to be open for the second profile.
  ui_test_utils::AllBrowserTabAddedWaiter waiter;
  Click(focused_item);
  content::WebContents* new_web_contents = waiter.Wait();
  ASSERT_TRUE(new_web_contents);
  BrowserWindowInterface* new_browser =
      ProfileBrowserCollection::GetForProfile(second_profile)
          ->GetLastActiveBrowser();
  ASSERT_TRUE(new_browser);
  EXPECT_TRUE(new_browser->GetType() == BrowserWindowInterface::TYPE_APP);
  EXPECT_EQ(new_browser->GetTabStripModel()->GetActiveWebContents(),
            new_web_contents);
  EXPECT_EQ(new_web_contents->GetVisibleURL(), GURL(kPasswordManagerPWAUrl));
}

IN_PROC_BROWSER_TEST_F(ProfileMenuViewWebAppTest,
                       CannotShowProfileMenuWithoutVisibleAvatarButton) {
  toolbar_helper().InstallAndLaunchWebApp(profile(), GURL("https://test.org"));
  auto* coordinator =
      ProfileMenuCoordinator::From(toolbar_helper().app_browser());
  ASSERT_TRUE(coordinator);
  // Views `RunWhenVisible()` and `BatchUploadServiceTestHelper` both invoke
  // their callbacks synchronously.
  coordinator->Show(/*is_source_accelerator=*/false,
                    /*from_avatar_promo=*/false);
  EXPECT_FALSE(coordinator->IsShowing());

  toolbar_helper().GetBrowserView()->ShowAvatarBubbleFromAvatarButton(
      /*is_source_accelerator=*/false);
  EXPECT_FALSE(coordinator->IsShowing());

  // Positive control: the same synchronous `Show()` call opens the menu in the
  // regular browser window, so the negative checks above are not vacuous.
  auto* browser_coordinator = ProfileMenuCoordinator::From(browser());
  ASSERT_TRUE(browser_coordinator);
  browser_coordinator->Show(/*is_source_accelerator=*/false,
                            /*from_avatar_promo=*/false);
  EXPECT_TRUE(browser_coordinator->IsShowing());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(ProfileMenuViewWebAppTest, SelectingOtherProfile) {
  // Add additional profiles.
  Profile* profile1 = profile();
  Profile* profile2 = CreateAdditionalProfile();
  Profile* profile3 = CreateAdditionalProfile();

  // Install an application in first and third profiles, launching only in the
  // first profile.
  webapps::AppId app_id = toolbar_helper().InstallAndLaunchWebApp(
      profile1, GURL("https://test.org"));
  EXPECT_EQ(app_id,
            toolbar_helper().InstallWebApp(profile3, GURL("https://test.org")));
  SetTargetBrowser(toolbar_helper().app_browser());
  EXPECT_FALSE(ProfileBrowserCollection::GetForProfile(profile3)
                   ->GetLastActiveBrowser());

  // Open profile menu in first profile.
  OpenProfileMenu(toolbar_helper().GetBrowserView()->browser());

  // Select third profile by advancing the focus one step forward.
  profile_menu_view()->GetFocusManager()->AdvanceFocus(/*reverse=*/false);
  auto* focused_item = profile_menu_view()->GetFocusManager()->GetFocusedView();
  ASSERT_TRUE(focused_item);

  // Wait for the new app window to be open for the third profile.
  ui_test_utils::AllBrowserTabAddedWaiter waiter;
  Click(focused_item);
  content::WebContents* new_web_contents = waiter.Wait();
  ASSERT_TRUE(new_web_contents);
  EXPECT_FALSE(ProfileBrowserCollection::GetForProfile(profile2)
                   ->GetLastActiveBrowser());
  BrowserWindowInterface* new_browser =
      ProfileBrowserCollection::GetForProfile(profile3)->GetLastActiveBrowser();
  ASSERT_TRUE(new_browser);
  EXPECT_TRUE(new_browser->GetType() == BrowserWindowInterface::TYPE_APP);
  EXPECT_EQ(new_browser->GetTabStripModel()->GetActiveWebContents(),
            new_web_contents);
  EXPECT_EQ(new_web_contents->GetVisibleURL(), GURL("https://test.org"));
}

IN_PROC_BROWSER_TEST_F(ProfileMenuViewWebAppTest, ProfileMenuVisibility) {
  // Add an additional profile.
  Profile* profile1 = profile();
  Profile* profile2 = CreateAdditionalProfile();

  // Install and launch an application in first profile.
  webapps::AppId app_id = toolbar_helper().InstallAndLaunchWebApp(
      profile1, GURL("https://test.org"));

  // Verify that avatar button is not visible.
  AvatarToolbarButtonTestAccessor avatar_accessor1(
      toolbar_helper().GetBrowserView()->browser());
  ASSERT_TRUE(avatar_accessor1.GetEnabled());
  EXPECT_FALSE(avatar_accessor1.GetVisible());

  // Now install and launch application in second profile.
  EXPECT_EQ(app_id, toolbar_helper().InstallAndLaunchWebApp(
                        profile2, GURL("https://test.org")));

  // Avatar button should be visible in both profiles.
  EXPECT_TRUE(avatar_accessor1.GetVisible());
  AvatarToolbarButtonTestAccessor avatar_accessor2(
      toolbar_helper().GetBrowserView()->browser());
  ASSERT_TRUE(avatar_accessor1.GetEnabled());
  EXPECT_TRUE(avatar_accessor1.GetVisible());
}
#endif  // BUILDFLAG(IS_MAC)

class ProfileMenuSigninAccessPointTest : public SigninBrowserTestBase {
 public:
  // SigninBrowserTestBase:
  void SetUpOnMainThread() override {
    SigninBrowserTestBase::SetUpOnMainThread();
    // Add a signed in account.
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(browser()->GetProfile());
    account_info_ = identity_test_env()
                        ->MakeAccountAvailable(
                            kTestEmail, {.primary_account_consent_level =
                                             signin::ConsentLevel::kSignin,
                                         .set_cookie = true})
                        .GetCoreAccountInfo();
    ASSERT_TRUE(
        identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
    ASSERT_EQ(identity_manager->GetAccountsWithRefreshTokens().size(), 1u);
  }

 protected:
  ProfileMenuSigninAccessPointTest()
      : delegate_auto_reset_(signin_ui_util::SetSigninUiDelegateForTesting(
            &mock_signin_ui_delegate_)) {}

  void OpenProfileMenuFromCoordinator(bool from_avatar_promo = false) {
    ASSERT_NO_FATAL_FAILURE(
        ShowAndWaitForProfileMenu(browser(), from_avatar_promo));
  }

  void ClickSyncButton() {
    auto* coordinator = ProfileMenuCoordinator::From(browser());
    ASSERT_TRUE(coordinator);
    ProfileMenuViewBase* profile_menu_view =
        coordinator->GetProfileMenuViewBaseForTesting();
    ASSERT_TRUE(profile_menu_view);
    profile_menu_view->GetFocusManager()->ClearFocus();
    profile_menu_view->GetFocusManager()->AdvanceFocus(/*reverse=*/false);
    views::View* focused_view =
        profile_menu_view->GetFocusManager()->GetFocusedView();
    ASSERT_TRUE(focused_view);
    Click(focused_view);
  }

  CoreAccountInfo account_info_;

  StrictMock<MockSigninUiDelegate> mock_signin_ui_delegate_;

 private:
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_auto_reset_;
};

IN_PROC_BROWSER_TEST_F(ProfileMenuSigninAccessPointTest,
                       DefaultSigninAccessPoint) {
  base::HistogramTester histogram_tester;
  const signin_metrics::AccessPoint default_access_point =
      signin_metrics::AccessPoint::kProfileMenuPrimaryButton;
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenuFromCoordinator());
  // `Signin.SignIn.Offered` should NOT be recorded if the sign-in is not
  // directly offered from the profile menu.
  histogram_tester.ExpectUniqueSample("Signin.SignIn.Offered",
                                      default_access_point,
                                      /*expected_bucket_count=*/0);
  histogram_tester.ExpectTotalCount("Signin.SyncOptIn.Offered",
                                    /*expected_count=*/0);
  histogram_tester.ExpectUniqueSample("Signin.HistorySyncOptIn.Offered",
                                      default_access_point,
                                      /*expected_bucket_count=*/1);

  EXPECT_CALL(
      mock_signin_ui_delegate_,
      ShowHistorySyncOptinUI(browser()->GetProfile(), account_info_.account_id,
                             default_access_point));
  ASSERT_NO_FATAL_FAILURE(ClickSyncButton());
  histogram_tester.ExpectUniqueSample(
      "Profile.Menu.ClickedActionableItem",
      ProfileMenuViewBase::ActionableItem::kHistorySyncButton,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ProfileMenuSigninAccessPointTest,
                       SigninAccessPointFromAvatarPromo) {
  base::HistogramTester histogram_tester;
  const signin_metrics::AccessPoint history_sync_avatar_promo_access_point =
      signin::kHistoryOptinAvatarPromoAccessPoint;
  ASSERT_NO_FATAL_FAILURE(
      OpenProfileMenuFromCoordinator(/*from_avatar_promo=*/true));
  // `Signin.SignIn.Offered` should NOT be recorded if the sign-in is not
  // directly offered from the profile menu.
  histogram_tester.ExpectUniqueSample("Signin.SignIn.Offered",
                                      history_sync_avatar_promo_access_point,
                                      /*expected_bucket_count=*/0);

  histogram_tester.ExpectTotalCount("Signin.SyncOptIn.Offered",
                                    /*expected_count=*/0);
  histogram_tester.ExpectUniqueSample("Signin.HistorySyncOptIn.Offered",
                                      history_sync_avatar_promo_access_point,
                                      /*expected_bucket_count=*/1);
  EXPECT_CALL(
      mock_signin_ui_delegate_,
      ShowHistorySyncOptinUI(browser()->GetProfile(), account_info_.account_id,
                             history_sync_avatar_promo_access_point));
  ASSERT_NO_FATAL_FAILURE(ClickSyncButton());
  histogram_tester.ExpectUniqueSample(
      "Profile.Menu.ClickedActionableItem",
      ProfileMenuViewBase::ActionableItem::kHistorySyncButton,
      /*expected_bucket_count=*/1);
}

class ProfileMenuViewTriggerTimeBrowserTest : public InProcessBrowserTest,
                                              public ProfileMenuViewTestBase {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    SetTargetBrowser(browser());
  }

 protected:
  BrowserWindowInterface* ClickButtonAndWaitForBrowser(
      views::Button* button,
      base::TimeTicks trigger_time) {
    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    button->OnMousePressed(
        ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                       trigger_time, ui::EF_LEFT_MOUSE_BUTTON, 0));
    button->OnMouseReleased(ui::MouseEvent(
        ui::EventType::kMouseReleased, gfx::Point(), gfx::Point(), trigger_time,
        ui::EF_LEFT_MOUSE_BUTTON, 0));
    return browser_created_observer.Wait();
  }

  void ExpectLaunchTriggerTime(BrowserWindowInterface* new_browser,
                               base::TimeTicks expected_time) {
    auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
    ASSERT_TRUE(manager);
    EXPECT_EQ(initial_webui::NewWindowCreationSource::kLaunch,
              manager->GetCreationSourceForTesting());
    EXPECT_EQ(expected_time, manager->GetTriggerTimeForTesting());
  }
};

IN_PROC_BROWSER_TEST_F(ProfileMenuViewTriggerTimeBrowserTest,
                       OtherProfileClickRecordsFromTriggerMetric) {
  Profile* other_profile = CreateAdditionalProfile();
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());

  views::View* container =
      profile_menu_view()->selectable_profiles_container_for_testing();
  ASSERT_TRUE(container);
  ASSERT_FALSE(container->children().empty());
  views::Button* profile_button =
      views::AsViewClass<views::Button>(container->children().front());
  ASSERT_TRUE(profile_button);

  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  BrowserWindowInterface* new_browser =
      ClickButtonAndWaitForBrowser(profile_button, trigger_time);
  ASSERT_TRUE(new_browser);
  EXPECT_EQ(other_profile, new_browser->GetProfile());
  ExpectLaunchTriggerTime(new_browser, trigger_time);
}

IN_PROC_BROWSER_TEST_F(ProfileMenuViewTriggerTimeBrowserTest,
                       GuestProfileClickRecordsFromTriggerMetric) {
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());

  views::View* container =
      profile_menu_view()->profile_mgmt_features_container_for_testing();
  ASSERT_TRUE(container);
  const std::u16string guest_label =
      l10n_util::GetStringUTF16(IDS_PROFILE_MENU_OPEN_GUEST_PROFILE);
  views::Button* guest_button = nullptr;
  for (views::View* child : container->children()) {
    if (child->GetViewAccessibility().GetCachedName().find(guest_label) !=
        std::u16string::npos) {
      guest_button = views::AsViewClass<views::Button>(child);
      break;
    }
  }
  ASSERT_TRUE(guest_button);

  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  BrowserWindowInterface* guest_browser =
      ClickButtonAndWaitForBrowser(guest_button, trigger_time);
  ASSERT_TRUE(guest_browser);
  EXPECT_TRUE(guest_browser->GetProfile()->IsGuestSession());
  ExpectLaunchTriggerTime(guest_browser, trigger_time);
}

IN_PROC_BROWSER_TEST_F(ProfileMenuViewTriggerTimeBrowserTest,
                       DummyEventDoesNotRecordTriggerTime) {
  class DummyEvent final : public ui::Event {
   public:
    DummyEvent()
        : ui::Event(ui::EventType::kUnknown, base::TimeTicks::Now(), 0) {}
    std::unique_ptr<ui::Event> Clone() const override {
      return std::make_unique<DummyEvent>(*this);
    }
  };

  CreateAdditionalProfile();
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());

  views::View* container =
      profile_menu_view()->selectable_profiles_container_for_testing();
  ASSERT_TRUE(container);
  ASSERT_FALSE(container->children().empty());
  views::Button* profile_button =
      views::AsViewClass<views::Button>(container->children().front());
  ASSERT_TRUE(profile_button);

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  views::test::ButtonTestApi(profile_button).NotifyClick(DummyEvent());

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  ExpectLaunchTriggerTime(new_browser, base::TimeTicks());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
namespace {

constexpr char kSwitchBackConfirmationDialogWidgetName[] =
    "AccountSwitchingSwitchBackConfirmationDialogViews";

HoverButton* FindHoverButtonWithTitle(views::View* root,
                                      const std::u16string& title) {
  if (auto* hover_button = views::AsViewClass<HoverButton>(root)) {
    if (hover_button->title() && hover_button->title()->GetText() == title) {
      return hover_button;
    }
  }
  for (views::View* child : root->children()) {
    if (HoverButton* found = FindHoverButtonWithTitle(child, title)) {
      return found;
    }
  }
  return nullptr;
}

void ClickSwitchBackDialogButtonAndWait(views::Widget* dialog_widget,
                                        ui::ElementIdentifier button_id) {
  ASSERT_NE(dialog_widget, nullptr);
  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(dialog_widget);
  auto* button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(button_id,
                                                               context));
  ASSERT_NE(button, nullptr);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
  views::test::ButtonTestApi(button).NotifyClick(ui::test::TestEvent());
  destroyed_waiter.Wait();
}

}  // namespace

constexpr std::array kActionableItems_SingleProfileWithSwitchAccountRow = {
    ProfileMenuViewBase::ActionableItem::kHistorySyncButton,
    ProfileMenuViewBase::ActionableItem::kAutofillSettingsButton,
    ProfileMenuViewBase::ActionableItem::kManageGoogleAccountButton,
    ProfileMenuViewBase::ActionableItem::kEditProfileButton,
    ProfileMenuViewBase::ActionableItem::kAccountSettingsButton,
    ProfileMenuViewBase::ActionableItem::kSignoutButton,
    ProfileMenuViewBase::ActionableItem::kAddNewProfileButton,
    ProfileMenuViewBase::ActionableItem::kGuestProfileButton,
    ProfileMenuViewBase::ActionableItem::kManageProfilesButton,
    ProfileMenuViewBase::ActionableItem::kSwitchAccountButton,
    ProfileMenuViewBase::ActionableItem::kHistorySyncButton};

class ProfileMenuClickTestWithAccountSwitching : public ProfileMenuClickTest {
 public:
  ProfileMenuClickTestWithAccountSwitching() {
    feature_list_.InitWithFeatures(
        {switches::kEnableAccountPreviewData,
         switches::kEnableAccountPreviewSwitchingAccount},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

PROFILE_MENU_CLICK_TEST_F(
    ProfileMenuClickTestWithAccountSwitching,
    kActionableItems_SingleProfileWithSwitchAccountRow,
    ProfileMenuClickTest_SingleProfileWithSwitchAccountRow) {
  profiles::UpdateProfileName(browser()->GetProfile(), u"Custom name");
  Signin();
  AccountInfo primary_account =
      identity_manager()->FindExtendedAccountInfoByAccountId(
          identity_manager()->GetPrimaryAccountId(
              signin::ConsentLevel::kSignin));
  AccountInfo secondary_account = signin::MakeAccountAvailable(
      identity_manager(),
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .Build("secondary@gmail.com"));

  SigninPrefs(*browser()->GetProfile()->GetPrefs())
      .SetAccountSwitchingSwitchBackWindowStartTime(
          secondary_account.GetGaiaId(), primary_account.GetGaiaId(),
          base::Time::Now());
  RunTest();
}

class ProfileMenuViewSwitchAccountBrowserTest : public ProfileMenuViewTestBase,
                                                public SigninBrowserTestBase {
 public:
  ProfileMenuViewSwitchAccountBrowserTest()
      : ProfileMenuViewSwitchAccountBrowserTest(std::nullopt) {}

  explicit ProfileMenuViewSwitchAccountBrowserTest(
      std::optional<int> max_switch_back_count)
      : ProfileMenuViewTestBase(/*override_testing_factories=*/false) {
    base::FieldTrialParams params;
    if (max_switch_back_count.has_value()) {
      params[switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.name] =
          base::NumberToString(*max_switch_back_count);
    }
    feature_list_.InitWithFeaturesAndParameters(
        {{switches::kEnableAccountPreviewData, {}},
         {switches::kEnableAccountPreviewSwitchingAccount, std::move(params)}},
        {});
  }

  void SetUpOnMainThread() override {
    SigninBrowserTestBase::SetUpOnMainThread();
    SetTargetBrowser(browser());
  }

  void SetSwitchBackWindow(const AccountInfo& account_a,
                           const AccountInfo& account_b,
                           base::Time start_time = base::Time::Now()) {
    SigninPrefs(*browser()->GetProfile()->GetPrefs())
        .SetAccountSwitchingSwitchBackWindowStartTime(
            account_a.GetGaiaId(), account_b.GetGaiaId(), start_time);
  }

  void CloseProfileMenu() {
    if (!profile_menu_view()) {
      return;
    }
    views::test::WidgetDestroyedWaiter waiter(profile_menu_view()->GetWidget());
    profile_menu_view()->GetWidget()->CloseWithReason(
        views::Widget::ClosedReason::kUnspecified);
    waiter.Wait();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ProfileMenuViewSwitchAccountBrowserTest,
                       TogglesBetweenAccountsFromProfileMenu) {
  AccountInfo account_a =
      identity_test_env()->MakeAccountAvailable("account.a@gmail.com");
  AccountInfo account_b = identity_test_env()->MakePrimaryAccountAvailable(
      "account.b@gmail.com", signin::ConsentLevel::kSignin);
  SetSwitchBackWindow(account_a, account_b);

  const std::u16string label_a =
      signin::GetAccountSwitchingProfileMenuButtonLabel("account.a@gmail.com");
  const std::u16string label_b =
      signin::GetAccountSwitchingProfileMenuButtonLabel("account.b@gmail.com");

  base::HistogramTester histogram_tester;

  // Clicking the row closes the menu and shows the confirmation dialog without
  // switching immediately; confirming switches B -> A.
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  HoverButton* switch_button =
      FindHoverButtonWithTitle(profile_menu_view(), label_a);
  ASSERT_NE(switch_button, nullptr);
  views::Widget* confirmation_dialog = nullptr;
  {
    views::test::WidgetDestroyedWaiter menu_waiter(
        profile_menu_view()->GetWidget());
    views::NamedWidgetShownWaiter dialog_waiter(
        views::test::AnyWidgetTestPasskey{},
        kSwitchBackConfirmationDialogWidgetName);
    Click(switch_button);
    menu_waiter.Wait();
    confirmation_dialog = dialog_waiter.WaitIfNeededAndGet();
  }
  ASSERT_NE(confirmation_dialog, nullptr);
  EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin),
            account_b.GetAccountId());
  ClickSwitchBackDialogButtonAndWait(
      confirmation_dialog,
      kAccountSwitchingSwitchBackConfirmationDialogConfirmButtonElementId);
  EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin),
            account_a.GetAccountId());
  histogram_tester.ExpectUniqueSample(
      "Profile.Menu.ClickedActionableItem",
      ProfileMenuViewBase::ActionableItem::kSwitchAccountButton, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Completed",
      signin_metrics::AccessPoint::kProfileMenuSwitchAccount, 1);

  // Reopening shows the flipped row for B; confirming the dialog toggles
  // A -> B.
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  EXPECT_EQ(FindHoverButtonWithTitle(profile_menu_view(), label_a), nullptr);
  switch_button = FindHoverButtonWithTitle(profile_menu_view(), label_b);
  ASSERT_NE(switch_button, nullptr);
  confirmation_dialog = nullptr;
  {
    views::test::WidgetDestroyedWaiter menu_waiter(
        profile_menu_view()->GetWidget());
    views::NamedWidgetShownWaiter dialog_waiter(
        views::test::AnyWidgetTestPasskey{},
        kSwitchBackConfirmationDialogWidgetName);
    Click(switch_button);
    menu_waiter.Wait();
    confirmation_dialog = dialog_waiter.WaitIfNeededAndGet();
  }
  ASSERT_NE(confirmation_dialog, nullptr);
  EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin),
            account_a.GetAccountId());
  ClickSwitchBackDialogButtonAndWait(
      confirmation_dialog,
      kAccountSwitchingSwitchBackConfirmationDialogConfirmButtonElementId);
  EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin),
            account_b.GetAccountId());
  histogram_tester.ExpectUniqueSample(
      "Profile.Menu.ClickedActionableItem",
      ProfileMenuViewBase::ActionableItem::kSwitchAccountButton, 2);
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Completed",
      signin_metrics::AccessPoint::kProfileMenuSwitchAccount, 2);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountSwitching.SwitchBack.Event",
      signin::AccountSwitchingSwitchBackEvent::kRowShown, 2);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountSwitching.SwitchBack.Event",
      signin::AccountSwitchingSwitchBackEvent::kSwitchSucceeded, 2);
  histogram_tester.ExpectTotalCount("Signin.AccountSwitching.SwitchBack.Event",
                                    4);
  EXPECT_EQ(SigninPrefs(*browser()->GetProfile()->GetPrefs())
                .GetAccountSwitchingSwitchBackCount(account_a.GetGaiaId(),
                                                    account_b.GetGaiaId()),
            2);
}

IN_PROC_BROWSER_TEST_F(ProfileMenuViewSwitchAccountBrowserTest,
                       CancelSwitchBackConfirmationDialogKeepsPrimaryAccount) {
  AccountInfo account_a =
      identity_test_env()->MakeAccountAvailable("account.a@gmail.com");
  AccountInfo account_b = identity_test_env()->MakePrimaryAccountAvailable(
      "account.b@gmail.com", signin::ConsentLevel::kSignin);
  SetSwitchBackWindow(account_a, account_b);

  const std::u16string label_a =
      signin::GetAccountSwitchingProfileMenuButtonLabel("account.a@gmail.com");

  base::HistogramTester histogram_tester;

  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  HoverButton* switch_button =
      FindHoverButtonWithTitle(profile_menu_view(), label_a);
  ASSERT_NE(switch_button, nullptr);
  views::Widget* confirmation_dialog = nullptr;
  {
    views::test::WidgetDestroyedWaiter menu_waiter(
        profile_menu_view()->GetWidget());
    views::NamedWidgetShownWaiter dialog_waiter(
        views::test::AnyWidgetTestPasskey{},
        kSwitchBackConfirmationDialogWidgetName);
    Click(switch_button);
    menu_waiter.Wait();
    confirmation_dialog = dialog_waiter.WaitIfNeededAndGet();
  }
  ASSERT_NE(confirmation_dialog, nullptr);
  ClickSwitchBackDialogButtonAndWait(
      confirmation_dialog,
      kAccountSwitchingSwitchBackConfirmationDialogCancelButtonElementId);

  EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin),
            account_b.GetAccountId());
  histogram_tester.ExpectUniqueSample(
      "Profile.Menu.ClickedActionableItem",
      ProfileMenuViewBase::ActionableItem::kSwitchAccountButton, 1);
  histogram_tester.ExpectTotalCount("Signin.SignIn.Completed", 0);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitching.SwitchBack.Event",
      signin::AccountSwitchingSwitchBackEvent::kRowShown, 1);
  EXPECT_EQ(SigninPrefs(*browser()->GetProfile()->GetPrefs())
                .GetAccountSwitchingSwitchBackCount(account_a.GetGaiaId(),
                                                    account_b.GetGaiaId()),
            0);

  // Switch-back row remains available after canceling.
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  EXPECT_NE(FindHoverButtonWithTitle(profile_menu_view(), label_a), nullptr);
  CloseProfileMenu();
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitching.SwitchBack.Event",
      signin::AccountSwitchingSwitchBackEvent::kRowShown, 2);
}

IN_PROC_BROWSER_TEST_F(ProfileMenuViewSwitchAccountBrowserTest,
                       LongEmailElidesWithinMenuWidth) {
  constexpr char kLongEmail[] =
      "very.long.account.switching.user.name.for.elision@gmail.com";
  AccountInfo account_a = identity_test_env()->MakeAccountAvailable(kLongEmail);
  AccountInfo account_b = identity_test_env()->MakePrimaryAccountAvailable(
      "account.b@gmail.com", signin::ConsentLevel::kSignin);
  SetSwitchBackWindow(account_a, account_b);

  const std::u16string expected_label =
      signin::GetAccountSwitchingProfileMenuButtonLabel(kLongEmail);
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  HoverButton* switch_button =
      FindHoverButtonWithTitle(profile_menu_view(), expected_label);
  ASSERT_NE(switch_button, nullptr);
  EXPECT_EQ(switch_button->title()->GetElideBehavior(), gfx::ELIDE_TAIL);
  EXPECT_LE(switch_button->width(), profile_menu_view()->width());
  CloseProfileMenu();
}

IN_PROC_BROWSER_TEST_F(
    ProfileMenuViewSwitchAccountBrowserTest,
    HiddenWhenExpiredOrAccountRemovedOrOtherProfileSignedIn) {
  AccountInfo account_a =
      identity_test_env()->MakeAccountAvailable("account.a@gmail.com");
  AccountInfo account_b = identity_test_env()->MakePrimaryAccountAvailable(
      "account.b@gmail.com", signin::ConsentLevel::kSignin);
  const std::u16string label_a =
      signin::GetAccountSwitchingProfileMenuButtonLabel("account.a@gmail.com");
  base::HistogramTester histogram_tester;

  // 1. Expired timestamp hides the row and clears the pref.
  SetSwitchBackWindow(
      account_a, account_b,
      base::Time::Now() -
          signin::AccountSwitchingManager::kSwitchBackWindowDuration -
          base::Seconds(1));
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  EXPECT_EQ(FindHoverButtonWithTitle(profile_menu_view(), label_a), nullptr);
  EXPECT_EQ(SigninPrefs(*browser()->GetProfile()->GetPrefs())
                .GetAccountSwitchingSwitchBackWindowStartTime(
                    account_a.GetGaiaId(), account_b.GetGaiaId()),
            std::nullopt);
  CloseProfileMenu();

  // 2. Signing another profile into account A removes the row permanently.
  SetSwitchBackWindow(account_a, account_b);
  Profile* other_profile = CreateAdditionalProfile();
  ProfileAttributesEntry* other_entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(other_profile->GetPath());
  ASSERT_NE(other_entry, nullptr);
  other_entry->SetAuthInfo(account_a.GetGaiaId(), u"account.a@gmail.com",
                           /*is_consented_primary_account=*/false);
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  EXPECT_EQ(FindHoverButtonWithTitle(profile_menu_view(), label_a), nullptr);
  EXPECT_EQ(SigninPrefs(*browser()->GetProfile()->GetPrefs())
                .GetAccountSwitchingSwitchBackWindowStartTime(
                    account_a.GetGaiaId(), account_b.GetGaiaId()),
            std::nullopt);
  CloseProfileMenu();
  other_entry->SetAuthInfo(GaiaId(), u"",
                           /*is_consented_primary_account=*/false);

  // 3. Removing account A from the profile removes the row permanently.
  SetSwitchBackWindow(account_a, account_b);
  identity_test_env()->RemoveRefreshTokenForAccount(account_a.GetAccountId());
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  EXPECT_EQ(FindHoverButtonWithTitle(profile_menu_view(), label_a), nullptr);
  EXPECT_EQ(SigninPrefs(*browser()->GetProfile()->GetPrefs())
                .GetAccountSwitchingSwitchBackWindowStartTime(
                    account_a.GetGaiaId(), account_b.GetGaiaId()),
            std::nullopt);
  CloseProfileMenu();
  histogram_tester.ExpectTotalCount("Signin.AccountSwitching.SwitchBack.Event",
                                    0);
}

class ProfileMenuViewSwitchAccountMaxCountOneBrowserTest
    : public ProfileMenuViewSwitchAccountBrowserTest {
 public:
  ProfileMenuViewSwitchAccountMaxCountOneBrowserTest()
      : ProfileMenuViewSwitchAccountBrowserTest(/*max_switch_back_count=*/1) {}
};

IN_PROC_BROWSER_TEST_F(ProfileMenuViewSwitchAccountMaxCountOneBrowserTest,
                       HidesRowAfterSingleSwitchBack) {
  AccountInfo account_a =
      identity_test_env()->MakeAccountAvailable("account.a@gmail.com");
  AccountInfo account_b = identity_test_env()->MakePrimaryAccountAvailable(
      "account.b@gmail.com", signin::ConsentLevel::kSignin);
  SetSwitchBackWindow(account_a, account_b);

  const std::u16string label_a =
      signin::GetAccountSwitchingProfileMenuButtonLabel("account.a@gmail.com");
  const std::u16string label_b =
      signin::GetAccountSwitchingProfileMenuButtonLabel("account.b@gmail.com");

  // First click opens the confirmation dialog; confirming switches B -> A and
  // exhausts the single allowed switch-back.
  base::HistogramTester histogram_tester;
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  HoverButton* switch_button =
      FindHoverButtonWithTitle(profile_menu_view(), label_a);
  ASSERT_NE(switch_button, nullptr);
  views::Widget* confirmation_dialog = nullptr;
  {
    views::test::WidgetDestroyedWaiter menu_waiter(
        profile_menu_view()->GetWidget());
    views::NamedWidgetShownWaiter dialog_waiter(
        views::test::AnyWidgetTestPasskey{},
        kSwitchBackConfirmationDialogWidgetName);
    Click(switch_button);
    menu_waiter.Wait();
    confirmation_dialog = dialog_waiter.WaitIfNeededAndGet();
  }
  ASSERT_NE(confirmation_dialog, nullptr);
  ClickSwitchBackDialogButtonAndWait(
      confirmation_dialog,
      kAccountSwitchingSwitchBackConfirmationDialogConfirmButtonElementId);
  EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin),
            account_a.GetAccountId());

  // Reopening the Profile Menu no longer shows a switch-back row.
  ASSERT_NO_FATAL_FAILURE(OpenProfileMenu());
  EXPECT_EQ(FindHoverButtonWithTitle(profile_menu_view(), label_a), nullptr);
  EXPECT_EQ(FindHoverButtonWithTitle(profile_menu_view(), label_b), nullptr);
  EXPECT_EQ(SigninPrefs(*browser()->GetProfile()->GetPrefs())
                .GetAccountSwitchingSwitchBackWindowStartTime(
                    account_a.GetGaiaId(), account_b.GetGaiaId()),
            std::nullopt);
  EXPECT_EQ(SigninPrefs(*browser()->GetProfile()->GetPrefs())
                .GetAccountSwitchingSwitchBackCount(account_a.GetGaiaId(),
                                                    account_b.GetGaiaId()),
            0);
  CloseProfileMenu();
  histogram_tester.ExpectBucketCount(
      "Signin.AccountSwitching.SwitchBack.Event",
      signin::AccountSwitchingSwitchBackEvent::kRowShown, 1);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
