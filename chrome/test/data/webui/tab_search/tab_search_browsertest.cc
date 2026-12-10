// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "content/public/test/browser_test.h"

class TabSearchTest : public WebUIMochaBrowserTest {
 protected:
  TabSearchTest() { set_test_loader_host(chrome::kChromeUITabSearchHost); }
};

IN_PROC_BROWSER_TEST_F(TabSearchTest, PageRenderingAndSearch) {
  RunTest("tab_search/tab_search_page_test.js",
          "runMochaSuite('TabSearchPageRenderingAndSearchTest')");
}

IN_PROC_BROWSER_TEST_F(TabSearchTest, PageNavigationAndUpdates) {
  RunTest("tab_search/tab_search_page_test.js",
          "runMochaSuite('TabSearchPageNavigationAndUpdatesTest')");
}

IN_PROC_BROWSER_TEST_F(TabSearchTest, PageActionsAndSorting) {
  RunTest("tab_search/tab_search_page_test.js",
          "runMochaSuite('TabSearchPageActionsAndSortingTest')");
}

IN_PROC_BROWSER_TEST_F(TabSearchTest, PageSplitAndA11y) {
  RunTest("tab_search/tab_search_page_test.js",
          "runMochaSuite('TabSearchPageSplitAndA11yTest')");
}

IN_PROC_BROWSER_TEST_F(TabSearchTest, Search) {
  RunTest("tab_search/search_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(TabSearchTest, SelectableLazyList) {
  RunTest("tab_search/selectable_lazy_list_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(TabSearchTest, MediaTabs) {
  RunTest("tab_search/tab_search_media_tabs_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(TabSearchTest, SplitItem) {
  RunTest("tab_search/tab_search_split_item_test.js", "mocha.run()");
}
