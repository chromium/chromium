// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_selection_observer.h"

#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace glic {
namespace {

// TODO(b/537847327): This test should be migrated to use GlicApiBrowserTest,
// and not the test client.
class GlicSelectionObserverBrowserTest : public GlicBrowserTest {
 public:
  GlicSelectionObserverBrowserTest() {
    glic_test_environment().SetGlicPagePath("/glic/test_client/index.html");
    scoped_feature_list_.InitAndDisableFeature(features::kGlicSelectionPrompt);
  }

 protected:
  static constexpr char kCheckContextJs[] = R"js(
    () => {
      let c = document.querySelector('#additionalContextResult');
      return !!c &&
          c.innerText.includes('Tab ID: ') &&
          c.innerText.includes('MIME Type: application/x-glic-selection') &&
          c.innerText.includes('Data: This page');
    }
  )js";

  void SelectAllActiveTab() {
    content::WebContents* web_contents =
        GetTabListInterface()->GetActiveTab()->GetContents();
    ASSERT_TRUE(web_contents);
    web_contents->Focus();
    web_contents->SelectAll();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicSelectionObserverBrowserTest,
                       SelectionUpdatesContext) {
  const GURL url = embedded_test_server()->GetURL("/title2.html");
  NavigateTab(*GetTabListInterface()->GetActiveTab(), url);

  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  SelectAllActiveTab();

  EXPECT_TRUE(RunUntil(
      [&]() {
        auto* guest_frame = instance->host().GetGuestMainFrame();
        return guest_frame &&
               content::EvalJs(guest_frame, base::StrCat({"(", kCheckContextJs,
                                                          ")()"})) == true;
      },
      "Timeout waiting for selection context in Glic"));
}

// TODO(b/537847327): This test should be migrated to use GlicApiBrowserTest,
// and not the test client.
class GlicSelectionObserverCrossOriginNavigationBrowserTest
    : public GlicSelectionObserverBrowserTest {
 public:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    GlicSelectionObserverBrowserTest::SetUpOnMainThread();
  }

 protected:
  // Checks the additional context received by the web client and ensures that
  // it does not contain content from origin A.
  static constexpr char kSawNoAdditionalContextFromOriginA[] = R"js(
    () => {
      let c = document.querySelector('#additionalContextResult');
      return !!c &&
          !c.innerText.includes('application/x-glic-selection') &&
          !c.innerText.includes('origin A content');
    }
  )js";
};

IN_PROC_BROWSER_TEST_F(GlicSelectionObserverCrossOriginNavigationBrowserTest,
                       DoesNotShowStaleSelectionUi) {
  const GURL url_a =
      embedded_test_server()->GetURL("a.test", "/glic/selection_origin_a.html");
  const GURL url_b =
      embedded_test_server()->GetURL("b.test", "/glic/selection_origin_b.html");
  ASSERT_NE(url::Origin::Create(url_a), url::Origin::Create(url_b));

  // Step 1: Load origin A and select text. Wait until GlicSelectionObserver
  // records origin A's text so Step 4 cannot pass vacuously.
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*tab, url_a);
  SelectAllActiveTab();
  ASSERT_TRUE(RunUntil(
      [&]() {
        auto* observer = GlicSelectionObserver::From(tab);
        return observer && observer->GetSelectedText() == u"origin A content";
      },
      "Timeout waiting for origin A selection to be recorded"));

  // Step 2: Cross-document, cross-origin navigation to origin B in the same
  // tab. PrimaryPageChanged() clears state, ensuring that we will not show
  // stale selection UI in the web client.
  NavigateTab(*GetTabListInterface()->GetActiveTab(), url_b);

  // Step 3: Open the Glic panel *without touching origin B's content*. If we
  // did not properly clear state, then OnGlobalPanelShowHide() re-ships
  // last_selected_text_ via SendAdditionalContext(), tagged with the current
  // tab handle.
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  // Step 4: Ensure that we did not get a selection sent to the client. If we
  // had not cleared correctly, we would have additional context from origin A,
  // which is incorrect since we have navigated to origin B.
  EXPECT_TRUE(RunUntil(
      [&]() {
        auto* guest_frame = instance->host().GetGuestMainFrame();
        return guest_frame &&
               content::EvalJs(
                   guest_frame,
                   base::StrCat({"(", kSawNoAdditionalContextFromOriginA,
                                 ")()"})) == true;
      },
      "Timeout waiting for selection context in Glic"));
}

}  // namespace
}  // namespace glic
