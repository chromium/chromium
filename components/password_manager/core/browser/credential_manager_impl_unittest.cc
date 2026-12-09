// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/credential_manager_impl.h"

#include <stdint.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/password_manager/core/browser/affiliation/mock_affiliated_match_helper.h"
#include "components/password_manager/core/browser/credential_manager_pending_request_task.h"
#include "components/password_manager/core/browser/credential_manager_utils.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/leak_detection/leak_detection_check.h"
#include "components/password_manager/core/browser/leak_detection/leak_detection_check_factory.h"
#include "components/password_manager/core/browser/leak_detection/leak_detection_request_utils.h"
#include "components/password_manager/core/browser/leak_detection/mock_leak_detection_check_factory.h"
#include "components/password_manager/core/browser/password_feature_manager.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_manager_for_ui.h"
#include "components/password_manager/core/browser/password_manager.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/common/credential_manager_types.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::NiceMock;
using ::testing::Pair;
using ::testing::Pointee;
using ::testing::Property;
using ::testing::Return;
using ::testing::UnorderedElementsAre;

#include "components/password_manager/core/browser/mock_password_manager.h"

namespace password_manager {

namespace {

const char kTestWebOrigin[] = "https://example.com/";
const char kTestAndroidRealm1[] = "android://hash@com.example.one.android/";
const char kTestAndroidRealm2[] = "android://hash@com.example.two.android/";

class MockLeakDetectionCheck : public LeakDetectionCheck {
 public:
  MOCK_METHOD(void,
              Start,
              (LeakDetectionInitiator,
               const PasswordForm&,
               LeakDetectionCallback),
              (override));
};

class MockPasswordManagerClient : public StubPasswordManagerClient {
 public:
  MOCK_METHOD(bool,
              IsSavingAndFillingEnabled,
              (const url::Origin&, base::optional_ref<const GURL>),
              (const, override));
  MOCK_METHOD(bool,
              IsFillingEnabled,
              (const url::Origin&, base::optional_ref<const GURL>),
              (const, override));
  MOCK_METHOD(bool, IsOffTheRecord, (), (const, override));
  MOCK_METHOD(bool, NotifyUserAutoSigninPtr, (), ());
  MOCK_METHOD(bool,
              NotifyUserCouldBeAutoSignedInPtr,
              (PasswordForm * form),
              ());
  MOCK_METHOD(void, NotifyStorePasswordCalled, (), (override));
  MOCK_METHOD(bool,
              PromptUserToSaveOrUpdatePassword,
              (std::unique_ptr<PasswordFormManagerForUI>, bool),
              (override));
  MOCK_METHOD(bool,
              PromptUserToChooseCredentialsPtr,
              (const std::vector<PasswordForm*>& local_forms,
               const url::Origin& origin,
               CredentialsCallback callback),
              ());
  MOCK_METHOD(void,
              PasswordWasAutofilled,
              (base::span<const StoredCredential>,
               const url::Origin&,
               (base::span<const StoredCredential>),
               bool was_autofilled_on_pageload),
              (override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthenticator>,
              GetDeviceAuthenticator,
              (),
              (override));
  MOCK_METHOD(bool, IsActorTaskActive, (), (const, override));
  MOCK_METHOD(bool, HasActorTaskOnTab, (), (const, override));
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

  explicit MockPasswordManagerClient(PasswordStoreInterface* profile_store,
                                     PasswordStoreInterface* account_store)
      : profile_store_(profile_store), account_store_(account_store) {
    prefs_ = std::make_unique<TestingPrefServiceSimple>();
    prefs_->registry()->RegisterBooleanPref(
        prefs::kWasAutoSignInFirstRunExperienceShown, true);
    prefs_->registry()->RegisterBooleanPref(
        prefs::kPasswordLeakDetectionEnabled, true);
    prefs_->registry()->RegisterBooleanPref(::prefs::kSafeBrowsingEnabled,
                                            true);
    prefs_->registry()->RegisterBooleanPref(::prefs::kSafeBrowsingEnhanced,
                                            false);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    prefs_->registry()->RegisterIntegerPref(
        password_manager::prefs::kRelaunchChromeBubbleDismissedCounter, 0);
#endif
  }
  MockPasswordManagerClient(const MockPasswordManagerClient&) = delete;
  MockPasswordManagerClient& operator=(const MockPasswordManagerClient&) =
      delete;
  ~MockPasswordManagerClient() override = default;

  bool IsAutoSignInEnabled() const override { return auto_sign_in_enabled_; }

  void NotifyUserCouldBeAutoSignedIn(
      std::unique_ptr<PasswordForm> form) override {
    NotifyUserCouldBeAutoSignedInPtr(form.get());
  }

  PasswordStoreInterface* GetProfilePasswordStore() const override {
    return profile_store_;
  }
  PasswordStoreInterface* GetAccountPasswordStore() const override {
    return account_store_;
  }

  PrefService* GetPrefs() const override { return prefs_.get(); }

  PrefService* GetLocalStatePrefs() const override { return prefs_.get(); }

  const PasswordManagerInterface* GetPasswordManager() const override {
    return &password_manager_;
  }

  MockPasswordManager* GetMockPasswordManager() { return &password_manager_; }

  url::Origin GetLastCommittedOrigin() const override {
    return url::Origin::Create(last_committed_url_);
  }

  bool PromptUserToChooseCredentials(
      std::vector<std::unique_ptr<PasswordForm>> local_forms,
      const url::Origin& origin,
      CredentialsCallback callback) override {
    EXPECT_FALSE(local_forms.empty());
    if (!prompt_user_to_choose_credentials_result_) {
      PromptUserToChooseCredentialsPtr(
          base::ToVector(local_forms, &std::unique_ptr<PasswordForm>::get),
          origin, base::DoNothing());
      return false;
    }
    if (should_store_callback_) {
      stored_choose_callback_ = std::move(callback);
    } else {
      const PasswordForm* form = local_forms[0].get();
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback),
                                    base::Owned(new PasswordForm(*form))));
    }
    PromptUserToChooseCredentialsPtr(
        base::ToVector(local_forms, &std::unique_ptr<PasswordForm>::get),
        origin, base::DoNothing());
    return true;
  }

  void NotifyUserAutoSignin(
      std::vector<std::unique_ptr<PasswordForm>> local_forms,
      const url::Origin& origin) override {
    EXPECT_FALSE(local_forms.empty());
    if (stored_choose_callback_) {
      // Simulate ManagePasswordsUIController::OnAutoSignin calling
      // DestroyPopups() -> TransitionToState(), which synchronously runs the
      // stale chooser callback before reading `origin`.
      std::move(stored_choose_callback_).Run(nullptr);
      url::Origin origin_copy = origin;
      EXPECT_FALSE(origin_copy.opaque());
    }
    NotifyUserAutoSigninPtr();
  }

  // Captures the CredentialsCallback instead of posting it asynchronously to
  // simulate an open chooser dialog.
  void capture_callback() { should_store_callback_ = true; }

  void RunStoredChooseCallback(const PasswordForm* form) {
    ASSERT_TRUE(stored_choose_callback_);
    std::move(stored_choose_callback_).Run(form);
  }

  void set_prompt_user_to_choose_credentials_result(bool result) {
    prompt_user_to_choose_credentials_result_ = result;
  }

  void set_zero_click_enabled(bool zero_click_enabled) {
    auto_sign_in_enabled_ = zero_click_enabled;
  }

  void set_first_run_seen(bool first_run_seen) {
    prefs_->SetBoolean(prefs::kWasAutoSignInFirstRunExperienceShown,
                       first_run_seen);
  }

  void set_last_committed_url(GURL last_committed_url) {
    last_committed_url_ = std::move(last_committed_url);
  }

 private:
  std::unique_ptr<TestingPrefServiceSimple> prefs_;
  raw_ptr<PasswordStoreInterface> profile_store_;
  raw_ptr<PasswordStoreInterface> account_store_;
  NiceMock<MockPasswordManager> password_manager_;
  GURL last_committed_url_{kTestWebOrigin};
  bool auto_sign_in_enabled_ = true;
  bool should_store_callback_ = false;
  bool prompt_user_to_choose_credentials_result_ = true;
  CredentialsCallback stored_choose_callback_;
};

// Callbacks from CredentialManagerImpl methods
void RespondCallback(bool* called) {
  *called = true;
}

void GetCredentialCallback(bool* called,
                           CredentialManagerError* out_error,
                           std::optional<CredentialInfo>* out_info,
                           CredentialManagerError error,
                           const std::optional<CredentialInfo>& info) {
  *called = true;
  *out_error = error;
  *out_info = info;
}

GURL HttpURLFromHttps(const GURL& https_url) {
  GURL::Replacements rep;
  rep.SetSchemeStr(url::kHttpScheme);
  return https_url.ReplaceComponents(rep);
}

}  // namespace

class CredentialManagerImplTestBase : public testing::Test {
 public:
  CredentialManagerImplTestBase() = default;

  void SetUpCredentialManagerImplTest(bool enable_account_store) {
    store_ = new TestPasswordStore;

    fake_affiliation_service_ =
        std::make_unique<affiliations::FakeAffiliationService>();
    owning_mock_match_helper_ =
        std::make_unique<NiceMock<MockAffiliatedMatchHelper>>(
            fake_affiliation_service_.get());
    mock_match_helper_ = owning_mock_match_helper_.get();
    store_->SetAffiliatedMatchHelper(mock_match_helper_);
    store_->Init();

    if (enable_account_store) {
      account_store_ = new TestPasswordStore(IsAccountStore(true));
      account_store_->Init();
    }
    client_ = std::make_unique<testing::NiceMock<MockPasswordManagerClient>>(
        store_.get(), account_store_.get());
    cm_service_impl_ = std::make_unique<CredentialManagerImpl>(client_.get());
    cm_service_impl_->set_leak_factory(
        std::make_unique<NiceMock<MockLeakDetectionCheckFactory>>());

    ON_CALL(*client_, IsSavingAndFillingEnabled).WillByDefault(Return(true));
    ON_CALL(*client_, IsFillingEnabled).WillByDefault(Return(true));
    ON_CALL(*client_, IsOffTheRecord()).WillByDefault(Return(false));

    form_.username_value = u"Username";
    form_.display_name = u"Display Name";
    form_.icon_url = GURL("https://example.com/icon.png");
    form_.password_value = PasswordString(u"Password");
    form_.url = client_->GetLastCommittedOrigin().GetURL();
    form_.signon_realm = form_.url.DeprecatedGetOriginAsURL().spec();
    form_.scheme = PasswordForm::Scheme::kHtml;
    form_.skip_zero_click = false;

    affiliated_form1_.username_value = u"Affiliated 1";
    affiliated_form1_.display_name = u"Display Name";
    affiliated_form1_.password_value = PasswordString(u"Password");
    affiliated_form1_.url = GURL(kTestAndroidRealm1);
    affiliated_form1_.signon_realm = kTestAndroidRealm1;
    affiliated_form1_.scheme = PasswordForm::Scheme::kHtml;
    affiliated_form1_.skip_zero_click = false;

    affiliated_form2_.username_value = u"Affiliated 2";
    affiliated_form2_.display_name = u"Display Name";
    affiliated_form2_.password_value = PasswordString(u"Password");
    affiliated_form2_.url = GURL(kTestAndroidRealm2);
    affiliated_form2_.signon_realm = kTestAndroidRealm2;
    affiliated_form2_.scheme = PasswordForm::Scheme::kHtml;
    affiliated_form2_.skip_zero_click = false;

    origin_path_form_.username_value = u"Username 2";
    origin_path_form_.display_name = u"Display Name 2";
    origin_path_form_.password_value = PasswordString(u"Password 2");
    origin_path_form_.url = GURL("https://example.com/path");
    origin_path_form_.signon_realm =
        origin_path_form_.url.DeprecatedGetOriginAsURL().spec();
    origin_path_form_.scheme = PasswordForm::Scheme::kHtml;
    origin_path_form_.skip_zero_click = false;

    subdomain_form_.username_value = u"Username 2";
    subdomain_form_.display_name = u"Display Name 2";
    subdomain_form_.password_value = PasswordString(u"Password 2");
    subdomain_form_.url = GURL("https://subdomain.example.com/path");
    subdomain_form_.signon_realm =
        subdomain_form_.url.DeprecatedGetOriginAsURL().spec();
    subdomain_form_.scheme = PasswordForm::Scheme::kHtml;
    subdomain_form_.skip_zero_click = false;

    cross_origin_form_.username_value = u"Username";
    cross_origin_form_.display_name = u"Display Name";
    cross_origin_form_.password_value = PasswordString(u"Password");
    cross_origin_form_.url = GURL("https://example.net/");
    cross_origin_form_.signon_realm =
        cross_origin_form_.url.DeprecatedGetOriginAsURL().spec();
    cross_origin_form_.scheme = PasswordForm::Scheme::kHtml;
    cross_origin_form_.skip_zero_click = false;
  }

  void TearDown() override {
    cm_service_impl_.reset();
    // Reset the match helper, since it references an object owned by the store.
    mock_match_helper_ = nullptr;
    if (account_store_) {
      account_store_->ShutdownOnUIThread();
    }
    store_->ShutdownOnUIThread();

    // It's needed to cleanup the password store asynchronously.
    RunAllPendingTasks();
  }

  void ExpectZeroClickSignInFailure(CredentialMediationRequirement mediation,
                                    bool include_passwords,
                                    const std::vector<GURL>& federations) {
    bool called = false;
    CredentialManagerError error;
    std::optional<CredentialInfo> credential;
    EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
    EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);
    CallGet(
        mediation, include_passwords, federations,
        base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

    RunAllPendingTasks();

    EXPECT_TRUE(called);
    EXPECT_EQ(CredentialManagerError::SUCCESS, error);
    EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
  }

  void ExpectZeroClickSignInSuccess(CredentialMediationRequirement mediation,
                                    bool include_passwords,
                                    const std::vector<GURL>& federations,
                                    CredentialType type) {
    bool called = false;
    CredentialManagerError error;
    std::optional<CredentialInfo> credential;
    EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
    EXPECT_CALL(*client_, NotifyUserAutoSigninPtr);
    CallGet(
        mediation, include_passwords, federations,
        base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

    RunAllPendingTasks();

    EXPECT_TRUE(called);
    EXPECT_EQ(CredentialManagerError::SUCCESS, error);
    EXPECT_EQ(type, credential->type);
  }

  void ExpectCredentialType(CredentialMediationRequirement mediation,
                            bool include_passwords,
                            const std::vector<GURL>& federations,
                            CredentialType type) {
    bool called = false;
    CredentialManagerError error;
    std::optional<CredentialInfo> credential;
    CallGet(
        mediation, include_passwords, federations,
        base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

    RunAllPendingTasks();

    EXPECT_TRUE(called);
    EXPECT_EQ(CredentialManagerError::SUCCESS, error);
    EXPECT_EQ(type, credential->type);
  }

  CredentialManagerImpl* cm_service_impl() { return cm_service_impl_.get(); }

  // Helpers for testing CredentialManagerImpl methods.
  void CallStore(const CredentialInfo& info, StoreCallback callback) {
    cm_service_impl_->Store(info, std::move(callback));
  }

  void CallPreventSilentAccess(PreventSilentAccessCallback callback) {
    cm_service_impl_->PreventSilentAccess(std::move(callback));
  }

  void CallGet(CredentialMediationRequirement mediation,
               bool include_passwords,
               const std::vector<GURL>& federations,
               GetCallback callback) {
    cm_service_impl_->Get(mediation, include_passwords, federations,
                          std::move(callback));
  }

  void RunAllPendingTasks() { task_environment_.RunUntilIdle(); }

  void SetupAffiliatedAndGroupedRealms(
      const PasswordFormDigest& form,
      const std::vector<std::string>& affiliated_realms,
      const std::vector<std::string>& grouped_realms = {}) {
#if BUILDFLAG(IS_ANDROID)
    store_->SetAffiliatedAndGroupedRealms(form.signon_realm, affiliated_realms,
                                          grouped_realms);
#else
    mock_match_helper_->ExpectCallToGetAffiliatedAndGrouped(
        form, affiliated_realms, grouped_realms);
#endif
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  PasswordForm form_;
  PasswordForm affiliated_form1_;
  PasswordForm affiliated_form2_;
  PasswordForm origin_path_form_;
  PasswordForm subdomain_form_;
  PasswordForm cross_origin_form_;
  scoped_refptr<TestPasswordStore> store_;
  scoped_refptr<TestPasswordStore> account_store_;
  std::unique_ptr<testing::NiceMock<MockPasswordManagerClient>> client_;
  std::unique_ptr<affiliations::FakeAffiliationService>
      fake_affiliation_service_;
  std::unique_ptr<NiceMock<MockAffiliatedMatchHelper>>
      owning_mock_match_helper_;
  raw_ptr<MockAffiliatedMatchHelper> mock_match_helper_ = nullptr;
  std::unique_ptr<CredentialManagerImpl> cm_service_impl_;
};

// Test param controls whether to enable the account storage feature.
class CredentialManagerImplTest : public CredentialManagerImplTestBase,
                                  public testing::WithParamInterface<bool> {
 public:
  void SetUp() override { SetUpCredentialManagerImplTest(GetParam()); }
};

TEST_P(CredentialManagerImplTest, IsZeroClickAllowed) {
  // IsZeroClickAllowed is uneffected by the first-run status.
  client_->set_zero_click_enabled(true);
  client_->set_first_run_seen(true);
  EXPECT_TRUE(cm_service_impl()->IsZeroClickAllowed());

  client_->set_zero_click_enabled(true);
  client_->set_first_run_seen(false);
  EXPECT_TRUE(cm_service_impl()->IsZeroClickAllowed());

  client_->set_zero_click_enabled(false);
  client_->set_first_run_seen(true);
  EXPECT_FALSE(cm_service_impl()->IsZeroClickAllowed());

  client_->set_zero_click_enabled(false);
  client_->set_first_run_seen(false);
  EXPECT_FALSE(cm_service_impl()->IsZeroClickAllowed());
}

TEST_P(CredentialManagerImplTest, CredentialManagerOnStoreEmptyCredential) {
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(0);

  bool called = false;
  auto info = CredentialInfo();
  CallStore(info, base::BindOnce(&RespondCallback, &called));

  RunAllPendingTasks();

  EXPECT_TRUE(called);
}

TEST_P(CredentialManagerImplTest, CredentialManagerOnStore) {
  auto info = PasswordFormToCredentialInfo(form_);
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);

  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));

  // Allow the PasswordFormManager to talk to the password store, determine
  // that the form is new, and set it as pending.
  RunAllPendingTasks();

  EXPECT_TRUE(called);

  PasswordForm new_form = pending_manager->GetPendingCredentials();
  EXPECT_EQ(form_.username_value, new_form.username_value);
  EXPECT_EQ(form_.display_name, new_form.display_name);
  EXPECT_EQ(form_.password_value, new_form.password_value);
  EXPECT_EQ(form_.url, new_form.url);
  EXPECT_EQ(form_.signon_realm, new_form.signon_realm);
  EXPECT_EQ(new_form.federation_origin, url::SchemeHostPort());
  EXPECT_EQ(form_.icon_url, new_form.icon_url);
  EXPECT_FALSE(form_.skip_zero_click);
  EXPECT_EQ(PasswordForm::Scheme::kHtml, new_form.scheme);
}

TEST_P(CredentialManagerImplTest, CredentialManagerOnStoreFederated) {
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled());

  bool called = false;
  form_.federation_origin = url::SchemeHostPort(GURL("https://google.com/"));
  form_.password_value = PasswordString();
  form_.signon_realm = "federation://example.com/google.com";
  auto info = PasswordFormToCredentialInfo(form_);
  CallStore(info, base::BindOnce(&RespondCallback, &called));

  // Allow the PasswordFormManager to talk to the password store, determine
  // that the form is new, and set it as pending.
  RunAllPendingTasks();

  EXPECT_TRUE(called);

  PasswordForm new_form = pending_manager->GetPendingCredentials();
  EXPECT_EQ(form_.username_value, new_form.username_value);
  EXPECT_EQ(form_.display_name, new_form.display_name);
  EXPECT_EQ(form_.password_value, new_form.password_value);
  EXPECT_EQ(form_.url, new_form.url);
  EXPECT_EQ(form_.signon_realm, new_form.signon_realm);
  EXPECT_EQ(form_.federation_origin, new_form.federation_origin);
  EXPECT_EQ(form_.icon_url, new_form.icon_url);
  EXPECT_FALSE(form_.skip_zero_click);
  EXPECT_EQ(PasswordForm::Scheme::kHtml, new_form.scheme);
}

TEST_P(CredentialManagerImplTest, StoreFederatedAfterPassword) {
  // Populate the PasswordStore with a form.
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  PasswordForm federated = form_;
  federated.password_value.clear();
  federated.type = PasswordForm::Type::kApi;
  federated.federation_origin =
      url::SchemeHostPort(GURL("https://google.com/"));
  federated.signon_realm = "federation://example.com/google.com";
  auto info = PasswordFormToCredentialInfo(federated);
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);

  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));

  // Allow the PasswordFormManager to talk to the password store, determine
  // that the form is new, and set it as pending.
  RunAllPendingTasks();

  EXPECT_TRUE(called);
  pending_manager->Save();

  RunAllPendingTasks();
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_THAT(passwords["https://example.com/"],
              ElementsAre(MatchesFormExceptStore(form_)));
  federated.date_created =
      passwords["federation://example.com/google.com"][0].date_created;
  federated.date_last_used =
      passwords["federation://example.com/google.com"][0].date_last_used;
  federated.date_password_modified =
      passwords["federation://example.com/google.com"][0]
          .date_password_modified;
  EXPECT_THAT(passwords["federation://example.com/google.com"],
              ElementsAre(MatchesFormExceptStore(federated)));
}

TEST_P(CredentialManagerImplTest, CredentialManagerStoreOverwrite) {
  // Add an unrelated form to complicate the task.
  store_->AddLogin(password_manager::FromPasswordForm(origin_path_form_));
  // Populate the PasswordStore with a form.
  form_.display_name = u"Old Name";
  form_.icon_url = GURL();
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  // Calling 'Store' with a credential that matches |form_| should update
  // the password without prompting the user.
  auto info = PasswordFormToCredentialInfo(form_);
  info.password = u"Totally new password.";
  info.name = u"New Name";
  info.icon = GURL("https://example.com/icon.png");
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));

  // Allow the PasswordFormManager to talk to the password store, determine
  // the form is a match for an existing form, and update the PasswordStore.
  RunAllPendingTasks();

  EXPECT_TRUE(called);

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_EQ(1U, passwords.size());
  EXPECT_EQ(2U, passwords[form_.signon_realm].size());
  EXPECT_THAT(origin_path_form_,
              MatchesFormExceptStore(passwords[form_.signon_realm][0]));
  EXPECT_EQ(u"Totally new password.",
            passwords[form_.signon_realm][1].password_value);
  EXPECT_EQ(u"New Name", passwords[form_.signon_realm][1].display_name);
  EXPECT_EQ(GURL("https://example.com/icon.png"),
            passwords[form_.signon_realm][1].icon_url);
}

// Storing a credential identical to a PSL match must not silently copy it to
// the current origin, otherwise the page learns whether its guess matches.
TEST_P(CredentialManagerImplTest,
       CredentialManagerStorePSLMatchTriggersBubble) {
  PasswordForm psl_form = subdomain_form_;
  psl_form.username_value = form_.username_value;
  psl_form.password_value = form_.password_value;
  store_->AddLogin(password_manager::FromPasswordForm(psl_form));

  auto info = PasswordFormToCredentialInfo(form_);
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  // Only the original credential is stored; the new one is pending.
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_THAT(passwords,
              testing::ElementsAre(testing::Key(psl_form.signon_realm)));
  ASSERT_TRUE(pending_manager);
  EXPECT_EQ(info.id, pending_manager->GetPendingCredentials().username_value);
}

// A PSL match that `Get()` returned to the page (e.g. picked by the user in the
// account chooser) is already known to the page, so storing it saves a copy for
// the current origin without a prompt.
TEST_P(CredentialManagerImplTest,
       CredentialManagerStorePSLMatchReturnedByGetDoesNotTriggerBubble) {
  store_->AddLogin(password_manager::FromPasswordForm(subdomain_form_));
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional,
          /*include_passwords=*/true, /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();
  ASSERT_TRUE(called);
  ASSERT_TRUE(credential);
  ASSERT_EQ(CredentialType::CREDENTIAL_TYPE_PASSWORD, credential->type);

  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  called = false;
  CallStore(*credential, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_THAT(passwords, testing::UnorderedElementsAre(
                             testing::Key(form_.signon_realm),
                             testing::Key(subdomain_form_.signon_realm)));
}

// The exception above applies only to the credential `Get()` returned: after a
// failed guess has been processed, a later store() of the PSL credential still
// prompts.
TEST_P(CredentialManagerImplTest,
       CredentialManagerStorePSLMatchAfterOtherStoreTriggersBubble) {
  store_->AddLogin(password_manager::FromPasswordForm(subdomain_form_));
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional,
          /*include_passwords=*/true, /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();
  ASSERT_TRUE(called);
  ASSERT_TRUE(credential);

  // Store a credential with a different password first; this consumes the
  // returned credential.
  CredentialInfo other_info = *credential;
  other_info.password = u"other_password";
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(2);
  EXPECT_CALL(*client_, NotifyStorePasswordCalled).Times(2);
  called = false;
  CallStore(other_info, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  called = false;
  CallStore(*credential, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_THAT(passwords,
              testing::ElementsAre(testing::Key(subdomain_form_.signon_realm)));
}

// Disconnecting the Mojo pipe (e.g. on navigation) clears the credential
// returned by `Get()`, so a subsequent `Store()` prompts.
TEST_P(CredentialManagerImplTest,
       CredentialManagerStorePSLMatchAfterDisconnectTriggersBubble) {
  store_->AddLogin(password_manager::FromPasswordForm(subdomain_form_));
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional,
          /*include_passwords=*/true, /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();
  ASSERT_TRUE(called);
  ASSERT_TRUE(credential);

  cm_service_impl_->ResetAfterDisconnecting();

  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword);
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  called = false;
  CallStore(*credential, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_THAT(passwords,
              testing::ElementsAre(testing::Key(subdomain_form_.signon_realm)));
}

// A PSL match returned by `Get()` to one origin must still prompt if `Store()`
// is called from a different origin.
TEST_P(CredentialManagerImplTest,
       CredentialManagerStorePSLMatchFromDifferentOriginTriggersBubble) {
  store_->AddLogin(password_manager::FromPasswordForm(subdomain_form_));
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional,
          /*include_passwords=*/true, /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();
  ASSERT_TRUE(called);
  ASSERT_TRUE(credential);

  client_->set_last_committed_url(GURL("https://other.example.com/"));
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword);
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  called = false;
  CallStore(*credential, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_THAT(passwords,
              testing::ElementsAre(testing::Key(subdomain_form_.signon_realm)));
}

// If `Store()` is called while still on the origin that received the credential
// from `Get()`, navigating before the store fetch completes still saves
// silently.
TEST_P(CredentialManagerImplTest,
       CredentialManagerStorePSLMatchNavigatedDuringStoreDoesNotTriggerBubble) {
  store_->AddLogin(password_manager::FromPasswordForm(subdomain_form_));
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional,
          /*include_passwords=*/true, /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();
  ASSERT_TRUE(called);
  ASSERT_TRUE(credential);

  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  called = false;
  CallStore(*credential, base::BindOnce(&RespondCallback, &called));
  // Simulate immediate navigation after `store()` resolves, before the async
  // store fetch completes.
  client_->set_last_committed_url(GURL("https://other.example.com/"));
  cm_service_impl_->ResetAfterDisconnecting();
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_THAT(passwords, testing::UnorderedElementsAre(
                             testing::Key(form_.signon_realm),
                             testing::Key(subdomain_form_.signon_realm)));
}

// Storing a federated credential identical to a PSL match without `Get()` must
// prompt rather than silently creating a copy for the current origin.
TEST_P(CredentialManagerImplTest,
       CredentialManagerStoreFederatedPSLMatchTriggersBubble) {
  PasswordForm psl_federated = subdomain_form_;
  psl_federated.federation_origin =
      url::SchemeHostPort(GURL("https://google.com/"));
  psl_federated.password_value = PasswordString();
  store_->AddLogin(password_manager::FromPasswordForm(psl_federated));

  CredentialInfo info = PasswordFormToCredentialInfo(psl_federated);
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_THAT(passwords,
              testing::ElementsAre(testing::Key(psl_federated.signon_realm)));
  ASSERT_TRUE(pending_manager);
  EXPECT_EQ(info.id, pending_manager->GetPendingCredentials().username_value);
}

// A PSL federated credential returned by `Get()` can be stored silently for the
// current origin.
TEST_P(
    CredentialManagerImplTest,
    CredentialManagerStoreFederatedPSLMatchReturnedByGetDoesNotTriggerBubble) {
  PasswordForm psl_federated = subdomain_form_;
  psl_federated.federation_origin =
      url::SchemeHostPort(GURL("https://google.com/"));
  psl_federated.password_value = PasswordString();
  store_->AddLogin(password_manager::FromPasswordForm(psl_federated));

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional,
          /*include_passwords=*/false,
          /*federations=*/{GURL("https://google.com/")},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();
  ASSERT_TRUE(called);
  ASSERT_TRUE(credential);
  ASSERT_EQ(CredentialType::CREDENTIAL_TYPE_FEDERATED, credential->type);

  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  called = false;
  CallStore(*credential, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_THAT(passwords,
              testing::UnorderedElementsAre(
                  testing::Key("federation://example.com/google.com"),
                  testing::Key(psl_federated.signon_realm)));
}

// Storing a credential identical to a grouped match must prompt as well.
TEST_P(CredentialManagerImplTest,
       CredentialManagerStoreGroupedMatchTriggersBubble) {
  PasswordForm grouped_form = affiliated_form1_;
  grouped_form.skip_zero_click = false;
  grouped_form.match_type = affiliations::MatchType::kGrouped;
  grouped_form.username_value = form_.username_value;
  grouped_form.password_value = form_.password_value;
  store_->AddLogin(password_manager::FromPasswordForm(grouped_form));

  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(),
      /*affiliated_realms=*/{},
      /*grouped_realms=*/{kTestAndroidRealm1});
  auto info = PasswordFormToCredentialInfo(form_);
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  // Only the original credential is stored; the new one is pending.
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_THAT(passwords,
              testing::ElementsAre(testing::Key(grouped_form.signon_realm)));
  ASSERT_TRUE(pending_manager);
  EXPECT_EQ(info.id, pending_manager->GetPendingCredentials().username_value);
}

// Updating an exact match via `Store()` must not overwrite a cross-domain
// grouped match that shares the same username and old password.
TEST_P(CredentialManagerImplTest,
       CredentialManagerStoreUpdateDoesNotModifyGroupedMatch) {
  form_.actor_login_approved = true;
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  PasswordForm grouped_form = cross_origin_form_;
  grouped_form.username_value = form_.username_value;
  grouped_form.password_value = form_.password_value;
  grouped_form.SetPasswordBackupNote(u"backup_password");
  grouped_form.actor_login_approved = false;
  store_->AddLogin(password_manager::FromPasswordForm(grouped_form));

  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(),
      /*affiliated_realms=*/{},
      /*grouped_realms=*/{grouped_form.signon_realm});

  CredentialInfo updated_info = PasswordFormToCredentialInfo(form_);
  updated_info.password = u"NewPassword";

  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(0);
  bool called = false;
  CallStore(updated_info, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  ASSERT_EQ(1u, passwords[form_.signon_realm].size());
  EXPECT_EQ(PasswordString(u"NewPassword"),
            passwords[form_.signon_realm][0].password_value);

  ASSERT_EQ(1u, passwords[grouped_form.signon_realm].size());
  const PasswordForm& stored_grouped = passwords[grouped_form.signon_realm][0];
  EXPECT_EQ(form_.password_value, stored_grouped.password_value);
  EXPECT_EQ(u"backup_password", stored_grouped.GetPasswordBackup());
  EXPECT_FALSE(stored_grouped.actor_login_approved);
}

// Affiliated credentials are already available to the current origin, so
// storing an identical one doesn't prompt and doesn't create a copy.
TEST_P(CredentialManagerImplTest,
       CredentialManagerStoreAffiliatedMatchDoesNotTriggerBubble) {
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form1_));
  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(),
      /*affiliated_realms=*/{kTestAndroidRealm1});

  CredentialInfo info = PasswordFormToCredentialInfo(affiliated_form1_);
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_THAT(passwords, testing::ElementsAre(
                             testing::Key(affiliated_form1_.signon_realm)));
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerStorePSLMatchWithDifferentUsernameTriggersBubble) {
  std::u16string delta = u"_totally_different";
  PasswordForm psl_form = subdomain_form_;
  psl_form.username_value = form_.username_value + delta;
  psl_form.password_value = form_.password_value;
  store_->AddLogin(password_manager::FromPasswordForm(psl_form));

  // Calling 'Store' with a new credential that is a PSL match for an existing
  // credential but has a different username should prompt the user and not
  // result in a silent save.
  auto info = PasswordFormToCredentialInfo(form_);
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  // Check that only the initial credential is present in the password store
  // and the new one is still pending.
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_EQ(1U, passwords.size());
  EXPECT_EQ(1U, passwords[psl_form.signon_realm].size());

  const auto& pending_cred = pending_manager->GetPendingCredentials();
  EXPECT_EQ(info.id, pending_cred.username_value);
  EXPECT_EQ(info.password, pending_cred.password_value);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerStorePSLMatchWithDifferentPasswordTriggersBubble) {
  std::u16string delta = u"_totally_different";
  PasswordForm psl_form = subdomain_form_;
  psl_form.username_value = form_.username_value;
  psl_form.password_value =
      PasswordString(form_.password_value.value() + delta);
  store_->AddLogin(password_manager::FromPasswordForm(psl_form));

  // Calling 'Store' with a new credential that is a PSL match for an existing
  // credential but has a different password should prompt the user and not
  // result in a silent save.
  auto info = PasswordFormToCredentialInfo(form_);
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();
  EXPECT_TRUE(called);

  // Check that only the initial credential is present in the password store
  // and the new one is still pending.
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_EQ(1U, passwords.size());
  EXPECT_EQ(1U, passwords[psl_form.signon_realm].size());

  const auto& pending_cred = pending_manager->GetPendingCredentials();
  EXPECT_EQ(info.id, pending_cred.username_value);
  EXPECT_EQ(info.password, pending_cred.password_value);
}

TEST_P(CredentialManagerImplTest, CredentialManagerStoreOverwriteZeroClick) {
  form_.skip_zero_click = true;
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  // Calling 'Store' with a credential that matches |form_| should update
  // the credential without prompting the user.
  auto info = PasswordFormToCredentialInfo(form_);
  bool called = false;
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  CallStore(info, base::BindOnce(&RespondCallback, &called));

  // Allow the PasswordFormManager to talk to the password store, determine
  // the form is a match for an existing form, and update the PasswordStore.
  RunAllPendingTasks();

  // Verify that the update toggled the skip_zero_click flag off.
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerFederatedStoreOverwriteZeroClick) {
  form_.federation_origin = url::SchemeHostPort(GURL("https://example.com/"));
  form_.password_value = PasswordString();
  form_.skip_zero_click = true;
  form_.signon_realm = "federation://example.com/example.com";
  form_.match_type = affiliations::MatchType::kExact;
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  // Calling 'Store' with a credential that matches |form_| should update
  // the credential without prompting the user.
  auto info = PasswordFormToCredentialInfo(form_);
  bool called = false;
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  CallStore(info, base::BindOnce(&RespondCallback, &called));

  // Allow the PasswordFormManager to talk to the password store, determine
  // the form is a match for an existing form, and update the PasswordStore.
  RunAllPendingTasks();

  // Verify that the update toggled the skip_zero_click flag off.
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);
}

TEST_P(CredentialManagerImplTest, CredentialManagerGetOverwriteZeroClick) {
  // Set the global zero click flag on, and populate the PasswordStore with a
  // form that's set to skip zero click and has a primary key that won't match
  // credentials initially created via `store()`.
  client_->set_zero_click_enabled(true);
  form_.skip_zero_click = true;
  form_.username_element = u"username-element";
  form_.password_element = u"password-element";
  form_.url = GURL("https://example.com/old_form.html");
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, true, federations,
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  EXPECT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);

  // Verify that the update toggled the skip_zero_click flag.
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);
}

// Verifies that choosing an unnotified shared credential in the Credential
// Management API's account chooser does not clear `skip_zero_click` (since the
// chooser does not show sharing attribution), whereas choosing it after
// `sharing_notification_displayed` is true opts into zero-click as usual.
TEST_P(CredentialManagerImplTest,
       CredentialManagerGetPreservesZeroClickForUnnotifiedSharedCredential) {
  client_->set_zero_click_enabled(true);
  form_.type = PasswordForm::Type::kReceivedViaSharing;
  form_.sharing_notification_displayed = false;
  form_.skip_zero_click = true;
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, true, /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();

  EXPECT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_PASSWORD, credential->type);

  // `skip_zero_click` remains true while the sharing notification is unshown.
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_TRUE(passwords[form_.signon_realm][0].skip_zero_click);

  // After the user has been notified about the shared credential, selecting it
  // in the account chooser clears `skip_zero_click` for future auto-sign-in.
  form_.sharing_notification_displayed = true;
  store_->UpdateLogin(password_manager::FromPasswordForm(form_));
  RunAllPendingTasks();

  called = false;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  CallGet(CredentialMediationRequirement::kOptional, true, /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();

  EXPECT_TRUE(called);
  passwords = GetAllLoginsSync(store_.get());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerSignInWithSavingDisabledForCurrentPage) {
  auto info = PasswordFormToCredentialInfo(form_);
  EXPECT_CALL(*client_,
              IsSavingAndFillingEnabled(url::Origin::Create(form_.url), _))
      .WillRepeatedly(Return(false));
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(*client_, NotifyStorePasswordCalled).Times(0);

  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));

  RunAllPendingTasks();

  EXPECT_TRUE(called);
}

// Tests that `Store()` aborts without prompting when saving becomes disabled
// while the password store fetch is in flight.
TEST_P(CredentialManagerImplTest, StoreAbortedWhenSavingDisabledMidFetch) {
  bool saving_enabled = true;
  ON_CALL(*client_, IsSavingAndFillingEnabled)
      .WillByDefault(testing::ReturnPointee(&saving_enabled));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(0);

  CallStore(PasswordFormToCredentialInfo(form_), base::DoNothing());
  saving_enabled = false;
  RunAllPendingTasks();
}

// Tests that `Get()` returns an empty credential without auto-signing in when
// filling becomes disabled while the password store fetch is in flight.
TEST_P(CredentialManagerImplTest, GetEmptyWhenFillingDisabledMidFetch) {
  store_->AddLogin(FromPasswordForm(form_));
  bool filling_enabled = true;
  ON_CALL(*client_, IsFillingEnabled)
      .WillByDefault(testing::ReturnPointee(&filling_enabled));
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kSilent, /*include_passwords=*/true,
          /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  filling_enabled = false;
  RunAllPendingTasks();

  ASSERT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
}

// Tests that `Get()` returns an empty credential and leaves `skip_zero_click`
// unchanged when filling becomes disabled while the account chooser is open.
TEST_P(CredentialManagerImplTest, GetEmptyWhenFillingDisabledDuringChooser) {
  form_.skip_zero_click = true;
  store_->AddLogin(FromPasswordForm(form_));
  bool filling_enabled = true;
  ON_CALL(*client_, IsFillingEnabled)
      .WillByDefault(testing::ReturnPointee(&filling_enabled));
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).WillOnce([&] {
    filling_enabled = false;
    return true;
  });

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, /*include_passwords=*/true,
          /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();

  ASSERT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  ASSERT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_TRUE(passwords[form_.signon_realm][0].skip_zero_click);
}

TEST_P(CredentialManagerImplTest, CredentialManagerOnPreventSilentAccess) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  store_->AddLogin(password_manager::FromPasswordForm(subdomain_form_));
  store_->AddLogin(password_manager::FromPasswordForm(cross_origin_form_));

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_EQ(3U, passwords.size());
  EXPECT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_EQ(1U, passwords[subdomain_form_.signon_realm].size());
  EXPECT_EQ(1U, passwords[cross_origin_form_.signon_realm].size());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);
  EXPECT_FALSE(passwords[subdomain_form_.signon_realm][0].skip_zero_click);
  EXPECT_FALSE(passwords[cross_origin_form_.signon_realm][0].skip_zero_click);

  bool called = false;
  CallPreventSilentAccess(base::BindOnce(&RespondCallback, &called));

  RunAllPendingTasks();

  EXPECT_TRUE(called);

  passwords = GetAllLoginsSync(store_.get());
  EXPECT_EQ(3U, passwords.size());
  EXPECT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_EQ(1U, passwords[subdomain_form_.signon_realm].size());
  EXPECT_EQ(1U, passwords[cross_origin_form_.signon_realm].size());
  EXPECT_TRUE(passwords[form_.signon_realm][0].skip_zero_click);
  EXPECT_TRUE(passwords[subdomain_form_.signon_realm][0].skip_zero_click);
  EXPECT_FALSE(passwords[cross_origin_form_.signon_realm][0].skip_zero_click);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnPreventSilentAccessIncognito) {
  EXPECT_CALL(*client_, IsSavingAndFillingEnabled)
      .WillRepeatedly(Return(false));
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  ASSERT_EQ(1U, passwords.size());
  ASSERT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);

  bool called = false;
  CallPreventSilentAccess(base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();

  EXPECT_TRUE(called);

  passwords = GetAllLoginsSync(store_.get());
  ASSERT_EQ(1U, passwords.size());
  ASSERT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnPreventMediatedAccessIncognito) {
  EXPECT_CALL(*client_, IsOffTheRecord()).WillRepeatedly(Return(true));
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  ASSERT_EQ(1U, passwords.size());
  ASSERT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);

  bool called = false;
  CredentialManagerError error;
  std::vector<GURL> federations;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, true, federations,
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();

  EXPECT_TRUE(called);
  ASSERT_TRUE(credential);
  EXPECT_FALSE(credential->password);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnPreventSilentAccessWithAffiliation) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  store_->AddLogin(password_manager::FromPasswordForm(cross_origin_form_));
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form1_));
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form2_));

  std::vector<std::string> affiliated_realms;
  affiliated_realms.push_back(kTestAndroidRealm1);
  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(), affiliated_realms);
  RunAllPendingTasks();

  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_EQ(4U, passwords.size());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);
  EXPECT_FALSE(passwords[cross_origin_form_.signon_realm][0].skip_zero_click);
  EXPECT_FALSE(passwords[affiliated_form1_.signon_realm][0].skip_zero_click);
  EXPECT_FALSE(passwords[affiliated_form2_.signon_realm][0].skip_zero_click);

  bool called = false;
  CallPreventSilentAccess(base::BindOnce(&RespondCallback, &called));
  RunAllPendingTasks();

  passwords = GetAllLoginsSync(store_.get());
  EXPECT_EQ(4U, passwords.size());
  EXPECT_TRUE(passwords[form_.signon_realm][0].skip_zero_click);
  EXPECT_FALSE(passwords[cross_origin_form_.signon_realm][0].skip_zero_click);
  EXPECT_TRUE(passwords[affiliated_form1_.signon_realm][0].skip_zero_click);
  EXPECT_FALSE(passwords[affiliated_form2_.signon_realm][0].skip_zero_click);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWithEmptyPasswordStore) {
  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  ExpectCredentialType(CredentialMediationRequirement::kOptional, true,
                       federations, CredentialType::CREDENTIAL_TYPE_EMPTY);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWithEmptyUsernames) {
  form_.username_value.clear();
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  std::vector<GURL> federations;
  ExpectCredentialType(CredentialMediationRequirement::kOptional, true,
                       federations, CredentialType::CREDENTIAL_TYPE_EMPTY);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWithPSLCredential) {
  store_->AddLogin(password_manager::FromPasswordForm(subdomain_form_));
  subdomain_form_.match_type = affiliations::MatchType::kPSL;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr(
                            UnorderedElementsAre(Pointee(
                                MatchesFormExceptStore(subdomain_form_))),
                            _, _));
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  ExpectCredentialType(CredentialMediationRequirement::kOptional, true,
                       std::vector<GURL>(),
                       CredentialType::CREDENTIAL_TYPE_PASSWORD);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWithPSLAndNormalCredentials) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  store_->AddLogin(password_manager::FromPasswordForm(origin_path_form_));
  store_->AddLogin(password_manager::FromPasswordForm(subdomain_form_));

  form_.match_type = affiliations::MatchType::kExact;
  origin_path_form_.match_type = affiliations::MatchType::kExact;

  EXPECT_CALL(*client_,
              PromptUserToChooseCredentialsPtr(
                  UnorderedElementsAre(
                      Pointee(MatchesFormExceptStore(origin_path_form_)),
                      Pointee(MatchesFormExceptStore(form_))),
                  _, _));

  ExpectCredentialType(CredentialMediationRequirement::kOptional, true,
                       std::vector<GURL>(),
                       CredentialType::CREDENTIAL_TYPE_PASSWORD);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWithEmptyAndNonemptyUsernames) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  PasswordForm empty = form_;
  empty.username_value.clear();
  store_->AddLogin(password_manager::FromPasswordForm(empty));
  PasswordForm duplicate = form_;
  duplicate.username_element = u"different_username_element";
  store_->AddLogin(password_manager::FromPasswordForm(duplicate));

  std::vector<GURL> federations;
  ExpectZeroClickSignInSuccess(CredentialMediationRequirement::kOptional, true,
                               federations,
                               CredentialType::CREDENTIAL_TYPE_PASSWORD);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWithDuplicates) {
  // Add 6 credentials. Two buckets of duplicates, one empty username and one
  // federated one. There should be just 3 in the account chooser.
  form_.username_element = u"username_element";
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  PasswordForm empty = form_;
  empty.username_value.clear();
  store_->AddLogin(password_manager::FromPasswordForm(empty));
  PasswordForm duplicate = form_;
  duplicate.username_element = u"username_element2";
  store_->AddLogin(password_manager::FromPasswordForm(duplicate));

  store_->AddLogin(password_manager::FromPasswordForm(origin_path_form_));
  duplicate = origin_path_form_;
  duplicate.username_element = u"username_element4";
  store_->AddLogin(password_manager::FromPasswordForm(duplicate));
  PasswordForm federated = origin_path_form_;
  federated.password_value.clear();
  federated.federation_origin =
      url::SchemeHostPort(GURL("https://google.com/"));
  federated.signon_realm =
      "federation://" + federated.url.GetHost() + "/google.com";
  store_->AddLogin(password_manager::FromPasswordForm(federated));

  form_.match_type = affiliations::MatchType::kExact;
  origin_path_form_.match_type = affiliations::MatchType::kExact;
  federated.match_type = affiliations::MatchType::kExact;

  EXPECT_CALL(*client_,
              PromptUserToChooseCredentialsPtr(
                  UnorderedElementsAre(
                      Pointee(MatchesFormExceptStore(form_)),
                      Pointee(MatchesFormExceptStore(origin_path_form_)),
                      Pointee(MatchesFormExceptStore(federated))),
                  _, _));

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  std::vector<GURL> federations;
  federations.emplace_back("https://google.com/");
  CallGet(CredentialMediationRequirement::kOptional, true, federations,
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWithCrossOriginPasswordStore) {
  store_->AddLogin(password_manager::FromPasswordForm(cross_origin_form_));

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  ExpectCredentialType(CredentialMediationRequirement::kOptional, true,
                       federations, CredentialType::CREDENTIAL_TYPE_EMPTY);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWithFullPasswordStore) {
  client_->set_zero_click_enabled(false);
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, true, federations,
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  EXPECT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
}

TEST_P(
    CredentialManagerImplTest,
    CredentialManagerOnRequestCredentialWithZeroClickOnlyEmptyPasswordStore) {
  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, true,
                               federations);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWithZeroClickOnlyFullPasswordStore) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  client_->set_first_run_seen(true);

  std::vector<GURL> federations;

  EXPECT_CALL(*client_, NotifyUserCouldBeAutoSignedInPtr).Times(0);

  ExpectZeroClickSignInSuccess(CredentialMediationRequirement::kSilent, true,
                               federations,
                               CredentialType::CREDENTIAL_TYPE_PASSWORD);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWithoutPasswords) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  client_->set_first_run_seen(true);

  std::vector<GURL> federations;

  EXPECT_CALL(*client_, NotifyUserCouldBeAutoSignedInPtr).Times(0);
  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, false,
                               federations);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialFederatedMatch) {
  form_.federation_origin = url::SchemeHostPort(GURL("https://example.com/"));
  form_.password_value = PasswordString();
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  client_->set_first_run_seen(true);

  std::vector<GURL> federations;
  federations.emplace_back("https://example.com/");

  EXPECT_CALL(*client_, NotifyUserCouldBeAutoSignedInPtr).Times(0);

  ExpectZeroClickSignInSuccess(CredentialMediationRequirement::kSilent, true,
                               federations,
                               CredentialType::CREDENTIAL_TYPE_FEDERATED);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialFederatedNoMatch) {
  form_.federation_origin = url::SchemeHostPort(GURL("https://example.com/"));
  form_.password_value = PasswordString();
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  client_->set_first_run_seen(true);

  std::vector<GURL> federations;
  federations.emplace_back("https://not-example.com/");

  EXPECT_CALL(*client_, NotifyUserCouldBeAutoSignedInPtr).Times(0);

  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, true,
                               federations);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialAffiliatedPasswordMatch) {
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form1_));
  client_->set_first_run_seen(true);

  std::vector<GURL> federations;
  std::vector<std::string> affiliated_realms;
  affiliated_realms.push_back(kTestAndroidRealm1);
  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(), affiliated_realms);

  // We pass in 'true' for the 'include_passwords' argument to ensure that
  // password-type credentials are included as potential matches.
  ExpectZeroClickSignInSuccess(CredentialMediationRequirement::kSilent, true,
                               federations,
                               CredentialType::CREDENTIAL_TYPE_PASSWORD);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialAffiliatedPasswordNoMatch) {
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form1_));
  client_->set_first_run_seen(true);

  std::vector<GURL> federations;
  std::vector<std::string> affiliated_realms;
  affiliated_realms.push_back(kTestAndroidRealm1);
  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(), affiliated_realms);

  // We pass in 'false' for the 'include_passwords' argument to ensure that
  // password-type credentials are excluded as potential matches.
  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, false,
                               federations);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialAffiliatedFederatedMatch) {
  affiliated_form1_.federation_origin =
      url::SchemeHostPort(GURL("https://example.com/"));
  affiliated_form1_.password_value = PasswordString();
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form1_));
  client_->set_first_run_seen(true);

  std::vector<GURL> federations;
  federations.emplace_back("https://example.com/");

  std::vector<std::string> affiliated_realms;
  affiliated_realms.push_back(kTestAndroidRealm1);
  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(), affiliated_realms);

  ExpectZeroClickSignInSuccess(CredentialMediationRequirement::kSilent, true,
                               federations,
                               CredentialType::CREDENTIAL_TYPE_FEDERATED);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialAffiliatedFederatedNoMatch) {
  affiliated_form1_.federation_origin =
      url::SchemeHostPort(GURL("https://example.com/"));
  affiliated_form1_.password_value = PasswordString();
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form1_));
  client_->set_first_run_seen(true);

  std::vector<GURL> federations;
  federations.emplace_back("https://not-example.com/");

  std::vector<std::string> affiliated_realms;
  affiliated_realms.push_back(kTestAndroidRealm1);
  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(), affiliated_realms);

  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, true,
                               federations);
}

TEST_P(CredentialManagerImplTest, RequestCredentialWithoutFirstRun) {
  client_->set_first_run_seen(false);
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  form_.match_type = affiliations::MatchType::kExact;

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, NotifyUserCouldBeAutoSignedInPtr(
                            Pointee(MatchesFormExceptStore(form_))));

  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, true,
                               federations);
}

TEST_P(CredentialManagerImplTest, RequestCredentialWithFirstRunAndSkip) {
  client_->set_first_run_seen(true);
  form_.skip_zero_click = true;
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  form_.match_type = affiliations::MatchType::kExact;

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, NotifyUserCouldBeAutoSignedInPtr(
                            Pointee(MatchesFormExceptStore(form_))));

  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, true,
                               federations);
}

TEST_P(CredentialManagerImplTest, RequestCredentialWithTLSErrors) {
  // If we encounter TLS errors, we won't return credentials.
  EXPECT_CALL(*client_, IsFillingEnabled).WillRepeatedly(Return(false));

  store_->AddLogin(password_manager::FromPasswordForm(form_));
  std::vector<GURL> federations;

  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, true,
                               federations);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWithZeroClickOnlyTwoPasswordStore) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  store_->AddLogin(password_manager::FromPasswordForm(origin_path_form_));

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  // With two items in the password store, we shouldn't get credentials back.
  ExpectCredentialType(CredentialMediationRequirement::kSilent, true,
                       federations, CredentialType::CREDENTIAL_TYPE_EMPTY);
}

TEST_P(CredentialManagerImplTest,
       OnRequestCredentialWithZeroClickOnlyAndSkipZeroClickPasswordStore) {
  form_.skip_zero_click = true;
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  store_->AddLogin(password_manager::FromPasswordForm(origin_path_form_));

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  // With two items in the password store, we shouldn't get credentials back,
  // even though only one item has |skip_zero_click| set |false|.
  ExpectCredentialType(CredentialMediationRequirement::kSilent, true,
                       federations, CredentialType::CREDENTIAL_TYPE_EMPTY);
}

TEST_P(CredentialManagerImplTest,
       OnRequestCredentialWithZeroClickOnlyCrossOriginPasswordStore) {
  store_->AddLogin(password_manager::FromPasswordForm(cross_origin_form_));
  form_.skip_zero_click = true;
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  // We only have cross-origin zero-click credentials; they should not be
  // returned.
  ExpectCredentialType(CredentialMediationRequirement::kSilent, true,
                       federations, CredentialType::CREDENTIAL_TYPE_EMPTY);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerOnRequestCredentialWhileRequestPending) {
  client_->set_zero_click_enabled(false);
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  // 1st request.
  bool called_1 = false;
  CredentialManagerError error_1;
  std::optional<CredentialInfo> credential_1;
  CallGet(CredentialMediationRequirement::kOptional, true, federations,
          base::BindOnce(&GetCredentialCallback, &called_1, &error_1,
                         &credential_1));
  // 2nd request.
  bool called_2 = false;
  CredentialManagerError error_2;
  std::optional<CredentialInfo> credential_2;
  CallGet(CredentialMediationRequirement::kOptional, true, federations,
          base::BindOnce(&GetCredentialCallback, &called_2, &error_2,
                         &credential_2));

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  // Execute the PasswordStore asynchronousness.
  RunAllPendingTasks();

  // Check that the second request triggered a rejection.
  EXPECT_TRUE(called_2);
  EXPECT_EQ(CredentialManagerError::PENDING_REQUEST, error_2);
  EXPECT_FALSE(credential_2);

  // Check that the first request resolves.
  EXPECT_TRUE(called_1);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error_1);
  EXPECT_NE(CredentialType::CREDENTIAL_TYPE_EMPTY, credential_1->type);
}

TEST_P(CredentialManagerImplTest, CredentialManagerRequestWhenActorIsActive) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);
  ON_CALL(*client_, HasActorTaskOnTab()).WillByDefault(Return(true));

  bool call = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, true, federations,
          base::BindOnce(&GetCredentialCallback, &call, &error, &credential));
  RunAllPendingTasks();

  EXPECT_TRUE(call);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
}

// Tests that `Get()` returns an empty credential if an actor task attaches to
// the tab while the async password store lookup is in flight.
TEST_P(CredentialManagerImplTest,
       CredentialManagerRequestBlockedWhenActorAttachesMidLookup) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);
  ON_CALL(*client_, HasActorTaskOnTab()).WillByDefault(Return(false));

  bool call = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, true, federations,
          base::BindOnce(&GetCredentialCallback, &call, &error, &credential));
  // Actor attaches to the tab before the async store lookup completes.
  ON_CALL(*client_, HasActorTaskOnTab()).WillByDefault(Return(true));
  RunAllPendingTasks();

  EXPECT_TRUE(call);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
}

// Tests that `Get()` returns an empty credential and leaves `skip_zero_click`
// unchanged if an actor task attaches while the account chooser is showing.
TEST_P(CredentialManagerImplTest,
       CredentialManagerRequestBlockedWhenActorAttachesDuringChooser) {
  form_.skip_zero_click = true;
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  bool has_actor_task = false;
  ON_CALL(*client_, HasActorTaskOnTab())
      .WillByDefault(testing::ReturnPointee(&has_actor_task));
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).WillOnce([&] {
    has_actor_task = true;
    return true;
  });

  bool call = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, true, /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &call, &error, &credential));
  RunAllPendingTasks();

  EXPECT_TRUE(call);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  ASSERT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_TRUE(passwords[form_.signon_realm][0].skip_zero_click);
}

TEST_P(CredentialManagerImplTest,
       CredentialManagerSucceedsWhenActorIsNotActive) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(1);
  ON_CALL(*client_, HasActorTaskOnTab()).WillByDefault(Return(false));

  bool call = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, true, federations,
          base::BindOnce(&GetCredentialCallback, &call, &error, &credential));
  RunAllPendingTasks();

  EXPECT_TRUE(call);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_NE(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
}

TEST_P(CredentialManagerImplTest, ResetSkipZeroClickInProfileStoreAfterPrompt) {
  // Turn on the global zero-click flag, and add two credentials in separate
  // origins, both set to skip zero-click.
  client_->set_zero_click_enabled(true);
  form_.skip_zero_click = true;
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  cross_origin_form_.skip_zero_click = true;
  store_->AddLogin(password_manager::FromPasswordForm(cross_origin_form_));

  // Sanity check.
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  EXPECT_EQ(2U, passwords.size());
  EXPECT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_EQ(1U, passwords[cross_origin_form_.signon_realm].size());
  EXPECT_TRUE(passwords[form_.signon_realm][0].skip_zero_click);
  EXPECT_TRUE(passwords[cross_origin_form_.signon_realm][0].skip_zero_click);

  // Trigger a request which should return the credential found in |form_|, and
  // wait for it to process.
  std::vector<GURL> federations;
  // Check that the form in the database has been updated. `OnRequestCredential`
  // generates a call to prompt the user to choose a credential.
  // MockPasswordManagerClient mocks a user choice, and when users choose a
  // credential (and have the global zero-click flag enabled), we make sure that
  // they'll be logged in again next time.
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, true, federations,
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  passwords = GetAllLoginsSync(store_.get());
  EXPECT_EQ(2U, passwords.size());
  EXPECT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_EQ(1U, passwords[cross_origin_form_.signon_realm].size());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);
  EXPECT_TRUE(passwords[cross_origin_form_.signon_realm][0].skip_zero_click);
}

TEST_P(CredentialManagerImplTest, ResetSkipZeroClickInAccountStoreAfterPrompt) {
  // This test is relevant only for account store users.
  if (!GetParam()) {
    return;
  }
  DCHECK(account_store_);
  // This is simplified version of the test above that tests against the account
  // store.
  // Turn on the global zero-click flag, and add the credential for
  // |kTestWebOrigin| and set to skip zero-click.
  client_->set_zero_click_enabled(true);
  form_.skip_zero_click = true;
  account_store_->AddLogin(password_manager::FromPasswordForm(form_));

  // Trigger a request which should return the credential found in |form_|, and
  // wait for it to process.
  // Check that the form in the database has been updated. `OnRequestCredential`
  // generates a call to prompt the user to choose a credential.
  // MockPasswordManagerClient mocks a user choice, and when users choose a
  // credential (and have the global zero-click flag enabled), we make sure that
  // they'll be logged in again next time.
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, true, /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  TestPasswordStore::PasswordMap passwords =
      GetAllLoginsSync(account_store_.get());
  ASSERT_EQ(1U, passwords.size());
  ASSERT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);
}

TEST_P(CredentialManagerImplTest,
       ResetSkipZeroClickInAccountStoreAfterPromptIfExistsInBothStores) {
  // This test is relevant only for account store users.
  if (!GetParam()) {
    return;
  }
  DCHECK(account_store_);
  // This is simplified version of the test above that tests against both the
  // profile the account stores. When the same credential is stored in both
  // stores, we favor the one in the account.

  // Turn on the global zero-click flag, and add the credential for
  // |kTestWebOrigin| , both set to skip zero-click on both stores.
  client_->set_zero_click_enabled(true);
  form_.skip_zero_click = true;
  account_store_->AddLogin(password_manager::FromPasswordForm(form_));
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  // Trigger a request which should return the credential found in |form_|, and
  // wait for it to process.
  // Check that the form in the database has been updated. `OnRequestCredential`
  // generates a call to prompt the user to choose a credential.
  // MockPasswordManagerClient mocks a user choice, and when users choose a
  // credential (and have the global zero-click flag enabled), we make sure that
  // they'll be logged in again next time.
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, true, /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  // Only the one in the account store is affected.
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  ASSERT_EQ(1U, passwords.size());
  ASSERT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_TRUE(passwords[form_.signon_realm][0].skip_zero_click);

  passwords = GetAllLoginsSync(account_store_.get());
  ASSERT_EQ(1U, passwords.size());
  ASSERT_EQ(1U, passwords[form_.signon_realm].size());
  EXPECT_FALSE(passwords[form_.signon_realm][0].skip_zero_click);
}

TEST_P(CredentialManagerImplTest, IncognitoZeroClickRequestCredential) {
  EXPECT_CALL(*client_, IsOffTheRecord()).WillRepeatedly(Return(true));
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  std::vector<GURL> federations;
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);

  ExpectCredentialType(CredentialMediationRequirement::kSilent, true,
                       federations, CredentialType::CREDENTIAL_TYPE_EMPTY);
}

TEST_P(CredentialManagerImplTest, ZeroClickWithAffiliatedFormInPasswordStore) {
  // Insert the affiliated form into the store, and mock out the association
  // with the current origin. As it's the only form matching the origin, it
  // ought to be returned automagically.
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form1_));

  std::vector<std::string> affiliated_realms = {kTestAndroidRealm1};
  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(), affiliated_realms);

  std::vector<GURL> federations;
  ExpectZeroClickSignInSuccess(CredentialMediationRequirement::kSilent, true,
                               federations,
                               CredentialType::CREDENTIAL_TYPE_PASSWORD);
}

TEST_P(CredentialManagerImplTest,
       ZeroClickWithTwoAffiliatedFormsInPasswordStore) {
  // Insert two affiliated forms into the store, and mock out the association
  // with the current origin. Multiple forms === no zero-click sign in.
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form1_));
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form2_));

  std::vector<GURL> federations;
  std::vector<std::string> affiliated_realms;
  affiliated_realms.push_back(kTestAndroidRealm1);
  affiliated_realms.push_back(kTestAndroidRealm2);
  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(), affiliated_realms);

  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, true,
                               federations);
}

TEST_P(CredentialManagerImplTest,
       ZeroClickWithUnaffiliatedFormsInPasswordStore) {
  // Insert the affiliated form into the store, but don't mock out the
  // association with the current origin. No association === no zero-click sign
  // in.
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form1_));

  std::vector<std::string> affiliated_realms;
  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(), affiliated_realms);

  PasswordFormDigest digest = cm_service_impl_->GetSynthesizedFormForOrigin();
  digest.url = HttpURLFromHttps(digest.url);
  digest.signon_realm = digest.url.spec();
#if !BUILDFLAG(IS_ANDROID)
  // The second call happens for HTTP as the migration is triggered.
  mock_match_helper_->ExpectCallToGetAffiliatedAndGrouped(digest,
                                                          affiliated_realms);
#endif

  std::vector<GURL> federations;
  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, true,
                               federations);
}

TEST_P(CredentialManagerImplTest,
       ZeroClickWithFormAndUnaffiliatedFormsInPasswordStore) {
  // Insert the affiliated form into the store, along with a real form for the
  // origin, and don't mock out the association with the current origin. No
  // association + existing form === zero-click sign in.
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  store_->AddLogin(password_manager::FromPasswordForm(affiliated_form1_));

  std::vector<GURL> federations;
  std::vector<std::string> affiliated_realms;
  SetupAffiliatedAndGroupedRealms(
      cm_service_impl_->GetSynthesizedFormForOrigin(), affiliated_realms);

  ExpectZeroClickSignInSuccess(CredentialMediationRequirement::kSilent, true,
                               federations,
                               CredentialType::CREDENTIAL_TYPE_PASSWORD);
}

TEST_P(CredentialManagerImplTest, ZeroClickWithPSLCredential) {
  subdomain_form_.skip_zero_click = false;
  store_->AddLogin(password_manager::FromPasswordForm(subdomain_form_));

  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, true,
                               std::vector<GURL>());
}

TEST_P(CredentialManagerImplTest, ZeroClickWithPSLAndNormalCredentials) {
  form_.password_value.clear();
  form_.federation_origin = url::SchemeHostPort(GURL("https://google.com/"));
  form_.signon_realm = "federation://" + form_.url.GetHost() + "/google.com";
  form_.skip_zero_click = false;
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  store_->AddLogin(password_manager::FromPasswordForm(subdomain_form_));

  std::vector<GURL> federations = {GURL("https://google.com/")};
  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kSilent, true,
                               federations);
}

TEST_P(CredentialManagerImplTest, ZeroClickAfterMigratingHttpCredential) {
  // There is an http credential saved. It should be migrated and used for auto
  // sign-in.
  form_.url = HttpURLFromHttps(form_.url);
  form_.signon_realm = form_.url.DeprecatedGetOriginAsURL().spec();
  // That is the default value for old credentials.
  form_.skip_zero_click = true;
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  std::vector<GURL> federations;
  ExpectZeroClickSignInSuccess(CredentialMediationRequirement::kSilent, true,
                               federations,
                               CredentialType::CREDENTIAL_TYPE_PASSWORD);
}

TEST_P(CredentialManagerImplTest, ZeroClickOnLocalhost) {
  // HTTP scheme is valid for localhost. Nothing should crash.
  client_->set_last_committed_url(GURL("http://127.0.0.1:8000/"));

  std::vector<GURL> federations;
  ExpectZeroClickSignInFailure(CredentialMediationRequirement::kOptional, true,
                               federations);
}

TEST_P(CredentialManagerImplTest, MediationRequiredPreventsAutoSignIn) {
  form_.skip_zero_click = false;
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  std::vector<GURL> federations;
  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr).Times(0);
  CallGet(CredentialMediationRequirement::kRequired, true, federations,
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  EXPECT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_PASSWORD, credential->type);
}

TEST_P(CredentialManagerImplTest, GetSynthesizedFormForOrigin) {
  PasswordFormDigest synthesized =
      cm_service_impl_->GetSynthesizedFormForOrigin();
  EXPECT_EQ(kTestWebOrigin, synthesized.url.spec());
  EXPECT_EQ(kTestWebOrigin, synthesized.signon_realm);
  EXPECT_EQ(PasswordForm::Scheme::kHtml, synthesized.scheme);
}

TEST_P(CredentialManagerImplTest, BlockedPasswordCredential) {
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));

  auto info = PasswordFormToCredentialInfo(form_);
  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));
  // Allow the PasswordFormManager to talk to the password store
  RunAllPendingTasks();

  ASSERT_TRUE(pending_manager);
  pending_manager->Blocklist();
  // Allow the PasswordFormManager to talk to the password store.
  RunAllPendingTasks();

  // Verify that the site is blocked.
  PasswordForm blocked_form;
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  blocked_form.blocked_by_user = true;
  blocked_form.url = form_.url;
  blocked_form.signon_realm = form_.signon_realm;
  blocked_form.date_created = passwords[form_.signon_realm][0].date_created;
  EXPECT_THAT(passwords[form_.signon_realm],
              ElementsAre(MatchesFormExceptStore(blocked_form)));
}

TEST_P(CredentialManagerImplTest, BlockedFederatedCredential) {
  form_.federation_origin = url::SchemeHostPort(GURL("https://example.com/"));
  form_.password_value = PasswordString();
  form_.signon_realm = "federation://example.com/example.com";

  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  auto info = PasswordFormToCredentialInfo(form_);
  bool called = false;
  CallStore(info, base::BindOnce(&RespondCallback, &called));
  // Allow the PasswordFormManager to talk to the password store
  RunAllPendingTasks();

  ASSERT_TRUE(pending_manager);
  pending_manager->Blocklist();
  // Allow the PasswordFormManager to talk to the password store.
  RunAllPendingTasks();

  // Verify that the site is blocked.
  TestPasswordStore::PasswordMap passwords = GetAllLoginsSync(store_.get());
  ASSERT_TRUE(passwords.count(form_.url.spec()));
  PasswordForm blocked_form;
  blocked_form.blocked_by_user = true;
  blocked_form.url = form_.url;
  blocked_form.signon_realm = blocked_form.url.spec();
  blocked_form.date_created =
      passwords[blocked_form.signon_realm][0].date_created;
  EXPECT_THAT(passwords[blocked_form.signon_realm],
              ElementsAre(MatchesFormExceptStore(blocked_form)));
}

TEST_P(CredentialManagerImplTest, RespecBlockedPasswordCredential) {
  PasswordForm blocked_form;
  blocked_form.blocked_by_user = true;
  blocked_form.url = form_.url;
  blocked_form.signon_realm = blocked_form.url.spec();
  store_->AddLogin(password_manager::FromPasswordForm(blocked_form));

  auto info = PasswordFormToCredentialInfo(form_);
  bool called = false;
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  CallStore(info, base::BindOnce(&RespondCallback, &called));
  // Allow the PasswordFormManager to talk to the password store
  RunAllPendingTasks();

  ASSERT_TRUE(pending_manager);
  EXPECT_TRUE(pending_manager->IsBlocklisted());
}

TEST_P(CredentialManagerImplTest, RespectBlockedFederatedCredential) {
  PasswordForm blocked_form;
  blocked_form.blocked_by_user = true;
  blocked_form.url = form_.url;
  blocked_form.signon_realm = blocked_form.url.spec();
  store_->AddLogin(password_manager::FromPasswordForm(blocked_form));

  form_.federation_origin = url::SchemeHostPort(GURL("https://example.com/"));
  form_.password_value = PasswordString();
  form_.signon_realm = "federation://example.com/example.com";
  auto info = PasswordFormToCredentialInfo(form_);
  bool called = false;
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  CallStore(info, base::BindOnce(&RespondCallback, &called));
  // Allow the PasswordFormManager to talk to the password store
  RunAllPendingTasks();

  ASSERT_TRUE(pending_manager);
  EXPECT_TRUE(pending_manager->IsBlocklisted());
}

TEST_P(CredentialManagerImplTest,
       ManagePasswordsUICredentialsUpdatedUnconditionallyInSilentMediation) {
  PasswordForm federated = origin_path_form_;
  federated.federation_origin =
      url::SchemeHostPort(GURL("https://google.com/"));
  federated.signon_realm =
      "federation://" + federated.url.GetHost() + "/google.com";
  store_->AddLogin(password_manager::FromPasswordForm(federated));
  form_.username_value = u"username_value";
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  form_.match_type = affiliations::MatchType::kExact;
  federated.match_type = affiliations::MatchType::kExact;

  EXPECT_CALL(*client_, PasswordWasAutofilled(
                            ElementsAre(MatchesFormExceptStore(form_)), _,
                            ElementsAre(MatchesFormExceptStore(federated)), _));

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  std::vector<GURL> federations;
  federations.emplace_back("https://google.com/");

  CallGet(CredentialMediationRequirement::kSilent, true, federations,
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();
}

// Check that following a call to store() a federated credential is not checked
// for leaks.
TEST_P(CredentialManagerImplTest,
       StoreFederatedCredentialDoesNotStartLeakDetection) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  EXPECT_CALL(*mock_factory, TryCreateLeakCheck).Times(0);
  cm_service_impl()->set_leak_factory(std::move(mock_factory));

  form_.federation_origin = url::SchemeHostPort(GURL("https://example.com/"));
  form_.password_value = PasswordString();
  form_.signon_realm = "federation://example.com/example.com";
  CallStore(PasswordFormToCredentialInfo(form_), base::DoNothing());

  RunAllPendingTasks();
}

// Check that following a call to store() a password credential is checked for
// leaks.
TEST_P(CredentialManagerImplTest, StorePasswordCredentialStartsLeakDetection) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  auto* weak_factory = mock_factory.get();
  cm_service_impl()->set_leak_factory(std::move(mock_factory));

  auto check_instance = std::make_unique<MockLeakDetectionCheck>();
  EXPECT_CALL(*check_instance,
              Start(Eq(LeakDetectionInitiator::kSignInCheck),
                    AllOf(Field(&PasswordForm::url, Eq(form_.url)),
                          Field(&PasswordForm::username_value,
                                Eq(form_.username_value)),
                          Field(&PasswordForm::password_value,
                                Property(&PasswordString::value,
                                         Eq(form_.password_value)))),
                    _));
  EXPECT_CALL(*weak_factory, TryCreateLeakCheck)
      .WillOnce(Return(testing::ByMove(std::move(check_instance))));
  CallStore(PasswordFormToCredentialInfo(form_), base::DoNothing());

  RunAllPendingTasks();
}

// Regression test for crbug.com/562242421: When a Get() request with kRequired
// opens the account chooser, and the Mojo pipe disconnects before the chooser
// is answered, ResetAfterDisconnecting() drops the pending request while the
// chooser callback survives in the UI controller. If a subsequent Get() request
// with kOptional triggers auto sign-in, NotifyUserAutoSignin() closes the old
// chooser and runs its stale callback. That stale callback must not delete the
// active `pending_request_` while ProcessForms() is still executing on the
// stack.
TEST_P(CredentialManagerImplTest,
       AutoSigninAfterDisconnectWithPendingChooserDoesNotUAF) {
  client_->set_zero_click_enabled(true);
  client_->set_first_run_seen(true);
  client_->capture_callback();
  form_.skip_zero_click = false;
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  EXPECT_CALL(*client_, NotifyUserAutoSigninPtr);

  // 1. First Get() request with kRequired opens the account chooser and stores
  // the callback in the UI controller.
  bool called1 = false;
  CredentialManagerError error1 = CredentialManagerError::UNKNOWN;
  std::optional<CredentialInfo> credential1;
  CallGet(
      CredentialMediationRequirement::kRequired, /*include_passwords=*/true,
      /*federations=*/{},
      base::BindOnce(&GetCredentialCallback, &called1, &error1, &credential1));
  RunAllPendingTasks();
  EXPECT_FALSE(called1);

  // 2. The renderer disconnects the Mojo pipe.
  cm_service_impl_->ResetAfterDisconnecting();

  // 3. A new pipe calls Get() with kOptional, which chooses auto sign-in and
  // calls NotifyUserAutoSignin(), synchronously closing the old chooser and
  // running its stale callback.
  bool called2 = false;
  CredentialManagerError error2 = CredentialManagerError::UNKNOWN;
  std::optional<CredentialInfo> credential2;
  CallGet(
      CredentialMediationRequirement::kOptional, /*include_passwords=*/true,
      /*federations=*/{},
      base::BindOnce(&GetCredentialCallback, &called2, &error2, &credential2));
  RunAllPendingTasks();

  EXPECT_FALSE(called1);
  EXPECT_TRUE(called2);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error2);
  ASSERT_TRUE(credential2.has_value());
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_PASSWORD, credential2->type);
  EXPECT_EQ(form_.username_value, credential2->id);
}

TEST_P(CredentialManagerImplTest,
       FederatedCredentialGetNotLoggedWhenActorTaskActive) {
  ON_CALL(*client_, HasActorTaskOnTab()).WillByDefault(Return(true));
  base::HistogramTester histogram_tester;

  ExpectCredentialType(CredentialMediationRequirement::kOptional,
                       /*include_passwords=*/false,
                       /*federations=*/{GURL("https://google.com/")},
                       CredentialType::CREDENTIAL_TYPE_EMPTY);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.CredentialManager.FederatedCredentialGet", 0);
}

TEST_P(CredentialManagerImplTest,
       FederatedCredentialGetNotLoggedWhenIncognito) {
  ON_CALL(*client_, IsOffTheRecord()).WillByDefault(Return(true));
  base::HistogramTester histogram_tester;

  ExpectCredentialType(CredentialMediationRequirement::kOptional,
                       /*include_passwords=*/false,
                       /*federations=*/{GURL("https://google.com/")},
                       CredentialType::CREDENTIAL_TYPE_EMPTY);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.CredentialManager.FederatedCredentialGet", 0);
}

TEST_P(CredentialManagerImplTest,
       FederatedCredentialGetNotLoggedWhenFillingDisabled) {
  ON_CALL(*client_, IsFillingEnabled).WillByDefault(Return(false));
  base::HistogramTester histogram_tester;

  ExpectCredentialType(CredentialMediationRequirement::kOptional,
                       /*include_passwords=*/false,
                       /*federations=*/{GURL("https://google.com/")},
                       CredentialType::CREDENTIAL_TYPE_EMPTY);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.CredentialManager.FederatedCredentialGet", 0);
}

TEST_P(CredentialManagerImplTest,
       FederatedCredentialGetNotLoggedWhenSilentAndZeroClickDisabled) {
  client_->set_zero_click_enabled(false);
  base::HistogramTester histogram_tester;

  ExpectCredentialType(CredentialMediationRequirement::kSilent,
                       /*include_passwords=*/false,
                       /*federations=*/{GURL("https://google.com/")},
                       CredentialType::CREDENTIAL_TYPE_EMPTY);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.CredentialManager.FederatedCredentialGet", 0);
}

TEST_P(CredentialManagerImplTest,
       FederatedCredentialGetNotLoggedWhenPendingRequest) {
  base::HistogramTester histogram_tester;
  const std::vector<GURL> federations = {GURL("https://google.com/")};

  bool called_1 = false;
  CredentialManagerError error_1;
  std::optional<CredentialInfo> credential_1;
  CallGet(CredentialMediationRequirement::kOptional,
          /*include_passwords=*/false, federations,
          base::BindOnce(&GetCredentialCallback, &called_1, &error_1,
                         &credential_1));

  bool called_2 = false;
  CredentialManagerError error_2;
  std::optional<CredentialInfo> credential_2;
  CallGet(CredentialMediationRequirement::kOptional,
          /*include_passwords=*/false, federations,
          base::BindOnce(&GetCredentialCallback, &called_2, &error_2,
                         &credential_2));

  RunAllPendingTasks();

  EXPECT_TRUE(called_1);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error_1);
  EXPECT_TRUE(called_2);
  EXPECT_EQ(CredentialManagerError::PENDING_REQUEST, error_2);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.CredentialManager.FederatedCredentialGet",
      metrics_util::CredentialManagerFederatedCredentialGet::kRequested, 1);
}

TEST_P(CredentialManagerImplTest, FederatedCredentialGetAutoSignInPassword) {
  client_->set_first_run_seen(true);
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  base::HistogramTester histogram_tester;

  ExpectZeroClickSignInSuccess(CredentialMediationRequirement::kSilent,
                               /*include_passwords=*/true,
                               /*federations=*/{},
                               CredentialType::CREDENTIAL_TYPE_PASSWORD);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.CredentialManager.FederatedCredentialGet", 0);
}

TEST_P(CredentialManagerImplTest, FederatedCredentialGetAutoSignInFederated) {
  client_->set_first_run_seen(true);
  PasswordForm federated_form = form_;
  federated_form.federation_origin =
      url::SchemeHostPort(GURL("https://google.com/"));
  federated_form.password_value = PasswordString();
  federated_form.signon_realm = "federation://example.com/google.com";
  store_->AddLogin(password_manager::FromPasswordForm(federated_form));
  base::HistogramTester histogram_tester;

  ExpectZeroClickSignInSuccess(CredentialMediationRequirement::kSilent,
                               /*include_passwords=*/false,
                               /*federations=*/{GURL("https://google.com/")},
                               CredentialType::CREDENTIAL_TYPE_FEDERATED);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.CredentialManager.FederatedCredentialGet"),
      base::BucketsAre(
          base::Bucket(
              metrics_util::CredentialManagerFederatedCredentialGet::kRequested,
              1),
          base::Bucket(metrics_util::CredentialManagerFederatedCredentialGet::
                           kReturnedViaAutoSignIn,
                       1)));
}

TEST_P(CredentialManagerImplTest,
       FederatedCredentialGetAccountChooserPassword) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  base::HistogramTester histogram_tester;

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  ExpectCredentialType(CredentialMediationRequirement::kRequired,
                       /*include_passwords=*/true,
                       /*federations=*/{},
                       CredentialType::CREDENTIAL_TYPE_PASSWORD);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.CredentialManager.FederatedCredentialGet", 0);
}

TEST_P(CredentialManagerImplTest,
       FederatedCredentialGetAccountChooserPasswordOnlyWithFederations) {
  store_->AddLogin(password_manager::FromPasswordForm(form_));
  base::HistogramTester histogram_tester;

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  ExpectCredentialType(CredentialMediationRequirement::kRequired,
                       /*include_passwords=*/true,
                       /*federations=*/{GURL("https://google.com/")},
                       CredentialType::CREDENTIAL_TYPE_PASSWORD);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.CredentialManager.FederatedCredentialGet",
      metrics_util::CredentialManagerFederatedCredentialGet::kRequested, 1);
}

TEST_P(CredentialManagerImplTest,
       FederatedCredentialGetAccountChooserFederated) {
  PasswordForm federated_form = form_;
  federated_form.federation_origin =
      url::SchemeHostPort(GURL("https://google.com/"));
  federated_form.password_value = PasswordString();
  federated_form.signon_realm = "federation://example.com/google.com";
  store_->AddLogin(password_manager::FromPasswordForm(federated_form));
  base::HistogramTester histogram_tester;

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  ExpectCredentialType(CredentialMediationRequirement::kRequired,
                       /*include_passwords=*/false,
                       /*federations=*/{GURL("https://google.com/")},
                       CredentialType::CREDENTIAL_TYPE_FEDERATED);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.CredentialManager.FederatedCredentialGet"),
      base::BucketsAre(
          base::Bucket(
              metrics_util::CredentialManagerFederatedCredentialGet::kRequested,
              1),
          base::Bucket(metrics_util::CredentialManagerFederatedCredentialGet::
                           kAccountChooserShown,
                       1),
          base::Bucket(metrics_util::CredentialManagerFederatedCredentialGet::
                           kReturnedViaAccountChooser,
                       1)));
}

TEST_P(CredentialManagerImplTest,
       FederatedCredentialGetAccountChooserDismissed) {
  PasswordForm federated_form = form_;
  federated_form.federation_origin =
      url::SchemeHostPort(GURL("https://google.com/"));
  federated_form.password_value = PasswordString();
  federated_form.signon_realm = "federation://example.com/google.com";
  store_->AddLogin(password_manager::FromPasswordForm(federated_form));
  client_->capture_callback();
  base::HistogramTester histogram_tester;

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kRequired,
          /*include_passwords=*/false,
          /*federations=*/{GURL("https://google.com/")},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();
  EXPECT_FALSE(called);

  client_->RunStoredChooseCallback(nullptr);
  RunAllPendingTasks();

  ASSERT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  ASSERT_TRUE(credential.has_value());
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.CredentialManager.FederatedCredentialGet"),
      base::BucketsAre(
          base::Bucket(
              metrics_util::CredentialManagerFederatedCredentialGet::kRequested,
              1),
          base::Bucket(metrics_util::CredentialManagerFederatedCredentialGet::
                           kAccountChooserShown,
                       1)));
}

TEST_P(CredentialManagerImplTest,
       FederatedCredentialGetAccountChooserNotShownWhenPromptFails) {
  PasswordForm federated_form = form_;
  federated_form.federation_origin =
      url::SchemeHostPort(GURL("https://google.com/"));
  federated_form.password_value = PasswordString();
  federated_form.signon_realm = "federation://example.com/google.com";
  store_->AddLogin(password_manager::FromPasswordForm(federated_form));
  client_->set_prompt_user_to_choose_credentials_result(false);
  base::HistogramTester histogram_tester;

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr);
  ExpectCredentialType(CredentialMediationRequirement::kRequired,
                       /*include_passwords=*/false,
                       /*federations=*/{GURL("https://google.com/")},
                       CredentialType::CREDENTIAL_TYPE_EMPTY);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.CredentialManager.FederatedCredentialGet",
      metrics_util::CredentialManagerFederatedCredentialGet::kRequested, 1);
}

INSTANTIATE_TEST_SUITE_P(All, CredentialManagerImplTest, testing::Bool());

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
class CredentialManagerImplTestWithActorLoginPermissions
    : public CredentialManagerImplTest {
 public:
  CredentialManagerImplTestWithActorLoginPermissions() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeature(features::kActorLogin);
    } else {
      feature_list_.InitAndDisableFeature(features::kActorLogin);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(CredentialManagerImplTestWithActorLoginPermissions,
       StoreWithActorLoginPermission) {
  PasswordForm submitted_form = form_;
  submitted_form.actor_login_approved = true;
  EXPECT_CALL(*client_->GetMockPasswordManager(), GetSubmittedCredentials)
      .WillOnce(Return(submitted_form));

  auto info = PasswordFormToCredentialInfo(form_);
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled);

  CallStore(info, base::DoNothing());

  // Allow the PasswordFormManager to talk to the password store, determine
  // that the form is new, and set it as pending.
  RunAllPendingTasks();

  ASSERT_TRUE(pending_manager);
  EXPECT_EQ(pending_manager->GetPendingCredentials().actor_login_approved,
            GetParam());
}

TEST_P(CredentialManagerImplTestWithActorLoginPermissions,
       MultipleStoreWithActorLoginPermission) {
  std::optional<PasswordForm> submitted_form = form_;
  submitted_form->actor_login_approved = true;
  EXPECT_CALL(*client_->GetMockPasswordManager(), GetSubmittedCredentials)
      .WillRepeatedly(Return(submitted_form));

  auto info = PasswordFormToCredentialInfo(form_);
  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled)
      .Times(3)
      .WillRepeatedly([&submitted_form]() { submitted_form = std::nullopt; });

  CallStore(info, base::DoNothing());
  CallStore(info, base::DoNothing());
  CallStore(info, base::DoNothing());

  // Allow the PasswordFormManager to talk to the password store, determine
  // that the form is new, and set it as pending.
  RunAllPendingTasks();

  ASSERT_TRUE(pending_manager);
  EXPECT_EQ(pending_manager->GetPendingCredentials().actor_login_approved,
            GetParam());
}

TEST_P(CredentialManagerImplTestWithActorLoginPermissions,
       MultipleStoreWithActorLoginPermission_CredentialHasDifferentUsername) {
  PasswordForm second_from = form_;
  second_from.username_value = u"different_username";
  std::optional<PasswordForm> submitted_form = form_;
  submitted_form->actor_login_approved = true;
  EXPECT_CALL(*client_->GetMockPasswordManager(), GetSubmittedCredentials)
      .WillRepeatedly(Return(submitted_form));

  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled)
      .Times(2)
      .WillRepeatedly([&submitted_form]() { submitted_form = std::nullopt; });

  CallStore(PasswordFormToCredentialInfo(form_), base::DoNothing());
  CallStore(PasswordFormToCredentialInfo(second_from), base::DoNothing());

  // Allow the PasswordFormManager to talk to the password store, determine
  // that the form is new, and set it as pending.
  RunAllPendingTasks();

  ASSERT_TRUE(pending_manager);
  EXPECT_FALSE(pending_manager->GetPendingCredentials().actor_login_approved);
}

TEST_P(CredentialManagerImplTestWithActorLoginPermissions,
       MultipleStoreWithActorLoginPermission_CredentialHasDifferentPassword) {
  PasswordForm second_from = form_;
  second_from.password_value = PasswordString(u"different_password");
  std::optional<PasswordForm> submitted_form = form_;
  submitted_form->actor_login_approved = true;
  EXPECT_CALL(*client_->GetMockPasswordManager(), GetSubmittedCredentials)
      .WillRepeatedly(Return(submitted_form));

  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled)
      .Times(2)
      .WillRepeatedly([&submitted_form]() { submitted_form = std::nullopt; });

  CallStore(PasswordFormToCredentialInfo(form_), base::DoNothing());
  CallStore(PasswordFormToCredentialInfo(second_from), base::DoNothing());

  // Allow the PasswordFormManager to talk to the password store, determine
  // that the form is new, and set it as pending.
  RunAllPendingTasks();

  ASSERT_TRUE(pending_manager);
  EXPECT_FALSE(pending_manager->GetPendingCredentials().actor_login_approved);
}

TEST_P(CredentialManagerImplTestWithActorLoginPermissions,
       MultipleStoreWithActorLoginPermission_SecondCallOnDifferentOrigin) {
  std::optional<PasswordForm> submitted_form = form_;
  submitted_form->actor_login_approved = true;
  EXPECT_CALL(*client_->GetMockPasswordManager(), GetSubmittedCredentials)
      .WillRepeatedly(Return(submitted_form));

  std::unique_ptr<PasswordFormManagerForUI> pending_manager;
  EXPECT_CALL(*client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&pending_manager, true));
  EXPECT_CALL(*client_, NotifyStorePasswordCalled)
      .Times(2)
      .WillRepeatedly([&submitted_form]() { submitted_form = std::nullopt; });

  CallStore(PasswordFormToCredentialInfo(form_), base::DoNothing());
  client_->set_last_committed_url(GURL("different.com"));
  CallStore(PasswordFormToCredentialInfo(form_), base::DoNothing());

  // Allow the PasswordFormManager to talk to the password store, determine
  // that the form is new, and set it as pending.
  RunAllPendingTasks();

  ASSERT_TRUE(pending_manager);
  EXPECT_FALSE(pending_manager->GetPendingCredentials().actor_login_approved);
}

INSTANTIATE_TEST_SUITE_P(All,
                         CredentialManagerImplTestWithActorLoginPermissions,
                         testing::Bool());
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

class CredentialManagerImplReauthTest
    : public CredentialManagerImplTestBase,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  bool IsAccountStoreEnabled() const { return std::get<0>(GetParam()); }
  bool IsRefactorEnabled() const { return std::get<1>(GetParam()); }

  void SetUp() override {
    feature_list_.InitWithFeatureState(features::kDeviceReauthRefactor,
                                       IsRefactorEnabled());
    SetUpCredentialManagerImplTest(IsAccountStoreEnabled());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(CredentialManagerImplReauthTest, ReauthAfterAccountSelection) {
  base::HistogramTester histogram_tester;
  ON_CALL(*client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  // 1. `CredentialManagerPendingRequestTask::ProcessForms` checks if reauth is
  // required (call 1).
  // 2. `CredentialManagerImpl::OnAccountChosen` checks if reauth is required
  // before filling (call 2).
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 2 : 0);
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 2);

  store_->AddLogin(password_manager::FromPasswordForm(form_));

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(1);

  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  device_reauth::MockDeviceAuthenticator* raw_authenticator =
      mock_authenticator.get();
  int get_authenticator_call_count = 0;
  EXPECT_CALL(*client_, GetDeviceAuthenticator)
      // When the refactor is disabled, `GetDeviceAuthenticator` is called
      // twice: once for `CredentialManagerPendingRequestTask::ProcessForms`
      // reauth availability check (returning `nullptr`), and once for
      // `CredentialManagerImpl::OnAccountChosen` (returning the authenticator).
      // When the refactor is enabled, `ProcessForms` uses
      // `DeviceAuthAvailabilityChecker` instead, so `GetDeviceAuthenticator` is
      // called only once for `OnAccountChosen`.
      .Times(IsRefactorEnabled() ? 1 : 2)
      .WillRepeatedly(
          [&mock_authenticator, &get_authenticator_call_count,
           this]() -> std::unique_ptr<device_reauth::DeviceAuthenticator> {
            get_authenticator_call_count++;
            if (IsRefactorEnabled() || get_authenticator_call_count == 2) {
              return std::move(mock_authenticator);
            }
            return nullptr;
          });

  EXPECT_CALL(*raw_authenticator, AuthenticateWithMessage)
      .WillOnce([](const std::u16string& message,
                   device_reauth::MockDeviceAuthenticator::AuthenticateCallback
                       callback) {
        std::move(callback).Run(true);  // Success
      });

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, /*include_passwords=*/true,
          /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  EXPECT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_EQ(form_.username_value, credential->id);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.CredentialManager.FederatedCredentialGet", 0);
}

TEST_P(CredentialManagerImplReauthTest, ReauthBeforeSilentCredentialRetrieval) {
  ON_CALL(*client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  // For silent retrieval, if the refactor is disabled, `ProcessForms` calls
  // `GetDeviceAuthenticator` to check reauth availability. If the refactor is
  // enabled, it queries `DeviceAuthAvailabilityChecker` instead, avoiding
  // `GetDeviceAuthenticator` entirely.
  EXPECT_CALL(*client_, GetDeviceAuthenticator)
      .Times(IsRefactorEnabled() ? 0 : 1);

  store_->AddLogin(password_manager::FromPasswordForm(form_));

  // If reauth is required, silent credential retrieval should fail/return
  // empty.
  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(0);

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kSilent, /*include_passwords=*/true,
          /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  EXPECT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
}

TEST_P(CredentialManagerImplReauthTest, DestructionCancelsOngoingReauth) {
  ON_CALL(*client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  // 1. `CredentialManagerPendingRequestTask::ProcessForms` checks if reauth is
  // required (call 1).
  // 2. `CredentialManagerImpl::OnAccountChosen` checks if reauth is required
  // before filling (call 2).
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 2 : 0);
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 2);

  store_->AddLogin(password_manager::FromPasswordForm(form_));

  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  device_reauth::MockDeviceAuthenticator* raw_authenticator =
      mock_authenticator.get();

  int get_authenticator_call_count = 0;
  EXPECT_CALL(*client_, GetDeviceAuthenticator)
      // When the refactor is disabled, `GetDeviceAuthenticator` is called
      // twice: once for `CredentialManagerPendingRequestTask::ProcessForms`
      // reauth availability check (returning `nullptr`), and once for
      // `CredentialManagerImpl::OnAccountChosen` (returning the authenticator).
      // When the refactor is enabled, `ProcessForms` uses
      // `DeviceAuthAvailabilityChecker` instead, so `GetDeviceAuthenticator` is
      // called only once for `OnAccountChosen`.
      .Times(IsRefactorEnabled() ? 1 : 2)
      .WillRepeatedly(
          [&mock_authenticator, &get_authenticator_call_count,
           this]() -> std::unique_ptr<device_reauth::DeviceAuthenticator> {
            get_authenticator_call_count++;
            if (IsRefactorEnabled() || get_authenticator_call_count == 2) {
              return std::move(mock_authenticator);
            }
            return nullptr;
          });

  EXPECT_CALL(*raw_authenticator, AuthenticateWithMessage);
  EXPECT_CALL(*raw_authenticator, Cancel);

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, /*include_passwords=*/true,
          /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  cm_service_impl_.reset();

  EXPECT_FALSE(called);
}

// Tests that `Get()` returns an empty credential when filling becomes disabled
// while device re-authentication is in progress.
TEST_P(CredentialManagerImplReauthTest,
       GetEmptyWhenFillingDisabledDuringReauth) {
  base::HistogramTester histogram_tester;
  ON_CALL(*client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  store_->AddLogin(FromPasswordForm(form_));

  bool filling_enabled = true;
  ON_CALL(*client_, IsFillingEnabled)
      .WillByDefault(testing::ReturnPointee(&filling_enabled));

  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*mock_authenticator, AuthenticateWithMessage)
      .WillOnce([&](const std::u16string&,
                    device_reauth::MockDeviceAuthenticator::AuthenticateCallback
                        callback) {
        filling_enabled = false;
        std::move(callback).Run(true);
      });
  int call_count = 0;
  ON_CALL(*client_, GetDeviceAuthenticator).WillByDefault([&] {
    return (IsRefactorEnabled() || ++call_count == 2)
               ? std::move(mock_authenticator)
               : nullptr;
  });

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, /*include_passwords=*/true,
          /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();

  ASSERT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.CredentialManager.FederatedCredentialGet", 0);
}

// Tests that `Get()` returns an empty credential when an actor task attaches
// while device re-authentication is in progress.
TEST_P(CredentialManagerImplReauthTest, GetEmptyWhenActorAttachesDuringReauth) {
  base::HistogramTester histogram_tester;
  ON_CALL(*client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  store_->AddLogin(FromPasswordForm(form_));

  bool has_actor_task = false;
  ON_CALL(*client_, HasActorTaskOnTab())
      .WillByDefault(testing::ReturnPointee(&has_actor_task));

  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*mock_authenticator, AuthenticateWithMessage)
      .WillOnce([&](const std::u16string&,
                    device_reauth::MockDeviceAuthenticator::AuthenticateCallback
                        callback) {
        has_actor_task = true;
        std::move(callback).Run(true);
      });
  int call_count = 0;
  ON_CALL(*client_, GetDeviceAuthenticator).WillByDefault([&] {
    return (IsRefactorEnabled() || ++call_count == 2)
               ? std::move(mock_authenticator)
               : nullptr;
  });

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional, /*include_passwords=*/true,
          /*federations=*/{},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));
  RunAllPendingTasks();

  ASSERT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.CredentialManager.FederatedCredentialGet", 0);
}

TEST_P(CredentialManagerImplReauthTest,
       FederatedCredentialGetAfterReauthSuccess) {
  base::HistogramTester histogram_tester;
  ON_CALL(*client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 2 : 0);
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 2);

  form_.federation_origin = url::SchemeHostPort(GURL("https://google.com/"));
  form_.password_value = PasswordString();
  form_.signon_realm = "federation://example.com/google.com";
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(1);

  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  device_reauth::MockDeviceAuthenticator* raw_authenticator =
      mock_authenticator.get();
  int get_authenticator_call_count = 0;
  EXPECT_CALL(*client_, GetDeviceAuthenticator)
      .Times(IsRefactorEnabled() ? 1 : 2)
      .WillRepeatedly(
          [&mock_authenticator, &get_authenticator_call_count,
           this]() -> std::unique_ptr<device_reauth::DeviceAuthenticator> {
            get_authenticator_call_count++;
            if (IsRefactorEnabled() || get_authenticator_call_count == 2) {
              return std::move(mock_authenticator);
            }
            return nullptr;
          });

  EXPECT_CALL(*raw_authenticator, AuthenticateWithMessage)
      .WillOnce([](const std::u16string& message,
                   device_reauth::MockDeviceAuthenticator::AuthenticateCallback
                       callback) { std::move(callback).Run(true); });

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional,
          /*include_passwords=*/false,
          /*federations=*/{GURL("https://google.com/")},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  ASSERT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  ASSERT_TRUE(credential.has_value());
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_FEDERATED, credential->type);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.CredentialManager.FederatedCredentialGet"),
      base::BucketsAre(
          base::Bucket(
              metrics_util::CredentialManagerFederatedCredentialGet::kRequested,
              1),
          base::Bucket(metrics_util::CredentialManagerFederatedCredentialGet::
                           kAccountChooserShown,
                       1),
          base::Bucket(metrics_util::CredentialManagerFederatedCredentialGet::
                           kReturnedViaAccountChooser,
                       1)));
}

TEST_P(CredentialManagerImplReauthTest,
       FederatedCredentialGetAfterReauthFailure) {
  base::HistogramTester histogram_tester;
  ON_CALL(*client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 2 : 0);
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 2);

  form_.federation_origin = url::SchemeHostPort(GURL("https://google.com/"));
  form_.password_value = PasswordString();
  form_.signon_realm = "federation://example.com/google.com";
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(1);

  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  device_reauth::MockDeviceAuthenticator* raw_authenticator =
      mock_authenticator.get();
  int get_authenticator_call_count = 0;
  EXPECT_CALL(*client_, GetDeviceAuthenticator)
      .Times(IsRefactorEnabled() ? 1 : 2)
      .WillRepeatedly(
          [&mock_authenticator, &get_authenticator_call_count,
           this]() -> std::unique_ptr<device_reauth::DeviceAuthenticator> {
            get_authenticator_call_count++;
            if (IsRefactorEnabled() || get_authenticator_call_count == 2) {
              return std::move(mock_authenticator);
            }
            return nullptr;
          });

  EXPECT_CALL(*raw_authenticator, AuthenticateWithMessage)
      .WillOnce([](const std::u16string& message,
                   device_reauth::MockDeviceAuthenticator::AuthenticateCallback
                       callback) { std::move(callback).Run(false); });

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional,
          /*include_passwords=*/false,
          /*federations=*/{GURL("https://google.com/")},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  ASSERT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  ASSERT_TRUE(credential.has_value());
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.CredentialManager.FederatedCredentialGet"),
      base::BucketsAre(
          base::Bucket(
              metrics_util::CredentialManagerFederatedCredentialGet::kRequested,
              1),
          base::Bucket(metrics_util::CredentialManagerFederatedCredentialGet::
                           kAccountChooserShown,
                       1),
          base::Bucket(metrics_util::CredentialManagerFederatedCredentialGet::
                           kReauthFailed,
                       1)));
}

TEST_P(CredentialManagerImplReauthTest,
       FederatedCredentialGetAfterFillingDisabledDuringReauth) {
  base::HistogramTester histogram_tester;
  ON_CALL(*client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 2 : 0);
  EXPECT_CALL(*client_, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 2);

  form_.federation_origin = url::SchemeHostPort(GURL("https://google.com/"));
  form_.password_value = PasswordString();
  form_.signon_realm = "federation://example.com/google.com";
  store_->AddLogin(password_manager::FromPasswordForm(form_));

  bool filling_enabled = true;
  ON_CALL(*client_, IsFillingEnabled)
      .WillByDefault(testing::ReturnPointee(&filling_enabled));

  EXPECT_CALL(*client_, PromptUserToChooseCredentialsPtr).Times(1);

  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  device_reauth::MockDeviceAuthenticator* raw_authenticator =
      mock_authenticator.get();
  int get_authenticator_call_count = 0;
  EXPECT_CALL(*client_, GetDeviceAuthenticator)
      .Times(IsRefactorEnabled() ? 1 : 2)
      .WillRepeatedly(
          [&mock_authenticator, &get_authenticator_call_count,
           this]() -> std::unique_ptr<device_reauth::DeviceAuthenticator> {
            get_authenticator_call_count++;
            if (IsRefactorEnabled() || get_authenticator_call_count == 2) {
              return std::move(mock_authenticator);
            }
            return nullptr;
          });

  EXPECT_CALL(*raw_authenticator, AuthenticateWithMessage)
      .WillOnce([&filling_enabled](
                    const std::u16string& message,
                    device_reauth::MockDeviceAuthenticator::AuthenticateCallback
                        callback) {
        filling_enabled = false;
        std::move(callback).Run(true);
      });

  bool called = false;
  CredentialManagerError error;
  std::optional<CredentialInfo> credential;
  CallGet(CredentialMediationRequirement::kOptional,
          /*include_passwords=*/false,
          /*federations=*/{GURL("https://google.com/")},
          base::BindOnce(&GetCredentialCallback, &called, &error, &credential));

  RunAllPendingTasks();

  ASSERT_TRUE(called);
  EXPECT_EQ(CredentialManagerError::SUCCESS, error);
  ASSERT_TRUE(credential.has_value());
  EXPECT_EQ(CredentialType::CREDENTIAL_TYPE_EMPTY, credential->type);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.CredentialManager.FederatedCredentialGet"),
      base::BucketsAre(
          base::Bucket(
              metrics_util::CredentialManagerFederatedCredentialGet::kRequested,
              1),
          base::Bucket(metrics_util::CredentialManagerFederatedCredentialGet::
                           kAccountChooserShown,
                       1),
          base::Bucket(metrics_util::CredentialManagerFederatedCredentialGet::
                           kReauthFailed,
                       1)));
}
INSTANTIATE_TEST_SUITE_P(,
                         CredentialManagerImplReauthTest,
                         testing::Combine(testing::Bool(), testing::Bool()));

}  // namespace password_manager
