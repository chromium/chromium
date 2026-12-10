// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/one_time_token/attempt_otp_filling_tool.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/one_time_token/attempt_otp_filling_tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/autofill/actor/one_time_tokens/actor_login_context.h"
#include "chrome/browser/autofill/actor/one_time_tokens/actor_one_time_token_filling_service.h"
#include "chrome/browser/autofill/gmail_otp_backend_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/shared_types.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/one_time_tokens/core/browser/fake_gmail_otp_backend.h"
#include "components/one_time_tokens/core/browser/one_time_token.h"
#include "components/one_time_tokens/core/browser/user_data_processing_consent_states.h"
#include "components/password_manager/content/browser/content_password_manager_driver.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_cache.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_manager_interface.h"
#include "components/password_manager/core/browser/password_manager_test_utils.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"

using ::base::test::TestFuture;
using ::testing::_;

namespace actor {

namespace {

// The Journal only keeps the last 20 entries in the its buffer. If we want to
// use the journal entries for assertions, we need to observe and store them as
// they happen.
class TestJournalObserver : public AggregatedJournal::Observer {
 public:
  explicit TestJournalObserver(AggregatedJournal* journal) : journal_(journal) {
    journal->AddObserver(this);
  }

  ~TestJournalObserver() override { journal_->RemoveObserver(this); }

  void WillAddJournalEntry(const AggregatedJournal::Entry& entry) override {
    // We copy the data from the entry, because we don't own the entry.
    std::string s = base::StrCat({"Event: ", entry.data->event, ";"});

    for (const auto& details_entry : entry.data->details) {
      base::StrAppend(&s, {details_entry->key, "=", details_entry->value, ";"});
    }
    entries_.push_back(std::move(s));
  }

  const std::vector<std::string>& Entries() const { return entries_; }

 private:
  raw_ptr<AggregatedJournal> journal_;
  std::vector<std::string> entries_;
};

class AttemptOtpFillingToolBrowserTest : public ActorToolsTest {
 protected:
  void SetUpInProcessBrowserTestFixture() override {
    ActorToolsTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating([](content::BrowserContext* context) {
                  AffiliationServiceFactory::GetInstance()->SetTestingFactory(
                      context,
                      base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
                        return std::make_unique<
                            affiliations::FakeAffiliationService>();
                      }));
                }));
  }

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();

    autofill::prefs::SetAutofillGmailOtpFillingEnabled(GetProfile()->GetPrefs(),
                                                       true);

    observer_ = std::make_unique<TestJournalObserver>(
        &actor_keyed_service().GetJournal());

    ASSERT_TRUE(embedded_https_test_server().Start());
    ASSERT_TRUE(embedded_test_server()->Start());

    GetFakeGmailOtpBackend().SetUserDataProcessingConsent(
        one_time_tokens::UserDataProcessingConsentStates{
            .comms_apps = one_time_tokens::ConsentState::kEnabled,
            .google_apps = one_time_tokens::ConsentState::kEnabled});
  }

  void TearDownOnMainThread() override {
    observer_.reset();

    ActorToolsTest::TearDownOnMainThread();
  }

  const std::vector<std::string>& JournalEntries() const {
    return observer_->Entries();
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    GmailOtpBackendFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<one_time_tokens::FakeGmailOtpBackend>();
        }));
  }

  // Waits for the background page analysis (AnnotatedPageContent) to be
  // completed and indexed for the current tab. This is required before
  // attempting to resolve PageTargets to stable identifiers like
  // FieldGlobalIds, ensuring the tool acts on a fully analyzed state.
  void WaitForTabObservation() {
    ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
    content::WaitForCopyableViewInWebContents(web_contents());
    TestFuture<ActorKeyedService::TabObservationResult> tab_observation_future;
    actor_keyed_service().RequestActorSurfaceObservation(
        ActorSurfaceHandle::From(active_tab()->GetHandle()), actor_task().id(),
        std::nullopt, tab_observation_future.GetCallback());
    const ActorKeyedService::TabObservationResult& result =
        tab_observation_future.Get();
    std::optional<std::string> error_message =
        ActorKeyedService::ExtractErrorMessageIfFailed(result);
    ASSERT_FALSE(error_message)
        << "Waiting for tab observation failed: " << *error_message;
    ASSERT_TRUE(result.value());
  }

 protected:
  one_time_tokens::FakeGmailOtpBackend& GetFakeGmailOtpBackend() {
    auto* fake_backend = static_cast<one_time_tokens::FakeGmailOtpBackend*>(
        GmailOtpBackendFactory::GetForProfile(GetProfile()));
    CHECK(fake_backend);
    return *fake_backend;
  }

  affiliations::FakeAffiliationService* fake_affiliation_service() {
    return static_cast<affiliations::FakeAffiliationService*>(
        AffiliationServiceFactory::GetForProfile(GetProfile()));
  }

  void SetExpectedOtp(std::optional<std::string> otp,
                      std::string sender = "sender@example.com") {
    if (otp) {
      GetFakeGmailOtpBackend().ProcessCallbacks(one_time_tokens::OneTimeToken(
          one_time_tokens::OneTimeTokenType::kGmail, *otp,
          base::TimeTicks::Now(), sender));
    } else {
      // Unlike `ProcessCallbacks()`, this also reaches the tool if Autofill
      // subscribed to the backend first.
      GetFakeGmailOtpBackend().SetErrorForNewSubscriptions(
          one_time_tokens::OneTimeTokenRetrievalError::kUnknown);
    }
  }

  // Seeds affiliation between the test server's port-specific origin for a
  // given host and the standard HTTPS origin for the same host. This allows the
  // strict OTP sender matching (which expects standard HTTPS ports) to succeed
  // on custom test server ports.
  void SeedTestServerAffiliation(std::string_view host) {
    GURL test_url = embedded_https_test_server().GetURL(host, "/");
    std::string test_spec = url::Origin::Create(test_url).Serialize();
    std::string standard_spec = base::StrCat({"https://", host});
    fake_affiliation_service()->AddAffiliationGroup({
        affiliations::Facet(
            affiliations::FacetURI::FromCanonicalSpec(test_spec)),
        affiliations::Facet(
            affiliations::FacetURI::FromCanonicalSpec(standard_spec)),
    });
  }

  bool HasJournalEntryWithDetails(std::string_view event,
                                  std::string_view detail_key_value) {
    for (const std::string& entry : JournalEntries()) {
      if (entry.find(base::StrCat({"Event: ", event, ";"})) !=
              std::string::npos &&
          entry.find(detail_key_value) != std::string::npos) {
        return true;
      }
    }
    return false;
  }

 private:
  std::unique_ptr<TestJournalObserver> observer_ = nullptr;
  base::CallbackListSubscription create_services_subscription_;
};

// Gets the DOM node in an iframe.
std::optional<DomNode> GetDomNodeInIframe(content::RenderFrameHost& main_rfh,
                                          content::RenderFrameHost& iframe_rfh,
                                          std::string_view iframe_selector,
                                          std::string_view query_selector) {
  // In main frame tests, `optimization_guide::DocumentIdentifierUserData` is
  // pre-populated by the page load or preceding tool requests. In iframe tests,
  // the iframe navigation (`content::NavigateIframeToURL`) creates a brand new
  // document that lacks the user data until it is requested. Therefore, using
  // `GetOrCreateForCurrentDocument` instead of `GetDocumentIdentifier`
  // guarantees existence and avoids `std::nullopt`.
  std::string document_identifier =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(&iframe_rfh)
              ->serialized_token();

  std::optional<int> node_id =
      iframe_rfh.IsCrossProcessSubframe()
          ? GetDOMNodeId(iframe_rfh, query_selector)
          : content::GetDOMNodeIdFromLocalSubframe(main_rfh, iframe_selector,
                                                   query_selector);
  if (!node_id.has_value()) {
    return std::nullopt;
  }

  return DomNode{.node_id = *node_id,
                 .document_identifier = std::move(document_identifier)};
}

IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ToolGetsCreatedWithOneFieldAndTaskReturnsOk) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());
  SeedTestServerAffiliation("example.com");
  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));
  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true, AttemptOtpFillingToolRequest::OtpType::kEmail);
  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(url),
                                url::Origin::Create(url),
                                /*should_use_strong_matching=*/true, {});
  SetExpectedOtp("1234");

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectOkResult(result);
  EXPECT_THAT(JournalEntries(),
              testing::Contains(testing::ContainsRegex(
                  "AttemptOtpFillingTool::Invoke;.*for_signin=true")));
  EXPECT_THAT(JournalEntries(),
              testing::Contains(testing::ContainsRegex(
                  "AttemptOtpFillingTool::Invoke;.*trigger_fields_count=1")));
  EXPECT_THAT(
      JournalEntries(),
      testing::Contains(testing::ContainsRegex(
          "AttemptOtpFillingTool::OnOtpRetrieved;.*otp_received=true")));

  histogram_tester.ExpectUniqueSample(
      "OneTimeTokens.Actor.AttemptOtpFilling.PredictedOtpType",
      AttemptOtpFillingToolRequest::OtpType::kEmail, 1);

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::Actor_AttemptOtpFilling::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Actor_AttemptOtpFilling::kPredictedOtpTypeName,
      static_cast<int64_t>(AttemptOtpFillingToolRequest::OtpType::kEmail));
}

IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ConsumesLoginContextOnInvoke) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());
  SeedTestServerAffiliation("example.com");
  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));
  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);
  SetExpectedOtp("1234");

  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(url),
                                url::Origin::Create(url),
                                /*should_use_strong_matching=*/true, {});

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectOkResult(result);
  EXPECT_FALSE(actor_task()
                   .GetExecutionEngine()
                   .GetActorOneTimeTokenFillingService()
                   .ConsumeLoginContext()
                   .has_value());
}

// The tool fails when OTP retrieval returns an error.
IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ToolFailsWhenOtpRetrievalReturnsError) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());
  SeedTestServerAffiliation("example.com");
  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));
  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);
  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(url),
                                url::Origin::Create(url),
                                /*should_use_strong_matching=*/true, {});
  SetExpectedOtp(std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kOtpRetrievalError);
  EXPECT_THAT(
      JournalEntries(),
      testing::Contains(testing::ContainsRegex(
          "AttemptOtpFillingTool::OnOtpRetrieved;.*otp_received=false")));
}

// The tool works when OTP retrieval is asynchronous.
IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ToolWorksWhenOtpRetrievalIsAsynchronous) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());
  SeedTestServerAffiliation("example.com");
  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));
  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);
  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(url),
                                url::Origin::Create(url),
                                /*should_use_strong_matching=*/true, {});

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&one_time_tokens::FakeGmailOtpBackend::ProcessCallbacks,
                     base::Unretained(&GetFakeGmailOtpBackend()),
                     one_time_tokens::OneTimeToken(
                         one_time_tokens::OneTimeTokenType::kGmail, "1234",
                         base::TimeTicks::Now(), "sender@example.com")),
      base::Milliseconds(100));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectOkResult(result);
  EXPECT_THAT(
      JournalEntries(),
      testing::Contains(testing::ContainsRegex(
          "AttemptOtpFillingTool::OnOtpRetrieved;.*otp_received=true")));
}

// The tool can be created with multiple fields (one per digit) and the
// task returns OK.
IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ToolGetsCreatedWithMultipleFieldsAndTaskReturnsOk) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());
  SeedTestServerAffiliation("example.com");
  ASSERT_OK_AND_ASSIGN(DomNode otp_field_1,
                       GetDomNodeOnPage(*main_frame(), "#otp_digit_1"));
  ASSERT_OK_AND_ASSIGN(DomNode otp_field_2,
                       GetDomNodeOnPage(*main_frame(), "#otp_digit_2"));
  ASSERT_OK_AND_ASSIGN(DomNode otp_field_3,
                       GetDomNodeOnPage(*main_frame(), "#otp_digit_3"));
  ASSERT_OK_AND_ASSIGN(DomNode otp_field_4,
                       GetDomNodeOnPage(*main_frame(), "#otp_digit_4"));
  std::vector<PageTarget> trigger_fields = {otp_field_1, otp_field_2,
                                            otp_field_3, otp_field_4};
  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()), trigger_fields,
          /*for_signin=*/true);
  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(url),
                                url::Origin::Create(url),
                                /*should_use_strong_matching=*/true, {});
  SetExpectedOtp("1234");

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectOkResult(result);
  EXPECT_THAT(JournalEntries(),
              testing::Contains(testing::ContainsRegex(
                  "AttemptOtpFillingTool::Invoke;.*trigger_fields_count=4")));
}

// The tool can be created with for_signin set to false.
IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ToolFailsWhenForSigninFalse) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());
  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));
  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/false);
  SeedTestServerAffiliation("example.com");
  SetExpectedOtp("1234", "sender@example.com");

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kOtpUnableToFill);
  EXPECT_THAT(JournalEntries(),
              testing::Contains(testing::ContainsRegex(
                  "AttemptOtpFillingTool::Invoke;.*for_signin=false")));
}

// The tool fails when the target tab is closed before invocation.
IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ToolFailsWhenTabIsNull) {
  // Add a new tab to the browser.
  int index = browser()->GetTabStripModel()->count();
  std::unique_ptr<content::WebContents> new_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(GetProfile()));
  browser()->GetTabStripModel()->AppendWebContents(std::move(new_contents),
                                                   /*foreground=*/true);
  tabs::TabInterface* new_tab =
      browser()->GetTabStripModel()->GetTabAtIndex(index);
  tabs::TabHandle target_tab_handle = new_tab->GetHandle();

  DomNode dummy_field = {.node_id = 1, .document_identifier = "dummy"};
  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(target_tab_handle),
          std::vector<PageTarget>{dummy_field},
          /*for_signin=*/true);

  // Close the newly added tab.
  browser()->GetTabStripModel()->CloseWebContentsAt(index,
                                                    TabCloseTypes::CLOSE_NONE);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kTabWentAway);
}

// The tool fails when the tab was not observed, resulting in a null
// observation.
IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ToolFailsWhenNoLastTabObservation) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  // Skip WaitForTabObservation() so last_observation is null.

  DomNode dummy_field = {.node_id = 1, .document_identifier = "dummy"};
  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{dummy_field},
          /*for_signin=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kOtpNoLastTabObservation);
}

// The tool fails when a trigger field is not found on the page.
IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ToolFailsWhenTriggerFieldNotFound) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  // Create a DomNode with a non-existent query selector/node_id.
  DomNode nonexistent_field = {.node_id = -1,
                               .document_identifier = "nonexistent"};
  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{nonexistent_field},
          /*for_signin=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kOtpFieldNotFound);
}

// The tool fails when targeting a field (e.g. a button) that is not associated
// with a form structure in autofill's cache.
IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ToolFailsWhenFormNotFoundForField) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  // Target the submit button instead of the OTP field.
  ASSERT_OK_AND_ASSIGN(
      DomNode submit_button,
      GetDomNodeOnPage(*main_frame(), "#single-submit-button"));
  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{submit_button},
          /*for_signin=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kFormFillingFieldNotFound);
}

// `AttemptOtpFillingTool` fails when the form filling context is insecure (e.g.
// mixed content form submission).
IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ToolFailsWhenFormFillingIsInsecure) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "document.getElementById('single-otp-form').setAttribute('action', "
      "'http://example.com/simple.html');"));
  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));
  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kOtpInsecureContext);
}

// `AttemptOtpFillingTool` fails and does not retrieve an OTP when iUDP/gUDP
// consent is disabled, even if Gmail OTP filling pref is enabled.
IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       ToolFailsWhenConsentDisabled) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());
  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));

  GetFakeGmailOtpBackend().SetUserDataProcessingConsent(
      one_time_tokens::UserDataProcessingConsentStates{
          .comms_apps = one_time_tokens::ConsentState::kDisabled,
          .google_apps = one_time_tokens::ConsentState::kEnabled});

  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kOtpGmailConsentRequired);
  // Checks the tool's journal rather than the backend's subscriber count,
  // which also includes Autofill's subscription.
  EXPECT_THAT(JournalEntries(),
              testing::Not(testing::Contains(
                  testing::HasSubstr("Calling RetrieveOtp"))));
}

// Tests verifying if the OTP filling attempt is part of an ongoing actor login
// flow. If true, the confirmation UI is skipped because the user already
// consented. Verifies exact, affiliation, PSL matching, and page navigation
// limits.

IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       IsActorLoginFlow_ExactMatch_SilentFilling) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());
  SeedTestServerAffiliation("example.com");

  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));

  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(url),
                                url::Origin::Create(url),
                                /*should_use_strong_matching=*/true, {});

  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);
  SetExpectedOtp("1234");

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_TRUE(HasJournalEntryWithDetails(
      "AttemptOtpFillingTool::OnActorLoginFlowChecked",
      "is_actor_login=true;"));
}

IN_PROC_BROWSER_TEST_F(
    AttemptOtpFillingToolBrowserTest,
    IsActorLoginFlow_MainFrameOriginMismatch_RequiresConfirmation) {
  const GURL url = embedded_https_test_server().GetURL("example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));

  // Sign-in started on mismatch.com.
  GURL login_url = GURL("https://mismatch.com");

  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(login_url),
                                url::Origin::Create(login_url),
                                /*should_use_strong_matching=*/false, {});

  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);
  SeedTestServerAffiliation("example.com");
  SetExpectedOtp("1234", "sender@example.com");

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kOtpUnableToFill);

  EXPECT_TRUE(HasJournalEntryWithDetails(
      "AttemptOtpFillingTool::OnActorLoginFlowChecked",
      "is_actor_login=false;"));
}

IN_PROC_BROWSER_TEST_F(
    AttemptOtpFillingToolBrowserTest,
    IsActorLoginFlow_MainFrameAffiliationMatch_SilentFilling) {
  const GURL url = embedded_https_test_server().GetURL("b.example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));

  // Sign-in started on example.com.
  GURL login_url = embedded_https_test_server().GetURL("example.com", "/");

  std::string login_spec = url::Origin::Create(login_url).Serialize();
  std::string page_spec = url::Origin::Create(url).Serialize();

  // Seed affiliation group containing example.com and b.example.com.
  fake_affiliation_service()->AddAffiliationGroup({
      affiliations::Facet(
          affiliations::FacetURI::FromCanonicalSpec(login_spec)),
      affiliations::Facet(affiliations::FacetURI::FromCanonicalSpec(page_spec)),
      affiliations::Facet(
          affiliations::FacetURI::FromCanonicalSpec("https://example.com")),
  });

  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(login_url),
                                url::Origin::Create(login_url),
                                /*should_use_strong_matching=*/true, {});

  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);
  SetExpectedOtp("1234");

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_TRUE(HasJournalEntryWithDetails(
      "AttemptOtpFillingTool::OnActorLoginFlowChecked",
      "is_actor_login=true;"));
}

IN_PROC_BROWSER_TEST_F(
    AttemptOtpFillingToolBrowserTest,
    IsActorLoginFlow_MainFramePslMatchStrong_RequiresConfirmation) {
  const GURL url = embedded_https_test_server().GetURL("sub1.example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));

  // Sign-in started on sub2.example.com.
  GURL login_url = GURL("https://sub2.example.com");

  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(login_url),
                                url::Origin::Create(login_url),
                                /*should_use_strong_matching=*/true, {});

  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);
  SeedTestServerAffiliation("sub1.example.com");
  SetExpectedOtp("1234", "sender@sub1.example.com");

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kOtpUnableToFill);

  EXPECT_TRUE(HasJournalEntryWithDetails(
      "AttemptOtpFillingTool::OnActorLoginFlowChecked",
      "is_actor_login=false;"));
}

IN_PROC_BROWSER_TEST_F(
    AttemptOtpFillingToolBrowserTest,
    IsActorLoginFlow_MainFramePslNavigation_RequiresConfirmation) {
  const GURL url = embedded_https_test_server().GetURL("sub1.example.com",
                                                       "/actor/otp_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));

  // Sign-in started on sub2.example.com.
  GURL login_url = GURL("https://sub2.example.com");

  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(login_url),
                                url::Origin::Create(login_url),
                                /*should_use_strong_matching=*/false, {});

  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);
  SeedTestServerAffiliation("sub1.example.com");
  SetExpectedOtp("1234", "sender@sub1.example.com");

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kOtpUnableToFill);

  EXPECT_TRUE(HasJournalEntryWithDetails(
      "AttemptOtpFillingTool::OnActorLoginFlowChecked",
      "is_actor_login=false;"));
  EXPECT_TRUE(HasJournalEntryWithDetails(
      "AttemptOtpFillingTool::OnOtpRetrieved",
      "status=Requesting to show the confirmation dialog;"));
}

IN_PROC_BROWSER_TEST_F(
    AttemptOtpFillingToolBrowserTest,
    IsActorLoginFlow_ExcessiveNavigations_RequiresConfirmation) {
  const GURL url1 = embedded_https_test_server().GetURL("example.com",
                                                        "/actor/otp_page.html");
  const GURL url2 =
      embedded_https_test_server().GetURL("example.com", "/actor/simple.html");
  const GURL url3 = embedded_https_test_server().GetURL("example.com",
                                                        "/actor/otp_page.html");

  // 1. Initial navigation.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url1));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  // 2. Start tracking login flow (tracks main frame with 0 navigations).
  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(url1),
                                url::Origin::Create(url1),
                                /*should_use_strong_matching=*/true, {});

  // 3. First navigation (count becomes 1).
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url2));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  // 4. Second navigation (count becomes 2 - limit reached).
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url3));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));

  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);
  SeedTestServerAffiliation("example.com");
  SetExpectedOtp("1234", "sender@example.com");

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kOtpUnableToFill);

  EXPECT_TRUE(HasJournalEntryWithDetails(
      "AttemptOtpFillingTool::OnActorLoginFlowChecked",
      "is_actor_login=false;"));
}

IN_PROC_BROWSER_TEST_F(
    AttemptOtpFillingToolBrowserTest,
    IsActorLoginFlow_OtpFrameOriginMismatch_RequiresConfirmation) {
  const GURL main_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/positioned_iframe.html");
  const GURL iframe_url = embedded_https_test_server().GetURL(
      "sub.example.com", "/actor/otp_page.html");

  // 1. Navigate to the main application page.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  // 2. Embed the OTP page inside an iframe on the main application page.
  ASSERT_TRUE(
      content::NavigateIframeToURL(web_contents(), "iframe", iframe_url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  // 3. Locate the OTP field directly inside the iframe.
  content::RenderFrameHost* iframe_host =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe_host);
  std::optional<DomNode> otp_field = GetDomNodeInIframe(
      *web_contents()->GetPrimaryMainFrame(), *iframe_host, "#iframe", "#otp");
  ASSERT_TRUE(otp_field.has_value());

  // 4. Start login tracking on example.com with strong matching required.
  int iframe_id = iframe_host->GetFrameTreeNodeId().value();
  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(main_url),
                                url::Origin::Create(main_url),
                                /*should_use_strong_matching=*/true,
                                {iframe_id});

  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{*otp_field},
          /*for_signin=*/true);
  SeedTestServerAffiliation("sub.example.com");
  SetExpectedOtp("1234", "sender@sub.example.com");

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kOtpUnableToFill);

  EXPECT_TRUE(HasJournalEntryWithDetails(
      "AttemptOtpFillingTool::OnActorLoginFlowChecked",
      "is_actor_login=false;"));
}

IN_PROC_BROWSER_TEST_F(AttemptOtpFillingToolBrowserTest,
                       IsActorLoginFlow_OtpFramePslMatchWeak_SilentFilling) {
  const GURL main_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/positioned_iframe.html");
  const GURL iframe_url = embedded_https_test_server().GetURL(
      "www.example.com", "/actor/otp_page.html");

  // 1. Navigate to the main application page.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  // 2. Embed the OTP page inside a same-site iframe.
  ASSERT_TRUE(
      content::NavigateIframeToURL(web_contents(), "iframe", iframe_url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  // Seed an affiliation group containing the test server's port-specific origin
  // of the iframe and the standard HTTPS origin of the sender. This allows
  // the OTP sender matching to succeed (via affiliation), while the login
  // flow check is validated purely via PSL matching (since the main frame is
  // not affiliated with the iframe).
  std::string iframe_origin_spec = url::Origin::Create(iframe_url).Serialize();
  fake_affiliation_service()->AddAffiliationGroup({
      affiliations::Facet(affiliations::FacetURI::FromPotentiallyInvalidSpec(
          iframe_origin_spec)),
      affiliations::Facet(affiliations::FacetURI::FromPotentiallyInvalidSpec(
          "https://example.com")),
  });

  // 3. Locate the OTP field inside the same-site iframe.
  content::RenderFrameHost* iframe_host =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe_host);

  std::optional<DomNode> otp_field = GetDomNodeInIframe(
      *web_contents()->GetPrimaryMainFrame(), *iframe_host, "#iframe", "#otp");
  ASSERT_TRUE(otp_field.has_value());

  // 4. Start login tracking, passing the iframe's frame ID.
  int iframe_id = iframe_host->GetFrameTreeNodeId().value();
  actor_task()
      .GetExecutionEngine()
      .GetActorOneTimeTokenFillingService()
      .OnPasswordFillingStarted(web_contents(), url::Origin::Create(main_url),
                                url::Origin::Create(main_url),
                                /*should_use_strong_matching=*/false,
                                {iframe_id});

  std::unique_ptr<ToolRequest> request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{*otp_field},
          /*for_signin=*/true);
  SetExpectedOtp("1234");

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectOkResult(result);

  EXPECT_TRUE(HasJournalEntryWithDetails(
      "AttemptOtpFillingTool::OnActorLoginFlowChecked",
      "is_actor_login=true;"));
}

// Uses a real `AttemptLoginTool` fill (instead of calling
// `OnPasswordFillingStarted` directly), so the login context is recorded by the
// real password filling code.
class AttemptOtpFillingToolEndToEndBrowserTest
    : public AttemptOtpFillingToolBrowserTest {
 protected:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    AttemptOtpFillingToolBrowserTest::SetUpBrowserContextKeyedServices(context);
    ProfilePasswordStoreFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&password_manager::BuildPasswordStore<
                                     content::BrowserContext,
                                     password_manager::TestPasswordStore>));
  }

  password_manager::TestPasswordStore& password_store() {
    auto* store = static_cast<password_manager::TestPasswordStore*>(
        ProfilePasswordStoreFactory::GetForProfile(
            GetProfile(), ServiceAccessType::IMPLICIT_ACCESS)
            .get());
    CHECK(store);
    return *store;
  }
};

// A credential with "Always allow" is filled by the real `AttemptLoginTool`
// into a same-site iframe (`login.example.com`) on `portal.example.com`. An OTP
// field in the main frame must not be filled silently.
IN_PROC_BROWSER_TEST_F(
    AttemptOtpFillingToolEndToEndBrowserTest,
    SubframeAttemptLoginStrongMatch_WeakMatchNotAllowed_MainFrameOtpRequiresConfirmation) {
  const GURL main_url = embedded_https_test_server().GetURL(
      "portal.example.com", "/actor/otp_page.html");
  const GURL login_iframe_url = embedded_https_test_server().GetURL(
      "login.example.com", "/actor/sign_in_page.html");

  // 1. Save a credential for the iframe's site with persistent ("Always
  //    allow") actor login permission.
  password_manager::PasswordForm saved_form;
  saved_form.scheme = password_manager::PasswordForm::Scheme::kHtml;
  saved_form.url = login_iframe_url;
  saved_form.signon_realm = login_iframe_url.GetWithEmptyPath().spec();
  saved_form.username_value = u"testuser";
  saved_form.password_value = password_manager::PasswordString(u"testpass");
  saved_form.actor_login_approved = true;
  password_store().AddLogin(
      password_manager::FromPasswordForm(std::move(saved_form)));

  // 2. Load the main page and embed a visible same-site login iframe.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_url));
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "const f = document.createElement('iframe'); f.id = 'iframe'; "
      "f.style = 'width: 400px; height: 400px;'; "
      "document.body.prepend(f);"));
  ASSERT_TRUE(
      content::NavigateIframeToURL(web_contents(), "iframe", login_iframe_url));
  ASSERT_NO_FATAL_FAILURE(WaitForTabObservation());

  content::RenderFrameHost* iframe_host =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe_host);

  // Wait until the password manager has parsed the iframe's login form and
  // fetched the saved credential for it.
  auto* driver =
      password_manager::ContentPasswordManagerDriver::GetForRenderFrameHost(
          iframe_host);
  ASSERT_TRUE(driver);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    for (const auto& manager : driver->GetPasswordManager()
                                   ->GetPasswordFormCache()
                                   ->GetFormManagers()) {
      if (manager->GetDriver().get() == driver &&
          manager->GetParsedObservedForm() &&
          !manager->GetBestMatches().empty()) {
        return true;
      }
    }
    return false;
  }));
  // Actor Login only fills visible login forms.
  ASSERT_EQ(true, content::EvalJs(iframe_host,
                                  "(() => { const r = document.getElementById("
                                  "'username').getBoundingClientRect(); "
                                  "return r.width > 0 && r.height > 0; })()"));

  // 3. Fill the credential with the real `AttemptLoginTool`.
  ActResultFuture login_result;
  actor_task().Act(ToRequestList(MakeAttemptLoginRequest(*active_tab())),
                   login_result.GetCallback());
  ExpectOkResult(login_result);
  EXPECT_EQ("testuser", content::EvalJs(
                            iframe_host,
                            "document.getElementById('username').value"));

  // 4. Try to fill the OTP field in the main frame.
  ASSERT_OK_AND_ASSIGN(DomNode otp_field,
                       GetDomNodeOnPage(*main_frame(), "#otp"));
  std::unique_ptr<ToolRequest> otp_request =
      std::make_unique<AttemptOtpFillingToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PageTarget>{otp_field},
          /*for_signin=*/true);
  SeedTestServerAffiliation("portal.example.com");
  SetExpectedOtp("1234", "sender@portal.example.com");

  ActResultFuture otp_result;
  actor_task().Act(ToRequestList(std::move(otp_request)),
                   otp_result.GetCallback());
  ExpectErrorResult(otp_result, mojom::ActionResultCode::kOtpUnableToFill);

  EXPECT_TRUE(HasJournalEntryWithDetails(
      "AttemptOtpFillingTool::OnActorLoginFlowChecked",
      "result=PslMatchDisallowed;is_actor_login=false;"));
  EXPECT_TRUE(HasJournalEntryWithDetails(
      "AttemptOtpFillingTool::OnOtpRetrieved",
      "status=Requesting to show the confirmation dialog;"));
  EXPECT_EQ("", content::EvalJs(web_contents(),
                                "document.getElementById('otp').value"));
}

}  // namespace
}  // namespace actor
