// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab_list/tab_list_interface.h"

#include <algorithm>
#include <deque>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"
#include "chrome/browser/tab_list/tab_removed_reason.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/range/range.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"  // nogncheck
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_sync_service_initialized_observer.h"
#endif

namespace {

// Represents an event reported via `TabListInterfaceObserver`.
struct Event {
  enum class Type {
    TAB_ADDED,
    ACTIVE_TAB_CHANGED,
    TAB_REMOVED,
    TAB_MOVED,
  };

  Event(Type type, tabs::TabInterface* tab)
      : type(type),
        tab(tab),
        tab_url(tab && tab->GetContents()
                    ? tab->GetContents()->GetLastCommittedURL()
                    : GURL()) {}

  Type type;
  raw_ptr<tabs::TabInterface> tab = nullptr;

  // The URL of the tab at the time of the event. This is stored separately
  // because `tab` may be null (for removed tabs) or destroyed later.
  GURL tab_url;

  // Used for TAB_MOVED events.
  int from_index = -1;
  int to_index = -1;
};

// A fake implementation of TabListInterfaceObserver that records callback
// invocations as `Event`s.
class FakeObserver : public TabListInterfaceObserver {
 public:
  explicit FakeObserver(TabListInterface* tab_list) {
    observation_.Observe(tab_list);
  }

  // Reads an event of the specified type, discarding events of other types
  // reported before the event.
  Event ReadEvent(Event::Type type) {
    while (true) {
      CHECK(!events_.empty()) << "No event of the specified type reported";
      Event event = std::move(events_.front());
      events_.pop_front();
      if (event.type == type) {
        return event;
      }
    }
  }

  bool HasEvent(Event::Type type) const {
    return std::ranges::any_of(
        events_, [type](const Event& event) { return event.type == type; });
  }

  // TabListInterfaceObserver:
  void OnTabAdded(TabListInterface& tab_list,
                  tabs::TabInterface* tab,
                  int index) override {
    events_.emplace_back(Event::Type::TAB_ADDED, tab);
  }

  void OnActiveTabChanged(TabListInterface& tab_list,
                          tabs::TabInterface* tab) override {
    events_.emplace_back(Event::Type::ACTIVE_TAB_CHANGED, tab);
  }

  void OnTabRemoved(TabListInterface& tab_list,
                    tabs::TabInterface* tab,
                    TabRemovedReason removed_reason) override {
    // TODO(crbug.com/596069044): Record and assert `removed_reason` once
    // desktop and Android report the same reason for DetachWebContents().
    Event event(Event::Type::TAB_REMOVED, tab);

    // The tab may be destroyed after removal, so we avoid accessing it later.
    event.tab = nullptr;
    events_.push_back(std::move(event));
  }

  void OnTabMoved(TabListInterface& tab_list,
                  tabs::TabInterface* tab,
                  int from_index,
                  int to_index) override {
    Event event(Event::Type::TAB_MOVED, tab);
    event.from_index = from_index;
    event.to_index = to_index;
    events_.push_back(std::move(event));
  }

 private:
  std::deque<Event> events_;
  base::ScopedObservation<TabListInterface, TabListInterfaceObserver>
      observation_{this};
};

// A helpful matcher for tabs having an expected URL. Since we assume the
// TabInterface works, this is sufficient to meaningfully describe tabs in
// expectations.
MATCHER_P(MatchesTab, expected_url, "") {
  if (!arg) {
    *result_listener << "Tab is null";
    return false;
  }
  content::WebContents* contents = arg->GetContents();
  if (!contents) {
    *result_listener << "Tab has no WebContents";
    return false;
  }
  const GURL& actual_url = contents->GetLastCommittedURL();
  bool match = testing::ExplainMatchResult(testing::Eq(expected_url),
                                           actual_url, result_listener);
  if (!match) {
    *result_listener << " Actual URL: " << actual_url;
  }
  return match;
}

// A helpful matcher for tabs having an expected URL and group membership.
MATCHER_P2(MatchesTabInGroup, expected_url, expected_group, "") {
  bool url_match = testing::ExplainMatchResult(MatchesTab(expected_url), arg,
                                               result_listener);
  if (!arg) {
    return false;
  }
  const std::optional<tab_groups::TabGroupId> actual_group = arg->GetGroup();
  bool group_match = testing::ExplainMatchResult(testing::Eq(expected_group),
                                                 actual_group, result_listener);
  if (!group_match) {
    *result_listener << " Actual group: "
                     << (actual_group ? actual_group->ToString() : "none");
  }
  return url_match && group_match;
}

class TabListInterfaceBrowserTest : public PlatformBrowserTest {
 public:
  TabListInterfaceBrowserTest() = default;
  TabListInterfaceBrowserTest(const TabListInterfaceBrowserTest&) = delete;
  TabListInterfaceBrowserTest& operator=(const TabListInterfaceBrowserTest&) =
      delete;
  ~TabListInterfaceBrowserTest() override = default;

  void SetUpOnMainThread() override {
    PlatformBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
#if !BUILDFLAG(IS_ANDROID)
    // On desktop, wait for TabGroupSyncService to finish initializing so
    // TabStripModel-to-sync observations do not race tab group mutations;
    // the WaitForTabGroupSyncServiceInitialized helper is desktop-only.
    ASSERT_TRUE(tab_groups::WaitForTabGroupSyncServiceInitialized(
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(GetProfile())));
#endif
  }

 protected:
  // Opens a tab at `index` and waits for its initial load to complete.
  tabs::TabInterface& OpenTabAndWait(const GURL& url,
                                     int index = -1,
                                     bool foreground = true) {
    TabListInterface* tab_list = GetTabListInterface();
    CHECK(tab_list);
    tabs::TabInterface* tab = tab_list->OpenTab(url, index, foreground);
    CHECK(tab);
    content::WebContents* contents = tab->GetContents();
    CHECK(contents);
    EXPECT_TRUE(content::WaitForLoadStop(contents));
    return *tab;
  }

  // Navigates the initial tab and opens additional background tabs so there are
  // `count` tabs with distinct URLs in order.
  std::vector<GURL> SetupTabs(int count) {
    CHECK_GE(count, 1);
    TabListInterface* tab_list = GetTabListInterface();
    CHECK(tab_list);

    std::vector<GURL> urls;
    urls.reserve(count);
    for (int i = 0; i < count; ++i) {
      urls.push_back(embedded_test_server()->GetURL(
          base::StringPrintf("/title1.html?%d", i)));
    }

    tabs::TabInterface* initial_tab = tab_list->GetTab(0);
    CHECK(initial_tab);
    CHECK(content::NavigateToURL(initial_tab->GetContents(), urls[0]));
    for (int i = 1; i < count; ++i) {
      OpenTabAndWait(urls[i], /*index=*/-1, /*foreground=*/false);
    }
    return urls;
  }
};

}  // namespace

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, GetTab) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  tabs::TabInterface* initial_tab = tab_list->GetTab(0);
  ASSERT_TRUE(initial_tab);
  ASSERT_TRUE(content::NavigateToURL(initial_tab->GetContents(), url1));

  OpenTabAndWait(url2);

  tabs::TabInterface* tab1 = tab_list->GetTab(0);
  ASSERT_TRUE(tab1);
  EXPECT_THAT(tab1, MatchesTab(url1));

  tabs::TabInterface* tab2 = tab_list->GetTab(1);
  ASSERT_TRUE(tab2);
  EXPECT_THAT(tab2, MatchesTab(url2));
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, ActivateTab) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  EXPECT_EQ(0, tab_list->GetActiveIndex());

  // Add a second tab, which should be active (it opens in the foreground).
  OpenTabAndWait(GURL("about:blank"));
  ASSERT_EQ(2, tab_list->GetTabCount());
  EXPECT_EQ(1, tab_list->GetActiveIndex());

  // Focus the first tab.
  tabs::TabInterface* tab0 = tab_list->GetTab(0);
  ASSERT_TRUE(tab0);
  tab_list->ActivateTab(tab0->GetHandle());
  EXPECT_EQ(0, tab_list->GetActiveIndex());

  // (Re)-Focus the second tab.
  tabs::TabInterface* tab1 = tab_list->GetTab(1);
  ASSERT_TRUE(tab1);
  tab_list->ActivateTab(tab1->GetHandle());
  EXPECT_EQ(1, tab_list->GetActiveIndex());
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, GetAllTabs) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  // Navigate the initial tab to `url1`. This should be the only tab initially.
  tabs::TabInterface* tab1 = tab_list->GetTab(0);
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url1));
  EXPECT_THAT(tab_list->GetAllTabs(), testing::ElementsAre(MatchesTab(url1)));

  // Open two more tabs, for a total of three. All should be returned (in
  // order).
  OpenTabAndWait(url2);
  OpenTabAndWait(url3);

  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTab(url1), MatchesTab(url2),
                                   MatchesTab(url3)));
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, PinAndUnpin) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  tabs::TabInterface* tab = tab_list->GetActiveTab();
  ASSERT_TRUE(tab);

  EXPECT_FALSE(tab->IsPinned());

  tab_list->PinTab(tab->GetHandle());
  EXPECT_TRUE(tab->IsPinned());

  tab_list->UnpinTab(tab->GetHandle());
  EXPECT_FALSE(tab->IsPinned());
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, CloseTab) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  EXPECT_EQ(1, tab_list->GetTabCount());

  OpenTabAndWait(GURL("about:blank"));
  EXPECT_EQ(2, tab_list->GetTabCount());

  tabs::TabInterface* tab_to_close = tab_list->GetActiveTab();
  ASSERT_TRUE(tab_to_close);

  tab_list->CloseTab(tab_to_close->GetHandle());
  EXPECT_EQ(1, tab_list->GetTabCount());
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, GetOpenerForTab) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  tabs::TabInterface* tab0 = tab_list->GetTab(0);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(content::NavigateToURL(tab0->GetContents(), url1));
  tabs::TabInterface& tab1 = OpenTabAndWait(url2);

  // Focus the first tab.
  tab_list->ActivateTab(tab0->GetHandle());
  EXPECT_EQ(0, tab_list->GetActiveIndex());

  // Set and verify opener for the first tab.
  tab_list->SetOpenerForTab(tab0->GetHandle(), tab1.GetHandle());
  EXPECT_THAT(tab_list->GetOpenerForTab(tab0->GetHandle()), MatchesTab(url2));
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, GetActiveTab) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  // Navigate to `url1`. This should be the only tab, initially.
  tabs::TabInterface* initial_tab = tab_list->GetTab(0);
  ASSERT_TRUE(initial_tab);
  ASSERT_TRUE(content::NavigateToURL(initial_tab->GetContents(), url1));
  EXPECT_THAT(tab_list->GetActiveTab(), MatchesTab(url1));

  // Open a new tab in the background. The active tab should be unchanged.
  OpenTabAndWait(url2, /*index=*/-1, /*foreground=*/false);
  EXPECT_THAT(tab_list->GetActiveTab(), MatchesTab(url1));

  // Open a new tab in the foreground. Now, the active tab should be the new
  // tab.
  OpenTabAndWait(url3, /*index=*/-1, /*foreground=*/true);
  EXPECT_THAT(tab_list->GetActiveTab(), MatchesTab(url3));
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, DetachWebContents) {
  const GURL url = embedded_test_server()->GetURL("/title1.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);
  EXPECT_EQ(1, tab_list->GetTabCount());

  OpenTabAndWait(url);
  EXPECT_EQ(2, tab_list->GetTabCount());

  tabs::TabInterface* tab_to_detach = tab_list->GetActiveTab();
  ASSERT_TRUE(tab_to_detach);
  content::WebContents* expected_contents = tab_to_detach->GetContents();

  std::unique_ptr<content::WebContents> detached_contents =
      tab_list->DetachWebContents(tab_to_detach->GetHandle());

  EXPECT_EQ(1, tab_list->GetTabCount());
  EXPECT_TRUE(detached_contents);
  EXPECT_EQ(expected_contents, detached_contents.get());
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, MoveTab) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  // Open three tabs.
  tabs::TabInterface* tab0 = tab_list->GetTab(0);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(content::NavigateToURL(tab0->GetContents(), url1));
  OpenTabAndWait(url2);
  OpenTabAndWait(url3);

  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTab(url1), MatchesTab(url2),
                                   MatchesTab(url3)));

  // Move the first tab to the end.
  tabs::TabInterface* tab_to_move = tab_list->GetTab(0);
  ASSERT_TRUE(tab_to_move);
  tab_list->MoveTab(tab_to_move->GetHandle(), 2);
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTab(url2), MatchesTab(url3),
                                   MatchesTab(url1)));

  // Move the new first tab (originally second) to the middle.
  tab_to_move = tab_list->GetTab(0);
  ASSERT_TRUE(tab_to_move);
  tab_list->MoveTab(tab_to_move->GetHandle(), 1);
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTab(url3), MatchesTab(url2),
                                   MatchesTab(url1)));
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, OpenTab) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");
  const GURL url4 = embedded_test_server()->GetURL("/simple.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  tabs::TabInterface* initial_tab = tab_list->GetTab(0);
  ASSERT_TRUE(initial_tab);
  ASSERT_TRUE(content::NavigateToURL(initial_tab->GetContents(), url1));

  // Open a tab at the start of the tab strip.
  OpenTabAndWait(url2, /*index=*/0);
  EXPECT_EQ(0, tab_list->GetActiveIndex());
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTab(url2), MatchesTab(url1)));

  // Open a tab at the end of the tab strip by specifying -1 as the index.
  OpenTabAndWait(url3, /*index=*/-1);
  EXPECT_EQ(2, tab_list->GetActiveIndex());
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTab(url2), MatchesTab(url1),
                                   MatchesTab(url3)));

  // Open a tab at the end of the tab strip by specifying the tab strip size
  // as the index.
  OpenTabAndWait(url4, tab_list->GetTabCount());
  EXPECT_EQ(3, tab_list->GetActiveIndex());
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTab(url2), MatchesTab(url1),
                                   MatchesTab(url3), MatchesTab(url4)));
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, InsertWebContentsAt) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  for (int i = 0; i < 2; ++i) {
    OpenTabAndWait(GURL("about:blank"), /*index=*/-1, /*foreground=*/false);
  }
  ASSERT_EQ(3, tab_list->GetTabCount());

  // Insert WebContents to a new tab.
  auto web_contents =
      content::WebContents::Create(content::WebContents::CreateParams(
          GetProfile(), content::SiteInstance::Create(GetProfile())));
  auto* web_contents_ptr = web_contents.get();
  tabs::TabInterface* new_tab = tab_list->InsertWebContentsAt(
      2, std::move(web_contents), /*should_pin=*/false, std::nullopt);

  // Now we should have 4 tabs.
  EXPECT_EQ(4, tab_list->GetTabCount());
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(new_tab, tab_list->GetTab(2));
  EXPECT_EQ(web_contents_ptr, new_tab->GetContents());
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, HighlightTabs) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");
  const GURL url4 = embedded_test_server()->GetURL("/simple.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  // Create four tabs: initially the tab with `url4` is active.
  tabs::TabInterface* tab0 = tab_list->GetTab(0);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(content::NavigateToURL(tab0->GetContents(), url1));
  tabs::TabInterface& tab1 = OpenTabAndWait(url2);
  tabs::TabInterface& tab2 = OpenTabAndWait(url3);
  OpenTabAndWait(url4);

  EXPECT_EQ(3, tab_list->GetActiveIndex());

  // Initially, only the active tab is selected.
  EXPECT_FALSE(tab_list->GetTab(0)->IsSelected());
  EXPECT_FALSE(tab_list->GetTab(1)->IsSelected());
  EXPECT_FALSE(tab_list->GetTab(2)->IsSelected());
  EXPECT_TRUE(tab_list->GetTab(3)->IsSelected());
  EXPECT_THAT(tab_list->GetHighlightedTabs(),
              testing::ElementsAre(MatchesTab(url4)));

  // Select the tabs with `url1` and `url2` and make the tab with `url2` the
  // active tab.
  tab_list->HighlightTabs(tab1.GetHandle(),
                          {tab0->GetHandle(), tab1.GetHandle()});

  EXPECT_EQ(1, tab_list->GetActiveIndex());

  // Verify that only tab indices 0 and 1 are selected.
  EXPECT_TRUE(tab_list->GetTab(0)->IsSelected());
  EXPECT_TRUE(tab_list->GetTab(1)->IsSelected());
  EXPECT_FALSE(tab_list->GetTab(2)->IsSelected());
  EXPECT_FALSE(tab_list->GetTab(3)->IsSelected());
  EXPECT_THAT(tab_list->GetHighlightedTabs(),
              testing::ElementsAre(MatchesTab(url1), MatchesTab(url2)));

  // Highlight non-contiguous tabs and verify ascending strip index order.
  tab_list->HighlightTabs(tab2.GetHandle(),
                          {tab0->GetHandle(), tab2.GetHandle()});
  EXPECT_THAT(tab_list->GetHighlightedTabs(),
              testing::ElementsAre(MatchesTab(url1), MatchesTab(url3)));
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest,
                       Observer_OnTabAddedAndActiveTabChanged) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  // Navigate to `url1` in the current tab before observing so `observer` only
  // sees the tab-open events below.
  tabs::TabInterface* tab0 = tab_list->GetTab(0);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(content::NavigateToURL(tab0->GetContents(), url1));

  FakeObserver observer(tab_list);

  // Open a new tab in the background. It should emit TAB_ADDED without
  // changing the active tab.
  OpenTabAndWait(url2, /*index=*/-1, /*foreground=*/false);
  EXPECT_FALSE(observer.HasEvent(Event::Type::ACTIVE_TAB_CHANGED));
  EXPECT_THAT(observer.ReadEvent(Event::Type::TAB_ADDED).tab, MatchesTab(url2));

  // Open a new tab in the foreground. It should emit both TAB_ADDED and
  // ACTIVE_TAB_CHANGED.
  OpenTabAndWait(url3, /*index=*/-1, /*foreground=*/true);
  EXPECT_THAT(observer.ReadEvent(Event::Type::TAB_ADDED).tab, MatchesTab(url3));
  // TODO(crbug.com/596070099): Assert there is exactly one ACTIVE_TAB_CHANGED
  // event once Android stops notifying twice for a foreground OpenTab().
  EXPECT_THAT(observer.ReadEvent(Event::Type::ACTIVE_TAB_CHANGED).tab,
              MatchesTab(url3));
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, Observer_OnTabRemoved) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  // Navigate to `url1` in the current tab.
  tabs::TabInterface* tab0 = tab_list->GetTab(0);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(content::NavigateToURL(tab0->GetContents(), url1));

  // Open a new tab in the background.
  tabs::TabInterface& tab1 =
      OpenTabAndWait(url2, /*index=*/-1, /*foreground=*/false);

  FakeObserver observer(tab_list);

  // Close the second tab.
  tab_list->CloseTab(tab1.GetHandle());

  // We should have received one TAB_REMOVED event corresponding to the second
  // tab.
  EXPECT_EQ(url2, observer.ReadEvent(Event::Type::TAB_REMOVED).tab_url);
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, Observer_OnTabMoved) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  // Navigate to `url1` in the current tab.
  tabs::TabInterface* tab0 = tab_list->GetTab(0);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(content::NavigateToURL(tab0->GetContents(), url1));

  // Open two new tabs in the background.
  OpenTabAndWait(url2, /*index=*/-1, /*foreground=*/false);
  OpenTabAndWait(url3, /*index=*/-1, /*foreground=*/false);

  FakeObserver observer(tab_list);

  // Move the first tab to the end.
  tab_list->MoveTab(tab0->GetHandle(), 2);

  // We should have received one TAB_MOVED event corresponding to the first tab.
  auto event = observer.ReadEvent(Event::Type::TAB_MOVED);
  EXPECT_EQ(url1, event.tab_url);
  EXPECT_EQ(0, event.from_index);
  EXPECT_EQ(2, event.to_index);
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, DuplicateTab) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  tabs::TabInterface* tab0 = tab_list->GetTab(0);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(content::NavigateToURL(tab0->GetContents(), url1));
  OpenTabAndWait(url2);

  EXPECT_EQ(2, tab_list->GetTabCount());

  // Duplicate the first tab.
  tabs::TabInterface* tab_to_duplicate = tab_list->GetTab(0);
  ASSERT_TRUE(tab_to_duplicate);
  tab_list->DuplicateTab(tab_to_duplicate->GetHandle());

  // There should now be three tabs, with the duplicated tab inserted next to
  // the original.
  EXPECT_EQ(3, tab_list->GetTabCount());
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTab(url1), MatchesTab(url1),
                                   MatchesTab(url2)));
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, DiscardTab) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  tabs::TabInterface& background_tab =
      OpenTabAndWait(url1, /*index=*/-1, /*foreground=*/false);
  EXPECT_EQ(2, tab_list->GetTabCount());
  EXPECT_EQ(0, tab_list->GetActiveIndex());

  // Check that the second tab is not discarded (yet).
  EXPECT_FALSE(background_tab.GetContents()->WasDiscarded());

  // Discard the second tab.
  content::WebContents* discarded_contents =
      tab_list->DiscardTab(background_tab.GetHandle());

  // The second tab should now be discarded.
  ASSERT_TRUE(discarded_contents);
  EXPECT_EQ(tab_list->GetTab(1)->GetContents(), discarded_contents);
  EXPECT_TRUE(discarded_contents->WasDiscarded());
}

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, AddTabsToGroup) {
  std::vector<GURL> urls = SetupTabs(3);

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTabInGroup(urls[0], std::nullopt),
                                   MatchesTabInGroup(urls[1], std::nullopt),
                                   MatchesTabInGroup(urls[2], std::nullopt)));

  std::optional<tab_groups::TabGroupId> group_id = tab_list->AddTabsToGroup(
      /*group_id=*/std::nullopt,
      {tab_list->GetTab(0)->GetHandle(), tab_list->GetTab(2)->GetHandle()});
  ASSERT_TRUE(group_id.has_value());
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTabInGroup(urls[0], group_id),
                                   MatchesTabInGroup(urls[2], group_id),
                                   MatchesTabInGroup(urls[1], std::nullopt)));

  // Note: `urls[1]` is now at index 2 after the `AddTabsToGroup` call above.
  std::optional<tab_groups::TabGroupId> second_call_group_id =
      tab_list->AddTabsToGroup(group_id, {tab_list->GetTab(2)->GetHandle()});
  EXPECT_EQ(group_id, second_call_group_id);
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTabInGroup(urls[0], group_id),
                                   MatchesTabInGroup(urls[2], group_id),
                                   MatchesTabInGroup(urls[1], group_id)));
}

// Test that calling AddTabsToGroup with a nonexistent ID is a no-op.
IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest,
                       AddTabsToGroup_NonexistentGroupID) {
  std::vector<GURL> urls = SetupTabs(1);

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTabInGroup(urls[0], std::nullopt)));

  // Add the tab to a group then ungroup it. This is done to save the `group_id`
  // which then points to a nonexistent tab group after the ungroup call.
  std::optional<tab_groups::TabGroupId> group_id = tab_list->AddTabsToGroup(
      /*group_id=*/std::nullopt, {tab_list->GetTab(0)->GetHandle()});
  ASSERT_TRUE(group_id.has_value());
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTabInGroup(urls[0], group_id)));

  tab_list->Ungroup({tab_list->GetTab(0)->GetHandle()});
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTabInGroup(urls[0], std::nullopt)));

  // Trying to add the tab to the now invalid `group_id` should be a no-op.
  std::optional<tab_groups::TabGroupId> second_call_group_id =
      tab_list->AddTabsToGroup(group_id, {tab_list->GetTab(0)->GetHandle()});
  EXPECT_FALSE(second_call_group_id.has_value());
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTabInGroup(urls[0], std::nullopt)));
}

// TODO(crbug.com/597421840): Move TabListBridgeBrowserTest.Ungroup here once
// Android keeps the relative order of multiple ungrouped tabs.

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, SetTabGroupVisualData) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  // Create a group out of the first and only tab.
  std::optional<tab_groups::TabGroupId> group_id =
      tab_list->CreateTabGroup({tab_list->GetTab(0)->GetHandle()});
  ASSERT_TRUE(group_id.has_value());

  // Change the visual data for the group.
  tab_groups::TabGroupVisualData data(u"Title",
                                      tab_groups::TabGroupColorId::kBlue);
  tab_list->SetTabGroupVisualData(*group_id, data);

  // The visual data changed.
  std::optional<tab_groups::TabGroupVisualData> new_data =
      tab_list->GetTabGroupVisualData(*group_id);
  ASSERT_TRUE(new_data.has_value());
  EXPECT_EQ(u"Title", new_data->title());
  EXPECT_EQ(tab_groups::TabGroupColorId::kBlue, new_data->color());
}

// Tests moving a tab group to valid indices only.
IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, MoveGroupTo) {
  std::vector<GURL> urls = SetupTabs(10);

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  std::optional<tab_groups::TabGroupId> first_group_id =
      tab_list->AddTabsToGroup(
          /*group_id=*/std::nullopt,
          {tab_list->GetTab(0)->GetHandle(), tab_list->GetTab(1)->GetHandle(),
           tab_list->GetTab(2)->GetHandle()});
  ASSERT_TRUE(first_group_id.has_value());
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTabInGroup(urls[0], first_group_id),
                                   MatchesTabInGroup(urls[1], first_group_id),
                                   MatchesTabInGroup(urls[2], first_group_id),
                                   MatchesTabInGroup(urls[3], std::nullopt),
                                   MatchesTabInGroup(urls[4], std::nullopt),
                                   MatchesTabInGroup(urls[5], std::nullopt),
                                   MatchesTabInGroup(urls[6], std::nullopt),
                                   MatchesTabInGroup(urls[7], std::nullopt),
                                   MatchesTabInGroup(urls[8], std::nullopt),
                                   MatchesTabInGroup(urls[9], std::nullopt)));

  // Move the tab group to the right by 1.
  tab_list->MoveGroupTo(*first_group_id, 1);
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTabInGroup(urls[3], std::nullopt),
                                   MatchesTabInGroup(urls[0], first_group_id),
                                   MatchesTabInGroup(urls[1], first_group_id),
                                   MatchesTabInGroup(urls[2], first_group_id),
                                   MatchesTabInGroup(urls[4], std::nullopt),
                                   MatchesTabInGroup(urls[5], std::nullopt),
                                   MatchesTabInGroup(urls[6], std::nullopt),
                                   MatchesTabInGroup(urls[7], std::nullopt),
                                   MatchesTabInGroup(urls[8], std::nullopt),
                                   MatchesTabInGroup(urls[9], std::nullopt)));

  // Group the tabs [6, 7] and [8, 9], then move `first_group_id` between them.
  std::optional<tab_groups::TabGroupId> second_group_id =
      tab_list->AddTabsToGroup(
          /*group_id=*/std::nullopt,
          {tab_list->GetTab(8)->GetHandle(), tab_list->GetTab(9)->GetHandle()});
  std::optional<tab_groups::TabGroupId> third_group_id =
      tab_list->AddTabsToGroup(
          /*group_id=*/std::nullopt,
          {tab_list->GetTab(6)->GetHandle(), tab_list->GetTab(7)->GetHandle()});
  ASSERT_TRUE(second_group_id.has_value());
  ASSERT_TRUE(third_group_id.has_value());
  EXPECT_THAT(
      tab_list->GetAllTabs(),
      testing::ElementsAre(MatchesTabInGroup(urls[3], std::nullopt),
                           MatchesTabInGroup(urls[0], first_group_id),
                           MatchesTabInGroup(urls[1], first_group_id),
                           MatchesTabInGroup(urls[2], first_group_id),
                           MatchesTabInGroup(urls[4], std::nullopt),
                           MatchesTabInGroup(urls[5], std::nullopt),
                           MatchesTabInGroup(urls[6], third_group_id),
                           MatchesTabInGroup(urls[7], third_group_id),
                           MatchesTabInGroup(urls[8], second_group_id),
                           MatchesTabInGroup(urls[9], second_group_id)));

  tab_list->MoveGroupTo(*first_group_id, 5);
  EXPECT_THAT(
      tab_list->GetAllTabs(),
      testing::ElementsAre(MatchesTabInGroup(urls[3], std::nullopt),
                           MatchesTabInGroup(urls[4], std::nullopt),
                           MatchesTabInGroup(urls[5], std::nullopt),
                           MatchesTabInGroup(urls[6], third_group_id),
                           MatchesTabInGroup(urls[7], third_group_id),
                           MatchesTabInGroup(urls[0], first_group_id),
                           MatchesTabInGroup(urls[1], first_group_id),
                           MatchesTabInGroup(urls[2], first_group_id),
                           MatchesTabInGroup(urls[8], second_group_id),
                           MatchesTabInGroup(urls[9], second_group_id)));
  EXPECT_EQ(gfx::Range(3, 5), tab_list->GetTabGroupTabIndices(*third_group_id));
  EXPECT_EQ(gfx::Range(5, 8), tab_list->GetTabGroupTabIndices(*first_group_id));
  EXPECT_EQ(gfx::Range(8, 10),
            tab_list->GetTabGroupTabIndices(*second_group_id));
}

// Tests moving a tab group to the middle of another group, where the closest
// valid index will be used. Two cases are covered here, while the remaining two
// stay in TabListBridgeBrowserTest until Android matches desktop behavior.
IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest,
                       MoveGroupTo_MiddleOfGroup_Right) {
  std::vector<GURL> urls = SetupTabs(10);

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  std::optional<tab_groups::TabGroupId> first_group_id =
      tab_list->AddTabsToGroup(
          /*group_id=*/std::nullopt,
          {tab_list->GetTab(0)->GetHandle(), tab_list->GetTab(1)->GetHandle(),
           tab_list->GetTab(2)->GetHandle()});
  ASSERT_TRUE(first_group_id.has_value());

  std::optional<tab_groups::TabGroupId> second_group_id =
      tab_list->AddTabsToGroup(
          /*group_id=*/std::nullopt,
          {tab_list->GetTab(5)->GetHandle(), tab_list->GetTab(6)->GetHandle(),
           tab_list->GetTab(7)->GetHandle(), tab_list->GetTab(8)->GetHandle(),
           tab_list->GetTab(9)->GetHandle()});
  ASSERT_TRUE(second_group_id.has_value());

  // Attempt to move the tab group rightwards to index 4, but the closest valid
  // index is 2 so the moved group will end up just to the left of the other
  // group.
  tab_list->MoveGroupTo(*first_group_id, 4);
  EXPECT_THAT(
      tab_list->GetAllTabs(),
      testing::ElementsAre(MatchesTabInGroup(urls[3], std::nullopt),
                           MatchesTabInGroup(urls[4], std::nullopt),
                           MatchesTabInGroup(urls[0], first_group_id),
                           MatchesTabInGroup(urls[1], first_group_id),
                           MatchesTabInGroup(urls[2], first_group_id),
                           MatchesTabInGroup(urls[5], second_group_id),
                           MatchesTabInGroup(urls[6], second_group_id),
                           MatchesTabInGroup(urls[7], second_group_id),
                           MatchesTabInGroup(urls[8], second_group_id),
                           MatchesTabInGroup(urls[9], second_group_id)));
}

// TODO(crbug.com/597421839): Move the MoveGroupTo_MiddleOfGroup_Right2 and
// MoveGroupTo_MiddleOfGroup_Left cases from TabListBridgeBrowserTest here once
// Android places the group on the same side of the other group as desktop.

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest,
                       MoveGroupTo_MiddleOfGroup_Left2) {
  std::vector<GURL> urls = SetupTabs(10);

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  std::optional<tab_groups::TabGroupId> first_group_id =
      tab_list->AddTabsToGroup(
          /*group_id=*/std::nullopt,
          {tab_list->GetTab(1)->GetHandle(), tab_list->GetTab(2)->GetHandle(),
           tab_list->GetTab(3)->GetHandle()});
  ASSERT_TRUE(first_group_id.has_value());

  std::optional<tab_groups::TabGroupId> second_group_id =
      tab_list->AddTabsToGroup(
          /*group_id=*/std::nullopt,
          {tab_list->GetTab(6)->GetHandle(), tab_list->GetTab(7)->GetHandle(),
           tab_list->GetTab(8)->GetHandle()});
  ASSERT_TRUE(second_group_id.has_value());

  // Attempt to move the tab group leftwards to index 3, but the closest valid
  // index is 4 so the moved group will end up just to the right of the other
  // group.
  tab_list->MoveGroupTo(*second_group_id, 3);
  EXPECT_THAT(tab_list->GetAllTabs(),
              testing::ElementsAre(MatchesTabInGroup(urls[0], std::nullopt),
                                   MatchesTabInGroup(urls[1], first_group_id),
                                   MatchesTabInGroup(urls[2], first_group_id),
                                   MatchesTabInGroup(urls[3], first_group_id),
                                   MatchesTabInGroup(urls[6], second_group_id),
                                   MatchesTabInGroup(urls[7], second_group_id),
                                   MatchesTabInGroup(urls[8], second_group_id),
                                   MatchesTabInGroup(urls[4], std::nullopt),
                                   MatchesTabInGroup(urls[5], std::nullopt),
                                   MatchesTabInGroup(urls[9], std::nullopt)));
}
