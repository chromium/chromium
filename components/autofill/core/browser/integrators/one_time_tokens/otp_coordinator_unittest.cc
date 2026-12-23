// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/one_time_tokens/otp_coordinator.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/form_structure_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/form_cache_query_util.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_phish_guard_delegate.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_types.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/one_time_tokens/core/browser/fake_gmail_otp_service.h"
#include "components/one_time_tokens/core/browser/fake_sms_otp_service.h"
#include "components/one_time_tokens/core/browser/one_time_token.h"
#include "components/one_time_tokens/core/browser/one_time_token_retrieval_error.h"
#include "components/one_time_tokens/core/browser/one_time_token_type.h"
#include "components/one_time_tokens/core/common/one_time_token_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {

class OtpCoordinatorTestApi {
 public:
  explicit OtpCoordinatorTestApi(OtpCoordinator& coordinator)
      : coordinator_(coordinator) {}

  const base::flat_map<FieldGlobalId, OtpDelivery>& deliveries() const {
    return coordinator_->deliveries_;
  }
  const base::flat_map<FieldGlobalId, std::vector<OtpTokenIdentity>>&
  logged_proactive_outcomes_by_field() const {
    return coordinator_->logged_proactive_outcomes_by_field_;
  }

 private:
  const raw_ref<OtpCoordinator> coordinator_;
};

namespace {

using ::autofill::test::FormDescription;
using ::autofill::test::GetServerTypes;
using ::one_time_tokens::OneTimeToken;
using ::one_time_tokens::OneTimeTokenRetrievalError;
using ::one_time_tokens::OneTimeTokenType;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Property;
using ::testing::Test;

constexpr char kTestUrl[] = "https://example.test";
constexpr char kProactiveTriggerOutcomeHistogram[] =
    "OneTimeTokens.ProactiveTrigger.Outcome";
constexpr char kProactiveTriggerSuppressionReasonHistogram[] =
    "OneTimeTokens.ProactiveTrigger.SuppressionReason";

auto HasValue(std::string_view code) {
  return ElementsAre(Property(&OneTimeToken::value, code));
}

class FakeOtpPhishGuardDelegate : public OtpPhishGuardDelegate {
 public:
  void StartOtpPhishGuardCheck(LocalFrameToken,
                               VerdictCallback callback) override {
    if (hold_callbacks_) {
      held_callbacks_.push_back(std::move(callback));
      if (on_check_) {
        std::move(on_check_).Run();
      }
      return;
    }
    std::move(callback).Run(OneTimeTokensPhishGuardVerdict::kNotPhishing);
    ++completed_checks_;
    if (on_check_) {
      std::move(on_check_).Run();
    }
  }

  void HoldCallbacks() { hold_callbacks_ = true; }

  void WaitForChecks(size_t expected_additional = 1) {
    const size_t target = last_observed_checks_ + expected_additional;
    while (completed_checks_ < target) {
      base::test::TestFuture<void> future;
      on_check_ = future.GetCallback();
      ASSERT_TRUE(future.Wait());
    }
    last_observed_checks_ = completed_checks_;
  }

  void WaitForHeldCallbacks(size_t expected_count) {
    while (held_callbacks_.size() < expected_count) {
      base::test::TestFuture<void> future;
      on_check_ = future.GetCallback();
      ASSERT_TRUE(future.Wait());
    }
    ASSERT_EQ(held_callbacks_.size(), expected_count);
  }

  std::vector<VerdictCallback>& held_callbacks() { return held_callbacks_; }

 private:
  bool hold_callbacks_ = false;
  size_t completed_checks_ = 0;
  size_t last_observed_checks_ = 0;
  std::vector<VerdictCallback> held_callbacks_;
  base::OnceClosure on_check_;
};

class TestFrameObserver : public OtpCoordinator::Observer {
 public:
  // `manager` and `coordinator` must be non-null and outlive this observer.
  TestFrameObserver(BrowserAutofillManager* manager,
                    OtpCoordinator* coordinator)
      : manager_(CHECK_DEREF(manager)), coordinator_(CHECK_DEREF(coordinator)) {
    coordinator_->RegisterObserver(this);
  }
  ~TestFrameObserver() override { coordinator_->UnregisterObserver(this); }

  // OtpCoordinator::Observer:
  BrowserAutofillManager& GetBrowserAutofillManager() const override {
    return *manager_;
  }
  void OnOtpAvailable(const OtpSuggestionData& data) override {
    ++otp_available_notifications_;
    if (on_otp_available_) {
      std::move(on_otp_available_).Run();
    }
  }
  void TriggerSuggestions(FieldGlobalId field_id) override {
    triggered_fields_.push_back(field_id);
  }

  void WaitForNotifications(size_t expected_count) {
    while (otp_available_notifications_ < expected_count) {
      base::test::TestFuture<void> future;
      on_otp_available_ = future.GetCallback();
      ASSERT_TRUE(future.Wait());
    }
    EXPECT_EQ(otp_available_notifications_, expected_count);
  }

  size_t otp_available_notifications() const {
    return otp_available_notifications_;
  }
  const std::vector<FieldGlobalId>& triggered_fields() const {
    return triggered_fields_;
  }
  void clear_triggered_fields() { triggered_fields_.clear(); }

 private:
  const raw_ref<BrowserAutofillManager> manager_;
  const raw_ref<OtpCoordinator> coordinator_;
  size_t otp_available_notifications_ = 0;
  std::vector<FieldGlobalId> triggered_fields_;
  base::OnceClosure on_otp_available_;
};

// Single-threaded test spy counting `IsContextSecure()` evaluations.
class CountingAutofillClient : public TestAutofillClient {
 public:
  // AutofillClient:
  bool IsContextSecure() const override {
    ++is_context_secure_calls_;
    return TestAutofillClient::IsContextSecure();
  }

  size_t is_context_secure_calls() const { return is_context_secure_calls_; }
  void reset_is_context_secure_calls() { is_context_secure_calls_ = 0; }

 private:
  mutable size_t is_context_secure_calls_ = 0;
};

class OtpCoordinatorTest
    : public Test,
      public WithTestAutofillClientDriverManager<CountingAutofillClient> {
 protected:
  void SetUp() override {
    InitAutofillClient();
    prefs::SetAutofillGmailOtpFillingEnabled(autofill_client().GetPrefs(),
                                             true);
    autofill_client().set_last_committed_primary_main_frame_url(GURL(kTestUrl));
    autofill_client().set_is_soft_keyboard_visible(true);

    auto sms_service = std::make_unique<one_time_tokens::FakeSmsOtpService>();
    sms_otp_service_ = sms_service.get();
    autofill_client().set_sms_otp_service(std::move(sms_service));

    auto phish_guard = std::make_unique<FakeOtpPhishGuardDelegate>();
    phish_guard_delegate_ = phish_guard.get();
    autofill_client().set_otp_phish_guard_delegate(std::move(phish_guard));

    auto gmail_service =
        std::make_unique<one_time_tokens::FakeGmailOtpService>();
    gmail_service_ = gmail_service.get();
    autofill_client().set_gmail_otp_service(std::move(gmail_service));

    CreateAndActivateAutofillDriver();
    coordinator_ = std::make_unique<OtpCoordinator>(&autofill_client());
    frame_observer_ = std::make_unique<TestFrameObserver>(&autofill_manager(),
                                                          coordinator_.get());
  }

  void TearDown() override {
    frame_observer_.reset();
    coordinator_.reset();
    sms_otp_service_ = nullptr;
    phish_guard_delegate_ = nullptr;
    gmail_service_ = nullptr;
    DestroyAutofillClient();
  }

  OtpCoordinatorTestApi test_api_coordinator() const {
    return OtpCoordinatorTestApi(*coordinator_);
  }

  // `TestAutofillClient::IsContextSecure()` keys off the primary main frame's
  // URL scheme while `OtpFieldDetector::IsOtpField()` already rejects `http://`
  // forms. Switching only the client URL lets tests keep HTTPS forms and
  // isolate `IsContextSecure()` behavior.
  void SetClientContextSecure(bool secure) {
    autofill_client().set_last_committed_primary_main_frame_url(
        secure ? GURL(kTestUrl) : GURL("http://other.test"));
  }

  std::vector<OtpTarget> AddOtpForm(size_t fields = 1,
                                    GURL url = GURL(kTestUrl),
                                    bool listen = true,
                                    bool user_typed = false) {
    FormDescription form_description = {
        .host_frame = autofill_driver().GetFrameToken(),
        .main_frame_origin = url::Origin::Create(url),
    };
    for (size_t i = 0; i < fields; ++i) {
      form_description.fields.push_back(
          {.server_type = ONE_TIME_CODE,
           .host_frame = autofill_driver().GetFrameToken(),
           .value = user_typed ? u"123" : u"",
           .origin = url::Origin::Create(url)});
    }
    FormData form = test::GetFormData(form_description);
    FormGlobalId form_id = form.global_id();
    auto form_structure = std::make_unique<FormStructure>(form);
    test_api(*form_structure).SetFieldTypes(GetServerTypes(form_description));
    test_api(*form_structure).AssignSections();
    if (user_typed) {
      for (size_t i = 0; i < fields; ++i) {
        form_structure->field(i)->AddFieldModifier(FieldModifier::kUser);
      }
    }
    test_api(autofill_manager())
        .AddSeenFormStructure(std::move(form_structure));

    const FormStructure* cached_form =
        autofill_manager().FindCachedFormById(form_id);
    std::vector<OtpTarget> targets;
    for (size_t i = 0; i < fields; ++i) {
      targets.push_back(BuildOtpTarget(autofill_manager(), *cached_form,
                                       *cached_form->field(i)));
    }
    if (listen) {
      coordinator_->UpdateListeningForForm(form_id, targets);
    }
    return targets;
  }

  FormData BuildFormWithFieldValue(const OtpTarget& target,
                                   std::string_view value) {
    FormData form =
        CHECK_DEREF(autofill_manager().FindCachedFormById(target.form))
            .ToFormData();
    for (FormFieldData& field : test_api(form).fields()) {
      if (field.global_id() == target.field) {
        field.set_value(base::UTF8ToUTF16(value));
      }
    }
    return form;
  }

  void SendGmailOtp(const std::string& code,
                    base::Time email_time,
                    std::optional<base::TimeTicks> arrival = std::nullopt,
                    const std::string& sender = "noreply@example.test") {
    if (!arrival.has_value()) {
      task_environment_.AdvanceClock(base::Milliseconds(1));
      arrival = base::TimeTicks::Now();
    }
    gmail_service_->ProcessCallbacks(OneTimeToken(
        OneTimeTokenType::kGmail, code, *arrival, sender, email_time));
  }

  base::test::ScopedFeatureList feature_list_{
      features::kAutofillShowGmailOtpSuggestions};
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  raw_ptr<one_time_tokens::FakeSmsOtpService> sms_otp_service_ = nullptr;
  raw_ptr<FakeOtpPhishGuardDelegate> phish_guard_delegate_ = nullptr;
  raw_ptr<one_time_tokens::FakeGmailOtpService> gmail_service_ = nullptr;
  std::unique_ptr<OtpCoordinator> coordinator_;
  std::unique_ptr<TestFrameObserver> frame_observer_;
  base::HistogramTester histogram_tester_;
};

TEST_F(OtpCoordinatorTest, IgnoresIneligibleTargets) {
  OtpTarget ineligible_target(
      url::Origin::Create(GURL(kTestUrl)), autofill_driver().GetFrameToken(),
      FormGlobalId(), FieldGlobalId(), autofill_driver().GetFrameToken());
  coordinator_->UpdateListeningForForm(ineligible_target.form,
                                       base::span_from_ref(ineligible_target));
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  ineligible_target),
              IsEmpty());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
}

TEST_F(OtpCoordinatorTest, UnregisteringOneObserverKeepsSharedManagerEligible) {
  auto second_observer = std::make_unique<TestFrameObserver>(
      &autofill_manager(), coordinator_.get());
  frame_observer_.reset();

  const OtpTarget target = AddOtpForm()[0];
  EXPECT_EQ(test_api_coordinator().deliveries().size(), 1u);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);
}

TEST_F(OtpCoordinatorTest, RenewsSmsSubscriptionAfterError) {
  const std::vector<OtpTarget> targets = AddOtpForm(2);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);

  sms_otp_service_->SimulateOtpArrived(
      base::unexpected(OneTimeTokenRetrievalError::kSmsOtpBackendTimeout));
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
  // A backend error ends the SMS subscription but keeps the OTP deliveries.
  EXPECT_EQ(test_api_coordinator().deliveries().size(), 2u);

  coordinator_->UpdateListeningForForm(targets[0].form, targets);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);
}

TEST_F(OtpCoordinatorTest,
       ReactiveDeliveryExpirationAndPrefGatingAcrossSmsAndGmailOrigins) {
  const OtpTarget target = AddOtpForm()[0];
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      IsEmpty());

  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "111111", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_EQ(frame_observer_->otp_available_notifications(), 1u);
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("111111"));

  const OtpTarget same_site_second_target = AddOtpForm()[0];
  EXPECT_EQ(frame_observer_->otp_available_notifications(), 2u);
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  same_site_second_target),
              HasValue("111111"));

  const OtpTarget other_origin_target =
      AddOtpForm(1, GURL("https://other.test"))[0];
  phish_guard_delegate_->WaitForChecks();
  EXPECT_EQ(frame_observer_->otp_available_notifications(), 3u);
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  other_origin_target),
              HasValue("111111"));

  const base::Time t0 = base::Time::Now();
  SendGmailOtp("999000", t0 + base::Seconds(10),
               base::TimeTicks::Now() - base::Minutes(4));
  SendGmailOtp("222222", t0 + base::Seconds(20));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_EQ(frame_observer_->otp_available_notifications(), 4u);
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("222222"));
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  other_origin_target),
              HasValue("111111"));

  prefs::SetAutofillGmailOtpFillingEnabled(autofill_client().GetPrefs(), false);
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      IsEmpty());
  prefs::SetAutofillGmailOtpFillingEnabled(autofill_client().GetPrefs(), true);
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("222222"));

  SendGmailOtp("000000", t0 + base::Seconds(5));
  SendGmailOtp("333333", t0 + base::Seconds(25), std::nullopt,
               "noreply@other.test");
  phish_guard_delegate_->WaitForChecks();
  EXPECT_EQ(frame_observer_->otp_available_notifications(), 5u);
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("222222"));
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  other_origin_target),
              HasValue("333333"));

  // Gmail tokens remain valid at 2 minutes and expire after the 3-minute TTL
  // (and a newly added field on `other.test` does not inherit the expired
  // candidate "333333").
  task_environment_.AdvanceClock(base::Minutes(2));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("222222"));
  task_environment_.AdvanceClock(base::Seconds(61));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      IsEmpty());
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  other_origin_target),
              IsEmpty());
  const OtpTarget late_other_origin_target =
      AddOtpForm(1, GURL("https://other.test"))[0];
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  late_other_origin_target),
              IsEmpty());
}

TEST_F(OtpCoordinatorTest,
       DeduplicatesInFlightPhishGuardAndValidatesStrictlyNewerCandidate) {
  phish_guard_delegate_->HoldCallbacks();

  const std::vector<OtpTarget> targets = AddOtpForm(2);

  const base::Time t0 = base::Time::Now();
  const base::TimeTicks t1_arrival = base::TimeTicks::Now();
  SendGmailOtp("111111", t0 + base::Seconds(10), t1_arrival);
  phish_guard_delegate_->WaitForHeldCallbacks(1u);

  // Re-registering or receiving a duplicate/older candidate while PhishGuard is
  // in flight does not queue redundant checks, while a strictly newer candidate
  // queues a follow-up check.
  SendGmailOtp("111111", t0 + base::Seconds(10), t1_arrival);
  coordinator_->UpdateListeningForForm(targets[0].form, targets);
  EXPECT_EQ(phish_guard_delegate_->held_callbacks().size(), 1u);

  SendGmailOtp("222222", t0 + base::Seconds(20));
  std::move(phish_guard_delegate_->held_callbacks()[0])
      .Run(OneTimeTokensPhishGuardVerdict::kNotPhishing);
  frame_observer_->WaitForNotifications(1u);
  phish_guard_delegate_->WaitForHeldCallbacks(2u);

  std::move(phish_guard_delegate_->held_callbacks()[1])
      .Run(OneTimeTokensPhishGuardVerdict::kNotPhishing);
  EXPECT_EQ(frame_observer_->otp_available_notifications(), 2u);
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(targets[0]),
      HasValue("222222"));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(targets[1]),
      HasValue("222222"));

  frame_observer_.reset();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(targets[0]),
      IsEmpty());
}

TEST_F(OtpCoordinatorTest, PhishingVerdictBlocksSiteFrameAndClearsOriginCache) {
  phish_guard_delegate_->HoldCallbacks();

  const std::vector<OtpTarget> targets = AddOtpForm(2);

  const base::Time t0 = base::Time::Now();
  SendGmailOtp("333333", t0 + base::Seconds(30));
  phish_guard_delegate_->WaitForHeldCallbacks(1u);
  std::move(phish_guard_delegate_->held_callbacks()[0])
      .Run(OneTimeTokensPhishGuardVerdict::kPhishing);
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(targets[0]),
      IsEmpty());
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(targets[1]),
      IsEmpty());

  // After a phishing verdict, subsequent candidates and newly added fields on
  // the same `(origin, frame)` remain blocked and the origin cache is cleared,
  // while other sites continue to validate and deliver candidates.
  const OtpTarget post_phishing_target = AddOtpForm(1)[0];
  SendGmailOtp("444444", t0 + base::Seconds(40));
  EXPECT_EQ(phish_guard_delegate_->held_callbacks().size(), 1u);
  const OtpTarget other_site_target =
      AddOtpForm(1, GURL("https://sub.example.test"))[0];
  phish_guard_delegate_->WaitForHeldCallbacks(2u);
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(targets[0]),
      IsEmpty());
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  post_phishing_target),
              IsEmpty());
  std::move(phish_guard_delegate_->held_callbacks()[1])
      .Run(OneTimeTokensPhishGuardVerdict::kNotPhishing);
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  other_site_target),
              HasValue("444444"));
}

TEST_F(OtpCoordinatorTest,
       PhishGuardTimeoutRejectsCandidateWithoutBlockingFrame) {
  phish_guard_delegate_->HoldCallbacks();

  const OtpTarget target = AddOtpForm()[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);

  SendGmailOtp("111111", base::Time::Now());
  phish_guard_delegate_->WaitForHeldCallbacks(1u);

  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      IsEmpty());

  SendGmailOtp("222222", base::Time::Now());
  phish_guard_delegate_->WaitForHeldCallbacks(2u);
  std::move(phish_guard_delegate_->held_callbacks()[1])
      .Run(OneTimeTokensPhishGuardVerdict::kNotPhishing);
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("222222"));
}

TEST_F(OtpCoordinatorTest, ServesCommandLineMockOtpWithoutStartingSources) {
  const OtpTarget target =
      AddOtpForm(/*fields=*/1, GURL(kTestUrl), /*listen=*/false)[0];

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      one_time_tokens::switches::kMockOtpValue, "999999");
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("999999"));

  OtpCoordinator mock_coordinator(&autofill_client());
  TestFrameObserver mock_observer(&autofill_manager(), &mock_coordinator);
  mock_coordinator.UpdateListeningForForm(target.form,
                                          base::span_from_ref(target));
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
  EXPECT_THAT(
      mock_coordinator.RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("999999"));
}

TEST_F(OtpCoordinatorTest,
       SuppressesUsedAndOlderCodesUntilExpirationAndOnFormSubmission) {
  const OtpTarget site1_target = AddOtpForm()[0];
  const std::vector<OtpTarget> site2_targets =
      AddOtpForm(/*fields=*/2, GURL("https://other.test"));
  EXPECT_EQ(gmail_service_->num_callbacks(), 2u);

  const base::Time t0 = base::Time::Now();
  // Arrive 2m50s ago, then fill now: used-token expiry is measured from
  // `max(on_device_arrival, recorded_at)` so re-polling 20s later (more than 3m
  // after `t_sms`, but only 20s after `recorded_at`) still suppresses "111111".
  const base::TimeTicks t_sms =
      base::TimeTicks::Now() - (base::Minutes(2) + base::Seconds(50));
  coordinator_->OnOtpFilled(site1_target, "000999");
  SendGmailOtp("000999", t0, t_sms - base::Seconds(3));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(site1_target),
      IsEmpty());

  sms_otp_service_->SimulateOtpArrived(
      OneTimeToken(OneTimeTokenType::kSmsOtp, "111111", t_sms));
  phish_guard_delegate_->WaitForChecks(2u);
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(site1_target),
      HasValue("111111"));
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  site2_targets[0]),
              HasValue("111111"));

  // Filling on `site1_target` consumes `site1_target`'s delivery and suppresses
  // older/matching codes on `site1_target.origin`, without consuming
  // `site2_targets`'s already-validated delivery on another origin.
  coordinator_->OnOtpFilled(site1_target, "111111");
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(site1_target),
      IsEmpty());
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  site2_targets[0]),
              HasValue("111111"));

  // Advance 20s: `Now() - t_sms` is now 3m10s (> 3m), while `Now() -
  // recorded_at` is 20s (< 3m). Re-polling "111111" must still be suppressed.
  task_environment_.AdvanceClock(base::Seconds(20));
  SendGmailOtp("000000", t0 + base::Seconds(5), t_sms - base::Seconds(5));
  SendGmailOtp("111111", t0, base::TimeTicks::Now());
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(site1_target),
      IsEmpty());

  SendGmailOtp("222222", t0 + base::Seconds(30), base::TimeTicks::Now());
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(site1_target),
      HasValue("222222"));

  // Submitting with a different typed value (e.g. a typo) records the typed
  // value without consuming the offered code "222222". The submitted form stays
  // in the DOM, so its delivery is kept and "222222" remains available.
  coordinator_->OnOtpFormSubmitted(
      BuildFormWithFieldValue(site1_target, "999888"));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(site1_target),
      HasValue("222222"));
  EXPECT_EQ(gmail_service_->num_callbacks(), 2u);

  // Submitting with the offered value "222222" consumes "222222", so
  // re-listening on `site1_target` keeps "222222" suppressed until its
  // 3-minute used-code TTL expires.
  coordinator_->OnOtpFormSubmitted(
      BuildFormWithFieldValue(site1_target, "222222"));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(site1_target),
      IsEmpty());
  coordinator_->UpdateListeningForForm(site1_target.form,
                                       base::span_from_ref(site1_target));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(site1_target),
      IsEmpty());

  task_environment_.AdvanceClock(base::Minutes(4));
  SendGmailOtp("222222", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(site1_target),
      HasValue("222222"));

  // Submitting a split single-character multi-box form on `site2_targets`
  // concatenates its field values ("4" + "2" -> "42") and suppresses "42" on
  // `site2_targets`'s origin.
  FormData split_form =
      CHECK_DEREF(autofill_manager().FindCachedFormById(site2_targets[0].form))
          .ToFormData();
  test_api(split_form).field(0).set_value(u"4");
  test_api(split_form).field(1).set_value(u"2");
  coordinator_->OnOtpFormSubmitted(split_form);
  coordinator_->UpdateListeningForForm(site2_targets[0].form, site2_targets);
  sms_otp_service_->SimulateOtpArrived(
      OneTimeToken(OneTimeTokenType::kSmsOtp, "42", base::TimeTicks::Now()));
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  site2_targets[0]),
              IsEmpty());
}

TEST_F(OtpCoordinatorTest,
       HandlesStopListeningAndFormSubmissionDuringInFlightPhishGuard) {
  const OtpTarget site1_target = AddOtpForm()[0];
  const std::vector<OtpTarget> site2_targets =
      AddOtpForm(/*fields=*/2, GURL("https://sub.example.test"));
  EXPECT_EQ(gmail_service_->num_callbacks(), 2u);

  // Hold PhishGuard while `site1_target` keeps `listening_generation_` alive
  // and `site2_targets[0]` is removed via `StopListeningForForm(..., except)`,
  // then verify the remaining active field `site2_targets[1]` still receives
  // the validated candidate.
  phish_guard_delegate_->HoldCallbacks();

  SendGmailOtp("333333", base::Time::Now() + base::Seconds(10));
  phish_guard_delegate_->WaitForHeldCallbacks(1u);

  coordinator_->StopListeningForForm(site2_targets[0].form,
                                     /*except=*/{site2_targets[1].field});
  std::move(phish_guard_delegate_->held_callbacks()[0])
      .Run(OneTimeTokensPhishGuardVerdict::kNotPhishing);
  phish_guard_delegate_->WaitForHeldCallbacks(2u);
  std::move(phish_guard_delegate_->held_callbacks()[1])
      .Run(OneTimeTokensPhishGuardVerdict::kNotPhishing);
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  site2_targets[0]),
              IsEmpty());
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  site2_targets[1]),
              HasValue("333333"));

  // Submitting consumes "333333" but keeps the submitted form's delivery until
  // the form is removed.
  coordinator_->OnOtpFormSubmitted(
      BuildFormWithFieldValue(site2_targets[1], "333333"));
  EXPECT_THAT(coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(
                  site2_targets[1]),
              IsEmpty());
  EXPECT_EQ(test_api_coordinator().deliveries().size(), 2u);

  const OtpTarget site2_after_submit_target =
      AddOtpForm(/*fields=*/1, GURL("https://sub.example.test"))[0];
  coordinator_->StopListeningForForm(site1_target.form);
  EXPECT_EQ(gmail_service_->num_callbacks(), 1u);
  coordinator_->StopListeningForForm(site2_targets[1].form);
  EXPECT_EQ(gmail_service_->num_callbacks(), 1u);
  coordinator_->StopListeningForForm(site2_after_submit_target.form);
  EXPECT_EQ(gmail_service_->num_callbacks(), 0u);
  coordinator_->UpdateListeningForForm(
      site2_after_submit_target.form,
      base::span_from_ref(site2_after_submit_target));
  EXPECT_EQ(gmail_service_->num_callbacks(), 1u);
}

// Tests that submitting an OTP form that stays in the DOM unchanged (e.g. a
// single-page app rejecting an incorrect code via XHR) keeps the form's
// delivery and the Gmail subscription for its origin, so that a resent OTP is
// delivered without the form being re-classified.
TEST_F(OtpCoordinatorTest, KeepsListeningForSubmittedFormThatRemainsInTheDom) {
  const OtpTarget target = AddOtpForm()[0];
  EXPECT_EQ(gmail_service_->num_callbacks(), 1u);

  coordinator_->OnOtpFormSubmitted(BuildFormWithFieldValue(target, "000000"));
  ASSERT_EQ(test_api_coordinator().deliveries().size(), 1u);
  ASSERT_EQ(gmail_service_->num_callbacks(), 1u);

  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);
  SendGmailOtp("123456", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("123456"));
}

TEST_F(OtpCoordinatorTest,
       ProactiveTriggerTargetsFocusedFieldAndOncePerFormAndCode) {
  const std::vector<OtpTarget> targets = AddOtpForm(2);
  const OtpTarget& field0 = targets[0];
  const OtpTarget& field1 = targets[1];

  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), field1.form,
                               field1.field);
  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "654321", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();

  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(field0),
      HasValue("654321"));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(field1),
      HasValue("654321"));
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(field1.field));

  // Registering a second 2-field form on the same site when "654321" is already
  // available notifies `OnOtpAvailable` once and triggers proactively on the
  // focused field `second_form_targets[1]` (not once per sibling field).
  EXPECT_EQ(frame_observer_->otp_available_notifications(), 1u);
  frame_observer_->clear_triggered_fields();
  const std::vector<OtpTarget> second_form_targets =
      AddOtpForm(/*fields=*/2, GURL(kTestUrl), /*listen=*/false);
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               second_form_targets[1].form,
                               second_form_targets[1].field);
  coordinator_->UpdateListeningForForm(second_form_targets[0].form,
                                       second_form_targets);
  EXPECT_EQ(frame_observer_->otp_available_notifications(), 2u);
  EXPECT_THAT(frame_observer_->triggered_fields(),
              ElementsAre(second_form_targets[1].field));
}

TEST_F(OtpCoordinatorTest, OnOtpSuggestionsShownDeduplicatesByTimestamp) {
  const std::vector<OtpTarget> targets = AddOtpForm(2);
  const OtpTarget& field0 = targets[0];
  const base::Time t0 = base::Time::Now();

  // Hide the tab and focus `field0` so the initial arrival of "654321" at `t0`
  // is validated, stored, and queued as a pending proactive trigger.
  coordinator_->OnTabVisibilityChanged(false);
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), field0.form,
                               field0.field);
  SendGmailOtp("654321", t0);
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(field0),
      HasValue("654321"));
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);

  // Mark `field0` as shown (`OnOtpSuggestionsShown` records across all fields
  // of `field0.form`), focus `targets[1]`, and unhide: the deferred trigger for
  // `t0` is suppressed on `targets[1]`, while a strictly newer resend (`t0 +
  // 10s`) triggers proactively and is recorded once its popup is shown.
  coordinator_->OnOtpSuggestionsShown(field0.field, "000000");
  coordinator_->OnOtpSuggestionsShown(field0.field, "654321");
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               targets[1].form, targets[1].field);
  coordinator_->OnTabVisibilityChanged(true);
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());

  SendGmailOtp("654321", t0 + base::Seconds(10));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(frame_observer_->triggered_fields(),
              ElementsAre(targets[1].field));
  coordinator_->OnOtpSuggestionsShown(targets[1].field, "654321");
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);
}

TEST_F(OtpCoordinatorTest, SuppressesProactiveTriggerOnNonOtpFocus) {
  const OtpTarget target = AddOtpForm()[0];
  const base::Time t0 = base::Time::Now();

  FieldGlobalId non_otp_field(autofill_driver().GetFrameToken(),
                              FieldRendererId(999));
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               non_otp_field);
  SendGmailOtp("888999", t0 + base::Seconds(10));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("888999"));
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectUniqueSample(kProactiveTriggerOutcomeHistogram,
                                       OtpProactiveTriggerOutcome::kSuppressed,
                                       1);
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerSuppressionReasonHistogram,
      OtpProactiveTriggerSuppressionReason::kNonOtpFieldFocused, 1);

  const OtpTarget new_target =
      AddOtpForm(/*fields=*/1, GURL(kTestUrl), /*listen=*/false)[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               new_target.form, new_target.field);
  coordinator_->UpdateListeningForForm(new_target.form,
                                       base::span_from_ref(new_target));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(new_target),
      HasValue("888999"));
  EXPECT_THAT(frame_observer_->triggered_fields(),
              ElementsAre(new_target.field));
  coordinator_->OnOtpSuggestionsShown(new_target.field, "888999");
  histogram_tester_.ExpectBucketCount(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);
}

// Tests that `kTriggeredAndSuggestionsShown` is recorded only once the popup of
// a proactive trigger is shown, and only once if the popup is shown repeatedly
// for the same OTP on the same field.
TEST_F(OtpCoordinatorTest, RecordsProactiveTriggerShownOnlyOnceWhenPopupShown) {
  const OtpTarget target = AddOtpForm()[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);
  SendGmailOtp("888999", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  ASSERT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);

  coordinator_->OnOtpSuggestionsShown(target.field, "888999");
  coordinator_->OnOtpSuggestionsShown(target.field, "888999");
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);
}

// Verifies that user-typed input in a non-OTP field on the same form does not
// suppress proactive triggers when the user focuses the empty OTP field.
TEST_F(OtpCoordinatorTest,
       AllowsProactiveTriggerOnFocusedEmptyOtpFieldAfterTypingInNonOtpField) {
  FormDescription form_description = {
      .fields = {{.server_type = USERNAME,
                  .host_frame = autofill_driver().GetFrameToken(),
                  .value = u"user@example.test",
                  .origin = url::Origin::Create(GURL(kTestUrl))},
                 {.server_type = ONE_TIME_CODE,
                  .host_frame = autofill_driver().GetFrameToken(),
                  .value = u"",
                  .origin = url::Origin::Create(GURL(kTestUrl))}},
      .host_frame = autofill_driver().GetFrameToken(),
      .main_frame_origin = url::Origin::Create(GURL(kTestUrl)),
  };
  FormData form = test::GetFormData(form_description);
  FormGlobalId form_id = form.global_id();
  auto form_structure = std::make_unique<FormStructure>(form);
  test_api(*form_structure).SetFieldTypes(GetServerTypes(form_description));
  test_api(*form_structure).AssignSections();
  form_structure->field(0)->AddFieldModifier(FieldModifier::kUser);
  test_api(autofill_manager()).AddSeenFormStructure(std::move(form_structure));

  const FormStructure* cached_form =
      autofill_manager().FindCachedFormById(form_id);
  const OtpTarget otp_target =
      BuildOtpTarget(autofill_manager(), *cached_form, *cached_form->field(1));
  coordinator_->UpdateListeningForForm(otp_target.form,
                                       base::span_from_ref(otp_target));
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               otp_target.form, otp_target.field);

  SendGmailOtp("901234", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(otp_target),
      HasValue("901234"));
  EXPECT_THAT(frame_observer_->triggered_fields(),
              ElementsAre(otp_target.field));
}

// Verifies that proactive triggers are suppressed when the focused OTP field
// itself contains non-empty user-typed input, and allowed once cleared.
TEST_F(OtpCoordinatorTest,
       SuppressesProactiveTriggerWhenOtpFieldContainsUserTypedInput) {
  const OtpTarget typed_target =
      AddOtpForm(/*fields=*/1, GURL(kTestUrl), /*listen=*/true,
                 /*user_typed=*/true)[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               typed_target.form, typed_target.field);

  SendGmailOtp("956789", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(typed_target),
      HasValue("956789"));
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectUniqueSample(kProactiveTriggerOutcomeHistogram,
                                       OtpProactiveTriggerOutcome::kSuppressed,
                                       1);
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerSuppressionReasonHistogram,
      OtpProactiveTriggerSuppressionReason::kTypedInputPresent, 1);

  // If the user clears the OTP field, a newly arriving OTP triggers
  // proactively even though `FieldModifier::kUser` remains on the field.
  test_api(autofill_manager())
      .FindCachedFormById(typed_target.form)
      ->field(0)
      ->set_value(u"");
  SendGmailOtp("956790", base::Time::Now() + base::Seconds(10));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(typed_target),
      HasValue("956790"));
  EXPECT_THAT(frame_observer_->triggered_fields(),
              ElementsAre(typed_target.field));
}

TEST_F(OtpCoordinatorTest,
       DefersProactiveTriggerUntilTabVisibleAndWindowFocused) {
  const std::vector<OtpTarget> targets = AddOtpForm(2);
  const base::Time t0 = base::Time::Now();

  // While hidden and unfocused (even if a non-OTP field had focus while
  // backgrounded), arriving OTPs are deferred without evaluating live focus
  // policy prematurely or logging a proactive outcome.
  FieldGlobalId non_otp_field(autofill_driver().GetFrameToken(),
                              FieldRendererId(999));
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               targets[0].form, non_otp_field);
  coordinator_->OnTabVisibilityChanged(false);
  coordinator_->OnWindowFocusChanged(false);

  SendGmailOtp("314159", t0 + base::Seconds(10));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(targets[0]),
      HasValue("314159"));
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);

  // Tab becomes visible while window is still unfocused and focus moves to the
  // second OTP field `targets[1]`: still deferred.
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               targets[1].form, targets[1].field);
  coordinator_->OnTabVisibilityChanged(true);
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);

  // Window regains focus: deferred trigger now fires once on the newly focused
  // field `targets[1]`, and `kTriggeredAndSuggestionsShown` is logged when the
  // popup is shown.
  coordinator_->OnWindowFocusChanged(true);
  EXPECT_THAT(frame_observer_->triggered_fields(),
              ElementsAre(targets[1].field));
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);
  coordinator_->OnOtpSuggestionsShown(targets[1].field, "314159");
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);
}

// Tests that when an OTP arrives for `target_a` while an OTP field `target_b`
// on another origin has focus, the proactive trigger for `target_a` is
// suppressed with `kProactiveUnfocusedOnAndroid` on Android and
// `kDifferentOtpFieldFocused` on other platforms.
TEST_F(OtpCoordinatorTest,
       SuppressesProactiveTriggerWhileOtpFieldOnOtherOriginIsFocused) {
#if BUILDFLAG(IS_ANDROID)
  constexpr OtpProactiveTriggerSuppressionReason kExpectedReason =
      OtpProactiveTriggerSuppressionReason::kProactiveUnfocusedOnAndroid;
#else
  constexpr OtpProactiveTriggerSuppressionReason kExpectedReason =
      OtpProactiveTriggerSuppressionReason::kDifferentOtpFieldFocused;
#endif
  const OtpTarget target_a = AddOtpForm(/*fields=*/1, GURL(kTestUrl))[0];
  const OtpTarget target_b =
      AddOtpForm(/*fields=*/1, GURL("https://other.test"))[0];

  // Focus `target_b` on `https://other.test` while a Gmail OTP arrives for
  // `target_a` on `https://example.test`.
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target_b.form,
                               target_b.field);
  SendGmailOtp("135790", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target_a),
      HasValue("135790"));
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectUniqueSample(kProactiveTriggerOutcomeHistogram,
                                       OtpProactiveTriggerOutcome::kSuppressed,
                                       1);
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerSuppressionReasonHistogram, kExpectedReason, 1);
}

// Tests that proactive triggers are gated on soft-keyboard visibility on
// Android (suppressing with `kKeyboardNotVisibleOnAndroid` while keeping
// reactive retrieval available, and triggering for a subsequent OTP once
// visible) and are unaffected on other platforms.
TEST_F(OtpCoordinatorTest, ProactiveTriggerRespectsSoftKeyboardVisibility) {
  const OtpTarget target = AddOtpForm()[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);

  autofill_client().set_is_soft_keyboard_visible(false);
  SendGmailOtp("111222", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("111222"));
#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectUniqueSample(kProactiveTriggerOutcomeHistogram,
                                       OtpProactiveTriggerOutcome::kSuppressed,
                                       1);
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerSuppressionReasonHistogram,
      OtpProactiveTriggerSuppressionReason::kKeyboardNotVisibleOnAndroid, 1);

  autofill_client().set_is_soft_keyboard_visible(true);
  SendGmailOtp("333444", base::Time::Now() + base::Seconds(10));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("333444"));
  coordinator_->OnOtpSuggestionsShown(target.field, "333444");
  histogram_tester_.ExpectBucketCount(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 2);
#else
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  histogram_tester_.ExpectTotalCount(
      kProactiveTriggerSuppressionReasonHistogram, 0);
  coordinator_->OnOtpSuggestionsShown(target.field, "111222");
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);
#endif  // BUILDFLAG(IS_ANDROID)
}

// Tests that retrying a deferred proactive trigger while the soft keyboard is
// hidden suppresses and consumes it on Android (while leaving reactive
// retrieval available), and fires it normally on other platforms.
TEST_F(OtpCoordinatorTest,
       DeferredProactiveTriggerRespectsSoftKeyboardVisibility) {
  const OtpTarget target = AddOtpForm()[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);
  coordinator_->OnTabVisibilityChanged(false);
  SendGmailOtp("555666", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);

  autofill_client().set_is_soft_keyboard_visible(false);
  coordinator_->OnTabVisibilityChanged(true);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("555666"));
  histogram_tester_.ExpectUniqueSample(kProactiveTriggerOutcomeHistogram,
                                       OtpProactiveTriggerOutcome::kSuppressed,
                                       1);
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerSuppressionReasonHistogram,
      OtpProactiveTriggerSuppressionReason::kKeyboardNotVisibleOnAndroid, 1);

  // The pending trigger was consumed; showing the soft keyboard and toggling
  // tab visibility again does not re-fire it.
  autofill_client().set_is_soft_keyboard_visible(true);
  coordinator_->OnTabVisibilityChanged(false);
  coordinator_->OnTabVisibilityChanged(true);
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 1);
#else
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  histogram_tester_.ExpectTotalCount(
      kProactiveTriggerSuppressionReasonHistogram, 0);
#endif  // BUILDFLAG(IS_ANDROID)
}

// Tests that if WebOTP becomes active while a proactive trigger is deferred
// (because the tab was hidden when the OTP arrived), retrying the deferred
// trigger when the tab becomes visible suppresses it with `kWebOtpBlocked`.
TEST_F(OtpCoordinatorTest,
       SuppressesDeferredProactiveTriggerWhenWebOtpBecomesActive) {
  const OtpTarget target = AddOtpForm()[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);

  // Receive SMS OTP while tab is hidden so validation succeeds and the
  // proactive trigger is deferred.
  coordinator_->OnTabVisibilityChanged(false);
  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "246810", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);

  // WebOTP becomes active before the tab becomes visible again.
  autofill_manager().OnDocumentUsedWebOtp();
  coordinator_->OnTabVisibilityChanged(true);
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectUniqueSample(kProactiveTriggerOutcomeHistogram,
                                       OtpProactiveTriggerOutcome::kSuppressed,
                                       1);
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerSuppressionReasonHistogram,
      OtpProactiveTriggerSuppressionReason::kWebOtpBlocked, 1);
}

// Tests that if Gmail OTP filling is turned off while a proactive trigger is
// deferred, retrying the deferred trigger when the tab becomes visible
// suppresses it with `kUserNotOptedIn`.
TEST_F(OtpCoordinatorTest,
       SuppressesDeferredProactiveTriggerWhenGmailConsentRevoked) {
  const OtpTarget target = AddOtpForm()[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);
  coordinator_->OnTabVisibilityChanged(false);
  SendGmailOtp("975310", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);

  prefs::SetAutofillGmailOtpFillingEnabled(autofill_client().GetPrefs(), false);
  coordinator_->OnTabVisibilityChanged(true);
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectUniqueSample(kProactiveTriggerOutcomeHistogram,
                                       OtpProactiveTriggerOutcome::kSuppressed,
                                       1);
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerSuppressionReasonHistogram,
      OtpProactiveTriggerSuppressionReason::kUserNotOptedIn, 1);
}

// Tests that an OTP popup shown on a proactively triggered field at the end of
// the attribution window is still recorded as proactively shown.
TEST_F(OtpCoordinatorTest, AttributesOtpPopupShownWithinAttributionWindow) {
  const OtpTarget target = AddOtpForm()[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);
  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "424242", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  ASSERT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));

  task_environment_.AdvanceClock(
      OtpCoordinator::kProactiveTriggerAttributionWindow);
  coordinator_->OnOtpSuggestionsShown(target.field, "424242");
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);
}

// Tests that an OTP popup shown on a proactively triggered field after the
// attribution window (e.g. a user-initiated popup after the renderer dropped
// the proactive request) is not recorded as proactively shown.
TEST_F(OtpCoordinatorTest, DoesNotAttributeLateOtpPopupToProactiveTrigger) {
  const OtpTarget target = AddOtpForm()[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);
  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "424242", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  ASSERT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));

  task_environment_.AdvanceClock(
      OtpCoordinator::kProactiveTriggerAttributionWindow +
      base::Milliseconds(1));
  coordinator_->OnOtpSuggestionsShown(target.field, "424242");
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);
}

// Tests that the proactive trigger outcome is recorded once per OTP candidate
// per field even if the field's delivery is dropped and re-created and the same
// candidate is re-triggered and shown again, while a strictly newer candidate
// on the same field is recorded anew.
TEST_F(OtpCoordinatorTest,
       ProactiveTriggerOutcomeLoggedOncePerCandidateAcrossReregistration) {
  const OtpTarget target = AddOtpForm()[0];
  // A second same-site form keeps "135790" available while `target` is
  // re-registered.
  AddOtpForm();
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);
  SendGmailOtp("135790", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  ASSERT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  coordinator_->OnOtpSuggestionsShown(target.field, "135790");
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);

  coordinator_->StopListeningForForm(target.form);
  frame_observer_->clear_triggered_fields();
  coordinator_->UpdateListeningForForm(target.form,
                                       base::span_from_ref(target));
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  coordinator_->OnOtpSuggestionsShown(target.field, "135790");
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);

  frame_observer_->clear_triggered_fields();
  SendGmailOtp("246802", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  coordinator_->OnOtpSuggestionsShown(target.field, "246802");
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 2);
}

// Tests that a deferred trigger retargeted to a field whose proactive popup is
// still awaiting display records no deduplication suppression, so the popup is
// still recorded as shown.
TEST_F(OtpCoordinatorTest,
       DeferredRetryOnFieldAwaitingProactivePopupDoesNotLogDeduplication) {
  const OtpTarget target = AddOtpForm()[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);
  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "424242", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  ASSERT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));

  // A same-site form detected while the tab is hidden defers its peer-offered
  // trigger, which is retargeted to the focused `target` on retry.
  coordinator_->OnTabVisibilityChanged(false);
  const OtpTarget late_target =
      AddOtpForm(/*fields=*/1, GURL(kTestUrl), /*listen=*/false)[0];
  coordinator_->UpdateListeningForForm(late_target.form,
                                       base::span_from_ref(late_target));
  coordinator_->OnTabVisibilityChanged(true);
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);

  coordinator_->OnOtpSuggestionsShown(target.field, "424242");
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);
}

// Tests that reactive popups on a field that was never proactively triggered,
// or on a field whose delivery was dropped and re-created after the trigger,
// record no proactive trigger outcome.
TEST_F(OtpCoordinatorTest, ReactivePopupsAreNotLoggedAsProactivelyShown) {
  const std::vector<OtpTarget> targets = AddOtpForm(2);
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               targets[0].form, targets[0].field);
  SendGmailOtp("246813", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  ASSERT_THAT(frame_observer_->triggered_fields(),
              ElementsAre(targets[0].field));

  // Reactive popup on `targets[1]`, which was never proactively triggered.
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               targets[1].form, targets[1].field);
  coordinator_->OnOtpSuggestionsShown(targets[1].field, "246813");

  // `targets[0]` is dropped before its popup is shown and re-created while
  // `targets[1]` has focus, so no new proactive trigger is dispatched.
  coordinator_->StopListeningForForm(targets[0].form,
                                     /*except=*/{targets[1].field});
  coordinator_->UpdateListeningForForm(targets[0].form, targets);
  EXPECT_THAT(frame_observer_->triggered_fields(),
              ElementsAre(targets[0].field));
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               targets[0].form, targets[0].field);
  coordinator_->OnOtpSuggestionsShown(targets[0].field, "246813");

  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);
}

// Tests that a deferred retry of a candidate onto a field whose own proactive
// trigger for that candidate never showed a popup records nothing, even after
// the attribution window, instead of a deduplication suppression.
TEST_F(OtpCoordinatorTest,
       DeferredRetryDoesNotLogDeduplicationAgainstUnshownProactiveTrigger) {
  const OtpTarget target = AddOtpForm()[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);
  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "424242", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  ASSERT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));

  // The popup is never shown. After the attribution window, a same-site form
  // detected while the tab is hidden defers its peer-offered trigger, which is
  // retargeted to the focused `target` on retry.
  task_environment_.AdvanceClock(
      OtpCoordinator::kProactiveTriggerAttributionWindow +
      base::Milliseconds(1));
  coordinator_->OnTabVisibilityChanged(false);
  const OtpTarget late_target =
      AddOtpForm(/*fields=*/1, GURL(kTestUrl), /*listen=*/false)[0];
  coordinator_->UpdateListeningForForm(late_target.form,
                                       base::span_from_ref(late_target));
  coordinator_->OnTabVisibilityChanged(true);
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);
}

// Tests that a candidate whose outcome is recorded after that of a newer
// candidate on the same field (here, an SMS popup shown after the newer Gmail
// copy of the code was suppressed) does not let either candidate be recorded
// again on that field.
TEST_F(OtpCoordinatorTest,
       RecordsEachCandidateOncePerFieldWhenRecordedOutOfOrder) {
  const OtpTarget target = AddOtpForm()[0];
  // A second same-site form keeps the candidates available while `target` is
  // re-registered.
  const OtpTarget peer_target = AddOtpForm()[0];
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               target.field);
  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "424242", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  ASSERT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));

  // The user types into the OTP field before the SMS popup is shown, so the
  // newer Gmail copy of the code is suppressed. Then the SMS popup is shown.
  FormStructure* form =
      test_api(autofill_manager()).FindCachedFormById(target.form);
  form->field(0)->set_value(u"4");
  form->field(0)->AddFieldModifier(FieldModifier::kUser);
  SendGmailOtp("424242", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerSuppressionReasonHistogram,
      OtpProactiveTriggerSuppressionReason::kTypedInputPresent, 1);
  coordinator_->OnOtpSuggestionsShown(target.field, "424242");
  histogram_tester_.ExpectBucketCount(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 2);

  // Re-registering `target` re-evaluates the Gmail copy, which is suppressed
  // again but not recorded again.
  coordinator_->StopListeningForForm(target.form);
  coordinator_->UpdateListeningForForm(target.form,
                                       base::span_from_ref(target));
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 2);

  // Once the Gmail copy is gone and the OTP field is cleared, re-adding
  // `target` after all OTP fields were removed proactively triggers the SMS
  // copy again, and showing its popup is not recorded again either.
  gmail_service_->ClearCache();
  form->field(0)->set_value(u"");
  coordinator_->StopListeningForForm(target.form);
  coordinator_->StopListeningForForm(peer_target.form);
  frame_observer_->clear_triggered_fields();
  coordinator_->UpdateListeningForForm(target.form,
                                       base::span_from_ref(target));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  coordinator_->OnOtpSuggestionsShown(target.field, "424242");
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 2);
}

// Tests that a deferred trigger that is retargeted to a field on which the
// candidate was already shown is recorded as suppressed with
// `kAlreadyOfferedOrOlderToken`.
TEST_F(OtpCoordinatorTest, RecordsDeduplicationOfAlreadyShownCandidate) {
  const std::vector<OtpTarget> targets = AddOtpForm(2);
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               targets[0].form, targets[0].field);
  SendGmailOtp("135790", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  ASSERT_THAT(frame_observer_->triggered_fields(),
              ElementsAre(targets[0].field));
  // Showing the popup records the OTP as offered on all fields of the form.
  coordinator_->OnOtpSuggestionsShown(targets[0].field, "135790");

  // A same-site form detected while the tab is hidden defers its peer-offered
  // trigger, which is retargeted to the focused `targets[1]` on retry.
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(),
                               targets[1].form, targets[1].field);
  coordinator_->OnTabVisibilityChanged(false);
  const OtpTarget late_target =
      AddOtpForm(/*fields=*/1, GURL(kTestUrl), /*listen=*/false)[0];
  coordinator_->UpdateListeningForForm(late_target.form,
                                       base::span_from_ref(late_target));
  coordinator_->OnTabVisibilityChanged(true);
  EXPECT_THAT(frame_observer_->triggered_fields(),
              ElementsAre(targets[0].field));
  histogram_tester_.ExpectBucketCount(
      kProactiveTriggerOutcomeHistogram,
      OtpProactiveTriggerOutcome::kTriggeredAndSuggestionsShown, 1);
  histogram_tester_.ExpectBucketCount(kProactiveTriggerOutcomeHistogram,
                                      OtpProactiveTriggerOutcome::kSuppressed,
                                      1);
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerSuppressionReasonHistogram,
      OtpProactiveTriggerSuppressionReason::kAlreadyOfferedOrOlderToken, 1);
}

// Tests that a deferred proactive trigger whose target field is no longer
// eligible when it is retried is suppressed with `kTargetFieldMissing`.
TEST_F(OtpCoordinatorTest,
       SuppressesDeferredProactiveTriggerWhenTargetFieldIsMissing) {
  AddOtpForm();
  coordinator_->OnTabVisibilityChanged(false);
  SendGmailOtp("112233", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);

  // The form is removed from the cache before the deferred trigger is retried.
  test_api(autofill_manager()).ClearFormStructures();
  coordinator_->OnTabVisibilityChanged(true);
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectUniqueSample(kProactiveTriggerOutcomeHistogram,
                                       OtpProactiveTriggerOutcome::kSuppressed,
                                       1);
  histogram_tester_.ExpectUniqueSample(
      kProactiveTriggerSuppressionReasonHistogram,
      OtpProactiveTriggerSuppressionReason::kTargetFieldMissing, 1);
}

TEST_F(OtpCoordinatorTest, OnFrameBecameInactiveDropsDeliveries) {
  const OtpTarget target = AddOtpForm()[0];
  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "111111", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("111111"));

  // Deactivating the sole driver leaves no active primary main frame.
  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);
  DeactivateAutofillDriver(autofill_driver());
  coordinator_->OnFrameBecameInactive(autofill_driver().GetFrameToken());
  EXPECT_THAT(test_api_coordinator().deliveries(), IsEmpty());
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      IsEmpty());
}

// Tests that logged proactive trigger outcomes, which survive form re-parses,
// are dropped when the frame hosting the field becomes inactive.
TEST_F(OtpCoordinatorTest, OnFrameBecameInactiveDropsLoggedProactiveOutcomes) {
  const OtpTarget target = AddOtpForm()[0];
  const FieldGlobalId non_otp_field(autofill_driver().GetFrameToken(),
                                    FieldRendererId(999));
  coordinator_->OnFocusChanged(autofill_driver().GetFrameToken(), target.form,
                               non_otp_field);
  SendGmailOtp("424242", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  ASSERT_FALSE(
      test_api_coordinator().logged_proactive_outcomes_by_field().empty());

  // Deactivating the sole driver leaves no active primary main frame.
  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);
  DeactivateAutofillDriver(autofill_driver());
  coordinator_->OnFrameBecameInactive(autofill_driver().GetFrameToken());
  EXPECT_THAT(test_api_coordinator().logged_proactive_outcomes_by_field(),
              IsEmpty());
}

TEST_F(OtpCoordinatorTest, RecordsGmailSuggestionReadyLatency) {
  constexpr char kHistogram[] =
      "OneTimeTokens.Gmail.FieldDetectionToOtpSuggestionReadyLatency";

  gmail_service_->SetCachedTokens(
      {OneTimeToken(OneTimeTokenType::kGmail, "111222", base::TimeTicks::Now(),
                    "noreply@example.test", base::Time::Now())});
  task_environment_.FastForwardBy(base::Seconds(2));

  const std::vector<OtpTarget> targets = AddOtpForm(2);
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(targets[0]),
      HasValue("111222"));
  histogram_tester_.ExpectTotalCount(kHistogram, 0);

  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "333444", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  histogram_tester_.ExpectTotalCount(kHistogram, 0);

  task_environment_.FastForwardBy(base::Milliseconds(1500));
  SendGmailOtp("123456", base::Time::Now(), base::TimeTicks::Now());
  phish_guard_delegate_->WaitForChecks();
  histogram_tester_.ExpectUniqueTimeSample(kHistogram, base::Milliseconds(1500),
                                           1);

  task_environment_.FastForwardBy(base::Milliseconds(500));
  SendGmailOtp("654321", base::Time::Now(), base::TimeTicks::Now());
  phish_guard_delegate_->WaitForChecks();
  histogram_tester_.ExpectTotalCount(kHistogram, 1);

  coordinator_->StopListeningForForm(targets[0].form);
  test_api(autofill_manager()).ClearFormStructures();
  AddOtpForm();
  phish_guard_delegate_->WaitForChecks(2);
  task_environment_.FastForwardBy(base::Milliseconds(800));
  SendGmailOtp("777888", base::Time::Now(), base::TimeTicks::Now());
  phish_guard_delegate_->WaitForChecks();
  histogram_tester_.ExpectTotalCount(kHistogram, 2);
  histogram_tester_.ExpectBucketCount(kHistogram, 800, 1);
}

// Verifies that querying `RenewSubscriptionsAndRetrieveAvailableTokens()`
// renews all source subscriptions both when no OTP is ready and when an older
// unexpired SMS OTP is already available, allowing a subsequent resent SMS OTP
// to arrive and trigger proactively.
TEST_F(OtpCoordinatorTest,
       RenewSubscriptionsAndRetrieveAvailableTokensRenewsSourceSubscriptions) {
  const OtpTarget target = AddOtpForm().front();
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);
  EXPECT_EQ(gmail_service_->num_callbacks(), 1u);
  EXPECT_EQ(gmail_service_->num_get_freshest_cached_otp_calls(), 1u);

  // Expire the initial SMS subscription without receiving an OTP.
  task_environment_.FastForwardBy(base::Minutes(1) + base::Seconds(1));
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);

  // Querying `RenewSubscriptionsAndRetrieveAvailableTokens()` returns empty
  // immediately and renews all source subscriptions without re-fetching cached
  // Gmail OTPs.
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      IsEmpty());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);
  EXPECT_EQ(gmail_service_->num_callbacks(), 1u);
  EXPECT_EQ(gmail_service_->num_get_freshest_cached_otp_calls(), 1u);

  // When an SMS OTP arrives asynchronously, it triggers a proactive popup on
  // the focused OTP field.
  coordinator_->OnFocusChanged(target.frame, target.form, target.field);
  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "444555", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("444555"));

  // Expire the 1-minute SMS subscription while "444555" is still within its
  // 3-minute TTL. Querying `RenewSubscriptionsAndRetrieveAvailableTokens()`
  // still returns "444555" and renews the SMS subscription so a resent SMS code
  // can be received.
  frame_observer_->clear_triggered_fields();
  task_environment_.FastForwardBy(base::Minutes(1) + base::Seconds(1));
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("444555"));
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);
  EXPECT_EQ(gmail_service_->num_get_freshest_cached_otp_calls(), 1u);

  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "666777", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("666777"));
}

// Verifies that `UpdateListeningForForm()` does not create a delivery or
// subscribe to OTP sources while the client context is insecure.
TEST_F(OtpCoordinatorTest, UpdateListeningForFormDoesNotSubscribeWhenInsecure) {
  SetClientContextSecure(false);
  const std::vector<OtpTarget> targets =
      AddOtpForm(/*fields=*/1, GURL(kTestUrl), /*listen=*/false);
  coordinator_->UpdateListeningForForm(targets.front().form, targets);

  EXPECT_TRUE(test_api_coordinator().deliveries().empty());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
  EXPECT_EQ(gmail_service_->num_callbacks(), 0u);
}

// Verifies that `UpdateListeningForForm()` does not peer-offer an existing
// token or trigger proactively on a newly added same-site form while the client
// context is insecure.
TEST_F(OtpCoordinatorTest, UpdateListeningForFormDoesNotPeerOfferWhenInsecure) {
  AddOtpForm();
  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "111111", base::TimeTicks::Now()));
  phish_guard_delegate_->WaitForChecks();
  ASSERT_EQ(frame_observer_->otp_available_notifications(), 1u);
  frame_observer_->clear_triggered_fields();

  // Add a second same-site form without listening yet, focus its field, and
  // switch the client context to insecure before calling
  // `UpdateListeningForForm()`.
  const OtpTarget second_form_target =
      AddOtpForm(/*fields=*/1, GURL(kTestUrl), /*listen=*/false).front();
  coordinator_->OnFocusChanged(second_form_target.frame,
                               second_form_target.form,
                               second_form_target.field);
  SetClientContextSecure(false);
  coordinator_->UpdateListeningForForm(second_form_target.form,
                                       base::span_from_ref(second_form_target));

  EXPECT_FALSE(
      test_api_coordinator().deliveries().contains(second_form_target.field));
  EXPECT_EQ(frame_observer_->otp_available_notifications(), 1u);
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
}

// Verifies that `ReconcileListeningState()` short-circuits without evaluating
// `IsContextSecure()` when idle and evaluates `IsContextSecure()` once across
// all eligible targets on a multi-field OTP form.
TEST_F(OtpCoordinatorTest,
       ReconcileListeningStateShortCircuitsWhenIdleAndChecksContextOnce) {
  autofill_client().reset_is_context_secure_calls();
  coordinator_->ReconcileListeningState();
  EXPECT_EQ(autofill_client().is_context_secure_calls(), 0u);

  AddOtpForm(/*fields=*/3, GURL(kTestUrl), /*listen=*/false);
  ASSERT_TRUE(test_api_coordinator().deliveries().empty());

  // With eligible targets and no deliveries, reconciling while insecure checks
  // `IsContextSecure()` once and does not subscribe.
  SetClientContextSecure(false);
  autofill_client().reset_is_context_secure_calls();
  coordinator_->ReconcileListeningState();
  EXPECT_EQ(autofill_client().is_context_secure_calls(), 1u);
  EXPECT_TRUE(test_api_coordinator().deliveries().empty());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
  EXPECT_EQ(gmail_service_->num_callbacks(), 0u);

  SetClientContextSecure(true);
  autofill_client().reset_is_context_secure_calls();
  coordinator_->ReconcileListeningState();
  EXPECT_EQ(autofill_client().is_context_secure_calls(), 1u);
  EXPECT_EQ(test_api_coordinator().deliveries().size(), 3u);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);
  EXPECT_EQ(gmail_service_->num_callbacks(), 1u);

  // Reconciling again while deliveries are already active and context remains
  // secure evaluates `IsContextSecure()` once and does not restart already
  // active deliveries (e.g. an expired SMS subscription stays unsubscribed).
  task_environment_.FastForwardBy(base::Minutes(1) + base::Seconds(1));
  ASSERT_EQ(sms_otp_service_->num_subscribers(), 0u);
  autofill_client().reset_is_context_secure_calls();
  coordinator_->ReconcileListeningState();
  EXPECT_EQ(autofill_client().is_context_secure_calls(), 1u);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
}

// Verifies that `ReconcileListeningState()` drops active deliveries, stops SMS
// and Gmail subscriptions, invalidates in-flight PhishGuard checks when
// insecure, and resumes listening once the context becomes secure again.
TEST_F(OtpCoordinatorTest,
       ReconcileListeningStateDropsWhenInsecureAndResumesWhenSecure) {
  const OtpTarget target = AddOtpForm().front();
  coordinator_->OnFocusChanged(target.frame, target.form, target.field);
  ASSERT_EQ(test_api_coordinator().deliveries().size(), 1u);
  ASSERT_EQ(sms_otp_service_->num_subscribers(), 1u);
  ASSERT_EQ(gmail_service_->num_callbacks(), 1u);

  phish_guard_delegate_->HoldCallbacks();
  sms_otp_service_->SimulateOtpArrived(OneTimeToken(
      OneTimeTokenType::kSmsOtp, "111111", base::TimeTicks::Now()));
  ASSERT_NO_FATAL_FAILURE(phish_guard_delegate_->WaitForHeldCallbacks(1));

  SetClientContextSecure(false);
  coordinator_->ReconcileListeningState();

  EXPECT_TRUE(test_api_coordinator().deliveries().empty());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
  EXPECT_EQ(gmail_service_->num_callbacks(), 0u);

  // Resolving the stale in-flight verdict after teardown does not deliver or
  // trigger proactively even if the context later becomes secure again.
  SetClientContextSecure(true);
  OtpPhishGuardDelegate::VerdictCallback sms_cb =
      std::move(phish_guard_delegate_->held_callbacks().back());
  phish_guard_delegate_->held_callbacks().pop_back();
  std::move(sms_cb).Run(OneTimeTokensPhishGuardVerdict::kNotPhishing);

  EXPECT_EQ(frame_observer_->otp_available_notifications(), 0u);
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      IsEmpty());

  // Reconciling once secure resumes SMS and Gmail subscriptions.
  coordinator_->ReconcileListeningState();
  EXPECT_EQ(test_api_coordinator().deliveries().size(), 1u);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);
  EXPECT_EQ(gmail_service_->num_callbacks(), 1u);
}

// Verifies that `UpdateListeningForForm()` evaluates `IsContextSecure()` once
// per form update on a multi-field split OTP form, starting all fields when
// secure and dropping all deliveries when insecure.
TEST_F(OtpCoordinatorTest,
       UpdateListeningForFormChecksContextOnceForMultiFieldForm) {
  const std::vector<OtpTarget> targets =
      AddOtpForm(/*fields=*/3, GURL(kTestUrl), /*listen=*/false);
  const FormGlobalId form_id = targets.front().form;

  autofill_client().reset_is_context_secure_calls();
  coordinator_->UpdateListeningForForm(form_id, targets);
  EXPECT_EQ(autofill_client().is_context_secure_calls(), 1u);
  EXPECT_EQ(test_api_coordinator().deliveries().size(), 3u);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);

  SetClientContextSecure(false);
  autofill_client().reset_is_context_secure_calls();
  coordinator_->UpdateListeningForForm(form_id, targets);
  EXPECT_EQ(autofill_client().is_context_secure_calls(), 1u);
  EXPECT_TRUE(test_api_coordinator().deliveries().empty());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
}

// Verifies that `UpdateListeningForForm()` drops deliveries for removed fields
// while keeping remaining active fields, and short-circuits without checking
// `IsContextSecure()` when passed an empty span.
TEST_F(OtpCoordinatorTest,
       UpdateListeningForFormDropsRemovedFieldsAndShortCircuitsWhenEmpty) {
  const std::vector<OtpTarget> targets =
      AddOtpForm(/*fields=*/3, GURL(kTestUrl), /*listen=*/false);
  const FormGlobalId form_id = targets.front().form;

  coordinator_->UpdateListeningForForm(form_id, targets);
  ASSERT_EQ(test_api_coordinator().deliveries().size(), 3u);

  // Passing a strict subset drops the removed field's delivery while keeping
  // the remaining two fields active.
  coordinator_->UpdateListeningForForm(form_id, base::span(targets).first(2u));
  EXPECT_EQ(test_api_coordinator().deliveries().size(), 2u);
  EXPECT_TRUE(test_api_coordinator().deliveries().contains(targets[0].field));
  EXPECT_TRUE(test_api_coordinator().deliveries().contains(targets[1].field));
  EXPECT_FALSE(test_api_coordinator().deliveries().contains(targets[2].field));

  // Passing an empty span drops all deliveries for the form without calling
  // `IsContextSecure()`.
  autofill_client().reset_is_context_secure_calls();
  coordinator_->UpdateListeningForForm(form_id, {});
  EXPECT_EQ(autofill_client().is_context_secure_calls(), 0u);
  EXPECT_TRUE(test_api_coordinator().deliveries().empty());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
}

// Verifies that `StopListeningIfContextInsecure()` returns in O(1) without
// checking `IsContextSecure()` when idle, leaves active deliveries untouched
// while secure, and drops all deliveries when insecure.
TEST_F(
    OtpCoordinatorTest,
    StopListeningIfContextInsecureShortCircuitsWhenIdleAndDropsWhenInsecure) {
  autofill_client().reset_is_context_secure_calls();
  coordinator_->StopListeningIfContextInsecure();
  EXPECT_EQ(autofill_client().is_context_secure_calls(), 0u);

  AddOtpForm();
  ASSERT_EQ(sms_otp_service_->num_subscribers(), 1u);
  ASSERT_EQ(gmail_service_->num_callbacks(), 1u);

  autofill_client().reset_is_context_secure_calls();
  coordinator_->StopListeningIfContextInsecure();
  EXPECT_EQ(autofill_client().is_context_secure_calls(), 1u);
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 1u);
  EXPECT_EQ(gmail_service_->num_callbacks(), 1u);

  SetClientContextSecure(false);
  autofill_client().reset_is_context_secure_calls();
  coordinator_->StopListeningIfContextInsecure();
  EXPECT_EQ(autofill_client().is_context_secure_calls(), 1u);
  EXPECT_TRUE(test_api_coordinator().deliveries().empty());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
  EXPECT_EQ(gmail_service_->num_callbacks(), 0u);
}

// Verifies that `RenewSubscriptionsAndRetrieveAvailableTokens()` does not renew
// an expired subscription while the client context is insecure.
TEST_F(OtpCoordinatorTest,
       RenewSubscriptionsDoesNotRenewExpiredSubscriptionWhenContextInsecure) {
  const OtpTarget target = AddOtpForm().front();
  ASSERT_EQ(sms_otp_service_->num_subscribers(), 1u);

  task_environment_.FastForwardBy(base::Minutes(1) + base::Seconds(1));
  ASSERT_EQ(sms_otp_service_->num_subscribers(), 0u);

  SetClientContextSecure(false);
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      IsEmpty());
  EXPECT_EQ(sms_otp_service_->num_subscribers(), 0u);
}

// Verifies that `RenewSubscriptionsAndRetrieveAvailableTokens()` does not
// return `--mock-otp-value` while the client context is insecure.
TEST_F(OtpCoordinatorTest,
       RenewSubscriptionsDoesNotReturnMockOtpWhenContextInsecure) {
  const OtpTarget target = AddOtpForm().front();

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      one_time_tokens::switches::kMockOtpValue, "999999");
  SetClientContextSecure(false);

  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      IsEmpty());
}

// Tests that proactive triggers (immediate or deferred on tab visibility
// changes) are dropped without being logged while an actor task acts on the
// tab, while hidden-tab arrivals still fire if the user takes over first.
TEST_F(OtpCoordinatorTest, SuppressesProactiveTriggerWhileActorTaskIsActive) {
  const OtpTarget target = AddOtpForm().front();
  coordinator_->OnFocusChanged(target.frame, target.form, target.field);

  coordinator_->OnTabVisibilityChanged(false);
  SendGmailOtp("111111", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  autofill_client().set_is_actor_task_active(true);
  coordinator_->OnTabVisibilityChanged(true);

  SendGmailOtp("222222", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  EXPECT_THAT(
      coordinator_->RenewSubscriptionsAndRetrieveAvailableTokens(target),
      HasValue("222222"));
  EXPECT_THAT(frame_observer_->triggered_fields(), IsEmpty());
  histogram_tester_.ExpectTotalCount(kProactiveTriggerOutcomeHistogram, 0);

  coordinator_->OnTabVisibilityChanged(false);
  SendGmailOtp("333333", base::Time::Now());
  phish_guard_delegate_->WaitForChecks();
  autofill_client().set_is_actor_task_active(false);
  coordinator_->OnTabVisibilityChanged(true);
  EXPECT_THAT(frame_observer_->triggered_fields(), ElementsAre(target.field));
}

}  // namespace
}  // namespace autofill
