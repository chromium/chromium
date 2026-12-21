// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/profiles/avatar_toolbar_button.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/profiles/batch_upload/batch_upload_service_test_helper.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/signin/mock_signin_ui_delegate.h"
#include "chrome/browser/signin/signin_promo_util.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/initial_webui/initial_webui_manager.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/profiles/profile_colors_util.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/toolbar/avatar_toolbar_iph_controller.h"
#include "chrome/browser/ui/toolbar_controller_util.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button_state_manager.h"
#include "chrome/browser/ui/views/profiles/profile_menu_coordinator.h"
#include "chrome/browser/ui/views/profiles/profile_menu_view_base.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_controller.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_avatar_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_test_helper.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_view.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_toolbar_button_container.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/webauthn/passkey_unlock_error_strings.h"
#include "chrome/browser/webauthn/passkey_unlock_manager.h"
#include "chrome/browser/webauthn/passkey_unlock_manager_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/profile_destruction_waiter.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "chrome/test/user_education/interactive_feature_promo_test_common.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/profile_metrics/browser_profile_type.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_mutator.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/subscription_eligibility/ai_subscription_tier_names.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/test/test_sync_service.h"
#include "components/user_education/common/user_education_class_properties.h"
#include "components/user_education/common/user_education_features.h"
#include "components/user_education/views/help_bubble_view.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/browser_context.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_launcher.h"
#include "device/fido/public/features.h"
#include "google_apis/gaia/core_account_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/themes.mojom.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/testing_profile.h"
#include "components/user_manager/user_names.h"
#endif

namespace {
using signin_ui_util::MockSigninUiDelegate;
using ::testing::StrictMock;
using ::testing::ValuesIn;
using ::testing::WithParamInterface;

ui::mojom::BrowserColorVariant kColorVariant =
    ui::mojom::BrowserColorVariant::kTonalSpot;

const gfx::Image kSignedInImage = gfx::test::CreateImage(20, 20, SK_ColorBLUE);
const char kSignedInImageUrl[] =
    "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAAC"
    "klEQVR4nGMAAQAABQABDQottAAAAABJRU5ErkJggg==";

constexpr std::string_view kTestPassphrase = "testpassphrase";

#if !BUILDFLAG(IS_CHROMEOS)
constexpr std::u16string_view kTestEmail = u"test@gmail.com";
std::u16string test_email() {
  return std::u16string(kTestEmail);
}
constexpr std::u16string_view kTestGivenName = u"TestName";
std::u16string test_given_name() {
  return std::u16string(kTestGivenName);
}
constexpr char kPasskeyUnlockErrorUiEventHistogram[] =
    "WebAuthentication.PasskeyUnlock.ErrorUi.Event";
#endif
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
constexpr std::u16string_view kWorkBadge(u"Custom Label");
std::u16string work_badge() {
  return std::u16string(kWorkBadge);
}
#endif

enum class ColorThemeType { kAutogeneratedTheme, kUserColor };

// Test implementation that listens to the IdentityManager and adapts its state.
// This is useful to ensure reactions are part of the same chain of observers
// and allows to test more realistic scenarios.
// Note: this does not react to all scenarios yet - enrich as needed.
class TestSyncServiceWithIdentityManagerReaction
    : public syncer::TestSyncService,
      public signin::IdentityManager::Observer {
 public:
  explicit TestSyncServiceWithIdentityManagerReaction(
      signin::IdentityManager* identity_manager) {
    scoped_observation_.Observe(identity_manager);
  }

  //  signin::IdentityManager::Observer
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override {
    switch (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin)) {
      case signin::PrimaryAccountChangeEvent::Type::kCleared:
        // Clear all potential temp states in `syncer::TestSyncService`.
        ClearSyncError();
        SetSignedOut();
        break;
      case signin::PrimaryAccountChangeEvent::Type::kSet:
      case signin::PrimaryAccountChangeEvent::Type::kNone:
        // No special treatment yet.
    }
  }

  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override {
    scoped_observation_.Reset();
  }

  void ClearSyncError() {
    SetTrustedVaultKeyRequired(false);
    FireStateChanged();
  }

 private:
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      scoped_observation_{this};
};

std::unique_ptr<KeyedService> TestingSyncFactoryFunction(
    signin::IdentityManager* identity_manager,
    content::BrowserContext* context) {
  return std::make_unique<TestSyncServiceWithIdentityManagerReaction>(
      identity_manager);
}

class ProfileLoader {
 public:
  Profile* LoadFirstAndOnlyProfile() {
    auto* profile_manager = g_browser_process->profile_manager();
    auto& storage = profile_manager->GetProfileAttributesStorage();
    EXPECT_EQ(1U, storage.GetNumberOfProfiles());

    profile_manager->LoadProfileByPath(
        storage.GetAllProfilesAttributes()[0]->GetPath(), /*incognito=*/false,
        base::BindRepeating(&ProfileLoader::OnProfileLoaded,
                            base::Unretained(this)));

    profile_loading_run_loop_.Run();
    return profile_;
  }

 private:
  void OnProfileLoaded(Profile* profile) {
    profile_ = profile;
    profile_loading_run_loop_.Quit();
  }

  raw_ptr<Profile> profile_ = nullptr;
  base::RunLoop profile_loading_run_loop_;
};

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
class MockBatchUploadDelegate : public BatchUploadDelegate {
 public:
  MockBatchUploadDelegate() {
    // Make sure to simulate closing the dialog  when it opens (to ensure that
    // it happens before the browser closes). This is needed because the dialog
    // is never actually opened, and the browser is not aware of it. In
    // production `complete_callback` would be called in the destructor of the
    // dialog, which would clear the `BatchUploadService` resources tied to the
    // dialog. Since this a mock, we have to explicitly call
    // `complete_callback`, for simplicity we use an empty map, which simulates
    // a "Cancel" event.
    ON_CALL(*this, ShowBatchUploadDialog)
        .WillByDefault(
            [&](BrowserWindowInterface* browser,
                const std::vector<syncer::LocalDataDescription>&
                    local_data_description_list,
                BatchUploadService::EntryPoint entry_point,
                BatchUploadSelectedDataTypeItemsCallback complete_callback) {
              std::move(complete_callback).Run({});
            });
  }

  MOCK_METHOD(void,
              ShowBatchUploadDialog,
              (BrowserWindowInterface*,
               std::vector<syncer::LocalDataDescription>,
               BatchUploadService::EntryPoint,
               BatchUploadSelectedDataTypeItemsCallback),
              (override));
};
#endif

}  // namespace

class AvatarToolbarButtonInterfaceBaseBrowserTest {
 public:
  AvatarToolbarButtonInterfaceBaseBrowserTest()
      : dependency_manager_subscription_(
            BrowserContextDependencyManager::GetInstance()
                ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                    &AvatarToolbarButtonInterfaceBaseBrowserTest::
                        SetTestingFactories,
                    base::Unretained(this)))) {
    // By default make all delays infinite to avoid flakiness. The tests that
    // needs to test bypass the delay effects will have to enforce timing out
    // the delays using
    // `AvatarToolbarButtonInterface::ClearActiveStateForTesting()` or
    // StateProvider methods/events. This allows to properly test the behavior
    // pre/post delay without being time dependent.
    SetInfiniteAvatarDelay(AvatarDelayType::kNameGreeting);
    SetInfiniteAvatarDelay(AvatarDelayType::kOnSignin);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    SetInfiniteAvatarDelay(AvatarDelayType::kSigninPendingText);
    SetInfiniteAvatarDelay(AvatarDelayType::kPromo);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  }

  AvatarToolbarButtonInterfaceBaseBrowserTest(
      const AvatarToolbarButtonInterfaceBaseBrowserTest&) = delete;
  AvatarToolbarButtonInterfaceBaseBrowserTest& operator=(
      const AvatarToolbarButtonInterfaceBaseBrowserTest&) = delete;
  ~AvatarToolbarButtonInterfaceBaseBrowserTest() = default;

  AvatarToolbarButtonInterface* GetAvatarToolbarButtonInterface(
      BrowserWindowInterface* browser) {
    if (!browser || !BrowserView::GetBrowserViewForBrowser(browser)) {
      return nullptr;
    }
    return BrowserView::GetBrowserViewForBrowser(browser)
        ->toolbar_button_provider()
        ->GetAvatarToolbarButtonInterface();
  }

  virtual BrowserWindowInterface* GetBrowser() const = 0;

  // Allows overriding the delay of different events that have a timing
  // duration. Sets the delay to infinite in order to be able to test the
  // behavior while the delay is happening. In order to clear the current state,
  // use `AvatarToolbarButtonInterface::ClearActiveStateForTesting()` at any
  // point.
  void SetInfiniteAvatarDelay(AvatarDelayType delay_type) {
    delay_resets_.push_back(
        AvatarToolbarButtonInterface::
            CreateScopedInfiniteDelayOverrideForTesting(delay_type));
  }

  void SetInfiniteDelayForCrossWindowAnimationReplay() {
    delay_resets_.push_back(
        signin_ui_util::
            CreateInfiniteOverrideDelayForCrossWindowAnimationReplayForTesting());
  }

  void SetZeroDelayForCrossWindowAnimationReplay() {
    delay_resets_.push_back(
        signin_ui_util::
            CreateZeroOverrideDelayForCrossWindowAnimationReplayForTesting());
  }

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Special override for the `AvatarDelayType::kSigninPendingText` delay to set
  // it to 0 given that the start time is stored as a ProfileUserData, which can
  // remain even if no browser exist. Setting it to 0 allows testing the
  // behavior where the delay is elapsed and then opening a new browser (while
  // no browser existed already).
  void SetZeroAvatarDelayForSigninPendingText() {
    delay_resets_.push_back(
        AvatarToolbarButtonInterface::
            CreateScopedZeroDelayOverrideSigninPendingTextForTesting());
  }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  // Returns the window count in avatar button text, if it exists.
  std::optional<int> GetWindowCountInAvatarButtonText(
      BrowserWindowInterface* browser,
      bool wait_for_number = false) {
    if (wait_for_number && features::IsWebUIAvatarButtonEnabled()) {
      // Wait until the text contains '(' which indicates the window count
      // number is present (e.g. "Incognito (2)").
      EXPECT_TRUE(base::test::RunUntil([&]() {
        return AvatarToolbarButtonTestAccessor(browser).GetText().find('(') !=
               std::u16string::npos;
      }));
    }
    const std::u16string button_text(
        AvatarToolbarButtonTestAccessor(browser).GetText());

    size_t before_number = button_text.find('(');
    if (before_number == std::u16string_view::npos) {
      return std::nullopt;
    }

    size_t after_number = button_text.find(')');
    EXPECT_NE(std::u16string_view::npos, after_number);

    const std::u16string number_text =
        button_text.substr(before_number + 1, after_number - before_number - 1);
    int window_count;
    return base::StringToInt(number_text, &window_count)
               ? std::optional<int>(window_count)
               : std::nullopt;
  }

  ProfileAttributesEntry* GetProfileAttributesEntry(Profile* profile) {
    ProfileAttributesEntry* entry =
        g_browser_process->profile_manager()
            ->GetProfileAttributesStorage()
            .GetProfileAttributesWithPath(profile->GetPath());
    CHECK(entry);
    return entry;
  }

  // - Helper functions

  signin::IdentityManager* GetIdentityManager(Profile* profile) {
    return IdentityManagerFactory::GetForProfile(profile);
  }
  signin::IdentityManager* GetIdentityManager() {
    return GetIdentityManager(GetBrowser()->GetProfile());
  }

  TestSyncServiceWithIdentityManagerReaction* GetTestSyncService() {
    return static_cast<TestSyncServiceWithIdentityManagerReaction*>(
        SyncServiceFactory::GetForProfile(GetBrowser()->GetProfile()));
  }

  // Make account primary account with `consent_level` set and sets the account
  // name to `name`.
  AccountInfo MakePrimaryAccountAvailableWithName(
      signin::ConsentLevel consent_level,
      const std::u16string& email,
      const std::u16string& name) {
    AccountInfo account_info = signin::MakePrimaryAccountAvailable(
        GetIdentityManager(), base::UTF16ToUTF8(email), consent_level);
    EXPECT_FALSE(account_info.IsEmpty());

    account_info = AccountInfo::Builder(account_info)
                       .SetGivenName(base::UTF16ToUTF8(name))
                       .SetFullName(base::UTF16ToUTF8(name))
                       .SetAvatarUrl("SOME_FAKE_URL")
                       .SetHostedDomain(std::string())
                       .SetLocale("en")
                       .Build();

    AccountCapabilitiesTestMutator(&account_info)
        .set_is_subject_to_account_level_enterprise_policies(false);

    // Make sure account is valid so that all changes are persisted properly.
    CHECK(account_info.IsValid());

    signin::UpdateAccountInfoForAccount(GetIdentityManager(), account_info);

    GetTestSyncService()->SetSignedIn(consent_level,
                                      account_info.GetCoreAccountInfo());
    SetHistoryAndTabsSyncingPreference(/*enable_sync=*/false);

    return account_info;
  }

  // Signs in to Chrome with `email` and set the `name` to the account name.
  AccountInfo Signin(const std::u16string& email, const std::u16string& name) {
    AccountInfo account_info = MakePrimaryAccountAvailableWithName(
        signin::ConsentLevel::kSignin, email, name);

    return account_info;
  }

  // Make sure `image_url` is different for each new image in order for the
  // changes to reflect into the profile as well.
  void AddAccountImage(CoreAccountId account_id,
                       gfx::Image image,
                       const std::string& image_url) {
    signin::SimulateAccountImageFetch(GetIdentityManager(), account_id,
                                      image_url, image);
  }

  // Sets `kSignedInImage` by default as the account image. This will allow to
  // show the name greeting.
  void AddSignedInImage(CoreAccountId account_id) {
    static int s_img_counter = 0;
    std::string unique_url = std::string(kSignedInImageUrl) +
                             "#id=" + base::NumberToString(++s_img_counter);
    AddAccountImage(account_id, kSignedInImage, unique_url);
  }

  // Checks that the current image on the avtar button is the added account
  // image. Uses `kSignedInImage` by default.
  bool IsSignedInImageUsed(gfx::Image account_image = kSignedInImage,
                           std::string_view expected_url = kSignedInImageUrl) {
    if (features::IsWebUIAvatarButtonEnabled()) {
      std::string actual =
          AvatarToolbarButtonTestAccessor(GetBrowser()).GetImageUrl();
      int icon_size = GetLayoutConstant(LayoutConstant::kToolbarButtonIconSize);
      gfx::Image expected_image = profiles::GetSizedAvatarIcon(
          account_image, icon_size, icon_size, profiles::SHAPE_CIRCLE);
      std::string expected_data_url =
          webui::GetBitmapDataUrl(expected_image.AsBitmap());
      return actual == expected_data_url;
    }
    gfx::Image current_avatar_icon =
        gfx::Image(AvatarToolbarButtonTestAccessor(GetBrowser())
                       .GetImage(views::Button::ButtonState::STATE_NORMAL));
    int icon_size = GetLayoutConstant(LayoutConstant::kToolbarButtonIconSize);
    gfx::Image adapted_signed_in_image = profiles::GetSizedAvatarIcon(
        account_image, icon_size, icon_size, profiles::SHAPE_CIRCLE);
    return gfx::test::AreImagesEqual(current_avatar_icon,
                                     adapted_signed_in_image);
  }

  bool WaitForIsSignedInImageUsed(
      bool expected,
      gfx::Image account_image = kSignedInImage,
      std::string_view expected_url = kSignedInImageUrl) {
    return base::test::RunUntil([&]() {
      return IsSignedInImageUsed(account_image, expected_url) == expected;
    });
  }

  // Waits for the initial GAIA picture save to complete on disk before a
  // `PRE_` test exits.
  bool WaitForGAIAPictureSaved() {
    return base::test::RunUntil([&]() {
      return !GetProfileAttributesEntry(GetBrowser()->GetProfile())
                  ->GetLastDownloadedGAIAPictureUrlWithSize()
                  .empty();
    });
  }

  // Sign in with an image should show the greeting name.
  AccountInfo SigninWithImage(const std::u16string& email,
                              const std::u16string& name = u"account_name") {
    AccountInfo account_info = Signin(email, name);
    AddSignedInImage(account_info.GetAccountId());
    return account_info;
  }

  // Sign in with the full account information that triggers the name greeting,
  // and force timing it out right away to clear the animation (in all windows).
  AccountInfo SigninWithImageAndClearGreeting(
      BrowserWindowInterface* browser,
      AvatarToolbarButtonInterface* avatar,
      const std::u16string& email,
      const std::u16string& name = u"account_name") {
    AccountInfo account_info = SigninWithImage(email, name);
    CHECK(AvatarToolbarButtonTestAccessor(browser).WaitForTextNotEqual(
        std::u16string()));
    avatar->ClearActiveStateForTesting();
    CHECK(
        AvatarToolbarButtonTestAccessor(browser).WaitForText(std::u16string()));
    // Make sure the cross window animation replay is not triggered. This is
    // needed to clear the animation in all windows.
    SetZeroDelayForCrossWindowAnimationReplay();

    return account_info;
  }

  void SetHistoryAndTabsSyncingPreference(bool enable_sync) {
    GetTestSyncService()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kHistory, /*is_type_on=*/enable_sync);
    GetTestSyncService()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kTabs, /*is_type_on=*/enable_sync);
    GetTestSyncService()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kSavedTabGroups,
        /*is_type_on=*/enable_sync);
  }

#if !BUILDFLAG(IS_CHROMEOS)
  void Signout() {
    ASSERT_TRUE(
        GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

    GetIdentityManager()->GetPrimaryAccountMutator()->ClearPrimaryAccount(
        signin_metrics::ProfileSignout::kTest);

    ASSERT_FALSE(
        GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  }
#endif

  void SimulateSigninPending(bool web_sign_out) {
    ASSERT_TRUE(
        GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

    signin_metrics::SourceForRefreshTokenOperation token_operation_source =
        web_sign_out ? signin_metrics::SourceForRefreshTokenOperation::
                           kDiceResponseHandler_Signout
                     : signin_metrics::SourceForRefreshTokenOperation::kUnknown;

    signin::SetInvalidRefreshTokenForPrimaryAccount(GetIdentityManager(),
                                                    token_operation_source);
    ASSERT_TRUE(
        GetIdentityManager()->HasAccountWithRefreshTokenInPersistentErrorState(
            GetIdentityManager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin)));
  }

  void ClearSigninPending() {
    ASSERT_TRUE(
        GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

    signin::SetRefreshTokenForPrimaryAccount(GetIdentityManager());
    ASSERT_FALSE(
        GetIdentityManager()->HasAccountWithRefreshTokenInPersistentErrorState(
            GetIdentityManager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin)));
  }

  // Enables sync for account with `email` and set the `name` to the account
  // name.
  AccountInfo EnableSync(const std::u16string& email,
                         const std::u16string name) {
    return MakePrimaryAccountAvailableWithName(signin::ConsentLevel::kSync,
                                               email, name);
  }

  // Enables Sync with image should attempt to show the name greeting.
  AccountInfo EnableSyncWithImage(const std::u16string& email) {
    // Using a default name, this function is not expected to be used if we care
    // about the name.
    AccountInfo account_info = EnableSync(email, u"account_name");
    AddSignedInImage(account_info.GetAccountId());
    return account_info;
  }

  // Enables sync with the full account information that triggers the name
  // greeting, but force timing it out right away to clear the animation (in all
  // windows).
  AccountInfo EnableSyncWithImageAndClearGreeting(
      AvatarToolbarButtonInterface* avatar,
      const std::u16string& email) {
    AccountInfo account_info = EnableSyncWithImage(email);
    CHECK(AvatarToolbarButtonTestAccessor(GetBrowser())
              .WaitForTextNotEqual(std::u16string()));
    avatar->ClearActiveStateForTesting();
    CHECK(AvatarToolbarButtonTestAccessor(GetBrowser())
              .WaitForText(std::u16string()));
    // Make sure the cross window animation replay is not triggered. This is
    // needed to clear the animation in all windows.
    SetZeroDelayForCrossWindowAnimationReplay();
    return account_info;
  }

  void SimulateSyncPaused() {
    ASSERT_TRUE(
        GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSync));

    // Simulates Sync Paused.
    GetTestSyncService()->SetPersistentAuthError();
    GetTestSyncService()->FireStateChanged();
    signin::SetInvalidRefreshTokenForPrimaryAccount(
        GetIdentityManager(), signin_metrics::SourceForRefreshTokenOperation::
                                  kDiceResponseHandler_Signout);
    ASSERT_TRUE(
        GetIdentityManager()->HasAccountWithRefreshTokenInPersistentErrorState(
            GetIdentityManager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin)));
  }

  void ClearSyncPaused() {
    ASSERT_TRUE(
        GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSync));

    // Clear Sync Paused introduced in `SimulateSyncPaused()`.
    GetTestSyncService()->ClearAuthError();
    GetTestSyncService()->FireStateChanged();
    signin::SetRefreshTokenForPrimaryAccount(GetIdentityManager());
    ASSERT_FALSE(
        GetIdentityManager()->HasAccountWithRefreshTokenInPersistentErrorState(
            GetIdentityManager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin)));
  }

  void ExpectSyncPaused(BrowserWindowInterface* browser) {
    std::u16string expected = l10n_util::GetStringUTF16(
#if !BUILDFLAG(IS_CHROMEOS)
        IDS_AVATAR_BUTTON_SYNC_PAUSED
#else
        IDS_AVATAR_BUTTON_SYNC_ERROR
#endif
    );
    EXPECT_TRUE(AvatarToolbarButtonTestAccessor(browser).WaitForText(expected));
  }

  void SimulateSyncError() {
    // Triggers Sync Error.
    GetTestSyncService()->SetTrustedVaultKeyRequired(true);
    GetTestSyncService()->FireStateChanged();
  }

  void ClearSyncError() {
    // Clear Sync Error introduces in `SimulateSyncError()`.
    GetTestSyncService()->ClearSyncError();
  }

  void SimulateBookmarksLimitExceededError() {
    GetTestSyncService()->SetBookmarksLimitExceeded(true);
    GetTestSyncService()->FireStateChanged();
    ASSERT_EQ(
        GetTestSyncService()->GetUserActionableError(),
        syncer::SyncService::UserActionableError::kBookmarksLimitExceeded);
  }

  void ClearBookmarksLimitExceededError() {
    GetTestSyncService()->SetBookmarksLimitExceeded(false);
    GetTestSyncService()->FireStateChanged();
    ASSERT_NE(
        GetTestSyncService()->GetUserActionableError(),
        syncer::SyncService::UserActionableError::kBookmarksLimitExceeded);
  }

  void SimulatePasskeysLockedError() {
    GetTestSyncService()->SetPasskeysLocked(true);
    GetTestSyncService()->FireStateChanged();
    ASSERT_EQ(GetTestSyncService()->GetUserActionableError(),
              syncer::SyncService::UserActionableError::kPasskeysLocked);
  }

  void ClearPasskeysLockedError() {
    GetTestSyncService()->SetPasskeysLocked(false);
    GetTestSyncService()->FireStateChanged();
    ASSERT_NE(GetTestSyncService()->GetUserActionableError(),
              syncer::SyncService::UserActionableError::kPasskeysLocked);
  }

  // Waits for `time`.
  void WaitForTime(base::TimeDelta time) {
    base::RunLoop waiting_run_loop;
    base::OneShotTimer timer;
    timer.Start(FROM_HERE, time, waiting_run_loop.QuitClosure());
    waiting_run_loop.Run();
  }

  void SimulateDisableSyncByPolicyWithError() {
    GetTestSyncService()->SetAllowedByEnterprisePolicy(false);
    // Disabling sync by policy resets the sync setup.
    GetTestSyncService()->SetInitialSyncFeatureSetupComplete(false);
    GetTestSyncService()->FireStateChanged();
  }

  void SimulateTypeManagedByPolicy(syncer::UserSelectableType type) {
    GetTestSyncService()->GetUserSettings()->SetTypeIsManagedByPolicy(type,
                                                                      true);
    GetTestSyncService()->FireStateChanged();
  }

  void SimulateTypeManagedByCustodian(syncer::UserSelectableType type) {
    GetTestSyncService()->GetUserSettings()->SetTypeIsManagedByCustodian(type,
                                                                         true);
    GetTestSyncService()->FireStateChanged();
  }

  void SimulatePassphraseError() {
    GetTestSyncService()->GetUserSettings()->SetPassphraseRequired(
        std::string(kTestPassphrase));
    GetTestSyncService()->FireStateChanged();
  }

  void ClearPassphraseError() {
    GetTestSyncService()->GetUserSettings()->SetDecryptionPassphrase(
        std::string(kTestPassphrase));
    GetTestSyncService()->FireStateChanged();
  }

  void SimulateUpgradeClientError() {
    syncer::SyncStatus sync_status;
    sync_status.sync_protocol_error.action = syncer::UPGRADE_CLIENT;
    GetTestSyncService()->SetDetailedSyncStatus(true, sync_status);
    GetTestSyncService()->FireStateChanged();
    ASSERT_EQ(GetTestSyncService()->GetUserActionableError(),
              syncer::SyncService::UserActionableError::kNeedsClientUpgrade);
  }

  void ClearUpgradeClientError() {
    syncer::SyncStatus sync_status;
    GetTestSyncService()->SetDetailedSyncStatus(true, sync_status);
    GetTestSyncService()->FireStateChanged();
    ASSERT_NE(GetTestSyncService()->GetUserActionableError(),
              syncer::SyncService::UserActionableError::kNeedsClientUpgrade);
  }

  void SetSyncServiceTransportState(
      syncer::SyncService::TransportState transport_state) {
    GetTestSyncService()->SetMaxTransportState(transport_state);
    GetTestSyncService()->FireStateChanged();
  }

  void SetHasInProductHelpPromo(bool has_promo) {
    AvatarToolbarButtonInterface* avatar =
        GetAvatarToolbarButtonInterface(GetBrowser());
    ASSERT_NE(avatar, nullptr);
    if (features::IsWebUIAvatarButtonEnabled()) {
      static_cast<WebUIAvatarToolbarButton*>(avatar)->NotifyIPHPromoChanged(
          has_promo);
    } else {
      static_cast<AvatarToolbarButton*>(avatar)->SetProperty(
          user_education::kHasInProductHelpPromoKey, has_promo);
    }
  }

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  BatchUploadServiceTestHelper& batch_upload_test_helper() {
    return batch_upload_test_helper_;
  }

  MockBatchUploadDelegate* mock_batch_upload_delegate() {
    return mock_batch_upload_delegate_;
  }

  // Sets up the needed information to give priortiy to `promo_type`.
  void SetupRequirementsForPromoType(
      signin::ProfileMenuAvatarButtonPromoInfo::Type promo_type) {
    // By default disable the preferences related to History sync to allow
    // History sync promos. Those are enabled by default in the
    // `syncer::TestSyncService`.
    SetHistoryAndTabsSyncingPreference(/*enable_sync=*/false);

    switch (promo_type) {
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::kHistorySyncPromo:
        break;
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::kBatchUploadPromo:
        // History Sync must be set to give priority to this promo.
        SetHistoryAndTabsSyncingPreference(/*enable_sync=*/true);
        // Set some local data.
        batch_upload_test_helper().SetReturnDescriptions(syncer::PASSWORDS,
                                                         /*item_count=*/5);
        break;
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::
          kBatchUploadBookmarksPromo: {
        // Set local bookmarks.
        batch_upload_test_helper().SetReturnDescriptions(syncer::BOOKMARKS,
                                                         /*item_count=*/5);
        // The user must be previously syncing with the currently signed in
        // account.
        AccountInfo primary_account =
            GetIdentityManager()->FindExtendedAccountInfo(
                GetIdentityManager()->GetPrimaryAccountInfo(
                    signin::ConsentLevel::kSignin));
        CHECK(!primary_account.IsEmpty());
        GetBrowser()->GetProfile()->GetPrefs()->SetString(
            prefs::kGoogleServicesLastSyncingGaiaId,
            primary_account.GetGaiaId().ToString());
        break;
      }
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::
          kBatchUploadWindows10DepreciationPromo:
        CHECK(switches::IsSigninWindows10DepreciationState());
        // Set some local data.
        batch_upload_test_helper().SetReturnDescriptions(syncer::PASSWORDS,
                                                         /*item_count=*/5);
        break;
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::kSigninPromo:
        // TODO(crbug.com/486109449): Adapt the tests to support this promo.
        NOTREACHED() << "Test for this promo is not supported yet.";
    }
  }
#endif

 protected:
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  void ClearMockBatchUploadDelegate() { mock_batch_upload_delegate_ = nullptr; }
#endif

 private:
  void SetTestingFactories(content::BrowserContext* context) {
    SyncServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        context, base::BindRepeating(
                     &TestingSyncFactoryFunction,
                     GetIdentityManager(Profile::FromBrowserContext(context))));

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    auto mock_batch_upload_delegate =
        std::make_unique<MockBatchUploadDelegate>();
    mock_batch_upload_delegate_ = mock_batch_upload_delegate.get();

    batch_upload_test_helper_.SetupBatchUploadTestingFactoryInProfile(
        Profile::FromBrowserContext(context),
        std::move(mock_batch_upload_delegate));
#endif
  }

  base::CallbackListSubscription dependency_manager_subscription_;
  std::vector<base::AutoReset<std::optional<base::TimeDelta>>> delay_resets_;
  gfx::ScopedAnimationDurationScaleMode zero_duration_mode_ =
      gfx::ScopedAnimationDurationScaleMode(
          gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  BatchUploadServiceTestHelper batch_upload_test_helper_;
  raw_ptr<MockBatchUploadDelegate> mock_batch_upload_delegate_ = nullptr;
#endif
};

class AvatarToolbarButtonBrowserTestBase
    : public InProcessBrowserTest,
      public AvatarToolbarButtonInterfaceBaseBrowserTest {
 protected:
  // AvatarToolbarButtonInterfaceBaseBrowserTest:
  BrowserWindowInterface* GetBrowser() const override { return browser(); }

  // InProcessBrowserTest:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    if (GetIdentityManager()) {
      // Puts `IdentityManager` in a known good state to avoid flakiness.
      signin::WaitForRefreshTokensLoaded(GetIdentityManager());
    }
  }

  void TearDownOnMainThread() override {
    GlobalBrowserCollection::GetInstance()->ForEach(
        [this](BrowserWindowInterface* browser_interface) {
          if (AvatarToolbarButtonInterface* button =
                  GetAvatarToolbarButtonInterface(browser_interface)) {
            button->ClearActiveStateForTesting();
          }
          return true;
        });
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    ClearMockBatchUploadDelegate();
#endif
    InProcessBrowserTest::TearDownOnMainThread();
  }
};

class AvatarToolbarButtonBrowserTest
    : public AvatarToolbarButtonBrowserTestBase,
      public testing::WithParamInterface<bool> {
 public:
  bool IsWebUIToolbarEnabled() const { return GetParam(); }

  AvatarToolbarButtonBrowserTest() {
    if (IsWebUIToolbarEnabled()) {
      scoped_feature_list_.InitWithFeatures(
          {features::kInitialWebUI, features::kWebUIAvatarButton}, {});
    } else {
      scoped_feature_list_.InitWithFeatures({}, {features::kWebUIAvatarButton});
    }
  }

  // Verifies partial-WebUI avatar layout invariants on `target_browser` (whose
  // profile must satisfy `AvatarToolbarButtonInterface::CanShowForProfile()`):
  // 1. `WebUIToolbarWebView`'s laid-out width equals its C++ preferred width.
  // 2. `WebUIAvatarToolbarButton::GetWidth()` in C++ is at least the rendered
  //    floating-point width of `<avatar-button>` in JavaScript (and within a
  //    small subpixel ceiling tolerance, since `gfx::GetStringWidth()` rounds
  //    text width up to the next integer DIP).
  // 3. `<avatar-button>` is unclipped: in partial WebUI mode, JavaScript
  //    responsive layout (`app.ts`) is inactive, so `<avatar-button>` never
  //    shrinks or elides its label when `WebUIToolbarWebView` is too narrow and
  //    would instead overflow past `window.innerWidth` (clipping at the WebView
  //    viewport edge). Checking `rect.right <= window.innerWidth` and
  //    `scrollWidth <= clientWidth` confirms both the viewport and inner label
  //    fit the full chip.
  void VerifyPartialWebUIAvatarLayout(BrowserWindowInterface* target_browser) {
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(target_browser);
    ASSERT_TRUE(browser_view);
    WebUIToolbarWebView* web_view =
        browser_view->toolbar()->GetWebUIToolbarViewForTesting();
    ASSERT_TRUE(web_view);
    auto* webui_avatar = static_cast<WebUIAvatarToolbarButton*>(
        GetAvatarToolbarButtonInterface(target_browser));
    ASSERT_TRUE(webui_avatar);

    views::test::RunScheduledLayout(browser_view);
    EXPECT_EQ(web_view->width(), web_view->GetPreferredSize().width());

    ASSERT_TRUE(content::WaitForLoadStop(web_view->web_contents()));
    ASSERT_TRUE(base::test::RunUntil([web_view]() {
      return content::EvalJs(web_view->web_contents(), "window.innerWidth") ==
             web_view->width();
    }));

    content::EvalJsResult result = content::EvalJs(web_view->web_contents(), R"(
          (async () => {
            await customElements.whenDefined('toolbar-app');
            const app = document.querySelector('toolbar-app');
            await app?.updateComplete;
            const avatar = app?.shadowRoot?.querySelector('#avatar');
            if (!avatar) {
              return null;
            }
            for (const root of [
                     avatar, avatar.shadowRoot, avatar.$.button?.shadowRoot]) {
              for (const anim of root?.getAnimations() ?? []) {
                try {
                  anim.finish();
                } catch (e) {
                }
              }
            }
            await avatar.updateComplete;
            await avatar.$.button?.updateComplete;
            const rect = avatar.getBoundingClientRect();
            return {
              width: rect.width,
              left: rect.left,
              right: rect.right,
              viewportWidth: window.innerWidth,
              textScrollWidth: avatar.$.text.scrollWidth,
              textClientWidth: avatar.$.text.clientWidth,
            };
          })()
        )");
    ASSERT_TRUE(result.is_ok()) << result.ExtractError();
    const base::DictValue& dict = result.ExtractDict();

    const std::optional<double> js_width = dict.FindDouble("width");
    const std::optional<double> js_left = dict.FindDouble("left");
    const std::optional<double> js_right = dict.FindDouble("right");
    const std::optional<double> viewport_width =
        dict.FindDouble("viewportWidth");
    const std::optional<double> text_scroll_width =
        dict.FindDouble("textScrollWidth");
    const std::optional<double> text_client_width =
        dict.FindDouble("textClientWidth");
    ASSERT_TRUE(js_width.has_value());
    ASSERT_TRUE(js_left.has_value());
    ASSERT_TRUE(js_right.has_value());
    ASSERT_TRUE(viewport_width.has_value());
    ASSERT_TRUE(text_scroll_width.has_value());
    ASSERT_TRUE(text_client_width.has_value());

    const int cpp_avatar_width = webui_avatar->GetWidth();
    EXPECT_GT(*js_width, 0.0);
    // C++ `GetWidth()` rounds text width up via `gfx::GetStringWidth()`, so it
    // should be >= the floating-point CSS width of `<avatar-button>` (which
    // includes `#button`'s inline margins since `:host` is `display: flex`),
    // within subpixel rounding tolerance.
    constexpr double kMaxCppOverestimatePx = 2.0;
    EXPECT_GE(static_cast<double>(cpp_avatar_width), *js_width);
    EXPECT_LE(static_cast<double>(cpp_avatar_width) - *js_width,
              kMaxCppOverestimatePx);

    // Verify `<avatar-button>` stays within the WebView viewport and `#text` is
    // not elided.
    EXPECT_GE(*js_left, 0.0);
    EXPECT_LE(*js_right, *viewport_width);
    EXPECT_LE(*text_scroll_width, *text_client_width + 1);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

#if !BUILDFLAG(IS_CHROMEOS)
// Verifies that in partial WebUI mode, setting and clearing an explicit label
// on `WebUIAvatarToolbarButton` dynamically expands and shrinks
// `WebUIToolbarWebView` to match `<avatar-button>`'s rendered width.
// Guarded to non-ChromeOS because ChromeOS hides the avatar button on regular
// profiles and Incognito/Guest states outrank `SetExplicitButtonState()`.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       PartialWebUIExplicitTextResizesToolbar) {
  if (!IsWebUIToolbarEnabled()) {
    return;
  }
  ASSERT_FALSE(features::IsWebUIToolbarFullyEnabled());

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  WebUIToolbarWebView* web_view =
      browser_view->toolbar()->GetWebUIToolbarViewForTesting();
  ASSERT_TRUE(web_view);
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  ASSERT_TRUE(avatar_button);

  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  avatar_accessor.WaitForAvatarButton();
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  VerifyPartialWebUIAvatarLayout(browser());
  const int icon_only_width = web_view->width();

  // Setting an explicit label should expand both the C++ avatar width and the
  // laid-out `WebUIToolbarWebView` width to fit the chip.
  const std::u16string test_text = u"Extended Test User Label";
  base::ScopedClosureRunner keep_visible =
      avatar_button->SetExplicitButtonState(
          test_text, /*accessibility_label=*/std::nullopt,
          /*explicit_action=*/std::nullopt, /*should_announce=*/false);
  ASSERT_TRUE(avatar_accessor.WaitForText(test_text));

  VerifyPartialWebUIAvatarLayout(browser());
  EXPECT_GT(web_view->width(), icon_only_width);

  // Clearing the explicit label should shrink `WebUIToolbarWebView` back to its
  // original icon-only width.
  keep_visible.RunAndReset();
  ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  VerifyPartialWebUIAvatarLayout(browser());
  EXPECT_EQ(web_view->width(), icon_only_width);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Verifies across all platforms (including ChromeOS, where regular profiles
// hide the avatar button) that an Incognito browser with a labeled avatar chip
// reserves the full chip width in partial WebUI mode.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       PartialWebUILabeledAvatarReservesSpace) {
  if (!IsWebUIToolbarEnabled()) {
    return;
  }
  ASSERT_FALSE(features::IsWebUIToolbarFullyEnabled());

  BrowserWindowInterface* incognito_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  AvatarToolbarButtonTestAccessor incognito_accessor(incognito_browser);
  ASSERT_TRUE(incognito_accessor.WaitForTextNotEqual(std::u16string()));

  auto* webui_avatar = static_cast<WebUIAvatarToolbarButton*>(
      GetAvatarToolbarButtonInterface(incognito_browser));
  ASSERT_TRUE(webui_avatar);
  EXPECT_GT(webui_avatar->GetWidth(),
            GetLayoutConstant(LayoutConstant::kToolbarButtonHeight));

  VerifyPartialWebUIAvatarLayout(incognito_browser);
}

// Verifies that when `AvatarToolbarButtonInterface::CanShowForProfile()` is
// false (regular profiles on ChromeOS, or DevTools OTR profiles on other
// platforms), `WebUIAvatarToolbarButton::GetWidth()` returns 0,
// `WebUIToolbarWebView` reserves no avatar slot, and `<avatar-button>` is
// omitted from the DOM.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       PartialWebUIHiddenAvatarReservesZeroWidth) {
  if (!IsWebUIToolbarEnabled()) {
    return;
  }
  ASSERT_FALSE(features::IsWebUIToolbarFullyEnabled());

#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, the fixture's regular `browser()` hides the avatar button, and
  // an Incognito browser shows one.
  BrowserWindowInterface* hidden_avatar_browser = browser();
  BrowserWindowInterface* visible_avatar_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
#else
  // On non-ChromeOS, the fixture's regular `browser()` shows the avatar button,
  // and a DevTools OTR browser hides it.
  BrowserWindowInterface* visible_avatar_browser = browser();
  Profile* devtools_profile = browser()->GetProfile()->GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForDevTools(),
      /*create_if_needed=*/true);
  BrowserWindowInterface* hidden_avatar_browser =
      CreateBrowser(devtools_profile);
#endif
  ASSERT_FALSE(AvatarToolbarButtonInterface::CanShowForProfile(
      hidden_avatar_browser->GetProfile()));
  ASSERT_TRUE(AvatarToolbarButtonInterface::CanShowForProfile(
      visible_avatar_browser->GetProfile()));

  AvatarToolbarButtonTestAccessor visible_accessor(visible_avatar_browser);
  visible_accessor.WaitForAvatarButton();

  auto* hidden_avatar = static_cast<WebUIAvatarToolbarButton*>(
      GetAvatarToolbarButtonInterface(hidden_avatar_browser));
  auto* visible_avatar = static_cast<WebUIAvatarToolbarButton*>(
      GetAvatarToolbarButtonInterface(visible_avatar_browser));
  ASSERT_TRUE(hidden_avatar);
  ASSERT_TRUE(visible_avatar);
  EXPECT_EQ(hidden_avatar->GetWidth(), 0);
  EXPECT_GT(visible_avatar->GetWidth(), 0);

  BrowserView* hidden_browser_view =
      BrowserView::GetBrowserViewForBrowser(hidden_avatar_browser);
  BrowserView* visible_browser_view =
      BrowserView::GetBrowserViewForBrowser(visible_avatar_browser);
  WebUIToolbarWebView* hidden_web_view =
      hidden_browser_view->toolbar()->GetWebUIToolbarViewForTesting();
  WebUIToolbarWebView* visible_web_view =
      visible_browser_view->toolbar()->GetWebUIToolbarViewForTesting();
  ASSERT_TRUE(hidden_web_view);
  ASSERT_TRUE(visible_web_view);

  views::test::RunScheduledLayout(hidden_browser_view);
  views::test::RunScheduledLayout(visible_browser_view);

  const int width_without_avatar = hidden_web_view->GetPreferredSize().width();
  EXPECT_EQ(hidden_web_view->width(), width_without_avatar);

  // `visible_web_view` has the exact same non-avatar WebUI buttons enabled as
  // `hidden_web_view`, plus `visible_avatar->GetWidth()` (and one inter-button
  // `kToolbarIconDefaultMargin` gap if `hidden_web_view` already had at least
  // one other WebUI button).
  const int gap = GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin);
  const int expected_avatar_contribution =
      visible_avatar->GetWidth() + (width_without_avatar > 0 ? gap : 0);
  EXPECT_EQ(visible_web_view->GetPreferredSize().width() - width_without_avatar,
            expected_avatar_contribution);

  // Confirm `<toolbar-app>` does not stamp `<avatar-button>` in DOM when
  // `!CanShowForProfile()`.
  ASSERT_TRUE(content::WaitForLoadStop(hidden_web_view->web_contents()));
  EXPECT_EQ(true, content::EvalJs(hidden_web_view->web_contents(), R"(
        (async () => {
          await customElements.whenDefined('toolbar-app');
          const app = document.querySelector('toolbar-app');
          if (!app || !app.shadowRoot) {
            return false;
          }
          await app.updateComplete;
          return app.shadowRoot.querySelector('#avatar') === null;
        })()
      )"));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest, IncognitoWindowCount) {
  Profile* profile = browser()->GetProfile();
  BrowserWindowInterface* browser1 = CreateIncognitoBrowser(profile);
  AvatarToolbarButtonTestAccessor avatar_accessor1(browser1);
  EXPECT_TRUE(avatar_accessor1.GetEnabled());
  EXPECT_TRUE(avatar_accessor1.GetVisible());
  EXPECT_FALSE(GetWindowCountInAvatarButtonText(browser1).has_value());

  BrowserWindowInterface* browser2 = CreateIncognitoBrowser(profile);
  EXPECT_EQ(std::optional<int>(2),
            GetWindowCountInAvatarButtonText(browser1,
                                             /*wait_for_number=*/true));
  EXPECT_EQ(std::optional<int>(2),
            GetWindowCountInAvatarButtonText(browser2,
                                             /*wait_for_number=*/true));

  CloseBrowserSynchronously(browser2);
  EXPECT_FALSE(GetWindowCountInAvatarButtonText(browser1).has_value());
}

class AvatarToolbarButtonEnterpriseIsolatedBrowserTest
    : public AvatarToolbarButtonBrowserTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonEnterpriseIsolatedBrowserTest,
                       EnterpriseIsolatedWindowCount) {
  Profile* profile = browser()->GetProfile();
  BrowserWindowInterface* browser1 = CreateIncognitoBrowser(profile);
  ASSERT_TRUE(browser1->GetProfile()->IsEnterpriseIsolatedModeProfile());
  AvatarToolbarButtonTestAccessor avatar_accessor1(browser1);
  EXPECT_TRUE(avatar_accessor1.GetEnabled());
  EXPECT_TRUE(avatar_accessor1.GetVisible());
  EXPECT_FALSE(GetWindowCountInAvatarButtonText(browser1).has_value());

  BrowserWindowInterface* browser2 = CreateIncognitoBrowser(profile);
  EXPECT_EQ(std::optional<int>(2),
            GetWindowCountInAvatarButtonText(browser1,
                                             /*wait_for_number=*/true));
  EXPECT_EQ(std::optional<int>(2),
            GetWindowCountInAvatarButtonText(browser2,
                                             /*wait_for_number=*/true));

  CloseBrowserSynchronously(browser2);
  EXPECT_FALSE(GetWindowCountInAvatarButtonText(browser1).has_value());
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest, GuestWindowCount) {
  BrowserWindowInterface* browser1 = CreateGuestBrowser();
  AvatarToolbarButtonTestAccessor avatar_accessor1(browser1);
  EXPECT_TRUE(avatar_accessor1.GetEnabled());
  EXPECT_TRUE(avatar_accessor1.GetVisible());
  EXPECT_FALSE(GetWindowCountInAvatarButtonText(browser1).has_value());

  BrowserWindowInterface* browser2 = CreateGuestBrowser();
  EXPECT_EQ(std::optional<int>(2),
            GetWindowCountInAvatarButtonText(browser1,
                                             /*wait_for_number=*/true));
  EXPECT_EQ(std::optional<int>(2),
            GetWindowCountInAvatarButtonText(browser2,
                                             /*wait_for_number=*/true));

  CloseBrowserSynchronously(browser2);
  EXPECT_FALSE(GetWindowCountInAvatarButtonText(browser1).has_value());
}
#else
class AvatarToolbarButtonAshBrowserTest
    : public AvatarToolbarButtonBrowserTestBase {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Adding these command lines simulates Ash in Guest mode.
    command_line->AppendSwitch(ash::switches::kGuestSession);
    command_line->AppendSwitchASCII(ash::switches::kLoginUser,
                                    user_manager::kGuestUserName);
    command_line->AppendSwitchASCII(ash::switches::kLoginProfile,
                                    TestingProfile::kTestUserProfileDir);
    command_line->AppendSwitch(switches::kIncognito);
  }
};

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonAshBrowserTest, GuestSession) {
  Profile* guest_profile = browser()->GetProfile();
  ASSERT_TRUE(guest_profile->IsGuestSession());

  EXPECT_TRUE(AvatarToolbarButtonTestAccessor(browser()).GetVisible());
  EXPECT_FALSE(AvatarToolbarButtonTestAccessor(browser()).GetEnabled());

  EXPECT_EQ(AvatarToolbarButtonTestAccessor(browser()).GetText(),
            l10n_util::GetPluralStringFUTF16(IDS_AVATAR_BUTTON_GUEST, 1));

  BrowserWindowInterface* browser_2 = CreateBrowser(guest_profile);
  EXPECT_TRUE(AvatarToolbarButtonTestAccessor(browser_2).GetVisible());
  EXPECT_FALSE(AvatarToolbarButtonTestAccessor(browser_2).GetEnabled());

  // Browser count is not taken into consideration on purpose for Ash Guest
  // windows since the button is not enabled, both buttons still show the same
  // text as if it was a single window, which is different from other platforms.
  EXPECT_EQ(AvatarToolbarButtonTestAccessor(browser()).GetText(),
            l10n_util::GetPluralStringFUTF16(IDS_AVATAR_BUTTON_GUEST, 1));
  EXPECT_EQ(AvatarToolbarButtonTestAccessor(browser_2).GetText(),
            l10n_util::GetPluralStringFUTF16(IDS_AVATAR_BUTTON_GUEST, 1));
}
#endif

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest, DefaultBrowser) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
#if BUILDFLAG(IS_CHROMEOS)
  // No avatar button is shown in normal Ash windows.
  EXPECT_FALSE(avatar_accessor.GetVisible());
#else
  EXPECT_TRUE(avatar_accessor.GetVisible());
  EXPECT_TRUE(avatar_accessor.GetEnabled());
#endif
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest, IncognitoBrowser) {
  BrowserWindowInterface* browser1 =
      CreateIncognitoBrowser(browser()->GetProfile());
  AvatarToolbarButtonTestAccessor avatar_accessor1(browser1);
  // Incognito browsers always show an enabled avatar button.
  EXPECT_TRUE(avatar_accessor1.GetVisible());
  EXPECT_TRUE(avatar_accessor1.GetEnabled());
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       RunWhenVisibleWhenAlreadyVisible) {
#if BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* target_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
#else
  BrowserWindowInterface* target_browser = browser();
#endif
  ASSERT_TRUE(AvatarToolbarButtonInterface::CanShowForProfile(
      target_browser->GetProfile()));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return BrowserElements::From(target_browser)
               ->GetElement(kToolbarAvatarButtonElementId) != nullptr;
  }));

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(target_browser);
  ASSERT_TRUE(avatar);

  base::test::TestFuture<views::BubbleAnchor, base::ScopedClosureRunner> future;
  avatar->RunWhenVisible(future.GetCallback());
  ASSERT_TRUE(future.IsReady());
  auto [resolved_anchor, resolved_keep_visible] = future.Take();

  EXPECT_FALSE(resolved_anchor.IsNull());
  EXPECT_FALSE(resolved_anchor.GetAnchorRect().IsEmpty());

  if (IsWebUIToolbarEnabled()) {
    ui::TrackedElement* element =
        BrowserElements::From(target_browser)
            ->GetElement(kToolbarAvatarButtonElementId);
    ASSERT_TRUE(element);
    EXPECT_EQ(resolved_anchor.GetIfElement(), element);
    EXPECT_EQ(resolved_anchor.GetAnchorRect(), element->GetScreenBounds());
    EXPECT_TRUE(resolved_keep_visible);
  } else {
    AvatarToolbarButton* avatar_view =
        BrowserView::GetBrowserViewForBrowser(target_browser)
            ->toolbar()
            ->avatar_toolbar_button();
    ASSERT_TRUE(avatar_view);
    EXPECT_EQ(resolved_anchor.GetIfView(), avatar_view);
    EXPECT_EQ(resolved_anchor.GetAnchorRect(),
              avatar_view->GetAnchorBoundsInScreen());
    // Default InProcessBrowserTest prevents Views toolbar overflow; see
    // AvatarToolbarButtonViewsOverflowBrowserTest for non-null tokens.
    EXPECT_FALSE(resolved_keep_visible);
  }
  resolved_anchor = views::BubbleAnchor();
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       RunWhenVisibleWhenCannotShowForProfile) {
  auto verify_cannot_show_fallback =
      [&](BrowserWindowInterface* target_browser) {
        ASSERT_FALSE(AvatarToolbarButtonInterface::CanShowForProfile(
            target_browser->GetProfile()));
        EXPECT_FALSE(
            AvatarToolbarButtonTestAccessor(target_browser).GetVisible());
        EXPECT_EQ(BrowserElements::From(target_browser)
                      ->GetElement(kToolbarAvatarButtonElementId),
                  nullptr);

        AvatarToolbarButtonInterface* avatar =
            GetAvatarToolbarButtonInterface(target_browser);
        ASSERT_TRUE(avatar);

        base::test::TestFuture<views::BubbleAnchor, base::ScopedClosureRunner>
            future;
        avatar->RunWhenVisible(future.GetCallback());
        ASSERT_TRUE(future.IsReady());
        auto [resolved_anchor, resolved_keep_visible] = future.Take();

        EXPECT_FALSE(resolved_keep_visible);
        ASSERT_FALSE(resolved_anchor.IsNull());
        ASSERT_NE(resolved_anchor.GetIfView(), nullptr);
        EXPECT_TRUE(resolved_anchor.GetIfView()->GetVisible());
        EXPECT_FALSE(resolved_anchor.GetAnchorRect().IsEmpty());
        BrowserView* browser_view =
            BrowserView::GetBrowserViewForBrowser(target_browser);
        EXPECT_EQ(resolved_anchor.GetIfView()->GetWidget(),
                  browser_view->GetWidget());
        EXPECT_EQ(resolved_anchor.GetIfView(), browser_view->toolbar());
      };

  Profile* devtools_profile = browser()->GetProfile()->GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForDevTools(),
      /*create_if_needed=*/true);
  BrowserWindowInterface* devtools_browser = CreateBrowser(devtools_profile);
  ASSERT_NO_FATAL_FAILURE(verify_cannot_show_fallback(devtools_browser));
  CloseBrowserSynchronously(devtools_browser);

#if BUILDFLAG(IS_CHROMEOS)
  ASSERT_NO_FATAL_FAILURE(verify_cannot_show_fallback(browser()));
#endif
}

class AvatarToolbarButtonViewsOverflowBrowserTest
    : public AvatarToolbarButtonBrowserTestBase {
 public:
  AvatarToolbarButtonViewsOverflowBrowserTest() {
    ToolbarControllerUtil::SetPreventOverflowForTesting(false);
    scoped_feature_list_.InitWithFeatures(
        {}, {features::kInitialWebUI, features::kWebUIAvatarButton});
  }

  ~AvatarToolbarButtonViewsOverflowBrowserTest() override {
    ToolbarControllerUtil::SetPreventOverflowForTesting(true);
  }

  void OverflowToolbar(BrowserView* browser_view) {
    ToolbarView* toolbar = browser_view->toolbar();
    constexpr gfx::Size kDummySize(34, 34);
    int added_width = 0;
    while (added_width <= toolbar->width()) {
      auto dummy = std::make_unique<ToolbarButton>();
      dummy->SetPreferredSize(kDummySize);
      dummy->SetMinSize(kDummySize);
      dummy->GetViewAccessibility().SetName(u"dummy");
      dummy->SetVisible(true);
      toolbar->AddChildView(std::move(dummy));
      added_width += kDummySize.width();
      views::test::RunScheduledLayout(browser_view);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonViewsOverflowBrowserTest,
                       RunWhenVisibleOverflowAndKeepVisible) {
#if BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* target_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
#else
  BrowserWindowInterface* target_browser = browser();
#endif

  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(target_browser);
  ASSERT_TRUE(browser_view);
  ToolbarView* toolbar = browser_view->toolbar();
  ASSERT_TRUE(toolbar);
  AvatarToolbarButton* avatar_button = toolbar->avatar_toolbar_button();
  ASSERT_TRUE(avatar_button);
  ASSERT_TRUE(toolbar->toolbar_controller());
  ASSERT_TRUE(avatar_button->GetVisible());

  // When already visible, RunWhenVisible invokes its callback synchronously
  // and returns a `keep_visible` closure that prevents toolbar overflow.
  base::test::TestFuture<views::BubbleAnchor, base::ScopedClosureRunner>
      initial_future;
  avatar_button->RunWhenVisible(initial_future.GetCallback());
  ASSERT_TRUE(initial_future.IsReady());
  auto [initial_anchor, keep_visible_while_shown] = initial_future.Take();

  EXPECT_EQ(initial_anchor.GetIfView(), avatar_button);
  EXPECT_EQ(initial_anchor.GetAnchorRect(),
            avatar_button->GetAnchorBoundsInScreen());
  EXPECT_TRUE(keep_visible_while_shown);
  initial_anchor = views::BubbleAnchor();

  // Add enough dummy buttons to exceed the toolbar width; `avatar_button`
  // remains visible while `keep_visible_while_shown` is held.
  OverflowToolbar(browser_view);
  EXPECT_TRUE(avatar_button->GetVisible());
  EXPECT_FALSE(toolbar->toolbar_controller()->IsElementOverflowedForTesting(
      kToolbarAvatarButtonElementId));

  // Releasing `keep_visible_while_shown` allows `avatar_button` to overflow.
  keep_visible_while_shown.RunAndReset();
  views::test::RunScheduledLayout(browser_view);
  ASSERT_FALSE(avatar_button->GetVisible());
  ASSERT_TRUE(toolbar->toolbar_controller()->IsElementOverflowedForTesting(
      kToolbarAvatarButtonElementId));
  EXPECT_EQ(BrowserElements::From(target_browser)
                ->GetElement(kToolbarAvatarButtonElementId),
            nullptr);

  // When overflowed, RunWhenVisible synchronously pops out `avatar_button`
  // with valid screen bounds, and overlapping tokens keep it popped out until
  // the last token is released.
  base::test::TestFuture<views::BubbleAnchor, base::ScopedClosureRunner>
      popped_out_future_1;
  avatar_button->RunWhenVisible(popped_out_future_1.GetCallback());
  ASSERT_TRUE(popped_out_future_1.IsReady());
  auto [popped_out_anchor_1, keep_visible_1] = popped_out_future_1.Take();

  EXPECT_TRUE(avatar_button->GetVisible());
  EXPECT_NE(BrowserElements::From(target_browser)
                ->GetElement(kToolbarAvatarButtonElementId),
            nullptr);
  EXPECT_EQ(popped_out_anchor_1.GetIfView(), avatar_button);
  EXPECT_FALSE(popped_out_anchor_1.GetAnchorRect().IsEmpty());
  EXPECT_EQ(popped_out_anchor_1.GetAnchorRect(),
            avatar_button->GetAnchorBoundsInScreen());
  EXPECT_TRUE(keep_visible_1);
  popped_out_anchor_1 = views::BubbleAnchor();

  base::test::TestFuture<views::BubbleAnchor, base::ScopedClosureRunner>
      popped_out_future_2;
  avatar_button->RunWhenVisible(popped_out_future_2.GetCallback());
  ASSERT_TRUE(popped_out_future_2.IsReady());
  auto [popped_out_anchor_2, keep_visible_2] = popped_out_future_2.Take();
  EXPECT_TRUE(keep_visible_2);
  popped_out_anchor_2 = views::BubbleAnchor();

  // Releasing the first token keeps `avatar_button` popped out.
  keep_visible_1.RunAndReset();
  views::test::RunScheduledLayout(browser_view);
  EXPECT_TRUE(avatar_button->GetVisible());
  EXPECT_FALSE(toolbar->toolbar_controller()->IsElementOverflowedForTesting(
      kToolbarAvatarButtonElementId));

  // Releasing the last token allows `avatar_button` to overflow again.
  keep_visible_2.RunAndReset();
  views::test::RunScheduledLayout(browser_view);
  EXPECT_FALSE(avatar_button->GetVisible());
  EXPECT_TRUE(toolbar->toolbar_controller()->IsElementOverflowedForTesting(
      kToolbarAvatarButtonElementId));
}

// Tests that pressing the avatar button (e.g., via a keyboard accelerator)
// while it is overflowed will temporarily make it visible to anchor the profile
// menu, and that it returns to the overflow menu when the profile menu closes.
IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonViewsOverflowBrowserTest,
                       RunWhenVisibleButtonPressedWhenOverflowed) {
#if BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* target_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
#else
  BrowserWindowInterface* target_browser = browser();
#endif

  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(target_browser);
  ASSERT_TRUE(browser_view);
  ToolbarView* toolbar = browser_view->toolbar();
  ASSERT_TRUE(toolbar);
  AvatarToolbarButton* avatar_button = toolbar->avatar_toolbar_button();
  ASSERT_TRUE(avatar_button);

  OverflowToolbar(browser_view);
  ASSERT_FALSE(avatar_button->GetVisible());
  ASSERT_TRUE(toolbar->toolbar_controller()->IsElementOverflowedForTesting(
      kToolbarAvatarButtonElementId));

  avatar_button->ButtonPressed(/*is_source_accelerator=*/true);

  ProfileMenuCoordinator* coordinator =
      ProfileMenuCoordinator::From(target_browser);
  ASSERT_TRUE(coordinator);
  // `BatchUploadServiceTestHelper` resolves synchronously in this fixture, so
  // the profile menu is already showing when `ButtonPressed()` returns. Check
  // synchronously and disable close-on-deactivate before spinning any RunLoop
  // so concurrent browser_tests windows stealing OS focus cannot close the
  // bubble prematurely.
  ASSERT_TRUE(coordinator->IsShowing());
  EXPECT_TRUE(avatar_button->GetVisible());

  ProfileMenuViewBase* menu_view =
      coordinator->GetProfileMenuViewBaseForTesting();
  ASSERT_TRUE(menu_view);
  menu_view->set_close_on_deactivate(false);
  EXPECT_EQ(menu_view->GetAnchorRect(),
            avatar_button->GetAnchorBoundsInScreen());

  views::test::WidgetDestroyedWaiter menu_destroyed(menu_view->GetWidget());
  menu_view->GetWidget()->Close();
  menu_destroyed.Wait();

  views::test::RunScheduledLayout(browser_view);
  EXPECT_FALSE(avatar_button->GetVisible());
  EXPECT_TRUE(toolbar->toolbar_controller()->IsElementOverflowedForTesting(
      kToolbarAvatarButtonElementId));
}

// Tests that pressing an overflowed avatar button that has an explicit action
// runs the action without popping the button out. ChromeOS only shows the
// avatar button for Incognito and Guest profiles, whose button states outrank
// explicit states, so explicit actions never run there.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonViewsOverflowBrowserTest,
                       ExplicitActionDoesNotPopOutWhenOverflowed) {
  BrowserWindowInterface* target_browser = browser();

  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(target_browser);
  ASSERT_TRUE(browser_view);
  ToolbarView* toolbar = browser_view->toolbar();
  ASSERT_TRUE(toolbar);
  AvatarToolbarButton* avatar_button = toolbar->avatar_toolbar_button();
  ASSERT_TRUE(avatar_button);

  int action_count = 0;
  AvatarToolbarButtonInterface* avatar_interface = avatar_button;
  base::ScopedClosureRunner reset_explicit_state =
      avatar_interface->SetExplicitButtonState(
          u"Avatar button text",
          /*accessibility_label=*/std::nullopt,
          base::BindLambdaForTesting(
              [&](bool /*is_source_accelerator*/) { ++action_count; }));

  OverflowToolbar(browser_view);
  ASSERT_FALSE(avatar_button->GetVisible());
  ASSERT_TRUE(toolbar->toolbar_controller()->IsElementOverflowedForTesting(
      kToolbarAvatarButtonElementId));

  avatar_button->ButtonPressed(/*is_source_accelerator=*/false);
  EXPECT_EQ(action_count, 1);

  views::test::RunScheduledLayout(browser_view);
  EXPECT_FALSE(avatar_button->GetVisible());
  EXPECT_TRUE(toolbar->toolbar_controller()->IsElementOverflowedForTesting(
      kToolbarAvatarButtonElementId));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Tests that pressing an overflowed avatar button leaves it overflowed while
// the profile menu waits for promo results, then pops it out to anchor the
// menu once they arrive, and lets it overflow again when the menu closes.
IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonViewsOverflowBrowserTest,
                       ButtonPressedWhenOverflowedPopsOutAfterPromoResults) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  ToolbarView* toolbar = browser_view->toolbar();
  ASSERT_TRUE(toolbar);
  AvatarToolbarButton* avatar_button = toolbar->avatar_toolbar_button();
  ASSERT_TRUE(avatar_button);

  OverflowToolbar(browser_view);
  ASSERT_FALSE(avatar_button->GetVisible());
  ASSERT_TRUE(toolbar->toolbar_controller()->IsElementOverflowedForTesting(
      kToolbarAvatarButtonElementId));

  // Hold the promo lookup until `FireReturnDescriptionRequest()`.
  batch_upload_test_helper().SetReturnDescriptionOnRequest(true);

  avatar_button->ButtonPressed(/*is_source_accelerator=*/true);

  ProfileMenuCoordinator* coordinator = ProfileMenuCoordinator::From(browser());
  ASSERT_TRUE(coordinator);
  EXPECT_FALSE(coordinator->IsShowing());
  views::test::RunScheduledLayout(browser_view);
  EXPECT_FALSE(avatar_button->GetVisible());
  EXPECT_TRUE(toolbar->toolbar_controller()->IsElementOverflowedForTesting(
      kToolbarAvatarButtonElementId));

  // Firing the lookup and the Views `RunWhenVisible()` both run synchronously,
  // so the menu is already showing. Check synchronously and disable
  // close-on-deactivate before spinning any RunLoop so concurrent
  // browser_tests windows stealing OS focus cannot close the bubble.
  batch_upload_test_helper().FireReturnDescriptionRequest();
  ASSERT_TRUE(coordinator->IsShowing());
  EXPECT_TRUE(avatar_button->GetVisible());

  ProfileMenuViewBase* menu_view =
      coordinator->GetProfileMenuViewBaseForTesting();
  ASSERT_TRUE(menu_view);
  menu_view->set_close_on_deactivate(false);
  EXPECT_EQ(menu_view->GetAnchorRect(),
            avatar_button->GetAnchorBoundsInScreen());

  views::test::WidgetDestroyedWaiter menu_destroyed(menu_view->GetWidget());
  menu_view->GetWidget()->Close();
  menu_destroyed.Wait();

  views::test::RunScheduledLayout(browser_view);
  EXPECT_FALSE(avatar_button->GetVisible());
  EXPECT_TRUE(toolbar->toolbar_controller()->IsElementOverflowedForTesting(
      kToolbarAvatarButtonElementId));
}

// Tests that closing the browser while the profile menu waits for promo
// results drops the pending request without showing a menu or crashing.
IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonViewsOverflowBrowserTest,
                       BrowserClosedWhileWaitingForPromoResults) {
  BrowserWindowInterface* target_browser =
      CreateBrowser(browser()->GetProfile());
  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(target_browser);
  ASSERT_TRUE(browser_view);
  AvatarToolbarButton* avatar_button =
      browser_view->toolbar()->avatar_toolbar_button();
  ASSERT_TRUE(avatar_button);

  OverflowToolbar(browser_view);
  ASSERT_FALSE(avatar_button->GetVisible());

  batch_upload_test_helper().SetReturnDescriptionOnRequest(true);
  avatar_button->ButtonPressed(/*is_source_accelerator=*/false);
  ASSERT_FALSE(ProfileMenuCoordinator::From(target_browser)->IsShowing());

  CloseBrowserSynchronously(target_browser);
  batch_upload_test_helper().FireReturnDescriptionRequest();

  // The original browser does not show a menu for the dropped request.
  EXPECT_FALSE(ProfileMenuCoordinator::From(browser())->IsShowing());
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

class AvatarToolbarButtonWebAppBrowserTest
    : public AvatarToolbarButtonBrowserTest {
 public:
  void SetUpOnMainThread() override {
    AvatarToolbarButtonBrowserTest::SetUpOnMainThread();
    os_integration_override_ =
        web_app::OsIntegrationTestOverrideImpl::OverrideForTesting();
  }

  void TearDownOnMainThread() override {
    for (Profile* profile :
         g_browser_process->profile_manager()->GetLoadedProfiles()) {
      web_app::test::UninstallAllWebApps(profile);
    }
    os_integration_override_.reset();
    AvatarToolbarButtonBrowserTest::TearDownOnMainThread();
  }

 protected:
  WebAppFrameToolbarTestHelper& toolbar_helper() {
    return web_app_frame_toolbar_helper_;
  }

 private:
  std::unique_ptr<web_app::OsIntegrationTestOverrideImpl::BlockingRegistration>
      os_integration_override_;
  WebAppFrameToolbarTestHelper web_app_frame_toolbar_helper_;
};

#if !BUILDFLAG(IS_CHROMEOS)
// Tests `RunWhenVisible` in a Password Manager web app window, which shows a
// Views `AvatarToolbarButton` inside `WebAppToolbarButtonContainer` even when
// the WebUI toolbar is enabled.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonWebAppBrowserTest,
                       RunWhenVisibleInPasswordManagerWebApp) {
  constexpr char kPasswordManagerId[] = "chrome://password-manager/";
  constexpr char kPasswordManagerPWAUrl[] =
      "chrome://password-manager/?source=pwa";
  auto web_app_info = std::make_unique<web_app::WebAppInstallInfo>(
      webapps::ManifestId(GURL(kPasswordManagerId)),
      GURL(kPasswordManagerPWAUrl));
  web_app_info->title = u"Password Manager";

  toolbar_helper().InstallAndLaunchCustomWebApp(
      browser(), std::move(web_app_info), GURL(kPasswordManagerPWAUrl));
  BrowserWindowInterface* app_browser = toolbar_helper().app_browser();
  ASSERT_TRUE(app_browser);

  WebAppToolbarButtonContainer* right_container =
      toolbar_helper()
          .GetWebAppFrameToolbar()
          ->get_right_container_for_testing();
  ASSERT_TRUE(right_container);
  AvatarToolbarButton* avatar_view = right_container->avatar_button();
  ASSERT_TRUE(avatar_view);
  EXPECT_TRUE(avatar_view->GetVisible());

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(app_browser);
  ASSERT_EQ(avatar, avatar_view);

  base::test::TestFuture<views::BubbleAnchor, base::ScopedClosureRunner> future;
  avatar->RunWhenVisible(future.GetCallback());
  ASSERT_TRUE(future.IsReady());
  auto [resolved_anchor, resolved_keep_visible] = future.Take();

  ASSERT_NE(resolved_anchor.GetIfView(), nullptr);
  EXPECT_EQ(resolved_anchor.GetIfView(), avatar_view);
  EXPECT_TRUE(resolved_anchor.GetIfView()->GetVisible());
  EXPECT_FALSE(resolved_anchor.GetAnchorRect().IsEmpty());
  EXPECT_FALSE(resolved_keep_visible);
  resolved_anchor = views::BubbleAnchor();
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Tests `RunWhenVisible` in a regular web app window. On macOS, single-profile
// regular web apps create a hidden `AvatarToolbarButton` inside
// `WebAppToolbarButtonContainer`, so `RunWhenVisible` falls back to returning
// that parent container as the anchor; on other platforms, regular web apps do
// not create a profile menu button in the app frame toolbar.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonWebAppBrowserTest,
                       RunWhenVisibleInRegularWebApp) {
  toolbar_helper().InstallAndLaunchWebApp(browser(), GURL("https://test.org"));
  BrowserWindowInterface* app_browser = toolbar_helper().app_browser();
  ASSERT_TRUE(app_browser);

#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(AvatarToolbarButtonInterface::CanShowForProfile(
      app_browser->GetProfile()));
  WebAppToolbarButtonContainer* right_container =
      toolbar_helper()
          .GetWebAppFrameToolbar()
          ->get_right_container_for_testing();
  ASSERT_TRUE(right_container);
  AvatarToolbarButton* avatar_view = right_container->avatar_button();
  ASSERT_TRUE(avatar_view);
  ASSERT_FALSE(avatar_view->GetVisible());

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(app_browser);
  ASSERT_EQ(avatar, avatar_view);

  base::test::TestFuture<views::BubbleAnchor, base::ScopedClosureRunner> future;
  avatar->RunWhenVisible(future.GetCallback());
  ASSERT_TRUE(future.IsReady());
  auto [resolved_anchor, resolved_keep_visible] = future.Take();

  ASSERT_NE(resolved_anchor.GetIfView(), nullptr);
  EXPECT_EQ(resolved_anchor.GetIfView(), right_container);
  EXPECT_TRUE(resolved_anchor.GetIfView()->GetVisible());
  EXPECT_FALSE(resolved_anchor.GetAnchorRect().IsEmpty());
  EXPECT_FALSE(resolved_keep_visible);
  resolved_anchor = views::BubbleAnchor();
#else
  EXPECT_EQ(GetAvatarToolbarButtonInterface(app_browser), nullptr);
#endif
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonEnterpriseIsolatedBrowserTest,
                       EnterpriseIsolatedBrowser) {
  BrowserWindowInterface* browser1 =
      CreateIncognitoBrowser(browser()->GetProfile());
  ASSERT_TRUE(browser1->GetProfile()->IsEnterpriseIsolatedModeProfile());
  AvatarToolbarButtonTestAccessor avatar_accessor1(browser1);
  // Enterprise isolated browsers always show an enabled avatar button.
  EXPECT_TRUE(avatar_accessor1.GetVisible());
  EXPECT_TRUE(avatar_accessor1.GetEnabled());
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest, SigninBrowser) {
  // Create an Incognito browser first.
  CreateIncognitoBrowser(browser()->GetProfile());
  // Create a portal signin browser which will not be the Incognito browser.
  Profile::OTRProfileID profile_id(
      Profile::OTRProfileID::CreateUniqueForCaptivePortal());
  BrowserWindowInterface* browser1 = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile()->GetOffTheRecordProfile(
                                    profile_id,
                                    /*create_if_needed=*/true),
                                /*from_user_gesture=*/true));
  AddBlankTabAndShow(browser1);
  AvatarToolbarButtonTestAccessor avatar_accessor1(browser1);
  // On ChromeOS, captive portal signin windows show a
  // disabled avatar button to indicate that the window is incognito.
  EXPECT_TRUE(avatar_accessor1.GetVisible());
  EXPECT_TRUE(avatar_accessor1.WaitForEnabled(false));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       DefaultBrowserOptimizations) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_FALSE(avatar_accessor.GetVisible());
  EXPECT_EQ(avatar_accessor.GetState(), AvatarToolbarButtonState::kNormal);
  EXPECT_EQ(avatar_accessor.GetText(), std::u16string());

  if (!IsWebUIToolbarEnabled()) {
    // On a regular ChromeOS browser (`!CanShowForProfile()`), `label()` should
    // not paint to a layer, whereas on an Incognito browser it does.
    auto has_child_layer = [](const views::View* view) {
      return std::ranges::any_of(
          view->children(),
          [](const views::View* child) { return child->layer() != nullptr; });
    };

    AvatarToolbarButton* avatar_button =
        BrowserView::GetBrowserViewForBrowser(browser())
            ->toolbar()
            ->avatar_toolbar_button();
    ASSERT_TRUE(avatar_button);
    EXPECT_FALSE(has_child_layer(avatar_button));

    BrowserWindowInterface* incognito_browser =
        CreateIncognitoBrowser(browser()->GetProfile());
    AvatarToolbarButton* incognito_avatar_button =
        BrowserView::GetBrowserViewForBrowser(incognito_browser)
            ->toolbar()
            ->avatar_toolbar_button();
    ASSERT_TRUE(incognito_avatar_button);
    EXPECT_TRUE(has_child_layer(incognito_avatar_button));
  }

  // Triggering sign-in/sync greeting and sync errors on a regular ChromeOS
  // profile should not transition out of `kNormal` or show text, since those
  // state providers are not created when `!CanShowForProfile()`.
  EnableSyncWithImage(u"test@gmail.com");
  EXPECT_FALSE(avatar_accessor.GetVisible());
  EXPECT_EQ(avatar_accessor.GetState(), AvatarToolbarButtonState::kNormal);
  EXPECT_EQ(avatar_accessor.GetText(), std::u16string());

  SimulateSyncError();
  EXPECT_EQ(avatar_accessor.GetState(), AvatarToolbarButtonState::kNormal);
  EXPECT_EQ(avatar_accessor.GetText(), std::u16string());
  ClearSyncError();

  SimulatePassphraseError();
  EXPECT_EQ(avatar_accessor.GetState(), AvatarToolbarButtonState::kNormal);
  EXPECT_EQ(avatar_accessor.GetText(), std::u16string());
  ClearPassphraseError();

  SimulateUpgradeClientError();
  EXPECT_EQ(avatar_accessor.GetState(), AvatarToolbarButtonState::kNormal);
  EXPECT_EQ(avatar_accessor.GetText(), std::u16string());
  ClearUpgradeClientError();

  SimulateBookmarksLimitExceededError();
  EXPECT_EQ(avatar_accessor.GetState(), AvatarToolbarButtonState::kNormal);
  EXPECT_EQ(avatar_accessor.GetText(), std::u16string());
  ClearBookmarksLimitExceededError();

  // Even with normal animation duration, setting and clearing an explicit state
  // while hidden (`!GetVisible()`) should skip animations and update/clear text
  // synchronously.
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  base::ScopedClosureRunner hide_callback =
      GetAvatarToolbarButtonInterface(browser())->SetExplicitButtonState(
          u"Explicit Text",
          /*accessibility_label=*/std::nullopt,
          /*explicit_action=*/std::nullopt,
          /*should_announce=*/false);
  EXPECT_EQ(avatar_accessor.GetState(),
            AvatarToolbarButtonState::kExplicitTextShowing);
  EXPECT_EQ(avatar_accessor.GetText(), u"Explicit Text");

  hide_callback.RunAndReset();
  EXPECT_EQ(avatar_accessor.GetState(), AvatarToolbarButtonState::kNormal);
  EXPECT_EQ(avatar_accessor.GetText(), std::u16string());
}
#endif

// Test suite for testing `AvatarToolbarButton`'s responsibility of updating
// color information in `ProfileAttributesStorage`.
class AvatarToolbarButtonProfileColorBrowserTest
    : public AvatarToolbarButtonBrowserTestBase,
      public WithParamInterface<ColorThemeType> {
 public:
  AvatarToolbarButtonProfileColorBrowserTest() = default;

  void SetUpOnMainThread() override {
    AvatarToolbarButtonBrowserTestBase::SetUpOnMainThread();
    theme_service(browser()->GetProfile())
        ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kLight);
  }

  void SetColorTheme(Profile* profile, SkColor color) {
    ThemeService* service = theme_service(profile);
    switch (GetParam()) {
      case ColorThemeType::kAutogeneratedTheme:
        service->BuildAutogeneratedThemeFromColor(color);
        break;
      case ColorThemeType::kUserColor:
        service->SetUserColorAndBrowserColorVariant(color, kColorVariant);
        service->UseDeviceTheme(false);
        break;
    }
  }

  void SetDefaultTheme(Profile* profile) {
    ThemeService* service = theme_service(profile);
    switch (GetParam()) {
      case ColorThemeType::kAutogeneratedTheme:
        service->UseDefaultTheme();
        break;
      case ColorThemeType::kUserColor:
        service->SetUserColorAndBrowserColorVariant(SK_ColorTRANSPARENT,
                                                    kColorVariant);
        service->UseDeviceTheme(false);
        break;
    }
  }

  ThemeService* theme_service(Profile* profile) {
    return ThemeServiceFactory::GetForProfile(profile);
  }

  ProfileThemeColors ComputeProfileThemeColorsForBrowser(
      BrowserWindowInterface* target_browser = nullptr) {
    target_browser = target_browser ? target_browser : browser();
    return GetCurrentProfileThemeColors(
        *BrowserWindow::FromBrowser(target_browser)->GetColorProvider(),
        *ThemeServiceFactory::GetForProfile(target_browser->GetProfile()));
  }
};

// Tests that the profile theme colors are updated when an autogenerated theme
// is set up.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonProfileColorBrowserTest,
                       PRE_AutogeneratedTheme) {
  Profile* profile = browser()->GetProfile();
  ProfileAttributesEntry* entry = GetProfileAttributesEntry(profile);
  SetDefaultTheme(profile);
  EXPECT_EQ(entry->GetProfileThemeColors(),
            ComputeProfileThemeColorsForBrowser());

  SetColorTheme(profile, SK_ColorGREEN);
  ProfileThemeColors theme_colors = entry->GetProfileThemeColors();
  EXPECT_EQ(theme_colors, ComputeProfileThemeColorsForBrowser());

  // Check that a switch to another autogenerated theme updates the colors.
  SetColorTheme(profile, SK_ColorMAGENTA);
  ProfileThemeColors theme_colors2 = entry->GetProfileThemeColors();
  EXPECT_NE(theme_colors, theme_colors2);
  EXPECT_NE(theme_colors2, GetDefaultProfileThemeColors());
  EXPECT_EQ(theme_colors2, ComputeProfileThemeColorsForBrowser());

  // Reset the cached colors to test that they're recreated on the next startup.
  entry->SetProfileThemeColors(std::nullopt);
  EXPECT_EQ(entry->GetProfileThemeColors(), GetDefaultProfileThemeColors());
}

// Tests that the profile theme colors are updated to reflect the autogenerated
// colors on startup.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonProfileColorBrowserTest,
                       AutogeneratedTheme) {
  EXPECT_EQ(GetProfileAttributesEntry(browser()->GetProfile())
                ->GetProfileThemeColors(),
            ComputeProfileThemeColorsForBrowser());
}

// Tests that switching to the default theme updates profile colors.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonProfileColorBrowserTest,
                       DefaultTheme) {
  Profile* profile = browser()->GetProfile();
  ProfileAttributesEntry* entry = GetProfileAttributesEntry(profile);

  SetColorTheme(profile, SK_ColorGREEN);
  ProfileThemeColors theme_colors = entry->GetProfileThemeColors();
  EXPECT_EQ(theme_colors, ComputeProfileThemeColorsForBrowser());

  SetDefaultTheme(profile);
  ProfileThemeColors theme_colors2 = entry->GetProfileThemeColors();
  EXPECT_NE(theme_colors, theme_colors2);
  EXPECT_EQ(theme_colors2, ComputeProfileThemeColorsForBrowser());
}

// Tests that a theme is updated after opening a browser.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonProfileColorBrowserTest,
                       UpdateThemeOnBrowserUpdate) {
  Profile* profile = browser()->GetProfile();
  // Keeps the browser process and the profile alive while a browser window is
  // closed.
  ScopedKeepAlive keep_alive(KeepAliveOrigin::BROWSER_TEST,
                             KeepAliveRestartOption::DISABLED);
  ScopedProfileKeepAlive profile_keep_alive(
      profile, ProfileKeepAliveOrigin::kBackgroundMode);
  SetDefaultTheme(profile);
  ProfileAttributesEntry* entry = GetProfileAttributesEntry(profile);
  ProfileThemeColors theme_colors = entry->GetProfileThemeColors();
  CloseBrowserSynchronously(browser());

  SetColorTheme(profile, SK_ColorGREEN);
  // Colors haven't been changed yet because the profile has no active browsers.
  EXPECT_EQ(theme_colors, entry->GetProfileThemeColors());

  auto* target_browser = CreateBrowser(profile);
  ProfileThemeColors theme_colors2 = entry->GetProfileThemeColors();
  EXPECT_EQ(theme_colors2, ComputeProfileThemeColorsForBrowser(target_browser));
}

// Tests profile colors are updated when the browser's color scheme has changed.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonProfileColorBrowserTest,
                       ProfileColorsUpdateOnColorSchemeChange) {
  theme_service(browser()->GetProfile())
      ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);
  Profile* profile = browser()->GetProfile();
  ProfileAttributesEntry* entry = GetProfileAttributesEntry(profile);

  SetDefaultTheme(profile);
  ProfileThemeColors theme_colors = entry->GetProfileThemeColors();
  EXPECT_EQ(theme_colors, ComputeProfileThemeColorsForBrowser());

  theme_service(browser()->GetProfile())
      ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kLight);
  ProfileThemeColors theme_colors2 = entry->GetProfileThemeColors();
  EXPECT_NE(theme_colors, theme_colors2);
  EXPECT_EQ(theme_colors2, ComputeProfileThemeColorsForBrowser());
}

INSTANTIATE_TEST_SUITE_P(,
                         AvatarToolbarButtonProfileColorBrowserTest,
                         testing::Values(ColorThemeType::kAutogeneratedTheme,
                                         ColorThemeType::kUserColor),
                         [](const auto& info) {
                           switch (info.param) {
                             case ColorThemeType::kAutogeneratedTheme:
                               return "AutogeneratedTheme";
                             case ColorThemeType::kUserColor:
                               return "UserColor";
                           }
                         });

// Avatar button is not shown on Ash regular profiles.
#if !BUILDFLAG(IS_CHROMEOS)
// Test suite to mark test with Sync enabled (simulating Sync granted already -
// Enabling sync and only after clearing states performing checks) that have a
// Signin equivalent test. This test suite can be directly removed when removing
// `signin::ConsentLevel::kSync`.
using AvatarToolbarButtonWithSyncBrowserTest = AvatarToolbarButtonBrowserTest;

// Macro that simplifies starting a test when already signed in.
// Internally signs the testing profile in the `PRE_` part of the test.
// The regular test is to be defined as a regular test, the only advantage is
// that the profile will already be signed in.
// This allows some specific scenarios to be easily tested; e.g. showing the
// greeting.
// Note: this oes not scale well with tests that expect `PRE_` in their main
// test definition.
#define TEST_WITH_SIGNED_IN_FROM_PRE(test_type, test_suite, test_name)      \
  test_type(test_suite, PRE_##test_name) {                                  \
    AvatarToolbarButtonInterface* avatar =                                  \
        GetAvatarToolbarButtonInterface(browser());                         \
    AvatarToolbarButtonTestAccessor avatar_accessor(browser());             \
    ASSERT_TRUE(avatar_accessor.WaitForText(u""));                          \
                                                                            \
    SigninWithImage(test_email(), test_given_name());                       \
    ASSERT_TRUE(avatar_accessor.WaitForText(                                \
        l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS))); \
    avatar->ClearActiveStateForTesting();                                   \
    EXPECT_TRUE(avatar_accessor.WaitForText(u""));                          \
    ASSERT_TRUE(WaitForGAIAPictureSaved());                                 \
  }                                                                         \
                                                                            \
  test_type(test_suite, test_name)  // Actual test implementation starts here.

// TODO(b/331746545): Check flaky test issue on windows.
#if !BUILDFLAG(IS_WIN)
TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             AvatarToolbarButtonBrowserTest,
                             ShowNameOnSignin) {
  ASSERT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  SetHistoryAndTabsSyncingPreference(/*enable_sync=*/false);

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));

  // Showing and hiding an IPH while the greeting is shown keeps the greeting
  // active.
  SetHasInProductHelpPromo(true);
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  SetHasInProductHelpPromo(false);
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));

  avatar->ClearActiveStateForTesting();

  ASSERT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SYNC_HISTORY)));
  avatar->ClearActiveStateForTesting();

  // Once the greeting and promo are not shown anymore, we expect no text.
  EXPECT_TRUE(avatar_accessor.WaitForText(u""));

  // Showing an IPH mid-session after the greeting has finished should not
  // trigger the greeting again.
  SetHasInProductHelpPromo(true);
  EXPECT_TRUE(avatar_accessor.WaitForText(u""));
  SetHasInProductHelpPromo(false);
  EXPECT_TRUE(avatar_accessor.WaitForText(u""));
}
#endif  // !BUILDFLAG(IS_WIN)

// Check www.crbug.com/331499330: This test makes sure that no states attempt to
// request an update during their construction. But rather do so after all the
// states are created and the view is added to the Widget.
TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             AvatarToolbarButtonBrowserTest,
                             OpenNewBrowserWhileNameIsShown) {
  ASSERT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Ensure the cross-window animation replay delay does not expire if the test
  // execution or setup takes longer than the default 5 seconds.
  SetInfiniteDelayForCrossWindowAnimationReplay();

  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));

  // Creating a new browser while the refresh tokens are already loaded and the
  // name showing should not break/crash.
  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());
  AvatarToolbarButtonTestAccessor new_avatar_accessor(new_browser);
  // Name is expected to be shown while it is still shown on the first browser.
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  EXPECT_TRUE(new_avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonWithSyncBrowserTest, SyncPaused) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  AccountInfo account_info =
      EnableSyncWithImageAndClearGreeting(avatar_button, u"test@gmail.com");
  SimulateSyncPaused();
  ExpectSyncPaused(browser());

  ClearSyncPaused();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

// Checks that "Sync paused" has higher priority than passphrase errors.
// Regression test for https://crbug.com/368997513
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonWithSyncBrowserTest,
                       SyncPausedWithPassphraseError) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  AccountInfo account_info =
      EnableSyncWithImageAndClearGreeting(avatar_button, u"test@gmail.com");
  SimulatePassphraseError();
  SimulateSyncPaused();
  ExpectSyncPaused(browser());
}

// Checks that "Signin pending" has higher priority than passphrase errors.
// Adapted regression test for https://crbug.com/368997513
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       SigninPendingWithPassphraseError) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  AccountInfo account_info = SigninWithImageAndClearGreeting(
      browser(), avatar_button, u"test@gmail.com");
  SimulatePassphraseError();
  SimulateSigninPending(/*web_sign_out=*/false);
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonWithSyncBrowserTest, SyncError) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  EnableSyncWithImageAndClearGreeting(avatar_button, u"test@gmail.com");
  SimulateSyncError();
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SYNC_ERROR)));

  ClearSyncError();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonWithSyncBrowserTest,
                       BookmarksLimitExceededErrorForSyncingUser) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  EnableSyncWithImageAndClearGreeting(avatar_button, u"test@gmail.com");
  SimulateBookmarksLimitExceededError();
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringUTF16(
      IDS_AVATAR_BUTTON_SYNC_ERROR_BOOKMARKS_LIMIT_EXCEEDED)));

  ClearBookmarksLimitExceededError();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonWithSyncBrowserTest,
                       BookmarksLimitExceededErrorOpensProfileMenu) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  EnableSyncWithImageAndClearGreeting(avatar_button, u"test@gmail.com");
  SimulateBookmarksLimitExceededError();

  EXPECT_FALSE(ProfileMenuCoordinator::From(browser())->IsShowing());
  avatar_button->ButtonPressed(/*is_source_accelerator=*/false);
  // TODO(crbug.com/478780706) Verifying the presence and functionality of error
  // cards within the profile menu is not easily testable. Consider implementing
  // a test harness for this purpose.
  EXPECT_TRUE(ProfileMenuCoordinator::From(browser())->IsShowing());
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       BookmarksLimitExceededErrorForSignedInUser) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  SigninWithImageAndClearGreeting(browser(), avatar_button, u"test@gmail.com");
  SimulateBookmarksLimitExceededError();
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringUTF16(
      IDS_AVATAR_BUTTON_SYNC_ERROR_BOOKMARKS_LIMIT_EXCEEDED)));

  ClearBookmarksLimitExceededError();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonWithSyncBrowserTest,
                       SyncPausedThenExplicitText) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  EnableSyncWithImageAndClearGreeting(avatar_button, u"test@gmail.com");
  SimulateSyncPaused();
  ExpectSyncPaused(browser());

  std::u16string profile_switch_text(u"Profile Switch?");
  base::ScopedClosureRunner hide_callback =
      avatar_button->SetExplicitButtonState(
          profile_switch_text, /*accessibility_label=*/std::nullopt,
          /*explicit_action=*/std::nullopt);
  EXPECT_TRUE(avatar_accessor.WaitForText(profile_switch_text));

  // Clearing explicit text should go back to Sync Pause.
  hide_callback.RunAndReset();
  ExpectSyncPaused(browser());
}

// Explicit text over sync paused/error.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonWithSyncBrowserTest,
                       ExplicitTextThenSyncPaused) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  EnableSyncWithImageAndClearGreeting(avatar_button, u"test@gmail.com");
  std::u16string profile_switch_text(u"Profile Switch?");
  base::ScopedClosureRunner hide_callback =
      avatar_button->SetExplicitButtonState(
          profile_switch_text, /*accessibility_label=*/std::nullopt,
          /*explicit_action=*/std::nullopt);
  EXPECT_TRUE(avatar_accessor.WaitForText(profile_switch_text));

  SimulateSyncPaused();
  // Explicit text should still be shown even if Sync is now Paused.
  EXPECT_EQ(avatar_accessor.GetText(), profile_switch_text);

  // Clearing explicit text should go back to Sync Pause.
  hide_callback.RunAndReset();
  ExpectSyncPaused(browser());
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       ShowExplicitTextAndHide) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());

  std::u16string new_text(u"Some New Text");
  base::ScopedClosureRunner hide_callback = avatar->SetExplicitButtonState(
      new_text, /*accessibility_label=*/std::nullopt,
      /*explicit_action=*/std::nullopt);
  EXPECT_TRUE(avatar_accessor.WaitForText(new_text));
  hide_callback.RunAndReset();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       ShowExplicitTextAndDefaultHide) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());

  // Simulates a stack that enforces the change of text, but never explicitly
  // call the hide callback. It should still be done on explicitly destroying
  // the caller.
  {
    std::u16string new_text(u"Some New Text");
    base::ScopedClosureRunner hide_callback = avatar->SetExplicitButtonState(
        new_text, /*accessibility_label=*/std::nullopt,
        /*explicit_action=*/std::nullopt);
    EXPECT_TRUE(avatar_accessor.WaitForText(new_text));
  }

  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       ShowExplicitTextWithExplicitAction) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());
  ASSERT_FALSE(avatar->HasExplicitButtonState());

  const std::u16string text_1(u"Some New Text 1");
  base::MockCallback<base::RepeatingCallback<void(bool)>> mock_callback_1;
  base::ScopedClosureRunner reset_callback_1 = avatar->SetExplicitButtonState(
      text_1, /*accessibility_label=*/std::nullopt, mock_callback_1.Get());
  EXPECT_TRUE(avatar_accessor.WaitForText(text_1));
  EXPECT_TRUE(avatar->HasExplicitButtonState());
  EXPECT_CALL(mock_callback_1, Run).Times(1);
  avatar->ButtonPressed(/*is_source_accelerator=*/false);

  const std::u16string text_2(u"Some New Text 2");
  base::MockCallback<base::RepeatingCallback<void(bool)>> mock_callback_2;
  base::ScopedClosureRunner reset_callback_2 = avatar->SetExplicitButtonState(
      text_2, /*accessibility_label=*/std::nullopt, mock_callback_2.Get());
  EXPECT_TRUE(avatar_accessor.WaitForText(text_2));
  EXPECT_TRUE(avatar->HasExplicitButtonState());
  EXPECT_CALL(mock_callback_2, Run).Times(1);
  avatar->ButtonPressed(/*is_source_accelerator=*/false);

  // Calling the first reset callback should do nothing after the second call
  // to `SetExplicitButtonState`.
  reset_callback_1.RunAndReset();
  EXPECT_TRUE(avatar_accessor.WaitForText(text_2));
  EXPECT_TRUE(avatar->HasExplicitButtonState());

  // Calling the second reset callback should reset the text and the action.
  reset_callback_2.RunAndReset();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  EXPECT_FALSE(avatar->HasExplicitButtonState());
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest, SignInOutIconEffect) {
  ASSERT_TRUE(WaitForIsSignedInImageUsed(false));

  SigninWithImage(u"test@gmail.com");
  EXPECT_TRUE(WaitForIsSignedInImageUsed(true));

  Signout();
  EXPECT_TRUE(WaitForIsSignedInImageUsed(false));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest, SignedInChangeIcon) {
  ASSERT_TRUE(WaitForIsSignedInImageUsed(false));

  AccountInfo account_info = SigninWithImage(u"test@gmail.com");
  EXPECT_TRUE(WaitForIsSignedInImageUsed(true));

  // Same image but different color as `kSignedInImage`.
  gfx::Image updated_image = gfx::test::CreateImage(20, 20, SK_ColorGREEN);
  const char kUpdatedUrl[] =
      "data:image/"
      "png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAAByTg0kAAAAFElEQVR4nGNk+"
      "M/"
      "wn4GBgRGEAQAA1QMDAwYhywAAAABJRU5ErkJggg==";
  AddAccountImage(account_info.GetAccountId(), updated_image, kUpdatedUrl);

  EXPECT_TRUE(WaitForIsSignedInImageUsed(true, updated_image, kUpdatedUrl));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       SignedInUsesProfileAttributesEntryAvatar) {
  ASSERT_TRUE(WaitForIsSignedInImageUsed(false));

  AccountInfo account_info = SigninWithImage(u"test@gmail.com");
  ASSERT_TRUE(WaitForIsSignedInImageUsed(true));

  // Clearing the GAIA picture on `ProfileAttributesEntry` updates the avatar
  // button even while `IdentityManager` still holds an account image.
  ProfileAttributesEntry* entry =
      GetProfileAttributesEntry(browser()->GetProfile());
  entry->SetGAIAPicture(std::string(), gfx::Image());
  ASSERT_TRUE(
      GetIdentityManager()
          ->FindExtendedAccountInfoByAccountId(account_info.GetAccountId())
          .GetAvatarImage()
          .has_value());
  EXPECT_TRUE(WaitForIsSignedInImageUsed(false));
}

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonBrowserTestBase,
                       PRE_SignedInWithNewSessionKeepIcon) {
  ASSERT_TRUE(WaitForIsSignedInImageUsed(false));

  SigninWithImage(u"test@gmail.com");
  EXPECT_TRUE(WaitForIsSignedInImageUsed(true));
  ASSERT_TRUE(WaitForGAIAPictureSaved());
}

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonBrowserTestBase,
                       SignedInWithNewSessionKeepIcon) {
  ASSERT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  // Previously added image on signin should still be shown in the new session.
  EXPECT_TRUE(WaitForIsSignedInImageUsed(true));
}

class ToolbarAvatarThumbnailBrowserTest
    : public AvatarToolbarButtonBrowserTestBase {
 protected:
  static gfx::Image Photo() {
    return gfx::test::CreateImage(256, 256, SK_ColorMAGENTA);
  }
};

IN_PROC_BROWSER_TEST_F(ToolbarAvatarThumbnailBrowserTest,
                       PRE_AccountPhotoAfterRestart) {
  const AccountInfo account = Signin(u"person@example.test", u"Person");
  AddAccountImage(account.GetAccountId(), Photo(), kSignedInImageUrl);
  ASSERT_TRUE(WaitForIsSignedInImageUsed(true, Photo()));
  ASSERT_TRUE(WaitForGAIAPictureSaved());
}

IN_PROC_BROWSER_TEST_F(ToolbarAvatarThumbnailBrowserTest,
                       AccountPhotoAfterRestart) {
  const auto* entry = GetProfileAttributesEntry(browser()->GetProfile());
  ASSERT_TRUE(
      base::test::RunUntil([&] { return entry->IsGAIAPictureLoaded(); }));
  ASSERT_TRUE(WaitForIsSignedInImageUsed(true, Photo()));
  const gfx::Image* cached = entry->GetGAIAPicture();
  ASSERT_TRUE(cached);
#if BUILDFLAG(IS_MAC)
  // Other startup consumers may already have requested the full-size image.
  const bool was_decoded = cached->HasRepresentation(gfx::Image::kImageRepSkia);
  EXPECT_FALSE(
      profiles::GetAvatarIconForNSMenu(browser()->GetProfile()->GetPath())
          .IsEmpty());
  EXPECT_EQ(was_decoded, cached->HasRepresentation(gfx::Image::kImageRepSkia));
#else
  EXPECT_FALSE(cached->HasRepresentation(gfx::Image::kImageRepSkia));
#endif
  EXPECT_TRUE(gfx::test::AreImagesEqual(Photo(), *cached));

  if (features::IsWebUIAvatarButtonEnabled()) {
    return;
  }
  // Other windows of the profile reuse the same toolbar icon.
  const int icon_size =
      GetLayoutConstant(LayoutConstant::kToolbarButtonIconSize);
  const gfx::Image expected = profiles::GetSizedAvatarIcon(
      Photo(), icon_size, icon_size, profiles::SHAPE_CIRCLE);
  AvatarToolbarButtonTestAccessor new_accessor(
      CreateBrowser(browser()->GetProfile()));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return gfx::test::AreImagesEqual(
        gfx::Image(new_accessor.GetImage(views::Button::STATE_NORMAL)),
        expected);
  }));
  EXPECT_TRUE(new_accessor.GetImage(views::Button::STATE_NORMAL)
                  .BackedBySameObjectAs(
                      AvatarToolbarButtonTestAccessor(browser()).GetImage(
                          views::Button::STATE_NORMAL)));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest, TooltipText) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());

  const std::u16string account_name(u"Account name");
  AccountInfo account_info = Signin(u"test@gmail.com", account_name);

  AddSignedInImage(account_info.GetAccountId());

  EXPECT_TRUE(avatar_accessor.WaitForRenderedTooltipText(account_name));

  avatar->ClearActiveStateForTesting();

  // Tooltip is the same after hiding the name.
  EXPECT_TRUE(avatar_accessor.WaitForRenderedTooltipText(account_name));
}

// TODO(b/331746545): Check flaky test issue on windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_EnableSyncWithSyncDisabled DISABLED_EnableSyncWithSyncDisabled
#else
#define MAYBE_EnableSyncWithSyncDisabled EnableSyncWithSyncDisabled
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_EnableSyncWithSyncDisabled) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());

  EnableSyncWithImageAndClearGreeting(avatar, u"test@gmail.com");
  EXPECT_EQ(avatar_accessor.GetText(), std::u16string());

  SimulateDisableSyncByPolicyWithError();

  EXPECT_EQ(avatar_accessor.GetText(), std::u16string());

  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());
  EXPECT_EQ(AvatarToolbarButtonTestAccessor(new_browser).GetText(),
            std::u16string());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest, SigninWithSyncError) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  SigninWithImageAndClearGreeting(browser(), avatar_button, u"test@gmail.com");
  SimulateSyncError();
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  ClearSyncError();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

// Regression test for crbug.com/500671552.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       SyncErrorWithPromoThenSignout) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  SigninWithImageAndClearGreeting(browser(), avatar_button, u"test@gmail.com");
  SimulateSyncError();
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  // Activates the promo state provider after already showing a higher priority
  // state. This scenario is actually possible on startup.
  SetupRequirementsForPromoType(
      signin::ProfileMenuAvatarButtonPromoInfo::Type::kHistorySyncPromo);
  avatar_button->ForceShowingPromoForTesting();
  // Sync Error still has priority and is showing.
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  // This will also clear the Sync Error through
  // `TestSyncServiceWithIdentityManagerReaction::OnPrimaryAccountChanged()`.
  Signout();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       SigninPendingThenExplicitText) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  SigninWithImageAndClearGreeting(browser(), avatar_button, u"test@gmail.com");
  SimulateSigninPending(/*web_sign_out=*/false);
  ASSERT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  const std::u16string profile_switch_text(u"Profile Switch?");
  base::ScopedClosureRunner hide_callback =
      avatar_button->SetExplicitButtonState(
          profile_switch_text, /*accessibility_label=*/std::nullopt,
          /*explicit_action=*/std::nullopt);
  ASSERT_TRUE(avatar_accessor.WaitForText(profile_switch_text));

  // Clearing explicit text should go back to Signin Pending.
  hide_callback.RunAndReset();
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));
}

// Explicit text over signin pending.
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       ExplicitTextThenSigninPending) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  SigninWithImageAndClearGreeting(browser(), avatar_button, u"test@gmail.com");
  const std::u16string profile_switch_text(u"Profile Switch?");
  base::ScopedClosureRunner hide_callback =
      avatar_button->SetExplicitButtonState(
          profile_switch_text, /*accessibility_label=*/std::nullopt,
          /*explicit_action=*/std::nullopt);
  ASSERT_TRUE(avatar_accessor.WaitForText(profile_switch_text));

  SimulateSigninPending(/*web_sign_out=*/false);
  // Explicit text should still be shown even if Signin Pending.
  EXPECT_EQ(avatar_accessor.GetText(), profile_switch_text);

  // Clearing explicit text should go back to Signin Pending.
  hide_callback.RunAndReset();
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       PRE_SigninPendingFromWebSignoutThenRestartChrome) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  SigninWithImageAndClearGreeting(browser(), avatar, test_email(),
                                  test_given_name());
  SimulateSigninPending(/*web_sign_out=*/true);
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EXPECT_TRUE(
      avatar_accessor.WaitForState(AvatarToolbarButtonState::kSigninPending));
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());
  ASSERT_TRUE(WaitForGAIAPictureSaved());
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       SigninPendingFromWebSignoutThenRestartChrome) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // The greetings are shown after the restart.
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));

  avatar->ClearActiveStateForTesting();
  // The error text is expected to be shown even if the error delay has not
  // reached yet.
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));
}

// Regression test for https://crbug.com/348587566
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       SigninPendingDelayEndedNoBrowser) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  Profile* profile = browser()->GetProfile();
  {
    AvatarToolbarButtonInterface* avatar =
        GetAvatarToolbarButtonInterface(browser());
    AvatarToolbarButtonTestAccessor avatar_accessor(browser());

    SigninWithImageAndClearGreeting(browser(), avatar, u"test@gmail.com",
                                    u"TestName");
    SimulateSigninPending(/*web_sign_out=*/true);
    ASSERT_TRUE(avatar_accessor.GetText().empty());

    // Close the browser before the delay ends, but keep the profile and Chrome
    // alive by opening an incognito browser.
    CreateIncognitoBrowser(profile);
  }
  CloseBrowserSynchronously(browser());

  // This simulates the delay expiry for the next browser. Instead of advancing
  // time, we set the expected delay to 0, making the elapsed time greater than
  // the delay for sure - simulating the delay expiry.
  SetZeroAvatarDelayForSigninPendingText();

  // Open a new browser, this should not crash.
  BrowserWindowInterface* new_browser = CreateBrowser(profile);
  EXPECT_TRUE(AvatarToolbarButtonTestAccessor(new_browser)
                  .WaitForText(l10n_util::GetStringUTF16(
                      IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));
}

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

class AvatarToolbarButtonWithInteractiveFeaturePromoBrowserTest
    : public InteractiveFeaturePromoTest,
      public AvatarToolbarButtonInterfaceBaseBrowserTest {
 protected:
  AvatarToolbarButtonWithInteractiveFeaturePromoBrowserTest()
      : InteractiveFeaturePromoTest(UseDefaultTrackerAllowingPromos({})) {}

  // AvatarToolbarButtonInterfaceBaseBrowserTest:
  BrowserWindowInterface* GetBrowser() const override { return browser(); }

  // InteractiveFeaturePromoTest:
  void SetUpOnMainThread() override {
    InteractiveFeaturePromoTest::SetUpOnMainThread();
    if (GetIdentityManager()) {
      // Puts `IdentityManager` in a known good state to avoid flakiness.
      signin::WaitForRefreshTokensLoaded(GetIdentityManager());
    }
  }

  void TearDownOnMainThread() override {
    if (AvatarToolbarButtonInterface* button =
            GetAvatarToolbarButtonInterface(browser())) {
      button->ClearActiveStateForTesting();
    }
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    ClearMockBatchUploadDelegate();
#endif
    InteractiveFeaturePromoTest::TearDownOnMainThread();
  }
};

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// The tests relying on this base class can test the different Promos to be
// shown on the AvatarToolbarButton, more specifically the promo types in
// `signin::ProfileMenuAvatarButtonPromoInfo::Type`.
// TODO(crbug.com/331746545): Check the flaky test suite issue on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_AvatarToolbarButtonPromoBrowserTest \
  DISABLED_AvatarToolbarButtonPromoBrowserTest
#else
#define MAYBE_AvatarToolbarButtonPromoBrowserTest \
  AvatarToolbarButtonPromoBrowserTest
#endif
class MAYBE_AvatarToolbarButtonPromoBrowserTest
    : public AvatarToolbarButtonWithInteractiveFeaturePromoBrowserTest,
      public testing::WithParamInterface<
          signin::ProfileMenuAvatarButtonPromoInfo::Type> {
 protected:
  MAYBE_AvatarToolbarButtonPromoBrowserTest() {
    switch (GetAvatarPromoType()) {
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::kHistorySyncPromo:
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::kBatchUploadPromo:
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::
          kBatchUploadBookmarksPromo:
        // Ensure to ignore the feature for Windows 10 bots not indirectly
        // triggering it.
        feature_list_.InitAndEnableFeature(
            switches::kSigninWindows10DepreciationStateBypassForTesting);
        break;
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::
          kBatchUploadWindows10DepreciationPromo:
        // Ensure to force the feature for testing the promo type.
        feature_list_.InitAndEnableFeature(
            switches::kSigninWindows10DepreciationStateForTesting);
        break;
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::kSigninPromo:
        // TODO(crbug.com/486109449): Adapt the tests to support this promo.
        NOTREACHED() << "Test for this promo is not supported yet.";
    }
  }

  signin::ProfileMenuAvatarButtonPromoInfo::Type GetAvatarPromoType() {
    return GetParam();
  }

  std::u16string GetExpectedPromoText() {
    switch (GetAvatarPromoType()) {
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::kHistorySyncPromo:
        return l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SYNC_HISTORY);
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::kBatchUploadPromo:
        return l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_BATCH_UPLOAD_PROMO);
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::
          kBatchUploadBookmarksPromo:
        return l10n_util::GetStringUTF16(
            IDS_AVATAR_BUTTON_BATCH_UPLOAD_PROMO_WITH_BOOKMARK_CLEANUP_PROMO);
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::
          kBatchUploadWindows10DepreciationPromo:
        // This string does not mention "Sync".
        return l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SYNC_PROMO);
      case signin::ProfileMenuAvatarButtonPromoInfo::Type::kSigninPromo:
        // TODO(crbug.com/486109449): Adapt the tests to support this promo.
        NOTREACHED() << "Test for this promo is not supported yet.";
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(MAYBE_AvatarToolbarButtonPromoBrowserTest,
                       PRE_PromoNotShownIfGreetingNotShown) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Explicitly sign in without an image.
  Signin(test_email(), test_given_name());
  switch (GetAvatarPromoType()) {
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kHistorySyncPromo:
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kBatchUploadPromo:
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::
        kBatchUploadBookmarksPromo:
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::
        kBatchUploadWindows10DepreciationPromo:
      EXPECT_TRUE(avatar_accessor.WaitForText(
          l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));
      break;
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kSigninPromo:
      // TODO(crbug.com/486109449): Adapt the tests to support this promo.
      NOTREACHED() << "Test for this promo is not supported yet.";
  }
}

IN_PROC_BROWSER_TEST_P(MAYBE_AvatarToolbarButtonPromoBrowserTest,
                       PromoNotShownIfGreetingNotShown) {
  ASSERT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // The button is in a waiting for image state, the greeting is not yet
  // displayed, hence the promo should not be shown.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  SetupRequirementsForPromoType(GetAvatarPromoType());

  // Only after adding the image that the greeting is shown.
  AddSignedInImage(
      GetIdentityManager()->GetPrimaryAccountId(signin::ConsentLevel::kSignin));
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();

  // Then the promo.
  ASSERT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
  avatar->ClearActiveStateForTesting();

  // Then normal state.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             NoPromoShownUntilSyncServiceIsInitialized) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  SetSyncServiceTransportState(
      syncer::SyncService::TransportState::INITIALIZING);

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // No Promo shown as long as the sync service is not active.
  ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  // Check crbug.com/454927990.
  SetSyncServiceTransportState(
      syncer::SyncService::TransportState::CONFIGURING);
  // No Promo shown as long as the sync service is not active.
  ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  SetSyncServiceTransportState(syncer::SyncService::TransportState::ACTIVE);
  ASSERT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
  avatar->ClearActiveStateForTesting();

  // Once the greeting and promo are not shown anymore, we expect no text.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             PromoThenSyncError) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();

  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));

  SimulateSyncError();
  // The sync error should be shown.
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));
  ClearSyncError();
  // After clearing the sync error, the promo should NOT be shown anymore.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

#if !BUILDFLAG(IS_LINUX)
TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             PromoNotShownWhenPromotionsDisabled) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  g_browser_process->local_state()->SetBoolean(prefs::kPromotionsEnabled,
                                               false);
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting should NOT be followed by any promo if promotions are
  // disabled.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}
#endif

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             PromoNotShownWhenSyncNotAllowed) {
  SetupRequirementsForPromoType(GetAvatarPromoType());
  SimulateDisableSyncByPolicyWithError();

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting should NOT be followed by the promo if sync is not allowed.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

enum class ManagedBy {
  kPolicy,
  kCustodian,
};

struct HistorySyncOptinSyncManagedTypeTestCase {
  ManagedBy managed_by;
  syncer::UserSelectableType managed_type;
};

// TODO(crbug.com/331746545): Check the flaky test issue on Windows.
#if !BUILDFLAG(IS_WIN)
class AvatarToolbarButtonHistorySyncOptinManagedTypeTest
    : public AvatarToolbarButtonWithInteractiveFeaturePromoBrowserTest,
      public WithParamInterface<HistorySyncOptinSyncManagedTypeTestCase> {
};

const HistorySyncOptinSyncManagedTypeTestCase
    kHistorySyncOptinSyncManagedTypeTestCases[] = {
        {
            ManagedBy::kPolicy,
            syncer::UserSelectableType::kHistory,
        },
        {
            ManagedBy::kPolicy,
            syncer::UserSelectableType::kTabs,
        },
        {
            ManagedBy::kCustodian,
            syncer::UserSelectableType::kHistory,
        },
        {
            ManagedBy::kCustodian,
            syncer::UserSelectableType::kTabs,
        },
};

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             AvatarToolbarButtonHistorySyncOptinManagedTypeTest,
                             HistorySyncOptinNotShownWhenSyncManaged) {
  switch (GetParam().managed_by) {
    case ManagedBy::kPolicy:
      SimulateTypeManagedByPolicy(GetParam().managed_type);
      break;
    case ManagedBy::kCustodian:
      SimulateTypeManagedByCustodian(GetParam().managed_type);
      break;
    default:
      NOTREACHED();
  }
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting should NOT be followed by the history sync opt-in entry point
  // if sync is not allowed.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

INSTANTIATE_TEST_SUITE_P(HistorySyncOptinManagedType,
                         AvatarToolbarButtonHistorySyncOptinManagedTypeTest,
                         ValuesIn(kHistorySyncOptinSyncManagedTypeTestCases));
#endif

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             PromoThenPassphraseError) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting should be followed by the the promo.
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
  SimulatePassphraseError();
  // The promo should be replaced by the passphrase error message.
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringUTF16(
      IDS_SYNC_STATUS_NEEDS_PASSWORD_BUTTON_MAYBE_TITLE_CASE)));
  ClearPassphraseError();
  // After clearing the passphrase error, the promo should NOT be shown.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             PromoThenClientUpgradeError) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting should be followed by the promo.
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
  SimulateUpgradeClientError();
  // The promo should be replaced by the passphrase error message.
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_SYNC_UPGRADE_CLIENT_BUTTON)));
  ClearUpgradeClientError();
  // After clearing the passphrase error, the promo should NOT be shown.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             PromoThenSigninPending) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting should be followed by the promo.
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
  SimulateSigninPending(/*web_sign_out=*/false);
  // The promo should be replaced by the signin pending message.
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));
  ClearSigninPending();
  // After clearing the sign in error, the promo should NOT be shown.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             PromoThenExplicitText) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting should be followed by the promo.
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
  const std::u16string explicit_text(u"Explicit Text");
  base::ScopedClosureRunner hide_callback = avatar->SetExplicitButtonState(
      explicit_text, /*accessibility_label=*/std::nullopt,
      /*explicit_action=*/std::nullopt);
  // The promo should be replaced by the explicit text message.
  EXPECT_TRUE(avatar_accessor.WaitForText(explicit_text));
  hide_callback.RunAndReset();
  // After clearing the explicit text, the promo should NOT be shown.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             PromoNotShownIfErrorBeforeGreetingTimesOut) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  SimulatePassphraseError();
  avatar->ClearActiveStateForTesting();
  // No promo should be shown if the error is shown before the greeting times
  // out.
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringUTF16(
      IDS_SYNC_STATUS_NEEDS_PASSWORD_BUTTON_MAYBE_TITLE_CASE)));
  ClearPassphraseError();
  // After clearing the passphrase error, the promo should NOT be shown.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             CollapsesOnPromoNoLongerElligible) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting should be followed by the promo.
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));

  switch (GetAvatarPromoType()) {
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kHistorySyncPromo:
      // Enabling history should suppress the promo.
      SetHistoryAndTabsSyncingPreference(/*enable_sync=*/true);
      GetTestSyncService()->FireStateChanged();
      break;
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kBatchUploadPromo:
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::
        kBatchUploadBookmarksPromo:
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::
        kBatchUploadWindows10DepreciationPromo:
      // Removing the local data should suppress the promo.
      batch_upload_test_helper().ClearReturnDescriptions();
      GetTestSyncService()->FireStateChanged();
      break;
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kSigninPromo:
      // TODO(crbug.com/486109449): Adapt the tests to support this promo.
      NOTREACHED() << "Test for this promo is not supported yet.";
  }

  // The button should return to the normal state.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             CollapsesOnSignOut) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  ASSERT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting should be followed by the promo.
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
  Signout();
  // Once the user signs out, the button should return to the normal state.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoBrowserTest,
                             PromoNotShownIfMaxShownCountReached) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());

  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();

  // The greeting should be followed by the promo.
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));

  int shown_count = 1;
  avatar->ClearActiveStateForTesting();
  // The button comes back to the normal state.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  for (; shown_count < user_education::features::GetNewBadgeShowCount();
       ++shown_count) {
    avatar->ForceShowingPromoForTesting();
    EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));

    avatar->ClearActiveStateForTesting();
    // The button comes back to the normal state.
    EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  }
  avatar->ForceShowingPromoForTesting();
  // The promo should NOT be shown even after forcing it to show if the max
  // shown count has been reached.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

INSTANTIATE_TEST_SUITE_P(
    ,
    MAYBE_AvatarToolbarButtonPromoBrowserTest,
    ValuesIn({signin::ProfileMenuAvatarButtonPromoInfo::Type::kHistorySyncPromo,
              signin::ProfileMenuAvatarButtonPromoInfo::Type::kBatchUploadPromo,
              signin::ProfileMenuAvatarButtonPromoInfo::Type::
                  kBatchUploadBookmarksPromo,
              signin::ProfileMenuAvatarButtonPromoInfo::Type::
                  kBatchUploadWindows10DepreciationPromo}));

// TODO(crbug.com/331746545): Check the flaky test suite issue on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_AvatarToolbarButtonPromoClickBrowserTest \
  DISABLED_AvatarToolbarButtonPromoClickBrowserTest
#else
#define MAYBE_AvatarToolbarButtonPromoClickBrowserTest \
  AvatarToolbarButtonPromoClickBrowserTest
#endif
class MAYBE_AvatarToolbarButtonPromoClickBrowserTest
    : public MAYBE_AvatarToolbarButtonPromoBrowserTest {
 protected:
  MAYBE_AvatarToolbarButtonPromoClickBrowserTest()
      : delegate_auto_reset_(signin_ui_util::SetSigninUiDelegateForTesting(
            &mock_signin_ui_delegate_)) {}

  void ClickIdentityButton(ProfileMenuViewBase* profile_menu_view) {
    ASSERT_NE(profile_menu_view, nullptr);
    auto* button = profile_menu_view->GetIdentityButtonForTesting();
    ASSERT_NE(button, nullptr);
    button->AcceleratorPressed(ui::Accelerator());
  }

  StrictMock<MockSigninUiDelegate> mock_signin_ui_delegate_;

 private:
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_auto_reset_;
};

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoClickBrowserTest,
                             CollapsesOnClickAndTriggersProfileMenuStartup) {
  ASSERT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  SetupRequirementsForPromoType(GetAvatarPromoType());

  base::HistogramTester histogram_tester;
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting should be followed by the promo.
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
  histogram_tester.ExpectBucketCount("Signin.AvatarPillPromo.Shown",
                                     GetAvatarPromoType(),
                                     /*expected_count=*/1);
  // The button action should be overridden.
  histogram_tester.ExpectTotalCount(
      "Signin.AvatarPillPromo.DurationBeforeClick",
      /*expected_count=*/0);
  avatar_accessor.Click();
  histogram_tester.ExpectTotalCount(
      "Signin.AvatarPillPromo.DurationBeforeClick",
      /*expected_count=*/1);
  auto* coordinator = ProfileMenuCoordinator::From(browser());
  ASSERT_NE(coordinator, nullptr);
  EXPECT_TRUE(coordinator->IsShowing());
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  // Once the promo collapses, the button action should be reset to the default
  // behavior.
  CoreAccountId primary_account_id =
      GetIdentityManager()->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  switch (GetAvatarPromoType()) {
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kHistorySyncPromo:
      // Clicking the history sync button in the profile menu should trigger the
      // history sync dialog with the correct access point
      // (`kHistorySyncOptinExpansionPillOnStartup`).
      EXPECT_CALL(
          mock_signin_ui_delegate_,
          ShowHistorySyncOptinUI(browser()->GetProfile(), primary_account_id,
                                 signin_metrics::AccessPoint::
                                     kHistorySyncOptinExpansionPillOnStartup));
      break;
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kBatchUploadPromo:
      // Batch Upload dialog should open with the right entry point.
      EXPECT_CALL(*mock_batch_upload_delegate(),
                  ShowBatchUploadDialog(
                      testing::_, testing::_,
                      BatchUploadService::EntryPoint::
                          kProfileMenuPrimaryButtonActionFromAvatarPromo,
                      testing::_));
      break;
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::
        kBatchUploadBookmarksPromo:
      // Batch Upload dialog should open with the right entry point.
      EXPECT_CALL(
          *mock_batch_upload_delegate(),
          ShowBatchUploadDialog(
              testing::_, testing::_,
              BatchUploadService::EntryPoint::
                  kProfileMenuPrimaryButtonWithBookmarksActionFromAvatarPromo,
              testing::_));
      break;
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::
        kBatchUploadWindows10DepreciationPromo:
      // Batch Upload dialog should open with the right entry point.
      EXPECT_CALL(
          *mock_batch_upload_delegate(),
          ShowBatchUploadDialog(
              testing::_, testing::_,
              BatchUploadService::EntryPoint::
                  kProfileMenuPrimaryButtonWithWindows10DepreciationActionFromAvatarPromo,
              testing::_));
      break;
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kSigninPromo:
      // TODO(crbug.com/486109449): Adapt the tests to support this promo.
      NOTREACHED() << "Test for this promo is not supported yet.";
  }
  ASSERT_NO_FATAL_FAILURE(
      ClickIdentityButton(coordinator->GetProfileMenuViewBaseForTesting()));
}

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             MAYBE_AvatarToolbarButtonPromoClickBrowserTest,
                             PromoNotShownIfUsedLimitReached) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting should be followed by the promo.
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
  // The button action should be overridden.
  avatar_accessor.Click();
  // The button comes back to the normal state.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  int used_count = 1;
  for (; used_count < user_education::features::GetNewBadgeFeatureUsedCount();
       ++used_count) {
    avatar->ForceShowingPromoForTesting();
    EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
    avatar_accessor.Click();
    // The button comes back to the normal state.
    EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  }
  avatar->ForceShowingPromoForTesting();
  // The promo should NOT be shown even after forcing it to show if the max used
  // count has been reached.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  Signout();
  const std::u16string account_name_2(u"Account name 2");
  SigninWithImage(/*email=*/u"test2@gmail.com", account_name_2);
  SetupRequirementsForPromoType(GetAvatarPromoType());

  switch (GetAvatarPromoType()) {
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kHistorySyncPromo:
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kBatchUploadPromo:
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::
        kBatchUploadBookmarksPromo:
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::
        kBatchUploadWindows10DepreciationPromo:
      ASSERT_TRUE(avatar_accessor.WaitForText(
          l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));
      avatar->ClearActiveStateForTesting();
      avatar->ForceShowingPromoForTesting();
      break;
    case signin::ProfileMenuAvatarButtonPromoInfo::Type::kSigninPromo:
      // TODO(crbug.com/486109449): Adapt the tests to support this promo.
      NOTREACHED() << "Test for this promo is not supported yet.";
  }
  // The promo should be shown for the new account (rate limiting is per
  // account).
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
}

TEST_WITH_SIGNED_IN_FROM_PRE(
    IN_PROC_BROWSER_TEST_P,
    MAYBE_AvatarToolbarButtonPromoClickBrowserTest,
    TriggersAndCollapsesConsistentlyAcrossMultipleBrowsers) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  // Make the delay for cross window animation replay zero to avoid flakiness.
  base::AutoReset<std::optional<base::TimeDelta>> delay_override_reset =
      signin_ui_util::
          CreateZeroOverrideDelayForCrossWindowAnimationReplayForTesting();
  base::HistogramTester histogram_tester;
  Profile* profile = browser()->GetProfile();
  BrowserWindowInterface* browser_1 = browser();
  AvatarToolbarButtonInterface* avatar_1 =
      GetAvatarToolbarButtonInterface(browser_1);
  AvatarToolbarButtonTestAccessor avatar_accessor1(browser_1);
  ASSERT_TRUE(avatar_accessor1.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar_1->ClearActiveStateForTesting();

  // The greeting should be followed by the promo.
  EXPECT_TRUE(avatar_accessor1.WaitForText(GetExpectedPromoText()));
  // Open the second browser before the promo collapses.
  BrowserWindowInterface* browser_2 = CreateBrowser(profile);
  AvatarToolbarButtonTestAccessor avatar_accessor2(browser_2);
  // The promo should be shown in the second browser as well.
  EXPECT_TRUE(avatar_accessor2.WaitForText(GetExpectedPromoText()));
  // `Signin.AvatarPillPromo.Shown` histogram should be recorded only once.
  histogram_tester.ExpectBucketCount("Signin.AvatarPillPromo.Shown",
                                     GetAvatarPromoType(),
                                     /*expected_count=*/1);
  avatar_1->ClearActiveStateForTesting();
  // The button in both browsers comes back to the normal state.
  EXPECT_TRUE(avatar_accessor1.WaitForText(std::u16string()));
  EXPECT_TRUE(avatar_accessor2.WaitForText(std::u16string()));
}

// Regression test for crbug.com/532899594.
// Tests the scenario where a promo is showing in browser 1 with its
// auto-collapse timer actively running, and browser 2 is opened for the same
// profile. When browser 2 shows a temporary explicit state and then clears it,
// browser 2 transitions back to `kNormal`. This verifies that transitioning
// back to `kNormal` across windows properly cleans up any active promo timers.
TEST_WITH_SIGNED_IN_FROM_PRE(
    IN_PROC_BROWSER_TEST_P,
    MAYBE_AvatarToolbarButtonPromoClickBrowserTest,
    MultiWindowTransitionToNormalWhilePromoTimerRunning) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  base::AutoReset<std::optional<base::TimeDelta>> delay_override_reset =
      signin_ui_util::
          CreateZeroOverrideDelayForCrossWindowAnimationReplayForTesting();

  AvatarToolbarButtonInterface* avatar_1 =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor1(browser());
  ASSERT_TRUE(avatar_accessor1.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar_1->ClearActiveStateForTesting();

  // The greeting should be followed by the promo.
  EXPECT_TRUE(avatar_accessor1.WaitForText(GetExpectedPromoText()));

  // Open the second browser while the promo is showing in the first browser.
  BrowserWindowInterface* browser_2 = CreateBrowser(browser()->GetProfile());
  AvatarToolbarButtonInterface* avatar_2 =
      GetAvatarToolbarButtonInterface(browser_2);
  AvatarToolbarButtonTestAccessor avatar_accessor2(browser_2);
  EXPECT_TRUE(avatar_accessor2.WaitForText(GetExpectedPromoText()));

  // Set an explicit state on browser_2 and then clear it.
  const std::u16string explicit_text(u"Explicit State");
  base::ScopedClosureRunner hide_callback = avatar_2->SetExplicitButtonState(
      explicit_text, /*accessibility_label=*/std::nullopt,
      /*explicit_action=*/std::nullopt);
  ASSERT_TRUE(avatar_accessor2.WaitForText(explicit_text));

  // Clearing the explicit state resets browser_2's state back to normal.
  // In the buggy code, this would fail invariant checks asserting that promo
  // timers are stopped when returning to the normal state.
  hide_callback.RunAndReset();

  EXPECT_TRUE(avatar_accessor1.WaitForText(std::u16string()));
  EXPECT_TRUE(avatar_accessor2.WaitForText(std::u16string()));
}

// Regression test for crbug.com/532899594 and crbug.com/577043574.
// Tests the scenario where a promo is showing in the avatar button with its
// auto-collapse timer actively running, and an In-Product Help (IPH) promo
// bubble is displayed attached to the avatar button.
// Since the greeting (`kShowIdentityName`) has already finished, showing an IPH
// promo mid-session should not re-trigger `kShowIdentityName` or preempt the
// active avatar promo.
TEST_WITH_SIGNED_IN_FROM_PRE(
    IN_PROC_BROWSER_TEST_P,
    MAYBE_AvatarToolbarButtonPromoClickBrowserTest,
    IPHPromoPreemptsActiveAvatarPromoWhileTimerRunning) {
  SetupRequirementsForPromoType(GetAvatarPromoType());

  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  ASSERT_NE(avatar, nullptr);
  avatar->ClearActiveStateForTesting();

  // The greeting should be followed by the promo.
  ASSERT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));

  // Simulate an IPH promo bubble attaching to the avatar button.
  SetHasInProductHelpPromo(true);

  // The greeting should not be re-triggered mid-session; the promo remains
  // shown without crashing.
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));

  // Simulating the IPH promo bubble closing.
  SetHasInProductHelpPromo(false);
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPromoText()));
}

INSTANTIATE_TEST_SUITE_P(
    ,
    MAYBE_AvatarToolbarButtonPromoClickBrowserTest,
    ValuesIn({signin::ProfileMenuAvatarButtonPromoInfo::Type::kHistorySyncPromo,
              signin::ProfileMenuAvatarButtonPromoInfo::Type::kBatchUploadPromo,
              signin::ProfileMenuAvatarButtonPromoInfo::Type::
                  kBatchUploadBookmarksPromo,
              signin::ProfileMenuAvatarButtonPromoInfo::Type::
                  kBatchUploadWindows10DepreciationPromo}));

// TODO(crbug.com/331746545): Check flaky test issue on windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_AvatarToolbarButtonSignedOutPromoBrowserTest \
  DISABLED_AvatarToolbarButtonSignedOutPromoBrowserTest
#else
#define MAYBE_AvatarToolbarButtonSignedOutPromoBrowserTest \
  AvatarToolbarButtonSignedOutPromoBrowserTest
#endif
class MAYBE_AvatarToolbarButtonSignedOutPromoBrowserTest
    : public AvatarToolbarButtonWithInteractiveFeaturePromoBrowserTest {
 public:
  void SetUpDefaultCommandLine(base::CommandLine* command_line) override {
    AvatarToolbarButtonWithInteractiveFeaturePromoBrowserTest::
        SetUpDefaultCommandLine(command_line);
    command_line->RemoveSwitch(
        switches::kDisableSigninPromoOnAvatarPillForTesting);
  }

};

IN_PROC_BROWSER_TEST_F(MAYBE_AvatarToolbarButtonSignedOutPromoBrowserTest,
                       SignedOutPromoTriggeredOnStartup) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PROMO)));

  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());
  AvatarToolbarButtonTestAccessor new_avatar_accessor(new_browser);
  EXPECT_TRUE(new_avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PROMO)));
}

IN_PROC_BROWSER_TEST_F(MAYBE_AvatarToolbarButtonSignedOutPromoBrowserTest,
                       PRE_NoSignedOutPromoWhenSigninIsNotAllowed) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSigninAllowedOnNextStartup, false);
}

IN_PROC_BROWSER_TEST_F(MAYBE_AvatarToolbarButtonSignedOutPromoBrowserTest,
                       NoSignedOutPromoWhenSigninIsNotAllowed) {
  ASSERT_FALSE(
      browser()->GetProfile()->GetPrefs()->GetBoolean(prefs::kSigninAllowed));
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

// Regression test for crbug.com/577043574.
IN_PROC_BROWSER_TEST_F(MAYBE_AvatarToolbarButtonSignedOutPromoBrowserTest,
                       IPHPromoMidSessionDoesNotTriggerGreetingOrPromo) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PROMO)));

  // User signs in.
  SigninWithImage(test_email(), test_given_name());
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));

  // User signs out.
  Signout();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  // Showing an IPH promo mid-session should not trigger the greeting.
  SetHasInProductHelpPromo(true);
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  // Closing the IPH promo should also not trigger the greeting or a subsequent
  // sign-in promo.
  SetHasInProductHelpPromo(false);
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

// TODO(crbug.com/331746545): Check flaky test issue on windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_AvatarToolbarButtonSignedOutPromoOverriddenIdentityManagerBrowserTest \
  DISABLED_AvatarToolbarButtonSignedOutPromoOverriddenIdentityManagerBrowserTest
#else
#define MAYBE_AvatarToolbarButtonSignedOutPromoOverriddenIdentityManagerBrowserTest \
  AvatarToolbarButtonSignedOutPromoOverriddenIdentityManagerBrowserTest
#endif
// This test setup does not load the RefreshTokens until explicitly dnoe through
// the `LoadRefreshTokens()`.
class
    MAYBE_AvatarToolbarButtonSignedOutPromoOverriddenIdentityManagerBrowserTest
    : public AvatarToolbarButtonInterfaceBaseBrowserTest,
      public InProcessBrowserTest {
 public:
  void SetUpDefaultCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpDefaultCommandLine(command_line);
    command_line->RemoveSwitch(
        switches::kDisableSigninPromoOnAvatarPillForTesting);
  }

  // AvatarToolbarButtonInterfaceBaseBrowserTest
  BrowserWindowInterface* GetBrowser() const override { return browser(); }

  // InProcessBrowserTest
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);

    // Sets up the identity test environment and reset the refresh token
    // loading, before a browser is created.
    CHECK(!browser());
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(
            Profile::FromBrowserContext(context));
    identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();
  }

  void TearDownOnMainThread() override {
    ClearMockBatchUploadDelegate();
    identity_test_env_adaptor_.reset();
  }

  void LoadRefreshTokens() {
    identity_test_env()->ReloadAccountsFromDisk();
    signin::WaitForRefreshTokensLoaded(GetIdentityManager());
  }

 private:
  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;

};

IN_PROC_BROWSER_TEST_F(
    MAYBE_AvatarToolbarButtonSignedOutPromoOverriddenIdentityManagerBrowserTest,
    SignedOutPromoTriggeredAfterRefreshTokensAreLoaded) {
  ASSERT_FALSE(GetIdentityManager()->AreRefreshTokensLoaded());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  LoadRefreshTokens();
  ASSERT_TRUE(GetIdentityManager()->AreRefreshTokensLoaded());
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PROMO)));
}

class AvatarToolbarButtonEnterpriseBadgingBrowserTest
    : public AvatarToolbarButtonWithInteractiveFeaturePromoBrowserTest {
 public:
  AvatarToolbarButtonEnterpriseBadgingBrowserTest() = default;

  void SetUpInProcessBrowserTestFixture() override {
    provider_.SetDefaultReturns(
        true /* is_initialization_complete_return */,
        true /* is_first_policy_load_complete_return */);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(&provider_);
  }

  void SetUpOnMainThread() override {
    scoped_browser_management_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForProfile(
                browser()->GetProfile()),
            policy::EnterpriseManagementAuthority::CLOUD);
    AvatarToolbarButtonWithInteractiveFeaturePromoBrowserTest::
        SetUpOnMainThread();
    AvatarToolbarButtonTestAccessor(browser()).WaitForAvatarButton();
  }

  void TearDownOnMainThread() override {
    AvatarToolbarButtonWithInteractiveFeaturePromoBrowserTest::
        TearDownOnMainThread();
    scoped_browser_management_.reset();
  }

 protected:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> provider_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      scoped_browser_management_;

};

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       WorkProfileTextBadging) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Ensure enterprise badging can be shown.
  std::u16string work_label = u"Work";

  {
    enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                      true);
    EXPECT_TRUE(avatar_accessor.WaitForText(work_label));
    auto clear_closure = avatar_button->SetExplicitButtonState(
        u"Explicit text", /*accessibility_label=*/std::nullopt,
        /*explicit_action=*/std::nullopt);
    EXPECT_TRUE(avatar_accessor.WaitForText(u"Explicit text"));
    clear_closure.RunAndReset();
    EXPECT_TRUE(avatar_accessor.WaitForText(work_label));
    // The profile name should be the default profile name.
    std::u16string local_name =
        GetProfileAttributesEntry(browser()->GetProfile())
            ->GetLocalProfileName();
    EXPECT_TRUE(g_browser_process->profile_manager()
                    ->GetProfileAttributesStorage()
                    .IsDefaultProfileName(local_name, true));
  }

  {
    enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                      false);
    EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
    base::ScopedClosureRunner clear_closure =
        avatar_button->SetExplicitButtonState(
            u"Explicit text", /*accessibility_label=*/std::nullopt,
            /*explicit_action=*/std::nullopt);
    EXPECT_TRUE(avatar_accessor.WaitForText(u"Explicit text"));
    clear_closure.RunAndReset();
    EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
    EXPECT_EQ(GetProfileAttributesEntry(browser()->GetProfile())
                  ->GetEnterpriseProfileLabel(),
              std::u16string());
    // The profile name should be the default profile name.
    std::u16string local_name =
        GetProfileAttributesEntry(browser()->GetProfile())
            ->GetLocalProfileName();
    EXPECT_TRUE(g_browser_process->profile_manager()
                    ->GetProfileAttributesStorage()
                    .IsDefaultProfileName(local_name, true));
  }
}

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       DefaultBadgeUpdatedWithManagementChanges) {
  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  {
    policy::ScopedManagementServiceOverrideForTesting profile_management{
        policy::ManagementServiceFactory::GetForProfile(
            browser()->GetProfile()),
        policy::EnterpriseManagementAuthority::CLOUD};
    policy::ManagementServiceFactory::GetForProfile(browser()->GetProfile())
        ->TriggerPolicyStatusChangedForTesting();
    EXPECT_TRUE(avatar_accessor.WaitForText(u"Work"));
  }
  {
    policy::ScopedManagementServiceOverrideForTesting profile_management{
        policy::ManagementServiceFactory::GetForProfile(
            browser()->GetProfile()),
        policy::EnterpriseManagementAuthority::NONE};
    policy::ManagementServiceFactory::GetForProfile(browser()->GetProfile())
        ->TriggerPolicyStatusChangedForTesting();
    EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  }
}

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       DefaultBadgeDisabledbyPolicy) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kEnterpriseProfileBadgeToolbarSettings, 1);

  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);

  // There should be no text because the policy fully disables badging.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  EXPECT_EQ(GetProfileAttributesEntry(browser()->GetProfile())
                ->GetEnterpriseProfileLabel(),
            std::u16string());
  // The profile name should be the default profile name.
  std::u16string local_name =
      GetProfileAttributesEntry(browser()->GetProfile())->GetLocalProfileName();
  EXPECT_TRUE(g_browser_process->profile_manager()
                  ->GetProfileAttributesStorage()
                  .IsDefaultProfileName(local_name, true));
}

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       CustomBadgeDisabledbyPolicy) {
  browser()->GetProfile()->GetPrefs()->SetString(
      prefs::kEnterpriseCustomLabelForProfile, "Custom Label");
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kEnterpriseProfileBadgeToolbarSettings, 1);

  AvatarToolbarButtonTestAccessor avatar_accessor(browser());

  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);

  // There should be no text because the policy fully disables badging.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  EXPECT_EQ(GetProfileAttributesEntry(browser()->GetProfile())
                ->GetEnterpriseProfileLabel(),
            std::u16string());
  // The profile name should be the default profile name.
  std::u16string local_name =
      GetProfileAttributesEntry(browser()->GetProfile())->GetLocalProfileName();
  EXPECT_TRUE(g_browser_process->profile_manager()
                  ->GetProfileAttributesStorage()
                  .IsDefaultProfileName(local_name, true));
}

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       CustomBadgeLengthLimited) {
  browser()->GetProfile()->GetPrefs()->SetString(
      prefs::kEnterpriseCustomLabelForProfile,
      "Custom Label Can Be Max 16 Characters");

  AvatarToolbarButtonTestAccessor avatar_accessor(browser());

  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);
  // The text should be tuncated to 16 characters followed by "...".
  EXPECT_TRUE(avatar_accessor.WaitForText(u"Custom Label Can…"));
  // The profile label will be handled by the individual UI components.
  EXPECT_EQ(GetProfileAttributesEntry(browser()->GetProfile())
                ->GetEnterpriseProfileLabel(),
            u"Custom Label Can Be Max 16 Characters");
  EXPECT_EQ(
      GetProfileAttributesEntry(browser()->GetProfile())->GetLocalProfileName(),
      u"Custom Label Can Be Max 16 Characters");
}

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       WorkNewBrowserShowsBadgeWithCustomLabel) {
  browser()->GetProfile()->GetPrefs()->SetString(
      prefs::kEnterpriseCustomLabelForProfile, "Custom Label");
  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  AvatarToolbarButtonTestAccessor second_browser_avatar_accessor(
      second_browser);
  second_browser_avatar_accessor.WaitForAvatarButton();
  EXPECT_TRUE(second_browser_avatar_accessor.WaitForText(u"Custom Label"));

  browser()->GetProfile()->GetPrefs()->SetString(
      prefs::kEnterpriseCustomLabelForProfile, "Updated Label");
  EXPECT_TRUE(second_browser_avatar_accessor.WaitForText(u"Updated Label"));
}

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       WorkNewBrowserShowsBadge) {
  std::u16string work_label = u"Work";
  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  AvatarToolbarButtonTestAccessor second_browser_avatar_accessor(
      second_browser);
  second_browser_avatar_accessor.WaitForAvatarButton();
  EXPECT_TRUE(second_browser_avatar_accessor.WaitForText(work_label));
}

// Sync Pause/Error has priority over WorkBadge.
IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       WorkBadgeAndSyncPaused) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  std::u16string work_label = u"Work";
  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);
  EXPECT_TRUE(avatar_accessor.WaitForText(work_label));

  EnableSyncWithImage(u"work@managed.com");
  ASSERT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));
  avatar_button->ClearActiveStateForTesting();

  ASSERT_TRUE(avatar_accessor.WaitForText(work_label));

  SimulateSyncPaused();
  // Sync Paused has priority over the Work badge.
  ExpectSyncPaused(browser());

  ClearSyncPaused();
  // Non transient mode should permanently show the work badge by default.
  // TODO(b/324018028): This test result might change with the ongoing changes.
  // At the end, the exact behavior could be set again. To review.
  EXPECT_TRUE(avatar_accessor.WaitForText(work_label));
}

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       DecliningManagementShouldRemoveWorkBadge) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  std::u16string work_label = u"Work";
  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);
  EXPECT_TRUE(avatar_accessor.WaitForText(work_label));

  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    false);
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       PRE_ManagedAccountFlowWithDefaultWorkBadge) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.GetText().empty());

  SigninWithImage(u"work@managed.com", test_given_name());
  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));
  ASSERT_TRUE(WaitForGAIAPictureSaved());
}

IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       ManagedAccountFlowWithDefaultWorkBadge) {
  ASSERT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Disable the preferences about syncing the tabs and history to make the
  // avatar promo eligible.
  SetHistoryAndTabsSyncingPreference(/*enable_sync=*/false);

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Greeting shown even for Managed users.
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting is followed by the history sync opt-in.
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SYNC_HISTORY)));
  avatar->ClearActiveStateForTesting();
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_WORK)));
}

// TODO(crbug.com/331746545): Check flaky test issue on windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_PRE_SignedInWithNewSessionKeepCustomWorkBadge \
  DISABLED_PRE_SignedInWithNewSessionKeepCustomWorkBadge
#define MAYBE_SignedInWithNewSessionKeepCustomWorkBadge \
  DISABLED_SignedInWithNewSessionKeepCustomWorkBadge
#else
#define MAYBE_PRE_SignedInWithNewSessionKeepCustomWorkBadge \
  PRE_SignedInWithNewSessionKeepCustomWorkBadge
#define MAYBE_SignedInWithNewSessionKeepCustomWorkBadge \
  SignedInWithNewSessionKeepCustomWorkBadge
#endif
// Tests the flow for a managed sign-in.
IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       MAYBE_PRE_SignedInWithNewSessionKeepCustomWorkBadge) {
  // Sign in.
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  AccountInfo account_info =
      SigninWithImage(u"work@managed.com", test_given_name());

  // Accept management and prepare work badge.
  enterprise_util::SetUserAcceptedAccountManagement(browser()->GetProfile(),
                                                    true);
  browser()->GetProfile()->GetPrefs()->SetString(
      prefs::kEnterpriseCustomLabelForProfile, base::UTF16ToUTF8(work_badge()));

  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));
  ASSERT_TRUE(WaitForGAIAPictureSaved());
}

// Test that the work badge remains upon restart for a user that is managed.
IN_PROC_BROWSER_TEST_F(AvatarToolbarButtonEnterpriseBadgingBrowserTest,
                       MAYBE_SignedInWithNewSessionKeepCustomWorkBadge) {
  ASSERT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_TRUE(
      enterprise_util::UserAcceptedAccountManagement(browser()->GetProfile()));

  // Disable the preferences about syncing the tabs and history to make the
  // avatar promo eligible.
  SetHistoryAndTabsSyncingPreference(/*enable_sync=*/false);

  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringFUTF16(
      IDS_AVATAR_BUTTON_GREETING, test_given_name())));
  avatar->ClearActiveStateForTesting();
  // The greeting is followed by the history sync opt-in.
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SYNC_HISTORY)));
  avatar->ClearActiveStateForTesting();

  // Once the promo is not shown anymore, we expect the work badge to be shown.
  EXPECT_TRUE(avatar_accessor.WaitForText(work_badge()));
  EXPECT_EQ(GetProfileAttributesEntry(browser()->GetProfile())
                ->GetEnterpriseProfileLabel(),
            work_badge());
  EXPECT_EQ(
      GetProfileAttributesEntry(browser()->GetProfile())->GetLocalProfileName(),
      work_badge());

  // Previously added image on signin should still be shown in the new session.
  EXPECT_TRUE(IsSignedInImageUsed());
}

// TODO(b/331746545): Check flaky test issue on windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_SigninPendingFromExternalErrorThenReauth \
  DISABLED_SigninPendingFromExternalErrorThenReauth
#else
#define MAYBE_SigninPendingFromExternalErrorThenReauth \
  SigninPendingFromExternalErrorThenReauth
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_SigninPendingFromExternalErrorThenReauth) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  SigninWithImageAndClearGreeting(browser(), avatar, u"test@gmail.com");
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());

  // Browser opened before the error.
  BrowserWindowInterface* opened_browser =
      CreateBrowser(browser()->GetProfile());
  AvatarToolbarButtonTestAccessor opened_browser_avatar_accessor(
      opened_browser);
  ASSERT_EQ(opened_browser_avatar_accessor.GetText(), std::u16string());

  SimulateSigninPending(/*web_sign_out=*/false);
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));
  EXPECT_TRUE(opened_browser_avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  // New browser opened after the error -- error should be shown directly.
  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());
  AvatarToolbarButtonTestAccessor new_browser_avatar_accessor(new_browser);
  EXPECT_TRUE(new_browser_avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  ClearSigninPending();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  EXPECT_TRUE(new_browser_avatar_accessor.WaitForText(std::u16string()));
}

// TODO(b/331746545): Check flaky test issue on windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_SigninPendingFromWebSignout DISABLED_SigninPendingFromWebSignout
#else
#define MAYBE_SigninPendingFromWebSignout SigninPendingFromWebSignout
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_SigninPendingFromWebSignout) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());

  SigninWithImageAndClearGreeting(browser(), avatar, u"test@gmail.com");
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());

  // Browser opened before the error.
  BrowserWindowInterface* opened_browser =
      CreateBrowser(browser()->GetProfile());
  AvatarToolbarButtonInterface* opened_browser_avatar_button =
      GetAvatarToolbarButtonInterface(opened_browser);
  AvatarToolbarButtonTestAccessor opened_browser_avatar_accessor(
      opened_browser);
  ASSERT_EQ(opened_browser_avatar_accessor.GetText(), std::u16string());

  SimulateSigninPending(/*web_sign_out=*/true);
  EXPECT_TRUE(
      avatar_accessor.WaitForState(AvatarToolbarButtonState::kSigninPending));
  EXPECT_TRUE(opened_browser_avatar_accessor.WaitForState(
      AvatarToolbarButtonState::kSigninPending));
  // Text does not appear directly after a web sign out, a timer is started.
  EXPECT_EQ(avatar_accessor.GetText(), std::u16string());
  EXPECT_EQ(opened_browser_avatar_accessor.GetText(), std::u16string());

  // New browser opened after the error and before timer ends -- error is not
  // shown directly.
  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());
  AvatarToolbarButtonInterface* new_browser_avatar_button =
      GetAvatarToolbarButtonInterface(new_browser);
  AvatarToolbarButtonTestAccessor new_browser_avatar_accessor(new_browser);
  EXPECT_TRUE(new_browser_avatar_accessor.WaitForText(std::u16string()));

  // Simulate all the timer ends.
  avatar->ClearActiveStateForTesting();
  opened_browser_avatar_button->ClearActiveStateForTesting();
  new_browser_avatar_button->ClearActiveStateForTesting();

  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));
  EXPECT_TRUE(opened_browser_avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));
  EXPECT_TRUE(new_browser_avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  ClearSigninPending();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  EXPECT_TRUE(opened_browser_avatar_accessor.WaitForText(std::u16string()));
  EXPECT_TRUE(new_browser_avatar_accessor.WaitForText(std::u16string()));
}

// TODO(b/331746545): Check flaky test issue on windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_SigninPendingThenSignout DISABLED_SigninPendingThenSignout
#else
#define MAYBE_SigninPendingThenSignout SigninPendingThenSignout
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_SigninPendingThenSignout) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  SigninWithImageAndClearGreeting(browser(), avatar, u"test@gmail.com");
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());

  SimulateSigninPending(/*web_sign_out=*/false);

  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  Signout();

  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest, AccessibilityLabels) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());

  const std::u16string profile_name(u"new_profile_name");
  profiles::UpdateProfileName(browser()->GetProfile(), profile_name);

  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(profile_name))
      << "Expected: " << profile_name
      << ", Actual: " << avatar_accessor.GetAccessibilityLabel();
  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(std::u16string()))
      << "Expected empty, Actual: "
      << avatar_accessor.GetAccessibilityDescription();

  const std::u16string account_name(u"Test Name");
  SigninWithImageAndClearGreeting(browser(), avatar, u"test@gmail.com",
                                  account_name);

  const std::u16string expected_profile_name_with_account =
      account_name + u" (" + profile_name + u")";
  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(
      expected_profile_name_with_account))
      << "Expected: " << expected_profile_name_with_account
      << ", Actual: " << avatar_accessor.GetAccessibilityLabel();
  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(std::u16string()))
      << "Expected empty, Actual: "
      << avatar_accessor.GetAccessibilityDescription();

  // Explicit text with accessibility text
  const std::u16string explicit_text(u"explicit_text");
  const std::u16string explicit_accessibility_text(u"explicit_text_acc");
  base::ScopedClosureRunner clear_explicit_text_callback =
      avatar->SetExplicitButtonState(explicit_text, explicit_accessibility_text,
                                     /*explicit_action=*/std::nullopt);

  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(explicit_text))
      << "Expected: " << explicit_text
      << ", Actual: " << avatar_accessor.GetAccessibilityLabel();
  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(
      explicit_accessibility_text))
      << "Expected: " << explicit_accessibility_text
      << ", Actual: " << avatar_accessor.GetAccessibilityDescription();

  clear_explicit_text_callback.RunAndReset();

  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(
      expected_profile_name_with_account))
      << "Expected: " << expected_profile_name_with_account
      << ", Actual: " << avatar_accessor.GetAccessibilityLabel();
  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(std::u16string()))
      << "Expected empty, Actual: "
      << avatar_accessor.GetAccessibilityDescription();

  // Explicit text without accessibility text
  base::ScopedClosureRunner clear_explicit_text_without_accessibility_callback =
      avatar->SetExplicitButtonState(explicit_text,
                                     /*accessibility_label=*/std::nullopt,
                                     /*explicit_action=*/std::nullopt);

  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(explicit_text))
      << "Expected: " << explicit_text
      << ", Actual: " << avatar_accessor.GetAccessibilityLabel();
  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(
      expected_profile_name_with_account))
      << "Expected: " << expected_profile_name_with_account
      << ", Actual: " << avatar_accessor.GetAccessibilityDescription();

  clear_explicit_text_without_accessibility_callback.RunAndReset();

  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(
      expected_profile_name_with_account))
      << "Expected: " << expected_profile_name_with_account
      << ", Actual: " << avatar_accessor.GetAccessibilityLabel();
  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(std::u16string()))
      << "Expected empty, Actual: "
      << avatar_accessor.GetAccessibilityDescription();

  // This will trigger the immediate button content text change. Accessibility
  // text should adapt as well.
  SimulateSigninPending(/*web_sign_out=*/false);

  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)))
      << "Expected: "
      << l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)
      << ", Actual: " << avatar_accessor.GetAccessibilityLabel();
  EXPECT_TRUE(
      avatar_accessor.WaitForAccessibilityDescription(l10n_util::GetStringUTF16(
          IDS_AVATAR_BUTTON_SIGNIN_PENDING_ACCESSIBILITY_LABEL)))
      << "Expected: "
      << l10n_util::GetStringUTF16(
             IDS_AVATAR_BUTTON_SIGNIN_PENDING_ACCESSIBILITY_LABEL)
      << ", Actual: " << avatar_accessor.GetAccessibilityDescription();

  ClearSigninPending();

  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(
      expected_profile_name_with_account))
      << "Expected: " << expected_profile_name_with_account
      << ", Actual: " << avatar_accessor.GetAccessibilityLabel();
  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(std::u16string()))
      << "Expected empty, Actual: "
      << avatar_accessor.GetAccessibilityDescription();

  // This will not trigger the immediate button content text change.
  // Accessibility text should adapt as well.
  SimulateSigninPending(/*web_sign_out=*/true);

  EXPECT_TRUE(
      avatar_accessor.WaitForAccessibilityLabel(l10n_util::GetStringUTF16(
          IDS_AVATAR_BUTTON_SIGNIN_PENDING_ACCESSIBILITY_LABEL)))
      << "Expected: "
      << l10n_util::GetStringUTF16(
             IDS_AVATAR_BUTTON_SIGNIN_PENDING_ACCESSIBILITY_LABEL)
      << ", Actual: " << avatar_accessor.GetAccessibilityLabel();
  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(
      expected_profile_name_with_account))
      << "Expected: " << expected_profile_name_with_account
      << ", Actual: " << avatar_accessor.GetAccessibilityDescription();

  ClearSigninPending();

  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(
      expected_profile_name_with_account))
      << "Expected: " << expected_profile_name_with_account
      << ", Actual: " << avatar_accessor.GetAccessibilityLabel();
  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(std::u16string()))
      << "Expected empty, Actual: "
      << avatar_accessor.GetAccessibilityDescription();

  Signout();

  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(profile_name))
      << "Expected: " << profile_name
      << ", Actual: " << avatar_accessor.GetAccessibilityLabel();
  EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(std::u16string()))
      << "Expected empty, Actual: "
      << avatar_accessor.GetAccessibilityDescription();
}

// TODO(crbug.com/359995696): Flaky on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_PassphraseErrorSignedIn DISABLED_PassphraseErrorSignedIn
#else
#define MAYBE_PassphraseErrorSignedIn PassphraseErrorSignedIn
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_PassphraseErrorSignedIn) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  SigninWithImageAndClearGreeting(browser(), avatar, u"test@gmail.com");
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());
  SimulatePassphraseError();
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringUTF16(
      IDS_SYNC_STATUS_NEEDS_PASSWORD_BUTTON_MAYBE_TITLE_CASE)));
}

// TODO(crbug.com/359995696): Flaky on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_PassphraseErrorSyncing DISABLED_PassphraseErrorSyncing
#else
#define MAYBE_PassphraseErrorSyncing PassphraseErrorSyncing
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_PassphraseErrorSyncing) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EnableSyncWithImageAndClearGreeting(avatar, u"test@gmail.com");
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());
  SimulatePassphraseError();
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringUTF16(
      IDS_SYNC_STATUS_NEEDS_PASSWORD_BUTTON_MAYBE_TITLE_CASE)));
}

// TODO(crbug.com/359995696): Flaky on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_UpgradeClientError DISABLED_UpgradeClientError
#else
#define MAYBE_UpgradeClientError UpgradeClientError
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_UpgradeClientError) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EnableSyncWithImageAndClearGreeting(avatar, u"test@gmail.com");
  ASSERT_EQ(avatar_accessor.GetText(), std::u16string());
  SimulateUpgradeClientError();
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_SYNC_UPGRADE_CLIENT_BUTTON)));
}

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// TODO(crbug.com/331746545): Check the flaky test issue on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_ShowMakingChromeYoursOnSignin \
  DISABLED_ShowMakingChromeYoursOnSignin
#else
#define MAYBE_ShowMakingChromeYoursOnSignin ShowMakingChromeYoursOnSignin
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_ShowMakingChromeYoursOnSignin) {
  AvatarToolbarButtonInterface* avatar_toolbar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_NE(avatar_toolbar_button, nullptr);
  // Normal state.
  ASSERT_TRUE(avatar_accessor.WaitForText(u""));
  SigninWithImage(/*email=*/u"test@gmail.com", /*name=*/u"Account");
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));
  avatar_toolbar_button->ClearActiveStateForTesting();
  EXPECT_TRUE(avatar_accessor.WaitForText(u""));

  // A new browser within the same session should not show any text as well.
  // Specifically not showing the greeting.
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  EXPECT_TRUE(AvatarToolbarButtonTestAccessor(second_browser).WaitForText(u""));
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// TODO(crbug.com/331746545): Check the flaky test issue on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_ClearMakingChromeYoursOnSignout \
  DISABLED_ClearMakingChromeYoursOnSignout
#else
#define MAYBE_ClearMakingChromeYoursOnSignout ClearMakingChromeYoursOnSignout
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_ClearMakingChromeYoursOnSignout) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.WaitForText(u""));
  SigninWithImage(/*email=*/u"test@gmail.com", /*name=*/u"Account");
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));

  Signout();
  EXPECT_TRUE(avatar_accessor.WaitForText(u""));
}

// TODO(crbug.com/331746545): Check the flaky test issue on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_ShowMakingChromeYoursOnSigninThenClick \
  DISABLED_ShowMakingChromeYoursOnSigninThenClick
#else
#define MAYBE_ShowMakingChromeYoursOnSigninThenClick \
  ShowMakingChromeYoursOnSigninThenClick
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_ShowMakingChromeYoursOnSigninThenClick) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  // Normal state.
  ASSERT_TRUE(avatar_accessor.WaitForText(u""));
  SigninWithImage(/*email=*/u"test@gmail.com", /*name=*/u"Account");
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));

  // A new browser should also show the message.
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  AvatarToolbarButtonTestAccessor second_avatar_accessor(second_browser);
  EXPECT_TRUE(second_avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));

  // Clicking on either avatar buttons should clear both messages.
  avatar_accessor.Click();
  EXPECT_TRUE(avatar_accessor.WaitForText(u""));
  EXPECT_TRUE(second_avatar_accessor.WaitForText(u""));
}

// TODO(crbug.com/331746545): Check the flaky test issue on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_ShowMakingChromeYoursOnSigninBeforeBrowserWindow \
  DISABLED_ShowMakingChromeYoursOnSigninBeforeBrowserWindow
#else
#define MAYBE_ShowMakingChromeYoursOnSigninBeforeBrowserWindow \
  ShowMakingChromeYoursOnSigninBeforeBrowserWindow
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_ShowMakingChromeYoursOnSigninBeforeBrowserWindow) {
  // Create a new profile and sign in.
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ASSERT_NE(profile_manager, nullptr);
  Profile& profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(&profile), "test@gmail.com",
      signin::ConsentLevel::kSignin);

  // Create a new browser window for the new profile.
  BrowserWindowInterface* browser = CreateBrowser(&profile);
  AvatarToolbarButtonInterface* avatar_toolbar_button =
      GetAvatarToolbarButtonInterface(browser);
  AvatarToolbarButtonTestAccessor avatar_accessor(browser);

  // The on sign-in state should be shown after the the browser window is
  // created if the sign-in event happened before the browser window was
  // created.
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));
  avatar_toolbar_button->ClearActiveStateForTesting();
  // The button should return to the normal state.
  EXPECT_TRUE(avatar_accessor.WaitForText(u""));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// TODO(crbug.com/331746545): Check the flaky test issue on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_ShowMakingChromeYoursOnSigninAndSync \
  DISABLED_ShowMakingChromeYoursOnSigninAndSync
#else
#define MAYBE_ShowMakingChromeYoursOnSigninAndSync \
  ShowMakingChromeYoursOnSigninAndSync
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_ShowMakingChromeYoursOnSigninAndSync) {
  AvatarToolbarButtonInterface* avatar_toolbar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_NE(avatar_toolbar_button, nullptr);
  // Normal state.
  ASSERT_TRUE(avatar_accessor.WaitForText(u""));
  EnableSync(/*email=*/u"test@gmail.com", /*name=*/u"Account");
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));
  avatar_toolbar_button->ClearActiveStateForTesting();
  EXPECT_TRUE(avatar_accessor.WaitForText(u""));
}

// TODO(crbug.com/331746545): Check the flaky test issue on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_MakingChromeYoursThenExplicitState \
  DISABLED_MakingChromeYoursThenExplicitState
#else
#define MAYBE_MakingChromeYoursThenExplicitState \
  MakingChromeYoursThenExplicitState
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_MakingChromeYoursThenExplicitState) {
  AvatarToolbarButtonInterface* avatar_toolbar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_NE(avatar_toolbar_button, nullptr);
  // Normal state.
  ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  Signin(/*email=*/u"test@gmail.com", /*name=*/u"Account");
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));

  const std::u16string explicit_state_text(u"Explicit State");
  base::ScopedClosureRunner hide_callback =
      avatar_toolbar_button->SetExplicitButtonState(
          explicit_state_text, /*accessibility_label=*/std::nullopt,
          /*explicit_action=*/std::nullopt);
  EXPECT_TRUE(avatar_accessor.WaitForText(explicit_state_text));
  hide_callback.RunAndReset();

  // The on sign-in state is hidden.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

// TODO(crbug.com/331746545): Check the flaky test issue on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_MakingChromeYoursThenSyncError \
  DISABLED_MakingChromeYoursThenSyncError
#else
#define MAYBE_MakingChromeYoursThenSyncError MakingChromeYoursThenSyncError
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_MakingChromeYoursThenSyncError) {
  AvatarToolbarButtonInterface* avatar_toolbar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_NE(avatar_toolbar_button, nullptr);
  // Normal state.
  ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  EnableSync(/*email=*/u"test@gmail.com", /*name=*/u"Account");
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));
  SimulateSyncError();
  // On sign-in state is higher priority than any sync error state.
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));
  avatar_toolbar_button->ClearActiveStateForTesting();
  // Once the sign-in state is cleared, the sync error state is shown.
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SYNC_ERROR)));
}

// TODO(crbug.com/331746545): Check the flaky test issue on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_PRE_DoesNotShowOnBrowserRestart \
  DISABLED_PRE_DoesNotShowOnBrowserRestart
#define MAYBE_DoesNotShowOnBrowserRestart DISABLED_DoesNotShowOnBrowserRestart
#else
#define MAYBE_PRE_DoesNotShowOnBrowserRestart PRE_DoesNotShowOnBrowserRestart
#define MAYBE_DoesNotShowOnBrowserRestart DoesNotShowOnBrowserRestart
#endif
IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_PRE_DoesNotShowOnBrowserRestart) {
  AvatarToolbarButtonInterface* avatar_toolbar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_NE(avatar_toolbar_button, nullptr);
  // Normal state.
  ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  SigninWithImage(/*email=*/u"test@gmail.com", /*name=*/u"Account");
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_MAKING_CHROME_YOURS)));
  avatar_toolbar_button->ClearActiveStateForTesting();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  ASSERT_TRUE(WaitForGAIAPictureSaved());
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonBrowserTest,
                       MAYBE_DoesNotShowOnBrowserRestart) {
  AvatarToolbarButtonInterface* avatar_toolbar_button =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_NE(avatar_toolbar_button, nullptr);
  // The greetings are shown after the restart.
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringFUTF16(IDS_AVATAR_BUTTON_GREETING, u"Account")));
  avatar_toolbar_button->ClearActiveStateForTesting();
  // The button should return to the normal state.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

class MockPasskeyUnlockManager : public webauthn::PasskeyUnlockManager {
 public:
  MOCK_METHOD(bool, ShouldDisplayErrorUi, (), (const, override));
};

class AvatarToolbarButtonPasskeyUnlockBrowserTestBase
    : public AvatarToolbarButtonBrowserTest {
 public:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    AvatarToolbarButtonBrowserTest::SetUpBrowserContextKeyedServices(context);
    webauthn::PasskeyUnlockManagerFactory::GetInstance()
        ->SetTestingFactoryAndUse(
            context, base::BindRepeating(
                         &AvatarToolbarButtonPasskeyUnlockBrowserTestBase::
                             CreateMockPasskeyUnlockManager,
                         base::Unretained(this)));
  }

  void TearDownOnMainThread() override {
    mock_passkey_unlock_manager_ = nullptr;
    AvatarToolbarButtonBrowserTest::TearDownOnMainThread();
  }

 protected:
  MockPasskeyUnlockManager* passkey_unlock_manager() {
    return mock_passkey_unlock_manager_;
  }

 private:
  std::unique_ptr<KeyedService> CreateMockPasskeyUnlockManager(
      content::BrowserContext* context) {
    auto passkey_unlock_manager =
        std::make_unique<testing::NiceMock<MockPasskeyUnlockManager>>();
    mock_passkey_unlock_manager_ = passkey_unlock_manager.get();
    ON_CALL(*passkey_unlock_manager, ShouldDisplayErrorUi())
        .WillByDefault(testing::Return(false));
    return passkey_unlock_manager;
  }

  raw_ptr<MockPasskeyUnlockManager> mock_passkey_unlock_manager_ = nullptr;
};

class AvatarToolbarButtonPasskeyUnlockErrorBrowserTest
    : public AvatarToolbarButtonPasskeyUnlockBrowserTestBase {
 public:
  AvatarToolbarButtonPasskeyUnlockErrorBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{device::kPasskeyUnlockErrorUi},
        /*disabled_features=*/{device::kPasskeyUnlockIdentityErrorUi});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonPasskeyUnlockErrorBrowserTest,
                       PasskeyUnlockError) {
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  WaitForInitialWebUIToolbar(browser());
  SigninWithImageAndClearGreeting(browser(), avatar, u"test@gmail.com");

  base::HistogramTester histogram_tester;
  // Simulate the error appearing.
  ON_CALL(*passkey_unlock_manager(), ShouldDisplayErrorUi())
      .WillByDefault(testing::Return(true));
  passkey_unlock_manager()->NotifyObserversForTesting();

  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_PASSKEYS_ERROR_VERIFY)));
  // TODO(crbug.com/506022005): We use EXPECT_GE() instead of EXPECT_EQ(..., 1)
  // because the 'doubled' counts happen as InitialWebUI instantiates a second
  // UI frontend (the WebUI toolbar) which also observes the manager. Since the
  // histogram is recorded when the UI reacts to the manager's state change,
  // both the Views and WebUI components trigger the metric, leading to the
  // doubled count in tests. We should fix the overall architecture of the
  // AvatarButton to have a single state manager per browser, then change this
  // to EXPECT_EQ.
  EXPECT_GE(
      histogram_tester.GetBucketCount(
          kPasskeyUnlockErrorUiEventHistogram,
          webauthn::PasskeyUnlockManager::ErrorUIEventType::kAvatarUIDisplayed),
      1);

  // Click the avatar button.
  avatar_accessor.Click();
  histogram_tester.ExpectBucketCount(
      kPasskeyUnlockErrorUiEventHistogram,
      webauthn::PasskeyUnlockManager::ErrorUIEventType::kAvatarButtonPressed,
      1);

  // Simulate the error disappearing.
  ON_CALL(*passkey_unlock_manager(), ShouldDisplayErrorUi())
      .WillByDefault(testing::Return(false));
  EXPECT_CALL(*passkey_unlock_manager(), ShouldDisplayErrorUi())
      .Times(testing::AtLeast(1));
  passkey_unlock_manager()->NotifyObserversForTesting();

  // Once the error disappeared, the button should return to the normal state.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  // TODO(crbug.com/506022005): Same as above. We use EXPECT_GE() instead of
  // EXPECT_EQ(..., 1) because the 'doubled' counts happen as InitialWebUI
  // instantiates a second UI frontend.
  EXPECT_GE(
      histogram_tester.GetBucketCount(
          kPasskeyUnlockErrorUiEventHistogram,
          webauthn::PasskeyUnlockManager::ErrorUIEventType::kAvatarUIHidden),
      1);
}
INSTANTIATE_TEST_SUITE_P(All,
                         AvatarToolbarButtonPasskeyUnlockErrorBrowserTest,
                         testing::Bool());

class AvatarToolbarButtonPasskeyUnlockIdentityErrorBrowserTest
    : public AvatarToolbarButtonPasskeyUnlockBrowserTestBase {
 public:
  AvatarToolbarButtonPasskeyUnlockIdentityErrorBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{device::kPasskeyUnlockErrorUi,
                              device::kPasskeyUnlockIdentityErrorUi},
        /*disabled_features=*/{});
  }

 protected:
  AvatarToolbarButtonTestAccessor SetupTestAccount() {
    AvatarToolbarButtonInterface* avatar =
        GetAvatarToolbarButtonInterface(browser());
    WaitForInitialWebUIToolbar(browser());
    SigninWithImageAndClearGreeting(browser(), avatar, u"test@gmail.com");
    return AvatarToolbarButtonTestAccessor(browser());
  }

  void ExpectPasskeyErrorState(
      AvatarToolbarButtonTestAccessor& avatar_accessor,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(location.ToString());
    EXPECT_TRUE(avatar_accessor.WaitForState(
        AvatarToolbarButtonState::kPasskeysLockedError));
    EXPECT_TRUE(avatar_accessor.WaitForText(
        l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_PASSKEYS_ERROR_VERIFY)));
    EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(
        l10n_util::GetStringFUTF16(
            IDS_AVATAR_BUTTON_SYNC_ERROR_TOOLTIP, u"account_name",
            webauthn::GetPasskeyErrorProfileMenuDetails())));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonPasskeyUnlockIdentityErrorBrowserTest,
                       PasskeyUnlockError) {
  AvatarToolbarButtonTestAccessor avatar_accessor = SetupTestAccount();

  base::HistogramTester histogram_tester;
  // Clicking before any passkey error is shown should not record the button
  // press metric.
  avatar_accessor.Click();
  histogram_tester.ExpectBucketCount(
      kPasskeyUnlockErrorUiEventHistogram,
      webauthn::PasskeyUnlockManager::ErrorUIEventType::kAvatarButtonPressed,
      0);

  SimulatePasskeysLockedError();

  ExpectPasskeyErrorState(avatar_accessor);
  // TODO(crbug.com/506022005): We use `EXPECT_GE()` instead of
  // `EXPECT_EQ(..., 1)` because `InitialWebUI` instantiates a second UI
  // frontend (the WebUI toolbar) with its own state manager, leading to
  // doubled counts in tests.
  EXPECT_GE(
      histogram_tester.GetBucketCount(
          kPasskeyUnlockErrorUiEventHistogram,
          webauthn::PasskeyUnlockManager::ErrorUIEventType::kAvatarUIDisplayed),
      1);

  avatar_accessor.Click();
  histogram_tester.ExpectBucketCount(
      kPasskeyUnlockErrorUiEventHistogram,
      webauthn::PasskeyUnlockManager::ErrorUIEventType::kAvatarButtonPressed,
      1);

  ClearPasskeysLockedError();

  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  // TODO(crbug.com/506022005): Same as above; `InitialWebUI` instantiates a
  // second UI frontend.
  EXPECT_GE(
      histogram_tester.GetBucketCount(
          kPasskeyUnlockErrorUiEventHistogram,
          webauthn::PasskeyUnlockManager::ErrorUIEventType::kAvatarUIHidden),
      1);
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonPasskeyUnlockIdentityErrorBrowserTest,
                       HigherPrioritySyncErrorTakesPrecedence) {
  AvatarToolbarButtonTestAccessor avatar_accessor = SetupTestAccount();

  SimulatePasskeysLockedError();
  ExpectPasskeyErrorState(avatar_accessor);

  // A higher-priority Sync error (e.g. passphrase required) supersedes
  // `kPasskeysLocked`.
  SimulatePassphraseError();
  EXPECT_TRUE(avatar_accessor.WaitForText(l10n_util::GetStringUTF16(
      IDS_SYNC_STATUS_NEEDS_PASSWORD_BUTTON_MAYBE_TITLE_CASE)));

  // Clicking while a higher-priority error is showing must not record a passkey
  // error button press, even though `passkeys_locked()` is still true.
  base::HistogramTester histogram_tester;
  avatar_accessor.Click();
  histogram_tester.ExpectBucketCount(
      kPasskeyUnlockErrorUiEventHistogram,
      webauthn::PasskeyUnlockManager::ErrorUIEventType::kAvatarButtonPressed,
      0);

  // Clearing the passphrase error falls back to `kPasskeysLocked`.
  ClearPassphraseError();
  ExpectPasskeyErrorState(avatar_accessor);

  ClearPasskeysLockedError();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonPasskeyUnlockIdentityErrorBrowserTest,
                       TrustedVaultKeyErrorTakesPrecedenceOverPasskeysLocked) {
  AvatarToolbarButtonTestAccessor avatar_accessor = SetupTestAccount();

  SimulatePasskeysLockedError();
  ExpectPasskeyErrorState(avatar_accessor);

  // `kNeedsTrustedVaultKeyForPasswords` ranks above `kPasskeysLocked` in
  // `SyncService::GetUserActionableError()` and maps to the generic
  // `kSyncError` pill.
  SimulateSyncError();
  ASSERT_EQ(GetTestSyncService()->GetUserActionableError(),
            syncer::SyncService::UserActionableError::
                kNeedsTrustedVaultKeyForPasswords);
  EXPECT_TRUE(
      avatar_accessor.WaitForState(AvatarToolbarButtonState::kSyncError));
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  // Clearing the trusted-vault-key error falls back to `kPasskeysLocked`.
  ClearSyncError();
  ASSERT_EQ(GetTestSyncService()->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kPasskeysLocked);
  ExpectPasskeyErrorState(avatar_accessor);

  ClearPasskeysLockedError();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonPasskeyUnlockIdentityErrorBrowserTest,
                       PasskeysLockedOverRecoverabilityDegradedThenFallsBack) {
  AvatarToolbarButtonTestAccessor avatar_accessor = SetupTestAccount();

  GetTestSyncService()->SetTrustedVaultRecoverabilityDegraded(true);
  GetTestSyncService()->FireStateChanged();
  ASSERT_EQ(GetTestSyncService()->GetUserActionableError(),
            syncer::SyncService::UserActionableError::
                kTrustedVaultRecoverabilityDegradedForPasswords);
  EXPECT_TRUE(
      avatar_accessor.WaitForState(AvatarToolbarButtonState::kSyncError));
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  // `kPasskeysLocked` ranks above recoverability degraded in
  // `SyncService::GetUserActionableError()`, and
  // `GenericSyncErrorStateProvider` ignores `kPasskeysLocked` so
  // `kPasskeysLockedError` becomes active even though `kSyncError` precedes it
  // in `AvatarToolbarButtonState`.
  SimulatePasskeysLockedError();
  ExpectPasskeyErrorState(avatar_accessor);

  // Clearing `kPasskeysLocked` while recoverability degraded is still active
  // must fall back to the generic `kSyncError` pill rather than clearing the
  // button.
  ClearPasskeysLockedError();
  ASSERT_EQ(GetTestSyncService()->GetUserActionableError(),
            syncer::SyncService::UserActionableError::
                kTrustedVaultRecoverabilityDegradedForPasswords);
  EXPECT_TRUE(
      avatar_accessor.WaitForState(AvatarToolbarButtonState::kSyncError));
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  GetTestSyncService()->SetTrustedVaultRecoverabilityDegraded(false);
  GetTestSyncService()->FireStateChanged();
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonPasskeyUnlockIdentityErrorBrowserTest,
                       IdentityFlagIgnoresPasskeyUnlockManagerState) {
  AvatarToolbarButtonTestAccessor avatar_accessor = SetupTestAccount();

  base::HistogramTester histogram_tester;
  // With `kPasskeyUnlockIdentityErrorUi` enabled, `PasskeyUnlockManager`'s
  // direct `ShouldDisplayErrorUi()` state must not show the pill or record
  // metrics when Sync reports no `kPasskeysLocked` error.
  ON_CALL(*passkey_unlock_manager(), ShouldDisplayErrorUi())
      .WillByDefault(testing::Return(true));
  passkey_unlock_manager()->NotifyObserversForTesting();

  EXPECT_EQ(avatar_accessor.GetState(), AvatarToolbarButtonState::kNormal);
  EXPECT_EQ(avatar_accessor.GetText(), std::u16string());
  histogram_tester.ExpectTotalCount(kPasskeyUnlockErrorUiEventHistogram, 0);

  SimulatePasskeysLockedError();
  ExpectPasskeyErrorState(avatar_accessor);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    AvatarToolbarButtonPasskeyUnlockIdentityErrorBrowserTest,
    testing::Bool());

class AvatarToolbarButtonGradientRingBrowserTest
    : public AvatarToolbarButtonBrowserTestBase,
      public testing::WithParamInterface<bool> {
 public:
  bool IsWebUIToolbarEnabled() const { return GetParam(); }

  AvatarToolbarButtonGradientRingBrowserTest() {
    if (IsWebUIToolbarEnabled()) {
      scoped_feature_list_.InitWithFeatures(
          {switches::kEnableAiSubscriptionAvatarRing, features::kInitialWebUI,
           features::kWebUIAvatarButton},
          {});
    } else {
      scoped_feature_list_.InitWithFeatures(
          {switches::kEnableAiSubscriptionAvatarRing},
          {features::kWebUIAvatarButton});
    }
  }

  void SetAiSubscriptionTierForProfile(int32_t subscription_tier) {
    browser()->GetProfile()->GetPrefs()->SetInteger(
        subscription_eligibility::prefs::kAiSubscriptionTier,
        subscription_tier);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonGradientRingBrowserTest,
                       PrefChangeTriggersLayoutAndIconUpdate) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());

  // Assert that gradient ring is not enabled initially.
  ASSERT_FALSE(GetAvatarAiDecoration(browser()->GetProfile()).show_decoration);
  ASSERT_TRUE(avatar_accessor.WaitForLinearGradientRing(false));

  auto normal_layout = avatar_accessor.GetLayoutAttributes();
  const int normal_size = normal_layout.icon_width;
  // Default state: no subscription.
  // Insets should be standard.
  const gfx::Insets standard_insets = normal_layout.insets;

  // Set AI subscription.
  auto waiter1 = avatar_accessor.CreateUpdateWaiter();
  SetAiSubscriptionTierForProfile(1);
  waiter1->Wait();

  // The gradient ring should be enabled now.
  EXPECT_TRUE(GetAvatarAiDecoration(browser()->GetProfile()).show_decoration);
  ASSERT_TRUE(avatar_accessor.WaitForLinearGradientRing(true));

  auto ring_layout = avatar_accessor.GetLayoutAttributes();
  const int expanded_size = ring_layout.icon_width;
  EXPECT_LT(normal_size, expanded_size);

  gfx::Insets adjusted_insets = ring_layout.insets;

  // Adjusted insets should have smaller top and bottom insets.
  EXPECT_LT(adjusted_insets.top(), standard_insets.top());
  EXPECT_LT(adjusted_insets.bottom(), standard_insets.bottom());
  EXPECT_LT(adjusted_insets.left(), standard_insets.left());
  EXPECT_LT(adjusted_insets.right(), standard_insets.right());

  // Clear subscription.
  auto waiter2 = avatar_accessor.CreateUpdateWaiter();
  SetAiSubscriptionTierForProfile(0);
  waiter2->Wait();

  EXPECT_FALSE(GetAvatarAiDecoration(browser()->GetProfile()).show_decoration);
  ASSERT_TRUE(avatar_accessor.WaitForLinearGradientRing(false));

  auto restored_layout = avatar_accessor.GetLayoutAttributes();
  EXPECT_EQ(restored_layout.icon_width, normal_size);

  gfx::Insets restored_insets = restored_layout.insets;
  EXPECT_EQ(restored_insets, standard_insets);
}

IN_PROC_BROWSER_TEST_P(AvatarToolbarButtonGradientRingBrowserTest,
                       SigninPendingSuppressesGradientRing) {
  AvatarToolbarButtonInterface* avatar_button =
      GetAvatarToolbarButtonInterface(browser());
  ASSERT_TRUE(avatar_button);
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  // Sign in first to have a valid profile for AI subscription.
  SigninWithImageAndClearGreeting(browser(), avatar_button, u"test@gmail.com");

  auto waiter1 = avatar_accessor.CreateUpdateWaiter();
  SimulateSigninPending(/*web_sign_out=*/false);
  waiter1->Wait();

  // Verify we are in Signin Pending state.
  ASSERT_TRUE(
      avatar_accessor.WaitForState(AvatarToolbarButtonState::kSigninPending));
  ASSERT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SIGNIN_PAUSED)));

  auto normal_layout = avatar_accessor.GetLayoutAttributes();
  const gfx::Insets standard_insets = normal_layout.insets;

  // Set AI subscription. This will not trigger the gradient ring because
  // SigninPending suppresses it.
  auto waiter2 = avatar_accessor.CreateUpdateWaiter();
  SetAiSubscriptionTierForProfile(1);
  waiter2->Wait();

  // Verify that the gradient ring is not enabled for the button.
  EXPECT_FALSE(avatar_accessor.GetLayoutAttributes().has_linear_gradient_ring);
  auto current_layout = avatar_accessor.GetLayoutAttributes();
  EXPECT_EQ(normal_layout.icon_width, current_layout.icon_width);

  gfx::Insets current_insets = current_layout.insets;
  EXPECT_EQ(standard_insets, current_insets);
}

// Regression test for crbug.com/533663292
class AvatarToolbarButtonAsyncPromoRaceRegressionTest
    : public AvatarToolbarButtonBrowserTestBase,
      public testing::WithParamInterface<bool> {
 public:
  bool IsWebUIToolbarEnabled() const { return GetParam(); }

  AvatarToolbarButtonAsyncPromoRaceRegressionTest() {
    if (IsWebUIToolbarEnabled()) {
      scoped_feature_list_.InitWithFeatures(
          {features::kInitialWebUI, features::kWebUIAvatarButton}, {});
    } else {
      scoped_feature_list_.InitWithFeatures({}, {features::kWebUIAvatarButton});
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_WITH_SIGNED_IN_FROM_PRE(IN_PROC_BROWSER_TEST_P,
                             AvatarToolbarButtonAsyncPromoRaceRegressionTest,
                             CrashOnPromoStateCollapseRegressionTest) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());

  // Wait for the identity name to show up and then clear it, since its higher
  // priority prevents the promo from displaying and making the test timeout.
  ASSERT_TRUE(avatar_accessor.WaitForTextNotEqual(std::u16string()));
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  avatar->ClearActiveStateForTesting();
  ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  // Specifically enable BatchUploadPromo conditions and disable
  // HistorySyncPromo
  SetHistoryAndTabsSyncingPreference(true);
  batch_upload_test_helper().SetLocalDataDescriptionForAllAvailableTypes();
  batch_upload_test_helper().SetReturnDescriptionOnRequest(true);

  // Manually set some delay to be sure tests don't timeout/fail from instant
  // collapse
  SetInfiniteAvatarDelay(AvatarDelayType::kPromo);

  // Trigger both fetches.
  avatar->ForceShowingPromoForTesting();
  avatar->ForceShowingPromoForTesting();

  // The first request will be implicitly cancelled by the second request
  // starting. We fire it, and it should silently drop. (In the buggy code, it
  // would be processed and start the promo).
  batch_upload_test_helper().FireReturnDescriptionRequest();

  // Fire second request, it resolves to NO promo.
  // In the buggy code, this would collapse the underlying state but leaves the
  // UI showing the promo, leading to a crash on click.
  // With the fix, the UI never showed a promo so it's a no-op.
  batch_upload_test_helper().ClearReturnDescriptions();
  batch_upload_test_helper().FireReturnDescriptionRequest();

  // Click the button to trigger a crash in the original code.
  avatar_accessor.Click();
}

// Regression test for crbug.com/532899594.
// Tests the scenario where a Batch Upload promo is showing in the avatar button
// with its auto-collapse timer running. While the promo is displayed, local
// on-device data is cleared (e.g. uploaded via settings or deleted by the user
// from chrome://bookmarks), triggering an asynchronous promo recomputation.
// When the async computation returns `std::nullopt`, the promo collapses back
// to `kNormal`. This verifies that the promo timer is stopped properly before
// returning to `kNormal`.
// TODO(crbug.com/331746545): Check flaky test issue on Windows.
#if !BUILDFLAG(IS_WIN)
TEST_WITH_SIGNED_IN_FROM_PRE(
    IN_PROC_BROWSER_TEST_P,
    AvatarToolbarButtonAsyncPromoRaceRegressionTest,
    PromoShowingAsyncPromoResultResolvesToNoPromoRegressionTest) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());

  // Wait for the identity name to show up and then clear it.
  ASSERT_TRUE(avatar_accessor.WaitForTextNotEqual(std::u16string()));
  AvatarToolbarButtonInterface* avatar =
      GetAvatarToolbarButtonInterface(browser());
  avatar->ClearActiveStateForTesting();
  ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  // Specifically enable BatchUploadPromo conditions and disable
  // HistorySyncPromo.
  SetHistoryAndTabsSyncingPreference(true);
  batch_upload_test_helper().SetLocalDataDescriptionForAllAvailableTypes();
  batch_upload_test_helper().SetReturnDescriptionOnRequest(true);

  // Set infinite promo delay so the collapse timer is actively running.
  SetInfiniteAvatarDelay(AvatarDelayType::kPromo);

  // Trigger promo fetch.
  avatar->ForceShowingPromoForTesting();
  batch_upload_test_helper().FireReturnDescriptionRequest();

  // The BatchUpload promo should now be showing and the collapse timer is
  // running.
  ASSERT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_BATCH_UPLOAD_PROMO)));

  // Now clear local data and trigger validation recomputation.
  batch_upload_test_helper().ClearReturnDescriptions();
  GetTestSyncService()->FireStateChanged();
  batch_upload_test_helper().FireReturnDescriptionRequest();

  // The promo should collapse to normal without triggering invariant failures.
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}
#endif  // !BUILDFLAG(IS_WIN)

INSTANTIATE_TEST_SUITE_P(All,
                         AvatarToolbarButtonGradientRingBrowserTest,
                         testing::Bool());
INSTANTIATE_TEST_SUITE_P(All,
                         AvatarToolbarButtonAsyncPromoRaceRegressionTest,
                         testing::Bool());
INSTANTIATE_TEST_SUITE_P(All,
                         AvatarToolbarButtonWithSyncBrowserTest,
                         testing::Bool());

#endif  // !BUILDFLAG(IS_CHROMEOS)

INSTANTIATE_TEST_SUITE_P(All, AvatarToolbarButtonBrowserTest, testing::Bool());
INSTANTIATE_TEST_SUITE_P(All,
                         AvatarToolbarButtonWebAppBrowserTest,
                         testing::Bool());
INSTANTIATE_TEST_SUITE_P(All,
                         AvatarToolbarButtonEnterpriseIsolatedBrowserTest,
                         testing::Bool());
