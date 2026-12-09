// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/android/new_navigation_observer.h"

#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

class NewNavigationObserverTest : public ChromeRenderViewHostTestHarness {
 public:
  NewNavigationObserverTest() = default;
  ~NewNavigationObserverTest() override = default;

  void TearDown() override {
    if (web_contents()) {
      NewNavigationObserver::GetInstance()->StopObserving(web_contents());
    }
    ChromeRenderViewHostTestHarness::TearDown();
  }
};

TEST_F(NewNavigationObserverTest, NullWebContents_IsNoOp) {
  NewNavigationObserver* observer = NewNavigationObserver::GetInstance();
  observer->StartObserving(nullptr);
  EXPECT_FALSE(observer->HasNewNavigation(nullptr));
  observer->StopObserving(nullptr);
  EXPECT_FALSE(observer->HasNewNavigation(nullptr));
}

TEST_F(NewNavigationObserverTest, UnobservedAndObservedWithoutNavigation) {
  NewNavigationObserver* observer = NewNavigationObserver::GetInstance();
  EXPECT_FALSE(observer->HasNewNavigation(web_contents()));

  observer->StartObserving(web_contents());
  EXPECT_FALSE(observer->HasNewNavigation(web_contents()));
}

TEST_F(NewNavigationObserverTest, PrimaryMainFrameNavigationSetsFlag) {
  NewNavigationObserver* observer = NewNavigationObserver::GetInstance();
  observer->StartObserving(web_contents());
  EXPECT_FALSE(observer->HasNewNavigation(web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/"));
  EXPECT_TRUE(observer->HasNewNavigation(web_contents()));
}

TEST_F(NewNavigationObserverTest, SubframeNavigationIgnored) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/"));

  NewNavigationObserver* observer = NewNavigationObserver::GetInstance();
  observer->StartObserving(web_contents());
  ASSERT_FALSE(observer->HasNewNavigation(web_contents()));

  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://example.com/subframe"), subframe);

  EXPECT_FALSE(observer->HasNewNavigation(web_contents()));
}

TEST_F(NewNavigationObserverTest, StartObservingAgainResetsFlag) {
  NewNavigationObserver* observer = NewNavigationObserver::GetInstance();
  observer->StartObserving(web_contents());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/"));
  ASSERT_TRUE(observer->HasNewNavigation(web_contents()));

  observer->StartObserving(web_contents());
  EXPECT_FALSE(observer->HasNewNavigation(web_contents()));
}

TEST_F(NewNavigationObserverTest, StopObservingClearsState) {
  NewNavigationObserver* observer = NewNavigationObserver::GetInstance();
  observer->StartObserving(web_contents());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/"));
  ASSERT_TRUE(observer->HasNewNavigation(web_contents()));

  observer->StopObserving(web_contents());
  EXPECT_FALSE(observer->HasNewNavigation(web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/next"));
  EXPECT_FALSE(observer->HasNewNavigation(web_contents()));
}

TEST_F(NewNavigationObserverTest,
       WebContentsDestroyed_DoesNotCrashOrReportStaleNavigation) {
  NewNavigationObserver* observer = NewNavigationObserver::GetInstance();
  observer->StartObserving(web_contents());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/"));
  ASSERT_TRUE(observer->HasNewNavigation(web_contents()));

  // Entries are keyed by raw WebContents*, so leak detection on a newly
  // created WebContents is best-effort (depends on address reuse). This test
  // deterministically verifies that destruction does not crash and that a
  // fresh WebContents reports no stale navigation state.
  DeleteContents();

  SetContents(CreateTestWebContents());
  EXPECT_FALSE(observer->HasNewNavigation(web_contents()));
}

}  // namespace
