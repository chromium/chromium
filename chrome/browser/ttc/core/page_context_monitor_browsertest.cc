// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ttc/core/page_context_util.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/browser/ttc/core/ttc_core_browser_test_base.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ttc/core/ttc_page_context_monitor.h"
#include "components/actor/core/safety_list_manager.h"
#include "components/optimization_guide/content/browser/no_response_ai_page_content_agent.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_api.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "components/ttc/app/public/page_context_types.h"
#include "components/ttc/app/public/test_utils.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "pdf/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/ui_test_utils.h"
#include "ui/base/base_window.h"
#endif

namespace ttc {
namespace {

// Returns the first iframe node found in the tree rooted at `node`, or null if
// there isn't one.
const optimization_guide::proto::ContentNode* FindIframeNode(
    const optimization_guide::proto::ContentNode& node) {
  if (node.content_attributes().attribute_type() ==
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
    return &node;
  }

  for (const optimization_guide::proto::ContentNode& child :
       node.children_nodes()) {
    if (const optimization_guide::proto::ContentNode* found =
            FindIframeNode(child)) {
      return found;
    }
  }

  return nullptr;
}

const optimization_guide::proto::ContentNode* FindNodeWithDomNodeId(
    const optimization_guide::proto::ContentNode& node,
    int dom_node_id) {
  if (node.content_attributes().has_common_ancestor_dom_node_id() &&
      node.content_attributes().common_ancestor_dom_node_id() == dom_node_id) {
    return &node;
  }

  for (const optimization_guide::proto::ContentNode& child :
       node.children_nodes()) {
    if (const optimization_guide::proto::ContentNode* found =
            FindNodeWithDomNodeId(child, dom_node_id)) {
      return found;
    }
  }

  return nullptr;
}

// Returns the text of all text nodes in the tree rooted at `node`.
std::vector<std::string> CollectText(
    const optimization_guide::proto::ContentNode& node) {
  std::vector<std::string> text;
  if (node.content_attributes().has_text_data()) {
    text.push_back(node.content_attributes().text_data().text_content());
  }

  for (const optimization_guide::proto::ContentNode& child :
       node.children_nodes()) {
    std::vector<std::string> child_text = CollectText(child);
    text.insert(text.end(), std::make_move_iterator(child_text.begin()),
                std::make_move_iterator(child_text.end()));
  }

  return text;
}

bool IsIneligibleTestHost(std::string_view host) {
  return host.contains("ineligible");
}

bool HasIneligibleFrame(
    const std::vector<optimization_guide::FrameMetadata>& frame_metadata) {
  return std::ranges::any_of(frame_metadata, &IsIneligibleTestHost,
                             &optimization_guide::FrameMetadata::host);
}

constexpr optimization_guide::PageContextEligibilityAPI kTestEligibilityApi = {
    .IsPageContextEligible =
        [](const std::string& host,
           const std::string&,
           const std::vector<optimization_guide::FrameMetadata>&
               frame_metadata) {
          return !IsIneligibleTestHost(host) &&
                 !HasIneligibleFrame(frame_metadata);
        },
    .IsPageContextEligibleWithAccount =
        [](const std::string& host,
           const std::string&,
           const std::string&,
           const std::vector<optimization_guide::FrameMetadata>&
               frame_metadata) {
          return !IsIneligibleTestHost(host) &&
                 !HasIneligibleFrame(frame_metadata);
        },
    .ShouldReextractPageContext =
        [](const std::string&,
           const std::string&,
           const std::vector<std::string>&) { return false; },
    .GetMetaTagNamesAffectingEligibility =
        [](std::string_view,
           std::string_view,
           const std::vector<optimization_guide::FrameMetadata>&) {
          return optimization_guide::StringViewSpan{};
        },
    .CheckPageEligibility =
        [](const std::vector<optimization_guide::FrameUrl>& frames) {
          const bool ineligible =
              std::ranges::any_of(frames, &IsIneligibleTestHost,
                                  &optimization_guide::FrameUrl::host);
          return optimization_guide::PageEligibilityResult{
              .status = ineligible
                            ? optimization_guide::PageEligibility::kIneligible
                            : optimization_guide::PageEligibility::kEligible};
        },
};

class PageContextMonitorBrowserTest : public TtcCoreBrowserTestBase {
 public:
  PageContextMonitorBrowserTest() = default;
  ~PageContextMonitorBrowserTest() override = default;

  // TtcCoreBrowserTestBase:
  void SetUpOnMainThread() override {
    // Serves /cross-site/<host>/<path>. Must be set up before the base class
    // starts the server.
    content::SetupCrossSiteRedirector(embedded_test_server());
    TtcCoreBrowserTestBase::SetUpOnMainThread();
    // Allows tests to load content from different sites.
    host_resolver()->AddRule("*", "127.0.0.1");
  }

  void TearDownOnMainThread() override {
    if (conversation()) {
      // Release expectations after the test to avoid any uninteresting calls
      // on the mock conversation.
      testing::Mock::VerifyAndClearExpectations(conversation());
    }
    // SafetyListManager is a process-wide singleton; clear any lists a test
    // set.
    actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                    "{}");
    TtcCoreBrowserTestBase::TearDownOnMainThread();
  }

 protected:
  // Starts a session and waits for the initial notification, verifying no
  // context update or fetch starts on startup and leaving no expectations set
  // on the conversation.
  void StartSession() {
    ttc_service().StartSession();
    ASSERT_TRUE(conversation());
    EXPECT_CALL(*conversation(), SendContextUpdate(testing::_)).Times(0);
    EXPECT_TRUE(ExpectPageChange().Wait());
    ASSERT_TRUE(page_context_monitor());
    EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
    FlushMessageLoop();
    EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));
  }

  // Expects the conversation to be notified of a page change exactly once.
  // Callers wait for the notification using Wait() on the returned future.
  base::test::TestFuture<void> ExpectPageChange() {
    base::test::TestFuture<void> future;
    EXPECT_CALL(*conversation(), OnPageContextInvalidated())
        .WillOnce(base::test::InvokeFuture(future));
    return future;
  }

  // Expects the conversation to receive only a `RestrictedPageContext` update
  // with `reason` (never a `SharedPageContext`).
  base::test::TestFuture<void> ExpectRestrictedUpdate(
      PageRestrictionReason reason) {
    base::test::TestFuture<void> future;
    EXPECT_CALL(*conversation(), SendContextUpdate(RestrictedContextIs(reason)))
        .WillOnce(base::test::InvokeFuture(future));
    return future;
  }

  // Expects the conversation to receive a `SharedPageContext` matching
  // `tab_matcher` and `apc_matcher`.
  template <typename TabMatcher, typename ApcMatcher>
  base::test::TestFuture<PageContextUpdate> ExpectSharedContext(
      TabMatcher tab_matcher,
      ApcMatcher apc_matcher) {
    base::test::TestFuture<PageContextUpdate> future;
    EXPECT_CALL(*conversation(),
                SendContextUpdate(SharedContextIs(std::move(tab_matcher),
                                                  std::move(apc_matcher))))
        .WillOnce(base::test::InvokeFuture(future));
    return future;
  }

  template <typename TabMatcher>
  base::test::TestFuture<PageContextUpdate> ExpectSharedContext(
      TabMatcher tab_matcher) {
    return ExpectSharedContext(std::move(tab_matcher), testing::_);
  }

  // Triggers a user speech turn on the session controller.
  void TriggerUserSpeech() {
    SessionController* controller = ttc_service().session_controller();
    CHECK(controller);
    controller->OnSpeakerChanged(Speaker::kUser);
  }

  // Triggers a user speech turn, waits for a `SharedPageContext` matching
  // `tab_matcher` and `apc_matcher`, clears mock expectations while keeping
  // `Speaker::kUser` active, and returns the extracted `AnnotatedPageContent`.
  template <typename TabMatcher, typename ApcMatcher>
  optimization_guide::proto::AnnotatedPageContent StartSpeakingExpectingContext(
      TabMatcher tab_matcher,
      ApcMatcher apc_matcher) {
    auto sent =
        ExpectSharedContext(std::move(tab_matcher), std::move(apc_matcher));
    TriggerUserSpeech();
    const bool received = sent.Wait();
    EXPECT_TRUE(received);
    EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));
    return received ? std::move(std::get<SharedPageContext>(sent.Take()).apc)
                    : optimization_guide::proto::AnnotatedPageContent{};
  }

  template <typename TabMatcher>
  optimization_guide::proto::AnnotatedPageContent StartSpeakingExpectingContext(
      TabMatcher tab_matcher) {
    return StartSpeakingExpectingContext(std::move(tab_matcher), testing::_);
  }

  // Triggers a user speech turn, waits for a `SharedPageContext` matching
  // `tab_matcher` and `apc_matcher`, ends the user turn (`kIdle`), clears mock
  // expectations, and returns the extracted `AnnotatedPageContent`.
  template <typename TabMatcher, typename ApcMatcher>
  optimization_guide::proto::AnnotatedPageContent SpeakExpectingContext(
      TabMatcher tab_matcher,
      ApcMatcher apc_matcher) {
    optimization_guide::proto::AnnotatedPageContent apc =
        StartSpeakingExpectingContext(std::move(tab_matcher),
                                      std::move(apc_matcher));
    ttc_service().session_controller()->OnSpeakerChanged(Speaker::kIdle);
    return apc;
  }

  template <typename TabMatcher>
  optimization_guide::proto::AnnotatedPageContent SpeakExpectingContext(
      TabMatcher tab_matcher) {
    return SpeakExpectingContext(std::move(tab_matcher), testing::_);
  }

  // Triggers a user speech turn and waits for a restricted context update with
  // `reason` (never a `SharedPageContext`), then ends the user turn (`kIdle`).
  // `expect_fetch` verifies whether an APC extraction starts before the
  // restriction is delivered.
  void SpeakExpectingRestricted(PageRestrictionReason reason,
                                bool expect_fetch = false) {
    auto restricted = ExpectRestrictedUpdate(reason);
    TriggerUserSpeech();
    EXPECT_EQ(page_context_monitor()->IsFetchingForTesting(), expect_fetch);
    EXPECT_TRUE(restricted.Wait());
    EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
    FlushMessageLoop();
    ttc_service().session_controller()->OnSpeakerChanged(Speaker::kIdle);
    EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));
  }

  // Navigates the active tab to `url`, verifying that context is invalidated
  // without starting an automatic fetch or sending a context update.
  void NavigateExpectingInvalidation(const GURL& url) {
    auto navigated = ExpectPageChange();
    EXPECT_CALL(*conversation(), SendContextUpdate(testing::_)).Times(0);
    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
    EXPECT_TRUE(navigated.Wait());
    EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
    FlushMessageLoop();
    EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));
  }

  TtcPageContextMonitor* page_context_monitor() {
    auto* session_controller =
        static_cast<SessionControllerImpl*>(ttc_service().session_controller());
    return session_controller
               ? session_controller->page_context_monitor_for_testing()
               : nullptr;
  }

  // Simulates a user speech turn and verifies that no refresh is started and no
  // context update is sent.
  void SpeakExpectingNoUpdate() {
    EXPECT_CALL(*conversation(), SendContextUpdate(testing::_)).Times(0);
    TriggerUserSpeech();
    TtcPageContextMonitor* monitor = page_context_monitor();
    EXPECT_TRUE(monitor);
    if (monitor) {
      EXPECT_FALSE(monitor->IsFetchingForTesting());
    }
    FlushMessageLoop();
    ttc_service().session_controller()->OnSpeakerChanged(Speaker::kIdle);
    EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));
  }

  // Navigates to an arbitrary page but blocks it from firing the load event.
  void NavigateButBlockLoad() {
    // The test page embeds `subframe_url()` in an iframe, so holding back the
    // subframe's response keeps the page from firing its load event.
    GURL main_url = embedded_test_server()->GetURL("/iframe.html");
    GURL subframe_url = embedded_test_server()->GetURL("/title1.html");
    main_manager_ = std::make_unique<content::TestNavigationManager>(
        web_contents(), main_url);
    subframe_manager_ = std::make_unique<content::TestNavigationManager>(
        web_contents(), subframe_url);

    // Don't use NavigateToURL since it waits for the load to stop, which the
    // held back subframe prevents.
    web_contents()->GetController().LoadURL(main_url, content::Referrer(),
                                            ui::PAGE_TRANSITION_TYPED,
                                            std::string());
    ASSERT_TRUE(main_manager_->WaitForNavigationFinished());
    ASSERT_TRUE(subframe_manager_->WaitForResponse());
  }

  // Unblocks the load in the navigation started from NavigateButBlockLoad and
  // waits for load completion (`onload` and `DidStopLoading()`).
  void UnblockLoad() {
    CHECK(subframe_manager_);
    ASSERT_TRUE(subframe_manager_->WaitForNavigationFinished());
    ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
    ASSERT_TRUE(web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame());
  }

  bool IsUrlSupported(const GURL& url,
                      const actor::EnterprisePolicyChecker*
                          enterprise_policy_checker = nullptr) {
    base::test::TestFuture<std::optional<PageRestrictionReason>> restriction;
    GetPageRestrictionForUrl(url, enterprise_policy_checker,
                             restriction.GetCallback());
    return !restriction.Get().has_value();
  }

 private:
  std::unique_ptr<content::TestNavigationManager> main_manager_;
  std::unique_ptr<content::TestNavigationManager> subframe_manager_;
};

// Starting a session must asynchronously notify the conversation.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest, InitialPageChange) {
  ttc_service().StartSession();
  ASSERT_TRUE(conversation());
  EXPECT_TRUE(ExpectPageChange().Wait());
}

// Navigating the monitored page must notify the conversation that the page
// context it has is stale before the load event is fired, must not fetch
// automatically on navigation or load completion, and must deliver fresh page
// context when the user starts speaking.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest, PrimaryPageNavigated) {
  // Start from a fully loaded page. On Android the initial about:blank load
  // can still be committing when the test body starts, and its commit would
  // otherwise be reported as an additional page change below.
  const GURL initial_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), initial_url));
  StartSession();
  SpeakExpectingContext(TabContextIs(initial_url, "OK"));

  auto navigated = ExpectPageChange();
  EXPECT_CALL(*conversation(), SendContextUpdate(testing::_)).Times(0);
  NavigateButBlockLoad();
  EXPECT_TRUE(navigated.Wait());

  ASSERT_FALSE(web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  ASSERT_NO_FATAL_FAILURE(UnblockLoad());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));

  const GURL loaded_url = embedded_test_server()->GetURL("/iframe.html");
  SpeakExpectingContext(TabContextIs(loaded_url, "iframe test"));
}

// Switching the window to a different tab must notify the conversation that
// the page context it has is stale, switch observation to the newly active
// tab's WebContents, and fetch fresh page context when the user starts
// speaking.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest, ActiveTabChanged) {
  const GURL first_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), first_url));
  tabs::TabInterface* first_tab = active_tab();
  ASSERT_TRUE(first_tab);

  // Open a second, fully loaded tab and leave it active, so that activating
  // the original tab below is the only thing that can signal a page change.
  const GURL second_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(second_url));
  tabs::TabInterface* second_tab = active_tab();
  ASSERT_TRUE(second_tab);
  ASSERT_NE(second_tab, first_tab);
  ASSERT_EQ(tab_list()->GetActiveIndex(), 1);

  StartSession();
  SpeakExpectingContext(TabContextIs(second_url, "OK"));

  auto tab_changed = ExpectPageChange();
  EXPECT_CALL(*conversation(), SendContextUpdate(testing::_)).Times(0);
  tab_list()->ActivateTab(first_tab->GetHandle());
  EXPECT_TRUE(tab_changed.Wait());
  ASSERT_EQ(web_contents(), first_tab->GetContents());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));

  SpeakExpectingContext(TabContextIs(first_url, "Title Of Awesomeness"));

  // Navigating the newly active tab must also trigger a page change
  // notification.
  auto navigated = ExpectPageChange();
  NavigateButBlockLoad();
  EXPECT_TRUE(navigated.Wait());
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));

  auto switched_back = ExpectPageChange();
  EXPECT_CALL(*conversation(), SendContextUpdate(testing::_)).Times(0);
  tab_list()->ActivateTab(second_tab->GetHandle());
  EXPECT_TRUE(switched_back.Wait());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));

  SpeakExpectingContext(TabContextIs(second_url, "OK"));
}

#if !BUILDFLAG(IS_ANDROID)
// Activating a different browser window of the same profile must switch
// monitoring to the newly active window's active tab, and closing all browser
// windows of the profile must invalidate the page context.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       SwitchingBrowserWindowsAndClosingAllWindows) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_test_server()->GetURL("/simple.html")));

  StartSession();

  // Creating a new browser window activates it, which must switch monitoring to
  // the new window's active tab.
  EXPECT_CALL(*conversation(), OnPageContextInvalidated())
      .Times(testing::AtLeast(1));
  BrowserWindowInterface* second_browser = CreateBrowser(profile());
  // CreateBrowser() does not wait for the new window to be activated. This
  // returns immediately if the window is already last-active, and otherwise
  // waits for it to become so. Do not pass
  // wait_for_set_last_active_observed=true here: that disables the
  // already-active fast path and blocks on a *subsequent* activation that
  // never arrives.
  ui_test_utils::WaitForBrowserSetLastActive(second_browser);
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));

  // Navigating the active tab in the second window must notify the
  // conversation.
  EXPECT_CALL(*conversation(), OnPageContextInvalidated())
      .Times(testing::AtLeast(1));
  ASSERT_TRUE(content::NavigateToURL(
      second_browser->GetTabStripModel()->GetActiveWebContents(),
      embedded_test_server()->GetURL("/title2.html")));
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));

  // Re-activating the original window must switch monitoring back to its active
  // tab.
  auto reactivated = ExpectPageChange();
  browser()->GetWindow()->Activate();
  ui_test_utils::WaitForBrowserSetLastActive(browser());
  EXPECT_TRUE(reactivated.Wait());
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));

  // Keep an incognito browser open so closing all regular profile windows does
  // not tear down the browser process.
  Profile* test_profile = profile();
  CreateIncognitoBrowser(test_profile);

  CloseBrowserSynchronously(second_browser);
  MockConversation* conv = conversation();
  EXPECT_CALL(*conv, OnPageContextInvalidated()).Times(testing::AtLeast(1));
  CloseBrowserSynchronously(browser());
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conv));

  // Restore a browser for the test profile so fixture teardown has a valid
  // profile and browser.
  SetBrowser(CreateBrowser(test_profile));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// A session on a page whose URL is not supported (e.g. non-NTP chrome:// pages,
// data: and about: URLs) must never fetch or send the page's content or title
// to the conversation, and must resume sending context once the page navigates
// to a supported URL.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       UnsupportedUrlsAreNotFetchedOrEmitted) {
  for (const GURL& url :
       {GURL("chrome://version/"), GURL("data:text/html,<title>Data</title>"),
        GURL("about:blank")}) {
    SCOPED_TRACE(url);
    ASSERT_FALSE(IsUrlSupported(url));
    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

    // Speaking on an unsupported page must emit only `kUnsupportedScheme`
    // without starting an APC extraction.
    StartSession();
    SpeakExpectingRestricted(PageRestrictionReason::kUnsupportedScheme);

    // The user speaking again on an already-restricted page does not re-fetch
    // or resend the restricted status before navigation.
    SpeakExpectingNoUpdate();

    // Starting a new session on the same unsupported page must still emit only
    // `kUnsupportedScheme` when the user speaks.
    ttc_service().EndSession();
    StartSession();
    SpeakExpectingRestricted(PageRestrictionReason::kUnsupportedScheme);

    ttc_service().EndSession();
  }

  // Navigating from an unsupported page to a supported one during a session
  // must invalidate the context and send context when the user speaks.
  const GURL unsupported_url("chrome://version/");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), unsupported_url));
  StartSession();
  SpeakExpectingRestricted(PageRestrictionReason::kUnsupportedScheme);

  const GURL supported_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_NO_FATAL_FAILURE(NavigateExpectingInvalidation(supported_url));
  SpeakExpectingContext(TabContextIs(supported_url, "OK"));

  // Navigating back to an unsupported page (such as `about:blank`) must
  // invalidate the previous page's context and emit `kUnsupportedScheme` when
  // the user speaks.
  ASSERT_NO_FATAL_FAILURE(NavigateExpectingInvalidation(GURL("about:blank")));
  SpeakExpectingRestricted(PageRestrictionReason::kUnsupportedScheme);
}

// Page context fetched for the voice-focused tab when the user speaks must be
// sent to the conversation.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       SendsContextToConversation) {
  const GURL url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // 1) Starting a session does not send context until the user starts speaking.
  StartSession();
  SpeakExpectingContext(TabContextIs(url, "OK", "text/html"));

  // 2) Navigating the monitored page invalidates context; speaking sends fresh
  // context for the new page.
  const GURL second_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_NO_FATAL_FAILURE(NavigateExpectingInvalidation(second_url));
  SpeakExpectingContext(TabContextIs(second_url, "Title Of Awesomeness"));

  // 3) Ending the session and starting a new one fetches and delivers context
  // when the user speaks.
  ttc_service().EndSession();

  StartSession();
  SpeakExpectingContext(TabContextIs(second_url, "Title Of Awesomeness"));
}

// A session on a page for which the actor safety lists block a navigation from
// the page's URL to itself must never send the page's content or title to the
// conversation, and must resume sending context once the page navigates to an
// allowed URL.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       SafetyListBlockedUrlsAreNotFetchedOrEmitted) {
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  R"json(
    {
      "navigation_blocked": [
        { "from": "*", "to": "blocked.com" }
      ]
    }
  )json");

  // Pages the safety lists do not block send context to the conversation when
  // the user speaks.
  const GURL allowed_url =
      embedded_test_server()->GetURL("allowed.com", "/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), allowed_url));
  StartSession();
  SpeakExpectingContext(TabContextIs(allowed_url, "OK"));
  ttc_service().EndSession();

  const GURL blocked_url =
      embedded_test_server()->GetURL("blocked.com", "/simple.html");
  ASSERT_FALSE(IsUrlSupported(blocked_url));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), blocked_url));

  // Speaking on a blocked page must emit only `kSafetyPolicy`.
  StartSession();
  SpeakExpectingRestricted(PageRestrictionReason::kSafetyPolicy,
                           /*expect_fetch=*/true);

  // The user speaking again on an already-restricted page skips re-fetching and
  // does not resend `kSafetyPolicy`.
  SpeakExpectingNoUpdate();

  // Starting a new session on the same blocked page must also emit
  // `kSafetyPolicy` when the user speaks.
  ttc_service().EndSession();
  StartSession();
  SpeakExpectingRestricted(PageRestrictionReason::kSafetyPolicy,
                           /*expect_fetch=*/true);

  // Navigating from a blocked page to an allowed one during a session must
  // invalidate the context and send context when the user speaks.
  ASSERT_NO_FATAL_FAILURE(NavigateExpectingInvalidation(allowed_url));
  SpeakExpectingContext(TabContextIs(allowed_url, "OK"));

  // Navigating back to a blocked page during an active session invalidates
  // context and emits `kSafetyPolicy` when the user speaks.
  ASSERT_NO_FATAL_FAILURE(NavigateExpectingInvalidation(blocked_url));
  SpeakExpectingRestricted(PageRestrictionReason::kSafetyPolicy,
                           /*expect_fetch=*/true);
}

// A renderer crash must replace the conversation's context for the page with
// a restricted context update, since the page's content is gone.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       RendererCrashSendsRendererUnavailable) {
  const GURL url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  StartSession();
  SpeakExpectingContext(TabContextIs(url, "OK"));

  auto sent =
      ExpectRestrictedUpdate(PageRestrictionReason::kRendererUnavailable);
  content::CrashTab(web_contents());
  EXPECT_TRUE(sent.Wait());
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));

  // The user speaking on a crashed tab skips refreshing `kRendererUnavailable`.
  SpeakExpectingNoUpdate();

  // Starting a new session on an already-crashed tab emits
  // `kRendererUnavailable` when the user speaks.
  ttc_service().EndSession();
  StartSession();
  SpeakExpectingRestricted(PageRestrictionReason::kRendererUnavailable);
}

// Enterprise policy explicitly blocking URLs must prevent page context from
// being fetched or emitted to the conversation, and must resume sending
// context once the page navigates to an allowed URL.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       EnterprisePolicyBlockedUrlsAreNotFetchedOrEmitted) {
  auto mock_checker = std::make_unique<actor::MockPolicyChecker>(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked);
  actor::MockPolicyChecker* raw_checker = mock_checker.get();
  ttc_service().SetEnterprisePolicyCheckerForTesting(std::move(mock_checker));

  const GURL blocked_url =
      embedded_test_server()->GetURL("blocked.com", "/simple.html");
  const GURL allowed_url =
      embedded_test_server()->GetURL("allowed.com", "/simple.html");

  ASSERT_FALSE(IsUrlSupported(blocked_url, raw_checker));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), blocked_url));

  // Speaking on a blocked page must emit `kEnterprisePolicy` without starting
  // an APC extraction.
  StartSession();
  SpeakExpectingRestricted(PageRestrictionReason::kEnterprisePolicy);

  // The user speaking again on an enterprise-blocked page skips refreshing
  // `kEnterprisePolicy`.
  SpeakExpectingNoUpdate();

  // Starting a new session on the same blocked page must also emit
  // `kEnterprisePolicy` when the user speaks.
  ttc_service().EndSession();
  StartSession();
  SpeakExpectingRestricted(PageRestrictionReason::kEnterprisePolicy);

  // If the policy unblocks or allows the page, navigating to it invalidates
  // context and speaking sends context.
  raw_checker->set_reason(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyAllowed);
  ASSERT_TRUE(IsUrlSupported(allowed_url, raw_checker));

  ASSERT_NO_FATAL_FAILURE(NavigateExpectingInvalidation(allowed_url));
  SpeakExpectingContext(TabContextIs(allowed_url, "OK"));

  // Navigating back to a blocked page during an active session invalidates old
  // context and emits `kEnterprisePolicy` without starting an APC extraction
  // when the user speaks.
  raw_checker->set_reason(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked);
  ASSERT_FALSE(IsUrlSupported(blocked_url, raw_checker));

  ASSERT_NO_FATAL_FAILURE(NavigateExpectingInvalidation(blocked_url));
  SpeakExpectingRestricted(PageRestrictionReason::kEnterprisePolicy);
}

class PageContextMonitorEligibilityBrowserTest
    : public PageContextMonitorBrowserTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    PageContextMonitorBrowserTest::SetUpInProcessBrowserTestFixture();
    optimization_guide::PageContextEligibility::SetForTesting(
        &test_eligibility_);
  }

  void TearDownInProcessBrowserTestFixture() override {
    optimization_guide::PageContextEligibility::SetForTesting(nullptr);
    PageContextMonitorBrowserTest::TearDownInProcessBrowserTestFixture();
  }

 private:
  optimization_guide::PageContextEligibility test_eligibility_{
      &kTestEligibilityApi};
};

// Pages marked ineligible for server upload by `PageContextEligibility` must
// emit `kSafetyPolicy` when the user speaks, skip further speech refreshes
// while restricted, and resume sending context on eligible pages.
IN_PROC_BROWSER_TEST_F(PageContextMonitorEligibilityBrowserTest,
                       ServerUploadIneligiblePagesSendSafetyPolicyRestriction) {
  const GURL ineligible_url =
      embedded_test_server()->GetURL("ineligible.com", "/simple.html");
  const GURL allowed_url =
      embedded_test_server()->GetURL("allowed.com", "/simple.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), ineligible_url));

  // Speaking on an ineligible host emits `kSafetyPolicy`.
  StartSession();
  SpeakExpectingRestricted(PageRestrictionReason::kSafetyPolicy,
                           /*expect_fetch=*/true);

  // Restarting a session on the same ineligible page also emits
  // `kSafetyPolicy` when the user speaks.
  ttc_service().EndSession();
  StartSession();
  SpeakExpectingRestricted(PageRestrictionReason::kSafetyPolicy,
                           /*expect_fetch=*/true);

  // Speaking again on an already-ineligible page skips actionable APC
  // extraction and does not resend `kSafetyPolicy`.
  SpeakExpectingNoUpdate();

  // Navigating to an eligible page invalidates context and resumes sending
  // normal page context when the user speaks.
  ASSERT_NO_FATAL_FAILURE(NavigateExpectingInvalidation(allowed_url));
  SpeakExpectingContext(TabContextIs(allowed_url, "OK"));

  // Speaking again on an eligible page triggers another actionable APC refresh
  // under `PageContextEligibility`.
  SpeakExpectingContext(TabContextIs(allowed_url, "OK"));
}

// Extracted page context includes the content of a cross-site iframe.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       ExtractedPageContentIncludesIframe) {
  const GURL url =
      embedded_test_server()->GetURL("a.com", "/iframe_cross_site.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  content::RenderFrameHost* main_frame = web_contents()->GetPrimaryMainFrame();
  content::RenderFrameHost* subframe = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(subframe);
  ASSERT_FALSE(subframe->GetLastCommittedOrigin().IsSameOriginWith(
      main_frame->GetLastCommittedOrigin()));

  StartSession();

  optimization_guide::proto::AnnotatedPageContent page_content =
      SpeakExpectingContext(TabContextIs(url, "cross-site iframe test"));

  EXPECT_EQ(page_content.main_frame_data().title(), "cross-site iframe test");
  ASSERT_TRUE(page_content.has_root_node());

  const optimization_guide::proto::ContentNode* iframe =
      FindIframeNode(page_content.root_node());
  ASSERT_TRUE(iframe);
  const optimization_guide::proto::IframeData& iframe_data =
      iframe->content_attributes().iframe_data();
  EXPECT_TRUE(iframe_data.has_frame_data());
  EXPECT_FALSE(iframe_data.has_redacted_frame_metadata());
  EXPECT_GT(iframe->children_nodes_size(), 0);

  // The main frame has no text of its own; this is the iframes' (title1.html).
  EXPECT_THAT(CollectText(page_content.root_node()),
              testing::Contains(testing::HasSubstr("This page has no title")));
}

IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       ExtractedPageContentIncludesIconButtonAriaLabel) {
  const GURL url =
      embedded_test_server()->GetURL("/ttc/icon_button_aria_label.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  StartSession();

  optimization_guide::proto::AnnotatedPageContent page_content =
      SpeakExpectingContext(TabContextIs(url, "Icon Button Test"));
  EXPECT_EQ(page_content.mode(),
            optimization_guide::proto::
                ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS);
  ASSERT_TRUE(page_content.has_root_node());

  std::optional<int> button_id = content::GetDOMNodeId(
      *web_contents()->GetPrimaryMainFrame(), "#search-button");
  ASSERT_TRUE(button_id.has_value());

  const optimization_guide::proto::ContentNode* button =
      FindNodeWithDomNodeId(page_content.root_node(), *button_id);
  ASSERT_TRUE(button);
  EXPECT_EQ(button->content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  EXPECT_EQ(
      button->content_attributes().form_control_data().form_control_type(),
      optimization_guide::proto::FORM_CONTROL_TYPE_BUTTON_BUTTON);
  EXPECT_THAT(CollectText(*button), testing::IsEmpty());
  EXPECT_EQ(button->content_attributes().label(), "Search");
}

// History-updating same-document navigations invalidate context (without
// triggering an automatic fetch), while non-history same-document navigations
// are ignored.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       SameDocumentNavigationInvalidatesPageContext) {
  const GURL url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  StartSession();
  SpeakExpectingContext(TabContextIs(url, "OK"));

  // `history.replaceState` to the same URL without a user gesture does not
  // update history, so it must not invalidate or fetch page context.
  EXPECT_CALL(*conversation(), OnPageContextInvalidated()).Times(0);
  EXPECT_CALL(*conversation(), SendContextUpdate(testing::_)).Times(0);
  ASSERT_TRUE(content::ExecJs(web_contents(), "history.replaceState({}, '');",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));

  // A history-updating same-document navigation invalidates context without
  // fetching automatically; the next user speech turn fetches fresh actionable
  // APC for the updated SPA view.
  const GURL pushed_url =
      embedded_test_server()->GetURL("/simple.html#section");
  auto invalidated = ExpectPageChange();
  EXPECT_CALL(*conversation(), SendContextUpdate(testing::_)).Times(0);
  ASSERT_TRUE(
      content::ExecJs(web_contents(),
                      "document.body.textContent = 'Updated SPA view';"
                      "history.pushState({}, '', '/simple.html#section');"));
  EXPECT_TRUE(invalidated.Wait());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(conversation()));

  optimization_guide::proto::AnnotatedPageContent page_content =
      SpeakExpectingContext(TabContextIs(pushed_url, "OK"));
  EXPECT_EQ(page_content.mode(),
            optimization_guide::proto::
                ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS);
  EXPECT_THAT(CollectText(page_content.root_node()),
              testing::Contains(testing::HasSubstr("Updated SPA view")));
}

#if BUILDFLAG(ENABLE_PDF)
// A PDF, for which APC is not extracted, must send its URL, title, and MIME
// type without any content when the user speaks (both after navigating to it
// and in a new session started on it).
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest, PdfSendsMimeType) {
  const GURL html_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), html_url));
  StartSession();
  SpeakExpectingContext(TabContextIs(html_url, "OK", "text/html"));

  const GURL pdf_url = embedded_test_server()->GetURL("/pdf/test.pdf");
  // test.pdf has no title in its metadata, so the PDF viewer titles the page
  // with its file name.
  constexpr char kPdfTitle[] = "test.pdf";
  const auto empty_apc = testing::Property(
      "ByteSizeLong",
      &optimization_guide::proto::AnnotatedPageContent::ByteSizeLong, 0u);

  // Navigating to a PDF invalidates context without sending an automatic
  // update.
  ASSERT_NO_FATAL_FAILURE(NavigateExpectingInvalidation(pdf_url));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return web_contents()->GetTitle() == u"test.pdf"; }));

  // The user speaking sends the PDF tab metadata and MIME type without APC.
  SpeakExpectingContext(TabContextIs(pdf_url, kPdfTitle, "application/pdf"),
                        empty_apc);

  // A new session started on the PDF sends it when the user speaks.
  ttc_service().EndSession();
  StartSession();
  SpeakExpectingContext(TabContextIs(pdf_url, kPdfTitle, "application/pdf"),
                        empty_apc);
}
#endif  // BUILDFLAG(ENABLE_PDF)

// Navigating while the user is actively speaking invalidates stale context at
// commit without starting a fresh extraction or deferring until load completes.
IN_PROC_BROWSER_TEST_F(
    PageContextMonitorBrowserTest,
    CrossDocumentNavigationWhileSpeakingInvalidatesWithoutFetching) {
  const GURL initial_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), initial_url));

  StartSession();
  StartSpeakingExpectingContext(TabContextIs(initial_url, "OK"));
  ASSERT_EQ(ttc_service().GetSpeaker(), Speaker::kUser);

  auto navigated = ExpectPageChange();
  EXPECT_CALL(*conversation(), SendContextUpdate(testing::_)).Times(0);
  NavigateButBlockLoad();
  EXPECT_TRUE(navigated.Wait());
  ASSERT_TRUE(web_contents()->ShouldShowLoadingUI());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();

  ASSERT_NO_FATAL_FAILURE(UnblockLoad());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
}

// Switching to a tab that is still loading while the user is actively speaking
// invalidates stale context and skips extraction without deferring until load
// completes.
IN_PROC_BROWSER_TEST_F(
    PageContextMonitorBrowserTest,
    SwitchingToLoadingTabWhileSpeakingInvalidatesWithoutFetching) {
  const GURL initial_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), initial_url));
  NavigateButBlockLoad();
  ASSERT_TRUE(web_contents()->ShouldShowLoadingUI());
  tabs::TabInterface* loading_tab = active_tab();
  ASSERT_TRUE(loading_tab);

  const GURL loaded_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(loaded_url));

  StartSession();
  StartSpeakingExpectingContext(
      TabContextIs(loaded_url, "Title Of Awesomeness"));
  ASSERT_EQ(ttc_service().GetSpeaker(), Speaker::kUser);

  auto tab_changed = ExpectPageChange();
  EXPECT_CALL(*conversation(), SendContextUpdate(testing::_)).Times(0);
  tab_list()->ActivateTab(loading_tab->GetHandle());
  EXPECT_TRUE(tab_changed.Wait());
  ASSERT_TRUE(web_contents()->ShouldShowLoadingUI());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();

  ASSERT_NO_FATAL_FAILURE(UnblockLoad());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
}

struct PendingRefreshTabSwitchParam {
  const char* name;
  // When true, the initial tab is a synchronously restricted URL whose refresh
  // queues a posted restriction task on `weak_ptr_factory_` rather than an APC
  // extraction on `fetch_weak_ptr_factory_`.
  bool restricted_initial_tab;
};

class SwitchingTabsDuringPendingRefreshBrowserTest
    : public PageContextMonitorBrowserTest,
      public testing::WithParamInterface<PendingRefreshTabSwitchParam> {};

// Switching tabs while a refresh (either an in-flight APC extraction or a
// posted immediate-restriction task) is pending — even after the speaker
// returns to idle — cancels the previous tab's work, invalidates context, and
// fetches context for the newly active tab.
IN_PROC_BROWSER_TEST_P(SwitchingTabsDuringPendingRefreshBrowserTest,
                       CancelsPendingWorkAndRefetchesNewTab) {
  const GURL first_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), first_url));
  tabs::TabInterface* first_tab = active_tab();
  ASSERT_TRUE(first_tab);

  const GURL second_url = GetParam().restricted_initial_tab
                              ? GURL("chrome://version/")
                              : embedded_test_server()->GetURL("/simple.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(second_url));
  ASSERT_EQ(tab_list()->GetActiveIndex(), 1);

  StartSession();

  // Start a refresh on `second_url`, immediately return to `kIdle`, and
  // synchronously switch to `first_tab` before delivery completes.
  TriggerUserSpeech();
  ASSERT_EQ(page_context_monitor()->IsFetchingForTesting(),
            !GetParam().restricted_initial_tab);
  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kIdle);

  testing::InSequence sequence;
  auto tab_changed = ExpectPageChange();
  auto first_tab_sent =
      ExpectSharedContext(TabContextIs(first_url, "Title Of Awesomeness"));
  tab_list()->ActivateTab(first_tab->GetHandle());
  EXPECT_TRUE(tab_changed.Wait());
  EXPECT_TRUE(first_tab_sent.Wait());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SwitchingTabsDuringPendingRefreshBrowserTest,
    testing::Values(
        PendingRefreshTabSwitchParam{"InFlightFetch",
                                     /*restricted_initial_tab=*/false},
        PendingRefreshTabSwitchParam{"PendingRestrictionTask",
                                     /*restricted_initial_tab=*/true}),
    [](const testing::TestParamInfo<PendingRefreshTabSwitchParam>& info) {
      return info.param.name;
    });

// Switching tabs while the user is actively speaking invalidates context and
// immediately fetches context for the newly active tab without requiring a new
// `Speaker::kUser` transition.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       SwitchingTabsWhileSpeakingRefetchesNewTabContext) {
  const GURL first_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), first_url));
  tabs::TabInterface* first_tab = active_tab();
  ASSERT_TRUE(first_tab);

  const GURL second_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(second_url));

  StartSession();
  StartSpeakingExpectingContext(TabContextIs(second_url, "OK"));
  ASSERT_EQ(ttc_service().GetSpeaker(), Speaker::kUser);

  testing::InSequence sequence;
  auto tab_changed = ExpectPageChange();
  auto first_tab_sent =
      ExpectSharedContext(TabContextIs(first_url, "Title Of Awesomeness"));
  tab_list()->ActivateTab(first_tab->GetHandle());
  EXPECT_TRUE(tab_changed.Wait());
  EXPECT_TRUE(first_tab_sent.Wait());
}

// Aborting an uncommitted navigation while the user is speaking must not
// invalidate existing page context or trigger a fetch.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       AbortedNavigationDoesNotInvalidateOrFetch) {
  const GURL initial_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), initial_url));

  StartSession();
  StartSpeakingExpectingContext(TabContextIs(initial_url, "OK"));
  ASSERT_EQ(ttc_service().GetSpeaker(), Speaker::kUser);

  const GURL aborted_url = embedded_test_server()->GetURL("/title2.html");
  content::TestNavigationManager nav_manager(web_contents(), aborted_url);
  EXPECT_CALL(*conversation(), OnPageContextInvalidated()).Times(0);
  EXPECT_CALL(*conversation(), SendContextUpdate(testing::_)).Times(0);

  web_contents()->GetController().LoadURL(aborted_url, content::Referrer(),
                                          ui::PAGE_TRANSITION_TYPED,
                                          std::string());
  ASSERT_TRUE(nav_manager.WaitForRequestStart());
  web_contents()->Stop();
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());
  ASSERT_FALSE(nav_manager.was_committed());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
}

// Crashing the renderer while an extraction is in flight cancels the pending
// fetch and delivers `kRendererUnavailable`.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       RendererCrashDuringInFlightFetchCancelsPendingFetch) {
  const GURL url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  StartSession();

  // Hold the APC request in the browser process so `CrashTab()` does not race
  // renderer-side Mojo pipe teardown against
  // `PrimaryMainFrameRenderProcessGone`.
  std::optional<optimization_guide::NoResponseAIPageContentAgent>
      no_response_agent;
  no_response_agent.emplace(web_contents()->GetPrimaryMainFrame());

  TriggerUserSpeech();
  no_response_agent->WaitForRequest();
  ASSERT_TRUE(page_context_monitor()->IsFetchingForTesting());

  auto restricted =
      ExpectRestrictedUpdate(PageRestrictionReason::kRendererUnavailable);
  content::CrashTab(web_contents());
  EXPECT_TRUE(restricted.Wait());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());

  // Closing the fake receiver after the crash confirms the cancelled fetch
  // drops its late disconnect without delivering a stray `FetchFailed` update.
  no_response_agent.reset();
  FlushMessageLoop();
}

// Transitioning to `SessionLifecycle::kFinished` immediately resets the
// monitor, cancelling pending fetches and ignoring subsequent navigations and
// tab switches before async session destruction runs.
IN_PROC_BROWSER_TEST_F(PageContextMonitorBrowserTest,
                       FinishedSessionCancelsFetchAndIgnoresChanges) {
  const GURL first_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), first_url));
  tabs::TabInterface* first_tab = active_tab();
  ASSERT_TRUE(first_tab);

  const GURL second_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(second_url));
  content::WebContents* second_contents = web_contents();

  StartSession();
  TriggerUserSpeech();
  ASSERT_TRUE(page_context_monitor()->IsFetchingForTesting());

  MockConversation* conv = conversation();
  EXPECT_CALL(*conv, OnPageContextInvalidated()).Times(0);
  EXPECT_CALL(*conv, SendContextUpdate(testing::_)).Times(0);

  auto* controller =
      static_cast<SessionControllerImpl*>(ttc_service().session_controller());
  controller->EndSessionAsync();
  ASSERT_TRUE(ttc_service().session_controller());
  EXPECT_FALSE(page_context_monitor());

  // Switch tabs synchronously before async teardown destroys the controller,
  // then navigate the previously monitored tab as teardown completes.
  tab_list()->ActivateTab(first_tab->GetHandle());
  EXPECT_FALSE(page_context_monitor());
  ASSERT_TRUE(content::NavigateToURL(second_contents, first_url));
  FlushMessageLoop();
}

}  // namespace
}  // namespace ttc
