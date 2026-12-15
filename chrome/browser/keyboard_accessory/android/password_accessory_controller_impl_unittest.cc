// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/keyboard_accessory/android/password_accessory_controller_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/device_info.h"
#include "base/base64.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "base/types/expected.h"
#include "base/types/optional_ref.h"
#include "chrome/browser/android/resource_mapper.h"
#include "chrome/browser/keyboard_accessory/android/accessory_controller.h"
#include "chrome/browser/keyboard_accessory/android/accessory_sheet_enums.h"
#include "chrome/browser/keyboard_accessory/test_utils/android/mock_manual_filling_controller.h"
#include "chrome/browser/password_manager/android/grouped_affiliations/acknowledge_grouped_credential_sheet_controller_test_helper.h"
#include "chrome/browser/password_manager/android/mock_password_manager_error_message_helper_bridge.h"
#include "chrome/browser/password_manager/android/password_generation_controller.h"
#include "chrome/browser/password_manager/android/password_generation_controller_impl.h"
#include "chrome/browser/password_manager/password_manager_test_util.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/password_manager/content/browser/content_password_manager_driver_factory.h"
#include "components/password_manager/core/browser/credential_cache.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/mock_password_manager.h"
#include "components/password_manager/core/browser/mock_webauthn_credentials_delegate.h"
#include "components/password_manager/core/browser/origin_credential_store.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_generation_frame_helper.h"
#include "components/password_manager/core/browser/password_manager_test_utils.h"
#include "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "components/password_manager/core/browser/webauthn_credentials_delegate.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/prefs/pref_service.h"
#include "components/resources/android/theme_resources.h"
#include "components/security_state/core/security_state.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/service/sync_service_utils.h"
#include "components/webauthn/android/cred_man_support.h"
#include "components/webauthn/android/stub_webauthn_client_android.h"
#include "components/webauthn/android/webauthn_cred_man_delegate.h"
#include "components/webauthn/android/webauthn_cred_man_delegate_factory.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {
using autofill::AccessoryAction;
using autofill::AccessorySheetData;
using autofill::AccessorySheetField;
using autofill::AccessorySuggestionType;
using autofill::AccessoryTabType;
using autofill::FooterCommand;
using autofill::UserInfo;
using autofill::mojom::FocusedFieldType;
using base::test::RunOnceCallback;
using device_reauth::MockDeviceAuthenticator;
using password_manager::CreateEntry;
using password_manager::CredentialCache;
using password_manager::MockPasswordManager;
using password_manager::MockPasswordStoreInterface;
using password_manager::OriginCredentialStore;
using password_manager::PasskeyCredential;
using password_manager::PasswordForm;
using password_manager::PasswordGenerationFrameHelper;
using password_manager::PasswordManagerClient;
using password_manager::PasswordManagerDriver;
using password_manager::PasswordManagerInterface;
using password_manager::PasswordStoreBackendError;
using password_manager::PasswordStoreInterface;
using password_manager::PasswordString;
using password_manager::TestPasswordStore;
using testing::_;
using testing::AnyNumber;
using testing::ByMove;
using testing::Eq;
using testing::Mock;
using testing::NiceMock;
using testing::Return;
using testing::ReturnRef;
using testing::SaveArg;
using testing::StrictMock;
using webauthn::CredManSupport;
using webauthn::WebAuthnCredManDelegate;
using FillingSource = ManualFillingController::FillingSource;
using IsFillingSourceAvailable = AccessoryController::IsFillingSourceAvailable;
using IsExactMatch = autofill::UserInfo::IsExactMatch;
using ShouldShowAction = ManualFillingController::ShouldShowAction;
using BackendErrorType = password_manager::PasswordStoreBackendErrorType;
constexpr char kExampleSite[] = "https://example.com";
constexpr char kExampleAndroidApp[] = "android://hash@com.example.android";
constexpr char kExampleHttpSite[] = "http://example.com";
constexpr char16_t kExampleHttpSite16[] = u"http://example.com";
constexpr char kExampleSiteMobile[] = "https://m.example.com";
constexpr char kExampleSignonRealm[] = "https://example.com/";
constexpr char16_t kExampleDomain[] = u"example.com";
constexpr char16_t kUsername[] = u"alice";
constexpr char16_t kPassword[] = u"password123";
const std::vector<PasskeyCredential> kNoPasskeys;

class MockPasswordGenerationController
    : public PasswordGenerationControllerImpl {
 public:
  static void CreateForWebContents(content::WebContents* web_contents);

  explicit MockPasswordGenerationController(content::WebContents* web_contents);

  MOCK_METHOD(void,
              OnGenerationRequested,
              (autofill::password_generation::PasswordGenerationType),
              (override));
};

// static
void MockPasswordGenerationController::CreateForWebContents(
    content::WebContents* web_contents) {
  ASSERT_FALSE(FromWebContents(web_contents));
  web_contents->SetUserData(
      UserDataKey(),
      base::WrapUnique(new MockPasswordGenerationController(web_contents)));
}

MockPasswordGenerationController::MockPasswordGenerationController(
    content::WebContents* web_contents)
    : PasswordGenerationControllerImpl(web_contents) {}

class MockPasswordGenerationFrameHelper : public PasswordGenerationFrameHelper {
 public:
  MockPasswordGenerationFrameHelper(PasswordManagerClient* client,
                                    PasswordManagerDriver* driver)
      : PasswordGenerationFrameHelper(client, driver) {}
  MOCK_METHOD(bool, IsGenerationEnabled, (bool), (const, override));
};

class MockPasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  MockPasswordManagerClient(PasswordStoreInterface* account_password_store,
                            PasswordStoreInterface* profile_password_store)
      : account_password_store_(account_password_store),
        profile_password_store_(profile_password_store) {}

  MOCK_METHOD(void, UpdateFormManagers, (), (override));

  MOCK_METHOD(bool,
              IsSavingAndFillingEnabled,
              (const url::Origin&, base::optional_ref<const GURL>),
              (const, override));

  MOCK_METHOD(bool,
              IsFillingEnabled,
              (const url::Origin&, base::optional_ref<const GURL>),
              (const, override));

  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthenticator>,
              GetDeviceAuthenticator,
              (),
              (override));

  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>,
              GetDeviceAuthAvailabilityChecker,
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

  MOCK_METHOD(password_manager::WebAuthnCredentialsDelegate*,
              GetWebAuthnCredentialsDelegateForDriver,
              (password_manager::PasswordManagerDriver*),
              (override));

  MOCK_METHOD(webauthn::WebAuthnCredManDelegate*,
              GetWebAuthnCredManDelegateForDriver,
              (password_manager::PasswordManagerDriver*),
              (override));

  MOCK_METHOD(const PasswordManagerInterface*,
              GetPasswordManager,
              (),
              (const, override));

  password_manager::PasswordStoreInterface* GetAccountPasswordStore()
      const override {
    return account_password_store_;
  }

  password_manager::PasswordStoreInterface* GetProfilePasswordStore()
      const override {
    return profile_password_store_;
  }

 private:
  raw_ptr<PasswordStoreInterface> account_password_store_;
  raw_ptr<PasswordStoreInterface> profile_password_store_;
};

class MockPasswordManagerDriver
    : public password_manager::StubPasswordManagerDriver {
 public:
  MOCK_METHOD(void,
              FillIntoFocusedField,
              (bool, const std::u16string&),
              (override));
  MOCK_METHOD(PasswordGenerationFrameHelper*,
              GetPasswordGenerationHelper,
              (),
              (override));
  MOCK_METHOD(const url::Origin&,
              GetLastCommittedOrigin,
              (),
              (const, override));
  MOCK_METHOD(bool, IsRenderFrameHostSupported, (), (override));
};

std::u16string password_for_str(const std::u16string& user) {
  return l10n_util::GetStringFUTF16(
      IDS_PASSWORD_MANAGER_ACCESSORY_PASSWORD_DESCRIPTION, user);
}

std::u16string passwords_empty_str(const std::u16string& domain) {
  return l10n_util::GetStringFUTF16(
      IDS_PASSWORD_MANAGER_ACCESSORY_PASSWORD_LIST_EMPTY_MESSAGE, domain);
}

std::u16string trusted_vault_key_retrieval_required_title() {
  return l10n_util::GetStringUTF16(
      IDS_PASSWORD_MANAGER_ACCESSORY_TRUSTED_VAULT_KEY_RETRIEVAL_REQUIRED_MESSAGE);
}

std::u16string no_user_str() {
  return l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_EMPTY_LOGIN);
}

std::u16string show_other_passwords_str() {
  return l10n_util::GetStringUTF16(
      IDS_PASSWORD_MANAGER_ACCESSORY_SELECT_PASSWORD);
}

std::u16string retrieve_trusted_vault_key_str() {
  return l10n_util::GetStringUTF16(
      IDS_PASSWORD_MANAGER_ACCESSORY_RETRIEVE_TRUSTED_VAULT_KEY);
}

std::u16string manage_passwords_str() {
  return l10n_util::GetStringUTF16(
      IDS_PASSWORD_MANAGER_ACCESSORY_ALL_PASSWORDS_LINK);
}

std::u16string manage_passwords_and_passkeys_str() {
  return l10n_util::GetStringUTF16(
      IDS_PASSWORD_MANAGER_ACCESSORY_ALL_PASSWORDS_AND_PASSKEYS_LINK);
}

std::u16string generate_password_str() {
  return l10n_util::GetStringUTF16(
      IDS_PASSWORD_MANAGER_ACCESSORY_GENERATE_PASSWORD_BUTTON_TITLE);
}

std::u16string cross_device_passkeys_str() {
  return l10n_util::GetStringUTF16(
      IDS_PASSWORD_MANAGER_ACCESSORY_USE_DEVICE_PASSKEY);
}

std::u16string select_passkey_str() {
  return l10n_util::GetStringUTF16(
      IDS_PASSWORD_MANAGER_ACCESSORY_SELECT_PASSKEY);
}

// Creates a AccessorySheetDataBuilder object with a "Manage passwords..."
// footer.
AccessorySheetData::Builder PasswordAccessorySheetDataBuilder(
    const std::u16string& user_info_title) {
  return AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                     user_info_title)
      .AppendFooterCommand(manage_passwords_str(),
                           autofill::AccessoryAction::MANAGE_PASSWORDS);
}

AccessorySheetData::Builder PasswordAccessorySheetDataBuilderEmptyTitle() {
  return PasswordAccessorySheetDataBuilder(std::u16string());
}

PasswordForm MakeSavedPassword() {
  PasswordForm form;
  form.signon_realm = std::string(kExampleSite);
  form.url = GURL(kExampleSite);
  form.username_value = kUsername;
  form.password_value = PasswordString(kPassword);
  form.username_element = u"";
  form.in_store = PasswordForm::Store::kProfileStore;
  return form;
}

}  // namespace

class PasswordAccessoryControllerTest : public ChromeRenderViewHostTestHarness {
 public:
  PasswordAccessoryControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    window_android_ = ui::WindowAndroid::CreateForTesting();

    NavigateAndCommit(GURL(kExampleSite));
    FocusWebContentsOnMainFrame();
    web_contents()->WasShown();

    ASSERT_TRUE(web_contents()->GetFocusedFrame());
    ASSERT_EQ(url::Origin::Create(GURL(kExampleSite)),
              web_contents()->GetFocusedFrame()->GetLastCommittedOrigin());

    MockPasswordGenerationController::CreateForWebContents(web_contents());
    mock_pwd_manager_client_ =
        std::make_unique<NiceMock<MockPasswordManagerClient>>(
            CreateInternalAccountPasswordStore(),
            CreateInternalProfilePasswordStore());
    mock_frame_helper_ =
        std::make_unique<NiceMock<MockPasswordGenerationFrameHelper>>(
            mock_pwd_manager_client_.get(), &mock_driver_);
    ON_CALL(mock_driver_, GetPasswordGenerationHelper)
        .WillByDefault(Return(mock_frame_helper_.get()));
    ON_CALL(mock_driver_, IsRenderFrameHostSupported)
        .WillByDefault(Return(true));
    ON_CALL(mock_driver_, GetLastCommittedOrigin)
        .WillByDefault([this]() -> const url::Origin& {
          if (content::RenderFrameHost* rfh =
                  web_contents()->GetFocusedFrame()) {
            return rfh->GetLastCommittedOrigin();
          }
          return empty_origin_;
        });
    ON_CALL(*mock_pwd_manager_client_, GetPasswordManager)
        .WillByDefault(Return(&mock_password_manager_));
    ON_CALL(*mock_pwd_manager_client_, IsFillingEnabled)
        .WillByDefault(Return(true));
    NavigateAndCommit(GURL(kExampleSite));

    webauthn::WebAuthnClientAndroid::SetClient(
        std::make_unique<webauthn::StubWebAuthnClientAndroid>());

    webauthn_credentials_delegate_ = std::make_unique<
        NiceMock<password_manager::MockWebAuthnCredentialsDelegate>>();
    ON_CALL(*webauthn_credentials_delegate(), GetPasskeys)
        .WillByDefault(Return(base::ok(&kNoPasskeys)));
    ON_CALL(*password_client(), GetWebAuthnCredentialsDelegateForDriver)
        .WillByDefault(Return(webauthn_credentials_delegate()));
    ON_CALL(*password_client(), GetWebAuthnCredManDelegateForDriver)
        .WillByDefault(Return(cred_man_delegate()));
    ON_CALL(*webauthn_credentials_delegate(),
            IsSecurityKeyOrHybridFlowAvailable)
        .WillByDefault(Return(false));
    ON_CALL(*password_client()->GetPasswordFeatureManager(),
            IsAccountStorageActive)
        .WillByDefault(Return(false));
    window_android_.get()->get()->AddChild(web_contents()->GetNativeView());

    // Make StrictMock ignore calls to hide the trusted vault key retrieval
    // action - this call happens regularly as a side product of updating other
    // actions.
    EXPECT_CALL(mock_manual_filling_controller_,
                OnAccessoryActionAvailabilityChanged(
                    ShouldShowAction(false),
                    autofill::AccessoryAction::RETRIEVE_TRUSTED_VAULT_KEY))
        .Times(AnyNumber());
  }

  void TearDown() override {
    webauthn::WebAuthnClientAndroid::ClearClientForTesting();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  webauthn::WebAuthnCredManDelegate* cred_man_delegate() {
    return webauthn::WebAuthnCredManDelegateFactory::GetFactory(web_contents())
        ->GetRequestDelegate(web_contents()->GetPrimaryMainFrame());
  }

  void CreateSheetController(
      security_state::SecurityLevel security_level = security_state::SECURE) {
    auto error_message_helper_bridge =
        std::make_unique<MockPasswordManagerErrorMessageHelperBridge>();
    mock_error_message_helper_bridge_ = error_message_helper_bridge.get();

    PasswordAccessoryControllerImpl::CreateForWebContentsForTesting(
        web_contents(), cache(), mock_manual_filling_controller_.AsWeakPtr(),
        mock_pwd_manager_client_.get(),
        base::BindRepeating(&PasswordAccessoryControllerTest::GetBaseDriver,
                            base::Unretained(this)),
        grouped_credential_sheet_test_helper.CreateController(),
        std::move(error_message_helper_bridge));

    controller()->RegisterFillingSourceObserver(filling_source_observer_.Get());
    controller()->SetSecurityLevelForTesting(security_level);
  }

  void SetUpForShowAllPasswords(
      const GURL& url = GURL(kExampleSite),
      security_state::SecurityLevel security_level = security_state::SECURE) {
    password_manager::ContentPasswordManagerDriverFactory::CreateForWebContents(
        web_contents(), password_client());
    NavigateAndCommit(url);
    FocusWebContentsOnMainFrame();
    CreateSheetController(security_level);
    controller()->RefreshSuggestionsForField(
        FocusedFieldType::kFillablePasswordField,
        /*is_field_eligible_for_manual_generation=*/false);
  }

  PasswordAccessoryControllerImpl* controller() {
    return PasswordAccessoryControllerImpl::FromWebContents(web_contents());
  }

  password_manager::CredentialCache* cache() { return &credential_cache_; }

  MockPasswordManagerClient* password_client() {
    return mock_pwd_manager_client_.get();
  }

  MockPasswordManagerDriver* driver() { return &mock_driver_; }

  void set_driver(password_manager::PasswordManagerDriver* driver) {
    current_driver_ = driver;
  }

  MockPasswordGenerationFrameHelper& frame_helper() {
    return *mock_frame_helper_;
  }

  MockPasswordManager& password_manager() { return mock_password_manager_; }

  password_manager::MockWebAuthnCredentialsDelegate*
  webauthn_credentials_delegate() {
    return webauthn_credentials_delegate_.get();
  }

  autofill::TestContentAutofillClient& autofill_client() {
    return *autofill_client_injector_[web_contents()];
  }

 protected:
  virtual PasswordStoreInterface* CreateInternalAccountPasswordStore() {
    mock_account_password_store_ =
        base::MakeRefCounted<NiceMock<MockPasswordStoreInterface>>();
    return mock_account_password_store_.get();
  }

  virtual PasswordStoreInterface* CreateInternalProfilePasswordStore() {
    mock_profile_password_store_ =
        base::MakeRefCounted<NiceMock<MockPasswordStoreInterface>>();
    return mock_profile_password_store_.get();
  }

  base::test::ScopedFeatureList features_;
  StrictMock<MockManualFillingController> mock_manual_filling_controller_;
  base::MockCallback<AccessoryController::FillingSourceObserver>
      filling_source_observer_;
  AcknowledgeGroupedCredentialSheetControllerTestHelper
      grouped_credential_sheet_test_helper;
  raw_ptr<MockPasswordManagerErrorMessageHelperBridge>
      mock_error_message_helper_bridge_;
  scoped_refptr<MockPasswordStoreInterface> mock_account_password_store_;
  scoped_refptr<MockPasswordStoreInterface> mock_profile_password_store_;

 private:
  password_manager::PasswordManagerDriver* GetBaseDriver(
      content::WebContents*) {
    return current_driver_;
  }

  password_manager::CredentialCache credential_cache_;
  std::unique_ptr<MockPasswordManagerClient> mock_pwd_manager_client_;
  NiceMock<MockPasswordManagerDriver> mock_driver_;
  raw_ptr<password_manager::PasswordManagerDriver> current_driver_ =
      &mock_driver_;
  url::Origin empty_origin_;
  NiceMock<MockPasswordManager> mock_password_manager_;
  std::unique_ptr<MockPasswordGenerationFrameHelper> mock_frame_helper_;
  std::unique_ptr<password_manager::MockWebAuthnCredentialsDelegate>
      webauthn_credentials_delegate_;
  autofill::TestAutofillClientInjector<
      NiceMock<autofill::TestContentAutofillClient>>
      autofill_client_injector_;
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting>
      window_android_;
};

TEST_F(PasswordAccessoryControllerTest, IsNotRecreatedForSameWebContents) {
  CreateSheetController();
  PasswordAccessoryControllerImpl* initial_controller =
      PasswordAccessoryControllerImpl::FromWebContents(web_contents());
  EXPECT_NE(nullptr, initial_controller);
  PasswordAccessoryControllerImpl::CreateForWebContents(web_contents(),
                                                        cache());
  EXPECT_EQ(PasswordAccessoryControllerImpl::FromWebContents(web_contents()),
            initial_controller);
}

TEST_F(PasswordAccessoryControllerTest, TransformsMatchesToSuggestions) {
  CreateSheetController();
  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(controller()->GetSheetData(),
            PasswordAccessorySheetDataBuilderEmptyTitle()
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Ben", u"Ben", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"S3cur3", password_for_str(u"Ben"), true, false)
                .Build());
}

TEST_F(PasswordAccessoryControllerTest, HintsToEmptyUserNames) {
  CreateSheetController();
  std::vector<PasswordForm> matches = {CreateEntry(
      "", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(
      controller()->GetSheetData(),
      PasswordAccessorySheetDataBuilderEmptyTitle()
          .AddUserInfo(kExampleSite)
          .AppendField(AccessorySuggestionType::kCredentialUsername,
                       no_user_str(), no_user_str(), false, false)
          .AppendField(AccessorySuggestionType::kCredentialPassword, u"S3cur3",
                       password_for_str(no_user_str()), true, false)
          .Build());
}

TEST_F(PasswordAccessoryControllerTest, SortsAlphabeticalDuringTransform) {
  CreateSheetController();
  std::vector<PasswordForm> matches = {
      CreateEntry("Ben", "S3cur3", GURL(kExampleSite),
                  affiliations::MatchType::kExact),
      CreateEntry("Zebra", "M3h", GURL(kExampleSite),
                  affiliations::MatchType::kExact),
      CreateEntry("Alf", "PWD", GURL(kExampleSite),
                  affiliations::MatchType::kExact),
      CreateEntry("Cat", "M1@u", GURL(kExampleSite),
                  affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(controller()->GetSheetData(),
            PasswordAccessorySheetDataBuilderEmptyTitle()
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Alf", u"Alf", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"PWD", password_for_str(u"Alf"), true, false)
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Ben", u"Ben", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"S3cur3", password_for_str(u"Ben"), true, false)
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Cat", u"Cat", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"M1@u", password_for_str(u"Cat"), true, false)
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Zebra", u"Zebra", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"M3h", password_for_str(u"Zebra"), true, false)
                .Build());
}

TEST_F(PasswordAccessoryControllerTest, RepeatsSuggestionsForSameFrame) {
  CreateSheetController();
  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  // Pretend that any input in the same frame was focused.
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(controller()->GetSheetData(),
            PasswordAccessorySheetDataBuilderEmptyTitle()
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Ben", u"Ben", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"S3cur3", password_for_str(u"Ben"), true, false)
                .Build());
}

TEST_F(PasswordAccessoryControllerTest, ProvidesEmptySuggestionsMessage) {
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(
      controller()->GetSheetData(),
      PasswordAccessorySheetDataBuilder(passwords_empty_str(kExampleDomain))
          .Build());
}

TEST_F(PasswordAccessoryControllerTest, PasswordFieldChangesSuggestionType) {
  CreateSheetController();
  std::vector<password_manager::PasswordForm> matches = {
      CreateEntry("Ben", "S3cur3", GURL(kExampleSite),
                  affiliations::MatchType::kExact),
      CreateEntry("", "p455w0rd", GURL(kExampleSite),
                  affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  // Pretend a username field was focused. This should result in non-interactive
  // suggestion.
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(controller()->GetSheetData(),
            PasswordAccessorySheetDataBuilderEmptyTitle()
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"No username", u"No username", false, false)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"p455w0rd", password_for_str(u"No username"),
                             true, false)
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Ben", u"Ben", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"S3cur3", password_for_str(u"Ben"), true, false)
                .Build());

  // Pretend that we focus a password field now: By triggering a refresh with
  // |is_password_field| set to true, all suggestions other than the empty
  // username should become interactive.
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  EXPECT_EQ(controller()->GetSheetData(),
            PasswordAccessorySheetDataBuilderEmptyTitle()
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"No username", u"No username", false, false)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"p455w0rd", password_for_str(u"No username"),
                             true, true)
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Ben", u"Ben", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"S3cur3", password_for_str(u"Ben"), true, true)
                .Build());
}

TEST_F(PasswordAccessoryControllerTest, CacheChangesReplacePasswords) {
  CreateSheetController();
  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);
  EXPECT_EQ(controller()->GetSheetData(),
            PasswordAccessorySheetDataBuilderEmptyTitle()
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Ben", u"Ben", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"S3cur3", password_for_str(u"Ben"), true, false)
                .Build());

  std::vector<PasswordForm> changed_matches = {CreateEntry(
      "Alf", "M3lm4k", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      changed_matches, CredentialCache::IsOriginBlocklisted(false),
      std::nullopt, url::Origin::Create(GURL(kExampleSite)));
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);
  EXPECT_EQ(controller()->GetSheetData(),
            PasswordAccessorySheetDataBuilderEmptyTitle()
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Alf", u"Alf", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"M3lm4k", password_for_str(u"Alf"), true, false)
                .Build());
}

TEST_F(PasswordAccessoryControllerTest, SetsTitleForPSLMatchedOriginsInV2) {
  CreateSheetController();
  std::vector<PasswordForm> matches = {
      CreateEntry("Ben", "S3cur3", GURL(kExampleSite),
                  affiliations::MatchType::kExact),
      CreateEntry("Alf", "R4nd0m", GURL(kExampleSiteMobile),
                  affiliations::MatchType::kPSL)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(controller()->GetSheetData(),
            PasswordAccessorySheetDataBuilderEmptyTitle()
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Ben", u"Ben",
                             /*is_obfuscated=*/false, /*selectable=*/true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"S3cur3", password_for_str(u"Ben"),
                             /*is_obfuscated=*/true, /*selectable=*/false)
                .AddUserInfo(kExampleSiteMobile, IsExactMatch(false))
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Alf", u"Alf",
                             /*is_obfuscated=*/false, /*selectable=*/true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"R4nd0m", password_for_str(u"Alf"),
                             /*is_obfuscated=*/true, /*selectable=*/false)
                .Build());
}

TEST_F(PasswordAccessoryControllerTest, UnfillableFieldClearsSuggestions) {
  CreateSheetController();
  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  // Pretend a username field was focused. This should result in non-emtpy
  // suggestions.
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(controller()->GetSheetData(),
            PasswordAccessorySheetDataBuilderEmptyTitle()
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Ben", u"Ben", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"S3cur3", password_for_str(u"Ben"), true, false)
                .Build());

  // Pretend that the focus was lost or moved to an unfillable field. Now, only
  // the empty state message should be sent.
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kUnfillableElement,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(
      controller()->GetSheetData(),
      PasswordAccessorySheetDataBuilder(passwords_empty_str(kExampleDomain))
          .Build());
}

TEST_F(PasswordAccessoryControllerTest, NavigatingMainFrameClearsSuggestions) {
  CreateSheetController();
  // Set any, non-empty password list and pretend a username field was focused.
  // This should result in non-emtpy suggestions.
  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(controller()->GetSheetData(),
            PasswordAccessorySheetDataBuilderEmptyTitle()
                .AddUserInfo(kExampleSite)
                .AppendField(AccessorySuggestionType::kCredentialUsername,
                             u"Ben", u"Ben", false, true)
                .AppendField(AccessorySuggestionType::kCredentialPassword,
                             u"S3cur3", password_for_str(u"Ben"), true, false)
                .Build());

  // Pretend that the focus was lost or moved to an unfillable field.
  NavigateAndCommit(GURL("https://random.other-site.org/"));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kUnfillableElement,
      /*is_field_eligible_for_manual_generation=*/false);

  // Now, only the empty state message should be sent.
  EXPECT_EQ(controller()->GetSheetData(),
            PasswordAccessorySheetDataBuilder(
                passwords_empty_str(u"random.other-site.org"))
                .Build());
}

TEST_F(PasswordAccessoryControllerTest, OnAutomaticGenerationRequested) {
  CreateSheetController();
  MockPasswordGenerationController* mock_pwd_generation_controller =
      static_cast<MockPasswordGenerationController*>(
          PasswordGenerationController::GetIfExisting(web_contents()));
  EXPECT_CALL(
      *mock_pwd_generation_controller,
      OnGenerationRequested(
          autofill::password_generation::PasswordGenerationType::kAutomatic));
  controller()->OnGenerationRequested(
      autofill::password_generation::PasswordGenerationType::kAutomatic);
}

TEST_F(PasswordAccessoryControllerTest, AddsGenerationCommandWhenAvailable) {
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  ON_CALL(password_manager(), HaveFormManagersReceivedData)
      .WillByDefault(Return(true));
  ON_CALL(frame_helper(), IsGenerationEnabled).WillByDefault(Return(true));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleDomain))
          .AppendFooterCommand(
              generate_password_str(),
              autofill::AccessoryAction::GENERATE_PASSWORD_MANUAL)
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());
}

// Tests that `is_field_eligible_for_manual_generation` forces to show manual
// password generation option.
TEST_F(PasswordAccessoryControllerTest,
       AddsGenerationCommandWhenAvailableOnTextField) {
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  ON_CALL(password_manager(), HaveFormManagersReceivedData)
      .WillByDefault(Return(true));
  ON_CALL(frame_helper(), IsGenerationEnabled).WillByDefault(Return(true));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableNonSearchField,
      /*is_field_eligible_for_manual_generation=*/true);

  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleDomain))
          .AppendFooterCommand(
              generate_password_str(),
              autofill::AccessoryAction::GENERATE_PASSWORD_MANUAL)
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());
}

TEST_F(PasswordAccessoryControllerTest,
       NoGenerationCommandIfGenerationIsNotEnabled) {
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  ON_CALL(password_manager(), HaveFormManagersReceivedData)
      .WillByDefault(Return(false));
  ON_CALL(frame_helper(), IsGenerationEnabled).WillByDefault(Return(true));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(
      controller()->GetSheetData(),
      PasswordAccessorySheetDataBuilder(passwords_empty_str(kExampleDomain))
          .Build());
}

TEST_F(PasswordAccessoryControllerTest, NoGenerationCommandIfNoFormsReceived) {
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  ON_CALL(password_manager(), HaveFormManagersReceivedData)
      .WillByDefault(Return(true));
  ON_CALL(frame_helper(), IsGenerationEnabled).WillByDefault(Return(false));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(
      controller()->GetSheetData(),
      PasswordAccessorySheetDataBuilder(passwords_empty_str(kExampleDomain))
          .Build());
}

TEST_F(PasswordAccessoryControllerTest, OnManualGenerationRequested) {
  CreateSheetController();
  MockPasswordGenerationController* mock_pwd_generation_controller =
      static_cast<MockPasswordGenerationController*>(
          PasswordGenerationController::GetIfExisting(web_contents()));
  EXPECT_CALL(mock_manual_filling_controller_, Hide());
  EXPECT_CALL(
      *mock_pwd_generation_controller,
      OnGenerationRequested(
          autofill::password_generation::PasswordGenerationType::kManual));
  controller()->OnOptionSelected(AccessoryAction::GENERATE_PASSWORD_MANUAL);
}

TEST_F(PasswordAccessoryControllerTest, AddsSaveToggleIfIsBlocklisted) {
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(true), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));
  ON_CALL(*password_client(),
          IsSavingAndFillingEnabled(url::Origin::Create(GURL(kExampleSite)), _))
      .WillByDefault(Return(true));

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  EXPECT_EQ(
      controller()->GetSheetData(),
      PasswordAccessorySheetDataBuilder(passwords_empty_str(kExampleDomain))
          .SetOptionToggle(
              l10n_util::GetStringUTF16(IDS_PASSWORD_SAVING_STATUS_TOGGLE),
              false, autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS)
          .Build());
}

TEST_F(PasswordAccessoryControllerTest,
       NoSaveToggleIfIsBlocklistedAndSavingDisabled) {
  CreateSheetController();

  // Simulate saving being disabled (e.g. being in incognito or having password
  // saving disabled from settings).
  ON_CALL(*password_client(),
          IsSavingAndFillingEnabled(url::Origin::Create(GURL(kExampleSite)), _))
      .WillByDefault(Return(false));

  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(true), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(false)));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  EXPECT_EQ(
      controller()->GetSheetData(),
      PasswordAccessorySheetDataBuilder(passwords_empty_str(kExampleDomain))
          .Build());
}

TEST_F(PasswordAccessoryControllerTest, AddsSaveToggleIfWasBlocklisted) {
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(true), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));
  // Simulate unblocklisting.
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));
  ON_CALL(*password_client(),
          IsSavingAndFillingEnabled(url::Origin::Create(GURL(kExampleSite)), _))
      .WillByDefault(Return(true));

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  EXPECT_EQ(
      controller()->GetSheetData(),
      PasswordAccessorySheetDataBuilder(passwords_empty_str(kExampleDomain))
          .SetOptionToggle(
              l10n_util::GetStringUTF16(IDS_PASSWORD_SAVING_STATUS_TOGGLE),
              true, autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS)
          .Build());
}

TEST_F(PasswordAccessoryControllerTest, AddsSaveToggleOnAnyFieldIfBlocked) {
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(true), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));
  ON_CALL(*password_client(),
          IsSavingAndFillingEnabled(url::Origin::Create(GURL(kExampleSite)), _))
      .WillByDefault(Return(true));

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableNonSearchField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(
      controller()->GetSheetData(),
      PasswordAccessorySheetDataBuilder(passwords_empty_str(kExampleDomain))
          .SetOptionToggle(
              l10n_util::GetStringUTF16(IDS_PASSWORD_SAVING_STATUS_TOGGLE),
              false, autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS)
          .Build());
}

TEST_F(PasswordAccessoryControllerTest,
       RecordsAccessoryImpressionsForBlocklisted) {
  CreateSheetController();

  base::HistogramTester histogram_tester;

  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(true), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));
  ON_CALL(*password_client(),
          IsSavingAndFillingEnabled(url::Origin::Create(GURL(kExampleSite)), _))
      .WillByDefault(Return(true));

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  histogram_tester.ExpectUniqueSample(
      "KeyboardAccessory.DisabledSavingAccessoryImpressions", true, 1);
}

TEST_F(PasswordAccessoryControllerTest, NoAccessoryImpressionsIfUnblocklisted) {
  CreateSheetController();
  base::HistogramTester histogram_tester;

  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(true), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));
  // Simulate unblocklisting.
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  ON_CALL(*password_client(),
          IsSavingAndFillingEnabled(url::Origin::Create(GURL(kExampleSite)), _))
      .WillByDefault(Return(true));
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  histogram_tester.ExpectTotalCount(
      "KeyboardAccessory.DisabledSavingAccessoryImpressions", 0);
}

TEST_F(PasswordAccessoryControllerTest, SavePasswordsToggledUpdatesCache) {
  CreateSheetController();
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);
  url::Origin example_origin = url::Origin::Create(GURL(kExampleSite));
  EXPECT_CALL(*password_client(), UpdateFormManagers);
  controller()->OnToggleChanged(
      autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS, true);
}

TEST_F(PasswordAccessoryControllerTest,
       SavePasswordsEnabledUpdatesAccountStore) {
  ON_CALL(*password_client()->GetPasswordFeatureManager(),
          IsAccountStorageActive)
      .WillByDefault(Return(true));
  CreateSheetController();
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);
  password_manager::PasswordFormDigest form_digest(
      PasswordForm::Scheme::kHtml, kExampleSignonRealm, GURL(kExampleSite));
  EXPECT_CALL(*mock_account_password_store_, Unblocklist(form_digest, _));
  controller()->OnToggleChanged(
      autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS, true);
}

TEST_F(PasswordAccessoryControllerTest,
       SavePasswordsEnabledUpdatesProfileStore) {
  CreateSheetController();
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);
  password_manager::PasswordFormDigest form_digest(
      PasswordForm::Scheme::kHtml, kExampleSignonRealm, GURL(kExampleSite));
  EXPECT_CALL(*mock_profile_password_store_, Unblocklist(form_digest, _));
  controller()->OnToggleChanged(
      autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS, true);
}

TEST_F(PasswordAccessoryControllerTest,
       SavePasswordsDisabledUpdatesAccountStore) {
  ON_CALL(*password_client()->GetPasswordFeatureManager(),
          IsAccountStorageActive)
      .WillByDefault(Return(true));
  CreateSheetController();
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);
  PasswordForm expected_form;
  expected_form.blocked_by_user = true;
  expected_form.scheme = PasswordForm::Scheme::kHtml;
  expected_form.signon_realm = kExampleSignonRealm;
  expected_form.url = GURL(kExampleSite);
  expected_form.date_created = base::Time::Now();
  EXPECT_CALL(*mock_account_password_store_,
              AddLogin(password_manager::EqStoredCredential(expected_form), _));
  controller()->OnToggleChanged(
      autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS, false);
}

TEST_F(PasswordAccessoryControllerTest,
       SavePasswordsDisabledUpdatesProfileStore) {
  CreateSheetController();
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);
  PasswordForm expected_form;
  expected_form.blocked_by_user = true;
  expected_form.scheme = PasswordForm::Scheme::kHtml;
  expected_form.signon_realm = kExampleSignonRealm;
  expected_form.url = GURL(kExampleSite);
  expected_form.date_created = base::Time::Now();
  EXPECT_CALL(*mock_profile_password_store_,
              AddLogin(password_manager::EqStoredCredential(expected_form), _));
  controller()->OnToggleChanged(
      autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS, false);
}

TEST_F(PasswordAccessoryControllerTest,
       SavePasswordsToggleIgnoredIfFocusedOriginChanged) {
  CreateSheetController();
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);

  // Simulate the focused frame's origin changing (e.g. to a cross-origin frame)
  // without refreshing the accessory sheet suggestions.
  NavigateAndCommit(GURL("https://random.other-site.org/"));

  EXPECT_CALL(*mock_profile_password_store_, Unblocklist).Times(0);
  EXPECT_CALL(*mock_profile_password_store_, AddLogin).Times(0);
  EXPECT_CALL(*password_client(), UpdateFormManagers).Times(0);
  controller()->OnToggleChanged(
      autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS, true);
  controller()->OnToggleChanged(
      autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS, false);
}

TEST_F(PasswordAccessoryControllerTest, FillsUsername) {
  CreateSheetController();
  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  AccessorySheetField selected_field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCredentialUsername)
          .SetDisplayText(u"Ben")
          .SetSelectable(true)
          .Build();
  EXPECT_CALL(*driver(),
              FillIntoFocusedField(selected_field.is_obfuscated(),
                                   Eq(selected_field.display_text())));
  controller()->OnFillingTriggered(autofill::FieldGlobalId(), selected_field);
}

class PasswordAccessoryControllerReauthTest
    : public base::test::WithFeatureOverride,
      public PasswordAccessoryControllerTest {
 public:
  PasswordAccessoryControllerReauthTest()
      : base::test::WithFeatureOverride(
            password_manager::features::kDeviceReauthRefactor) {}

  bool is_refactor_enabled() const { return IsParamFeatureEnabled(); }
};

TEST_P(PasswordAccessoryControllerReauthTest, FillsPasswordIfNoAuthAvailable) {
  // Auth is required to fill passwords in Android automotive.
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }

  CreateSheetController();
  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  AccessorySheetField selected_field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCredentialPassword)
          .SetDisplayText(u"S3cur3")
          .SetIsObfuscated(true)
          .SetSelectable(true)
          .Build();

  auto mock_authenticator = std::make_unique<MockDeviceAuthenticator>();
  auto* mock_authenticator_ptr = mock_authenticator.get();
  EXPECT_CALL(*mock_authenticator_ptr, AuthenticateWithMessage).Times(0);
  EXPECT_CALL(*mock_authenticator_ptr, Cancel).Times(0);

  ON_CALL(*password_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(false));
  ON_CALL(*password_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(false));
  EXPECT_CALL(*password_client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(*password_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  if (is_refactor_enabled()) {
    EXPECT_CALL(*password_client(), GetDeviceAuthenticator).Times(0);
  } else {
    EXPECT_CALL(*password_client(), GetDeviceAuthenticator)
        .WillOnce(Return(ByMove(std::move(mock_authenticator))));
  }
  EXPECT_CALL(*driver(),
              FillIntoFocusedField(selected_field.is_obfuscated(),
                                   Eq(selected_field.display_text())));
  controller()->OnFillingTriggered(autofill::FieldGlobalId(), selected_field);
}

TEST_P(PasswordAccessoryControllerReauthTest, FillsPasswordIfAuthSuccessful) {
  features_.InitAndEnableFeature(
      password_manager::features::kBiometricTouchToFill);
  CreateSheetController();

  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  AccessorySheetField selected_field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCredentialPassword)
          .SetDisplayText(u"S3cur3")
          .SetIsObfuscated(true)
          .SetSelectable(true)
          .Build();

  auto mock_authenticator = std::make_unique<MockDeviceAuthenticator>();
  auto* mock_authenticator_ptr = mock_authenticator.get();

  ON_CALL(*password_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(*password_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(*password_client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(*password_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(*mock_authenticator_ptr, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(/*auth_succeeded=*/true));

  EXPECT_CALL(*password_client(), GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(mock_authenticator))))
      .RetiresOnSaturation();

  EXPECT_CALL(*driver(),
              FillIntoFocusedField(selected_field.is_obfuscated(),
                                   Eq(selected_field.display_text())));
  controller()->OnFillingTriggered(autofill::FieldGlobalId(), selected_field);
}

TEST_P(PasswordAccessoryControllerReauthTest, DoesntFillPasswordIfAuthFails) {
  features_.InitAndEnableFeature(
      password_manager::features::kBiometricTouchToFill);
  CreateSheetController();

  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  AccessorySheetField selected_field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCredentialPassword)
          .SetDisplayText(u"S3cur3")
          .SetIsObfuscated(true)
          .SetSelectable(true)
          .Build();

  auto mock_authenticator = std::make_unique<MockDeviceAuthenticator>();
  auto* mock_authenticator_ptr = mock_authenticator.get();

  ON_CALL(*password_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(*password_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(*password_client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(*password_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(*mock_authenticator_ptr, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(/*auth_succeeded=*/false));

  EXPECT_CALL(*password_client(), GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(mock_authenticator))))
      .RetiresOnSaturation();

  EXPECT_CALL(*driver(),
              FillIntoFocusedField(selected_field.is_obfuscated(),
                                   Eq(selected_field.display_text())))
      .Times(0);
  controller()->OnFillingTriggered(autofill::FieldGlobalId(), selected_field);
}

TEST_P(PasswordAccessoryControllerReauthTest, CancelsOngoingAuthIfDestroyed) {
  features_.InitAndEnableFeature(
      password_manager::features::kBiometricTouchToFill);
  CreateSheetController();

  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  AccessorySheetField selected_field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCredentialPassword)
          .SetDisplayText(u"S3cur3")
          .SetIsObfuscated(true)
          .SetSelectable(true)
          .Build();

  auto mock_authenticator = std::make_unique<MockDeviceAuthenticator>();
  auto* mock_authenticator_ptr = mock_authenticator.get();

  ON_CALL(*password_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(*password_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(*password_client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(*password_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(*mock_authenticator_ptr, AuthenticateWithMessage);

  EXPECT_CALL(*password_client(), GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(mock_authenticator))))
      .RetiresOnSaturation();

  EXPECT_CALL(*driver(),
              FillIntoFocusedField(selected_field.is_obfuscated(),
                                   Eq(selected_field.display_text())))
      .Times(0);
  controller()->OnFillingTriggered(autofill::FieldGlobalId(), selected_field);

  EXPECT_CALL(*mock_authenticator_ptr, Cancel());
}

// Verifies that destroying the controller while reauthentication is in progress
// cancels authentication and ignores the authentication callback when
// `Cancel()` invokes it synchronously.
TEST_P(PasswordAccessoryControllerReauthTest,
       DoesNotInvokeAuthCallbackWhenCanceledDuringDestruction) {
  CreateSheetController();

  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  AccessorySheetField selected_field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCredentialPassword)
          .SetDisplayText(u"S3cur3")
          .SetIsObfuscated(true)
          .SetSelectable(true)
          .Build();

  auto mock_authenticator = std::make_unique<MockDeviceAuthenticator>();
  auto* mock_authenticator_ptr = mock_authenticator.get();
  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;

  ON_CALL(*password_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(*password_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(*password_client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(*password_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(*mock_authenticator_ptr, AuthenticateWithMessage)
      .WillOnce(MoveArg<1>(&auth_callback));

  EXPECT_CALL(*password_client(), GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(mock_authenticator))))
      .RetiresOnSaturation();

  EXPECT_CALL(*driver(),
              FillIntoFocusedField(selected_field.is_obfuscated(),
                                   Eq(selected_field.display_text())))
      .Times(0);
  controller()->OnFillingTriggered(autofill::FieldGlobalId(), selected_field);
  ASSERT_TRUE(auth_callback);

  Mock::VerifyAndClearExpectations(mock_authenticator_ptr);
  EXPECT_CALL(*mock_authenticator_ptr, Cancel()).WillOnce([&auth_callback]() {
    EXPECT_TRUE(auth_callback.IsCancelled());
    std::move(auth_callback).Run(/*success=*/false);
  });

  mock_error_message_helper_bridge_ = nullptr;
  DeleteContents();
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(PasswordAccessoryControllerReauthTest);

TEST_F(PasswordAccessoryControllerTest,
       ShowsAcknowledgementBeforeFillingGroupedPassword) {
  CreateSheetController();

  PasswordForm form;
  form.username_value = u"Ben";
  form.password_value = PasswordString(u"S3cur3");
  form.signon_realm = kExampleAndroidApp;
  form.match_type = affiliations::MatchType::kGrouped;
  form.app_display_name = "Example android app";
  std::vector<PasswordForm> matches = {form};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  AccessorySheetField selected_field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCredentialPassword)
          .SetDisplayText(u"S3cur3")
          .SetIsObfuscated(true)
          .SetSelectable(true)
          .Build();

  // Should not call `driver()->FillIntoFocusedField` yet. Should show ack sheet
  // instead.
  base::OnceCallback<void(bool)> callback;
  EXPECT_CALL(*grouped_credential_sheet_test_helper.jni_bridge(),
              Show(_, form.app_display_name));
  EXPECT_CALL(*driver(), FillIntoFocusedField).Times(0);
  controller()->OnFillingTriggered(autofill::FieldGlobalId(), selected_field);

  // Ack sheet is accepted; should call `driver()->FillIntoFocusedField` now.
  EXPECT_CALL(*driver(), FillIntoFocusedField);
  grouped_credential_sheet_test_helper.DismissSheet(
      AcknowledgeGroupedCredentialSheetBridge::DismissReason::kAccept);
}

TEST_F(PasswordAccessoryControllerTest,
       DoesNotFillIfAcknowledgementDeclinedForGroupedPassword) {
  CreateSheetController();

  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kGrouped)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  AccessorySheetField selected_field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCredentialPassword)
          .SetDisplayText(u"S3cur3")
          .SetIsObfuscated(true)
          .SetSelectable(true)
          .Build();

  // Should not call `driver()->FillIntoFocusedField` yet. Should show ack sheet
  // instead.
  base::OnceCallback<void(bool)> callback;
  EXPECT_CALL(*grouped_credential_sheet_test_helper.jni_bridge(), Show);
  EXPECT_CALL(*driver(), FillIntoFocusedField).Times(0);
  controller()->OnFillingTriggered(autofill::FieldGlobalId(), selected_field);

  // Ack sheet is dismissed; should not call `driver()->FillIntoFocusedField`.
  EXPECT_CALL(*driver(), FillIntoFocusedField).Times(0);
  grouped_credential_sheet_test_helper.DismissSheet(
      AcknowledgeGroupedCredentialSheetBridge::DismissReason::kIgnore);
}

TEST_F(PasswordAccessoryControllerTest,
       DontShowAcknowledgementBeforeFillingGroupedUsername) {
  CreateSheetController();

  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kGrouped)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  AccessorySheetField selected_field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCredentialUsername)
          .SetDisplayText(u"Ben")
          .SetIsObfuscated(false)
          .SetSelectable(true)
          .Build();

  EXPECT_CALL(*grouped_credential_sheet_test_helper.jni_bridge(), Show)
      .Times(0);
  EXPECT_CALL(*driver(), FillIntoFocusedField);
  controller()->OnFillingTriggered(autofill::FieldGlobalId(), selected_field);
}

TEST_F(PasswordAccessoryControllerTest,
       DontFillIfFocusChangedAfterAcknowledgement) {
  CreateSheetController();

  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kGrouped)};
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);

  AccessorySheetField selected_field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCredentialPassword)
          .SetDisplayText(u"S3cur3")
          .SetIsObfuscated(true)
          .SetSelectable(true)
          .Build();

  // Should not call `driver()->FillIntoFocusedField` yet. Should show ack sheet
  // instead.
  EXPECT_CALL(*grouped_credential_sheet_test_helper.jni_bridge(), Show);
  EXPECT_CALL(*driver(), FillIntoFocusedField).Times(0);
  controller()->OnFillingTriggered(autofill::FieldGlobalId(), selected_field);

  // Pretend that the focus was lost or moved to an unfillable field.
  NavigateAndCommit(GURL("https://random.other-site.org/"));

  // Ack sheet is accepted; should call `driver()->FillIntoFocusedField` now.
  EXPECT_CALL(*driver(), FillIntoFocusedField).Times(0);
  grouped_credential_sheet_test_helper.DismissSheet(
      AcknowledgeGroupedCredentialSheetBridge::DismissReason::kAccept);
}

TEST_F(PasswordAccessoryControllerTest, ShowCredManReentry) {
  WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      CredManSupport::FULL_UNLESS_INAPPLICABLE);
  CreateSheetController();
  cred_man_delegate()->OnCredManConditionalRequestPending(
      /*has_results=*/true, base::RepeatingCallback<void(bool)>());

  EXPECT_CALL(mock_manual_filling_controller_,
              OnAccessoryActionAvailabilityChanged(
                  ShouldShowAction(true),
                  autofill::AccessoryAction::CREDMAN_CONDITIONAL_UI_REENTRY));

  controller()->UpdateCredManReentryUi(
      autofill::mojom::FocusedFieldType::kFillableUsernameField);
}

TEST_F(PasswordAccessoryControllerTest, HideCredManReentryWithoutResult) {
  WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      CredManSupport::FULL_UNLESS_INAPPLICABLE);
  CreateSheetController();
  cred_man_delegate()->OnCredManConditionalRequestPending(
      /*has_results=*/false, base::RepeatingCallback<void(bool)>());

  EXPECT_CALL(mock_manual_filling_controller_,
              OnAccessoryActionAvailabilityChanged(
                  ShouldShowAction(false),
                  autofill::AccessoryAction::CREDMAN_CONDITIONAL_UI_REENTRY));

  controller()->UpdateCredManReentryUi(
      autofill::mojom::FocusedFieldType::kFillableUsernameField);
}

TEST_F(PasswordAccessoryControllerTest, HideCredManReentryOnNonSignInField) {
  WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      CredManSupport::FULL_UNLESS_INAPPLICABLE);
  CreateSheetController();
  cred_man_delegate()->OnCredManConditionalRequestPending(
      /*has_results=*/true, base::RepeatingCallback<void(bool)>());

  EXPECT_CALL(mock_manual_filling_controller_,
              OnAccessoryActionAvailabilityChanged(
                  ShouldShowAction(false),
                  autofill::AccessoryAction::CREDMAN_CONDITIONAL_UI_REENTRY));

  controller()->UpdateCredManReentryUi(
      autofill::mojom::FocusedFieldType::kFillableNonSearchField);
}

TEST_F(PasswordAccessoryControllerTest, SuppressCredManReentryWithoutFeature) {
  WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      CredManSupport::DISABLED);
  CreateSheetController();

  EXPECT_CALL(mock_manual_filling_controller_,
              OnAccessoryActionAvailabilityChanged)
      .Times(0);

  controller()->UpdateCredManReentryUi(
      autofill::mojom::FocusedFieldType::kFillableUsernameField);
}

TEST_F(PasswordAccessoryControllerTest, OnCredManConditionalUiRequested) {
  WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      CredManSupport::FULL_UNLESS_INAPPLICABLE);
  CreateSheetController();
  base::MockCallback<base::RepeatingCallback<void(bool)>> cred_man_callback;
  cred_man_delegate()->OnCredManConditionalRequestPending(
      /*has_results=*/true, cred_man_callback.Get());

  EXPECT_CALL(cred_man_callback, Run);

  controller()->OnOptionSelected(
      autofill::AccessoryAction::CREDMAN_CONDITIONAL_UI_REENTRY);
}

TEST_F(PasswordAccessoryControllerTest, ShowAndSelectCredManReentryOption) {
  base::MockCallback<base::RepeatingCallback<void(bool)>> cred_man_callback;
  WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      CredManSupport::FULL_UNLESS_INAPPLICABLE);
  CreateSheetController();
  cred_man_delegate()->OnCredManConditionalRequestPending(
      /*has_results=*/true, cred_man_callback.Get());
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);
  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleDomain))
          .AppendFooterCommand(
              select_passkey_str(),
              autofill::AccessoryAction::CREDMAN_CONDITIONAL_UI_REENTRY)
          .AppendFooterCommand(manage_passwords_and_passkeys_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());

  EXPECT_CALL(cred_man_callback, Run);
  controller()->OnOptionSelected(
      autofill::AccessoryAction::CREDMAN_CONDITIONAL_UI_REENTRY);
}

// Verify that when
// WebAuthnCredentialsDelegate::IsSecurityKeyOrHybridFlowAvailable returns true,
// the hybrid passkey option shows on the sheet, and selecting it triggers
// hybrid passkey sign-in invocation. Also verify that selecting the stale
// option is ignored if the flow is no longer available when the option is
// tapped (e.g. focus moved to a frame without the flow).
TEST_F(PasswordAccessoryControllerTest,
       ShowAndSelectOrIgnoreUnavailableHybridPasskeyOption) {
  ON_CALL(*webauthn_credentials_delegate(), IsSecurityKeyOrHybridFlowAvailable)
      .WillByDefault(Return(true));
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);
  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleDomain))
          .AppendFooterCommand(cross_device_passkeys_str(),
                               autofill::AccessoryAction::CROSS_DEVICE_PASSKEY)
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());

  EXPECT_CALL(*webauthn_credentials_delegate(), LaunchSecurityKeyOrHybridFlow);

  controller()->OnOptionSelected(
      autofill::AccessoryAction::CROSS_DEVICE_PASSKEY);

  // Verify the previous expectation before switching to the unavailable flow:
  // the delegate of the frame that is focused now doesn't offer the flow, so
  // tapping the stale option must not crash or launch the flow.
  Mock::VerifyAndClearExpectations(webauthn_credentials_delegate());
  ON_CALL(*webauthn_credentials_delegate(), IsSecurityKeyOrHybridFlowAvailable)
      .WillByDefault(Return(false));
  EXPECT_CALL(*webauthn_credentials_delegate(), LaunchSecurityKeyOrHybridFlow)
      .Times(0);

  controller()->OnOptionSelected(
      autofill::AccessoryAction::CROSS_DEVICE_PASSKEY);
}

// Verify that when WebAuthnCredentialsDelegate::SelectPasskey can be invoked
// with a passkey shown in the fallback sheet.
TEST_F(PasswordAccessoryControllerTest, ShowAndSelectPasskey) {
  const PasskeyCredential kTestPasskey(
      PasskeyCredential::Source::kAndroidPhone,
      PasskeyCredential::RpId("rpid.com"),
      PasskeyCredential::CredentialId({21, 22, 23, 24}),
      PasskeyCredential::UserId({81, 28, 83, 84}),
      PasskeyCredential::Username("someone@example.com"),
      PasskeyCredential::DisplayName("someone"));
  std::vector<PasskeyCredential> kTestPasskeys({kTestPasskey});
  ON_CALL(*webauthn_credentials_delegate(), GetPasskeys)
      .WillByDefault(Return(base::ok(&kTestPasskeys)));
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  /*user_info_title=*/std::u16string())
          .AddPasskeySection(kTestPasskey.display_name(),
                             kTestPasskey.credential_id())
          .AppendFooterCommand(manage_passwords_and_passkeys_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());

  EXPECT_CALL(
      *webauthn_credentials_delegate(),
      SelectPasskey(Eq(base::Base64Encode(kTestPasskey.credential_id())), _));
  controller()->OnPasskeySelected(kTestPasskey.credential_id());
}

// Verify that when
// WebAuthnCredentialsDelegate::IsSecurityKeyOrHybridFlowAvailable returns
// false, the hybrid passkey option is not shown on the sheet.
TEST_F(PasswordAccessoryControllerTest,
       HybridPasskeyOptionNotShownWhenUnavailable) {
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleDomain))
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());
}

TEST_F(PasswordAccessoryControllerTest, ShowTrustedVaultError) {
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false),
      PasswordStoreBackendError(BackendErrorType::kKeyRetrievalRequired),
      url::Origin::Create(GURL(kExampleSite)));

  EXPECT_CALL(mock_manual_filling_controller_,
              OnAccessoryActionAvailabilityChanged(
                  ShouldShowAction(true),
                  autofill::AccessoryAction::RETRIEVE_TRUSTED_VAULT_KEY));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(
          AccessoryTabType::PASSWORDS,
          /*user_info_title=*/trusted_vault_key_retrieval_required_title())
          .AppendFooterCommand(
              retrieve_trusted_vault_key_str(),
              autofill::AccessoryAction::RETRIEVE_TRUSTED_VAULT_KEY)
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());

  EXPECT_CALL(*mock_error_message_helper_bridge_,
              StartTrustedVaultKeyRetrievalFlow(
                  _,
                  trusted_vault::TrustedVaultUserActionTriggerForUMA::
                      kPasswordManagerKeyboardAccessory,
                  _));

  controller()->OnOptionSelected(
      autofill::AccessoryAction::RETRIEVE_TRUSTED_VAULT_KEY);
}

TEST_F(PasswordAccessoryControllerTest,
       ShowAndHideRetrieveTrustedVaultKeyAction) {
  CreateSheetController();
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false),
      PasswordStoreBackendError(BackendErrorType::kKeyRetrievalRequired),
      url::Origin::Create(GURL(kExampleSite)));

  // Trusted vault error key retrieval required on a username field should show
  // the action.
  EXPECT_CALL(mock_manual_filling_controller_,
              OnAccessoryActionAvailabilityChanged(
                  ShouldShowAction(true),
                  autofill::AccessoryAction::RETRIEVE_TRUSTED_VAULT_KEY));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  // The action should not be shown on other field types.
  EXPECT_CALL(mock_manual_filling_controller_,
              OnAccessoryActionAvailabilityChanged(
                  ShouldShowAction(false),
                  autofill::AccessoryAction::RETRIEVE_TRUSTED_VAULT_KEY));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableSearchField,
      /*is_field_eligible_for_manual_generation=*/false);

  // Trusted vault error key retrieval required on a password field should show
  // the action.
  EXPECT_CALL(mock_manual_filling_controller_,
              OnAccessoryActionAvailabilityChanged(
                  ShouldShowAction(true),
                  autofill::AccessoryAction::RETRIEVE_TRUSTED_VAULT_KEY));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);

  // No trusted vault error key retrieval required on a password field should
  // hide the action.
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      {}, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));
  EXPECT_CALL(mock_manual_filling_controller_,
              OnAccessoryActionAvailabilityChanged(
                  ShouldShowAction(false),
                  autofill::AccessoryAction::RETRIEVE_TRUSTED_VAULT_KEY));
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);
}

TEST_F(PasswordAccessoryControllerTest, LogBackupPasswordSelected) {
  CreateSheetController();
  std::vector<PasswordForm> matches = {CreateEntry(
      "Ben", "S3cur3", GURL(kExampleSite), affiliations::MatchType::kExact)};
  matches[0].SetPasswordBackupNote(u"BackupPassword");
  cache()->SaveCredentialsAndBlocklistedForOrigin(
      matches, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
      url::Origin::Create(GURL(kExampleSite)));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);

  AccessorySheetField selected_field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCredentialPassword)
          .SetDisplayText(u"BackupPassword")
          .SetIsObfuscated(true)
          .SetSelectable(true)
          .Build();

  base::HistogramTester histogram_tester;
  // Simulate selecting the password.
  controller()->OnFillingTriggered(autofill::FieldGlobalId(), selected_field);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordDropdownItemSelected",
      password_manager::metrics_util::PasswordDropdownSelectedOption::
          kBackupPassword,
      1);
}

// Verifies `USE_OTHER_PASSWORD` is ignored without crashing when the focused
// frame has no `PasswordManagerDriver` (e.g. Android inline PDF tabs, whose
// main frame is hosted in a PDF process).
TEST_F(PasswordAccessoryControllerTest, ShowAllPasswordsIgnoredWithoutDriver) {
  CreateSheetController();
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);

  set_driver(nullptr);
  EXPECT_CALL(*mock_profile_password_store_,
              GetAllLoginsWithAffiliationAndBrandingInformation)
      .Times(0);
  controller()->OnOptionSelected(AccessoryAction::USE_OTHER_PASSWORD);
}

TEST_F(PasswordAccessoryControllerTest,
       ShowAllPasswordsOpensSheetOnSecureSameOriginHttpsFrame) {
  SetUpForShowAllPasswords();

  EXPECT_CALL(*mock_profile_password_store_,
              GetAllLoginsWithAffiliationAndBrandingInformation);
  controller()->OnOptionSelected(autofill::AccessoryAction::USE_OTHER_PASSWORD);
}

TEST_F(PasswordAccessoryControllerTest,
       ShowAllPasswordsAbortsOnCrossOriginNavigationSinceLastFocus) {
  SetUpForShowAllPasswords();

  // Simulate navigating cross-origin without refreshing `last_focus_info_`.
  NavigateAndCommit(GURL(kExampleSiteMobile));
  FocusWebContentsOnMainFrame();

  EXPECT_CALL(*mock_profile_password_store_,
              GetAllLoginsWithAffiliationAndBrandingInformation)
      .Times(0);
  controller()->OnOptionSelected(autofill::AccessoryAction::USE_OTHER_PASSWORD);

  // Refreshing focus info for the new origin unblocks opening the sheet.
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/false);
  EXPECT_CALL(*mock_profile_password_store_,
              GetAllLoginsWithAffiliationAndBrandingInformation);
  controller()->OnOptionSelected(autofill::AccessoryAction::USE_OTHER_PASSWORD);
}

TEST_F(PasswordAccessoryControllerTest, ShowAllPasswordsAbortsOnNonSecureSite) {
  SetUpForShowAllPasswords(GURL(kExampleSite), security_state::WARNING);

  EXPECT_CALL(*mock_profile_password_store_,
              GetAllLoginsWithAffiliationAndBrandingInformation)
      .Times(0);
  controller()->OnOptionSelected(autofill::AccessoryAction::USE_OTHER_PASSWORD);
}

TEST_F(PasswordAccessoryControllerTest, ShowAllPasswordsAbortsOnHttpOrigin) {
  SetUpForShowAllPasswords(GURL(kExampleHttpSite));

  EXPECT_CALL(*mock_profile_password_store_,
              GetAllLoginsWithAffiliationAndBrandingInformation)
      .Times(0);
  controller()->OnOptionSelected(autofill::AccessoryAction::USE_OTHER_PASSWORD);
}

TEST_F(PasswordAccessoryControllerTest,
       ShowAllPasswordsAbortsWhenFillingDisabled) {
  SetUpForShowAllPasswords();
  ON_CALL(*password_client(), IsFillingEnabled).WillByDefault(Return(false));

  EXPECT_CALL(*mock_profile_password_store_,
              GetAllLoginsWithAffiliationAndBrandingInformation)
      .Times(0);
  controller()->OnOptionSelected(autofill::AccessoryAction::USE_OTHER_PASSWORD);
}

TEST_F(PasswordAccessoryControllerTest, ShowAllPasswordsAbortsWhenTabIsHidden) {
  SetUpForShowAllPasswords();
  web_contents()->WasHidden();

  EXPECT_CALL(*mock_profile_password_store_,
              GetAllLoginsWithAffiliationAndBrandingInformation)
      .Times(0);
  controller()->OnOptionSelected(autofill::AccessoryAction::USE_OTHER_PASSWORD);
}

class PasswordAccessoryControllerWithTestStoreTest
    : public PasswordAccessoryControllerTest,
      public testing::WithParamInterface<bool> {
 public:
  TestPasswordStore& test_account_store() { return *test_account_store_; }
  TestPasswordStore& test_profile_store() { return *test_profile_store_; }

  void SetUp() override {
    PasswordAccessoryControllerTest::SetUp();
    test_account_store_->Init();
    test_profile_store_->Init();
  }

  void TearDown() override {
    test_account_store_->ShutdownOnUIThread();
    test_profile_store_->ShutdownOnUIThread();
    task_environment()->RunUntilIdle();
    PasswordAccessoryControllerTest::TearDown();
  }

 protected:
  PasswordStoreInterface* CreateInternalAccountPasswordStore() override {
    test_account_store_ = CreateAndUseTestAccountPasswordStore(profile());
    return test_account_store_.get();
  }

  PasswordStoreInterface* CreateInternalProfilePasswordStore() override {
    test_profile_store_ = CreateAndUseTestPasswordStore(profile());
    return test_profile_store_.get();
  }

 private:
  scoped_refptr<TestPasswordStore> test_account_store_;
  scoped_refptr<TestPasswordStore> test_profile_store_;
};

TEST_P(PasswordAccessoryControllerWithTestStoreTest,
       AddsShowOtherPasswordsForPasswordField) {
  if (GetParam()) {
    test_account_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  } else {
    test_profile_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  }
  task_environment()->RunUntilIdle();
  CreateSheetController();

  // Trigger suggestion refresh(es) and store the latest refresh only.
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  task_environment()->RunUntilIdle();  // Wait for store to trigger update.

  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleDomain))
          .AppendFooterCommand(show_other_passwords_str(),
                               autofill::AccessoryAction::USE_OTHER_PASSWORD)
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());
}

TEST_P(PasswordAccessoryControllerWithTestStoreTest,
       AddsShowOtherPasswordsForUsernameField) {
  if (GetParam()) {
    test_account_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  } else {
    test_profile_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  }
  task_environment()->RunUntilIdle();
  CreateSheetController();

  // Trigger suggestion refresh(es) and store the latest refresh only.
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillableUsernameField,
      /*is_field_eligible_for_manual_generation=*/false);

  task_environment()->RunUntilIdle();  // Wait for store to trigger update.

  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleDomain))
          .AppendFooterCommand(show_other_passwords_str(),
                               autofill::AccessoryAction::USE_OTHER_PASSWORD)
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());
}

TEST_P(PasswordAccessoryControllerWithTestStoreTest,
       AddsShowOtherPasswordForOnlyCryptographicSchemeSites) {
  if (GetParam()) {
    test_account_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  } else {
    test_profile_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  }
  task_environment()->RunUntilIdle();
  CreateSheetController();
  // `Setup` method sets the URL to https but http is required for this method.
  NavigateAndCommit(GURL(kExampleHttpSite));
  FocusWebContentsOnMainFrame();

  // Trigger suggestion refresh(es).
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);
  task_environment()->RunUntilIdle();  // Wait for store to trigger update.
  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleHttpSite16))
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());
}

TEST_P(PasswordAccessoryControllerWithTestStoreTest,
       HideShowOtherPasswordForLowSecurityLevelSites) {
  if (GetParam()) {
    test_account_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  } else {
    test_profile_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  }
  task_environment()->RunUntilIdle();
  CreateSheetController(security_state::WARNING);

  // Trigger suggestion refresh(es) and store the latest refresh only.
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  task_environment()->RunUntilIdle();  // Wait for store to trigger update.
  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleDomain))
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());
}

TEST_P(PasswordAccessoryControllerWithTestStoreTest,
       HidesUseOtherPasswordsIfPasswordStoreIsEmpty) {
  CreateSheetController();

  // Trigger suggestion refresh(es).
  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);

  task_environment()->RunUntilIdle();  // Wait for store to trigger update.
  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleDomain))
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());
}

TEST_P(PasswordAccessoryControllerWithTestStoreTest,
       HidesShowOtherPasswordWhenFillingDisabled) {
  if (GetParam()) {
    test_account_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  } else {
    test_profile_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  }
  task_environment()->RunUntilIdle();
  CreateSheetController();
  ON_CALL(*password_client(), IsFillingEnabled).WillByDefault(Return(false));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);
  task_environment()->RunUntilIdle();

  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleDomain))
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());
}

TEST_P(PasswordAccessoryControllerWithTestStoreTest,
       HidesShowOtherPasswordWhenFrameNotSupported) {
  if (GetParam()) {
    test_account_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  } else {
    test_profile_store().AddLogin(
        password_manager::FromPasswordForm(MakeSavedPassword()));
  }
  task_environment()->RunUntilIdle();
  CreateSheetController();
  ON_CALL(*driver(), IsRenderFrameHostSupported).WillByDefault(Return(false));

  controller()->RefreshSuggestionsForField(
      FocusedFieldType::kFillablePasswordField,
      /*is_field_eligible_for_manual_generation=*/true);
  task_environment()->RunUntilIdle();

  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(AccessoryTabType::PASSWORDS,
                                  passwords_empty_str(kExampleDomain))
          .AppendFooterCommand(manage_passwords_str(),
                               autofill::AccessoryAction::MANAGE_PASSWORDS)
          .Build());
}

INSTANTIATE_TEST_SUITE_P(,
                         PasswordAccessoryControllerWithTestStoreTest,
                         ::testing::Bool());
