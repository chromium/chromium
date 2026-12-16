// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_manager.h"

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/autofill/core/browser/autofill_server_prediction.h"
#include "components/autofill/core/browser/autofill_type.h"
#include "components/autofill/core/browser/crowdsourcing/randomized_encoder.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/field_data_manager.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/autofill/core/common/signatures.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/password_manager/core/browser/affiliation/affiliated_match_helper.h"
#include "components/password_manager/core/browser/affiliation/mock_affiliated_match_helper.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/field_info_manager.h"
#include "components/password_manager/core/browser/leak_detection/leak_detection_check.h"
#include "components/password_manager/core/browser/leak_detection/leak_detection_check_factory.h"
#include "components/password_manager/core/browser/leak_detection/leak_detection_request_utils.h"
#include "components/password_manager/core/browser/leak_detection/mock_leak_detection_check_factory.h"
#include "components/password_manager/core/browser/mock_password_reuse_manager.h"
#include "components/password_manager/core/browser/mock_webauthn_credentials_delegate.h"
#include "components/password_manager/core/browser/password_autofill_manager.h"
#include "components/password_manager/core/browser/password_bubble_experiment.h"
#include "components/password_manager/core/browser/password_change/mock_password_change_service.h"
#include "components/password_manager/core/browser/password_change/password_change_service_interface.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_form_manager_for_ui.h"
#include "components/password_manager/core/browser/password_generation_frame_helper.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_constants.h"
#include "components/password_manager/core/browser/password_manager_driver.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_manager_test_utils.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/possible_username_data.h"
#include "components/password_manager/core/browser/stub_credentials_filter.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "components/password_manager/core/browser/undo_password_change_controller.h"
#include "components/password_manager/core/browser/votes_uploader.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/sync/test/test_sync_service.h"
#include "components/ukm/test_ukm_recorder.h"
#include "net/cert/cert_status_flags.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/test/test_network_context.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/strings/string_number_conversions.h"
#include "components/password_manager/core/browser/first_cct_page_load_passwords_ukm_recorder.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/webauthn/android/cred_man_support.h"
#include "components/webauthn/android/webauthn_cred_man_delegate.h"
#endif  // BUILDFLAG(IS_ANDROID)

using ::autofill::FieldGlobalId;
using ::autofill::FieldRendererId;
using ::autofill::FieldType;
using ::autofill::FormData;
using ::autofill::FormFieldData;
using ::autofill::FormRendererId;
using ::autofill::NO_SERVER_DATA;
using ::autofill::NOT_USERNAME;
using ::autofill::PasswordFormFillData;
using ::autofill::SINGLE_USERNAME;
using ::autofill::test::CreateFieldPrediction;
using ::base::ASCIIToUTF16;
using ::base::Feature;
using ::base::TestMockTimeTaskRunner;
using ::base::test::FeatureRef;
using ::testing::_;
using ::testing::AllOf;
using ::testing::AnyNumber;
using ::testing::ByMove;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::IsNull;
using ::testing::Mock;
using ::testing::NotNull;
using ::testing::Pair;
using ::testing::Property;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::SaveArg;
using ::testing::SizeIs;
using ::testing::UnorderedElementsAre;
using ::testing::WithArg;

namespace password_manager {

namespace {

MATCHER_P2(FormUsernamePasswordAre, username, password, "") {
  return arg.username_value == username &&
         arg.password_value.value() == password;
}

MATCHER_P(FormHasUniqueKey, key, "") {
  return ArePasswordFormUniqueKeysEqual(arg, key);
}

MATCHER_P(FormIgnoreDate, expected, "") {
  PasswordForm expected_with_date = expected;
  expected_with_date.date_created = arg.date_created;
  return arg == expected_with_date;
}

MATCHER_P(HasUsernameValue, expected_username, "") {
  return arg.username_value == expected_username;
}

MATCHER_P(HasDateLastFilled, expected, "") {
  return arg.date_last_filled == expected;
}

MATCHER_P(HasDateLastUsed, expected, "") {
  return arg.date_last_used == expected;
}

class FakeNetworkContext : public network::TestNetworkContext {
 public:
  FakeNetworkContext() = default;
  void IsHSTSActiveForHost(const std::string& host,
                           bool is_top_level_nav,
                           IsHSTSActiveForHostCallback callback) override {
    std::move(callback).Run(true);
  }
};

class MockLeakDetectionCheck : public LeakDetectionCheck {
 public:
  MOCK_METHOD(void,
              Start,
              (LeakDetectionInitiator,
               const PasswordForm&,
               LeakDetectionCallback),
              (override));
};

class MockStoreResultFilter : public StubCredentialsFilter {
 public:
  MOCK_CONST_METHOD1(ShouldSave, bool(const PasswordForm& form));
  MOCK_CONST_METHOD1(IsSyncAccountEmail, bool(const std::string&));
  MOCK_CONST_METHOD1(ShouldSaveGaiaPasswordHash, bool(const PasswordForm&));
  MOCK_CONST_METHOD1(ShouldSaveEnterprisePasswordHash,
                     bool(const PasswordForm&));
};

class MockPasswordManagerClient : public StubPasswordManagerClient {
 public:
  MockPasswordManagerClient() {
    ON_CALL(*this, GetStoreResultFilter()).WillByDefault(Return(&filter_));
    ON_CALL(filter_, ShouldSave(_)).WillByDefault(Return(true));
    ON_CALL(filter_, ShouldSaveGaiaPasswordHash(_))
        .WillByDefault(Return(false));
    ON_CALL(filter_, ShouldSaveEnterprisePasswordHash(_))
        .WillByDefault(Return(false));
    ON_CALL(filter_, IsSyncAccountEmail(_)).WillByDefault(Return(false));
    ON_CALL(*this, IsNewTabPage()).WillByDefault(Return(false));

    ON_CALL(*this, GetWebAuthnCredentialsDelegateForDriver)
        .WillByDefault(Return(&webauthn_credentials_delegate_));
    ON_CALL(webauthn_credentials_delegate_, GetPasskeys)
        .WillByDefault(Return(
            base::unexpected(WebAuthnCredentialsDelegate::
                                 PasskeysUnavailableReason::kNotReceived)));
    ON_CALL(webauthn_credentials_delegate_, IsSecurityKeyOrHybridFlowAvailable)
        .WillByDefault(Return(true));
    ON_CALL(*this, GetPasswordChangeService)
        .WillByDefault(Return(&password_change_service_));
  }

  UndoPasswordChangeController* GetUndoPasswordChangeController() override {
    return undo_password_change_controller_.get();
  }

  void ResetUndoPasswordChangeController() {
    undo_password_change_controller_.reset();
  }

  MockPasswordChangeService& GetPasswordChangeService() {
    return password_change_service_;
  }

  MOCK_METHOD(bool,
              IsSavingAndFillingEnabled,
              (const url::Origin&, base::optional_ref<const GURL>),
              (const, override));
  MOCK_METHOD(bool,
              IsFillingEnabled,
              (const url::Origin&, base::optional_ref<const GURL>),
              (const, override));
  MOCK_METHOD(net::CertStatus, GetMainFrameCertStatus, (), (const, override));
  MOCK_METHOD(void,
              AutofillHttpAuth,
              (const PasswordForm&, const PasswordFormManagerForUI*),
              (override));
  MOCK_METHOD(PasswordStoreInterface*,
              GetProfilePasswordStore,
              (),
              (const, override));
  MOCK_METHOD(PasswordStoreInterface*,
              GetAccountPasswordStore,
              (),
              (const, override));
  MOCK_METHOD(PasswordReuseManager*,
              GetPasswordReuseManager,
              (),
              (const, override));
  MOCK_METHOD(bool,
              PromptUserToSaveOrUpdatePassword,
              (std::unique_ptr<PasswordFormManagerForUI>, bool),
              (override));
  MOCK_METHOD(void,
              ShowManualFallbackForSaving,
              (std::unique_ptr<PasswordFormManagerForUI>, bool, bool),
              (override));
  MOCK_METHOD(void, HideManualFallbackForSaving, (), (override));
  MOCK_METHOD(void,
              NotifySuccessfulLoginWithExistingPassword,
              (std::unique_ptr<PasswordFormManagerForUI>),
              (override));
  MOCK_METHOD(void,
              NotifyOnSuccessfulLogin,
              (const std::u16string& submitted_username),
              (override));
  MOCK_METHOD(void, ResetSubmissionTrackingAfterTouchToFill, (), (override));
  MOCK_METHOD(void, UpdateFormManagers, (), (override));
  MOCK_METHOD(void,
              OnPasswordFilled,
              (PasswordManagerDriver*),
              (override));
  MOCK_METHOD(void,
              AutomaticPasswordSave,
              (std::unique_ptr<PasswordFormManagerForUI>,
               bool is_update_confirmation),
              (override));
  MOCK_METHOD(PrefService*, GetPrefs, (), (const, override));
  MOCK_METHOD(PrefService*, GetLocalStatePrefs, (), (const, override));
  MOCK_METHOD(const syncer::SyncService*,
              GetSyncService,
              (),
              (const, override));
  MOCK_METHOD(const GURL&, GetLastCommittedURL, (), (const, override));
  MOCK_METHOD(url::Origin, GetLastCommittedOrigin, (), (const, override));
  MOCK_METHOD(bool, IsCommittedMainFrameSecure, (), (const, override));
  MOCK_METHOD(const MockStoreResultFilter*,
              GetStoreResultFilter,
              (),
              (const, override));
  MOCK_METHOD(void,
              TriggerPersonalizationAndTrustSurvey,
              (std::string_view),
              (override));
  MOCK_METHOD(PasswordManagerMetricsRecorder*,
              GetMetricsRecorder,
              (),
              (override));
#if BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(FirstCctPageLoadPasswordsUkmRecorder*,
              GetFirstCctPageLoadUkmRecorder,
              (),
              (override));
#endif  // BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(bool, IsNewTabPage, (), (const, override));
  MOCK_METHOD(bool, WasLastNavigationHTTPError, (), (const, override));
  MOCK_METHOD(profile_metrics::BrowserProfileType,
              GetProfileType,
              (),
              (const, override));
  MOCK_METHOD(version_info::Channel, GetChannel, (), (const, override));
  MOCK_METHOD(void,
              RefreshPasswordManagerSettingsIfNeeded,
              (),
              (const, override));
  MOCK_METHOD(FieldInfoManager*, GetFieldInfoManager, (), (const, override));
  MOCK_METHOD(PasswordChangeServiceInterface*,
              GetPasswordChangeService,
              (),
              (const, override));
  MOCK_METHOD(bool, IsPasswordChangeOngoing, (), (override));
  MOCK_METHOD(WebAuthnCredentialsDelegate*,
              GetWebAuthnCredentialsDelegateForDriver,
              (PasswordManagerDriver*),
              (override));
#if BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(void,
              ShowPasswordManagerErrorMessage,
              (password_manager::ErrorMessageFlowType,
               password_manager::PasswordStoreBackendErrorType),
              (override));
#endif

  network::mojom::NetworkContext* GetNetworkContext() const override {
    return &network_context_;
  }

  void FilterAllResultsForSaving() {
    EXPECT_CALL(filter_, ShouldSave(_)).WillRepeatedly(Return(false));
  }

  testing::NiceMock<MockStoreResultFilter>* filter() { return &filter_; }

 private:
  mutable FakeNetworkContext network_context_;
  testing::NiceMock<MockStoreResultFilter> filter_;
  MockWebAuthnCredentialsDelegate webauthn_credentials_delegate_;
  // UndoPasswordChangeController is always available but we need to be able to
  // destroy it before `PasswordManager`, hence the unique_ptr.
  std::unique_ptr<UndoPasswordChangeController>
      undo_password_change_controller_ =
          std::make_unique<UndoPasswordChangeController>();
  MockPasswordChangeService password_change_service_;
};

class MockPasswordManagerDriver : public StubPasswordManagerDriver {
 public:
  MockPasswordManagerDriver() {
    ON_CALL(*this, GetId()).WillByDefault(Return(DriverId(1)));
    ON_CALL(*this, IsInPrimaryMainFrame()).WillByDefault(Return(true));
    ON_CALL(*this, IsDirectChildOfPrimaryMainFrame())
        .WillByDefault(Return(false));
    ON_CALL(*this, IsNestedWithinFencedFrame()).WillByDefault(Return(false));
    ON_CALL(*this, HasCrossOriginAncestor()).WillByDefault(Return(false));
    ON_CALL(*this, GetLastCommittedOrigin())
        .WillByDefault(testing::ReturnRef(origin_));
  }

  void set_origin(const url::Origin& origin) { origin_ = origin; }

  MOCK_METHOD(DriverId, GetId, (), (const, override));
  MOCK_METHOD(void,
              FormEligibleForGenerationFound,
              (const autofill::PasswordFormGenerationData&),
              (override));
  MOCK_METHOD(void,
              PropagateFillDataOnParsingCompletion,
              (const autofill::PasswordFormFillData&),
              (override));
  MOCK_METHOD(PasswordManager*, GetPasswordManager, (), (override));
  MOCK_METHOD(PasswordAutofillManager*,
              GetPasswordAutofillManager,
              (),
              (override));
  MOCK_METHOD(bool, IsInPrimaryMainFrame, (), (const, override));
  MOCK_METHOD(bool, IsDirectChildOfPrimaryMainFrame, (), (const, override));
  MOCK_METHOD(bool, IsNestedWithinFencedFrame, (), (const, override));
  MOCK_METHOD(bool, HasCrossOriginAncestor, (), (const, override));
  MOCK_METHOD(const GURL&, GetLastCommittedURL, (), (const, override));
  MOCK_METHOD(const url::Origin&,
              GetLastCommittedOrigin,
              (),
              (const, override));
  MOCK_METHOD(void,
              GeneratedPasswordAccepted,
              (const PasswordString& password),
              (override));
  MOCK_METHOD(PasswordGenerationFrameHelper*,
              GetPasswordGenerationHelper,
              (),
              (override));

 private:
  url::Origin origin_ = url::Origin::Create(GURL("https://example.com"));
};

// Invokes the password store consumer with a single copy of |form|.
ACTION_P2(InvokeConsumer, store, form) {
  std::vector<std::unique_ptr<PasswordForm>> result;
  result.push_back(std::make_unique<PasswordForm>(form));
  arg0->OnGetPasswordStoreResultsOrErrorFrom(store, std::move(result));
}

void SanitizeFormData(FormData* form) {
  form->set_main_frame_origin(url::Origin());
  for (FormFieldData& field : test_api(*form).fields()) {
    field.set_label({});
    field.set_value({});
    field.set_autocomplete_attribute({});
    field.set_options({});
    field.set_placeholder({});
    field.set_css_classes({});
    field.set_id_attribute({});
    field.set_name_attribute({});
  }
}

// Verifies that |test_ukm_recorder| recorder has a single entry called |entry|
// and returns it.
const ukm::mojom::UkmEntry* GetMetricEntry(
    const ukm::TestUkmRecorder& test_ukm_recorder,
    std::string_view entry) {
  std::vector<raw_ptr<const ukm::mojom::UkmEntry>> ukm_entries =
      test_ukm_recorder.GetEntriesByName(entry);
  EXPECT_EQ(1u, ukm_entries.size());
  return ukm_entries[0];
}

// Verifies the expectation that |test_ukm_recorder| recorder has a single entry
// called |entry|, and that the entry contains the metric called |metric| set
// to |value|.
template <typename T>
void CheckMetricHasValue(const ukm::TestUkmRecorder& test_ukm_recorder,
                         std::string_view entry,
                         std::string_view metric,
                         T value) {
  ukm::TestUkmRecorder::ExpectEntryMetric(
      GetMetricEntry(test_ukm_recorder, entry), metric,
      static_cast<int64_t>(value));
}

class FailingPasswordStoreBackend : public FakePasswordStoreBackend {
  ActionableError GetError() override { return ActionableError::kInactionable; }
};

}  // namespace

// The main test class which defines common mocks. This is split out because
// PasswordManagerTest and PasswordManagerWithOtpVariationsTest have different
// parameter types.
class PasswordManagerTestBase : public testing::Test {
 protected:
  void SetUp() override {
#if BUILDFLAG(IS_ANDROID)
    base::android::device_info::set_gms_version_code_for_test(
        base::NumberToString(
            password_manager::features::
                kPasswordSaveInContextErrorResolutionMinGmsVersion.Get()));
#endif
    store_ = base::MakeRefCounted<TestPasswordStore>();
    owning_mock_match_helper_ =
        std::make_unique<testing::NiceMock<MockAffiliatedMatchHelper>>(
            &fake_affiliation_service_);
    mock_match_helper_ = owning_mock_match_helper_.get();
    store_->SetAffiliatedMatchHelper(mock_match_helper_);
    store_->Init();

    ON_CALL(client_, GetProfilePasswordStore())
        .WillByDefault(Return(store_.get()));

    if (ShouldEnableAccountStorage()) {
      account_store_ =
          base::MakeRefCounted<TestPasswordStore>(IsAccountStore(true));
      account_store_->Init();

      ON_CALL(client_, GetAccountPasswordStore())
          .WillByDefault(Return(account_store_.get()));
    }

    ON_CALL(client_, GetPasswordReuseManager())
        .WillByDefault(Return(&reuse_manager_));

    manager_ = std::make_unique<PasswordManager>(&client_);
    ON_CALL(client_, UpdateFormManagers()).WillByDefault([this]() {
      manager_->UpdateFormManagers();
    });
    manager_->set_leak_factory(
        std::make_unique<testing::NiceMock<MockLeakDetectionCheckFactory>>());
    password_autofill_manager_ =
        std::make_unique<PasswordAutofillManager>(&driver_, nullptr, &client_);

    EXPECT_CALL(driver_, GetPasswordManager())
        .WillRepeatedly(Return(manager_.get()));
    EXPECT_CALL(driver_, GetPasswordAutofillManager())
        .WillRepeatedly(Return(password_autofill_manager_.get()));
    ON_CALL(client_, GetMainFrameCertStatus()).WillByDefault(Return(0));

    ON_CALL(client_, GetLastCommittedURL)
        .WillByDefault(ReturnRef(test_form_url_));
    ON_CALL(client_, GetLastCommittedOrigin)
        .WillByDefault(Return(url::Origin::Create(test_form_url_)));
    ON_CALL(driver_, GetLastCommittedOrigin)
        .WillByDefault(ReturnRef(driver_origin_));
    ON_CALL(client_, IsCommittedMainFrameSecure()).WillByDefault(Return(true));
    ON_CALL(client_, IsFillingEnabled).WillByDefault(Return(true));
    ON_CALL(client_, GetMetricsRecorder()).WillByDefault(Return(nullptr));

    prefs_ = std::make_unique<TestingPrefServiceSimple>();
    prefs_->registry()->RegisterStringPref(
        autofill::prefs::kAutofillUploadEncodingSeed, "default_secret");
    prefs_->registry()->RegisterBooleanPref(
        autofill::RandomizedEncoder::kUrlKeyedAnonymizedDataCollectionEnabled,
        false);
    prefs_->registry()->RegisterBooleanPref(
        prefs::kPasswordLeakDetectionEnabled, true);
    prefs_->registry()->RegisterBooleanPref(::prefs::kSafeBrowsingEnabled,
                                            true);
    prefs_->registry()->RegisterBooleanPref(::prefs::kSafeBrowsingEnhanced,
                                            true);
    prefs_->registry()->RegisterTimePref(
        prefs::kProfileStoreDateLastUsedForFilling, base::Time());
    prefs_->registry()->RegisterTimePref(
        prefs::kAccountStoreDateLastUsedForFilling, base::Time());
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
    prefs_->registry()->RegisterBooleanPref(
        password_manager::prefs::kBiometricAuthenticationBeforeFilling, true);
#endif
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    prefs_->registry()->RegisterIntegerPref(
        password_manager::prefs::kRelaunchChromeBubbleDismissedCounter, 0);
#endif
    ON_CALL(client_, GetPrefs()).WillByDefault(Return(prefs_.get()));

    field_info_manager_ = std::make_unique<FieldInfoManager>(
        task_environment_.GetMainThreadTaskRunner());
    ON_CALL(client_, GetFieldInfoManager())
        .WillByDefault(Return(field_info_manager_.get()));

    // When waiting for predictions is on, it makes tests more complicated.
    // Disable waiting, since most tests have nothing to do with predictions.
    // All tests that test working with prediction should explicitly turn
    // predictions on.
    PasswordFormManager::set_wait_for_server_predictions_for_filling(false);
#if BUILDFLAG(IS_ANDROID)
    webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
        webauthn::CredManSupport::DISABLED);
#endif  // BUILDFLAG(IS_ANDROID)
  }

  void TearDown() override {
#if BUILDFLAG(IS_ANDROID)
    base::android::device_info::set_gms_version_code_for_test(
        base::NumberToString(
            password_manager::features::kMinGmsVersionForInFlowZuulRecovery));
#endif
    // The PasswordManager may own objects that keep raw pointers for the
    // password store - therefore reset it first.
    ResetManager();
    mock_match_helper_ = nullptr;
    if (account_store_) {
      account_store_->ShutdownOnUIThread();
      account_store_ = nullptr;
    }
    store_->ShutdownOnUIThread();
    store_ = nullptr;
  }

  void ResetManager() {
    // MockPasswordManagerClient owns `UndoPasswordChangeController` which keeps
    // a pointer to `PasswordManager`'s `PasswordFormCache. The controller must
    // be destroyed before `PasswordManager`.
    client_.ResetUndoPasswordChangeController();
    manager_.reset();
  }

  // Whether to set up the account-scoped PasswordStore.
  virtual bool ShouldEnableAccountStorage() const = 0;

  PasswordForm MakeSavedForm() {
    PasswordForm form;
    form.url = test_form_url_;
    form.action = test_form_action_;
    form.username_element = u"Email";
    form.password_element = u"Passwd";
    form.username_value = u"googleuser";
    form.password_value = PasswordString(u"p4ssword");
    form.submit_element = u"signIn";
    form.signon_realm = test_signon_realm_;
    form.in_store = PasswordForm::Store::kProfileStore;
    form.match_type = affiliations::MatchType::kExact;
    return form;
  }

  PasswordForm MakeSimpleForm() {
    PasswordForm form = MakeSavedForm();
    form.form_data = MakeSimpleFormData();
    return form;
  }

  FormData MakeSimpleFormData() {
    FormData form_data;
    form_data.set_url(test_form_url_);
    form_data.set_action(test_form_action_);
    form_data.set_name(u"the-form-name");
    form_data.set_renderer_id(autofill::test::MakeFormRendererId());

    FormFieldData field;
    field.set_name(u"Email");
    field.set_id_attribute(field.name());
    field.set_name_attribute(field.name());
    field.set_value(u"googleuser");
    field.set_form_control_type(autofill::FormControlType::kInputText);
    field.set_renderer_id(autofill::test::MakeFieldRendererId());
    test_api(form_data).Append(field);

    field.set_name(u"Passwd");
    field.set_id_attribute(field.name());
    field.set_name_attribute(field.name());
    field.set_value(u"p4ssword");
    field.set_form_control_type(autofill::FormControlType::kInputPassword);
    field.set_renderer_id(autofill::test::MakeFieldRendererId());
    test_api(form_data).Append(field);

    return form_data;
  }

  PasswordForm MakeSimpleGAIAForm() {
    PasswordForm form = MakeSimpleForm();
    form.form_data.set_url(GURL("https://accounts.google.com"));
    form.url = GURL("https://accounts.google.com");
    form.signon_realm = form.url.spec();
    return form;
  }

  FormData MakeSimpleGAIAFormData() {
    FormData form_data = MakeSimpleFormData();
    form_data.set_url(GURL("https://accounts.google.com"));
    return form_data;
  }

  FormData MakeGAIAChangePasswordFormData() {
    FormData form_data(MakeSimpleFormData());
    test_api(form_data).field(1).set_autocomplete_attribute("new-password");
    form_data.set_url(GURL("https://accounts.google.com"));
    form_data.set_action(GURL("http://www.google.com/a/Login"));
    form_data.set_name(u"the-form-name");
    return form_data;
  }

  // Create a sign-up form that only has a new password field.
  PasswordForm MakeFormWithOnlyNewPasswordField() {
    PasswordForm form = MakeSimpleForm();
    form.new_password_element.swap(form.password_element);
    std::swap(form.new_password_value, form.password_value);
    test_api(form.form_data)
        .field(1)
        .set_autocomplete_attribute("new-password");
    return form;
  }

  // Create a sign-up FormData that has username and new password fields.
  FormData MakeSignUpFormData() {
    FormData form_data = MakeSimpleFormData();
    test_api(form_data).field(1).set_autocomplete_attribute("new-password");
    return form_data;
  }

  // Create a FormData that only has a new password field.
  FormData MakeFormDataWithOnlyNewPasswordField() {
    FormData form_data = MakeSignUpFormData();
    test_api(form_data).Remove(0);
    return form_data;
  }

  PasswordForm MakeAndroidCredential() {
    PasswordForm android_form;
    android_form.url = GURL("android://hash@google.com/");
    android_form.signon_realm = "android://hash@google.com/";
    android_form.username_value = u"google";
    android_form.password_value = PasswordString(u"password");
    android_form.in_store = PasswordForm::Store::kProfileStore;
    android_form.match_type = affiliations::MatchType::kAffiliated;
    return android_form;
  }

  FormData MakeSingleUsernameFormData() {
    FormData form_data;
    form_data.set_name(u"username_only_form");
    form_data.set_url(test_form_url_);
    form_data.set_renderer_id(FormRendererId(30));

    FormFieldData field;
    field.set_name(u"Email");
    field.set_id_attribute(field.name());
    field.set_name_attribute(field.name());
    field.set_form_control_type(autofill::FormControlType::kInputText);
    field.set_renderer_id(FieldRendererId(31));
    test_api(form_data).Append(field);
    return form_data;
  }

  PasswordForm MakeSimpleFormWithOnlyUsernameField() {
    PasswordForm form;
    form.url = test_form_url_;
    form.username_element = u"Email";
    form.submit_element = u"signIn";
    form.signon_realm = test_signon_realm_;
    form.form_data = MakeSingleUsernameFormData();
    return form;
  }

  PasswordForm MakeSimpleFormWithOnlyPasswordField() {
    PasswordForm form(MakeSimpleForm());
    form.username_element.clear();
    form.username_value.clear();
    // Remove username field in |form_data|.
    test_api(form.form_data).Remove(0);
    return form;
  }

  PasswordForm MakeSimpleFormWithPasswordAndCaptchaFields() {
    PasswordForm form;
    form.url = test_form_url_;
    form.signon_realm = form.url.GetWithEmptyPath().spec();
    form.password_element = u"password_element";
    form.password_value = PasswordString(u"password_value");
    form.form_data.set_url(form.url);

    FormFieldData password_field;
    password_field.set_name(form.password_element);
    password_field.set_id_attribute(form.password_element);
    password_field.set_value(form.password_value.value());
    password_field.set_form_control_type(
        autofill::FormControlType::kInputPassword);
    password_field.set_renderer_id(FieldRendererId(2));
    test_api(form.form_data).Append(password_field);

    FormFieldData captcha_field;
    captcha_field.set_name(u"captcha_element");
    captcha_field.set_id_attribute(captcha_field.name());
    captcha_field.set_value(u"captcha_value");
    captcha_field.set_form_control_type(autofill::FormControlType::kInputText);
    captcha_field.set_renderer_id(FieldRendererId(3));
    test_api(form.form_data).Append(captcha_field);

    return form;
  }

  PasswordForm MakeSimpleFormWithIntermediaryFieldInUsernameFirstFlow() {
    PasswordForm form;
    form.url = test_form_url_;
    form.username_element = u"one-time-code";
    form.signon_realm = test_signon_realm_;
    form.form_data.set_name(u"username_only_form");
    form.form_data.set_url(form.url);
    form.form_data.set_renderer_id(FormRendererId(50));

    FormFieldData otp_field;
    otp_field.set_name(form.username_element);
    otp_field.set_name_attribute(form.username_element);
    otp_field.set_id_attribute(form.username_element);
    otp_field.set_form_control_type(autofill::FormControlType::kInputText);
    otp_field.set_renderer_id(FieldRendererId(61));
    test_api(form.form_data).Append(otp_field);

    return form;
  }

  FormData MakeSearchBarFormData() {
    FormData form_data;
    form_data.set_name(u"search-bar-field");
    form_data.set_url(test_form_url_);
    form_data.set_renderer_id(FormRendererId(505));

    FormFieldData search_field;
    search_field.set_name(u"search_bar");
    search_field.set_name_attribute(search_field.name());
    search_field.set_id_attribute(search_field.name_attribute());
    search_field.set_value(u"search_field_value");

    search_field.set_form_control_type(autofill::FormControlType::kInputText);
    search_field.set_renderer_id(FieldRendererId(62));
    test_api(form_data).Append(search_field);

    return form_data;
  }

  PasswordForm MakeSignUpFormWithoutUsername() {
    PasswordForm form;
    form.url = test_form_url_;
    form.signon_realm = form.url.GetWithEmptyPath().spec();
    form.password_element = u"password_element";
    form.password_value = PasswordString(u"password_value");
    form.username_element = u"surname_element";
    form.username_value = u"Surname";
    form.form_data.set_url(form.url);

    FormFieldData name_field;
    name_field.set_name(u"name");
    name_field.set_id_attribute(name_field.name());
    name_field.set_value(u"Name");
    name_field.set_form_control_type(autofill::FormControlType::kInputText);
    name_field.set_renderer_id(FieldRendererId(2));
    test_api(form.form_data).Append(name_field);

    FormFieldData surname_field;
    surname_field.set_name(form.username_element);
    surname_field.set_id_attribute(surname_field.name());
    surname_field.set_value(form.username_value);
    surname_field.set_form_control_type(autofill::FormControlType::kInputText);
    surname_field.set_renderer_id(FieldRendererId(3));
    test_api(form.form_data).Append(surname_field);

    FormFieldData password_field;
    password_field.set_name(form.password_element);
    password_field.set_id_attribute(form.password_element);
    password_field.set_value(form.password_value.value());
    password_field.set_form_control_type(
        autofill::FormControlType::kInputPassword);
    password_field.set_renderer_id(FieldRendererId(4));
    test_api(form.form_data).Append(password_field);

    return form;
  }

  PasswordForm MakeSimpleCreditCardForm() {
    PasswordForm form;
    form.url = test_form_url_;
    form.signon_realm = form.url.GetWithEmptyPath().spec();
    form.username_element = u"cc-number";
    form.password_element = u"cvc";
    form.username_value = u"1234567";
    form.password_value = PasswordString(u"123");
    form.form_data.set_url(form.url);

    FormFieldData field;
    field.set_name(form.username_element);
    field.set_id_attribute(field.name());
    field.set_value(form.username_value);
    field.set_form_control_type(autofill::FormControlType::kInputText);
    field.set_renderer_id(FieldRendererId(2));
    field.set_autocomplete_attribute("cc-name");
    test_api(form.form_data).Append(field);

    field.set_name(form.password_element);
    field.set_id_attribute(field.name());
    field.set_value(form.password_value.value());
    field.set_form_control_type(autofill::FormControlType::kInputPassword);
    field.set_renderer_id(FieldRendererId(3));
    field.set_autocomplete_attribute("cc-number");
    test_api(form.form_data).Append(field);

    return form;
  }

  PasswordManager* manager() { return manager_.get(); }

  void OnPasswordFormSubmitted(const FormData& form_data) {
    manager()->OnPasswordFormSubmitted(&driver_, form_data);
  }

  void AcceptGeneratedPassword(const FormData& form_data,
                               std::u16string password) {
    PasswordString generated(std::move(password));
    EXPECT_CALL(driver_, GeneratedPasswordAccepted(generated));
    manager()->OnGeneratedPasswordAccepted(
        &driver_, form_data, form_data.fields()[1].renderer_id(), generated);
  }

  void SetDriverOrigin(const url::Origin& origin) { driver_origin_ = origin; }

  void SetAffiliatedAndGroupedRealms(
      const PasswordFormDigest& observed_form,
      const std::vector<std::string>& affiliated_realms,
      const std::vector<std::string>& grouped_realms = {},
      bool repeatedly = false) {
#if BUILDFLAG(IS_ANDROID)
    store_->SetAffiliatedAndGroupedRealms(observed_form.signon_realm,
                                          affiliated_realms, grouped_realms);
#else
    mock_match_helper_->ExpectCallToGetAffiliatedAndGrouped(
        observed_form, affiliated_realms, grouped_realms, repeatedly);
#endif
  }

  const GURL test_form_url_{"https://www.google.com/a/LoginAuth"};
  const url::Origin test_form_origin_{url::Origin::Create(test_form_url_)};
  url::Origin driver_origin_ = test_form_origin_;
  const GURL test_form_action_{"https://www.google.com/a/Login"};
  const std::string test_signon_realm_ = "https://www.google.com/";
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::SingleThreadTaskEnvironment::TimeSource::MOCK_TIME};
  autofill::test::AutofillUnitTestEnvironment autofill_environment_{
      {.disable_server_communication = true}};
  affiliations::FakeAffiliationService fake_affiliation_service_;
  scoped_refptr<TestPasswordStore> store_;
  scoped_refptr<TestPasswordStore> account_store_;
  std::unique_ptr<testing::NiceMock<MockAffiliatedMatchHelper>>
      owning_mock_match_helper_;
  raw_ptr<MockAffiliatedMatchHelper> mock_match_helper_ = nullptr;
  MockPasswordReuseManager reuse_manager_;
  testing::NiceMock<MockPasswordManagerClient> client_;
  MockPasswordManagerDriver driver_;
  std::unique_ptr<TestingPrefServiceSimple> prefs_;
  std::unique_ptr<PasswordAutofillManager> password_autofill_manager_;
  std::unique_ptr<PasswordManager> manager_;
  std::unique_ptr<FieldInfoManager> field_info_manager_;
};

// The boolean parameter determines whether to enable a second account-scoped
// PasswordStore instance.
class PasswordManagerTest : public PasswordManagerTestBase,
                            public testing::WithParamInterface<bool> {
 public:
  bool ShouldEnableAccountStorage() const override { return GetParam(); }
};

MATCHER_P(FormMatches, form, "") {
  return form.signon_realm == arg.signon_realm && form.url == arg.url &&
         form.action == arg.action &&
         form.username_element == arg.username_element &&
         form.username_value == arg.username_value &&
         form.password_element == arg.password_element &&
         form.password_value.value() == arg.password_value.value();
}

TEST_P(PasswordManagerTest, FormSubmitWithOnlyNewPasswordField) {
  // Test that when a form only contains a "new password" field, the form gets
  // saved and in password store, the new password value is saved as a current
  // password value.
  std::vector<FormData> observed;
  PasswordForm form(MakeFormWithOnlyNewPasswordField());
  observed.push_back(form.form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form.form_data);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  // Now the password manager waits for the navigation to complete.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Simulate saving the form, as if the info bar was accepted.
  ASSERT_TRUE(form_manager_to_save);
  form_manager_to_save->Save();
  task_environment_.RunUntilIdle();

  // The value of the new password field should have been promoted to, and saved
  // to the password store as the current password.
  PasswordForm expected_form(form);
  std::swap(expected_form.password_value, expected_form.new_password_value);
  expected_form.password_element.swap(expected_form.new_password_element);

  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(expected_form.signon_realm,
                               ElementsAre(FormMatches(expected_form)))));
}

// Test that generated passwords are stored without asking the user.
TEST_P(PasswordManagerTest, GeneratedPasswordFormSubmitEmptyStore) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  std::vector<FormData> observed;
  FormData form_data(MakeSignUpFormData());
  const std::u16string username = form_data.fields()[0].value();
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  // Simulate the user generating the password and submitting the form.
  const std::u16string generated_password = u"GeNeRaTeDRaNdOmPa$$";
  AcceptGeneratedPassword(form_data, generated_password);
  manager()->OnPresaveGeneratedPassword(&driver_, form_data,
                                        generated_password);
  task_environment_.RunUntilIdle();
  EXPECT_THAT(GetAllLoginsSync(store_.get()), SizeIs(1));
  test_api(form_data).field(1).set_value(generated_password);
  OnPasswordFormSubmitted(form_data);

  // The user should not need to confirm saving as they have already given
  // consent by using the generated password. The form should be saved once
  // navigation occurs. The client will be informed that automatic saving has
  // occurred.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(client_, AutomaticPasswordSave)
      .WillOnce([](std::unique_ptr<PasswordFormManagerForUI> form_manager,
                   bool) { EXPECT_TRUE(form_manager->IsFetchCompleted()); });

  // Now the password manager waits for the navigation to complete.
  manager()->OnPasswordFormsParsed(&driver_, {});
  manager()->OnPasswordFormsRendered(&driver_, {});
  task_environment_.RunUntilIdle();

  auto stored_credentials_map = GetAllLoginsSync(store_.get());
  ASSERT_THAT(stored_credentials_map, SizeIs(1));
  const auto& forms_saved = stored_credentials_map.begin()->second;
  ASSERT_THAT(forms_saved, SizeIs(1));
  EXPECT_EQ(forms_saved[0].username_value, username);
  // What was "new password" field in the submitted form, becomes the current
  // password field in the form to save.
  EXPECT_EQ(forms_saved[0].password_value, generated_password);
}

TEST_P(PasswordManagerTest, GeneratedPasswordFormSubmit_SavingDisabled) {
  bool saving_enabled = true;
  EXPECT_CALL(client_, IsSavingAndFillingEnabled)
      .WillRepeatedly(testing::ReturnPointee(&saving_enabled));

  std::vector<FormData> observed;
  FormData form_data(MakeSignUpFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  // Accept generation while saving is enabled, then disable saving before
  // presaving so this directly exercises the saving-disabled check.
  const std::u16string generated_password = u"GeNeRaTeDRaNdOmPa$$";
  AcceptGeneratedPassword(form_data, generated_password);
  saving_enabled = false;
  manager()->OnPresaveGeneratedPassword(&driver_, form_data,
                                        generated_password);
  task_environment_.RunUntilIdle();

  // Verify that it was NOT saved!
  EXPECT_THAT(GetAllLoginsSync(store_.get()), IsEmpty());
}

#if BUILDFLAG(IS_IOS)

// Tests that the information held by the field data manager is propagated on
// user input. Also verifies that it is reflected in the filling assistance
// metric.
TEST_P(PasswordManagerTest,
       PropagationOfFieldDataManagerInformationOnUserInput) {
  base::HistogramTester histogram_tester;

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  PasswordForm password_form = MakeSimpleForm();
  FormData form_data = password_form.form_data;
  const std::u16string username = form_data.fields()[0].value();
  const std::u16string password = form_data.fields()[1].value();
  const FieldRendererId username_element = form_data.fields()[0].renderer_id();
  const FieldRendererId password_element = form_data.fields()[1].renderer_id();

  // A credential so the filling assistance metric is recorded as manual
  // filling.
  store_->AddLogin(
      password_manager::FromPasswordForm(std::move(password_form)));

  EXPECT_CALL(driver_, GetLastCommittedURL)
      .WillRepeatedly(ReturnRef(form_data.url()));

  // A form is found by PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  manager()->OnPasswordFormsRendered(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  // Set both fields as autofilled on user trigger.
  field_data_manager->UpdateFieldDataMap(
      password_element, password,
      autofill::FieldPropertiesFlags::kAutofilledOnUserTrigger);
  field_data_manager->UpdateFieldDataMap(
      username_element, username,
      autofill::FieldPropertiesFlags::kAutofilledOnUserTrigger);

  // Update on user input which will submit the form.
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(), username_element,
                                    username);
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(), password_element,
                                    password);
  task_environment_.RunUntilIdle();

  // Verify that the information from the field data manager was propagated to
  // the submitted form upon calling UpdateStateOnUserInput().
  PasswordFormManager* submitted_manager =
      manager()->GetSubmittedManagerForTest();
  ASSERT_TRUE(submitted_manager);
  const std::vector<FormFieldData>& fields =
      submitted_manager->GetSubmittedForm()->form_data.fields();
  EXPECT_THAT(fields,
              ::testing::Each(::testing::Property(
                  &FormFieldData::properties_mask,
                  autofill::FieldPropertiesFlags::kAutofilledOnUserTrigger)));

  // Detect form submission through form removal.
  manager()->OnPasswordFormsRemoved(&driver_, *field_data_manager,
                                    {form_data.renderer_id()}, {});

  // Delete password manager to record metrics.
  ResetManager();

  // Verify that the filling assistance is correctly recorded as manually
  // autofilled.
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FillingAssistance",
      PasswordFormMetricsRecorder::FillingAssistance::kManual, 1);
}

TEST_P(PasswordManagerTest, EditingGeneratedPasswordOnIOS) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));

  FormData form_data = MakeSimpleFormData();
  std::u16string username = form_data.fields()[0].value();
  std::u16string generated_password = form_data.fields()[1].value() + u"1";
  FieldRendererId username_element = form_data.fields()[0].renderer_id();
  FieldRendererId generation_element = form_data.fields()[1].renderer_id();

  EXPECT_CALL(driver_, GetLastCommittedURL)
      .WillRepeatedly(ReturnRef(form_data.url()));

  // A form is found by PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});

  // The user is generating the password. The password has to be presaved.
  manager()->SetGenerationElementAndTypeForForm(
      &driver_, form_data.renderer_id(), generation_element,
      autofill::password_generation::PasswordGenerationType::kAutomatic);
  manager()->OnPresaveGeneratedPassword(&driver_, form_data,
                                        generated_password);
  task_environment_.RunUntilIdle();
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(
                  GetSignonRealm(form_data.url()),
                  ElementsAre(FormUsernamePasswordAre(
                      form_data.fields()[0].value(), generated_password)))));

  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  // Test when the user is changing the username, presaved credential is
  // updated.
  username += u"1";
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(), username_element,
                                    username);
  task_environment_.RunUntilIdle();
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(GetSignonRealm(form_data.url()),
                               ElementsAre(FormUsernamePasswordAre(
                                   username, generated_password)))));
}

TEST_P(PasswordManagerTest, ShowHideManualFallbackOnIOS) {
  ON_CALL(client_, IsSavingAndFillingEnabled(_, _)).WillByDefault(Return(true));

  FormData form_data = MakeSimpleFormData();
  FieldRendererId password_element = form_data.fields()[1].renderer_id();

  // A form is found by PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  // Check that the saving manual fallback is shown the user typed in a password
  // field.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, false))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  std::u16string typed_password = u"password";
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(), password_element,
                                    typed_password);
  Mock::VerifyAndClearExpectations(&client_);

  ASSERT_TRUE(form_manager_to_save);
  EXPECT_EQ(typed_password,
            form_manager_to_save->GetPendingCredentials().password_value);

  // Check that the saving manual is hidden when the user cleared the password
  // field value.
  EXPECT_CALL(client_, HideManualFallbackForSaving());
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(), password_element,
                                    std::u16string());
}

// Tests that there is no manual fallback for saving when there is a mismatch
// between the driver and the form manager. More precisely: the driver is tied
// to the correspondent iframe, but the form manager is tied to a form in the
// main frame.
TEST_P(PasswordManagerTest,
       NoManualFallbackForSavingForDriverAndFormManagerMismatchOnIOS) {
  ON_CALL(client_, IsSavingAndFillingEnabled).WillByDefault(Return(true));

  FormData form_data = MakeSimpleFormData();
  FieldRendererId password_element = form_data.fields()[1].renderer_id();

  // A form is found by PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, false)).Times(0);
  EXPECT_CALL(client_, HideManualFallbackForSaving).Times(0);

  std::u16string typed_password = u"password";
  MockPasswordManagerDriver fake_driver;
  ASSERT_NE(&fake_driver, &driver_);
  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();
  manager()->UpdateStateOnUserInput(&fake_driver, *field_data_manager,
                                    form_data.renderer_id(), password_element,
                                    typed_password);
}

// Tests that the user input in a single username form is correctly added to
// the possible usernames.
TEST_P(PasswordManagerTest, AddUserInputToPossibleUsernames) {
  ON_CALL(client_, IsSavingAndFillingEnabled(_, _)).WillByDefault(Return(true));

  FormData form_data = MakeSingleUsernameFormData();
  FieldRendererId username_renderer_id = form_data.fields()[0].renderer_id();

  ON_CALL(driver_, GetLastCommittedURL)
      .WillByDefault(ReturnRef(form_data.url()));

  // Register found form in PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  // Take the user input in the single username form.
  std::u16string typed_username = u"test_user";
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(),
                                    username_renderer_id, typed_username);

  // Verify that the user input was cached as a possible username.
  EXPECT_THAT(
      manager()->possible_usernames(),
      ElementsAre(Pair(
          PossibleUsernameFieldIdentifier(driver_.GetId(),
                                          username_renderer_id),
          AllOf(
              Field(&PossibleUsernameData::value, typed_username),
              Field(&PossibleUsernameData::autocomplete_attribute_has_username,
                    false),
              Field(&PossibleUsernameData::is_likely_otp, false),
              Field(&PossibleUsernameData::renderer_id, username_renderer_id),
              Field(&PossibleUsernameData::signon_realm,
                    GetSignonRealm(form_data.url())),
              Field(&PossibleUsernameData::driver_id, driver_.GetId()),
              Field(&PossibleUsernameData::form_predictions, _),
              Field(&PossibleUsernameData::last_change, base::Time::Now())))));
}

// Tests that the user input in a single username form is correctly added to
// the possible usernames, even when the form ID isn't provided where the
// corresponding PasswordFormManager can be retrieved based on the unique field
// ID.
TEST_P(PasswordManagerTest, AddUserInputToPossibleUsernames_BasedOnFieldId) {
  ON_CALL(client_, IsSavingAndFillingEnabled(_, _)).WillByDefault(Return(true));

  FormData form_data = MakeSingleUsernameFormData();
  FieldRendererId username_renderer_id = form_data.fields()[0].renderer_id();

  ON_CALL(driver_, GetLastCommittedURL)
      .WillByDefault(ReturnRef(form_data.url()));

  // Register found form in PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  // Take the user input in the single username form.
  std::u16string typed_username = u"test_user";
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager, std::nullopt,
                                    username_renderer_id, typed_username);

  // Do a spot check that the user input state was correctly updated.
  EXPECT_THAT(
      manager()->possible_usernames(),
      ElementsAre(Pair(PossibleUsernameFieldIdentifier(driver_.GetId(),
                                                       username_renderer_id),
                       Field(&PossibleUsernameData::value, typed_username))));
}

// Tests that the `autocomplete_attribute_has_username` bit of the added
// possible username is correctly set to true when there is a username value in
// the autocomplete attribute.
TEST_P(PasswordManagerTest,
       AddUserInputToPossibleUsernames_AutocompleteWithUsername) {
  ON_CALL(client_, IsSavingAndFillingEnabled(_, _)).WillByDefault(Return(true));

  FormData form_data = MakeSingleUsernameFormData();
  test_api(form_data).field(0).set_autocomplete_attribute("username");
  FieldRendererId username_renderer_id = form_data.fields()[0].renderer_id();

  ON_CALL(driver_, GetLastCommittedURL)
      .WillByDefault(ReturnRef(form_data.url()));

  // Register found form in PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  // Take the user input in the single username form.
  std::u16string typed_username = u"test_user";
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(),
                                    username_renderer_id, typed_username);

  // Verify that that the autocomplete bit is correctly set in the possible
  // username data.
  EXPECT_THAT(
      manager()->possible_usernames(),
      ElementsAre(
          Pair(PossibleUsernameFieldIdentifier(driver_.GetId(),
                                               username_renderer_id),
               Field(&PossibleUsernameData::autocomplete_attribute_has_username,
                     true))));
}

// Tests that the `is_likely_otp` bit of the added possible username is
// correctly set to true when there is a username value in the autocomplete
// attribute.
TEST_P(PasswordManagerTest, AddUserInputToPossibleUsernames_LikelyOtp) {
  ON_CALL(client_, IsSavingAndFillingEnabled(_, _)).WillByDefault(Return(true));

  FormData form_data = MakeSingleUsernameFormData();
  test_api(form_data).field(0).set_name_attribute(u"onetime");
  FieldRendererId username_renderer_id = form_data.fields()[0].renderer_id();

  ON_CALL(driver_, GetLastCommittedURL)
      .WillByDefault(ReturnRef(form_data.url()));

  // Register found form in PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  // Take the user input in the single username form.
  std::u16string typed_username = u"test_user";
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(),
                                    username_renderer_id, typed_username);

  // Verify that the otp bit is correctly set.
  EXPECT_THAT(
      manager()->possible_usernames(),
      ElementsAre(Pair(PossibleUsernameFieldIdentifier(driver_.GetId(),
                                                       username_renderer_id),
                       Field(&PossibleUsernameData::is_likely_otp, true))));
}

// Tests that save possible username is disabled by default.
TEST_P(PasswordManagerTest, AddUserInputToPossibleUsernames_DisabledByDefault) {
  ON_CALL(client_, IsSavingAndFillingEnabled(_, _)).WillByDefault(Return(true));

  FormData form_data = MakeSimpleFormData();
  const FieldRendererId password_renderer_id =
      form_data.fields()[1].renderer_id();

  ON_CALL(driver_, GetLastCommittedURL)
      .WillByDefault(ReturnRef(form_data.url()));

  // Register found form in PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  // Take the user input in the password form.
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(),
                                    password_renderer_id, u"test_password");

  // Verify that there was no user input cached as possible username because the
  // feature is disabled by default.
  EXPECT_THAT(manager()->possible_usernames(), IsEmpty());
}

// Tests that a user input on a password field isn't considered as a possible
// username.
TEST_P(PasswordManagerTest, AddUserInputToPossibleUsernames_OnPasswordInput) {
  ON_CALL(client_, IsSavingAndFillingEnabled(_, _)).WillByDefault(Return(true));

  FormData form_data = MakeSimpleFormData();
  const FieldRendererId password_renderer_id =
      form_data.fields()[1].renderer_id();

  ON_CALL(driver_, GetLastCommittedURL)
      .WillByDefault(ReturnRef(form_data.url()));

  // Register found form in PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  // Take the user input in the password form.
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(),
                                    password_renderer_id, u"test_password");

  // Verify that there was no user input cached as possible username because the
  // field was a password field.
  EXPECT_THAT(manager()->possible_usernames(), IsEmpty());
}

// Tests that a user input on a non-text field isn't considered as a possible
// username.
TEST_P(PasswordManagerTest, AddUserInputToPossibleUsernames_OnNonTextInput) {
  ON_CALL(client_, IsSavingAndFillingEnabled(_, _)).WillByDefault(Return(true));

  FormData form_data = MakeSingleUsernameFormData();
  // Make the field a non-text field.
  FormFieldData& field = test_api(form_data).field(0);
  field.set_form_control_type(autofill::FormControlType::kSelectOne);
  field.set_name(u"select");
  field.set_id_attribute(field.name());
  field.set_name_attribute(field.name());

  ON_CALL(driver_, GetLastCommittedURL)
      .WillByDefault(ReturnRef(form_data.url()));

  const FieldRendererId element_renderer_id =
      form_data.fields()[0].renderer_id();

  // Register found form in PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  // Take the user input in the password form.
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(),
                                    element_renderer_id, u"on");

  // Verify that there was no user input cached as possible username because the
  // field was a password field.
  EXPECT_THAT(manager()->possible_usernames(), IsEmpty());
}

// Tests that a user input on a text field that isn't a password field but that
// doesn't show the characteristics of a username field isn't considered as a
// possible username.
TEST_P(PasswordManagerTest,
       AddUserInputToPossibleUsernames_NotConsideredAsUsername) {
  ON_CALL(client_, IsSavingAndFillingEnabled(_, _)).WillByDefault(Return(true));

  FormData form_data = MakeSingleUsernameFormData();
  // Single character values that aren't considered as a username.
  test_api(form_data).field(0).set_name_attribute(u"a");
  test_api(form_data).field(0).set_id_attribute(u"a");

  ON_CALL(driver_, GetLastCommittedURL)
      .WillByDefault(ReturnRef(form_data.url()));

  const FieldRendererId username_renderer_id =
      form_data.fields()[0].renderer_id();

  // Register found form in PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  // Take the user input in the single username form.
  manager()->UpdateStateOnUserInput(&driver_, *field_data_manager,
                                    form_data.renderer_id(),
                                    username_renderer_id, u"test_username");

  // Verify that there was no user input cached as possible username because the
  // field can't be considered as a username field.
  EXPECT_THAT(manager()->possible_usernames(), IsEmpty());
}
#endif  // BUILDFLAG(IS_IOS)

TEST_P(PasswordManagerTest, FormSubmitNoGoodMatch) {
  // When the password store already contains credentials for a given form, new
  // credentials get still added, as long as they differ in username from the
  // stored ones.
  PasswordForm existing_different(MakeSimpleForm());
  existing_different.username_value = u"google2";
  store_->AddLogin(password_manager::FromPasswordForm(existing_different));

  PasswordForm form(MakeSimpleForm());
  std::vector<FormData> observed = {form.form_data};
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(manager()->form_managers().front());
  const VotesUploader* votes_uploader =
      manager()->form_managers().front()->votes_uploader();
  ASSERT_TRUE(votes_uploader);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form.form_data);

  // We still expect an add, since we didn't have a good match.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  // Now the password manager waits for the navigation to complete.
  observed.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Check that suggested value was properly recorded in VotesUploader.
  EXPECT_EQ(form.username_value, votes_uploader->suggested_username());

  // Simulate saving the form.
  ASSERT_TRUE(form_manager_to_save);
  form_manager_to_save->Save();
  task_environment_.RunUntilIdle();

  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(form.signon_realm,
                       UnorderedElementsAre(FormMatches(existing_different),
                                            FormMatches(form)))));
}

// Tests that a credential wouldn't be saved if it is already in the store.
TEST_P(PasswordManagerTest, DontSaveAlreadySavedCredential) {
  PasswordForm form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));
  std::vector<FormData> observed = {form.form_data};
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // The user is typing a credential manually. Till the credential is different
  // from the saved one, the fallback should be available.
  PasswordForm incomplete_match(form);
  incomplete_match.password_value = PasswordString(
      form.password_value.value().substr(0, form.password_value.size() - 1));
  test_api(incomplete_match.form_data)
      .field(1)
      .set_value(incomplete_match.password_value.value());
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, true))
      .WillOnce(MoveArg<0>((&form_manager_to_save)));
  manager()->OnInformAboutUserInput(&driver_, incomplete_match.form_data);
  ASSERT_TRUE(form_manager_to_save);
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              FormMatches(incomplete_match));

  base::UserActionTester user_action_tester;

  // The user completes typing the credential. No fallback should be available,
  // because the credential is already in the store.
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, true)).Times(0);
  EXPECT_CALL(client_, HideManualFallbackForSaving);
  manager()->OnInformAboutUserInput(&driver_, form.form_data);

  // The user submits the form. No prompt should pop up. The credential is
  // updated in background.
  OnPasswordFormSubmitted(form.form_data);
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  observed.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1,
            user_action_tester.GetActionCount("PasswordManager_LoginPassed"));
}

TEST_P(PasswordManagerTest,
       OnInformAboutUserInput_OnlyTriggerWhenPasswordAdded) {
  base::test::ScopedFeatureList feature_list{
      password_manager::features::kPasswordDateLastFilled};
  ON_CALL(client_, IsSavingAndFillingEnabled).WillByDefault(Return(true));

  const PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  FormData form_data = MakeSimpleFormData();
  // Ensure initial form has no password value.
  test_api(form_data).field(1).set_value(std::u16string());

  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  auto& field = test_api(form_data).field(1);

  // Advance the clock to make the expected timestamp different from epoch.
  task_environment_.AdvanceClock(base::Days(1));
  auto expected_last_filled = base::Time::Now();

  auto expected_logins_matcher = ElementsAre(Pair(
      saved_match.signon_realm,
      ElementsAre(AllOf(Field(&PasswordForm::password_value,
                              Property(&password_manager::PasswordString::value,
                                       Eq(u"p4ssword"))),
                        HasDateLastFilled(expected_last_filled)))));

  // 1. Transition from no password to password (exact match).
  field.set_value(u"p4ssword");
  field.set_properties_mask(
      autofill::FieldPropertiesFlags::kAutofilledOnUserTrigger);

  // We expect OnPasswordFilledManually to be called, which updates
  // date_last_filled. We don't expect ShowManualFallbackForSaving because it's
  // an exact match.
  EXPECT_CALL(client_, ShowManualFallbackForSaving).Times(0);

  manager()->OnInformAboutUserInput(&driver_, form_data);

  // Wait for the store to process the change (update date_last_filled).
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto logins = GetAllLoginsSync(store_.get());
    auto it = logins.find(saved_match.signon_realm);
    return it != logins.end() && !it->second.empty() &&
           it->second[0].date_last_filled == expected_last_filled;
  }));

  // Verify that date_last_filled was updated.
  EXPECT_THAT(GetAllLoginsSync(store_.get()), expected_logins_matcher);
  Mock::VerifyAndClearExpectations(&client_);

  // 2. Transition from filled password to typed password (and different value).
  field.set_value(u"password123");
  field.set_properties_mask(autofill::FieldPropertiesFlags::kUserTyped);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving)
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnInformAboutUserInput(&driver_, form_data);

  ASSERT_TRUE(form_manager_to_save);
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              Field(&PasswordForm::password_value,
                    Property(&password_manager::PasswordString::value,
                             Eq(u"password123"))));

  // Store should not change.
  task_environment_.RunUntilIdle();
  EXPECT_THAT(GetAllLoginsSync(store_.get()), expected_logins_matcher);
  Mock::VerifyAndClearExpectations(&client_);

  // 3. Transition from password to empty.
  field.set_value(std::u16string());
  field.set_properties_mask(0);

  EXPECT_CALL(client_, HideManualFallbackForSaving);
  manager()->OnInformAboutUserInput(&driver_, form_data);

  // Store should not change.
  task_environment_.RunUntilIdle();
  EXPECT_THAT(GetAllLoginsSync(store_.get()), expected_logins_matcher);
  Mock::VerifyAndClearExpectations(&client_);
}

TEST_P(PasswordManagerTest, OnInformAboutUserInput_ActorFilledPassword) {
  ON_CALL(client_, IsSavingAndFillingEnabled).WillByDefault(Return(true));

  const PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  FormData form_data = MakeSimpleFormData();
  // Ensure initial form has no password value.
  test_api(form_data).field(1).set_value(std::u16string());

  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  auto& field = test_api(form_data).field(1);
  field.set_value(u"p4ssword");
  field.set_properties_mask(
      autofill::FieldPropertiesFlags::kAutofilledActorLogin);

  // Expect client_->OnPasswordFilled to be called.
  EXPECT_CALL(client_, OnPasswordFilled(&driver_)).Times(1);

  manager()->OnInformAboutUserInput(&driver_, form_data);
  Mock::VerifyAndClearExpectations(&client_);

  // Duplicate events should not be logged.
  EXPECT_CALL(client_, OnPasswordFilled).Times(0);
  manager()->OnInformAboutUserInput(&driver_, form_data);
  Mock::VerifyAndClearExpectations(&client_);
}

TEST_P(PasswordManagerTest,
       OnInformAboutUserInput_TriggerWhenManualFallbackAfterTyping) {
  base::test::ScopedFeatureList feature_list{
      password_manager::features::kPasswordDateLastFilled};
  ON_CALL(client_, IsSavingAndFillingEnabled).WillByDefault(Return(true));

  const PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  FormData form_data = MakeSimpleFormData();
  // Ensure initial form has no password value.
  test_api(form_data).field(1).set_value(std::u16string());

  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  auto& field = test_api(form_data).field(1);

  // Advance the clock to make the expected timestamp different from epoch.
  task_environment_.AdvanceClock(base::Days(1));
  auto expected_last_filled = base::Time::Now();

  // 1. Transition from no password to typed password.
  field.set_value(u"a");
  field.set_properties_mask(autofill::FieldPropertiesFlags::kUserTyped);

  EXPECT_CALL(client_, ShowManualFallbackForSaving);
  manager()->OnInformAboutUserInput(&driver_, form_data);
  Mock::VerifyAndClearExpectations(&client_);

  // 2. Transition from typed password to manually filled password.
  field.set_value(u"p4ssword");
  field.set_properties_mask(
      autofill::FieldPropertiesFlags::kAutofilledOnUserTrigger);

  manager()->OnInformAboutUserInput(&driver_, form_data);

  // Wait for the store to process the change (update date_last_filled).
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto logins = GetAllLoginsSync(store_.get());
    auto it = logins.find(saved_match.signon_realm);
    return it != logins.end() && !it->second.empty() &&
           it->second[0].date_last_filled == expected_last_filled;
  }));

  // Verify that date_last_filled was updated.
  auto expected_logins_matcher = ElementsAre(Pair(
      saved_match.signon_realm,
      ElementsAre(AllOf(Field(&PasswordForm::password_value,
                              Property(&password_manager::PasswordString::value,
                                       Eq(u"p4ssword"))),
                        HasDateLastFilled(expected_last_filled)))));
  EXPECT_THAT(GetAllLoginsSync(store_.get()), expected_logins_matcher);
}

TEST_P(PasswordManagerTest, NoManualFallbackWhenFetchIsPending) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  FormData form_data = MakeSimpleFormData();
  std::vector<FormData> observed = {form_data};

  // Register found form in PasswordManager. This starts the fetch.
  manager()->OnPasswordFormsParsed(&driver_, observed);

  // Do NOT call task_environment_.RunUntilIdle() here to keep fetch pending.

  // The user types a password. Fallback should NOT be shown because fetch is
  // pending.
  EXPECT_CALL(client_, ShowManualFallbackForSaving).Times(0);

  FormData user_input_form = form_data;
  test_api(user_input_form).field(1).set_value(u"password");
  manager()->OnInformAboutUserInput(&driver_, user_input_form);
}

TEST_P(PasswordManagerTest, DoNotSaveWhenUserDeletesPassword) {
  PasswordForm form(MakeSimpleForm());
  PasswordForm stored_form = form;
  stored_form.password_value = PasswordString(u"old_password");
  store_->AddLogin(password_manager::FromPasswordForm(stored_form));

  ON_CALL(client_,
          IsSavingAndFillingEnabled(url::Origin::Create(form.url),
                                    base::optional_ref<const GURL>(form.url)))
      .WillByDefault(Return(true));

  std::vector<FormData> observed = {form.form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  task_environment_.RunUntilIdle();

  // The user is typing a credential manually, the fallback should be available.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, true))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnInformAboutUserInput(&driver_, form.form_data);
  ASSERT_TRUE(form_manager_to_save);

  // The user deletes the password, no manuall fallback should be shown.
  PasswordForm empty_password_form(form);
  empty_password_form.password_value.clear();
  test_api(empty_password_form.form_data).field(1).set_value({});
  EXPECT_CALL(client_, ShowManualFallbackForSaving).Times(0);
  EXPECT_CALL(client_, HideManualFallbackForSaving);
  manager()->OnInformAboutUserInput(&driver_, empty_password_form.form_data);

  // The user submits the form. No prompt should pop up.
  OnPasswordFormSubmitted(empty_password_form.form_data);
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  observed.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  task_environment_.RunUntilIdle();
}

// Tests that on Chrome sign-in form credentials are not saved.
TEST_P(PasswordManagerTest, DoNotSaveOnChromeSignInForm) {
  FormData form_data(MakeSimpleFormData());
  form_data.set_is_gaia_with_skip_save_password_form(true);
  std::vector<FormData> observed = {form_data};
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  EXPECT_CALL(*client_.GetStoreResultFilter(), ShouldSave(_))
      .WillRepeatedly(Return(false));
  // The user is typing a credential. No fallback should be available.
  FormData typed_credentials(form_data);
  test_api(typed_credentials).field(1).set_value(u"pw");
  EXPECT_CALL(client_, ShowManualFallbackForSaving).Times(0);
  manager()->OnInformAboutUserInput(&driver_, form_data);

  // The user submits the form. No prompt should pop up.
  OnPasswordFormSubmitted(form_data);
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  observed.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsRendered(&driver_, observed);
}

// Tests that a UKM metric "Login Passed" is sent when the submitted credentials
// are already in the store and OnPasswordFormsParsed is called multiple times.
TEST_P(PasswordManagerTest,
       SubmissionMetricsIsPassedWhenDontSaveAlreadySavedCredential) {
  std::vector<FormData> observed;
  PasswordForm form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));
  observed.push_back(form.form_data);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion).Times(AnyNumber());
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // The user submits the form.
  OnPasswordFormSubmitted(form.form_data);

  // Another call of OnPasswordFormsParsed happens. In production it happens
  // because of some DOM updates.
  manager()->OnPasswordFormsParsed(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, HideManualFallbackForSaving());
  // The call to manual fallback with |form| equal to already saved should close
  // the fallback, but it should not prevent sending metrics.
  manager()->OnInformAboutUserInput(&driver_, form.form_data);
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);

  // Simulate successful login. Expect "Login Passed" metric.
  base::UserActionTester user_action_tester;
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount("PasswordManager_LoginPassed"));
}

TEST_P(PasswordManagerTest, FormSeenThenLeftPage) {
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  // No message from the renderer that a password was submitted. No
  // expected calls.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
}

TEST_P(PasswordManagerTest, FormSubmit) {
  // Test that a plain form submit results in offering to save passwords.
  PasswordForm form(MakeSimpleForm());
  std::vector<FormData> observed = {form.form_data};
  EXPECT_FALSE(manager()->IsPasswordFieldDetectedOnPage());
  manager()->OnPasswordFormsParsed(&driver_, observed);
  EXPECT_TRUE(manager()->IsPasswordFieldDetectedOnPage());
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(manager()->form_managers().front());
  const VotesUploader* votes_uploader =
      manager()->form_managers().front()->votes_uploader();
  ASSERT_TRUE(votes_uploader);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form.form_data);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));
  EXPECT_CALL(client_, NotifyOnSuccessfulLogin(form.username_value));

  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Check that suggested value was properly recorded in VotesUploader.
  EXPECT_EQ(form.username_value, votes_uploader->suggested_username());

  // Simulate saving the form, as if the info bar was accepted.
  ASSERT_TRUE(form_manager_to_save);
  form_manager_to_save->Save();
  task_environment_.RunUntilIdle();

  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(form.signon_realm, ElementsAre(FormMatches(form)))));
}

TEST_P(PasswordManagerTest, NonPasswordLoginSuppressesSavePrompt) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPreventPasswordManagerOnFederatedLogin);

  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  manager()->set_leak_factory(std::move(mock_factory));

  PasswordForm form(MakeSimpleForm());
  std::vector<FormData> observed = {form.form_data};

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));

  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  OnPasswordFormSubmitted(form.form_data);

  base::HistogramTester histogram_tester;
  manager()->OnNonPasswordLoginDetected();

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FederatedLogin.SavePromptPrevented", true, 1);

  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);

  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

TEST_P(PasswordManagerTest, NonPasswordLoginNoSuppressionWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPreventPasswordManagerOnFederatedLogin);

  PasswordForm form(MakeSimpleForm());
  std::vector<FormData> observed = {form.form_data};

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));

  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  OnPasswordFormSubmitted(form.form_data);

  manager()->OnNonPasswordLoginDetected();

  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).WillOnce(Return(true));

  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

TEST_P(PasswordManagerTest, IsPasswordFieldDetectedOnPage) {
  FormData form_data(MakeSimpleFormData());
  EXPECT_FALSE(manager()->IsPasswordFieldDetectedOnPage());
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  EXPECT_TRUE(manager()->IsPasswordFieldDetectedOnPage());
  manager()->DropFormManagers();
  EXPECT_FALSE(manager()->IsPasswordFieldDetectedOnPage());
}

TEST_P(PasswordManagerTest, ObservedParsedFormIsAssignedAfterParsing) {
  FormData form_data(MakeSimpleFormData());
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();
  const PasswordForm* parsed_form = manager()->GetParsedObservedForm(
      &driver_, form_data.fields()[0].renderer_id());
  EXPECT_TRUE(parsed_form != nullptr);
  EXPECT_EQ(form_data, parsed_form->form_data);
}

TEST_P(PasswordManagerTest, FormSubmitWhenPasswordsCannotBeSaved) {
  // Test that a plain form submit doesn't result in offering to save passwords.
  auto store = base::MakeRefCounted<PasswordStore>(
      std::make_unique<FailingPasswordStoreBackend>());
  store->Init();
  ON_CALL(client_, GetProfilePasswordStore())
      .WillByDefault(Return(store.get()));

  FormData form_data(MakeSimpleFormData());
  std::vector<FormData> observed = {form_data};
  EXPECT_FALSE(manager()->IsPasswordFieldDetectedOnPage());
  manager()->OnPasswordFormsParsed(&driver_, observed);
  EXPECT_TRUE(manager()->IsPasswordFieldDetectedOnPage());
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);

  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  // Objects owned by the manager may keep references to the store - therefore
  // destroy the manager prior to store destruction.
  ResetManager();
  store->ShutdownOnUIThread();
}

#if BUILDFLAG(IS_ANDROID)

// Tests that the user is still prompted to save the password when the account
// store is not available due to the trusted vault key retrieval flow.
// The same can't happen with the profile store because it's local-only and it
// doesn't support E2EE.
TEST_P(
    PasswordManagerTest,
    FormSubmitWhenPasswordsCannotBeSavedToAccountStoreBecauseOfTrustedVaultKey) {
  base::test::ScopedFeatureList feature_list{
      password_manager::features::kPasswordSaveInContextErrorResolution};

  // Set up the sync service to sync passwords such that the account store would
  // be used.
  syncer::TestSyncService sync_service;
  sync_service.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, {syncer::UserSelectableType::kPasswords});
  ON_CALL(client_, GetSyncService()).WillByDefault(Return(&sync_service));

  auto backend = std::make_unique<FakePasswordStoreBackend>();
  backend->ReturnErrorOnRequest(PasswordStoreBackendError(
      PasswordStoreBackendErrorType::kIrretrievableSecurityDomain));
  auto store = base::MakeRefCounted<PasswordStore>(std::move(backend));
  store->Init();
  ON_CALL(client_, GetAccountPasswordStore())
      .WillByDefault(Return(store.get()));

  FormData form_data(MakeSimpleFormData());
  std::vector<FormData> observed = {form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  // The user is still prompted to save the password, but it will be saved to
  // the account store when the trusted vault key retrieval flow completes.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(1);

  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  // Objects owned by the manager may keep references to the store - therefore
  // destroy the manager prior to store destruction.
  ResetManager();
  store->ShutdownOnUIThread();
}

TEST_P(
    PasswordManagerTest,
    FormSubmitWhenPasswordsCannotBeSavedToAccountStoreBecauseOfTrustedVaultKey_GmsVersionTooLow) {
  base::test::ScopedFeatureList feature_list{
      password_manager::features::kPasswordSaveInContextErrorResolution};
  base::android::device_info::set_gms_version_code_for_test(
      base::NumberToString(
          password_manager::features::
              kPasswordSaveInContextErrorResolutionMinGmsVersion.Get() - 1));

  // Set up the sync service to sync passwords such that the account store would
  // be used.
  syncer::TestSyncService sync_service;
  sync_service.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, {syncer::UserSelectableType::kPasswords});
  ON_CALL(client_, GetSyncService()).WillByDefault(Return(&sync_service));

  auto backend = std::make_unique<FakePasswordStoreBackend>();
  backend->ReturnErrorOnRequest(PasswordStoreBackendError(
      PasswordStoreBackendErrorType::kIrretrievableSecurityDomain));
  auto store = base::MakeRefCounted<PasswordStore>(std::move(backend));
  store->Init();
  ON_CALL(client_, GetAccountPasswordStore())
      .WillByDefault(Return(store.get()));

  FormData form_data(MakeSimpleFormData());
  std::vector<FormData> observed = {form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  // The user should not be prompted to save the password because the GMS Core
  // version is below the minimum required for in-flow recovery.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);

  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  ResetManager();
  store->ShutdownOnUIThread();
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_P(PasswordManagerTest,
       PasswordUpdateDoesNotCareAboutIsAbleToSavePasswords) {
  // Test that a plain form submit doesn't result in offering to save passwords.
  auto store = base::MakeRefCounted<PasswordStore>(
      std::make_unique<FailingPasswordStoreBackend>());
  store->Init();
  PasswordForm form(MakeSimpleForm());
  form.password_value = PasswordString(u"old_password");
  store->AddLogin(password_manager::FromPasswordForm(form));

  ON_CALL(client_, GetProfilePasswordStore())
      .WillByDefault(Return(store.get()));

  FormData form_data(MakeSimpleFormData());
  std::vector<FormData> observed = {form_data};
  EXPECT_FALSE(manager()->IsPasswordFieldDetectedOnPage());
  manager()->OnPasswordFormsParsed(&driver_, observed);
  EXPECT_TRUE(manager()->IsPasswordFieldDetectedOnPage());
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  // User is still prompted to update a password.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword);

  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  // Objects owned by the manager may keep references to the store - therefore
  // destroy the manager prior to store destruction.
  ResetManager();
  store->ShutdownOnUIThread();
}

TEST_P(PasswordManagerTest, SavingBlockedByTrustedVaultErrorMetric) {
  base::test::ScopedFeatureList feature_list{
      password_manager::features::kPasswordSaveInContextErrorResolution};

  syncer::TestSyncService sync_service;
  ON_CALL(client_, GetSyncService()).WillByDefault(Return(&sync_service));

  // Setup error on the appropriate store and add login there.
  if (ShouldEnableAccountStorage()) {
    ON_CALL(*client_.GetPasswordFeatureManager(), IsAccountStorageActive())
        .WillByDefault(Return(true));
    account_store_->SetError(ActionableError::kTrustedVaultKeyNeeded);
  } else {
    store_->SetError(ActionableError::kTrustedVaultKeyNeeded);
  }

  FormData observed_form = MakeSimpleFormData();
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  task_environment_.RunUntilIdle();

  manager()->OnPasswordFormSubmitted(&driver_, observed_form);

  base::HistogramTester histogram_tester;
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  manager()->OnPasswordFormsRendered(&driver_, {});
  task_environment_.RunUntilIdle();

  // On platforms other than Android, IsAbleToSavePasswords currently only
  // checks the profile store.
  bool expected_able_to_save = ShouldEnableAccountStorage();
#if BUILDFLAG(IS_ANDROID)
  expected_able_to_save = false;
#endif

  bool expected_saving_blocked_by_trusted_vault_error = true;
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  // On Android and iOS, IsSavingBlockedByTrustedVaultError currently only
  // checks the account store.
  expected_saving_blocked_by_trusted_vault_error = ShouldEnableAccountStorage();
#endif

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.AbleToSavePasswordsOnSuccessfulLogin",
      expected_able_to_save, 1);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SavingBlockedByTrustedVaultErrorOnSuccessfulLogin",
      expected_saving_blocked_by_trusted_vault_error, 1);
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SavingBlockedByPassphraseErrorOnSuccessfulLogin", false,
      1);
#else
  histogram_tester.ExpectTotalCount(
      "PasswordManager.SavingBlockedByPassphraseErrorOnSuccessfulLogin", 0);
#endif
}

TEST_P(PasswordManagerTest, SavingBlockedByPassphraseErrorMetric) {
  base::test::ScopedFeatureList feature_list{
      password_manager::features::
          kPasswordSaveInContextPassphraseErrorResolution};

  syncer::TestSyncService sync_service;
  ON_CALL(client_, GetSyncService()).WillByDefault(Return(&sync_service));

  if (ShouldEnableAccountStorage()) {
    ON_CALL(*client_.GetPasswordFeatureManager(), IsAccountStorageActive())
        .WillByDefault(Return(true));
    account_store_->SetError(ActionableError::kNeedsPassphrase);
  } else {
    store_->SetError(ActionableError::kNeedsPassphrase);
  }

  FormData observed_form = MakeSimpleFormData();
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  manager()->OnPasswordFormSubmitted(&driver_, observed_form);

  base::HistogramTester histogram_tester;
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  manager()->OnPasswordFormsRendered(&driver_, {});

  // On platforms other than Android, `IsAbleToSavePasswords()` currently only
  // checks the profile store.
  bool expected_able_to_save = ShouldEnableAccountStorage();
#if BUILDFLAG(IS_ANDROID)
  expected_able_to_save = false;
#endif

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.AbleToSavePasswordsOnSuccessfulLogin",
      expected_able_to_save, 1);
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SavingBlockedByPassphraseErrorOnSuccessfulLogin", true,
      1);
#else
  // Passphrase error resolution in context is desktop-only.
  histogram_tester.ExpectTotalCount(
      "PasswordManager.SavingBlockedByPassphraseErrorOnSuccessfulLogin", 0);
#endif
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SavingBlockedByTrustedVaultErrorOnSuccessfulLogin",
      false, 1);
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST_P(PasswordManagerTest,
       SavingBlockedByPassphraseErrorWhenFeatureEnabledPromptsToSave) {
  base::test::ScopedFeatureList feature_list{
      password_manager::features::
          kPasswordSaveInContextPassphraseErrorResolution};

  syncer::TestSyncService sync_service;
  ON_CALL(client_, GetSyncService()).WillByDefault(Return(&sync_service));
  store_->SetError(ActionableError::kNeedsPassphrase);
  if (ShouldEnableAccountStorage()) {
    ON_CALL(*client_.GetPasswordFeatureManager(), IsAccountStorageActive())
        .WillByDefault(Return(true));
    account_store_->SetError(ActionableError::kNeedsPassphrase);
  }

  FormData observed_form = MakeSimpleFormData();
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  manager()->OnPasswordFormSubmitted(&driver_, observed_form);

  base::HistogramTester histogram_tester;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword);
  manager()->OnPasswordFormsRendered(&driver_, {});

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.AbleToSavePasswordsOnSuccessfulLogin", false, 1);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SavingBlockedByPassphraseErrorOnSuccessfulLogin", true,
      1);
}

TEST_P(PasswordManagerTest,
       SavingBlockedByPassphraseErrorWhenFeatureDisabledDoesNotPrompt) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      password_manager::features::
          kPasswordSaveInContextPassphraseErrorResolution);

  syncer::TestSyncService sync_service;
  ON_CALL(client_, GetSyncService()).WillByDefault(Return(&sync_service));
  store_->SetError(ActionableError::kNeedsPassphrase);
  if (ShouldEnableAccountStorage()) {
    ON_CALL(*client_.GetPasswordFeatureManager(), IsAccountStorageActive())
        .WillByDefault(Return(true));
    account_store_->SetError(ActionableError::kNeedsPassphrase);
  }

  FormData observed_form = MakeSimpleFormData();
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  manager()->OnPasswordFormSubmitted(&driver_, observed_form);

  base::HistogramTester histogram_tester;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->OnPasswordFormsRendered(&driver_, {});

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.AbleToSavePasswordsOnSuccessfulLogin", false, 1);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SavingBlockedByPassphraseErrorOnSuccessfulLogin", false,
      1);
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

TEST_P(PasswordManagerTest,
       MetricsReportedLogInFailedWithPrimaryPasswordChangeSubmission) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  base::HistogramTester histogram_tester;
  PasswordForm form(MakeSimpleForm());
  form.type = PasswordForm::Type::kChangeSubmission;
  // Since date_last_used is within the acceptable delta of the backup creation
  // time, this is the first login with the backup password.
  form.date_last_used = base::Time::Now() + base::Seconds(1);
  form.SetPasswordBackupNote(u"backup_password");
  store_->AddLogin(password_manager::FromPasswordForm(form));
  FormData observed_form = form.form_data;
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsPasswordChangeOngoing).WillRepeatedly(Return(false));
  EXPECT_CALL(client_.GetPasswordChangeService(),
              RecordLoginAttemptQuality(
                  LogInWithChangedPasswordOutcome::kPrimaryPasswordFailed, _));
  manager()->OnPasswordFormSubmitted(&driver_, observed_form);
  manager()->OnPasswordFormsRendered(&driver_, {MakeSimpleFormData()});
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, {MakeSimpleFormData()});
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.LogInWithPasswordChangeSubmission",
      LogInWithChangedPasswordOutcome::kPrimaryPasswordFailed, 1);

  ukm::TestUkmRecorder::ExpectEntryMetric(
      GetMetricEntry(
          test_ukm_recorder,
          ukm::builders::PasswordManager_ChangeSubmission::kEntryName),
      ukm::builders::PasswordManager_ChangeSubmission::
          kLogInWithPasswordChangeSubmissionName,
      static_cast<int>(
          LogInWithChangedPasswordOutcome::kPrimaryPasswordFailed));
}

TEST_P(PasswordManagerTest,
       MetricsReportedLogInWithPrimaryPasswordChangeSubmission) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  base::HistogramTester histogram_tester;
  PasswordForm form(MakeSimpleForm());
  form.type = PasswordForm::Type::kChangeSubmission;
  // Since date_last_used is within the acceptable delta of the backup creation
  // time, this is the first login with the backup password.
  form.date_last_used = base::Time::Now() + base::Seconds(1);
  form.SetPasswordBackupNote(u"backup_password");
  store_->AddLogin(password_manager::FromPasswordForm(form));
  std::vector<FormData> observed = {form.form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsPasswordChangeOngoing).WillRepeatedly(Return(false));
  EXPECT_CALL(
      client_.GetPasswordChangeService(),
      RecordLoginAttemptQuality(
          LogInWithChangedPasswordOutcome::kPrimaryPasswordSucceeded, _));
  OnPasswordFormSubmitted(form.form_data);
  observed.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.LogInWithPasswordChangeSubmission",
      LogInWithChangedPasswordOutcome::kPrimaryPasswordSucceeded, 1);

  ukm::TestUkmRecorder::ExpectEntryMetric(
      GetMetricEntry(
          test_ukm_recorder,
          ukm::builders::PasswordManager_ChangeSubmission::kEntryName),
      ukm::builders::PasswordManager_ChangeSubmission::
          kLogInWithPasswordChangeSubmissionName,
      static_cast<int>(
          LogInWithChangedPasswordOutcome::kPrimaryPasswordSucceeded));
}

TEST_P(PasswordManagerTest,
       MetricsReportedLogInFailedWithBackupPasswordChangeSubmission) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  base::HistogramTester histogram_tester;
  PasswordForm form(MakeSimpleForm());
  // Since date_last_used is within the acceptable delta of the backup creation
  // time, this is the first login with the backup password.
  form.date_last_used = base::Time::Now() + base::Seconds(1);
  std::u16string backup_password = u"backup_password";
  form.SetPasswordBackupNote(backup_password);
  // Set the backup password as input of the login form.
  test_api(form.form_data).field(1).set_value(backup_password);
  form.type = PasswordForm::Type::kChangeSubmission;
  store_->AddLogin(password_manager::FromPasswordForm(form));
  FormData observed_form = form.form_data;
  EXPECT_CALL(client_, IsPasswordChangeOngoing).WillRepeatedly(Return(false));
  EXPECT_CALL(client_.GetPasswordChangeService(),
              RecordLoginAttemptQuality(
                  LogInWithChangedPasswordOutcome::kBackupPasswordFailed, _));
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  task_environment_.RunUntilIdle();
  manager()->OnPasswordFormSubmitted(&driver_, observed_form);
  // Similar form appeared again
  manager()->OnPasswordFormsRendered(&driver_, {MakeSimpleFormData()});
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, {MakeSimpleFormData()});

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.LogInWithPasswordChangeSubmission",
      LogInWithChangedPasswordOutcome::kBackupPasswordFailed, 1);
  ukm::TestUkmRecorder::ExpectEntryMetric(
      GetMetricEntry(
          test_ukm_recorder,
          ukm::builders::PasswordManager_ChangeSubmission::kEntryName),
      ukm::builders::PasswordManager_ChangeSubmission::
          kLogInWithPasswordChangeSubmissionName,
      static_cast<int>(LogInWithChangedPasswordOutcome::kBackupPasswordFailed));
}

TEST_P(PasswordManagerTest,
       MetricsReportedLogInWithBackupPasswordChangeSubmission) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  base::HistogramTester histogram_tester;
  PasswordForm form(MakeSimpleForm());
  // Since date_last_used is within the acceptable delta of the backup creation
  // time, this is the first login with the backup password.
  form.date_last_used = base::Time::Now() + base::Seconds(1);
  std::u16string backup_password = u"backup_password";
  form.SetPasswordBackupNote(backup_password);
  // Set the backup password as input of the login form.
  test_api(form.form_data).field(1).set_value(backup_password);
  form.type = PasswordForm::Type::kChangeSubmission;
  store_->AddLogin(password_manager::FromPasswordForm(form));
  std::vector<FormData> observed = {form.form_data};

  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsPasswordChangeOngoing).WillRepeatedly(Return(false));
  EXPECT_CALL(
      client_.GetPasswordChangeService(),
      RecordLoginAttemptQuality(
          LogInWithChangedPasswordOutcome::kBackupPasswordSucceeded, _));
  OnPasswordFormSubmitted(form.form_data);
  observed.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.LogInWithPasswordChangeSubmission",
      LogInWithChangedPasswordOutcome::kBackupPasswordSucceeded, 1);

  ukm::TestUkmRecorder::ExpectEntryMetric(
      GetMetricEntry(
          test_ukm_recorder,
          ukm::builders::PasswordManager_ChangeSubmission::kEntryName),
      ukm::builders::PasswordManager_ChangeSubmission::
          kLogInWithPasswordChangeSubmissionName,
      static_cast<int>(
          LogInWithChangedPasswordOutcome::kBackupPasswordSucceeded));
}

TEST_P(PasswordManagerTest,
       MetricsReportedLogInFailedWithUnknownPasswordChangeSubmission) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  base::HistogramTester histogram_tester;
  PasswordForm form(MakeSimpleForm());
  // Since date_last_used is within the acceptable delta of the backup creation
  // time, this is the first login with the backup password.
  form.date_last_used = base::Time::Now() + base::Seconds(1);
  std::u16string backup_password = u"backup_password";
  form.SetPasswordBackupNote(backup_password);
  // Set the manually entered password as input of the login form.
  test_api(form.form_data).field(1).set_value(u"manually entered password");
  form.type = PasswordForm::Type::kChangeSubmission;
  store_->AddLogin(password_manager::FromPasswordForm(form));
  FormData observed_form = form.form_data;
  EXPECT_CALL(client_, IsPasswordChangeOngoing).WillRepeatedly(Return(false));
  EXPECT_CALL(client_.GetPasswordChangeService(),
              RecordLoginAttemptQuality(
                  LogInWithChangedPasswordOutcome::kUnknownPasswordFailed, _));
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  task_environment_.RunUntilIdle();
  manager()->OnPasswordFormSubmitted(&driver_, observed_form);
  // Similar form appeared again
  manager()->OnPasswordFormsRendered(&driver_, {MakeSimpleFormData()});
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, {MakeSimpleFormData()});

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.LogInWithPasswordChangeSubmission",
      LogInWithChangedPasswordOutcome::kUnknownPasswordFailed, 1);
  ukm::TestUkmRecorder::ExpectEntryMetric(
      GetMetricEntry(
          test_ukm_recorder,
          ukm::builders::PasswordManager_ChangeSubmission::kEntryName),
      ukm::builders::PasswordManager_ChangeSubmission::
          kLogInWithPasswordChangeSubmissionName,
      static_cast<int>(
          LogInWithChangedPasswordOutcome::kUnknownPasswordFailed));
}

TEST_P(PasswordManagerTest,
       MetricsReportedLogInWithUnknownPasswordChangeSubmission) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  base::HistogramTester histogram_tester;
  PasswordForm form(MakeSimpleForm());
  // Since date_last_used is within the acceptable delta of the backup creation
  // time, this is the first login with the backup password.
  form.date_last_used = base::Time::Now() + base::Seconds(1);
  std::u16string backup_password = u"backup_password";
  form.SetPasswordBackupNote(backup_password);
  // Set the manually entered password as input of the login form.
  test_api(form.form_data).field(1).set_value(u"manually entered password");
  form.type = PasswordForm::Type::kChangeSubmission;
  store_->AddLogin(password_manager::FromPasswordForm(form));
  std::vector<FormData> observed = {form.form_data};

  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsPasswordChangeOngoing).WillRepeatedly(Return(false));
  EXPECT_CALL(
      client_.GetPasswordChangeService(),
      RecordLoginAttemptQuality(
          LogInWithChangedPasswordOutcome::kUnknownPasswordSucceeded, _));
  OnPasswordFormSubmitted(form.form_data);
  observed.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.LogInWithPasswordChangeSubmission",
      LogInWithChangedPasswordOutcome::kUnknownPasswordSucceeded, 1);

  ukm::TestUkmRecorder::ExpectEntryMetric(
      GetMetricEntry(
          test_ukm_recorder,
          ukm::builders::PasswordManager_ChangeSubmission::kEntryName),
      ukm::builders::PasswordManager_ChangeSubmission::
          kLogInWithPasswordChangeSubmissionName,
      static_cast<int>(
          LogInWithChangedPasswordOutcome::kUnknownPasswordSucceeded));
}

TEST_P(PasswordManagerTest, SecondLogin_MqslNotReported) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  base::HistogramTester histogram_tester;
  PasswordForm form(MakeSimpleForm());
  form.type = PasswordForm::Type::kChangeSubmission;
  // Since date_last_used is within the acceptable delta of the backup creation
  // time, this is the first login with the backup password.
  form.date_last_used = base::Time::Now() + base::Minutes(3);
  form.SetPasswordBackupNote(u"backup_password");
  store_->AddLogin(password_manager::FromPasswordForm(form));
  std::vector<FormData> observed = {form.form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsPasswordChangeOngoing).WillRepeatedly(Return(false));

  EXPECT_CALL(client_.GetPasswordChangeService(), RecordLoginAttemptQuality)
      .Times(0);
  OnPasswordFormSubmitted(form.form_data);
  observed.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.LogInWithPasswordChangeSubmission",
      LogInWithChangedPasswordOutcome::kPrimaryPasswordSucceeded, 1);

  ukm::TestUkmRecorder::ExpectEntryMetric(
      GetMetricEntry(
          test_ukm_recorder,
          ukm::builders::PasswordManager_ChangeSubmission::kEntryName),
      ukm::builders::PasswordManager_ChangeSubmission::
          kLogInWithPasswordChangeSubmissionName,
      static_cast<int>(
          LogInWithChangedPasswordOutcome::kPrimaryPasswordSucceeded));
}

TEST_P(PasswordManagerTest,
       NoMetricsReportedAboutLoginOutcomeDuringPasswordChange) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  base::HistogramTester histogram_tester;
  PasswordForm form(MakeSimpleForm());
  form.type = PasswordForm::Type::kChangeSubmission;
  // Since date_last_used is within the acceptable delta of the backup creation
  // time, this is the first login with the backup password.
  form.date_last_used = base::Time::Now() + base::Seconds(1);
  form.SetPasswordBackupNote(u"backup_password");
  store_->AddLogin(password_manager::FromPasswordForm(form));
  FormData observed_form = form.form_data;
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsPasswordChangeOngoing).WillRepeatedly(Return(true));
  EXPECT_CALL(client_, GetPasswordChangeService).Times(0);

  manager()->OnPasswordFormSubmitted(&driver_, observed_form);
  manager()->OnPasswordFormsRendered(&driver_, {MakeSimpleFormData()});
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, {MakeSimpleFormData()});
  histogram_tester.ExpectTotalCount(
      "PasswordManager.LogInWithPasswordChangeSubmission", 0);
}

// Checks that credentials on the submitted form are not checked for leak when
// the password store is broken. Broken password store makes it unable to mute
// the leak notification.
TEST_P(PasswordManagerTest, BrokenPasswordStorePreventsMutingCredentials) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));
  auto store = base::MakeRefCounted<PasswordStore>(
      std::make_unique<FailingPasswordStoreBackend>());
  store->Init();
  ON_CALL(client_, GetProfilePasswordStore())
      .WillByDefault(Return(store.get()));

  const FormData form_data = MakeSimpleFormData();
  std::vector<FormData> observed = {form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  // Expect no automatic save/update prompt and no leak check if password store
  // is not available.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(*weak_factory, TryCreateLeakCheck).Times(0);

  // Now the password manager waits for the navigation to complete.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  // Objects owned by the manager may keep references to the store - therefore
  // destroy the manager prior to store destruction.
  ResetManager();
  store->ShutdownOnUIThread();
}

// Checks that submitted form manager is cleared when saving was disabled at the
// time of submission.
TEST_P(PasswordManagerTest, ClearSubmittedManagerIfSavingIsDisabled) {
  const FormData form_data = MakeSimpleFormData();
  std::vector<FormData> observed = {form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(false));
  OnPasswordFormSubmitted(form_data);

  // Expect no automatic save/update prompt because saving is disabled.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);

  // Now the password manager waits for the navigation to complete.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  // Form manager is deleted after successful form submission.
  EXPECT_TRUE(manager()->form_managers().empty());
}

// This test verifies a fix for http://crbug.com/236673
TEST_P(PasswordManagerTest, FormSubmitWithFormOnPreviousPage) {
  PasswordForm first_form(MakeSimpleForm());
  first_form.url = GURL("http://www.nytimes.com/");
  first_form.form_data.set_url(first_form.url);
  first_form.action = GURL("https://myaccount.nytimes.com/auth/login");
  first_form.form_data.set_action(first_form.action);
  first_form.signon_realm = "http://www.nytimes.com/";
  PasswordForm second_form(MakeSimpleForm());
  second_form.url = GURL("https://myaccount.nytimes.com/auth/login");
  second_form.form_data.set_url(second_form.url);
  second_form.action = GURL("https://myaccount.nytimes.com/auth/login");
  second_form.form_data.set_action(second_form.action);
  second_form.signon_realm = "https://myaccount.nytimes.com/";

  // Pretend that the form is hidden on the first page.
  std::vector<FormData> observed;
  SetDriverOrigin(url::Origin::Create(first_form.url));
  observed.push_back(first_form.form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  observed.clear();
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Now navigate to a second page.
  manager()->DidNavigateMainFrame(true);

  // This page contains a form with the same markup, but on a different
  // URL.
  SetDriverOrigin(url::Origin::Create(second_form.url));
  observed = {second_form.form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Now submit this form
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(second_form.url),
                           base::optional_ref<const GURL>(second_form.url)))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(second_form.form_data);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));
  // Navigation after form submit, no forms appear.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Simulate saving the form, as if the info bar was accepted and make sure
  // that the saved form matches the second form, not the first.
  ASSERT_TRUE(form_manager_to_save);
  form_manager_to_save->Save();
  task_environment_.RunUntilIdle();

  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(second_form.signon_realm,
                               ElementsAre(FormMatches(second_form)))));
}

TEST_P(PasswordManagerTest, FormSubmitInvisibleLogin) {
  // Tests fix of http://crbug.com/28911: if the login form reappears on the
  // subsequent page, but is invisible, it shouldn't count as a failed login.
  std::vector<FormData> observed;
  PasswordForm form(MakeSimpleForm());
  observed.push_back(form.form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form.form_data);

  // Expect info bar to appear:
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  // The form reappears, but is not visible in the layout:
  manager()->OnPasswordFormsParsed(&driver_, observed);
  observed.clear();
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Simulate saving the form.
  ASSERT_TRUE(form_manager_to_save);
  form_manager_to_save->Save();
  task_environment_.RunUntilIdle();

  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(form.signon_realm, ElementsAre(FormMatches(form)))));
}

TEST_P(PasswordManagerTest, InitiallyInvisibleForm) {
  const PasswordForm form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));
  // Make sure an invisible login form still gets autofilled.
  std::vector<FormData> observed = {form.form_data};
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);

  manager()->OnPasswordFormsParsed(&driver_, observed);
  observed.clear();
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

TEST_P(PasswordManagerTest, FillPasswordsOnDisabledManager) {
  // Test fix for http://crbug.com/158296: Passwords must be filled even if the
  // password manager is disabled.
  const PasswordForm form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(false));
  std::vector<FormData> observed = {form.form_data};
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);

  manager()->OnPasswordFormsParsed(&driver_, observed);
  task_environment_.RunUntilIdle();
}

TEST_P(PasswordManagerTest, LoginFormReappearance) {
  // If the password form reappears after submit, PasswordManager should deduce
  // that the login failed and not offer saving.
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  observed.clear();
  // Simulate form reapperance with different path in url and different
  // renderer ids.
  FormData form_data_after_navigation = MakeSimpleFormData();
  form_data_after_navigation.set_url(
      GURL("https://accounts.google.com/login/error?redirect_after_login"));
  observed.push_back(form_data_after_navigation);

  // A PasswordForm appears, and is visible in the layout:
  // No prompts.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(client_, AutomaticPasswordSave).Times(0);
  // Stop waiting for a successful "After-TouchToFill" submission as the
  // submission has failed.
  EXPECT_CALL(client_, ResetSubmissionTrackingAfterTouchToFill());

  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  task_environment_.RunUntilIdle();
  EXPECT_THAT(GetAllLoginsSync(store_.get()), testing::IsEmpty());
}

TEST_P(PasswordManagerTest, FormInteractedBeforePageloadFinishes) {
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  task_environment_.RunUntilIdle();

  manager()->OnInformAboutUserInput(&driver_, form_data);
  EXPECT_TRUE(manager()->GetSubmittedManagerForTest());

  // Check that OnLoginSuccessful() wasn't invoked
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(client_, AutomaticPasswordSave).Times(0);
  // Check that OnLoginFailed() wasn't invoked.
  EXPECT_CALL(client_, ResetSubmissionTrackingAfterTouchToFill).Times(0);

  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(manager()->GetSubmittedManagerForTest());
}

TEST_P(PasswordManagerTest, ChangePasswordFormReappearance) {
  // If a change password form reappears, it can mean a successful submisision.
  std::vector<FormData> observed;
  FormData form_data(MakeFormDataWithOnlyNewPasswordField());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  observed.clear();
  // Simulate form reapperance with different path in url and different
  // renderer ids.
  FormData form_data_after_navigation = form_data;
  form_data_after_navigation.set_renderer_id(
      FormRendererId(form_data_after_navigation.renderer_id().value() + 1000));
  form_data_after_navigation.set_url(
      GURL("https://accounts.google.com/login/error?redirect_after_login"));
  for (auto& field : test_api(form_data_after_navigation).fields()) {
    field.set_value({});
  }
  observed.push_back(form_data_after_navigation);

  // Reappeared change password form is a signal of a possibly successful
  // submission and the user should be prompted to save/update the password.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword);
  EXPECT_CALL(client_, AutomaticPasswordSave).Times(0);

  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

TEST_P(PasswordManagerTest, SyncCredentialsNotSaved) {
  // Simulate loading a simple form with no existing stored password.
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleGAIAFormData());
  SetDriverOrigin(url::Origin::Create(form_data.url()));
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // User should not be prompted and password should not be saved.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);

  ON_CALL(*client_.GetStoreResultFilter(), ShouldSaveGaiaPasswordHash(_))
      .WillByDefault(Return(true));
  ON_CALL(*client_.GetStoreResultFilter(), IsSyncAccountEmail(_))
      .WillByDefault(Return(true));
  EXPECT_CALL(reuse_manager_, MaybeSavePasswordHash);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));

  client_.FilterAllResultsForSaving();

  OnPasswordFormSubmitted(form_data);
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  task_environment_.RunUntilIdle();
  EXPECT_THAT(GetAllLoginsSync(store_.get()), testing::IsEmpty());
}

TEST_P(PasswordManagerTest, HashSavedOnGaiaFormWithSkipSavePassword) {
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion).Times(0);
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleGAIAFormData());
  // Simulate that this is Gaia form that should be ignored for
  // saving/filling.
  form_data.set_is_gaia_with_skip_save_password_form(true);
  SetDriverOrigin(url::Origin::Create(form_data.url()));
  observed.push_back(form_data);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));

  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  ON_CALL(*client_.GetStoreResultFilter(), ShouldSaveGaiaPasswordHash(_))
      .WillByDefault(Return(true));
  ON_CALL(*client_.GetStoreResultFilter(), ShouldSave(_))
      .WillByDefault(Return(false));
  ON_CALL(*client_.GetStoreResultFilter(), IsSyncAccountEmail(_))
      .WillByDefault(Return(true));

  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);

  EXPECT_CALL(reuse_manager_, MaybeSavePasswordHash(_, _, _));

  OnPasswordFormSubmitted(form_data);
  observed.clear();
  manager()->OnPasswordFormsRendered(&driver_, observed);
}

TEST_P(PasswordManagerTest,
       HashSavedOnGaiaFormWithSkipSavePasswordAndToNTPNavigation) {
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion).Times(0);
  FormData form_data(MakeSimpleGAIAFormData());
  // Simulate that this is Gaia form that should be ignored for
  // saving/filling.
  form_data.set_is_gaia_with_skip_save_password_form(true);
  SetDriverOrigin(url::Origin::Create(form_data.url()));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  manager()->OnPasswordFormsParsed(&driver_, {form_data});

  ON_CALL(*client_.GetStoreResultFilter(), ShouldSaveGaiaPasswordHash(_))
      .WillByDefault(Return(true));
  ON_CALL(*client_.GetStoreResultFilter(), ShouldSave(_))
      .WillByDefault(Return(false));
  ON_CALL(*client_.GetStoreResultFilter(), IsSyncAccountEmail(_))
      .WillByDefault(Return(true));
  EXPECT_CALL(reuse_manager_, MaybeSavePasswordHash);

  EXPECT_CALL(client_, IsNewTabPage()).WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);
  manager()->DidNavigateMainFrame(false);
}

// On a successful login with an updated password, CredentialsFilter::ShouldSave
// should be called. The argument of ShouldSave should be the submitted form.
TEST_P(PasswordManagerTest, ShouldSaveCalled) {
  PasswordForm stored_form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(stored_form));

  std::vector<FormData> observed;
  PasswordForm observed_form = stored_form;
  // Different values of |username_element| needed to ensure that it is the
  // |observed_form| and not the |stored_form| what is passed to ShouldSave.
  observed_form.username_element += u"1";
  test_api(observed_form.form_data)
      .field(0)
      .set_name(observed_form.username_element);
  observed.push_back(observed_form.form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Submit form and finish navigation.
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(observed_form.url),
                           base::optional_ref<const GURL>(observed_form.url)))
      .WillRepeatedly(Return(true));

  OnPasswordFormSubmitted(observed_form.form_data);

  PasswordForm submitted_form = observed_form;
  submitted_form.date_last_used = base::Time::Now();
  stored_form.date_last_used = submitted_form.date_last_used;
  EXPECT_CALL(*client_.GetStoreResultFilter(),
              ShouldSave(FormMatches(submitted_form)));
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  task_environment_.RunUntilIdle();
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(stored_form.signon_realm,
                               ElementsAre(FormMatches(stored_form)))));
}

// When there is a sync password saved, and the user successfully uses the
// stored version of it, PasswordManager should not drop that password.
TEST_P(PasswordManagerTest, SyncCredentialsNotDroppedIfUpToDate) {
  const PasswordForm form(MakeSimpleGAIAForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));

  client_.FilterAllResultsForSaving();

  SetDriverOrigin(url::Origin::Create(form.url));
  std::vector<FormData> observed;
  observed.push_back(form.form_data);
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Submit form and finish navigation.
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));

  ON_CALL(*client_.GetStoreResultFilter(), ShouldSaveGaiaPasswordHash(_))
      .WillByDefault(Return(true));
  ON_CALL(*client_.GetStoreResultFilter(), IsSyncAccountEmail(_))
      .WillByDefault(Return(true));
  EXPECT_CALL(reuse_manager_, MaybeSavePasswordHash(_, _, _));

  manager()->OnPasswordFormSubmitted(&driver_, form.form_data);

  // Chrome should not remove the sync credential, because it was successfully
  // used as stored, and therefore is up to date.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  task_environment_.RunUntilIdle();
  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(form.signon_realm, ElementsAre(FormMatches(form)))));
}

// While sync credentials are not saved, they are still filled to avoid users
// thinking they lost access to their accounts.
TEST_P(PasswordManagerTest, SyncCredentialsStillFilled) {
  const PasswordForm form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));

  client_.FilterAllResultsForSaving();

  // Load the page.
  autofill::PasswordFormFillData form_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillRepeatedly(SaveArg<0>(&form_data));
  std::vector<FormData> observed;
  observed.push_back(form.form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(form.password_value, form_data.preferred_login.password_value);
}

TEST_P(PasswordManagerTest,
       ShouldBlockPasswordForSameOriginButDifferentSchemeTest) {
  constexpr struct {
    const char* old_origin;
    const char* new_origin;
    bool result;
  } kTestData[] = {
      // Same origin and same scheme.
      {"https://example.com/login", "https://example.com/login", false},
      // Same host and same scheme, different port.
      {"https://example.com:443/login", "https://example.com:444/login", false},
      // Same host but different scheme (https to http).
      {"https://example.com/login", "http://example.com/login", true},
      // Same host but different scheme (http to https).
      {"http://example.com/login", "https://example.com/login", false},
      // Different TLD, same schemes.
      {"https://example.com/login", "https://example.org/login", false},
      // Different TLD, different schemes.
      {"https://example.com/login", "http://example.org/login", false},
      // Different subdomains, same schemes.
      {"https://sub1.example.com/login", "https://sub2.example.org/login",
       false},
  };

  for (const auto& test_case : kTestData) {
    SCOPED_TRACE(testing::Message("#test_case = ") << (&test_case - kTestData));
    manager()->submitted_form_url_ = GURL(test_case.old_origin);
    GURL origin = GURL(test_case.new_origin);
    EXPECT_EQ(
        test_case.result,
        manager()->ShouldBlockPasswordForSameOriginButDifferentScheme(origin));
  }
}

// Tests whether two submissions to the same origin but different schemes
// result in only saving the first submission, which has a secure scheme.
TEST_P(PasswordManagerTest, AttemptedSavePasswordSameOriginInsecureScheme) {
  PasswordForm secure_form(MakeSimpleForm());
  secure_form.url = GURL("https://example.com/login");
  secure_form.action = GURL("https://example.com/login");
  secure_form.form_data.set_url(secure_form.url);
  secure_form.form_data.set_action(secure_form.action);
  secure_form.signon_realm = "https://example.com/";
  secure_form.match_type = affiliations::MatchType::kExact;

  PasswordForm insecure_form(MakeSimpleForm());
  // If all inputs of |secure_form| and |insecure_form| are the same, then
  // |insecure_form| is considered as reappearing of |secure_form| and the
  // submission is considered to be failed.
  insecure_form.username_element += u"1";
  FormFieldData& username_field = test_api(insecure_form.form_data).field(0);
  username_field.set_name(insecure_form.username_element);
  insecure_form.username_value = u"compromised_user";
  username_field.set_value(insecure_form.username_value);
  insecure_form.password_value = PasswordString(u"C0mpr0m1s3d_P4ss");
  FormFieldData& password_field = test_api(insecure_form.form_data).field(1);
  password_field.set_value(insecure_form.password_value.value());
  insecure_form.url = GURL("http://example.com/home");
  insecure_form.action = GURL("http://example.com/home");
  insecure_form.form_data.set_url(insecure_form.url);
  insecure_form.form_data.set_action(insecure_form.action);
  insecure_form.signon_realm = "http://example.com/";
  insecure_form.match_type = affiliations::MatchType::kExact;

  SetDriverOrigin(url::Origin::Create(secure_form.url));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(secure_form.url),
                           base::optional_ref<const GURL>(secure_form.url)))
      .WillRepeatedly(Return(true));

  // Parse, render and submit the secure form.
  std::vector<FormData> observed = {secure_form.form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  OnPasswordFormSubmitted(secure_form.form_data);

  // Make sure `PromptUserToSaveOrUpdatePassword` gets called, and the resulting
  // form manager is saved.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  // Parse, render and submit the insecure form.
  observed = {insecure_form.form_data};
  SetDriverOrigin(url::Origin::Create(insecure_form.url));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(insecure_form.url),
                           base::optional_ref<const GURL>(insecure_form.url)))
      .WillRepeatedly(Return(true));
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  OnPasswordFormSubmitted(insecure_form.form_data);

  // Expect no further calls to `PromptUserToSaveOrUpdatePassword` due to
  // insecure origin.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);

  // Trigger call to |ProvisionalSavePassword| by rendering a page without
  // forms.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Make sure that the form saved by the user is indeed the secure form.
  ASSERT_TRUE(form_manager_to_save);
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              FormMatches(secure_form));
}

// Create a form with both a new and current password element. Let the current
// password value be non-empty and the new password value be empty and submit
// the form. While normally saving the new password is preferred (on change
// password forms, that would be the reasonable choice), if the new password is
// empty, this is likely just a slightly misunderstood form, and Chrome should
// save the non-empty current password field.
TEST_P(PasswordManagerTest, DoNotSaveWithEmptyNewPasswordAndNonemptyPassword) {
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleFormData());
  ASSERT_FALSE(form_data.fields()[1].value().empty());
  FormFieldData field;
  field.set_name(u"new_password_element");
  field.set_id_attribute(field.name());
  field.set_name_attribute(field.name());
  field.set_form_control_type(autofill::FormControlType::kInputPassword);
  field.set_renderer_id(FieldRendererId(4));
  test_api(form_data).Append(field);

  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  // Now the password manager waits for the login to complete successfully.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(form_manager_to_save);
  EXPECT_EQ(form_data.fields()[1].value(),
            form_manager_to_save->GetPendingCredentials().password_value);
}

TEST_P(PasswordManagerTest, FormSubmitWithOnlyPasswordField) {
  // Test to verify that on submitting the HTML password form without having
  // username input filed shows password save promt and saves the password to
  // store.
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion).Times(0);
  std::vector<FormData> observed;

  // Loads passsword form without username input field.
  PasswordForm form(MakeSimpleFormWithOnlyPasswordField());
  observed.push_back(form.form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form.form_data);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  // Now the password manager waits for the navigation to complete.
  observed.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Simulate saving the form, as if the info bar was accepted.
  ASSERT_TRUE(form_manager_to_save);
  form_manager_to_save->Save();
  task_environment_.RunUntilIdle();

  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(form.signon_realm, ElementsAre(FormMatches(form)))));
}

// Test that if there are two "similar" forms in different frames, both get
// filled.

// "similar" is governed by PasswordFormManager::DoesManage, which in turn
// delegates to the unique renderer ID of the forms being the same. Note,
// however, that such ID is only unique within one renderer process. If
// different frames on the page are rendered by different processes, two
// unrelated forms can end up with the same ID. The test checks that
// nevertheless each of them gets assigned its own PasswordFormManager and
// filled as expected.
TEST_P(PasswordManagerTest, FillPasswordOnManyFrames_SameId) {
  PasswordForm first_form = MakeSavedForm();
  PasswordForm second_form = first_form;
  second_form.url = GURL("http://www.example.com/");
  second_form.signon_realm = "http://www.example.com/";
  store_->AddLogin(password_manager::FromPasswordForm(first_form));
  store_->AddLogin(password_manager::FromPasswordForm(second_form));

  // Two unrelated forms...
  FormData form_data1;
  form_data1.set_url(first_form.url);
  form_data1.set_action(first_form.action);
  test_api(form_data1).Resize(2);
  test_api(form_data1).field(0).set_name(u"Email");
  test_api(form_data1).field(0).set_renderer_id(FieldRendererId(1));
  test_api(form_data1)
      .field(0)
      .set_form_control_type(autofill::FormControlType::kInputText);
  test_api(form_data1).field(1).set_name(u"Passwd");
  test_api(form_data1).field(1).set_renderer_id(FieldRendererId(2));
  test_api(form_data1)
      .field(1)
      .set_form_control_type(autofill::FormControlType::kInputPassword);

  FormData form_data2 = form_data1;
  form_data2.set_url(second_form.url);
  form_data2.set_action(second_form.action);
  test_api(form_data2).field(0).set_name(u"User");
  test_api(form_data2).field(0).set_renderer_id(FieldRendererId(3));
  test_api(form_data2).field(1).set_name(u"Pwd");
  test_api(form_data2).field(1).set_renderer_id(FieldRendererId(4));

  // Make the forms be "similar".
  form_data1.set_renderer_id(FormRendererId(7654));
  form_data2.set_renderer_id(FormRendererId(7654));

  // Observe the form in the first frame.
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  manager()->OnPasswordFormsParsed(&driver_, {form_data1});
  task_environment_.RunUntilIdle();

  // Observe the form in the second frame.
  MockPasswordManagerDriver driver_b;
  url::Origin test_origin =
      url::Origin::Create(GURL("http://www.example.com/"));
  ON_CALL(driver_b, GetLastCommittedOrigin)
      .WillByDefault(ReturnRef(test_origin));
  EXPECT_CALL(driver_b, PropagateFillDataOnParsingCompletion);
  manager()->OnPasswordFormsParsed(&driver_b, {form_data2});
  task_environment_.RunUntilIdle();
}

TEST_P(PasswordManagerTest, SameDocumentNavigation) {
  // Test that observing a newly submitted form shows the save password bar on
  // call in page navigation.
  std::vector<FormData> observed;
  PasswordForm form(MakeSimpleForm());
  observed.push_back(form.form_data);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  manager()->OnInformAboutUserInput(&driver_, form.form_data);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));
  manager()->OnDynamicFormSubmission(&driver_, form.submission_event);
  ASSERT_TRUE(form_manager_to_save);

  // Simulate saving the form, as if the info bar was accepted.
  form_manager_to_save->Save();
  task_environment_.RunUntilIdle();

  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(form.signon_realm, ElementsAre(FormMatches(form)))));
}

// This test ensures that the user does not get prompted for dynamic form
// submissions on the GAIA signon realm. GAIA will always perform a full
// redirect once the user clears the login challenge, so that other submission
// detections will trigger eventually.
TEST_P(PasswordManagerTest, DynamicFormSubmissionIgnoredForGaia) {
  // Set-up a GAIA form and simulate the user typing into the form.
  PasswordForm gaia_form = MakeSimpleGAIAForm();
  SetDriverOrigin(url::Origin::Create(gaia_form.url));
  std::vector<FormData> observed = {gaia_form.form_data};
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(gaia_form.url),
                           base::optional_ref<const GURL>(gaia_form.url)))
      .WillRepeatedly(Return(true));
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  manager()->OnInformAboutUserInput(&driver_, gaia_form.form_data);

  // Trigger a dynamic form submission, ensure that the user does not see a
  // prompt.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->OnDynamicFormSubmission(&driver_, gaia_form.submission_event);
}

TEST_P(PasswordManagerTest, SameDocumentBlockedSite) {
  // Test that observing a newly submitted form on blocked site does notify
  // the embedder on call in page navigation.
  std::vector<FormData> observed;
  PasswordForm form(MakeSimpleForm());
  observed.push_back(form.form_data);
  // Simulate that blocked form stored in store.
  PasswordForm blocked_form(form);
  blocked_form.username_value = u"";
  blocked_form.password_value = PasswordString(u"");
  blocked_form.blocked_by_user = true;
  store_->AddLogin(password_manager::FromPasswordForm(blocked_form));

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  manager()->OnInformAboutUserInput(&driver_, form.form_data);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  manager()->OnDynamicFormSubmission(&driver_, form.submission_event);
  EXPECT_TRUE(form_manager_to_save->IsBlocklisted());
}

TEST_P(PasswordManagerTest, FormSubmittedUnchangedNotifiesClient) {
  // This tests verifies that if the observed forms and provisionally saved
  // forms are the same, then successful submission notifies the client.
  std::vector<FormData> observed;
  PasswordForm form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));
  observed.push_back(form.form_data);
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form.form_data);

  PasswordForm notified_form;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(client_, NotifySuccessfulLoginWithExistingPassword(_))
      .WillOnce([&notified_form](const auto& submitted_manager) {
        notified_form = submitted_manager->GetPendingCredentials();
      });

  // Now the password manager waits for the navigation to complete.
  observed.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_THAT(form, FormMatches(notified_form));
  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(form.signon_realm, ElementsAre(FormMatches(form)))));
}

TEST_P(PasswordManagerTest, SaveFormFetchedAfterSubmit) {
  // Test that a password is offered for saving even if the response from the
  // PasswordStore comes after submit.
  std::vector<FormData> observed;
  PasswordForm form(MakeSimpleForm());
  observed.push_back(form.form_data);

  // GetLogins calls remain unanswered to emulate that PasswordStore did not
  // fetch a form in time before submission.
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));

  OnPasswordFormSubmitted(form.form_data);

  // Emulate fetching password form from PasswordStore after submission but
  // before post-navigation load.
  task_environment_.RunUntilIdle();

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  // Now the password manager waits for the navigation to complete.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  // Simulate saving the form, as if the info bar was accepted.
  ASSERT_TRUE(form_manager_to_save);
  form_manager_to_save->Save();
  task_environment_.RunUntilIdle();

  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(form.signon_realm, ElementsAre(FormMatches(form)))));
}

TEST_P(PasswordManagerTest, PasswordGeneration_FailedSubmission) {
  std::vector<FormData> observed;
  FormData form_data(MakeSignUpFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  AcceptGeneratedPassword(form_data, form_data.fields()[1].value());
  manager()->OnPresaveGeneratedPassword(&driver_, form_data,
                                        form_data.fields()[1].value());
  task_environment_.RunUntilIdle();
  task_environment_.RunUntilIdle();
  ASSERT_FALSE(GetAllLoginsSync(store_.get()).empty());
  PasswordForm form = GetAllLoginsSync(store_.get()).begin()->second[0];

  // Do not save generated password when the password form reappears.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(client_, AutomaticPasswordSave).Times(0);

  // Simulate submission failing, with the same form being visible after
  // navigation.
  OnPasswordFormSubmitted(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(form.signon_realm, ElementsAre(FormMatches(form)))));
}

// If the user edits the generated password, but does not remove it completely,
// it should stay treated as a generated password.
TEST_P(PasswordManagerTest, PasswordGenerationPasswordEdited_FailedSubmission) {
  std::vector<FormData> observed;
  FormData form_data(MakeSignUpFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  AcceptGeneratedPassword(form_data, form_data.fields()[1].value());
  manager()->OnPresaveGeneratedPassword(&driver_, form_data,
                                        form_data.fields()[1].value());
  task_environment_.RunUntilIdle();
  ASSERT_FALSE(GetAllLoginsSync(store_.get()).empty());
  PasswordForm form = GetAllLoginsSync(store_.get()).begin()->second[0];

  // Simulate user editing and submitting a different password. Verify that
  // the edited password is the one that is saved.
  test_api(form_data).field(1).set_value(u"different_password");
  OnPasswordFormSubmitted(form_data);

  // Do not save generated password when the password form reappears.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(client_, AutomaticPasswordSave).Times(0);

  // Simulate submission failing, with the same form being visible after
  // navigation.
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  form.password_value = PasswordString(u"p4ssword");
  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(form.signon_realm, ElementsAre(FormMatches(form)))));
}

// Generated password are saved even if it looks like the submit failed (the
// form reappeared). Verify that passwords which are no longer marked as
// generated will not be automatically saved.
TEST_P(PasswordManagerTest,
       PasswordGenerationNoLongerGeneratedPasswordNotForceSaved_FailedSubmit) {
  std::vector<FormData> observed;
  FormData form_data(MakeSignUpFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  AcceptGeneratedPassword(form_data, form_data.fields()[1].value());
  manager()->OnPresaveGeneratedPassword(&driver_, form_data,
                                        form_data.fields()[1].value());
  task_environment_.RunUntilIdle();
  ASSERT_FALSE(GetAllLoginsSync(store_.get()).empty());

  // Simulate user removing generated password and adding a new one.
  test_api(form_data).field(1).set_value(u"different_password");
  manager()->OnPasswordNoLongerGenerated(&driver_, form_data);
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(GetAllLoginsSync(store_.get()).empty());

  OnPasswordFormSubmitted(form_data);

  // No infobar or prompt is shown if submission fails.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(client_, AutomaticPasswordSave).Times(0);

  // Simulate submission failing, with the same form being visible after
  // navigation.
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

// Verify that passwords which are no longer generated trigger the confirmation
// dialog when submitted.
TEST_P(PasswordManagerTest,
       PasswordGenerationNoLongerGeneratedPasswordNotForceSaved) {
  std::vector<FormData> observed;
  FormData form_data(MakeSignUpFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  AcceptGeneratedPassword(form_data, form_data.fields()[1].value());
  manager()->OnPresaveGeneratedPassword(&driver_, form_data,
                                        form_data.fields()[1].value());
  task_environment_.RunUntilIdle();
  ASSERT_FALSE(GetAllLoginsSync(store_.get()).empty());

  // Simulate user removing generated password and adding a new one.
  test_api(form_data).field(1).set_value(u"different_password");
  manager()->OnPasswordNoLongerGenerated(&driver_, form_data);
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(GetAllLoginsSync(store_.get()).empty());

  OnPasswordFormSubmitted(form_data);

  // Verify that a normal prompt is shown instead of the force saving UI.
  std::unique_ptr<PasswordFormManagerForUI> form_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_to_save, false));
  EXPECT_CALL(client_, AutomaticPasswordSave).Times(0);

  // Simulate a successful submission.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

TEST_P(PasswordManagerTest, PasswordGenerationUsernameChanged) {
  std::vector<FormData> observed;
  FormData form_data(MakeSignUpFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  AcceptGeneratedPassword(form_data, form_data.fields()[1].value());
  manager()->OnPresaveGeneratedPassword(&driver_, form_data,
                                        form_data.fields()[1].value());

  // Simulate user changing the username, without ever completely
  // deleting the password.
  test_api(form_data).field(0).set_value(u"new_username");
  OnPasswordFormSubmitted(form_data);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(client_, AutomaticPasswordSave);

  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  ASSERT_THAT(GetAllLoginsSync(store_.get()), SizeIs(1));
  PasswordForm form = GetAllLoginsSync(store_.get()).begin()->second[0];
  EXPECT_EQ(form_data.fields()[0].value(), form.username_value);
  EXPECT_EQ(form_data.fields()[1].value(), form.password_value);
}

TEST_P(PasswordManagerTest, PasswordGenerationPresavePassword) {
  std::vector<FormData> observed;
  PasswordForm form(MakeFormWithOnlyNewPasswordField());
  observed.push_back(form.form_data);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !manager()->form_managers().empty() &&
           manager()->form_managers().front()->GetFormFetcher()->GetState() ==
               FormFetcher::State::NOT_WAITING;
  }));

  // The user accepts a generated password.
  form.password_value = PasswordString(u"password");
  AcceptGeneratedPassword(form.form_data, form.password_value.value());
  manager()->OnPresaveGeneratedPassword(&driver_, form.form_data,
                                        form.password_value.value());
  task_environment_.RunUntilIdle();
  ASSERT_FALSE(GetAllLoginsSync(store_.get()).empty());
  PasswordForm sanitized_form(form);
  SanitizeFormData(&sanitized_form.form_data);
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(sanitized_form.signon_realm,
                               ElementsAre(FormMatches(sanitized_form)))));

  // The user updates the generated password.
  PasswordForm updated_form(form);
  updated_form.password_value = PasswordString(u"password_12345");
  manager()->OnPresaveGeneratedPassword(&driver_, updated_form.form_data,
                                        updated_form.password_value.value());
  task_environment_.RunUntilIdle();
  ASSERT_FALSE(GetAllLoginsSync(store_.get()).empty());
  PasswordForm sanitized_updated_form(updated_form);
  SanitizeFormData(&sanitized_updated_form.form_data);
  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(sanitized_updated_form.signon_realm,
                       ElementsAre(FormMatches(sanitized_updated_form)))));

  // The user removes the generated password.
  manager()->OnPasswordNoLongerGenerated(&driver_, updated_form.form_data);
  task_environment_.RunUntilIdle();
  EXPECT_THAT(GetAllLoginsSync(store_.get()), testing::IsEmpty());
}

TEST_P(PasswordManagerTest, PasswordGenerationPresavePassword_NoFormManager) {
  // Checks that nothing is presaved if there is no corresponding
  // `PasswordFormManager` for the given form. It should be an uncommon case.
  std::vector<FormData> observed;
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // The user accepts a generated password.
  FormData form_data(MakeSignUpFormData());
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  manager()->OnPresaveGeneratedPassword(&driver_, form_data,
                                        form_data.fields()[1].value());
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(GetAllLoginsSync(store_.get()).empty());
}

TEST_P(PasswordManagerTest, PasswordGenerationPresavePasswordAndLogin) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));
  const bool kFalseTrue[] = {false, true};
  for (bool found_matched_logins_in_store : kFalseTrue) {
    SCOPED_TRACE(testing::Message("found_matched_logins_in_store = ")
                 << found_matched_logins_in_store);
    store_->RemoveLoginsCreatedBetween(FROM_HERE, base::Time(),
                                       base::Time::Max());
    PasswordForm form(MakeFormWithOnlyNewPasswordField());
    std::vector<FormData> observed = {form.form_data};
    if (found_matched_logins_in_store) {
      store_->AddLogin(password_manager::FromPasswordForm(form));
      EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
    }
    EXPECT_CALL(client_, AutomaticPasswordSave)
        .Times(found_matched_logins_in_store ? 0 : 1);
    manager()->OnPasswordFormsParsed(&driver_, observed);
    manager()->OnPasswordFormsRendered(&driver_, observed);
    task_environment_.RunUntilIdle();

    // The user accepts generated password and makes successful login.
    form.password_value = form.new_password_value;
    PasswordForm presaved_form(form);
    if (found_matched_logins_in_store) {
      presaved_form.username_value.clear();
    }
    AcceptGeneratedPassword(form.form_data, form.password_value.value());
    manager()->OnPresaveGeneratedPassword(&driver_, form.form_data,
                                          form.password_value.value());
    task_environment_.RunUntilIdle();
    EXPECT_THAT(
        GetAllLoginsSync(store_.get()),
        ElementsAre(Pair(form.signon_realm,
                         testing::Contains(FormMatches(presaved_form)))));

    OnPasswordFormSubmitted(form.form_data);
    observed.clear();
    std::unique_ptr<PasswordFormManagerForUI> form_manager;
    if (found_matched_logins_in_store) {
      EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
          .WillOnce(MoveArgAndReturn<0>(&form_manager, false));
    } else {
      EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
    }
    manager()->DidNavigateMainFrame(true);
    manager()->OnPasswordFormsParsed(&driver_, observed);
    manager()->OnPasswordFormsRendered(&driver_, observed);
    task_environment_.RunUntilIdle();

    if (found_matched_logins_in_store) {
      // Credentials should be updated only when the user explicitly chooses.
      ASSERT_TRUE(form_manager);
      form_manager->Save();
    }
    task_environment_.RunUntilIdle();
    form.password_element =
        found_matched_logins_in_store ? u"" : form.new_password_element;
    EXPECT_THAT(
        GetAllLoginsSync(store_.get()),
        ElementsAre(Pair(form.signon_realm, ElementsAre(FormMatches(form)))));
  }
}

TEST_P(PasswordManagerTest, SetGenerationElementAndTypeForForm) {
  PasswordForm form(MakeSimpleForm());
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));

  manager()->OnPasswordFormsParsed(&driver_, {form.form_data});

  manager()->SetGenerationElementAndTypeForForm(
      &driver_, form.form_data.renderer_id(),
      form.form_data.fields()[1].renderer_id(),
      autofill::password_generation::PasswordGenerationType::kAutomatic);
  AcceptGeneratedPassword(form.form_data, form.password_value.value());
  manager()->OnPresaveGeneratedPassword(&driver_, form.form_data,
                                        form.password_value.value());

  const PasswordFormManager* form_manager =
      manager()->form_managers().front().get();

  EXPECT_TRUE(form_manager->HasGeneratedPassword());
}

// Tests that generation triggers `PasswordManager` to create
// `PasswordFormManager` for the corresponding form.
TEST_P(PasswordManagerTest, GenerationTriggersFormManagerCreation) {
  FormData form(MakeSimpleFormData());
  ASSERT_THAT(form.fields(), SizeIs(2));
  EXPECT_TRUE(form.fields()[1].IsPasswordInputElement());
  PasswordString generated_password;

  ON_CALL(client_, IsSavingAndFillingEnabled).WillByDefault(Return(true));
  EXPECT_CALL(driver_, GeneratedPasswordAccepted)
      .WillOnce(SaveArg<0>(&generated_password));
  manager()->OnGeneratedPasswordAccepted(&driver_, form,
                                         form.fields()[1].renderer_id(),
                                         PasswordString(u"generated_password"));

  EXPECT_THAT(manager()->form_managers(), SizeIs(1));
  EXPECT_EQ(generated_password, u"generated_password");
}

// Tests that generation callbacks after `IsSavingAndFillingEnabled` turns false
// mid-page neither accept a new password nor delete a presaved one.
TEST_P(PasswordManagerTest, GenerationIgnoredWhenSavingDisabledMidPage) {
  FormData form(MakeSignUpFormData());
  manager()->OnPasswordFormsParsed(&driver_, {form});
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return manager()->HaveFormManagersReceivedData(&driver_); }));

  bool saving_enabled = true;
  ON_CALL(client_, IsSavingAndFillingEnabled)
      .WillByDefault(testing::ReturnPointee(&saving_enabled));
  AcceptGeneratedPassword(form, form.fields()[1].value());
  manager()->OnPresaveGeneratedPassword(&driver_, form,
                                        form.fields()[1].value());
  ASSERT_FALSE(GetAllLoginsSync(store_.get()).empty());

  saving_enabled = false;
  EXPECT_CALL(driver_, GeneratedPasswordAccepted).Times(0);
  manager()->SetGenerationElementAndTypeForForm(
      &driver_, form.renderer_id(), form.fields()[1].renderer_id(),
      autofill::password_generation::PasswordGenerationType::kAutomatic);
  manager()->OnGeneratedPasswordAccepted(&driver_, form,
                                         form.fields()[1].renderer_id(),
                                         PasswordString(u"generated_password"));
  manager()->OnPasswordNoLongerGenerated(&driver_, form);
  EXPECT_FALSE(GetAllLoginsSync(store_.get()).empty());
}

// Tests that an existing `PasswordFormManager` stops sending fill data when
// `IsFillingEnabled` turns false during the store fetch or before a refill.
TEST_P(PasswordManagerTest, FillingBlockedWhenFillingDisabledAfterFormParsed) {
  store_->AddLogin(FromPasswordForm(MakeSavedForm()));
  const FormData form(MakeSimpleFormData());
  bool filling_enabled = true;
  ON_CALL(client_, IsFillingEnabled)
      .WillByDefault(testing::ReturnPointee(&filling_enabled));

  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion).Times(0);
  manager()->OnPasswordFormsParsed(&driver_, {form});
  filling_enabled = false;
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return manager()->HaveFormManagersReceivedData(&driver_); }));
  manager()->OnPasswordFormsParsed(&driver_, {form});
}

TEST_P(PasswordManagerTest, UpdateFormManagers) {
  // Seeing a form should result in creating a PasswordFormManager and querying
  // the PasswordStore. Calling UpdateFormManagers should result in querying
  // the store again.
  PasswordForm form(MakeSimpleForm());
  manager()->OnPasswordFormsParsed(&driver_, {form.form_data});
  ASSERT_FALSE(manager()->form_managers().empty());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  store_->AddLogin(password_manager::FromPasswordForm(form));
  base::test::TestFuture<autofill::PasswordFormFillData> form_data_future;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillOnce([&](const autofill::PasswordFormFillData& fill_data) {
        form_data_future.SetValue(fill_data);
      });
  manager()->UpdateFormManagers();
  const autofill::PasswordFormFillData& form_data = form_data_future.Get();

  EXPECT_EQ(form.username_value, form_data.preferred_login.username_value);
  EXPECT_EQ(form.password_value, form_data.preferred_login.password_value);
}

TEST_P(PasswordManagerTest,
       UpdateFormManagersOnProfileStoreSyncEnabledOrDisabled) {
  // Seeing a form should result in creating PasswordFormManager and
  // querying PasswordStore. Triggering sync callback on profile store should
  // result in querying the store again and updating form managers.
  PasswordForm form(MakeSimpleForm());
  manager()->OnPasswordFormsParsed(&driver_, {form.form_data});
  ASSERT_FALSE(manager()->form_managers().empty());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  store_->AddLogin(password_manager::FromPasswordForm(form));
  base::test::TestFuture<autofill::PasswordFormFillData> form_data_future;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillOnce([&](const autofill::PasswordFormFillData& fill_data) {
        form_data_future.SetValue(fill_data);
      });
  store_->CallSyncEnabledOrDisabledCallbacks();
  const autofill::PasswordFormFillData& form_data = form_data_future.Get();

  EXPECT_EQ(form.username_value, form_data.preferred_login.username_value);
  EXPECT_EQ(form.password_value, form_data.preferred_login.password_value);
}

TEST_P(PasswordManagerTest,
       UpdateFormManagersOnAccountStoreSyncEnabledOrDisabled) {
  if (!ShouldEnableAccountStorage()) {
    GTEST_SKIP() << "Account storage is disabled";
  }
  // Seeing a form should result in creating PasswordFormManager and
  // querying PasswordStore. Triggering sync callback on account store should
  // result in querying the store again and updating form managers.
  PasswordForm form(MakeSimpleForm());
  form.in_store = PasswordForm::Store::kAccountStore;
  manager()->OnPasswordFormsParsed(&driver_, {form.form_data});
  ASSERT_FALSE(manager()->form_managers().empty());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

  account_store_->AddLogin(password_manager::FromPasswordForm(form));
  base::test::TestFuture<autofill::PasswordFormFillData> form_data_future;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillOnce([&](const autofill::PasswordFormFillData& fill_data) {
        form_data_future.SetValue(fill_data);
      });
  account_store_->CallSyncEnabledOrDisabledCallbacks();
  const autofill::PasswordFormFillData& form_data = form_data_future.Get();

  EXPECT_EQ(form.username_value, form_data.preferred_login.username_value);
  EXPECT_EQ(form.password_value, form_data.preferred_login.password_value);
}

TEST_P(PasswordManagerTest, AutofillingOfAffiliatedCredentials) {
  PasswordForm android_form(MakeAndroidCredential());

  PasswordForm observed_form(MakeSimpleForm());
  // Clear username and password values to test autofilling on page load.
  test_api(observed_form.form_data).field(0).set_value(std::u16string());
  test_api(observed_form.form_data).field(1).set_value(std::u16string());

  std::vector<FormData> observed_forms;
  observed_forms.push_back(observed_form.form_data);

  autofill::PasswordFormFillData form_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillRepeatedly(SaveArg<0>(&form_data));
  store_->AddLogin(password_manager::FromPasswordForm(android_form));
  SetAffiliatedAndGroupedRealms(PasswordFormDigest(observed_form),
                                {android_form.signon_realm});
  manager()->OnPasswordFormsParsed(&driver_, observed_forms);
  manager()->OnPasswordFormsRendered(&driver_, observed_forms);
  task_environment_.RunUntilIdle();

  EXPECT_EQ(android_form.username_value,
            form_data.preferred_login.username_value);
  EXPECT_EQ(android_form.password_value,
            form_data.preferred_login.password_value);
  // On Android Touch To Fill will prevent autofilling credentials on page load.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  EXPECT_TRUE(form_data.wait_for_username);
#else
  EXPECT_FALSE(form_data.wait_for_username);
#endif
  EXPECT_EQ(android_form.signon_realm, form_data.preferred_login.realm);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(observed_form.url),
                           base::optional_ref<const GURL>(observed_form.url)))
      .WillRepeatedly(Return(true));

  PasswordForm filled_form(observed_form);
  filled_form.username_value = android_form.username_value;
  test_api(filled_form.form_data)
      .field(0)
      .set_value(filled_form.username_value);
  filled_form.password_value = android_form.password_value;
  test_api(filled_form.form_data)
      .field(1)
      .set_value(filled_form.password_value.value());
  OnPasswordFormSubmitted(filled_form.form_data);

  PasswordForm saved_notified_form;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  EXPECT_CALL(client_, NotifySuccessfulLoginWithExistingPassword(_))
      .WillOnce([&saved_notified_form](const auto& submitted_manager) {
        saved_notified_form = submitted_manager->GetPendingCredentials();
      });

  observed_forms.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, observed_forms);
  manager()->OnPasswordFormsRendered(&driver_, observed_forms);
  task_environment_.RunUntilIdle();

  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(android_form.signon_realm,
                               ElementsAre(FormMatches(android_form)))));
  EXPECT_THAT(android_form, FormMatches(saved_notified_form));
}

// If the manager fills a credential originally saved from an affiliated Android
// application, and the user overwrites the password, they should be prompted if
// they want to update.  If so, the Android credential itself should be updated.
TEST_P(PasswordManagerTest, UpdatePasswordOfAffiliatedCredential) {
  PasswordForm android_form(MakeAndroidCredential());
  PasswordForm observed_form(MakeSimpleForm());
  std::vector<FormData> observed_forms = {observed_form.form_data};

  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  store_->AddLogin(password_manager::FromPasswordForm(android_form));
  SetAffiliatedAndGroupedRealms(PasswordFormDigest(observed_form),
                                {android_form.signon_realm});
  manager()->OnPasswordFormsParsed(&driver_, observed_forms);
  manager()->OnPasswordFormsRendered(&driver_, observed_forms);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(observed_form.url),
                           base::optional_ref<const GURL>(observed_form.url)))
      .WillRepeatedly(Return(true));

  PasswordForm filled_form(observed_form);
  filled_form.username_value = android_form.username_value;
  test_api(filled_form.form_data)
      .field(0)
      .set_value(filled_form.username_value);
  filled_form.password_value = PasswordString(u"new_password");
  test_api(filled_form.form_data)
      .field(1)
      .set_value(filled_form.password_value.value());
  OnPasswordFormSubmitted(filled_form.form_data);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  observed_forms.clear();
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, observed_forms);
  manager()->OnPasswordFormsRendered(&driver_, observed_forms);
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(form_manager_to_save);
  form_manager_to_save->Save();
  task_environment_.RunUntilIdle();

  PasswordForm expected_form(android_form);
  expected_form.password_value = filled_form.password_value;
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(expected_form.signon_realm,
                               ElementsAre(FormMatches(expected_form)))));
}

TEST_P(PasswordManagerTest, ClearedFieldsSuccessCriteria) {
  // Test that a submission is considered to be successful on a change password
  // form without username when fields valued are cleared.
  PasswordForm form(MakeFormWithOnlyNewPasswordField());
  form.username_element.clear();
  form.username_value.clear();
  test_api(form.form_data).field(0).set_value({});
  std::vector<FormData> observed = {form.form_data};

  // Emulate page load.
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));

  OnPasswordFormSubmitted(form.form_data);

  // JavaScript cleared field values.
  test_api(observed[0]).field(1).set_value({});

  // Check success of the submission.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

// Check that no sync password hash is saved when no username is available,
// because we it's not clear whether the submitted credentials are sync
// credentials.
TEST_P(PasswordManagerTest, NotSavingSyncPasswordHash_NoUsername) {
  // Simulate loading a simple form with no existing stored password.
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleGAIAFormData());
  // Simulate that no username is found.
  test_api(form_data).field(0).set_value({});
  SetDriverOrigin(url::Origin::Create(form_data.url()));
  observed.push_back(form_data);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));

  // Simulate that this credentials which is similar to be sync credentials.
  client_.FilterAllResultsForSaving();

  OnPasswordFormSubmitted(form_data);
  observed.clear();
  manager()->OnPasswordFormsRendered(&driver_, observed);
}

// Check that no sync password hash is saved when the submitted credentials are
// not qualified as sync credentials.
TEST_P(PasswordManagerTest, NotSavingSyncPasswordHash_NotSyncCredentials) {
  // Simulate loading a simple form with no existing stored password.
  FormData form_data(MakeSimpleGAIAFormData());
  SetDriverOrigin(url::Origin::Create(form_data.url()));
  std::vector<FormData> observed = {form_data};
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  OnPasswordFormSubmitted(form_data);
  observed.clear();
  manager()->OnPasswordFormsRendered(&driver_, observed);
}

TEST_P(PasswordManagerTest, ManualFallbackForSaving) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  std::vector<FormData> observed;
  PasswordForm form(MakeSimpleForm());
  observed.push_back(form.form_data);
  PasswordForm stored_form = form;
  stored_form.password_value = PasswordString(u"old_password");
  store_->AddLogin(password_manager::FromPasswordForm(stored_form));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // The username of the stored form is the same, there should be update bubble.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, true))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnInformAboutUserInput(&driver_, form.form_data);
  ASSERT_TRUE(form_manager_to_save);
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(), FormMatches(form));

  // The username of the stored form is different, there should be save bubble.
  PasswordForm new_form = form;
  new_form.username_value = u"another_username";
  test_api(new_form.form_data).field(0).set_value(new_form.username_value);
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, false))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnInformAboutUserInput(&driver_, new_form.form_data);
  ASSERT_TRUE(form_manager_to_save);
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              FormMatches(new_form));

  // Hide the manual fallback.
  EXPECT_CALL(client_, HideManualFallbackForSaving());
  manager()->HideManualFallbackForSaving();

  // Two PasswordFormManagers instances hold references to a shared
  // PasswordFormMetrics recorder. These need to be freed to flush the metrics
  // into the test_ukm_recorder.
  ResetManager();
  form_manager_to_save.reset();

  // Verify that the last state is recorded.
  CheckMetricHasValue(
      test_ukm_recorder, ukm::builders::PasswordForm::kEntryName,
      ukm::builders::PasswordForm::kSaving_ShowedManualFallbackForSavingName,
      1);
}

// Tests that the manual fallback for saving isn't shown if there is no response
// from the password storage. When crbug.com/741537 is fixed, change this test.
TEST_P(PasswordManagerTest, ManualFallbackForSaving_SlowBackend) {
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleFormData());
  observed.push_back(form_data);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  // There is no response from the store. Don't show the fallback.
  EXPECT_CALL(client_, ShowManualFallbackForSaving).Times(0);
  manager()->OnInformAboutUserInput(&driver_, form_data);

  // The storage responded. The fallback can be shown.
  task_environment_.RunUntilIdle();
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, false))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnInformAboutUserInput(&driver_, form_data);
}

// Test is not applicable to iOS, because there is no manual fallback for
// generated passwords.
#if !BUILDFLAG(IS_IOS)
TEST_P(PasswordManagerTest, ManualFallbackForSaving_GeneratedPassword) {
  std::vector<FormData> observed;
  PasswordForm form(MakeSimpleForm());
  observed.push_back(form.form_data);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  // TODO(crbug.com/40621653): replace WillRepeatedly with WillOnce when
  // the old parser is gone.
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // A user accepts a password generated by Chrome. It triggers password
  // presaving and showing manual fallback.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, true, false))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  AcceptGeneratedPassword(form.form_data, form.password_value.value());
  manager()->OnPresaveGeneratedPassword(&driver_, form.form_data,
                                        form.password_value.value());
  manager()->OnInformAboutUserInput(&driver_, form.form_data);
  ASSERT_TRUE(form_manager_to_save);
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(), FormMatches(form));

  // A user edits the generated password. And again it causes password presaving
  // and showing manual fallback.
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, true, false))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnPresaveGeneratedPassword(&driver_, form.form_data,
                                        form.password_value.value());
  manager()->OnInformAboutUserInput(&driver_, form.form_data);

  // A user removes the generated password. The presaved password is removed,
  // the fallback is disabled.
  EXPECT_CALL(client_, HideManualFallbackForSaving());
  manager()->OnPasswordNoLongerGenerated(&driver_, form.form_data);
  manager()->HideManualFallbackForSaving();
  task_environment_.RunUntilIdle();

  EXPECT_THAT(GetAllLoginsSync(store_.get()), testing::IsEmpty());
}
#endif  // !BUILDFLAG(IS_IOS)

// Sync password hash should be updated upon submission of change password page.
TEST_P(PasswordManagerTest, SaveSyncPasswordHashOnChangePasswordPage) {
  FormData form_data(MakeGAIAChangePasswordFormData());

  SetDriverOrigin(url::Origin::Create(form_data.url()));
  std::vector<FormData> observed;
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Submit form and finish navigation.
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));

  ON_CALL(*client_.GetStoreResultFilter(), ShouldSaveGaiaPasswordHash(_))
      .WillByDefault(Return(true));
  ON_CALL(*client_.GetStoreResultFilter(), IsSyncAccountEmail(_))
      .WillByDefault(Return(true));
  EXPECT_CALL(reuse_manager_, MaybeSavePasswordHash(_, _, _));

  client_.FilterAllResultsForSaving();
  OnPasswordFormSubmitted(form_data);

  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

// Non-Sync Gaia password hash should be saved upon submission of Gaia login
// page.
TEST_P(PasswordManagerTest, SaveOtherGaiaPasswordHash) {
  FormData form_data(MakeSimpleGAIAFormData());

  SetDriverOrigin(url::Origin::Create(form_data.url()));
  std::vector<FormData> observed;
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  // Submit form and finish navigation.
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(false));

  ON_CALL(*client_.GetStoreResultFilter(), ShouldSaveGaiaPasswordHash(_))
      .WillByDefault(Return(true));
  EXPECT_CALL(reuse_manager_, MaybeSavePasswordHash);

  client_.FilterAllResultsForSaving();
  OnPasswordFormSubmitted(form_data);

  observed.clear();
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

// Non-Sync Gaia password hash should be saved upon submission of change
// password page.
TEST_P(PasswordManagerTest, SaveOtherGaiaPasswordHashOnChangePasswordPage) {
  FormData form_data(MakeGAIAChangePasswordFormData());

  SetDriverOrigin(url::Origin::Create(form_data.url()));
  std::vector<FormData> observed;
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  // Submit form and finish navigation.
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));

  ON_CALL(*client_.GetStoreResultFilter(), ShouldSaveGaiaPasswordHash(_))
      .WillByDefault(Return(true));
  EXPECT_CALL(reuse_manager_, MaybeSavePasswordHash(_, _, _));

  client_.FilterAllResultsForSaving();
  OnPasswordFormSubmitted(form_data);

  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

// Enterprise password hash should be saved upon submission of enterprise login
// page.
TEST_P(PasswordManagerTest, SaveEnterprisePasswordHash) {
  FormData form_data(MakeSimpleFormData());

  std::vector<FormData> observed;
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Submit form and finish navigation.
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));

  ON_CALL(*client_.GetStoreResultFilter(), ShouldSaveEnterprisePasswordHash(_))
      .WillByDefault(Return(true));
  ON_CALL(*client_.GetStoreResultFilter(), IsSyncAccountEmail(_))
      .WillByDefault(Return(false));
  EXPECT_CALL(reuse_manager_, MaybeSavePasswordHash(_, _, _));
  client_.FilterAllResultsForSaving();
  OnPasswordFormSubmitted(form_data);

  observed.clear();
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

// Tests that password hash can be saved even if saving passwords in
// password manager is disabled.
TEST_P(PasswordManagerTest, PhishGuardWhenSavingDisabled) {
  FormData form_data(MakeSimpleFormData());
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(false));
  manager()->OnPasswordFormsRendered(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  auto submitted_form_data = form_data;
  test_api(submitted_form_data).field(0).set_value(u"username");
  test_api(submitted_form_data).field(1).set_value(u"strong_password");
  OnPasswordFormSubmitted(submitted_form_data);

  EXPECT_CALL(reuse_manager_, MaybeSavePasswordHash);
  manager()->OnPasswordFormsRendered(&driver_, {});
  task_environment_.RunUntilIdle();
}

TEST_P(PasswordManagerTest, CreatingFormManagers) {
  FormData form_data(MakeSimpleFormData());
  std::vector<FormData> observed;
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  // Check that the form manager is created.
  EXPECT_EQ(1u, manager()->form_managers().size());
  EXPECT_TRUE(manager()->form_managers()[0]->DoesManage(form_data.renderer_id(),
                                                        &driver_));

  // Check that receiving the same form the second time does not lead to
  // creating new form manager.
  manager()->OnPasswordFormsParsed(&driver_, observed);
  EXPECT_EQ(1u, manager()->form_managers().size());
}

// Tests that processing normal HTML form submissions works properly with the
// new parsing. For details see scheme 1 in comments before
// |form_managers_| in password_manager.h.
TEST_P(PasswordManagerTest, ProcessingNormalFormSubmission) {
  for (bool successful_submission : {false, true}) {
    SCOPED_TRACE(testing::Message("successful_submission = ")
                 << successful_submission);

    EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
        .WillRepeatedly(Return(true));

    FormData form_data(MakeSimpleFormData());

    std::vector<FormData> observed;
    observed.push_back(form_data);
    manager()->OnPasswordFormsParsed(&driver_, observed);
    manager()->OnPasswordFormsRendered(&driver_, observed);
    task_environment_.RunUntilIdle();

    auto submitted_form_data = form_data;
    test_api(submitted_form_data).field(0).set_value(u"username");
    test_api(submitted_form_data).field(1).set_value(u"password1");

    OnPasswordFormSubmitted(submitted_form_data);
    EXPECT_TRUE(manager()->GetSubmittedManagerForTest());

    std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
    // Simulate submission.
    if (successful_submission) {
      EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
          .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));
      // The form disappeared, so the submission is condered to be successful.
      observed.clear();
    } else {
      EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
    }
    manager()->OnPasswordFormsRendered(&driver_, observed);

    // Multiple calls of OnPasswordFormsRendered should be handled gracefully.
    manager()->OnPasswordFormsRendered(&driver_, observed);
    task_environment_.RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(&client_);
  }
}

// Tests that processing form submissions without navigations works properly
// with the new parsing. For details see scheme 2 in comments before
// |form_managers_| in password_manager.h.
TEST_P(PasswordManagerTest, ProcessingOtherSubmissionTypes) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));

  FormData form_data(MakeSimpleFormData());

  std::vector<FormData> observed;
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  manager()->OnInformAboutUserInput(&driver_, form_data);

  auto submitted_form_data = form_data;
  test_api(submitted_form_data).field(0).set_value(u"username");
  test_api(submitted_form_data).field(1).set_value(u"strong_password");

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));
  manager()->OnDynamicFormSubmission(&driver_,
                                     submitted_form_data.submission_event());
  EXPECT_TRUE(manager()->form_managers().empty());
}

TEST_P(PasswordManagerTest, SubmittedGaiaFormWithoutVisiblePasswordField) {
  // Tests that a submitted GAIA sign-in form which does not contain a visible
  // password field is skipped.
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleGAIAFormData());
  SetDriverOrigin(url::Origin::Create(form_data.url()));
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));

  test_api(form_data).field(0).set_value(u"username");
  test_api(form_data).field(1).set_value(u"password");
  test_api(form_data).field(1).set_is_focusable(false);

  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->OnDynamicFormSubmission(&driver_, form_data.submission_event());
}

TEST_P(PasswordManagerTest, MetricForSchemeOfSuccessfulLogins) {
  for (bool origin_is_secure : {false, true}) {
    SCOPED_TRACE(testing::Message("origin_is_secure = ") << origin_is_secure);
    FormData form_data(MakeSimpleFormData());
    form_data.set_url(
        GURL(origin_is_secure ? "https://example.com" : "http://example.com"));
    SetDriverOrigin(url::Origin::Create(form_data.url()));
    std::vector<FormData> observed = {form_data};
    EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                             url::Origin::Create(form_data.url()),
                             base::optional_ref<const GURL>(form_data.url())))
        .WillRepeatedly(Return(true));
    manager()->OnPasswordFormsParsed(&driver_, observed);
    manager()->OnPasswordFormsRendered(&driver_, observed);
    task_environment_.RunUntilIdle();

    OnPasswordFormSubmitted(form_data);

    std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
    EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
        .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

    observed.clear();
    base::HistogramTester histogram_tester;
    manager()->OnPasswordFormsParsed(&driver_, observed);
    manager()->OnPasswordFormsRendered(&driver_, observed);
    histogram_tester.ExpectUniqueSample(
        "PasswordManager.SuccessfulLoginHappened", origin_is_secure, 1);
  }
}

TEST_P(PasswordManagerTest, ManualFallbackForSavingNewParser) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(false);

  std::vector<FormData> observed;
  PasswordForm form(MakeSimpleForm());
  observed.push_back(form.form_data);
  PasswordForm stored_form = form;
  stored_form.password_value = PasswordString(u"old_password");
  store_->AddLogin(password_manager::FromPasswordForm(stored_form));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // The username of the stored form is the same, there should be update bubble.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, true))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnInformAboutUserInput(&driver_, form.form_data);
  ASSERT_TRUE(form_manager_to_save);
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(), FormMatches(form));

  // The username of the stored form is different, there should be save bubble.
  PasswordForm new_form = form;
  new_form.username_value = u"another_username";
  test_api(new_form.form_data).field(0).set_value(new_form.username_value);
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, false))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnInformAboutUserInput(&driver_, new_form.form_data);
  ASSERT_TRUE(form_manager_to_save);
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              FormMatches(new_form));

  // Hide the manual fallback.
  EXPECT_CALL(client_, HideManualFallbackForSaving());
  manager()->HideManualFallbackForSaving();
}

TEST_P(PasswordManagerTest, NoSavePromptWhenPasswordManagerDisabled) {
  FormData form_data(MakeSimpleFormData());
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(false));
  manager()->OnPasswordFormsParsed(&driver_, {form_data});

  auto submitted_form_data = form_data;
  test_api(submitted_form_data).field(0).set_value(u"username");
  test_api(submitted_form_data).field(1).set_value(u"strong_password");

  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->OnDynamicFormSubmission(&driver_,
                                     submitted_form_data.submission_event());
}

TEST_P(PasswordManagerTest, NoSavePromptForNotPasswordForm) {
  FormData form_data(MakeSimpleFormData());
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form_data.url()),
                           base::optional_ref<const GURL>(form_data.url())))
      .WillRepeatedly(Return(true));
  // Make the form to be credit card form.
  test_api(form_data).field(1).set_autocomplete_attribute("cc-csc");

  manager()->OnPasswordFormsParsed(&driver_, {form_data});

  auto submitted_form_data = form_data;
  test_api(submitted_form_data).field(0).set_value(u"text");
  test_api(submitted_form_data).field(1).set_value(u"1234");

  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->OnDynamicFormSubmission(&driver_,
                                     submitted_form_data.submission_event());
}

// Check that when autofill predictions are received before a form is found then
// server predictions are not ignored and used for filling.
TEST_P(PasswordManagerTest, AutofillPredictionBeforeFormParsed) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(true);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  PasswordForm form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));

  // Server predictions says that this is a sign-in form. Since they have higher
  // priority than autocomplete attributes then the form should be filled.
  manager()->ProcessAutofillPredictions(
      driver_, form.form_data,
      CreateServerPredictions(form.form_data, {{1, FieldType::PASSWORD}}));

  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);

  // Simulate that the form is incorrectly marked as sign-up, which means it can
  // not be filled without server predictions.
  test_api(form.form_data).field(1).set_autocomplete_attribute("new-password");

  manager()->OnPasswordFormsParsed(&driver_, {form.form_data});
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));
}

// Username first flows are not yet available on iOS (crbug.com/1064560).
#if !BUILDFLAG(IS_IOS)
// Check that when autofill predictions for a `SINGLE_USERNAME` field are
// received, a fill password request is sent to the renderer even
// if `OnPasswordFormsParsed` is never called.
TEST_P(PasswordManagerTest,
       AutofillPredictionBeforeFormParsedWithoutAutocompleteAttribute) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(true);

  PasswordForm form(MakeSimpleFormWithOnlyUsernameField());
  store_->AddLogin(password_manager::FromPasswordForm(form));

  manager()->ProcessAutofillPredictions(
      driver_, form.form_data,
      CreateServerPredictions(form.form_data,
                              {{0, FieldType::SINGLE_USERNAME}}));

  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);

  // We do not call `OnPasswordFormsParsed()` (to simulate the renderer) because
  // the renderer does not recognize it as a relevant form, since the field does
  // not have an autocomplete="username" attribute.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));
}

// Check that when autofill predictions for a `SINGLE_USERNAME` field with an
// autocomplete attribute set to "username" are received, no fill password
// request is sent to the renderer until `OnPasswordFormsParsed()` is called,
// since we expect the renderer to see the form and notify `PasswordManager`
// about it.
TEST_P(PasswordManagerTest,
       AutofillPredictionBeforeFormParsedWithAutocompleteAttribute) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(true);

  PasswordForm form(MakeSimpleFormWithOnlyUsernameField());
  store_->AddLogin(password_manager::FromPasswordForm(form));

  // The renderer would detect the autocomplete attribute below.
  test_api(form.form_data).field(0).set_autocomplete_attribute("username");

  // No fill call is sent to the renderer during prediction processing.
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion).Times(0);
  manager()->ProcessAutofillPredictions(
      driver_, form.form_data,
      CreateServerPredictions(form.form_data,
                              {{0, FieldType::SINGLE_USERNAME}}));
  Mock::VerifyAndClearExpectations(&driver_);

  // But once the renderer notifies `PasswordManager` that the forms have been
  // parsed, the fill call is made.
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  manager()->OnPasswordFormsParsed(&driver_, {form.form_data});

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));
}

// Check that an update from a login form to a form with a `SINGLE_USERNAME`
// prediction results in a new fill attempt even if the renderer does not call
// `OnFormsParsed()` after the dynamic update because the username field does
// not have an autocomplete attribute.
TEST_P(PasswordManagerTest,
       DynamicFormUpdateToSingleUsernameFormTriggersFillingFromPredictions) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(true);

  PasswordForm form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));

  // The first time we see the form, it has a password field and is therefore
  // recognized by the renderer (which calls `OnPasswordFormsParsed`).
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  manager()->ProcessAutofillPredictions(
      driver_, form.form_data,
      CreateServerPredictions(form.form_data, {{0, FieldType::USERNAME},
                                               {1, FieldType::PASSWORD}}));
  manager()->OnPasswordFormsParsed(&driver_, {form.form_data});
  task_environment_.RunUntilIdle();
  Mock::VerifyAndClearExpectations(&driver_);

  // Simulate removing the password field. The remaining username field could
  // now be a `SINGLE_USERNAME` field in a "Forgot password?" flow.
  FormData modified_form_data = form.form_data;
  test_api(modified_form_data).Remove(-1);

  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  manager()->ProcessAutofillPredictions(
      driver_, modified_form_data,
      CreateServerPredictions(modified_form_data,
                              {{0, FieldType::SINGLE_USERNAME}}));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));
}
#endif  // !BUIDFLAG(IS_IOS)

// Check that when autofill predictions are received before a form is found then
// server predictions are not ignored and used for filling in case there are
// multiple forms on a page, including forms that have UsernameFirstFlow votes.
TEST_P(PasswordManagerTest, AutofillPredictionBeforeMultipleFormsParsed) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(true);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));

  PasswordForm form1(MakeSimpleFormWithOnlyUsernameField());
  PasswordForm form2(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form2));

  // Server predictions say that this is a sign-in form. Since they have higher
  // priority than autocomplete attributes, the form should be filled.
  manager()->ProcessAutofillPredictions(
      driver_, form1.form_data,
      CreateServerPredictions(form1.form_data,
                              {{0, FieldType::SINGLE_USERNAME}}));
  manager()->ProcessAutofillPredictions(
      driver_, form2.form_data,
      CreateServerPredictions(form2.form_data, {{1, FieldType::PASSWORD}}));

  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion).Times(2);

  // Simulate that the form is incorrectly marked as sign-up, which means it can
  // not be filled without server predictions.
  test_api(form2.form_data).field(1).set_autocomplete_attribute("new-password");
  manager()->OnPasswordFormsParsed(&driver_,
                                   {form1.form_data, form2.form_data});
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));
}

// Checks the following scenario:
// 1. The user is typing in a password form.
// 2. Navigation happens.
// 3. The password disappeared after navigation.
// 4. A save prompt is shown.
TEST_P(PasswordManagerTest, SavingAfterUserTypingAndNavigation) {
  for (bool form_may_be_submitted : {false, true}) {
    SCOPED_TRACE(testing::Message()
                 << "form_may_be_submitted = " << form_may_be_submitted);
    PasswordForm form(MakeSimpleForm());
    EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                             url::Origin::Create(form.url),
                             base::optional_ref<const GURL>(form.url)))
        .WillRepeatedly(Return(true));
    manager()->OnPasswordFormsParsed(&driver_, {form.form_data});
    task_environment_.RunUntilIdle();

    // The user is typing as a result the saving manual fallback is shown.
    std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
    EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, false))
        .WillOnce(MoveArg<0>(&form_manager_to_save));
    manager()->OnInformAboutUserInput(&driver_, form.form_data);
    ASSERT_TRUE(form_manager_to_save);
    EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
                FormMatches(form));

    // Check that a save prompt is shown when there is no password form after
    // the navigation (which suggests that the submission was successful).
    if (form_may_be_submitted) {
      EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
          .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));
    } else {
      EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
    }

    manager()->DidNavigateMainFrame(form_may_be_submitted);
    manager()->OnPasswordFormsRendered(&driver_, {});
    task_environment_.RunUntilIdle();

    EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
                FormMatches(form));
    testing::Mock::VerifyAndClearExpectations(&client_);
  }
}

// Check that when a form is submitted and a PasswordFormManager not present,
// this ends up reported in ProvisionallySaveFailure UMA and UKM.
TEST_P(PasswordManagerTest, ProvisionallySaveFailure) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));
  manager()->OnPasswordFormsParsed(&driver_, {});

  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  auto metrics_recorder =
      std::make_unique<PasswordManagerMetricsRecorder>(1234);
  EXPECT_CALL(client_, GetMetricsRecorder())
      .WillRepeatedly(Return(metrics_recorder.get()));

  FormData unobserved_form_data = MakeSimpleFormData();
  manager()->OnPasswordFormSubmitted(&driver_, unobserved_form_data);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProvisionalSaveFailure2",
      PasswordManagerMetricsRecorder::NO_MATCHING_FORM, 1);
  // Flush the UKM reports.
  EXPECT_CALL(client_, GetMetricsRecorder()).WillRepeatedly(Return(nullptr));
  metrics_recorder.reset();
  CheckMetricHasValue(
      test_ukm_recorder, ukm::builders::PageWithPassword::kEntryName,
      ukm::builders::PageWithPassword::kProvisionalSaveFailureName,
      PasswordManagerMetricsRecorder::NO_MATCHING_FORM);
}

namespace {

// A convenience helper for type conversions.
template <typename T>
std::optional<int64_t> MetricValue(T value) {
  return std::optional<int64_t>(static_cast<int64_t>(value));
}

struct MissingFormManagerTestCase {
  // Description for logging.
  const char* const description = nullptr;
  // Is Chrome allowed to save passwords?
  enum class Saving { Enabled, Disabled } saving = Saving::Enabled;
  // What signal does Chrome have for saving?
  enum class Signal { Automatic, Manual, None } save_signal = Signal::Automatic;
  // All the forms which are parsed at once.
  std::vector<FormData> parsed_forms_data;
  // A list of forms to be processed for saving, one at a time.
  std::vector<FormData> processed_form_data;
  // The expected value of the PageWithPassword::kFormManagerAvailableName
  // metric, or std::nullopt if no value should be logged.
  std::optional<int64_t> expected_metric_value;
};

}  // namespace

// Test that presence of form managers in various situations is appropriately
// reported through UKM.
TEST_P(PasswordManagerTest, ReportMissingFormManager) {
  const FormData form_data = MakeSimpleFormData();
  FormData other_form_data = MakeSimpleFormData();
  other_form_data.set_renderer_id(
      FormRendererId(other_form_data.renderer_id().value() + 1));

  const MissingFormManagerTestCase kTestCases[] = {
      {
          .description =
              "A form is submitted and a PasswordFormManager not present.",
          .save_signal = MissingFormManagerTestCase::Signal::Automatic,
          .parsed_forms_data = {},
          // .parsed_forms is empty, so the processed form below was not
          // observed and has no form manager associated.
          .processed_form_data = {form_data},
          .expected_metric_value =
              MetricValue(PasswordManagerMetricsRecorder::FormManagerAvailable::
                              kMissingProvisionallySave),
      },
      {
          .description = "Manual saving is requested and a "
                         "PasswordFormManager is created.",
          .save_signal = MissingFormManagerTestCase::Signal::Manual,
          .parsed_forms_data = {},
          // .parsed_forms is empty, so the processed form below was not
          // observed and has no form manager associated.
          .processed_form_data = {form_data},
          .expected_metric_value = MetricValue(
              PasswordManagerMetricsRecorder::FormManagerAvailable::kSuccess),
      },
      {
          .description = "Manual saving is successfully requested.",
          .save_signal = MissingFormManagerTestCase::Signal::Manual,
          .parsed_forms_data = {form_data},
          .processed_form_data = {form_data},
          .expected_metric_value = MetricValue(
              PasswordManagerMetricsRecorder::FormManagerAvailable::kSuccess),
      },
      {
          .description =
              "A form is submitted and a PasswordFormManager present.",
          .save_signal = MissingFormManagerTestCase::Signal::Automatic,
          .parsed_forms_data = {form_data},
          .processed_form_data = {form_data},
          .expected_metric_value = MetricValue(
              PasswordManagerMetricsRecorder::FormManagerAvailable::kSuccess),
      },
      {
          .description = "First failure, then success.",
          .save_signal = MissingFormManagerTestCase::Signal::Automatic,
          .parsed_forms_data = {form_data},
          // Processing |other_form| first signals a failure value in the
          // metric, but processing |form| after that should overwrite that with
          // kSuccess.
          .processed_form_data = {other_form_data, form_data},
          .expected_metric_value = MetricValue(
              PasswordManagerMetricsRecorder::FormManagerAvailable::kSuccess),
      },
      {
          .description = "No forms, no report.",
          .save_signal = MissingFormManagerTestCase::Signal::None,
          .parsed_forms_data = {},
          .processed_form_data = {},
          .expected_metric_value = std::nullopt,
      },
      {
          .description = "Not enabled, got report.",
          .saving = MissingFormManagerTestCase::Saving::Disabled,
          .save_signal = MissingFormManagerTestCase::Signal::Automatic,
          .parsed_forms_data = {form_data},
          .processed_form_data = {form_data},
          .expected_metric_value = MetricValue(
              PasswordManagerMetricsRecorder::FormManagerAvailable::kSuccess),
      },
  };

  for (const MissingFormManagerTestCase& test_case : kTestCases) {
    EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
        .WillRepeatedly(Return(test_case.saving ==
                               MissingFormManagerTestCase::Saving::Enabled));

    SCOPED_TRACE(testing::Message() << "test case = " << test_case.description);

    manager()->OnPasswordFormsParsed(&driver_, test_case.parsed_forms_data);
    task_environment_.RunUntilIdle();

    ukm::TestAutoSetUkmRecorder test_ukm_recorder;
    auto metrics_recorder =
        std::make_unique<PasswordManagerMetricsRecorder>(1234);
    EXPECT_CALL(client_, GetMetricsRecorder())
        .WillRepeatedly(Return(metrics_recorder.get()));

    for (const FormData& processed_form_data : test_case.processed_form_data) {
      switch (test_case.save_signal) {
        case MissingFormManagerTestCase::Signal::Automatic:
          manager()->OnPasswordFormSubmitted(&driver_, processed_form_data);
          break;
        case MissingFormManagerTestCase::Signal::Manual:
          manager()->OnInformAboutUserInput(&driver_, processed_form_data);
          break;
        case MissingFormManagerTestCase::Signal::None:
          break;
      }
    }

    // Flush the UKM reports.
    EXPECT_CALL(client_, GetMetricsRecorder()).WillRepeatedly(Return(nullptr));
    metrics_recorder.reset();
    if (test_case.expected_metric_value) {
      CheckMetricHasValue(
          test_ukm_recorder, ukm::builders::PageWithPassword::kEntryName,
          ukm::builders::PageWithPassword::kFormManagerAvailableName,
          test_case.expected_metric_value.value());
    } else {
      EXPECT_FALSE(ukm::TestUkmRecorder::EntryHasMetric(
          GetMetricEntry(test_ukm_recorder,
                         ukm::builders::PageWithPassword::kEntryName),
          ukm::builders::PageWithPassword::kFormManagerAvailableName));
    }
  }
}

// Tests that despite there a form was not seen on a page load, new
// |PasswordFormManager| is created in process of saving.
TEST_P(PasswordManagerTest, CreatePasswordFormManagerOnSaving) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));

  PasswordForm form(MakeSimpleForm());
  manager()->OnPasswordFormsParsed(&driver_, {form.form_data});
  task_environment_.RunUntilIdle();

  // Simulate that JavaScript creates a new form, fills username/password and
  // submits it.
  auto submitted_form = form;
  submitted_form.form_data.set_renderer_id(
      FormRendererId(submitted_form.form_data.renderer_id().value() + 1000));
  submitted_form.username_value = u"username1";
  test_api(submitted_form.form_data)
      .field(0)
      .set_value(submitted_form.username_value);
  submitted_form.password_value = PasswordString(u"password1");
  test_api(submitted_form.form_data)
      .field(1)
      .set_value(submitted_form.password_value.value());

  OnPasswordFormSubmitted(submitted_form.form_data);
  EXPECT_TRUE(manager()->GetSubmittedManagerForTest());
  task_environment_.RunUntilIdle();

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

  // The form disappeared, so the submission is considered to be successful.
  manager()->OnPasswordFormsRendered(&driver_, {});
  ASSERT_TRUE(form_manager_to_save);
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              FormMatches(submitted_form));
}

// Tests that no save prompt from form manager is shown when Credentials
// Management API function store is called.
TEST_P(PasswordManagerTest, NoSavePromptAfterStoreCalled) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));

  FormData form_data(MakeSimpleFormData());
  manager()->OnPasswordFormsParsed(&driver_, {form_data});

  // Simulate that navigator.credentials.store function is called.
  manager()->NotifyStorePasswordCalled();

  OnPasswordFormSubmitted(form_data);
  EXPECT_FALSE(manager()->GetSubmittedManagerForTest());
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);

  manager()->OnPasswordFormsRendered(&driver_, {});
}

// Check that on non-password form, saving and filling fallbacks are available
// but no automatic filling and saving are available.
TEST_P(PasswordManagerTest, FillingAndSavingFallbacksOnNonPasswordForm) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(false);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));

  PasswordForm saved_match(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));
  PasswordForm non_password_form(MakeSimpleForm());
  non_password_form.username_value = u"+1 650 000 000";  // Phone number.
  test_api(non_password_form.form_data)
      .field(0)
      .set_value(non_password_form.username_value);
  non_password_form.password_value =
      PasswordString(u"379 390");  // One time SMS code.
  test_api(non_password_form.form_data)
      .field(1)
      .set_value(non_password_form.password_value.value());
  test_api(non_password_form.form_data)
      .field(1)
      .set_id_attribute(u"one-time-code");
  non_password_form.only_for_fallback = true;

  PasswordFormFillData form_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillRepeatedly(SaveArg<0>(&form_data));

  manager()->OnPasswordFormsParsed(&driver_, {non_password_form.form_data});
  task_environment_.RunUntilIdle();

  // Check that manual filling fallback available.
  EXPECT_EQ(saved_match.username_value,
            form_data.preferred_login.username_value);
  EXPECT_EQ(saved_match.password_value,
            form_data.preferred_login.password_value);
  // Check that no automatic filling available.
  EXPECT_TRUE(form_data.username_element_renderer_id.is_null());
  EXPECT_TRUE(form_data.password_element_renderer_id.is_null());

  // Check that saving fallback is available.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving)
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnInformAboutUserInput(&driver_, non_password_form.form_data);
  ASSERT_TRUE(form_manager_to_save);
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              FormMatches(non_password_form));

  // Check that no automatic save prompt is shown.
  OnPasswordFormSubmitted(non_password_form.form_data);
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsRendered(&driver_, {});
  task_environment_.RunUntilIdle();
}

// Checks that filling and saving fallbacks are available on forms that are
// suspected to be credit card forms by client-side heuristics.
TEST_P(PasswordManagerTest, FillingAndSavingFallbacksOnCreditCardForm) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(false);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));

  PasswordForm saved_match(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));
  PasswordForm credit_card_form(MakeSimpleCreditCardForm());
  credit_card_form.only_for_fallback = true;

  PasswordFormFillData form_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillRepeatedly(SaveArg<0>(&form_data));

  manager()->OnPasswordFormsParsed(&driver_, {credit_card_form.form_data});
  task_environment_.RunUntilIdle();

  // Check that manual filling fallback available.
  EXPECT_EQ(saved_match.username_value,
            form_data.preferred_login.username_value);
  EXPECT_EQ(saved_match.password_value,
            form_data.preferred_login.password_value);
  // Check that no automatic filling available.
  EXPECT_TRUE(form_data.username_element_renderer_id.is_null());
  EXPECT_TRUE(form_data.password_element_renderer_id.is_null());

  // Check that saving fallback is available.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, false))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnInformAboutUserInput(&driver_, credit_card_form.form_data);
  ASSERT_TRUE(form_manager_to_save);
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              FormMatches(credit_card_form));

  // Check that no automatic save prompt is shown.
  OnPasswordFormSubmitted(credit_card_form.form_data);
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsRendered(&driver_, {});
  task_environment_.RunUntilIdle();
}

// Check that on a single field OTP form, update bubble is not shown
// automatically, but is available on manual trigger.
TEST_P(PasswordManagerTest, FillingAndSavingFallbacksOnOtpFormWithoutUsername) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(false);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));

  PasswordForm saved_match(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  // Create form with an OTP field only.
  PasswordForm one_time_code_form;
  one_time_code_form.url = test_form_url_;
  one_time_code_form.only_for_fallback = true;
  one_time_code_form.password_value = PasswordString(u"123456");
  one_time_code_form.password_element = u"one-time-code";
  one_time_code_form.form_data.set_url(one_time_code_form.url);
  FormFieldData field;
  field.set_name_attribute(one_time_code_form.password_element);
  field.set_value(one_time_code_form.password_value.value());
  field.set_form_control_type(autofill::FormControlType::kInputPassword);
  test_api(one_time_code_form.form_data).Append(field);

  PasswordFormFillData form_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillRepeatedly(SaveArg<0>(&form_data));

  manager()->OnPasswordFormsParsed(&driver_, {one_time_code_form.form_data});
  task_environment_.RunUntilIdle();

  // Check that manual filling fallback available.
  EXPECT_EQ(saved_match.username_value,
            form_data.preferred_login.username_value);
  EXPECT_EQ(saved_match.password_value,
            form_data.preferred_login.password_value);
  // Check that no automatic filling available.
  EXPECT_TRUE(form_data.username_element_renderer_id.is_null());
  EXPECT_TRUE(form_data.password_element_renderer_id.is_null());

  // Check that saving fallback is available.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, true))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnInformAboutUserInput(&driver_, one_time_code_form.form_data);
  ASSERT_TRUE(form_manager_to_save);
  PasswordForm expected_pending_form = saved_match;
  // Only password value change is expected.
  expected_pending_form.password_value = one_time_code_form.password_value;
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              FormMatches(expected_pending_form));

  // Check that no automatic save prompt is shown.
  OnPasswordFormSubmitted(one_time_code_form.form_data);
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsRendered(&driver_, {});
  task_environment_.RunUntilIdle();
}

// Check that on non-password form, update bubble is not shown automatically,
// but is available on manual trigger.
TEST_P(PasswordManagerTest, FillingAndSavingFallbacksOnOtpFormWithUsername) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(false);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));

  PasswordForm saved_match(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  PasswordForm one_time_code_form(MakeSimpleForm());
  // Note that the username value was initialized in |MakeSimpleForm| and
  // coincides with the username of the saved match.
  one_time_code_form.only_for_fallback = true;
  one_time_code_form.password_value = PasswordString(u"379 390");
  one_time_code_form.password_element = u"one-time-code";
  test_api(one_time_code_form.form_data)
      .field(1)
      .set_value(one_time_code_form.password_value.value());
  test_api(one_time_code_form.form_data)
      .field(1)
      .set_name_attribute(one_time_code_form.password_element);

  PasswordFormFillData form_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillRepeatedly(SaveArg<0>(&form_data));

  manager()->OnPasswordFormsParsed(&driver_, {one_time_code_form.form_data});
  task_environment_.RunUntilIdle();

  // Check that manual filling fallback available.
  EXPECT_EQ(saved_match.username_value,
            form_data.preferred_login.username_value);
  EXPECT_EQ(saved_match.password_value,
            form_data.preferred_login.password_value);
  // Check that no automatic filling available.
  EXPECT_TRUE(form_data.username_element_renderer_id.is_null());
  EXPECT_TRUE(form_data.password_element_renderer_id.is_null());

  // Check that saving fallback is available.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving(_, false, true))
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  manager()->OnInformAboutUserInput(&driver_, one_time_code_form.form_data);
  ASSERT_TRUE(form_manager_to_save);
  PasswordForm expected_pending_form = saved_match;
  // Only password value change is expected.
  expected_pending_form.password_value = one_time_code_form.password_value;
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              FormMatches(expected_pending_form));

  // Check that no automatic save prompt is shown.
  OnPasswordFormSubmitted(one_time_code_form.form_data);
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsRendered(&driver_, {});
  task_environment_.RunUntilIdle();
}

// Check that on successful login the credentials are checked for leak.
TEST_P(PasswordManagerTest, StartLeakDetection) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));

  const FormData form_data = MakeSimpleFormData();
  std::vector<FormData> observed = {form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));
  auto check_instance = std::make_unique<MockLeakDetectionCheck>();
  EXPECT_CALL(*check_instance,
              Start(Eq(LeakDetectionInitiator::kSignInCheck),
                    AllOf(Field(&PasswordForm::url, Eq(form_data.url())),
                          Field(&PasswordForm::username_value,
                                Eq(form_data.fields()[0].value())),
                          Field(&PasswordForm::password_value,
                                Property(&PasswordString::value,
                                         Eq(form_data.fields()[1].value())))),
                    _));
  EXPECT_CALL(*weak_factory, TryCreateLeakCheck)
      .WillOnce(Return(ByMove(std::move(check_instance))));

  // Now the password manager waits for the navigation to complete.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

// Check that a non-password form with SINGLE_USERNAME prediction is filled.
TEST_P(PasswordManagerTest, FillSingleUsername) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(true);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  const PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  // Create FormData for a form with 1 text field.
  FormData form_data = MakeSingleUsernameFormData();

  PasswordFormFillData fill_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillOnce(SaveArg<0>(&fill_data));
  manager()->ProcessAutofillPredictions(
      driver_, form_data,
      CreateServerPredictions(form_data, {{0, FieldType::SINGLE_USERNAME}}));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));
  EXPECT_EQ(form_data.renderer_id(), fill_data.form_renderer_id);
  EXPECT_EQ(saved_match.username_value,
            fill_data.preferred_login.username_value);
  EXPECT_EQ(form_data.fields()[0].renderer_id(),
            fill_data.username_element_renderer_id);
  EXPECT_EQ(saved_match.password_value,
            fill_data.preferred_login.password_value);
  EXPECT_TRUE(fill_data.password_element_renderer_id.is_null());
}

// Check that a non-password form with SINGLE_USERNAME_FORGOT_PASSWORD
// prediction is filled.
TEST_P(PasswordManagerTest, FillSingleUsernameForgotPassword) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(true);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  const PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  // Create FormData for a form with 1 text field.
  FormData form_data = MakeSingleUsernameFormData();

  PasswordFormFillData fill_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillOnce(SaveArg<0>(&fill_data));
  manager()->ProcessAutofillPredictions(
      driver_, form_data,
      CreateServerPredictions(
          form_data, {{0, FieldType::SINGLE_USERNAME_FORGOT_PASSWORD}}));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));
  EXPECT_EQ(form_data.renderer_id(), fill_data.form_renderer_id);
  EXPECT_EQ(saved_match.username_value,
            fill_data.preferred_login.username_value);
  EXPECT_EQ(form_data.fields()[0].renderer_id(),
            fill_data.username_element_renderer_id);
  EXPECT_EQ(saved_match.password_value,
            fill_data.preferred_login.password_value);
  EXPECT_TRUE(fill_data.password_element_renderer_id.is_null());
}

// Checks that a password form with a clear-text account creation field results
// in marking the password field as eligible for manual password generation.
TEST_P(PasswordManagerTest,
       MarkServerPredictedClearTextPasswordFieldEligibleForGeneration) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(true);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  // Create FormData for a form with 1 text field.
  FormData form_data;
  form_data.set_renderer_id(FormRendererId(1001));
  form_data.set_url(GURL("http://example.com"));

  FormFieldData username_field;
  username_field.set_form_control_type(autofill::FormControlType::kInputText);
  username_field.set_renderer_id(FieldRendererId(10));
  test_api(form_data).Append(username_field);

  FormFieldData password_field;
  password_field.set_form_control_type(autofill::FormControlType::kInputText);
  password_field.set_renderer_id(FieldRendererId(11));
  test_api(form_data).Append(password_field);

  // No automatic generation should be offered on the text field.
  EXPECT_CALL(driver_, FormEligibleForGenerationFound).Times(0);

  PasswordGenerationFrameHelper password_generation_frame_helper =
      PasswordGenerationFrameHelper(&client_, &driver_);
  EXPECT_CALL(driver_, GetPasswordGenerationHelper)
      .WillRepeatedly(Return(&password_generation_frame_helper));
  EXPECT_CALL(driver_, GetLastCommittedURL)
      .WillRepeatedly(ReturnRef(form_data.url()));
  manager()->ProcessAutofillPredictions(
      driver_, form_data,
      CreateServerPredictions(form_data,
                              {{1, FieldType::ACCOUNT_CREATION_PASSWORD}}));
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(password_generation_frame_helper.IsManualGenerationEnabledField(
      password_field.renderer_id()));
}

// Checks that manual generation is available for a text field with password in
// name attribute.
TEST_P(PasswordManagerTest,
       MarkTextFieldWithPasswordInNameAsManualGenerationEnabledField) {
  PasswordFormManager::set_wait_for_server_predictions_for_filling(false);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  // Create FormData for a form with 1 text field.
  FormFieldData password_field;
  password_field.set_form_control_type(autofill::FormControlType::kInputText);
  password_field.set_renderer_id(FieldRendererId(11));
  password_field.set_name_attribute(u"password");
  FormData form_data;
  form_data.set_renderer_id(FormRendererId(1001));
  form_data.set_url(GURL("http://example.com"));
  test_api(form_data).Append(password_field);

  // No automatic generation should be offered on the text field.
  EXPECT_CALL(driver_, FormEligibleForGenerationFound).Times(0);

  PasswordGenerationFrameHelper password_generation_frame_helper =
      PasswordGenerationFrameHelper(&client_, &driver_);
  EXPECT_CALL(driver_, GetPasswordGenerationHelper)
      .WillRepeatedly(Return(&password_generation_frame_helper));
  EXPECT_CALL(driver_, GetLastCommittedURL)
      .WillRepeatedly(ReturnRef(form_data.url()));
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  // Wait for PasswordStore to return no credentials.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(password_generation_frame_helper.IsManualGenerationEnabledField(
      password_field.renderer_id()));
}

// Checks that username is suggested in the save prompt and saved on username
// first flow if SINGLE_USERNAME server prediction is available.
TEST_P(PasswordManagerTest, UsernameFirstFlowSavingWithServerPredictions) {
  PasswordForm saved_form(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_form));

  // Simulate the user typed a previously not saved username in the username
  // form.
  PasswordForm username_form(MakeSimpleFormWithOnlyUsernameField());
  const std::u16string username = u"newusername@gmail.com";
  ASSERT_NE(saved_form.username_value, username);
  EXPECT_CALL(driver_, GetLastCommittedURL)
      .WillRepeatedly(ReturnRef(username_form.url));
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/username,
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);
  task_environment_.RunUntilIdle();

  // Set up a server prediction for the single username field.
  manager()->ProcessAutofillPredictions(
      driver_, username_form.form_data,
      CreateServerPredictions(username_form.form_data,
                              {{0, FieldType::SINGLE_USERNAME}}));
  task_environment_.RunUntilIdle();

  // Simulate that a form which contains only 1 password field is added
  // to the page.
  PasswordForm password_form(MakeSimpleFormWithOnlyPasswordField());
  manager()->OnPasswordFormsParsed(&driver_,
                                   {password_form.form_data} /* observed */);
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(password_form.url),
                           base::optional_ref<const GURL>(password_form.url)))
      .WillRepeatedly(Return(true));

  // Simulate that the user typed a password and submitted the password form.
  const std::u16string password = u"newpassword";
  test_api(password_form.form_data).field(0).set_value(password);
  OnPasswordFormSubmitted(password_form.form_data);

  // Simulate successful submission and expect a save prompt.
  std::unique_ptr<PasswordFormManagerForUI> form_manager;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager, false));
  manager()->OnPasswordFormsRendered(&driver_, {} /* observed */);
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(form_manager);

  // Simulate accepting the prompt and expect saving the new credential.
  form_manager->Save();
  task_environment_.RunUntilIdle();

  password_form.username_value = username;
  password_form.password_value = PasswordString(std::u16string(password));
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(password_form.signon_realm,
                               UnorderedElementsAre(FormMatches(password_form),
                                                    FormMatches(saved_form)))));
}

// Tests complex case of UFF on sign-up form that also has intermediary fields.
// This test asserts that if there are server predictions for single username
// field and no username server prediction inside the password form, username is
// overwritten.
TEST_P(PasswordManagerTest, UsernameFirstFlowSignUpFormWithIntermediaryFields) {
  // Simulate the user typed a previously not saved username in the username
  // form.
  PasswordForm username_form(MakeSimpleFormWithOnlyUsernameField());
  const std::u16string single_username = u"newusername@gmail.com";
  EXPECT_CALL(driver_, GetLastCommittedURL())
      .WillRepeatedly(ReturnRef(username_form.url));
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/single_username,
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  PasswordForm intermediary_form(
      MakeSimpleFormWithIntermediaryFieldInUsernameFirstFlow());
  // User enters OTP.
  manager()->OnUserModifiedNonPasswordField(
      &driver_, intermediary_form.form_data.fields()[0].renderer_id(),
      /*value=*/intermediary_form.form_data.fields()[0].value(),
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/true);

  // Simulate a password form which contains no username, but other text fields.
  PasswordForm password_form(MakeSignUpFormWithoutUsername());
  manager()->OnPasswordFormsParsed(&driver_, {password_form.form_data});

  // Set up a server prediction for the single username field and password form.
  manager()->ProcessAutofillPredictions(
      driver_, username_form.form_data,
      CreateServerPredictions(username_form.form_data,
                              {{0, FieldType::SINGLE_USERNAME}}));
  manager()->ProcessAutofillPredictions(
      driver_, password_form.form_data,
      CreateServerPredictions(password_form.form_data,
                              {{0, FieldType::NAME_FIRST},
                               {1, FieldType::NAME_LAST},
                               {2, FieldType::NEW_PASSWORD}}));

  manager()->OnUserModifiedNonPasswordField(
      &driver_, password_form.form_data.fields()[0].renderer_id(),
      /*value=*/password_form.form_data.fields()[0].value(),
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  manager()->OnUserModifiedNonPasswordField(
      &driver_, password_form.form_data.fields()[1].renderer_id(),
      /*value=*/password_form.form_data.fields()[1].value(),
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(password_form.url),
                           base::optional_ref<const GURL>(password_form.url)))
      .WillRepeatedly(Return(true));

  // Simulate that the user typed a password and submitted the password form.
  manager()->OnInformAboutUserInput(&driver_, password_form.form_data);

  OnPasswordFormSubmitted(password_form.form_data);

  // Simulate successful submission and expect a save prompt.
  std::unique_ptr<PasswordFormManagerForUI> form_manager;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager, false));
  manager()->OnPasswordFormsRendered(&driver_, /*visible_forms_data=*/{});
  ASSERT_TRUE(form_manager);

  // Simulate accepting the prompt and expect saving the new credential.
  form_manager->Save();
  task_environment_.RunUntilIdle();

  // Possible usernames are cleared after successful login.
  EXPECT_THAT(manager()->possible_usernames(), IsEmpty());

  PasswordForm expected_form(password_form);
  expected_form.username_value = single_username;
  expected_form.username_element = u"";
  expected_form.username_element_renderer_id = FieldRendererId(0);
  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(password_form.signon_realm,
                       UnorderedElementsAre(FormMatches(expected_form)))));
}

// Tests complex case of UFF on sign-in form that also has intermediary fields.
// This test asserts that possible username with server prediction is
// prioritized, even if there is more recently user typed possible username
// candidate that is without server prediction.
TEST_P(PasswordManagerTest, UsernameFirstFlowSignInFormWithIntermediaryFields) {
  // Simulate the user typed a previously not saved username in the username
  // form.
  PasswordForm username_form(MakeSimpleFormWithOnlyUsernameField());
  const std::u16string single_username = u"newusername@gmail.com";
  EXPECT_CALL(driver_, GetLastCommittedURL())
      .WillRepeatedly(ReturnRef(username_form.url));
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/single_username,
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  PasswordForm intermediary_form(
      MakeSimpleFormWithIntermediaryFieldInUsernameFirstFlow());
  // User enters OTP.
  manager()->OnUserModifiedNonPasswordField(
      &driver_, intermediary_form.form_data.fields()[0].renderer_id(),
      /*value=*/intermediary_form.form_data.fields()[0].value(),
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/true);

  // Simulate a password form which contains no username, but other text fields.
  PasswordForm password_form(MakeSimpleFormWithOnlyPasswordField());
  manager()->OnPasswordFormsParsed(&driver_, {password_form.form_data});

  // Set up a server prediction for the single username field and password form.
  manager()->ProcessAutofillPredictions(
      driver_, username_form.form_data,
      CreateServerPredictions(username_form.form_data,
                              {{0, FieldType::SINGLE_USERNAME}}));

  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(password_form.url),
                           base::optional_ref<const GURL>(password_form.url)))
      .WillRepeatedly(Return(true));

  // Simulate that the user typed a password and submitted the password form.
  manager()->OnInformAboutUserInput(&driver_, password_form.form_data);

  OnPasswordFormSubmitted(password_form.form_data);

  // Simulate successful submission and expect a save prompt.
  std::unique_ptr<PasswordFormManagerForUI> form_manager;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager, false));
  manager()->OnPasswordFormsRendered(&driver_, /*visible_forms_data=*/{});
  ASSERT_TRUE(form_manager);

  // Simulate accepting the prompt and expect saving the new credential.
  form_manager->Save();
  task_environment_.RunUntilIdle();
  // Possible usernames are cleared after successful login.
  EXPECT_THAT(manager()->possible_usernames(), IsEmpty());

  PasswordForm expected_form(password_form);
  expected_form.username_value = single_username;
  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(password_form.signon_realm,
                       UnorderedElementsAre(FormMatches(expected_form)))));
}

// Checks that a server predicted single username outside of the form is
// suggested as a username in "save password" prompt, even though there are text
// fields in the password form.
TEST_P(PasswordManagerTest, UsernameFirstFlowSavingOnPasswordFormWithCaptcha) {
  // Simulate the user typed a previously not saved username in the username
  // form.
  PasswordForm username_form(MakeSimpleFormWithOnlyUsernameField());
  const std::u16string single_username = u"newusername@gmail.com";
  EXPECT_CALL(driver_, GetLastCommittedURL())
      .WillRepeatedly(ReturnRef(username_form.url));
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/single_username,
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  // Set up a server prediction for the single username field.
  manager()->ProcessAutofillPredictions(
      driver_, username_form.form_data,
      CreateServerPredictions(username_form.form_data,
                              {{0, FieldType::SINGLE_USERNAME}}));

  // Simulate a password form which contains no username, but other text field
  // that can't be parsed as a username.
  PasswordForm password_form(MakeSimpleFormWithPasswordAndCaptchaFields());
  manager()->OnPasswordFormsParsed(&driver_, {password_form.form_data});
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(password_form.url),
                           base::optional_ref<const GURL>(password_form.url)))
      .WillRepeatedly(Return(true));

  // Simulate that the user typed a password and submitted the password form.
  manager()->OnInformAboutUserInput(&driver_, password_form.form_data);

  // User enters CAPTCHA.
  manager()->OnUserModifiedNonPasswordField(
      &driver_, password_form.form_data.fields()[1].renderer_id(),
      /*value=*/password_form.form_data.fields()[1].value(),
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  manager()->OnInformAboutUserInput(&driver_, password_form.form_data);
  OnPasswordFormSubmitted(password_form.form_data);

  // Simulate successful submission and expect a save prompt.
  std::unique_ptr<PasswordFormManagerForUI> form_manager;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager, false));
  manager()->OnPasswordFormsRendered(&driver_, {});
  ASSERT_TRUE(form_manager);

  // Simulate accepting the prompt and expect saving the new credential.
  form_manager->Save();
  task_environment_.RunUntilIdle();

  EXPECT_THAT(password_form.username_value, IsEmpty());
  PasswordForm expected_form(password_form);
  expected_form.username_value = single_username;
  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(expected_form.signon_realm,
                       UnorderedElementsAre(FormMatches(expected_form)))));
}

// This test simulates user journey of single username form, followed by OTP
// form, and then sign-up form (without a username field). The single username
// form has `SINGLE_USERNAME` server override and sign-up form has `USERNAME`
// server prediction inside the form. Tests that `SINGLE_USERNAME` value will be
// picked as a username, even if there is a username server prediction in
// sign-up form.
TEST_P(PasswordManagerTest,
       UsernameFirstFlowSavingSignUpFormWithServerOverride) {
  // Simulate the user typed a previously not saved username in the username
  // form.
  PasswordForm username_form(MakeSimpleFormWithOnlyUsernameField());
  const std::u16string single_username = u"newusername@gmail.com";
  EXPECT_CALL(driver_, GetLastCommittedURL())
      .WillRepeatedly(ReturnRef(username_form.url));
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/single_username,
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  PasswordForm intermediary_form(
      MakeSimpleFormWithIntermediaryFieldInUsernameFirstFlow());
  // User enters OTP.
  manager()->OnUserModifiedNonPasswordField(
      &driver_, intermediary_form.form_data.fields()[0].renderer_id(),
      /*value=*/intermediary_form.form_data.fields()[0].value(),
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/true);

  // Simulate that a password form which contains no username, but other text
  // field, that can be parsed as username.
  PasswordForm signup_form(MakeSignUpFormWithoutUsername());

  manager()->OnPasswordFormsParsed(&driver_, {signup_form.form_data});
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(signup_form.url),
                           base::optional_ref<const GURL>(signup_form.url)))
      .WillRepeatedly(Return(true));

  // Set up a override prediction for the single username field.
  manager()->ProcessAutofillPredictions(
      driver_, username_form.form_data,
      CreateServerPredictions(username_form.form_data,
                              {{0, FieldType::SINGLE_USERNAME}},
                              /*is_override=*/true));

  manager()->ProcessAutofillPredictions(
      driver_, signup_form.form_data,
      CreateServerPredictions(
          signup_form.form_data,
          {{1, FieldType::USERNAME}, {2, FieldType::NEW_PASSWORD}}));

  task_environment_.RunUntilIdle();

  // Simulate user modifying the text fields inside password form.
  manager()->OnUserModifiedNonPasswordField(
      &driver_, signup_form.form_data.fields()[0].renderer_id(),
      /*value=*/signup_form.form_data.fields()[0].value(),
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);
  manager()->OnUserModifiedNonPasswordField(
      &driver_, signup_form.form_data.fields()[1].renderer_id(),
      /*value=*/signup_form.form_data.fields()[1].value(),
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  OnPasswordFormSubmitted(signup_form.form_data);

  // Simulate successful submission and expect a save prompt.
  std::unique_ptr<PasswordFormManagerForUI> form_manager;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager, false));
  manager()->OnPasswordFormsRendered(&driver_, /*visible_forms_data=*/{});
  ASSERT_TRUE(form_manager);

  // Simulate accepting the prompt and expect saving the new credential.
  form_manager->Save();
  task_environment_.RunUntilIdle();

  PasswordForm expected_form(signup_form);
  expected_form.username_value = single_username;
  expected_form.username_element.clear();
  expected_form.username_element_renderer_id = FieldRendererId();
  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(expected_form.signon_realm,
                       UnorderedElementsAre(FormMatches(expected_form)))));
}

// This test simulates the user journey consisting of single username form that
// user typed in a long time ago, followed by sign-in form (without a username
// field). Checks that for the simulated user journey password manager will not
// show username in save password prompt.
TEST_P(PasswordManagerTest,
       UsernameFirstFlowSavingSignInFormWithStaleServerOverride) {
  // Simulate that user typed into a text field outside of the password form.
  PasswordForm stale_username_form(MakeSimpleFormWithOnlyUsernameField());
  const std::u16string stale_single_username = u"stale_single_username";
  EXPECT_CALL(driver_, GetLastCommittedURL())
      .WillRepeatedly(ReturnRef(stale_username_form.url));
  manager()->OnUserModifiedNonPasswordField(
      &driver_, stale_username_form.form_data.fields()[0].renderer_id(),
      /*value=*/stale_single_username,
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  // Make single username form stale by fast forwarding time.
  task_environment_.FastForwardBy(kSingleUsernameTimeToLive + base::Seconds(5));
  EXPECT_TRUE(manager()->possible_usernames().begin()->second.IsStale());

  // Simulate that a password form which contains no username, but other text
  // field, that can be parsed as username.
  PasswordForm signin_form(MakeSimpleFormWithOnlyPasswordField());

  manager()->OnPasswordFormsParsed(&driver_, {signin_form.form_data});
  manager()->OnPasswordFormsRendered(&driver_, {signin_form.form_data});
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(signin_form.url),
                           base::optional_ref<const GURL>(signin_form.url)))
      .WillRepeatedly(Return(true));

  // Set up an override prediction for the stale single username field.
  manager()->ProcessAutofillPredictions(
      driver_, stale_username_form.form_data,
      CreateServerPredictions(stale_username_form.form_data,
                              {{0, FieldType::SINGLE_USERNAME}},
                              /*is_override=*/true));

  // Simulate successful submission and expect a save prompt.
  task_environment_.RunUntilIdle();
  OnPasswordFormSubmitted(signin_form.form_data);
  std::unique_ptr<PasswordFormManagerForUI> form_manager;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager, false));
  manager()->OnPasswordFormsRendered(&driver_, /*visible_forms_data=*/{});
  ASSERT_TRUE(form_manager);

  // Simulate accepting the prompt and expect saving the new credential.
  form_manager->Save();
  task_environment_.RunUntilIdle();

  PasswordForm expected_form(signin_form);
  EXPECT_THAT(expected_form.username_value, IsEmpty());
  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(expected_form.signon_realm,
                       UnorderedElementsAre(FormMatches(expected_form)))));
}

// Tests complex case of UFF on sign-in form that also has intermediary fields.
// This test asserts that possible username with autocomplete="username" is
// prioritized, even if there is more recently user typed possible username
// candidate that is without server prediction.
TEST_P(PasswordManagerTest,
       UsernameFirstFlowWithIntermediaryFieldsAndAutocomplete) {
  // Simulate the user typed a previously not saved username in the username
  // form.
  PasswordForm username_form(MakeSimpleFormWithOnlyUsernameField());
  const std::u16string single_username = u"newusername@gmail.com";
  EXPECT_CALL(driver_, GetLastCommittedURL())
      .WillRepeatedly(ReturnRef(username_form.url));
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/single_username,
      /*autocomplete_attribute_has_username=*/true,
      /*is_likely_otp=*/false);

  // Form with text field and password field.
  FormData search_bar(MakeSearchBarFormData());
  // User enters something to search bar.
  manager()->OnUserModifiedNonPasswordField(
      &driver_, search_bar.fields()[0].renderer_id(),
      /*value=*/search_bar.fields()[0].value(),
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  // Simulate a password form which contains no username, but other text fields.
  PasswordForm password_form(MakeSimpleFormWithOnlyPasswordField());
  manager()->OnPasswordFormsParsed(&driver_, {password_form.form_data});
  manager()->OnPasswordFormsRendered(
      &driver_, /*visible_forms_data=*/{password_form.form_data});

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(password_form.url),
                           base::optional_ref<const GURL>(password_form.url)))
      .WillRepeatedly(Return(true));

  // Simulate that the user typed a password and submitted the password form.
  manager()->OnInformAboutUserInput(&driver_, password_form.form_data);

  // Simulate successful submission and expect a save prompt.
  task_environment_.RunUntilIdle();
  OnPasswordFormSubmitted(password_form.form_data);
  std::unique_ptr<PasswordFormManagerForUI> form_manager;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager, false));
  manager()->OnPasswordFormsRendered(&driver_, /*visible_forms_data=*/{});
  ASSERT_TRUE(form_manager);

  // Simulate accepting the prompt and expect saving the new credential.
  form_manager->Save();
  task_environment_.RunUntilIdle();

  // Possible usernames are cleared after successful login.
  EXPECT_THAT(manager()->possible_usernames(), IsEmpty());

  PasswordForm expected_form(password_form);
  expected_form.username_value = single_username;
  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      ElementsAre(Pair(password_form.signon_realm,
                       UnorderedElementsAre(FormMatches(expected_form)))));
}

// Checks that possible single username value is not suggested in the save
// prompt if SINGLE_USERNAME server prediction is not available.
TEST_P(PasswordManagerTest, UsernameFirstFlowSavingWithoutServerPredictions) {
  PasswordForm saved_form(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_form));

  // Simulate the user typed a previously not saved username in username form.
  PasswordForm username_form(MakeSimpleFormWithOnlyUsernameField());
  const std::u16string username = u"newusername@gmail.com";
  ASSERT_TRUE(saved_form.username_value != username);
  EXPECT_CALL(driver_, GetLastCommittedURL)
      .WillRepeatedly(ReturnRef(username_form.url));
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/username,
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  // Simulate that a form which contains only 1 field which is password is added
  // to the page.
  PasswordForm password_form(MakeSimpleFormWithOnlyPasswordField());
  manager()->OnPasswordFormsParsed(&driver_,
                                   {password_form.form_data} /* observed */);
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(password_form.url),
                           base::optional_ref<const GURL>(password_form.url)))
      .WillRepeatedly(Return(true));

  // Simulate that the user typed previously not saved password and submitted
  // the password form.
  const std::u16string password = u"newpassword";
  ASSERT_TRUE(saved_form.password_value != password);
  test_api(password_form.form_data).field(0).set_value(password);
  OnPasswordFormSubmitted(password_form.form_data);

  // Simulate successful submission and expect a prompt.
  std::unique_ptr<PasswordFormManagerForUI> form_manager;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager, false));
  manager()->OnPasswordFormsRendered(&driver_, {} /* observed */);
  ASSERT_TRUE(form_manager);

  // Simulate accepting the prompt and expect updating the credential (without
  // a server prediction, the single |username| is ignored, so the new password
  // is associated with the old username).
  form_manager->Save();
  task_environment_.RunUntilIdle();

  saved_form.password_value = PasswordString(std::u16string(password));
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(saved_form.signon_realm,
                               ElementsAre(FormMatches(saved_form)))));
}

// Tests that LRU cache entries storing username candidates outside of the
// password form are not cleared up after user keystroke.
TEST_P(PasswordManagerTest, UsernameFirstFlowKeepServerPredictions) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(test_form_url_),
                           base::optional_ref<const GURL>(test_form_url_)))
      .WillRepeatedly(Return(true));

  // Simulate the user typed in a username form.
  PasswordForm username_form(MakeSimpleFormWithOnlyUsernameField());
  std::u16string username = u"newusername@gmail.com";
  EXPECT_CALL(driver_, GetLastCommittedURL)
      .WillRepeatedly(ReturnRef(username_form.url));
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/username,
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);
  // Received server prediction.
  manager()->ProcessAutofillPredictions(
      driver_, username_form.form_data,
      CreateServerPredictions(username_form.form_data,
                              {{0, FieldType::SINGLE_USERNAME}},
                              /*is_override=*/false));

  // User modifies the string further.
  username = u"newusername+spam@gmail.com";
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/username,
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);

  // Check that server predictions are written to the candidate and kept.
  ASSERT_FALSE(manager()->possible_usernames().empty());
  EXPECT_TRUE(manager()
                  ->possible_usernames()
                  .begin()
                  ->second.HasSingleUsernameServerPrediction());
}

// Tests submitting an OTP password form after a single username form.
// `OnLoginSuccessful` doesn't get called, so `possible_usernames_` are not
// cleared, and the potential single username value is proposed in the manual
// fallback for saving.
TEST_P(PasswordManagerTest, UsernameFirstFlowOTPPasswordForm) {
  // Simulate the user typed a previously not saved username in username form.
  PasswordForm username_form(MakeSimpleFormWithOnlyUsernameField());
  const std::u16string kUsername = u"newusername@gmail.com";
  EXPECT_CALL(driver_, GetLastCommittedURL)
      .WillRepeatedly(ReturnRef(username_form.url));
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/kUsername,
      /*autocomplete_attribute_has_username=*/false,
      /*is_likely_otp=*/false);
  // Set up a server prediction for the single username field.
  manager()->ProcessAutofillPredictions(
      driver_, username_form.form_data,
      CreateServerPredictions(username_form.form_data,
                              {{0, FieldType::SINGLE_USERNAME}}));

  PasswordForm otp_form = MakeSimpleFormWithOnlyPasswordField();
  otp_form.password_element = u"one-time-code";
  otp_form.only_for_fallback = true;
  test_api(otp_form.form_data).field(0).set_name(otp_form.password_element);
  test_api(otp_form.form_data)
      .field(0)
      .set_name_attribute(otp_form.password_element);

  manager()->OnPasswordFormsParsed(&driver_, {otp_form.form_data});
  manager()->OnPasswordFormsRendered(&driver_, {otp_form.form_data});
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(otp_form.url),
                           base::optional_ref<const GURL>(otp_form.url)))
      .WillRepeatedly(Return(true));

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, ShowManualFallbackForSaving)
      .WillOnce(MoveArg<0>(&form_manager_to_save));
  task_environment_.RunUntilIdle();
  manager()->OnInformAboutUserInput(&driver_, otp_form.form_data);
  ASSERT_TRUE(form_manager_to_save);

  // Username and password are still available for saving in case of a manual
  // fallback. Currently, we don't have excellent confidence in OTP detection.
  PasswordForm expected_pending_form(otp_form);
  expected_pending_form.username_value = kUsername;
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              FormMatches(expected_pending_form));

  // Simulate that the user submitted the password form.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  OnPasswordFormSubmitted(otp_form.form_data);
  manager()->OnPasswordFormsRendered(&driver_, /*visible_forms_data=*/{});
  // Possible usernames are not cleared after OTP form submission.
  EXPECT_THAT(
      manager()->possible_usernames(),
      ElementsAre(Pair(PossibleUsernameFieldIdentifier(
                           driver_.GetId(),
                           username_form.form_data.fields()[0].renderer_id()),
                       _)));
}

TEST_P(PasswordManagerTest, FormSubmittedOnPrimaryMainFrame) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  FormData form_data(MakeSimpleFormData());

  // Submit |form| on a main frame.
  manager()->OnPasswordFormsParsed(&driver_, {form_data} /* observed */);
  manager()->OnPasswordFormSubmitted(&driver_, form_data);
  task_environment_.RunUntilIdle();

  // Simulate finish loading of some iframe.
  MockPasswordManagerDriver iframe_driver;
  EXPECT_CALL(iframe_driver, IsInPrimaryMainFrame())
      .WillRepeatedly(Return(false));
  EXPECT_CALL(iframe_driver, GetId()).WillRepeatedly(Return(DriverId(123)));
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->OnPasswordFormsRendered(&iframe_driver, {} /* observed */);
  task_environment_.RunUntilIdle();
  Mock::VerifyAndClearExpectations(&client_);

  // Simulate finish loading of some iframe. Check that the prompt is shown.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  manager()->OnPasswordFormsRendered(&driver_, {} /* observed */);
}

TEST_P(PasswordManagerTest, FormSubmittedOnIFrame) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  FormData form_data(MakeSimpleFormData());

  // Submit |form| on an iframe.
  MockPasswordManagerDriver iframe_driver;
  iframe_driver.set_origin(url::Origin::Create(form_data.url()));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, GetId()).WillByDefault(Return(DriverId(123)));
  manager()->OnPasswordFormsParsed(&iframe_driver, {form_data});
  manager()->OnPasswordFormSubmitted(&iframe_driver, form_data);
  task_environment_.RunUntilIdle();

  // Simulate finish loading of another iframe.
  MockPasswordManagerDriver another_iframe_driver;
  another_iframe_driver.set_origin(url::Origin::Create(form_data.url()));
  EXPECT_CALL(another_iframe_driver, IsInPrimaryMainFrame())
      .WillRepeatedly(Return(false));
  EXPECT_CALL(another_iframe_driver, GetId())
      .WillRepeatedly(Return(DriverId(456)));
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->OnPasswordFormsRendered(&another_iframe_driver, {} /* observed */);
  task_environment_.RunUntilIdle();
  Mock::VerifyAndClearExpectations(&client_);

  // Simulate finish loading of the submitted form iframe. Check that the prompt
  // is shown.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword);
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  manager()->OnPasswordFormsRendered(&iframe_driver, {} /* observed */);
  task_environment_.RunUntilIdle();
}

TEST_P(PasswordManagerTest, FormSubmittedOnIFramePrimaryMainFrameLoaded) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  FormData form_data(MakeSimpleFormData());

  // Simulate a form submission on an iframe.
  MockPasswordManagerDriver iframe_driver;
  iframe_driver.set_origin(url::Origin::Create(form_data.url()));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, GetId()).WillByDefault(Return(DriverId(123)));
  manager()->OnPasswordFormsParsed(&iframe_driver, {form_data});
  manager()->OnPasswordFormSubmitted(&iframe_driver, form_data);
  task_environment_.RunUntilIdle();

  // Simulate finish loading of the main frame. Check that the prompt is shown.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword);
  manager()->OnPasswordFormsRendered(&driver_, {} /* observed */);
}

TEST_P(PasswordManagerTest, GenerationOnChangedForm) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));

  // Create FormdData for a form with 1 password field and process it.
  FormData form_data;
  form_data.set_renderer_id(FormRendererId());
  form_data.set_url(GURL("http://www.testwebsite.com"));

  FormFieldData old_password_field;
  old_password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  old_password_field.set_renderer_id(FieldRendererId(0));
  old_password_field.set_name(u"oldpass");
  test_api(form_data).Append(old_password_field);

  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  // Form changes: new and confirmation password fields are added by the
  // website's scripts.
  FormFieldData new_password_field;
  new_password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  new_password_field.set_renderer_id(FieldRendererId(1));
  new_password_field.set_name(u"newpass");
  test_api(form_data).Append(new_password_field);

  FormFieldData confirm_password_field;
  confirm_password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  confirm_password_field.set_renderer_id(FieldRendererId(2));
  confirm_password_field.set_name(u"confpass");
  test_api(form_data).Append(confirm_password_field);

  // Server predictions may arrive before the form is parsed by PasswordManager.
  manager()->ProcessAutofillPredictions(
      driver_, form_data,
      CreateServerPredictions(form_data,
                              {{1, FieldType::ACCOUNT_CREATION_PASSWORD},
                               {2, FieldType::CONFIRMATION_PASSWORD}}));

  autofill::PasswordFormGenerationData form_generation_data;
  EXPECT_CALL(driver_, FormEligibleForGenerationFound)
      .WillOnce(SaveArg<0>(&form_generation_data));
  // The change is discovered by PasswordManager.
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();
  EXPECT_EQ(new_password_field.renderer_id(),
            form_generation_data.new_password_renderer_id);
}

TEST_P(PasswordManagerTest, SubmissionDetectedOnClearedForm) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  // Create FormData for a form with 3 password fields and process it.
  FormData form_data;
  form_data.set_renderer_id(FormRendererId(1));
  form_data.set_url(test_form_url_);

  FormFieldData old_password_field;
  old_password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  old_password_field.set_renderer_id(FieldRendererId(2));
  old_password_field.set_name(u"oldpass");
  old_password_field.set_value(u"oldpass");
  test_api(form_data).Append(old_password_field);

  FormFieldData new_password_field;
  new_password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  new_password_field.set_renderer_id(FieldRendererId(3));
  new_password_field.set_name(u"newpass");
  new_password_field.set_autocomplete_attribute("new-password");
  test_api(form_data).Append(new_password_field);

  FormFieldData confirm_password_field;
  confirm_password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  confirm_password_field.set_renderer_id(FieldRendererId(4));
  confirm_password_field.set_name(u"confpass");
  test_api(form_data).Append(confirm_password_field);

  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(manager()->form_managers().front());
  const VotesUploader* votes_uploader =
      manager()->form_managers().front()->votes_uploader();
  ASSERT_TRUE(votes_uploader);

  test_api(form_data).field(0).set_value(u"oldpass");
  test_api(form_data).field(1).set_value(u"newpass");
  test_api(form_data).field(2).set_value(u"newpass");

  manager()->OnInformAboutUserInput(&driver_, form_data);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));
  manager()->OnPasswordFormCleared(&driver_, form_data);

  // Check that suggested username was properly recorded in VotesUploader.
  EXPECT_EQ(saved_match.username_value, votes_uploader->suggested_username());
}

TEST_P(PasswordManagerTest,
       SubmissionDetectedOnClearedForm_OnlySavingFallback) {
  base::test::ScopedFeatureList feature_list;
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  // Create FormData for a form with 1 password field and process it.
  FormData form_data;
  form_data.set_renderer_id(FormRendererId(0));
  form_data.set_url(test_form_url_);

  FormFieldData password_field;
  password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  password_field.set_renderer_id(FieldRendererId(1));
  password_field.set_name(u"one-time-code");
  password_field.set_value(u"123456");
  test_api(form_data).Append(password_field);

  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(manager()->form_managers().front());

  manager()->OnInformAboutUserInput(&driver_, form_data);

  // Don't expect an automatic prompt. Only the manual fallback for saving is
  // available.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->OnPasswordFormCleared(&driver_, form_data);
}

#if !BUILDFLAG(IS_IOS)
// Expect no automatic save prompt when user fills grouped match credentials.
TEST_P(PasswordManagerTest, NoAutomaticPromptOnGroupedMatchSave) {
  PasswordForm saved_match(MakeSavedForm());
  saved_match.signon_realm = "https://affiliated.example.com/";
  saved_match.url = GURL(saved_match.signon_realm);
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  PasswordForm password_form(MakeSimpleForm());
  test_api(password_form.form_data)
      .field(0)
      .set_value(saved_match.username_value);
  test_api(password_form.form_data)
      .field(1)
      .set_value(saved_match.password_value.value());

  // `saved_match` credential will be considered as a grouped match.
  SetAffiliatedAndGroupedRealms(
      PasswordFormDigest(password_form),
      /*affiliated_realms=*/{password_form.signon_realm},
      /*grouped_realms=*/{saved_match.signon_realm, password_form.signon_realm},
      /*repeatedly=*/true);

  manager()->OnPasswordFormsParsed(&driver_, {password_form.form_data});
  manager()->OnPasswordFormsRendered(&driver_, {password_form.form_data});
  // Load the credentials from `PasswordStore`.
  task_environment_.RunUntilIdle();

  // After user input `password_form` becomes available for submission from
  // `PasswordManager` perspective.
  manager()->OnInformAboutUserInput(&driver_, password_form.form_data);

  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);

  // Form is submitted and credentials are added to `PasswordStore`.
  manager()->OnPasswordFormsRendered(&driver_, {});
  // Wait for `PasswordStore` to get updated.
  task_environment_.RunUntilIdle();

  EXPECT_THAT(
      GetAllLoginsSync(store_.get()),
      UnorderedElementsAre(
          Pair(saved_match.signon_realm, ElementsAre(FormMatches(saved_match))),
          Pair(password_form.signon_realm,
               ElementsAre(FormMatches(password_form)))));
}
#endif  // !BUILDFLAG(IS_IOS)

// Similar test as above with fields that have empty names.
TEST_P(PasswordManagerTest, SubmissionDetectedOnClearedNamelessForm) {
  constexpr char16_t kEmptyName[] = u"";
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  FormData form_data;
  form_data.set_renderer_id(FormRendererId(1));
  form_data.set_url(test_form_url_);

  FormFieldData old_password_field;
  old_password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  old_password_field.set_renderer_id(FieldRendererId(2));
  old_password_field.set_name(kEmptyName);
  old_password_field.set_value(u"oldpass");
  test_api(form_data).Append(old_password_field);

  FormFieldData new_password_field;
  new_password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  new_password_field.set_renderer_id(FieldRendererId(3));
  new_password_field.set_name(kEmptyName);
  new_password_field.set_autocomplete_attribute("new-password");
  test_api(form_data).Append(new_password_field);

  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  task_environment_.RunUntilIdle();

  test_api(form_data).field(0).set_value(u"oldpass");
  test_api(form_data).field(1).set_value(u"newpass");

  manager()->OnInformAboutUserInput(&driver_, form_data);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
      .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));
  manager()->OnPasswordFormCleared(&driver_, form_data);
}

TEST_P(PasswordManagerTest, SubmissionDetectedOnClearedFormlessFields) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  for (bool new_password_field_was_cleared : {true, false}) {
    SCOPED_TRACE(testing::Message("#new password field was cleared = ")
                 << new_password_field_was_cleared);

    // Create FormData for a form with 1 password field and process it.
    FormData form_data;
    form_data.set_renderer_id(FormRendererId(0));
    form_data.set_url(test_form_url_);

    FormFieldData old_password_field;
    old_password_field.set_form_control_type(
        autofill::FormControlType::kInputPassword);
    old_password_field.set_renderer_id(FieldRendererId(1));
    old_password_field.set_name(u"oldpass");
    old_password_field.set_value(u"oldpass");
    test_api(form_data).Append(old_password_field);

    FormFieldData new_password_field;
    new_password_field.set_form_control_type(
        autofill::FormControlType::kInputPassword);
    new_password_field.set_renderer_id(FieldRendererId(2));
    new_password_field.set_name(u"newpass");
    new_password_field.set_autocomplete_attribute("new-password");
    test_api(form_data).Append(new_password_field);

    FormFieldData confirm_password_field;
    confirm_password_field.set_form_control_type(
        autofill::FormControlType::kInputPassword);
    confirm_password_field.set_renderer_id(FieldRendererId(3));
    confirm_password_field.set_name(u"confpass");
    test_api(form_data).Append(confirm_password_field);

    manager()->OnPasswordFormsParsed(&driver_, {form_data});
    task_environment_.RunUntilIdle();

    test_api(form_data).field(0).set_value(u"oldpass");
    test_api(form_data).field(1).set_value(u"newpass");
    test_api(form_data).field(2).set_value(u"newpass");

    manager()->OnInformAboutUserInput(&driver_, form_data);

    test_api(form_data).field(0).set_value(std::u16string());
    test_api(form_data).field(2).set_value(std::u16string());
    if (new_password_field_was_cleared) {
      test_api(form_data).field(1).set_value(std::u16string());
    }

    std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
    if (new_password_field_was_cleared) {
      EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
          .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));
    } else {
      EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
    }

    manager()->OnPasswordFormCleared(&driver_, form_data);
  }
}

// Similar test as above with fields that have empty names.
TEST_P(PasswordManagerTest, SubmissionDetectedOnClearedNameAndFormlessFields) {
  constexpr char16_t kEmptyName[] = u"";
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  for (bool new_password_field_was_cleared : {true, false}) {
    SCOPED_TRACE(testing::Message("#new password field was cleared = ")
                 << new_password_field_was_cleared);

    // Create FormData for a form with 1 password field and process it.
    FormData form_data;
    form_data.set_renderer_id(FormRendererId(0));
    form_data.set_url(test_form_url_);

    FormFieldData old_password_field;
    old_password_field.set_form_control_type(
        autofill::FormControlType::kInputPassword);
    old_password_field.set_renderer_id(FieldRendererId(1));
    old_password_field.set_name(kEmptyName);
    old_password_field.set_value(u"oldpass");
    test_api(form_data).Append(old_password_field);

    FormFieldData new_password_field;
    new_password_field.set_form_control_type(
        autofill::FormControlType::kInputPassword);
    new_password_field.set_renderer_id(FieldRendererId(2));
    new_password_field.set_name(kEmptyName);
    new_password_field.set_autocomplete_attribute("new-password");
    test_api(form_data).Append(new_password_field);

    manager()->OnPasswordFormsParsed(&driver_, {form_data});
    task_environment_.RunUntilIdle();

    test_api(form_data).field(0).set_value(u"oldpass");
    test_api(form_data).field(1).set_value(u"newpass");

    manager()->OnInformAboutUserInput(&driver_, form_data);

    test_api(form_data).field(0).set_value({});
    if (new_password_field_was_cleared) {
      test_api(form_data).field(1).set_value({});
    }

    std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
    if (new_password_field_was_cleared) {
      EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword)
          .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));
    } else {
      EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
    }

    manager()->OnPasswordFormCleared(&driver_, form_data);
  }
}

TEST_P(PasswordManagerTest, IsFormManagerPendingPasswordUpdate) {
  PasswordForm form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));

  std::vector<FormData> observed = {form.form_data};
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // Password was not updated yet.
  EXPECT_FALSE(manager()->IsFormManagerPendingPasswordUpdate());

  // The user updates the password.
  FormData updated_data(form.form_data);
  test_api(updated_data).field(1).set_value(u"new_password");
  manager()->OnInformAboutUserInput(&driver_, updated_data);
  EXPECT_TRUE(manager()->IsFormManagerPendingPasswordUpdate());

  // The user submits the form.
  OnPasswordFormSubmitted(updated_data);
  EXPECT_TRUE(manager()->GetSubmittedManagerForTest());
  // OnFormManagerPendingPasswordUpdate() still returns true after submission.
  EXPECT_TRUE(manager()->IsFormManagerPendingPasswordUpdate());
}

// Test submission of "PasswordManager.FormVisited.PerProfileType" for
// Incognito mode.
TEST_P(PasswordManagerTest, IncognitoProfileTypeMetricSubmission) {
  base::HistogramTester histogram_tester;

  EXPECT_CALL(client_, GetProfileType())
      .WillRepeatedly(Return(profile_metrics::BrowserProfileType::kIncognito));

  std::vector<FormData> observed;
  PasswordForm form(MakeFormWithOnlyNewPasswordField());
  observed.push_back(form.form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  // Test if visit is properly recorded and submission is not marked.
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FormVisited.PerProfileType",
      profile_metrics::BrowserProfileType::kIncognito, 1);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form.form_data);

  // And nothing in other buckets.
  histogram_tester.ExpectTotalCount(
      "PasswordManager.FormVisited.PerProfileType", 1);
}

// Test submission of "PasswordManager.FormVisited.PerProfileType" for Guest
// mode.
TEST_P(PasswordManagerTest, GuestProfileTypeMetricSubmission) {
  base::HistogramTester histogram_tester;

  EXPECT_CALL(client_, GetProfileType())
      .WillRepeatedly(Return(profile_metrics::BrowserProfileType::kGuest));

  std::vector<FormData> observed;
  PasswordForm form(MakeFormWithOnlyNewPasswordField());
  observed.push_back(form.form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);

  // Test if visit is properly recorded and submission is not marked.
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FormVisited.PerProfileType",
      profile_metrics::BrowserProfileType::kGuest, 1);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form.form_data);

  // And nothing in other buckets.
  histogram_tester.ExpectTotalCount(
      "PasswordManager.FormVisited.PerProfileType", 1);
}

// Tests that the login is not detected twice.
TEST_P(PasswordManagerTest, SubmittedManagerClearingOnSuccessfulLogin) {
  PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  PasswordForm observed_form(MakeSimpleForm());
  std::vector<FormData> observed_forms = {observed_form.form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed_forms);
  manager()->OnPasswordFormsRendered(&driver_, observed_forms);
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(observed_form.url),
                           base::optional_ref<const GURL>(observed_form.url)))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(observed_form.form_data);

  // Simulate observing no forms, which leads to a successful login detection.
  EXPECT_TRUE(manager()->GetSubmittedManagerForTest());
  observed_forms.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed_forms);
  manager()->OnPasswordFormsRendered(&driver_, observed_forms);
  task_environment_.RunUntilIdle();

  // There should be no submitted manager after the login detection.
  EXPECT_FALSE(manager()->GetSubmittedManagerForTest());
}

// Tests that server predictions are correctly assigned even though forms have
// the same form signature.
TEST_P(PasswordManagerTest, ProcessingPredictionsOnSameFormSignatureForms) {
  constexpr int kPasswordFieldIndex = 1;
  FormData observed_form(MakeSimpleFormData());
  FormData similar_form(MakeSimpleFormData());

  // Similar form has different renderer ids.
  ASSERT_THAT(similar_form.fields(), SizeIs(2));
  test_api(similar_form)
      .field(kPasswordFieldIndex)
      .set_renderer_id(FieldRendererId(-10));
  similar_form.set_renderer_id(FormRendererId(-20));

  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->ProcessAutofillPredictions(
      driver_, observed_form,
      CreateServerPredictions(
          observed_form, {{0, FieldType::USERNAME}, {1, FieldType::PASSWORD}}));
  manager()->OnPasswordFormSubmitted(&driver_, observed_form);

  manager()->OnPasswordFormsParsed(&driver_, {similar_form});
  manager()->ProcessAutofillPredictions(
      driver_, similar_form,
      CreateServerPredictions(similar_form, {{0, FieldType::USERNAME},
                                             {1, FieldType::NEW_PASSWORD}}));
  // Wait for password store response before parsing.
  task_environment_.RunUntilIdle();
  manager()->OnPasswordFormSubmitted(&driver_, similar_form);

  EXPECT_THAT(manager()->form_managers(), SizeIs(2));

  const PasswordForm* form_with_new_password_prediction =
      manager()->GetParsedObservedForm(
          &driver_, similar_form.fields()[kPasswordFieldIndex].renderer_id());
  const PasswordForm* form_with_password_prediction =
      manager()->GetParsedObservedForm(
          &driver_, observed_form.fields()[kPasswordFieldIndex].renderer_id());

  ASSERT_THAT(form_with_new_password_prediction, NotNull());
  ASSERT_THAT(form_with_password_prediction, NotNull());

  EXPECT_TRUE(form_with_new_password_prediction->HasNewPasswordElement());
  EXPECT_FALSE(form_with_password_prediction->HasNewPasswordElement());
}

#if BUILDFLAG(IS_ANDROID)
TEST_P(PasswordManagerTest, FormSubmissionTrackingAfterTouchToFill) {
  PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  // A navigation without a submitted manager clears the state of submission
  // tracking.
  EXPECT_CALL(client_, ResetSubmissionTrackingAfterTouchToFill());

  PasswordForm observed_form(MakeSimpleForm());
  std::vector<FormData> observed_forms = {observed_form.form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed_forms);
  manager()->OnPasswordFormsRendered(&driver_, observed_forms);
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(observed_form.url),
                           base::optional_ref<const GURL>(observed_form.url)))
      .WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(observed_form.form_data);

  // No forms means a successful login, which reports a metric and stops
  // tracking.
  EXPECT_CALL(client_, NotifyOnSuccessfulLogin(_));
  EXPECT_CALL(client_, ResetSubmissionTrackingAfterTouchToFill());

  observed_forms.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed_forms);
  manager()->OnPasswordFormsRendered(&driver_, observed_forms);
}
#endif  // BUILDFLAG(IS_ANDROID)

// Check that on successful login the credentials are checked for leak depending
// on mute state of insecure credential.
TEST_P(PasswordManagerTest, DontStartLeakDetectionWhenMuted) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  manager()->set_leak_factory(std::move(mock_factory));

  PasswordForm form = MakeSimpleForm();
  form.password_issues.insert(
      {InsecureType::kLeaked,
       InsecurityMetadata(base::Time(), IsMuted(true),
                          TriggerBackendNotification(false))});
  store_->AddLogin(password_manager::FromPasswordForm(form));
  std::vector<FormData> observed = {form.form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form.form_data);

  auto check_instance = std::make_unique<MockLeakDetectionCheck>();
  EXPECT_CALL(*check_instance, Start).Times(0);

  // Now the password manager waits for the navigation to complete.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

// Tests that check for leaks happens even if there are muted credentials for
// the same domain, but with different username.
TEST_P(PasswordManagerTest, StartLeakCheckWhenForUsernameNotMuted) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));

  PasswordForm form = MakeSimpleForm();
  std::vector<FormData> observed = {form.form_data};

  form.username_value = u"different_username";
  form.password_issues.insert(
      {InsecureType::kLeaked,
       InsecurityMetadata(base::Time(), IsMuted(true),
                          TriggerBackendNotification(false))});

  store_->AddLogin(password_manager::FromPasswordForm(form));
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form.form_data);

  auto check_instance = std::make_unique<MockLeakDetectionCheck>();
  EXPECT_CALL(*check_instance, Start);
  EXPECT_CALL(*weak_factory, TryCreateLeakCheck)
      .WillOnce(Return(ByMove(std::move(check_instance))));

  // Now the password manager waits for the navigation to complete.
  observed.clear();
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
}

// Check that a leak warning is not shown for a single username submission.
TEST_P(PasswordManagerTest, DontStartLeakDetectionForSingleUsernameSubmission) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  // User sees a single username field. The password field is hidden.
  PasswordForm username_form = MakeSimpleForm();
  test_api(username_form.form_data).field(1).set_is_focusable(false);
  std::vector<FormData> observed = {username_form.form_data};
  EXPECT_CALL(*weak_factory, TryCreateLeakCheck).Times(0);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // User submits the single username. No leak warning expected.
  OnPasswordFormSubmitted(username_form.form_data);

  // User sees a single password field. The username field is hidden.
  PasswordForm password_form = MakeSimpleForm();
  test_api(password_form.form_data).field(0).set_is_focusable(false);
  observed = {password_form.form_data};
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  // User submits the single password field.
  OnPasswordFormSubmitted(password_form.form_data);
  // Wait until the password form manager created above receives the stored
  // logins.
  task_environment_.RunUntilIdle();

  // As no forms are seen, login has completed. Now expect a leak warning.
  observed.clear();
  auto check_instance = std::make_unique<MockLeakDetectionCheck>();
  EXPECT_CALL(*check_instance, Start);
  EXPECT_CALL(*weak_factory, TryCreateLeakCheck)
      .WillOnce(Return(ByMove(std::move(check_instance))));
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
}

// Verifies that a form submission inside a cross-origin iframe does not start a
// tab-level credential leak check upon completion.
TEST_P(PasswordManagerTest,
       DontStartLeakDetectionForCrossOriginIframeSubmission) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  FormData iframe_form_data(MakeSimpleFormData());
  const GURL iframe_url("https://other-site.example.org/login");
  iframe_form_data.set_url(iframe_url);
  iframe_form_data.set_action(iframe_url);

  MockPasswordManagerDriver iframe_driver;
  iframe_driver.set_origin(url::Origin::Create(iframe_url));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, HasCrossOriginAncestor()).WillByDefault(Return(true));
  ON_CALL(iframe_driver, GetId()).WillByDefault(Return(DriverId(123)));

  manager()->OnPasswordFormsParsed(&iframe_driver, {iframe_form_data});
  manager()->OnPasswordFormSubmitted(&iframe_driver, iframe_form_data);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(*weak_factory, TryCreateLeakCheck).Times(0);
  manager()->OnDynamicFormSubmission(
      &iframe_driver, autofill::mojom::SubmissionIndicatorEvent::XHR_SUCCEEDED);
  task_environment_.RunUntilIdle();
}

// Verifies that legitimate first-party login iframes (same-origin to the main
// frame with no cross-origin ancestor) still run credential leak detection.
TEST_P(PasswordManagerTest, StartLeakDetectionForSameOriginIframeSubmission) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  FormData iframe_form_data(MakeSimpleFormData());
  MockPasswordManagerDriver iframe_driver;
  iframe_driver.set_origin(url::Origin::Create(iframe_form_data.url()));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, HasCrossOriginAncestor()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, GetId()).WillByDefault(Return(DriverId(123)));

  manager()->OnPasswordFormsParsed(&iframe_driver, {iframe_form_data});
  manager()->OnPasswordFormSubmitted(&iframe_driver, iframe_form_data);
  task_environment_.RunUntilIdle();

  auto check_instance = std::make_unique<MockLeakDetectionCheck>();
  EXPECT_CALL(*check_instance, Start);
  EXPECT_CALL(*weak_factory, TryCreateLeakCheck)
      .WillOnce(Return(ByMove(std::move(check_instance))));
  manager()->OnPasswordFormsRendered(&iframe_driver, /*visible_forms_data=*/{});
  task_environment_.RunUntilIdle();
}

// Verifies that if a cross-origin iframe submits a password form while a
// main-frame submission is already provisionally saved, the iframe submission
// does not overwrite `GetSubmittedManager()`, allowing the main-frame login to
// complete its save prompt and leak check on post-submit render.
TEST_P(PasswordManagerTest,
       CrossOriginIframeDoesNotPreemptMainFrameSubmission) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  // Submit a password form in the primary main frame.
  FormData main_form_data(MakeSimpleFormData());
  manager()->OnPasswordFormsParsed(&driver_, {main_form_data});
  manager()->OnPasswordFormsRendered(&driver_, {main_form_data});
  task_environment_.RunUntilIdle();
  OnPasswordFormSubmitted(main_form_data);

  // Before the main-frame navigation completes, submit a form in a cross-origin
  // iframe; it should be ignored rather than replacing the main-frame manager.
  FormData iframe_form_data(MakeSimpleFormData());
  const GURL iframe_url("https://other-site.example.org/login");
  iframe_form_data.set_url(iframe_url);
  iframe_form_data.set_action(iframe_url);
  test_api(iframe_form_data).field(0).set_value(u"iframe_user");

  MockPasswordManagerDriver iframe_driver;
  iframe_driver.set_origin(url::Origin::Create(iframe_url));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, HasCrossOriginAncestor()).WillByDefault(Return(true));
  ON_CALL(iframe_driver, GetId()).WillByDefault(Return(DriverId(123)));

  manager()->OnPasswordFormsParsed(&iframe_driver, {iframe_form_data});
  manager()->OnPasswordFormSubmitted(&iframe_driver, iframe_form_data);
  task_environment_.RunUntilIdle();

  // Rendering in the iframe does not complete the main-frame submission.
  EXPECT_CALL(*weak_factory, TryCreateLeakCheck).Times(0);
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->OnPasswordFormsRendered(&iframe_driver, /*visible_forms_data=*/{});
  task_environment_.RunUntilIdle();
  Mock::VerifyAndClearExpectations(weak_factory);
  Mock::VerifyAndClearExpectations(&client_);

  // When the main frame finishes rendering without the login form, the original
  // main-frame credentials still trigger leak detection and the save prompt.
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  auto check_instance = std::make_unique<MockLeakDetectionCheck>();
  EXPECT_CALL(*check_instance,
              Start(Eq(LeakDetectionInitiator::kSignInCheck),
                    Field(&PasswordForm::username_value,
                          Eq(main_form_data.fields()[0].value())),
                    _));
  EXPECT_CALL(*weak_factory, TryCreateLeakCheck)
      .WillOnce(Return(ByMove(std::move(check_instance))));
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword);
  manager()->OnPasswordFormsRendered(&driver_, /*visible_forms_data=*/{});
  task_environment_.RunUntilIdle();
}

// Verifies that a top-level main-frame navigation drops an active cross-origin
// iframe submission rather than carrying it into
// `owned_submitted_form_manager_`.
TEST_P(PasswordManagerTest,
       DidNavigateMainFrameDropsCrossOriginIframeSubmission) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  FormData iframe_form_data(MakeSimpleFormData());
  const GURL iframe_url("https://other-site.example.org/login");
  iframe_form_data.set_url(iframe_url);
  iframe_form_data.set_action(iframe_url);

  MockPasswordManagerDriver iframe_driver;
  iframe_driver.set_origin(url::Origin::Create(iframe_url));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, HasCrossOriginAncestor()).WillByDefault(Return(true));
  ON_CALL(iframe_driver, GetId()).WillByDefault(Return(DriverId(123)));

  manager()->OnPasswordFormsParsed(&iframe_driver, {iframe_form_data});
  manager()->OnPasswordFormSubmitted(&iframe_driver, iframe_form_data);
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(manager()->GetSubmittedManagerForTest());

  // Main-frame navigation must drop the cross-origin subframe submission.
  manager()->DidNavigateMainFrame(/*form_may_be_submitted=*/true);
  EXPECT_FALSE(manager()->GetSubmittedManagerForTest());

  EXPECT_CALL(*weak_factory, TryCreateLeakCheck).Times(0);
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->OnPasswordFormsRendered(&driver_, /*visible_forms_data=*/{});
  task_environment_.RunUntilIdle();
}

// Verifies that unrelated main-frame `OnPasswordFormsRendered()` calls (both
// normal and HTTP error navigations) neither complete nor reset an active
// cross-origin iframe submission.
TEST_P(PasswordManagerTest,
       MainFrameRenderAndHttpErrorDoNotAffectCrossOriginIframeSubmission) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  FormData iframe_form_data(MakeSimpleFormData());
  const GURL iframe_url("https://other-site.example.org/login");
  iframe_form_data.set_url(iframe_url);
  iframe_form_data.set_action(iframe_url);

  MockPasswordManagerDriver iframe_driver;
  iframe_driver.set_origin(url::Origin::Create(iframe_url));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, HasCrossOriginAncestor()).WillByDefault(Return(true));
  ON_CALL(iframe_driver, GetId()).WillByDefault(Return(DriverId(123)));

  manager()->OnPasswordFormsParsed(&iframe_driver, {iframe_form_data});
  manager()->OnPasswordFormSubmitted(&iframe_driver, iframe_form_data);
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(manager()->GetSubmittedManagerForTest());

  // Normal main-frame render must not complete the cross-origin iframe
  // submission.
  EXPECT_CALL(*weak_factory, TryCreateLeakCheck).Times(0);
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  manager()->OnPasswordFormsRendered(&driver_, /*visible_forms_data=*/{});
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(manager()->GetSubmittedManagerForTest());

  // Unrelated main-frame HTTP error must not call `OnLoginFailed()` and reset
  // the active cross-origin iframe submission.
  ON_CALL(client_, WasLastNavigationHTTPError()).WillByDefault(Return(true));
  manager()->OnPasswordFormsRendered(&driver_, /*visible_forms_data=*/{});
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(manager()->GetSubmittedManagerForTest());

  // Once the submitting iframe itself finishes rendering without an HTTP error,
  // it can still prompt to save (without triggering tab-level leak detection).
  ON_CALL(client_, WasLastNavigationHTTPError()).WillByDefault(Return(false));
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword);
  manager()->OnPasswordFormsRendered(&iframe_driver, /*visible_forms_data=*/{});
  task_environment_.RunUntilIdle();
}

// Verifies that a direct-child PSL-matched login iframe (e.g.
// `login.example.com` embedded directly by `www.example.com`) is treated as
// first-party and still starts credential leak detection.
TEST_P(PasswordManagerTest,
       StartLeakDetectionForDirectChildPslMatchedIframeSubmission) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  const GURL main_frame_url("https://www.example.com/");
  ON_CALL(client_, GetLastCommittedURL)
      .WillByDefault(ReturnRef(main_frame_url));

  FormData iframe_form_data(MakeSimpleFormData());
  const GURL iframe_url("https://login.example.com/signin");
  iframe_form_data.set_url(iframe_url);
  iframe_form_data.set_action(iframe_url);

  MockPasswordManagerDriver iframe_driver;
  iframe_driver.set_origin(url::Origin::Create(iframe_url));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, IsDirectChildOfPrimaryMainFrame())
      .WillByDefault(Return(true));
  ON_CALL(iframe_driver, HasCrossOriginAncestor()).WillByDefault(Return(true));
  ON_CALL(iframe_driver, IsNestedWithinFencedFrame())
      .WillByDefault(Return(false));
  ON_CALL(iframe_driver, GetId()).WillByDefault(Return(DriverId(123)));

  manager()->OnPasswordFormsParsed(&iframe_driver, {iframe_form_data});
  manager()->OnPasswordFormSubmitted(&iframe_driver, iframe_form_data);
  task_environment_.RunUntilIdle();

  auto check_instance = std::make_unique<MockLeakDetectionCheck>();
  EXPECT_CALL(*check_instance, Start);
  EXPECT_CALL(*weak_factory, TryCreateLeakCheck)
      .WillOnce(Return(ByMove(std::move(check_instance))));
  manager()->OnPasswordFormsRendered(&iframe_driver, /*visible_forms_data=*/{});
  task_environment_.RunUntilIdle();
}

#if !BUILDFLAG(IS_IOS)
// Verifies that a same-origin iframe embedded beneath a cross-origin
// intermediate ancestor (A -> B -> A "sandwich") is treated as cross-origin and
// does not start credential leak detection.
TEST_P(PasswordManagerTest,
       DontStartLeakDetectionForSandwichedSameOriginIframeSubmission) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  FormData iframe_form_data(MakeSimpleFormData());
  MockPasswordManagerDriver iframe_driver;
  iframe_driver.set_origin(url::Origin::Create(iframe_form_data.url()));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, IsDirectChildOfPrimaryMainFrame())
      .WillByDefault(Return(false));
  ON_CALL(iframe_driver, HasCrossOriginAncestor()).WillByDefault(Return(true));
  ON_CALL(iframe_driver, IsNestedWithinFencedFrame())
      .WillByDefault(Return(false));
  ON_CALL(iframe_driver, GetId()).WillByDefault(Return(DriverId(123)));

  manager()->OnPasswordFormsParsed(&iframe_driver, {iframe_form_data});
  manager()->OnPasswordFormSubmitted(&iframe_driver, iframe_form_data);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(*weak_factory, TryCreateLeakCheck).Times(0);
  manager()->OnPasswordFormsRendered(&iframe_driver, /*visible_forms_data=*/{});
  task_environment_.RunUntilIdle();
}

// Verifies that a PSL-matched iframe embedded beneath a cross-origin
// intermediate ancestor (A -> B -> sub.A) is treated as cross-origin and does
// not start credential leak detection.
TEST_P(PasswordManagerTest,
       DontStartLeakDetectionForSandwichedPslMatchedIframeSubmission) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  const GURL main_frame_url("https://www.example.com/");
  ON_CALL(client_, GetLastCommittedURL)
      .WillByDefault(ReturnRef(main_frame_url));

  FormData iframe_form_data(MakeSimpleFormData());
  const GURL iframe_url("https://login.example.com/signin");
  iframe_form_data.set_url(iframe_url);
  iframe_form_data.set_action(iframe_url);

  MockPasswordManagerDriver iframe_driver;
  iframe_driver.set_origin(url::Origin::Create(iframe_url));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, IsDirectChildOfPrimaryMainFrame())
      .WillByDefault(Return(false));
  ON_CALL(iframe_driver, HasCrossOriginAncestor()).WillByDefault(Return(true));
  ON_CALL(iframe_driver, IsNestedWithinFencedFrame())
      .WillByDefault(Return(false));
  ON_CALL(iframe_driver, GetId()).WillByDefault(Return(DriverId(123)));

  manager()->OnPasswordFormsParsed(&iframe_driver, {iframe_form_data});
  manager()->OnPasswordFormSubmitted(&iframe_driver, iframe_form_data);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(*weak_factory, TryCreateLeakCheck).Times(0);
  manager()->OnPasswordFormsRendered(&iframe_driver, /*visible_forms_data=*/{});
  task_environment_.RunUntilIdle();
}

// Verifies that a form submission inside a fenced frame is treated as
// cross-origin and does not start credential leak detection.
TEST_P(PasswordManagerTest, DontStartLeakDetectionForFencedFrameSubmission) {
  auto mock_factory =
      std::make_unique<testing::StrictMock<MockLeakDetectionCheckFactory>>();
  MockLeakDetectionCheckFactory* weak_factory = mock_factory.get();
  manager()->set_leak_factory(std::move(mock_factory));
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  FormData iframe_form_data(MakeSimpleFormData());
  MockPasswordManagerDriver iframe_driver;
  iframe_driver.set_origin(url::Origin::Create(iframe_form_data.url()));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, IsDirectChildOfPrimaryMainFrame())
      .WillByDefault(Return(false));
  ON_CALL(iframe_driver, HasCrossOriginAncestor()).WillByDefault(Return(false));
  ON_CALL(iframe_driver, IsNestedWithinFencedFrame())
      .WillByDefault(Return(true));
  ON_CALL(iframe_driver, GetId()).WillByDefault(Return(DriverId(123)));

  manager()->OnPasswordFormsParsed(&iframe_driver, {iframe_form_data});
  manager()->OnPasswordFormSubmitted(&iframe_driver, iframe_form_data);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(*weak_factory, TryCreateLeakCheck).Times(0);
  manager()->OnPasswordFormsRendered(&iframe_driver, /*visible_forms_data=*/{});
  task_environment_.RunUntilIdle();
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_P(PasswordManagerTest, ParsingNewFormsTriggersSettingFetch) {
  // Check that seeing the form for the first time triggers fetching settings.
  std::vector<FormData> observed;
  observed.emplace_back(MakeSignUpFormData());
  EXPECT_CALL(client_, RefreshPasswordManagerSettingsIfNeeded);
  manager()->OnPasswordFormsParsed(&driver_, observed);

  // Check that settings are not refetched if the already seen form dynamically
  // changes and is parsed again.
  FormFieldData new_field;
  test_api(observed[0]).Append(new_field);
  EXPECT_CALL(client_, RefreshPasswordManagerSettingsIfNeeded).Times(0);
  manager()->OnPasswordFormsParsed(&driver_, observed);
}

TEST_P(PasswordManagerTest, HaveFormManagersReceivedDataDependsOnDriver) {
  FormData observed_form_data = MakeSimpleFormData();
  // GetLogins calls remain unanswered to emulate that |PasswordStore| did not
  // fetch logins yet for this form.
  manager()->OnPasswordFormsParsed(&driver_, {observed_form_data});
  EXPECT_FALSE(manager()->HaveFormManagersReceivedData(&driver_));
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(manager()->HaveFormManagersReceivedData(&driver_));

  FormData observed_form_data_other_frame = MakeSimpleFormData();
  MockPasswordManagerDriver other_driver;
  other_driver.set_origin(
      url::Origin::Create(observed_form_data_other_frame.url()));
  manager()->OnPasswordFormsParsed(&other_driver,
                                   {observed_form_data_other_frame});

  EXPECT_TRUE(manager()->HaveFormManagersReceivedData(&driver_));
  EXPECT_FALSE(manager()->HaveFormManagersReceivedData(&other_driver));
}

TEST_P(PasswordManagerTest,
       FieldInfoManagerHasDataPredictionsInitiallyAvailable) {
  // Process server predictions.
  PasswordForm username_form(MakeSimpleFormWithOnlyUsernameField());
  const FieldType kFieldType = FieldType::SINGLE_USERNAME_FORGOT_PASSWORD;
  manager()->ProcessAutofillPredictions(
      driver_, username_form.form_data,
      CreateServerPredictions(username_form.form_data, {{0, kFieldType}}));

  // Simulate the user typed in a text field..
  ON_CALL(driver_, GetLastCommittedURL())
      .WillByDefault(ReturnRef(username_form.url));
  std::u16string potential_username_value = u"is_that_a_username?";
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/potential_username_value,
      /*autocomplete_attribute_has_username=*/false, /*is_likely_otp=*/false);

  std::string signon_realm = GetSignonRealm(username_form.url);
  ASSERT_EQ(field_info_manager_->GetFieldInfo(signon_realm).size(), 1u);

  FieldInfo info = field_info_manager_->GetFieldInfo(signon_realm)[0];
  EXPECT_EQ(info.driver_id, driver_.GetId());
  EXPECT_EQ(info.field_id, username_form.form_data.fields()[0].renderer_id());
  EXPECT_EQ(info.signon_realm, signon_realm);
  EXPECT_EQ(info.value, potential_username_value);
  EXPECT_EQ(info.type, kFieldType);
}

TEST_P(PasswordManagerTest, FieldInfoManagerHasDataPredictionsPropagatedLater) {
  // Simulate the user typed in a text field.
  PasswordForm username_form(MakeSimpleFormWithOnlyUsernameField());
  ON_CALL(driver_, GetLastCommittedURL())
      .WillByDefault(ReturnRef(username_form.url));
  std::u16string potential_username_value = u"is_that_a_username?";
  manager()->OnUserModifiedNonPasswordField(
      &driver_, username_form.form_data.fields()[0].renderer_id(),
      /*value=*/potential_username_value,
      /*autocomplete_attribute_has_username=*/false, /*is_likely_otp=*/false);

  // Process server predictions.
  const FieldType kFieldType = FieldType::SINGLE_USERNAME_FORGOT_PASSWORD;
  manager()->ProcessAutofillPredictions(
      driver_, username_form.form_data,
      CreateServerPredictions(username_form.form_data, {{0, kFieldType}}));

  std::string signon_realm = GetSignonRealm(username_form.url);
  ASSERT_EQ(field_info_manager_->GetFieldInfo(signon_realm).size(), 1u);
  FieldInfo info = field_info_manager_->GetFieldInfo(signon_realm)[0];
  EXPECT_EQ(info.driver_id, driver_.GetId());
  EXPECT_EQ(info.field_id, username_form.form_data.fields()[0].renderer_id());
  EXPECT_EQ(info.signon_realm, signon_realm);
  EXPECT_EQ(info.value, potential_username_value);
  EXPECT_EQ(info.type, kFieldType);
}

// Check that a UKM for the difference on form parsing during filling and
// saving is recorded.
TEST_P(PasswordManagerTest, ParsingDifferenceFillingAndSavingUKM) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  FormData observed_form = MakeSimpleFormData();
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  task_environment_.RunUntilIdle();

  // Simulate successfully submitting the form.
  manager()->OnPasswordFormSubmitted(&driver_, observed_form);
  manager()->OnPasswordFormsRendered(&driver_, {});

  CheckMetricHasValue(
      test_ukm_recorder, ukm::builders::PasswordForm::kEntryName,
      ukm::builders::PasswordForm::kParsingDiffFillingAndSavingName,
      PasswordFormMetricsRecorder::ParsingDifference::kNone);
}

// Check that cached model predictions are cleared after a navigation.
TEST_P(PasswordManagerTest, ModelPredictions_ClearedTimely) {
  FormData form_data(MakeSimpleFormData());
  manager()->OnPasswordFormsParsed(&driver_, {form_data});
  manager()->OnPasswordFormsRendered(&driver_, {form_data});

  manager()->ProcessClassificationModelPredictions(
      &driver_, form_data,
      {{form_data.fields()[0].global_id(), FieldType::USERNAME},
       {form_data.fields()[1].global_id(), FieldType::PASSWORD}});
  EXPECT_EQ(manager()->GetClassifierModelPredictionsForTesting().size(), 1u);

  manager()->DidNavigateMainFrame(/*form_may_be_submitted=*/false);
  EXPECT_TRUE(manager()->GetClassifierModelPredictionsForTesting().empty());
}

// Checks that a password form can be parsed using model predictions.
TEST_P(PasswordManagerTest, ProcessingModelPredictions) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  // Create a simple form that has a username and a password field, so should be
  // parsed as a login form (containing username and current password) normally.
  PasswordForm form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));

  manager()->OnPasswordFormsParsed(&driver_, {form.form_data});
  manager()->OnPasswordFormsRendered(&driver_, {form.form_data});

  // Create model predictions indicating it's a sign-up form (containing
  // username and account creation password).
  const FieldGlobalId username_field = form.form_data.fields()[0].global_id();
  const FieldGlobalId password_field = form.form_data.fields()[1].global_id();
  manager()->ProcessClassificationModelPredictions(
      &driver_, form.form_data,
      {{username_field, FieldType::USERNAME},
       {password_field, FieldType::ACCOUNT_CREATION_PASSWORD}});

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manager()->GetParsedObservedForm(
               &driver_, username_field.renderer_id) != nullptr;
  }));
  const PasswordForm* parsed_form =
      manager()->GetParsedObservedForm(&driver_, username_field.renderer_id);
  // Check that the form was parsed according to the model predictions.
  EXPECT_EQ(parsed_form->username_element_renderer_id,
            username_field.renderer_id);
  EXPECT_EQ(parsed_form->new_password_element_renderer_id,
            password_field.renderer_id);
}

// Checks that if the model predictions are received before the form is found
// during PasswordManager parsing, these model predictions are still used for
// parsing.
TEST_P(PasswordManagerTest, ProcessModelPredictionBeforeFormIsParsed) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  // Create a simple form that has a username and a password field, so should be
  // parsed as a login form (containing username and current password) normally.
  PasswordForm form(MakeSimpleForm());
  store_->AddLogin(password_manager::FromPasswordForm(form));

  // Create model predictions indicating it's a sign-up form (containing
  // username and account creation password).
  const FieldGlobalId username_field = form.form_data.fields()[0].global_id();
  const FieldGlobalId password_field = form.form_data.fields()[1].global_id();
  manager()->ProcessClassificationModelPredictions(
      &driver_, form.form_data,
      {{username_field, FieldType::USERNAME},
       {password_field, FieldType::ACCOUNT_CREATION_PASSWORD}});

  manager()->OnPasswordFormsParsed(&driver_, {form.form_data});
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manager()->GetParsedObservedForm(
               &driver_, username_field.renderer_id) != nullptr;
  }));
  const PasswordForm* parsed_form =
      manager()->GetParsedObservedForm(&driver_, username_field.renderer_id);
  // Check that the form was parsed according to the model predictions.
  EXPECT_EQ(parsed_form->username_element_renderer_id,
            username_field.renderer_id);
  EXPECT_EQ(parsed_form->new_password_element_renderer_id,
            password_field.renderer_id);
}

// Checks that a password form can be parsed using model predictions even if
// it's not recognized by the renderer.
TEST_P(PasswordManagerTest,
       ProcessingModelPredictions_NonRendererRecognizedForm) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  ASSERT_TRUE(manager()->form_managers().empty());

  FormData form_data = MakeFormDataWithOnlyNewPasswordField();
  test_api(form_data).field(0).set_form_control_type(
      autofill::FormControlType::kInputText);
  const FieldGlobalId password_field = form_data.fields()[0].global_id();
  manager()->ProcessClassificationModelPredictions(
      &driver_, form_data,
      {{password_field, FieldType::ACCOUNT_CREATION_PASSWORD}});

  // Check that a form manager is created.
  ASSERT_EQ(manager()->form_managers().size(), 1u);

  // Check that the form is parsed according to the model predictions.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manager()->GetParsedObservedForm(
               &driver_, password_field.renderer_id) != nullptr;
  }));
  const PasswordForm* parsed_form =
      manager()->GetParsedObservedForm(&driver_, password_field.renderer_id);
  EXPECT_EQ(parsed_form->new_password_element_renderer_id,
            password_field.renderer_id);
}

// Checks that a form manager is not created for the form if the model
// predictions indicate it's not related to passwords.
TEST_P(PasswordManagerTest, ProcessingModelPredictions_IrrelevantForm) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  ASSERT_TRUE(manager()->form_managers().empty());

  FormData form_data = MakeSingleUsernameFormData();
  const FieldGlobalId username_field = form_data.fields()[0].global_id();
  manager()->ProcessClassificationModelPredictions(
      &driver_, form_data, {{username_field, FieldType::UNKNOWN_TYPE}});

  // Check that a form manager was not created.
  ASSERT_TRUE(manager()->form_managers().empty());
}

// Checks that a form manager is not created for a single username form
// based on the model predictions only.
TEST_P(PasswordManagerTest, ProcessingModelPredictions_SingleUsernameForm) {
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  ASSERT_TRUE(manager()->form_managers().empty());

  FormData form_data = MakeSingleUsernameFormData();
  const FieldGlobalId username_field = form_data.fields()[0].global_id();
  manager()->ProcessClassificationModelPredictions(
      &driver_, form_data, {{username_field, FieldType::USERNAME}});

  // Check that a form manager was not created.
  ASSERT_TRUE(manager()->form_managers().empty());
}

TEST_P(PasswordManagerTest, PasswordVsOtpMetric_PasswordForm) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  FormData form_data(MakeSimpleFormData());
  manager()->ProcessClassificationModelPredictions(
      &driver_, form_data,
      {{form_data.fields()[0].global_id(), FieldType::USERNAME},
       {form_data.fields()[1].global_id(), FieldType::PASSWORD}});
  histogram_tester.ExpectUniqueSample("PasswordManager.ParsedFormIsOtpForm2",
                                      PasswordVsOtpFormType::kPassword, 1);
  CheckMetricHasValue(
      test_ukm_recorder,
      ukm::builders::PasswordManager_Classification::kEntryName,
      ukm::builders::PasswordManager_Classification::kPasswordVsOtpFormTypeName,
      PasswordVsOtpFormType::kPassword);
}

TEST_P(PasswordManagerTest, PasswordVsOtpMetric_OtpForm) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  FormData form_data(MakeSimpleFormData());
  manager()->ProcessClassificationModelPredictions(
      &driver_, form_data,
      {{form_data.fields()[0].global_id(), FieldType::ONE_TIME_CODE}});
  histogram_tester.ExpectUniqueSample("PasswordManager.ParsedFormIsOtpForm2",
                                      PasswordVsOtpFormType::kOtp, 1);
  CheckMetricHasValue(
      test_ukm_recorder,
      ukm::builders::PasswordManager_Classification::kEntryName,
      ukm::builders::PasswordManager_Classification::kPasswordVsOtpFormTypeName,
      PasswordVsOtpFormType::kOtp);
}

TEST_P(PasswordManagerTest, ModelPredictionsEmptyMetric_Empty) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  FormData form_data(MakeSimpleFormData());
  manager()->ProcessClassificationModelPredictions(
      &driver_, form_data,
      {{form_data.fields()[0].global_id(), FieldType::NO_SERVER_DATA},
       {form_data.fields()[1].global_id(), FieldType::NO_SERVER_DATA}});
  histogram_tester.ExpectUniqueSample("PasswordManager.ModelPredictions.Empty",
                                      true, 1);
  CheckMetricHasValue(
      test_ukm_recorder,
      ukm::builders::PasswordManager_Classification::kEntryName,
      ukm::builders::PasswordManager_Classification::kModelPredictionsEmptyName,
      true);
}

TEST_P(PasswordManagerTest, ModelPredictionsEmptyMetric_NonEmpty) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  FormData form_data(MakeSimpleFormData());
  manager()->ProcessClassificationModelPredictions(
      &driver_, form_data,
      {{form_data.fields()[0].global_id(), FieldType::USERNAME},
       {form_data.fields()[1].global_id(), FieldType::PASSWORD}});
  histogram_tester.ExpectUniqueSample("PasswordManager.ModelPredictions.Empty",
                                      false, 1);
  CheckMetricHasValue(
      test_ukm_recorder,
      ukm::builders::PasswordManager_Classification::kEntryName,
      ukm::builders::PasswordManager_Classification::kModelPredictionsEmptyName,
      false);
}

// Check that a happiness surney is triggered after the user has submitted
// a manually filled form and logged in.
TEST_P(PasswordManagerTest, HatsSurveyTriggeredOnSuccessfulLogin) {
  base::test::ScopedFeatureList feature_list{
      password_manager::features::
          kAutofillPersonalizationAndTrustPasswordSurvey};
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  // Simulate adding a credential that the user will fill.
  PasswordForm form(MakeSimpleForm());
  form.username_value = u"username";
  form.password_value = PasswordString(u"password");
  store_->AddLogin(password_manager::FromPasswordForm(form));

  FormData observed_form = form.form_data;
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  task_environment_.RunUntilIdle();

  // Simulate the user typing username, manually filling password and
  // successfully submitting the form.
  test_api(observed_form).field(0).set_value(form.username_value);
  test_api(observed_form)
      .field(0)
      .set_properties_mask(autofill::FieldPropertiesFlags::kUserTyped);
  test_api(observed_form).field(1).set_value(form.password_value.value());
  test_api(observed_form)
      .field(1)
      .set_properties_mask(
          autofill::FieldPropertiesFlags::kAutofilledOnUserTrigger);
  manager()->OnPasswordFormSubmitted(&driver_, observed_form);

  EXPECT_CALL(client_, TriggerPersonalizationAndTrustSurvey(
                           "Password was filled (automatically or manually), "
                           "known username was typed"));
  manager()->OnPasswordFormsRendered(&driver_, {});
}

// Check that a happiness surney is triggered after the user has submitted
// a manually filled form, but failed to log in.
TEST_P(PasswordManagerTest, HatsSurveyTriggeredOnFailedLogin) {
  base::test::ScopedFeatureList feature_list{
      password_manager::features::
          kAutofillPersonalizationAndTrustPasswordSurvey};
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  // Simulate adding a credential that the user will fill.
  PasswordForm form(MakeSimpleForm());
  form.username_value = u"username";
  form.password_value = PasswordString(u"password");
  store_->AddLogin(password_manager::FromPasswordForm(form));

  FormData observed_form = form.form_data;
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  task_environment_.RunUntilIdle();

  // Simulate the user manually filling credentials and submitting the form.
  test_api(observed_form).field(0).set_value(form.username_value);
  test_api(observed_form)
      .field(0)
      .set_properties_mask(
          autofill::FieldPropertiesFlags::kAutofilledOnUserTrigger);
  test_api(observed_form).field(1).set_value(form.password_value.value());
  test_api(observed_form)
      .field(1)
      .set_properties_mask(
          autofill::FieldPropertiesFlags::kAutofilledOnUserTrigger);
  manager()->OnPasswordFormSubmitted(&driver_, observed_form);

  EXPECT_CALL(client_, TriggerPersonalizationAndTrustSurvey(
                           "Credentials were filled manually, without typing"));
  manager()->OnPasswordFormsRendered(&driver_, {MakeSimpleFormData()});
}

// Check that a happiness surney is not triggered after the user has submitted
// a form filled on a page load and logged in.
TEST_P(PasswordManagerTest, HatsSurveyNotTriggeredAfterAutomaticFilling) {
  base::test::ScopedFeatureList feature_list{
      password_manager::features::
          kAutofillPersonalizationAndTrustPasswordSurvey};
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  // Simulate adding a credential that the user will fill.
  PasswordForm form(MakeSimpleForm());
  form.username_value = u"username";
  form.password_value = PasswordString(u"password");
  store_->AddLogin(password_manager::FromPasswordForm(form));

  FormData observed_form = form.form_data;
  manager()->OnPasswordFormsParsed(&driver_, {observed_form});
  manager()->OnPasswordFormsRendered(&driver_, {observed_form});
  task_environment_.RunUntilIdle();

  // Simulate the user typing username, manually filling password and
  // successfully submitting the form.
  test_api(observed_form).field(0).set_value(form.username_value);
  test_api(observed_form)
      .field(0)
      .set_properties_mask(
          autofill::FieldPropertiesFlags::kAutofilledOnPageLoad);
  test_api(observed_form).field(1).set_value(form.password_value.value());
  test_api(observed_form)
      .field(1)
      .set_properties_mask(
          autofill::FieldPropertiesFlags::kAutofilledOnPageLoad);
  manager()->OnPasswordFormSubmitted(&driver_, observed_form);

  EXPECT_CALL(client_, TriggerPersonalizationAndTrustSurvey).Times(0);
  manager()->OnPasswordFormsRendered(&driver_, {});
}

#if BUILDFLAG(IS_ANDROID)
TEST_P(PasswordManagerTest, MarksHasPasswordFormForFirstCctPageLoad) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  auto first_cct_page_recorder =
      std::make_unique<FirstCctPageLoadPasswordsUkmRecorder>(
          static_cast<ukm::SourceId>(1));

  ON_CALL(client_, GetFirstCctPageLoadUkmRecorder)
      .WillByDefault(Return(first_cct_page_recorder.get()));

  FormData form_data(MakeSimpleFormData());
  std::vector<FormData> observed;
  observed.push_back(std::move(form_data));
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  // Destroy the recorder as it records metrics on destruction.
  first_cct_page_recorder.reset();
  CheckMetricHasValue(
      test_ukm_recorder,
      ukm::builders::PasswordManager_FirstCCTPageLoad::kEntryName,
      ukm::builders::PasswordManager_FirstCCTPageLoad::kHasPasswordFormName, 1);
}
#endif

TEST_P(PasswordManagerTest, OnResourceLoadingFailed) {
  base::HistogramTester histogram_tester;
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  manager()->OnResourceLoadingFailed(&driver_, form_data.url());

  EXPECT_TRUE(manager()->GetSubmittedManagerForTest());

  histogram_tester.ExpectUniqueSample("PasswordManager.FailedLoginDetected",
                                      true, 1);
}

TEST_P(PasswordManagerTest, OnResourceLoadingFailedWithDifferentDriver) {
  // Submitted manager shouldn't be reset based on failed resource load when
  // drivers don't match.
  base::HistogramTester histogram_tester;
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  MockPasswordManagerDriver fake_driver;
  manager()->OnResourceLoadingFailed(&fake_driver, form_data.url());

  EXPECT_TRUE(manager()->GetSubmittedManagerForTest());

  histogram_tester.ExpectTotalCount("PasswordManager.FailedLoginDetected", 0);
}

TEST_P(PasswordManagerTest, OnResourceLoadingFailedWithDifferentOrigin) {
  // Submitted manager shouldn't be reset based on failed resource load for a
  // different origin.
  base::HistogramTester histogram_tester;
  std::vector<FormData> observed;
  FormData form_data(MakeSimpleFormData());
  observed.push_back(form_data);
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));
  OnPasswordFormSubmitted(form_data);

  manager()->OnResourceLoadingFailed(&driver_, GURL("https://example.com/"));

  EXPECT_TRUE(manager()->GetSubmittedManagerForTest());

  histogram_tester.ExpectTotalCount("PasswordManager.FailedLoginDetected", 0);
}

TEST_P(PasswordManagerTest, LoginFormClearingIsConsideredFailedLoginAttempt) {
  base::HistogramTester histogram_tester;
  PasswordForm form(MakeSimpleForm());
  FormData form_data = form.form_data;
  std::vector<FormData> observed = {form_data};

  // Emulate page load.
  manager()->OnPasswordFormsParsed(&driver_, observed);
  manager()->OnPasswordFormsRendered(&driver_, observed);
  task_environment_.RunUntilIdle();
  EXPECT_CALL(client_, IsSavingAndFillingEnabled(
                           url::Origin::Create(form.url),
                           base::optional_ref<const GURL>(form.url)))
      .WillRepeatedly(Return(true));

  OnPasswordFormSubmitted(form_data);

  // Verify no successful submission is detected.
  EXPECT_CALL(client_, NotifyOnSuccessfulLogin).Times(0);

  test_api(form_data).field(0).set_value(u"");
  test_api(form_data).field(1).set_value(u"");
  manager()->OnPasswordFormCleared(&driver_, form.form_data);
  task_environment_.RunUntilIdle();

  // Submitted manager shouldn't get reset.
  EXPECT_TRUE(manager()->GetSubmittedManagerForTest());

  histogram_tester.ExpectUniqueSample("PasswordManager.FailedLoginDetected",
                                      true, 1);
}

TEST_P(PasswordManagerTest,
       DisabledFillingFormManagerNotCreatedWhenFillingIsDisabled) {
  FormData form(MakeSimpleFormData());
  EXPECT_CALL(client_, IsFillingEnabled(url::Origin::Create(form.url()), _))
      .WillRepeatedly(Return(false));

  manager()->OnPasswordFormsParsed(&driver_, {form});
  manager()->OnPasswordFormsRendered(&driver_, {form});
  // Check that a form manager was not created.
  ASSERT_TRUE(manager()->form_managers().empty());

  OnPasswordFormSubmitted(form);
  // Check that a form manager was not created.
  ASSERT_TRUE(manager()->form_managers().empty());
}

TEST_P(PasswordManagerTest,
       DisabledFillingFormManagerNotCreatedOnServerPredictionsArrival) {
  FormData form(MakeSingleUsernameFormData());
  EXPECT_CALL(client_, IsFillingEnabled(url::Origin::Create(form.url()), _))
      .WillRepeatedly(Return(false));

  manager()->ProcessAutofillPredictions(
      driver_, form,
      CreateServerPredictions(form, {{0, FieldType::SINGLE_USERNAME}}));

  // Check that a form manager was not created.
  ASSERT_TRUE(manager()->form_managers().empty());
}

TEST_P(PasswordManagerTest,
       DisabledFillingFormManagerNotCreatedOnModelPredictionsArrival) {
  FormData form(MakeFormDataWithOnlyNewPasswordField());
  EXPECT_CALL(client_, IsFillingEnabled(url::Origin::Create(form.url()), _))
      .WillRepeatedly(Return(false));

  manager()->ProcessClassificationModelPredictions(
      &driver_, form, {{form.fields()[0].global_id(), FieldType::PASSWORD}});

  // Check that a form manager was not created.
  ASSERT_TRUE(manager()->form_managers().empty());
}

TEST_P(PasswordManagerTest, DateLastFilledIsUpdated) {
  base::test::ScopedFeatureList feature_list{
      password_manager::features::kPasswordDateLastFilled};
  EXPECT_CALL(client_, IsSavingAndFillingEnabled).WillRepeatedly(Return(true));

  // Simulate a user-triggered fill for a stored login. This should update the
  // `date_last_filled` timestamp on the saved form prior to form submission.
  const PasswordForm saved_match(MakeSavedForm());
  store_->AddLogin(password_manager::FromPasswordForm(saved_match));

  const PasswordForm form(MakeSimpleForm());
  FormData observed = form.form_data;
  // Clear the password value for initial parsing to ensure transition from
  // empty to filled triggers OnPasswordFilledManually.
  test_api(observed).field(1).set_value(std::u16string());

  manager()->OnPasswordFormsParsed(&driver_, {observed});
  manager()->OnPasswordFormsRendered(&driver_, {observed});
  task_environment_.RunUntilIdle();

  // Advance the clock to make the expected timestamp different from epoch.
  task_environment_.AdvanceClock(base::Days(1));
  auto expected_last_filled = base::Time::Now();

  // Simulate user-triggered password filling by restoring the value and setting
  // the properties mask.
  test_api(observed).field(1).set_value(u"p4ssword");
  test_api(observed).field(1).set_properties_mask(
      autofill::FieldPropertiesFlags::kAutofilledOnUserTrigger);
  manager()->OnInformAboutUserInput(&driver_, observed);
  task_environment_.RunUntilIdle();

  PasswordForm expected_form = form;
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(expected_form.signon_realm,
                               ElementsAre(AllOf(
                                   FormMatches(expected_form),
                                   HasDateLastFilled(expected_last_filled))))));

  // Simulate form submission and wait for navigation to complete. We expect
  // `date_last_used` to be updated now, and `date_last_filled` to remain the
  // same.
  task_environment_.AdvanceClock(base::Seconds(1));
  auto expected_date_last_used = base::Time::Now();

  OnPasswordFormSubmitted(observed);
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsParsed(&driver_, {});
  manager()->OnPasswordFormsRendered(&driver_, {});
  task_environment_.RunUntilIdle();

  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              ElementsAre(Pair(expected_form.signon_realm,
                               ElementsAre(AllOf(
                                   FormMatches(expected_form),
                                   HasDateLastUsed(expected_date_last_used),
                                   HasDateLastFilled(expected_last_filled))))));
}

INSTANTIATE_TEST_SUITE_P(, PasswordManagerTest, ::testing::Bool());

class PasswordManagerBlocklistedOriginTest : public PasswordManagerTest {
 protected:
  void SetUp() override {
    PasswordManagerTest::SetUp();
    ON_CALL(client_, IsSavingAndFillingEnabled).WillByDefault(Return(true));
  }

  PasswordForm AddSavedFormForRealm(std::string_view signon_realm) {
    PasswordForm saved_match = MakeSavedForm();
    saved_match.signon_realm = std::string(signon_realm);
    saved_match.url = GURL(signon_realm);
    store_->AddLogin(password_manager::FromPasswordForm(saved_match));
    return saved_match;
  }

  PasswordForm AddBlocklistedEntry(const PasswordForm& form) {
    PasswordForm blocklisted_form =
        password_manager_util::MakeNormalizedBlocklistedForm(
            PasswordFormDigest(form));
    store_->AddLogin(password_manager::FromPasswordForm(blocklisted_form));
    return blocklisted_form;
  }

  // Loads `form`, populates it with `saved_match`'s credentials, submits it,
  // and returns the manager passed to `PromptUserToSaveOrUpdatePassword()`.
  std::unique_ptr<PasswordFormManagerForUI>
  SubmitMatchingCredentialsAndCaptureSavePrompt(
      PasswordForm form,
      const PasswordForm& saved_match) {
    test_api(form.form_data).field(0).set_value(saved_match.username_value);
    test_api(form.form_data)
        .field(1)
        .set_value(saved_match.password_value.value());

    std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
    EXPECT_CALL(client_,
                PromptUserToSaveOrUpdatePassword(_, /*update_password=*/false))
        .WillOnce(MoveArgAndReturn<0>(&form_manager_to_save, true));

    manager()->OnPasswordFormsParsed(&driver_, {form.form_data});
    manager()->OnPasswordFormsRendered(&driver_, {form.form_data});
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return manager()->HaveFormManagersReceivedData(&driver_); }));

    OnPasswordFormSubmitted(form.form_data);
    manager()->OnPasswordFormsRendered(&driver_, {});
    testing::Mock::VerifyAndClearExpectations(&client_);
    return form_manager_to_save;
  }

  testing::Matcher<const TestPasswordStore::PasswordMap&>
  HasOnlySavedAndBlocklistedForms(const PasswordForm& saved_match,
                                  const PasswordForm& blocklisted_form) const {
    return UnorderedElementsAre(
        Pair(saved_match.signon_realm, ElementsAre(FormMatches(saved_match))),
        Pair(blocklisted_form.signon_realm,
             ElementsAre(testing::AllOf(
                 FormMatches(blocklisted_form),
                 testing::Field(&PasswordForm::blocked_by_user, true)))));
  }
};

// Grouped credentials are filtered out on iOS (see `PasswordFormManager`).
#if !BUILDFLAG(IS_IOS)
TEST_P(PasswordManagerBlocklistedOriginTest, DoesNotSilentlySaveGroupedMatch) {
  PasswordForm saved_match =
      AddSavedFormForRealm("https://affiliated.example.com/");
  PasswordForm password_form = MakeSimpleForm();
  PasswordForm blocklisted_form = AddBlocklistedEntry(password_form);
  SetAffiliatedAndGroupedRealms(
      PasswordFormDigest(password_form),
      /*affiliated_realms=*/{password_form.signon_realm},
      /*grouped_realms=*/{saved_match.signon_realm, password_form.signon_realm},
      /*repeatedly=*/true);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save =
      SubmitMatchingCredentialsAndCaptureSavePrompt(password_form, saved_match);

  ASSERT_TRUE(form_manager_to_save);
  EXPECT_TRUE(form_manager_to_save->IsBlocklisted());
  EXPECT_EQ(form_manager_to_save->GetPendingCredentials().match_type,
            affiliations::MatchType::kGrouped);
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              HasOnlySavedAndBlocklistedForms(saved_match, blocklisted_form));
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_P(PasswordManagerBlocklistedOriginTest,
       DoesNotSilentlySaveAffiliatedWebMatch) {
  PasswordForm saved_match =
      AddSavedFormForRealm("https://affiliated.example.com/");
  PasswordForm password_form = MakeSimpleForm();
  PasswordForm blocklisted_form = AddBlocklistedEntry(password_form);
  SetAffiliatedAndGroupedRealms(
      PasswordFormDigest(password_form),
      /*affiliated_realms=*/
      {saved_match.signon_realm, password_form.signon_realm},
      /*grouped_realms=*/{},
      /*repeatedly=*/true);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save =
      SubmitMatchingCredentialsAndCaptureSavePrompt(password_form, saved_match);

  ASSERT_TRUE(form_manager_to_save);
  EXPECT_TRUE(form_manager_to_save->IsBlocklisted());
  EXPECT_EQ(form_manager_to_save->GetPendingCredentials().match_type,
            affiliations::MatchType::kAffiliated);
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              HasOnlySavedAndBlocklistedForms(saved_match, blocklisted_form));
}

TEST_P(PasswordManagerBlocklistedOriginTest,
       DoesNotSilentlySaveAffiliatedAndroidMatch) {
  PasswordForm android_match = MakeAndroidCredential();
  store_->AddLogin(password_manager::FromPasswordForm(android_match));
  PasswordForm password_form = MakeSimpleForm();
  PasswordForm blocklisted_form = AddBlocklistedEntry(password_form);
  SetAffiliatedAndGroupedRealms(
      PasswordFormDigest(password_form),
      /*affiliated_realms=*/{android_match.signon_realm},
      /*grouped_realms=*/{},
      /*repeatedly=*/true);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save =
      SubmitMatchingCredentialsAndCaptureSavePrompt(password_form,
                                                    android_match);

  ASSERT_TRUE(form_manager_to_save);
  EXPECT_TRUE(form_manager_to_save->IsBlocklisted());
  EXPECT_EQ(form_manager_to_save->GetPendingCredentials().match_type,
            affiliations::MatchType::kAffiliated);
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              HasOnlySavedAndBlocklistedForms(android_match, blocklisted_form));
}

TEST_P(PasswordManagerBlocklistedOriginTest, DoesNotSilentlySavePSLMatch) {
  // Move off the fixture's `google.com` realm because
  // `IsPublicSuffixDomainMatch()` restricts PSL matching between `google.com`
  // hosts.
  PasswordForm saved_match = AddSavedFormForRealm("https://login.example.com/");
  PasswordForm password_form = MakeSimpleForm();
  password_form.signon_realm = "https://other.example.com/";
  password_form.url = GURL("https://other.example.com/login");
  password_form.form_data.set_url(password_form.url);
  SetDriverOrigin(url::Origin::Create(password_form.url));
  PasswordForm blocklisted_form = AddBlocklistedEntry(password_form);

  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save =
      SubmitMatchingCredentialsAndCaptureSavePrompt(password_form, saved_match);

  ASSERT_TRUE(form_manager_to_save);
  EXPECT_TRUE(form_manager_to_save->IsBlocklisted());
  EXPECT_EQ(form_manager_to_save->GetPendingCredentials().match_type,
            affiliations::MatchType::kPSL);
  EXPECT_THAT(GetAllLoginsSync(store_.get()),
              HasOnlySavedAndBlocklistedForms(saved_match, blocklisted_form));
}

INSTANTIATE_TEST_SUITE_P(,
                         PasswordManagerBlocklistedOriginTest,
                         ::testing::Bool());

enum class PredictionSource {
  ID_ATTRIBUTE = 0,
  NAME_ATTRIBUTE = 1,
  AUTOCOMPLETE = 2,
  SERVER = 3
};

class PasswordManagerWithOtpVariationsTest
    : public PasswordManagerTestBase,
      public testing::WithParamInterface<std::tuple<
          /*saved_form.username=*/std::u16string,
          /*saved_form.password=*/std::optional<std::u16string>,
          /*another_saved_form.password_value=*/std::optional<std::u16string>,
          /*one_time_code_form.username_value=*/std::u16string,
          PredictionSource>> {
 protected:
  bool ShouldEnableAccountStorage() const override {
    // These tests are not interested in any account-store behavior differences,
    // so it's not worth adding one more test parameter.
    return true;
  }

  const std::u16string test_form_password_element_ = u"one-time-code";
  const std::u16string test_form_otp_value_ = u"123456";
  const std::u16string test_form_username_element_ = u"username";
};

// Tests that only filling and saving fallbacks are available for a field
// classified as an OTP field. The test is similar to non-parametrized
// FillingAndSavingFallbacksOnOtpForm*, but tries many different circumstances.
// TODO: b/40262430 - Simplify or rewrite the test.
TEST_P(PasswordManagerWithOtpVariationsTest,
       FillingAndSavingFallbacksOnOtpForm) {
  auto [saved_form_username, saved_form_password, another_saved_form_password,
        one_time_code_form_username_value, prediction_type] = GetParam();
  PasswordFormManager::set_wait_for_server_predictions_for_filling(
      prediction_type == PredictionSource::SERVER);

  EXPECT_CALL(client_, IsSavingAndFillingEnabled(_, _))
      .WillRepeatedly(Return(true));
  std::optional<PasswordForm> saved_form;
  std::optional<PasswordForm> another_saved_form;
  // No saved password means no saved credential.
  if (saved_form_password.has_value()) {
    saved_form = PasswordForm();
    saved_form.value().url = test_form_url_;
    saved_form.value().signon_realm = test_signon_realm_;
    saved_form.value().username_value = saved_form_username;
    saved_form.value().password_value =
        PasswordString(std::move(saved_form_password.value()));
    store_->AddLogin(password_manager::FromPasswordForm(saved_form.value()));

    // To avoid complex logic in tests (go/unit-testing-practices#logic),
    // only add the second credential if the first is added.
    if (another_saved_form_password.has_value()) {
      another_saved_form = PasswordForm();
      another_saved_form.value().url = test_form_url_;
      another_saved_form.value().signon_realm = test_signon_realm_;
      another_saved_form.value().username_value = u"another_username";
      another_saved_form.value().password_value =
          PasswordString(std::move(another_saved_form_password.value()));
      store_->AddLogin(
          password_manager::FromPasswordForm(another_saved_form.value()));
    } else {
      another_saved_form = std::nullopt;
    }
  }

  PasswordForm one_time_code_form;
  one_time_code_form.url = test_form_url_;
  one_time_code_form.signon_realm = test_signon_realm_;
  one_time_code_form.form_data.set_url(test_form_url_);
  one_time_code_form.form_data.set_renderer_id(FormRendererId(10));

  const bool otp_form_has_username = one_time_code_form_username_value != u"";
  if (otp_form_has_username) {
    one_time_code_form.username_value = one_time_code_form_username_value;
    one_time_code_form.username_element = test_form_username_element_;
    FormFieldData username_field;
    username_field.set_name(test_form_username_element_);
    username_field.set_value(one_time_code_form_username_value);
    username_field.set_form_control_type(autofill::FormControlType::kInputText);
    username_field.set_renderer_id(FieldRendererId(1));
    test_api(one_time_code_form.form_data).Append(username_field);
  }

  FormFieldData otp_field;
  otp_field.set_value(test_form_otp_value_);
  otp_field.set_form_control_type(autofill::FormControlType::kInputPassword);
  otp_field.set_renderer_id(FieldRendererId(2));
  test_api(one_time_code_form.form_data).Append(otp_field);
  switch (prediction_type) {
    case PredictionSource::ID_ATTRIBUTE:
      test_api(one_time_code_form.form_data)
          .field(otp_form_has_username)
          .set_id_attribute(test_form_password_element_);
      break;
    case PredictionSource::NAME_ATTRIBUTE:
      test_api(one_time_code_form.form_data)
          .field(otp_form_has_username)
          .set_name_attribute(test_form_password_element_);
      break;
    case PredictionSource::AUTOCOMPLETE:
      test_api(one_time_code_form.form_data)
          .field(otp_form_has_username)
          .set_autocomplete_attribute(
              base::UTF16ToUTF8(test_form_password_element_));
      break;
    case PredictionSource::SERVER:
      manager()->ProcessAutofillPredictions(
          driver_, one_time_code_form.form_data,
          CreateServerPredictions(
              one_time_code_form.form_data,
              {{otp_form_has_username ? 1 : 0, FieldType::NOT_PASSWORD}}));
      break;
  }

  PasswordFormFillData form_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillRepeatedly(SaveArg<0>(&form_data));

  manager()->OnPasswordFormsParsed(&driver_, {one_time_code_form.form_data});
  task_environment_.RunUntilIdle();

  // Unless the source of classification is a server prediction, manual filling
  // fallback must be available.
  if (prediction_type == PredictionSource::SERVER) {
    EXPECT_THAT(form_data.preferred_login.username_value, IsEmpty());
    EXPECT_THAT(form_data.preferred_login.password_value, IsEmpty());
  } else if (another_saved_form.has_value()) {
    // Two credentials are present, one of them is picked.
    if (saved_form.value().username_value ==
        form_data.preferred_login.username_value) {
      EXPECT_TRUE(saved_form.value().password_value ==
                  form_data.preferred_login.password_value);
    } else if (another_saved_form.value().username_value ==
               form_data.preferred_login.username_value) {
      EXPECT_TRUE(another_saved_form.value().password_value ==
                  form_data.preferred_login.password_value);
    } else {
      ADD_FAILURE() << "No manual filling fallback available";
    }
  } else if (saved_form.has_value()) {
    EXPECT_EQ(saved_form.value().username_value,
              form_data.preferred_login.username_value);
    EXPECT_EQ(saved_form.value().password_value,
              form_data.preferred_login.password_value);
  } else {
    EXPECT_EQ(form_data.preferred_login.username_value, u"");
    EXPECT_EQ(form_data.preferred_login.password_value, u"");
  }
  // Check that no automatic filling available.
  EXPECT_TRUE(form_data.username_element_renderer_id.is_null());
  EXPECT_TRUE(form_data.password_element_renderer_id.is_null());
  // Check that saving fallback is available, unless the source of
  // classification is a server prediction.
  std::unique_ptr<PasswordFormManagerForUI> form_manager_to_save;
  if (prediction_type == PredictionSource::SERVER) {
    EXPECT_CALL(client_, ShowManualFallbackForSaving).Times(0);
  } else {
    EXPECT_CALL(client_, ShowManualFallbackForSaving)
        .WillOnce(MoveArg<0>(&form_manager_to_save));
  }
  manager()->OnInformAboutUserInput(&driver_, one_time_code_form.form_data);
  if (prediction_type == PredictionSource::SERVER) {
    ASSERT_FALSE(form_manager_to_save);
    return;
  }
  ASSERT_TRUE(form_manager_to_save);

  PasswordForm expected_pending_form;
  if (otp_form_has_username
          ? (saved_form.has_value() &&
             one_time_code_form_username_value == saved_form_username)
          : saved_form.has_value()) {
    // If there is no username or the username matches existing credential,
    // password manager tries to update the existing credential. If a user
    // clicks a manual fallback for updating, update password bubble is shown.
    expected_pending_form = saved_form.value();
  } else {
    // No matching credential in password manager. If a user clicks a manual
    // fallback for saving, save password bubble is shown.
    expected_pending_form = one_time_code_form;

    // Set values that is expected from parsing |form_data|.
    expected_pending_form.password_element_renderer_id = FieldRendererId(2);
    expected_pending_form.password_value =
        PasswordString(std::u16string(test_form_otp_value_));
    if (otp_form_has_username) {
      expected_pending_form.username_value = one_time_code_form_username_value;
      expected_pending_form.username_element = test_form_username_element_;
    }
  }
  // Just in case a user uses the manual fallback for saving, the otp value will
  // be saved as password.
  expected_pending_form.password_value =
      PasswordString(std::u16string(test_form_otp_value_));
  expected_pending_form.only_for_fallback = true;
  EXPECT_THAT(form_manager_to_save->GetPendingCredentials(),
              FormMatches(expected_pending_form));

  // Check that neither save or update prompt is shown automatically.
  EXPECT_CALL(client_, PromptUserToSaveOrUpdatePassword).Times(0);
  OnPasswordFormSubmitted(one_time_code_form.form_data);
  manager()->DidNavigateMainFrame(true);
  manager()->OnPasswordFormsRendered(&driver_, {});
  task_environment_.RunUntilIdle();
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PasswordManagerWithOtpVariationsTest,
    testing::Combine(testing::Values(u"", u"username"),
                     testing::Values(u"password", std::nullopt),
                     testing::Values(u"another_password", std::nullopt),
                     testing::Values(u"", u"username", u"+1 650 000 000"),
                     testing::Values(PredictionSource::ID_ATTRIBUTE,
                                     PredictionSource::NAME_ATTRIBUTE,
                                     PredictionSource::AUTOCOMPLETE,
                                     PredictionSource::SERVER)));

}  // namespace password_manager
