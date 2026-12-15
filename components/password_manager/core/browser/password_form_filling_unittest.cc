// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_form_filling.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_mock_time_task_runner.h"
#include "build/build_config.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/password_form_fill_data.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/mock_webauthn_credentials_delegate.h"
#include "components/password_manager/core/browser/password_change/mock_password_change_service.h"
#include "components/password_manager/core/browser/password_change/password_change_service_interface.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_metrics_recorder.h"
#include "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/sync/test/test_sync_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

class PrefService;

using autofill::FieldRendererId;
using autofill::FormData;
using autofill::FormRendererId;
using autofill::PasswordFormFillData;
using testing::_;
using testing::Return;
using testing::ReturnRef;
using testing::SaveArg;
using url::Origin;
using Store = password_manager::PasswordForm::Store;

namespace password_manager {
namespace {

constexpr char16_t kPreferredUsername[] = u"test@gmail.com";
constexpr char16_t kPreferredPassword[] = u"password";

class MockPasswordManagerDriver : public StubPasswordManagerDriver {
 public:
  MOCK_METHOD(DriverId, GetId, (), (const, override));
  MOCK_METHOD(void,
              PropagateFillDataOnParsingCompletion,
              (const PasswordFormFillData&),
              (override));
  MOCK_METHOD(void, InformNoSavedCredentials, (bool), (override));
  MOCK_METHOD(const url::Origin&,
              GetLastCommittedOrigin,
              (),
              (const, override));
  MOCK_METHOD(bool, HasCrossOriginAncestor, (), (const, override));
};

class MockPasswordManagerClient : public StubPasswordManagerClient {
 public:
  MOCK_METHOD(void,
              PasswordWasAutofilled,
              (base::span<const StoredCredential>,
               const Origin&,
               (base::span<const StoredCredential>),
               bool was_autofilled_on_pageload),
              (override));
  MOCK_METHOD(bool,
              IsSavingAndFillingEnabled,
              (const url::Origin&, base::optional_ref<const GURL>),
              (const, override));
  MOCK_METHOD(bool, IsCommittedMainFrameSecure, (), (const, override));
  MOCK_METHOD(MockWebAuthnCredentialsDelegate*,
              GetWebAuthnCredentialsDelegateForDriver,
              (PasswordManagerDriver*),
              (override));
  MOCK_METHOD(MockPasswordFeatureManager*,
              GetPasswordFeatureManager,
              (),
              (const, override));
  MOCK_METHOD(Origin, GetLastCommittedOrigin, (), (const, override));
  MOCK_METHOD(PasswordChangeServiceInterface*,
              GetPasswordChangeService,
              (),
              (const, override));
  MOCK_METHOD(bool, IsPasswordChangeOngoing, (), (override));
#if !BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(bool, IsActorTaskActive, (), (const, override));
  MOCK_METHOD(bool, HasActorTaskOnTab, (), (const, override));
#endif
  MOCK_METHOD(const GURL&, GetLastCommittedURL, (), (const, override));
  MOCK_METHOD(PasswordStoreInterface*,
              GetProfilePasswordStore,
              (),
              (const, override));
  MOCK_METHOD(PasswordStoreInterface*,
              GetAccountPasswordStore,
              (),
              (const, override));
  MOCK_METHOD(syncer::SyncService*, GetSyncService, (), (const, override));
};

PasswordFormFillData::LoginCollection::const_iterator FindPasswordByUsername(
    const std::vector<autofill::PasswordAndMetadata>& logins,
    const std::u16string& username) {
  return std::ranges::find(logins, username,
                           &autofill::PasswordAndMetadata::username_value);
}

inline LikelyFormFilling SendFillInformationToRenderer(
    PasswordManagerClient* client,
    PasswordManagerDriver* driver,
    const PasswordForm& observed_form,
    const std::vector<PasswordForm>& best_matches,
    const std::vector<PasswordForm>& federated_matches,
    const PasswordForm* preferred_match,
    PasswordFormMetricsRecorder* metrics_recorder,
    bool webauthn_suggestions_available,
    base::span<autofill::FieldRendererId> suggestion_banned_fields) {
  std::vector<StoredCredential> best = FromPasswordForms(best_matches);
  std::vector<StoredCredential> fed = FromPasswordForms(federated_matches);
  std::optional<StoredCredential> pref =
      preferred_match ? std::make_optional(FromPasswordForm(*preferred_match))
                      : std::nullopt;
  return password_manager::SendFillInformationToRenderer(
      client, driver, observed_form, best, fed, pref ? &*pref : nullptr,
      metrics_recorder, webauthn_suggestions_available,
      suggestion_banned_fields);
}

}  // namespace

class PasswordFormFillingTest : public testing::Test {
 public:
  PasswordFormFillingTest() {
    ON_CALL(client_, IsCommittedMainFrameSecure()).WillByDefault(Return(true));
    ON_CALL(client_, GetLastCommittedOrigin())
        .WillByDefault(
            Return(Origin::Create(GURL("https://accounts.google.com"))));
    driver_origin_ = Origin::Create(GURL("https://accounts.google.com"));
    ON_CALL(driver_, GetLastCommittedOrigin())
        .WillByDefault(ReturnRef(driver_origin_));

    observed_form_.url = GURL("https://accounts.google.com/a/LoginAuth");
    observed_form_.action = GURL("https://accounts.google.com/a/Login");
    observed_form_.username_element = u"Email";
    observed_form_.username_element_renderer_id =
        autofill::FieldRendererId(100);
    observed_form_.password_element = u"Passwd";
    observed_form_.password_element_renderer_id =
        autofill::FieldRendererId(101);
    observed_form_.submit_element = u"signIn";
    observed_form_.signon_realm = "https://accounts.google.com";
    observed_form_.form_data.set_name(u"the-form-name");

    saved_match_ = observed_form_;
    saved_match_.url = GURL("https://accounts.google.com/a/ServiceLoginAuth");
    saved_match_.action = GURL("https://accounts.google.com/a/ServiceLogin");
    saved_match_.username_value = u"test@gmail.com";
    saved_match_.password_value = PasswordString(u"test1");
    saved_match_.SetPasswordBackupNote(u"backup_password");
    saved_match_.match_type = affiliations::MatchType::kExact;

    psl_saved_match_ = saved_match_;
    psl_saved_match_.match_type = affiliations::MatchType::kPSL;
    psl_saved_match_.url =
        GURL("https://m.accounts.google.com/a/ServiceLoginAuth");
    psl_saved_match_.action = GURL("https://m.accounts.google.com/a/Login");
    psl_saved_match_.signon_realm = "https://m.accounts.google.com";

    metrics_recorder_ = base::MakeRefCounted<PasswordFormMetricsRecorder>(
        true, client_.GetUkmSourceId(), /*pref_service=*/nullptr,
        client_.GetProfileMetricsService());

    ON_CALL(client_, GetWebAuthnCredentialsDelegateForDriver)
        .WillByDefault(Return(&webauthn_credentials_delegate_));
    ON_CALL(client_, GetPasswordFeatureManager)
        .WillByDefault(Return(&feature_manager_));
    ON_CALL(client_, GetPasswordChangeService)
        .WillByDefault(Return(&password_change_service_));
    ON_CALL(client_, GetSyncService()).WillByDefault(Return(&sync_service_));
  }

 protected:
  syncer::TestSyncService sync_service_;
  MockPasswordManagerDriver driver_;
  MockPasswordManagerClient client_;
  MockPasswordChangeService password_change_service_;
  PasswordForm observed_form_;
  PasswordForm saved_match_;
  PasswordForm psl_saved_match_;
  scoped_refptr<PasswordFormMetricsRecorder> metrics_recorder_;
  const std::vector<PasswordForm> federated_matches_;
  MockWebAuthnCredentialsDelegate webauthn_credentials_delegate_;
  testing::NiceMock<MockPasswordFeatureManager> feature_manager_;
  url::Origin driver_origin_;
};

TEST_F(PasswordFormFillingTest, NoSavedCredentials) {
  std::vector<PasswordForm> best_matches;

  EXPECT_CALL(driver_, InformNoSavedCredentials);
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion).Times(0);

  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches_,
      nullptr, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});
  EXPECT_EQ(LikelyFormFilling::kNoFilling, likely_form_filling);
}

TEST_F(PasswordFormFillingTest, Autofill) {
  std::vector<PasswordForm> best_matches;
  best_matches.push_back(saved_match_);
  PasswordForm another_saved_match = saved_match_;
  another_saved_match.username_value += u"1";
  another_saved_match.password_value =
      PasswordString(another_saved_match.password_value.value() + u"1");
  // Reset the backup password
  another_saved_match.SetPasswordBackupNote(u"");
  best_matches.push_back(another_saved_match);

  EXPECT_CALL(driver_, InformNoSavedCredentials).Times(0);
  PasswordFormFillData fill_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillOnce(SaveArg<0>(&fill_data));
  EXPECT_CALL(client_, PasswordWasAutofilled);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(feature_manager_, IsBiometricAuthenticationBeforeFillingEnabled)
      .WillOnce(Return(true));
#endif

  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches_,
      &saved_match_, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});

  // On Android, Mac and Win authentication will prevent autofilling credentials
  // on page load. On iOS Reauth is always required.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
  EXPECT_TRUE(fill_data.wait_for_username);
#else
  EXPECT_EQ(LikelyFormFilling::kFillOnPageLoad, likely_form_filling);
  EXPECT_FALSE(fill_data.wait_for_username);
#endif

  // Check that the message to the renderer (i.e. |fill_data|) is filled
  // correctly.
  EXPECT_EQ(observed_form_.url, fill_data.url);
  EXPECT_EQ(saved_match_.username_value,
            fill_data.preferred_login.username_value);
  EXPECT_EQ(saved_match_.password_value,
            fill_data.preferred_login.password_value);
  ASSERT_TRUE(fill_data.preferred_login.backup_password_value.has_value());
  EXPECT_EQ(saved_match_.GetPasswordBackup(),
            fill_data.preferred_login.backup_password_value);

  // Check that information about non-preferred best matches is filled.
  ASSERT_EQ(1u, fill_data.additional_logins.size());
  EXPECT_EQ(another_saved_match.username_value,
            fill_data.additional_logins.begin()->username_value);
  EXPECT_EQ(another_saved_match.password_value,
            fill_data.additional_logins.begin()->password_value);
  EXPECT_FALSE(
      fill_data.additional_logins.begin()->backup_password_value.has_value());
  // Realm is empty for non-psl match.
  EXPECT_TRUE(fill_data.additional_logins.begin()->realm.empty());
}

TEST_F(PasswordFormFillingTest, TestFillOnLoadSuggestion) {
  const struct {
    const char* description;
    bool new_password_present;
    bool current_password_present;
  } kTestCases[] = {
      {
          .description = "No new, some current",
          .new_password_present = false,
          .current_password_present = true,
      },
      {
          .description = "No current, some new",
          .new_password_present = true,
          .current_password_present = false,
      },
      {
          .description = "Both",
          .new_password_present = true,
          .current_password_present = true,
      },
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.description);
    std::vector<PasswordForm> best_matches = {saved_match_};

    PasswordForm observed_form = observed_form_;
    if (test_case.new_password_present) {
      observed_form.new_password_element = u"New Passwd";
      observed_form.new_password_element_renderer_id =
          autofill::FieldRendererId(125);
    }
    if (!test_case.current_password_present) {
      observed_form.password_element.clear();
      observed_form.password_element_renderer_id = autofill::FieldRendererId();
    }

    PasswordFormFillData fill_data;
    EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
        .WillOnce(SaveArg<0>(&fill_data));
    EXPECT_CALL(client_, PasswordWasAutofilled);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
    EXPECT_CALL(feature_manager_, IsBiometricAuthenticationBeforeFillingEnabled)
        .WillOnce(Return(true));
#endif

    LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
        &client_, &driver_, observed_form, best_matches, federated_matches_,
        &saved_match_, metrics_recorder_.get(),
        /*webauthn_suggestions_available=*/false,
        /*suggestion_banned_fields=*/{});

    // In all cases where a current password exists, fill on load should be
    // permitted. Otherwise, the renderer will not fill anyway and return
    // kFillOnAccountSelect.
    if (test_case.current_password_present) {
      // On Android, Mac and Win authentication will prevent autofilling
      // credentials on page load. On iOS Reauth is always required.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
      EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
#else
      EXPECT_EQ(LikelyFormFilling::kFillOnPageLoad, likely_form_filling);
#endif
    } else {
      EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
    }
  }
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST_F(PasswordFormFillingTest, FillWithOnlyWebAuthnCredentials) {
  observed_form_.accepts_webauthn_credentials = true;
  std::vector<PasswordForm> best_matches = {saved_match_};

  EXPECT_CALL(client_, PasswordWasAutofilled);
  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches_,
      &saved_match_, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});
  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
}
#endif

// Test autofill when username and password are prefilled. Check that we not
// overwrite values in the form if username doesn't look like a placeholder.
// Skip for Android and iOS since it uses touch to fill, meaning placeholders
// will never be overwritten.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST_F(PasswordFormFillingTest, TestFillOnLoadSuggestionWithPrefill) {
  PasswordForm preferred_match = saved_match_;
  std::vector<PasswordForm> best_matches = {preferred_match};

  PasswordForm observed_form = observed_form_;
  // Set username to match preferred match
  observed_form.username_value = preferred_match.username_value;
  // Set a different password than saved
  observed_form.password_value = PasswordString(u"New Passwd");

  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion);
  EXPECT_CALL(client_, PasswordWasAutofilled);

  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form, best_matches, federated_matches_,
      &preferred_match, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});

  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
}
#endif

TEST_F(PasswordFormFillingTest, AutofillPSLMatch) {
  std::vector<PasswordForm> best_matches = {psl_saved_match_};

  EXPECT_CALL(driver_, InformNoSavedCredentials).Times(0);
  PasswordFormFillData fill_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillOnce(SaveArg<0>(&fill_data));
  EXPECT_CALL(client_, PasswordWasAutofilled);

  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches_,
      &psl_saved_match_, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});
  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);

  // Check that the message to the renderer (i.e. |fill_data|) is filled
  // correctly.
  EXPECT_EQ(observed_form_.url, fill_data.url);
  EXPECT_TRUE(fill_data.wait_for_username);
  EXPECT_EQ(observed_form_.username_element_renderer_id,
            fill_data.username_element_renderer_id);
  EXPECT_EQ(observed_form_.password_element_renderer_id,
            fill_data.password_element_renderer_id);
  EXPECT_EQ(psl_saved_match_.signon_realm, fill_data.preferred_login.realm);
  EXPECT_EQ(saved_match_.username_value,
            fill_data.preferred_login.username_value);
  EXPECT_EQ(saved_match_.password_value,
            fill_data.preferred_login.password_value);
}

TEST_F(PasswordFormFillingTest, NoAutofillOnHttp) {
  PasswordForm observed_http_form = observed_form_;
  observed_http_form.url = GURL("http://accounts.google.com/a/LoginAuth");
  observed_http_form.action = GURL("http://accounts.google.com/a/Login");
  observed_http_form.signon_realm = "http://accounts.google.com";

  PasswordForm saved_http_match = saved_match_;
  saved_http_match.url = GURL("http://accounts.google.com/a/ServiceLoginAuth");
  saved_http_match.action = GURL("http://accounts.google.com/a/ServiceLogin");
  saved_http_match.signon_realm = "http://accounts.google.com";

  ON_CALL(client_, GetLastCommittedOrigin)
      .WillByDefault(
          Return(Origin::Create(GURL(observed_http_form.signon_realm))));
  driver_origin_ = Origin::Create(GURL(observed_http_form.signon_realm));

  ASSERT_FALSE(GURL(saved_http_match.signon_realm).SchemeIsCryptographic());
  std::vector<PasswordForm> best_matches = {saved_http_match};

#if !BUILDFLAG(IS_IOS) && !defined(ANDROID)
  EXPECT_CALL(client_, IsCommittedMainFrameSecure).WillOnce(Return(false));
#endif
  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_http_form, best_matches, federated_matches_,
      &saved_http_match, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});
  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(PasswordFormFillingTest, TouchToFill) {
  std::vector<PasswordForm> best_matches = {saved_match_};

  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches_,
      &saved_match_, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});
  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
}
#endif

TEST_F(PasswordFormFillingTest, AutofillAffiliatedWebMatch) {
  base::HistogramTester histogram_tester;
  // Create a match from the database that matches using affiliation.
  PasswordForm affiliated_match;
  affiliated_match.url = GURL("https://fooo.com/");
  affiliated_match.username_value = u"test@gmail.com";
  affiliated_match.password_value = PasswordString(u"test1");
  affiliated_match.signon_realm = "https://fooo.com/";
  affiliated_match.match_type = affiliations::MatchType::kAffiliated;

  std::vector<PasswordForm> best_matches = {affiliated_match};

  EXPECT_CALL(driver_, InformNoSavedCredentials).Times(0);
  PasswordFormFillData fill_data;
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion)
      .WillOnce(SaveArg<0>(&fill_data));
  EXPECT_CALL(client_, PasswordWasAutofilled);

  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches_,
      &affiliated_match, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});
  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);

  // Check that the message to the renderer (i.e. |fill_data|) is filled
  // correctly.
  EXPECT_EQ(observed_form_.url, fill_data.url);
  EXPECT_TRUE(fill_data.wait_for_username);
  EXPECT_EQ(affiliated_match.signon_realm, fill_data.preferred_login.realm);
  EXPECT_EQ(saved_match_.username_value,
            fill_data.preferred_login.username_value);
  EXPECT_EQ(saved_match_.password_value,
            fill_data.preferred_login.password_value);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.MatchedFormType",
      PasswordFormMetricsRecorder::MatchedFormType::kAffiliatedWebsites, 1);
}

// Exclude Android and iOS, because there credentials are not filled on
// the page load in any case.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

TEST_F(PasswordFormFillingTest, NoFillOnPageloadWithCrossOriginAncestor) {
  base::HistogramTester histogram_tester;

  ASSERT_EQ(client_.GetLastCommittedOrigin(), driver_.GetLastCommittedOrigin());

  // But driver has cross-origin ancestor.
  EXPECT_CALL(driver_, HasCrossOriginAncestor).WillOnce(Return(true));

  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect,
            SendFillInformationToRenderer(
                &client_, &driver_, observed_form_, {{saved_match_}},
                federated_matches_, &saved_match_, metrics_recorder_.get(),
                /*webauthn_suggestions_available=*/false,
                /*suggestion_banned_fields=*/{}));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FirstWaitForUsernameReason",
      PasswordFormMetricsRecorder::WaitForUsernameReason::kCrossOriginIframe,
      1);
}

TEST_F(PasswordFormFillingTest, NoFillOnPageloadForSingleUsernameForm) {
  base::HistogramTester histogram_tester;
  // Remove the password element from the observed form.
  observed_form_.password_element_renderer_id = FieldRendererId();

  std::vector<PasswordForm> best_matches = {saved_match_};
  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches_,
      &saved_match_, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});
  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FirstWaitForUsernameReason",
      PasswordFormMetricsRecorder::WaitForUsernameReason::kSingleUsernameForm,
      1);
}

TEST_F(PasswordFormFillingTest, NoFillOnPageLoadWhileActorTaskIsActive) {
  base::HistogramTester histogram_tester;
  std::vector<PasswordForm> best_matches = {saved_match_};
  const std::vector<PasswordForm> federated_matches = {};
  ON_CALL(client_, IsActorTaskActive).WillByDefault(Return(false));
  EXPECT_CALL(client_, HasActorTaskOnTab).WillOnce(Return(true));
  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches,
      &saved_match_, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});
  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FirstWaitForUsernameReason",
      PasswordFormMetricsRecorder::WaitForUsernameReason::kActorTaskOngoing, 1);
}

TEST_F(PasswordFormFillingTest, NoFillOnPageLoadWhileChangingPassword) {
  base::HistogramTester histogram_tester;
  std::vector<PasswordForm> best_matches = {saved_match_};
  const std::vector<PasswordForm> federated_matches = {};

  EXPECT_CALL(client_, IsPasswordChangeOngoing).WillOnce(Return(true));
  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches,
      &saved_match_, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});
  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FirstWaitForUsernameReason",
      PasswordFormMetricsRecorder::WaitForUsernameReason::
          kPasswordChangeOngoing,
      1);
}

TEST_F(PasswordFormFillingTest, NoFillOnPageLoadForLeakedPassword) {
  base::HistogramTester histogram_tester;
  saved_match_.change_password_url =
      GURL("https://example.com/.well-known/change-password/");
  saved_match_.password_issues = {{password_manager::InsecureType::kLeaked,
                                   password_manager::InsecurityMetadata()}};

  std::vector<PasswordForm> best_matches = {saved_match_};
  const std::vector<PasswordForm> federated_matches = {};

  EXPECT_CALL(client_, IsPasswordChangeOngoing).WillOnce(Return(false));
  EXPECT_CALL(password_change_service_, IsPasswordChangeAvailable)
      .WillRepeatedly(testing::Return(true));
  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches,
      &saved_match_, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});
  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FirstWaitForUsernameReason",
      PasswordFormMetricsRecorder::WaitForUsernameReason::
          kPasswordChangeOngoing,
      1);
}

TEST_F(PasswordFormFillingTest,
       NoFillOnPageLoadWithMarkAllCredentialsAsLeaked) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kMarkAllCredentialsAsLeaked};
  base::HistogramTester histogram_tester;
  saved_match_.change_password_url =
      GURL("https://example.com/.well-known/change-password/");

  std::vector<PasswordForm> best_matches = {saved_match_};
  const std::vector<PasswordForm> federated_matches = {};

  EXPECT_CALL(client_, IsPasswordChangeOngoing).WillOnce(Return(false));
  EXPECT_CALL(password_change_service_, IsPasswordChangeAvailable)
      .WillRepeatedly(testing::Return(true));
  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches,
      &saved_match_, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});
  EXPECT_EQ(LikelyFormFilling::kFillOnAccountSelect, likely_form_filling);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FirstWaitForUsernameReason",
      PasswordFormMetricsRecorder::WaitForUsernameReason::
          kPasswordChangeOngoing,
      1);
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
TEST_F(PasswordFormFillingTest,
       SendFillInformationToRenderer_ZeroMatches_TrustedVaultKeyNeeded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPasswordSignInInContextErrorResolution);

  const GURL test_url("https://example.com/login");
  observed_form_.url = test_url;
  observed_form_.action = GURL("https://example.com/login_action");
  observed_form_.signon_realm = "https://example.com/";
  driver_origin_ = Origin::Create(test_url);
  EXPECT_CALL(client_, GetLastCommittedURL).WillRepeatedly(ReturnRef(test_url));

  auto mock_account_store = base::MakeRefCounted<MockPasswordStoreInterface>();
  EXPECT_CALL(client_, GetAccountPasswordStore)
      .WillRepeatedly(Return(mock_account_store.get()));
  EXPECT_CALL(*mock_account_store, GetError)
      .WillRepeatedly(Return(ActionableError::kTrustedVaultKeyNeeded));

  EXPECT_CALL(driver_, InformNoSavedCredentials(
                           /*should_show_popup_without_passwords=*/true));
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion).Times(0);
  EXPECT_CALL(client_, PasswordWasAutofilled).Times(0);

  std::vector<PasswordForm> best_matches;
  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, observed_form_, best_matches, federated_matches_,
      nullptr, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});

  EXPECT_EQ(LikelyFormFilling::kNoFilling, likely_form_filling);
}

TEST_F(PasswordFormFillingTest,
       SendFillInformationToRenderer_ZeroMatches_SingleUsernameForm) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPasswordSignInInContextErrorResolution);

  const GURL test_url("https://example.com/login");
  PasswordForm single_username_form = observed_form_;
  single_username_form.url = test_url;
  single_username_form.action = GURL("https://example.com/login_action");
  single_username_form.signon_realm = "https://example.com/";
  single_username_form.password_element_renderer_id = FieldRendererId();
  driver_origin_ = Origin::Create(test_url);
  EXPECT_CALL(client_, GetLastCommittedURL).WillRepeatedly(ReturnRef(test_url));

  auto mock_account_store = base::MakeRefCounted<MockPasswordStoreInterface>();
  EXPECT_CALL(client_, GetAccountPasswordStore)
      .WillRepeatedly(Return(mock_account_store.get()));
  EXPECT_CALL(*mock_account_store, GetError)
      .WillRepeatedly(Return(ActionableError::kTrustedVaultKeyNeeded));

  EXPECT_CALL(driver_, InformNoSavedCredentials(
                           /*should_show_popup_without_passwords=*/true));
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion).Times(0);

  std::vector<PasswordForm> best_matches;
  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, single_username_form, best_matches,
      federated_matches_, nullptr, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});

  EXPECT_EQ(LikelyFormFilling::kNoFilling, likely_form_filling);
}

TEST_F(PasswordFormFillingTest,
       SendFillInformationToRenderer_ZeroMatches_SignUpForm_Suppressed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPasswordSignInInContextErrorResolution);

  const GURL test_url("https://example.com/signup");
  PasswordForm signup_form = observed_form_;
  signup_form.url = test_url;
  signup_form.action = GURL("https://example.com/signup_action");
  signup_form.signon_realm = "https://example.com/";
  signup_form.password_element_renderer_id = FieldRendererId();
  signup_form.new_password_element_renderer_id = FieldRendererId(102);
  signup_form.confirmation_password_element_renderer_id = FieldRendererId(103);
  driver_origin_ = Origin::Create(test_url);
  EXPECT_CALL(client_, GetLastCommittedURL).WillRepeatedly(ReturnRef(test_url));

  auto mock_account_store = base::MakeRefCounted<MockPasswordStoreInterface>();
  EXPECT_CALL(client_, GetAccountPasswordStore)
      .WillRepeatedly(Return(mock_account_store.get()));
  EXPECT_CALL(*mock_account_store, GetError)
      .WillRepeatedly(Return(ActionableError::kTrustedVaultKeyNeeded));

  EXPECT_CALL(driver_, InformNoSavedCredentials(
                           /*should_show_popup_without_passwords=*/false));
  EXPECT_CALL(driver_, PropagateFillDataOnParsingCompletion).Times(0);

  std::vector<PasswordForm> best_matches;
  LikelyFormFilling likely_form_filling = SendFillInformationToRenderer(
      &client_, &driver_, signup_form, best_matches, federated_matches_,
      nullptr, metrics_recorder_.get(),
      /*webauthn_suggestions_available=*/false,
      /*suggestion_banned_fields=*/{});

  EXPECT_EQ(LikelyFormFilling::kNoFilling, likely_form_filling);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

// Tests that the when there is a single preferred match, and no extra
// matches, the PasswordFormFillData is filled in correctly.
TEST(PasswordFormFillDataTest, TestSinglePreferredMatch) {
  // Create the current form on the page.
  PasswordForm form_on_page;
  form_on_page.url = GURL("https://foo.com/");
  form_on_page.action = GURL("https://foo.com/login");
  form_on_page.username_element = u"username";
  form_on_page.username_value = kPreferredUsername;
  form_on_page.password_element = u"password";
  form_on_page.password_value = PasswordString(kPreferredPassword);
  form_on_page.submit_element = u"";
  form_on_page.signon_realm = "https://foo.com/";
  form_on_page.scheme = PasswordForm::Scheme::kHtml;

  // Create an exact match in the database.
  StoredCredential preferred_match;
  preferred_match.url = GURL("https://foo.com/");
  preferred_match.username_value = kPreferredUsername;
  preferred_match.password_value = PasswordString(kPreferredPassword);
  preferred_match.signon_realm = "https://foo.com/";
  preferred_match.scheme = PasswordForm::Scheme::kHtml;
  preferred_match.match_type = affiliations::MatchType::kExact;

  Origin page_origin = Origin::Create(GURL("https://foo.com/"));

  std::vector<StoredCredential> matches;

  PasswordFormFillData result = CreatePasswordFormFillData(
      form_on_page, matches, &preferred_match, page_origin,
      /*wait_for_username=*/true, /*suggestion_banned_fields=*/{});

  // |wait_for_username| should reflect the |wait_for_username| argument passed
  // to the constructor, which in this case is true.
  EXPECT_TRUE(result.wait_for_username);
  // The preferred realm should be empty since it's the same as the realm of
  // the form.
  EXPECT_EQ(std::string(), result.preferred_login.realm);

  PasswordFormFillData result2 = CreatePasswordFormFillData(
      form_on_page, matches, &preferred_match, page_origin,
      /*wait_for_username=*/false, /*suggestion_banned_fields=*/{});

  // |wait_for_username| should reflect the |wait_for_username| argument passed
  // to the constructor, which in this case is false.
  EXPECT_FALSE(result2.wait_for_username);
}

// Tests that constructing a PasswordFormFillData behaves correctly when there
// is a preferred match that was found using public suffix matching, an
// additional result that also used public suffix matching, and a third result
// that was found without using public suffix matching.
TEST(PasswordFormFillDataTest, TestPublicSuffixDomainMatching) {
  // Create the current form on the page.
  PasswordForm form_on_page;
  form_on_page.url = GURL("https://foo.com/");
  form_on_page.action = GURL("https://foo.com/login");
  form_on_page.username_element = u"username";
  form_on_page.username_value = kPreferredUsername;
  form_on_page.password_element = u"password";
  form_on_page.password_value = PasswordString(kPreferredPassword);
  form_on_page.submit_element = u"";
  form_on_page.signon_realm = "https://foo.com/";
  form_on_page.scheme = PasswordForm::Scheme::kHtml;

  // Create a match from the database that matches using public suffix.
  StoredCredential preferred_match;
  preferred_match.url = GURL("https://mobile.foo.com/");
  preferred_match.username_value = kPreferredUsername;
  preferred_match.password_value = PasswordString(kPreferredPassword);
  preferred_match.signon_realm = "https://foo.com/";
  preferred_match.match_type = affiliations::MatchType::kPSL;
  preferred_match.scheme = PasswordForm::Scheme::kHtml;

  // Create a match that matches exactly.
  StoredCredential exact_match;
  exact_match.url = GURL("https://foo.com/");
  exact_match.username_value = u"test1@gmail.com";
  exact_match.password_value = PasswordString(kPreferredPassword);
  exact_match.signon_realm = "https://foo.com/";
  exact_match.scheme = PasswordForm::Scheme::kHtml;
  exact_match.match_type = affiliations::MatchType::kExact;

  // Create a match that was matched using public suffix.
  StoredCredential public_suffix_match;
  public_suffix_match.url = GURL("https://foo.com/");
  public_suffix_match.username_value = u"test2@gmail.com";
  public_suffix_match.password_value = PasswordString(kPreferredPassword);
  public_suffix_match.match_type = affiliations::MatchType::kPSL;
  public_suffix_match.signon_realm = "https://foo.com/";
  public_suffix_match.scheme = PasswordForm::Scheme::kHtml;

  Origin page_origin = Origin::Create(GURL("https://foo.com/"));

  // Add one exact match and one public suffix match.
  std::vector<StoredCredential> matches;
  matches.push_back(std::move(exact_match));
  matches.push_back(std::move(public_suffix_match));

  PasswordFormFillData result = CreatePasswordFormFillData(
      form_on_page, matches, &preferred_match, page_origin,
      /*wait_for_username=*/true, /*suggestion_banned_fields=*/{});
  EXPECT_TRUE(result.wait_for_username);
  // The preferred realm should match the signon realm from the
  // preferred match so the user can see where the result came from.
  EXPECT_EQ(preferred_match.signon_realm, result.preferred_login.realm);

  // The realm of the exact match should be empty.
  PasswordFormFillData::LoginCollection::const_iterator iter =
      FindPasswordByUsername(result.additional_logins,
                             matches[0].username_value);
  EXPECT_EQ(std::string(), iter->realm);

  // The realm of the public suffix match should be set to the original signon
  // realm so the user can see where the result came from.
  iter = FindPasswordByUsername(result.additional_logins,
                                matches[1].username_value);
  EXPECT_EQ(iter->realm, matches[1].signon_realm);
}

// Tests that the constructing a PasswordFormFillData behaves correctly when
// there is a preferred match that was found using affiliation based matching,
// an additional result that also used affiliation based matching, and a third
// result that was found without using affiliation based matching.
TEST(PasswordFormFillDataTest, TestAffiliationMatch) {
  // Create the current form on the page.
  PasswordForm form_on_page;
  form_on_page.url = GURL("https://foo.com/");
  form_on_page.action = GURL("https://foo.com/login");
  form_on_page.username_element = u"username";
  form_on_page.username_value = kPreferredUsername;
  form_on_page.password_element = u"password";
  form_on_page.password_value = PasswordString(kPreferredPassword);
  form_on_page.submit_element = u"";
  form_on_page.signon_realm = "https://foo.com/";
  form_on_page.scheme = PasswordForm::Scheme::kHtml;

  // Create a match from the database that matches using affiliation.
  StoredCredential preferred_match;
  preferred_match.url = GURL("android://hash@foo.com/");
  preferred_match.username_value = kPreferredUsername;
  preferred_match.password_value = PasswordString(kPreferredPassword);
  preferred_match.signon_realm = "android://hash@foo.com/";
  preferred_match.match_type = affiliations::MatchType::kAffiliated;

  // Create a match that matches exactly.
  StoredCredential exact_match;
  exact_match.url = GURL("https://foo.com/");
  exact_match.username_value = u"test1@gmail.com";
  exact_match.password_value = PasswordString(kPreferredPassword);
  exact_match.signon_realm = "https://foo.com/";
  exact_match.scheme = PasswordForm::Scheme::kHtml;
  exact_match.match_type = affiliations::MatchType::kExact;

  // Create a match that was matched using public suffix, so
  // |is_public_suffix_match| == true.
  StoredCredential affiliated_match;
  affiliated_match.url = GURL("android://hash@foo1.com/");
  affiliated_match.username_value = u"test2@gmail.com";
  affiliated_match.password_value = PasswordString(kPreferredPassword);
  affiliated_match.signon_realm = "https://foo1.com/";
  affiliated_match.scheme = PasswordForm::Scheme::kHtml;
  affiliated_match.match_type = affiliations::MatchType::kAffiliated;

  Origin page_origin = Origin::Create(GURL("https://foo.com/"));

  // Add one exact match and one affiliation based match.
  std::vector<StoredCredential> matches;
  matches.push_back(std::move(exact_match));
  matches.push_back(std::move(affiliated_match));

  PasswordFormFillData result = CreatePasswordFormFillData(
      form_on_page, matches, &preferred_match, page_origin,
      /*wait_for_username=*/false, /*suggestion_banned_fields=*/{});
  EXPECT_FALSE(result.wait_for_username);
  // The preferred realm should match the signon realm from the
  // preferred match so the user can see where the result came from.
  EXPECT_EQ(preferred_match.signon_realm, result.preferred_login.realm);

  // The realm of the exact match should be empty.
  PasswordFormFillData::LoginCollection::const_iterator iter =
      FindPasswordByUsername(result.additional_logins,
                             matches[0].username_value);
  EXPECT_EQ(std::string(), iter->realm);

  // The realm of the affiliation based match should be set to the original
  // signon realm so the user can see where the result came from.
  iter = FindPasswordByUsername(result.additional_logins,
                                matches[1].username_value);
  EXPECT_EQ(iter->realm, matches[1].signon_realm);
}

// Tests that renderer ids are passed correctly.
TEST(PasswordFormFillDataTest, RendererIDs) {
  // Create the current form on the page.
  PasswordForm form_on_page;
  form_on_page.url = GURL("https://foo.com/");
  form_on_page.action = GURL("https://foo.com/login");
  form_on_page.username_element = u"username";
  form_on_page.password_element = u"password";

  // Create an exact match in the database.
  StoredCredential preferred_match;
  preferred_match.url = GURL("https://foo.com/");
  preferred_match.username_value = kPreferredUsername;
  preferred_match.password_value = PasswordString(kPreferredPassword);
  preferred_match.match_type = affiliations::MatchType::kExact;

  // Set renderer id related fields.
  FormData form_data;
  form_data.set_host_frame(autofill::LocalFrameToken(
      base::UnguessableToken::CreateForTesting(98765, 43210)));
  form_data.set_renderer_id(FormRendererId(42));
  form_on_page.form_data = form_data;
  form_on_page.username_element_renderer_id = FieldRendererId(123);
  form_on_page.password_element_renderer_id = FieldRendererId(456);

  Origin page_origin = Origin::Create(GURL("https://foo.com/"));

  PasswordFormFillData result = CreatePasswordFormFillData(
      form_on_page, {}, &preferred_match, page_origin,
      /*wait_for_username=*/true, /*suggestion_banned_fields=*/{});

  EXPECT_EQ(form_data.renderer_id(), result.form_renderer_id);
  EXPECT_EQ(form_on_page.username_element_renderer_id,
            result.username_element_renderer_id);
  EXPECT_EQ(form_on_page.password_element_renderer_id,
            result.password_element_renderer_id);
}

// Tests that nor username nor password fields are set when password element is
// not found.
TEST(PasswordFormFillDataTest, NoPasswordElement) {
  // Create the current form on the page.
  PasswordForm form_on_page;
  form_on_page.url = GURL("https://foo.com/");
  form_on_page.username_element_renderer_id = FieldRendererId(123);
  // Set no password element.
  form_on_page.password_element_renderer_id = FieldRendererId();
  form_on_page.new_password_element_renderer_id = FieldRendererId(456);

  // Create an exact match in the database.
  StoredCredential preferred_match;
  preferred_match.url = GURL("https://foo.com/");
  preferred_match.username_value = kPreferredUsername;
  preferred_match.password_value = PasswordString(kPreferredPassword);
  preferred_match.match_type = affiliations::MatchType::kExact;

  FormData form_data;
  form_data.set_renderer_id(FormRendererId(42));
  form_on_page.form_data = form_data;

  Origin page_origin = Origin::Create(GURL("https://foo.com/"));

  PasswordFormFillData result = CreatePasswordFormFillData(
      form_on_page, {} /* matches */, &preferred_match, page_origin,
      /*wait_for_username=*/true, /*suggestion_banned_fields=*/{});

  // Check that nor username nor password fields are set.
  EXPECT_TRUE(result.username_element_renderer_id.is_null());
  EXPECT_TRUE(result.password_element_renderer_id.is_null());
}

// Tests that the constructing a PasswordFormFillData behaves correctly when
// there is a preferred match that was found using affiliation based matching,
// with app_display_name.
TEST(PasswordFormFillDataTest, TestAffiliationWithAppName) {
  // Create the current form on the page.
  PasswordForm form_on_page;
  form_on_page.url = GURL("https://foo.com/");
  form_on_page.action = GURL("https://foo.com/login");
  form_on_page.username_element = u"username";
  form_on_page.username_value = kPreferredUsername;
  form_on_page.password_element = u"password";
  form_on_page.password_value = PasswordString(kPreferredPassword);
  form_on_page.signon_realm = "https://foo.com/";
  form_on_page.scheme = PasswordForm::Scheme::kHtml;
  form_on_page.match_type = affiliations::MatchType::kExact;

  // Create a match that was matched using affiliation matching.
  StoredCredential affiliated_match;
  affiliated_match.url = GURL("android://hash@foo1.com/");
  affiliated_match.username_value = u"test2@gmail.com";
  affiliated_match.password_value = PasswordString(kPreferredPassword);
  affiliated_match.match_type = affiliations::MatchType::kAffiliated;
  affiliated_match.app_display_name = "Foo";
  affiliated_match.signon_realm = "https://foo1.com/";
  affiliated_match.scheme = PasswordForm::Scheme::kHtml;

  Origin page_origin = Origin::Create(GURL("https://foo.com/"));

  // Add one exact match and one affiliation based match.
  std::vector<StoredCredential> matches;
  matches.push_back(std::move(affiliated_match));

  PasswordFormFillData result = CreatePasswordFormFillData(
      form_on_page, matches, &matches[0], page_origin,
      /*wait_for_username=*/false, /*suggestion_banned_fields=*/{});
  EXPECT_FALSE(result.wait_for_username);
  // The preferred realm should match the app name from the affiliated match so
  // the user can see and understand where the result came from.
  EXPECT_EQ(matches[0].app_display_name, result.preferred_login.realm);
}

// Tests that the constructing a PasswordFormFillData behaves correctly inside
// cross-origin iframes.
TEST(PasswordFormFillDataTest, TestCrossOriginIframe) {
  // Create the current form on the page.
  PasswordForm form_on_page;
  form_on_page.url = GURL("https://foo.com/");
  form_on_page.action = GURL("https://foo.com/login");
  form_on_page.username_element = u"username";
  form_on_page.username_value = kPreferredUsername;
  form_on_page.password_element = u"password";
  form_on_page.password_value = PasswordString(kPreferredPassword);
  form_on_page.signon_realm = "https://foo.com/";
  form_on_page.submit_element = u"";
  form_on_page.scheme = PasswordForm::Scheme::kHtml;
  form_on_page.match_type = affiliations::MatchType::kExact;

  // Create the current form on the page.
  StoredCredential additional_match;
  additional_match.url = GURL("https://foo.com/");
  additional_match.username_value = u"test2@gmail.com";
  additional_match.password_value = PasswordString(kPreferredPassword);
  additional_match.signon_realm = "https://foo.com/";
  additional_match.scheme = PasswordForm::Scheme::kHtml;
  additional_match.match_type = affiliations::MatchType::kExact;

  Origin page_origin = Origin::Create(GURL("https://chromium.com/"));

  // Add one exact match and one affiliation based match.
  std::vector<StoredCredential> matches;
  matches.push_back(std::move(additional_match));

  StoredCredential preferred_match;
  preferred_match.url = GURL("https://foo.com/");
  preferred_match.username_value = kPreferredUsername;
  preferred_match.password_value = PasswordString(kPreferredPassword);
  preferred_match.signon_realm = "https://foo.com/";
  preferred_match.scheme = PasswordForm::Scheme::kHtml;
  preferred_match.match_type = affiliations::MatchType::kExact;

  PasswordFormFillData result = CreatePasswordFormFillData(
      form_on_page, matches, &preferred_match, page_origin,
      /*wait_for_username=*/false, /*suggestion_banned_fields=*/{});
  EXPECT_FALSE(result.wait_for_username);

  // The preferred realm should match the form signon_realm.
  EXPECT_EQ(result.preferred_login.realm, form_on_page.signon_realm);
  // The realm of the additional login match should match the form
  // signon_realm.
  EXPECT_EQ(result.additional_logins[0].realm, form_on_page.signon_realm);
}

// Tests that  constructing a `PasswordFormFillData` sets
// `is_grouped_affiliation` correctly.
TEST(PasswordFormFillDataTest, TestGroupedAffiliation) {
  // Create a match that was matched using grouped matching.
  StoredCredential grouped_match;
  grouped_match.match_type = affiliations::MatchType::kGrouped;

  std::vector<StoredCredential> best;
  best.push_back(std::move(grouped_match));

  PasswordFormFillData result = CreatePasswordFormFillData(
      PasswordForm(), best,
      /*preferred_match=*/&best[0],
      /*main_frame_origin=*/Origin::Create(GURL()),
      /*wait_for_username=*/false, /*suggestion_banned_fields=*/{});
  EXPECT_TRUE(result.preferred_login.is_grouped_affiliation);
}

// Tests that `MaybeClearPasswordValues` clears the passwords of non-exact
// matches (such as grouped credentials) when page-load filling is allowed, and
// clears all passwords when `wait_for_username` is true.
TEST(PasswordFormFillDataTest, MaybeClearPasswordValues) {
  using autofill::PasswordAndMetadata;

  // Create a PasswordFormFillData simulating:
  // - preferred_login: exact match (has password)
  // - additional_logins:
  //   - exact match (realm is empty, has password)
  //   - grouped match (realm is non-empty, has password)
  PasswordFormFillData data;
  data.preferred_login.password_value = u"preferred_password";
  data.password_element_renderer_id =
      FieldRendererId(123);  // Non-fallback form

  PasswordAndMetadata exact_additional;
  exact_additional.realm = "";
  exact_additional.password_value = u"exact_password";
  data.additional_logins.push_back(exact_additional);

  PasswordAndMetadata grouped_additional;
  grouped_additional.realm = "https://grouped.com";
  grouped_additional.password_value = u"grouped_password";
  data.additional_logins.push_back(grouped_additional);

  // Scenario 1: wait_for_username = false (allow auto-fill on page load)
  {
    data.wait_for_username = false;
    PasswordFormFillData result = autofill::MaybeClearPasswordValues(data);

    EXPECT_EQ(u"preferred_password", result.preferred_login.password_value);
    EXPECT_EQ(result.additional_logins[0].password_value, u"exact_password");
    EXPECT_TRUE(result.additional_logins[1].password_value.empty());
  }

  // Scenario 2: wait_for_username = true (wait for user interaction)
  {
    data.wait_for_username = true;
    PasswordFormFillData result = autofill::MaybeClearPasswordValues(data);

    EXPECT_TRUE(result.preferred_login.password_value.empty());
    EXPECT_TRUE(result.additional_logins[0].password_value.empty());
    EXPECT_TRUE(result.additional_logins[1].password_value.empty());
  }
}

TEST(PasswordFormFillDataTest,
     MaybeClearPasswordValuesClearsGroupedPreferredLogin) {
  using autofill::PasswordAndMetadata;

  PasswordFormFillData data;
  data.form_renderer_id = FormRendererId(10);
  data.url = GURL("https://site.example/login");
  data.username_element_renderer_id = FieldRendererId(11);
  data.password_element_renderer_id = FieldRendererId(12);
  data.suggestion_banned_fields = {FieldRendererId(13)};

  data.preferred_login.username_value = u"grouped_user";
  data.preferred_login.password_value = u"grouped_password";
  data.preferred_login.backup_password_value = u"grouped_backup_password";
  data.preferred_login.realm = "https://grouped.example/";
  data.preferred_login.uses_account_store = true;
  data.preferred_login.is_grouped_affiliation = true;

  PasswordAndMetadata grouped_additional;
  grouped_additional.username_value = u"grouped_app_user";
  grouped_additional.password_value = u"grouped_app_password";
  grouped_additional.realm = "Grouped App";
  grouped_additional.uses_account_store = true;
  grouped_additional.is_grouped_affiliation = true;
  data.additional_logins.push_back(grouped_additional);

  for (bool wait_for_username : {true, false}) {
    data.wait_for_username = wait_for_username;
    PasswordFormFillData result = autofill::MaybeClearPasswordValues(data);

    EXPECT_EQ(result.preferred_login, PasswordAndMetadata());
    EXPECT_TRUE(result.additional_logins.empty());
    EXPECT_TRUE(result.wait_for_username);
    EXPECT_TRUE(result.has_omitted_credentials);
    EXPECT_EQ(result.form_renderer_id, data.form_renderer_id);
    EXPECT_EQ(result.url, data.url);
    EXPECT_EQ(result.username_element_renderer_id,
              data.username_element_renderer_id);
    EXPECT_EQ(result.password_element_renderer_id,
              data.password_element_renderer_id);
    EXPECT_EQ(result.suggestion_banned_fields, data.suggestion_banned_fields);
  }
}

TEST(PasswordFormFillDataTest,
     MaybeClearPasswordValuesRemovesGroupedAdditionalLogins) {
  using autofill::PasswordAndMetadata;

  PasswordFormFillData data;
  data.password_element_renderer_id = FieldRendererId(123);
  data.preferred_login.username_value = u"exact_user";
  data.preferred_login.password_value = u"exact_password";
  data.preferred_login.uses_account_store = true;

  PasswordAndMetadata exact_additional;
  exact_additional.username_value = u"exact_user_2";
  exact_additional.password_value = u"exact_password_2";
  data.additional_logins.push_back(exact_additional);

  PasswordAndMetadata psl_additional;
  psl_additional.username_value = u"psl_user";
  psl_additional.password_value = u"psl_password";
  psl_additional.realm = "https://sub.site.example/";
  data.additional_logins.push_back(psl_additional);

  PasswordAndMetadata grouped_site;
  grouped_site.username_value = u"grouped_user";
  grouped_site.password_value = u"grouped_password";
  grouped_site.realm = "https://grouped.example/";
  grouped_site.uses_account_store = true;
  grouped_site.is_grouped_affiliation = true;
  data.additional_logins.push_back(grouped_site);

  // Page-load filling enabled: exact and PSL credentials remain (PSL password
  // cleared), while grouped credentials are removed and flagged as omitted.
  {
    data.wait_for_username = false;
    PasswordFormFillData result = autofill::MaybeClearPasswordValues(data);

    EXPECT_FALSE(result.wait_for_username);
    EXPECT_TRUE(result.has_omitted_credentials);
    EXPECT_EQ(result.preferred_login.username_value, u"exact_user");
    EXPECT_EQ(result.preferred_login.password_value, u"exact_password");
    ASSERT_EQ(result.additional_logins.size(), 2u);
    EXPECT_EQ(result.additional_logins[0].username_value, u"exact_user_2");
    EXPECT_EQ(result.additional_logins[0].password_value, u"exact_password_2");
    EXPECT_EQ(result.additional_logins[1].username_value, u"psl_user");
    EXPECT_EQ(result.additional_logins[1].realm, "https://sub.site.example/");
    EXPECT_TRUE(result.additional_logins[1].password_value.empty());
  }

  // Waiting for username: all remaining passwords are cleared and grouped
  // credentials are still removed completely.
  {
    data.wait_for_username = true;
    PasswordFormFillData result = autofill::MaybeClearPasswordValues(data);

    EXPECT_TRUE(result.wait_for_username);
    EXPECT_TRUE(result.has_omitted_credentials);
    EXPECT_EQ(result.preferred_login.username_value, u"exact_user");
    EXPECT_TRUE(result.preferred_login.password_value.empty());
    ASSERT_EQ(result.additional_logins.size(), 2u);
    EXPECT_TRUE(result.additional_logins[0].password_value.empty());
    EXPECT_TRUE(result.additional_logins[1].password_value.empty());
  }

  // Strongly affiliated (non-grouped) credential is preserved without setting
  // `has_omitted_credentials`.
  {
    PasswordFormFillData affiliated_data;
    affiliated_data.password_element_renderer_id = FieldRendererId(123);
    affiliated_data.wait_for_username = false;
    affiliated_data.preferred_login.username_value = u"app_user";
    affiliated_data.preferred_login.password_value = u"app_password";
    affiliated_data.preferred_login.realm = "android://hash@com.example.app/";
    affiliated_data.preferred_login.is_grouped_affiliation = false;

    PasswordFormFillData result =
        autofill::MaybeClearPasswordValues(affiliated_data);

    EXPECT_FALSE(result.wait_for_username);
    EXPECT_FALSE(result.has_omitted_credentials);
    EXPECT_EQ(result.preferred_login.username_value, u"app_user");
    EXPECT_EQ(result.preferred_login.password_value, u"app_password");
    EXPECT_EQ(result.preferred_login.realm, "android://hash@com.example.app/");
  }
}

}  // namespace password_manager
