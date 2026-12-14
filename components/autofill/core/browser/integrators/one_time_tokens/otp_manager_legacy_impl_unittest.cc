// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/one_time_tokens/otp_manager_legacy_impl.h"

#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/form_structure_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_driver_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_manager_legacy_impl_test_api.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/one_time_tokens/core/browser/fake_sms_otp_service.h"
#include "components/one_time_tokens/core/browser/one_time_token.h"
#include "components/one_time_tokens/core/browser/one_time_token_retrieval_error.h"
#include "components/one_time_tokens/core/common/one_time_token_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::autofill::test::FormDescription;
using ::autofill::test::GetServerTypes;
using ::base::test::RunOnceCallback;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::Property;
using ::testing::Test;

namespace autofill {

namespace {

using enum OneTimeTokensPhishGuardVerdict;

constexpr char kDefaultOtpValue[] = "123456";

constexpr char kPhishGuardCheckPerformedHistogram[] =
    "Autofill.OneTimeTokens.PhishGuard.CheckPerformed";
constexpr char kPhishGuardLatencyHistogram[] =
    "Autofill.OneTimeTokens.PhishGuard.Latency";
constexpr char kPhishGuardVerdictHistogram[] =
    "Autofill.OneTimeTokens.PhishGuard.Verdict";

class MockOtpPhishGuardDelegate : public OtpPhishGuardDelegate {
 public:
  MOCK_METHOD(void,
              StartOtpPhishGuardCheck,
              (LocalFrameToken, VerdictCallback),
              (override));
};

}  // namespace

class OtpManagerLegacyImplTest
    : public Test,
      public WithTestAutofillClientDriverManager<TestAutofillClient,
                                                 TestAutofillDriver> {
 public:
  OtpManagerLegacyImplTest() = default;
  ~OtpManagerLegacyImplTest() override = default;

  void SetUp() override {
    InitAutofillClient();
    autofill_client().set_last_committed_primary_main_frame_url(
        GURL("https://example.test"));
    auto otp_phish_guard_delegate =
        std::make_unique<MockOtpPhishGuardDelegate>();
    autofill_client().set_otp_phish_guard_delegate(
        std::move(otp_phish_guard_delegate));
    CreateAndActivateAutofillDriver();
    test_field_.set_origin(url::Origin::Create(GURL("https://example.test")));
  }

  const FormStructure* AddForm(const FormDescription& form_description,
                               size_t driver_index = 0) {
    TestBrowserAutofillManager& manager = autofill_manager(driver_index);
    FormData form = test::GetFormData(form_description);
    FormGlobalId form_id = form.global_id();
    auto form_structure = std::make_unique<FormStructure>(form);
    test_api(*form_structure).SetFieldTypes(GetServerTypes(form_description));
    test_api(*form_structure).AssignSections();
    test_api(manager).AddSeenFormStructure(std::move(form_structure));
    test_api(manager).OnFieldTypesDeterminedImpl({form_id});

    // This would typically happen during parsing but is skipped if a form is
    // injected via the test API.
    manager.NotifyObservers(
        &TestBrowserAutofillManager::Observer::OnFieldTypesDetermined, form_id,
        TestBrowserAutofillManager::Observer::FieldTypeSource::kAutofillAiModel,
        /*small_forms_were_parsed=*/false);
    const FormStructure* cached_form = manager.FindCachedFormById(form_id);
    if (cached_form && !cached_form->fields().empty()) {
      test_field_ = *cached_form->field(0);
    }
    return cached_form;
  }

  const FormStructure* AddFormWithOtpField(
      std::optional<url::Origin> field_origin = std::nullopt,
      std::optional<url::Origin> main_frame_origin = std::nullopt,
      bool is_focusable = true,
      size_t driver_index = 0) {
    FormDescription form_description = {
        .fields =
            {
                {.server_type = ONE_TIME_CODE,
                 .host_frame = autofill_driver(driver_index).GetFrameToken(),
                 .is_focusable = is_focusable,
                 .label = u"OTP",
                 .name = u"otp",
                 .origin = field_origin},
            },
        .host_frame = autofill_driver(driver_index).GetFrameToken(),
        .main_frame_origin = main_frame_origin,
    };
    return AddForm(form_description, driver_index);
  }

  const FormStructure* AddFormWithFirstNameField() {
    FormDescription form_description = {
        .fields = {
            {.server_type = NAME_FIRST, .label = u"First name", .name = u"fn"},
        }};
    return AddForm(form_description);
  }

  MockOtpPhishGuardDelegate& otp_phish_guard_delegate() {
    return static_cast<MockOtpPhishGuardDelegate&>(
        *autofill_client().GetOtpPhishGuardDelegate());
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  one_time_tokens::FakeSmsOtpService sms_otp_service_;
  base::HistogramTester histogram_tester_;
  FormFieldData test_field_;
};

// Tests that no SMS OTP subscription is started if a form does not contain an
// OTP field.
TEST_F(OtpManagerLegacyImplTest, NonOtpForm_NoQueryIssued) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  // As the form has no OTP field, no SMS OTP subscription is started.
  AddFormWithFirstNameField();
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);
}

// Tests that an SMS OTP subscription is started if a form contains an OTP
// field.
TEST_F(OtpManagerLegacyImplTest, OtpForm_QueryIssued) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  // As the form has a OTP field, an SMS OTP subscription is started.
  AddFormWithOtpField();
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 1u);
}

// Tests that observing an OTP field triggers an OTP retrieval from the
// `SmsOtpService`, and that the results are correctly passed to the
// `GetOtpSuggestions` callback.
TEST_F(OtpManagerLegacyImplTest, GetOtpSuggestions_TriggersFirstRetrieval) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck)
      .WillOnce(RunOnceCallback<1>(kNotPhishing));

  // Observing an OTP field is supposed to trigger an SMS OTP request.
  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);
  ASSERT_EQ(sms_otp_service_.num_subscribers(), 1u);
  sms_otp_service_.SimulateOtpArrived(otp);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  ASSERT_EQ(future.Get().size(), 1u);
  EXPECT_EQ(future.Get()[0].value(), otp.value());
}

// Tests that `GetOtpSuggestions` waits with the callback if an SMS OTP
// retrieval is in progress.
TEST_F(OtpManagerLegacyImplTest,
       GetOtpSuggestions_DoesNotTriggerWhileInProgress) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck)
      .WillOnce(RunOnceCallback<1>(kNotPhishing));

  // Observing an OTP field is supposed to trigger an SMS OTP request.
  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);
  ASSERT_EQ(sms_otp_service_.num_subscribers(), 1u);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  // The future should not be ready yet, as no SMS OTP has arrived.
  EXPECT_FALSE(future.IsReady());

  // Now, let an SMS OTP arrive.
  sms_otp_service_.SimulateOtpArrived(otp);

  // The future should now be ready, and contain the OTP.
  EXPECT_TRUE(future.IsReady());
  ASSERT_EQ(future.Get().size(), 1u);
  EXPECT_EQ(future.Get()[0].value(), otp.value());
}

// Tests that `GetOtpSuggestions` immediately returns any OTPs that have
// already been fetched.
TEST_F(OtpManagerLegacyImplTest, GetOtpSuggestions_FetchesSmsOnlyOnce) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck)
      .WillOnce(RunOnceCallback<1>(kNotPhishing))
      .WillOnce(RunOnceCallback<1>(kNotPhishing));

  // Observing an OTP field is supposed to trigger an SMS OTP request.
  const FormStructure* form1 = AddFormWithOtpField();
  ASSERT_TRUE(form1);
  ASSERT_EQ(sms_otp_service_.num_subscribers(), 1u);
  sms_otp_service_.SimulateOtpArrived(otp);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future1;
  otp_manager.GetOtpSuggestions(*form1, test_field_, future1.GetCallback());

  ASSERT_EQ(future1.Get().size(), 1u);
  EXPECT_EQ(future1.Get()[0].value(), otp.value());

  // Adding a second OTP form should not trigger a new SMS OTP retrieval but
  // renew the existing subscription.
  const FormStructure* form2 = AddFormWithOtpField();
  ASSERT_TRUE(form2);
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 1u);

  // The results of the first result should still be delivered.
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future2;
  otp_manager.GetOtpSuggestions(*form2, test_field_, future2.GetCallback());

  ASSERT_EQ(future2.Get().size(), 1u);
  EXPECT_EQ(future2.Get()[0].value(), otp.value());
}

// Tests that if `GetOtpSuggestions` is called twice, only the callback from
// the second call is run when OTPs are fetched.
TEST_F(OtpManagerLegacyImplTest,
       GetOtpSuggestions_NewCallInvalidatesOldCallback) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck)
      .WillOnce(RunOnceCallback<1>(kNotPhishing));

  // Observing an OTP field is supposed to trigger an SMS OTP request.
  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future1;
  otp_manager.GetOtpSuggestions(*form, test_field_, future1.GetCallback());

  // The future should not be ready yet, as no SMS OTP has arrived.
  EXPECT_FALSE(future1.IsReady());

  // Call GetOtpSuggestions again. This should invalidate the first callback by
  // running it with empty suggestions.
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future2;
  otp_manager.GetOtpSuggestions(*form, test_field_, future2.GetCallback());

  // The first future should be resolved with empty suggestions.
  EXPECT_TRUE(future1.IsReady());
  EXPECT_TRUE(future1.Get().empty());
  // The second future should not be ready yet.
  EXPECT_FALSE(future2.IsReady());

  // Now, let an SMS OTP arrive.
  sms_otp_service_.SimulateOtpArrived(otp);

  // The second future should now be ready, and contain the OTP.
  EXPECT_TRUE(future2.IsReady());
  ASSERT_EQ(future2.Get().size(), 1u);
  EXPECT_EQ(future2.Get()[0].value(), otp.value());
}

// Tests that an empty OTP value received from the backend is not stored.
TEST_F(OtpManagerLegacyImplTest, GetOtpSuggestions_EmptyOtpIsNotStored) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  // Prepare a otp with an empty OTP.
  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    "", base::TimeTicks::Now());

  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck)
      .WillOnce(RunOnceCallback<1>(kNotPhishing));

  // Observing an OTP field is supposed to trigger an SMS OTP request.
  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);
  sms_otp_service_.SimulateOtpArrived(otp);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  EXPECT_TRUE(future.Get().empty());
}

// Tests that `GetOtpSuggestions` filters out expired OTPs.
TEST_F(OtpManagerLegacyImplTest, GetOtpSuggestions_FiltersExpiredOtps) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue,
                                    task_environment_.NowTicks());
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck)
      .WillOnce(RunOnceCallback<1>(kNotPhishing));

  // Observing an OTP field is supposed to trigger an SMS OTP request.
  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);

  // Request suggestions. The future should not be ready yet, as no SMS OTP has
  // arrived.
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future1;
  otp_manager.GetOtpSuggestions(*form, test_field_, future1.GetCallback());
  EXPECT_FALSE(future1.IsReady());

  // Now, let an SMS OTP arrive.
  sms_otp_service_.SimulateOtpArrived(otp);

  // The future should now be ready, and contain the fresh OTP.
  ASSERT_EQ(future1.Get().size(), 1u);
  EXPECT_EQ(future1.Get()[0].value(), otp.value());

  // Advance the clock by 6 minutes to make the OTP expire.
  task_environment_.AdvanceClock(base::Minutes(6));

  // Verify that the OTP is now expired and not returned.
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future2;
  otp_manager.GetOtpSuggestions(*form, test_field_, future2.GetCallback());
  EXPECT_FALSE(future2.IsReady());
}

// Tests that no suggestions are returned if the safety check returns false
// (unsafe).
TEST_F(OtpManagerLegacyImplTest, GetOtpSuggestions_SafetyCheckReturnsFalse) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());
  // Observing an OTP field is supposed to trigger an SMS OTP request.
  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);
  sms_otp_service_.SimulateOtpArrived(otp);

  OtpPhishGuardDelegate::VerdictCallback phish_guard_callback;
  EXPECT_CALL(otp_phish_guard_delegate(),
              StartOtpPhishGuardCheck(test_field_.host_frame(), _))
      .WillOnce(MoveArg<1>(&phish_guard_callback));

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  // The phish guard check is in progress, so the future should not be ready.
  EXPECT_FALSE(future.IsReady());

  // Simulate a 50ms latency in the phishing check.
  task_environment_.AdvanceClock(base::Milliseconds(50));
  std::move(phish_guard_callback).Run(kPhishing);

  EXPECT_TRUE(future.Get().empty());

  histogram_tester_.ExpectUniqueSample(kPhishGuardCheckPerformedHistogram, true,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPhishGuardLatencyHistogram, 50, 1);
  histogram_tester_.ExpectUniqueSample(
      kPhishGuardVerdictHistogram,
      /*OneTimeTokensPhishGuardVerdict::kPhishing*/ 1, 1);
}

// Tests that suggestions are returned if the safety check returns true.
TEST_F(OtpManagerLegacyImplTest, GetOtpSuggestions_SafetyCheckReturnsTrue) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());

  // Observing an OTP field is supposed to trigger an SMS OTP request.
  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);
  sms_otp_service_.SimulateOtpArrived(otp);

  OtpPhishGuardDelegate::VerdictCallback phish_guard_callback;
  EXPECT_CALL(otp_phish_guard_delegate(),
              StartOtpPhishGuardCheck(test_field_.host_frame(), _))
      .WillOnce(MoveArg<1>(&phish_guard_callback));

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  // The phish guard check is in progress, so the future should not be ready.
  EXPECT_FALSE(future.IsReady());

  // Simulate a 50ms latency in the phishing check.
  task_environment_.AdvanceClock(base::Milliseconds(50));
  std::move(phish_guard_callback).Run(kNotPhishing);

  ASSERT_EQ(future.Get().size(), 1u);
  EXPECT_EQ(future.Get()[0].value(), otp.value());

  histogram_tester_.ExpectUniqueSample(kPhishGuardCheckPerformedHistogram, true,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPhishGuardLatencyHistogram, 50, 1);
  histogram_tester_.ExpectUniqueSample(
      kPhishGuardVerdictHistogram,
      /*OneTimeTokensPhishGuardVerdict::kNotPhishing*/ 2, 1);
}

// Tests that GetOtpSuggestions returns empty if the origin is opaque.
TEST_F(OtpManagerLegacyImplTest, GetOtpSuggestions_OpaqueOriginReturnsEmpty) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);
  ASSERT_EQ(sms_otp_service_.num_subscribers(), 1u);

  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  FormFieldData field = test_field_;
  field.set_origin(url::Origin());
  otp_manager.GetOtpSuggestions(*form, field, future.GetCallback());

  EXPECT_TRUE(future.Get().empty());
}

// Tests that the frame token of the field is passed to
// StartOtpPhishGuardCheck.
TEST_F(OtpManagerLegacyImplTest,
       GetOtpSuggestions_PhishGuardCheckPassesFrameToken) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());

  LocalFrameToken subframe_token = test::MakeLocalFrameToken();
  const FormStructure* form = AddForm({
      .fields =
          {
              {.server_type = ONE_TIME_CODE,
               .host_frame = subframe_token,
               .label = u"OTP",
               .name = u"otp"},
          },
  });
  ASSERT_TRUE(form);
  sms_otp_service_.SimulateOtpArrived(otp);

  EXPECT_CALL(otp_phish_guard_delegate(),
              StartOtpPhishGuardCheck(subframe_token, _))
      .WillOnce(RunOnceCallback<1>(kNotPhishing));

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, *form->field(0), future.GetCallback());

  ASSERT_EQ(future.Get().size(), 1u);
  EXPECT_EQ(future.Get()[0].value(), otp.value());
}

// Tests that suggestions are returned if there is no phishing check delegate,
// and that the verdict is logged as kUnknown.
TEST_F(OtpManagerLegacyImplTest, GetOtpSuggestions_NoPhishingDelegate) {
  autofill_client().set_otp_phish_guard_delegate(nullptr);
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());

  // Observing an OTP field is supposed to trigger an SMS OTP request.
  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);
  sms_otp_service_.SimulateOtpArrived(otp);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  ASSERT_EQ(future.Get().size(), 1u);
  EXPECT_EQ(future.Get()[0].value(), otp.value());

  histogram_tester_.ExpectUniqueSample(kPhishGuardCheckPerformedHistogram,
                                       false, 1);
  histogram_tester_.ExpectUniqueSample(
      kPhishGuardVerdictHistogram,
      /*OneTimeTokensPhishGuardVerdict::kUnknown*/ 0, 1);
}

// Tests that `OnOtpAvailable` is logged even if the PhishGuard check blocks
// delivery.
TEST_F(OtpManagerLegacyImplTest, OnOtpAvailable_LoggedEvenIfPhishGuardBlocks) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());

  OtpPhishGuardDelegate::VerdictCallback phish_guard_callback;
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck)
      .WillOnce(MoveArg<1>(&phish_guard_callback));

  // Observing an OTP field triggers retrieval.
  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);
  sms_otp_service_.SimulateOtpArrived(otp);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  // Simulate unsafe site (phishing detection).
  std::move(phish_guard_callback).Run(kPhishing);

  // Suggestions should be empty because delivery is blocked.
  EXPECT_TRUE(future.Get().empty());

  // However, the metric should still be logged as the OTP was successfully
  // retrieved.
  EXPECT_TRUE(autofill_manager()
                  .GetOtpFormEventLogger()
                  .HasLoggedDataToFillAvailableForTesting());
}

// Tests that `OnOtpAvailable` is not logged if there is no pending callback
// when the OTP arrives.
TEST_F(OtpManagerLegacyImplTest, OnOtpAvailable_NotLoggedIfNoPendingCallback) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());

  // Observing an OTP field triggers retrieval.
  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  // Simulate a focus on a form field. This should clear the pending callback.
  otp_manager.OnBeforeFocusOnFormField(autofill_manager(), FormGlobalId(),
                                       FieldGlobalId());

  EXPECT_FALSE(autofill_manager()
                   .GetOtpFormEventLogger()
                   .HasLoggedDataToFillAvailableForTesting());

  // Receive the token. The metric should not be logged because the pending
  // callback was cleared.
  sms_otp_service_.SimulateOtpArrived(otp);

  EXPECT_FALSE(autofill_manager()
                   .GetOtpFormEventLogger()
                   .HasLoggedDataToFillAvailableForTesting());
}

// Tests that `OnBeforeFocusOnFormField` clears the pending callback for
// `GetOtpSuggestions`.
TEST_F(OtpManagerLegacyImplTest,
       OnBeforeFocusOnFormField_ClearsPendingCallback) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());
  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  // The future should not be ready yet, as no SMS OTP has arrived.
  EXPECT_FALSE(future.IsReady());

  // Simulate a focus on a form field. This should clear the pending callback.
  otp_manager.OnBeforeFocusOnFormField(autofill_manager(), FormGlobalId(),
                                       FieldGlobalId());

  // The future should now contain an empty vector.
  EXPECT_TRUE(future.Get().empty());

  // Now, let an SMS OTP arrive. This should not affect the already run
  // callback.
  sms_otp_service_.SimulateOtpArrived(otp);
  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
}

// Tests that `OnBeforeFocusOnNonFormField` clears the pending callback for
// `GetOtpSuggestions`.
TEST_F(OtpManagerLegacyImplTest,
       OnBeforeFocusOnNonFormField_ClearsPendingCallback) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());

  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  // The future should not be ready yet, as no SMS OTP has arrived.
  EXPECT_FALSE(future.IsReady());

  // Simulate a focus on a non-form field. This should clear the pending
  // callback.
  otp_manager.OnBeforeFocusOnNonFormField(autofill_manager());

  // The future should now contain an empty vector.
  EXPECT_TRUE(future.Get().empty());

  // Now, let an SMS OTP arrive. This should not affect the already run
  // callback.
  sms_otp_service_.SimulateOtpArrived(otp);
  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
}

// Tests that no SMS OTP subscription is started if the OTP field is in a
// cross-origin iframe with mismatched TLD+1.
TEST_F(OtpManagerLegacyImplTest, CrossOriginOtpFormNoQueryIssued) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  AddFormWithOtpField(
      /*field_origin=*/url::Origin::Create(GURL("https://attacker.test")),
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.test")));
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);
}

// Tests that an SMS OTP subscription is started if the OTP field is in a
// same-TLD+1 iframe.
TEST_F(OtpManagerLegacyImplTest, SameTldPlusOneOtpFormQueryIssued) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  AddFormWithOtpField(
      /*field_origin=*/url::Origin::Create(GURL("https://sub.example.test")),
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.test")));
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 1u);
}

// Tests that `GetOtpSuggestions` immediately returns empty suggestions without
// checking phishing or subscribing to SMS OTPs when the form contains a
// cross-origin OTP field.
TEST_F(OtpManagerLegacyImplTest, GetOtpSuggestionsCrossOriginFormReturnsEmpty) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);

  const FormStructure* form = AddFormWithOtpField(
      /*field_origin=*/url::Origin::Create(GURL("https://attacker.test")),
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.test")));
  ASSERT_TRUE(form);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, *form->field(0), future.GetCallback());

  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);
}

// Tests that when the driver is for an embedded frame tree (e.g. fenced frame),
// no SMS OTP subscription is started even if field and main frame origins
// match.
TEST_F(OtpManagerLegacyImplTest, EmbeddedFrameTreeNoQueryIssued) {
  // An embedded frame tree exists alongside the primary main frame.
  CreateAndActivateAutofillDriver({.is_embedded = true});

  OtpManagerLegacyImpl otp_manager(autofill_manager(1), &sms_otp_service_);

  AddFormWithOtpField(
      /*field_origin=*/url::Origin::Create(GURL("https://example.test")),
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.test")),
      /*is_focusable=*/true, /*driver_index=*/1);
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);
}

// Tests that activating an embedded frame tree driver (e.g. fenced frame) with
// a cached OTP form does not start an SMS OTP subscription.
TEST_F(OtpManagerLegacyImplTest, EmbeddedFrameTreeActivationNoQueryIssued) {
  CreateAutofillDriver({.is_embedded = true});
  OtpManagerLegacyImpl otp_manager(autofill_manager(1), &sms_otp_service_);

  AddFormWithOtpField(
      /*field_origin=*/url::Origin::Create(GURL("https://example.test")),
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.test")),
      /*is_focusable=*/true, /*driver_index=*/1);
  ASSERT_EQ(sms_otp_service_.num_subscribers(), 0u);

  ActivateAutofillDriver(autofill_driver(1));
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);
}

// Tests that `GetOtpSuggestions` immediately returns empty suggestions when the
// driver is for an embedded frame tree (e.g. fenced frame).
TEST_F(OtpManagerLegacyImplTest,
       EmbeddedFrameTreeGetOtpSuggestionsReturnsEmpty) {
  // An embedded frame tree exists alongside the primary main frame.
  CreateAndActivateAutofillDriver({.is_embedded = true});

  OtpManagerLegacyImpl otp_manager(autofill_manager(1), &sms_otp_service_);

  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);

  const FormStructure* form = AddFormWithOtpField(
      /*field_origin=*/url::Origin::Create(GURL("https://example.test")),
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.test")),
      /*is_focusable=*/true, /*driver_index=*/1);
  ASSERT_TRUE(form);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, *form->field(0), future.GetCallback());

  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);
}

// Tests that `OnFieldTypesDetermined` and `GetOtpSuggestions` do not subscribe
// to or return OTPs while the driver is inactive (e.g. in BFCache), and resume
// normal retrieval once reactivated.
TEST_F(OtpManagerLegacyImplTest,
       InactiveFrame_SuppressesFetchingAndSuggestions) {
  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);
  DeactivateAutofillDriver(autofill_driver());

  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);

  const FormStructure* form = AddFormWithOtpField(
      /*field_origin=*/url::Origin::Create(GURL("https://example.test")),
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.test")));
  ASSERT_TRUE(form);
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>>
      inactive_future;
  otp_manager.GetOtpSuggestions(*form, *form->field(0),
                                inactive_future.GetCallback());
  EXPECT_TRUE(inactive_future.IsReady());
  EXPECT_TRUE(inactive_future.Get().empty());
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);

  // Once the frame is active again, proactive subscription is restored and
  // requesting suggestions fetches and returns OTPs as expected.
  testing::Mock::VerifyAndClearExpectations(&otp_phish_guard_delegate());
  ActivateAutofillDriver(autofill_driver());
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 1u);
  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());
  sms_otp_service_.SimulateOtpArrived(otp);
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck)
      .WillOnce(RunOnceCallback<1>(kNotPhishing));

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>>
      active_future;
  otp_manager.GetOtpSuggestions(*form, *form->field(0),
                                active_future.GetCallback());
  ASSERT_EQ(active_future.Get().size(), 1u);
  EXPECT_EQ(active_future.Get()[0].value(), kDefaultOtpValue);
}

// Tests that `GetOtpSuggestions` returns OTP suggestions when the form is on a
// same-TLD+1 origin.
TEST_F(OtpManagerLegacyImplTest,
       GetOtpSuggestionsSameTldPlusOneFormReturnsOtp) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck)
      .WillOnce(RunOnceCallback<1>(kNotPhishing));

  const FormStructure* form = AddFormWithOtpField(
      /*field_origin=*/url::Origin::Create(GURL("https://sub.example.test")),
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.test")));
  ASSERT_TRUE(form);
  sms_otp_service_.SimulateOtpArrived(otp);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, *form->field(0), future.GetCallback());

  ASSERT_EQ(future.Get().size(), 1u);
  EXPECT_EQ(future.Get()[0].value(), otp.value());
}

// Tests that `GetOtpSuggestions` immediately returns empty suggestions if the
// OTP field is not focusable.
TEST_F(OtpManagerLegacyImplTest,
       GetOtpSuggestionsUnfocusableOtpFieldReturnsEmpty) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);

  const FormStructure* form = AddFormWithOtpField(
      /*field_origin=*/std::nullopt, /*main_frame_origin=*/std::nullopt,
      /*is_focusable=*/false);
  ASSERT_TRUE(form);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, *form->field(0), future.GetCallback());

  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);
}

// Tests that in a same-origin form containing both a password `ONE_TIME_CODE`
// field and a text `ONE_TIME_CODE` field, `GetOtpSuggestions` returns empty
// suggestions when triggered on the password field, and returns the OTP when
// triggered on the text field.
TEST_F(OtpManagerLegacyImplTest,
       GetOtpSuggestionsPasswordFieldInMixedFormReturnsEmpty) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());

  const FormStructure* form = AddForm({
      .fields =
          {
              {.server_type = ONE_TIME_CODE,
               .is_focusable = true,
               .label = u"Password OTP",
               .name = u"pw_otp",
               .form_control_type = FormControlType::kInputPassword},
              {.server_type = ONE_TIME_CODE,
               .is_focusable = true,
               .label = u"Text OTP",
               .name = u"text_otp",
               .form_control_type = FormControlType::kInputText},
          },
  });
  ASSERT_TRUE(form);
  ASSERT_EQ(form->fields().size(), 2u);
  sms_otp_service_.SimulateOtpArrived(otp);

  // Triggering on the password field must not return suggestions.
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>>
      password_future;
  otp_manager.GetOtpSuggestions(*form, *form->field(0),
                                password_future.GetCallback());
  EXPECT_TRUE(password_future.IsReady());
  EXPECT_TRUE(password_future.Get().empty());

  // Triggering on the text OTP field returns the OTP suggestion.
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck)
      .WillOnce(RunOnceCallback<1>(kNotPhishing));
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>>
      text_future;
  otp_manager.GetOtpSuggestions(*form, *form->field(1),
                                text_future.GetCallback());
  ASSERT_EQ(text_future.Get().size(), 1u);
  EXPECT_EQ(text_future.Get()[0].value(), otp.value());
}

// Tests that a stitched form containing both a cross-origin iframe text OTP
// field and a main-frame text OTP field allows OTP retrieval and suggestions
// for the main-frame field, while rejecting suggestions for the iframe field.
TEST_F(
    OtpManagerLegacyImplTest,
    CrossOriginIframeTextOtpFieldWithSameOriginTextOtpFieldReturnsOtpOnlyForSameOrigin) {
  one_time_tokens::OneTimeToken otp(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    kDefaultOtpValue, base::TimeTicks::Now());
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  const FormStructure* form = AddForm({
      .fields =
          {
              {.server_type = ONE_TIME_CODE,
               .is_focusable = true,
               .label = u"Iframe Text OTP",
               .name = u"attacker_otp",
               .form_control_type = FormControlType::kInputText,
               .origin = url::Origin::Create(GURL("https://attacker.test"))},
              {.server_type = ONE_TIME_CODE,
               .is_focusable = true,
               .label = u"Main-frame Text OTP",
               .name = u"main_otp",
               .form_control_type = FormControlType::kInputText,
               .origin = url::Origin::Create(GURL("https://example.test"))},
          },
      .main_frame_origin = url::Origin::Create(GURL("https://example.test")),
  });
  ASSERT_TRUE(form);
  ASSERT_EQ(form->fields().size(), 2u);
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 1u);
  sms_otp_service_.SimulateOtpArrived(otp);

  // Cross-origin field returns empty without PhishGuard check.
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>>
      cross_origin_future;
  otp_manager.GetOtpSuggestions(*form, *form->field(0),
                                cross_origin_future.GetCallback());
  EXPECT_TRUE(cross_origin_future.IsReady());
  EXPECT_TRUE(cross_origin_future.Get().empty());

  // Same-origin main-frame field returns OTP suggestion.
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck)
      .WillOnce(RunOnceCallback<1>(kNotPhishing));
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>>
      same_origin_future;
  otp_manager.GetOtpSuggestions(*form, *form->field(1),
                                same_origin_future.GetCallback());
  ASSERT_EQ(same_origin_future.Get().size(), 1u);
  EXPECT_EQ(same_origin_future.Get()[0].value(), otp.value());
}

// Tests that `GetOtpSuggestions` returns empty suggestions if the trigger field
// itself has a cross-origin (mismatched eTLD+1) origin, even when `form` is a
// valid same-origin OTP form.
TEST_F(OtpManagerLegacyImplTest,
       GetOtpSuggestionsCrossOriginTriggerFieldOnValidFormReturnsEmpty) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  const FormStructure* form = AddFormWithOtpField(
      /*field_origin=*/url::Origin::Create(GURL("https://example.test")),
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.test")));
  ASSERT_TRUE(form);
  ASSERT_EQ(form->fields().size(), 1u);
  ASSERT_EQ(sms_otp_service_.num_subscribers(), 1u);

  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);

  FormFieldData cross_origin_field = *form->field(0);
  cross_origin_field.set_origin(
      url::Origin::Create(GURL("https://attacker.test")));

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, cross_origin_field,
                                future.GetCallback());
  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
}

// Tests that `GetOtpSuggestions` immediately returns the mock OTP value
// when `kMockOtpValue` is specified on the command line, short-circuiting
// backend retrieval and PhishGuard checks.
TEST_F(OtpManagerLegacyImplTest,
       GetOtpSuggestions_ReturnsMockOtpWhenSwitchIsSet) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      one_time_tokens::switches::kMockOtpValue, "987654");

  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  const FormStructure* form = AddFormWithOtpField();
  ASSERT_TRUE(form);

  // When GetOtpSuggestions is called, the mock OTP switch takes precedence and
  // is returned immediately without triggering PhishGuard checks.
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  EXPECT_TRUE(future.IsReady());
  EXPECT_THAT(
      future.Get(),
      ElementsAre(Property(&one_time_tokens::OneTimeToken::value, "987654")));

  // When mock OTP is set, no SMS OTP retrieval should occur.
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);
}

// Tests that `GetOtpSuggestions` returns empty suggestions when the form is not
// an OTP form, even if `kMockOtpValue` is specified.
TEST_F(OtpManagerLegacyImplTest,
       GetOtpSuggestions_MockOtpIgnoredForNonOtpForm) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      one_time_tokens::switches::kMockOtpValue, "987654");

  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);

  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);

  FormData form_data;
  form_data.set_fields({autofill::test::CreateTestFormField(
      "Username", "username", "john_doe", FormControlType::kInputText)});
  auto form = std::make_unique<FormStructure>(form_data);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());

  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);
}

// Tests that GetOtpSuggestions immediately invokes the callback with empty
// suggestions if SmsOtpService is nullptr.
TEST_F(OtpManagerLegacyImplTest, GetOtpSuggestions_NullServiceInvokesCallback) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(),
                                   /*sms_otp_service=*/nullptr);
  const FormStructure* form = AddFormWithOtpField();
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());
  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
}

// Tests that GetOtpSuggestions invokes the callback with empty suggestions
// when SmsOtpService has no SMS backend (e.g. Desktop).
TEST_F(OtpManagerLegacyImplTest,
       GetOtpSuggestions_NullSmsBackendInvokesCallback) {
  sms_otp_service_.set_platform_supported(false);
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);
  const FormStructure* form = AddFormWithOtpField();
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  otp_manager.GetOtpSuggestions(*form, test_field_, future.GetCallback());
  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
}

// Tests that a pending GetOtpSuggestions callback is invoked with empty
// suggestions if overwritten by a subsequent call or if subscription expires.
TEST_F(OtpManagerLegacyImplTest,
       GetOtpSuggestions_OverwrittenOrExpiredCallbackInvoked) {
  OtpManagerLegacyImpl otp_manager(autofill_manager(), &sms_otp_service_);
  const FormStructure* form = AddFormWithOtpField();

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>>
      first_future;
  otp_manager.GetOtpSuggestions(*form, test_field_, first_future.GetCallback());
  EXPECT_FALSE(first_future.IsReady());

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>>
      second_future;
  otp_manager.GetOtpSuggestions(*form, test_field_,
                                second_future.GetCallback());
  EXPECT_TRUE(first_future.IsReady());
  EXPECT_TRUE(first_future.Get().empty());
  EXPECT_FALSE(second_future.IsReady());

  // Fast-forward past subscription expiration.
  task_environment_.FastForwardBy(
      OtpManagerLegacyImplTestApi::kSmsOtpSubscriptionDuration +
      base::Seconds(1));
  EXPECT_TRUE(second_future.IsReady());
  EXPECT_TRUE(second_future.Get().empty());
}

class OtpManagerLegacyImplDeliveryTest : public OtpManagerLegacyImplTest {
 public:
  void SetUp() override {
    OtpManagerLegacyImplTest::SetUp();
    otp_manager_.emplace(autofill_manager(), &sms_otp_service_);
    form_ = AddFormWithOtpField();
    ASSERT_TRUE(form_);
  }

  void TearDown() override {
    form_ = nullptr;
    otp_manager_.reset();
    OtpManagerLegacyImplTest::TearDown();
  }

  OtpManagerLegacyImpl& otp_manager() { return *otp_manager_; }
  const FormStructure& form() { return *form_; }

  void RequestOtpSuggestions(
      base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>>&
          future) {
    otp_manager().GetOtpSuggestions(form(), test_field_, future.GetCallback());
    EXPECT_FALSE(future.IsReady());
  }

 private:
  std::optional<OtpManagerLegacyImpl> otp_manager_;
  raw_ptr<const FormStructure> form_ = nullptr;
};

// Tests that SMS OTP suggestion delivery works and delivers the suggestion to
// the pending callback when PhishGuard approves.
TEST_F(OtpManagerLegacyImplDeliveryTest,
       MaybeShowOtpSuggestionsForSms_DeliversSuggestionsWhenNotPhishing) {
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  RequestOtpSuggestions(future);

  EXPECT_CALL(otp_phish_guard_delegate(),
              StartOtpPhishGuardCheck(autofill_driver().GetFrameToken(), _))
      .WillOnce(RunOnceCallback<1>(kNotPhishing));

  one_time_tokens::OneTimeToken token(
      one_time_tokens::OneTimeTokenType::kSmsOtp, kDefaultOtpValue,
      base::TimeTicks::Now());
  test_api(otp_manager()).OnOneTimeTokenReceived(std::move(token));

  EXPECT_TRUE(future.IsReady());
  EXPECT_THAT(future.Get(),
              ElementsAre(Property(&one_time_tokens::OneTimeToken::value,
                                   kDefaultOtpValue)));
  histogram_tester_.ExpectUniqueSample(
      kPhishGuardVerdictHistogram, OneTimeTokensPhishGuardVerdict::kNotPhishing,
      1);
  histogram_tester_.ExpectTotalCount(kPhishGuardLatencyHistogram, 1);
}

// Tests that SMS OTP suggestion delivery is suppressed when PhishGuard reports
// phishing.
TEST_F(OtpManagerLegacyImplDeliveryTest,
       MaybeShowOtpSuggestionsForSms_SuppressedWhenPhishing) {
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  RequestOtpSuggestions(future);

  EXPECT_CALL(otp_phish_guard_delegate(),
              StartOtpPhishGuardCheck(autofill_driver().GetFrameToken(), _))
      .WillOnce(RunOnceCallback<1>(kPhishing));

  one_time_tokens::OneTimeToken token(
      one_time_tokens::OneTimeTokenType::kSmsOtp, kDefaultOtpValue,
      base::TimeTicks::Now());
  test_api(otp_manager()).OnOneTimeTokenReceived(std::move(token));

  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
  histogram_tester_.ExpectUniqueSample(
      kPhishGuardVerdictHistogram, OneTimeTokensPhishGuardVerdict::kPhishing,
      1);
}

// Tests that SMS OTP suggestion delivery is suppressed when the PhishGuard
// check fails.
TEST_F(OtpManagerLegacyImplDeliveryTest,
       MaybeShowOtpSuggestionsForSms_SuppressedWhenCheckFailed) {
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  RequestOtpSuggestions(future);

  EXPECT_CALL(otp_phish_guard_delegate(),
              StartOtpPhishGuardCheck(autofill_driver().GetFrameToken(), _))
      .WillOnce(RunOnceCallback<1>(kCheckFailed));

  one_time_tokens::OneTimeToken token(
      one_time_tokens::OneTimeTokenType::kSmsOtp, kDefaultOtpValue,
      base::TimeTicks::Now());
  test_api(otp_manager()).OnOneTimeTokenReceived(std::move(token));

  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
}

// Tests that Gmail OTP tokens received via `OnOneTimeTokenReceived` (e.g.
// from `GetRecentOneTimeTokens()` when `GmailOtpBackend` is enabled
// independently) are ignored without triggering PhishGuard or resolving the
// pending callback.
TEST_F(OtpManagerLegacyImplDeliveryTest,
       OnOneTimeTokenReceived_IgnoresGmailToken) {
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  RequestOtpSuggestions(future);

  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);

  one_time_tokens::OneTimeToken token(one_time_tokens::OneTimeTokenType::kGmail,
                                      kDefaultOtpValue, base::TimeTicks::Now(),
                                      "sender@example.com");
  test_api(otp_manager()).OnOneTimeTokenReceived(std::move(token));

  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(autofill_manager()
                   .GetOtpFormEventLogger()
                   .HasLoggedDataToFillAvailableForTesting());
}

// Tests that PhishGuard check latency is measured per-request correctly when
// multiple checks overlap.
TEST_F(OtpManagerLegacyImplDeliveryTest,
       PhishGuardLatency_PerRequestMeasurement) {
  OtpPhishGuardDelegate::VerdictCallback phish_guard_callback_1;
  OtpPhishGuardDelegate::VerdictCallback phish_guard_callback_2;

  EXPECT_CALL(otp_phish_guard_delegate(),
              StartOtpPhishGuardCheck(autofill_driver().GetFrameToken(), _))
      .WillOnce(MoveArg<1>(&phish_guard_callback_1))
      .WillOnce(MoveArg<1>(&phish_guard_callback_2));

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future1;
  RequestOtpSuggestions(future1);

  // Check 1 starts at t=0.
  one_time_tokens::OneTimeToken token1(
      one_time_tokens::OneTimeTokenType::kSmsOtp, "111111",
      base::TimeTicks::Now());
  test_api(otp_manager()).OnOneTimeTokenReceived(std::move(token1));

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future2;
  RequestOtpSuggestions(future2);

  // Check 2 starts at t=20ms.
  task_environment_.AdvanceClock(base::Milliseconds(20));
  one_time_tokens::OneTimeToken token2(
      one_time_tokens::OneTimeTokenType::kSmsOtp, "222222",
      base::TimeTicks::Now());
  test_api(otp_manager()).OnOneTimeTokenReceived(std::move(token2));

  // Check 1 completes at t=50ms (total latency 50ms).
  task_environment_.AdvanceClock(base::Milliseconds(30));
  std::move(phish_guard_callback_1).Run(kNotPhishing);

  // Check 2 completes at t=80ms (total latency 60ms since t=20ms).
  task_environment_.AdvanceClock(base::Milliseconds(30));
  std::move(phish_guard_callback_2).Run(kNotPhishing);

  histogram_tester_.ExpectBucketCount(kPhishGuardLatencyHistogram, 50, 1);
  histogram_tester_.ExpectBucketCount(kPhishGuardLatencyHistogram, 60, 1);
  histogram_tester_.ExpectTotalCount(kPhishGuardLatencyHistogram, 2);
}

// Tests that if a new suggestion request is started for a different frame
// while an SMS PhishGuard check is in flight, stale safe and phishing verdicts
// from the first frame are ignored and neither resolve nor cancel the new
// frame's pending callback.
TEST_F(OtpManagerLegacyImplDeliveryTest,
       MaybeShowOtpSuggestionsForSms_IgnoresStaleFrameVerdictWhenFrameChanges) {
  LocalFrameToken frame_a = autofill_driver().GetFrameToken();
  LocalFrameToken frame_b = test::MakeLocalFrameToken();
  const FormStructure* multi_frame_form = AddForm({
      .fields =
          {
              {.server_type = ONE_TIME_CODE,
               .host_frame = frame_a,
               .label = u"OTP1",
               .name = u"otp1"},
              {.server_type = ONE_TIME_CODE,
               .host_frame = frame_b,
               .label = u"OTP2",
               .name = u"otp2"},
          },
      .host_frame = frame_a,
  });
  ASSERT_TRUE(multi_frame_form);
  ASSERT_EQ(multi_frame_form->fields().size(), 2u);

  OtpPhishGuardDelegate::VerdictCallback phish_guard_callback_a_safe;
  OtpPhishGuardDelegate::VerdictCallback phish_guard_callback_a_phishing;
  OtpPhishGuardDelegate::VerdictCallback phish_guard_callback_b;

  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck(frame_a, _))
      .WillOnce(MoveArg<1>(&phish_guard_callback_a_safe))
      .WillOnce(MoveArg<1>(&phish_guard_callback_a_phishing));
  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck(frame_b, _))
      .WillOnce(MoveArg<1>(&phish_guard_callback_b));

  // Start request 1 on `frame_a` and trigger two in-flight PhishGuard checks on
  // `frame_a` (to test both stale safe and stale phishing verdicts).
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future_a;
  otp_manager().GetOtpSuggestions(
      *multi_frame_form, *multi_frame_form->field(0), future_a.GetCallback());
  EXPECT_FALSE(future_a.IsReady());

  test_api(otp_manager())
      .OnOneTimeTokenReceived(one_time_tokens::OneTimeToken(
          one_time_tokens::OneTimeTokenType::kSmsOtp, "111111",
          base::TimeTicks::Now()));
  test_api(otp_manager())
      .OnOneTimeTokenReceived(one_time_tokens::OneTimeToken(
          one_time_tokens::OneTimeTokenType::kSmsOtp, "111111",
          base::TimeTicks::Now()));
  ASSERT_FALSE(phish_guard_callback_a_safe.is_null());
  ASSERT_FALSE(phish_guard_callback_a_phishing.is_null());

  // Before the `frame_a` checks finish, start request 2 on `frame_b` (cancels
  // `future_a` with empty suggestions) and receive an SMS OTP for `frame_b`.
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future_b;
  otp_manager().GetOtpSuggestions(
      *multi_frame_form, *multi_frame_form->field(1), future_b.GetCallback());
  EXPECT_TRUE(future_a.IsReady());
  EXPECT_TRUE(future_a.Get().empty());
  EXPECT_FALSE(future_b.IsReady());

  one_time_tokens::OneTimeToken token_b(
      one_time_tokens::OneTimeTokenType::kSmsOtp, "222222",
      base::TimeTicks::Now());
  test_api(otp_manager()).OnOneTimeTokenReceived(std::move(token_b));
  ASSERT_FALSE(phish_guard_callback_b.is_null());

  // Stale safe verdict from `frame_a` must not resolve `future_b`.
  std::move(phish_guard_callback_a_safe).Run(kNotPhishing);
  EXPECT_FALSE(future_b.IsReady());

  // Stale phishing verdict from `frame_a` must not suppress/cancel `future_b`.
  std::move(phish_guard_callback_a_phishing).Run(kPhishing);
  EXPECT_FALSE(future_b.IsReady());

  // Check B completes with a safe verdict; `future_b` resolves with `token_b`.
  std::move(phish_guard_callback_b).Run(kNotPhishing);
  EXPECT_TRUE(future_b.IsReady());
  EXPECT_THAT(
      future_b.Get(),
      ElementsAre(Property(&one_time_tokens::OneTimeToken::value, "222222")));

  histogram_tester_.ExpectBucketCount(
      kPhishGuardVerdictHistogram, OneTimeTokensPhishGuardVerdict::kNotPhishing,
      2);
  histogram_tester_.ExpectBucketCount(kPhishGuardVerdictHistogram,
                                      OneTimeTokensPhishGuardVerdict::kPhishing,
                                      1);
}

// Tests that OTP delivery is suppressed and pending suggestion callbacks
// resolve with empty results if the frame is no longer active (e.g. pending
// reset) either before token arrival or while an asynchronous PhishGuard check
// is in flight.
TEST_F(OtpManagerLegacyImplDeliveryTest,
       InactiveFrame_SuppressesPendingTokenAndPhishGuardDelivery) {
  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);

  // Case 1: Driver transitions to `kPendingReset` before
  // `OnOneTimeTokenReceived()` runs.
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>>
      pre_token_future;
  RequestOtpSuggestions(pre_token_future);
  test_api(autofill_driver())
      .SetLifecycleState(AutofillDriver::LifecycleState::kPendingReset);

  EXPECT_CALL(otp_phish_guard_delegate(), StartOtpPhishGuardCheck).Times(0);
  test_api(otp_manager())
      .OnOneTimeTokenReceived(one_time_tokens::OneTimeToken(
          one_time_tokens::OneTimeTokenType::kSmsOtp, kDefaultOtpValue,
          base::TimeTicks::Now()));

  EXPECT_TRUE(pre_token_future.IsReady());
  EXPECT_TRUE(pre_token_future.Get().empty());
  EXPECT_FALSE(autofill_manager()
                   .GetOtpFormEventLogger()
                   .HasLoggedDataToFillAvailableForTesting());

  // Case 2: Driver transitions to `kPendingReset` while PhishGuard check is in
  // flight.
  test_api(autofill_driver())
      .SetLifecycleState(AutofillDriver::LifecycleState::kActive);
  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>>
      in_flight_future;
  RequestOtpSuggestions(in_flight_future);

  OtpPhishGuardDelegate::VerdictCallback phish_guard_callback;
  EXPECT_CALL(otp_phish_guard_delegate(),
              StartOtpPhishGuardCheck(autofill_driver().GetFrameToken(), _))
      .WillOnce(MoveArg<1>(&phish_guard_callback));

  test_api(otp_manager())
      .OnOneTimeTokenReceived(one_time_tokens::OneTimeToken(
          one_time_tokens::OneTimeTokenType::kSmsOtp, kDefaultOtpValue,
          base::TimeTicks::Now()));
  ASSERT_FALSE(phish_guard_callback.is_null());

  test_api(autofill_driver())
      .SetLifecycleState(AutofillDriver::LifecycleState::kPendingReset);
  std::move(phish_guard_callback).Run(kNotPhishing);

  EXPECT_TRUE(in_flight_future.IsReady());
  EXPECT_TRUE(in_flight_future.Get().empty());
  test_api(autofill_driver())
      .SetLifecycleState(AutofillDriver::LifecycleState::kActive);
}

// Tests that transitioning a frame to BFCache via `DeactivateAutofillDriver()`
// cancels the SMS OTP subscription, invalidates any in-flight PhishGuard check,
// and resolves the pending suggestion callback asynchronously with empty
// suggestions, and that `ActivateAutofillDriver()` restores the proactive SMS
// OTP subscription.
TEST_F(
    OtpManagerLegacyImplDeliveryTest,
    BackForwardCacheStateChange_CancelsPendingRequestAndRestoresSubscription) {
  ASSERT_EQ(sms_otp_service_.num_subscribers(), 1u);

  base::test::TestFuture<std::vector<one_time_tokens::OneTimeToken>> future;
  RequestOtpSuggestions(future);

  OtpPhishGuardDelegate::VerdictCallback phish_guard_callback;
  EXPECT_CALL(otp_phish_guard_delegate(),
              StartOtpPhishGuardCheck(autofill_driver().GetFrameToken(), _))
      .WillOnce(MoveArg<1>(&phish_guard_callback));

  test_api(otp_manager())
      .OnOneTimeTokenReceived(one_time_tokens::OneTimeToken(
          one_time_tokens::OneTimeTokenType::kSmsOtp, kDefaultOtpValue,
          base::TimeTicks::Now()));
  ASSERT_FALSE(phish_guard_callback.is_null());

  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);
  DeactivateAutofillDriver(autofill_driver());

  EXPECT_EQ(sms_otp_service_.num_subscribers(), 0u);
  EXPECT_FALSE(future.IsReady());

  // The in-flight PhishGuard callback was invalidated on deactivation.
  std::move(phish_guard_callback).Run(kNotPhishing);
  EXPECT_FALSE(future.IsReady());
  histogram_tester_.ExpectTotalCount(kPhishGuardVerdictHistogram, 0);
  histogram_tester_.ExpectTotalCount(kPhishGuardLatencyHistogram, 0);

  // The pending callback resolves asynchronously with empty suggestions.
  EXPECT_TRUE(future.Get().empty());

  // Restoring from BFCache renews the proactive SMS OTP subscription.
  ActivateAutofillDriver(autofill_driver());
  EXPECT_EQ(sms_otp_service_.num_subscribers(), 1u);
}

}  // namespace autofill
