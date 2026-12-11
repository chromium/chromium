// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab_list/tab_list_interface.h"

#include "chrome/test/base/platform_browser_test.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

// A helpful matcher for tabs having an expected URL. Since we assume the
// TabInterface works, this is sufficient to meaningfully describe tabs in
// expectations.
MATCHER_P(MatchesTab, expected_url, "") {
  const GURL& actual_url = arg->GetContents()->GetLastCommittedURL();
  bool match = testing::ExplainMatchResult(testing::Eq(expected_url),
                                           actual_url, result_listener);
  if (!match) {
    *result_listener << " Actual URL: " << actual_url;
  }
  return match;
}

class TabListInterfaceBrowserTest : public PlatformBrowserTest {
 public:
  TabListInterfaceBrowserTest() = default;
  TabListInterfaceBrowserTest(const TabListInterfaceBrowserTest&) = delete;
  TabListInterfaceBrowserTest& operator=(const TabListInterfaceBrowserTest&) =
      delete;
  ~TabListInterfaceBrowserTest() override = default;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(TabListInterfaceBrowserTest, GetTab) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  tabs::TabInterface* initial_tab = tab_list->GetTab(0);
  ASSERT_TRUE(initial_tab);
  ASSERT_TRUE(content::NavigateToURL(initial_tab->GetContents(), url1));

  tabs::TabInterface* opened_tab =
      tab_list->OpenTab(url2, /*index=*/-1, /*foreground=*/true);
  ASSERT_TRUE(opened_tab);
  ASSERT_TRUE(content::WaitForLoadStop(opened_tab->GetContents()));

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
  tabs::TabInterface* tab =
      tab_list->OpenTab(GURL("about:blank"), /*index=*/-1, /*foreground=*/true);
  ASSERT_TRUE(tab);
  ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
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
  ASSERT_TRUE(embedded_test_server()->Start());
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
  tabs::TabInterface* tab2 =
      tab_list->OpenTab(url2, /*index=*/-1, /*foreground=*/true);
  ASSERT_TRUE(tab2);
  ASSERT_TRUE(content::WaitForLoadStop(tab2->GetContents()));

  tabs::TabInterface* tab3 =
      tab_list->OpenTab(url3, /*index=*/-1, /*foreground=*/true);
  ASSERT_TRUE(tab3);
  ASSERT_TRUE(content::WaitForLoadStop(tab3->GetContents()));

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

  tabs::TabInterface* opened_tab =
      tab_list->OpenTab(GURL("about:blank"), /*index=*/-1, /*foreground=*/true);
  ASSERT_TRUE(opened_tab);
  ASSERT_TRUE(content::WaitForLoadStop(opened_tab->GetContents()));
  EXPECT_EQ(2, tab_list->GetTabCount());

  tabs::TabInterface* tab_to_close = tab_list->GetActiveTab();
  ASSERT_TRUE(tab_to_close);

  tab_list->CloseTab(tab_to_close->GetHandle());
  EXPECT_EQ(1, tab_list->GetTabCount());
}
