// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/extension_actor_tracker.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/enterprise/connectors/reporting/download_extension_actor_data.h"
#include "chrome/browser/enterprise/connectors/reporting/extension_actor_attribution_metrics.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/download/public/common/download_source.h"
#include "components/download/public/common/mock_download_item.h"
#include "components/enterprise/connectors/core/connectors_prefs.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/connectors/core/reporting_constants.h"
#include "components/enterprise/connectors/core/reporting_test_utils.h"
#include "components/policy/core/common/policy_types.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/test/mock_navigation_handle.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_gesture_event.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace enterprise_connectors {
namespace {

using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;

// A download item whose URL chain and download source can be set.
// `content::FakeDownloadItem` cannot set the download source.
class TestDownloadItem : public NiceMock<download::MockDownloadItem> {
 public:
  TestDownloadItem(std::vector<GURL> url_chain, download::DownloadSource source)
      : url_chain_(std::move(url_chain)) {
    ON_CALL(*this, GetUrlChain()).WillByDefault(ReturnRef(url_chain_));
    ON_CALL(*this, GetDownloadSource()).WillByDefault(Return(source));
  }

 private:
  std::vector<GURL> url_chain_;
};

class ExtensionActorTrackerTest : public ChromeRenderViewHostTestHarness {
 public:
  ExtensionActorTrackerTest() {
    scoped_feature_list_.InitAndEnableFeature(
        kEnterpriseExtensionActorAttribution);
  }
  ~ExtensionActorTrackerTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    policy::SetDMTokenForTesting(
        policy::DMToken::CreateValidToken("fake-token"));
    test::SetOnSecurityEventReporting(profile()->GetPrefs(), /*enabled=*/true);
    ExtensionActorTracker::CreateForWebContents(web_contents());
  }

  ExtensionActorTracker* tracker() {
    return ExtensionActorTracker::FromWebContents(web_contents());
  }

  // Creates the item of a download that `web_contents()` started, and tags it.
  std::unique_ptr<TestDownloadItem> CreateTaggedDownload(
      std::vector<GURL> url_chain,
      download::DownloadSource source =
          download::DownloadSource::FROM_RENDERER) {
    auto download =
        std::make_unique<TestDownloadItem>(std::move(url_chain), source);
    content::DownloadItemUtils::AttachInfoForTesting(download.get(), profile(),
                                                     web_contents());
    ExtensionActorTracker::TagDownload(download.get());
    return download;
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ExtensionActorTrackerTest, SetAndClearActiveActorLifecycle) {
  base::HistogramTester histogram_tester;
  EXPECT_EQ(std::nullopt,
            ExtensionActorTracker::GetActiveActor(web_contents()));

  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  // Last-writer-wins when a second extension issues a command.
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_beta",
                                        "Runtime.evaluate");
  EXPECT_EQ("extension_beta",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  // Untracked read-only CDP commands do not overwrite the active actor.
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_gamma",
                                        "Network.enable");
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_gamma",
                                        "DOM.getDocument");
  EXPECT_EQ("extension_beta",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  // Tracked CDP commands update the active actor.
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_gamma",
                                        "DOM.focus");
  EXPECT_EQ("extension_gamma",
            ExtensionActorTracker::GetActiveActor(web_contents()));
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "DOM.setFileInputFiles");
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_beta",
                                        "Input.dispatchMouseEvent");
  EXPECT_EQ("extension_beta",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  // Replacing the actor is not a clear.
  histogram_tester.ExpectTotalCount(kExtensionActorTrackerClearedHistogram, 0);

  ExtensionActorTracker::ClearActiveActor(web_contents());
  EXPECT_EQ(std::nullopt,
            ExtensionActorTracker::GetActiveActor(web_contents()));
  histogram_tester.ExpectUniqueSample(kExtensionActorTrackerClearedHistogram,
                                      ExtensionActorClearReason::kExplicit, 1);

  // Clearing an already-cleared tab records nothing.
  ExtensionActorTracker::ClearActiveActor(web_contents());
  histogram_tester.ExpectTotalCount(kExtensionActorTrackerClearedHistogram, 1);
}

TEST_F(ExtensionActorTrackerTest, ScriptInjectionSetsActor) {
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "scripting.executeScript");
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));
}

// The built-in PDF Viewer navigates the links a user clicks in a PDF, so
// neither its commands nor its navigations make it the actor.
TEST_F(ExtensionActorTrackerTest, PdfViewerIsNotAnActor) {
  ExtensionActorTracker::SetActiveActor(
      web_contents(), extension_misc::kPdfExtensionId, "tabs.update");
  EXPECT_EQ(std::nullopt,
            ExtensionActorTracker::GetActiveActor(web_contents()));

  // `chrome.tabs.update()` makes the calling extension the initiator of the
  // navigation.
  NiceMock<content::MockNavigationHandle> pdf_link_nav(web_contents());
  pdf_link_nav.set_url(GURL("https://example.com/target"));
  pdf_link_nav.set_has_committed(true);
  pdf_link_nav.set_is_in_primary_main_frame(true);
  pdf_link_nav.set_initiator_origin(
      extensions::Extension::CreateOriginFromExtensionId(
          extension_misc::kPdfExtensionId));
  tracker()->DidFinishNavigation(&pdf_link_nav);
  EXPECT_EQ(std::nullopt,
            ExtensionActorTracker::GetActiveActor(web_contents()));

  // The PDF Viewer does not replace another extension's actor, and its
  // navigation clears that actor like any navigation not started by an
  // extension.
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");
  ExtensionActorTracker::SetActiveActor(
      web_contents(), extension_misc::kPdfExtensionId, "tabs.update");
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));
  tracker()->DidFinishNavigation(&pdf_link_nav);
  EXPECT_EQ(std::nullopt,
            ExtensionActorTracker::GetActiveActor(web_contents()));
}

TEST_F(ExtensionActorTrackerTest,
       UserInteractionClearsActorUnlessDebuggerOrScroll) {
  base::HistogramTester histogram_tester;
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");

  blink::WebMouseEvent debugger_event;
  debugger_event.SetType(blink::WebInputEvent::Type::kMouseDown);
  debugger_event.SetModifiers(blink::WebInputEvent::kFromDebugger);
  tracker()->DidGetUserInteraction(debugger_event);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  blink::WebGestureEvent scroll_event;
  scroll_event.SetType(blink::WebInputEvent::Type::kGestureScrollBegin);
  tracker()->DidGetUserInteraction(scroll_event);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));
  histogram_tester.ExpectTotalCount(kExtensionActorTrackerClearedHistogram, 0);

  blink::WebMouseEvent mouse_down_event;
  mouse_down_event.SetType(blink::WebInputEvent::Type::kMouseDown);
  tracker()->DidGetUserInteraction(mouse_down_event);
  EXPECT_EQ(std::nullopt,
            ExtensionActorTracker::GetActiveActor(web_contents()));
  histogram_tester.ExpectUniqueSample(
      kExtensionActorTrackerClearedHistogram,
      ExtensionActorClearReason::kUserInteraction, 1);

  // Further interactions without an actor record nothing.
  tracker()->DidGetUserInteraction(mouse_down_event);
  histogram_tester.ExpectTotalCount(kExtensionActorTrackerClearedHistogram, 1);
}

TEST_F(ExtensionActorTrackerTest, DidFinishNavigationClearsCrossDocumentOnly) {
  base::HistogramTester histogram_tester;
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");

  NiceMock<content::MockNavigationHandle> same_doc_nav(web_contents());
  same_doc_nav.set_has_committed(true);
  same_doc_nav.set_is_in_primary_main_frame(true);
  same_doc_nav.set_is_same_document(true);
  tracker()->DidFinishNavigation(&same_doc_nav);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));
  histogram_tester.ExpectTotalCount(kExtensionActorTrackerClearedHistogram, 0);

  NiceMock<content::MockNavigationHandle> cross_doc_nav(web_contents());
  cross_doc_nav.set_has_committed(true);
  cross_doc_nav.set_is_in_primary_main_frame(true);
  cross_doc_nav.set_is_same_document(false);
  tracker()->DidFinishNavigation(&cross_doc_nav);
  EXPECT_EQ(std::nullopt,
            ExtensionActorTracker::GetActiveActor(web_contents()));
  histogram_tester.ExpectUniqueSample(
      kExtensionActorTrackerClearedHistogram,
      ExtensionActorClearReason::kNonExtensionNavigation, 1);

  // A second non-extension navigation without an actor records nothing.
  tracker()->DidFinishNavigation(&cross_doc_nav);
  histogram_tester.ExpectTotalCount(kExtensionActorTrackerClearedHistogram, 1);
}

TEST_F(ExtensionActorTrackerTest, BrowserInitiatedNavigationClearsActor) {
  // Omnibox, Reload button and Back button navigations are user input that
  // never reaches the page.
  for (ui::PageTransition transition :
       {ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                  ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
        ui::PAGE_TRANSITION_RELOAD,
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                  ui::PAGE_TRANSITION_FORWARD_BACK)}) {
    SCOPED_TRACE(transition);
    base::HistogramTester histogram_tester;
    ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                          "Runtime.evaluate");

    NiceMock<content::MockNavigationHandle> user_nav(web_contents());
    user_nav.set_is_in_primary_main_frame(true);
    user_nav.set_is_renderer_initiated(false);
    user_nav.set_page_transition(transition);
    tracker()->DidStartNavigation(&user_nav);
    EXPECT_EQ(std::nullopt,
              ExtensionActorTracker::GetActiveActor(web_contents()));
    histogram_tester.ExpectUniqueSample(
        kExtensionActorTrackerClearedHistogram,
        ExtensionActorClearReason::kBrowserInitiatedNavigation, 1);

    // A second browser-initiated navigation with no actor records nothing.
    tracker()->DidStartNavigation(&user_nav);
    histogram_tester.ExpectTotalCount(kExtensionActorTrackerClearedHistogram,
                                      1);
  }
}

TEST_F(ExtensionActorTrackerTest, ExtensionNavigationStartKeepsActor) {
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");

  // Renderer-initiated, e.g. `location.href` set by `Runtime.evaluate`.
  NiceMock<content::MockNavigationHandle> renderer_nav(web_contents());
  renderer_nav.set_is_in_primary_main_frame(true);
  renderer_nav.set_is_renderer_initiated(true);
  tracker()->DidStartNavigation(&renderer_nav);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  // Browser-initiated by an extension API.
  NiceMock<content::MockNavigationHandle> api_nav(web_contents());
  api_nav.set_is_in_primary_main_frame(true);
  api_nav.set_is_renderer_initiated(false);
  api_nav.set_page_transition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_FROM_API));
  tracker()->DidStartNavigation(&api_nav);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  // `Page.reload` is browser-initiated without `PAGE_TRANSITION_FROM_API`.
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Page.reload");
  NiceMock<content::MockNavigationHandle> reload_nav(web_contents());
  reload_nav.set_is_in_primary_main_frame(true);
  reload_nav.set_is_renderer_initiated(false);
  reload_nav.set_page_transition(ui::PAGE_TRANSITION_RELOAD);
  tracker()->DidStartNavigation(&reload_nav);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));
}

TEST_F(ExtensionActorTrackerTest, ExtensionHistoryNavigationKeepsActor) {
  // These commands start browser-initiated navigations without
  // `PAGE_TRANSITION_FROM_API`.
  const ui::PageTransition kBackForward = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_FORWARD_BACK);
  const std::pair<const char*, ui::PageTransition> kCommands[] = {
      {"tabs.reload", ui::PAGE_TRANSITION_RELOAD},
      {"tabs.goBack", kBackForward},
      {"tabs.goForward", kBackForward},
      {"Page.navigateToHistoryEntry", kBackForward},
  };
  for (const auto& [command, transition] : kCommands) {
    SCOPED_TRACE(command);
    ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                          "Runtime.evaluate");
    ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                          command);

    NiceMock<content::MockNavigationHandle> history_nav(web_contents());
    history_nav.set_url(GURL("https://example.com/previous"));
    history_nav.set_is_in_primary_main_frame(true);
    history_nav.set_is_renderer_initiated(false);
    history_nav.set_page_transition(transition);
    tracker()->DidStartNavigation(&history_nav);
    EXPECT_EQ("extension_alpha",
              ExtensionActorTracker::GetActiveActor(web_contents()));

    history_nav.set_has_committed(true);
    tracker()->DidFinishNavigation(&history_nav);
    EXPECT_EQ("extension_alpha",
              ExtensionActorTracker::GetActiveActor(web_contents()));

    // The next browser-initiated navigation is user input again.
    NiceMock<content::MockNavigationHandle> typed_nav(web_contents());
    typed_nav.set_is_in_primary_main_frame(true);
    typed_nav.set_is_renderer_initiated(false);
    typed_nav.set_page_transition(ui::PAGE_TRANSITION_TYPED);
    tracker()->DidStartNavigation(&typed_nav);
    EXPECT_EQ(std::nullopt,
              ExtensionActorTracker::GetActiveActor(web_contents()));
  }
}

TEST_F(ExtensionActorTrackerTest, HistoryNavigationFromAboutBlankKeepsActor) {
  NavigateAndCommit(GURL("about:blank"));
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "tabs.goBack");

  NiceMock<content::MockNavigationHandle> back_nav(web_contents());
  back_nav.set_is_in_primary_main_frame(true);
  back_nav.set_is_renderer_initiated(false);
  back_nav.set_page_transition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_FORWARD_BACK));
  tracker()->DidStartNavigation(&back_nav);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));
}

TEST_F(ExtensionActorTrackerTest, FailedExtensionNavigationDoesNotKeepActor) {
  // A history command that fails before starting a navigation leaves
  // `is_initial_navigation_` set.
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Page.navigateToHistoryEntry");

  NiceMock<content::MockNavigationHandle> typed_nav(web_contents());
  typed_nav.set_url(GURL("https://example.com/typed"));
  typed_nav.set_is_in_primary_main_frame(true);
  typed_nav.set_is_renderer_initiated(false);
  typed_nav.set_page_transition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));
  tracker()->DidStartNavigation(&typed_nav);
  EXPECT_EQ(std::nullopt,
            ExtensionActorTracker::GetActiveActor(web_contents()));

  // A command during the user's navigation is not kept past its commit.
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");
  typed_nav.set_has_committed(true);
  tracker()->DidFinishNavigation(&typed_nav);
  EXPECT_EQ(std::nullopt,
            ExtensionActorTracker::GetActiveActor(web_contents()));
}

TEST_F(ExtensionActorTrackerTest,
       UserReloadOfExtensionNavigationDoesNotRestoreActor) {
  // The reload after an interstitial bypass, the Reload button and Back keep
  // the extension as the initiator of the original navigation.
  for (ui::PageTransition transition :
       {ui::PAGE_TRANSITION_RELOAD,
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                  ui::PAGE_TRANSITION_FORWARD_BACK)}) {
    SCOPED_TRACE(transition);
    ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                          "tabs.update");

    NiceMock<content::MockNavigationHandle> user_nav(web_contents());
    user_nav.set_url(GURL("https://example.com/target"));
    user_nav.set_is_in_primary_main_frame(true);
    user_nav.set_is_renderer_initiated(false);
    user_nav.set_page_transition(transition);
    user_nav.set_initiator_origin(
        url::Origin::Create(GURL("chrome-extension://extension_alpha")));
    tracker()->DidStartNavigation(&user_nav);
    user_nav.set_has_committed(true);
    tracker()->DidFinishNavigation(&user_nav);
    EXPECT_EQ(std::nullopt,
              ExtensionActorTracker::GetActiveActor(web_contents()));
  }
}

TEST_F(ExtensionActorTrackerTest,
       ExtensionInitiatedNavigationDoesNotKeepActor) {
  // These commands start navigations with the extension as the initiator, so
  // if they fail, the user's next Reload or Back is not attributed.
  for (const char* command : {"tabs.update", "Page.navigate"}) {
    for (ui::PageTransition transition :
         {ui::PAGE_TRANSITION_RELOAD,
          ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                    ui::PAGE_TRANSITION_FORWARD_BACK)}) {
      SCOPED_TRACE(testing::Message() << command << " " << transition);
      ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                            command);

      NiceMock<content::MockNavigationHandle> user_nav(web_contents());
      user_nav.set_is_in_primary_main_frame(true);
      user_nav.set_is_renderer_initiated(false);
      user_nav.set_page_transition(transition);
      tracker()->DidStartNavigation(&user_nav);
      EXPECT_EQ(std::nullopt,
                ExtensionActorTracker::GetActiveActor(web_contents()));
    }
  }
}

TEST_F(ExtensionActorTrackerTest, AboutBlankDoesNotConsumeInitialNavigation) {
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "tabs.create");

  NiceMock<content::MockNavigationHandle> blank_nav(web_contents());
  blank_nav.set_url(GURL("about:blank"));
  blank_nav.set_has_committed(true);
  blank_nav.set_is_in_primary_main_frame(true);
  tracker()->DidFinishNavigation(&blank_nav);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  // Non-navigation commands while the initial navigation is in flight do not
  // reset `is_initial_navigation_`.
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");

  NiceMock<content::MockNavigationHandle> target_nav(web_contents());
  target_nav.set_url(GURL("https://example.com"));
  target_nav.set_has_committed(true);
  target_nav.set_is_in_primary_main_frame(true);
  tracker()->DidFinishNavigation(&target_nav);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  NiceMock<content::MockNavigationHandle> user_nav(web_contents());
  user_nav.set_url(GURL("https://other.com"));
  user_nav.set_has_committed(true);
  user_nav.set_is_in_primary_main_frame(true);
  tracker()->DidFinishNavigation(&user_nav);
  EXPECT_EQ(std::nullopt,
            ExtensionActorTracker::GetActiveActor(web_contents()));

  // Same-document navigations consume `is_initial_navigation_`.
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "tabs.goBack");
  NiceMock<content::MockNavigationHandle> hash_nav(web_contents());
  hash_nav.set_url(GURL("https://other.com#section"));
  hash_nav.set_has_committed(true);
  hash_nav.set_is_in_primary_main_frame(true);
  hash_nav.set_is_same_document(true);
  tracker()->DidFinishNavigation(&hash_nav);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  tracker()->DidFinishNavigation(&user_nav);
  EXPECT_EQ(std::nullopt,
            ExtensionActorTracker::GetActiveActor(web_contents()));
}

TEST_F(ExtensionActorTrackerTest,
       ExtensionFormAndDownloadNavigationsPreserveAttribution) {
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");

  NiceMock<content::MockNavigationHandle> extension_nav(web_contents());
  extension_nav.set_url(GURL("https://example.com/target"));
  extension_nav.set_has_committed(true);
  extension_nav.set_is_in_primary_main_frame(true);
  extension_nav.set_initiator_origin(
      url::Origin::Create(GURL("chrome-extension://extension_alpha")));
  tracker()->DidFinishNavigation(&extension_nav);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  NiceMock<content::MockNavigationHandle> form_nav(web_contents());
  form_nav.set_url(GURL("https://example.com/login_submit"));
  form_nav.set_has_committed(true);
  form_nav.set_is_in_primary_main_frame(true);
  form_nav.set_is_form_submission(true);
  tracker()->DidFinishNavigation(&form_nav);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));

  NiceMock<content::MockNavigationHandle> download_nav(web_contents());
  download_nav.set_url(GURL("https://example.com/file.zip"));
  download_nav.set_has_committed(false);
  download_nav.set_is_in_primary_main_frame(true);
  ON_CALL(download_nav, IsDownload()).WillByDefault(Return(true));
  tracker()->DidFinishNavigation(&download_nav);
  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(web_contents()));
}

TEST_F(ExtensionActorTrackerTest,
       DidOpenRequestedURLPropagatesActorToChildWebContents) {
  std::unique_ptr<content::WebContents> child_wc = CreateTestWebContents();
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");

  tracker()->DidOpenRequestedURL(
      child_wc.get(), main_rfh(), GURL("https://example.com/popup"),
      content::Referrer(), ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, /*started_from_context_menu=*/false,
      /*renderer_initiated=*/true);

  EXPECT_EQ("extension_alpha",
            ExtensionActorTracker::GetActiveActor(child_wc.get()));
}

// A download keeps the actor that the tab had when it started, whatever
// happens to the tab's actor before the `DownloadItem` is created.
TEST_F(ExtensionActorTrackerTest, DownloadIsTaggedWithActorAtStart) {
  const GURL url("https://example.com/file.zip");
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");
  ExtensionActorTracker::RecordPendingDownload(web_contents(), url,
                                               /*content_initiated=*/true);

  // The user takes over, then another extension acts on the tab.
  ExtensionActorTracker::ClearActiveActor(web_contents());
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_beta",
                                        "Runtime.evaluate");

  std::unique_ptr<TestDownloadItem> download = CreateTaggedDownload({url});
  EXPECT_EQ("extension_alpha", DownloadExtensionActorData::Get(download.get()));

  // The saved actor is used for one download only.
  std::unique_ptr<TestDownloadItem> next_download = CreateTaggedDownload({url});
  EXPECT_EQ(std::nullopt, DownloadExtensionActorData::Get(next_download.get()));
}

// A download that started without an actor is not tagged with an extension
// that acts on the tab later, or that an earlier download of the same URL
// left behind.
TEST_F(ExtensionActorTrackerTest, DownloadStartedWithoutActorIsNotTagged) {
  const GURL url("https://example.com/file.zip");
  ExtensionActorTracker::RecordPendingDownload(web_contents(), url,
                                               /*content_initiated=*/true);
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");
  std::unique_ptr<TestDownloadItem> download = CreateTaggedDownload({url});
  EXPECT_EQ(std::nullopt, DownloadExtensionActorData::Get(download.get()));

  // This download never gets a `DownloadItem`, e.g. because it is not allowed.
  ExtensionActorTracker::RecordPendingDownload(web_contents(), url,
                                               /*content_initiated=*/true);
  // The user then starts a download of the same URL.
  ExtensionActorTracker::ClearActiveActor(web_contents());
  ExtensionActorTracker::RecordPendingDownload(web_contents(), url,
                                               /*content_initiated=*/true);
  std::unique_ptr<TestDownloadItem> user_download = CreateTaggedDownload({url});
  EXPECT_EQ(std::nullopt, DownloadExtensionActorData::Get(user_download.get()));
}

// A renderer-initiated download is checked before its redirects, so its actor
// is saved under the first URL of the item's URL chain. A navigation is
// checked after them, so its actor is saved under the last one.
TEST_F(ExtensionActorTrackerTest, RedirectedDownloadIsTagged) {
  const GURL requested_url("https://example.com/download");
  const GURL final_url("https://cdn.example.com/file.zip");
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");

  ExtensionActorTracker::RecordPendingDownload(web_contents(), requested_url,
                                               /*content_initiated=*/true);
  std::unique_ptr<TestDownloadItem> download = CreateTaggedDownload(
      {requested_url, final_url}, download::DownloadSource::FROM_RENDERER);
  EXPECT_EQ("extension_alpha", DownloadExtensionActorData::Get(download.get()));

  ExtensionActorTracker::RecordPendingDownload(web_contents(), final_url,
                                               /*content_initiated=*/false);
  std::unique_ptr<TestDownloadItem> navigation = CreateTaggedDownload(
      {requested_url, final_url}, download::DownloadSource::NAVIGATION);
  EXPECT_EQ("extension_alpha",
            DownloadExtensionActorData::Get(navigation.get()));
}

// A saved actor is only used by a download that was checked with the same URL,
// not by one that redirects to or from that URL.
TEST_F(ExtensionActorTrackerTest, DownloadIsMatchedByCheckedUrl) {
  const GURL requested_url("https://example.com/download");
  const GURL final_url("https://example.com/file.zip");

  // A renderer-initiated download of `final_url` that an extension starts
  // never gets a `DownloadItem`, e.g. because it is not allowed.
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");
  ExtensionActorTracker::RecordPendingDownload(web_contents(), final_url,
                                               /*content_initiated=*/true);
  // The user then starts one of `requested_url`, which redirects to
  // `final_url`.
  ExtensionActorTracker::ClearActiveActor(web_contents());
  ExtensionActorTracker::RecordPendingDownload(web_contents(), requested_url,
                                               /*content_initiated=*/true);
  std::unique_ptr<TestDownloadItem> user_download = CreateTaggedDownload(
      {requested_url, final_url}, download::DownloadSource::FROM_RENDERER);
  EXPECT_EQ(std::nullopt, DownloadExtensionActorData::Get(user_download.get()));

  // A navigation uses what was saved for it, under its last URL, rather than
  // what a renderer-initiated download of its first URL left behind.
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");
  ExtensionActorTracker::RecordPendingDownload(web_contents(), requested_url,
                                               /*content_initiated=*/true);
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_beta",
                                        "Runtime.evaluate");
  ExtensionActorTracker::RecordPendingDownload(web_contents(), final_url,
                                               /*content_initiated=*/false);
  std::unique_ptr<TestDownloadItem> navigation = CreateTaggedDownload(
      {requested_url, final_url}, download::DownloadSource::NAVIGATION);
  EXPECT_EQ("extension_beta",
            DownloadExtensionActorData::Get(navigation.get()));
}

// A renderer-initiated download that redirects cross-origin restarts as a
// navigation, which is checked again. Nothing is saved for that check: the
// download keeps what was saved when it started.
TEST_F(ExtensionActorTrackerTest, CrossOriginRedirectIsNotRecordedAgain) {
  const GURL requested_url("https://example.com/download");
  const GURL redirect_url("https://cdn.example.com/file.zip");

  // The user starts the download, and an extension acts on the tab during the
  // redirect.
  ExtensionActorTracker::RecordPendingDownload(web_contents(), requested_url,
                                               /*content_initiated=*/true);
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");
  ExtensionActorTracker::RecordPendingDownload(
      web_contents(), redirect_url, /*content_initiated=*/false,
      /*from_download_cross_origin_redirect=*/true);
  std::unique_ptr<TestDownloadItem> user_download = CreateTaggedDownload(
      {requested_url, redirect_url}, download::DownloadSource::NAVIGATION);
  EXPECT_EQ(std::nullopt, DownloadExtensionActorData::Get(user_download.get()));

  // The extension starts the download. Its actor is saved once.
  ExtensionActorTracker::RecordPendingDownload(web_contents(), requested_url,
                                               /*content_initiated=*/true);
  ExtensionActorTracker::RecordPendingDownload(
      web_contents(), redirect_url, /*content_initiated=*/false,
      /*from_download_cross_origin_redirect=*/true);
  std::unique_ptr<TestDownloadItem> download = CreateTaggedDownload(
      {requested_url, redirect_url}, download::DownloadSource::NAVIGATION);
  EXPECT_EQ("extension_alpha", DownloadExtensionActorData::Get(download.get()));

  // Nothing is left behind for the redirect target.
  std::unique_ptr<TestDownloadItem> next_download = CreateTaggedDownload(
      {redirect_url}, download::DownloadSource::NAVIGATION);
  EXPECT_EQ(std::nullopt, DownloadExtensionActorData::Get(next_download.get()));

  // The redirect can lead back to the URL that the download started with. The
  // second check keeps what the first one saved.
  ExtensionActorTracker::RecordPendingDownload(web_contents(), requested_url,
                                               /*content_initiated=*/true);
  ExtensionActorTracker::RecordPendingDownload(
      web_contents(), requested_url, /*content_initiated=*/false,
      /*from_download_cross_origin_redirect=*/true);
  std::unique_ptr<TestDownloadItem> returning_download =
      CreateTaggedDownload({requested_url, redirect_url, requested_url},
                           download::DownloadSource::NAVIGATION);
  EXPECT_EQ("extension_alpha",
            DownloadExtensionActorData::Get(returning_download.get()));
}

// The user starts a download from browser UI, e.g. with "Save link as", so it
// does not take the actor saved for a download of the same URL.
TEST_F(ExtensionActorTrackerTest, BrowserUiDownloadIsNotTagged) {
  const GURL url("https://example.com/file.zip");
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");
  ExtensionActorTracker::RecordPendingDownload(web_contents(), url,
                                               /*content_initiated=*/false);

  std::unique_ptr<TestDownloadItem> saved_link =
      CreateTaggedDownload({url}, download::DownloadSource::CONTEXT_MENU);
  EXPECT_EQ(std::nullopt, DownloadExtensionActorData::Get(saved_link.get()));

  std::unique_ptr<TestDownloadItem> download =
      CreateTaggedDownload({url}, download::DownloadSource::NAVIGATION);
  EXPECT_EQ("extension_alpha", DownloadExtensionActorData::Get(download.get()));
}

// Downloads that never get a `DownloadItem` do not accumulate: the oldest saved
// actors are dropped.
TEST_F(ExtensionActorTrackerTest, PendingDownloadsAreBounded) {
  auto url = [](size_t i) {
    return GURL("https://example.com/file" + base::NumberToString(i));
  };
  ExtensionActorTracker::SetActiveActor(web_contents(), "extension_alpha",
                                        "Runtime.evaluate");
  for (size_t i = 0; i <= ExtensionActorTracker::kMaxPendingDownloads; ++i) {
    ExtensionActorTracker::RecordPendingDownload(web_contents(), url(i),
                                                 /*content_initiated=*/true);
  }

  std::unique_ptr<TestDownloadItem> oldest = CreateTaggedDownload({url(0)});
  EXPECT_EQ(std::nullopt, DownloadExtensionActorData::Get(oldest.get()));
  std::unique_ptr<TestDownloadItem> second_oldest =
      CreateTaggedDownload({url(1)});
  EXPECT_EQ("extension_alpha",
            DownloadExtensionActorData::Get(second_oldest.get()));
}

TEST_F(ExtensionActorTrackerTest, DisabledWhenFeatureOrEnterprisePolicyOff) {
  test::SetOnSecurityEventReporting(profile()->GetPrefs(), /*enabled=*/false);
  EXPECT_FALSE(ExtensionActorTracker::IsEnabled(browser_context()));

  std::unique_ptr<content::WebContents> unmanaged_tab = CreateTestWebContents();
  ExtensionActorTracker::SetActiveActor(unmanaged_tab.get(), "extension_alpha",
                                        "Runtime.evaluate");
  EXPECT_EQ(nullptr,
            ExtensionActorTracker::FromWebContents(unmanaged_tab.get()));

  test::SetOnSecurityEventReporting(profile()->GetPrefs(), /*enabled=*/true);
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndDisableFeature(
      kEnterpriseExtensionActorAttribution);
  EXPECT_FALSE(ExtensionActorTracker::IsEnabled(browser_context()));
}

TEST_F(ExtensionActorTrackerTest, EnabledWithRealTimeUrlCheckOnly) {
  test::SetOnSecurityEventReporting(profile()->GetPrefs(), /*enabled=*/false);
  EXPECT_FALSE(ExtensionActorTracker::IsEnabled(browser_context()));

  profile()->GetPrefs()->SetInteger(kEnterpriseRealTimeUrlCheckMode,
                                    REAL_TIME_CHECK_FOR_MAINFRAME_ENABLED);
  profile()->GetPrefs()->SetInteger(kEnterpriseRealTimeUrlCheckScope,
                                    policy::POLICY_SCOPE_MACHINE);
  EXPECT_TRUE(ExtensionActorTracker::IsEnabled(browser_context()));
}

}  // namespace
}  // namespace enterprise_connectors
