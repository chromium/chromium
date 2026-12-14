// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_autofill_manager_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/core/browser/crowdsourcing/autofill_crowdsourcing_manager.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_manager_waiter.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/form_cache_query_util.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_coordinator.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_field_detector.h"
#include "components/autofill/core/browser/single_field_fillers/autocomplete/mock_autocomplete_history_manager.h"
#include "components/autofill/core/browser/single_field_fillers/single_field_fill_router.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/ui/test_autofill_external_delegate.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/signatures.h"
#include "components/one_time_tokens/core/browser/fake_gmail_otp_backend.h"
#include "components/one_time_tokens/core/browser/fake_sms_otp_service.h"
#include "components/one_time_tokens/core/browser/gmail_otp_service_impl.h"
#include "components/one_time_tokens/core/browser/one_time_token.h"
#include "components/one_time_tokens/core/browser/one_time_token_backend_notification.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/switches.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"

namespace autofill {

namespace {

using ::testing::ElementsAre;

// AutofillCrowdsourcingManager that classifies every field as a ONE_TIME_CODE.
class FakeAutofillCrowdsourcingManager : public AutofillCrowdsourcingManager {
 public:
  FakeAutofillCrowdsourcingManager(AutofillClient* autofill_client,
                                   version_info::Channel channel);
  ~FakeAutofillCrowdsourcingManager() override = default;

  bool StartQueryRequest(
      const std::vector<FormData>& forms,
      std::optional<net::IsolationInfo> isolation_info,
      base::OnceCallback<void(std::optional<QueryResponse>)> callback) override;

  bool StartUploadRequest(std::vector<AutofillUploadContents> upload_contents,
                          mojom::SubmissionSource form_submission_source,
                          bool is_password_manager_upload) override;

  void set_defer_query_responses(bool defer) { defer_query_responses_ = defer; }

  bool has_pending_query_responses() const {
    return !pending_callbacks_.empty();
  }

  void RunPendingQueryResponses() {
    auto callbacks = std::exchange(pending_callbacks_, {});
    for (auto& cb : callbacks) {
      std::move(cb).Run();
    }
  }

 private:
  bool defer_query_responses_ = false;
  std::vector<base::OnceClosure> pending_callbacks_;
};

FakeAutofillCrowdsourcingManager::FakeAutofillCrowdsourcingManager(
    AutofillClient* autofill_client,
    version_info::Channel channel)
    : AutofillCrowdsourcingManager(autofill_client, channel) {}

bool FakeAutofillCrowdsourcingManager::StartQueryRequest(
    const std::vector<FormData>& forms,
    std::optional<net::IsolationInfo> isolation_info,
    base::OnceCallback<void(std::optional<QueryResponse>)> callback) {
  // Generate a response that classifies each field as a ONE_TIME_CODE field.
  std::vector<FormSignature> queried_form_signatures;
  AutofillQueryResponse response;
  for (const FormData& form : forms) {
    queried_form_signatures.push_back(CalculateFormSignature(form));
    auto* form_suggestion = response.add_form_suggestions();
    for (const FormFieldData& field : form.fields()) {
      auto* field_suggestion = form_suggestion->add_field_suggestions();
      field_suggestion->set_field_signature(
          CalculateFieldSignatureForField(field).value());
      *field_suggestion->add_predictions() =
          test::CreateFieldPrediction(ONE_TIME_CODE, /*is_override=*/false);
    }
  }

  AutofillCrowdsourcingManager::QueryResponse query_response{
      base::Base64Encode(response.SerializeAsString()),
      queried_form_signatures};
  if (defer_query_responses_) {
    pending_callbacks_.push_back(
        base::BindOnce(std::move(callback), std::move(query_response)));
  } else {
    std::move(callback).Run(std::move(query_response));
  }
  return true;
}

bool FakeAutofillCrowdsourcingManager::StartUploadRequest(
    std::vector<AutofillUploadContents> upload_contents,
    mojom::SubmissionSource form_submission_source,
    bool is_password_manager_upload) {
  // Overridden to prevent network communication from tests.
  return true;
}

class OtpTestAutofillManager : public BrowserAutofillManager {
 public:
  explicit OtpTestAutofillManager(ContentAutofillDriver* driver)
      : BrowserAutofillManager(driver) {
    test_api(*this).SetExternalDelegate(
        std::make_unique<TestAutofillExternalDelegate>(this));
  }
  ~OtpTestAutofillManager() override = default;

  [[nodiscard]] testing::AssertionResult WaitForFormsSeen(
      int min_num_awaited_calls) {
    return forms_seen_waiter_.Wait(min_num_awaited_calls);
  }

  [[nodiscard]] testing::AssertionResult WaitForSuggestionsShown(
      int min_num_awaited_calls) {
    return suggestions_shown_waiter_.Wait(min_num_awaited_calls);
  }

  TestAutofillExternalDelegate& external_delegate() {
    return *static_cast<TestAutofillExternalDelegate*>(
        test_api(*this).external_delegate());
  }

 private:
  TestAutofillManagerWaiter forms_seen_waiter_{
      *this,
      {AutofillManagerEvent::kFormsSeen}};

  TestAutofillManagerWaiter suggestions_shown_waiter_{
      *this,
      {AutofillManagerEvent::kAskForValuesToFill}};
};

class OtpTestAutofillClient : public TestContentAutofillClient {
 public:
  explicit OtpTestAutofillClient(content::WebContents* web_contents)
      : TestContentAutofillClient(web_contents) {
    set_crowdsourcing_manager(
        std::make_unique<FakeAutofillCrowdsourcingManager>(
            this, version_info::Channel::STABLE));
    set_sms_otp_service(std::make_unique<one_time_tokens::FakeSmsOtpService>());
    set_gmail_otp_backend(
        std::make_unique<one_time_tokens::FakeGmailOtpBackend>());
    set_affiliation_service(&affiliation_service_);
    set_gmail_otp_service(
        std::make_unique<one_time_tokens::GmailOtpServiceImpl>(
            GetGmailOtpBackend(), GetAffiliationService(), std::nullopt));
  }
  ~OtpTestAutofillClient() override {
    set_gmail_otp_service(nullptr);
    set_affiliation_service(nullptr);
  }

  // Prevents `PaymentMethodAccessoryControllerImpl` on Android from observing
  // `TestContentAutofillClient`'s member-owned data managers, which have
  // non-deterministic relative destruction order in `SupportsUserData` during
  // `WebContents` teardown.
  bool HasPersonalDataManager() const override { return false; }

  one_time_tokens::FakeSmsOtpService& sms_otp_service() {
    return static_cast<one_time_tokens::FakeSmsOtpService&>(
        *GetSmsOtpService());
  }

  one_time_tokens::FakeGmailOtpBackend& gmail_otp_backend() {
    return static_cast<one_time_tokens::FakeGmailOtpBackend&>(
        *GetGmailOtpBackend());
  }

  FakeAutofillCrowdsourcingManager& crowdsourcing_manager() {
    return static_cast<FakeAutofillCrowdsourcingManager&>(
        GetCrowdsourcingManager());
  }

 private:
  // `OtpTestAutofillClient` inherits from `TestContentAutofillClient` rather
  // than `ChromeAutofillClient`, so it forwards `WebContentsObserver` events
  // directly.
  class WebContentsEventObserver final : public content::WebContentsObserver {
   public:
    explicit WebContentsEventObserver(OtpTestAutofillClient* client)
        : content::WebContentsObserver(client->web_contents()),
          client_(*client) {}
    ~WebContentsEventObserver() override = default;

    // content::WebContentsObserver:
    void DidFinishNavigation(
        content::NavigationHandle* navigation_handle) override {
      if (!navigation_handle->IsInPrimaryMainFrame() ||
          !navigation_handle->HasCommitted() ||
          navigation_handle->IsSameDocument() ||
          !navigation_handle->IsServedFromBackForwardCache()) {
        return;
      }
      if (OtpCoordinator* coordinator = client_->GetOtpCoordinator()) {
        coordinator->ReconcileListeningState();
      }
    }

    void OnDocumentUsedWebOtp(
        content::RenderFrameHost* render_frame_host) override {
      if (ContentAutofillDriver* driver =
              ContentAutofillDriver::GetForRenderFrameHost(render_frame_host)) {
        driver->GetAutofillManager().OnDocumentUsedWebOtp();
      }
    }

   private:
    const raw_ref<OtpTestAutofillClient> client_;
  };

  affiliations::FakeAffiliationService affiliation_service_;
  WebContentsEventObserver web_contents_event_observer_{this};
};

}  // namespace

class OtpManagerBrowserTest : public PlatformBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override;
  void SetUpOnMainThread() override;

 protected:
  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  OtpTestAutofillManager& autofill_manager() {
    return *autofill_manager_injector_[web_contents()];
  }

  OtpTestAutofillClient& autofill_client() {
    return *autofill_client_injector_[web_contents()];
  }

  // The server communication is mocked out, so we don't need to disable it
  // in the test.
  test::AutofillBrowserTestEnvironment autofill_test_environment_{
      {.disable_server_communication = false}};

  TestAutofillClientInjector<OtpTestAutofillClient> autofill_client_injector_;
  TestAutofillManagerInjector<OtpTestAutofillManager>
      autofill_manager_injector_;
};

void OtpManagerBrowserTest::SetUpCommandLine(base::CommandLine* command_line) {
  PlatformBrowserTest::SetUpCommandLine(command_line);
  // Slower test bots (chromeos, debug, etc.) are flaky due to slower loading
  // interacting with deferred commits.
  command_line->AppendSwitch(blink::switches::kAllowPreCommitInput);
}

void OtpManagerBrowserTest::SetUpOnMainThread() {
  PlatformBrowserTest::SetUpOnMainThread();
  host_resolver()->AddRule("*", "127.0.0.1");
  embedded_https_test_server().SetSSLConfig(
      net::EmbeddedTestServer::CERT_TEST_NAMES);
  ASSERT_TRUE(embedded_https_test_server().Start());
}

// Test fixture for back-forward cache behavior with both
// `OtpManagerLegacyImpl` (`false`) and `OtpTabToFrameOrchestrator` (`true`).
class OtpManagerBackForwardCacheBrowserTest
    : public OtpManagerBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  OtpManagerBackForwardCacheBrowserTest() {
    feature_list_.InitWithFeatureStates(
        {{features::kAutofillShowGmailOtpSuggestions, false},
         {features::kAutofillOtpCoordinator, is_otp_coordinator_enabled()}});
  }

 protected:
  bool is_otp_coordinator_enabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    OtpManagerBackForwardCacheBrowserTest,
    ::testing::Bool());

// Tests that an OTP classification arriving while a top-level document is
// stored in the back-forward cache neither marks an OTP field as present for
// the newly active page nor starts an SMS OTP subscription, restores OTP
// detection and SMS subscription once the cached page is reactivated, and
// clears them again when navigating back into the back-forward cache.
IN_PROC_BROWSER_TEST_P(OtpManagerBackForwardCacheBrowserTest,
                       BackForwardCacheInactiveFrameDoesNotRegisterOtp) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP() << "BackForwardCache is disabled.";
  }

  // Defer crowdsourcing predictions so the form on `a.test` is initially parsed
  // without OTP types, and its server OTP predictions arrive only after
  // `initial_rfh` has entered BFCache.
  autofill_client().crowdsourcing_manager().set_defer_query_responses(true);

  const GURL initial_url = embedded_https_test_server().GetURL(
      "a.test", "/autofill/autofill_test_form.html");
  const GURL next_url =
      embedded_https_test_server().GetURL("b.test", "/title1.html");

  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents(), initial_url));
  content::RenderFrameHostWrapper initial_rfh(
      web_contents()->GetPrimaryMainFrame());
  OtpTestAutofillManager* initial_manager =
      autofill_manager_injector_[initial_rfh.get()];
  ASSERT_TRUE(initial_manager);
  // Wait for the initial asynchronous heuristic parse (`OnAfterFormsSeen`) to
  // populate `initial_manager`'s cache before entering BFCache. We use
  // `WaitForMatchingForm` rather than `WaitForFormsSeen(1)` because
  // `TestAutofillManagerWaiter::Wait` also blocks on pending
  // `kLoadedServerPredictions`, which is intentionally deferred above.
  ASSERT_TRUE(WaitForMatchingForm(
      initial_manager,
      base::BindRepeating([](const FormStructure&) { return true; })));
  ASSERT_TRUE(
      autofill_client().crowdsourcing_manager().has_pending_query_responses());
  ASSERT_FALSE(HasOtpForm(*initial_manager));

  OtpFieldDetector* otp_detector = autofill_client().GetOtpFieldDetector();
  ASSERT_TRUE(otp_detector);
  ASSERT_FALSE(otp_detector->IsOtpFieldPresent());
  ASSERT_EQ(autofill_client().sms_otp_service().num_subscribers(), 0u);

  // Navigate cross-site so `initial_rfh` enters the back-forward cache.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents(), next_url));
  ASSERT_FALSE(initial_rfh.IsDestroyed());
  ASSERT_EQ(initial_rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);
  ContentAutofillDriver* initial_driver =
      ContentAutofillDriver::GetForRenderFrameHost(initial_rfh.get());
  ASSERT_TRUE(initial_driver);
  EXPECT_FALSE(initial_driver->IsActive());
  EXPECT_FALSE(initial_driver->IsEmbedded());

  // Complete the in-flight server prediction while `initial_rfh` is cached.
  // `initial_manager` caches the OTP classification, but `OtpFieldDetector`
  // must ignore the inactive frame.
  autofill_client().crowdsourcing_manager().set_defer_query_responses(false);
  autofill_client().crowdsourcing_manager().RunPendingQueryResponses();
  ASSERT_TRUE(HasOtpForm(*initial_manager));

  EXPECT_FALSE(otp_detector->IsOtpFieldPresent());
  EXPECT_EQ(autofill_client().sms_otp_service().num_subscribers(), 0u);

  // Navigating back restores `initial_rfh` from BFCache to `kActive`, restoring
  // OTP presence and the SMS OTP subscription from the cached form structure.
  ASSERT_TRUE(content::HistoryGoBack(web_contents()));
  ASSERT_EQ(web_contents()->GetPrimaryMainFrame(), initial_rfh.get());
  EXPECT_TRUE(initial_driver->IsActive());
  EXPECT_TRUE(otp_detector->IsOtpFieldPresent());
  EXPECT_EQ(autofill_client().sms_otp_service().num_subscribers(), 1u);

  // Navigating forward returns `initial_rfh` to BFCache, clearing OTP presence
  // and cancelling the SMS OTP subscription.
  ASSERT_TRUE(content::HistoryGoForward(web_contents()));
  ASSERT_FALSE(initial_rfh.IsDestroyed());
  EXPECT_FALSE(initial_driver->IsActive());
  EXPECT_FALSE(otp_detector->IsOtpFieldPresent());
  EXPECT_EQ(autofill_client().sms_otp_service().num_subscribers(), 0u);
}

// Test fixture for the interaction between the WebOTP API and Autofill for
// OTPs. If the parameter is true, the WebOTP API should be invoked in the test.
class OtpManagerWithWebOtpApiBrowserTest
    : public OtpManagerBrowserTest,
      public testing::WithParamInterface<bool> {
 protected:
  bool is_webotp_api_used() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    OtpManagerWithWebOtpApiBrowserTest,
    ::testing::Bool());

// This integration test ensures that an OTP is correctly suggested by Autofill
// by default (when the WebOTP API is not used) but that an OTP does not get
// autofilled if a website calls the WebOTP API before.
IN_PROC_BROWSER_TEST_P(OtpManagerWithWebOtpApiBrowserTest,
                       SmsOtpAutofillIntegrationTest) {
  GURL url = embedded_https_test_server().GetURL("a.test",
                                                 "/autofill/sms_otp_form.html");

  // Navigate to page and wait for form to be classified
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(autofill_manager().WaitForFormsSeen(1));

  // Immediately when a form field is classified as an OTP field, a subscription
  // for SMS OTPs should be started.
  ASSERT_EQ(autofill_client().sms_otp_service().num_subscribers(), 1u);

  // Using the WebOTP API should block the Autofill OTP feature.
  if (is_webotp_api_used()) {
    // Request an OTP via the WebOTP API. The JavaScript code returns true so
    // ExecJs does not wait for the resolution of the pending Promise.
    ASSERT_TRUE(ExecJs(web_contents(),
                       R"(navigator.credentials.get({
                              otp: {transport:['sms']}
                          });
                          true;)",
                       content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                       /*world_id=*/1));
    // As the WebOTP is asynchronous, wait until the use has been propagated.
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return autofill_manager().DocumentUsedWebOtp(); }));
    // From this point on, Autofill should not suggest OTPs anymore.
  }

  // Simulate an OTP arriving.
  autofill_client().sms_otp_service().SimulateOtpArrived(
      one_time_tokens::OneTimeToken(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    "123456", base::TimeTicks::Now()));

  // Simulate click on field.
  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(web_contents());
  content::MainThreadFrameObserver(
      web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost())
      .Wait();
  content::SimulateMouseClickOrTapElementWithId(web_contents(), "otp");
  ASSERT_TRUE(autofill_manager().WaitForSuggestionsShown(1));

  // Verify expectations: The OTP should be suggested by autofill unless the
  // WebOTP API was called.
  const TestAutofillExternalDelegate& external_delegate =
      autofill_manager().external_delegate();
  const std::vector<Suggestion>& suggestions = external_delegate.suggestions();
  if (is_webotp_api_used()) {
    EXPECT_EQ(suggestions.size(), 0u);
  } else {
    ASSERT_EQ(suggestions.size(), 1u);
    EXPECT_EQ(suggestions[0].main_text.value, u"123456");
  }
}

struct OtpManagerSmsFieldValueTestConfig {
  bool show_gmail_otp_suggestions = false;
  bool otp_coordinator_enabled = false;
};

// Test fixture for SMS OTP field-value matching behavior across all three
// `OtpManager` implementations: `OtpManagerLegacyImpl`, `OtpManagerImpl`, and
// `OtpTabToFrameOrchestrator` (`OtpCoordinator`).
class OtpManagerSmsFieldValueBrowserTest
    : public OtpManagerBrowserTest,
      public testing::WithParamInterface<OtpManagerSmsFieldValueTestConfig> {
 public:
  OtpManagerSmsFieldValueBrowserTest() {
    feature_list_.InitWithFeatureStates(
        {{features::kAutofillShowGmailOtpSuggestions,
          GetParam().show_gmail_otp_suggestions},
         {features::kAutofillOtpCoordinator,
          GetParam().otp_coordinator_enabled}});
  }

 protected:
  bool is_otp_coordinator_enabled() const {
    return GetParam().otp_coordinator_enabled;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    OtpManagerSmsFieldValueBrowserTest,
    testing::Values(
        OtpManagerSmsFieldValueTestConfig{.show_gmail_otp_suggestions = false,
                                          .otp_coordinator_enabled = false},
        OtpManagerSmsFieldValueTestConfig{.show_gmail_otp_suggestions = true,
                                          .otp_coordinator_enabled = false},
        OtpManagerSmsFieldValueTestConfig{.show_gmail_otp_suggestions = false,
                                          .otp_coordinator_enabled = true}));

// Tests that SMS OTP suggestions do not depend on the trigger field's value or
// autofilled state, both end-to-end via DOM interaction and via
// `ContentAutofillDriver::renderer_events().AskForValuesToFill()`.
IN_PROC_BROWSER_TEST_P(OtpManagerSmsFieldValueBrowserTest,
                       SmsOtpSuggestionsIgnoreFieldValue) {
  const GURL url = embedded_https_test_server().GetURL(
      "a.test", "/autofill/sms_otp_form.html");
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(autofill_manager().WaitForFormsSeen(1));
  ASSERT_EQ(autofill_client().sms_otp_service().num_subscribers(), 1u);

  // Ensure the mock autocomplete fallback invokes its callback with empty
  // suggestions so negative checks are non-vacuous on both legacy and new
  // suggestion generation paths.
  ON_CALL(*static_cast<MockAutocompleteHistoryManager*>(
              autofill_client().GetAutocompleteHistoryManager()),
          OnGetSingleFieldSuggestions)
      .WillByDefault(
          [](const FormData& form, const FormStructure* form_structure,
             const FormFieldData& field, const AutofillField* autofill_field,
             const AutofillClient& client,
             SingleFieldFillRouter::OnSuggestionsReturnedCallback
                 on_suggestions_returned) {
            std::move(on_suggestions_returned).Run(field.global_id(), {});
          });

  ContentAutofillDriver* driver = ContentAutofillDriver::GetForRenderFrameHost(
      web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(driver);

  const std::vector<const FormStructure*> forms =
      test_api(autofill_manager()).form_structures();
  ASSERT_EQ(forms.size(), 1u);
  FormData form = forms[0]->ToFormData();
  ASSERT_EQ(form.fields().size(), 1u);

  // When `OtpCoordinator` is enabled, `GetOtpSuggestions()` resolves
  // synchronously even before any OTP arrives; verify no OTP suggestions are
  // returned. (`OtpManagerLegacyImpl` and `OtpManagerImpl` intentionally keep
  // the callback pending until an SMS arrives.)
  if (is_otp_coordinator_enabled()) {
    driver->renderer_events().AskForValuesToFill(
        form, form.fields()[0].renderer_id(), gfx::Rect(),
        AutofillSuggestionTriggerSource::kTextFieldValueChanged,
        /*password_request=*/std::nullopt);
    ASSERT_TRUE(autofill_manager().WaitForSuggestionsShown(1));
    const TestAutofillExternalDelegate& external_delegate =
        autofill_manager().external_delegate();
    EXPECT_TRUE(external_delegate.on_suggestions_returned_seen());
    EXPECT_EQ(external_delegate.trigger_source(),
              AutofillSuggestionTriggerSource::kTextFieldValueChanged);
    EXPECT_TRUE(external_delegate.suggestions().empty());
    EXPECT_FALSE(external_delegate.has_suggestions_available_on_field_focus());
  }

  // Set a contradicting value in the DOM so the full Blink -> AutofillAgent ->
  // Mojo -> BrowserAutofillManager pipeline exercises a non-matching field
  // value (either via the proactive trigger on desktop with `OtpCoordinator`,
  // or via an explicit click otherwise).
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "document.getElementById('otp').value = '99';"));

  autofill_client().sms_otp_service().SimulateOtpArrived(
      one_time_tokens::OneTimeToken(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    "123456", base::TimeTicks::Now()));

#if BUILDFLAG(IS_ANDROID)
  const bool expects_proactive_trigger = false;
#else
  const bool expects_proactive_trigger = is_otp_coordinator_enabled();
#endif
  const AutofillSuggestionTriggerSource expected_dom_trigger_source =
      expects_proactive_trigger
          ? AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable
          : AutofillSuggestionTriggerSource::kFormControlElementClicked;
  if (!expects_proactive_trigger) {
    content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(web_contents());
    content::MainThreadFrameObserver(
        web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost())
        .Wait();
    content::SimulateMouseClickOrTapElementWithId(web_contents(), "otp");
  }
  ASSERT_TRUE(autofill_manager().WaitForSuggestionsShown(1));
  {
    const TestAutofillExternalDelegate& external_delegate =
        autofill_manager().external_delegate();
    EXPECT_TRUE(external_delegate.on_suggestions_returned_seen());
    EXPECT_EQ(external_delegate.trigger_source(), expected_dom_trigger_source);
    EXPECT_TRUE(autofill_client().IsShowingAutofillPopup());
    const std::vector<Suggestion>& suggestions =
        external_delegate.suggestions();
    ASSERT_EQ(suggestions.size(), 1u);
    EXPECT_EQ(suggestions[0].type, SuggestionType::kOneTimePasswordEntry);
    EXPECT_EQ(suggestions[0].main_text.value, u"123456");
  }

  for (const auto& [field_value, is_autofilled] :
       std::vector<std::pair<std::u16string, bool>>{{u"", false},
                                                    {u"12", false},
                                                    {u"99", false},
                                                    {u"123456", false},
                                                    {u"123456", true},
                                                    {u"123-456", true}}) {
    SCOPED_TRACE(testing::Message()
                 << "field_value=" << base::UTF16ToUTF8(field_value)
                 << ", is_autofilled=" << is_autofilled);
    test_api(form).field(0).set_value(field_value);
    test_api(form).field(0).set_is_autofilled_according_to_renderer(
        is_autofilled);
    driver->renderer_events().AskForValuesToFill(
        form, form.fields()[0].renderer_id(), gfx::Rect(),
        AutofillSuggestionTriggerSource::kTextFieldValueChanged,
        /*password_request=*/std::nullopt);
    ASSERT_TRUE(autofill_manager().WaitForSuggestionsShown(1));

    const TestAutofillExternalDelegate& external_delegate =
        autofill_manager().external_delegate();
    EXPECT_TRUE(external_delegate.on_suggestions_returned_seen());
    EXPECT_EQ(external_delegate.trigger_source(),
              AutofillSuggestionTriggerSource::kTextFieldValueChanged);
    EXPECT_TRUE(autofill_client().IsShowingAutofillPopup());
    const std::vector<Suggestion>& suggestions =
        external_delegate.suggestions();
    ASSERT_EQ(suggestions.size(), 1u);
    EXPECT_EQ(suggestions[0].type, SuggestionType::kOneTimePasswordEntry);
    EXPECT_EQ(suggestions[0].main_text.value, u"123456");
  }
}

// Test fixture for Gmail OTP Autofill integration. If the parameter is true,
// `features::kAutofillOtpCoordinator` is enabled; otherwise `OtpManagerImpl` is
// used.
class OtpManagerGmailOtpBrowserTest : public OtpManagerBrowserTest,
                                      public testing::WithParamInterface<bool> {
 public:
  OtpManagerGmailOtpBrowserTest() {
    feature_list_.InitWithFeatureStates(
        {{features::kAutofillShowGmailOtpSuggestions, true},
         {features::kAutofillOtpCoordinator, is_otp_coordinator_enabled()}});
  }

  void SetUpOnMainThread() override {
    OtpManagerBrowserTest::SetUpOnMainThread();
    url_loader_interceptor_ =
        content::URLLoaderInterceptor::ServeFilesFromDirectoryAtOrigin(
            "chrome/test/data", GURL("https://example.test"));
    autofill_client().sms_otp_service().set_platform_supported(false);
    prefs::SetAutofillGmailOtpFillingEnabled(autofill_client().GetPrefs(),
                                             true);
  }

  void TearDownOnMainThread() override {
    url_loader_interceptor_.reset();
    OtpManagerBrowserTest::TearDownOnMainThread();
  }

 protected:
  bool is_otp_coordinator_enabled() const { return GetParam(); }

  void NavigateAndRequestGmailOtpSuggestions(std::string_view sender_address) {
    base::HistogramTester histogram_tester;
    ASSERT_TRUE(chrome_test_utils::NavigateToURL(
        web_contents(),
        GURL("https://example.test/autofill/sms_otp_form.html")));
    ASSERT_TRUE(autofill_manager().WaitForFormsSeen(1));

    autofill_client().gmail_otp_backend().ProcessCallbacks(
        one_time_tokens::OneTimeToken(one_time_tokens::OneTimeTokenType::kGmail,
                                      "123456", base::TimeTicks::Now(),
                                      std::string(sender_address)));

    // Wait for the asynchronous sender domain check to complete.
    constexpr char kAcceptedHistogram[] =
        "OneTimeTokens.GmailAutofill.SenderDomainMatchAcceptedMatchType."
        "Received";
    constexpr char kRejectedHistogram[] =
        "OneTimeTokens.GmailAutofill.SenderDomainMatchRejectionReason.Received";
    ASSERT_TRUE(base::test::RunUntil([&] {
      return !histogram_tester.GetAllSamples(kAcceptedHistogram).empty() ||
             !histogram_tester.GetAllSamples(kRejectedHistogram).empty();
    }));

    // Accepted tokens proactively trigger `AskForValuesToFill()` via
    // `RendererShouldTriggerSuggestions()`, except on Android with
    // `OtpCoordinator` where `OtpDeliveryPolicy` suppresses unfocused proactive
    // triggers (`kProactiveUnfocusedOnAndroid`). When no proactive trigger is
    // expected, click/tap `#otp` to request suggestions.
    const bool accepted =
        !histogram_tester.GetAllSamples(kAcceptedHistogram).empty();
#if BUILDFLAG(IS_ANDROID)
    const bool expects_proactive_trigger =
        accepted && !is_otp_coordinator_enabled();
#else
    const bool expects_proactive_trigger = accepted;
#endif
    if (!expects_proactive_trigger) {
      content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(web_contents());
      content::MainThreadFrameObserver(
          web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost())
          .Wait();
      content::SimulateMouseClickOrTapElementWithId(web_contents(), "otp");
    }
    ASSERT_TRUE(autofill_manager().WaitForSuggestionsShown(1));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<content::URLLoaderInterceptor> url_loader_interceptor_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    OtpManagerGmailOtpBrowserTest,
    ::testing::Bool());

// Tests that a Gmail OTP whose sender domain exactly matches the page's origin
// (e.g., `otp@example.test` on `https://example.test`) is accepted and
// suggested by Autofill.
IN_PROC_BROWSER_TEST_P(OtpManagerGmailOtpBrowserTest,
                       GmailOtpSenderDomainMatch_ExactMatch) {
  NavigateAndRequestGmailOtpSuggestions("otp@example.test");

  const std::vector<Suggestion>& suggestions =
      autofill_manager().external_delegate().suggestions();
  ASSERT_FALSE(suggestions.empty());
  EXPECT_EQ(suggestions[0].type, SuggestionType::kGmailOneTimePasswordEntry);
  EXPECT_EQ(suggestions[0].main_text.value, u"123456");
  EXPECT_THAT(suggestions[0].labels,
              ElementsAre(ElementsAre(Suggestion::Text(u"otp@example.test"))));
}

// Tests that a Gmail OTP from a sender domain matching the page's origin via
// the Public Suffix List (e.g., `otp@mail.example.test` on
// `https://example.test`) is accepted and suggested by Autofill.
IN_PROC_BROWSER_TEST_P(OtpManagerGmailOtpBrowserTest,
                       GmailOtpSenderDomainMatch_PslMatch) {
  NavigateAndRequestGmailOtpSuggestions("otp@mail.example.test");

  const std::vector<Suggestion>& suggestions =
      autofill_manager().external_delegate().suggestions();
  ASSERT_FALSE(suggestions.empty());
  EXPECT_EQ(suggestions[0].type, SuggestionType::kGmailOneTimePasswordEntry);
  EXPECT_EQ(suggestions[0].main_text.value, u"123456");
  EXPECT_THAT(
      suggestions[0].labels,
      ElementsAre(ElementsAre(Suggestion::Text(u"otp@mail.example.test"))));
}

// Tests that a Gmail OTP from an unrelated sender domain (e.g.,
// `otp@other.test` on `https://example.test`) is rejected and not suggested by
// Autofill.
IN_PROC_BROWSER_TEST_P(OtpManagerGmailOtpBrowserTest,
                       GmailOtpSenderDomainMatch_NoMatch) {
  NavigateAndRequestGmailOtpSuggestions("otp@other.test");

  const std::vector<Suggestion>& suggestions =
      autofill_manager().external_delegate().suggestions();
  EXPECT_TRUE(suggestions.empty());
}

}  // namespace autofill
