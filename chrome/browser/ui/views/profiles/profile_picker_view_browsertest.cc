// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/profiles/profile_picker_view.h"

#include <array>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/barrier_closure.h"
#include "base/cfi_buildflags.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/values_util.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/current_thread.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version_info/version_info.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/chrome_browser_main.h"
#include "chrome/browser/chrome_browser_main_extra_parts.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/enterprise/signin/profile_management_disclaimer_service.h"
#include "chrome/browser/enterprise/signin/profile_management_disclaimer_service_factory.h"
#include "chrome/browser/enterprise/signin/signals_disclaimer_metrics.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/interstitials/chrome_settings_page_helper.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/metrics/first_web_contents_profiler_base.h"
#include "chrome/browser/policy/cloud/user_policy_signin_service.h"
#include "chrome/browser/policy/cloud/user_policy_signin_service_factory.h"
#include "chrome/browser/policy/cloud/user_policy_signin_service_test_util.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/policy/profile_policy_connector_builder.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/delete_profile_helper.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/dice_tab_helper.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/process_dice_header_delegate_impl.h"
#include "chrome/browser/signin/signin_promo.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/sync/sync_startup_tracker.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/themes/theme_syncable_service.h"
#include "chrome/browser/trusted_vault/trusted_vault_encryption_keys_tab_helper.h"
#include "chrome/browser/ui/browser_active_state_manager/browser_active_state_manager.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/profiles/profile_customization_util.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/browser/ui/profiles/profile_picker_flow_delegate.h"
#include "chrome/browser/ui/profiles/profile_ui_test_utils.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/startup/first_run_service.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/avatar_toolbar_iph_controller.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button.h"
#include "chrome/browser/ui/views/profiles/managed_user_profile_notice_test_utils.h"
#include "chrome/browser/ui/views/profiles/profile_picker_reauth_provider.h"
#include "chrome/browser/ui/views/profiles/profile_picker_test_base.h"
#include "chrome/browser/ui/views/profiles/profile_picker_view_test_utils.h"
#include "chrome/browser/ui/webui/profile_helper.h"
#include "chrome/browser/ui/webui/signin/managed_user_profile_notice_handler.h"
#include "chrome/browser/ui/webui/signin/managed_user_profile_notice_ui.h"
#include "chrome/browser/ui/webui/signin/profile_customization_handler.h"
#include "chrome/browser/ui/webui/signin/profile_customization_ui.h"
#include "chrome/browser/ui/webui/signin/profile_picker_handler.h"
#include "chrome/browser/ui/webui/signin/profile_picker_ui.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "chrome/browser/ui/webui/signin/signin_utils.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/profile_deletion_observer.h"
#include "chrome/test/base/profile_destruction_waiter.h"
#include "chrome/test/base/profile_waiter.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/browser_sync/browser_sync_switches.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/device_signals/core/browser/pref_names.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/feature_engagement/public/tracker.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_capabilities.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "components/supervised_user/core/browser/supervised_user_preferences.h"
#include "components/supervised_user/core/common/pref_names.h"
#include "components/supervised_user/core/common/supervised_user_constants.h"
#include "components/sync/base/command_line_switches.h"
#include "components/sync/base/features.h"
#include "components/sync/base/pref_names.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/test_sync_service.h"
#include "components/web_modal/modal_dialog_host.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "components/web_modal/web_contents_modal_dialog_manager_delegate.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/page_type.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/network_connection_change_simulator.h"
#include "content/public/test/test_launcher.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/common/extension_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/network_change_notifier.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/border.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if BUILDFLAG(IS_WIN)
// This is needed to resolve a conflict with a Windows specific macro for
// `GetUserName`.
#include "base/win/winbase_shim.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#endif  // BUILDFLAG(IS_MAC)

namespace {

using ::managed_user_profile_notice_test::GetSelectors;
using ::managed_user_profile_notice_test::ManagedUserProfileNoticeSelectors;
using ::managed_user_profile_notice_test::WaitForAndClickCancelButton;
using ::managed_user_profile_notice_test::WaitForAndClickLearnMoreLink;
using ::managed_user_profile_notice_test::WaitForAndClickProceedButton;
using signin::constants::kNoHostedDomainFound;
using testing::_;
using testing::Eq;
using testing::Pair;
using testing::UnorderedElementsAre;

// Sets up account capabilities so that the History Sync Opt-in is shown without
// any pending UI updates.
void MakeHistorySyncOptinUiAvailable(signin::IdentityManager& identity_manager,
                                     AccountInfo& account_info,
                                     bool eligible = true) {
  AccountCapabilitiesTestMutator(&account_info)
      .set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(
          eligible);
  signin::UpdateAccountInfoForAccount(&identity_manager, account_info);
}

const SkColor kProfileColor = SK_ColorRED;

// State of the the ForceEphemeralProfiles policy.
enum class ForceEphemeralProfilesPolicy { kUnset, kEnabled, kDisabled };

const char16_t kOriginalProfileName[] = u"OriginalProfile";
const char16_t kWork[] = u"Work";

#if !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_CHROMEOS)
const char kReauthResultHistogramName[] = "ProfilePicker.ReauthResult";
#endif  // !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_CHROMEOS)

// 'signinErrorDialog' custom element node.
static constexpr char kSigninErrorDialogPath[] =
    "document.body.getElementsByTagName('profile-picker-app')[0]."
    "shadowRoot.getElementById('mainView').shadowRoot."
    "getElementById('signinErrorDialog').shadowRoot."
    "getElementById('dialog')";

bool IsSigninErrorDialogShown(content::WebContents* web_contents) {
  return content::EvalJs(web_contents,
                         // Check the `open` field
                         base::StrCat({kSigninErrorDialogPath, ".open"}))
      .ExtractBool();
}

std::u16string GetSigninErrorDialogTitleText(
    content::WebContents* web_contents) {
  return std::u16string(base::TrimWhitespace(
      base::UTF8ToUTF16(
          content::EvalJs(
              web_contents,
              // Get the title text content of the dialog.
              base::StrCat({kSigninErrorDialogPath,
                            ".querySelector('#dialog-title').textContent"}))
              .ExtractString()),
      base::TRIM_ALL));
}

std::u16string GetSigninErrorDialogBodyText(
    content::WebContents* web_contents) {
  return std::u16string(base::TrimWhitespace(
      base::UTF8ToUTF16(
          content::EvalJs(
              web_contents,
              // Get the title text content of the dialog.
              base::StrCat({kSigninErrorDialogPath,
                            ".querySelector('#dialog-body').textContent"}))
              .ExtractString()),
      base::TRIM_ALL));
}

::testing::AssertionResult ClickSigninErrorDialogOkButton(
    content::WebContents* web_contents) {
  const std::string button_selector = base::StrCat(
      {kSigninErrorDialogPath,
       ".querySelector('.button-container').querySelector('#ok-button')"});

  // Assert that the button exists before trying to click it.
  EXPECT_TRUE(
      content::EvalJs(web_contents, base::StrCat({"!!", button_selector}))
          .ExtractBool());

  return content::ExecJs(web_contents,
                         base::StrCat({button_selector, ".click()"}));
}

#if !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_CHROMEOS)
::testing::AssertionResult ClickSigninErrorDialogReauthButton(
    content::WebContents* web_contents) {
  const std::string button_selector = base::StrCat(
      {kSigninErrorDialogPath,
       ".querySelector('.button-container').querySelector('#button-sign-in')"});
  // Assert that the button exists before trying to click it.
  EXPECT_TRUE(
      content::EvalJs(web_contents, base::StrCat({"!!", button_selector}))
          .ExtractBool());
  EXPECT_FALSE(
      content::EvalJs(web_contents, base::StrCat({button_selector, ".hidden"}))
          .ExtractBool());
  return content::ExecJs(web_contents,
                         base::StrCat({button_selector, ".click()"}));
}
#endif // !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_CHROMEOS)

AccountInfo FillAccountInfo(
    const CoreAccountInfo& core_info,
    const std::string& given_name,
    const std::string& hosted_domain = kNoHostedDomainFound) {
  AccountInfo account_info = AccountInfo::Builder(core_info)
                                 .SetFullName("Test Full Name")
                                 .SetGivenName(given_name)
                                 .SetHostedDomain(hosted_domain)
                                 .SetLocale("en")
                                 .SetAvatarUrl("https://get-avatar.com/foo")
                                 .Build();
  bool is_managed = hosted_domain != kNoHostedDomainFound;
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_is_subject_to_enterprise_features(is_managed);
  mutator.set_is_subject_to_account_level_enterprise_policies(is_managed);
  return account_info;
}

class BrowserAddedWaiter : public BrowserCollectionObserver {
 public:
  enum class ReturnMode { kNew, kLatest };

  BrowserAddedWaiter(size_t total_count, ReturnMode return_mode)
      : total_count_(total_count), return_mode_(return_mode) {
    for (BrowserWindowInterface* b : GetAllBrowserWindowInterfaces()) {
      initial_browsers_.insert(b);
    }
    observation_.Observe(GlobalBrowserCollection::GetInstance());
  }

  BrowserAddedWaiter(const BrowserAddedWaiter&) = delete;
  BrowserAddedWaiter& operator=(const BrowserAddedWaiter&) = delete;

  ~BrowserAddedWaiter() override = default;

  BrowserWindowInterface* Wait() {
    base::ScopedClosureRunner cleanup(base::BindOnce(
        [](BrowserAddedWaiter* self) {
          self->observation_.Reset();
          self->initial_browsers_.clear();
          self->browser_ = nullptr;
        },
        base::Unretained(this)));
    if (browser_) {
      return browser_;
    }
    if (GlobalBrowserCollection::GetInstance()->GetSize() == total_count_) {
      switch (return_mode_) {
        case ReturnMode::kNew:
          for (BrowserWindowInterface* b : GetAllBrowserWindowInterfaces()) {
            if (initial_browsers_.find(b) == initial_browsers_.end()) {
              return b;
            }
          }
          break;
        case ReturnMode::kLatest:
          return GetLastActiveBrowserWindowInterfaceWithAnyProfile();
      }
    }
    run_loop_.Run();
    CHECK(browser_);
    return browser_;
  }

 private:
  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override {
    if (GlobalBrowserCollection::GetInstance()->GetSize() != total_count_) {
      return;
    }
    browser_ = browser;
    run_loop_.Quit();
  }

  void OnBrowserClosed(BrowserWindowInterface* browser) override {
    EXPECT_NE(browser_, browser);
    initial_browsers_.erase(browser);
  }

  const size_t total_count_;
  const ReturnMode return_mode_;
  raw_ptr<BrowserWindowInterface> browser_ = nullptr;
  std::set<raw_ptr<BrowserWindowInterface>> initial_browsers_;
  base::RunLoop run_loop_;
  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      observation_{this};
};

class PageNonEmptyPaintObserver : public content::WebContentsObserver {
 public:
  explicit PageNonEmptyPaintObserver(const GURL& url,
                                     content::WebContents* web_contents)
      : WebContentsObserver(web_contents),
        barrier_closure_(base::BarrierClosure(2, run_loop_.QuitClosure())),
        url_(url) {}

  void Wait() {
    // Check if the right page has already been painted or loaded.
    if (web_contents()->GetLastCommittedURL() == url_) {
      if (web_contents()->CompletedFirstVisuallyNonEmptyPaint()) {
        DidFirstVisuallyNonEmptyPaint();
      }
      if (!web_contents()->IsLoading()) {
        DidStopLoading();
      }
    }

    run_loop_.Run();
  }

 private:
  // WebContentsObserver:
  void DidFirstVisuallyNonEmptyPaint() override {
    // Making sure that the same event does not trigger the barrier twice.
    if (did_paint_) {
      return;
    }

    did_paint_ = true;
    barrier_closure_.Run();
  }

  void DidStopLoading() override {
    ASSERT_EQ(web_contents()->GetLastCommittedURL(), url_);

    // Making sure that the same event does not trigger the barrier twice.
    if (did_load_) {
      return;
    }

    // It shouldn't technically be necessary to wait for load stop here, we do
    // this to be consistent with the other tests relying on `WaitForLoadStop()`
    did_load_ = true;
    barrier_closure_.Run();
  }

  base::RunLoop run_loop_;
  base::RepeatingClosure barrier_closure_;
  GURL url_;

  bool did_paint_ = false;
  bool did_load_ = false;
};

// Waits for a first non empty paint for `target` and expects that it will load
// the given `url`.
void WaitForFirstNonEmptyPaint(const GURL& url, content::WebContents* target) {
  ASSERT_NE(target, nullptr);

  PageNonEmptyPaintObserver observer(url, target);
  observer.Wait();
}

// Waits for the browser to load the given URL in the given WebContents. This
// observes `target` to wait for the specific `url` to be committed.
void WaitForBrowserUrl(const GURL& url, content::WebContents* target) {
  ASSERT_NE(target, nullptr);
  content::WaitForLoadStop(target);
  while (target->GetLastCommittedURL() != url) {
    content::TestNavigationObserver observer(target);
    observer.Wait();
    content::WaitForLoadStop(target);
  }
  EXPECT_EQ(target->GetLastCommittedURL(), url);
}

GURL GetManagedUserProfileNoticeUrl() {
  return base::FeatureList::IsEnabled(switches::kFirstRunDesktopRefresh)
             ? GURL(chrome::kChromeUIManagedUserProfileNoticeRefreshURL)
             : GURL(chrome::kChromeUIManagedUserProfileNoticeUrl);
}

// Browser extra part used to be notified early enough to track the
// `ProfileManager` in `g_browser_process` before any profile creation.
// Uses `PreProfileInit()` to run after `GlobalBrowserCollection` is created.
class ProfileManagerInitializationInterceptExtraParts
    : public ChromeBrowserMainExtraParts {
 public:
  explicit ProfileManagerInitializationInterceptExtraParts(
      base::OnceClosure on_pre_profile_init_callback,
      base::OnceClosure on_post_main_message_loop_run_callback)
      : on_pre_profile_init_callback_(std::move(on_pre_profile_init_callback)),
        on_post_main_message_loop_run_callback_(
            std::move(on_post_main_message_loop_run_callback)) {}

  // ChromeBrowserMainExtraParts:
  void PreProfileInit() override {
    std::move(on_pre_profile_init_callback_).Run();
  }
  void PostMainMessageLoopRun() override {
    std::move(on_post_main_message_loop_run_callback_).Run();
  }

 private:
  base::OnceClosure on_pre_profile_init_callback_;
  base::OnceClosure on_post_main_message_loop_run_callback_;
};

// Helper structure to count the number of profile loads/destruction.
// Through `RegisterBrowserMainParts()`, ensures that the observation happens
// right after the creation of the `ProfileManager` within `g_browser_process`
// and before the creation of the Startup Profile, this way all profiles should
// be tracked properly.
class ProfileManagementCounter : public ProfileManagerObserver,
                                 public ProfileObserver {
 public:
  void RegisterBrowserMainParts(content::BrowserMainParts* parts) {
    ChromeBrowserMainParts* chrome_browser_main_parts =
        static_cast<ChromeBrowserMainParts*>(parts);
    chrome_browser_main_parts->AddParts(
        std::make_unique<ProfileManagerInitializationInterceptExtraParts>(
            base::BindOnce(&ProfileManagementCounter::OnPreProfileInit,
                           base::Unretained(this)),
            base::BindOnce(&ProfileManagementCounter::OnPostMainMessageLoopRun,
                           base::Unretained(this))));
  }

  size_t user_profile_added_count() { return user_profile_added_count_; }
  size_t user_profile_destroyed_count() {
    return user_profile_destroyed_count_;
  }

  // ProfileManagerObserver:
  void OnProfileAdded(Profile* profile) override {
    // Do not count the System Profile.
    if (profile->IsSystemProfile()) {
      return;
    }

    scoped_profile_observation_.AddObservation(profile);
    ++user_profile_added_count_;
  }

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override {
    if (profile->IsSystemProfile() || profile->IsOffTheRecord()) {
      return;
    }

    scoped_profile_observation_.RemoveObservation(profile);
    CHECK_LT(user_profile_destroyed_count_, user_profile_added_count_);
    ++user_profile_destroyed_count_;
  }

 private:
  // Callbacks from `ProfileManagerInitializationInterceptExtraParts` to
  // intercept ProfileManager initialization/destruction.
  void OnPreProfileInit() {
    CHECK(g_browser_process);
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    CHECK(profile_manager);
    CHECK(profile_manager->GetLoadedProfiles().empty());
    scoped_profile_manager_observation_.Observe(profile_manager);
  }
  void OnPostMainMessageLoopRun() {
    scoped_profile_manager_observation_.Reset();
  }

  size_t user_profile_added_count_ = 0;
  size_t user_profile_destroyed_count_ = 0;

  base::ScopedObservation<ProfileManager, ProfileManagerObserver>
      scoped_profile_manager_observation_{this};
  base::ScopedMultiSourceObservation<Profile, ProfileObserver>
      scoped_profile_observation_{this};
};

}  // namespace

class ProfilePickerViewBrowserTest : public ProfilePickerTestBase {};

// Regression test for crbug.com/40910391.
IN_PROC_BROWSER_TEST_F(ProfilePickerViewBrowserTest,
                       ShowScreen_DoesNotFinishForErrorOnInternalNavigation) {
  GURL bad_target_url{"chrome://unregistered-host"};
  base::test::TestFuture<void> navigation_finished_future;

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL{"chrome://profile-picker"});
  view()->ShowScreenInPickerContents(bad_target_url,
                                     navigation_finished_future.GetCallback());

  WaitForLoadStop(bad_target_url, web_contents());
  EXPECT_FALSE(navigation_finished_future.IsReady());
}

IN_PROC_BROWSER_TEST_F(ProfilePickerViewBrowserTest,
                       GetDialogPositionUsesWidgetCoordinates) {
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));

  widget()->client_view()->SetBorder(
      views::CreateEmptyBorder(gfx::Insets::TLBR(30, 8, 8, 8)));
  views::test::RunScheduledLayout(widget());

  const gfx::Rect bounds =
      view()->ConvertRectToWidget(view()->GetLocalBounds());
  web_modal::WebContentsModalDialogHost* modal_host = view();
  constexpr gfx::Size kDialogSize(200, 100);
  EXPECT_EQ(gfx::Point(bounds.x() + (bounds.width() - kDialogSize.width()) / 2,
                       bounds.y()),
            modal_host->GetDialogPosition(kDialogSize));
  EXPECT_EQ(bounds.size(), modal_host->GetMaximumDialogSize());
}

IN_PROC_BROWSER_TEST_F(ProfilePickerViewBrowserTest, ModalDialogHostObservers) {
  class TestModalDialogHostObserver
      : public web_modal::ModalDialogHostObserver {
   public:
    explicit TestModalDialogHostObserver(web_modal::ModalDialogHost* host) {
      observation_.Observe(host);
    }
    ~TestModalDialogHostObserver() override = default;

    void Reset() { observation_.Reset(); }
    int position_update_count() const { return position_update_count_; }
    int host_destroying_count() const { return host_destroying_count_; }

    // web_modal::ModalDialogHostObserver:
    void OnPositionRequiresUpdate() override { ++position_update_count_; }
    void OnHostDestroying() override {
      ++host_destroying_count_;
      observation_.Reset();
    }

   private:
    int position_update_count_ = 0;
    int host_destroying_count_ = 0;
    base::ScopedObservation<web_modal::ModalDialogHost,
                            web_modal::ModalDialogHostObserver>
        observation_{this};
  };

  // Before the picker `Widget` is created (`State::kInitializing`), host
  // queries return empty/null values and `ProfilePicker::Hide()` notifies
  // `OnHostDestroying()`.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  ASSERT_EQ(view()->state_for_testing(), ProfilePickerView::kInitializing);
  ASSERT_EQ(widget(), nullptr);
  web_modal::WebContentsModalDialogHost* init_modal_host = view();
  ChromeWebModalDialogManagerDelegate* init_modal_delegate = view();
  ASSERT_EQ(view()->GetWebContentsModalDialogHost(), nullptr);
  ASSERT_EQ(init_modal_delegate->GetWebContentsModalDialogHost(nullptr),
            nullptr);
  ASSERT_EQ(init_modal_host->GetHostView(), gfx::NativeView());
  ASSERT_EQ(init_modal_host->GetDialogPosition(gfx::Size(200, 100)),
            gfx::Point(0, 0));
  ASSERT_EQ(init_modal_host->GetMaximumDialogSize(), gfx::Size());
  TestModalDialogHostObserver init_observer(init_modal_host);
  ProfilePicker::Hide();
  ASSERT_FALSE(ProfilePicker::IsOpen());
  ASSERT_EQ(init_observer.host_destroying_count(), 1);

  // Re-open the picker and wait for the widget and WebUI to initialize.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  profiles::testing::WaitForPickerUrl(GURL(chrome::kChromeUIProfilePickerUrl));
  ASSERT_NE(widget(), nullptr);

  web_modal::WebContentsModalDialogHost* modal_host = view();
  ChromeWebModalDialogManagerDelegate* modal_delegate = view();
  content::WebContents* picker_contents = view()->GetPickerContents();
  ASSERT_NE(picker_contents, nullptr);
  ASSERT_EQ(view()->GetWebContentsModalDialogHost(), modal_host);
  ASSERT_EQ(modal_delegate->GetWebContentsModalDialogHost(picker_contents),
            modal_host);
  ASSERT_EQ(modal_host->GetHostView(), widget()->GetNativeView());

  auto* dialog_manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(
          picker_contents);
  ASSERT_NE(dialog_manager, nullptr);
  ASSERT_EQ(dialog_manager->delegate(), view());

  TestModalDialogHostObserver active_observer(modal_host);
  TestModalDialogHostObserver removed_observer(modal_host);
  removed_observer.Reset();

  // Open two web-modal dialogs (one active, one queued) on the picker's own
  // `WebContents`.
  views::Widget* dialog_1 = constrained_window::ShowWebModal(
      ui::DialogModel::Builder().Build(), picker_contents);
  views::Widget* dialog_2 = constrained_window::ShowWebModal(
      ui::DialogModel::Builder().Build(), picker_contents);
  ASSERT_NE(dialog_1, nullptr);
  ASSERT_NE(dialog_2, nullptr);
  ASSERT_TRUE(dialog_1->IsVisible());
  ASSERT_FALSE(dialog_2->IsVisible());
  views::test::WidgetDestroyedWaiter dialog_1_destroyed_waiter(dialog_1);
  views::test::WidgetDestroyedWaiter dialog_2_destroyed_waiter(dialog_2);

  const gfx::Size dialog_1_size = dialog_1->GetWindowBoundsInScreen().size();
  const gfx::Point initial_dialog_origin =
      dialog_1->GetWindowBoundsInScreen().origin();
  const gfx::Point initial_host_pos =
      modal_host->GetDialogPosition(dialog_1_size);

  widget()->client_view()->SetBorder(
      views::CreateEmptyBorder(gfx::Insets::TLBR(30, 60, 8, 8)));
  views::test::RunScheduledLayout(widget());
  ASSERT_GT(active_observer.position_update_count(), 0);
  ASSERT_EQ(removed_observer.position_update_count(), 0);
  const gfx::Point updated_host_pos =
      modal_host->GetDialogPosition(dialog_1_size);
  ASSERT_NE(updated_host_pos, initial_host_pos);
  ASSERT_EQ(
      dialog_1->GetWindowBoundsInScreen().origin() - initial_dialog_origin,
      updated_host_pos - initial_host_pos);

  const int count_before_move = active_observer.position_update_count();
  widget()->OnNativeWidgetMove();
  ASSERT_EQ(active_observer.position_update_count(), count_before_move + 1);
  ASSERT_EQ(removed_observer.position_update_count(), 0);

  std::optional<web_modal::WebContentsModalDialogManagerDelegate*>
      delegate_at_window_closing;
  view()->RegisterWindowClosingCallback(base::BindLambdaForTesting(
      [&] { delegate_at_window_closing = dialog_manager->delegate(); }));

  ProfilePicker::Hide();
  WaitForPickerClosed();
  dialog_1_destroyed_waiter.Wait();
  dialog_2_destroyed_waiter.Wait();

  EXPECT_THAT(delegate_at_window_closing, testing::Optional(testing::IsNull()));
  EXPECT_EQ(active_observer.host_destroying_count(), 1);
  EXPECT_EQ(removed_observer.host_destroying_count(), 0);
}

// Regression test for crbug.com/40910391.
IN_PROC_BROWSER_TEST_F(ProfilePickerViewBrowserTest,
                       ShowScreen_FinishesForErrorOnStandardNavigation) {
  // URL intended to simulate an https navigation that fails because the host
  // can't be found. With an internet connection it would redirect to the
  // DNS_PROBE_FINISHED_NXDOMAIN error page. Simulate that in the picker flow
  // using the `--gaia-url` command line parameter.
  // During tests all external navigations fail anyway, but that's good enough
  // for what we're trying to verify.
  GURL bad_target_url{"https://url.madeup"};
  base::test::TestFuture<void> navigation_finished_future;

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL{"chrome://profile-picker"});
  view()->ShowScreenInPickerContents(bad_target_url,
                                     navigation_finished_future.GetCallback());

  WaitForLoadStop(bad_target_url, web_contents());
  EXPECT_TRUE(navigation_finished_future.IsReady());
}

enum class NonSystemBrowserType {
  kRegular,
  kIncognito,
  kGuest,
};

// Verifies that chrome://profile-picker cannot be loaded in non-System browser
// tabs (regular, Incognito, or Guest).
class ProfilePickerBlockedInBrowserTabTest
    : public ProfilePickerViewBrowserTest,
      public testing::WithParamInterface<NonSystemBrowserType> {
 protected:
  BrowserWindowInterface* GetTargetBrowser() {
    switch (GetParam()) {
      case NonSystemBrowserType::kRegular:
        return browser();
      case NonSystemBrowserType::kIncognito:
        return CreateIncognitoBrowser();
      case NonSystemBrowserType::kGuest:
        return CreateGuestBrowser();
    }
  }
};

IN_PROC_BROWSER_TEST_P(ProfilePickerBlockedInBrowserTabTest, Blocked) {
  BrowserWindowInterface* target_browser = GetTargetBrowser();
  ProfilePickerUIConfig config;
  EXPECT_FALSE(config.IsWebUIEnabled(target_browser->GetProfile()));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      target_browser, GURL(chrome::kChromeUIProfilePickerUrl)));
  content::WebContents* contents =
      target_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(contents);
  EXPECT_EQ(contents->GetController().GetLastCommittedEntry()->GetPageType(),
            content::PAGE_TYPE_ERROR);
  EXPECT_EQ(contents->GetWebUI(), nullptr);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ProfilePickerBlockedInBrowserTabTest,
    testing::Values(NonSystemBrowserType::kRegular,
                    NonSystemBrowserType::kIncognito,
                    NonSystemBrowserType::kGuest),
    [](const testing::TestParamInfo<NonSystemBrowserType>& info) {
      switch (info.param) {
        case NonSystemBrowserType::kRegular:
          return "Regular";
        case NonSystemBrowserType::kIncognito:
          return "Incognito";
        case NonSystemBrowserType::kGuest:
          return "Guest";
      }
    });

class ProfilePickerCreationFlowBrowserTest
    : public InteractiveFeaturePromoTestMixin<ProfilePickerTestBase> {
 public:
  ProfilePickerCreationFlowBrowserTest()
      : InteractiveFeaturePromoTestMixin(UseDefaultTrackerAllowingPromos(
            {feature_engagement::kIPHProfileSwitchFeature,
             feature_engagement::kIPHSupervisedUserProfileSigninFeature})) {
#if BUILDFLAG(IS_MAC)
    // Ensure the platform is unmanaged
    platform_management_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForPlatform(),
            policy::EnterpriseManagementAuthority::NONE);
#endif
  }

  void SetUpInProcessBrowserTestFixture() override {
    InteractiveFeaturePromoTestMixin::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&ProfilePickerCreationFlowBrowserTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void SetUpOnMainThread() override {
    InteractiveFeaturePromoTestMixin::SetUpOnMainThread();

    // Avoid showing the What's New page. These tests assume this isn't the
    // first update and the NTP opens after sign in.
    g_browser_process->local_state()->SetInteger(
        prefs::kLastWhatsNewVersion,
        version_info::GetMajorVersionNumberAsInt());
  }

  virtual void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) {
    policy::UserPolicySigninServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(&policy::FakeUserPolicySigninService::Build));

    // Clear the previous cookie responses (if any) before using it for a new
    // profile (as test_url_loader_factory() is shared across profiles).
    test_url_loader_factory()->ClearResponses();
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     test_url_loader_factory()));
  }

  Profile* SignInForNewProfile(
      const GURL& target_url,
      const std::string& email,
      const std::string& given_name,
      const std::string& hosted_domain = kNoHostedDomainFound,
      bool start_on_management_page = false,
      bool is_supervised_profile = false,
      bool should_have_primary_account = true) {
    Profile* profile_being_created = StartDiceSignIn(start_on_management_page);
    FinishDiceSignIn(profile_being_created, email, given_name, hosted_domain,
                     is_supervised_profile, should_have_primary_account);
    WaitForLoadStop(target_url);
    return profile_being_created;
  }

  // Returns the initial page.
  GURL ShowPickerAndWait(bool start_on_management_page = false) {
    ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
        start_on_management_page
            ? ProfilePicker::EntryPoint::kProfileMenuManageProfiles
            : ProfilePicker::EntryPoint::kProfileMenuAddNewProfile));
    // Wait until webUI is fully initialized.
    const GURL kInitialPageUrl(start_on_management_page
                                   ? "chrome://profile-picker"
                                   : "chrome://profile-picker/new-profile");
    WaitForLoadStop(kInitialPageUrl);
    return kInitialPageUrl;
  }

  // Opens the Gaia signin page in the profile creation flow. Returns the new
  // profile that was created.
  Profile* StartDiceSignIn(bool start_on_management_page = false) {
    ShowPickerAndWait(start_on_management_page);

    // Simulate a click on the signin button.
    base::MockCallback<base::OnceCallback<void(bool)>> switch_finished_callback;
    EXPECT_CALL(switch_finished_callback, Run(true));
    CHECK_DEREF(flow_delegate())
        .SwitchToSignIn(kProfileColor, switch_finished_callback.Get());

    // The DICE navigation happens in a new web contents (for the profile being
    // created), wait for it.
    WaitForLoadStop(GetSigninChromeSyncDiceUrl());

    // Check that the `DiceTabHelper` was created.
    EXPECT_EQ(CHECK_DEREF(DiceTabHelper::FromWebContents(web_contents()))
                  .signin_access_point(),
              signin_metrics::AccessPoint::kUserManager);

    return static_cast<Profile*>(web_contents()->GetBrowserContext());
  }

  void SimulateEnableSyncDiceHeader(content::WebContents* contents,
                                    const CoreAccountInfo& account_info) {
    // Simulate the Dice "ENABLE_SYNC" header parameter.
    auto process_dice_header_delegate_impl =
        ProcessDiceHeaderDelegateImpl::Create(contents);
    process_dice_header_delegate_impl->CompleteChromeSignInAfterGaiaSignin(
        account_info);
  }

  AccountInfo FinishDiceSignIn(
      Profile* profile_being_created,
      const std::string& email,
      const std::string& given_name,
      const std::string& hosted_domain = kNoHostedDomainFound,
      bool is_supervised_profile = false,
      bool should_have_primary_account = true) {
    // Add an account - simulate a successful Gaia sign-in.
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile_being_created);
    CoreAccountInfo core_account_info =
        signin::MakeAccountAvailable(
            identity_manager,
            signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
                .WithAccessPoint(signin_metrics::AccessPoint::kUserManager)
                .Build(email))
            .GetCoreAccountInfo();
    EXPECT_TRUE(identity_manager->HasAccountWithRefreshToken(
        core_account_info.account_id));

    CHECK(profile_being_created);
    AccountInfo account_info =
        FillAccountInfo(core_account_info, given_name, hosted_domain);

    if (is_supervised_profile) {
      supervised_user::EnableParentalControls(
          *profile_being_created->GetPrefs());
      AccountCapabilitiesTestMutator mutator(&account_info);
      mutator.set_is_subject_to_parental_controls(true);
    }

    MakeHistorySyncOptinUiAvailable(*identity_manager, account_info,
                                    !is_supervised_profile);
    signin::UpdateAccountInfoForAccount(identity_manager, account_info);

    if (web_contents()) {
      SimulateEnableSyncDiceHeader(web_contents(), core_account_info);
      // If the sync header is received then the user is always signed in to the
      // browser.
      EXPECT_EQ(
          identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin),
          should_have_primary_account);
    }
    return account_info;
  }

  static bool HasPromoBeenShown(BrowserWindowInterface* browser,
                                const base::Feature& feature) {
    return BrowserUserEducationInterface::From(browser)->IsFeaturePromoActive(
               feature) ||
           BrowserUserEducationInterface::From(browser)->IsFeaturePromoQueued(
               feature);
  }

  // Returns true if the profile switch IPH has been shown.
  static bool ProfileSwitchPromoHasBeenShown(BrowserWindowInterface* browser) {
    return HasPromoBeenShown(browser,
                             feature_engagement::kIPHProfileSwitchFeature);
  }

  // Simulates a click on a profile card. The profile picker must be already
  // opened.
  void OpenProfileFromPicker(const base::FilePath& profile_path,
                             bool open_edit_profile) {
    base::ListValue args;
    args.Append(base::FilePathToValue(profile_path));
    profile_picker_handler()->HandleLaunchSelectedProfile(open_edit_profile,
                                                          args);
  }

  // Simulates a click on "Browse as Guest".
  void OpenGuestFromPicker() {
    base::ListValue args;
    profile_picker_handler()->HandleLaunchGuestProfile(args);
  }

  // Creates a new profile without opening a browser.
  base::FilePath CreateNewProfileWithoutBrowser() {
    // Create a second profile.
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    base::FilePath path = profile_manager->GenerateNextProfileDirectoryPath();
    profiles::testing::CreateProfileSync(profile_manager, path);
    return path;
  }

  // Create a new Profile and destroy it immediately so that it is not loaded.
  base::FilePath CreateNewProfileAndUnload() {
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    base::FilePath new_profile_path =
        profile_manager->GenerateNextProfileDirectoryPath();

    Profile* new_profile = &profiles::testing::CreateProfileSync(
        profile_manager, new_profile_path);

    ProfileDestructionWaiter profile_destruction_waiter(new_profile);
    BrowserWindowInterface* new_browser = CreateBrowser(new_profile);
    CloseBrowserSynchronously(new_browser);
    profile_destruction_waiter.Wait();

    return new_profile_path;
  }

  // Simulates a click on "Continue without an account" to create a local
  // profile and open the profile customization dialog.
  void CreateLocalProfile() {
    base::ListValue args;
    args.Append(base::Value());
    profile_picker_handler()->HandleContinueWithoutAccount(args);
  }

  // Simulates a click on "Done" on the Profile Customization to confirm the
  // creation of the local profile.
  void ConfirmLocalProfileCreation(content::WebContents* dialog_web_contents) {
    base::ListValue args;
    args.Append(base::Value(kLocalProfileName));
    dialog_web_contents->GetWebUI()
        ->GetController()
        ->GetAs<ProfileCustomizationUI>()
        ->GetProfileCustomizationHandlerForTesting()
        ->HandleDone(args);
  }

  // Simulates a click on "Delete profile" on the Profile Customization to
  // cancel the creation of the local profile.
  void DeleteLocalProfile(content::WebContents* dialog_web_contents) {
    dialog_web_contents->GetWebUI()
        ->GetController()
        ->GetAs<ProfileCustomizationUI>()
        ->GetProfileCustomizationHandlerForTesting()
        ->HandleDeleteProfile(base::ListValue());
  }

  // Returns profile picker webUI handler. Profile picker must be opened before
  // calling this function.
  ProfilePickerHandler* profile_picker_handler() {
    DCHECK(ProfilePicker::IsOpen());
    return web_contents()
        ->GetWebUI()
        ->GetController()
        ->GetAs<ProfilePickerUI>()
        ->GetProfilePickerHandlerForTesting();
  }

  network::TestURLLoaderFactory* test_url_loader_factory() {
    return &test_url_loader_factory_;
  }

  void SimulateNavigateBack() {
    // Use "Command [" for Mac and "Alt Left" for the other operating systems.
#if BUILDFLAG(IS_MAC)
    view()->AcceleratorPressed(
        ui::Accelerator(ui::VKEY_OEM_4, ui::EF_COMMAND_DOWN));
#else
    view()->AcceleratorPressed(ui::Accelerator(ui::VKEY_LEFT, ui::EF_ALT_DOWN));
#endif
  }

  bool AreNativeToolbarSigninButtonsVisible() {
    return view()->AreNativeToolbarSigninButtonsVisibleForTesting();
  }

  static GURL GetHistorySyncOptinURL() {
    return GURL("chrome://history-sync-optin?launch_context=0");
  }

  // TODO(crbug.com/447584795): Add retry logic.
  void RejectHistoryOptin() {
    CHECK_EQ(content::EvalJs(web_contents(),
                             profiles::testing::GetRejectHistoryOptinScript()),
             true);
  }

  // TODO(crbug.com/447584795): Add retry logic.
  void AcceptHistoryOptin() {
    CHECK_EQ(content::EvalJs(web_contents(),
                             profiles::testing::GetAcceptHistoryOptinScript()),
             true);
  }

 protected:
  const GURL kLocalProfileCreationUrl = AppendProfileCustomizationQueryParams(
      GURL("chrome://profile-customization"),
      ProfileCustomizationStyle::kSignedOutProfileCreation);
  const std::string kLocalProfileName = "LocalProfile";

 private:
  network::TestURLLoaderFactory test_url_loader_factory_;
  base::CallbackListSubscription create_services_subscription_;
#if BUILDFLAG(IS_MAC)
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      platform_management_;
#endif
  base::test::ScopedFeatureList feature_list_{
      switches::kChromeIdentitySurveySwitchProfileFromProfilePicker};
};

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest, ShowPicker) {
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kOnStartup));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  WaitForPickerWidgetCreated();
  // Check that non-default accessible title is provided both before the page
  // loads and after it loads.
  views::WidgetDelegate* delegate = widget()->widget_delegate();

  ui::AXNodeData root_view_data;
  widget()->GetRootView()->GetViewAccessibility().GetAccessibleNodeData(
      &root_view_data);
  EXPECT_EQ(
      root_view_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
      delegate->GetAccessibleWindowTitle());
  EXPECT_NE(delegate->GetWindowTitle(), delegate->GetAccessibleWindowTitle());
  WaitForLoadStop(GURL("chrome://profile-picker"));

  root_view_data = ui::AXNodeData();
  widget()->GetRootView()->GetViewAccessibility().GetAccessibleNodeData(
      &root_view_data);
  EXPECT_EQ(
      root_view_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
      delegate->GetAccessibleWindowTitle());
  EXPECT_NE(delegate->GetWindowTitle(), delegate->GetAccessibleWindowTitle());
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest, ShowChoice) {
  base::HistogramTester histogram_tester;
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuAddNewProfile));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  WaitForPickerWidgetCreated();
  // Check that non-default accessible title is provided both before the page
  // loads and after it loads.
  views::WidgetDelegate* delegate = widget()->widget_delegate();
  EXPECT_NE(delegate->GetWindowTitle(), delegate->GetAccessibleWindowTitle());
  WaitForLoadStop(GURL("chrome://profile-picker/new-profile"));
  EXPECT_NE(delegate->GetWindowTitle(), delegate->GetAccessibleWindowTitle());
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Offered", signin_metrics::AccessPoint::kUserManager, 1);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       ShowChoiceWithInitialEmail) {
  base::HistogramTester histogram_tester;
  constexpr char kEmail[] = "test@gmail.com";
  ProfilePicker::Show(ProfilePicker::Params::FromStartupWithEmail(kEmail));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  WaitForPickerWidgetCreated();
  WaitForLoadStop(GetSigninChromeSyncDiceUrl(kEmail));
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Offered",
      signin_metrics::AccessPoint::kUserManagerWithPrefilledEmail, 1);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateSignedInProfile) {
  base::HistogramTester histogram_tester;

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in history sync optin screen getting displayed.
  Profile* profile_being_created = SignInForNewProfile(
      GetHistorySyncOptinURL(), "joe.consumer@gmail.com", "Joe");

  signin_metrics::AccessPoint expected_access_point =
      signin_metrics::AccessPoint::kUserManager;

  histogram_tester.ExpectUniqueSample("Signin.SignIn.Completed",
                                      expected_access_point, 1);

  // Simulate theme sync starting but receiving a default theme from the server.
  // This is done as early as possible to avoid timeout.
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_being_created);
  EXPECT_EQ(theme_service->GetUserColor(), std::nullopt);
  theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  // Simulate closing the UI with "No, thanks".
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());

  // Check expectations when the profile creation flow is done.
  WaitForPickerClosed();

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(entry->IsEphemeral());
  EXPECT_EQ(entry->GetLocalProfileName(), u"Joe");

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_being_created);
  EXPECT_FALSE(entry->IsAuthenticated());
  EXPECT_FALSE(sync_service->HasSyncConsent());
  EXPECT_EQ(
      ThemeServiceFactory::GetForProfile(profile_being_created)->GetUserColor(),
      kProfileColor);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateSignedInProfileWithCustomAccountTheme) {
  base::HistogramTester histogram_tester;

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in history sync optin screen getting displayed.
  Profile* profile_being_created = SignInForNewProfile(
      GetHistorySyncOptinURL(), "joe.consumer@gmail.com", "Joe");

  signin_metrics::AccessPoint expected_access_point =
      signin_metrics::AccessPoint::kUserManager;

  histogram_tester.ExpectUniqueSample("Signin.SignIn.Completed",
                                      expected_access_point, 1);

  // Simulate theme sync starting and receiving a custom theme from the server.
  // This is done as early as possible to avoid timeout.
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_being_created);
  theme_service->BuildAutogeneratedThemeFromColor(SK_ColorGRAY);
  theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  // Simulate closing the UI with "No, thanks".
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());

  // Check expectations when the profile creation flow is done.
  WaitForPickerClosed();

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(entry->IsEphemeral());
  EXPECT_EQ(entry->GetLocalProfileName(), u"Joe");

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_being_created);
  EXPECT_FALSE(entry->IsAuthenticated());
  EXPECT_FALSE(sync_service->HasSyncConsent());
  // No user color is set automatically since a custom theme was received from
  // sync.
  EXPECT_EQ(
      ThemeServiceFactory::GetForProfile(profile_being_created)->GetUserColor(),
      std::nullopt);
  EXPECT_TRUE(ThemeServiceFactory::GetForProfile(profile_being_created)
                  ->UsingAutogeneratedTheme());
}

// TODO(https://crbug.com/447636989): Flaky on Linux Wayland
#define MAYBE_CreateSignedInProfileClosePicker CreateSignedInProfileClosePicker
// Regression test for https://crbug.com/40902259
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       MAYBE_CreateSignedInProfileClosePicker) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Flaky on Linux Wayland";
  }
#endif
  // Closes the picker at the same time the new browser is created.
  class ClosePickerOnBrowserAddedObserver : public BrowserCollectionObserver {
   public:
    ClosePickerOnBrowserAddedObserver() {
      observation_.Observe(GlobalBrowserCollection::GetInstance());
    }

    // This observer is registered early, before the call to
    // `OpenBrowserWindowForProfile()` in `ProfileManagementFlowController`. It
    // causes the `ProfileManagementFlowController` to be deleted before its
    // `clear_host_callback_` is called
    void OnBrowserCreated(BrowserWindowInterface* browser) override {
      observation_.Reset();
      ProfilePicker::Hide();
    }

   private:
    base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
        observation_{this};
  };

  ClosePickerOnBrowserAddedObserver close_picker_on_browser_added;

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in history sync optin screen getting displayed.
  SignInForNewProfile(GetHistorySyncOptinURL(), "joe.consumer@gmail.com",
                      "Joe");

  // Simulate closing the UI with "No, thanks".
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateSignedInProfileOpensUrls) {
  ProfilePicker::SetOpenCommandLineUrlsInNextProfileOpened(true);
  base::CommandLine::ForCurrentProcess()->AppendArg("https://www.google.com");
  base::CommandLine::ForCurrentProcess()->AppendArg("https://www.youtube.com");
  base::CommandLine::ForCurrentProcess()->AppendArg("https://www.gmail.com");

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in history sync optin screen getting displayed.
  SignInForNewProfile(GetHistorySyncOptinURL(), "joe.consumer@gmail.com",
                      "Joe");

  // Simulate closing the UI with "No, thanks".
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  ASSERT_EQ(4, new_browser->GetTabStripModel()->count());
  ASSERT_FALSE(ProfilePicker::GetOpenCommandLineUrlsInNextProfileOpened());

  // Check expectations when the profile creation flow is done.
  WaitForPickerClosed();
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateSignedInProfileOpensUrlsOnPickProfile) {
  ProfilePicker::SetOpenCommandLineUrlsInNextProfileOpened(true);
  base::CommandLine::ForCurrentProcess()->AppendArg("https://www.google.com");
  base::CommandLine::ForCurrentProcess()->AppendArg("https://www.youtube.com");
  base::CommandLine::ForCurrentProcess()->AppendArg("https://www.gmail.com");

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  // Create a second profile.
  base::FilePath other_path = CreateNewProfileWithoutBrowser();

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  Profile* other_profile = profile_manager->GetProfile(other_path);

  // Open the picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  // Open the other profile.
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenProfileFromPicker(other_path, /*open_edit_profile=*/false);

  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  ASSERT_EQ(new_browser->GetProfile(), other_profile);
  ASSERT_EQ(4, new_browser->GetTabStripModel()->count());
  ASSERT_FALSE(ProfilePicker::GetOpenCommandLineUrlsInNextProfileOpened());

  // Check expectations when the profile creation flow is done.
  WaitForPickerClosed();
}

// TODO(crbug.com/40868761): Test is flaky on Linux and Windows.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
#define MAYBE_CreateForceSignedInProfile DISABLED_CreateForceSignedInProfile
#else
#define MAYBE_CreateForceSignedInProfile CreateForceSignedInProfile
#endif
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       MAYBE_CreateForceSignedInProfile) {
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_EQ(1u, g_browser_process->profile_manager()->GetNumberOfProfiles());

  // Note: Observed some rare flakiness on some bots. Inclusing some logs to
  // understand it.
  LOG(WARNING) << "DEBUG - Before showing the picker.";

  // Wait for the picker to open on the profile creation flow.
  ShowPickerAndWait();

  // The DICE navigation happens in a new web contents (for the profile being
  // created), wait for it.
  profiles::testing::WaitForPickerUrl(GetSigninChromeSyncDiceUrl());
}

// Force signin is disabled on Linux and ChromeOS.
// TODO(crbug.com/40235093): enable this test when enabling force sign in
// on Linux.
#if !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_CHROMEOS)
class ForceSigninProfilePickerCreationFlowBrowserTest
    : public ProfilePickerCreationFlowBrowserTest {
 public:
  static constexpr char kConsumerEmail[] = "joe@consumer@gmail.com";

  explicit ForceSigninProfilePickerCreationFlowBrowserTest(
      bool force_signin_enabled = true)
      : force_signin_setter_(force_signin_enabled) {}

  // ProfilePickerCreationFlowBrowserTest:
  void CreatedBrowserMainParts(content::BrowserMainParts* parts) override {
    ProfilePickerCreationFlowBrowserTest::CreatedBrowserMainParts(parts);
    profile_management_counter_.RegisterBrowserMainParts(parts);
  }

  void SimulateSuccesfulSignin(signin::IdentityManager* identity_manager,
                               const std::string& email) {
    // Simulate a successful reauth by making the account available.
    signin::MakeAccountAvailable(identity_manager, email);
  }

  base::HistogramTester* histogram_tester() { return &histogram_tester_; }
  ProfileManagementCounter& profile_management_counter() {
    return profile_management_counter_;
  }

 private:
  void CheckMainProfilePickerUrlOpened() {
    // Make sure the profile picker is opened, with the main profile picker view
    // (where the dialog can be shown), and the page is fully loaded.
    EXPECT_TRUE(ProfilePicker::IsOpen());
    const GURL main_profile_picker_url("chrome://profile-picker");
    EXPECT_EQ(web_contents()->GetURL().GetWithEmptyPath(),
              main_profile_picker_url);
    WaitForLoadStop(main_profile_picker_url);
  }

  signin_util::ScopedForceSigninSetterForTesting force_signin_setter_;
  base::HistogramTester histogram_tester_;
  ProfileManagementCounter profile_management_counter_;
};

IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTest,
                       ForceSigninSuccessful) {
  size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  // Create a new signin flow, sign-in, and wait for the History Sync Optin
  // promo.
  Profile* force_sign_in_profile =
      SignInForNewProfile(GetHistorySyncOptinURL(), "joe.consumer@gmail.com",
                          "Joe", kNoHostedDomainFound, true);
  // No browser for the created profile exist yet.
  ASSERT_EQ(
      ProfileBrowserCollection::GetForProfile(force_sign_in_profile)->GetSize(),
      0u);
  ASSERT_TRUE(ProfilePicker::IsOpen());

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(force_sign_in_profile->GetPath());
  // Profile is still locked and ephemeral at this point.
  EXPECT_EQ(entry->IsSigninRequired(), true);
  EXPECT_EQ(entry->IsEphemeral(), true);

  BrowserAddedWaiter browser_waiter(initial_browser_count + 1u,
                                    BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();

  // A browser should open up and the picker should be closed.
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForPickerClosed();

  // The browser is for the newly created profile.
  EXPECT_EQ(new_browser->GetProfile(), force_sign_in_profile);
  // Profile is unlocked and ready to be used.
  EXPECT_EQ(entry->IsSigninRequired(), false);
  EXPECT_EQ(entry->IsEphemeral(), false);
}

IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTest,
                       ForceSigninSyncDeclined) {
  size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  // Only the default profile exists at this point.
  size_t initial_profile_count = 1u;
  ASSERT_EQ(profile_manager->GetNumberOfProfiles(), initial_profile_count);

  // Create a new signin flow, sign-in, and wait for the History Sync Opt-in
  // promo.
  BrowserAddedWaiter browser_waiter(initial_browser_count + 1u,
                                    BrowserAddedWaiter::ReturnMode::kLatest);
  Profile* force_sign_in_profile =
      SignInForNewProfile(GetHistorySyncOptinURL(), "joe.consumer@gmail.com",
                          "Joe", kNoHostedDomainFound, true);
  base::FilePath force_sign_in_profile_path = force_sign_in_profile->GetPath();
  // No browser for the created profile exist yet.
  ASSERT_EQ(
      ProfileBrowserCollection::GetForProfile(force_sign_in_profile)->GetSize(),
      0u);
  ASSERT_TRUE(ProfilePicker::IsOpen());

  ProfileAttributesStorage& storage =
      profile_manager->GetProfileAttributesStorage();
  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(force_sign_in_profile_path);
  ASSERT_NE(entry, nullptr);

  EXPECT_EQ(profile_manager->GetNumberOfProfiles(), initial_profile_count + 1);
  // Profile is still locked and ephemeral at this point.
  EXPECT_EQ(entry->IsSigninRequired(), true);
  EXPECT_EQ(entry->IsEphemeral(), true);

  // Simulate the "No thanks" button clicked. Declining history sync still
  // proceeds with finalizing the profile.
  RejectHistoryOptin();

  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForPickerClosed();
  EXPECT_EQ(new_browser->GetProfile(), force_sign_in_profile);
  EXPECT_EQ(entry->IsSigninRequired(), false);
  EXPECT_EQ(entry->IsEphemeral(), false);
}

// The following test is split in two to simulate a session restart.
// The full test goes through the following flow:
// - Starts with the default profile that is locked.
// - Signs into it.
// - Simulate an error in the signed in account.
// - Session restart.
// - Profile should be locked.
// - Perform reauth through the Picker.
IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTest,
                       PRE_PRE_ForceSigninSigninThenReauthSuccessful) {
  ASSERT_TRUE(signin_util::IsForceSigninEnabled());
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 0u);

  //----------------------------------------------------------------------------
  // By default the initial profile is locked and signed out, this is the only
  // signed out profile that is allowed to sign in.
  // Sign into that profile and then simulate the account being in error.
  //----------------------------------------------------------------------------
  const std::vector<Profile*> profiles =
      g_browser_process->profile_manager()->GetLoadedProfiles();
  ASSERT_GE(profiles.size(), 1u);
  Profile* profile = profiles[0];
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile->GetPath());
  ASSERT_TRUE(entry);
  ASSERT_TRUE(entry->IsSigninRequired());
  ASSERT_TRUE(ProfilePicker::IsOpen());

  // Attempting to open the profile starts a sign in flow.
  OpenProfileFromPicker(entry->GetPath(), false);
  WaitForLoadStop(GetSigninChromeSyncDiceUrl());

  // Sign in and decline history sync opt-in.
  FinishDiceSignIn(profile, kConsumerEmail, "Joe");
  WaitForLoadStop(GetHistorySyncOptinURL());
  BrowserAddedWaiter browser_waiter(1u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();

  // Opens a browser and unlocks the profile.
  BrowserWindowInterface* const initial_browser = browser_waiter.Wait();
  EXPECT_TRUE(initial_browser);
  EXPECT_EQ(initial_browser->GetProfile(), profile);
  EXPECT_FALSE(entry->IsSigninRequired());
  WaitForPickerClosed();

  // Extensions should be enabled by default.
  ASSERT_FALSE(
      extensions::ExtensionRegistrar::Get(profile)->block_extensions());

  // Simulate invalidating the account - on profile reload it will be
  // locked.
  signin::SetInvalidRefreshTokenForPrimaryAccount(
      IdentityManagerFactory::GetForProfile(profile));
  // The profile will only be locked on next profile load.
  EXPECT_FALSE(entry->IsSigninRequired());

  // Simulate a profile reload/session restart.
}

// TODO(crbug.com/441934129) Test is flafy on Mac
IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTest,
                       DISABLED_PRE_ForceSigninSigninThenReauthSuccessful) {
  //----------------------------------------------------------------------------
  // The setup of the browser test attempts to open a browser for the startup
  // profile, which fails because it detects that the profile should be locked.
  // So it actually locks and destroys it.
  // To ensure that the profile is properly destroyed (and prefs committed),
  // this part needs to be encapsulated into it's own section, separate from the
  // rest of the test.
  //----------------------------------------------------------------------------
  ASSERT_EQ(profile_management_counter().user_profile_added_count(), 1u);
  ASSERT_EQ(profile_management_counter().user_profile_destroyed_count(), 1u);

  ASSERT_TRUE(ProfilePicker::IsOpen());
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 0u);
  std::vector<ProfileAttributesEntry*> entries =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetAllProfilesAttributes();
  ASSERT_GE(entries.size(), 1u);
  ProfileAttributesEntry* entry = entries[0];
  ASSERT_TRUE(entry);
  ASSERT_EQ(base::UTF16ToUTF8(entry->GetUserName()), kConsumerEmail);
  ASSERT_TRUE(entry->IsSigninRequired());
}

IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTest,
                       DISABLED_ForceSigninSigninThenReauthSuccessful) {
  //----------------------------------------------------------------------------
  // In this part, the startup profile load happened but is not destroyed since
  // the profile was already locked. Ensure that the setup is still consistent.
  // TODO(crbug.com/441717182): In this scenario, the startup profile should not
  // be loaded since it is already locked.
  //----------------------------------------------------------------------------
  ASSERT_EQ(profile_management_counter().user_profile_added_count(), 1u);
  ASSERT_EQ(profile_management_counter().user_profile_destroyed_count(), 0u);

  ASSERT_TRUE(ProfilePicker::IsOpen());
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 0u);
  std::vector<ProfileAttributesEntry*> entries =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetAllProfilesAttributes();
  ASSERT_GE(entries.size(), 1u);
  ProfileAttributesEntry* entry = entries[0];
  ASSERT_TRUE(entry);
  ASSERT_EQ(base::UTF16ToUTF8(entry->GetUserName()), kConsumerEmail);
  ASSERT_TRUE(entry->IsSigninRequired());

  // Opening the locked profile should now trigger the reauth.
  OpenProfileFromPicker(entry->GetPath(), false);
  WaitForLoadStop(GetChromeReauthURL(kConsumerEmail));

  Profile* reloaded_profile =
      g_browser_process->profile_manager()->GetProfileByPath(entry->GetPath());
  ASSERT_TRUE(reloaded_profile);
  // Given that the profile is now locked, on the latest initialization, the
  // extensions should also be blocked.
  EXPECT_TRUE(extensions::ExtensionRegistrar::Get(reloaded_profile)
                  ->block_extensions());

  // Simulate a successful reauth with the existing email.
  BrowserAddedWaiter browser_waiter(1u, BrowserAddedWaiter::ReturnMode::kNew);
  SimulateSuccesfulSignin(
      IdentityManagerFactory::GetForProfile(reloaded_profile), kConsumerEmail);

  // A new browser should open and the profile should now be unlocked again.
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  EXPECT_TRUE(new_browser);
  EXPECT_EQ(new_browser->GetProfile(), reloaded_profile);
  EXPECT_FALSE(entry->IsSigninRequired());
  EXPECT_FALSE(extensions::ExtensionRegistrar::Get(reloaded_profile)
                   ->block_extensions());

  histogram_tester()->ExpectUniqueSample(
      kReauthResultHistogramName, ProfilePickerReauthResult::kSuccess, 1);
}

IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTest,
                       ForceSigninReauthInGlicModeShowsErrorDialog) {
  size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ASSERT_EQ(initial_browser_count, 0u);

  const std::vector<Profile*> profiles =
      g_browser_process->profile_manager()->GetLoadedProfiles();
  ASSERT_GE(profiles.size(), 1u);
  Profile* profile = profiles[0];
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile->GetPath());

  ASSERT_TRUE(entry->IsSigninRequired());

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);

  const std::string email("test@managedchrome.com");
  signin::MakePrimaryAccountAvailable(identity_manager, email,
                                      signin::ConsentLevel::kSignin);
  // Only glic eligible profiles are shown in the Glic version of the picker.
  entry->SetIsGlicEligible(true);

  CoreAccountId primary_account =
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  ASSERT_FALSE(primary_account.empty());

  // Simulate an invalid account.
  signin::SetInvalidRefreshTokenForPrimaryAccount(identity_manager);

  // Ensure picker is closed and open the picker in the Glic Version.
  ProfilePicker::Hide();
  base::MockCallback<base::OnceCallback<void(Profile*)>> mock_callback;
  ProfilePicker::Show(
      ProfilePicker::Params::ForGlicManager(mock_callback.Get()));
  WaitForPickerClosedAndReopenedImmediately();

  EXPECT_CALL(mock_callback, Run(_)).Times(0);
  ASSERT_TRUE(ProfilePicker::IsOpen());
  WaitForLoadStop(GURL("chrome://profile-picker"));
  ASSERT_FALSE(IsSigninErrorDialogShown(web_contents()));

  // Attempt to open the locked profile that can be reauthed.
  OpenProfileFromPicker(entry->GetPath(), false);

  // Profile remains locked and an error message is displayed as Glic does not
  // support the reauth step.
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_TRUE(IsSigninErrorDialogShown(web_contents()));
  // Check error dialog content.
  ForceSigninUIError::UiTexts errors =
      ForceSigninUIError::ReauthNotSupportedByGlicFlow().GetErrorTexts();
  EXPECT_EQ(GetSigninErrorDialogTitleText(web_contents()), errors.first);
  EXPECT_EQ(GetSigninErrorDialogBodyText(web_contents()), errors.second);
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            initial_browser_count);
  EXPECT_TRUE(entry->IsSigninRequired());

  testing::Mock::VerifyAndClearExpectations(&mock_callback);
  EXPECT_CALL(mock_callback, Run(nullptr)).Times(1);
  ProfilePicker::Hide();
  WaitForPickerClosed();
}

IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTest,
                       ForceSigninReauthWithAnotherAccount) {
  size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ASSERT_EQ(initial_browser_count, 0u);

  const std::vector<Profile*> profiles =
      g_browser_process->profile_manager()->GetLoadedProfiles();
  ASSERT_GE(profiles.size(), 1u);
  Profile* profile = profiles[0];
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile->GetPath());

  ASSERT_TRUE(entry->IsSigninRequired());
  ASSERT_TRUE(ProfilePicker::IsOpen());
  WaitForLoadStop(GURL("chrome://profile-picker"));
  ASSERT_FALSE(IsSigninErrorDialogShown(web_contents()));

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);

  const std::string email("test@gmail.com");
  signin::MakePrimaryAccountAvailable(identity_manager, email,
                                      signin::ConsentLevel::kSignin);

  ASSERT_TRUE(entry->GetSigninState() ==
              SigninState::kSignedInWithUnconsentedPrimaryAccount);
  ASSERT_TRUE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Simulate an invalid account.
  signin::SetInvalidRefreshTokenForPrimaryAccount(identity_manager);

  // Opening the locked profile from the profile picker should trigger the
  // reauth.
  OpenProfileFromPicker(entry->GetPath(), false);
  WaitForLoadStop(GetChromeReauthURL(email));

  // Simulate a successful sign in with another email address.
  const std::string different_email("test2@gmail.com");
  ASSERT_NE(email, different_email);
  SimulateSuccesfulSignin(identity_manager, different_email);

  // Expect the profile picker to be opened instead of a browser, and the
  // profile to be still locked.
  WaitForLoadStop(GURL("chrome://profile-picker"));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_TRUE(IsSigninErrorDialogShown(web_contents()));
  // Check error dialog content.
  ForceSigninUIError::UiTexts errors =
      ForceSigninUIError::ReauthWrongAccount(email).GetErrorTexts();
  EXPECT_EQ(GetSigninErrorDialogTitleText(web_contents()), errors.first);
  EXPECT_EQ(GetSigninErrorDialogBodyText(web_contents()), errors.second);
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            initial_browser_count);
  EXPECT_TRUE(entry->IsSigninRequired());
  histogram_tester()->ExpectUniqueSample(
      kReauthResultHistogramName, ProfilePickerReauthResult::kErrorUsedNewEmail,
      1);

  // Expect that the system displays an error dialog that offers a visible
  // reauth button .
  EXPECT_TRUE(ClickSigninErrorDialogReauthButton(web_contents()));
  EXPECT_FALSE(IsSigninErrorDialogShown(web_contents()));
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            initial_browser_count);
}

// Test in two parts:
// - Preparing the profile for reauth (Sign in, invalidate token).
// - Attempt to open the profile from picker (Reauth).
IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTest,
                       PRE_ForceSigninReauthNavigateBackShouldAbort) {
  const std::vector<Profile*> profiles =
      g_browser_process->profile_manager()->GetLoadedProfiles();
  ASSERT_GE(profiles.size(), 1u);
  Profile* profile = profiles[0];
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile->GetPath());

  ASSERT_TRUE(entry->IsSigninRequired());
  ASSERT_TRUE(ProfilePicker::IsOpen());

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);

  const std::string email("test@gmail.com");
  signin::MakePrimaryAccountAvailable(identity_manager, email,
                                      signin::ConsentLevel::kSignin);

  CoreAccountId primary_account =
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  ASSERT_FALSE(primary_account.empty());

  // Simulate an invalid account.
  signin::SetInvalidRefreshTokenForPrimaryAccount(identity_manager);

  // Simulate a profile reload/session restart.
}

IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTest,
                       ForceSigninReauthNavigateBackShouldAbort) {
  // Profile is locked and can be reauthed.
  size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ASSERT_EQ(initial_browser_count, 0u);
  const std::string email("test@gmail.com");
  ASSERT_TRUE(ProfilePicker::IsOpen());
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 0u);
  std::vector<ProfileAttributesEntry*> entries =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetAllProfilesAttributes();
  ASSERT_GE(entries.size(), 1u);
  ProfileAttributesEntry* entry = entries[0];
  ASSERT_TRUE(entry);
  ASSERT_EQ(base::UTF16ToUTF8(entry->GetUserName()), email);
  ASSERT_TRUE(entry->IsSigninRequired());

  // Expect the profile picker to be opened since it was the last step before
  // reauth, toolbar sign-in buttons should be visible, and the profile to be
  // still locked.
  OpenProfileFromPicker(entry->GetPath(), false);
  WaitForLoadStop(GetChromeReauthURL(email));
  EXPECT_TRUE(AreNativeToolbarSigninButtonsVisible());

  // Simulate a redirect within the reauth page (requesting a password for
  // example), the actual URL is not important for the testing purposes.
  GURL redirect_url("https://www.google.com/");
  web_contents()->GetController().LoadURL(redirect_url, content::Referrer(),
                                          ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                                          std::string());
  WaitForLoadStop(redirect_url);

  // Simulate a back navigation within the reauth redirect.
  SimulateNavigateBack();

  // Expect it to take us back to the initial reauth page.
  WaitForLoadStop(GetChromeReauthURL(email));

  // Simulate a back navigation within the reauth page.
  SimulateNavigateBack();

  // Expect the profile picker to be opened since it was the last step before
  // reauth, the back button should be hidden, and the profile to be still
  // locked.
  WaitForLoadStop(GURL("chrome://profile-picker"));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_FALSE(AreNativeToolbarSigninButtonsVisible());
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            initial_browser_count);
  EXPECT_TRUE(entry->IsSigninRequired());
}

IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTest,
                       ForceSigninLaunchInactiveDefaultProfile) {
  size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ASSERT_EQ(initial_browser_count, 0u);

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  const std::vector<Profile*> profiles = profile_manager->GetLoadedProfiles();
  ASSERT_GE(profiles.size(), 1u);
  Profile* default_profile = profiles[0];
  ProfileAttributesEntry* default_profile_entry =
      profile_manager->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(default_profile->GetPath());

  ASSERT_TRUE(ProfilePicker::IsOpen());
  // Make sure that this is the default profile. Also this profile is not yet
  // active/used which makes a valid candidate to sign in.
  ASSERT_EQ(default_profile_entry->GetPath(),
            profiles::GetDefaultProfileDir(profile_manager->user_data_dir()));
  ASSERT_EQ(default_profile_entry->GetActiveTime(), base::Time());
  ASSERT_TRUE(default_profile_entry->IsSigninRequired());

  // Opening the default profile for the first time is allowed, it is expected
  // to open the sign in screen.
  OpenProfileFromPicker(default_profile_entry->GetPath(), false);
  WaitForLoadStop(GetSigninChromeSyncDiceUrl());

  // Finish the signin that was started from opening the default profile.
  FinishDiceSignIn(default_profile, "joe.consumer@gmail.com", "Joe");

  WaitForLoadStop(GetHistorySyncOptinURL());

  // Simulate closing the UI with "No, thanks".
  BrowserAddedWaiter browser_waiter(initial_browser_count + 1u,
                                    BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();

  // A browser should open and the profile should now be unlocked.
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  EXPECT_TRUE(new_browser);
  EXPECT_EQ(new_browser->GetProfile(), default_profile);
  EXPECT_FALSE(default_profile_entry->IsSigninRequired());

  // Default profile is now active.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return default_profile_entry->GetActiveTime() != base::Time();
  }));
}

// Regression test for crbug.com/360733721.
IN_PROC_BROWSER_TEST_F(
    ForceSigninProfilePickerCreationFlowBrowserTest,
    ForceSigninWithPatternMatchingShouldFailSigninWithWrongPatternEmail) {
  // Set the username pattern restriction.
  PrefService* local_state = g_browser_process->local_state();
  local_state->SetString(prefs::kGoogleServicesUsernamePattern, "*.google.com");

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  size_t initial_number_of_profiles = profile_manager->GetNumberOfProfiles();

  ASSERT_TRUE(ProfilePicker::IsOpen());

  GURL initial_picker_url =
      ProfilePicker::GetWebViewForTesting()->GetWebContents()->GetURL();

  // Start the signin process.
  Profile* profile_being_created = StartDiceSignIn(true);
  // Profile will be destroyed at the end of the flow.
  ProfileDestructionWaiter destruction_waiter(profile_being_created);
  // During signin process a new profile is created.
  EXPECT_EQ(profile_manager->GetNumberOfProfiles(),
            initial_number_of_profiles + 1u);

  // Make sure that the ProfilePicker navigated.
  EXPECT_NE(initial_picker_url,
            ProfilePicker::GetWebViewForTesting()->GetWebContents()->GetURL());

  const std::string email = "joe.consumer@gmail.com";
  // Verify that pattern does not match.
  ASSERT_FALSE(signin::IsUsernameAllowedByPatternFromPrefs(local_state, email));

  // Signing in with a profile that does not match the pattern should stop the
  // profile creation flow without setting a primary account.
  FinishDiceSignIn(profile_being_created, email, "Joe", kNoHostedDomainFound,
                   /*is_supervised_profile=*/false,
                   /*should_have_primary_account=*/false);

  // Returning to the profile picker main page.
  WaitForLoadStop(GURL("chrome://profile-picker"));
  // Created profile is destroyed.
  destruction_waiter.Wait();
  EXPECT_EQ(profile_manager->GetNumberOfProfiles(), initial_number_of_profiles);
  EXPECT_TRUE(IsSigninErrorDialogShown(web_contents()));
  EXPECT_TRUE((web_contents()));
  // Check error dialog content.
  ForceSigninUIError::UiTexts errors =
      ForceSigninUIError::SigninPatternNotMatching(email).GetErrorTexts();
  EXPECT_EQ(GetSigninErrorDialogTitleText(web_contents()), errors.first);
  EXPECT_EQ(GetSigninErrorDialogBodyText(web_contents()), errors.second);
}

class ForceSigninProfilePickerCreationFlowBrowserTestWithPRE
    : public ForceSigninProfilePickerCreationFlowBrowserTest {
 public:
  ForceSigninProfilePickerCreationFlowBrowserTestWithPRE()
      : ForceSigninProfilePickerCreationFlowBrowserTest(
            /*force_signin_enabled=*/!content::IsPreTest()) {}
};

IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTestWithPRE,
                       PRE_SignedOutProfileCannotBeOpened) {
  ASSERT_FALSE(signin_util::IsForceSigninEnabled());

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  // Only default profile exists.
  ASSERT_EQ(1u, profile_manager->GetNumberOfProfiles());

  // Activate this profile then close the session.
  Profile* profile = profile_manager->GetLoadedProfiles()[0];
  CreateBrowser(profile);
  ASSERT_FALSE(
      IdentityManagerFactory::GetForProfile(profile)->HasPrimaryAccount(
          signin::ConsentLevel::kSignin));
}

IN_PROC_BROWSER_TEST_F(ForceSigninProfilePickerCreationFlowBrowserTestWithPRE,
                       SignedOutProfileCannotBeOpened) {
  ASSERT_TRUE(signin_util::IsForceSigninEnabled());

  size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ASSERT_EQ(0u, initial_browser_count);

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  std::vector<ProfileAttributesEntry*> entries =
      profile_manager->GetProfileAttributesStorage().GetAllProfilesAttributes();
  ASSERT_EQ(1u, entries.size());
  // Use the same (only) profile as in PRE.
  ProfileAttributesEntry* existing_entry = entries[0];

  // Profile has been used and is now locked.
  ASSERT_NE(existing_entry->GetActiveTime(), base::Time());
  ASSERT_TRUE(existing_entry->IsSigninRequired());
  ASSERT_EQ(existing_entry->GetSigninState(), SigninState::kNotSignedIn);

  WaitForLoadStop(GURL("chrome://profile-picker"));
  ASSERT_TRUE(ProfilePicker::IsOpen());
  ASSERT_FALSE(IsSigninErrorDialogShown(web_contents()));

  // Attempting to open this profile, profile was previously active and not
  // signed in.
  OpenProfileFromPicker(existing_entry->GetPath(), false);

  // Should not succeed.
  EXPECT_EQ(initial_browser_count,
            GlobalBrowserCollection::GetInstance()->GetSize());
  // Error dialog is shown on top of the ProfilePicker.
  EXPECT_TRUE(IsSigninErrorDialogShown(web_contents()));
  // Check error dialog content.
  ForceSigninUIError::UiTexts errors =
      ForceSigninUIError::ReauthNotAllowed().GetErrorTexts();
  EXPECT_EQ(GetSigninErrorDialogTitleText(web_contents()), errors.first);
  EXPECT_EQ(GetSigninErrorDialogBodyText(web_contents()), errors.second);
  // Profile is still locked.
  EXPECT_TRUE(existing_entry->IsSigninRequired());
}

#endif  // !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_CHROMEOS)

// Regression test for crbug.com/580195900: when an unloaded locked profile has
// cached sign-in attributes in `ProfileAttributesStorage`, but loading the
// profile clears its primary account (for example due to
// `RestrictSigninToPattern`), `OnProfileLoadedForSwitchToReauth` must not
// construct `ProfilePickerReauthProvider` with an empty GAIA ID and should
// display the `ReauthNotAllowed` error dialog instead.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       LockedProfilePrimaryAccountClearedOnLoad) {
  size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ASSERT_EQ(1u, initial_browser_count);

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath locked_profile_path =
      profile_manager->GenerateNextProfileDirectoryPath();
  Profile* locked_profile = &profiles::testing::CreateProfileSync(
      profile_manager, locked_profile_path);
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(locked_profile),
      "joe.consumer@gmail.com", signin::ConsentLevel::kSignin);

  // Open and close a browser for `locked_profile` so it has a non-null active
  // time and is unloaded from memory while retaining its
  // `ProfileAttributesEntry`.
  ProfileDestructionWaiter profile_destruction_waiter(locked_profile);
  BrowserWindowInterface* extra_browser = CreateBrowser(locked_profile);
  CloseBrowserSynchronously(extra_browser);
  profile_destruction_waiter.Wait();
  locked_profile = nullptr;
  ASSERT_EQ(nullptr, profile_manager->GetProfileByPath(locked_profile_path));

  ProfileAttributesEntry* entry =
      profile_manager->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(locked_profile_path);
  ASSERT_TRUE(entry);
  ASSERT_FALSE(entry->GetActiveTime().is_null());
  ASSERT_FALSE(entry->GetGAIAId().empty());
  ASSERT_EQ(entry->GetSigninState(),
            SigninState::kSignedInWithUnconsentedPrimaryAccount);

  // Enable ForceSignin, lock the unloaded profile, and restrict allowed
  // usernames so `AccountsPolicyManager` clears the primary account when
  // `LoadProfileByPath()` initializes the profile.
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  entry->LockForceSigninProfile(true);
  g_browser_process->local_state()->SetString(
      prefs::kGoogleServicesUsernamePattern, "*@corp.com");

  ShowPickerAndWait(/*start_on_management_page=*/true);
  ASSERT_TRUE(ProfilePicker::IsOpen());
  ASSERT_FALSE(IsSigninErrorDialogShown(web_contents()));

  OpenProfileFromPicker(locked_profile_path, /*open_edit_profile=*/false);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsSigninErrorDialogShown(web_contents()); }));
  EXPECT_TRUE(entry->GetGAIAId().empty());
  EXPECT_EQ(entry->GetSigninState(), SigninState::kNotSignedIn);
  EXPECT_TRUE(entry->IsSigninRequired());
  EXPECT_EQ(initial_browser_count,
            GlobalBrowserCollection::GetInstance()->GetSize());

  ForceSigninUIError::UiTexts expected_errors =
      ForceSigninUIError::ReauthNotAllowed().GetErrorTexts();
  EXPECT_EQ(GetSigninErrorDialogTitleText(web_contents()),
            expected_errors.first);
  EXPECT_EQ(GetSigninErrorDialogBodyText(web_contents()),
            expected_errors.second);
}

// Regression test for crbug.com/577950735.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       DuplicateSwitchToReauthIgnored) {
  // Ensure `ForceSigninVerifier` sees an online connection even in network-
  // isolated test environments so it immediately evaluates the invalid token.
  content::NetworkConnectionChangeSimulator().SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_ETHERNET);
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  constexpr char kEmail[] = "joe.consumer@gmail.com";

  base::FilePath locked_path = CreateNewProfileWithoutBrowser();
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  Profile* locked_profile = profile_manager->GetProfileByPath(locked_path);
  ASSERT_NE(locked_profile, nullptr);
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(locked_profile);
  signin::MakePrimaryAccountAvailable(identity_manager, kEmail,
                                      signin::ConsentLevel::kSignin);
  signin::SetInvalidRefreshTokenForPrimaryAccount(identity_manager);

  ProfileAttributesEntry* entry =
      profile_manager->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(locked_path);
  ASSERT_NE(entry, nullptr);
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  entry->LockForceSigninProfile(true);
  ASSERT_TRUE(entry->IsSigninRequired());

  ShowPickerAndWait(/*start_on_management_page=*/true);
  ASSERT_TRUE(ProfilePicker::IsOpen());

  ProfilePickerFlowDelegate* delegate = flow_delegate();
  ASSERT_NE(delegate, nullptr);

  // Cancelling sign-in while on the main picker step is ignored.
  delegate->CancelSignInFlow();
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(GURL(chrome::kChromeUIProfilePickerUrl),
            web_contents()->GetLastCommittedURL());

  base::MockCallback<base::OnceCallback<void(bool)>> first_callback;
  base::MockCallback<base::OnceCallback<void(const ForceSigninUIError&)>>
      first_error_callback;
  EXPECT_CALL(first_callback, Run(true));
  EXPECT_CALL(first_error_callback, Run).Times(0);

  base::MockCallback<base::OnceCallback<void(bool)>>
      duplicate_during_load_callback;
  base::MockCallback<base::OnceCallback<void(const ForceSigninUIError&)>>
      duplicate_during_load_error_callback;
  EXPECT_CALL(duplicate_during_load_callback, Run).Times(0);
  EXPECT_CALL(duplicate_during_load_error_callback, Run).Times(0);

  delegate->SwitchToReauth(locked_profile, first_callback.Get(),
                           first_error_callback.Get());
  // A duplicate call while the first reauth switch is in progress is ignored.
  delegate->SwitchToReauth(locked_profile, duplicate_during_load_callback.Get(),
                           duplicate_during_load_error_callback.Get());

  WaitForLoadStop(GetChromeReauthURL(kEmail));

  // A duplicate call after the reauth screen is shown is also ignored.
  base::MockCallback<base::OnceCallback<void(bool)>>
      duplicate_after_load_callback;
  base::MockCallback<base::OnceCallback<void(const ForceSigninUIError&)>>
      duplicate_after_load_error_callback;
  EXPECT_CALL(duplicate_after_load_callback, Run).Times(0);
  EXPECT_CALL(duplicate_after_load_error_callback, Run).Times(0);
  delegate->SwitchToReauth(locked_profile, duplicate_after_load_callback.Get(),
                           duplicate_after_load_error_callback.Get());

  // Cancelling sign-in while on the reauth step is also ignored.
  delegate->CancelSignInFlow();
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(GetChromeReauthURL(kEmail), web_contents()->GetLastCommittedURL());
}

// Regression test for crbug.com/577950735.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       SwitchToSignedOutIgnoredDuringSignIn) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  StartDiceSignIn();

  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  const size_t profile_count_during_signin = storage.GetNumberOfProfiles();

  // Triggering signed-out creation while on the account selection step should
  // be ignored without creating a temporary ephemeral profile.
  ProfilePickerFlowDelegate* delegate = flow_delegate();
  ASSERT_NE(delegate, nullptr);
  delegate->SwitchToSignedOutPostIdentityFlow(std::nullopt);

  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(GetSigninChromeSyncDiceUrl(),
            web_contents()->GetLastCommittedURL());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(profile_count_during_signin, storage.GetNumberOfProfiles());
}

// Regression test for crbug.com/577950735.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       SignedOutProfileDeletedIfStepChangesDuringCreation) {
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
  ASSERT_EQ(g_browser_process->profile_manager()->GetNumberOfProfiles(), 1u);
  ShowPickerAndWait();

  ProfileDeletionObserver deletion_observer;
  // Starts async local profile creation, then immediately transitions off
  // `Step::kProfilePicker` before `OnLocalProfileInitialized()` runs.
  ProfilePickerFlowDelegate* delegate =
      ProfilePickerFlowDelegate::FromWebContentsForTesting(web_contents());
  ASSERT_NE(delegate, nullptr);
  delegate->SwitchToSignedOutPostIdentityFlow(std::nullopt);

  base::MockCallback<base::OnceCallback<void(bool)>> switch_finished_callback;
  EXPECT_CALL(switch_finished_callback, Run(true));
  delegate->SwitchToSignIn(kProfileColor, switch_finished_callback.Get());

  // The aborted signed-out ephemeral profile must be deleted while the sign-in
  // flow finishes loading normally.
  deletion_observer.Wait();
  WaitForLoadStop(GetSigninChromeSyncDiceUrl());

  ASSERT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            GetSigninChromeSyncDiceUrl());
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
  EXPECT_EQ(g_browser_process->profile_manager()->GetNumberOfProfiles(), 2u);
}

// Regression test for crbug.com/40802113.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateSignedInProfileWithSyncEncryptionKeys) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  StartDiceSignIn();

  // It would be nicer to verify that HasEncryptionKeysApiForTesting()
  // returns true but this isn't possible because the sigin page returns an
  // error, without setting up a fake HTTP server.
  EXPECT_NE(
      TrustedVaultEncryptionKeysTabHelper::FromWebContents(web_contents()),
      nullptr);
}

// Regression test for crbug.com/40176394.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateSignedInProfileAfterCancellingFirstAttempt) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in history sync optin screen getting displayed.
  Profile* profile_to_cancel = SignInForNewProfile(
      GetHistorySyncOptinURL(), "joe.consumer@gmail.com", "Joe");

  // Close the flow with the [X] button.
  ProfileDeletionObserver observer;
  base::FilePath canceled_path = profile_to_cancel->GetPath();
  widget()->CloseWithReason(views::Widget::ClosedReason::kCloseButtonClicked);
  WaitForPickerClosed();
  observer.Wait();

  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  // The canceled profile got marked for deletion.
  ASSERT_EQ(storage.GetProfileAttributesWithPath(canceled_path), nullptr);

  // Restart the flow again. As the flow for `profile_to_cancel` got aborted,
  // it's disregarded. Instead of the profile switch screen, the normal history
  // sync opt-in screen should appear.
  Profile* profile_being_created = SignInForNewProfile(
      GetHistorySyncOptinURL(), "joe.consumer@gmail.com", "Joe");
  EXPECT_NE(canceled_path, profile_being_created->GetPath());

  // Simulate theme sync starting but receiving a default theme from the server.
  // This is done as early as possible to avoid timeout.
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_being_created);
  EXPECT_EQ(theme_service->GetUserColor(), std::nullopt);
  theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  // Simulate closing the UI with "No, thanks".
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());

  // Check expectations when the profile creation flow is done.
  WaitForPickerClosed();

  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(entry->IsEphemeral());
  EXPECT_EQ(entry->GetLocalProfileName(), u"Joe");

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_being_created);
  EXPECT_FALSE(entry->IsAuthenticated());
  EXPECT_FALSE(sync_service->HasSyncConsent());
  EXPECT_EQ(
      ThemeServiceFactory::GetForProfile(profile_being_created)->GetUserColor(),
      kProfileColor);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CancelWhileSigningIn) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  Profile* profile_to_cancel = StartDiceSignIn();
  base::FilePath profile_to_cancel_path = profile_to_cancel->GetPath();

  // Close the flow with the [X] button.
  ProfileDeletionObserver observer;
  widget()->CloseWithReason(views::Widget::ClosedReason::kCloseButtonClicked);
  WaitForPickerClosed();
  observer.Wait();

  // The profile entry is deleted.
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_to_cancel_path);
  EXPECT_EQ(entry, nullptr);
}

// Regression test for crbug.com/40810381.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CancelWhileSigningInBeforeProfileCreated) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuAddNewProfile));
  // Wait until webUI is fully initialized.
  WaitForLoadStop(GURL("chrome://profile-picker/new-profile"));

  // Simulate a click on the signin button.
  ProfilePickerFlowDelegate* delegate = flow_delegate();
  ASSERT_NE(delegate, nullptr);
  base::MockCallback<base::OnceCallback<void(bool)>> switch_finished_callback;
  EXPECT_CALL(switch_finished_callback, Run).Times(0);
  delegate->SwitchToSignIn(kProfileColor, switch_finished_callback.Get());

  // Close the flow immediately with the [X] button before
  // `switch_finished_callback` gets called (and before the respective profile
  // gets created).
  widget()->CloseWithReason(views::Widget::ClosedReason::kCloseButtonClicked);
  // The flow should not crash.
  WaitForPickerClosed();
}

// Regression test for crbug.com/577950735.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       DuplicateSwitchToSignInIgnored) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_EQ(1u, g_browser_process->profile_manager()->GetNumberOfProfiles());
  ShowPickerAndWait();

  ProfilePickerFlowDelegate* delegate = flow_delegate();
  ASSERT_NE(delegate, nullptr);

  base::MockCallback<base::OnceCallback<void(bool)>> first_callback;
  EXPECT_CALL(first_callback, Run(true));
  delegate->SwitchToSignIn(kProfileColor, first_callback.Get());

  // Duplicate requests while `Step::kAccountSelection` is initializing the new
  // profile or after the sign-in screen has loaded are ignored.
  base::MockCallback<base::OnceCallback<void(bool)>> duplicate_callback;
  EXPECT_CALL(duplicate_callback, Run).Times(0);
  delegate->SwitchToSignIn(kProfileColor, duplicate_callback.Get());

  WaitForLoadStop(GetSigninChromeSyncDiceUrl());
  delegate->SwitchToSignIn(kProfileColor, duplicate_callback.Get());

  EXPECT_EQ(2u, g_browser_process->profile_manager()->GetNumberOfProfiles());
  EXPECT_EQ(GetSigninChromeSyncDiceUrl(),
            web_contents()->GetLastCommittedURL());
}

// Regression test for crbug.com/582877335.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       ClassicOnlyWebUiMessagesIgnoredOnOmniboxEverywhereFlow) {
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
  ASSERT_EQ(g_browser_process->profile_manager()->GetNumberOfProfiles(), 1u);

  ProfilePicker::Show(
      ProfilePicker::Params::ForOmniboxEverywhere(base::DoNothing()));
  WaitForLoadStop(GURL("chrome://profile-picker/"));
  ASSERT_TRUE(ProfilePicker::IsOpen());
  ASSERT_NE(
      ProfilePickerFlowDelegate::FromWebContentsForTesting(web_contents()),
      nullptr);

  // Classic-only WebUI actions must remain inert in the Omnibox Everywhere
  // flow without crashing or creating a new profile.
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "chrome.send('selectNewAccount', [null]);"));
  ASSERT_TRUE(content::ExecJs(
      web_contents(), "chrome.send('continueWithoutAccount', [null]);"));
  ASSERT_TRUE(
      content::ExecJs(web_contents(), "chrome.send('cancelProfileSwitch');"));
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      content::JsReplace("chrome.send('confirmProfileSwitch', [$1]);",
                         browser()->GetProfile()->GetPath().AsUTF8Unsafe())));

  ASSERT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            GURL("chrome://profile-picker/"));
  EXPECT_EQ(g_browser_process->profile_manager()->GetNumberOfProfiles(), 1u);
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
}

// Regression test for crbug.com/582877335.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       ClassicOnlyWebUiMessagesIgnoredOnGlicFlow) {
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
  ASSERT_EQ(g_browser_process->profile_manager()->GetNumberOfProfiles(), 1u);

  ProfilePicker::Show(ProfilePicker::Params::ForGlicManager(base::DoNothing()));
  WaitForLoadStop(GURL("chrome://profile-picker/"));
  ASSERT_TRUE(ProfilePicker::IsOpen());
  ASSERT_NE(
      ProfilePickerFlowDelegate::FromWebContentsForTesting(web_contents()),
      nullptr);

  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "chrome.send('selectNewAccount', [null]);"));
  ASSERT_TRUE(content::ExecJs(
      web_contents(), "chrome.send('continueWithoutAccount', [null]);"));
  ASSERT_TRUE(
      content::ExecJs(web_contents(), "chrome.send('cancelProfileSwitch');"));
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      content::JsReplace("chrome.send('confirmProfileSwitch', [$1]);",
                         browser()->GetProfile()->GetPath().AsUTF8Unsafe())));

  ASSERT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            GURL("chrome://profile-picker/"));
  EXPECT_EQ(g_browser_process->profile_manager()->GetNumberOfProfiles(), 1u);
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
}

// Regression test for crbug.com/582877335.
IN_PROC_BROWSER_TEST_F(
    ProfilePickerCreationFlowBrowserTest,
    UnboundSystemProfileWebContentsDoesNotDriveOpenPickerWindow) {
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
  ASSERT_EQ(g_browser_process->profile_manager()->GetNumberOfProfiles(), 1u);

  // Open the real picker window.
  ShowPickerAndWait(/*start_on_management_page=*/true);
  ASSERT_TRUE(ProfilePicker::IsOpen());
  ASSERT_NE(
      ProfilePickerFlowDelegate::FromWebContentsForTesting(web_contents()),
      nullptr);

  // Also load `chrome://profile-picker` in a separate, unbound system-profile
  // `WebContents`.
  std::unique_ptr<content::WebContents> unbound_contents =
      content::WebContents::Create(content::WebContents::CreateParams(
          web_contents()->GetBrowserContext()));
  content::NavigationController::LoadURLParams load_params{
      GURL(chrome::kChromeUIProfilePickerUrl)};
  unbound_contents->GetController().LoadURLWithParams(load_params);
  ASSERT_TRUE(content::WaitForLoadStop(unbound_contents.get()));
  ASSERT_EQ(unbound_contents->GetLastCommittedURL(),
            GURL(chrome::kChromeUIProfilePickerUrl));
  ASSERT_EQ(ProfilePickerFlowDelegate::FromWebContentsForTesting(
                unbound_contents.get()),
            nullptr);

  // Flow actions sent from the unbound `WebContents` must not drive the open
  // picker window.
  ASSERT_TRUE(content::ExecJs(unbound_contents.get(),
                              "chrome.send('selectNewAccount', [null]);"));
  ASSERT_TRUE(
      content::ExecJs(unbound_contents.get(),
                      "chrome.send('continueWithoutAccount', [null]);"));

  ASSERT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_EQ(g_browser_process->profile_manager()->GetNumberOfProfiles(), 1u);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       PRE_CancelWhileSigningInWithNoOtherWindow) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  Profile* profile_to_cancel = StartDiceSignIn();
  base::FilePath profile_to_cancel_path = profile_to_cancel->GetPath();

  // First close all browser windows to make sure Chrome quits when closing the
  // flow.
  CloseBrowserSynchronously(browser());
  ASSERT_EQ(0u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the flow with the [X] button.
  widget()->CloseWithReason(views::Widget::ClosedReason::kCloseButtonClicked);
  WaitForPickerClosed();

  // The profile entry is not yet deleted when Chrome is shutting down, but it
  // will be deleted at next startup since it is an ephemeral profile.
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_to_cancel_path);
  EXPECT_NE(entry, nullptr);
  EXPECT_TRUE(entry->IsEphemeral());
  ASSERT_EQ(2u, g_browser_process->profile_manager()
                    ->GetProfileAttributesStorage()
                    .GetNumberOfProfiles());

  // Still no browser window is open.
  EXPECT_EQ(0u, GlobalBrowserCollection::GetInstance()->GetSize());
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CancelWhileSigningInWithNoOtherWindow) {
  // There is only one profile left.
  ASSERT_EQ(1u, g_browser_process->profile_manager()
                    ->GetProfileAttributesStorage()
                    .GetNumberOfProfiles());
}

// Tests dice-specific logic for keeping track of the new profile color.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateSignedInProfileDiceReenter) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  Profile* profile_being_created = StartDiceSignIn();
  EXPECT_TRUE(AreNativeToolbarSigninButtonsVisible());

  // Navigate back from the sign in step.
  SimulateNavigateBack();
  EXPECT_FALSE(AreNativeToolbarSigninButtonsVisible());

  // Simulate the sign-in screen get re-entered with a different color
  // (configured on the local profile screen).
  const SkColor kDifferentProfileColor = SK_ColorBLUE;
  ProfilePickerFlowDelegate* delegate = flow_delegate();
  ASSERT_NE(delegate, nullptr);
  base::MockCallback<base::OnceCallback<void(bool)>> switch_finished_callback;
  EXPECT_CALL(switch_finished_callback, Run(true));
  delegate->SwitchToSignIn(kDifferentProfileColor,
                           switch_finished_callback.Get());

  // Simulate a successful Gaia sign-in.
  FinishDiceSignIn(profile_being_created, "joe.consumer@gmail.com", "Joe");

  // Wait for the sign-in to propagate to the flow, resulting in history sync
  // optin screen getting displayed.
  WaitForLoadStop(GetHistorySyncOptinURL());

  // Simulate theme sync starting but receiving a default theme from the server.
  // This is done as early as possible to avoid timeout.
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_being_created);
  EXPECT_EQ(theme_service->GetUserColor(), std::nullopt);
  theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  // Simulate closing the UI with "No, thanks".
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());

  // Check expectations when the profile creation flow is done.
  WaitForPickerClosed();

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(entry->IsEphemeral());
  EXPECT_EQ(entry->GetLocalProfileName(), u"Joe");

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_being_created);
  EXPECT_FALSE(entry->IsAuthenticated());
  EXPECT_FALSE(sync_service->HasSyncConsent());
  EXPECT_EQ(
      ThemeServiceFactory::GetForProfile(profile_being_created)->GetUserColor(),
      kDifferentProfileColor);
}

// The following tests rely on dice specific logic.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateSignedInProfileOpenLink) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  StartDiceSignIn();

  // Simulate clicking on a link that opens in a new window.
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  const GURL kURL("https://foo.google.com");
  EXPECT_TRUE(ExecJs(web_contents(),
                     "var link = document.createElement('a');"
                     "link.href = '" +
                         kURL.spec() +
                         "';"
                         "link.target = '_blank';"
                         "document.body.appendChild(link);"
                         "link.click();"));
  // A new pppup browser is displayed (with the specified URL).
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  EXPECT_EQ(new_browser->GetType(), BrowserWindowInterface::Type::TYPE_POPUP);
  WaitForBrowserUrl(kURL,
                    new_browser->GetTabStripModel()->GetActiveWebContents());
}

// Regression test for crbug.com/40772584.
// TODO(crbug.com/40772284): Re-implement the test bases on the final fix.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateSignedInProfileSecurityInterstitials) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  StartDiceSignIn();

  // Simulate clicking on the settings link in a security interstitial (that
  // appears in the sign-in flow e.g. due to broken internet connection).
  security_interstitials::ChromeSettingsPageHelper::
      CreateChromeSettingsPageHelper()
          ->OpenEnhancedProtectionSettings(web_contents());
  // Nothing happens, the browser should not crash.
  base::RunLoop().RunUntilIdle();
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateSignedInProfileExtendedInfoTimeout) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  Profile* profile_being_created = StartDiceSignIn();

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_being_created);

  // Make it work without waiting for a long delay.
  auto timeout_override =
      ProfileNameResolver::CreateScopedInfoFetchTimeoutOverrideForTesting(
          base::Milliseconds(10));

  // Add an account - simulate a successful Gaia sign-in.
  AccountInfo account_info = signin::MakeAccountAvailable(
      identity_manager,
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .WithCookie()
          .Build("joe.consumer@gmail.com"));
  MakeHistorySyncOptinUiAvailable(*identity_manager, account_info);
  ASSERT_TRUE(identity_manager->HasAccountWithRefreshToken(
      account_info.GetAccountId()));

  // Simulate the Dice "ENABLE_SYNC" header parameter, resulting in history sync
  // optin screen getting displayed.
  SimulateEnableSyncDiceHeader(web_contents(),
                               account_info.GetCoreAccountInfo());
  WaitForLoadStop(GetHistorySyncOptinURL());

  // Simulate theme sync starting but receiving a default theme from the server.
  // This is done as early as possible to avoid timeout.
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_being_created);
  EXPECT_EQ(theme_service->GetUserColor(), std::nullopt);
  theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  // Simulate closing the UI with "No, thanks".
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();
  browser_waiter.Wait();

  // Check expectations when the profile creation flow is done.
  WaitForPickerClosed();

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(entry->IsEphemeral());
  // Since the given name is not provided, the email address is used instead as
  // a profile name.
  EXPECT_EQ(entry->GetLocalProfileName(), u"joe.consumer@gmail.com");

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_being_created);
  EXPECT_FALSE(entry->IsAuthenticated());
  EXPECT_FALSE(sync_service->HasSyncConsent());
  EXPECT_EQ(
      ThemeServiceFactory::GetForProfile(profile_being_created)->GetUserColor(),
      kProfileColor);
}

// TODO(crbug.com/41496960): Flaky on Linux MSan.
#if BUILDFLAG(IS_LINUX) && defined(MEMORY_SANITIZER)
#define MAYBE_CreateSignedInProfileExtendedInfoDelayed \
  DISABLED_CreateSignedInProfileExtendedInfoDelayed
#else
#define MAYBE_CreateSignedInProfileExtendedInfoDelayed \
  CreateSignedInProfileExtendedInfoDelayed
#endif
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       MAYBE_CreateSignedInProfileExtendedInfoDelayed) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  Profile* profile_being_created = StartDiceSignIn();

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_being_created);

  // Add an account - simulate a successful Gaia sign-in.
  AccountInfo account_info = signin::MakeAccountAvailable(
      identity_manager,
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .WithCookie()
          .Build("joe.consumer@gmail.com"));
  MakeHistorySyncOptinUiAvailable(*identity_manager, account_info);

  ASSERT_TRUE(identity_manager->HasAccountWithRefreshToken(
      account_info.GetAccountId()));

  // Simulate the Dice "ENABLE_SYNC" header parameter, resulting in history sync
  // optin screen getting displayed.
  SimulateEnableSyncDiceHeader(web_contents(),
                               account_info.GetCoreAccountInfo());
  WaitForLoadStop(GetHistorySyncOptinURL());

  // Simulate theme sync starting but receiving a default theme from the server.
  // This is done as early as possible to avoid timeout.
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_being_created);
  EXPECT_EQ(theme_service->GetUserColor(), std::nullopt);
  theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  // Simulate closing the UI with "No, thanks".
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();
  base::RunLoop().RunUntilIdle();

  // Add full account info.
  AccountInfo full_account_info = FillAccountInfo(
      account_info.GetCoreAccountInfo(), "Joe", kNoHostedDomainFound);
  signin::UpdateAccountInfoForAccount(identity_manager, full_account_info);

  // Check expectations when the profile creation flow is closes.
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());
  WaitForPickerClosed();

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(entry->IsEphemeral());
  // Even if the given name is provided after the user clicked to complete the
  // flow, we still wait to use it as its profile name.
  EXPECT_EQ(entry->GetLocalProfileName(), u"Joe");

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_being_created);
  EXPECT_FALSE(entry->IsAuthenticated());
  EXPECT_FALSE(sync_service->HasSyncConsent());
  EXPECT_EQ(
      ThemeServiceFactory::GetForProfile(profile_being_created)->GetUserColor(),
      kProfileColor);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateSignedInProfileWithSAML) {
  const GURL kNonGaiaURL("https://signin.saml-provider.com/");

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  Profile* profile_being_created = StartDiceSignIn();

  // Redirect the web contents to a non gaia url (simulating a SAML page).
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  content::WebContents* wc = web_contents();
  wc->GetController().LoadURL(kNonGaiaURL, content::Referrer(),
                              ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(kNonGaiaURL, wc);
  WaitForPickerClosed();

  // Check that the web contents got actually moved to the browser.
  EXPECT_EQ(wc, new_browser->GetTabStripModel()->GetActiveWebContents());
  EXPECT_NE(nullptr, DiceTabHelper::FromWebContents(wc));

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(entry->IsEphemeral());
  EXPECT_FALSE(entry->IsAuthenticated());
  EXPECT_EQ(entry->GetLocalProfileName(), kWork);
  // The color is not applied if the user enters the SAML flow.
  EXPECT_FALSE(ThemeServiceFactory::GetForProfile(profile_being_created)
                   ->GetUserColor()
                   .has_value());
}

// Regression test for crbug.com/583015754: when a web-modal dialog opened in
// `ProfilePickerView` stays alive across a same-site external navigation that
// hands the sign-in `WebContents` to a `Browser` tab, closing
// `ProfilePickerView` must notify `ModalDialogHostObserver::OnHostDestroying()`
// so the dialog widget closes synchronously rather than retaining a dangling
// pointer to the destroyed `ProfilePickerView`.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       WebModalDialogClosedWhenPickerClosesAfterSamlHandoff) {
  const GURL kSameSiteExternalUrl("https://evil.google.com/");
  const GURL kCrossSiteUrl("https://www.other.com/");

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  StartDiceSignIn();

  content::WebContents* wc = web_contents();
  auto* dialog_manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(wc);
  ASSERT_NE(dialog_manager, nullptr);

  views::Widget* dialog_widget =
      constrained_window::ShowWebModal(ui::DialogModel::Builder().Build(), wc);
  ASSERT_NE(dialog_widget, nullptr);
  ASSERT_TRUE(dialog_manager->IsDialogActive());
  views::test::WidgetDestroyedWaiter dialog_destroyed_waiter(dialog_widget);
  ViewDeletedWaiter picker_deleted_waiter(view());

  // Navigate to a non-Gaia URL under the same registry-controlled domain
  // (`google.com`) so `WebContentsModalDialogManager::DidFinishNavigation()`
  // does not close the dialog, while `ProfilePickerSignInProvider` treats the
  // URL as external, moves `wc` to a browser tab, and closes the picker.
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  wc->GetController().LoadURL(kSameSiteExternalUrl, content::Referrer(),
                              ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(kSameSiteExternalUrl, wc);
  WaitForPickerClosed();
  picker_deleted_waiter.Wait();
  dialog_destroyed_waiter.Wait();

  ASSERT_FALSE(dialog_manager->IsDialogActive());
  ASSERT_NE(dialog_manager->delegate(), nullptr);
  ASSERT_EQ(wc, new_browser->GetTabStripModel()->GetActiveWebContents());
  ASSERT_FALSE(wc->ShouldIgnoreInputEventsForTesting());
  ASSERT_FALSE(new_browser->GetTabStripModel()->IsTabBlocked(0));

  // Verify `wc` can host new web-modal dialogs in `new_browser`, and that
  // navigating cross-site afterwards closes the new dialog without
  // dereferencing the freed `ProfilePickerView`.
  views::Widget* browser_dialog_widget =
      constrained_window::ShowWebModal(ui::DialogModel::Builder().Build(), wc);
  ASSERT_NE(browser_dialog_widget, nullptr);
  ASSERT_TRUE(dialog_manager->IsDialogActive());
  views::test::WidgetDestroyedWaiter browser_dialog_destroyed_waiter(
      browser_dialog_widget);

  wc->GetController().LoadURL(kCrossSiteUrl, content::Referrer(),
                              ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  WaitForBrowserUrl(kCrossSiteUrl, wc);
  browser_dialog_destroyed_waiter.Wait();
  EXPECT_FALSE(dialog_manager->IsDialogActive());
}

// Regression test for crash https://crbug.com/40759222.
// Crash requires specific conditions to be reproduced. Browser should have 2
// profiles with the same GAIA account name and the first profile should use
// default local name. This is set up specifically in order to trigger
// ProfileAttributesStorage::NotifyIfProfileNamesHaveChanged() when a new third
// profile is added.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       PRE_ProfileNameChangesOnProfileAdded) {
  Profile* default_profile = browser()->GetProfile();
  AccountInfo default_account_info =
      FinishDiceSignIn(default_profile, "joe@gmail.com", "Joe");
  IdentityManagerFactory::GetForProfile(default_profile)
      ->GetPrimaryAccountMutator()
      ->SetPrimaryAccount(default_account_info.GetAccountId(),
                          signin::ConsentLevel::kSync,
                          signin_metrics::AccessPoint::kStartPage);

  // Create a second profile.
  base::RunLoop run_loop;
  Profile* second_profile = nullptr;
  ProfileManager::CreateMultiProfileAsync(
      u"Joe", profiles::GetPlaceholderAvatarIndex(), /*is_hidden=*/false,
      base::BindLambdaForTesting([&](Profile* profile) {
        ASSERT_TRUE(profile);
        second_profile = profile;
        run_loop.Quit();
      }));
  run_loop.Run();
  AccountInfo second_profile_info =
      FinishDiceSignIn(second_profile, "joe.secondary@gmail.com", "Joe");
  IdentityManagerFactory::GetForProfile(second_profile)
      ->GetPrimaryAccountMutator()
      ->SetPrimaryAccount(second_profile_info.GetAccountId(),
                          signin::ConsentLevel::kSync,
                          signin_metrics::AccessPoint::kStartPage);

  // The first profile should use default name.
  ProfileAttributesEntry* default_profile_entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(default_profile->GetPath());
  ASSERT_NE(default_profile_entry, nullptr);
  EXPECT_TRUE(default_profile_entry->IsUsingDefaultName());

  ProfileAttributesEntry* second_profile_entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(second_profile->GetPath());
  ASSERT_NE(second_profile_entry, nullptr);

  // Both profiles should have matching GAIA name.
  EXPECT_EQ(default_profile_entry->GetGAIANameToDisplay(),
            second_profile_entry->GetGAIANameToDisplay());
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       ProfileNameChangesOnProfileAdded) {
  EXPECT_EQ(g_browser_process->profile_manager()->GetNumberOfProfiles(), 2u);

  // This should not crash.
  StartDiceSignIn();
}

// Regression test for https://crbug.com/40276801
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       DiceSigninFailure) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  StartDiceSignIn();

  // Simulate Dice token exchange failure. This should not crash.
  auto process_dice_header_delegate_impl =
      ProcessDiceHeaderDelegateImpl::Create(web_contents());
  process_dice_header_delegate_impl->HandleTokenExchangeFailure(
      "example@gmail.com", GoogleServiceAuthError::FromServiceUnavailable(""));
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       OpenPickerAndClose) {
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  ProfilePicker::Hide();
  WaitForPickerClosed();
}

// Regression test for https://crbug.com/40764426.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       OpenPickerWhileClosing) {
  // Open the first picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  // Request to open the second picker window while the first one is still
  // closing.
  ProfilePicker::Hide();
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileLocked));

  // The first picker should be closed and the second picker should be
  // displayed.
  WaitForPickerClosedAndReopenedImmediately();
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest, ReShow) {
  // Open the picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  // Show the picker with a different entry point, the picker is reused.
  base::WeakPtr<views::Widget> widget_weak = widget()->GetWeakPtr();
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileLocked));
  EXPECT_FALSE(widget_weak->IsClosed());
}

// TODO(crbug.com/426520088): Re-enable this flaky test.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       DISABLED_OpenProfile) {
  base::HistogramTester histogram_tester;

  auto scoped_iph_delay =
      AvatarToolbarIphController::SetScopedIPHMinDelayAfterCreationForTesting(
          base::Seconds(0));
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  // Create a second profile.
  base::FilePath other_path = CreateNewProfileWithoutBrowser();

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  Profile* other_profile = profile_manager->GetProfile(other_path);
  MockHatsService* hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          other_profile, base::BindRepeating(&BuildMockHatsService)));

  // Verify that a HaTS survey is launched when the user switch profile with the
  // profile picker.
  EXPECT_CALL(
      *hats_service,
      LaunchDelayedSurvey(
          kHatsSurveyTriggerIdentitySwitchProfileFromProfilePicker, _, _,
          UnorderedElementsAre(
              Pair("Channel", _),
              Pair("Chrome Version", version_info::GetVersion().GetString()),
              Pair("Number of Chrome Profiles", "2"),
              Pair("Number of Google Accounts", "0"),
              Pair("Sign-in Status", "Signed Out"))))
      .Times(2);

  // Open the picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  // Open the other profile.
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenProfileFromPicker(other_path, /*open_edit_profile=*/false);
  // Attempt to open the profile twice, within the same picker. Simulates double
  // clicking on a profile card, not having any undesired effect.
  // Check: crbug.com/389726677.
  OpenProfileFromPicker(other_path, /*open_edit_profile=*/false);

  // Browser for the profile is displayed.
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(new_browser->GetProfile()->GetPath(), other_path);
  WaitForPickerClosed();
  // IPH is shown.
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown(new_browser));

  // FirstProfileTime.* histograms aren't recorded because the picker
  // is opened from the menu.
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "ProfilePicker.FirstProfileTime."),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       OpenProfileFromStartup) {
  base::HistogramTester histogram_tester;
  ASSERT_FALSE(ProfilePicker::IsOpen());

  // Create a second profile.
  base::FilePath other_path = CreateNewProfileWithoutBrowser();

  // Open the picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kOnStartup));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  WaitForLoadStop(GURL("chrome://profile-picker"));

  // Browser for the profile is displayed.
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);

  // Open the new profile.
  OpenProfileFromPicker(other_path, /*open_edit_profile=*/false);

  // Measurement of startup performance started.

  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForFirstNonEmptyPaint(
      GURL("chrome://newtab/"),
      new_browser->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(new_browser->GetProfile()->GetPath(), other_path);
  WaitForPickerClosed();

  histogram_tester.ExpectTotalCount(
      "ProfilePicker.FirstProfileTime.FirstWebContentsNonEmptyPaint", 1);
  histogram_tester.ExpectUniqueSample(
      "ProfilePicker.FirstProfileTime.FirstWebContentsFinishReason",
      metrics::StartupProfilingFinishReason::kDone, 1);
}

namespace {

// Signs `profile` in to an account tagged `kSwitchedTo`.
void SignInToSwitchedToAccount(Profile* profile) {
  GaiaId gaia_id = signin::SetPrimaryAccount(
                       IdentityManagerFactory::GetForProfile(profile),
                       "target@gmail.com", signin::ConsentLevel::kSignin)
                       .gaia;
  SigninPrefs(*profile->GetPrefs())
      .SetAccountSwitchingTag(gaia_id,
                              SigninPrefs::AccountSwitchingTag::kSwitchedTo,
                              base::Time::Now());
}

}  // namespace

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       OpenProfileRecordsAccountSwitchingTag) {
  base::HistogramTester histogram_tester;
  base::FilePath other_path = CreateNewProfileWithoutBrowser();
  Profile* other_profile =
      g_browser_process->profile_manager()->GetProfileByPath(other_path);
  ASSERT_NE(other_profile, nullptr);
  SignInToSwitchedToAccount(other_profile);

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenProfileFromPicker(other_path, /*open_edit_profile=*/false);
  // Attempt to open the profile twice within the same picker (simulating a
  // double click) to verify the `!HasFlowExited()` guard prevents duplicate
  // samples.
  OpenProfileFromPicker(other_path, /*open_edit_profile=*/false);
  browser_waiter.Wait();
  WaitForPickerClosed();
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitching.ProfilePickerSelection",
      SigninPrefs::AccountSwitchingTag::kSwitchedTo, 1);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       OpenProfileRecordsAccountSwitchingTagForSettings) {
  base::HistogramTester histogram_tester;
  base::FilePath other_path = CreateNewProfileWithoutBrowser();
  Profile* other_profile =
      g_browser_process->profile_manager()->GetProfileByPath(other_path);
  ASSERT_NE(other_profile, nullptr);
  SignInToSwitchedToAccount(other_profile);

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenProfileFromPicker(other_path, /*open_edit_profile=*/true);
  browser_waiter.Wait();
  WaitForPickerClosed();
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitching.ProfilePickerSelection",
      SigninPrefs::AccountSwitchingTag::kSwitchedTo, 1);
}

// The param is whether `kReplaceManageProfileWithDialog` is enabled.
class ProfilePickerEditProfileBrowserTest
    : public ProfilePickerCreationFlowBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  ProfilePickerEditProfileBrowserTest() {
    feature_list_.InitWithFeatureState(
        switches::kReplaceManageProfileWithDialog, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// TODO(crbug.com/40817459) Test is flaky on Linux CFI, Linux dbg, Mac ASan
#if ((BUILDFLAG(CFI_ICALL_CHECK) || !defined(NDEBUG)) && \
     BUILDFLAG(IS_LINUX)) ||                             \
    (BUILDFLAG(IS_MAC) && defined(ADDRESS_SANITIZER))
#define MAYBE_OpenProfile_EditProfile DISABLED_OpenProfile_EditProfile
#else
#define MAYBE_OpenProfile_EditProfile OpenProfile_EditProfile
#endif
// "Edit" on a profile card opens a browser for the profile, with the edit
// profile dialog if `kReplaceManageProfileWithDialog` is enabled, and
// chrome://settings/manageProfile otherwise.
IN_PROC_BROWSER_TEST_P(ProfilePickerEditProfileBrowserTest,
                       MAYBE_OpenProfile_EditProfile) {
  auto scoped_iph_delay =
      AvatarToolbarIphController::SetScopedIPHMinDelayAfterCreationForTesting(
          base::Seconds(0));
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  // Create a second profile.
  base::FilePath other_path = CreateNewProfileWithoutBrowser();
  // Open the picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  // Open the other profile.
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenProfileFromPicker(other_path, /*open_edit_profile=*/true);
  // Browser for the profile is displayed.
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  SigninViewController* controller = SigninViewController::From(new_browser);
  if (GetParam()) {
    ASSERT_TRUE(
        base::test::RunUntil([&] { return controller->ShowsModalDialog(); }));
    EXPECT_EQ(
        GetProfileCustomizationStyle(
            controller->GetModalDialogWebContentsForTesting()->GetVisibleURL()),
        ProfileCustomizationStyle::kEditProfile);
  } else {
    WaitForBrowserUrl(GURL("chrome://settings/manageProfile"),
                      new_browser->GetTabStripModel()->GetActiveWebContents());
  }
  EXPECT_EQ(new_browser->GetProfile()->GetPath(), other_path);
  WaitForPickerClosed();
  // IPH is not shown.
  EXPECT_FALSE(ProfileSwitchPromoHasBeenShown(new_browser));
  if (GetParam()) {
    controller->CloseModalSignin();
  }
}

// "Edit" on a profile card when Incognito is forced by policy opens an
// Incognito browser for the profile. The edit profile dialog is not shown on
// top of it, since it does not support off-the-record profiles: its theme
// color picker `CHECK`s that the profile has a `NtpCustomBackgroundService`.
IN_PROC_BROWSER_TEST_P(ProfilePickerEditProfileBrowserTest,
                       OpenProfile_EditProfile_IncognitoForced) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  base::FilePath other_path = CreateNewProfileWithoutBrowser();
  Profile* other_profile =
      g_browser_process->profile_manager()->GetProfileByPath(other_path);
  ASSERT_TRUE(other_profile);
  IncognitoModePrefs::SetAvailability(
      other_profile->GetPrefs(), policy::IncognitoModeAvailability::kForced);
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));

  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenProfileFromPicker(other_path, /*open_edit_profile=*/true);

  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  EXPECT_TRUE(new_browser->GetProfile()->IsIncognitoProfile());
  EXPECT_EQ(new_browser->GetProfile()->GetOriginalProfile(), other_profile);
  WaitForPickerClosed();
  SigninViewController* controller = SigninViewController::From(new_browser);
  EXPECT_FALSE(controller->ShowsModalDialog());
}

INSTANTIATE_TEST_SUITE_P(,
                         ProfilePickerEditProfileBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Dialog" : "SettingsPage";
                         });

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       OpenURL_PickerClosed) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  const GURL kTargetURL("chrome://settings/help");
  // Create a profile.
  base::FilePath profile_path = CreateNewProfileWithoutBrowser();
  // Open the picker.
  ProfilePicker::Show(ProfilePicker::Params::ForBackgroundManager(kTargetURL));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  // Open the profile.
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenProfileFromPicker(profile_path, /*open_edit_profile=*/false);
  // Browser for the profile is displayed.
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(kTargetURL,
                    new_browser->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(new_browser->GetProfile()->GetPath(), profile_path);
  WaitForPickerClosed();
}

// Regression test for https://crbug.com/40177639
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       OpenProfile_Guest) {
  auto scoped_iph_delay =
      AvatarToolbarIphController::SetScopedIPHMinDelayAfterCreationForTesting(
          base::Seconds(0));
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  // Create a second profile.
  base::FilePath other_path = CreateNewProfileWithoutBrowser();
  // Open the picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  // Open a Guest profile.
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenGuestFromPicker();
  // Browser for the guest profile is displayed.
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());
  EXPECT_TRUE(new_browser->GetProfile()->IsGuestSession());
  WaitForPickerClosed();
  // IPH is not shown.
  EXPECT_FALSE(ProfileSwitchPromoHasBeenShown(new_browser));
}

// Closes the default browser window before creating a new profile in the
// profile picker.
// Regression test for https://crbug.com/40053746.
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CloseBrowserBeforeCreatingNewProfile) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Open the picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));

  // Close the browser window.
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  chrome::CloseAllBrowsersWithProfile(browser()->GetProfile());
  observer.Wait();
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(0u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Imitate creating a new profile through the profile picker.
  CreateLocalProfile();

  BrowserAddedWaiter(1u, BrowserAddedWaiter::ReturnMode::kNew).Wait();
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  WaitForPickerClosed();
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       CreateLocalProfile) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_EQ(1u, g_browser_process->profile_manager()
                    ->GetProfileAttributesStorage()
                    .GetNumberOfProfiles());

  content::TestNavigationObserver profile_customization_observer(
      kLocalProfileCreationUrl);
  profile_customization_observer.StartWatchingNewWebContents();
  BrowserAddedWaiter waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuAddNewProfile));
  // Wait until webUI is fully initialized.
  WaitForLoadStop(GURL("chrome://profile-picker/new-profile"));

  // Simulate clicking the "Continue without an account" button.
  CreateLocalProfile();

  BrowserWindowInterface* const new_browser = waiter.Wait();
  profile_customization_observer.Wait();
  content::WebContents* dialog_web_contents =
      SigninViewController::From(new_browser)
          ->GetModalDialogWebContentsForTesting();
  EXPECT_EQ(dialog_web_contents->GetLastCommittedURL(),
            kLocalProfileCreationUrl);

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(new_browser->GetProfile()->GetPath());
  ASSERT_TRUE(entry->IsEphemeral());
  EXPECT_FALSE(ProfilePicker::IsOpen());
  EXPECT_TRUE(SigninViewController::From(new_browser)->ShowsModalDialog());

  // Simulate clicking the "Done" button on the profile customization dialog.
  ConfirmLocalProfileCreation(dialog_web_contents);

  ASSERT_FALSE(entry->IsEphemeral());
  ASSERT_EQ(kLocalProfileName, base::UTF16ToUTF8(entry->GetLocalProfileName()));
  ASSERT_EQ(2u, g_browser_process->profile_manager()
                    ->GetProfileAttributesStorage()
                    .GetNumberOfProfiles());
  EXPECT_FALSE(SigninViewController::From(new_browser)->ShowsModalDialog());
}

#if BUILDFLAG(IS_MAC)
#define MAYBE_CancelLocalProfileCreation DISABLED_CancelLocalProfileCreation
#else
#define MAYBE_CancelLocalProfileCreation CancelLocalProfileCreation
#endif  // BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       MAYBE_CancelLocalProfileCreation) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_EQ(1u, g_browser_process->profile_manager()
                    ->GetProfileAttributesStorage()
                    .GetNumberOfProfiles());

  content::TestNavigationObserver profile_customization_observer(
      kLocalProfileCreationUrl);
  profile_customization_observer.StartWatchingNewWebContents();
  BrowserAddedWaiter browser_added_waiter(2u,
                                          BrowserAddedWaiter::ReturnMode::kNew);

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuAddNewProfile));
  // Wait until webUI is fully initialized.
  WaitForLoadStop(GURL("chrome://profile-picker/new-profile"));

  // Simulate clicking the "Continue without an account" button.
  CreateLocalProfile();

  BrowserWindowInterface* const new_browser = browser_added_waiter.Wait();
  profile_customization_observer.Wait();
  content::WebContents* dialog_web_contents =
      SigninViewController::From(new_browser)
          ->GetModalDialogWebContentsForTesting();
  EXPECT_EQ(dialog_web_contents->GetLastCommittedURL(),
            kLocalProfileCreationUrl);

  base::FilePath profile_path = new_browser->GetProfile()->GetPath();
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_path);
  ASSERT_EQ(2u, g_browser_process->profile_manager()
                    ->GetProfileAttributesStorage()
                    .GetNumberOfProfiles());
  ASSERT_TRUE(entry->IsEphemeral());
  EXPECT_FALSE(ProfilePicker::IsOpen());
  EXPECT_TRUE(SigninViewController::From(new_browser)->ShowsModalDialog());

  // Simulate clicking the "Delete profile" button on the profile customization
  // dialog.
  ProfileDeletionObserver observer;
  DeleteLocalProfile(dialog_web_contents);
  observer.Wait();

  ASSERT_EQ(1u, g_browser_process->profile_manager()
                    ->GetProfileAttributesStorage()
                    .GetNumberOfProfiles());
  ASSERT_EQ(nullptr, g_browser_process->profile_manager()
                         ->GetProfileAttributesStorage()
                         .GetProfileAttributesWithPath(profile_path));
  EXPECT_TRUE(ProfilePicker::IsOpen());
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest, DeleteProfile) {
  // Create a second profile.
  base::FilePath other_path = CreateNewProfileWithoutBrowser();
  Profile* profile =
      g_browser_process->profile_manager()->GetProfileByPath(other_path);
  ASSERT_TRUE(profile);
  // Open the picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  ProfilePickerHandler* handler = profile_picker_handler();

  // Simulate opening and canceling the profile deletion dialog first, then
  // deleting the profile after `HandleCloseProfileStatistics()` has reset
  // `profile_statistics_keep_alive_`.
  ProfileDestructionWaiter waiter(profile);
  base::ListValue args;
  args.Append(base::FilePathToValue(other_path));
  handler->HandleGetProfileStatistics(args);
  handler->HandleCloseProfileStatistics(base::ListValue());
  handler->HandleRemoveProfile(args);
  waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       DeleteUnloadedProfile) {
  base::FilePath other_path = CreateNewProfileAndUnload();
  ASSERT_FALSE(
      g_browser_process->profile_manager()->GetProfileByPath(other_path));

  // Open the picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL("chrome://profile-picker"));
  ProfilePickerHandler* handler = profile_picker_handler();

  // `other_path` is unloaded, so `HandleGetProfileStatistics()` starts an
  // asynchronous `LoadProfileByPath()` and `profile_statistics_keep_alive_` is
  // not yet populated. Simulate opening the remove confirmation dialog,
  // canceling it (`HandleCloseProfileStatistics()` cancels the first pending
  // load), reopening the dialog (`HandleGetProfileStatistics()` starts a new
  // load), and confirming deletion while the profile is still loading.
  ProfileDeletionObserver observer;
  base::ListValue args;
  args.Append(base::FilePathToValue(other_path));
  handler->HandleGetProfileStatistics(args);
  handler->HandleCloseProfileStatistics(base::ListValue());
  handler->HandleGetProfileStatistics(args);
  handler->HandleRemoveProfile(args);
  observer.Wait();

  EXPECT_EQ(nullptr, g_browser_process->profile_manager()
                         ->GetProfileAttributesStorage()
                         .GetProfileAttributesWithPath(other_path));
}

class SupervisedProfilePickerHideGuestModeTest
    : public ProfilePickerCreationFlowBrowserTest {
 public:
  void OpenProfilePicker() {
    ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
        ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
    WaitForLoadStop(GURL("chrome://profile-picker"));
  }

  void RemoveProfile(Profile* profile) {
    ProfileDestructionWaiter waiter(profile);
    webui::DeleteProfileAtPath(profile->GetPath(),
                               ProfileMetrics::DELETE_PROFILE_USER_MANAGER);
    waiter.Wait();
  }

  bool IsGuestModeButtonHidden() {
    return content::EvalJs(
               web_contents(),
               base::StrCat({"getComputedStyle(", kBrowseAsGuestButtonPath,
                             ").display == \"none\" "}))
        .ExtractBool();
  }

  ::testing::AssertionResult ClickGuestModeButton() {
    return content::ExecJs(web_contents(),
                           base::StrCat({kBrowseAsGuestButtonPath, ".click"}));
  }

 private:
  static constexpr char kBrowseAsGuestButtonPath[] =
      "document.body.getElementsByTagName('"
      "profile-picker-app')[0].shadowRoot."
      "getElementById('mainView').shadowRoot.getElementById("
      "\'browseAsGuestButton\')";
};

IN_PROC_BROWSER_TEST_F(SupervisedProfilePickerHideGuestModeTest,
                       DeleteSupervisedProfile) {
  Profile* default_profile = browser()->GetProfile();
  AccountInfo default_account_info =
      FinishDiceSignIn(default_profile, "adult@gmail.com", "Adult");

  // Create a second supervised profile and signin.
  base::FilePath child_path = CreateNewProfileWithoutBrowser();
  Profile* child_profile =
      g_browser_process->profile_manager()->GetProfileByPath(child_path);

  AccountInfo child_account_info =
      FinishDiceSignIn(child_profile, "child@gmail.com", "child",
                       kNoHostedDomainFound, /*is_supervised_profile=*/true);
  ASSERT_TRUE(child_profile);

  OpenProfilePicker();

  // Guest Mode button will be unavailable when a supervised user is added.
  EXPECT_TRUE(IsGuestModeButtonHidden());

  RemoveProfile(child_profile);

  // Guest Mode button will be available when a supervised user is removed.
  EXPECT_FALSE(IsGuestModeButtonHidden());
  EXPECT_TRUE(ClickGuestModeButton());
}

IN_PROC_BROWSER_TEST_F(SupervisedProfilePickerHideGuestModeTest,
                       DeleteLastSupervisedProfile) {
  base::FilePath child_path = CreateNewProfileWithoutBrowser();
  Profile* child_profile =
      g_browser_process->profile_manager()->GetProfileByPath(child_path);
  supervised_user::EnableParentalControls(*child_profile->GetPrefs());

  ASSERT_TRUE(child_profile);

  OpenProfilePicker();

  EXPECT_TRUE(IsGuestModeButtonHidden());

  RemoveProfile(child_profile);

  EXPECT_FALSE(IsGuestModeButtonHidden());
  EXPECT_TRUE(ClickGuestModeButton());
}

IN_PROC_BROWSER_TEST_F(SupervisedProfilePickerHideGuestModeTest,
                       RegularProfile_GuestModeAvailable) {
  Profile* default_profile = browser()->GetProfile();
  AccountInfo default_account_info =
      FinishDiceSignIn(default_profile, "adult@gmail.com", "Adult");

  // Open the picker.
  OpenProfilePicker();

  EXPECT_FALSE(IsGuestModeButtonHidden());
  EXPECT_TRUE(ClickGuestModeButton());
}

class SupervisedUserProfileIPHTest
    : public ProfilePickerCreationFlowBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  SupervisedUserProfileIPHTest() = default;

 protected:
  bool ShouldAcceptHistorySyncOptin() const { return GetParam(); }

  // Returns true if the supervised user profile IPH has been shown.
  bool SupervisedProfilePromoHasBeenShown(BrowserWindowInterface* browser) {
    return HasPromoBeenShown(
        browser, feature_engagement::kIPHSupervisedUserProfileSigninFeature);
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         SupervisedUserProfileIPHTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "OnHistorySyncAccepted"
                                             : "OnHistorySyncRejected";
                         });

IN_PROC_BROWSER_TEST_P(SupervisedUserProfileIPHTest,
                       ShowIphWhenCustomizationBubbleIsSkipped) {
  size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  auto scoped_iph_delay =
      AvatarToolbarIphController::SetScopedIPHMinDelayAfterCreationForTesting(
          base::Seconds(0));

  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in history sync optin screen getting displayed.
  Profile* profile_being_created = SignInForNewProfile(
      GetHistorySyncOptinURL(), "joe@gmail.com", "Joe", kNoHostedDomainFound,
      /*start_on_management_page=*/false,
      /*is_supervised_profile=*/true);

  // Simulate theme sync starting but receiving a non-default theme from the
  // server, so that the customization bubble is skipped and the SU IPH is
  // shown. This is done as early as possible to avoid timeout.
  auto* theme_service =
      ThemeServiceFactory::GetForProfile(profile_being_created);
  theme_service->BuildAutogeneratedThemeFromColor(SK_ColorGRAY);
  theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  // Pick an action from the History Sync opt-in screen.
  BrowserAddedWaiter browser_waiter(initial_browser_count + 1,
                                    BrowserAddedWaiter::ReturnMode::kNew);
  if (ShouldAcceptHistorySyncOptin()) {
    AcceptHistoryOptin();
  } else {
    RejectHistoryOptin();
  }

  BrowserWindowInterface* new_browser = browser_waiter.Wait();
  CHECK(new_browser);
  ASSERT_TRUE(content::WaitForLoadStop(
      new_browser->GetTabStripModel()->GetActiveWebContents()));

  WaitForPickerClosed();

  base::test::RunUntil(
      [&]() { return SupervisedProfilePromoHasBeenShown(new_browser); });
}

class ProfilePickerEnterpriseCreationFlowBrowserTest
    : public ProfilePickerCreationFlowBrowserTest {
 public:
  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    ProfilePickerCreationFlowBrowserTest::OnWillCreateBrowserContextServices(
        context);
    policy::UserPolicySigninServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(
                     &policy::FakeUserPolicySigninService::BuildForEnterprise));
  }

 protected:
  void ConfirmProfileSwitch(const base::FilePath& profile_path) {
    base::ListValue args;
    args.Append(base::FilePathToValue(profile_path));
    profile_picker_handler()->HandleConfirmProfileSwitch(args);
  }
};

IN_PROC_BROWSER_TEST_F(ProfilePickerEnterpriseCreationFlowBrowserTest,
                       CreateSignedInProfile) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in managed user notice screen getting displayed.
  // Consumer-looking gmail address avoids code that forces the sync service to
  // actually start which would add overhead in mocking further stuff.
  // Enterprise domain needed for this profile being detected as Work.
  Profile* profile_being_created =
      SignInForNewProfile(GetManagedUserProfileNoticeUrl(),
                          "joe.enterprise@gmail.com", "Joe", "enterprise.com");

  profiles::testing::ExpectPickerManagedUserNoticeScreenTypeAndProceed(
      /*expected_type=*/ManagedUserProfileNoticeUI::ScreenType::kProfilePicker,
      /*choice=*/signin::SIGNIN_CHOICE_NEW_PROFILE);

  // Simulate theme sync starting but receiving a default theme from the server.
  // This is done as early as possible to avoid timeout.
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_being_created);
  EXPECT_EQ(theme_service->GetUserColor(), std::nullopt);
  theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  WaitForLoadStop(GetHistorySyncOptinURL());
  // Simulate finishing the flow with "No, thanks".
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());
  WaitForPickerClosed();

  // Check expectations when the profile creation flow is done.
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_NE(entry->GetGAIAId(), GaiaId());
  EXPECT_FALSE(entry->IsEphemeral());
  EXPECT_EQ(entry->GetLocalProfileName(), u"enterprise.com");

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_being_created);
  EXPECT_FALSE(entry->IsAuthenticated());
  EXPECT_FALSE(sync_service->HasSyncConsent());
  EXPECT_EQ(
      ThemeServiceFactory::GetForProfile(profile_being_created)->GetUserColor(),
      kProfileColor);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerEnterpriseCreationFlowBrowserTest,
                       LoginErrorWhenProfileNotAllowsCookies) {
  constexpr char kEmail[] = "joe.consumer@gmail.com";
  constexpr char16_t kEmailU16[] = u"joe.consumer@gmail.com";
  base::HistogramTester histogram_tester;

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  Profile* profile_being_created = StartDiceSignIn(false);

  // Profile does not allow cookies so sign-in would fail.
  content_settings::CookieSettings* cookie_settings =
      CookieSettingsFactory::GetForProfile(profile_being_created).get();
  cookie_settings->SetDefaultCookieSetting(CONTENT_SETTING_BLOCK);

  FinishDiceSignIn(profile_being_created, kEmail, "Joe", kNoHostedDomainFound,
                   /*is_supervised_profile=*/false,
                   /*should_have_primary_account=*/false);
  content::WebContents* picker_web_contents =
      ProfilePicker::GetWebViewForTesting()->GetWebContents();
  // The picker shows an error dialog.
  EXPECT_TRUE(ProfilePicker::IsOpen());
  WaitForLoadStop(GURL("chrome://profile-picker"));
  EXPECT_TRUE(IsSigninErrorDialogShown(picker_web_contents));
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_SIGNIN_ERROR_EMAIL_TITLE, kEmailU16),
            GetSigninErrorDialogTitleText(picker_web_contents));
  histogram_tester.ExpectBucketCount(
      "ProfilePicker.ProfilePickerFlow.SignInError",
      static_cast<int>(SigninUIError::Type::kSigninCookiesDisallowed), 1);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerEnterpriseCreationFlowBrowserTest,
                       CreateSignedInProfileSigninAlreadyExists_ConfirmSwitch) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  const GaiaId test_gaia_id =
      signin::GetTestGaiaIdForEmail("joe.consumer@gmail.com");

  // Create a pre-existing profile syncing with the same account as the profile
  // being created.
  base::FilePath other_path = CreateNewProfileWithoutBrowser();
  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  ProfileAttributesEntry* other_entry =
      storage.GetProfileAttributesWithPath(other_path);
  ASSERT_NE(other_entry, nullptr);
  // Fake sync is enabled in this profile with Joe's account.
  other_entry->SetAuthInfo(test_gaia_id, u"joe.consumer@gmail.com",
                           /*is_consented_primary_account=*/true);

  size_t initial_profile_count = g_browser_process->profile_manager()
                                     ->GetProfileAttributesStorage()
                                     .GetNumberOfProfiles();

  GURL expected_switch_url("chrome://profile-picker/profile-switch");
  // The profile switch path is expected to be appended to the profile picker
  // switch url.
  expected_switch_url = net::AppendQueryParameter(
      expected_switch_url, "profileSwitchPath", base::ToString(other_path));

  // Simulate a successful sign-in and wait for the sign-in to propagate to
  // the flow, resulting in profile switch screen getting displayed.
  Profile* contents_profile = SignInForNewProfile(
      expected_switch_url, "joe.consumer@gmail.com", "Joe",
      kNoHostedDomainFound, /*start_on_management_page=*/false,
      /*is_supervised_profile=*/false,
      /*should_have_primary_account=*/false);

  base::FilePath contents_profile_path = contents_profile->GetPath();

  // Simulate clicking on the confirm switch button.
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  ProfilePickerHandler* handler = profile_picker_handler();
  base::ListValue args;
  args.Append(base::FilePathToValue(other_path));
  handler->HandleConfirmProfileSwitch(args);

  // Browser for a pre-existing profile is displayed.
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(new_browser->GetProfile()->GetPath(), other_path);

  // Check expectations when the profile creation flow is done.
  WaitForPickerClosed();

  EXPECT_NE(contents_profile_path, ProfileManager::GetSystemProfilePath());
  // Profile should be already deleted.
  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(contents_profile_path);
  EXPECT_EQ(entry, nullptr);

  EXPECT_EQ(initial_profile_count, g_browser_process->profile_manager()
                                       ->GetProfileAttributesStorage()
                                       .GetNumberOfProfiles());
}

IN_PROC_BROWSER_TEST_F(ProfilePickerEnterpriseCreationFlowBrowserTest,
                       CreateSignedInProfileSigninAlreadyExists_CancelSwitch) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  const GaiaId test_gaia_id =
      signin::GetTestGaiaIdForEmail("joe.consumer@gmail.com");

  // Create a pre-existing profile syncing with the same account as the profile
  // being created.
  base::FilePath other_path = CreateNewProfileWithoutBrowser();
  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  ProfileAttributesEntry* other_entry =
      storage.GetProfileAttributesWithPath(other_path);
  ASSERT_NE(other_entry, nullptr);
  // Fake sync is enabled in this profile with Joe's account.
  other_entry->SetAuthInfo(test_gaia_id, u"joe.consumer@gmail.com",
                           /*is_consented_primary_account=*/true);

  size_t initial_profile_count = g_browser_process->profile_manager()
                                     ->GetProfileAttributesStorage()
                                     .GetNumberOfProfiles();

  GURL expected_switch_url("chrome://profile-picker/profile-switch");
  // The profile switch path is expected to be appended to the profile picker
  // switch url.
  expected_switch_url = net::AppendQueryParameter(
      expected_switch_url, "profileSwitchPath", base::ToString(other_path));

  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in profile switch screen getting displayed.
  Profile* contents_profile = SignInForNewProfile(
      expected_switch_url, "joe.consumer@gmail.com", "Joe",
      kNoHostedDomainFound, /*start_on_management_page=*/false,
      /*is_supervised_profile=*/false,
      /*should_have_primary_account=*/false);
  base::FilePath contents_profile_path = contents_profile->GetPath();

  // Simulate clicking on the cancel button.
  ProfileDeletionObserver observer;
  ProfilePickerHandler* handler = profile_picker_handler();
  base::ListValue args;
  handler->HandleCancelProfileSwitch(args);

  // Check expectations when the profile creation flow is done.
  WaitForPickerClosed();
  observer.Wait();

  // Only one browser should be displayed.
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);

  EXPECT_FALSE(contents_profile->IsSystemProfile());
  // The sign-in profile should be marked for deletion.
  IsProfileDirectoryMarkedForDeletion(contents_profile_path);

  EXPECT_EQ(initial_profile_count, g_browser_process->profile_manager()
                                       ->GetProfileAttributesStorage()
                                       .GetNumberOfProfiles());
}

IN_PROC_BROWSER_TEST_F(
    ProfilePickerEnterpriseCreationFlowBrowserTest,
    CreateSignedInProfileSigninAlreadyExistsConfirmSwitchLockedReauth) {
  // Ensure `ForceSigninVerifier` sees an online connection even in network-
  // isolated test environments so it immediately evaluates the invalid token.
  content::NetworkConnectionChangeSimulator().SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_ETHERNET);
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
  constexpr char kEmail[] = "joe.consumer@gmail.com";

  // Create a pre-existing profile signed in with the same account and an
  // invalid refresh token so ForceSignin requires reauth.
  base::FilePath other_path = CreateNewProfileWithoutBrowser();
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  Profile* other_profile = profile_manager->GetProfileByPath(other_path);
  ASSERT_NE(other_profile, nullptr);
  signin::IdentityManager* other_identity_manager =
      IdentityManagerFactory::GetForProfile(other_profile);
  signin::MakePrimaryAccountAvailable(other_identity_manager, kEmail,
                                      signin::ConsentLevel::kSignin);
  signin::SetInvalidRefreshTokenForPrimaryAccount(other_identity_manager);

  ProfileAttributesStorage& storage =
      profile_manager->GetProfileAttributesStorage();
  ProfileAttributesEntry* other_entry =
      storage.GetProfileAttributesWithPath(other_path);
  ASSERT_NE(other_entry, nullptr);
  size_t initial_profile_count = storage.GetNumberOfProfiles();

  GURL expected_switch_url("chrome://profile-picker/profile-switch");
  expected_switch_url = net::AppendQueryParameter(
      expected_switch_url, "profileSwitchPath", base::ToString(other_path));

  Profile* contents_profile = SignInForNewProfile(
      expected_switch_url, kEmail, "Joe", kNoHostedDomainFound,
      /*start_on_management_page=*/false,
      /*is_supervised_profile=*/false,
      /*should_have_primary_account=*/false);
  base::FilePath contents_profile_path = contents_profile->GetPath();

  // Lock the target profile under ForceSignin before confirming the switch.
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  other_entry->LockForceSigninProfile(true);
  ASSERT_TRUE(other_entry->IsSigninRequired());

  ProfileDeletionObserver deletion_observer;
  ConfirmProfileSwitch(other_path);

  // Confirming the switch resets back to the main picker step, deletes the
  // temporary sign-in profile, and transitions to the reauth flow without
  // opening a browser window for the locked profile.
  WaitForLoadStop(GetChromeReauthURL(kEmail));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_TRUE(AreNativeToolbarSigninButtonsVisible());
  deletion_observer.Wait();
  EXPECT_EQ(storage.GetProfileAttributesWithPath(contents_profile_path),
            nullptr);
  EXPECT_EQ(storage.GetNumberOfProfiles(), initial_profile_count);
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
  EXPECT_TRUE(other_entry->IsSigninRequired());

  // Navigating back from reauth returns to the main Profile Picker view with
  // pruned history rather than the `/profile-switch` screen.
  SimulateNavigateBack();
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_FALSE(AreNativeToolbarSigninButtonsVisible());
  EXPECT_FALSE(web_contents()->GetController().CanGoBack());
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
}

IN_PROC_BROWSER_TEST_F(
    ProfilePickerEnterpriseCreationFlowBrowserTest,
    CreateSignedInProfileSigninAlreadyExistsConfirmSwitchLockedErrorDialog) {
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
  constexpr char kEmail[] = "joe.consumer@gmail.com";

  // Create a pre-existing signed-in profile, activate it so its ActiveTime is
  // non-null, and unload it from memory while retaining its attributes entry.
  base::FilePath other_path = CreateNewProfileWithoutBrowser();
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  Profile* other_profile = profile_manager->GetProfileByPath(other_path);
  ASSERT_NE(other_profile, nullptr);
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(other_profile), kEmail,
      signin::ConsentLevel::kSignin);

  ProfileDestructionWaiter profile_destruction_waiter(other_profile);
  BrowserWindowInterface* extra_browser = CreateBrowser(other_profile);
  CloseBrowserSynchronously(extra_browser);
  profile_destruction_waiter.Wait();
  other_profile = nullptr;
  ASSERT_EQ(profile_manager->GetProfileByPath(other_path), nullptr);

  ProfileAttributesStorage& storage =
      profile_manager->GetProfileAttributesStorage();
  ProfileAttributesEntry* other_entry =
      storage.GetProfileAttributesWithPath(other_path);
  ASSERT_NE(other_entry, nullptr);
  ASSERT_FALSE(other_entry->GetActiveTime().is_null());
  ASSERT_FALSE(other_entry->GetGAIAId().empty());
  size_t initial_profile_count = storage.GetNumberOfProfiles();

  GURL expected_switch_url("chrome://profile-picker/profile-switch");
  expected_switch_url = net::AppendQueryParameter(
      expected_switch_url, "profileSwitchPath", base::ToString(other_path));

  Profile* contents_profile = SignInForNewProfile(
      expected_switch_url, kEmail, "Joe", kNoHostedDomainFound,
      /*start_on_management_page=*/false,
      /*is_supervised_profile=*/false,
      /*should_have_primary_account=*/false);
  base::FilePath contents_profile_path = contents_profile->GetPath();

  // Lock the unloaded profile under ForceSignin and restrict allowed usernames
  // so loading `other_path` clears its primary account and surfaces the
  // `ReauthNotAllowed` error dialog on `#mainView`.
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  other_entry->LockForceSigninProfile(true);
  g_browser_process->local_state()->SetString(
      prefs::kGoogleServicesUsernamePattern, "*@corp.com");

  ProfileDeletionObserver deletion_observer;
  ConfirmProfileSwitch(other_path);

  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  deletion_observer.Wait();
  EXPECT_EQ(storage.GetProfileAttributesWithPath(contents_profile_path),
            nullptr);
  EXPECT_EQ(storage.GetNumberOfProfiles(), initial_profile_count);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsSigninErrorDialogShown(web_contents()); }));
  ForceSigninUIError::UiTexts expected_errors =
      ForceSigninUIError::ReauthNotAllowed().GetErrorTexts();
  EXPECT_EQ(GetSigninErrorDialogTitleText(web_contents()),
            expected_errors.first);
  EXPECT_EQ(GetSigninErrorDialogBodyText(web_contents()),
            expected_errors.second);
  EXPECT_FALSE(web_contents()->GetController().CanGoBack());
  EXPECT_TRUE(other_entry->IsSigninRequired());
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);

  // A duplicate `confirmProfileSwitch` message while on `Step::kProfilePicker`
  // (outside `Step::kAccountSelection`) is ignored safely.
  ConfirmProfileSwitch(other_path);
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_TRUE(other_entry->IsSigninRequired());
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerEnterpriseCreationFlowBrowserTest,
                       ConfirmProfileSwitchLockedIgnoredInNonClassicFlow) {
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);

  base::FilePath locked_path = CreateNewProfileWithoutBrowser();
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(locked_path);
  ASSERT_NE(entry, nullptr);
  entry->SetIsGlicEligible(true);

  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  entry->LockForceSigninProfile(true);
  ASSERT_TRUE(entry->IsSigninRequired());

  // Open the picker in a non-classic flow (`ProfilePickerGlicFlowController`).
  // Sending `confirmProfileSwitch` for a locked profile must be a safe no-op
  // without downcasting `flow_controller_` to `ProfilePickerFlowController`.
  ProfilePicker::Show(ProfilePicker::Params::ForGlicManager(base::DoNothing()));
  WaitForLoadStop(GURL("chrome://profile-picker/"));
  ASSERT_TRUE(ProfilePicker::IsOpen());

  ConfirmProfileSwitch(locked_path);
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_TRUE(entry->IsSigninRequired());
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerEnterpriseCreationFlowBrowserTest,
                       CreateSignedInProfileWithSuggestedTwoFactorAuthSetup) {
  const GURL kTwoFactorIntersitialUrl(
      "https://myaccount.google.com/interstitials/twosvrequired?query=value");

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  Profile* profile_being_created = StartDiceSignIn();

  // Add an account - simulate a successful Gaia sign-in.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_being_created);
  AccountInfo account_info = signin::MakeAccountAvailable(
      identity_manager,
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .WithAccessPoint(signin_metrics::AccessPoint::kUserManager)
          .Build("joe.acme@gmail.com"));
  MakeHistorySyncOptinUiAvailable(*identity_manager, account_info);
  ASSERT_TRUE(identity_manager->HasAccountWithRefreshToken(
      account_info.GetAccountId()));

  signin::UpdateAccountInfoForAccount(
      identity_manager,
      /*account_info=*/FillAccountInfo(account_info.GetCoreAccountInfo(), "Joe",
                                       "acme.com"));
  identity_manager->GetPrimaryAccountMutator()->SetPrimaryAccount(
      account_info.GetAccountId(), signin::ConsentLevel::kSignin,
      signin_metrics::AccessPoint::kUserManager);

  // Redirect the web contents to a the two factor intersitial authentication
  // page.
  web_contents()->GetController().LoadURL(
      kTwoFactorIntersitialUrl, content::Referrer(),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());

  WaitForLoadStop(GetManagedUserProfileNoticeUrl());
  profiles::testing::ExpectPickerManagedUserNoticeScreenTypeAndProceed(
      /*expected_type=*/ManagedUserProfileNoticeUI::ScreenType::kProfilePicker,
      /*choice=*/signin::SIGNIN_CHOICE_NEW_PROFILE);

  WaitForLoadStop(GetHistorySyncOptinURL());
  // Simulate closing the UI with "No, thanks".
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();
  WaitForPickerClosed();
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();

  WaitForBrowserUrl(kTwoFactorIntersitialUrl,
                    new_browser->GetTabStripModel()->GetActiveWebContents());

  // Explicitly close the browser to avoid crash during teardown. Prevent
  // `profile_being_created` from being destroyed before we have the opportunity
  // to test attributes.
  ScopedProfileKeepAlive profile_keep_alive(
      profile_being_created, ProfileKeepAliveOrigin::kBackgroundMode);
  CloseBrowserSynchronously(new_browser);

  // Check expectations when the profile creation flow is done.
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_NE(entry->GetGAIAId(), GaiaId());
  EXPECT_FALSE(entry->IsEphemeral());
  EXPECT_EQ(entry->GetLocalProfileName(), u"acme.com");

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_being_created);
  EXPECT_FALSE(entry->IsAuthenticated());
  EXPECT_FALSE(sync_service->HasSyncConsent());
}

// TODO(crbug.com/40197102): Extend this test to support mirror.
IN_PROC_BROWSER_TEST_F(ProfilePickerEnterpriseCreationFlowBrowserTest,
                       CreateSignedInProfileWithSyncDisabled) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  Profile* profile_being_created = StartDiceSignIn();

  // Set the device as managed in prefs.
  profile_being_created->GetPrefs()->SetBoolean(
      syncer::prefs::internal::kSyncManaged, true);
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_being_created);

  // Consumer-looking gmail address avoids code that forces the sync service to
  // actually start which would add overhead in mocking further stuff.
  // Enterprise domain needed for this profile being detected as Work.
  FinishDiceSignIn(profile_being_created, "joe.enterprise@gmail.com", "Joe",
                   "enterprise.com");

  // Wait for the sign-in to propagate to the flow, resulting in managed user
  // notice screen getting displayed.
  WaitForLoadStop(GetManagedUserProfileNoticeUrl());

  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  profiles::testing::ExpectPickerManagedUserNoticeScreenTypeAndProceed(
      /*expected_type=*/ManagedUserProfileNoticeUI::ScreenType::kProfilePicker,
      /*choice=*/signin::SIGNIN_CHOICE_NEW_PROFILE);

  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());
  WaitForPickerClosed();

  // Check expectations when the profile creation flow is done.
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(entry->IsEphemeral());
  EXPECT_EQ(entry->GetLocalProfileName(), u"enterprise.com");

  // Sync is disabled.
  EXPECT_NE(entry->GetGAIAId(), GaiaId());
  EXPECT_FALSE(sync_service->IsSyncFeatureEnabled());
  EXPECT_EQ(
      ThemeServiceFactory::GetForProfile(profile_being_created)->GetUserColor(),
      kProfileColor);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerEnterpriseCreationFlowBrowserTest, Cancel) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in managed user notice screen getting displayed.
  // Consumer-looking gmail address avoids code that forces the sync service to
  // actually start which would add overhead in mocking further stuff.
  // Enterprise domain needed for this profile being detected as Work.
  Profile* profile_being_created =
      SignInForNewProfile(GetManagedUserProfileNoticeUrl(),
                          "joe.enterprise@gmail.com", "Joe", "enterprise.com");
  base::FilePath profile_being_created_path = profile_being_created->GetPath();

  // Wait for the sign-in to propagate to the flow, resulting in managed user
  // notice screen getting displayed.
  WaitForLoadStop(GetManagedUserProfileNoticeUrl());

  ProfileDeletionObserver observer;
  profiles::testing::ExpectPickerManagedUserNoticeScreenTypeAndProceed(
      /*expected_type=*/ManagedUserProfileNoticeUI::ScreenType::kProfilePicker,
      /*choice=*/signin::SIGNIN_CHOICE_CANCEL);

  // As the profile creation flow was opened directly, the window is closed now.
  WaitForPickerClosed();
  observer.Wait();

  // The profile entry is deleted
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created_path);
  EXPECT_EQ(entry, nullptr);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerEnterpriseCreationFlowBrowserTest,
                       CancelFromPicker) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in managed user notice screen getting displayed.
  // Consumer-looking gmail address avoids code that forces the sync service to
  // actually start which would add overhead in mocking further stuff.
  // Enterprise domain needed for this profile being detected as Work.
  Profile* profile_being_created =
      SignInForNewProfile(GetManagedUserProfileNoticeUrl(),
                          "joe.enterprise@gmail.com", "Joe", "enterprise.com",
                          /*start_on_management_page=*/true);
  base::FilePath profile_being_created_path = profile_being_created->GetPath();

  // Wait for the sign-in to propagate to the flow, resulting in managed user
  // notice screen getting displayed.
  WaitForLoadStop(GetManagedUserProfileNoticeUrl());

  ProfileDeletionObserver observer;
  profiles::testing::ExpectPickerManagedUserNoticeScreenTypeAndProceed(
      /*expected_type=*/ManagedUserProfileNoticeUI::ScreenType::kProfilePicker,
      /*choice=*/signin::SIGNIN_CHOICE_CANCEL);

  // As the management page was opened, the picker returns to it.
  WaitForLoadStop(GURL("chrome://profile-picker"));
  observer.Wait();

  // The profile entry is deleted
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created_path);
  EXPECT_EQ(entry, nullptr);
}

class ProfilePickerCreationFlowEphemeralProfileBrowserTest
    : public ProfilePickerCreationFlowBrowserTest,
      public testing::WithParamInterface<ForceEphemeralProfilesPolicy> {
 public:
  ProfilePickerCreationFlowEphemeralProfileBrowserTest() = default;

  ForceEphemeralProfilesPolicy GetForceEphemeralProfilesPolicy() const {
    return GetParam();
  }

  bool AreEphemeralProfilesForced() const {
    return GetForceEphemeralProfilesPolicy() ==
           ForceEphemeralProfilesPolicy::kEnabled;
  }

  // Check that the policy was correctly applied to the preference.
  void CheckPolicyApplied(Profile* profile) {
    EXPECT_EQ(profile->GetPrefs()->GetBoolean(prefs::kForceEphemeralProfiles),
              AreEphemeralProfilesForced());
  }

  static ProfileManager* profile_manager() {
    return g_browser_process->profile_manager();
  }

  // Checks if a profile matching `name` exists in the profile manager.
  bool ProfileWithNameExists(const std::u16string& name) {
    for (const auto* entry : profile_manager()
                                 ->GetProfileAttributesStorage()
                                 .GetAllProfilesAttributes()) {
      if (entry->GetLocalProfileName() == name) {
        return true;
      }
    }
    return false;
  }

  // Checks if the original profile (the initial profile existing at the start
  // of the test) exists in the profile manager.
  bool OriginalProfileExists() {
    return ProfileWithNameExists(kOriginalProfileName);
  }

  void SetUpInProcessBrowserTestFixture() override {
    ForceEphemeralProfilesPolicy policy = GetForceEphemeralProfilesPolicy();

    if (policy != ForceEphemeralProfilesPolicy::kUnset) {
      policy::PolicyMap policy_map;
      policy_map.Set(
          policy::key::kForceEphemeralProfiles, policy::POLICY_LEVEL_MANDATORY,
          policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
          base::Value(policy == ForceEphemeralProfilesPolicy::kEnabled),
          nullptr);
      policy_provider_.UpdateChromePolicy(policy_map);

      policy_provider_.SetDefaultReturns(
          /*is_initialization_complete_return=*/true,
          /*is_first_policy_load_complete_return=*/true);
      policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
          &policy_provider_);
    }

    ProfilePickerCreationFlowBrowserTest::SetUpInProcessBrowserTestFixture();
  }

  void SetUpOnMainThread() override {
    ProfilePickerCreationFlowBrowserTest::SetUpOnMainThread();
    if (GetTestPreCount() == 1) {
      // Only called in "PRE_" tests, to set a name to the starting profile.
      ProfileAttributesEntry* entry =
          profile_manager()
              ->GetProfileAttributesStorage()
              .GetProfileAttributesWithPath(browser()->GetProfile()->GetPath());
      ASSERT_NE(entry, nullptr);
      entry->SetLocalProfileName(kOriginalProfileName,
                                 entry->IsUsingDefaultName());
    }
    CheckPolicyApplied(browser()->GetProfile());
  }

 private:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
};

// Flaky on Windows: https://crbug.com/40196889.
#if BUILDFLAG(IS_WIN)
#define MAYBE_PRE_Signin DISABLED_PRE_Signin
#define MAYBE_Signin DISABLED_Signin
#else
#define MAYBE_PRE_Signin PRE_Signin
#define MAYBE_Signin Signin
#endif
// Checks that the new profile is no longer ephemeral at the end of the flow and
// still exists after restart.
IN_PROC_BROWSER_TEST_P(ProfilePickerCreationFlowEphemeralProfileBrowserTest,
                       MAYBE_PRE_Signin) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_EQ(1u, profile_manager()->GetNumberOfProfiles());
  ASSERT_TRUE(OriginalProfileExists());

  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in history sync optin screen getting displayed.
  Profile* profile_being_created = SignInForNewProfile(
      GetHistorySyncOptinURL(), "joe.consumer@gmail.com", "Joe");

  // Check that the profile is ephemeral, regardless of the policy.
  ProfileAttributesEntry* entry =
      profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_TRUE(entry->IsEphemeral());
  EXPECT_TRUE(entry->IsOmitted());

  // Simulate closing the UI with "No, thanks".
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  RejectHistoryOptin();
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());

  WaitForPickerClosed();
  EXPECT_EQ(2u, profile_manager()->GetNumberOfProfiles());
  EXPECT_EQ(entry->GetLocalProfileName(), u"Joe");
  // The profile is no longer ephemeral, unless the policy is enabled.
  EXPECT_EQ(entry->IsEphemeral(), AreEphemeralProfilesForced());
  EXPECT_FALSE(entry->IsOmitted());
  // The preference is consistent with the policy.
  CheckPolicyApplied(profile_being_created);
}

IN_PROC_BROWSER_TEST_P(ProfilePickerCreationFlowEphemeralProfileBrowserTest,
                       MAYBE_Signin) {
  if (AreEphemeralProfilesForced()) {
    // If the policy is set, all profiles should have been deleted.
    EXPECT_EQ(1u, profile_manager()->GetNumberOfProfiles());
    // The current profile is not the one that was created in the previous run.
    EXPECT_FALSE(ProfileWithNameExists(u"Joe"));
    EXPECT_FALSE(OriginalProfileExists());
    return;
  }

  // If the policy is disabled or unset, the two profiles are still here.
  EXPECT_EQ(2u, profile_manager()->GetNumberOfProfiles());
  EXPECT_TRUE(ProfileWithNameExists(u"Joe"));
  EXPECT_TRUE(OriginalProfileExists());
}

// Flaky on Windows: https://crbug.com/40196889.
#if BUILDFLAG(IS_WIN)
#define MAYBE_PRE_ExitDuringSignin DISABLED_PRE_ExitDuringSignin
#define MAYBE_ExitDuringSignin DISABLED_ExitDuringSignin
#else
#define MAYBE_PRE_ExitDuringSignin PRE_ExitDuringSignin
#define MAYBE_ExitDuringSignin ExitDuringSignin
#endif
// Checks that the new profile is deleted on next startup if Chrome exits during
// the signin flow.
IN_PROC_BROWSER_TEST_P(ProfilePickerCreationFlowEphemeralProfileBrowserTest,
                       MAYBE_PRE_ExitDuringSignin) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_EQ(1u, profile_manager()->GetNumberOfProfiles());
  ASSERT_TRUE(OriginalProfileExists());
  Profile* profile_being_created = StartDiceSignIn();

  // Check that the profile is ephemeral, regardless of the policy.
  ProfileAttributesEntry* entry =
      profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_TRUE(entry->IsEphemeral());
  EXPECT_TRUE(entry->IsOmitted());
  // Exit Chrome while still in the signin flow.
}

IN_PROC_BROWSER_TEST_P(ProfilePickerCreationFlowEphemeralProfileBrowserTest,
                       MAYBE_ExitDuringSignin) {
  // The profile was deleted, regardless of the policy.
  EXPECT_EQ(1u, profile_manager()->GetNumberOfProfiles());
  // The other profile still exists.
  EXPECT_NE(AreEphemeralProfilesForced(), OriginalProfileExists());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ProfilePickerCreationFlowEphemeralProfileBrowserTest,
    testing::Values(ForceEphemeralProfilesPolicy::kUnset,
                    ForceEphemeralProfilesPolicy::kDisabled,
                    ForceEphemeralProfilesPolicy::kEnabled));

// Only MacOS has a keyboard shortcut to exit Chrome.
#if BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       HistorySyncOptinExitChromeTest) {
  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in history sync optin screen getting displayed.
  SignInForNewProfile(GetHistorySyncOptinURL(), "joe.consumer@gmail.com",
                      "Joe");
  EXPECT_TRUE(ProfilePicker::IsOpen());

  // Exit the view (Cmd-Q).
  view()->AcceleratorPressed(ui::Accelerator(ui::VKEY_Q, ui::EF_COMMAND_DOWN));
  WaitForPickerClosed();
  EXPECT_TRUE(browser_shutdown::IsTryingToQuit());
}
#endif

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest,
                       HistorySyncOptinNavigateBackTest) {
  // Simulate a successful sign-in and wait for the sign-in to propagate to the
  // flow, resulting in history sync optin screen getting displayed.
  SignInForNewProfile(GetHistorySyncOptinURL(), "joe.consumer@gmail.com",
                      "Joe");
  EXPECT_TRUE(ProfilePicker::IsOpen());

  // Navigate back does nothing.
  SimulateNavigateBack();

  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowBrowserTest, GlicPickProfile) {
  size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();

  base::FilePath new_profile_path = CreateNewProfileAndUnload();

  // Enable Glic.
  ProfileAttributesEntry* new_entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(new_profile_path);
  ASSERT_TRUE(new_entry);
  new_entry->SetIsGlicEligible(true);

  // Open the picker with Glic version.
  base::MockCallback<base::OnceCallback<void(Profile*)>> picked_profile_mock;
  EXPECT_CALL(picked_profile_mock, Run(_))
      .WillOnce([&new_profile_path](Profile* profile) {
        EXPECT_TRUE(profile);
        EXPECT_EQ(profile->GetPath(), new_profile_path);
        EXPECT_TRUE(
            g_browser_process->profile_manager()->HasKeepAliveForTesting(
                profile, ProfileKeepAliveOrigin::kWaitingForGlicView));
      });

  ProfilePicker::Show(
      ProfilePicker::Params::ForGlicManager(picked_profile_mock.Get()));
  WaitForLoadStop(GURL("chrome://profile-picker/"));

  ProfileWaiter profile_waiter;
  // Pick the newly created profile.
  OpenProfileFromPicker(new_profile_path, /*open_edit_profile=*/false);

  // Picked profile should now load.
  Profile* loaded_profile = profile_waiter.WaitForProfileAdded();
  EXPECT_EQ(loaded_profile->GetPath(), new_profile_path);

  WaitForPickerClosed();

  // No new browser were added.
  EXPECT_EQ(initial_browser_count,
            GlobalBrowserCollection::GetInstance()->GetSize());
}

struct GlicTestParam {
  bool profiles_are_glic_eligible;
  std::string expected_learn_more_url;
};

const base::NoDestructor kGlicTestParams(std::to_array<GlicTestParam>({
    {
        .profiles_are_glic_eligible = false,
        .expected_learn_more_url = chrome::kSigninOnDesktopLearnMoreURL,
    },
    {
        .profiles_are_glic_eligible = true,
        .expected_learn_more_url = chrome::kAddNewProfileOnDesktopLearnMoreURL,
    },
}));

class ProfilePickerWithGlicParamBrowserTest
    : public ProfilePickerCreationFlowBrowserTest,
      public testing::WithParamInterface<GlicTestParam> {};

IN_PROC_BROWSER_TEST_P(ProfilePickerWithGlicParamBrowserTest,
                       GlicLearnMoreClicked) {
  ScopedKeepAlive keep_alive{KeepAliveOrigin::BACKGROUND_MODE_MANAGER,
                             KeepAliveRestartOption::DISABLED};

  std::vector<ProfileAttributesEntry*> entries =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetAllProfilesAttributes();
  ASSERT_EQ(entries.size(), 1u);
  ProfileAttributesEntry* profile_entry = entries[0];
  ASSERT_TRUE(profile_entry);
  profile_entry->SetIsGlicEligible(GetParam().profiles_are_glic_eligible);

  base::FilePath initial_profile_path = browser()->GetProfile()->GetPath();
  // Destroy the current profile to make sure no profiles are loaded.
  ProfileDestructionWaiter profile_destruction_waiter(browser()->GetProfile());
  CloseBrowserSynchronously(browser());
  profile_destruction_waiter.Wait();
  ASSERT_EQ(0u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_THAT(g_browser_process->profile_manager()->GetLoadedProfiles(),
              testing::IsEmpty());

  // Open the picker with Glic version.
  ProfilePicker::Show(ProfilePicker::Params::ForGlicManager(base::DoNothing()));
  WaitForLoadStop(GURL("chrome://profile-picker/"));

  profile_picker_handler()->HandleOnLearnMoreClicked(base::ListValue());
  BrowserWindowInterface* new_browser = ui_test_utils::WaitForBrowserToOpen();
  EXPECT_TRUE(new_browser);
  EXPECT_EQ(new_browser->GetProfile()->GetPath(), initial_profile_path);

  ui_test_utils::TabAddedWaiter tab_waiter(new_browser);
  content::WebContents* learn_more_content = tab_waiter.Wait();
  EXPECT_EQ(learn_more_content->GetURL(), GetParam().expected_learn_more_url);
}

INSTANTIATE_TEST_SUITE_P(,
                         ProfilePickerWithGlicParamBrowserTest,
                         testing::ValuesIn(*kGlicTestParams),
                         [](const auto& info) {
                           return info.param.profiles_are_glic_eligible
                                      ? "GlicEligibleProfiles"
                                      : "GlicIneligibleProfiles";
                         });

// Tests a mode of the SyncService where the changes are propagated through the
// file system rather than the Google servers.
class ProfilePickerCreationFlowRoamingProfileBrowserTest
    : public ProfilePickerCreationFlowBrowserTest {
 public:
  ProfilePickerCreationFlowRoamingProfileBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        syncer::kSyncDisableLocalSyncBackend);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ProfilePickerCreationFlowBrowserTest::SetUpCommandLine(command_line);

    // By default on Window OS local sync backend uses roaming profile. It can
    // lead to problems if some tests run simultaneously and use the same
    // roaming profile.
    EXPECT_TRUE(local_sync_backend_dir_.CreateUniqueTempDir());
    base::FilePath file = local_sync_backend_dir_.GetPath().Append(
        FILE_PATH_LITERAL("profile.pb"));
    command_line->AppendSwitchASCII(switches::kLocalSyncBackendDir,
                                    file.MaybeAsASCII());
    command_line->AppendSwitch(switches::kEnableLocalSyncBackend);
    command_line->AppendSwitchASCII(syncer::kSyncDeferredStartupTimeoutSeconds,
                                    "0");
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedTempDir local_sync_backend_dir_;
};

// Create a signed-in profile when roaming profiles are enabled.
// Regression test for crbug.com/448888641
IN_PROC_BROWSER_TEST_F(ProfilePickerCreationFlowRoamingProfileBrowserTest,
                       CreateSignedInProfile) {
  base::HistogramTester histogram_tester;

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);

  Profile* profile_being_created =
      StartDiceSignIn(/*start_on_management_page=*/false);
  FinishDiceSignIn(profile_being_created, "joe.consumer@gmail.com", "Joe",
                   kNoHostedDomainFound,
                   /*is_supervised_profile=*/false,
                   /*should_have_primary_account=*/true);

  // History optin screen is skipped.
  // This should not crash (crbug.com/448888641).
  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  WaitForBrowserUrl(GURL("chrome://newtab/"),
                    new_browser->GetTabStripModel()->GetActiveWebContents());

  // Check expectations when the profile creation flow is done.
  WaitForPickerClosed();

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_being_created->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(entry->IsEphemeral());
  EXPECT_EQ(entry->GetLocalProfileName(), u"Joe");

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_being_created);
  EXPECT_FALSE(entry->IsAuthenticated());
  EXPECT_FALSE(sync_service->HasSyncConsent());
}

class SigninErrorProfilePickerBrowserTest
    : public ProfilePickerCreationFlowBrowserTest {
 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kSupportErrorsInProfilePicker};
};

// Tests that a signin error from a GoogleServiceAuthError shows the error
// dialog in the picker.
IN_PROC_BROWSER_TEST_F(SigninErrorProfilePickerBrowserTest,
                       FromGoogleServiceAuthError) {
  constexpr char kEmail[] = "test@gmail.com";
  base::HistogramTester histogram_tester;

  // Start the sign in.
  StartDiceSignIn();
  ASSERT_TRUE(ProfilePicker::IsOpen());

  content::WebContents* signin_web_contents = web_contents();
  auto auth_error = GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
      GoogleServiceAuthError::InvalidGaiaCredentialsReason::
          CREDENTIALS_REJECTED_BY_SERVER);

  {
    // Simulate Dice token exchange failure in a scope, to avoid having
    // `process_dice_header_delegate_impl` point to a dangling
    // `signin_web_contents` after the latter is destroyed.
    std::unique_ptr<ProcessDiceHeaderDelegateImpl>
        process_dice_header_delegate_impl =
            ProcessDiceHeaderDelegateImpl::Create(signin_web_contents);
    process_dice_header_delegate_impl->HandleTokenExchangeFailure(kEmail,
                                                                  auth_error);
  }

  content::WebContents* picker_web_contents =
      ProfilePicker::GetWebViewForTesting()->GetWebContents();
  // The picker shows an error dialog.
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_TRUE(IsSigninErrorDialogShown(picker_web_contents));
  SigninUIError signin_error =
      SigninUIError::FromGoogleServiceAuthError(kEmail, auth_error);
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_SIGNIN_ERROR_EMAIL_TITLE,
                                       u"test@gmail.com"),
            GetSigninErrorDialogTitleText(picker_web_contents));
  EXPECT_EQ(signin_error.message(),
            GetSigninErrorDialogBodyText(picker_web_contents));
  EXPECT_TRUE(ClickSigninErrorDialogOkButton(picker_web_contents));
  EXPECT_FALSE(IsSigninErrorDialogShown(picker_web_contents));
  histogram_tester.ExpectBucketCount(
      "ProfilePicker.ProfilePickerFlow.SignInError",
      static_cast<int>(SigninUIError::Type::kFromGoogleServiceAuthError), 1);
}

// Whether the refreshed signin UI is enabled.
enum class SigninUi { kLegacy, kRefreshed };
// Whether `kReplaceManageProfileWithDialog` is enabled.
enum class ManageProfileUi { kSettingsPage, kDialog };

class ProfilePickerDeviceSignalsDisclaimerBrowserTest
    : public ProfilePickerCreationFlowBrowserTest,
      public testing::WithParamInterface<
          std::tuple<SigninUi, ManageProfileUi>> {
 public:
  ProfilePickerDeviceSignalsDisclaimerBrowserTest() {
    scoped_feature_list_.InitWithFeatureStates(
        {{policy::features::kDeviceSignalsBackfillDisclaimer, true},
         {switches::kFirstRunDesktopRefresh, UseRefreshedUi()},
         {switches::kFirstRunDesktopChoiceScreenRefresh, UseRefreshedUi()},
         {switches::kEnterpriseSigninDialogsRefresh, UseRefreshedUi()},
         {switches::kReplaceManageProfileWithDialog,
          ReplaceManageProfileWithDialog()}});
  }

  void SetUpOnMainThread() override {
    ProfilePickerCreationFlowBrowserTest::SetUpOnMainThread();

    // Create and set up a managed profile that requires the disclaimer.
    managed_profile_path_ = CreateNewProfileWithoutBrowser();
    Profile* managed_profile =
        g_browser_process->profile_manager()->GetProfile(managed_profile_path_);
    ASSERT_TRUE(managed_profile);

    auto* identity_manager =
        IdentityManagerFactory::GetForProfile(managed_profile);
    signin::MakePrimaryAccountAvailable(identity_manager, "email@example.com",
                                        signin::ConsentLevel::kSignin);

    enterprise_util::SetUserAcceptedAccountManagement(managed_profile, true);
    managed_profile->GetPrefs()->SetBoolean(
        device_signals::prefs::kDeviceSignalsPermanentConsentReceived, false);

    ProfileManagementDisclaimerServiceFactory::GetForProfile(managed_profile)
        ->SetBypassNoFirstRunForTesting(true);
  }

  const base::FilePath& managed_profile_path() const {
    return managed_profile_path_;
  }

  bool UseRefreshedUi() const {
    return std::get<SigninUi>(GetParam()) == SigninUi::kRefreshed;
  }

  bool ReplaceManageProfileWithDialog() const {
    return std::get<ManageProfileUi>(GetParam()) == ManageProfileUi::kDialog;
  }

  const ManagedUserProfileNoticeSelectors& selectors() const {
    return GetSelectors(UseRefreshedUi());
  }

  // URL of the device signals disclaimer shown for the managed profile,
  // matching the UI variant selected by the test parameter.
  GURL GetDisclaimerUrl() const {
    Profile* profile = g_browser_process->profile_manager()->GetProfileByPath(
        managed_profile_path_);
    return ManagedUserProfileNoticeUI::GetUrl(
        ManagedUserProfileNoticeUI::ScreenType::kDeviceSignalsDisclaimer,
        CHECK_DEREF(profile));
  }

  void ClickDisclaimerProceedButton() {
    content::WebContents* wc = web_contents();
    ASSERT_TRUE(wc);
    std::ignore = WaitForAndClickProceedButton(wc, selectors());
  }

  void ClickDisclaimerCancelButton() {
    content::WebContents* wc = web_contents();
    ASSERT_TRUE(wc);
    std::ignore = WaitForAndClickCancelButton(wc, selectors());
  }

  ::testing::AssertionResult ClickLearnMoreLink() {
    return WaitForAndClickLearnMoreLink(web_contents(), selectors());
  }

  const base::HistogramTester& histogram_tester() const {
    return histogram_tester_;
  }

  void WaitForDisclaimerInitialized() {
    ASSERT_TRUE(managed_user_profile_notice_test::WaitForScreenRendered(
        web_contents(), selectors().app, selectors().disclaimer));
    ManagedUserProfileNoticeHandler* handler =
        web_contents()
            ->GetWebUI()
            ->GetController()
            ->GetAs<ManagedUserProfileNoticeUI>()
            ->GetHandlerForTesting();
    ASSERT_TRUE(handler);
    base::test::TestFuture<void> js_allowed_future;
    handler->SetJavaScriptAllowedCallbackForTesting(
        js_allowed_future.GetCallback());
    ASSERT_TRUE(js_allowed_future.Wait());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::FilePath managed_profile_path_;
  base::HistogramTester histogram_tester_;
};

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       OpenProfileFromPickerProceed) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);

  WaitForLoadStop(GetDisclaimerUrl());
  ClickDisclaimerProceedButton();

  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  EXPECT_EQ(new_browser->GetProfile()->GetPath(), managed_profile_path());
  WaitForPickerClosed();
  EXPECT_TRUE(new_browser->GetProfile()->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  histogram_tester().ExpectBucketCount(
      kEnterpriseSignalsDisclaimerProfilePickerShown, true, 1);
  histogram_tester().ExpectUniqueSample(
      kEnterpriseSignalsDisclaimerProfilePickerResult,
      EnterpriseSignalsDisclaimerProfilePickerResult::kAccepted, 1);
}

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       OpenProfileFromPickerCancel) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);

  WaitForLoadStop(GetDisclaimerUrl());
  ClickDisclaimerCancelButton();

  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  Profile* managed_profile =
      g_browser_process->profile_manager()->GetProfile(managed_profile_path());
  EXPECT_FALSE(managed_profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  histogram_tester().ExpectBucketCount(
      kEnterpriseSignalsDisclaimerProfilePickerShown, true, 1);
  histogram_tester().ExpectUniqueSample(
      kEnterpriseSignalsDisclaimerProfilePickerResult,
      EnterpriseSignalsDisclaimerProfilePickerResult::kDeclined, 1);
}

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       OpenProfileFromPickerCancelAndReopen) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);

  WaitForLoadStop(GetDisclaimerUrl());
  ClickDisclaimerCancelButton();

  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  // Picking the profile again should re-show the disclaimer without crashing.
  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);
  WaitForLoadStop(GetDisclaimerUrl());
  EXPECT_TRUE(ProfilePicker::IsOpen());
}

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       OpenProfileFromPickerClosePicker) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);

  WaitForLoadStop(GetDisclaimerUrl());
  ProfilePicker::Hide();

  WaitForPickerClosed();
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  Profile* managed_profile =
      g_browser_process->profile_manager()->GetProfile(managed_profile_path());
  EXPECT_FALSE(managed_profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  histogram_tester().ExpectBucketCount(
      kEnterpriseSignalsDisclaimerProfilePickerShown, true, 1);
  histogram_tester().ExpectUniqueSample(
      kEnterpriseSignalsDisclaimerProfilePickerResult,
      EnterpriseSignalsDisclaimerProfilePickerResult::kProfilePickerClosed, 1);
}

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       OpenProfileFromPickerAlreadyConsented) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  Profile* managed_profile =
      g_browser_process->profile_manager()->GetProfile(managed_profile_path());
  managed_profile->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived, true);

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);

  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  EXPECT_EQ(new_browser->GetProfile()->GetPath(), managed_profile_path());
  WaitForPickerClosed();
  EXPECT_TRUE(new_browser->GetProfile()->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  histogram_tester().ExpectTotalCount(
      kEnterpriseSignalsDisclaimerProfilePickerShown, 0);
  histogram_tester().ExpectTotalCount(
      kEnterpriseSignalsDisclaimerProfilePickerResult, 0);
}

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       OpenProfileFromPickerOpensCommandLineUrls) {
  ProfilePicker::SetOpenCommandLineUrlsInNextProfileOpened(true);
  base::CommandLine::ForCurrentProcess()->AppendArg("https://www.google.com");
  base::CommandLine::ForCurrentProcess()->AppendArg("https://www.youtube.com");
  base::CommandLine::ForCurrentProcess()->AppendArg("https://www.gmail.com");

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);

  WaitForLoadStop(GetDisclaimerUrl());
  ClickDisclaimerProceedButton();

  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  EXPECT_EQ(new_browser->GetProfile()->GetPath(), managed_profile_path());
  ASSERT_EQ(4, new_browser->GetTabStripModel()->count());
  ASSERT_FALSE(ProfilePicker::GetOpenCommandLineUrlsInNextProfileOpened());
  WaitForPickerClosed();
  EXPECT_TRUE(new_browser->GetProfile()->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  histogram_tester().ExpectBucketCount(
      kEnterpriseSignalsDisclaimerProfilePickerShown, true, 1);
  histogram_tester().ExpectUniqueSample(
      kEnterpriseSignalsDisclaimerProfilePickerResult,
      EnterpriseSignalsDisclaimerProfilePickerResult::kAccepted, 1);
}

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       OpenProfileFromPickerLearnMoreClose) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  // Wait for popup browser to open when Learn More is clicked.
  ui_test_utils::BrowserCreatedObserver browser_creation_observer;

  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);
  WaitForLoadStop(GetDisclaimerUrl());

  ASSERT_TRUE(ClickLearnMoreLink());

  BrowserWindowInterface* const popup_browser =
      browser_creation_observer.Wait();
  ASSERT_TRUE(popup_browser);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Simulate the user clicking Close button and wait for destruction.
  ui_test_utils::BrowserDestroyedObserver browser_destroyed_observer(
      popup_browser);
  BrowserView::GetBrowserViewForBrowser(popup_browser)
      ->GetWidget()
      ->CloseWithReason(views::Widget::ClosedReason::kCloseButtonClicked);
  browser_destroyed_observer.Wait();

  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_TRUE(ProfilePicker::IsOpen());
  histogram_tester().ExpectBucketCount(
      kEnterpriseSignalsDisclaimerProfilePickerLearnMoreClicked, true, 1);
}

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       OpenProfileFromPickerLearnMoreOpenAndOpen) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  // Wait for popup browser to open when Learn More is clicked.
  ui_test_utils::BrowserCreatedObserver browser_creation_observer;

  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);
  WaitForLoadStop(GetDisclaimerUrl());

  ASSERT_TRUE(ClickLearnMoreLink());

  BrowserWindowInterface* const popup_browser =
      browser_creation_observer.Wait();
  ASSERT_TRUE(popup_browser);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  BrowserActiveStateManager::From(popup_browser)->DidBecomeInactive();
  widget()->Activate();

  // Click Learn More again.
  ASSERT_FALSE(ui_test_utils::IsBrowserActive(popup_browser));
  ASSERT_TRUE(ClickLearnMoreLink());

  // No new window should open, instead the existing popup should be focused.
  ui_test_utils::WaitUntilBrowserBecomeActive(popup_browser);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  histogram_tester().ExpectBucketCount(
      kEnterpriseSignalsDisclaimerProfilePickerLearnMoreClicked, true, 2);
}

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       OpenProfileFromPickerLearnMoreDoesNotRestoreSession) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  Profile* managed_profile =
      g_browser_process->profile_manager()->GetProfile(managed_profile_path());
  ASSERT_TRUE(managed_profile);

  // Set the profile startup setting to "Continue where you left off".
  SessionStartupPref pref(SessionStartupPref::LAST);
  SessionStartupPref::SetStartupPref(managed_profile, pref);

  // Temporarily grant consent so the modal dialog does not block opening
  // chrome://policy.
  managed_profile->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived, true);

  // Open a browser for the managed profile and navigate to chrome://policy so
  // there is a session to restore.
  BrowserWindowInterface* profile_browser = CreateBrowser(managed_profile);
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(profile_browser, GURL("chrome://policy")));

  // Reset consent back to false so the disclaimer flow can be tested.
  managed_profile->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived, false);

  ScopedProfileKeepAlive profile_keep_alive(
      managed_profile, ProfileKeepAliveOrigin::kBrowserWindow);
  CloseBrowserSynchronously(profile_browser);

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  // Wait for popup browser to open when Learn More is clicked.
  ui_test_utils::BrowserCreatedObserver browser_creation_observer;

  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);
  WaitForLoadStop(GetDisclaimerUrl());

  ASSERT_TRUE(ClickLearnMoreLink());

  BrowserWindowInterface* const popup_browser =
      browser_creation_observer.Wait();
  ASSERT_TRUE(popup_browser);

  // Verify that the managed profile is not restoring a session.
  EXPECT_FALSE(SessionRestore::IsRestoring(managed_profile));
  EXPECT_FALSE(SessionRestore::IsAnySessionRestored());

  // Verify that only the Learn More popup browser window and the default test
  // browser exist (no restored normal browser).
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(popup_browser->GetType(), BrowserWindowInterface::Type::TYPE_POPUP);
  EXPECT_TRUE(ProfilePicker::IsOpen());
  histogram_tester().ExpectBucketCount(
      kEnterpriseSignalsDisclaimerProfilePickerLearnMoreClicked, true, 1);
}

// Regression test for crbug.com/577950735.
IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       DuplicatePickProfileIgnoredDuringDisclaimer) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);
  WaitForLoadStop(GetDisclaimerUrl());

  // Picking the managed profile again while the device signals disclaimer is
  // already shown should fail cleanly without replacing the active step.
  ProfilePickerFlowDelegate* delegate = flow_delegate();
  ASSERT_NE(delegate, nullptr);
  base::test::TestFuture<bool> duplicate_pick_future;
  delegate->PickProfile(managed_profile_path(),
                        ProfilePicker::ProfilePickingArgs(),
                        duplicate_pick_future.GetCallback());
  EXPECT_FALSE(duplicate_pick_future.Get());
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(GetDisclaimerUrl(), web_contents()->GetLastCommittedURL());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // The active disclaimer flow should still complete normally.
  ClickDisclaimerCancelButton();
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
}

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       OpenProfileFromPickerProfileDeletedWhileLoading) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  profiles::testing::WaitForPickerUrl(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  Profile* managed_profile =
      g_browser_process->profile_manager()->GetProfileByPath(
          managed_profile_path());
  ASSERT_TRUE(managed_profile);
  ProfileDestructionWaiter destruction_waiter(managed_profile);

  // Start loading the device signals disclaimer, then immediately delete the
  // profile before the disclaimer WebUI finishes initializing.
  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);
  g_browser_process->profile_manager()
      ->GetDeleteProfileHelper()
      .MaybeScheduleProfileForDeletion(
          managed_profile_path(), base::DoNothing(),
          ProfileMetrics::DELETE_PROFILE_USER_MANAGER);

  destruction_waiter.Wait();
  profiles::testing::WaitForPickerUrl(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_FALSE(g_browser_process->profile_manager()
                   ->GetProfileAttributesStorage()
                   .GetProfileAttributesWithPath(managed_profile_path()));
  histogram_tester().ExpectBucketCount(
      kEnterpriseSignalsDisclaimerProfilePickerShown, true, 1);
  histogram_tester().ExpectUniqueSample(
      kEnterpriseSignalsDisclaimerProfilePickerResult,
      EnterpriseSignalsDisclaimerProfilePickerResult::
          kDismissedWithoutExplicitUserAction,
      1);
}

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       OpenProfileFromPickerProfileDeletedWhileShown) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  profiles::testing::WaitForPickerUrl(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  Profile* managed_profile =
      g_browser_process->profile_manager()->GetProfileByPath(
          managed_profile_path());
  ASSERT_TRUE(managed_profile);
  ProfileDestructionWaiter destruction_waiter(managed_profile);

  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/false);
  profiles::testing::WaitForPickerUrl(GetDisclaimerUrl());
  WaitForDisclaimerInitialized();

  g_browser_process->profile_manager()
      ->GetDeleteProfileHelper()
      .MaybeScheduleProfileForDeletion(
          managed_profile_path(), base::DoNothing(),
          ProfileMetrics::DELETE_PROFILE_USER_MANAGER);

  destruction_waiter.Wait();
  profiles::testing::WaitForPickerUrl(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_FALSE(g_browser_process->profile_manager()
                   ->GetProfileAttributesStorage()
                   .GetProfileAttributesWithPath(managed_profile_path()));
  histogram_tester().ExpectBucketCount(
      kEnterpriseSignalsDisclaimerProfilePickerShown, true, 1);
  histogram_tester().ExpectUniqueSample(
      kEnterpriseSignalsDisclaimerProfilePickerResult,
      EnterpriseSignalsDisclaimerProfilePickerResult::
          kDismissedWithoutExplicitUserAction,
      1);
}

IN_PROC_BROWSER_TEST_P(ProfilePickerDeviceSignalsDisclaimerBrowserTest,
                       PickMissingProfileAborts) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  profiles::testing::WaitForPickerUrl(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  g_browser_process->profile_manager()
      ->GetProfileAttributesStorage()
      .RemoveProfile(managed_profile_path());

  ProfilePickerFlowDelegate* delegate = flow_delegate();
  ASSERT_NE(delegate, nullptr);
  base::test::TestFuture<bool> pick_future;
  delegate->PickProfile(managed_profile_path(),
                        ProfilePicker::ProfilePickingArgs(),
                        pick_future.GetCallback());
  EXPECT_FALSE(pick_future.Get());

  EXPECT_TRUE(ProfilePicker::IsOpen());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  histogram_tester().ExpectTotalCount(
      kEnterpriseSignalsDisclaimerProfilePickerShown, 0);
  histogram_tester().ExpectTotalCount(
      kEnterpriseSignalsDisclaimerProfilePickerResult, 0);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ProfilePickerDeviceSignalsDisclaimerBrowserTest,
    testing::Combine(testing::Values(SigninUi::kLegacy, SigninUi::kRefreshed),
                     testing::Values(ManageProfileUi::kSettingsPage)),
    [](const testing::TestParamInfo<std::tuple<SigninUi, ManageProfileUi>>&
           info) {
      return std::get<SigninUi>(info.param) == SigninUi::kRefreshed
                 ? "Refreshed"
                 : "Legacy";
    });

// Runs with `kReplaceManageProfileWithDialog` enabled and disabled.
class ProfilePickerDeviceSignalsDisclaimerEditProfileBrowserTest
    : public ProfilePickerDeviceSignalsDisclaimerBrowserTest {};

IN_PROC_BROWSER_TEST_P(
    ProfilePickerDeviceSignalsDisclaimerEditProfileBrowserTest,
    OpenProfileFromPickerEditProfile) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
  WaitForLoadStop(GURL(chrome::kChromeUIProfilePickerUrl));
  EXPECT_TRUE(ProfilePicker::IsOpen());

  BrowserAddedWaiter browser_waiter(2u, BrowserAddedWaiter::ReturnMode::kNew);
  OpenProfileFromPicker(managed_profile_path(), /*open_edit_profile=*/true);

  WaitForLoadStop(GetDisclaimerUrl());
  ClickDisclaimerProceedButton();

  BrowserWindowInterface* const new_browser = browser_waiter.Wait();
  SigninViewController* controller = SigninViewController::From(new_browser);
  if (ReplaceManageProfileWithDialog()) {
    ASSERT_TRUE(
        base::test::RunUntil([&] { return controller->ShowsModalDialog(); }));
    EXPECT_EQ(
        GetProfileCustomizationStyle(
            controller->GetModalDialogWebContentsForTesting()->GetVisibleURL()),
        ProfileCustomizationStyle::kEditProfile);
  } else {
    WaitForBrowserUrl(GURL("chrome://settings/manageProfile"),
                      new_browser->GetTabStripModel()->GetActiveWebContents());
  }
  EXPECT_EQ(new_browser->GetProfile()->GetPath(), managed_profile_path());
  WaitForPickerClosed();
  EXPECT_TRUE(new_browser->GetProfile()->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  histogram_tester().ExpectBucketCount(
      kEnterpriseSignalsDisclaimerProfilePickerShown, true, 1);
  histogram_tester().ExpectUniqueSample(
      kEnterpriseSignalsDisclaimerProfilePickerResult,
      EnterpriseSignalsDisclaimerProfilePickerResult::kAccepted, 1);
  if (ReplaceManageProfileWithDialog()) {
    controller->CloseModalSignin();
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ProfilePickerDeviceSignalsDisclaimerEditProfileBrowserTest,
    testing::Combine(testing::Values(SigninUi::kLegacy, SigninUi::kRefreshed),
                     testing::Values(ManageProfileUi::kSettingsPage,
                                     ManageProfileUi::kDialog)),
    [](const testing::TestParamInfo<std::tuple<SigninUi, ManageProfileUi>>&
           info) {
      return base::StrCat(
          {std::get<SigninUi>(info.param) == SigninUi::kRefreshed ? "Refreshed"
                                                                  : "Legacy",
           std::get<ManageProfileUi>(info.param) == ManageProfileUi::kDialog
               ? "Dialog"
               : "SettingsPage"});
    });
