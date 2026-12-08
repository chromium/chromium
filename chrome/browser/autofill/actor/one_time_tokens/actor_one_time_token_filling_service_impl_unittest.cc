// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/actor/one_time_tokens/actor_one_time_token_filling_service_impl.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/adapters.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/autofill/actor/one_time_tokens/actor_login_context.h"
#include "chrome/browser/autofill/actor/one_time_tokens/actor_one_time_token_filling_service_metrics.h"
#include "chrome/browser/autofill/gmail_otp_backend_factory.h"
#include "chrome/browser/autofill/gmail_otp_service_factory.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_autofill_driver_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/content/browser/test_content_autofill_driver.h"
#include "components/autofill/core/browser/actor/actor_filling_observer.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_suggestion.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/one_time_tokens/core/browser/fake_gmail_otp_backend.h"
#include "components/one_time_tokens/core/browser/fake_gmail_otp_service.h"
#include "components/one_time_tokens/core/browser/gmail_otp_sender_domain_matcher.h"
#include "components/one_time_tokens/core/browser/one_time_token.h"
#include "components/one_time_tokens/core/browser/one_time_token_log_sink.h"
#include "components/one_time_tokens/core/browser/one_time_token_retrieval_error.h"
#include "components/one_time_tokens/core/browser/user_data_processing_consent_states.h"
#include "components/one_time_tokens/core/browser/util/expiring_subscription_manager.h"
#include "components/one_time_tokens/core/common/one_time_token_switches.h"
#include "components/security_state/core/security_state.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/cert/cert_status_flags.h"
#include "net/ssl/ssl_connection_status_flags.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

constexpr base::TimeDelta kSubscriptionTimeout = base::Minutes(1);

using ::one_time_tokens::OneTimeTokenRetrievalError;
using PredictedOtpType = ActorOneTimeTokenFillingService::PredictedOtpType;
using RetrievedOtp = ActorOneTimeTokenFillingService::RetrievedOtp;

using ::affiliations::AffiliatedFacets;
using ::affiliations::Facet;
using ::affiliations::FacetURI;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::FieldsAre;
using ::testing::NiceMock;
using ::testing::Pair;
using ::testing::Return;

std::string RetrieveOtpSliceHistogram(std::string_view predicted_otp_type) {
  return base::StrCat({kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
                       ".", predicted_otp_type});
}

std::string RetrieveOtpDurationHistogram(std::string_view outcome) {
  return base::StrCat({kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
                       ".Duration.", outcome});
}

class TestActorContentAutofillDriver : public TestContentAutofillDriver {
 public:
  TestActorContentAutofillDriver(content::RenderFrameHost* rfh,
                                 ContentAutofillDriverFactory* factory)
      : TestContentAutofillDriver(rfh, factory) {}
  ~TestActorContentAutofillDriver() override = default;

  MOCK_METHOD(
      base::flat_set<FieldGlobalId>,
      ApplyFormAction,
      (mojom::FormActionType action_type,
       mojom::ActionPersistence action_persistence,
       base::span<const FormFieldData> fields,
       const FillId& fill_id,
       bool supports_refill,
       const url::Origin& triggered_origin,
       (const absl::flat_hash_map<FieldGlobalId, FieldType>& field_type_map)),
      (override));
};

class TestActorChromeAutofillClient : public TestContentAutofillClient {
 public:
  explicit TestActorChromeAutofillClient(content::WebContents* web_contents)
      : TestContentAutofillClient(web_contents) {}
  ~TestActorChromeAutofillClient() override = default;

  std::unique_ptr<AutofillManager> CreateManager(
      base::PassKey<ContentAutofillDriver> pass_key,
      ContentAutofillDriver& driver) override {
    return std::make_unique<TestBrowserAutofillManager>(&driver);
  }
};

class MockJournalObserver : public ::actor::AggregatedJournal::Observer {
 public:
  explicit MockJournalObserver(::actor::AggregatedJournal& journal)
      : journal_(journal.GetSafeRef()) {
    journal.AddObserver(this);
  }
  ~MockJournalObserver() override { journal_->RemoveObserver(this); }

  MOCK_METHOD(void,
              WillAddJournalEntry,
              (const ::actor::AggregatedJournal::Entry& entry),
              (override));

 private:
  base::SafeRef<::actor::AggregatedJournal> journal_;
};

class ActorOneTimeTokenFillingServiceImplTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ActorOneTimeTokenFillingServiceImplTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    NavigateAndCommit(GURL("about:blank"));

    ON_CALL(driver(), ApplyFormAction)
        .WillByDefault([&](mojom::FormActionType action_type,
                           mojom::ActionPersistence action_persistence,
                           base::span<const FormFieldData> fields,
                           const FillId& fill_id, bool supports_refill,
                           const url::Origin& triggered_origin,
                           const absl::flat_hash_map<FieldGlobalId, FieldType>&
                               field_type_map) {
          base::flat_set<FieldGlobalId> filled_fields =
              driver().TestContentAutofillDriver::ApplyFormAction(
                  action_type, action_persistence, fields, fill_id,
                  supports_refill, triggered_origin, field_type_map);
          for (const FormFieldData& field : fields) {
            if (filled_fields.contains(field.global_id())) {
              last_filled_values_[field.global_id()] = field.value();
            }
          }
          return filled_fields;
        });

    AffiliationServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<affiliations::FakeAffiliationService>();
        }));
    GmailOtpBackendFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<one_time_tokens::FakeGmailOtpBackend>();
        }));
    GmailOtpServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<one_time_tokens::FakeGmailOtpService>();
        }));

    service_ = std::make_unique<ActorOneTimeTokenFillingServiceImpl>(
        profile(), journal_.GetSafeRef(), ::actor::TaskId(1));
  }

  void TearDown() override {
    service_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  one_time_tokens::FakeGmailOtpBackend& gmail_otp_backend() {
    return *static_cast<one_time_tokens::FakeGmailOtpBackend*>(
        GmailOtpBackendFactory::GetForProfile(profile()));
  }

  one_time_tokens::FakeGmailOtpService& gmail_otp_service() {
    return *static_cast<one_time_tokens::FakeGmailOtpService*>(
        GmailOtpServiceFactory::GetForProfile(profile()));
  }

  affiliations::FakeAffiliationService* affiliation_service() {
    return static_cast<affiliations::FakeAffiliationService*>(
        AffiliationServiceFactory::GetForProfile(profile()));
  }

  ActorOneTimeTokenFillingServiceImpl& service() { return *service_; }

  TestActorChromeAutofillClient& client() {
    return *static_cast<TestActorChromeAutofillClient*>(
        autofill_client_injector_[web_contents()]);
  }

  TestActorContentAutofillDriver& driver() {
    return CHECK_DEREF(autofill_driver_injector_[web_contents()]);
  }

  TestBrowserAutofillManager& manager() {
    return static_cast<TestBrowserAutofillManager&>(
        driver().GetAutofillManager());
  }

  void SetupSecureSslState() {
    content::NavigationEntry* entry =
        web_contents()->GetController().GetVisibleEntry();
    ASSERT_TRUE(entry);
    content::SSLStatus& ssl = entry->GetSSL();
    ssl.initialized = true;
    ssl.certificate =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
    ssl.cert_status = net::OK;
    net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_2,
                                       &ssl.connection_status);
  }

  void SetupSecureMainFrame(const GURL& url = GURL("https://example.com")) {
    NavigateAndCommit(url);
    client().set_last_committed_primary_main_frame_url(url);
    SetupSecureSslState();
  }

  FormData SeeForm(test::FormDescription form_description) {
    if (!form_description.host_frame) {
      form_description.host_frame =
          LocalFrameToken(main_rfh()->GetFrameToken().value());
    }
    if (!form_description.main_frame_origin) {
      form_description.main_frame_origin = main_rfh_origin();
    }
    FormData form = test::GetFormData(form_description);
    manager().AddSeenForm(form, test::GetHeuristicTypes(form_description),
                          test::GetServerTypes(form_description));
    return form;
  }

  const absl::flat_hash_map<FieldGlobalId, std::u16string>& last_filled_values()
      const {
    return last_filled_values_;
  }

  const url::Origin& main_rfh_origin() {
    return main_rfh()->GetLastCommittedOrigin();
  }

 private:
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  TestAutofillClientInjector<TestActorChromeAutofillClient>
      autofill_client_injector_;
  TestAutofillDriverInjector<TestActorContentAutofillDriver>
      autofill_driver_injector_;

 protected:
  ::actor::AggregatedJournal journal_;
  std::unique_ptr<ActorOneTimeTokenFillingServiceImpl> service_;
  absl::flat_hash_map<FieldGlobalId, std::u16string> last_filled_values_;
  base::HistogramTester histogram_tester_;
};

// Tests that `RetrieveOtp` returns the mock OTP immediately from the command
// line switch when `kMockOtpValue` is set.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, RetrieveOtp_MockOtpSwitchSet) {
  const std::string kMockOtp = "987654";
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      one_time_tokens::switches::kMockOtpValue, kMockOtp);

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{},
                        /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future.GetCallback());
  EXPECT_THAT(future.Get().value(), FieldsAre(kMockOtp, ""));
  EXPECT_EQ(gmail_otp_service().num_callbacks(), 0u);
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kMockOtp, 1);
  histogram_tester_.ExpectTotalCount(RetrieveOtpDurationHistogram("Error"), 0);
  histogram_tester_.ExpectTotalCount(RetrieveOtpDurationHistogram("Timeout"),
                                     0);
}

// Tests that `RetrieveOtp` returns the OTP and records
// `kSuccessCacheMatchFound` when a matching OTP is found in the cache.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, RetrieveOtp_SuccessFromCache) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  NavigateAndCommit(GURL("https://example.com"));
  const std::string kOtp = "123456";
  gmail_otp_service().ProcessCallbacks(one_time_tokens::OneTimeToken(
      one_time_tokens::OneTimeTokenType::kGmail, kOtp, base::TimeTicks::Now(),
      "sender@example.com"));

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{},
                        /*allow_psl_matching=*/false, PredictedOtpType::kEmail,
                        future.GetCallback());
  EXPECT_THAT(future.Get().value(), FieldsAre(kOtp, "sender@example.com"));
  // The sender domain check is recorded to UKM against the tab's page.
  auto entries = test_ukm_recorder.GetEntriesByName(
      ukm::builders::OneTimeTokens::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id,
            web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId());
  histogram_tester_.ExpectUniqueSample(
      "OneTimeTokens.GmailActor.SenderDomainMatchAcceptedMatchType.Cached",
      one_time_tokens::GmailOtpSenderDomainMatchType::kExact, 1);
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kSuccessCacheMatchFound, 1);
  histogram_tester_.ExpectUniqueSample(
      RetrieveOtpSliceHistogram("Email"),
      ActorOneTimeTokenFillingServiceRetrieveOtp::kSuccessCacheMatchFound, 1);
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kRetrieveOtpStarted, 1);
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kCallbackSuperseded, 0);
  histogram_tester_.ExpectTimeBucketCount(
      RetrieveOtpDurationHistogram("CacheMatch"), base::Seconds(0), 1);

  // A completed retrieval is not reported as cancelled on destruction.
  service_.reset();
  histogram_tester_.ExpectBucketCount(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kCancelled, 0);
}

// Tests that `RetrieveOtp` waits for pending backend requests to complete
// before returning a cached OTP.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_WaitsForPendingRequestsBeforeReturningCache) {
  NavigateAndCommit(GURL("https://example.com"));
  const std::string kCachedOtp = "123456";
  gmail_otp_service().ProcessCallbacks(one_time_tokens::OneTimeToken(
      one_time_tokens::OneTimeTokenType::kGmail, kCachedOtp,
      base::TimeTicks::Now(), "sender@example.com"));
  gmail_otp_service().SetHasPendingRequests(true);

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{},
                        /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future.GetCallback());

  // Cached OTP should not resolve the future immediately while requests are
  // pending.
  EXPECT_FALSE(future.IsReady());

  // Pending requests complete with no newer OTP. Cached OTP is returned.
  gmail_otp_service().SetHasPendingRequests(false);
  gmail_otp_service().ProcessCallbacks(base::unexpected(
      one_time_tokens::OneTimeTokenRetrievalError::kGmailOtpUnknown));

  EXPECT_THAT(future.Get().value(),
              FieldsAre(kCachedOtp, "sender@example.com"));
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kSuccessCacheMatchFound, 1);
}

// Tests that `RetrieveOtp` returns the OTP and records
// `kSuccessReceivedMatchFound` when a matching OTP is received from the
// subscription.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_SuccessFromSubscription) {
  NavigateAndCommit(GURL("https://example.com"));
  const std::string kOtp = "654321";

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{},
                        /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future.GetCallback());

  ASSERT_FALSE(future.IsReady());

  task_environment()->FastForwardBy(base::Seconds(5));

  gmail_otp_service().ProcessCallbacks(one_time_tokens::OneTimeToken(
      one_time_tokens::OneTimeTokenType::kGmail, kOtp, base::TimeTicks::Now(),
      "sender@example.com"));

  EXPECT_THAT(future.Get().value(), FieldsAre(kOtp, "sender@example.com"));
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kSuccessReceivedMatchFound,
      1);
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kRetrieveOtpStarted, 1);
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kCallbackSuperseded, 0);
  histogram_tester_.ExpectTimeBucketCount(
      RetrieveOtpDurationHistogram("ReceivedMatch"), base::Seconds(5), 1);
}

// Tests that `RetrieveOtp` accepts an OTP whose sender domain is only a PSL
// match for the frame origin when `allow_psl_matching` is true.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_PslMatchAllowed_ReturnsOtp) {
  NavigateAndCommit(GURL("https://login.example.com"));
  const std::string kOtp = "654321";

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/true,
                        PredictedOtpType::kUnknown, future.GetCallback());

  gmail_otp_service().ProcessCallbacks(one_time_tokens::OneTimeToken(
      one_time_tokens::OneTimeTokenType::kGmail, kOtp, base::TimeTicks::Now(),
      "sender@example.com"));

  EXPECT_THAT(future.Get().value(), FieldsAre(kOtp, "sender@example.com"));
}

// Tests that `RetrieveOtp` rejects an OTP whose sender domain is only a PSL
// match for the frame origin when `allow_psl_matching` is false.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_PslMatchNotAllowed_RejectsOtp) {
  NavigateAndCommit(GURL("https://login.example.com"));

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future.GetCallback());

  gmail_otp_service().ProcessCallbacks(one_time_tokens::OneTimeToken(
      one_time_tokens::OneTimeTokenType::kGmail, "654321",
      base::TimeTicks::Now(), "sender@example.com"));
  task_environment()->RunUntilIdle();

  EXPECT_FALSE(future.IsReady());
}

// Tests that `RetrieveOtp` logs specific Gmail error when it occurs.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_GmailErrorRecordsMetric) {
  NavigateAndCommit(GURL("https://example.com"));
  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future.GetCallback());

  task_environment()->FastForwardBy(base::Seconds(3));

  gmail_otp_service().ProcessCallbacks(
      base::unexpected(OneTimeTokenRetrievalError::kGmailOtpBackendAuthError));
  EXPECT_EQ(future.Get().error(),
            OneTimeTokenRetrievalError::kGmailOtpBackendAuthError);
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kGmailOtpBackendAuthError, 1);
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kRetrieveOtpStarted, 1);
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kCallbackSuperseded, 0);
  histogram_tester_.ExpectTimeBucketCount(RetrieveOtpDurationHistogram("Error"),
                                          base::Seconds(3), 1);
}

// Tests that `RetrieveOtp` logs `kUnknownError` when the retriever returns an
// unknown error.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_UnknownErrorRecordsMetric) {
  NavigateAndCommit(GURL("https://example.com"));
  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future.GetCallback());

  task_environment()->FastForwardBy(base::Seconds(3));

  gmail_otp_service().ProcessCallbacks(
      base::unexpected(OneTimeTokenRetrievalError::kUnknown));
  EXPECT_EQ(future.Get().error(), OneTimeTokenRetrievalError::kUnknown);
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kUnknownError, 1);
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kRetrieveOtpStarted, 1);
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kCallbackSuperseded, 0);
  histogram_tester_.ExpectTimeBucketCount(RetrieveOtpDurationHistogram("Error"),
                                          base::Seconds(3), 1);
}

// Tests that `RetrieveOtp` correctly yields a timeout error if the underlying
// subscription expires.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, RetrieveOtp_Timeout) {
  NavigateAndCommit(GURL("https://example.com"));

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kSms, future.GetCallback());
  task_environment()->FastForwardBy(kSubscriptionTimeout + base::Seconds(1));
  EXPECT_EQ(future.Get().error(),
            OneTimeTokenRetrievalError::kSubscriptionExpired);
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kRetrievalTimeout, 1);
  histogram_tester_.ExpectUniqueSample(
      RetrieveOtpSliceHistogram("Sms"),
      ActorOneTimeTokenFillingServiceRetrieveOtp::kRetrievalTimeout, 1);
  EXPECT_THAT(histogram_tester_.GetTotalCountsForPrefix(base::StrCat(
                  {kActorOneTimeTokenFillingServiceRetrieveOtpHistogram, "."})),
              testing::UnorderedElementsAre(
                  Pair(RetrieveOtpSliceHistogram("Sms"), 1),
                  Pair(RetrieveOtpDurationHistogram("Timeout"), 1)));
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kRetrieveOtpStarted, 1);
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kCallbackSuperseded, 0);
  histogram_tester_.ExpectTimeBucketCount(
      RetrieveOtpDurationHistogram("Timeout"),
      kSubscriptionTimeout + base::Seconds(1), 1);
}

// Tests that `RetrieveOtp` logs `kGmailOtpSenderDomainMismatch` when the
// retriever reports a sender-domain mismatch.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_GmailOtpSenderDomainMismatchRecordsMetric) {
  NavigateAndCommit(GURL("https://example.com"));
  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future.GetCallback());

  task_environment()->FastForwardBy(base::Seconds(3));

  gmail_otp_service().ProcessCallbacks(base::unexpected(
      OneTimeTokenRetrievalError::kGmailOtpSenderDomainMismatch));
  EXPECT_EQ(future.Get().error(),
            OneTimeTokenRetrievalError::kGmailOtpSenderDomainMismatch);
  histogram_tester_.ExpectBucketCount(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kGmailOtpSenderDomainMismatch,
      1);
  histogram_tester_.ExpectTimeBucketCount(
      RetrieveOtpDurationHistogram("SenderDomainMismatch"), base::Seconds(3),
      1);
}

// Tests that destroying the service while a retrieval is pending records
// `kCancelled`.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_ServiceDestroyedMidRetrieval_RecordsCancelled) {
  NavigateAndCommit(GURL("https://example.com"));

  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kAuthenticatorApp, base::DoNothing());
  task_environment()->FastForwardBy(base::Seconds(10));
  service_.reset();

  histogram_tester_.ExpectBucketCount(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kCancelled, 1);
  histogram_tester_.ExpectTimeBucketCount(
      RetrieveOtpDurationHistogram("Cancelled"), base::Seconds(10), 1);
  histogram_tester_.ExpectUniqueSample(
      RetrieveOtpSliceHistogram("AuthenticatorApp"),
      ActorOneTimeTokenFillingServiceRetrieveOtp::kCancelled, 1);
}

// Tests that a superseded request records nothing in its slice and that the
// newer request's outcome is recorded in the slice for its own type.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_Superseded_RecordsOnlyNewerRequestSlice) {
  NavigateAndCommit(GURL("https://example.com"));

  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kSms, base::DoNothing());
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kEmail, base::DoNothing());
  task_environment()->FastForwardBy(kSubscriptionTimeout + base::Seconds(1));

  histogram_tester_.ExpectTotalCount(RetrieveOtpSliceHistogram("Sms"), 0);
  histogram_tester_.ExpectUniqueSample(
      RetrieveOtpSliceHistogram("Email"),
      ActorOneTimeTokenFillingServiceRetrieveOtp::kRetrievalTimeout, 1);
}

// Tests that a newer call that fails early (null WebContents) is recorded in
// its own slice and doesn't change the slice of the request that is pending.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_NullWebContentsWhilePending_KeepsPendingRequestSlice) {
  NavigateAndCommit(GURL("https://example.com"));

  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kSms, base::DoNothing());
  // A null WebContents makes this call fail before it can supersede the pending
  // request.
  service().RetrieveOtp(/*web_contents=*/nullptr, main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kEmail, base::DoNothing());
  task_environment()->FastForwardBy(kSubscriptionTimeout + base::Seconds(1));

  histogram_tester_.ExpectUniqueSample(
      RetrieveOtpSliceHistogram("Email"),
      ActorOneTimeTokenFillingServiceRetrieveOtp::kNullTab, 1);
  histogram_tester_.ExpectUniqueSample(
      RetrieveOtpSliceHistogram("Sms"),
      ActorOneTimeTokenFillingServiceRetrieveOtp::kRetrievalTimeout, 1);
}

// Tests that `RetrieveOtp` fails gracefully when the WebContents is null.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, RetrieveOtp_WebContentsNull) {
  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(/*web_contents=*/nullptr, main_rfh_origin(),
                        /*trigger_field_ids=*/{},
                        /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future.GetCallback());
  EXPECT_EQ(future.Get().error(), OneTimeTokenRetrievalError::kGmailOtpUnknown);
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kNullTab, 1);
  histogram_tester_.ExpectUniqueSample(
      RetrieveOtpSliceHistogram("Unknown"),
      ActorOneTimeTokenFillingServiceRetrieveOtp::kNullTab, 1);
  histogram_tester_.ExpectTotalCount(RetrieveOtpDurationHistogram("Error"), 0);
}

// Tests that `RetrieveOtp` fails gracefully when the OTP service is null.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, RetrieveOtp_ServiceNull) {
  NavigateAndCommit(GURL("https://example.com"));
  GmailOtpServiceFactory::GetInstance()->SetTestingFactory(
      profile(), BrowserContextKeyedServiceFactory::TestingFactory());

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{},
                        /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future.GetCallback());
  EXPECT_EQ(future.Get().error(),
            OneTimeTokenRetrievalError::kGmailOtpBackendApiNotAvailable);
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kNoService, 1);
  histogram_tester_.ExpectTotalCount(RetrieveOtpDurationHistogram("Error"), 0);
}

// Tests that multiple sequential `RetrieveOtp` calls supersede previous ones,
// running previous callbacks with an empty string.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, RetrieveOtp_Superseded) {
  NavigateAndCommit(GURL("https://example.com"));

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future1;
  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future2;

  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{},
                        /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future1.GetCallback());
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{},
                        /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future2.GetCallback());

  EXPECT_EQ(future1.Get().error(),
            OneTimeTokenRetrievalError::kGmailOtpUnknown);
  histogram_tester_.ExpectTotalCount(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram, 0);
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kRetrieveOtpStarted, 2);
  histogram_tester_.ExpectBucketCount(
      kActorOtpRetrieveOtpCallbackSupersededHistogram,
      ActorOtpRetrieveOtpCallbackSuperseded::kCallbackSuperseded, 1);

  // The superseded first request records no outcome. The second request gets
  // no backend response, so it ends with a timeout once the subscription
  // expires.
  task_environment()->FastForwardBy(kSubscriptionTimeout + base::Seconds(1));
  EXPECT_EQ(future2.Get().error(),
            OneTimeTokenRetrievalError::kSubscriptionExpired);
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kRetrievalTimeout, 1);
}

// Tests that multiple sequential `RetrieveOtp` calls supersede previous ones,
// running previous callbacks with an error when the second call has a cached
// token.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_SupersededByCachedToken) {
  NavigateAndCommit(GURL("https://example.com"));
  const std::string kOtp = "123456";

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future1;
  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future2;

  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future1.GetCallback());

  gmail_otp_service().ProcessCallbacks(one_time_tokens::OneTimeToken(
      one_time_tokens::OneTimeTokenType::kGmail, kOtp, base::TimeTicks::Now(),
      "sender@example.com"));

  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future2.GetCallback());

  EXPECT_EQ(future1.Get().error(),
            OneTimeTokenRetrievalError::kGmailOtpUnknown);
  EXPECT_THAT(future2.Get().value(), FieldsAre(kOtp, "sender@example.com"));

  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceRetrieveOtpHistogram,
      ActorOneTimeTokenFillingServiceRetrieveOtp::kSuccessCacheMatchFound, 1);
}

// Tests that a pending cached token check from a previous `RetrieveOtp` call is
// cancelled and does not run the callback of a subsequent `RetrieveOtp` call.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_Superseded_OngoingCheckCancelled) {
  NavigateAndCommit(GURL("https://example.com"));

  const std::string kFirstOtp = "111111";
  const std::string kSecondOtp = "222222";

  // The first call returns a matching token in the cache.
  gmail_otp_service().ProcessCallbacks(one_time_tokens::OneTimeToken(
      one_time_tokens::OneTimeTokenType::kGmail, kFirstOtp,
      base::TimeTicks::Now(), "sender@first.com"));

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future1;
  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future2;

  // Start the first retrieve call. This will post a task to check the matching
  // token.
  service().RetrieveOtp(web_contents(),
                        url::Origin::Create(GURL("https://first.com")),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future1.GetCallback());

  // Before running the message loop, start the second retrieve call for a
  // different origin so it does not match the cached token.
  // This should cancel the ongoing check from the first call.
  service().RetrieveOtp(web_contents(),
                        url::Origin::Create(GURL("https://second.com")),
                        /*trigger_field_ids=*/{}, /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future2.GetCallback());

  // The first call should immediately be rejected as superseded.
  EXPECT_EQ(future1.Get().error(),
            OneTimeTokenRetrievalError::kGmailOtpUnknown);

  gmail_otp_service().ProcessCallbacks(one_time_tokens::OneTimeToken(
      one_time_tokens::OneTimeTokenType::kGmail, kSecondOtp,
      base::TimeTicks::Now(), "sender@second.com"));

  EXPECT_THAT(future2.Get().value(),
              FieldsAre(kSecondOtp, "sender@second.com"));
}

// Tests that `FillOtp` fails gracefully when the WebContents is null.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, FillOtp_WebContentsNull) {
  base::test::TestFuture<bool> future;
  service().FillOtp(/*web_contents=*/nullptr, {test::MakeFieldGlobalId()},
                    "123456", future.GetCallback());
  EXPECT_FALSE(future.Get());
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kNullTab, 1);
}

// Tests that `FillOtp` fails gracefully when the AutofillManager is not
// available for the given WebContents.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, FillOtp_AutofillManagerNull) {
  // Create a separate profile and WebContents that doesn't have the
  // AutofillClient injected by the test base.
  TestingProfile other_profile;
  std::unique_ptr<content::WebContents> other_web_contents =
      content::WebContentsTester::CreateTestWebContents(&other_profile,
                                                        nullptr);

  base::test::TestFuture<bool> future;
  service().FillOtp(other_web_contents.get(), {test::MakeFieldGlobalId()},
                    "123456", future.GetCallback());

  EXPECT_FALSE(future.Get());
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kNoAutofillManager, 1);
}

// Tests that `FillOtp` correctly triggers the filling operation in the
// `AutofillManager` for a given OTP value and trigger field.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, FillOtp_Success) {
  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  FieldGlobalId field_id = form.fields()[0].global_id();
  const std::string kOtp = "123456";

  base::test::TestFuture<bool> future;
  service().FillOtp(web_contents(), {field_id}, kOtp, future.GetCallback());

  // Wait for the asynchronous filling operation to complete and verify success.
  EXPECT_TRUE(future.Get());

  // Verify that the manager was instructed to fill the correct value into the
  // field.
  EXPECT_THAT(last_filled_values(),
              testing::Contains(testing::Pair(field_id, u"123456")));
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kSuccess, 1);
  histogram_tester_.ExpectUniqueTimeSample(
      "OneTimeTokens.Actor.OneTimeTokenFillingService.FillOtp.Duration.Success",
      base::TimeDelta(), 1);
  histogram_tester_.ExpectTotalCount(
      "OneTimeTokens.Actor.OneTimeTokenFillingService.FillOtp.Duration.Error",
      0);

  // A completed fill is not reported as cancelled on destruction.
  service_.reset();
  histogram_tester_.ExpectBucketCount(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kCancelled, 0);
}

// Tests that destroying the service while a fill is pending records
// `kCancelled` and not `kError`.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       FillOtp_ServiceDestroyedMidFill_RecordsCancelled) {
  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  FieldGlobalId field_id = form.fields()[0].global_id();
  // Fill no fields so that the observer keeps waiting.
  EXPECT_CALL(driver(), ApplyFormAction)
      .WillOnce(Return(base::flat_set<FieldGlobalId>()));

  base::test::TestFuture<bool> future;
  service().FillOtp(web_contents(), {field_id}, "123456", future.GetCallback());
  service_.reset();

  EXPECT_FALSE(future.Get());
  histogram_tester_.ExpectBucketCount(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kCancelled, 1);
  histogram_tester_.ExpectBucketCount(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kError, 0);
}

// Tests that a fill that times out returns false, records a timeout error,
// and reports the time until `ActorFillingObserver` gave up.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, FillOtp_Timeout) {
  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  FieldGlobalId field_id = form.fields()[0].global_id();
  // The renderer reports no filled fields, so the fill only ends on timeout.
  EXPECT_CALL(driver(), ApplyFormAction)
      .WillOnce(Return(base::flat_set<FieldGlobalId>()));

  base::test::TestFuture<bool> future;
  service().FillOtp(web_contents(), {field_id}, "123456",
                    future.GetCallback());
  task_environment()->FastForwardBy(ActorFillingObserver::GetFillingTimeout());

  EXPECT_FALSE(future.Get());
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kError, 1);
  histogram_tester_.ExpectUniqueTimeSample(
      "OneTimeTokens.Actor.OneTimeTokenFillingService.FillOtp.Duration.Error",
      ActorFillingObserver::GetFillingTimeout(), 1);
  histogram_tester_.ExpectTotalCount(
      "OneTimeTokens.Actor.OneTimeTokenFillingService.FillOtp.Duration.Success",
      0);
}

// Tests that concurrent calls to `FillOtp` are handled gracefully and the
// second call is ignored.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, FillOtp_ConcurrentCalls) {
  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  FieldGlobalId field_id = form.fields()[0].global_id();

  base::test::TestFuture<bool> future1;
  service().FillOtp(web_contents(), {field_id}, "123456",
                    future1.GetCallback());

  base::test::TestFuture<bool> future2;
  service().FillOtp(web_contents(), {field_id}, "654321",
                    future2.GetCallback());

  EXPECT_FALSE(future2.Get());
  EXPECT_TRUE(future1.Get());
  histogram_tester_.ExpectTotalCount(
      kActorOneTimeTokenFillingServiceFillOtpHistogram, 2);
  histogram_tester_.ExpectBucketCount(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kConcurrentCall, 1);
  histogram_tester_.ExpectBucketCount(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kSuccess, 1);
}

// Tests that `FillOtp` fails gracefully when the trigger field IDs list is
// empty.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, FillOtp_EmptyTriggerFields) {
  base::test::TestFuture<bool> future;
  service().FillOtp(web_contents(), /*trigger_field_ids=*/{}, "123456",
                    future.GetCallback());

  EXPECT_FALSE(future.Get());
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kEmptyTriggerFieldIds, 1);
}

// Tests that `FillOtp` fails gracefully when the trigger field is not found in
// the autofill manager's cache.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, FillOtp_FieldNotInCache) {
  base::test::TestFuture<bool> future;
  service().FillOtp(web_contents(), {test::MakeFieldGlobalId()}, "123456",
                    future.GetCallback());

  EXPECT_FALSE(future.Get());
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kFormStructureNotFound, 1);
}

// Tests that `FillOtp` succeeds by falling back to filling the trigger field
// even when the form does not contain any classified OTP fields.
TEST_F(ActorOneTimeTokenFillingServiceImplTest, FillOtp_NoOtpFieldsInForm) {
  FormData form = SeeForm({.fields = {{.server_type = NAME_FIRST}}});
  FieldGlobalId field_id = form.fields()[0].global_id();

  base::test::TestFuture<bool> future;
  service().FillOtp(web_contents(), {field_id}, "123456", future.GetCallback());

  EXPECT_TRUE(future.Get());
  histogram_tester_.ExpectUniqueSample(
      kActorOneTimeTokenFillingServiceFillOtpHistogram,
      ActorOneTimeTokenFillingServiceFillOtp::kSuccess, 1);
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest, OnPasswordFillingStarted) {
  url::Origin test_origin =
      url::Origin::Create(GURL("https://portal.example.com"));
  url::Origin login_form_origin =
      url::Origin::Create(GURL("https://login.example.com"));
  std::vector<int> target_global_frame_ids = {123, 456};

  service().OnPasswordFillingStarted(
      web_contents(), test_origin, login_form_origin,
      /*should_use_strong_matching=*/true, target_global_frame_ids);

  EXPECT_EQ(service().GetLoginContextOrigin(), test_origin);
  EXPECT_EQ(service().GetLoginContextFormOrigin(), login_form_origin);

  std::optional<ActorLoginContext> context = service().ConsumeLoginContext();
  ASSERT_TRUE(context.has_value());
  EXPECT_EQ(context->origin, test_origin);
  EXPECT_EQ(context->login_form_origin, login_form_origin);
  EXPECT_TRUE(context->should_use_strong_matching);
  EXPECT_EQ(context->navigations_per_frame.size(), 3u);
  EXPECT_FALSE(service().GetLoginContextFormOrigin().has_value());
}

// Tests that `OnPasswordFillingStarted` is a no-op when the WebContents is
// null, e.g. because the actor surface went away before filling started.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       OnPasswordFillingStarted_WebContentsNull) {
  url::Origin test_origin = url::Origin::Create(GURL("https://example.com"));
  service().OnPasswordFillingStarted(
      /*web_contents=*/nullptr, test_origin, test_origin,
      /*should_use_strong_matching=*/true, /*global_frame_ids=*/{123});

  EXPECT_FALSE(service().GetLoginContextOrigin().has_value());
  EXPECT_FALSE(service().GetLoginContextFormOrigin().has_value());
  EXPECT_FALSE(service().ConsumeLoginContext().has_value());
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest, ConsumeLoginContext) {
  url::Origin test_origin = url::Origin::Create(GURL("https://example.com"));
  service().OnPasswordFillingStarted(web_contents(), test_origin, test_origin,
                                     /*should_use_strong_matching=*/true,
                                     /*global_frame_ids=*/{123});

  EXPECT_TRUE(service().ConsumeLoginContext().has_value());
  EXPECT_FALSE(service().GetLoginContextFormOrigin().has_value());
  EXPECT_FALSE(service().ConsumeLoginContext().has_value());
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest, AbortLoginTracking) {
  url::Origin test_origin = url::Origin::Create(GURL("https://example.com"));
  service().OnPasswordFillingStarted(web_contents(), test_origin, test_origin,
                                     /*should_use_strong_matching=*/false,
                                     /*global_frame_ids=*/{});
  service().AbortLoginTracking();
  EXPECT_FALSE(service().GetLoginContextFormOrigin().has_value());
  EXPECT_FALSE(service().ConsumeLoginContext().has_value());
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_NoSecurityStateHelper) {
  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  FieldGlobalId field_id = form.fields()[0].global_id();

  EXPECT_EQ(service().ValidateFormFillingContext(web_contents(), {field_id}),
            FormFillingContextValidationResult::kInsecurePage);
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_Success) {
  NavigateAndCommit(GURL("https://example.com"));
  client().set_last_committed_primary_main_frame_url(
      GURL("https://example.com"));

  content::NavigationEntry* entry =
      web_contents()->GetController().GetVisibleEntry();
  ASSERT_TRUE(entry);
  content::SSLStatus& ssl = entry->GetSSL();
  ssl.initialized = true;
  ssl.certificate =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  ssl.cert_status = net::OK;
  // Set a valid TLS connection version (`TLS 1.2`) in `connection_status` using
  // `SSLConnectionStatusSetVersion` so `VisibleSecurityState` sets
  // `connection_info_initialized` to true.
  net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_2,
                                     &ssl.connection_status);

  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  ASSERT_FALSE(form.fields().empty());
  FieldGlobalId field_id = form.fields()[0].global_id();
  EXPECT_EQ(service().ValidateFormFillingContext(web_contents(), {field_id}),
            FormFillingContextValidationResult::kSecure);
}

// Tests that a committed HTTP page with a pending HTTPS navigation is treated
// as an insecure context.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_InsecureContextDuringPendingHttpsNavigation) {
  NavigateAndCommit(GURL("http://example.com"));
  client().set_last_committed_primary_main_frame_url(
      GURL("http://example.com"));

  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  ASSERT_FALSE(form.fields().empty());
  const FieldGlobalId field_id = form.fields()[0].global_id();

  std::unique_ptr<content::NavigationSimulator> pending_nav =
      content::NavigationSimulator::CreateBrowserInitiated(
          GURL("https://secure.example.com"), web_contents());
  pending_nav->Start();

  EXPECT_EQ(service().ValidateFormFillingContext(web_contents(), {field_id}),
            FormFillingContextValidationResult::kInsecurePage);
}

// Tests that a committed HTTPS page with a valid certificate remains a secure
// context during a pending HTTP navigation.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_SecureContextDuringPendingHttpNavigation) {
  NavigateAndCommit(GURL("https://example.com"));
  client().set_last_committed_primary_main_frame_url(
      GURL("https://example.com"));

  content::NavigationEntry* const entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_TRUE(entry);
  content::SSLStatus& ssl = entry->GetSSL();
  ssl.initialized = true;
  ssl.certificate =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  ssl.cert_status = net::OK;
  net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_2,
                                     &ssl.connection_status);

  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  ASSERT_FALSE(form.fields().empty());
  const FieldGlobalId field_id = form.fields()[0].global_id();

  std::unique_ptr<content::NavigationSimulator> pending_nav =
      content::NavigationSimulator::CreateBrowserInitiated(
          GURL("http://insecure.example.com"), web_contents());
  pending_nav->Start();

  EXPECT_EQ(service().ValidateFormFillingContext(web_contents(), {field_id}),
            FormFillingContextValidationResult::kSecure);
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_InsecureFormAction) {
  NavigateAndCommit(GURL("https://example.com"));
  client().set_last_committed_primary_main_frame_url(
      GURL("https://example.com"));

  content::NavigationEntry* entry =
      web_contents()->GetController().GetVisibleEntry();
  ASSERT_TRUE(entry);
  content::SSLStatus& ssl = entry->GetSSL();
  ssl.initialized = true;
  ssl.certificate =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  ssl.cert_status = net::OK;
  net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_2,
                                     &ssl.connection_status);

  FormData insecure_form =
      SeeForm({.fields = {{.server_type = ONE_TIME_CODE}},
               .action = "http://example.com/submit.html"});
  FieldGlobalId insecure_field_id = insecure_form.fields()[0].global_id();
  const FormFillingContextValidationResult result =
      service().ValidateFormFillingContext(web_contents(), {insecure_field_id});
  EXPECT_EQ(result,
            FormFillingContextValidationResult::kMixedContentFormAction);
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_MixedContentPage) {
  NavigateAndCommit(GURL("https://example.com"));
  client().set_last_committed_primary_main_frame_url(
      GURL("https://example.com"));

  content::NavigationEntry* entry =
      web_contents()->GetController().GetVisibleEntry();
  ASSERT_TRUE(entry);
  content::SSLStatus& ssl = entry->GetSSL();
  ssl.initialized = true;
  ssl.certificate =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  ssl.cert_status = net::OK;
  net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_2,
                                     &ssl.connection_status);

  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  FieldGlobalId field_id = form.fields()[0].global_id();

  // Simulating mixed content (`DISPLAYED_INSECURE_CONTENT`) in `content_status`
  // downgrades `SecurityLevel` and returns false.
  ssl.content_status |= content::SSLStatus::DISPLAYED_INSECURE_CONTENT;
  EXPECT_EQ(service().ValidateFormFillingContext(web_contents(), {field_id}),
            FormFillingContextValidationResult::kInsecurePage);
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_HttpPage) {
  NavigateAndCommit(GURL("http://example.com"));
  client().set_last_committed_primary_main_frame_url(
      GURL("http://example.com"));

  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  FieldGlobalId field_id = form.fields()[0].global_id();

  EXPECT_EQ(service().ValidateFormFillingContext(web_contents(), {field_id}),
            FormFillingContextValidationResult::kInsecurePage);
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_InvalidCertificate) {
  NavigateAndCommit(GURL("https://example.com"));
  client().set_last_committed_primary_main_frame_url(
      GURL("https://example.com"));

  content::NavigationEntry* entry =
      web_contents()->GetController().GetVisibleEntry();
  ASSERT_TRUE(entry);
  content::SSLStatus& ssl = entry->GetSSL();
  ssl.initialized = true;
  ssl.certificate =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "expired_cert.pem");
  // Setting `CERT_STATUS_DATE_INVALID` in `cert_status` downgrades
  // `SecurityLevel` to `DANGEROUS`.
  ssl.cert_status = net::CERT_STATUS_DATE_INVALID;
  net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_2,
                                     &ssl.connection_status);

  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  FieldGlobalId field_id = form.fields()[0].global_id();

  EXPECT_EQ(service().ValidateFormFillingContext(web_contents(), {field_id}),
            FormFillingContextValidationResult::kInsecurePage);
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_FormNotFound) {
  NavigateAndCommit(GURL("https://example.com"));
  client().set_last_committed_primary_main_frame_url(
      GURL("https://example.com"));

  content::NavigationEntry* entry =
      web_contents()->GetController().GetVisibleEntry();
  ASSERT_TRUE(entry);
  content::SSLStatus& ssl = entry->GetSSL();
  ssl.initialized = true;
  ssl.certificate =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  ssl.cert_status = net::OK;
  net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_2,
                                     &ssl.connection_status);

  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  FieldGlobalId field_id = form.fields()[0].global_id();

  // Simulate dynamic removal of the form from the DOM by notifying
  // `BrowserAutofillManager` via `OnFormsSeen` that the form was removed.
  manager().OnFormsSeen(/*updated_forms=*/{},
                        /*removed_forms=*/{form.global_id()},
                        autofill::AutofillManagerTestApi::pass_key());

  EXPECT_EQ(service().ValidateFormFillingContext(web_contents(), {field_id}),
            FormFillingContextValidationResult::kFormStructureNotFound);
}

// Tests that a direct child iframe with a same-site origin relative to the
// primary main frame is allowed for OTP form filling.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_DirectChildSameSiteIframe_Success) {
  SetupSecureMainFrame();

  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  child_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://sub.example.com"), child_rfh);

  LocalFrameToken child_token(child_rfh->GetFrameToken().value());
  url::Origin child_origin =
      url::Origin::Create(GURL("https://sub.example.com"));
  FormData form = SeeForm({
      .fields = {{.server_type = ONE_TIME_CODE,
                  .host_frame = child_token,
                  .origin = child_origin}},
      .host_frame = child_token,
      .main_frame_origin = main_rfh_origin(),
  });
  ASSERT_FALSE(form.fields().empty());
  FieldGlobalId field_id = form.fields()[0].global_id();

  EXPECT_EQ(service().ValidateFormFillingContext(web_contents(), {field_id}),
            FormFillingContextValidationResult::kSecure);
}

// Tests that a child iframe with a cross-origin (non-same-site) origin
// relative to the primary main frame is rejected.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_CrossOriginIframe_InsecureContext) {
  SetupSecureMainFrame();

  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  child_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://unrelated.com"), child_rfh);

  LocalFrameToken child_token(child_rfh->GetFrameToken().value());
  url::Origin child_origin = url::Origin::Create(GURL("https://unrelated.com"));
  FormData form = SeeForm({
      .fields = {{.server_type = ONE_TIME_CODE,
                  .host_frame = child_token,
                  .origin = child_origin}},
      .host_frame = child_token,
      .main_frame_origin = main_rfh_origin(),
  });
  ASSERT_FALSE(form.fields().empty());
  FieldGlobalId field_id = form.fields()[0].global_id();

  const FormFillingContextValidationResult result =
      service().ValidateFormFillingContext(web_contents(), {field_id});
  EXPECT_EQ(result, FormFillingContextValidationResult::kInvalidFrameOrOrigin);
}

// Tests that a nested iframe (depth >= 2) that is same-origin with the main
// frame and has no cross-origin ancestors is allowed for filling.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_NestedIframeSameOrigin_Success) {
  SetupSecureMainFrame();

  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  child_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://example.com"), child_rfh);

  content::RenderFrameHost* grandchild_rfh =
      content::RenderFrameHostTester::For(child_rfh)->AppendChild("nested");
  grandchild_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://example.com"), grandchild_rfh);

  LocalFrameToken grandchild_token(grandchild_rfh->GetFrameToken().value());
  url::Origin grandchild_origin =
      url::Origin::Create(GURL("https://example.com"));
  FormData form = SeeForm({
      .fields = {{.server_type = ONE_TIME_CODE,
                  .host_frame = grandchild_token,
                  .origin = grandchild_origin}},
      .host_frame = grandchild_token,
      .main_frame_origin = main_rfh_origin(),
  });
  ASSERT_FALSE(form.fields().empty());
  FieldGlobalId field_id = form.fields()[0].global_id();

  EXPECT_EQ(service().ValidateFormFillingContext(web_contents(), {field_id}),
            FormFillingContextValidationResult::kSecure);
}

// Tests that a nested iframe (depth >= 2) that has a cross-origin ancestor is
// rejected as an insecure context even if same-origin with the main frame.
TEST_F(
    ActorOneTimeTokenFillingServiceImplTest,
    ValidateFormFillingContext_NestedIframeWithCrossOriginAncestor_InsecureContext) {
  SetupSecureMainFrame();

  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  child_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://sub.example.com"), child_rfh);

  content::RenderFrameHost* grandchild_rfh =
      content::RenderFrameHostTester::For(child_rfh)->AppendChild("nested");
  grandchild_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://example.com"), grandchild_rfh);

  LocalFrameToken grandchild_token(grandchild_rfh->GetFrameToken().value());
  url::Origin grandchild_origin =
      url::Origin::Create(GURL("https://example.com"));
  FormData form = SeeForm({
      .fields = {{.server_type = ONE_TIME_CODE,
                  .host_frame = grandchild_token,
                  .origin = grandchild_origin}},
      .host_frame = grandchild_token,
      .main_frame_origin = main_rfh_origin(),
  });
  ASSERT_FALSE(form.fields().empty());
  FieldGlobalId field_id = form.fields()[0].global_id();

  const FormFillingContextValidationResult result =
      service().ValidateFormFillingContext(web_contents(), {field_id});
  EXPECT_EQ(result, FormFillingContextValidationResult::kInvalidFrameOrOrigin);
}

// Tests that a multi-field OTP form containing fields with differing origins
// is rejected as an insecure context.
TEST_F(
    ActorOneTimeTokenFillingServiceImplTest,
    ValidateFormFillingContext_MultiFieldFormDifferentOrigins_InsecureContext) {
  SetupSecureMainFrame();

  FormData form = SeeForm({
      .fields = {{.server_type = ONE_TIME_CODE,
                  .origin = url::Origin::Create(GURL("https://example.com"))},
                 {.server_type = ONE_TIME_CODE,
                  .origin = url::Origin::Create(GURL("https://attacker.com"))}},
  });
  ASSERT_FALSE(form.fields().empty());
  FieldGlobalId trigger_field_id = form.fields()[0].global_id();

  const FormFillingContextValidationResult result =
      service().ValidateFormFillingContext(web_contents(), {trigger_field_id});
  EXPECT_EQ(result,
            FormFillingContextValidationResult::kOtpFieldsFromDifferentOrigins);
}

// Tests that a sandboxed iframe with an opaque origin is rejected as an
// insecure context.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_SandboxedOpaqueIframe_InsecureContext) {
  SetupSecureMainFrame();

  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  child_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("data:text/html,<html></html>"), child_rfh);

  LocalFrameToken child_token(child_rfh->GetFrameToken().value());
  url::Origin child_origin = child_rfh->GetLastCommittedOrigin();
  FormData form = SeeForm({
      .fields = {{.server_type = ONE_TIME_CODE,
                  .host_frame = child_token,
                  .origin = child_origin}},
      .host_frame = child_token,
      .main_frame_origin = main_rfh_origin(),
  });
  ASSERT_FALSE(form.fields().empty());
  FieldGlobalId field_id = form.fields()[0].global_id();

  const FormFillingContextValidationResult result =
      service().ValidateFormFillingContext(web_contents(), {field_id});
  EXPECT_EQ(result, FormFillingContextValidationResult::kInvalidFrameOrOrigin);
}

// Tests that if a trigger field belongs to a frame that is not found,
// `ValidateFormFillingContext` returns `kFrameNotFound`.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_FrameNotFound) {
  SetupSecureMainFrame();

  FormData form = SeeForm({.fields = {{.server_type = ONE_TIME_CODE}}});
  ASSERT_FALSE(form.fields().empty());
  FieldGlobalId valid_field_id = form.fields()[0].global_id();
  FieldGlobalId non_existent_frame_field_id(
      LocalFrameToken(base::UnguessableToken::Create()),
      form.fields()[0].renderer_id());

  EXPECT_EQ(service().ValidateFormFillingContext(
                web_contents(), {valid_field_id, non_existent_frame_field_id}),
            FormFillingContextValidationResult::kFrameNotFound);
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_NullWebContents) {
  EXPECT_EQ(service().ValidateFormFillingContext(/*web_contents=*/nullptr,
                                                 {test::MakeFieldGlobalId()}),
            FormFillingContextValidationResult::kTabNotAvailable);
}

// Tests that validating form filling context with empty trigger field IDs
// returns `kEmptyTriggerFieldIds`.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ValidateFormFillingContext_EmptyTriggerFieldIds) {
  SetupSecureMainFrame();
  EXPECT_EQ(service().ValidateFormFillingContext(web_contents(), {}),
            FormFillingContextValidationResult::kEmptyTriggerFieldIds);
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       RetrieveOtp_OpaqueFrameOrigin_NoMatch) {
  NavigateAndCommit(GURL("data:text/html,<html></html>"));
  ASSERT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());

  EXPECT_EQ(gmail_otp_service().num_callbacks(), 0u);

  base::test::TestFuture<
      base::expected<RetrievedOtp, OneTimeTokenRetrievalError>>
      future;
  service().RetrieveOtp(web_contents(), main_rfh_origin(),
                        /*trigger_field_ids=*/{},
                        /*allow_psl_matching=*/false,
                        PredictedOtpType::kUnknown, future.GetCallback());

  EXPECT_EQ(future.Get(),
            base::unexpected(OneTimeTokenRetrievalError::kGmailOtpUnknown));
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       FetchUserDataProcessingConsent) {
  one_time_tokens::UserDataProcessingConsentStates expected_states{
      .comms_apps = one_time_tokens::ConsentState::kEnabled,
      .google_apps = one_time_tokens::ConsentState::kDisabled};
  gmail_otp_backend().SetUserDataProcessingConsent(expected_states);

  base::test::TestFuture<
      std::optional<one_time_tokens::UserDataProcessingConsentStates>>
      future;
  service().FetchUserDataProcessingConsent(future.GetCallback());
  EXPECT_EQ(future.Get(), expected_states);
}

TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       FetchUserDataProcessingConsent_NullBackend) {
  GmailOtpBackendFactory::GetInstance()->SetTestingFactory(
      profile(), BrowserContextKeyedServiceFactory::TestingFactory());

  base::test::TestFuture<
      std::optional<one_time_tokens::UserDataProcessingConsentStates>>
      future;
  service().FetchUserDataProcessingConsent(future.GetCallback());
  EXPECT_EQ(future.Get(), std::nullopt);
}

// Tests that log messages emitted to the log sink of the `GmailOtpBackend` are
// forwarded to the journal.
TEST_F(ActorOneTimeTokenFillingServiceImplTest,
       ForwardsGmailOtpBackendLogsToJournal) {
  MockJournalObserver observer(journal_);
  EXPECT_CALL(
      observer,
      WillAddJournalEntry(testing::Field(
          &::actor::AggregatedJournal::Entry::data,
          testing::Pointee(testing::AllOf(
              testing::Field(&::actor::mojom::JournalEntry::event,
                             "ActorOneTimeTokenFillingServiceImpl::"
                             "OneTimeTokenServiceLog"),
              testing::Field(
                  &::actor::mojom::JournalEntry::details,
                  testing::Contains(testing::Pointee(testing::AllOf(
                      testing::Field(&::actor::mojom::JournalDetails::key,
                                     "message"),
                      testing::Field(&::actor::mojom::JournalDetails::value,
                                     "test log message"))))))))));

  LOG_OTT(gmail_otp_service().GetLogSink()) << "test log message";
}

}  // namespace
}  // namespace autofill
