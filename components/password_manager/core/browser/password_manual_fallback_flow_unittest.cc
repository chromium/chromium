// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_manual_fallback_flow.h"

#include <optional>
#include <vector>

#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/with_feature_override.h"
#include "build/build_config.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/integrators/password_manager/mock_password_manager_delegate.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_test_helpers.h"
#include "components/autofill/core/browser/ui/autofill_suggestion_delegate.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/password_manager/core/browser/affiliation/mock_affiliated_match_helper.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/form_parsing/form_data_parser.h"
#include "components/password_manager/core/browser/mock_password_form_cache.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_manager_constants.h"
#include "components/password_manager/core/browser/password_manager_test_utils.h"
#include "components/password_manager/core/browser/password_manual_fallback_metrics_recorder.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace password_manager {

namespace {

using autofill::AutofillClient;
using autofill::AutofillSuggestionDelegate;
using autofill::AutofillSuggestionTriggerSource;
using autofill::FieldGlobalId;
using autofill::FieldRendererId;
using autofill::FormGlobalId;
using autofill::Suggestion;
using autofill::SuggestionHidingReason;
using autofill::SuggestionType;
using autofill::TestAutofillClient;
using autofill::test::AutofillUnitTestEnvironment;
using base::i18n::TextDirection;
using base::test::RunOnceCallback;
using testing::_;
using testing::AllOf;
using testing::ByMove;
using testing::ElementsAre;
using testing::Eq;
using testing::Field;
using testing::Matcher;
using testing::NiceMock;
using testing::Property;
using testing::Return;
using testing::ReturnRef;
using testing::Test;
using testing::Values;

constexpr const char kUrl[] = "https://example.com/";
constexpr const char kPSLExtension[] = "https://psl.example.com/";
constexpr const char kUrlWithNoExactMatches[] = "https://www.foo.com/";

FormGlobalId MakeFormGlobalId() {
  return autofill::test::MakeFormGlobalId(
      autofill::test::RandomizeFrame(false));
}

FieldGlobalId MakeFieldGlobalId() {
  return autofill::test::MakeFieldGlobalId(
      autofill::test::RandomizeFrame(false));
}

Matcher<Suggestion> EqualsManualFallbackSuggestion(SuggestionType type,
                                                   bool is_acceptable) {
  return AllOf(Field("type", &Suggestion::type, type),
               Property(&Suggestion::IsAcceptable, is_acceptable));
}

Suggestion::PasswordSuggestionDetails CreateTestPasswordDetails() {
  return Suggestion::PasswordSuggestionDetails(
      u"username", PasswordString(u"password"), "https://google.com/",
      u"google.com",
      /*is_cross_domain=*/false);
}

class MockAutofillClient : public TestAutofillClient {
 public:
  MockAutofillClient() = default;
  ~MockAutofillClient() override = default;
  MOCK_METHOD(autofill::AutofillClient::SuggestionUiSessionId,
              ShowAutofillSuggestions,
              (const AutofillClient::PopupOpenArgs&,
               base::WeakPtr<AutofillSuggestionDelegate>),
              (override));
  MOCK_METHOD(std::optional<AutofillClient::SuggestionUiSessionId>,
              GetSessionIdForCurrentAutofillSuggestions,
              (),
              (const, override));
  MOCK_METHOD(void,
              HideSuggestions,
              (SuggestionHidingReason, std::optional<autofill::FillingProduct>),
              (override));
};

class MockPasswordManagerDriver : public StubPasswordManagerDriver {
 public:
  MockPasswordManagerDriver() = default;
  ~MockPasswordManagerDriver() override = default;
  MOCK_METHOD(void,
              PreviewField,
              (FieldRendererId, const std::u16string&),
              (override));
  MOCK_METHOD(void,
              PreviewSuggestion,
              (const std::u16string&, const std::u16string&),
              (override));
  MOCK_METHOD(void,
              FillSuggestion,
              (const std::u16string&,
               const PasswordString&,
               base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(void,
              FillSuggestionById,
              (FieldRendererId,
               FieldRendererId,
               const std::u16string&,
               const PasswordString&,
               autofill::AutofillSuggestionTriggerSource),
              (override));
  MOCK_METHOD(void,
              PreviewSuggestionById,
              (FieldRendererId,
               FieldRendererId,
               const std::u16string&,
               const std::u16string&),
              (override));
  MOCK_METHOD(void,
              FillField,
              (autofill::FieldRendererId,
               const std::u16string&,
               autofill::FieldPropertiesFlags field_flags,
               autofill::IsSensitiveValue is_sensitive,
               base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(const GURL&, GetLastCommittedURL, (), (const, override));
  MOCK_METHOD(bool, CanShowAutofillUi, (), (const, override));
  MOCK_METHOD(autofill::PasswordManagerDelegate*,
              GetPasswordManagerDelegate,
              (),
              (override));
};

class MockPasswordManagerClient : public StubPasswordManagerClient {
 public:
  MockPasswordManagerClient() = default;
  ~MockPasswordManagerClient() override = default;
  MOCK_METHOD(void,
              NavigateToManagePasswordsPage,
              (ManagePasswordsReferrer),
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
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthenticator>,
              GetDeviceAuthenticator,
              (),
              (override));
  MOCK_METHOD(PasswordStoreInterface*,
              GetProfilePasswordStore,
              (),
              (const, override));
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_CHROMEOS)
  MOCK_METHOD(void,
              OpenPasswordDetailsBubble,
              (const password_manager::PasswordForm& form),
              (override));
  MOCK_METHOD(std::unique_ptr<PasswordCrossDomainConfirmationPopupController>,
              ShowCrossDomainConfirmationPopup,
              (const gfx::RectF& element_bounds,
               base::i18n::TextDirection text_direction,
               const GURL& domain,
               const std::u16string& password_hostname,
               bool show_warning_text,
               base::OnceClosure confirmation_callback),
              (override));
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) ||
        // BUILDFLAG(IS_CHROMEOS)
};

class MockAffiliationService : public affiliations::FakeAffiliationService {
 public:
  MockAffiliationService() = default;
  ~MockAffiliationService() override = default;
  MOCK_METHOD(void,
              GetPSLExtensions,
              (base::OnceCallback<void(std::vector<std::string>)>),
              (override));
};

class PasswordManualFallbackFlowTest : public Test {
 public:
  PasswordManualFallbackFlowTest() {
    ON_CALL(driver(), CanShowAutofillUi).WillByDefault(Return(true));
    ON_CALL(password_manager_client(), GetProfilePasswordStore)
        .WillByDefault(Return(&profile_password_store()));

    mock_affiliated_match_helper_ =
        std::make_unique<NiceMock<MockAffiliatedMatchHelper>>(
            affiliation_service_.get());
    profile_password_store().SetAffiliatedMatchHelper(
        mock_affiliated_match_helper_.get());
    profile_password_store().Init();
  }
  ~PasswordManualFallbackFlowTest() override {
    profile_password_store_->ShutdownOnUIThread();
  }

  void SetUp() override {
    Test::SetUp();

    // Add 1 password form to the password store.
    profile_password_store().AddLogin(password_manager::FromPasswordForm(
        CreateEntry("username@example.com", "password", GURL(kUrl),
                    affiliations::MatchType::kExact)));
  }

  PasswordManualFallbackFlow& flow() { return *flow_; }

  MockPasswordManagerDriver& driver() { return *driver_; }

  autofill::MockPasswordManagerDelegate& password_manager_delegate() {
    return *password_manager_delegate_;
  }

  MockAutofillClient& autofill_client() { return *autofill_client_; }

  MockPasswordManagerClient& password_manager_client() {
    return *password_manager_client_;
  }

  MockPasswordFormCache& password_form_cache() { return password_form_cache_; }

  MockAffiliationService& affiliation_service() {
    return *affiliation_service_;
  }

  MockAffiliatedMatchHelper& affiliated_match_helper() {
    return *mock_affiliated_match_helper_;
  }

  TestPasswordStore& profile_password_store() {
    return *profile_password_store_;
  }

  void InitializeFlow(const std::string& form_domain = kUrl,
                      const std::vector<std::string>& psl_extensions = {}) {
    triggering_form_domain_ = GURL(form_domain);
    ON_CALL(driver(), GetLastCommittedURL)
        .WillByDefault(ReturnRef(triggering_form_domain_));
    // `GetPSLExtensions` must be defined so that password store requests always
    // complete.
    ON_CALL(affiliation_service(), GetPSLExtensions)
        .WillByDefault(
            [psl_extensions](
                base::OnceCallback<void(std::vector<std::string>)> callback) {
              std::move(callback).Run(psl_extensions);
            });

    std::unique_ptr<SavedPasswordsPresenter> passwords_presenter =
        std::make_unique<SavedPasswordsPresenter>(
            &affiliation_service(), profile_password_store_,
            /*account_password_store_=*/nullptr);

    manual_fallback_metrics_recorder_ =
        std::make_unique<PasswordManualFallbackMetricsRecorder>();

    flow_ = std::make_unique<PasswordManualFallbackFlow>(
        &driver(), &autofill_client(), &password_manager_client(),
        manual_fallback_metrics_recorder_.get(), &password_form_cache(),
        std::move(passwords_presenter));
  }

  void ShowAndAcceptSuggestion(
      const Suggestion& suggestion,
      const autofill::AutofillSuggestionDelegate::SuggestionMetadata& metadata,
      const FormGlobalId& form_id,
      const FieldGlobalId& field_id) {
    // In production, suggestions cannot be accepted if not shown first.
    // Simulating showing them in tests is mandatory, otherwise a `CHECK` error
    // would occur while logging metrics.
    flow().OnSuggestionsShown(base::span_from_ref(suggestion),
                              /*metadata=*/{});
    flow().DidAcceptSuggestion(suggestion, metadata, form_id, field_id);
  }

  // The test fixture relies on the fact that `TestPasswordStore` performs all
  // operation asynchronously.
  void ProcessPasswordStoreUpdates() { task_environment_.RunUntilIdle(); }

  void SetupAffiliatedAndGroupedRealms(
      const PasswordFormDigest& form,
      const std::vector<std::string>& affiliated_realms,
      const std::vector<std::string>& grouped_realms = {}) {
#if BUILDFLAG(IS_ANDROID)
    profile_password_store().SetAffiliatedAndGroupedRealms(
        form.signon_realm, affiliated_realms, grouped_realms);
#else
    affiliated_match_helper().ExpectCallToGetAffiliatedAndGrouped(
        form, affiliated_realms, grouped_realms);
#endif
  }

  void ResetFlowAndMetricsRecorder() {
    // Reset `flow_` first since it hold a raw pointer to
    // `manual_fallback_metrics_recorder_`. In production, `flow_` and
    // `manual_fallback_metrics_recorder_` always die at the same time.
    flow_.reset();
    manual_fallback_metrics_recorder_.reset();
  }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
  AutofillUnitTestEnvironment autofill_test_environment_;
  std::unique_ptr<NiceMock<MockPasswordManagerDriver>> driver_ =
      std::make_unique<NiceMock<MockPasswordManagerDriver>>();
  std::unique_ptr<NiceMock<autofill::MockPasswordManagerDelegate>>
      password_manager_delegate_ =
          std::make_unique<NiceMock<autofill::MockPasswordManagerDelegate>>();
  std::unique_ptr<NiceMock<MockAutofillClient>> autofill_client_ =
      std::make_unique<NiceMock<MockAutofillClient>>();
  std::unique_ptr<NiceMock<MockPasswordManagerClient>>
      password_manager_client_ =
          std::make_unique<NiceMock<MockPasswordManagerClient>>();
  NiceMock<MockPasswordFormCache> password_form_cache_;
  std::unique_ptr<PasswordManualFallbackMetricsRecorder>
      manual_fallback_metrics_recorder_;
  std::unique_ptr<NiceMock<MockAffiliationService>> affiliation_service_ =
      std::make_unique<NiceMock<MockAffiliationService>>();
  std::unique_ptr<NiceMock<MockAffiliatedMatchHelper>>
      mock_affiliated_match_helper_;
  scoped_refptr<TestPasswordStore> profile_password_store_ =
      base::MakeRefCounted<TestPasswordStore>();
  GURL triggering_form_domain_ = GURL::EmptyGURL();
  std::unique_ptr<PasswordManualFallbackFlow> flow_;
};

// Test that no suggestions are shown before the passwords are read from disk.
TEST_F(PasswordManualFallbackFlowTest, RunFlow_NoSuggestionsReturned) {
  base::HistogramTester histogram_tester;
  InitializeFlow();

  EXPECT_CALL(autofill_client(), ShowAutofillSuggestions).Times(0);

  flow().RunFlow(MakeFieldGlobalId(), gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);
}

// Test that the suggestions are not shown when the passwords are fetched from
// disk.
TEST_F(PasswordManualFallbackFlowTest, ReturnSuggestions_NoFlowInvocation) {
  base::HistogramTester histogram_tester;
  InitializeFlow();

  EXPECT_CALL(autofill_client(), ShowAutofillSuggestions).Times(0);

  ProcessPasswordStoreUpdates();
}

// Test that the suggestions are shown when the flow is invoked after the
// suggestions were read from disk.
TEST_F(PasswordManualFallbackFlowTest, ReturnSuggestions_InvokeFlow) {
  base::HistogramTester histogram_tester;
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  const gfx::RectF bounds(1, 1, 2, 2);
  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(
              Field("element_bounds",
                    &AutofillClient::PopupOpenArgs::element_bounds, bounds),
              Field("text_direction",
                    &AutofillClient::PopupOpenArgs::text_direction,
                    TextDirection::LEFT_TO_RIGHT),
              Field("trigger_source",
                    &AutofillClient::PopupOpenArgs::trigger_source,
                    AutofillSuggestionTriggerSource::kManualFallbackPasswords)),
          _));

  flow().RunFlow(MakeFieldGlobalId(), bounds, TextDirection::LEFT_TO_RIGHT);
}

// Test that the suggestions are shown when the flow is invoked before the
// suggestions were read from disk.
TEST_F(PasswordManualFallbackFlowTest, InvokeFlow_ReturnSuggestions) {
  base::HistogramTester histogram_tester;
  InitializeFlow();

  const gfx::RectF bounds(1, 1, 2, 2);
  flow().RunFlow(MakeFieldGlobalId(), bounds, TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(
              Field("element_bounds",
                    &AutofillClient::PopupOpenArgs::element_bounds, bounds),
              Field("text_direction",
                    &AutofillClient::PopupOpenArgs::text_direction,
                    TextDirection::LEFT_TO_RIGHT),
              Field("trigger_source",
                    &AutofillClient::PopupOpenArgs::trigger_source,
                    AutofillSuggestionTriggerSource::kManualFallbackPasswords)),
          _));

  ProcessPasswordStoreUpdates();
}

// Test that suggestions are not shown if the driver cannot show Autofill UI
// (either when invoked synchronously or when deferred password reads complete
// after the frame becomes inactive), and are shown once active again.
TEST_F(PasswordManualFallbackFlowTest,
       CannotShowAutofillUi_NoSuggestionsShown) {
  InitializeFlow();

  const gfx::RectF bounds(1, 1, 2, 2);
  // Start the flow while active; `RunFlowImpl()` is deferred until password
  // store reads complete.
  flow().RunFlow(MakeFieldGlobalId(), bounds, TextDirection::LEFT_TO_RIGHT);

  // Simulate the frame becoming inactive (e.g. entering BFCache) before the
  // deferred store read finishes, as well as a direct `RunFlow()` call while
  // inactive. Neither should open the `WebContents`-level popup.
  ON_CALL(driver(), CanShowAutofillUi).WillByDefault(Return(false));
  EXPECT_CALL(autofill_client(), ShowAutofillSuggestions).Times(0);
  ProcessPasswordStoreUpdates();
  flow().RunFlow(MakeFieldGlobalId(), bounds, TextDirection::LEFT_TO_RIGHT);
  testing::Mock::VerifyAndClearExpectations(&autofill_client());

  // Once the frame is active again (e.g. restored from BFCache), `RunFlow()`
  // shows suggestions normally.
  ON_CALL(driver(), CanShowAutofillUi).WillByDefault(Return(true));
  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(
              Field("element_bounds",
                    &AutofillClient::PopupOpenArgs::element_bounds, bounds),
              Field("text_direction",
                    &AutofillClient::PopupOpenArgs::text_direction,
                    TextDirection::LEFT_TO_RIGHT),
              Field("trigger_source",
                    &AutofillClient::PopupOpenArgs::trigger_source,
                    AutofillSuggestionTriggerSource::kManualFallbackPasswords)),
          _));
  flow().RunFlow(MakeFieldGlobalId(), bounds, TextDirection::LEFT_TO_RIGHT);
}

// Test that the suggestions are shown using the last parameters passed to
// `RunFlow` when the suggestions are read from disk.
TEST_F(PasswordManualFallbackFlowTest, LastRunParametersAreUsed) {
  InitializeFlow();

  const gfx::RectF bounds_1(1, 1, 2, 2);
  const gfx::RectF bounds_2(2, 2, 4, 4);
  flow().RunFlow(MakeFieldGlobalId(), bounds_1, TextDirection::LEFT_TO_RIGHT);
  flow().RunFlow(MakeFieldGlobalId(), bounds_2, TextDirection::RIGHT_TO_LEFT);

  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(
              Field("element_bounds",
                    &AutofillClient::PopupOpenArgs::element_bounds, bounds_2),
              Field("text_direction",
                    &AutofillClient::PopupOpenArgs::text_direction,
                    TextDirection::RIGHT_TO_LEFT),
              Field("trigger_source",
                    &AutofillClient::PopupOpenArgs::trigger_source,
                    AutofillSuggestionTriggerSource::kManualFallbackPasswords)),
          _));
  ProcessPasswordStoreUpdates();
}

// Manual fallback flow can be invoked multiple times. This test verifies that
// the Autofill popup is opened multiple times in this case given that the
// passwords were retrieved from disk.
TEST_F(PasswordManualFallbackFlowTest, RunFlowMultipleTimes) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  const gfx::RectF bounds_1(1, 1, 2, 2);
  const gfx::RectF bounds_2(2, 2, 4, 4);
  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(
              Field("element_bounds",
                    &AutofillClient::PopupOpenArgs::element_bounds, bounds_1),
              Field("text_direction",
                    &AutofillClient::PopupOpenArgs::text_direction,
                    TextDirection::LEFT_TO_RIGHT),
              Field("trigger_source",
                    &AutofillClient::PopupOpenArgs::trigger_source,
                    AutofillSuggestionTriggerSource::kManualFallbackPasswords)),
          _));
  flow().RunFlow(MakeFieldGlobalId(), bounds_1, TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(
              Field("element_bounds",
                    &AutofillClient::PopupOpenArgs::element_bounds, bounds_2),
              Field("text_direction",
                    &AutofillClient::PopupOpenArgs::text_direction,
                    TextDirection::RIGHT_TO_LEFT),
              Field("trigger_source",
                    &AutofillClient::PopupOpenArgs::trigger_source,
                    AutofillSuggestionTriggerSource::kManualFallbackPasswords)),
          _));
  flow().RunFlow(MakeFieldGlobalId(), bounds_2, TextDirection::RIGHT_TO_LEFT);
}

// Manual fallback should not show passwords from different domains in the
// "Suggested" section.
TEST_F(PasswordManualFallbackFlowTest, DifferentDomain_NoSuggestedPasswords) {
  InitializeFlow(kUrlWithNoExactMatches);
  ProcessPasswordStoreUpdates();

  const gfx::RectF bounds(1, 1, 2, 2);
  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(
              Field("element_bounds",
                    &AutofillClient::PopupOpenArgs::element_bounds, bounds),
              Field("text_direction",
                    &AutofillClient::PopupOpenArgs::text_direction,
                    TextDirection::LEFT_TO_RIGHT),
              Field("trigger_source",
                    &AutofillClient::PopupOpenArgs::trigger_source,
                    AutofillSuggestionTriggerSource::kManualFallbackPasswords),
              Field(
                  "suggestions", &AutofillClient::PopupOpenArgs::suggestions,
                  ElementsAre(EqualsSuggestion(SuggestionType::kPasswordEntry),
                              EqualsSuggestion(SuggestionType::kSeparator),
                              EqualsSuggestion(
                                  SuggestionType::kAllSavedPasswordsEntry)))),
          _));
  flow().RunFlow(MakeFieldGlobalId(), bounds, TextDirection::LEFT_TO_RIGHT);
}

// Manual fallback should show PSL matched passwords in the "Suggested" section.
TEST_F(PasswordManualFallbackFlowTest,
       DifferentDomain_SuggestsPlsMatchedPasswords) {
  // Register `kUrl` as the PSL extension of the `kPSLExtension`.
  InitializeFlow(kPSLExtension, {kUrl});
  ProcessPasswordStoreUpdates();

  const gfx::RectF bounds(1, 1, 2, 2);
  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(
              Field("element_bounds",
                    &AutofillClient::PopupOpenArgs::element_bounds, bounds),
              Field("text_direction",
                    &AutofillClient::PopupOpenArgs::text_direction,
                    TextDirection::LEFT_TO_RIGHT),
              Field("trigger_source",
                    &AutofillClient::PopupOpenArgs::trigger_source,
                    AutofillSuggestionTriggerSource::kManualFallbackPasswords),
              Field(
                  "suggestions", &AutofillClient::PopupOpenArgs::suggestions,
                  ElementsAre(EqualsSuggestion(SuggestionType::kTitle),
                              EqualsSuggestion(SuggestionType::kPasswordEntry),
                              EqualsSuggestion(SuggestionType::kTitle),
                              EqualsSuggestion(SuggestionType::kPasswordEntry),
                              EqualsSuggestion(SuggestionType::kSeparator),
                              EqualsSuggestion(
                                  SuggestionType::kAllSavedPasswordsEntry)))),
          _));
  flow().RunFlow(MakeFieldGlobalId(), bounds, TextDirection::LEFT_TO_RIGHT);
}

// Manual fallback should show grouped passwords from different domains in the
// "Suggested" section.
TEST_F(PasswordManualFallbackFlowTest,
       DifferentDomain_NoGroupedPasswordsShown) {
  // Register `kUrl` domain as weakly affiliated with the
  // `kUrlWithNoExactMatches` domain.
  PasswordFormDigest digest(PasswordForm::Scheme::kHtml,
                            GetSignonRealm(GURL(kUrlWithNoExactMatches)),
                            GURL(kUrlWithNoExactMatches));
  SetupAffiliatedAndGroupedRealms(digest, {kUrlWithNoExactMatches}, {kUrl});
  // Trigger flow for the `kUrlWithNoExactMatches` domain.
  InitializeFlow(kUrlWithNoExactMatches);
  ProcessPasswordStoreUpdates();

  const gfx::RectF bounds(1, 1, 2, 2);
  // Expect that grouped credentials are not shown in the "Suggested" passwords
  // section.
  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(
              Field("element_bounds",
                    &AutofillClient::PopupOpenArgs::element_bounds, bounds),
              Field("text_direction",
                    &AutofillClient::PopupOpenArgs::text_direction,
                    TextDirection::LEFT_TO_RIGHT),
              Field("trigger_source",
                    &AutofillClient::PopupOpenArgs::trigger_source,
                    AutofillSuggestionTriggerSource::kManualFallbackPasswords),
              Field(
                  "suggestions", &AutofillClient::PopupOpenArgs::suggestions,
                  ElementsAre(EqualsSuggestion(SuggestionType::kTitle),
                              EqualsSuggestion(SuggestionType::kPasswordEntry),
                              EqualsSuggestion(SuggestionType::kTitle),
                              EqualsSuggestion(SuggestionType::kPasswordEntry),
                              EqualsSuggestion(SuggestionType::kSeparator),
                              EqualsSuggestion(
                                  SuggestionType::kAllSavedPasswordsEntry)))),
          _));
  flow().RunFlow(MakeFieldGlobalId(), bounds, TextDirection::LEFT_TO_RIGHT);
}

// Manual fallback should show exact domain matches in the "Suggested" section.
TEST_F(PasswordManualFallbackFlowTest, SameDomain_SuggestsExactMatches) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  const gfx::RectF bounds(1, 1, 2, 2);
  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(
              Field("element_bounds",
                    &AutofillClient::PopupOpenArgs::element_bounds, bounds),
              Field("text_direction",
                    &AutofillClient::PopupOpenArgs::text_direction,
                    TextDirection::LEFT_TO_RIGHT),
              Field("trigger_source",
                    &AutofillClient::PopupOpenArgs::trigger_source,
                    AutofillSuggestionTriggerSource::kManualFallbackPasswords),
              Field(
                  "suggestions", &AutofillClient::PopupOpenArgs::suggestions,
                  ElementsAre(EqualsSuggestion(SuggestionType::kTitle),
                              EqualsSuggestion(SuggestionType::kPasswordEntry),
                              EqualsSuggestion(SuggestionType::kTitle),
                              EqualsSuggestion(SuggestionType::kPasswordEntry),
                              EqualsSuggestion(SuggestionType::kSeparator),
                              EqualsSuggestion(
                                  SuggestionType::kAllSavedPasswordsEntry)))),
          _));
  flow().RunFlow(MakeFieldGlobalId(), bounds, TextDirection::LEFT_TO_RIGHT);
}

// Test that username field-by-field suggestion is previewed into the correct
// field by the manual fallback flow.
TEST_F(PasswordManualFallbackFlowTest, SelectUsernameFieldByFieldSuggestion) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  const FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(driver(), PreviewField(field_id.renderer_id,
                                     std::u16string(u"username@example.com")));
  flow().DidSelectSuggestion(
      autofill::test::CreateAutofillSuggestion(
          SuggestionType::kPasswordFieldByFieldFilling, u"username@example.com",
          Suggestion::PasswordSuggestionDetails(
              u"username@example.com", PasswordString(u"password"),
              "https://cross-domain.com/", u"same-domain.com",
              /*is_cross_domain=*/false)),
      MakeFormGlobalId(), field_id);
}

// Test that username field-by-field suggestion is filled into the correct field
// by the manual fallback flow.
TEST_F(PasswordManualFallbackFlowTest, AcceptUsernameFieldByFieldSuggestion) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  const FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(
      driver(),
      FillField(field_id.renderer_id, std::u16string(u"username@example.com"),
                autofill::FieldPropertiesFlags::
                    kAutofilledPasswordFormFilledViaManualFallback,
                autofill::IsSensitiveValue(false), _));
  EXPECT_CALL(
      autofill_client(),
      HideSuggestions(SuggestionHidingReason::kAcceptSuggestion,
                      std::optional(autofill::FillingProduct::kPassword)));
  ShowAndAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          SuggestionType::kPasswordFieldByFieldFilling, u"username@example.com",
          Suggestion::PasswordSuggestionDetails(
              u"username@example.com", PasswordString(u"password"),
              "https://cross-domain.com/", u"same-domain.com",
              /*is_cross_domain=*/false)),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0, 0}},
      MakeFormGlobalId(), field_id);
}

// Test that both username and password are previewed if the suggestion is
// selected for a popup triggered on a password form.
TEST_F(PasswordManualFallbackFlowTest,
       SelectFillFullFormSuggestion_TriggeredOnAPasswordForm) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  // Simulate that the field is/isn't classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(Return(&form));

  flow().RunFlow(username_element_global_id, gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(driver(), PreviewSuggestionById(form.username_element_renderer_id,
                                              form.password_element_renderer_id,
                                              std::u16string(u"username"),
                                              std::u16string(u"********")));
  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordEntry, u"google.com",
      CreateTestPasswordDetails());
  suggestion.labels = {{Suggestion::Text(u"username")}};
  // `suggestion.is_acceptable` is `true` if the popup is triggered on a
  // password form.
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableAndAcceptable;
  flow().DidSelectSuggestion(suggestion, form.form_data.global_id(),
                             username_element_global_id);
}

TEST_F(PasswordManualFallbackFlowTest,
       SelectFillFullFormSuggestionUsesFixedLengthMask) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(Return(&form));

  flow().RunFlow(username_element_global_id, gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordEntry, u"google.com",
      Suggestion::PasswordSuggestionDetails(
          u"username", PasswordString(u"thirteenchars"), "https://google.com/",
          u"google.com",
          /*is_cross_domain=*/false));
  suggestion.labels = {{Suggestion::Text(u"username")}};
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableAndAcceptable;

  EXPECT_CALL(driver(),
              PreviewSuggestionById(form.username_element_renderer_id,
                                    form.password_element_renderer_id,
                                    std::u16string(u"username"),
                                    std::u16string(kPasswordPreviewMask)));

  flow().DidSelectSuggestion(suggestion, form.form_data.global_id(),
                             username_element_global_id);
}

// Test that password manual fallback suggestion is not previewed if the
// suggestion is cross-domain.
TEST_F(PasswordManualFallbackFlowTest,
       SelectFillFullFormSuggestion_CrossDomain_TriggeredOnAPasswordForm) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  // Simulate that the field is/isn't classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(Return(&form));

  flow().RunFlow(username_element_global_id, gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  // Expect that the password is empty in the preview call. The length of the
  // label must be fixed and not depend on the password length.
  EXPECT_CALL(driver(), PreviewSuggestionById).Times(0);
  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordEntry, u"google.com",
      Suggestion::PasswordSuggestionDetails(
          u"username", PasswordString(u"this_password"),
          "https://cross-domain.com/", u"cross-domain.com",
          /*is_cross_domain=*/true));
  suggestion.labels = {{Suggestion::Text(u"username")}};
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableAndAcceptable;
  flow().DidSelectSuggestion(suggestion, form.form_data.global_id(),
                             username_element_global_id);
}

// Test that password manual fallback suggestion is not previewed if the
// suggestion is cross-domain.
TEST_F(PasswordManualFallbackFlowTest,
       SelectFieldByFieldSuggestion_CrossDomain_TriggeredOnAPasswordForm) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  // Simulate that the field is/isn't classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(Return(&form));

  flow().RunFlow(username_element_global_id, gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  // Expect that the password is empty in the preview call. The length of the
  // label must be fixed and not depend on the password length.
  EXPECT_CALL(driver(), PreviewField).Times(0);
  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordFieldByFieldFilling, u"google.com",
      Suggestion::PasswordSuggestionDetails(
          u"username", PasswordString(u"this_password"),
          "https://cross-domain.com/", u"cross-domain.com",
          /*is_cross_domain=*/true));
  suggestion.labels = {{Suggestion::Text(u"username")}};
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableAndAcceptable;
  flow().DidSelectSuggestion(suggestion, form.form_data.global_id(),
                             username_element_global_id);
}

// Test that only password field is previewed if the credential doesn't have
// a username saved for it.
TEST_F(PasswordManualFallbackFlowTest,
       SelectFillFullFormSuggestion_NoUsername_TriggeredOnAPasswordForm) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  // Simulate that the field is/isn't classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.password_element_renderer_id))
      .WillRepeatedly(Return(&form));

  flow().RunFlow(password_element_global_id, gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(driver(), PreviewSuggestionById(FieldRendererId(),
                                              form.password_element_renderer_id,
                                              std::u16string(),
                                              std::u16string(u"********")));
  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordEntry, u"google.com",
      CreateTestPasswordDetails());
  suggestion.labels = {{Suggestion::Text(
      l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_EMPTY_LOGIN))}};
  // `suggestion.is_acceptable` is `true` if the popup is triggered on a
  // password form.
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableAndAcceptable;
  flow().DidSelectSuggestion(suggestion, form.form_data.global_id(),
                             password_element_global_id);
}

// Test that password manual fallback suggestion is not previewed if the popup
// is triggered on a non-password form.
TEST_F(PasswordManualFallbackFlowTest,
       SelectFillFullFormSuggestion_TriggeredOnADifferentForm) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(driver(), PreviewSuggestion).Times(0);
  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordEntry, u"google.com",
      CreateTestPasswordDetails());
  suggestion.labels = {{Suggestion::Text(u"username")}};
  // `suggestion.is_acceptable` is `false` if the popup is triggered on a
  // different type of form or a standalone field.
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableButUnacceptable;
  flow().DidSelectSuggestion(suggestion, MakeFormGlobalId(), field_id);
}

// Test that webauth suggestion selection is delegated to the password manager
// delegate.
TEST_F(PasswordManualFallbackFlowTest, SelectWebauthnSignInSuggestion) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kWebauthnSignInWithAnotherDevice, u"Select passkey");
  ON_CALL(driver(), GetPasswordManagerDelegate)
      .WillByDefault(Return(&password_manager_delegate()));
  EXPECT_CALL(password_manager_delegate(), SelectSuggestion(suggestion));
  flow().DidSelectSuggestion(suggestion, MakeFormGlobalId(), field_id);
}

// Test that webauth suggestion selection doesn't crash if the password manager
// delegate is `nullptr`. This can happen in several scenarios, one of which is
// the `RenderFrameHost` being destructed for whatever reason.
TEST_F(PasswordManualFallbackFlowTest,
       SelectWebauthnSignInSuggestion_DelegateIsNull) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kWebauthnSignInWithAnotherDevice, u"Select passkey");
  EXPECT_CALL(password_manager_delegate(), SelectSuggestion(suggestion))
      .Times(0);
  // The `autofill::PasswordManagerDelegate` is `nullptr`, the flow should not
  // crash.
  flow().DidSelectSuggestion(suggestion, MakeFormGlobalId(), field_id);
}

TEST_F(PasswordManualFallbackFlowTest, SelectInlineQrCodeSuggestion) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  Suggestion suggestion(SuggestionType::kWebauthnPasskeyQrCode);
  ON_CALL(driver(), GetPasswordManagerDelegate)
      .WillByDefault(Return(&password_manager_delegate()));
  EXPECT_CALL(password_manager_delegate(), SelectSuggestion(suggestion));
  flow().DidSelectSuggestion(suggestion, MakeFormGlobalId(), field_id);
}

TEST_F(PasswordManualFallbackFlowTest, AcceptInlineQrCodeSuggestion) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  Suggestion suggestion(SuggestionType::kWebauthnPasskeyQrCode);
  AutofillSuggestionDelegate::SuggestionMetadata metadata =
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}};
  ON_CALL(driver(), GetPasswordManagerDelegate)
      .WillByDefault(Return(&password_manager_delegate()));
  EXPECT_CALL(password_manager_delegate(),
              AcceptSuggestion(suggestion, metadata));
  flow().DidAcceptSuggestion(suggestion, metadata, MakeFormGlobalId(),
                             field_id);
}

TEST_F(PasswordManualFallbackFlowTest,
       ShowingInlineQrCodeNotifiesPasswordManagerDelegate) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();
  flow().RunFlow(MakeFieldGlobalId(), gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  ON_CALL(driver(), GetPasswordManagerDelegate)
      .WillByDefault(Return(&password_manager_delegate()));
  EXPECT_CALL(password_manager_delegate(),
              OnWebauthnInlineQrCodeSuggestionShown);
  Suggestion suggestion(SuggestionType::kWebauthnPasskeyQrCode);
  flow().OnSuggestionsShown(base::span_from_ref(suggestion), /*metadata=*/{});
}

class PasswordManualFallbackFlowReauthTest
    : public base::test::WithFeatureOverride,
      public PasswordManualFallbackFlowTest {
 public:
  PasswordManualFallbackFlowReauthTest()
      : base::test::WithFeatureOverride(features::kDeviceReauthRefactor) {}

  bool IsRefactorEnabled() const { return IsParamFeatureEnabled(); }
};

// Test that both username and password are filled if the suggestion is accepted
// for a popup triggered on a password form if the biometric authentication is
// not available.
TEST_P(PasswordManualFallbackFlowReauthTest,
       AcceptFillFullFormSuggestion_FillsCredentialsIfAuthNotAvailable) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  // Simulate that the field is/isn't classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(Return(&form));

  flow().RunFlow(username_element_global_id, gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(false));
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(false));
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(
      driver(),
      FillSuggestionById(
          form.username_element_renderer_id, form.password_element_renderer_id,
          std::u16string(u"username"), PasswordString(u"password"),
          autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords));
  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordEntry, u"google.com",
      CreateTestPasswordDetails());
  suggestion.labels = {{Suggestion::Text(u"username")}};
  // `suggestion.is_acceptable` is `true` if the popup is triggered on a
  // password form.
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableAndAcceptable;
  ShowAndAcceptSuggestion(
      suggestion,
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}},
      form.form_data.global_id(), username_element_global_id);
}

// Tests that no credentials are filled if the authentication fails. The popup
// is triggered on a password form.
TEST_P(PasswordManualFallbackFlowReauthTest,
       AcceptFillFullFormSuggestion_NoFillingIfAuthFails) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  // Simulate that the field is/isn't classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(Return(&form));

  flow().RunFlow(username_element_global_id, gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(/*auth_succeeded=*/false));

  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(password_manager_client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  EXPECT_CALL(driver(), FillSuggestionById).Times(0);

  base::HistogramTester histograms;
  base::ScopedMockElapsedTimersForTest mock_elapsed_timers_;
  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordEntry, u"google.com",
      CreateTestPasswordDetails());
  suggestion.labels = {{Suggestion::Text(u"username")}};
  // `suggestion.is_acceptable` is `true` if the popup is triggered on a
  // password form.
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableAndAcceptable;
  ShowAndAcceptSuggestion(
      suggestion,
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}},
      form.form_data.global_id(), username_element_global_id);
  const int64_t kMockElapsedTime =
      base::ScopedMockElapsedTimersForTest::kMockElapsedTime.InMilliseconds();
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationResult", false, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationTime2", kMockElapsedTime,
      1);
}

// Tests that credentials are filled if the authentication succeeds. The popup
// is triggered on a password form.
TEST_P(PasswordManualFallbackFlowReauthTest,
       AcceptFillFullFormSuggestion_FillsCredentialsIfAuthSucceeds) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  // Simulate that the field is/isn't classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(Return(&form));

  flow().RunFlow(username_element_global_id, gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(/*auth_succeeded=*/true));

  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(password_manager_client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  EXPECT_CALL(
      driver(),
      FillSuggestionById(
          form.username_element_renderer_id, form.password_element_renderer_id,
          std::u16string(u"username"), PasswordString(u"password"),
          autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords));

  base::HistogramTester histograms;
  base::ScopedMockElapsedTimersForTest mock_elapsed_timers_;
  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordEntry, u"google.com",
      CreateTestPasswordDetails());
  suggestion.labels = {{Suggestion::Text(u"username")}};
  // `suggestion.is_acceptable` is `true` if the popup is triggered on a
  // password form.
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableAndAcceptable;
  ShowAndAcceptSuggestion(
      suggestion,
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}},
      form.form_data.global_id(), username_element_global_id);
  const int64_t kMockElapsedTime =
      base::ScopedMockElapsedTimersForTest::kMockElapsedTime.InMilliseconds();
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationResult", true, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationTime2", kMockElapsedTime,
      1);
}

// Test that only the password is filled if the credential doesn't have the
// username saved for a popup triggered on a password form.
TEST_F(PasswordManualFallbackFlowTest,
       AcceptFillFullFormSuggestion_NoUsername_TriggeredOnAPasswordForm) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  // Simulate that the field is/isn't classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.password_element_renderer_id))
      .WillRepeatedly(Return(&form));

  flow().RunFlow(password_element_global_id, gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(
      driver(),
      FillSuggestionById(
          FieldRendererId(), form.password_element_renderer_id,
          std::u16string(), PasswordString(u"password"),
          autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords));
  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordEntry, u"google.com",
      CreateTestPasswordDetails());
  suggestion.labels = {{Suggestion::Text(
      l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_EMPTY_LOGIN))}};
  // `suggestion.is_acceptable` is `true` if the popup is triggered on a
  // password form.
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableAndAcceptable;
  ShowAndAcceptSuggestion(
      suggestion,
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}},
      form.form_data.global_id(), password_element_global_id);
}

// Test that the password suggestion is not filled if the popup is triggered
// on a non-password form.
TEST_F(PasswordManualFallbackFlowTest,
       AcceptFillFullFormSuggestion_TriggeredOnADifferentForm) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(driver(), FillSuggestionById).Times(0);
  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordEntry, u"google.com",
      CreateTestPasswordDetails());
  suggestion.labels = {{Suggestion::Text(u"username")}};
  // `suggestion.is_acceptable` is `false` if the popup is triggered on a
  // different type of form or a standalone field.
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableButUnacceptable;
  ShowAndAcceptSuggestion(
      suggestion,
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}},
      MakeFormGlobalId(), field_id);
}

// Test that webauth suggestion acceptance is delegated to the password manager
// delegate.
TEST_F(PasswordManualFallbackFlowTest, AcceptWebauthnSignInSuggestion) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kWebauthnSignInWithAnotherDevice, u"Select passkey");
  AutofillSuggestionDelegate::SuggestionMetadata metadata =
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}};
  ON_CALL(driver(), GetPasswordManagerDelegate)
      .WillByDefault(Return(&password_manager_delegate()));
  EXPECT_CALL(password_manager_delegate(),
              AcceptSuggestion(suggestion, metadata));
  flow().DidAcceptSuggestion(suggestion, metadata, MakeFormGlobalId(),
                             field_id);
}

// Test that webauth suggestion acceptance doesn't crash if the password manager
// delegate is `nullptr`.
TEST_F(PasswordManualFallbackFlowTest,
       AcceptWebauthnSignInSuggestion_DelegateIsNull) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kWebauthnSignInWithAnotherDevice, u"Select passkey");
  AutofillSuggestionDelegate::SuggestionMetadata metadata =
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}};
  EXPECT_CALL(password_manager_delegate(),
              AcceptSuggestion(suggestion, metadata))
      .Times(0);
  // The `autofill::PasswordManagerDelegate` is `nullptr`, the flow should not
  // crash.
  flow().DidAcceptSuggestion(suggestion, metadata, MakeFormGlobalId(),
                             field_id);
}

// Test that "Fill password" field-by-field suggestion is not previewed by the
// manual fallback flow.
TEST_F(PasswordManualFallbackFlowTest,
       SelectFillPasswordFieldByFieldSuggestion) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(driver(), PreviewField).Times(0);
  flow().DidSelectSuggestion(autofill::test::CreateAutofillSuggestion(
                                 SuggestionType::kFillPassword,
                                 u"Fill password", CreateTestPasswordDetails()),
                             MakeFormGlobalId(), field_id);
}

// Tests that the password value is filled if the authentication is not
// available. This can happen if it's not implemented for a particular platform.
TEST_P(PasswordManualFallbackFlowReauthTest, FillsPasswordIfAuthNotAvailable) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(false));
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(false));
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(driver(),
              FillField(field_id.renderer_id, std::u16string(u"password"),
                        autofill::FieldPropertiesFlags::
                            kAutofilledPasswordFormFilledViaManualFallback,
                        autofill::IsSensitiveValue(true), _));
  ShowAndAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(SuggestionType::kFillPassword,
                                               u"Fill password",
                                               CreateTestPasswordDetails()),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0, 0}},
      MakeFormGlobalId(), field_id);
}

// Tests that password value if not filled if the authentication fails.
TEST_P(PasswordManualFallbackFlowReauthTest, NoFillingIfAuthFails) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(/*auth_succeeded=*/false));

  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(password_manager_client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  EXPECT_CALL(driver(), FillField).Times(0);
  base::HistogramTester histograms;
  base::ScopedMockElapsedTimersForTest mock_elapsed_timers_;
  ShowAndAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(SuggestionType::kFillPassword,
                                               u"Fill password",
                                               CreateTestPasswordDetails()),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0, 0}},
      MakeFormGlobalId(), field_id);
  const int64_t kMockElapsedTime =
      base::ScopedMockElapsedTimersForTest::kMockElapsedTime.InMilliseconds();
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationResult", false, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationTime2", kMockElapsedTime,
      1);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_CHROMEOS)
class PasswordManualFallbackFlowCrossDomainConfirmationTest
    : public PasswordManualFallbackFlowTest,
      public testing::WithParamInterface<SuggestionType> {};

// Tests that the confirmation popup is shown for cross domain filling.
TEST_P(PasswordManualFallbackFlowCrossDomainConfirmationTest,
       CrossDomainConfirmationBlocksFilling) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  const gfx::RectF element_bounds{10, 10, 100, 100};
  const auto text_direction = base::i18n::TextDirection::LEFT_TO_RIGHT;
  const GURL domain = driver().GetLastCommittedURL();
  const std::string password_hostname = "password_hostname";

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  // Simulate that the field is/isn't classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(Return(&form));

  flow().RunFlow(username_element_global_id, element_bounds, text_direction);

  EXPECT_CALL(password_manager_client(),
              ShowCrossDomainConfirmationPopup(
                  element_bounds, text_direction, domain,
                  base::UTF8ToUTF16(password_hostname), _, _));
  EXPECT_CALL(driver(), FillField).Times(0);

  Suggestion suggestion =
      Suggestion(/*main_text=*/u"Password", u"label", Suggestion::Icon::kKey,
                 /*type=*/GetParam());
  suggestion.payload = Suggestion::PasswordSuggestionDetails(
      u"username", PasswordString(u"password"), password_hostname,
      base::UTF8ToUTF16(password_hostname),
      /*is_cross_domain=*/true);

  ShowAndAcceptSuggestion(
      std::move(suggestion),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}},
      form.form_data.global_id(), username_element_global_id);
}

// Tests that cross-domain confirmation UI, reauth, and filling are blocked when
// the driver cannot show Autofill UI (both when the frame becomes inactive
// while the confirmation popup is open and when `DidSelectSuggestion()` or
// `DidAcceptSuggestion()` is called on an already inactive frame).
TEST_P(PasswordManualFallbackFlowCrossDomainConfirmationTest,
       CannotShowAutofillUi_BlocksConfirmationAndFilling) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(Return(&form));

  flow().RunFlow(username_element_global_id, gfx::RectF{10, 10, 100, 100},
                 TextDirection::LEFT_TO_RIGHT);

  base::OnceClosure confirmation_callback;
  EXPECT_CALL(password_manager_client(), ShowCrossDomainConfirmationPopup)
      .WillOnce(testing::WithArg<5>([&](base::OnceClosure callback) {
        confirmation_callback = std::move(callback);
        return nullptr;
      }));

  Suggestion suggestion(u"Password", u"label", Suggestion::Icon::kKey,
                        GetParam());
  suggestion.labels = {{Suggestion::Text(u"username")}};
  suggestion.payload = Suggestion::PasswordSuggestionDetails(
      u"username", PasswordString(u"password"), "password_hostname",
      u"password_hostname",
      /*is_cross_domain=*/true);

  ShowAndAcceptSuggestion(
      suggestion,
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}},
      form.form_data.global_id(), username_element_global_id);

  // If the frame becomes inactive while the cross-domain confirmation popup is
  // open, running `confirmation_callback` must neither request OS reauth nor
  // fill into the frame.
  ON_CALL(driver(), CanShowAutofillUi).WillByDefault(Return(false));
  EXPECT_CALL(password_manager_client(), GetDeviceAuthenticator).Times(0);
  EXPECT_CALL(driver(), FillSuggestionById).Times(0);
  EXPECT_CALL(driver(), FillField).Times(0);
  std::move(confirmation_callback).Run();

  // Selecting or accepting suggestions while already inactive must not preview,
  // fill, open confirmation UI, record acceptance metrics, or hide another
  // frame's active popup.
  testing::Mock::VerifyAndClearExpectations(&autofill_client());
  base::HistogramTester histograms;
  EXPECT_CALL(password_manager_client(), ShowCrossDomainConfirmationPopup)
      .Times(0);
  EXPECT_CALL(autofill_client(), HideSuggestions).Times(0);
  EXPECT_CALL(driver(), PreviewField).Times(0);
  EXPECT_CALL(driver(), FillField).Times(0);

  Suggestion field_by_field_suggestion(
      u"username", SuggestionType::kPasswordFieldByFieldFilling);
  field_by_field_suggestion.payload = Suggestion::PasswordSuggestionDetails(
      u"username", PasswordString(u"password"), "password_hostname",
      u"password_hostname",
      /*is_cross_domain=*/false);
  flow().DidSelectSuggestion(field_by_field_suggestion,
                             form.form_data.global_id(),
                             username_element_global_id);
  flow().DidAcceptSuggestion(
      field_by_field_suggestion,
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}},
      form.form_data.global_id(), username_element_global_id);
  flow().DidAcceptSuggestion(
      std::move(suggestion),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0}},
      form.form_data.global_id(), username_element_global_id);
  histograms.ExpectTotalCount("Autofill.Suggestions.AcceptedType", 0);
}

INSTANTIATE_TEST_SUITE_P(PasswordManualFallbackFlowTest,
                         PasswordManualFallbackFlowCrossDomainConfirmationTest,
                         Values(SuggestionType::kPasswordEntry,
                                SuggestionType::kFillPassword));

#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) ||
        // BUILDFLAG(IS_CHROMEOS)

// Tests that password value is filled if the authentication succeeds.
TEST_P(PasswordManualFallbackFlowReauthTest, FillsPasswordIfAuthSucceeds) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(/*auth_succeeded=*/true));

  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(password_manager_client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  EXPECT_CALL(driver(),
              FillField(field_id.renderer_id, std::u16string(u"password"),
                        autofill::FieldPropertiesFlags::
                            kAutofilledPasswordFormFilledViaManualFallback,
                        autofill::IsSensitiveValue(true), _));
  base::HistogramTester histograms;
  base::ScopedMockElapsedTimersForTest mock_elapsed_timers_;
  ShowAndAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(SuggestionType::kFillPassword,
                                               u"Fill password",
                                               CreateTestPasswordDetails()),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0, 0}},
      MakeFormGlobalId(), field_id);
  const int64_t kMockElapsedTime =
      base::ScopedMockElapsedTimersForTest::kMockElapsedTime.InMilliseconds();
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationResult", true, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationTime2", kMockElapsedTime,
      1);
}

// Tests that password value is not filled if the driver cannot show Autofill UI
// when authentication completes.
TEST_P(PasswordManualFallbackFlowReauthTest,
       NoFillingIfCannotShowAutofillUiAfterAuthSucceeds) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce([this](const std::u16string&,
                       base::OnceCallback<void(bool)> callback) {
        ON_CALL(driver(), CanShowAutofillUi).WillByDefault(Return(false));
        std::move(callback).Run(/*auth_succeeded=*/true);
      });

  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(password_manager_client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  EXPECT_CALL(driver(), FillField).Times(0);
  ShowAndAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(SuggestionType::kFillPassword,
                                               u"Fill password",
                                               CreateTestPasswordDetails()),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0, 0}},
      MakeFormGlobalId(), field_id);
}

// Tests that authentication is requested when using fied-by-field filling to
// fill a password value on a non password field.
TEST_P(PasswordManualFallbackFlowReauthTest,
       RequestsAuthenticationWhenFillingdPasswordOnANonPasswordField) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(/*auth_succeeded=*/true));

  // Note that even when reauth before filling is not required, still asks for
  // authentication when the field is not a password field but the value being
  // filled is a password value.
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(false));
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(false));
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(password_manager_client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));

  EXPECT_CALL(driver(),
              FillField(field_id.renderer_id, std::u16string(u"password"),
                        autofill::FieldPropertiesFlags::
                            kAutofilledPasswordFormFilledViaManualFallback,
                        autofill::IsSensitiveValue(true), _));
  base::HistogramTester histograms;
  base::ScopedMockElapsedTimersForTest mock_elapsed_timers_;
  ShowAndAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(SuggestionType::kFillPassword,
                                               u"Fill password",
                                               CreateTestPasswordDetails()),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0, 0}},
      MakeFormGlobalId(), field_id);
  const int64_t kMockElapsedTime =
      base::ScopedMockElapsedTimersForTest::kMockElapsedTime.InMilliseconds();
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationResult", true, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordFilling.AuthenticationTime2", kMockElapsedTime,
      1);
}

// Test that unfinished authentication is cancelled if the "Fill password"
// suggestion is accepted again.
TEST_P(PasswordManualFallbackFlowReauthTest, CancelsAuthIfPreviousNotFinished) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  auto authenticator1 =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  auto authenticator1_ptr = authenticator1.get();
  EXPECT_CALL(*authenticator1, AuthenticateWithMessage);

  auto authenticator2 =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator2, AuthenticateWithMessage);

  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 2 : 0);
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 2);
  EXPECT_CALL(password_manager_client(), GetDeviceAuthenticator)
      .Times(2)
      .WillOnce(Return(testing::ByMove(std::move(authenticator1))))
      .WillOnce(Return(testing::ByMove(std::move(authenticator2))));
  ShowAndAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(SuggestionType::kFillPassword,
                                               u"Fill password",
                                               CreateTestPasswordDetails()),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0, 0}},
      MakeFormGlobalId(), field_id);

  EXPECT_CALL(*authenticator1_ptr, Cancel);
  ShowAndAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(SuggestionType::kFillPassword,
                                               u"Fill password",
                                               CreateTestPasswordDetails()),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0, 0}},
      MakeFormGlobalId(), field_id);
}

// Test that unfinished authentication is cancelled if the flow object is
// destroyed.
TEST_P(PasswordManualFallbackFlowReauthTest, CancelsAuthOnDestroy) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  auto authenticator_ptr = authenticator.get();
  EXPECT_CALL(*authenticator, AuthenticateWithMessage);

  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .WillByDefault(Return(true));
  ON_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(password_manager_client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);
  EXPECT_CALL(password_manager_client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));
  ShowAndAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(SuggestionType::kFillPassword,
                                               u"Fill password",
                                               CreateTestPasswordDetails()),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0, 0}},
      MakeFormGlobalId(), field_id);

  EXPECT_CALL(*authenticator_ptr, Cancel);
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(PasswordManualFallbackFlowReauthTest);

// Test that selecting "Manage passwords" suggestion doesn't trigger navigation.
TEST_F(PasswordManualFallbackFlowTest, SelectManagePasswordsEntry) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(password_manager_client(), NavigateToManagePasswordsPage)
      .Times(0);
  base::HistogramTester histograms;
  flow().DidSelectSuggestion(
      autofill::test::CreateAutofillSuggestion(
          SuggestionType::kAllSavedPasswordsEntry, u"Manage passwords"),
      MakeFormGlobalId(), field_id);
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordDropdownItemSelected",
      metrics_util::PasswordDropdownSelectedOption::kShowAll, 0);
}

// Test that selecting "Manage passwords" suggestion triggers page navigation
// and metric recording.
TEST_F(PasswordManualFallbackFlowTest, AcceptManagePasswordsEntry) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(password_manager_client(),
              NavigateToManagePasswordsPage(
                  ManagePasswordsReferrer::kPasswordDropdown));
  base::HistogramTester histograms;
  ShowAndAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          SuggestionType::kAllSavedPasswordsEntry, u"Manage passwords"),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {1}},
      MakeFormGlobalId(), field_id);
  histograms.ExpectUniqueSample(
      "PasswordManager.PasswordDropdownItemSelected",
      metrics_util::PasswordDropdownSelectedOption::kShowAll, 1);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_CHROMEOS)
TEST_F(PasswordManualFallbackFlowTest, ShowPasswordDetails) {
  PasswordForm form_com =
      CreateEntry("username@google.com", "password",
                  GURL("https://google.com/"), affiliations::MatchType::kExact);
  PasswordForm form_de =
      CreateEntry("username@google.com", "password", GURL("https://google.de/"),
                  affiliations::MatchType::kExact);
  profile_password_store().AddLogins(
      password_manager::FromPasswordForms({form_com, form_de}));

  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = MakeFieldGlobalId();
  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  EXPECT_CALL(password_manager_client(), OpenPasswordDetailsBubble(form_de));
  ShowAndAcceptSuggestion(
      autofill::test::CreateAutofillSuggestion(
          SuggestionType::kViewPasswordDetails, u"View details",
          Suggestion::PasswordSuggestionDetails(
              u"username@google.com", PasswordString(u"password"),
              "https://google.de/", u"google.de", false)),
      AutofillSuggestionDelegate::SuggestionMetadata{.multi_index = {0, 0}},
      MakeFormGlobalId(), field_id);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) ||
        // BUILDFLAG(IS_CHROMEOS)

// This class tests that "FillAfterSuggestion" password metrics are recorded
// correctly.
// The first parameter determines whether the suggestion is accepted or not.
// The second parameter determines whether the field is classified as target
// filling password or not.
// The third parameter determines whether the suggestion is taken from a search
// result list.
// The forth parameter determines whether the suggestion was accepted/selected
// from the root popup or from a subpopup.
class PasswordManualFallbackFlowFillAfterSuggestionMetricsTest
    : public PasswordManualFallbackFlowTest,
      public testing::WithParamInterface<std::tuple<bool, bool, bool, bool>> {
 public:
  // If true, the test will simulate both showing and accepting a suggestion. If
  // false, the test will simulate only showing the suggestion.
  bool SuggestionAccepted() const { return std::get<0>(GetParam()); }

  bool SuggestionFromSearchResult() const { return std::get<2>(GetParam()); }

  bool SuggestionAcceptedOnRootPopup() const { return std::get<3>(GetParam()); }

  bool IsClassifiedAsTargetFillingPassword() const {
    return std::get<1>(GetParam());
  }

  // The metric name is dependent on whether the field is classified as target
  // filling password or not.
  std::string MetricName() const {
    auto metric_name = [](std::string_view token) {
      return base::StrCat(
          {"Autofill.Funnel.", token, ".FillAfterSuggestion.Password"});
    };
    if (IsClassifiedAsTargetFillingPassword()) {
      return metric_name("ClassifiedAsTargetFilling");
    } else {
      return metric_name("NotClassifiedAsTargetFilling");
    }
  }
};

// Tests that top level suggestions are acceptable when suggestions are
// triggered on a login form.
TEST_F(PasswordManualFallbackFlowTest, Acceptability_OnLoginForm) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  // Simulate that the field is classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(Return(&form));

  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(Field(
              "suggestions", &AutofillClient::PopupOpenArgs::suggestions,
              ElementsAre(
                  EqualsSuggestion(SuggestionType::kTitle),
                  EqualsManualFallbackSuggestion(SuggestionType::kPasswordEntry,
                                                 /*is_acceptable=*/true),
                  EqualsSuggestion(SuggestionType::kTitle),
                  EqualsManualFallbackSuggestion(SuggestionType::kPasswordEntry,
                                                 /*is_acceptable=*/true),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kAllSavedPasswordsEntry)))),
          _));

  flow().RunFlow(username_element_global_id, gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);
}

// Tests that top level suggestions are not acceptable when suggestions are
// triggered on a signup form.
TEST_F(PasswordManualFallbackFlowTest, Acceptability_OnSignupForm) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.new_password_element_renderer_id =
      password_element_global_id.renderer_id;
  // Simulate that the field is classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(Return(&form));

  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(Field(
              "suggestions", &AutofillClient::PopupOpenArgs::suggestions,
              ElementsAre(
                  EqualsSuggestion(SuggestionType::kTitle),
                  EqualsManualFallbackSuggestion(SuggestionType::kPasswordEntry,
                                                 /*is_acceptable=*/false),
                  EqualsSuggestion(SuggestionType::kTitle),
                  EqualsManualFallbackSuggestion(SuggestionType::kPasswordEntry,
                                                 /*is_acceptable=*/false),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kAllSavedPasswordsEntry)))),
          _));

  flow().RunFlow(username_element_global_id, gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);
}

// Tests that top level suggestions are not acceptable when suggestions are
// triggered from a field that is not the main username or password field.
TEST_F(PasswordManualFallbackFlowTest, Acceptability_IrrelevantFocusedElement) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId username_element_global_id = MakeFieldGlobalId();
  FieldGlobalId password_element_global_id = MakeFieldGlobalId();
  FieldGlobalId other_field_id = MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = username_element_global_id.renderer_id;
  form.password_element_renderer_id = password_element_global_id.renderer_id;
  // Simulate that the field is classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, other_field_id.renderer_id))
      .WillRepeatedly(Return(&form));

  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSuggestions(
          AllOf(Field(
              "suggestions", &AutofillClient::PopupOpenArgs::suggestions,
              ElementsAre(
                  EqualsSuggestion(SuggestionType::kTitle),
                  EqualsManualFallbackSuggestion(SuggestionType::kPasswordEntry,
                                                 /*is_acceptable=*/false),
                  EqualsSuggestion(SuggestionType::kTitle),
                  EqualsManualFallbackSuggestion(SuggestionType::kPasswordEntry,
                                                 /*is_acceptable=*/false),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kAllSavedPasswordsEntry)))),
          _));

  flow().RunFlow(other_field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);
}

TEST_P(PasswordManualFallbackFlowFillAfterSuggestionMetricsTest,
       MetricsAreRecorded) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  FieldGlobalId field_id = autofill::test::MakeFieldGlobalId();

  PasswordForm form;
  form.username_element_renderer_id = field_id.renderer_id;
  form.password_element_renderer_id = autofill::test::MakeFieldRendererId();
  // Simulate that the field is/isn't classified as target filling password.
  EXPECT_CALL(password_form_cache(),
              GetPasswordForm(_, form.username_element_renderer_id))
      .WillRepeatedly(
          Return(IsClassifiedAsTargetFillingPassword() ? &form : nullptr));

  flow().RunFlow(field_id, gfx::RectF{}, TextDirection::LEFT_TO_RIGHT);

  base::HistogramTester histograms;
  autofill::Suggestion suggestion = autofill::test::CreateAutofillSuggestion(
      SuggestionType::kPasswordFieldByFieldFilling, u"password",
      Suggestion::PasswordSuggestionDetails(
          u"username", PasswordString(u"password"), "https://cross-domain.com/",
          u"same-domain.com",
          /*is_cross_domain=*/false));
  if (SuggestionAccepted()) {
    ShowAndAcceptSuggestion(
        suggestion,
        AutofillSuggestionDelegate::SuggestionMetadata{
            .multi_index = SuggestionAcceptedOnRootPopup()
                               ? std::vector<size_t>{0}
                               : std::vector<size_t>{0, 0},
            .from_search_result = SuggestionFromSearchResult()},
        form.form_data.global_id(), field_id);
    histograms.ExpectUniqueSample("Autofill.Suggestions.AcceptedType",
                                  SuggestionType::kPasswordFieldByFieldFilling,
                                  1);
    histograms.ExpectUniqueSample(
        "PasswordManager.ManualFallback.AcceptedSuggestion.SearchInputUsed",
        SuggestionFromSearchResult(), 1);
    histograms.ExpectUniqueSample(
        "PasswordManager.ManualFallback.AcceptedSuggestion.FromRootPopup",
        SuggestionAcceptedOnRootPopup(), 1);
  } else {
    flow().OnSuggestionsShown(base::span_from_ref(suggestion),
                              /*metadata=*/{});
    // Root popup acceptance metrics are only logged when suggestions are
    // accepted.
    histograms.ExpectTotalCount(
        "PasswordManager.ManualFallback.AcceptedSuggestion.FromRootPopup", 0);
  }
  // The metric of the metrics recorder is recorded only in the destructor.
  histograms.ExpectTotalCount(MetricName(), 0);
  ResetFlowAndMetricsRecorder();
  histograms.ExpectUniqueSample(MetricName(), SuggestionAccepted(), 1);
}

INSTANTIATE_TEST_SUITE_P(
    PasswordManualFallbackFlowTest,
    PasswordManualFallbackFlowFillAfterSuggestionMetricsTest,
    ::testing::Combine(testing::Bool(),
                       testing::Bool(),
                       testing::Bool(),
                       testing::Bool()),
    [](const testing::TestParamInfo<std::tuple<bool, bool, bool, bool>>& info) {
      return base::StrCat(
          {std::get<0>(info.param) ? "SuggestionAccepted" : "SuggestionShown",
           std::get<1>(info.param) ? "_ClassifiedAsTargetFilling"
                                   : "_NotClassifiedAsTargetFilling",
           std::get<2>(info.param) ? "_WithSearchInput" : "_NoSearchInput",
           std::get<3>(info.param) ? "_FromRootPopup" : "_FromRootpopup"});
    });

TEST_F(PasswordManualFallbackFlowTest,
       HidesPopupOnDestructionWhenSessionIdMatches) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  const AutofillClient::SuggestionUiSessionId kSessionId(1);
  base::WeakPtr<AutofillSuggestionDelegate> popup_delegate;
  EXPECT_CALL(autofill_client(), ShowAutofillSuggestions)
      .WillOnce([&](const AutofillClient::PopupOpenArgs&,
                    base::WeakPtr<AutofillSuggestionDelegate> delegate) {
        popup_delegate = delegate;
        return kSessionId;
      });
  flow().RunFlow(MakeFieldGlobalId(), gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);
  ASSERT_TRUE(popup_delegate);

  ON_CALL(autofill_client(), GetSessionIdForCurrentAutofillSuggestions)
      .WillByDefault(Return(kSessionId));
  // Hiding the popup must not call back into the flow that is being destroyed.
  EXPECT_CALL(
      autofill_client(),
      HideSuggestions(SuggestionHidingReason::kStaleData, Eq(std::nullopt)))
      .WillOnce([&] { EXPECT_FALSE(popup_delegate); });
  ResetFlowAndMetricsRecorder();
}

TEST_F(PasswordManualFallbackFlowTest,
       DoesNotHidePopupOnDestructionWhenSessionIdDiffers) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  const AutofillClient::SuggestionUiSessionId kSessionId(1);
  const AutofillClient::SuggestionUiSessionId kOtherSessionId(2);
  EXPECT_CALL(autofill_client(), ShowAutofillSuggestions)
      .WillOnce(Return(kSessionId));
  flow().RunFlow(MakeFieldGlobalId(), gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  ON_CALL(autofill_client(), GetSessionIdForCurrentAutofillSuggestions)
      .WillByDefault(Return(kOtherSessionId));
  EXPECT_CALL(autofill_client(), HideSuggestions).Times(0);
  ResetFlowAndMetricsRecorder();
}

TEST_F(PasswordManualFallbackFlowTest,
       DoesNotHidePopupOnDestructionIfFlowWasNeverRun) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  EXPECT_CALL(autofill_client(), GetSessionIdForCurrentAutofillSuggestions)
      .Times(0);
  EXPECT_CALL(autofill_client(), HideSuggestions).Times(0);
  ResetFlowAndMetricsRecorder();
}

TEST_F(PasswordManualFallbackFlowTest,
       DoesNotHidePopupOnDestructionWhenNoPopupIsShown) {
  InitializeFlow();
  ProcessPasswordStoreUpdates();

  EXPECT_CALL(autofill_client(), ShowAutofillSuggestions)
      .WillOnce(Return(AutofillClient::SuggestionUiSessionId(1)));
  flow().RunFlow(MakeFieldGlobalId(), gfx::RectF{},
                 TextDirection::LEFT_TO_RIGHT);

  ON_CALL(autofill_client(), GetSessionIdForCurrentAutofillSuggestions)
      .WillByDefault(Return(std::nullopt));
  EXPECT_CALL(autofill_client(), HideSuggestions).Times(0);
  ResetFlowAndMetricsRecorder();
}

}  // namespace

}  // namespace password_manager
