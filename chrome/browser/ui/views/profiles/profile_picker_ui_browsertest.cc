// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/signin/profile_picker_ui.h"

#include <array>
#include <variant>

#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/test/test_browser_ui.h"
#include "chrome/browser/ui/views/profiles/profile_management_step_controller.h"
#include "chrome/browser/ui/views/profiles/profile_picker_test_base.h"
#include "chrome/browser/ui/views/profiles/profile_picker_view_test_utils.h"
#include "chrome/browser/ui/views/profiles/profile_picker_web_contents_host.h"
#include "chrome/browser/ui/views/profiles/profiles_pixel_test_utils.h"
#include "chrome/browser/ui/webui/signin/profile_picker_handler.h"
#include "chrome/browser/ui/webui/signin/signin_ui_error.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/supervised_user/test_support/supervised_user_signin_test_utils.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/view_observer.h"

// Tests for the chrome://profile-picker/ WebUI page. They live here
// and not in the webui directory because they manipulate views.
namespace {
constexpr char kEmail[] = "joe@gmail.com";
constexpr char kOtherEmail[] = "other@gmail.com";
constexpr char kManagedEmail[] = "joework@example.com";
constexpr char kOtherManagedEmail[] = "otherwork@example.com";

struct ProfilePickerTestParam {
  PixelTestParam pixel_test_param;
  bool use_multiple_profiles = false;
  // Requires `use_multiple_profiles` to be enabled.
  bool has_supervised_user = false;
  bool disallow_profile_creation = false;
  bool use_glic_version = false;
  bool use_refreshed_ui = false;
  bool no_glic_eligible_profiles = false;
  bool is_enterprise_badging_enabled = false;
  bool is_profile_picker_first_run = true;
  std::optional<std::variant<ForceSigninUIError::Type, SigninUIError::Type>>
      signin_error_dialog_type;
  bool error_with_signin_button = false;
  bool use_gradient_avatar_ring = false;
};

// To be passed as 4th argument to `INSTANTIATE_TEST_SUITE_P()`, allows the test
// to be named like
// ProfilePickerUIPixelTest.InvokeUi_default/<TestSuffix>`
// instead of using the index of the param in `TestParam` as suffix.
std::string ParamToTestSuffix(
    const ::testing::TestParamInfo<ProfilePickerTestParam>& info) {
  return info.param.pixel_test_param.test_suffix;
}

// Permutations of supported parameters.
auto GetTestParams() {
  return std::to_array<ProfilePickerTestParam>({
      {.pixel_test_param = {.test_suffix = "Regular"}},
      {.pixel_test_param = {.test_suffix = "RegularSecondPickerRun"},
       .is_profile_picker_first_run = false},
      {
          .pixel_test_param = {.test_suffix = "MultipleProfiles"},
          .use_multiple_profiles = true,
      },
      {.pixel_test_param = {.test_suffix = "PortraitModeWindow",
                            .window_size =
                                PixelTestParam::kPortraitModeWindowSize}},
      {.pixel_test_param = {.test_suffix = "MultipleProfilesSmall",
                            .window_size = PixelTestParam::kSmallWindowSize},
       .use_multiple_profiles = true},
      {.pixel_test_param = {.test_suffix = "MultipleProfilesPortraitMode",
                            .window_size =
                                PixelTestParam::kPortraitModeWindowSize},
       .use_multiple_profiles = true},
      {.pixel_test_param = {.test_suffix = "MultipleProfilesNoProfileCreation"},
       .use_multiple_profiles = true,
       .disallow_profile_creation = true},
      {
          .pixel_test_param = {.test_suffix = "DarkRtlSmallMultipleProfiles",
                               .use_dark_theme = true,
                               .use_right_to_left_language = true,
                               .window_size = PixelTestParam::kSmallWindowSize},
          .use_multiple_profiles = true,
      },
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
      {.pixel_test_param = {.test_suffix = "MultipleProfiles_Kite"},
       .use_multiple_profiles = true,
       .has_supervised_user = true},
      {.pixel_test_param = {.test_suffix = "DarkRtlSmallMultipleProfiles_Kite",
                            .use_dark_theme = true,
                            .use_right_to_left_language = true,
                            .window_size = PixelTestParam::kSmallWindowSize},
       .use_multiple_profiles = true,
       .has_supervised_user = true},
      {.pixel_test_param = {.test_suffix = "ManagedProfileHasCustomWorkLabel"},
       .use_multiple_profiles = true,
       .is_enterprise_badging_enabled = true},
#endif
      {.pixel_test_param = {.test_suffix = "GlicRegular"},
       .use_glic_version = true},
      {.pixel_test_param = {.test_suffix = "GlicRegularDarkMode",
                            .use_dark_theme = true},
       .use_glic_version = true},
      {.pixel_test_param = {.test_suffix = "GlicRegularSmall",
                            .window_size = PixelTestParam::kSmallWindowSize},
       .use_glic_version = true},
      {.pixel_test_param = {.test_suffix = "GlicRegularPortraitMode",
                            .window_size =
                                PixelTestParam::kPortraitModeWindowSize},
       .use_glic_version = true},
      {.pixel_test_param = {.test_suffix = "GlicNoProfiles"},
       .use_glic_version = true,
       .no_glic_eligible_profiles = true},
      {.pixel_test_param = {.test_suffix = "GlicMultipleProfiles"},
       .use_multiple_profiles = true,
       .use_glic_version = true},
      {.pixel_test_param = {.test_suffix = "GlicMultipleProfilesSmall",
                            .window_size = PixelTestParam::kSmallWindowSize},
       .use_multiple_profiles = true,
       .use_glic_version = true},
      {.pixel_test_param = {.test_suffix = "GlicMultipleProfilesPortraitMode",
                            .window_size =
                                PixelTestParam::kPortraitModeWindowSize},
       .use_multiple_profiles = true,
       .use_glic_version = true},
      /* Force Signin UI error dialog params */
      {.pixel_test_param = {.test_suffix = "SigninErrorDialogPattern"},
       .signin_error_dialog_type =
           ForceSigninUIError::Type::kSigninPatternNotMatching},
      {.pixel_test_param = {.test_suffix = "SigninErrorDialogReauthNotAllowed",
                            .use_dark_theme = true},
       .signin_error_dialog_type = ForceSigninUIError::Type::kReauthNotAllowed},
      {.pixel_test_param = {.test_suffix =
                                "SigninErrorDialogReauthWrongAccountRTL",
                            .use_right_to_left_language = true},
       .signin_error_dialog_type =
           ForceSigninUIError::Type::kReauthWrongAccount,
       .error_with_signin_button = true},
      {.pixel_test_param = {.test_suffix =
                                "SigninErrorDialogReauthWrongAccount"},
       .signin_error_dialog_type =
           ForceSigninUIError::Type::kReauthWrongAccount,
       .error_with_signin_button = true},
      /* Signin UI error dialog params */
      {.pixel_test_param = {.test_suffix = "GoogleServiceAuthError"},
       .signin_error_dialog_type =
           SigninUIError::Type::kFromGoogleServiceAuthError},
      {.pixel_test_param = {.test_suffix = "SigninErrorCookiesNotAllowed",
                            .use_dark_theme = true},
       .signin_error_dialog_type =
           SigninUIError::Type::kSigninCookiesDisallowed},
      /* Refreshed UI params (FirstRunDesktopRefresh) */
      {.pixel_test_param = {.test_suffix = "RefreshedUI"},
       .use_multiple_profiles = true,
       .use_refreshed_ui = true},
      {.pixel_test_param = {.test_suffix = "RefreshedUIDarkMode",
                            .use_dark_theme = true},
       .use_multiple_profiles = true,
       .use_refreshed_ui = true},
      {.pixel_test_param = {.test_suffix = "SingleProfileGradientRing"},
       .use_gradient_avatar_ring = true},
      {.pixel_test_param = {.test_suffix = "DarkSingleProfileGradientRing",
                            .use_dark_theme = true},
       .use_gradient_avatar_ring = true},
      {.pixel_test_param = {.test_suffix = "SingleProfileManagedGradientRing"},
       .is_enterprise_badging_enabled = true,
       .use_gradient_avatar_ring = true},
      {.pixel_test_param = {.test_suffix = "MultipleProfilesGradientRing"},
       .use_multiple_profiles = true,
       .use_gradient_avatar_ring = true},
      {.pixel_test_param = {.test_suffix = "DarkMultipleProfilesGradientRing",
                            .use_dark_theme = true},
       .use_multiple_profiles = true,
       .use_gradient_avatar_ring = true},
  });
}

enum class ProfileStatus {
  kSignedOut,
  kSignedIn,
  kSignedInManaged,
  kSignedInSupervised,
  kSignedInGradientRing,
  kSignedInManagedGradientRing,
};

void SetSigninProfileProperties(Profile* profile,
                                ProfileStatus profile_status,
                                bool is_glic_version) {
  CHECK(profile);
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  CHECK(identity_manager);
  const base::FilePath& profile_path = profile->GetPath();

  AccountInfo account_info;
  switch (profile_status) {
    case ProfileStatus::kSignedOut:
      break;
    case ProfileStatus::kSignedIn:
      account_info = signin::MakePrimaryAccountAvailable(
          identity_manager, kEmail, signin::ConsentLevel::kSignin);
      break;
    case ProfileStatus::kSignedInManaged: {
      account_info = signin::MakePrimaryAccountAvailable(
          identity_manager, kManagedEmail, signin::ConsentLevel::kSignin);
      account_info = FillAccountInfo(account_info.GetCoreAccountInfo(),
                                     AccountManagementStatus::kManaged,
                                     signin::Tribool::kUnknown);
      signin::UpdateAccountInfoForAccount(identity_manager, account_info);
      break;
    }
    case ProfileStatus::kSignedInSupervised: {
      account_info = signin::MakePrimaryAccountAvailable(
          identity_manager, "joejunior@gmail.com",
          signin::ConsentLevel::kSignin);
      supervised_user::UpdateSupervisionStatusForAccount(
          account_info, identity_manager, true);
      break;
    }
    case ProfileStatus::kSignedInGradientRing: {
      account_info = signin::MakePrimaryAccountAvailable(
          identity_manager, kOtherEmail, signin::ConsentLevel::kSignin);
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_path)
          ->SetAiSubscriptionTier(1);
      break;
    }
    case ProfileStatus::kSignedInManagedGradientRing: {
      account_info = signin::MakePrimaryAccountAvailable(
          identity_manager, kOtherManagedEmail, signin::ConsentLevel::kSignin);
      account_info = FillAccountInfo(account_info.GetCoreAccountInfo(),
                                     AccountManagementStatus::kManaged,
                                     signin::Tribool::kUnknown);
      signin::UpdateAccountInfoForAccount(identity_manager, account_info);
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_path)
          ->SetAiSubscriptionTier(1);
      break;
    }
  }

  if (!account_info.IsEmpty() && is_glic_version) {
    // Override the value in the entry bypassing the real logic; this way the
    // test does not depend on the real implementation of the Glic-Eligibility.
    // The entry value is not expected to be updated after this call, the
    // eligibilty may be reset.
    g_browser_process->profile_manager()
        ->GetProfileAttributesStorage()
        .GetProfileAttributesWithPath(profile_path)
        ->SetIsGlicEligible(true);
  }

  if (profile_status == ProfileStatus::kSignedInManaged ||
      profile_status == ProfileStatus::kSignedInManagedGradientRing) {
    enterprise_util::SetUserAcceptedAccountManagement(profile, true);
  }
}

// Create 4 profiles with different icons and types.
void AddMultipleProfiles(bool is_glic_version,
                         bool has_supervised_user,
                         bool use_gradient_avatar_ring) {
  ProfileStatus signed_in_status_with_potential_ai_subscription =
      use_gradient_avatar_ring ? ProfileStatus::kSignedInGradientRing
                               : ProfileStatus::kSignedIn;
  ProfileStatus managed_status_with_potential_ai_subscription =
      use_gradient_avatar_ring ? ProfileStatus::kSignedInManagedGradientRing
                               : ProfileStatus::kSignedInManaged;

  std::vector<ProfileStatus> profiles_status;
  if (is_glic_version) {
    // For the glic version, we need all Profiles to be signed in.
    profiles_status = {ProfileStatus::kSignedIn,
                       ProfileStatus::kSignedInManaged,
                       signed_in_status_with_potential_ai_subscription,
                       managed_status_with_potential_ai_subscription};
  } else {
    profiles_status = {ProfileStatus::kSignedOut,
                       signed_in_status_with_potential_ai_subscription,
                       managed_status_with_potential_ai_subscription};
    if (has_supervised_user) {
      profiles_status.push_back(ProfileStatus::kSignedInSupervised);
    }
  }

  size_t icon_index = profiles::GetModernAvatarIconStartIndex();
  for (ProfileStatus profile_status : profiles_status) {
    base::RunLoop run_loop;
    ProfileManager::CreateMultiProfileAsync(
        u"Joe", icon_index++, /*is_hidden=*/false,
        /*initialized_callback=*/
        base::BindLambdaForTesting([&run_loop, &profile_status,
                                    &is_glic_version](Profile* profile) {
          SetSigninProfileProperties(profile, profile_status, is_glic_version);
          run_loop.Quit();
        }));
    run_loop.Run();
  }
}
}  // namespace

class ProfilePickerUIPixelTest
    : public WithProfilePickerTestHelpers,
      public ProfilesPixelTestBaseT<UiBrowserTest>,
      public testing::WithParamInterface<ProfilePickerTestParam>,
      public views::ViewObserver {
 public:
  ProfilePickerUIPixelTest()
      : ProfilesPixelTestBaseT<UiBrowserTest>(GetParam().pixel_test_param) {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;
    if (GetParam().use_refreshed_ui) {
      enabled_features.push_back({switches::kFirstRunDesktopRefresh, {}});
    } else {
      disabled_features.push_back(switches::kFirstRunDesktopRefresh);
    }
    if (GetParam().use_gradient_avatar_ring) {
      enabled_features.push_back(
          {switches::kEnableAiSubscriptionAvatarRing, {}});
    } else {
      disabled_features.push_back(switches::kEnableAiSubscriptionAvatarRing);
    }

    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                       disabled_features);
  }

  ForceSigninUIError GetForceSigninUIError() {
    CHECK(GetParam().signin_error_dialog_type.has_value());
    ForceSigninUIError::Type error_type = std::get<ForceSigninUIError::Type>(
        GetParam().signin_error_dialog_type.value());
    switch (error_type) {
      case ForceSigninUIError::Type::kNone:
        NOTREACHED();
      case ForceSigninUIError::Type::kReauthNotAllowed:
        return ForceSigninUIError::ReauthNotAllowed();
      case ForceSigninUIError::Type::kReauthWrongAccount:
        return ForceSigninUIError::ReauthWrongAccount(kEmail);
      case ForceSigninUIError::Type::kReauthTimeout:
        return ForceSigninUIError::ReauthTimeout();
      case ForceSigninUIError::Type::kSigninPatternNotMatching:
        return ForceSigninUIError::SigninPatternNotMatching(kEmail);
      case ForceSigninUIError::Type::kReauthNotSupportedByGlicFlow:
        return ForceSigninUIError::ReauthNotSupportedByGlicFlow();
      case ForceSigninUIError::Type::kReauthNotSupportedByOmniboxEverywhereFlow:
        return ForceSigninUIError::ReauthNotSupportedByOmniboxEverywhereFlow();
    }
  }

  SigninUIError GetSigninUIError() {
    CHECK(GetParam().signin_error_dialog_type.has_value());
    SigninUIError::Type error_type = std::get<SigninUIError::Type>(
        GetParam().signin_error_dialog_type.value());
    switch (error_type) {
      case SigninUIError::Type::kOk:
        NOTREACHED();
      case SigninUIError::Type::kUsernameNotAllowedByPatternFromPrefs:
        return SigninUIError::UsernameNotAllowedByPatternFromPrefs(kEmail);
      case SigninUIError::Type::kWrongReauthAccount:
        return SigninUIError::WrongReauthAccount(kEmail, kOtherEmail);
      case SigninUIError::Type::kAccountAlreadyUsedByAnotherProfile:
        NOTREACHED() << "Not tested yet.";
      case SigninUIError::Type::kProfileWasUsedByAnotherAccount:
        // This error uses a dedicated profile picker view, not the modal error
        // dialog. See `ProfilePickerSignInProvider::ShowSigninError`.
        NOTREACHED();
      case SigninUIError::Type::kFromGoogleServiceAuthError:
        return SigninUIError::FromGoogleServiceAuthError(
            kEmail, GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
                        GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                            CREDENTIALS_REJECTED_BY_SERVER));
      case SigninUIError::Type::kFromCredentialProviderUiExitCode:
        // Error not applicable in the profile picker.
        NOTREACHED();
      case SigninUIError::Type::kNoProfile:
        return SigninUIError::NoProfile(kEmail);
      case SigninUIError::Type::kSigninDisallowed:
        return SigninUIError::SigninDisallowed(kEmail);
      case SigninUIError::Type::kSigninCookiesDisallowed:
        return SigninUIError::SigninCookiesDisallowed(kEmail);
      case SigninUIError::Type::kNoIdentityManager:
        return SigninUIError::NoIdentityManager(kEmail);
    }
  }

  std::variant<ForceSigninUIError, SigninUIError> GetSigninUIErrorFromParam() {
    if (std::holds_alternative<ForceSigninUIError::Type>(
            GetParam().signin_error_dialog_type.value())) {
      return GetForceSigninUIError();
    }
    return GetSigninUIError();
  }

  void ShowUi(const std::string& name) override {
    DCHECK(browser());

    bool is_glic_version = GetParam().use_glic_version;
    bool no_glic_eligible_profiles = GetParam().no_glic_eligible_profiles;

    // Sign in the default profile if needed.
    bool sign_in_default = (is_glic_version && !no_glic_eligible_profiles) ||
                           (GetParam().use_gradient_avatar_ring &&
                            !GetParam().use_multiple_profiles);
    if (sign_in_default) {
      ProfileStatus status = ProfileStatus::kSignedIn;
      if (GetParam().use_gradient_avatar_ring) {
        status = GetParam().is_enterprise_badging_enabled
                     ? ProfileStatus::kSignedInManagedGradientRing
                     : ProfileStatus::kSignedInGradientRing;
      }
      SetSigninProfileProperties(browser()->GetProfile(), status,
                                 is_glic_version);
    }

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
    if (GetParam().is_enterprise_badging_enabled) {
      policy::ScopedManagementServiceOverrideForTesting platform_management(
          policy::ManagementServiceFactory::GetForProfile(
              browser()->GetProfile()),
          policy::EnterpriseManagementAuthority::CLOUD);
      browser()->GetProfile()->GetPrefs()->SetString(
          prefs::kEnterpriseCustomLabelForProfile, "Work");
    }
#endif

    if (GetParam().use_multiple_profiles) {
      // In Glic mode, if `use_multiple_profiles` is set,
      // `no_glic_eligible_profiles` must be set to false.
      CHECK(!is_glic_version || !no_glic_eligible_profiles);
      AddMultipleProfiles(is_glic_version, GetParam().has_supervised_user,
                          GetParam().use_gradient_avatar_ring);
    }

    if (GetParam().disallow_profile_creation) {
      g_browser_process->local_state()->SetBoolean(
          prefs::kBrowserAddPersonEnabled, false);
    }

    gfx::ScopedAnimationDurationScaleMode disable_animation(
        gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);

    GURL profile_picker_main_view_url = GURL(chrome::kChromeUIProfilePickerUrl);
    // Since we override the FlowController, we need to give in the full Url
    // with the glic query param from the start.
    if (is_glic_version) {
      GURL::Replacements replacements;
      replacements.SetQueryStr(chrome::kChromeUIProfilePickerGlicQuery);
      profile_picker_main_view_url =
          profile_picker_main_view_url.ReplaceComponents(replacements);
    }

    content::TestNavigationObserver observer(profile_picker_main_view_url);
    observer.StartWatchingNewWebContents();

    ProfilePicker::Params params =
        is_glic_version
            ? ProfilePicker::Params::ForGlicManager(base::DoNothing())
            : ProfilePicker::Params::FromEntryPoint(
                  ProfilePicker::EntryPoint::kOnStartup);

    if (!GetParam().is_profile_picker_first_run) {
      ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
          ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
      WaitForLoadStop(GURL("chrome://profile-picker"));
      CHECK(ProfilePicker::IsOpen());
      ProfilePicker::Hide();
      WaitForPickerClosed();
    }

    profile_picker_view_ = new ProfileManagementStepTestView(
        std::move(params),
        ProfileManagementFlowController::Step::kProfilePicker,
        /*step_controller_factory=*/
        base::BindLambdaForTesting(
            [profile_picker_main_view_url](ProfilePickerWebContentsHost* host) {
              return ProfileManagementStepController::CreateForProfilePickerApp(
                  host, profile_picker_main_view_url);
            }));
    view_observation_.Observe(profile_picker_view_);
    profile_picker_view_->ShowAndWait(GetParam().pixel_test_param.window_size);
    observer.Wait();

    if (GetParam().signin_error_dialog_type.has_value()) {
      content::WebContents* web_contents =
          profile_picker_view_->GetPickerContents();
      CHECK(web_contents);
      ProfilePickerUI* web_ui =
          web_contents->GetWebUI()->GetController()->GetAs<ProfilePickerUI>();
      signin_util::ScopedForceSigninSetterForTesting force_signin_setter(
          std::holds_alternative<ForceSigninUIError::Type>(
              GetParam().signin_error_dialog_type.value()));

      if (!GetParam().error_with_signin_button) {
        web_ui->ShowSigninErrorDialog(GetSigninUIErrorFromParam());
      } else {
        // Sign-in re-auth button applies only to errors of type
        // ForceSigninUIError.
        CHECK(std::holds_alternative<ForceSigninUIError::Type>(
            GetParam().signin_error_dialog_type.value()));
        web_ui->GetProfilePickerHandlerForTesting()->DisplaySigninErrorDialog(
            base::FilePath(FILE_PATH_LITERAL("path")),
            GetSigninUIErrorFromParam());
      }
    }
  }

  bool VerifyUi() override {
    views::Widget* widget = GetWidgetForScreenshot();

    auto* test_info = testing::UnitTest::GetInstance()->current_test_info();
    const std::string baseline =
        GetParam().use_multiple_profiles ? "8622683" : "8481376";
    const std::string screenshot_name = base::StrCat(
        {test_info->test_suite_name(), "_", test_info->name(), "_", baseline});

    return VerifyPixelUi(widget, "ProfilePickerUIPixelTest", screenshot_name) !=
           ui::test::ActionResult::kFailed;
  }

  void WaitForUserDismissal() override {
    DCHECK(GetWidgetForScreenshot());
    ViewDeletedWaiter(profile_picker_view_).Wait();
  }

 private:
  // views::ViewObserver:
  void OnViewIsDeleting(views::View* observed_view) override {
    CHECK_EQ(observed_view, profile_picker_view_);
    view_observation_.Reset();
    profile_picker_view_ = nullptr;
  }

  views::Widget* GetWidgetForScreenshot() {
    return profile_picker_view_->GetWidget();
  }

  raw_ptr<ProfileManagementStepTestView> profile_picker_view_ = nullptr;
  base::ScopedObservation<views::View, views::ViewObserver> view_observation_{
      this};
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(ProfilePickerUIPixelTest, InvokeUi_default) {
  ShowAndVerifyUi();
}

INSTANTIATE_TEST_SUITE_P(,
                         ProfilePickerUIPixelTest,
                         testing::ValuesIn(GetTestParams()),
                         &ParamToTestSuffix);
