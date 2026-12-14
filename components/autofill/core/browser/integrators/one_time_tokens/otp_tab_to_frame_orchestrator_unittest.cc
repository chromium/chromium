// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/one_time_tokens/otp_tab_to_frame_orchestrator.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/functional/callback.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/autofill_trigger_source.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/form_structure_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_coordinator.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_metrics_tracker.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_phish_guard_delegate.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_suggestion.h"
#include "components/autofill/core/browser/logging/log_receiver.h"
#include "components/autofill/core/browser/logging/log_router.h"
#include "components/autofill/core/browser/logging/text_log_receiver.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/browser/ui/test_autofill_external_delegate.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/one_time_tokens/core/browser/fake_gmail_otp_backend.h"
#include "components/one_time_tokens/core/browser/fake_sms_otp_service.h"
#include "components/one_time_tokens/core/browser/one_time_token.h"
#include "components/one_time_tokens/core/browser/one_time_token_backend_notification.h"
#include "components/one_time_tokens/core/browser/one_time_token_type.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {
namespace {

using ::autofill::test::FormDescription;
using ::autofill::test::GetServerTypes;
using ::one_time_tokens::OneTimeToken;
using ::one_time_tokens::OneTimeTokenType;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Property;
using ::testing::Test;

constexpr char kTestUrl[] = "https://example.test";

auto HasValue(std::string_view code) {
  return ElementsAre(Property(&OneTimeToken::value, code));
}

class RecordingAutofillDriver : public TestAutofillDriver {
 public:
  using TestAutofillDriver::TestAutofillDriver;

  void RendererShouldTriggerSuggestions(
      const FieldGlobalId& field_id,
      AutofillSuggestionTriggerSource trigger_source) override {
    if (trigger_source ==
        AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable) {
      triggered_fields_.push_back(field_id);
    }
  }

  const std::vector<FieldGlobalId>& triggered_fields() const {
    return triggered_fields_;
  }
  void clear_triggered_fields() { triggered_fields_.clear(); }

 private:
  std::vector<FieldGlobalId> triggered_fields_;
};

class FakeOtpPhishGuardDelegate : public OtpPhishGuardDelegate {
 public:
  void StartOtpPhishGuardCheck(LocalFrameToken,
                               VerdictCallback callback) override {
    std::move(callback).Run(OneTimeTokensPhishGuardVerdict::kNotPhishing);
  }
};

class RecordingLogReceiver : public LogReceiver {
 public:
  explicit RecordingLogReceiver(LogRouter& log_router) {
    observation_.Observe(&log_router);
  }

  void LogEntry(const base::DictValue& entry) override {
    entries_.push_back(TextLogReceiver().LogEntryToText(entry));
  }

  const std::vector<std::string>& entries() const LIFETIME_BOUND {
    return entries_;
  }

 private:
  std::vector<std::string> entries_;
  base::ScopedObservation<LogRouter, LogReceiver> observation_{this};
};

class OtpTabToFrameOrchestratorTest
    : public Test,
      public WithTestAutofillClientDriverManager<TestAutofillClient,
                                                 RecordingAutofillDriver> {
 protected:
  void SetUp() override {
    InitAutofillClient();
    autofill_client().set_last_committed_primary_main_frame_url(GURL(kTestUrl));

    auto sms_service = std::make_unique<one_time_tokens::FakeSmsOtpService>();
    sms_otp_service_ = sms_service.get();
    autofill_client().set_sms_otp_service(std::move(sms_service));
    autofill_client().set_otp_phish_guard_delegate(
        std::make_unique<FakeOtpPhishGuardDelegate>());

    CreateAndActivateAutofillDriver();
  }

  void TearDown() override {
    sms_otp_service_ = nullptr;
    DestroyAutofillClient();
  }

  const FormStructure& AddOtpForm(size_t fields = 1,
                                  GURL url = GURL(kTestUrl)) {
    FormDescription form_description = {
        .host_frame = autofill_driver().GetFrameToken(),
        .main_frame_origin = url::Origin::Create(url),
    };
    for (size_t i = 0; i < fields; ++i) {
      form_description.fields.push_back(
          {.server_type = ONE_TIME_CODE,
           .host_frame = autofill_driver().GetFrameToken(),
           .origin = url::Origin::Create(url)});
    }
    return AddOtpForm(form_description);
  }

  const FormStructure& AddOtpForm(const FormDescription& form_description) {
    FormData form = test::GetFormData(form_description);
    FormGlobalId form_id = form.global_id();
    auto form_structure = std::make_unique<FormStructure>(form);
    test_api(*form_structure).SetFieldTypes(GetServerTypes(form_description));
    test_api(*form_structure).AssignSections();
    test_api(autofill_manager())
        .AddSeenFormStructure(std::move(form_structure));
    test_api(autofill_manager()).OnFieldTypesDeterminedImpl({form_id});

    autofill_manager().NotifyObservers(
        &AutofillManager::Observer::OnFieldTypesDetermined, form_id,
        AutofillManager::Observer::FieldTypeSource::kAutofillServer,
        /*small_forms_were_parsed=*/false);
    return *autofill_manager().FindCachedFormById(form_id);
  }

  std::vector<OneTimeToken> QuerySuggestions(const FormStructure& form,
                                             const FormFieldData& field) {
    base::test::TestFuture<std::vector<OneTimeToken>> future;
    test_api(autofill_manager())
        .otp_manager()
        ->GetOtpSuggestions(form, field, future.GetCallback());
    return future.Take();
  }

  void SendSmsOtp(const std::string& code) {
    task_environment_.AdvanceClock(base::Milliseconds(1));
    sms_otp_service_->SimulateOtpArrived(
        OneTimeToken(OneTimeTokenType::kSmsOtp, code, base::TimeTicks::Now()));
  }

  base::test::ScopedFeatureList feature_list_{
      features::kAutofillOtpCoordinator};
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  raw_ptr<one_time_tokens::FakeSmsOtpService> sms_otp_service_ = nullptr;
};

// Tests that OTP suggestions are served on all fields of an OTP form and that
// a proactive dropdown trigger is dispatched to the focused field.
TEST_F(OtpTabToFrameOrchestratorTest,
       ServesSuggestionsAndTriggersProactivelyOnFocusedField) {
  const FormStructure& form = AddOtpForm(/*fields=*/2);
  const AutofillField* field0 = form.field(0);
  const AutofillField* field1 = form.field(1);

  EXPECT_THAT(QuerySuggestions(form, *field0), IsEmpty());

  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFocusOnFormField, form.global_id(),
      field1->global_id());
  SendSmsOtp("654321");

  EXPECT_THAT(autofill_driver().triggered_fields(),
              ElementsAre(field1->global_id()));
  EXPECT_THAT(QuerySuggestions(form, *field0), HasValue("654321"));
  EXPECT_THAT(QuerySuggestions(form, *field1), HasValue("654321"));
}

// Tests that recording an OTP suggestion as displayed on a field suppresses
// subsequent proactive dropdown triggers for the same token value.
TEST_F(OtpTabToFrameOrchestratorTest,
       OnSuggestionsShownSuppressesProactiveTriggerForSameCode) {
  const FormStructure& form = AddOtpForm(/*fields=*/2);
  const AutofillField* field0 = form.field(0);

  // Focus a non-OTP field so the first arrival of "654321" does not trigger a
  // proactive popup.
  FieldGlobalId non_otp_field(autofill_driver().GetFrameToken(),
                              FieldRendererId(999));
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFocusOnFormField, form.global_id(),
      non_otp_field);
  SendSmsOtp("654321");
  EXPECT_THAT(autofill_driver().triggered_fields(), IsEmpty());

  // Query suggestions on `field0`, mark "654321" as shown, focus `field0`, and
  // resend "654321": no proactive trigger should fire.
  EXPECT_THAT(QuerySuggestions(form, *field0), HasValue("654321"));
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnSuggestionsShown,
      std::vector<Suggestion>{
          Suggestion(u"654321", SuggestionType::kOneTimePasswordEntry)});
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFocusOnFormField, form.global_id(),
      field0->global_id());
  SendSmsOtp("654321");
  EXPECT_THAT(autofill_driver().triggered_fields(), IsEmpty());
}

// Tests that proactive dropdown triggers are suppressed when a non-OTP field
// has focus, while suggestions remain available reactively.
TEST_F(OtpTabToFrameOrchestratorTest, SuppressesProactiveTriggerOnNonOtpFocus) {
  const FormStructure& form = AddOtpForm();
  const AutofillField* field = form.field(0);

  FieldGlobalId non_otp_field(autofill_driver().GetFrameToken(),
                              FieldRendererId(999));
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFocusOnFormField, form.global_id(),
      non_otp_field);

  SendSmsOtp("111111");
  EXPECT_THAT(autofill_driver().triggered_fields(), IsEmpty());
  EXPECT_THAT(QuerySuggestions(form, *field), HasValue("111111"));
}

// Tests that typing into a non-OTP field does not suppress a later proactive
// trigger once an OTP field has focus.
TEST_F(OtpTabToFrameOrchestratorTest,
       TypingInNonOtpFieldDoesNotSuppressProactiveTrigger) {
  const FormStructure& form = AddOtpForm();
  const AutofillField* field = form.field(0);

  FieldGlobalId non_otp_field(autofill_driver().GetFrameToken(),
                              FieldRendererId(999));
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFocusOnFormField, form.global_id(),
      non_otp_field);
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeTextFieldValueChanged,
      form.global_id(), non_otp_field);
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnAfterTextFieldValueChanged,
      form.global_id(), non_otp_field);
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFocusOnFormField, form.global_id(),
      field->global_id());

  SendSmsOtp("444444");
  EXPECT_THAT(autofill_driver().triggered_fields(),
              ElementsAre(field->global_id()));
  EXPECT_THAT(QuerySuggestions(form, *field), HasValue("444444"));
}

// Tests that submitting an OTP form consumes the submitted value and that a
// newer OTP is still offered and proactively triggered on a new OTP form.
TEST_F(OtpTabToFrameOrchestratorTest,
       OnBeforeFormSubmittedConsumesSubmittedCode) {
  const FormStructure& form = AddOtpForm();
  const AutofillField* field = form.field(0);

  SendSmsOtp("222222");
  EXPECT_THAT(QuerySuggestions(form, *field), HasValue("222222"));

  FormData submitted_form = form.ToFormData();
  test_api(submitted_form).field(0).set_value(u"222222");
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFormSubmitted, submitted_form);
  EXPECT_THAT(QuerySuggestions(form, *field), IsEmpty());

  test_api(autofill_manager()).ClearFormStructures();
  const FormStructure& form2 = AddOtpForm();
  EXPECT_THAT(QuerySuggestions(form2, *form2.field(0)), IsEmpty());
  SendSmsOtp("222222");
  EXPECT_THAT(QuerySuggestions(form2, *form2.field(0)), IsEmpty());

  // A fresh OTP arriving after submission is offered on `form2` and
  // proactively triggers on its focused OTP field.
  autofill_driver().clear_triggered_fields();
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFocusOnFormField, form2.global_id(),
      form2.field(0)->global_id());
  SendSmsOtp("333333");
  EXPECT_THAT(autofill_driver().triggered_fields(),
              ElementsAre(form2.field(0)->global_id()));
  EXPECT_THAT(QuerySuggestions(form2, *form2.field(0)), HasValue("333333"));
}

// Tests that submitting an OTP form that stays in the DOM unchanged (e.g. a
// single-page app rejecting an incorrect code via XHR, so the form is not
// re-classified) keeps listening, so that a resent OTP is offered and
// proactively triggered, and that listening stops once the form is removed.
TEST_F(OtpTabToFrameOrchestratorTest,
       KeepsListeningAfterSubmissionUntilFormIsRemoved) {
  const FormStructure& form = AddOtpForm();
  const AutofillField* field = form.field(0);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);

  FormData submitted_form = form.ToFormData();
  test_api(submitted_form).field(0).set_value(u"000000");
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFormSubmitted, submitted_form);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);

  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFocusOnFormField, form.global_id(),
      field->global_id());
  SendSmsOtp("123456");
  EXPECT_THAT(autofill_driver().triggered_fields(),
              ElementsAre(field->global_id()));
  EXPECT_THAT(QuerySuggestions(form, *field), HasValue("123456"));

  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFormsSeen,
      /*updated_forms=*/std::vector<FormGlobalId>{},
      /*removed_forms=*/std::vector<FormGlobalId>{form.global_id()});
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnAfterFormsSeen,
      /*updated_forms=*/std::vector<FormGlobalId>{},
      /*removed_forms=*/std::vector<FormGlobalId>{form.global_id()});
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
}

TEST_F(OtpTabToFrameOrchestratorTest,
       FillOrPreviewFormMarksOtpConsumedAcrossFields) {
  const FormStructure& form = AddOtpForm(/*fields=*/2);
  const AutofillField* field0 = form.field(0);
  const AutofillField* field1 = form.field(1);

  SendSmsOtp("42");
  EXPECT_THAT(QuerySuggestions(form, *field0), HasValue("42"));
  EXPECT_THAT(QuerySuggestions(form, *field1), HasValue("42"));

  OtpFillData fill_data = CreateFillDataForOtpSuggestion(form, *field0, u"42");
  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kPreview, form.global_id(), field0->global_id(),
      FillingProduct::kOneTimePassword, &fill_data,
      AutofillTriggerSource::kPopup, /*require_user_confirmation=*/false,
      /*blocked_fields=*/{});
  EXPECT_THAT(QuerySuggestions(form, *field0), HasValue("42"));
  EXPECT_THAT(QuerySuggestions(form, *field1), HasValue("42"));

  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(), field0->global_id(),
      FillingProduct::kOneTimePassword, &fill_data,
      AutofillTriggerSource::kPopup, /*require_user_confirmation=*/false,
      /*blocked_fields=*/{field0->global_id(), field1->global_id()});
  test_api(autofill_manager()).RunPendingPostFillTasks();
  EXPECT_THAT(QuerySuggestions(form, *field0), HasValue("42"));
  EXPECT_THAT(QuerySuggestions(form, *field1), HasValue("42"));

  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(), field0->global_id(),
      FillingProduct::kOneTimePassword, &fill_data,
      AutofillTriggerSource::kPopup, /*require_user_confirmation=*/false,
      /*blocked_fields=*/{});
  test_api(autofill_manager()).RunPendingPostFillTasks();

  EXPECT_THAT(QuerySuggestions(form, *field0), IsEmpty());
  EXPECT_THAT(QuerySuggestions(form, *field1), IsEmpty());
}

// Tests that destroying and recreating the frame orchestrator retains token
// eligibility and cached tokens via the tab coordinator.
TEST_F(OtpTabToFrameOrchestratorTest,
       RetainsEligibilityAndCachedTokensAcrossOrchestratorRecreation) {
  const FormStructure& form = AddOtpForm();
  SendSmsOtp("333333");
  EXPECT_THAT(QuerySuggestions(form, *form.field(0)), HasValue("333333"));

  test_api(autofill_manager()).Reset();
  const FormStructure& form2 = AddOtpForm();
  EXPECT_THAT(QuerySuggestions(form2, *form2.field(0)), HasValue("333333"));
}

// Tests that inactive frames in BFCache drop deliveries, that
// `kInactive -> kActive` does not start listening before commit, and that
// reconciling once committed (e.g. on `DidFinishNavigation()`) resumes OTP
// listening.
TEST_F(OtpTabToFrameOrchestratorTest,
       RestoringFromBFCacheRescansFormsAndResumesListening) {
  const FormStructure& form = AddOtpForm();
  SendSmsOtp("333333");
  EXPECT_THAT(QuerySuggestions(form, *form.field(0)), HasValue("333333"));

  // Simulate BFCache deactivation of the sole driver without creating a
  // replacement primary main frame.
  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);
  DeactivateAutofillDriver(autofill_driver());
  EXPECT_THAT(QuerySuggestions(form, *form.field(0)), IsEmpty());

  // Reactivating from `kInactive` waits for `DidFinishNavigation()` rather
  // than subscribing while `IsContextSecure()` may still reflect the departing
  // page.
  ActivateAutofillDriver(autofill_driver());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
  EXPECT_THAT(QuerySuggestions(form, *form.field(0)), IsEmpty());

  autofill_client().GetOtpCoordinator()->ReconcileListeningState();
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);
  EXPECT_THAT(QuerySuggestions(form, *form.field(0)), HasValue("333333"));
}

// Tests that the orchestrator stops listening when field classifications change
// to non-OTP or when forms are removed from the manager.
TEST_F(OtpTabToFrameOrchestratorTest,
       StopsListeningWhenFieldTypeChangesOrFormIsRemoved) {
  const FormStructure& form = AddOtpForm();
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);

  test_api(const_cast<FormStructure&>(form)).SetFieldTypes({NAME_FIRST});
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnFieldTypesDetermined, form.global_id(),
      AutofillManager::Observer::FieldTypeSource::kAutofillServer,
      /*small_forms_were_parsed=*/false);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);

  const FormStructure& form2 = AddOtpForm();
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFormsSeen,
      /*updated_forms=*/std::vector<FormGlobalId>{},
      /*removed_forms=*/std::vector<FormGlobalId>{form2.global_id()});
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnAfterFormsSeen,
      /*updated_forms=*/std::vector<FormGlobalId>{},
      /*removed_forms=*/std::vector<FormGlobalId>{form2.global_id()});
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
}

// Verifies that `GetOtpSuggestions()` returns `{}` immediately when no OTP is
// cached, renews the underlying source subscription, and proactively triggers
// the OTP popup once an SMS OTP arrives asynchronously.
TEST_F(OtpTabToFrameOrchestratorTest,
       GetOtpSuggestionsReturnsImmediatelyAndRenewsSubscription) {
  const FormStructure& form = AddOtpForm();
  const AutofillField* field = form.field(0);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);

  // Expire the initial SMS subscription before any OTP arrives.
  task_environment_.FastForwardBy(base::Minutes(1) + base::Seconds(1));
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);

  // Querying suggestions returns `{}` immediately and renews the subscription.
  EXPECT_THAT(QuerySuggestions(form, *field), IsEmpty());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);

  // When an SMS OTP arrives asynchronously, it triggers a proactive popup on
  // the focused OTP field.
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFocusOnFormField, form.global_id(),
      field->global_id());
  SendSmsOtp("654321");
  EXPECT_THAT(autofill_driver().triggered_fields(),
              ElementsAre(field->global_id()));
  EXPECT_THAT(QuerySuggestions(form, *field), HasValue("654321"));
}

// Tests that detecting an OTP form logs to chrome://autofill-internals that the
// form is handled by `OtpCoordinator`.
TEST_F(OtpTabToFrameOrchestratorTest,
       LogsOtpCoordinatorStatusOnOtpFormDetection) {
  RecordingLogReceiver log_receiver(autofill_client().log_router());
  const FormStructure& form = AddOtpForm();

  EXPECT_THAT(
      log_receiver.entries(),
      Contains(base::StrCat({"OTP field detected in web form.\nForm ID: ",
                             base::ToString(form.global_id()),
                             "\nHandled by OtpCoordinator.\n"})));
}

// Verifies that a stitched form containing both a cross-origin `ONE_TIME_CODE`
// field and a same-origin `ONE_TIME_CODE` field still subscribes, serves
// suggestions, and triggers proactively only on the same-origin field.
TEST_F(OtpTabToFrameOrchestratorTest,
       StitchedFormWithCrossOriginAndSameOriginOtpFields) {
  const url::Origin main_origin = url::Origin::Create(GURL(kTestUrl));
  const url::Origin cross_origin =
      url::Origin::Create(GURL("https://attacker.test"));
  const FormStructure& form = AddOtpForm(FormDescription{
      .fields =
          {
              {.server_type = ONE_TIME_CODE,
               .host_frame = autofill_driver().GetFrameToken(),
               .name = u"attacker_otp",
               .origin = cross_origin},
              {.server_type = ONE_TIME_CODE,
               .host_frame = autofill_driver().GetFrameToken(),
               .name = u"main_otp",
               .origin = main_origin},
          },
      .host_frame = autofill_driver().GetFrameToken(),
      .main_frame_origin = main_origin,
  });
  const AutofillField* cross_origin_field = form.field(0);
  const AutofillField* same_origin_field = form.field(1);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);

  // Focusing the cross-origin `ONE_TIME_CODE` field suppresses proactive
  // triggers and returns empty suggestions, while the same-origin field gets
  // the OTP reactively.
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFocusOnFormField, form.global_id(),
      cross_origin_field->global_id());
  SendSmsOtp("654321");
  EXPECT_THAT(autofill_driver().triggered_fields(), IsEmpty());
  EXPECT_THAT(QuerySuggestions(form, *cross_origin_field), IsEmpty());
  EXPECT_THAT(QuerySuggestions(form, *same_origin_field), HasValue("654321"));

  // Focusing the same-origin OTP field allows a newer OTP to trigger
  // proactively on the same-origin field.
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnBeforeFocusOnFormField, form.global_id(),
      same_origin_field->global_id());
  SendSmsOtp("123456");
  EXPECT_THAT(autofill_driver().triggered_fields(),
              ElementsAre(same_origin_field->global_id()));
  EXPECT_THAT(QuerySuggestions(form, *cross_origin_field), IsEmpty());
  EXPECT_THAT(QuerySuggestions(form, *same_origin_field), HasValue("123456"));
}

// Tests that the full `BrowserAutofillManager` -> `OtpTabToFrameOrchestrator`
// -> `OtpCoordinator` suggestion pipeline ignores the trigger field's value and
// autofilled state.
TEST_F(OtpTabToFrameOrchestratorTest,
       BrowserAutofillManagerSuggestionsIgnoreFieldValue) {
  auto external_delegate =
      std::make_unique<TestAutofillExternalDelegate>(&autofill_manager());
  TestAutofillExternalDelegate* external_delegate_ptr = external_delegate.get();
  test_api(autofill_manager())
      .SetExternalDelegate(std::move(external_delegate));

  FormData form = AddOtpForm().ToFormData();
  SendSmsOtp("654321");

  for (const auto& [field_value, is_autofilled] :
       std::vector<std::pair<std::u16string, bool>>{{u"", false},
                                                    {u"65", false},
                                                    {u"99", false},
                                                    {u"654321", false},
                                                    {u"654321", true},
                                                    {u"654-321", true}}) {
    SCOPED_TRACE(testing::Message()
                 << "field_value=" << base::UTF16ToUTF8(field_value)
                 << ", is_autofilled=" << is_autofilled);
    external_delegate_ptr->OnAutofillAvailabilityEvent(
        mojom::AutofillSuggestionAvailability::kNoSuggestions);
    ASSERT_FALSE(
        external_delegate_ptr->has_suggestions_available_on_field_focus());
    test_api(form).field(0).set_value(field_value);
    test_api(form).field(0).set_is_autofilled_according_to_renderer(
        is_autofilled);
    autofill_manager().OnAskForValuesToFill(
        form, form.fields()[0].global_id(), gfx::Rect(),
        AutofillSuggestionTriggerSource::kTextFieldValueChanged,
        /*password_request=*/std::nullopt, AutofillManagerTestApi::pass_key());
    ASSERT_TRUE(external_delegate_ptr->on_suggestions_returned_seen());
    ASSERT_EQ(external_delegate_ptr->suggestions().size(), 1u);
    EXPECT_EQ(external_delegate_ptr->suggestions()[0].type,
              SuggestionType::kOneTimePasswordEntry);
    EXPECT_EQ(external_delegate_ptr->suggestions()[0].main_text.value,
              u"654321");
    external_delegate_ptr->OnSuggestionsShown(
        external_delegate_ptr->suggestions(), {});
    EXPECT_TRUE(
        external_delegate_ptr->has_suggestions_available_on_field_focus());
  }
}

// Tests that an insecure client context prevents OTP subscriptions and serving
// even when the form's origin is HTTPS, and tears down existing subscriptions
// when reclassified while insecure.
TEST_F(OtpTabToFrameOrchestratorTest,
       DoesNotSubscribeOrServeWhenClientContextIsInsecure) {
  // Keep the form HTTPS because `OtpFieldDetector::IsOtpForm()` already rejects
  // `http://` forms; setting an `http://` URL on `TestAutofillClient` isolates
  // `IsContextSecure()` (modeling e.g. an HTTPS page whose context is
  // insecure).
  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("http://example.test"));
  const FormStructure& form =
      AddOtpForm(/*fields=*/1, GURL("https://example.test"));
  const AutofillField* field = form.field(0);

  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
  SendSmsOtp("654321");
  EXPECT_THAT(autofill_driver().triggered_fields(), IsEmpty());
  EXPECT_THAT(QuerySuggestions(form, *field), IsEmpty());

  // Reclassifying a previously subscribed form while the context is insecure
  // tears down the subscription.
  autofill_client().set_last_committed_primary_main_frame_url(GURL(kTestUrl));
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnFieldTypesDetermined, form.global_id(),
      AutofillManager::Observer::FieldTypeSource::kAutofillServer,
      /*small_forms_were_parsed=*/false);
  ASSERT_EQ(sms_otp_service_->num_subscribers(), 1u);

  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("http://example.test"));
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnFieldTypesDetermined, form.global_id(),
      AutofillManager::Observer::FieldTypeSource::kAutofillServer,
      /*small_forms_were_parsed=*/false);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
}

// Tests that `OtpMetricsTracker` still records detected HTTPS OTP forms when
// `IsContextSecure()` is false (matching `OtpManagerImpl` to avoid
// experiment-arm metric skew) while OTP subscriptions remain blocked.
TEST_F(OtpTabToFrameOrchestratorTest,
       NotifiesOtpMetricsTrackerWhenClientContextIsInsecure) {
  base::test::ScopedFeatureList metrics_feature_list(
      features::kAutofillGmailOtpPreLaunchMetrics);
  base::HistogramTester histogram_tester;
  one_time_tokens::FakeGmailOtpBackend gmail_otp_backend;
  autofill_client().set_otp_metrics_tracker(std::make_unique<OtpMetricsTracker>(
      &gmail_otp_backend, autofill_client()));

  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("http://example.test"));
  AddOtpForm(/*fields=*/1, GURL("https://example.test"));
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);

  constexpr base::TimeDelta kLatency = base::Seconds(5);
  task_environment_.FastForwardBy(kLatency);
  gmail_otp_backend.OnIncomingOneTimeTokenBackendNotification(
      one_time_tokens::OneTimeTokenBackendNotification());
  histogram_tester.ExpectUniqueTimeSample(
      OtpMetricsTracker::kFieldDetectionToTickleLatencyHistogram, kLatency, 1);

  // Destroy the tracker before `gmail_otp_backend` goes out of scope.
  autofill_client().set_otp_metrics_tracker(nullptr);
}

// Tests that `kInactive -> kActive` transitions (for both main frames and
// subframes) do not subscribe even while `IsContextSecure()` still reflects a
// departing secure page, that `kPendingReset -> kActive` while insecure stays
// unsubscribed, and that `ReconcileListeningState()` resumes once secure.
TEST_F(OtpTabToFrameOrchestratorTest,
       ActivationsDoNotSubscribeBeforeSecureReconcile) {
  const FormStructure& form = AddOtpForm();
  const AutofillField* field = form.field(0);
  ASSERT_EQ(sms_otp_service_->num_subscribers(), 1u);

  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);
  DeactivateAutofillDriver(autofill_driver());
  ASSERT_EQ(sms_otp_service_->num_subscribers(), 0u);

  // Main-frame `kInactive -> kActive` does not subscribe even while
  // `IsContextSecure()` is still true (pre-commit BFCache restore window).
  ASSERT_TRUE(autofill_client().IsContextSecure());
  ActivateAutofillDriver(autofill_driver());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);

  // Subframe `kInactive -> kActive` likewise does not subscribe before commit.
  CreateAutofillDriver();
  RecordingAutofillDriver& subframe_driver = autofill_driver(1);
  subframe_driver.SetParent(&autofill_driver(0));
  ActivateAutofillDriver(subframe_driver);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);

  // `kPendingReset -> kActive` while insecure stays unsubscribed.
  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("http://other.test"));
  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnAutofillManagerStateChanged,
      AutofillManager::LifecycleState::kPendingReset,
      AutofillManager::LifecycleState::kActive);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
  SendSmsOtp("654321");
  EXPECT_THAT(autofill_driver().triggered_fields(), IsEmpty());
  EXPECT_THAT(QuerySuggestions(form, *field), IsEmpty());

  // Once the committed context becomes secure and `ReconcileListeningState()`
  // runs (e.g. on `DidFinishNavigation()`), listening and serving resume.
  autofill_client().set_last_committed_primary_main_frame_url(GURL(kTestUrl));
  autofill_client().GetOtpCoordinator()->ReconcileListeningState();
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);
  SendSmsOtp("777888");
  EXPECT_THAT(QuerySuggestions(form, *field), HasValue("777888"));
}

}  // namespace
}  // namespace autofill
