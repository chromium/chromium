// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/autocomplete/tab_matcher_android.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/android/device_info.h"
#include "base/containers/flat_map.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_test_helper.h"
#include "chrome/test/base/testing_profile.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

class TestTabMatcherAndroid : public TabMatcherAndroid {
 public:
  TestTabMatcherAndroid(const TemplateURLService* template_url_service,
                        Profile* profile,
                        std::vector<raw_ptr<TabAndroid>> tabs)
      : TabMatcherAndroid(template_url_service, profile, base::NullCallback()),
        tabs_(std::move(tabs)) {}

  void SetPendingUrl(TabAndroid* tab, const GURL& url) {
    pending_urls_[tab] = url;
  }

  void ClearPendingUrl(TabAndroid* tab) { pending_urls_.erase(tab); }

 private:
  EligibleTabs GetOpenAndroidTabs(
      const AutocompleteInput* input) const override {
    EligibleTabs result;
    result.tabs = tabs_;
    result.pending_urls = pending_urls_;
    return result;
  }

  std::vector<raw_ptr<TabAndroid>> tabs_;
  base::flat_map<raw_ptr<TabAndroid>, GURL> pending_urls_;
};

}  // namespace

class TabMatcherAndroidTest : public testing::Test {
 protected:
  TabMatcherAndroidTest() = default;
  ~TabMatcherAndroidTest() override = default;

  void SetUp() override { profile_ = std::make_unique<TestingProfile>(); }

  void TearDown() override {
    base::android::device_info::reset_is_desktop_for_testing();
    profile_.reset();
  }

  Profile* profile() { return profile_.get(); }

  std::unique_ptr<TabAndroid> CreateTabWithWebContents(int tab_id) {
    return TabAndroid::CreateForTesting(
        profile(), tab_id,
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr));
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_enabler_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(TabMatcherAndroidTest, GetOpenTabs_ExcludeHeadlessOnDesktop) {
  // Enable desktop android mode.
  base::android::device_info::set_is_desktop_for_testing(true);

  // Create a headless tab model.
  OwningTestTabModel headless_model(profile(),
                                    chrome::android::ActivityType::kTabbed,
                                    TabModel::TabModelType::kHeadless);

  TabMatcherAndroid matcher(nullptr, profile(), base::NullCallback());
  AutocompleteInput input;

  // Should return empty because the only tab model is headless and we are on
  // desktop. This also avoids JNI call because tab_models size is 0 after
  // filtering.
  std::vector<TabMatcher::TabWrapper> open_tabs = matcher.GetOpenTabs(&input);
  EXPECT_TRUE(open_tabs.empty());
}

TEST_F(TabMatcherAndroidTest, GetOpenTabs_IncludeHeadlessOnNonDesktop) {
  // Disable desktop android mode.
  base::android::device_info::set_is_desktop_for_testing(false);

  // Create a headless tab model.
  OwningTestTabModel headless_model(profile(),
                                    chrome::android::ActivityType::kTabbed,
                                    TabModel::TabModelType::kHeadless);

  TabMatcherAndroid matcher(nullptr, profile(), base::NullCallback());
  AutocompleteInput input;

  // On non-desktop, headless is not filtered out, so it will try to call JNI.
  // In this test environment, JNI will return null because the model's Java
  // object is null. So it should still return empty, but it confirms it didn't
  // crash during JNI call.
  std::vector<TabMatcher::TabWrapper> open_tabs = matcher.GetOpenTabs(&input);
  EXPECT_TRUE(open_tabs.empty());
}

TEST_F(TabMatcherAndroidTest, FindMatchingTabs_UpdatesAfterStandardNavigation) {
  constexpr int kTabId = 42;
  const GURL kWikipediaUrl("https://www.wikipedia.org/");
  const GURL kGoogleUrl("https://www.google.com/");

  std::unique_ptr<TabAndroid> tab = CreateTabWithWebContents(kTabId);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kWikipediaUrl);

  TestTabMatcherAndroid matcher(nullptr, profile(), {tab.get()});
  AutocompleteInput input;

  // Prime the cache and verify the initial URL matches.
  TabMatcher::GURLToTabInfoMap initial_map = {{kWikipediaUrl, {}},
                                              {kGoogleUrl, {}}};
  matcher.FindMatchingTabs(&initial_map, &input);
  EXPECT_TRUE(initial_map[kWikipediaUrl].has_matching_tab);
  EXPECT_EQ(initial_map[kWikipediaUrl].android_tab_id, kTabId);
  EXPECT_FALSE(initial_map[kGoogleUrl].has_matching_tab);
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kWikipediaUrl, &input));
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kGoogleUrl, &input));

  // Navigate the same tab to a new URL and verify the stale URL no longer
  // matches while the new URL does.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kGoogleUrl);

  TabMatcher::GURLToTabInfoMap updated_map = {{kWikipediaUrl, {}},
                                              {kGoogleUrl, {}}};
  matcher.FindMatchingTabs(&updated_map, &input);
  EXPECT_FALSE(updated_map[kWikipediaUrl].has_matching_tab);
  EXPECT_TRUE(updated_map[kGoogleUrl].has_matching_tab);
  EXPECT_EQ(updated_map[kGoogleUrl].android_tab_id, kTabId);
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kWikipediaUrl, &input));
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kGoogleUrl, &input));
}

TEST_F(TabMatcherAndroidTest,
       FindMatchingTabs_UpdatesAfterReplaceCurrentEntryNavigation) {
  constexpr int kTabId = 43;
  const GURL kInitialUrl("https://www.wikipedia.org/");
  const GURL kReplacedUrl("https://www.google.com/");

  std::unique_ptr<TabAndroid> tab = CreateTabWithWebContents(kTabId);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kInitialUrl);

  TestTabMatcherAndroid matcher(nullptr, profile(), {tab.get()});
  AutocompleteInput input;

  // Prime the cache with the initial URL.
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kInitialUrl, &input));
  const int entry_index_before =
      tab->web_contents()->GetController().GetLastCommittedEntryIndex();

  // Simulate location.replace() where the current entry is replaced in-place
  // without changing GetLastCommittedEntryIndex().
  content::NavigationController::LoadURLParams load_params(kReplacedUrl);
  load_params.should_replace_current_entry = true;
  tab->web_contents()->GetController().LoadURLWithParams(load_params);
  content::NavigationSimulator::CreateFromPending(
      tab->web_contents()->GetController())
      ->Commit();

  ASSERT_EQ(entry_index_before,
            tab->web_contents()->GetController().GetLastCommittedEntryIndex());

  TabMatcher::GURLToTabInfoMap updated_map = {{kInitialUrl, {}},
                                              {kReplacedUrl, {}}};
  matcher.FindMatchingTabs(&updated_map, &input);
  EXPECT_FALSE(updated_map[kInitialUrl].has_matching_tab);
  EXPECT_TRUE(updated_map[kReplacedUrl].has_matching_tab);
  EXPECT_EQ(updated_map[kReplacedUrl].android_tab_id, kTabId);
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kInitialUrl, &input));
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kReplacedUrl, &input));
}

TEST_F(TabMatcherAndroidTest,
       FindMatchingTabs_UpdatesAfterSameDocumentNavigation) {
  constexpr int kTabId = 44;
  const GURL kInitialUrl("https://www.wikipedia.org/wiki/Alpha");
  const GURL kSameDocUrl("https://www.wikipedia.org/wiki/Beta");

  std::unique_ptr<TabAndroid> tab = CreateTabWithWebContents(kTabId);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kInitialUrl);

  TestTabMatcherAndroid matcher(nullptr, profile(), {tab.get()});
  AutocompleteInput input;

  EXPECT_TRUE(matcher.IsTabOpenWithURL(kInitialUrl, &input));

  // Simulate a same-document navigation (e.g. history.pushState / SPA route).
  content::NavigationSimulator::CreateRendererInitiated(
      kSameDocUrl, tab->web_contents()->GetPrimaryMainFrame())
      ->CommitSameDocument();

  TabMatcher::GURLToTabInfoMap updated_map = {{kInitialUrl, {}},
                                              {kSameDocUrl, {}}};
  matcher.FindMatchingTabs(&updated_map, &input);
  EXPECT_FALSE(updated_map[kInitialUrl].has_matching_tab);
  EXPECT_TRUE(updated_map[kSameDocUrl].has_matching_tab);
  EXPECT_EQ(updated_map[kSameDocUrl].android_tab_id, kTabId);
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kInitialUrl, &input));
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kSameDocUrl, &input));
}

TEST_F(TabMatcherAndroidTest,
       FindMatchingTabs_UpdatesAfterBackAndForwardNavigation) {
  constexpr int kTabId = 45;
  const GURL kFirstUrl("https://www.wikipedia.org/");
  const GURL kSecondUrl("https://www.google.com/");

  std::unique_ptr<TabAndroid> tab = CreateTabWithWebContents(kTabId);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kFirstUrl);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kSecondUrl);

  TestTabMatcherAndroid matcher(nullptr, profile(), {tab.get()});
  AutocompleteInput input;

  EXPECT_FALSE(matcher.IsTabOpenWithURL(kFirstUrl, &input));
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kSecondUrl, &input));

  content::NavigationSimulator::GoBack(tab->web_contents());
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kFirstUrl, &input));
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kSecondUrl, &input));

  content::NavigationSimulator::GoForward(tab->web_contents());
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kFirstUrl, &input));
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kSecondUrl, &input));
}

TEST_F(TabMatcherAndroidTest,
       FindMatchingTabs_PendingNavigationDoesNotChangeMatchUntilCommit) {
  constexpr int kTabId = 46;
  const GURL kCommittedUrl("https://www.wikipedia.org/");
  const GURL kPendingUrl("https://www.google.com/");

  std::unique_ptr<TabAndroid> tab = CreateTabWithWebContents(kTabId);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kCommittedUrl);

  TestTabMatcherAndroid matcher(nullptr, profile(), {tab.get()});
  AutocompleteInput input;

  EXPECT_TRUE(matcher.IsTabOpenWithURL(kCommittedUrl, &input));

  // Start a new navigation without committing it yet.
  auto pending_nav = content::NavigationSimulator::CreateBrowserInitiated(
      kPendingUrl, tab->web_contents());
  pending_nav->Start();

  EXPECT_TRUE(matcher.IsTabOpenWithURL(kCommittedUrl, &input));
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kPendingUrl, &input));

  // Once committed, the match should switch to the new URL.
  pending_nav->Commit();
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kCommittedUrl, &input));
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kPendingUrl, &input));
}

TEST_F(TabMatcherAndroidTest,
       FindMatchingTabs_MultipleTabsIsolateNavigationUpdates) {
  constexpr int kTabId1 = 47;
  constexpr int kTabId2 = 48;
  const GURL kUrlA("https://www.wikipedia.org/");
  const GURL kUrlB("https://www.example.com/");
  const GURL kUrlC("https://www.google.com/");

  std::unique_ptr<TabAndroid> tab1 = CreateTabWithWebContents(kTabId1);
  std::unique_ptr<TabAndroid> tab2 = CreateTabWithWebContents(kTabId2);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab1->web_contents(), kUrlA);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab2->web_contents(), kUrlB);

  TestTabMatcherAndroid matcher(nullptr, profile(),
                                {tab1.get(), nullptr, tab2.get()});
  AutocompleteInput input;

  TabMatcher::GURLToTabInfoMap initial_map = {
      {kUrlA, {}}, {kUrlB, {}}, {kUrlC, {}}};
  matcher.FindMatchingTabs(&initial_map, &input);
  EXPECT_TRUE(initial_map[kUrlA].has_matching_tab);
  EXPECT_EQ(initial_map[kUrlA].android_tab_id, kTabId1);
  EXPECT_TRUE(initial_map[kUrlB].has_matching_tab);
  EXPECT_EQ(initial_map[kUrlB].android_tab_id, kTabId2);
  EXPECT_FALSE(initial_map[kUrlC].has_matching_tab);

  // Navigate only tab1 from A -> C; tab2 must remain matched at B.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab1->web_contents(), kUrlC);

  TabMatcher::GURLToTabInfoMap updated_map = {
      {kUrlA, {}}, {kUrlB, {}}, {kUrlC, {}}};
  matcher.FindMatchingTabs(&updated_map, &input);
  EXPECT_FALSE(updated_map[kUrlA].has_matching_tab);
  EXPECT_TRUE(updated_map[kUrlB].has_matching_tab);
  EXPECT_EQ(updated_map[kUrlB].android_tab_id, kTabId2);
  EXPECT_TRUE(updated_map[kUrlC].has_matching_tab);
  EXPECT_EQ(updated_map[kUrlC].android_tab_id, kTabId1);
}

TEST_F(TabMatcherAndroidTest,
       FindMatchingTabs_MatchesCanonicalizedStrippedURL) {
  constexpr int kTabId = 49;
  const GURL kOpenUrl("https://www.wikipedia.org/wiki/Test#section");
  const GURL kCanonicalQueryUrl("http://wikipedia.org/wiki/Test");
  const GURL kNewUrl("https://www.google.com/");

  std::unique_ptr<TabAndroid> tab = CreateTabWithWebContents(kTabId);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kOpenUrl);

  TestTabMatcherAndroid matcher(nullptr, profile(), {tab.get()});
  AutocompleteInput input;

  EXPECT_TRUE(matcher.IsTabOpenWithURL(kCanonicalQueryUrl, &input));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kNewUrl);
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kCanonicalQueryUrl, &input));
}

TEST_F(TabMatcherAndroidTest,
       FindMatchingTabs_UncommittedTabDoesNotMatchUntilCommit) {
  constexpr int kTabId = 50;
  const GURL kTargetUrl("https://www.wikipedia.org/");

  std::unique_ptr<TabAndroid> tab = CreateTabWithWebContents(kTabId);
  TestTabMatcherAndroid matcher(nullptr, profile(), {tab.get()});
  AutocompleteInput input;

  // Before any navigation commits, neither an empty URL nor a target URL should
  // match.
  TabMatcher::GURLToTabInfoMap before_commit = {{GURL(), {}}, {kTargetUrl, {}}};
  matcher.FindMatchingTabs(&before_commit, &input);
  EXPECT_FALSE(before_commit[GURL()].has_matching_tab);
  EXPECT_FALSE(before_commit[kTargetUrl].has_matching_tab);

  // Once the tab commits a URL, it should match.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kTargetUrl);
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kTargetUrl, &input));
}

TEST_F(TabMatcherAndroidTest,
       FindMatchingTabs_UnloadedTabWithoutWebContentsSafeToDestroy) {
  constexpr int kTabId = 51;
  const GURL kTargetUrl("https://www.wikipedia.org/");

  std::unique_ptr<TabAndroid> unloaded_tab =
      TabAndroid::CreateForTesting(profile(), kTabId, /*web_contents=*/nullptr);
  TestTabMatcherAndroid matcher(nullptr, profile(), {unloaded_tab.get()});
  AutocompleteInput input;

  // Attaching AutocompleteClientTabAndroidUserData on an unloaded tab and
  // subsequently destroying the tab without InitWebContents() must not crash or
  // touch destroyed observers.
  TabMatcher::GURLToTabInfoMap lookup_map = {{GURL(), {}}, {kTargetUrl, {}}};
  matcher.FindMatchingTabs(&lookup_map, &input);
  EXPECT_FALSE(lookup_map[GURL()].has_matching_tab);
  EXPECT_FALSE(lookup_map[kTargetUrl].has_matching_tab);
}

TEST_F(TabMatcherAndroidTest,
       FindMatchingTabs_PendingLoadUrlOverridesUnnavigatedWebContents) {
  constexpr int kTabId = 52;
  const GURL kPendingUrl("https://www.wikipedia.org/");

  // Simulate a lazy-loaded background tab with a deferred ContentView: it has
  // an unnavigated WebContents (empty GetLastCommittedURL) alongside pending
  // LoadUrlParams in Java.
  std::unique_ptr<TabAndroid> tab = CreateTabWithWebContents(kTabId);
  TestTabMatcherAndroid matcher(nullptr, profile(), {tab.get()});
  matcher.SetPendingUrl(tab.get(), kPendingUrl);
  AutocompleteInput input;

  TabMatcher::GURLToTabInfoMap lookup_map = {{kPendingUrl, {}}};
  matcher.FindMatchingTabs(&lookup_map, &input);
  EXPECT_TRUE(lookup_map[kPendingUrl].has_matching_tab);
  EXPECT_EQ(lookup_map[kPendingUrl].android_tab_id, kTabId);
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kPendingUrl, &input));
}

TEST_F(TabMatcherAndroidTest,
       FindMatchingTabs_PendingLoadUrlOverridesCommittedWebContents) {
  constexpr int kTabId = 53;
  const GURL kOldUrl("https://www.wikipedia.org/");
  const GURL kSyncedUrl1("https://www.google.com/");
  const GURL kSyncedUrl2("https://www.example.com/");

  // Start with a live tab committed at kOldUrl.
  std::unique_ptr<TabAndroid> tab = CreateTabWithWebContents(kTabId);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kOldUrl);
  TestTabMatcherAndroid matcher(nullptr, profile(), {tab.get()});
  AutocompleteInput input;

  EXPECT_TRUE(matcher.IsTabOpenWithURL(kOldUrl, &input));

  // Simulate TabImpl#discardAndAppendPendingNavigation() Case 3: WebContents
  // stays non-null with GetLastCommittedURL() still at kOldUrl, while
  // mPendingLoadParams points to kSyncedUrl1.
  matcher.SetPendingUrl(tab.get(), kSyncedUrl1);
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kOldUrl, &input));
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kSyncedUrl1, &input));

  // A second pending update clobbers kSyncedUrl1 with kSyncedUrl2.
  matcher.SetPendingUrl(tab.get(), kSyncedUrl2);
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kSyncedUrl1, &input));
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kSyncedUrl2, &input));

  // Once the tab loads and clears mPendingLoadParams, WebContents' committed
  // URL takes over again.
  matcher.ClearPendingUrl(tab.get());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab->web_contents(), kSyncedUrl2);
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kOldUrl, &input));
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kSyncedUrl2, &input));
}

TEST_F(TabMatcherAndroidTest,
       FindMatchingTabs_PendingLoadUrlOverridesUnloadedTabCache) {
  constexpr int kTabId = 54;
  const GURL kPendingUrl("https://www.wikipedia.org/");

  std::unique_ptr<TabAndroid> unloaded_tab =
      TabAndroid::CreateForTesting(profile(), kTabId, /*web_contents=*/nullptr);
  TestTabMatcherAndroid matcher(nullptr, profile(), {unloaded_tab.get()});
  AutocompleteInput input;

  // Prime AutocompleteClientTabAndroidUserData while unloaded with no pending
  // URL.
  EXPECT_FALSE(matcher.IsTabOpenWithURL(kPendingUrl, &input));

  // Setting a pending URL (e.g. discardAndAppendPendingNavigation Case 1) must
  // invalidate and match the new pending URL.
  matcher.SetPendingUrl(unloaded_tab.get(), kPendingUrl);
  EXPECT_TRUE(matcher.IsTabOpenWithURL(kPendingUrl, &input));
}
