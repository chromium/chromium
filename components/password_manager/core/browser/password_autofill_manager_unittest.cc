// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_autofill_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/rtl.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/with_feature_override.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver_factory.h"
#include "components/autofill/core/browser/integrators/identity_credential/mock_identity_credential_delegate.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/autofill/core/browser/suggestions/suggestion_test_helpers.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/ui/autofill_suggestion_delegate.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom.h"
#include "components/autofill/core/common/password_form_fill_data.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/favicon/core/favicon_service.h"
#include "components/favicon/core/test/mock_favicon_service.h"
#include "components/favicon_base/favicon_callback.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/mock_password_feature_manager.h"
#include "components/password_manager/core/browser/mock_password_manager.h"
#include "components/password_manager/core/browser/mock_password_suggestion_flow.h"
#include "components/password_manager/core/browser/mock_webauthn_credentials_delegate.h"
#include "components/password_manager/core/browser/passkey_credential.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager.h"
#include "components/password_manager/core/browser/password_manager_constants.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_manual_fallback_flow.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/password_suggestion_generator.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "components/password_manager/core/browser/webauthn_credentials_delegate.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync/test/test_sync_user_settings.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/ukm/test_ukm_recorder.h"
#include "device/fido/public/features.h"
#include "manage_passwords_referrer.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/webauthn/android/cred_man_support.h"
#include "components/webauthn/android/webauthn_cred_man_delegate.h"
#endif

namespace password_manager {

namespace {

using ::autofill::AutofillClient;
using ::autofill::FillingProduct;
using ::autofill::MockIdentityCredentialDelegate;
using ::autofill::Suggestion;
using ::autofill::SuggestionAdditionalLabelsContains;
using ::autofill::SuggestionVectorIconsAre;
using ::autofill::SuggestionVectorIdsAre;
using ::autofill::SuggestionVectorMainTextsAre;
using ::autofill::password_generation::PasswordGenerationType;
using ::base::test::RunOnceCallback;
using ::favicon_base::FaviconImageCallback;
using ::gfx::test::AreImagesEqual;
using ::testing::_;
using ::testing::AllOf;
using ::testing::DoAll;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::SaveArg;
using ::testing::SizeIs;
using ::testing::Unused;

using ReauthSucceeded = PasswordManagerClient::ReauthSucceeded;
using SuggestionPosition =
    autofill::AutofillSuggestionDelegate::SuggestionMetadata;
using UkmEntry = ukm::builders::PageWithPassword;

// The name of the username/password element in the form.
const char16_t kInvalidUsername[] = u"no-username";
const char16_t kAliceUsername[] = u"alice";
const char16_t kAlicePassword[] = u"password";
const char16_t kAliceBackupPassword[] = u"backup_password";
const char16_t kAliceAccountStoredPassword[] = u"account-stored-password";

constexpr char kMainFrameUrl[] = "https://example.com/";
constexpr char kDropdownSelectedHistogram[] =
    "PasswordManager.PasswordDropdownItemSelected";
constexpr char kDropdownShownHistogram[] =
    "PasswordManager.PasswordDropdownShown";

// Fields for PasskeyCredentials.
const std::vector<uint8_t> kPasskeyId = {1, 2, 3, 4};
constexpr char kPasskeyNameUtf8[] = "nadeshiko@example.com";
const std::u16string kPasskeyName = u"nadeshiko@example.com";

constexpr auto kDefaultTriggerSource =
    autofill::AutofillSuggestionTriggerSource::kFormControlElementClicked;

const gfx::Image kTestFavicon = gfx::test::CreateImage(16, 16);

const Suggestion::Text kSeparatorEntry(u"", Suggestion::Text::IsPrimary(false));

constexpr autofill::FieldRendererId kElementId;

const autofill::TriggeringField kTriggeringField(
    {.frame_token = autofill::LocalFrameToken(), .renderer_id = kElementId},
    kDefaultTriggerSource,
    base::i18n::RIGHT_TO_LEFT,
    std::u16string(),
    /*show_webauthn_credentials=*/false,
    /*show_identity_credentials=*/false,
    gfx::RectF());

const std::string& GetPasskeyIdBase64() {
  static const base::NoDestructor<std::string> s(
      base::Base64Encode(kPasskeyId));
  return *s;
}

class MockPasswordManagerDriver : public StubPasswordManagerDriver {
 public:
  MOCK_METHOD(void,
              FillSuggestion,
              (const std::u16string&,
               const PasswordString&,
               base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(void,
              PreviewSuggestion,
              (const std::u16string&, const std::u16string&),
              (override));
  MOCK_METHOD(
      void,
      SetSuggestionAvailability,
      (autofill::FieldRendererId element_id,
       autofill::mojom::AutofillSuggestionAvailability suggestion_availability),
      (override));
  MOCK_METHOD(PasswordManager*, GetPasswordManager, (), (override));
  MOCK_METHOD(autofill::AutofillDriver*,
              GetAutofillDriver,
              (),
              (const, override));
  MOCK_METHOD(bool, CanShowAutofillUi, (), (const, override));
  MOCK_METHOD(bool, HasValidURL, (bool), (override));
  MOCK_METHOD(bool, IsRenderFrameHostSupported, (), (override));
};

class TestPasswordManagerClient : public StubPasswordManagerClient {
 public:
  TestPasswordManagerClient() : main_frame_url_(kMainFrameUrl) {}

  MockPasswordManagerDriver* mock_driver() { return &driver_; }
  const GURL& GetLastCommittedURL() const override { return main_frame_url_; }

  const MockPasswordFeatureManager* GetPasswordFeatureManager() const override {
    return feature_manager_.get();
  }

  MockPasswordFeatureManager* GetPasswordFeatureManager() {
    return feature_manager_.get();
  }

  signin::IdentityManager* GetIdentityManager() override {
    return identity_test_env_.identity_manager();
  }

  const signin::IdentityManager* GetIdentityManager() const override {
    return identity_test_env_.identity_manager();
  }

  const syncer::SyncService* GetSyncService() const override {
    return &test_sync_service_;
  }

  syncer::TestSyncService* test_sync_service() { return &test_sync_service_; }

  signin::IdentityTestEnvironment& identity_test_env() {
    return identity_test_env_;
  }

  using PasswordManagerClient::GetPasswordManager;
  MOCK_METHOD(const PasswordManagerInterface*,
              GetPasswordManager,
              (),
              (const, override));
  MOCK_METHOD(bool, IsFillingEnabled, (const url::Origin&), (const, override));
  MOCK_METHOD(void, GeneratePassword, (PasswordGenerationType), (override));
  MOCK_METHOD(void,
              StartTrustedVaultKeyRetrieval,
              (trusted_vault::TrustedVaultUserActionTriggerForUMA),
              (override));
  MOCK_METHOD(favicon::FaviconService*, GetFaviconService, (), (override));
  MOCK_METHOD(void,
              NavigateToManagePasswordsPage,
              (ManagePasswordsReferrer),
              (override));
  MOCK_METHOD(WebAuthnCredentialsDelegate*,
              GetWebAuthnCredentialsDelegateForDriver,
              (PasswordManagerDriver*),
              (override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthenticator>,
              GetDeviceAuthenticator,
              (),
              (override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequired,
              (device_reauth::DeviceAuthAvailabilityChecker*),
              (override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequiredLegacy,
              (device_reauth::DeviceAuthenticator*),
              (override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>,
              GetDeviceAuthAvailabilityChecker,
              (),
              (override));
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(
      std::unique_ptr<
          password_manager::PasswordCrossDomainConfirmationPopupController>,
      ShowCrossDomainConfirmationPopup,
      (const gfx::RectF& element_bounds,
       base::i18n::TextDirection text_direction,
       const GURL& domain,
       const std::u16string& password_hostname,
       bool show_warning_text,
       base::OnceClosure confirmation_callback),
      (override));
#endif
#if !BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(bool, IsActorTaskActive, (), (const, override));
#endif  // !BUILDFLAG(IS_ANDROID)

 private:
  NiceMock<MockPasswordManagerDriver> driver_;
  signin::IdentityTestEnvironment identity_test_env_;
  syncer::TestSyncService test_sync_service_;
  std::unique_ptr<MockPasswordFeatureManager> feature_manager_{
      new NiceMock<MockPasswordFeatureManager>};
  GURL main_frame_url_;
};

class MockAutofillClient : public autofill::TestAutofillClient {
 public:
  MockAutofillClient() = default;
  MOCK_METHOD(AutofillClient::SuggestionUiSessionId,
              ShowAutofillSuggestions,
              (const AutofillClient::PopupOpenArgs& open_args,
               base::WeakPtr<autofill::AutofillSuggestionDelegate> delegate),
              (override));
  MOCK_METHOD(void,
              UpdateAutofillSuggestions,
              (const std::vector<Suggestion>&,
               FillingProduct,
               autofill::AutofillSuggestionTriggerSource,
               autofill::AutofillSuggestionsIgnoreFocusLoss),
              (override));
  MOCK_METHOD(void,
              HideSuggestions,
              (autofill::SuggestionHidingReason,
               std::optional<autofill::FillingProduct>),
              (override));

  base::span<const Suggestion> GetAutofillSuggestions() const override {
    return autofill_suggestions_;
  }
  void set_autofill_suggestions(std::vector<Suggestion> suggestions) {
    autofill_suggestions_ = std::move(suggestions);
  }

  void CreateTestSuggestions(
      std::optional<size_t> loading_index = std::nullopt) {
    autofill_suggestions_.clear();
    autofill_suggestions_.emplace_back(
        /*value=*/u"User1", /*label=*/u"PW1",
        /*icon=*/Suggestion::Icon::kNoIcon,
        /*type=*/autofill::SuggestionType::kPasswordEntry);
    autofill_suggestions_.emplace_back(
        /*value=*/u"Show all pwds", /*label=*/u"",
        /*icon=*/Suggestion::Icon::kNoIcon,
        /*type=*/
        autofill::SuggestionType::kAllSavedPasswordsEntry);
    if (loading_index) {
      autofill_suggestions_[*loading_index].is_loading =
          Suggestion::IsLoading(true);
    }
  }

 private:
  std::vector<Suggestion> autofill_suggestions_;
};

// Copies the first parameter into `open_args` and calls
// TestAutofillClient::ShowAutofillSuggestions().
testing::Action<AutofillClient::SuggestionUiSessionId(
    const AutofillClient::PopupOpenArgs&,
    base::WeakPtr<autofill::AutofillSuggestionDelegate>)>
SavePopupOpenArgsAndShowSuggestions(
    autofill::TestAutofillClient& autofill_client,
    AutofillClient::PopupOpenArgs& open_args) {
  return [&](const AutofillClient::PopupOpenArgs& args,
             base::WeakPtr<autofill::AutofillSuggestionDelegate> delegate)
             -> AutofillClient::SuggestionUiSessionId {
    open_args = args;
    return autofill_client.TestAutofillClient::ShowAutofillSuggestions(
        args, delegate);
  };
}

base::CancelableTaskTracker::TaskId
RespondWithTestIcon(Unused, FaviconImageCallback callback, Unused) {
  favicon_base::FaviconImageResult image_result;
  image_result.image = kTestFavicon;
  std::move(callback).Run(image_result);
  return 1;
}

class PasswordAutofillManagerTest : public testing::Test {
 protected:
  PasswordAutofillManagerTest()
      : test_username_(kAliceUsername),
        test_password_(kAlicePassword),
        backup_password_(kAliceBackupPassword) {}

  void SetUp() override {
    // Add a preferred login.
    fill_data_.preferred_login.username_value = test_username_;
    fill_data_.preferred_login.password_value = test_password_;
  }

  void InitializePasswordAutofillManager(TestPasswordManagerClient* client,
                                         MockAutofillClient* autofill_client) {
    password_autofill_manager_ = std::make_unique<PasswordAutofillManager>(
        client->mock_driver(), autofill_client, client);
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
    password_autofill_manager_->SetManualFallbackFlowForTest(
        std::make_unique<NiceMock<MockPasswordSuggestionFlow>>());
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
    favicon::MockFaviconService favicon_service;
    EXPECT_CALL(*client, GetFaviconService())
        .WillOnce(Return(&favicon_service));
    EXPECT_CALL(favicon_service,
                GetFaviconImageForPageURL(fill_data_.url, _, _))
        .WillOnce(RespondWithTestIcon);
    password_autofill_manager_->OnAddPasswordFillData(fill_data_);
    testing::Mock::VerifyAndClearExpectations(client);
    // Suppress the warnings in the tests.
    EXPECT_CALL(*client, GetFaviconService()).WillRepeatedly(Return(nullptr));
    ON_CALL(*client, IsFillingEnabled).WillByDefault(Return(true));

    webauthn_credentials_delegate_ =
        std::make_unique<MockWebAuthnCredentialsDelegate>();

    ON_CALL(*client, GetWebAuthnCredentialsDelegateForDriver)
        .WillByDefault(Return(webauthn_credentials_delegate_.get()));
    ON_CALL(*webauthn_credentials_delegate_, HasPendingPasskeySelection)
        .WillByDefault(Return(false));

    ON_CALL(*client->mock_driver(), CanShowAutofillUi)
        .WillByDefault(Return(true));
    ON_CALL(*client->mock_driver(), HasValidURL).WillByDefault(Return(true));
    ON_CALL(*client->mock_driver(), IsRenderFrameHostSupported)
        .WillByDefault(Return(true));
#if !BUILDFLAG(IS_ANDROID)
    ON_CALL(*client, IsActorTaskActive).WillByDefault(Return(false));
#endif  //! BUILDFLAG(IS_ANDROID)
  }

  autofill::PasswordFormFillData CreateTestFormFillData() {
    autofill::PasswordFormFillData data;
    data.preferred_login.username_value = test_username_;
    data.preferred_login.password_value = test_password_;
    data.preferred_login.realm = "http://foo.com/";
    return data;
  }

  std::u16string GetManagePasswordsTitle() {
    return l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_MANAGE_PASSWORDS);
  }

  void ExpectAndAllowAuthentication(
      device_reauth::MockDeviceAuthenticator* authenticator) {
    // Allow authentication.
    ON_CALL(*authenticator, CanAuthenticateWithBiometrics)
        .WillByDefault(Return(true));
    EXPECT_CALL(*authenticator, AuthenticateWithMessage);
  }

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  MockPasswordSuggestionFlow& manual_fallback_flow() {
    return *static_cast<MockPasswordSuggestionFlow*>(
        password_autofill_manager_->manual_fallback_flow());
  }
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

  PasskeyCredential MakeTestPasskeyCredential() {
    return PasskeyCredential(PasskeyCredential::Source::kAndroidPhone,
                             PasskeyCredential::RpId("example.com"),
                             PasskeyCredential::CredentialId(kPasskeyId),
                             PasskeyCredential::UserId(),
                             PasskeyCredential::Username(kPasskeyNameUtf8));
  }

 protected:
  autofill::PasswordFormFillData& fill_data() { return fill_data_; }

  base::test::TaskEnvironment& task_environment() { return task_environment_; }

  std::unique_ptr<PasswordAutofillManager> password_autofill_manager_;

  std::unique_ptr<MockWebAuthnCredentialsDelegate>
      webauthn_credentials_delegate_;

  std::u16string test_username_;
  std::u16string test_password_;
  std::u16string backup_password_;

 private:
  // The AutofillManager of a TestAutofillDriver posts tasks to the thread pool.
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  autofill::test::AutofillUnitTestEnvironment autofill_environment_;

  autofill::PasswordFormFillData fill_data_;
};

TEST_F(PasswordAutofillManagerTest, SuccessfulFillSuggestion) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(test_password_)), _));
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {0}});
}

TEST_F(PasswordAutofillManagerTest, NoFillingOnNavigation) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  EXPECT_CALL(*client.mock_driver(), FillSuggestion).Times(0);
  password_autofill_manager_->DidNavigateFrame();
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {0}});
}

// Tests that a navigation hides the suggestions shown by the manager.
TEST_F(PasswordAutofillManagerTest, NavigationHidesOwnSuggestions) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  password_autofill_manager_->ShowSuggestions(kTriggeringField);

  EXPECT_CALL(autofill_client,
              HideSuggestions(autofill::SuggestionHidingReason::kStaleData,
                              std::optional(FillingProduct::kPassword)));
  password_autofill_manager_->DidNavigateFrame();
}

// Tests that a navigation doesn't hide suggestions that weren't shown by the
// manager, e.g. suggestions shown for another frame.
TEST_F(PasswordAutofillManagerTest, NavigationDoesNotHideOtherSuggestions) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  // Simulate that another delegate replaced the suggestions.
  autofill_client.TestAutofillClient::ShowAutofillSuggestions(
      open_args, /*delegate=*/nullptr);

  EXPECT_CALL(autofill_client, HideSuggestions).Times(0);
  password_autofill_manager_->DidNavigateFrame();
}

// Tests that the fill data that was posted for the previous document (see
// `ContentPasswordManagerDriver::PropagateFillDataOnParsingCompletion()`) is
// dropped on navigation.
TEST_F(PasswordAutofillManagerTest, NavigationDropsPendingFillData) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client, /*autofill_client=*/nullptr);

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&PasswordAutofillManager::OnAddPasswordFillData,
                     password_autofill_manager_->GetWeakPtr(), fill_data()));
  password_autofill_manager_->DidNavigateFrame();
  // Tasks run in posting order, so the task above is processed before the run
  // loop quits.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_FALSE(
      password_autofill_manager_->PreviewSuggestionForTest(test_username_));
}

TEST_F(PasswordAutofillManagerTest, PreviewSuggestion) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client, nullptr);

  EXPECT_CALL(
      *client.mock_driver(),
      PreviewSuggestion(test_username_, std::u16string(kPasswordPreviewMask)));
  EXPECT_TRUE(
      password_autofill_manager_->PreviewSuggestionForTest(test_username_));
  testing::Mock::VerifyAndClearExpectations(client.mock_driver());

  EXPECT_CALL(*client.mock_driver(), PreviewSuggestion(_, _)).Times(0);
  EXPECT_FALSE(
      password_autofill_manager_->PreviewSuggestionForTest(kInvalidUsername));

  password_autofill_manager_->DidNavigateFrame();
  EXPECT_FALSE(
      password_autofill_manager_->PreviewSuggestionForTest(test_username_));
}

TEST_F(PasswordAutofillManagerTest, PreviewSuggestionUsesFixedLengthMask) {
  fill_data().preferred_login.password_value = u"thirteenchars";
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client, nullptr);
  const Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      autofill::SuggestionType::kPasswordEntry, test_username_);

  EXPECT_CALL(
      *client.mock_driver(),
      PreviewSuggestion(test_username_, std::u16string(kPasswordPreviewMask)));

  password_autofill_manager_->DidSelectSuggestion(suggestion);
}

TEST_F(PasswordAutofillManagerTest, DoNotPreviewGroupedSuggestion) {
  fill_data().preferred_login.is_grouped_affiliation = true;
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client, nullptr);

  // Grouped suggestions should not be previewed to avoid leaking data to the
  // renderer without user confirmation.
  EXPECT_CALL(*client.mock_driver(), PreviewSuggestion).Times(0);
  EXPECT_FALSE(
      password_autofill_manager_->PreviewSuggestionForTest(test_username_));
}

// Test that the popup is marked as visible after receiving password
// suggestions.
TEST_F(PasswordAutofillManagerTest, ExternalDelegatePasswordSuggestions) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // Load filling and favicon data.
  autofill::PasswordFormFillData data = CreateTestFormFillData();
  data.preferred_login.uses_account_store = false;
  favicon::MockFaviconService favicon_service;
  EXPECT_CALL(client, GetFaviconService()).WillOnce(Return(&favicon_service));
  EXPECT_CALL(favicon_service, GetFaviconImageForPageURL(data.url, _, _))
      .WillOnce(RespondWithTestIcon);
  password_autofill_manager_->OnAddPasswordFillData(data);

  // Show the popup and verify the suggestions.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  ASSERT_GE(open_args.suggestions.size(), 1u);
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
  EXPECT_TRUE(
      std::holds_alternative<gfx::Image>(open_args.suggestions[0].custom_icon));
  EXPECT_TRUE(
      AreImagesEqual(std::get<gfx::Image>(open_args.suggestions[0].custom_icon),
                     kTestFavicon));

  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(test_password_)), _));
  // Accepting a suggestion should trigger a call to hide the popup.
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)));
  base::HistogramTester histograms;

  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {1}});

  histograms.ExpectUniqueSample(
      kDropdownSelectedHistogram,
      metrics_util::PasswordDropdownSelectedOption::kPassword, 1);
}

// Test that suggestions are filled correctly if account-stored and local
// suggestion have duplicates.
TEST_F(PasswordAutofillManagerTest,
       ExternalDelegateAccountStorePasswordSuggestions) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // Load filling data and account-stored duplicate with a different password.
  autofill::PasswordFormFillData data = CreateTestFormFillData();
  autofill::PasswordAndMetadata duplicate;
  duplicate.password_value = kAliceAccountStoredPassword;
  duplicate.realm = data.preferred_login.realm;
  duplicate.uses_account_store = true;
  duplicate.username_value = data.preferred_login.username_value;
  data.additional_logins.push_back(duplicate);
  favicon::MockFaviconService favicon_service;
  EXPECT_CALL(client, GetFaviconService()).WillOnce(Return(&favicon_service));
  EXPECT_CALL(favicon_service, GetFaviconImageForPageURL(data.url, _, _))
      .WillOnce(RespondWithTestIcon);
  password_autofill_manager_->OnAddPasswordFillData(data);

  // Show the popup and verify local and account-stored suggestion coexist.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  ASSERT_GE(open_args.suggestions.size(), 2u);
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kAccountStoragePasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
  EXPECT_TRUE(
      std::holds_alternative<gfx::Image>(open_args.suggestions[0].custom_icon));
  EXPECT_TRUE(
      AreImagesEqual(std::get<gfx::Image>(open_args.suggestions[0].custom_icon),
                     kTestFavicon));
  EXPECT_TRUE(
      std::holds_alternative<gfx::Image>(open_args.suggestions[1].custom_icon));
  EXPECT_TRUE(
      AreImagesEqual(std::get<gfx::Image>(open_args.suggestions[1].custom_icon),
                     kTestFavicon));

  // When selecting the account-stored credential, make sure the filled
  // password belongs to the selected credential (and not to the first match).
  EXPECT_CALL(*client.mock_driver(),
              FillSuggestion(
                  test_username_,
                  PasswordString(std::u16string(duplicate.password_value)), _));
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)));

  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kAccountStoragePasswordEntry,
          test_username_),
      SuggestionPosition{.multi_index = {0}});
}

// Test that `ShowSuggestions` correctly matches the given FormFieldData to the
// known PasswordFormFillData, and extracts the right suggestions.
TEST_F(PasswordAutofillManagerTest, ExtractSuggestions) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  autofill::PasswordFormFillData data = CreateTestFormFillData();

  autofill::PasswordAndMetadata additional;
  additional.realm = "https://foobarrealm.org";
  additional.username_value = u"John Foo";
  data.additional_logins.push_back(additional);

  autofill::PasswordAndMetadata additional1;
  additional1.realm = "https://foobarrealm.org";
  additional1.username_value = u"Kohn Foo";
  data.additional_logins.push_back(std::move(additional1));

  autofill::PasswordAndMetadata additional2;
  additional2.realm = "https://foobarrealm.org";
  additional2.username_value = u"Gohn Foo";
  data.additional_logins.push_back(std::move(additional2));

  password_autofill_manager_->OnAddPasswordFillData(data);

  // First, simulate displaying suggestions matching an empty prefix. Also
  // verify that both the values and labels are filled correctly. The 'value'
  // should be the user name; the 'label' should be the realm.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  autofill::TriggeringField field = kTriggeringField;
  password_autofill_manager_->ShowSuggestions(field);
  EXPECT_THAT(
      open_args.suggestions,
      SuggestionVectorMainTextsAre(
          Suggestion::Text(test_username_, Suggestion::Text::IsPrimary(true)),
          Suggestion::Text(u"Gohn Foo", Suggestion::Text::IsPrimary(true)),
          Suggestion::Text(u"John Foo", Suggestion::Text::IsPrimary(true)),
          Suggestion::Text(u"Kohn Foo", Suggestion::Text::IsPrimary(true)),
          kSeparatorEntry,
          Suggestion::Text(GetManagePasswordsTitle(),
                           Suggestion::Text::IsPrimary(true))));
  EXPECT_THAT(open_args.suggestions,
              SuggestionAdditionalLabelsContains(u"foo.com"));
  EXPECT_THAT(open_args.suggestions,
              SuggestionAdditionalLabelsContains(u"foobarrealm.org"));

  // Now simulate displaying suggestions matching "John".
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  field.typed_username = u"John";
  password_autofill_manager_->ShowSuggestions(field);
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorMainTextsAre(
                  Suggestion::Text(additional.username_value,
                                   Suggestion::Text::IsPrimary(true)),
                  kSeparatorEntry,
                  Suggestion::Text(GetManagePasswordsTitle(),
                                   Suggestion::Text::IsPrimary(true))));

  // Finally, simulate displaying all suggestions, without any prefix matching.
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  field.typed_username = u"";
  password_autofill_manager_->ShowSuggestions(field);
  EXPECT_THAT(
      open_args.suggestions,
      SuggestionVectorMainTextsAre(
          Suggestion::Text(test_username_, Suggestion::Text::IsPrimary(true)),
          Suggestion::Text(u"Gohn Foo", Suggestion::Text::IsPrimary(true)),
          Suggestion::Text(u"John Foo", Suggestion::Text::IsPrimary(true)),
          Suggestion::Text(u"Kohn Foo", Suggestion::Text::IsPrimary(true)),
          kSeparatorEntry,
          Suggestion::Text(GetManagePasswordsTitle(),
                           Suggestion::Text::IsPrimary(true))));
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Test that `ShowSuggestions` correctly matches the given FormFieldData to the
// known PasswordFormFillData, and extracts the right suggestions in
// SigninPending state.
TEST_F(PasswordAutofillManagerTest, ExtractSuggestionsInSigninPending) {
  base::HistogramTester histogram_tester;
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // Signing and simulating SigninPending state.
  signin::MakePrimaryAccountAvailable(client.GetIdentityManager(),
                                      "test@gmail.com",
                                      signin::ConsentLevel::kSignin);
  signin::SetInvalidRefreshTokenForPrimaryAccount(client.GetIdentityManager());

  autofill::PasswordFormFillData data = CreateTestFormFillData();

  autofill::PasswordAndMetadata additional;
  additional.realm = "https://foobarrealm.org";
  additional.username_value = u"John Foo";
  data.additional_logins.push_back(additional);

  autofill::PasswordAndMetadata additional1;
  additional1.realm = "https://foobarrealm.org";
  additional1.username_value = u"Kohn Foo";
  data.additional_logins.push_back(std::move(additional1));

  password_autofill_manager_->OnAddPasswordFillData(data);

  // First, simulate displaying suggestions matching an empty prefix. Also
  // verify that both the values and labels are filled correctly. The 'value'
  // should be the user name; the 'label' should be the realm.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  autofill::TriggeringField field = kTriggeringField;
  password_autofill_manager_->ShowSuggestions(field);
  EXPECT_THAT(
      open_args.suggestions,
      SuggestionVectorMainTextsAre(
          Suggestion::Text(test_username_, Suggestion::Text::IsPrimary(true)),
          Suggestion::Text(u"John Foo", Suggestion::Text::IsPrimary(true)),
          Suggestion::Text(u"Kohn Foo", Suggestion::Text::IsPrimary(true)),
          kSeparatorEntry,
          Suggestion::Text(
              l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_PENDING_STATE),
              Suggestion::Text::IsPrimary(true)),
          kSeparatorEntry,
          Suggestion::Text(GetManagePasswordsTitle(),
                           Suggestion::Text::IsPrimary(true))));
  EXPECT_THAT(open_args.suggestions,
              SuggestionAdditionalLabelsContains(u"foo.com"));
  EXPECT_THAT(open_args.suggestions,
              SuggestionAdditionalLabelsContains(u"foobarrealm.org"));
  histogram_tester.ExpectUniqueSample(
      "Signin.SigninPending.Offered",
      signin_metrics::AccessPoint::kAutofillDropdown, 1);

  // Now simulate displaying suggestions matching "John".
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  field.typed_username = u"John";
  password_autofill_manager_->ShowSuggestions(field);
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorMainTextsAre(
                  Suggestion::Text(additional.username_value,
                                   Suggestion::Text::IsPrimary(true)),
                  kSeparatorEntry,
                  Suggestion::Text(l10n_util::GetStringUTF16(
                                       IDS_PASSWORD_MANAGER_PENDING_STATE),
                                   Suggestion::Text::IsPrimary(true)),
                  kSeparatorEntry,
                  Suggestion::Text(GetManagePasswordsTitle(),
                                   Suggestion::Text::IsPrimary(true))));
  // This value should still be recorded only once, despite opening the
  // suggestions a second time, since it was already present in the last
  // suggestions.
  histogram_tester.ExpectUniqueSample(
      "Signin.SigninPending.Offered",
      signin_metrics::AccessPoint::kAutofillDropdown, 1);

  // Resolve the pending state.
  signin::SetRefreshTokenForPrimaryAccount(client.GetIdentityManager());

  // Finally, simulate displaying all suggestions, without any prefix matching.
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  field.typed_username = u"";
  password_autofill_manager_->ShowSuggestions(field);
  EXPECT_THAT(
      open_args.suggestions,
      SuggestionVectorMainTextsAre(
          Suggestion::Text(test_username_, Suggestion::Text::IsPrimary(true)),
          Suggestion::Text(u"John Foo", Suggestion::Text::IsPrimary(true)),
          Suggestion::Text(u"Kohn Foo", Suggestion::Text::IsPrimary(true)),
          kSeparatorEntry,
          Suggestion::Text(GetManagePasswordsTitle(),
                           Suggestion::Text::IsPrimary(true))));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// Verify that, for Android application credentials, the prettified realms of
// applications are displayed as the labels of suggestions on the UI (for
// matches of all levels of preferredness).
TEST_F(PasswordAutofillManagerTest, PrettifiedAndroidRealmsAreShownAsLabels) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  autofill::PasswordFormFillData data;
  data.preferred_login.username_value = test_username_;
  data.preferred_login.realm = "android://hash@com.example1.android/";

  autofill::PasswordAndMetadata additional;
  additional.realm = "android://hash@com.example2.android/";
  additional.username_value = u"John Foo";
  data.additional_logins.push_back(std::move(additional));

  password_autofill_manager_->OnAddPasswordFillData(data);

  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  EXPECT_THAT(open_args.suggestions, SuggestionAdditionalLabelsContains(
                                         u"android://com.example2.android/"));
  EXPECT_THAT(open_args.suggestions, SuggestionAdditionalLabelsContains(
                                         u"android://com.example1.android/"));
  EXPECT_EQ(open_args.trigger_source,
            autofill::AutofillSuggestionTriggerSource::kPasswordManager);
}

TEST_F(PasswordAutofillManagerTest, FillSuggestionPasswordField) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  autofill::PasswordFormFillData data = CreateTestFormFillData();

  autofill::PasswordAndMetadata additional;
  additional.realm = "https://foobarrealm.org";
  additional.username_value = u"John Foo";
  data.additional_logins.push_back(std::move(additional));

  password_autofill_manager_->OnAddPasswordFillData(data);

  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  autofill::TriggeringField field = kTriggeringField;
  field.typed_username = test_username_;
  password_autofill_manager_->ShowSuggestions(field);
  EXPECT_THAT(
      open_args.suggestions,
      SuggestionVectorMainTextsAre(
          Suggestion::Text(test_username_, Suggestion::Text::IsPrimary(true)),
          kSeparatorEntry,
          Suggestion::Text(GetManagePasswordsTitle(),
                           Suggestion::Text::IsPrimary(true))));
  EXPECT_EQ(open_args.trigger_source,
            autofill::AutofillSuggestionTriggerSource::kPasswordManager);
}

TEST_F(PasswordAutofillManagerTest, PreviewAndFillEmptyUsernameSuggestion) {
  // Initialize PasswordAutofillManager with credentials without username.
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  fill_data().preferred_login.username_value.clear();
  InitializePasswordAutofillManager(&client, &autofill_client);

  std::u16string no_username_string =
      l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_EMPTY_LOGIN);

  // Simulate that the user clicks on a username field.
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions);
  password_autofill_manager_->ShowSuggestions(kTriggeringField);

  // Check that preview of the empty username works.
  EXPECT_CALL(*client.mock_driver(),
              PreviewSuggestion(std::u16string(),
                                std::u16string(kPasswordPreviewMask)));
  const Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      autofill::SuggestionType::kPasswordEntry, no_username_string);
  password_autofill_manager_->DidSelectSuggestion(suggestion);
  testing::Mock::VerifyAndClearExpectations(client.mock_driver());

  // Check that fill of the empty username works.
  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(std::u16string(),
                     PasswordString(std::u16string(test_password_)), _));
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)));

  password_autofill_manager_->DidAcceptSuggestion(
      suggestion, SuggestionPosition{.multi_index = {0}});

  testing::Mock::VerifyAndClearExpectations(client.mock_driver());
}

// Tests that the "Manage passwords" suggestion is shown along with the password
// popup.
TEST_F(PasswordAutofillManagerTest, ShowAllPasswordsOptionOnPasswordField) {
  base::HistogramTester histograms;

  NiceMock<MockAutofillClient> autofill_client;
  auto client = std::make_unique<TestPasswordManagerClient>();
  auto manager = std::make_unique<PasswordManager>(client.get());
  InitializePasswordAutofillManager(client.get(), &autofill_client);

  ON_CALL(*(client->mock_driver()), GetPasswordManager())
      .WillByDefault(testing::Return(manager.get()));

  autofill::PasswordFormFillData data = CreateTestFormFillData();

  password_autofill_manager_->OnAddPasswordFillData(data);

  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  histograms.ExpectUniqueSample(kDropdownShownHistogram,
                                metrics_util::PasswordDropdownState::kStandard,
                                1);
  EXPECT_THAT(
      open_args.suggestions,
      SuggestionVectorMainTextsAre(
          Suggestion::Text(test_username_, Suggestion::Text::IsPrimary(true)),
          kSeparatorEntry,
          Suggestion::Text(GetManagePasswordsTitle(),
                           Suggestion::Text::IsPrimary(true))));

  // Clicking at the "Show all passwords row" should trigger a call to open
  // the Password Manager settings page and hide the popup.
  EXPECT_CALL(*client, NavigateToManagePasswordsPage(
                           ManagePasswordsReferrer::kPasswordDropdown));
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)));

  password_autofill_manager_->DidAcceptSuggestion(
      Suggestion(autofill::SuggestionType::kAllSavedPasswordsEntry),
      SuggestionPosition{.multi_index = {0}});

  histograms.ExpectUniqueSample(
      kDropdownSelectedHistogram,
      metrics_util::PasswordDropdownSelectedOption::kShowAll, 1);
  // Trigger UKM reporting, which happens at destruction time.
  ukm::SourceId expected_source_id = client->GetUkmSourceId();
  // Manually reset the `PasswordAutofillManager`, since it keeps pointers to
  // manager and client.
  password_autofill_manager_.reset();
  manager.reset();
  client.reset();

  const auto& entries =
      autofill_client.GetUkmRecorder()->GetEntriesByName(UkmEntry::kEntryName);
  EXPECT_EQ(1u, entries.size());
  for (const ukm::mojom::UkmEntry* entry : entries) {
    EXPECT_EQ(expected_source_id, entry->source_id);
    ukm::TestUkmRecorder::ExpectEntryMetric(
        entry, UkmEntry::kPageLevelUserActionName,
        static_cast<int64_t>(
            PasswordManagerMetricsRecorder::PageLevelUserAction::
                kShowAllPasswordsWhileSomeAreSuggested));
  }
}

// Tests that the "Manage passwords" fallback shows up in non-password
// fields of login forms.
TEST_F(PasswordAutofillManagerTest, ShowAllPasswordsOptionOnNonPasswordField) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  autofill::PasswordFormFillData data = CreateTestFormFillData();

  password_autofill_manager_->OnAddPasswordFillData(data);

  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  autofill::TriggeringField field = kTriggeringField;
  field.typed_username = test_username_;
  password_autofill_manager_->ShowSuggestions(field);
  EXPECT_THAT(
      open_args.suggestions,
      SuggestionVectorMainTextsAre(
          Suggestion::Text(test_username_, Suggestion::Text::IsPrimary(true)),
          kSeparatorEntry,
          Suggestion::Text(GetManagePasswordsTitle(),
                           Suggestion::Text::IsPrimary(true))));
  EXPECT_EQ(open_args.trigger_source,
            autofill::AutofillSuggestionTriggerSource::kPasswordManager);
}

#if !BUILDFLAG(IS_ANDROID)
// Tests that the "Manage passwords" fallback shows up in non-password
// fields of login forms.
TEST_F(PasswordAutofillManagerTest, ActorActiveSuppressesDropdown) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  autofill::PasswordFormFillData data = CreateTestFormFillData();

  password_autofill_manager_->OnAddPasswordFillData(data);

  EXPECT_CALL(client, IsActorTaskActive).WillOnce(Return(true));
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions).Times(0);
  autofill::TriggeringField field = kTriggeringField;
  field.typed_username = test_username_;
  password_autofill_manager_->ShowSuggestions(field);
}
#endif  // !BUILDFLAG(IS_ANDROID)
TEST_F(PasswordAutofillManagerTest,
       MaybeShowPasswordSuggestionsWithGenerationNoCredentials) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  password_autofill_manager_ = std::make_unique<PasswordAutofillManager>(
      client.mock_driver(), &autofill_client, &client);

  EXPECT_CALL(autofill_client, ShowAutofillSuggestions).Times(0);
  gfx::RectF element_bounds;
  EXPECT_FALSE(
      password_autofill_manager_->MaybeShowPasswordSuggestionsWithGeneration(
          autofill::test::MakeFieldGlobalId(), element_bounds,
          base::i18n::RIGHT_TO_LEFT,
          /*show_password_suggestions=*/true));
}

TEST_F(PasswordAutofillManagerTest,
       MaybeShowPasswordSuggestionsWithGenerationSomeCredentials) {
  base::HistogramTester histograms;
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  gfx::RectF element_bounds;
  autofill::PasswordFormFillData data = CreateTestFormFillData();

  favicon::MockFaviconService favicon_service;
  EXPECT_CALL(client, GetFaviconService()).WillOnce(Return(&favicon_service));
  EXPECT_CALL(favicon_service, GetFaviconImageForPageURL(data.url, _, _));
  password_autofill_manager_->OnAddPasswordFillData(data);

  // Bring up the drop-down with the generation option.
  std::u16string generation_string =
      l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_GENERATE_PASSWORD);
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  EXPECT_TRUE(
      password_autofill_manager_->MaybeShowPasswordSuggestionsWithGeneration(
          autofill::test::MakeFieldGlobalId(), element_bounds,
          base::i18n::RIGHT_TO_LEFT,
          /*show_password_suggestions=*/true));
  histograms.ExpectUniqueSample(
      kDropdownShownHistogram,
      metrics_util::PasswordDropdownState::kStandardGenerate, 1);
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorIconsAre(
                  Suggestion::Icon::kGlobe, Suggestion::Icon::kKey,
                  Suggestion::Icon::kNoIcon, Suggestion::Icon::kSettings));
  EXPECT_THAT(
      open_args.suggestions,
      SuggestionVectorMainTextsAre(
          Suggestion::Text(test_username_, Suggestion::Text::IsPrimary(true)),
          Suggestion::Text(generation_string,
                           Suggestion::Text::IsPrimary(true)),
          kSeparatorEntry,
          Suggestion::Text(GetManagePasswordsTitle(),
                           Suggestion::Text::IsPrimary(true))));

  // Click "Generate password".
  EXPECT_CALL(client, GeneratePassword(PasswordGenerationType::kAutomatic));
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)));

  password_autofill_manager_->DidAcceptSuggestion(
      Suggestion(autofill::SuggestionType::kGeneratePasswordEntry),
      SuggestionPosition{.multi_index = {1}});

  histograms.ExpectUniqueSample(
      kDropdownSelectedHistogram,
      metrics_util::PasswordDropdownSelectedOption::kGenerate, 1);
}

TEST_F(PasswordAutofillManagerTest,
       MaybeShowPasswordSuggestionsWithOmittedCredentials) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  gfx::RectF element_bounds;
  autofill::PasswordFormFillData data = CreateTestFormFillData();

  favicon::MockFaviconService favicon_service;
  EXPECT_CALL(client, GetFaviconService()).WillOnce(Return(&favicon_service));
  EXPECT_CALL(favicon_service, GetFaviconImageForPageURL(data.url, _, _));
  password_autofill_manager_->OnAddPasswordFillData(data);

  std::u16string generation_string =
      l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_GENERATE_PASSWORD);

  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  EXPECT_TRUE(
      password_autofill_manager_->MaybeShowPasswordSuggestionsWithGeneration(
          autofill::test::MakeFieldGlobalId(), element_bounds,
          base::i18n::RIGHT_TO_LEFT,
          /*show_password_suggestions=*/false));
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorIconsAre(Suggestion::Icon::kKey,
                                       Suggestion::Icon::kNoIcon,
                                       Suggestion::Icon::kSettings));

  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorMainTextsAre(
                  Suggestion::Text(generation_string,
                                   Suggestion::Text::IsPrimary(true)),
                  kSeparatorEntry,
                  Suggestion::Text(GetManagePasswordsTitle(),
                                   Suggestion::Text::IsPrimary(true))));
}

TEST_F(PasswordAutofillManagerTest, DisplayAccountSuggestionsIndicatorIcon) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  autofill::PasswordFormFillData data;
  data.preferred_login.username_value = test_username_;
  data.preferred_login.password_value = u"foobar";
  data.preferred_login.uses_account_store = true;

  password_autofill_manager_->OnAddPasswordFillData(data);

  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  ASSERT_THAT(open_args.suggestions.size(),
              testing::Ge(1u));  // No footer on Android.
  EXPECT_EQ(open_args.trigger_source,
            autofill::AutofillSuggestionTriggerSource::kPasswordManager);
}

class PasswordAutofillManagerReauthTest
    : public base::test::WithFeatureOverride,
      public PasswordAutofillManagerTest {
 public:
  PasswordAutofillManagerReauthTest()
      : base::test::WithFeatureOverride(features::kDeviceReauthRefactor) {}

  bool IsRefactorEnabled() const { return IsParamFeatureEnabled(); }

 protected:
  device_reauth::MockDeviceAuthenticator& StartOngoingBiometricAuth(
      TestPasswordManagerClient& client,
      MockAutofillClient& autofill_client,
      const autofill::PasswordFormFillData& initial_fill_data,
      device_reauth::DeviceAuthenticator::AuthenticateCallback*
          out_auth_callback) {
    auto authenticator =
        std::make_unique<device_reauth::MockDeviceAuthenticator>();
    device_reauth::MockDeviceAuthenticator* authenticator_ptr =
        authenticator.get();

    InitializePasswordAutofillManager(&client, &autofill_client);
    password_autofill_manager_->OnAddPasswordFillData(initial_fill_data);
    password_autofill_manager_->ShowSuggestions(kTriggeringField);

    ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
    ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
        .WillByDefault(Return(true));
    EXPECT_CALL(*authenticator_ptr, AuthenticateWithMessage)
        .WillOnce([out_auth_callback](
                      const std::u16string&,
                      device_reauth::DeviceAuthenticator::AuthenticateCallback
                          callback) {
          if (out_auth_callback) {
            *out_auth_callback = std::move(callback);
          }
        });
    EXPECT_CALL(client, GetDeviceAuthenticator)
        .WillOnce(Return(testing::ByMove(std::move(authenticator))));

    password_autofill_manager_->DidAcceptSuggestion(
        autofill::test::CreateAutofillSuggestion(
            autofill::SuggestionType::kPasswordEntry, test_username_),
        SuggestionPosition{.multi_index = {1}});
    testing::Mock::VerifyAndClearExpectations(authenticator_ptr);
    testing::Mock::VerifyAndClearExpectations(client.mock_driver());
    return *authenticator_ptr;
  }
};

TEST_P(PasswordAutofillManagerReauthTest, FillsSuggestionIfAuthNotAvailable) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();

  InitializePasswordAutofillManager(&client, &autofill_client);

  // Show the popup
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  ASSERT_GE(open_args.suggestions.size(), 1u);
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));

  // Suggestions should always be filled if the authenticator is not available
  // or it cannot be used.
  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(test_password_)), _));

  ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(false));
  ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(false));
  EXPECT_CALL(client, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);

  // Accept the suggestion to start the filing process which tries to
  // reauthenticate the user if possible.
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {1}});
}

TEST_P(PasswordAutofillManagerReauthTest, FillsSuggestionIfAuthSuccessful) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // Show the popup
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  ASSERT_GE(open_args.suggestions.size(), 1u);
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));

  // The suggestion should be filled if the authentication is successful.
  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(test_password_)), _));

  // Accepting a suggestion should trigger a call to hide the popup.
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)));

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();

  // The authenticator exists and is available.
  ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(/*auth_succeeded=*/true));

  EXPECT_CALL(client, GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  // Accept the suggestion to start the filing process which tries to
  // reauthenticate the user if possible.
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {1}});
}

TEST_P(PasswordAutofillManagerReauthTest, DoesntFillSuggestionIfAuthFailed) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();

  InitializePasswordAutofillManager(&client, &autofill_client);

  // Show the popup
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  ASSERT_GE(open_args.suggestions.size(), 1u);
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));

  // The suggestion should not be filled if the authentication fails.
  EXPECT_CALL(*client.mock_driver(),
              FillSuggestion(test_username_,
                             PasswordString(std::u16string(test_password_)), _))
      .Times(0);
  // Accepting a suggestion should trigger a call to hide the popup.
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)));

  // The authenticator exists and is available.
  ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(/*auth_succeeded=*/false));

  EXPECT_CALL(client, GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  // Accept the suggestion to start the filing process which tries to
  // reauthenticate the user if possible.
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {1}});
}

// Tests that if the originating frame becomes unable to show Autofill UI (e.g.
// enters BackForwardCache) while biometric reauth is in flight, completing
// reauth does not fill credentials into the inactive frame.
TEST_P(PasswordAutofillManagerReauthTest,
       DoesntFillSuggestionIfCannotShowAutofillUiAfterAuthSucceeds) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();

  InitializePasswordAutofillManager(&client, &autofill_client);

  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  password_autofill_manager_->ShowSuggestions(kTriggeringField);

  EXPECT_CALL(*client.mock_driver(),
              FillSuggestion(test_username_,
                             PasswordString(std::u16string(test_password_)), _))
      .Times(0);
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)));

  ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce([&client](const std::u16string&,
                          base::OnceCallback<void(bool)> callback) {
        EXPECT_CALL(*client.mock_driver(), CanShowAutofillUi)
            .WillOnce(Return(false));
        std::move(callback).Run(/*auth_succeeded=*/true);
      });
  EXPECT_CALL(client, GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {1}});
}

TEST_P(PasswordAutofillManagerReauthTest,
       CancelsOngoingBiometricAuthOnDestroy) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  auto* authenticator_ptr = authenticator.get();

  InitializePasswordAutofillManager(&client, &autofill_client);

  // Show the popup
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  ASSERT_GE(open_args.suggestions.size(), 1u);
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
  EXPECT_CALL(*client.mock_driver(),
              FillSuggestion(test_username_,
                             PasswordString(std::u16string(test_password_)), _))
      .Times(0);

  // The authenticator exists and is available.
  ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(*authenticator, AuthenticateWithMessage);

  EXPECT_CALL(client, GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  // Accept the suggestion to start the filing process which tries to
  // reauthenticate the user if possible.
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {1}});

  EXPECT_CALL(*authenticator_ptr, Cancel());
}

TEST_P(PasswordAutofillManagerReauthTest,
       CancelsOngoingBiometricAuthOnDeleteFillData) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  auto* authenticator_ptr = authenticator.get();

  InitializePasswordAutofillManager(&client, &autofill_client);

  // Show the popup
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  ASSERT_GE(open_args.suggestions.size(), 1u);
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
  EXPECT_CALL(*client.mock_driver(),
              FillSuggestion(test_username_,
                             PasswordString(std::u16string(test_password_)), _))
      .Times(0);

  // The authenticator exists and is available.
  ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(*authenticator, AuthenticateWithMessage);

  EXPECT_CALL(client, GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  // Accept the suggestion to start the filing process which tries to
  // reauthenticate the user if possible.
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {1}});

  EXPECT_CALL(*authenticator_ptr, Cancel());
  password_autofill_manager_->DeleteFillData();
}

TEST_P(PasswordAutofillManagerReauthTest,
       CancelsOngoingBiometricAuthOnFillDataChange) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  auto* authenticator_ptr = authenticator.get();

  InitializePasswordAutofillManager(&client, &autofill_client);

  // Show the popup
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  ASSERT_GE(open_args.suggestions.size(), 1u);
  EXPECT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
  EXPECT_CALL(*client.mock_driver(),
              FillSuggestion(test_username_,
                             PasswordString(std::u16string(test_password_)), _))
      .Times(0);

  // The authenticator exists and is available.
  ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(*authenticator, AuthenticateWithMessage);

  EXPECT_CALL(client, GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  // Accept the suggestion to start the filing process which tries to
  // reauthenticate the user if possible.
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {1}});

  EXPECT_CALL(*authenticator_ptr, Cancel());
  password_autofill_manager_->OnAddPasswordFillData(CreateTestFormFillData());
}

TEST_P(PasswordAutofillManagerReauthTest,
       DoesNotCancelOngoingBiometricAuthOnUnchangedFillData) {
  NiceMock<TestPasswordManagerClient> client;
  NiceMock<MockAutofillClient> autofill_client;
  autofill::PasswordFormFillData fill_data = CreateTestFormFillData();
  fill_data.url = GURL("https://example.com/login");

  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;
  device_reauth::MockDeviceAuthenticator& authenticator =
      StartOngoingBiometricAuth(client, autofill_client, fill_data,
                                &auth_callback);

  // Re-receiving identical fill data (e.g. from `DidFinishLoad()` or dynamic
  // DOM mutations) should not cancel the ongoing authentication.
  EXPECT_CALL(authenticator, Cancel).Times(0);
  password_autofill_manager_->OnAddPasswordFillData(fill_data);

  ASSERT_TRUE(auth_callback);
  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(test_password_)), _));
  std::move(auth_callback).Run(/*success=*/true);
}

TEST_P(PasswordAutofillManagerReauthTest,
       DoesNotCancelOngoingBiometricAuthOnFillDataMetadataOrPathChange) {
  NiceMock<TestPasswordManagerClient> client;
  NiceMock<MockAutofillClient> autofill_client;
  autofill::PasswordFormFillData fill_data = CreateTestFormFillData();
  fill_data.url = GURL("https://example.com/login");

  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;
  device_reauth::MockDeviceAuthenticator& authenticator =
      StartOngoingBiometricAuth(client, autofill_client, fill_data,
                                &auth_callback);

  // Changes to non-credential metadata (e.g. late server predictions, form
  // renderer IDs, or same-origin SPA path updates) should not cancel auth.
  autofill::PasswordFormFillData updated_fill_data = fill_data;
  updated_fill_data.url = GURL("https://example.com/login/step2");
  updated_fill_data.form_renderer_id = autofill::FormRendererId(42);
  updated_fill_data.username_element_renderer_id =
      autofill::FieldRendererId(101);
  updated_fill_data.password_element_renderer_id =
      autofill::FieldRendererId(102);
  updated_fill_data.wait_for_username = !fill_data.wait_for_username;

  EXPECT_CALL(authenticator, Cancel).Times(0);
  password_autofill_manager_->OnAddPasswordFillData(updated_fill_data);

  ASSERT_TRUE(auth_callback);
  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(test_password_)), _));
  std::move(auth_callback).Run(/*success=*/true);
}

TEST_P(PasswordAutofillManagerReauthTest,
       DoesNotCancelOngoingBiometricAuthOnEmptyFillData) {
  NiceMock<TestPasswordManagerClient> client;
  NiceMock<MockAutofillClient> autofill_client;
  autofill::PasswordFormFillData fill_data = CreateTestFormFillData();
  fill_data.url = GURL("https://example.com/login");

  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;
  device_reauth::MockDeviceAuthenticator& authenticator =
      StartOngoingBiometricAuth(client, autofill_client, fill_data,
                                &auth_callback);

  // Empty fill data (e.g. WebAuthn-only form on the same origin) does not
  // replace `fill_data_` and should not cancel ongoing password auth.
  autofill::PasswordFormFillData empty_fill_data;
  empty_fill_data.url = GURL("https://example.com/login");

  EXPECT_CALL(authenticator, Cancel).Times(0);
  password_autofill_manager_->OnAddPasswordFillData(empty_fill_data);

  ASSERT_TRUE(auth_callback);
  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(test_password_)), _));
  std::move(auth_callback).Run(/*success=*/true);
}

TEST_P(PasswordAutofillManagerReauthTest,
       CancelsOngoingBiometricAuthOnCrossOriginFillData) {
  NiceMock<TestPasswordManagerClient> client;
  NiceMock<MockAutofillClient> autofill_client;
  autofill::PasswordFormFillData fill_data = CreateTestFormFillData();
  fill_data.url = GURL("https://example.com/login");

  device_reauth::MockDeviceAuthenticator& authenticator =
      StartOngoingBiometricAuth(client, autofill_client, fill_data,
                                /*out_auth_callback=*/nullptr);

  autofill::PasswordFormFillData cross_origin_fill_data = fill_data;
  cross_origin_fill_data.url = GURL("https://other.example/login");

  testing::InSequence s;
  testing::MockFunction<void()> checkpoint;
  EXPECT_CALL(authenticator, Cancel());
  EXPECT_CALL(checkpoint, Call());
  password_autofill_manager_->OnAddPasswordFillData(cross_origin_fill_data);
  checkpoint.Call();
}

TEST_P(PasswordAutofillManagerReauthTest,
       CancelsOngoingBiometricAuthOnCrossOriginEmptyFillData) {
  NiceMock<TestPasswordManagerClient> client;
  NiceMock<MockAutofillClient> autofill_client;
  autofill::PasswordFormFillData fill_data = CreateTestFormFillData();
  fill_data.url = GURL("https://example.com/login");

  device_reauth::MockDeviceAuthenticator& authenticator =
      StartOngoingBiometricAuth(client, autofill_client, fill_data,
                                /*out_auth_callback=*/nullptr);

  autofill::PasswordFormFillData cross_origin_empty_fill_data;
  cross_origin_empty_fill_data.url = GURL("https://other.example/login");

  testing::InSequence s;
  testing::MockFunction<void()> checkpoint;
  EXPECT_CALL(authenticator, Cancel());
  EXPECT_CALL(checkpoint, Call());
  password_autofill_manager_->OnAddPasswordFillData(
      cross_origin_empty_fill_data);
  checkpoint.Call();
}

TEST_P(PasswordAutofillManagerReauthTest,
       CancelsOngoingBiometricAuthOnPreferredLoginChange) {
  NiceMock<TestPasswordManagerClient> client;
  NiceMock<MockAutofillClient> autofill_client;
  autofill::PasswordFormFillData fill_data = CreateTestFormFillData();
  fill_data.url = GURL("https://example.com/login");

  device_reauth::MockDeviceAuthenticator& authenticator =
      StartOngoingBiometricAuth(client, autofill_client, fill_data,
                                /*out_auth_callback=*/nullptr);

  autofill::PasswordFormFillData updated_fill_data = fill_data;
  updated_fill_data.preferred_login.password_value = u"updated_password";

  testing::InSequence s;
  testing::MockFunction<void()> checkpoint;
  EXPECT_CALL(authenticator, Cancel());
  EXPECT_CALL(checkpoint, Call());
  password_autofill_manager_->OnAddPasswordFillData(updated_fill_data);
  checkpoint.Call();
}

TEST_P(PasswordAutofillManagerReauthTest,
       CancelsOngoingBiometricAuthOnAdditionalLoginsChange) {
  NiceMock<TestPasswordManagerClient> client;
  NiceMock<MockAutofillClient> autofill_client;
  autofill::PasswordFormFillData fill_data = CreateTestFormFillData();
  fill_data.url = GURL("https://example.com/login");

  device_reauth::MockDeviceAuthenticator& authenticator =
      StartOngoingBiometricAuth(client, autofill_client, fill_data,
                                /*out_auth_callback=*/nullptr);

  autofill::PasswordFormFillData updated_fill_data = fill_data;
  autofill::PasswordAndMetadata extra_login;
  extra_login.username_value = u"bob";
  extra_login.password_value = u"secret";
  updated_fill_data.additional_logins.push_back(extra_login);

  testing::InSequence s;
  testing::MockFunction<void()> checkpoint;
  EXPECT_CALL(authenticator, Cancel());
  EXPECT_CALL(checkpoint, Call());
  password_autofill_manager_->OnAddPasswordFillData(updated_fill_data);
  checkpoint.Call();
}

TEST_P(PasswordAutofillManagerReauthTest,
       CancelsOngoingBiometricAuthOnUnchangedFillDataWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kSkipBiometricReauthCancelOnUnchangedFillData);

  NiceMock<TestPasswordManagerClient> client;
  NiceMock<MockAutofillClient> autofill_client;
  autofill::PasswordFormFillData fill_data = CreateTestFormFillData();
  fill_data.url = GURL("https://example.com/login");

  device_reauth::MockDeviceAuthenticator& authenticator =
      StartOngoingBiometricAuth(client, autofill_client, fill_data,
                                /*out_auth_callback=*/nullptr);

  testing::InSequence s;
  testing::MockFunction<void()> checkpoint;
  EXPECT_CALL(authenticator, Cancel());
  EXPECT_CALL(checkpoint, Call());
  password_autofill_manager_->OnAddPasswordFillData(fill_data);
  checkpoint.Call();
}

TEST_P(PasswordAutofillManagerReauthTest,
       CancelsOngoingBiometricAuthOnNewRequest) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  auto* authenticator_ptr = authenticator.get();

  InitializePasswordAutofillManager(&client, &autofill_client);
  password_autofill_manager_->ShowSuggestions(kTriggeringField);
  ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(*authenticator_ptr, AuthenticateWithMessage);

  EXPECT_CALL(client, GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {1}});

  auto authenticator2 =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  auto* authenticator_ptr2 = authenticator2.get();

  // Triggering new authentication should cancel ongoing authentication.
  EXPECT_CALL(*authenticator_ptr, Cancel());
  EXPECT_CALL(client, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(*authenticator_ptr2, AuthenticateWithMessage);

  EXPECT_CALL(client, GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator2))));

  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {1}});

  // Destroying the manager should cancel ongoing authentication.
  EXPECT_CALL(*authenticator_ptr2, Cancel());
}

TEST_P(PasswordAutofillManagerReauthTest, MetricsRecordedForBiometricAuth) {
  base::ScopedMockElapsedTimersForTest mock_elapsed_timers_;
  base::HistogramTester histograms;
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();

  InitializePasswordAutofillManager(&client, &autofill_client);

  // Show the popup.
  password_autofill_manager_->ShowSuggestions(kTriggeringField);

  // The authenticator exists and is available.
  base::OnceCallback<void(bool)> auth_callback;
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(MoveArg<1>(&auth_callback));

  ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(client, GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  // Accept the suggestion to start the filing process which tries to
  // reauthenticate the user.
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry, test_username_),
      SuggestionPosition{.multi_index = {1}});

  // Simulate successful authentication and expect successful filling.
  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(test_password_)), _));
  std::move(auth_callback).Run(true);

  // Verify reported metrics.
  const int64_t kMockElapsedTime =
      base::ScopedMockElapsedTimersForTest::kMockElapsedTime.InMilliseconds();
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationResult", true, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationTime2", kMockElapsedTime,
      1);
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(PasswordAutofillManagerReauthTest);

TEST_F(PasswordAutofillManagerTest,
       ShowsWebAuthnSuggestionsWhenUsePasskeyOnAnotherDeviceInAutofill) {
#if BUILDFLAG(IS_ANDROID)
  webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      webauthn::CredManSupport::DISABLED);
#endif  // BUILDFLAG(IS_ANDROID)
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // Return a WebAuthn credential.
  auto passkey = MakeTestPasskeyCredential();
  std::vector<PasskeyCredential> passkey_list({passkey});
  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(base::ok(&passkey_list)));
  EXPECT_CALL(*webauthn_credentials_delegate_,
              IsSecurityKeyOrHybridFlowAvailable)
      .WillRepeatedly(Return(true));

  // Show password suggestions including WebAuthn credentials.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  autofill::TriggeringField field = kTriggeringField;
  field.show_webauthn_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);
  ASSERT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kWebauthnCredential,
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
#if !BUILDFLAG(IS_ANDROID)
                  autofill::SuggestionType::kWebauthnSignInWithAnotherDevice,
#endif  // !BUILDFLAG(IS_ANDROID)
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
  EXPECT_EQ(open_args.suggestions[0].GetPayload<Suggestion::Guid>().value(),
            GetPasskeyIdBase64());
  EXPECT_EQ(open_args.suggestions[0].type,
            autofill::SuggestionType::kWebauthnCredential);
  EXPECT_EQ(open_args.suggestions[0].main_text.value, kPasskeyName);
  EXPECT_TRUE(
      std::holds_alternative<gfx::Image>(open_args.suggestions[0].custom_icon));
  EXPECT_TRUE(
      AreImagesEqual(std::get<gfx::Image>(open_args.suggestions[0].custom_icon),
                     kTestFavicon));
  ASSERT_EQ(open_args.suggestions[0].labels.size(), 1U);
  ASSERT_EQ(open_args.suggestions[0].labels[0].size(), 1U);
  EXPECT_EQ(open_args.suggestions[0].labels[0][0].value,
            passkey.GetAuthenticatorLabel());
  testing::Mock::VerifyAndClearExpectations(client.mock_driver());

  // Check that preview of the "username" (i.e. the credential name) works.
  EXPECT_CALL(
      *client.mock_driver(),
      PreviewSuggestion(kPasskeyName, /*password=*/std::u16string(u"")));
  const Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      autofill::SuggestionType::kWebauthnCredential, kPasskeyName,
      autofill::Suggestion::Guid(GetPasskeyIdBase64()));
  password_autofill_manager_->DidSelectSuggestion(suggestion);
  testing::Mock::VerifyAndClearExpectations(client.mock_driver());

  // Check that selecting the credential reports back to the client.
  EXPECT_CALL(*webauthn_credentials_delegate_,
              SelectPasskey(GetPasskeyIdBase64(), _));
  EXPECT_CALL(*webauthn_credentials_delegate_, HasPendingPasskeySelection)
      .WillOnce(Return(true));
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)))
      .Times(0);

#if !BUILDFLAG(IS_ANDROID)
  // Check that the button that triggers passkeys from a different devices uses
  // the "Use a *different* passkey" string since passkeys are being offered.
  EXPECT_EQ(
      open_args.suggestions[3].main_text.value,
      l10n_util::GetStringUTF16(
          BUILDFLAG(IS_IOS) ? IDS_PASSWORD_MANAGER_USE_DIFFERENT_PASSKEY
                            : IDS_PASSWORD_MANAGER_USE_PASSKEY_OTHER_DEVICE));
#endif  // !BUILDFLAG(IS_ANDROID)

  EXPECT_CALL(*client.mock_driver(), CanShowAutofillUi)
      .WillRepeatedly(Return(true));
  EXPECT_CALL(autofill_client, UpdateAutofillSuggestions);
  password_autofill_manager_->DidAcceptSuggestion(
      suggestion, SuggestionPosition{.multi_index = {0}});
}

TEST_F(PasswordAutofillManagerTest, ShowsWebAuthnSuggestions) {
#if BUILDFLAG(IS_ANDROID)
  webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      webauthn::CredManSupport::DISABLED);
#endif  // BUILDFLAG(IS_ANDROID)
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // Return a WebAuthn credential.
  auto passkey = MakeTestPasskeyCredential();
  std::vector<PasskeyCredential> passkey_list({passkey});
  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(base::ok(&passkey_list)));
  EXPECT_CALL(*webauthn_credentials_delegate_,
              IsSecurityKeyOrHybridFlowAvailable)
      .WillRepeatedly(Return(true));

  // Show password suggestions including WebAuthn credentials.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  autofill::TriggeringField field = kTriggeringField;
  field.show_webauthn_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);
  ASSERT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kWebauthnCredential,
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
#if !BUILDFLAG(IS_ANDROID)
                  autofill::SuggestionType::kWebauthnSignInWithAnotherDevice,
#endif  // !BUILDFLAG(IS_ANDROID)
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
  EXPECT_EQ(open_args.suggestions[0].GetPayload<Suggestion::Guid>().value(),
            GetPasskeyIdBase64());
  EXPECT_EQ(open_args.suggestions[0].type,
            autofill::SuggestionType::kWebauthnCredential);
  EXPECT_EQ(open_args.suggestions[0].main_text.value, kPasskeyName);
  EXPECT_TRUE(
      std::holds_alternative<gfx::Image>(open_args.suggestions[0].custom_icon));
  EXPECT_TRUE(
      AreImagesEqual(std::get<gfx::Image>(open_args.suggestions[0].custom_icon),
                     kTestFavicon));
  ASSERT_EQ(open_args.suggestions[0].labels.size(), 1U);
  ASSERT_EQ(open_args.suggestions[0].labels[0].size(), 1U);
  EXPECT_EQ(open_args.suggestions[0].labels[0][0].value,
            passkey.GetAuthenticatorLabel());
  testing::Mock::VerifyAndClearExpectations(client.mock_driver());

  // Check that preview of the "username" (i.e. the credential name) works.
  EXPECT_CALL(
      *client.mock_driver(),
      PreviewSuggestion(kPasskeyName, /*password=*/std::u16string(u"")));
  const Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      autofill::SuggestionType::kWebauthnCredential, kPasskeyName,
      autofill::Suggestion::Guid(GetPasskeyIdBase64()));
  password_autofill_manager_->DidSelectSuggestion(suggestion);
  testing::Mock::VerifyAndClearExpectations(client.mock_driver());

  // Check that selecting the credential reports back to the client.
  EXPECT_CALL(*webauthn_credentials_delegate_,
              SelectPasskey(GetPasskeyIdBase64(), _));
  EXPECT_CALL(*webauthn_credentials_delegate_, HasPendingPasskeySelection)
      .WillOnce(Return(true));
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)))
      .Times(0);

  EXPECT_CALL(*client.mock_driver(), CanShowAutofillUi)
      .WillRepeatedly(Return(true));
  EXPECT_CALL(autofill_client, UpdateAutofillSuggestions);
  password_autofill_manager_->DidAcceptSuggestion(
      suggestion, SuggestionPosition{.multi_index = {0}});
}

TEST_F(PasswordAutofillManagerTest, ShowsIdentitySuggestions) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // Return a identity credential.
  std::vector<Suggestion> identity_suggestions;
  std::string id = "user";
  std::string email = "foo@idp.example";
  GURL identity_provider = GURL("https://idp.example/fedcm.json");
  std::string identity_provider_for_display = "idp.example";
  gfx::Image decoded_picture = gfx::Image();

  Suggestion suggestion(base::UTF8ToUTF16(email),
                        autofill::SuggestionType::kIdentityCredential);
  suggestion.labels.push_back({Suggestion::Text(l10n_util::GetStringFUTF16(
      IDS_AUTOFILL_IDENTITY_CREDENTIAL_LABEL_TEXT,
      base::UTF8ToUTF16(identity_provider_for_display)))});
  suggestion.custom_icon = decoded_picture;
  std::map<autofill::FieldType, std::u16string> fields = {
      {autofill::EMAIL_ADDRESS, u"john@example.com"}};
  auto payload =
      Suggestion::IdentityCredentialPayload(identity_provider, id, fields);
  suggestion.payload = payload;
  identity_suggestions.push_back(suggestion);

  autofill_client.set_identity_credential_delegate(
      std::make_unique<NiceMock<MockIdentityCredentialDelegate>>());

  ON_CALL(static_cast<MockIdentityCredentialDelegate&>(
              *autofill_client.GetIdentityCredentialDelegate()),
          GetVerifiedAutofillSuggestions)
      .WillByDefault(Return(identity_suggestions));

  // Show password suggestions including identity credentials.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  autofill::TriggeringField field = kTriggeringField;
  field.show_identity_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);
  ASSERT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kIdentityCredential,
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
  EXPECT_EQ(open_args.suggestions[0]
                .GetPayload<Suggestion::IdentityCredentialPayload>(),
            payload);
  EXPECT_EQ(open_args.suggestions[0].type,
            autofill::SuggestionType::kIdentityCredential);
  EXPECT_EQ(open_args.suggestions[0].main_text.value, base::UTF8ToUTF16(email));
  EXPECT_TRUE(
      std::holds_alternative<gfx::Image>(open_args.suggestions[0].custom_icon));
  EXPECT_TRUE(
      AreImagesEqual(std::get<gfx::Image>(open_args.suggestions[0].custom_icon),
                     decoded_picture));
  ASSERT_EQ(open_args.suggestions[0].labels.size(), 1U);
  ASSERT_EQ(open_args.suggestions[0].labels[0].size(), 1U);
  EXPECT_EQ(open_args.suggestions[0].labels[0][0].value,
            l10n_util::GetStringFUTF16(
                IDS_AUTOFILL_IDENTITY_CREDENTIAL_LABEL_TEXT,
                base::UTF8ToUTF16(identity_provider_for_display)));

  testing::Mock::VerifyAndClearExpectations(client.mock_driver());

  // Check that selecting the credential reports back to the client.
  EXPECT_CALL(static_cast<MockIdentityCredentialDelegate&>(
                  *autofill_client.GetIdentityCredentialDelegate()),
              NotifySuggestionAccepted);
  // Check that selecting the identity credential enters loading state.
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)))
      .Times(0);

  EXPECT_CALL(*client.mock_driver(), CanShowAutofillUi)
      .WillRepeatedly(Return(true));
  EXPECT_CALL(autofill_client, UpdateAutofillSuggestions);
  password_autofill_manager_->DidAcceptSuggestion(
      suggestion, SuggestionPosition{.multi_index = {0}});
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(PasswordAutofillManagerTest, ShowsWebAuthnSignInWithAnotherDevice) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // Enable WebAuthn autofill.
  std::vector<PasskeyCredential> passkeys;
  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(base::ok(&passkeys)));
  EXPECT_CALL(*webauthn_credentials_delegate_,
              IsSecurityKeyOrHybridFlowAvailable)
      .WillRepeatedly(Return(true));

  // Show password suggestions including WebAuthn credentials.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  autofill::TriggeringField field = kTriggeringField;
  field.show_webauthn_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);
  ASSERT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kWebauthnSignInWithAnotherDevice,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));

  // Check that the button shows the correct text.
  EXPECT_EQ(
      open_args.suggestions[2].main_text.value,
      l10n_util::GetStringUTF16(
          BUILDFLAG(IS_IOS) ? IDS_PASSWORD_MANAGER_USE_PASSKEY
                            : IDS_PASSWORD_MANAGER_USE_PASSKEY_OTHER_DEVICE));
}

TEST_F(PasswordAutofillManagerTest, DoesntShowWebAuthnSignInWithAnotherDevice) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // Enable WebAuthn autofill.
  std::vector<PasskeyCredential> passkeys;
  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(base::ok(&passkeys)));
  EXPECT_CALL(*webauthn_credentials_delegate_,
              IsSecurityKeyOrHybridFlowAvailable)
      .WillRepeatedly(Return(false));

  // Show password suggestions including WebAuthn credentials.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  autofill::TriggeringField field = kTriggeringField;
  field.show_webauthn_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);
  ASSERT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
}

// Regression test for crbug.com/1370037.
TEST_F(PasswordAutofillManagerTest,
       WebAuthnFaviconWithoutPasswordsWhenUseAnotherDeviceInAutofill) {
  // Initialize a PasswordAutofillManager with an empty password form.
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  password_autofill_manager_->DeleteFillData();
  autofill::PasswordFormFillData data;
  data.url = GURL(kMainFrameUrl);
  favicon::MockFaviconService favicon_service;
  EXPECT_CALL(client, GetFaviconService()).WillOnce(Return(&favicon_service));
  EXPECT_CALL(*client.mock_driver(), CanShowAutofillUi).WillOnce(Return(true));
  EXPECT_CALL(favicon_service, GetFaviconImageForPageURL(data.url, _, _))
      .WillOnce(RespondWithTestIcon);
  password_autofill_manager_->OnAddPasswordFillData(data);

  // Enable WebAuthn autofill to return a credential.
  std::vector<PasskeyCredential> passkeys({MakeTestPasskeyCredential()});
  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(base::ok(&passkeys)));
  EXPECT_CALL(*webauthn_credentials_delegate_,
              IsSecurityKeyOrHybridFlowAvailable)
      .WillRepeatedly(Return(true));

  // Show webauthn suggestions with the correct favicon.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  autofill::TriggeringField field = kTriggeringField;
  field.show_webauthn_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);
  ASSERT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kWebauthnCredential,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kWebauthnSignInWithAnotherDevice,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
  EXPECT_TRUE(
      std::holds_alternative<gfx::Image>(open_args.suggestions[0].custom_icon));
  EXPECT_TRUE(
      AreImagesEqual(std::get<gfx::Image>(open_args.suggestions[0].custom_icon),
                     kTestFavicon));
}

// Regression test for crbug.com/1370037.
TEST_F(PasswordAutofillManagerTest, WebAuthnFaviconWithoutPasswords) {
  // Initialize a PasswordAutofillManager with an empty password form.
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  password_autofill_manager_->DeleteFillData();
  autofill::PasswordFormFillData data;
  data.url = GURL(kMainFrameUrl);
  favicon::MockFaviconService favicon_service;
  EXPECT_CALL(client, GetFaviconService()).WillOnce(Return(&favicon_service));
  EXPECT_CALL(*client.mock_driver(), CanShowAutofillUi).WillOnce(Return(true));
  EXPECT_CALL(favicon_service, GetFaviconImageForPageURL(data.url, _, _))
      .WillOnce(RespondWithTestIcon);
  password_autofill_manager_->OnAddPasswordFillData(data);

  // Enable WebAuthn autofill to return a credential.
  std::vector<PasskeyCredential> passkeys({MakeTestPasskeyCredential()});
  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(base::ok(&passkeys)));
  EXPECT_CALL(*webauthn_credentials_delegate_,
              IsSecurityKeyOrHybridFlowAvailable)
      .WillRepeatedly(Return(true));

  // Show webauthn suggestions with the correct favicon.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  autofill::TriggeringField field = kTriggeringField;
  field.show_webauthn_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);
  ASSERT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kWebauthnCredential,
                  autofill::SuggestionType::kSeparator,
#if !BUILDFLAG(IS_ANDROID)
                  autofill::SuggestionType::kWebauthnSignInWithAnotherDevice,
#endif  // !BUILDFLAG(IS_ANDROID)
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
  EXPECT_TRUE(
      std::holds_alternative<gfx::Image>(open_args.suggestions[0].custom_icon));
  EXPECT_TRUE(
      AreImagesEqual(std::get<gfx::Image>(open_args.suggestions[0].custom_icon),
                     kTestFavicon));
}

// Regression test for crbug.com/1362742.
TEST_F(PasswordAutofillManagerTest, ShowsWebAuthnSignInWithoutPasswordData) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // InitializePasswordAutofillManager sets fill data, delete it to simulate
  // having no data.
  password_autofill_manager_->DeleteFillData();

  // Enable WebAuthn autofill.
  std::vector<PasskeyCredential> passkeys;
  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(base::ok(&passkeys)));
  EXPECT_CALL(*webauthn_credentials_delegate_,
              IsSecurityKeyOrHybridFlowAvailable)
      .WillRepeatedly(Return(true));

  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  autofill::TriggeringField field = kTriggeringField;
  field.show_webauthn_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);
  ASSERT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kWebauthnSignInWithAnotherDevice,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));

  // Check that the button shows the correct text.
  EXPECT_EQ(
      open_args.suggestions[0].main_text.value,
      l10n_util::GetStringUTF16(
          BUILDFLAG(IS_IOS) ? IDS_PASSWORD_MANAGER_USE_PASSKEY
                            : IDS_PASSWORD_MANAGER_USE_PASSKEY_OTHER_DEVICE));
}

TEST_F(PasswordAutofillManagerTest, WebAuthnSignInLaunchesWebAuthnFlow) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // Check that selecting the button reports back to the client.
  EXPECT_CALL(*webauthn_credentials_delegate_, LaunchSecurityKeyOrHybridFlow());
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)));

  Suggestion suggestion(
      autofill::SuggestionType::kWebauthnSignInWithAnotherDevice);
  suggestion.main_text.value =
      l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_USE_PASSKEY);
  suggestion.payload = autofill::Suggestion::Payload();
  password_autofill_manager_->DidAcceptSuggestion(
      suggestion, SuggestionPosition{.multi_index = {0}});
}

TEST_F(PasswordAutofillManagerTest, WebAuthnSuggestionsLogMetrics) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // Test kWebauthnSignInWithAnotherDevice
  {
    base::HistogramTester histograms;
    EXPECT_CALL(*webauthn_credentials_delegate_,
                LaunchSecurityKeyOrHybridFlow());
    Suggestion suggestion(
        autofill::SuggestionType::kWebauthnSignInWithAnotherDevice);
    suggestion.payload = autofill::Suggestion::Payload();
    password_autofill_manager_->DidAcceptSuggestion(
        suggestion, SuggestionPosition{.multi_index = {0}});

    histograms.ExpectUniqueSample(kDropdownSelectedHistogram,
                                  metrics_util::PasswordDropdownSelectedOption::
                                      kWebAuthnSignInWithAnotherDevice,
                                  1);
  }

  // Test kWebauthnPasskeyQrCode
  {
    base::HistogramTester histograms;
    EXPECT_CALL(*webauthn_credentials_delegate_,
                LaunchSecurityKeyOrHybridFlow());
    Suggestion suggestion(autofill::SuggestionType::kWebauthnPasskeyQrCode);
    suggestion.payload = autofill::Suggestion::Payload();
    password_autofill_manager_->DidAcceptSuggestion(
        suggestion, SuggestionPosition{.multi_index = {0}});

    histograms.ExpectUniqueSample(
        kDropdownSelectedHistogram,
        metrics_util::PasswordDropdownSelectedOption::kWebAuthnPasskeyQrCode,
        1);
  }
}

TEST_F(PasswordAutofillManagerTest,
       ShowingPasskeyQrCodeSuggestionNotifiesCredentialsDelegate) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // A dropdown that does not contain the QR code suggestion is not reported.
  EXPECT_CALL(*webauthn_credentials_delegate_, OnPasskeyQrCodeSuggestionShown)
      .Times(0);
  std::vector<Suggestion> suggestions = {
      Suggestion(autofill::SuggestionType::kPasswordEntry)};
  password_autofill_manager_->OnSuggestionsShown(suggestions,
                                                 /*metadata=*/{});
  testing::Mock::VerifyAndClearExpectations(
      webauthn_credentials_delegate_.get());

  // A dropdown that does contain it is reported once, when it is shown.
  EXPECT_CALL(*webauthn_credentials_delegate_, OnPasskeyQrCodeSuggestionShown);
  suggestions.emplace_back(autofill::SuggestionType::kWebauthnPasskeyQrCode);
  password_autofill_manager_->OnSuggestionsShown(suggestions,
                                                 /*metadata=*/{});
}

// Test that the AutofillSuggestionAvailability is set according to the popup
// availability.
TEST_F(PasswordAutofillManagerTest,
       AutofillSuggestionAvailabilityNoSuggestions) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // No popup, thus kNoSuggestions is set on the field.
  EXPECT_CALL(*client.mock_driver(), CanShowAutofillUi).WillOnce(Return(false));
  EXPECT_CALL(
      *client.mock_driver(),
      SetSuggestionAvailability(
          kElementId,
          autofill::mojom::AutofillSuggestionAvailability::kNoSuggestions));
  password_autofill_manager_->ShowSuggestions(kTriggeringField);
}

// Test that the AutofillSuggestionAvailability is set according to the popup
// availability.
TEST_F(PasswordAutofillManagerTest,
       AutofillSuggestionAvailabilityAutofillAvailable) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  // The popup is visible, kAutofillAvailable is set.
  EXPECT_CALL(*client.mock_driver(), CanShowAutofillUi).WillOnce(Return(true));
  EXPECT_CALL(
      *client.mock_driver(),
      SetSuggestionAvailability(
          kElementId,
          autofill::mojom::AutofillSuggestionAvailability::kAutofillAvailable));
  password_autofill_manager_->ShowSuggestions(kTriggeringField);
}

// Verifies that probing `ShowSuggestions()` with matching vs. non-matching
// `typed_username` values for a grouped credential produces identical
// `ShowAutofillSuggestions()` and `SetSuggestionAvailability()` signals,
// preventing a compromised renderer from using them as a prefix oracle.
TEST_F(PasswordAutofillManagerTest,
       GroupedCredentialDoesNotLeakUsernamePrefixViaSuggestionAvailability) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  autofill::PasswordFormFillData fill_data;
  fill_data.url = GURL("https://site.example/");
  fill_data.wait_for_username = true;
  fill_data.preferred_login.username_value = u"grouped_secret_user";
  fill_data.preferred_login.password_value = u"grouped_password";
  fill_data.preferred_login.realm = "https://grouped.example/";
  fill_data.preferred_login.is_grouped_affiliation = true;
  password_autofill_manager_->OnAddPasswordFillData(fill_data);

  EXPECT_CALL(*client.mock_driver(), CanShowAutofillUi)
      .WillRepeatedly(Return(true));
  EXPECT_CALL(autofill_client, HideSuggestions).Times(0);

  for (const std::u16string& probe : {u"grouped", u"zzz"}) {
    autofill::TriggeringField field = kTriggeringField;
    field.typed_username = probe;
    EXPECT_CALL(autofill_client, ShowAutofillSuggestions);
    EXPECT_CALL(
        *client.mock_driver(),
        SetSuggestionAvailability(
            kElementId, autofill::mojom::AutofillSuggestionAvailability::
                            kAutofillAvailable));
    password_autofill_manager_->ShowSuggestions(field);
    testing::Mock::VerifyAndClearExpectations(&autofill_client);
    testing::Mock::VerifyAndClearExpectations(client.mock_driver());
    EXPECT_CALL(*client.mock_driver(), CanShowAutofillUi)
        .WillRepeatedly(Return(true));
    EXPECT_CALL(autofill_client, HideSuggestions).Times(0);
  }
}

#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(PasswordAutofillManagerTest, NoPreviewSuggestionWithAuthBeforeFilling) {
  TestPasswordManagerClient client;
  ON_CALL(*client.GetPasswordFeatureManager(),
          IsBiometricAuthenticationBeforeFillingEnabled)
      .WillByDefault(Return(true));

  InitializePasswordAutofillManager(&client, nullptr);

  EXPECT_CALL(*client.mock_driver(), PreviewSuggestion).Times(0);
  EXPECT_FALSE(
      password_autofill_manager_->PreviewSuggestionForTest(test_username_));
  testing::Mock::VerifyAndClearExpectations(client.mock_driver());
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST_F(PasswordAutofillManagerTest, ManualFallback_InvokesFlow) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client,
                                    /*autofill_client=*/nullptr);

  autofill::TriggeringField field = kTriggeringField;
  field.trigger_source =
      autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords;
  field.bounds = gfx::RectF(1, 1, 2, 2);
  field.text_direction = base::i18n::LEFT_TO_RIGHT;
  EXPECT_CALL(
      manual_fallback_flow(),
      RunFlow(kTriggeringField.element_id, field.bounds, field.text_direction));
  password_autofill_manager_->ShowSuggestions(field);
}

TEST_F(PasswordAutofillManagerTest,
       ManualFallback_UrlInsecure_NoManualFallback) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client,
                                    /*autofill_client=*/nullptr);

  ON_CALL(*client.mock_driver(), HasValidURL(/*may_kill_renderer=*/true))
      .WillByDefault(Return(false));
  EXPECT_CALL(manual_fallback_flow(), RunFlow).Times(0);
  autofill::TriggeringField field = kTriggeringField;
  field.trigger_source =
      autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords;
  field.bounds = gfx::RectF(1, 1, 2, 2);
  field.text_direction = base::i18n::LEFT_TO_RIGHT;
  password_autofill_manager_->ShowSuggestions(field);
}

TEST_F(PasswordAutofillManagerTest,
       ManualFallback_FrameHostNotSupported_NoManualFallback) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client,
                                    /*autofill_client=*/nullptr);

  ON_CALL(*client.mock_driver(), IsRenderFrameHostSupported())
      .WillByDefault(Return(false));
  EXPECT_CALL(manual_fallback_flow(), RunFlow).Times(0);
  autofill::TriggeringField field = kTriggeringField;
  field.trigger_source =
      autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords;
  field.bounds = gfx::RectF(1, 1, 2, 2);
  field.text_direction = base::i18n::LEFT_TO_RIGHT;
  password_autofill_manager_->ShowSuggestions(field);
}

// Tests that manually triggered password suggestions are suppressed (and do
// not start `PasswordManualFallbackFlow` or fall through to
// `ContinueShowingSuggestions()`) when the driver cannot show UI.
TEST_F(PasswordAutofillManagerTest,
       ManualFallback_CannotShowAutofillUi_NoManualFallback) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client,
                                    /*autofill_client=*/nullptr);

  EXPECT_CALL(*client.mock_driver(), CanShowAutofillUi).WillOnce(Return(false));
  EXPECT_CALL(manual_fallback_flow(), RunFlow).Times(0);
  EXPECT_CALL(*client.mock_driver(), SetSuggestionAvailability).Times(0);
  autofill::TriggeringField field = kTriggeringField;
  field.trigger_source =
      autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords;
  field.bounds = gfx::RectF(1, 1, 2, 2);
  field.text_direction = base::i18n::LEFT_TO_RIGHT;
  password_autofill_manager_->ShowSuggestions(field);
}

TEST_F(PasswordAutofillManagerTest, ManualFallback_FlowResetOnNavigation) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client,
                                    /*autofill_client=*/nullptr);

  autofill::TriggeringField field = kTriggeringField;
  field.trigger_source =
      autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords;
  password_autofill_manager_->ShowSuggestions(field);
  EXPECT_TRUE(password_autofill_manager_->manual_fallback_flow());
  password_autofill_manager_->DidNavigateFrame();

  EXPECT_FALSE(password_autofill_manager_->manual_fallback_flow());
}

TEST_F(PasswordAutofillManagerTest,
       ManualFallback_FillingDisabled_NoManualFallback) {
  base::test::ScopedFeatureList feature_list{
      features::kPasswordManualFallbackSkipOpaqueOrigins};
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client,
                                    /*autofill_client=*/nullptr);

  EXPECT_CALL(client,
              IsFillingEnabled(client.mock_driver()->GetLastCommittedOrigin()))
      .WillOnce(Return(false));
  EXPECT_CALL(manual_fallback_flow(), RunFlow).Times(0);
  autofill::TriggeringField field = kTriggeringField;
  field.trigger_source =
      autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords;
  field.bounds = gfx::RectF(1, 1, 2, 2);
  field.text_direction = base::i18n::LEFT_TO_RIGHT;
  password_autofill_manager_->ShowSuggestions(field);
}

TEST_F(PasswordAutofillManagerTest,
       ManualFallback_FillingDisabled_FeatureDisabled_InvokesFlow) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPasswordManualFallbackSkipOpaqueOrigins);
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client,
                                    /*autofill_client=*/nullptr);

  EXPECT_CALL(client, IsFillingEnabled).Times(0);
  autofill::TriggeringField field = kTriggeringField;
  field.trigger_source =
      autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords;
  field.bounds = gfx::RectF(1, 1, 2, 2);
  field.text_direction = base::i18n::LEFT_TO_RIGHT;
  EXPECT_CALL(
      manual_fallback_flow(),
      RunFlow(kTriggeringField.element_id, field.bounds, field.text_direction));
  password_autofill_manager_->ShowSuggestions(field);
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

TEST_F(PasswordAutofillManagerTest,
       WebAuthnCredentialSuggestionsPersistLoadingStateUntilHidePopup) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  std::vector<PasskeyCredential> passkey_list({MakeTestPasskeyCredential()});
  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(base::ok(&passkey_list)));

  // Show suggestions including WebAuthn credentials.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  autofill::TriggeringField field = kTriggeringField;
  field.show_webauthn_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);

  // Select a passkey.
  std::vector<autofill::Suggestion> updatedSuggestions;
  WebAuthnCredentialsDelegate::OnPasskeySelectedCallback hide_callback;
  EXPECT_CALL(autofill_client, UpdateAutofillSuggestions)
      .WillOnce(testing::SaveArg<0>(&updatedSuggestions));
  EXPECT_CALL(*webauthn_credentials_delegate_, SelectPasskey)
      .WillRepeatedly(MoveArg<1>(std::move(&hide_callback)));
  EXPECT_CALL(*webauthn_credentials_delegate_, HasPendingPasskeySelection)
      .WillOnce(Return(true));
  EXPECT_CALL(autofill_client,
              HideSuggestions(_, std::optional(FillingProduct::kPassword)))
      .Times(0);
  password_autofill_manager_->DidAcceptSuggestion(
      open_args.suggestions[0], SuggestionPosition{.multi_index = {0}});

  // Since a passkey is selected, the popup will be updated:
  EXPECT_TRUE(updatedSuggestions[0].is_loading);
  EXPECT_FALSE(updatedSuggestions[0].IsAcceptable());
  EXPECT_FALSE(updatedSuggestions[1].IsSelectable());
  EXPECT_FALSE(updatedSuggestions[1].IsAcceptable());

  // Show suggestions again.
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  EXPECT_CALL(*webauthn_credentials_delegate_, HasPendingPasskeySelection)
      .WillOnce(Return(true));
  password_autofill_manager_->ShowSuggestions(field);

  // Verify that the loading state persisted.
  EXPECT_TRUE(open_args.suggestions[0].is_loading);
  EXPECT_FALSE(open_args.suggestions[0].IsAcceptable());
  EXPECT_FALSE(open_args.suggestions[1].IsSelectable());
  EXPECT_FALSE(open_args.suggestions[1].IsAcceptable());

  // After calling hide callback the loading state is not persisted anymore:
  EXPECT_CALL(autofill_client, HideSuggestions);
  std::move(hide_callback).Run();

  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  EXPECT_CALL(*webauthn_credentials_delegate_, HasPendingPasskeySelection)
      .WillOnce(Return(false));
  password_autofill_manager_->ShowSuggestions(field);

  EXPECT_FALSE(open_args.suggestions[0].is_loading);
  EXPECT_TRUE(open_args.suggestions[0].IsAcceptable());
  EXPECT_TRUE(open_args.suggestions[1].IsSelectable());
  EXPECT_TRUE(open_args.suggestions[1].IsAcceptable());
}

TEST_F(PasswordAutofillManagerTest,
       ManualFallback_NoPasswordForm_MetricsNotEmittedOnNavigation) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client,
                                    /*autofill_client=*/nullptr);

  base::HistogramTester histograms;
  password_autofill_manager_->DidNavigateFrame();

  EXPECT_THAT(histograms.GetTotalCountsForPrefix("Autofill.Funnel."),
              ::testing::IsEmpty());
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_ANDROID)
TEST_F(PasswordAutofillManagerTest, ShowCrossDomainConfirmationPopup) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  autofill::PasswordFormFillData cross_domain_fill_data =
      CreateTestFormFillData();
  cross_domain_fill_data.preferred_login.is_grouped_affiliation = true;
  password_autofill_manager_->OnAddPasswordFillData(cross_domain_fill_data);
  EXPECT_CALL(client, ShowCrossDomainConfirmationPopup);

  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry,
          cross_domain_fill_data.preferred_login.username_value),
      SuggestionPosition{.multi_index = {0}});
}

TEST_F(PasswordAutofillManagerTest,
       CrossDomainConfirmationPopupAcceptedAfterDeleteFillData) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  autofill::PasswordFormFillData cross_domain_fill_data =
      CreateTestFormFillData();
  cross_domain_fill_data.preferred_login.is_grouped_affiliation = true;
  password_autofill_manager_->OnAddPasswordFillData(cross_domain_fill_data);

  base::OnceClosure confirmation_callback;
  EXPECT_CALL(client, ShowCrossDomainConfirmationPopup)
      .WillOnce(testing::WithArg<5>([&](base::OnceClosure callback) {
        confirmation_callback = std::move(callback);
        return nullptr;
      }));

  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry,
          cross_domain_fill_data.preferred_login.username_value),
      SuggestionPosition{.multi_index = {0}});

  password_autofill_manager_->DeleteFillData();

  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(test_password_)), _));
  std::move(confirmation_callback).Run();
}

// Tests that accepting the cross-domain confirmation popup (for both regular
// and backup password entries) after the originating frame became inactive does
// not start reauth or fill credentials, and that `DidSelectSuggestion()` and
// `DidAcceptSuggestion()` are no-ops when already inactive.
TEST_F(PasswordAutofillManagerTest,
       CrossDomainConfirmationPopupAcceptedWhenCannotShowAutofillUi) {
  fill_data().preferred_login.backup_password_value = kAliceBackupPassword;
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));

  autofill::PasswordFormFillData cross_domain_fill_data =
      CreateTestFormFillData();
  cross_domain_fill_data.preferred_login.is_grouped_affiliation = true;
  cross_domain_fill_data.preferred_login.backup_password_value =
      kAliceBackupPassword;
  password_autofill_manager_->OnAddPasswordFillData(cross_domain_fill_data);

  const Suggestion password_suggestion =
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry,
          cross_domain_fill_data.preferred_login.username_value);
  const Suggestion cross_domain_backup_suggestion =
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kBackupPasswordEntry, test_username_,
          Suggestion::PasswordSuggestionDetails(
              test_username_, PasswordString(std::u16string(test_password_)),
              PasswordString(std::u16string(backup_password_)),
              /*signon_realm=*/"https://grouped.com/",
              /*is_cross_domain=*/true));

  EXPECT_CALL(client, GetDeviceAuthenticator).Times(0);
  EXPECT_CALL(*client.mock_driver(), FillSuggestion).Times(0);

  for (const Suggestion& suggestion :
       {password_suggestion, cross_domain_backup_suggestion}) {
    ON_CALL(*client.mock_driver(), CanShowAutofillUi)
        .WillByDefault(Return(true));
    base::OnceClosure confirmation_callback;
    EXPECT_CALL(client, ShowCrossDomainConfirmationPopup)
        .WillOnce(testing::WithArg<5>([&](base::OnceClosure callback) {
          confirmation_callback = std::move(callback);
          return nullptr;
        }));

    password_autofill_manager_->DidAcceptSuggestion(
        suggestion, SuggestionPosition{.multi_index = {0}});

    ON_CALL(*client.mock_driver(), CanShowAutofillUi)
        .WillByDefault(Return(false));
    std::move(confirmation_callback).Run();
  }

  // Selecting or accepting suggestions while `CanShowAutofillUi()` is already
  // `false` must not preview, open confirmation/generation UI, or hide another
  // frame's active popup.
  testing::Mock::VerifyAndClearExpectations(&autofill_client);
  EXPECT_CALL(*client.mock_driver(), PreviewSuggestion).Times(0);
  EXPECT_CALL(client, ShowCrossDomainConfirmationPopup).Times(0);
  EXPECT_CALL(client, GeneratePassword).Times(0);
  EXPECT_CALL(autofill_client, HideSuggestions).Times(0);

  const Suggestion same_domain_backup_suggestion =
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kBackupPasswordEntry, test_username_,
          Suggestion::PasswordSuggestionDetails(
              test_username_, PasswordString(std::u16string(test_password_)),
              PasswordString(std::u16string(backup_password_)),
              /*signon_realm=*/"", /*is_cross_domain=*/false));
  password_autofill_manager_->DidSelectSuggestion(
      same_domain_backup_suggestion);
  password_autofill_manager_->DidAcceptSuggestion(
      password_suggestion, SuggestionPosition{.multi_index = {0}});
  password_autofill_manager_->DidAcceptSuggestion(
      cross_domain_backup_suggestion, SuggestionPosition{.multi_index = {0}});
  password_autofill_manager_->DidAcceptSuggestion(
      Suggestion(autofill::SuggestionType::kGeneratePasswordEntry),
      SuggestionPosition{.multi_index = {0}});
}

TEST_F(PasswordAutofillManagerTest, EmitUMAIfAtLeastOneGroupedCredential) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  autofill::PasswordFormFillData cross_domain_fill_data =
      CreateTestFormFillData();
  autofill::PasswordAndMetadata grouped_match_credential;
  grouped_match_credential.username_value = u"";
  grouped_match_credential.password_value = u"";
  grouped_match_credential.realm = "http://grouped-realm.com";
  grouped_match_credential.is_grouped_affiliation = true;
  cross_domain_fill_data.additional_logins.push_back(grouped_match_credential);

  password_autofill_manager_->OnAddPasswordFillData(cross_domain_fill_data);

  base::HistogramTester histograms;
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kPasswordEntry,
          cross_domain_fill_data.preferred_login.username_value),
      SuggestionPosition{.multi_index = {0}});
  histograms.ExpectUniqueSample(
      "PasswordManager.FillSuggestionsGroupedMatchAccepted", /*sample=*/false,
      /*expected_bucket_count=*/1);
}

TEST_F(PasswordAutofillManagerTest,
       PasswordRecoveryFlow_GroupedBackupSuggestion_TriggersConfirmation) {
  fill_data().preferred_login.backup_password_value = kAliceBackupPassword;
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  Suggestion::PasswordSuggestionDetails payload(
      test_username_, PasswordString(std::u16string(test_password_)),
      PasswordString(std::u16string(backup_password_)),
      /*signon_realm=*/"https://grouped.com/", /*is_cross_domain=*/true);

  EXPECT_CALL(client, ShowCrossDomainConfirmationPopup);
  EXPECT_CALL(*client.mock_driver(), FillSuggestion).Times(0);

  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kBackupPasswordEntry, test_username_,
          payload),
      SuggestionPosition{.multi_index = {0}});
}
#endif

TEST_F(PasswordAutofillManagerTest, WaitForPasskeysWithAutofocusTrigger) {
#if BUILDFLAG(IS_ANDROID)
  webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      webauthn::CredManSupport::DISABLED);
#endif  // BUILDFLAG(IS_ANDROID)
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  EXPECT_CALL(*webauthn_credentials_delegate_,
              IsSecurityKeyOrHybridFlowAvailable)
      .WillRepeatedly(Return(false));

  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(
          base::unexpected(WebAuthnCredentialsDelegate::
                               PasskeysUnavailableReason::kNotReceived)));
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions).Times(0);

  // This call will not attempt to show suggestions because passkeys are still
  // pending.
  autofill::TriggeringField field = kTriggeringField;
  field.trigger_source = autofill::AutofillSuggestionTriggerSource::
      kPasswordManagerProcessedFocusedField;
  field.show_webauthn_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);

  // Simulate a WebAuthn credential being provided by the platform via the
  // WebAuthnCredentialsDelegate.
  std::vector<PasskeyCredential> passkey_list({MakeTestPasskeyCredential()});
  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(base::ok(&passkey_list)));

  // Show password suggestions including WebAuthn credentials.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  task_environment().FastForwardUntilNoTasksRemain();

  ASSERT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kWebauthnCredential,
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
}

TEST_F(PasswordAutofillManagerTest,
       WaitForPasskeysOverriddenByNonAutofocusTrigger) {
#if BUILDFLAG(IS_ANDROID)
  webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      webauthn::CredManSupport::DISABLED);
#endif  // BUILDFLAG(IS_ANDROID)
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  EXPECT_CALL(*webauthn_credentials_delegate_,
              IsSecurityKeyOrHybridFlowAvailable)
      .WillRepeatedly(Return(false));

  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(
          base::unexpected(WebAuthnCredentialsDelegate::
                               PasskeysUnavailableReason::kNotReceived)));
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions).Times(0);

  // This call will not attempt to show suggestions because passkeys are still
  // pending.
  autofill::TriggeringField field = kTriggeringField;
  field.trigger_source = autofill::AutofillSuggestionTriggerSource::
      kPasswordManagerProcessedFocusedField;
  field.show_webauthn_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);

  // Show password suggestions without any passkeys.
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  // Called again with different trigger.
  field.trigger_source = kDefaultTriggerSource;
  password_autofill_manager_->ShowSuggestions(field);

  ASSERT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
}

TEST_F(PasswordAutofillManagerTest,
       WaitForPasskeysIgnoredWhenWebAuthnRequestAborted) {
#if BUILDFLAG(IS_ANDROID)
  webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      webauthn::CredManSupport::DISABLED);
#endif  // BUILDFLAG(IS_ANDROID)
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  EXPECT_CALL(*webauthn_credentials_delegate_,
              IsSecurityKeyOrHybridFlowAvailable)
      .WillRepeatedly(Return(false));

  EXPECT_CALL(*webauthn_credentials_delegate_, GetPasskeys)
      .WillRepeatedly(Return(
          base::unexpected(WebAuthnCredentialsDelegate::
                               PasskeysUnavailableReason::kRequestAborted)));
  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  // This should show suggestions without passkeys because the request was
  // aborted.
  autofill::TriggeringField field = kTriggeringField;
  field.trigger_source = autofill::AutofillSuggestionTriggerSource::
      kPasswordManagerProcessedFocusedField;
  field.show_webauthn_credentials = true;
  password_autofill_manager_->ShowSuggestions(field);

  ASSERT_THAT(open_args.suggestions,
              SuggestionVectorIdsAre(
                  autofill::SuggestionType::kPasswordEntry,
                  autofill::SuggestionType::kSeparator,
                  autofill::SuggestionType::kAllSavedPasswordsEntry));
}

TEST_F(PasswordAutofillManagerTest,
       PasswordRecoveryFlow_SuccessfulFillRecoverySuggestion) {
  fill_data().preferred_login.backup_password_value = kAliceBackupPassword;
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  const Suggestion::Payload& payload = Suggestion::PasswordSuggestionDetails(
      test_username_, PasswordString(std::u16string(test_password_)),
      PasswordString(std::u16string(backup_password_)),
      /*signon_realm=*/"", /*is_cross_domain=*/false);

  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(backup_password_)), _));
  base::HistogramTester histogram;
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kBackupPasswordEntry, test_username_,
          payload),
      SuggestionPosition{.multi_index = {0}});

  EXPECT_EQ(client.GetUndoPasswordChangeController()->GetState(test_username_),
            PasswordRecoveryState::kTroubleSigningIn);
  histogram.ExpectUniqueSample(
      kDropdownSelectedHistogram,
      metrics_util::PasswordDropdownSelectedOption::kBackupPassword, 1);
}

TEST_F(PasswordAutofillManagerTest,
       PasswordRecoveryFlow_PreviewBackupSuggestion) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client, nullptr);
  const Suggestion::PasswordSuggestionDetails payload(
      test_username_, PasswordString(std::u16string(test_password_)),
      PasswordString(std::u16string(backup_password_)),
      /*signon_realm=*/"", /*is_cross_domain=*/false);
  const Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      autofill::SuggestionType::kBackupPasswordEntry, test_username_, payload);

  EXPECT_CALL(
      *client.mock_driver(),
      PreviewSuggestion(test_username_, std::u16string(kPasswordPreviewMask)));
  password_autofill_manager_->DidSelectSuggestion(suggestion);
  testing::Mock::VerifyAndClearExpectations(client.mock_driver());

  EXPECT_EQ(client.GetUndoPasswordChangeController()->GetState(test_username_),
            PasswordRecoveryState::kRegularFlow);
}

TEST_F(PasswordAutofillManagerTest,
       PasswordRecoveryFlow_DoNotPreviewGroupedBackupSuggestion) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client, nullptr);
  const Suggestion::PasswordSuggestionDetails payload(
      test_username_, PasswordString(std::u16string(test_password_)),
      PasswordString(std::u16string(backup_password_)),
      /*signon_realm=*/"", /*is_cross_domain=*/true);
  const Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      autofill::SuggestionType::kBackupPasswordEntry, test_username_, payload);

  // Grouped backup suggestions should not be previewed to avoid leaking data
  // without user confirmation.
  EXPECT_CALL(*client.mock_driver(), PreviewSuggestion).Times(0);
  password_autofill_manager_->DidSelectSuggestion(suggestion);
  testing::Mock::VerifyAndClearExpectations(client.mock_driver());

  EXPECT_EQ(client.GetUndoPasswordChangeController()->GetState(test_username_),
            PasswordRecoveryState::kRegularFlow);
}

TEST_F(
    PasswordAutofillManagerTest,
    PasswordRecoveryFlow_AuthBeforeFillingEnabled_NoPreviewBackupSuggestion) {
  TestPasswordManagerClient client;
  ON_CALL(*client.GetPasswordFeatureManager(),
          IsBiometricAuthenticationBeforeFillingEnabled)
      .WillByDefault(Return(true));

  InitializePasswordAutofillManager(&client, nullptr);
  const Suggestion::PasswordSuggestionDetails payload(
      test_username_, PasswordString(std::u16string(test_password_)),
      PasswordString(std::u16string(backup_password_)),
      /*signon_realm=*/"", /*is_cross_domain=*/false);
  const Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      autofill::SuggestionType::kBackupPasswordEntry, test_username_, payload);

  EXPECT_CALL(*client.mock_driver(), PreviewSuggestion).Times(0);
  password_autofill_manager_->DidSelectSuggestion(suggestion);
  testing::Mock::VerifyAndClearExpectations(client.mock_driver());
}

TEST_F(PasswordAutofillManagerTest,
       PasswordRecoveryFlow_ClickTroubleSigningInSuggestion) {
  fill_data().preferred_login.backup_password_value = kAliceBackupPassword;
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  const Suggestion::Payload& payload = Suggestion::PasswordSuggestionDetails(
      test_username_, PasswordString(std::u16string(test_password_)),
      PasswordString(std::u16string(backup_password_)),
      /*signon_realm=*/"", /*is_cross_domain=*/false);

  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(backup_password_)), _));
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kBackupPasswordEntry, test_username_,
          payload),
      SuggestionPosition{.multi_index = {0}});
  base::HistogramTester histogram;
  // Clicking on trouble signin in will update the popup.
  EXPECT_CALL(autofill_client, UpdateAutofillSuggestions);
  password_autofill_manager_->DidAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          autofill::SuggestionType::kTroubleSigningInEntry,
          u"Trouble signing in", payload),
      SuggestionPosition{.multi_index = {0}});

  testing::Mock::VerifyAndClearExpectations(client.mock_driver());
  EXPECT_EQ(client.GetUndoPasswordChangeController()->GetState(test_username_),
            PasswordRecoveryState::kIncludeBackup);
  histogram.ExpectUniqueSample(
      kDropdownSelectedHistogram,
      metrics_util::PasswordDropdownSelectedOption::kTroubleSigningIn, 1);
}

TEST_F(PasswordAutofillManagerTest,
       PasswordRecoveryFlow_OnAddPasswordFillDataWithBackupPassword) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client, nullptr);
  auto form_fill_data = fill_data();
  form_fill_data.preferred_login.backup_password_value = u"backup_password";
  form_fill_data.wait_for_username = false;

  password_autofill_manager_->OnAddPasswordFillData(form_fill_data);

  EXPECT_EQ(client.GetUndoPasswordChangeController()->GetState(
                form_fill_data.preferred_login.username_value),
            PasswordRecoveryState::kTroubleSigningIn);
}

TEST_F(PasswordAutofillManagerTest, UpdatePopupIsNoOpForOtherManager) {
  TestPasswordManagerClient client;
  ON_CALL(client, GetFaviconService).WillByDefault(Return(nullptr));

  NiceMock<MockAutofillClient> autofill_client;
  AutofillClient::PopupOpenArgs open_args;
  ON_CALL(autofill_client, ShowAutofillSuggestions)
      .WillByDefault(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));

  NiceMock<MockWebAuthnCredentialsDelegate> webauthn_delegate;
  ON_CALL(client, GetWebAuthnCredentialsDelegateForDriver)
      .WillByDefault(Return(&webauthn_delegate));
  ON_CALL(webauthn_delegate, HasPendingPasskeySelection)
      .WillByDefault(Return(false));

  NiceMock<MockPasswordManagerDriver> driver1;
  NiceMock<MockPasswordManagerDriver> driver2;
  PasswordAutofillManager pam1(&driver1, &autofill_client, &client);
  PasswordAutofillManager pam2(&driver2, &autofill_client, &client);
  ON_CALL(driver1, CanShowAutofillUi).WillByDefault(Return(true));
  ON_CALL(driver2, CanShowAutofillUi).WillByDefault(Return(true));

  autofill::PasswordFormFillData data = CreateTestFormFillData();

  // Populate fill data for both managers.
  // This won't trigger UpdatePopup yet because autofill_client suggestions are
  // empty.
  pam1.OnAddPasswordFillData(data);
  pam2.OnAddPasswordFillData(data);

  // When pam1 shows popup, it should call ShowAutofillSuggestions and delegate
  // to TestAutofillClient to generate a real session ID.
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(testing::DoDefault());

  pam1.MaybeShowPasswordSuggestions(
      autofill::FieldGlobalId(autofill::test::MakeLocalFrameToken(),
                              data.password_element_renderer_id),
      gfx::RectF(0, 0, 10, 10), base::i18n::LEFT_TO_RIGHT);

  // Now pam1 has last_session_id_ set to the generated session ID.
  // We simulate that the client has suggestions.
  std::vector<Suggestion> suggestions;
  suggestions.push_back(autofill::test::CreateAutofillSuggestion(
      autofill::SuggestionType::kPasswordEntry, test_username_));
  autofill_client.set_autofill_suggestions(suggestions);

  EXPECT_CALL(autofill_client, UpdateAutofillSuggestions).Times(0);
  pam2.OnAddPasswordFillData(data);

  EXPECT_CALL(autofill_client, UpdateAutofillSuggestions);
  pam1.OnAddPasswordFillData(data);
}

TEST_F(PasswordAutofillManagerTest, DidAcceptSuggestion_UnlockTrustedVault) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);

  base::HistogramTester histograms;
  EXPECT_CALL(client, StartTrustedVaultKeyRetrieval(
                          trusted_vault::TrustedVaultUserActionTriggerForUMA::
                              kPasswordAutofillDropdown));
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)));

  Suggestion suggestion(
      autofill::SuggestionType::kPendingStateTrustedVaultError);
  suggestion.main_text.value = u"Unlock Google Password Manager";
  password_autofill_manager_->DidAcceptSuggestion(
      suggestion, SuggestionPosition{.multi_index = {0}});

  histograms.ExpectUniqueSample(
      kDropdownSelectedHistogram,
      metrics_util::PasswordDropdownSelectedOption::kUnlockTrustedVault, 1);
}

TEST_F(PasswordAutofillManagerTest,
       DidSelectSuggestion_UnlockTrustedVault_NoPreview) {
  TestPasswordManagerClient client;
  InitializePasswordAutofillManager(&client, nullptr);

  Suggestion suggestion(
      autofill::SuggestionType::kPendingStateTrustedVaultError);
  suggestion.main_text.value = test_username_;

  EXPECT_CALL(*client.mock_driver(), PreviewSuggestion).Times(0);
  password_autofill_manager_->DidSelectSuggestion(suggestion);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
class PasswordAutofillManagerTrustedVaultTest
    : public PasswordAutofillManagerTest {
 protected:
  void SetUp() override {
    PasswordAutofillManagerTest::SetUp();
    autofill_client_.GetAutofillDriverFactory().CreateAndActivate();
    autofill_driver().set_frame_token(frame_token_);
    client_.mock_driver()->set_last_committed_url(GURL(kMainFrameUrl));
    ON_CALL(*client_.mock_driver(), GetAutofillDriver)
        .WillByDefault(Return(&autofill_driver()));
    ON_CALL(client_, GetPasswordManager)
        .WillByDefault(Return(&password_manager_));
    client_.test_sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(
        true);
    InitializePasswordAutofillManager(&client_, &autofill_client_);
  }

  autofill::TestAutofillDriver& autofill_driver() {
    return *autofill_client_.GetAutofillDriverFactory().driver();
  }

  base::test::ScopedFeatureList feature_list_{
      password_manager::features::kPasswordSignInInContextErrorResolution};
  const autofill::LocalFrameToken frame_token_ =
      autofill::test::MakeLocalFrameToken();
  const autofill::FieldRendererId username_renderer_id_{10};
  const autofill::FieldRendererId password_renderer_id_{11};
  const autofill::FieldRendererId other_renderer_id_{12};
  NiceMock<MockAutofillClient> autofill_client_;
  NiceMock<TestPasswordManagerClient> client_;
  NiceMock<MockPasswordManager> password_manager_;
};

TEST_F(PasswordAutofillManagerTrustedVaultTest,
       GetTrustedVaultUnlockSuggestion_LoginForm) {
  PasswordForm login_form;
  login_form.username_element_renderer_id = username_renderer_id_;
  login_form.password_element_renderer_id = password_renderer_id_;
  ON_CALL(password_manager_,
          GetParsedObservedForm(client_.mock_driver(), username_renderer_id_))
      .WillByDefault(Return(&login_form));
  ON_CALL(password_manager_,
          GetParsedObservedForm(client_.mock_driver(), password_renderer_id_))
      .WillByDefault(Return(&login_form));
  ON_CALL(password_manager_,
          GetParsedObservedForm(client_.mock_driver(), other_renderer_id_))
      .WillByDefault(Return(nullptr));

  std::optional<Suggestion> suggestion =
      password_autofill_manager_->GetTrustedVaultUnlockSuggestion(
          {frame_token_, username_renderer_id_});
  ASSERT_TRUE(suggestion.has_value());
  EXPECT_EQ(suggestion->type,
            autofill::SuggestionType::kPendingStateTrustedVaultError);

  // Non-username fields or fields outside a parsed sign-in form return nullopt.
  EXPECT_EQ(password_autofill_manager_->GetTrustedVaultUnlockSuggestion(
                {frame_token_, password_renderer_id_}),
            std::nullopt);
  EXPECT_EQ(password_autofill_manager_->GetTrustedVaultUnlockSuggestion(
                {frame_token_, other_renderer_id_}),
            std::nullopt);
}

TEST_F(PasswordAutofillManagerTrustedVaultTest,
       GetTrustedVaultUnlockSuggestion_SingleUsernameForm) {
  PasswordForm single_username_form;
  single_username_form.username_element_renderer_id = username_renderer_id_;
  ASSERT_TRUE(single_username_form.IsSingleUsername());
  ON_CALL(password_manager_,
          GetParsedObservedForm(client_.mock_driver(), username_renderer_id_))
      .WillByDefault(Return(&single_username_form));

  std::optional<Suggestion> suggestion =
      password_autofill_manager_->GetTrustedVaultUnlockSuggestion(
          {frame_token_, username_renderer_id_});
  ASSERT_TRUE(suggestion.has_value());
  EXPECT_EQ(suggestion->type,
            autofill::SuggestionType::kPendingStateTrustedVaultError);
}

TEST_F(PasswordAutofillManagerTrustedVaultTest,
       GetTrustedVaultUnlockSuggestion_OnlyForFallbackSuppressed) {
  PasswordForm fallback_form;
  fallback_form.only_for_fallback = true;
  fallback_form.username_element_renderer_id = username_renderer_id_;
  fallback_form.password_element_renderer_id = password_renderer_id_;
  ON_CALL(password_manager_,
          GetParsedObservedForm(client_.mock_driver(), username_renderer_id_))
      .WillByDefault(Return(&fallback_form));

  EXPECT_EQ(password_autofill_manager_->GetTrustedVaultUnlockSuggestion(
                {frame_token_, username_renderer_id_}),
            std::nullopt);
}

TEST_F(PasswordAutofillManagerTrustedVaultTest,
       GetTrustedVaultUnlockSuggestion_SignupFormSuppressed) {
  PasswordForm signup_form;
  signup_form.username_element_renderer_id = username_renderer_id_;
  signup_form.new_password_element_renderer_id = autofill::FieldRendererId(13);
  ON_CALL(password_manager_,
          GetParsedObservedForm(client_.mock_driver(), username_renderer_id_))
      .WillByDefault(Return(&signup_form));

  EXPECT_EQ(password_autofill_manager_->GetTrustedVaultUnlockSuggestion(
                {frame_token_, username_renderer_id_}),
            std::nullopt);
}

TEST_F(PasswordAutofillManagerTrustedVaultTest,
       GetTrustedVaultUnlockSuggestion_MismatchedFrameToken) {
  EXPECT_CHECK_DEATH(
      password_autofill_manager_->GetTrustedVaultUnlockSuggestion(
          {autofill::test::MakeLocalFrameToken(), username_renderer_id_}));
}

// Tests that `OnAddPasswordFillData()` does not record `TrustedVaultPromo`
// when another popup is open.
TEST_F(PasswordAutofillManagerTrustedVaultTest,
       OnAddPasswordFillData_DoesNotRecordPromoForOtherPopup) {
  autofill_client_.TestAutofillClient::ShowAutofillSuggestions(
      AutofillClient::PopupOpenArgs(), /*delegate=*/nullptr);
  autofill_client_.set_autofill_suggestions(
      {Suggestion(autofill::SuggestionType::kPendingStateTrustedVaultError)});

  base::HistogramTester histogram_tester;
  EXPECT_CALL(autofill_client_, UpdateAutofillSuggestions).Times(0);
  password_autofill_manager_->OnAddPasswordFillData(CreateTestFormFillData());

  histogram_tester.ExpectTotalCount(kTrustedVaultPromoHistogramName, 0);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

// Tests that `ShowSuggestions` and `DidAcceptSuggestion` handle a null
// `WebAuthnCredentialsDelegate` gracefully (e.g., on iOS when passkey shim
// feature flags are disabled).
TEST_F(PasswordAutofillManagerTest,
       ShowAndAcceptSuggestionsWithNullWebAuthnCredentialsDelegate) {
  TestPasswordManagerClient client;
  NiceMock<MockAutofillClient> autofill_client;
  InitializePasswordAutofillManager(&client, &autofill_client);
  ON_CALL(client, GetWebAuthnCredentialsDelegateForDriver)
      .WillByDefault(Return(nullptr));

  AutofillClient::PopupOpenArgs open_args;
  EXPECT_CALL(autofill_client, ShowAutofillSuggestions)
      .WillOnce(
          SavePopupOpenArgsAndShowSuggestions(autofill_client, open_args));
  password_autofill_manager_->ShowSuggestions(kTriggeringField);

  ASSERT_FALSE(open_args.suggestions.empty());
  EXPECT_CALL(
      *client.mock_driver(),
      FillSuggestion(test_username_,
                     PasswordString(std::u16string(test_password_)), _));
  EXPECT_CALL(
      autofill_client,
      HideSuggestions(autofill::SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(FillingProduct::kPassword)));
  password_autofill_manager_->DidAcceptSuggestion(
      open_args.suggestions[0], SuggestionPosition{.multi_index = {0}});
}

}  // namespace
}  // namespace password_manager
