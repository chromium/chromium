// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "build/android_buildflags.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/history_clusters/core/features.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "content/public/test/browser_test.h"

#if BUILDFLAG(IS_DESKTOP_ANDROID)
#include "chrome/browser/flags/android/chrome_feature_list.h"
#endif  // BUILDFLAG(IS_DESKTOP_ANDROID)

class HistoryUIBrowserTest : public WebUIMochaBrowserTest {
 protected:
  HistoryUIBrowserTest() {
    set_test_loader_host(chrome::kChromeUIHistoryHost);
    scoped_feature_list_.InitWithFeatures(
        {
            features::kHistoryPageRefresh,
#if BUILDFLAG(IS_DESKTOP_ANDROID)
            // On Desktop Android the History WebUI is still behind a flag, so
            // the tests have to turn it on themselves.
            chrome::android::kAndroidDesktopWebUiHistory,
#endif  // BUILDFLAG(IS_DESKTOP_ANDROID)
        },
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

using HistoryTest = HistoryUIBrowserTest;

IN_PROC_BROWSER_TEST_F(HistoryTest, Drawer) {
  RunTest("history/history_drawer_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(HistoryTest, Item) {
  RunTest("history/history_item_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(HistoryTest, LinkClick) {
  RunTest("history/link_click_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(HistoryTest, Metrics) {
  RunTest("history/history_metrics_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(HistoryTest, OverflowMenu) {
  RunTest("history/history_overflow_menu_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(HistoryTest, Routing) {
#if BUILDFLAG(IS_ANDROID)
  // History Clusters are disabled on Android.
  RunTest("history/history_routing_test.js",
          "runMochaSuite('routing-test-with-history-clusters-disabled')");
#else
  RunTest("history/history_routing_test.js", "mocha.run()");
#endif
}

IN_PROC_BROWSER_TEST_F(HistoryTest, RoutingWithQueryParam) {
  RunTest("history/history_routing_with_query_param_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(HistoryTest, SyncedTabs) {
#if BUILDFLAG(IS_ANDROID)
  // <history-sync-optin> tests Desktop DICE web-only sign-in promo flows.
  RunTest("history/history_synced_tabs_test.js",
          "runMochaSuite('<history-synced-device-manager>')");
#else
  RunTest("history/history_synced_tabs_test.js", "mocha.run()");
#endif
}

IN_PROC_BROWSER_TEST_F(HistoryTest, Toolbar) {
  RunTest("history/history_toolbar_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(HistoryTest, SearchedLabel) {
  RunTest("history/searched_label_test.js", "mocha.run()");
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
IN_PROC_BROWSER_TEST_F(HistoryTest, HistoryCrossDeviceSigninPromo) {
  RunTest("history/history_cross_device_signin_promo_test.js", "mocha.run()");
}
#endif

IN_PROC_BROWSER_TEST_F(HistoryTest, HistorySideBarFooter) {
  RunTest("history/history_side_bar_footer_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(HistoryTest, HistoryFilterChipsVisibility) {
  RunTest("history/history_app_test.js",
          "runMochaSuite('HistoryFilterChipsVisibility')");
}

IN_PROC_BROWSER_TEST_F(HistoryTest, HistoryFilterChip) {
  RunTest("history/history_filter_chips_test.js", "mocha.run()");
}

#if BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(HistoryTest, HistoryAppTestAndroid) {
  RunTest("history/history_app_test.js",
          "runMochaSuite('HistoryAppTestAndroid')");
}
#endif  // BUILDFLAG(IS_ANDROID)

class HistoryListTest : public HistoryUIBrowserTest {
 protected:
  void RunTestCase(const std::string& testCase) {
    HistoryUIBrowserTest::RunTest(
        "history/history_list_test.js",
        base::StringPrintf("runMochaTest('HistoryListTest', '%s');",
                           testCase.c_str()));
  }
};

IN_PROC_BROWSER_TEST_F(HistoryListTest, IsEmpty) {
  RunTestCase("IsEmpty");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, DeletingSingleItem) {
  RunTestCase("DeletingSingleItem");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, CancellingSelectionOfMultipleItems) {
  RunTestCase("CancellingSelectionOfMultipleItems");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       SelectionOfMultipleItemsUsingShiftClick) {
  RunTestCase("SelectionOfMultipleItemsUsingShiftClick");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, DisablingCtrlAOnSyncedTabsPage) {
  RunTestCase("DisablingCtrlAOnSyncedTabsPage");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, SettingFirstAndLastItems) {
  RunTestCase("SettingFirstAndLastItems");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, UpdatingHistoryResults) {
  RunTestCase("UpdatingHistoryResults");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, SessionBoundaries) {
  RunTestCase("SessionBoundaries");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, SessionBoundariesInSearchResults) {
  RunTestCase("SessionBoundariesInSearchResults");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, DeletingMultipleItemsFromView) {
  RunTestCase("DeletingMultipleItemsFromView");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       SearchResultsDisplayWithCorrectItemTitle) {
  RunTestCase("SearchResultsDisplayWithCorrectItemTitle");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       CorrectElementDisplayedWithAndWithoutResults) {
  RunTestCase("CorrectElementDisplayedWithAndWithoutResults");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       CorrectNoResultsMessageWhenFilteringDisabled) {
  RunTestCase("CorrectNoResultsMessageWhenFilteringDisabled");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       CorrectNoResultsMessageWhenFilteringEnabled) {
  RunTestCase("CorrectNoResultsMessageWhenFilteringEnabled");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       NoEmptyStateFlashWhileClearingFilter) {
  RunTestCase("NoEmptyStateFlashWhileClearingFilter");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       MoreFromThisSiteSendsAndSetsCorrectData) {
  RunTestCase("MoreFromThisSiteSendsAndSetsCorrectData");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       MoreFromThisSiteFiresDomainFilterSelected) {
  RunTestCase("MoreFromThisSiteFiresDomainFilterSelected");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, ChangingSearchDeselectsItems) {
  RunTestCase("ChangingSearchDeselectsItems");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, DeleteItemsEndToEnd) {
  RunTestCase("DeleteItemsEndToEnd");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, DeleteViaMenuButton) {
  RunTestCase("DeleteViaMenuButton");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, DeleteDisabledWhilePending) {
  RunTestCase("DeleteDisabledWhilePending");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, DeletingItemsUsingShortcuts) {
  RunTestCase("DeletingItemsUsingShortcuts");
}

// TODO(crbug.com/421264968): Re-enable flaky test
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
#define MAYBE_DeleteDialogClosedOnBackNavigation \
  DISABLED_DeleteDialogClosedOnBackNavigation
#else
#define MAYBE_DeleteDialogClosedOnBackNavigation \
  DeleteDialogClosedOnBackNavigation
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       MAYBE_DeleteDialogClosedOnBackNavigation) {
  RunTestCase("DeleteDialogClosedOnBackNavigation");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, ClickingFileUrlSendsMessageToChrome) {
  RunTestCase("ClickingFileUrlSendsMessageToChrome");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       DeleteHistoryResultsInQueryHistoryEvent) {
  RunTestCase("DeleteHistoryResultsInQueryHistoryEvent");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, SetsScrollTarget) {
  RunTestCase("SetsScrollTarget");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, SetsScrollOffset) {
  RunTestCase("SetsScrollOffset");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, AnnouncesExactMatches) {
  RunTestCase("AnnouncesExactMatches");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, ScrollingLoadsMore) {
  RunTestCase("ScrollingLoadsMore");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, ResizingLoadsMore) {
  RunTestCase("ResizingLoadsMore");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       LoadsMoreResultsWithoutScrollingWhenListIsShort) {
  RunTestCase("LoadsMoreResultsWithoutScrollingWhenListIsShort");
}

IN_PROC_BROWSER_TEST_F(
    HistoryListTest,
    DoesNotLoadMoreResultsWithoutScrollingWhenListOverflows) {
  RunTestCase("DoesNotLoadMoreResultsWithoutScrollingWhenListOverflows");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       ScrollingWhileContinuationPendingRetriesWebHistory) {
  RunTestCase("ScrollingWhileContinuationPendingRetriesWebHistory");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       AutoLoadWhileContinuationPendingDoesNotRetryWebHistory) {
  RunTestCase("AutoLoadWhileContinuationPendingDoesNotRetryWebHistory");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, SharedMenuClosesOnFocusout) {
  RunTestCase("SharedMenuClosesOnFocusout");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, RowsKnowWhenSearching) {
  RunTestCase("RowsKnowWhenSearching");
}

#if BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(HistoryListTest, EmptyStateIllustrationAndroid) {
  RunTestCase("EmptyStateIllustrationAndroid");
}
#else
IN_PROC_BROWSER_TEST_F(HistoryListTest, EmptyStateIllustrationDesktop) {
  RunTestCase("EmptyStateIllustrationDesktop");
}
#endif  // BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(HistoryListTest, GoToGeminiChatViaMenuButton) {
  RunTestCase("GoToGeminiChatViaMenuButton");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       GoToGeminiChatShowsErrorToastOnFailure) {
  RunTestCase("GoToGeminiChatShowsErrorToastOnFailure");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       GoToGeminiChatShowsErrorToastOnRejection) {
  RunTestCase("GoToGeminiChatShowsErrorToastOnRejection");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       GoToGeminiChatHiddenWithoutChatLinkoutActionId) {
  RunTestCase("GoToGeminiChatHiddenWithoutChatLinkoutActionId");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       GoToGeminiChatHiddenWhenChatLinkoutsDisabled) {
  RunTestCase("GoToGeminiChatHiddenWhenChatLinkoutsDisabled");
}

IN_PROC_BROWSER_TEST_F(
    HistoryListTest,
    GoToGeminiChatShownForNonActorVisitsWithCriticalActions) {
  RunTestCase("GoToGeminiChatShownForNonActorVisitsWithCriticalActions");
}

IN_PROC_BROWSER_TEST_F(
    HistoryListTest,
    ReviewGeminiActivityShownForNonActorVisitsWithCriticalActions) {
  RunTestCase("ReviewGeminiActivityShownForNonActorVisitsWithCriticalActions");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       ReviewGeminiActivityHiddenWhenGlicDisabled) {
  RunTestCase("ReviewGeminiActivityHiddenWhenGlicDisabled");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       GoToGeminiChatHiddenWhenActionLevelChatLinkoutsEnabled) {
  RunTestCase("GoToGeminiChatHiddenWhenActionLevelChatLinkoutsEnabled");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest, OpenCriticalActionChatFromRow) {
  RunTestCase("OpenCriticalActionChatFromRow");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       OpenCriticalActionChatShowsErrorToastOnFailure) {
  RunTestCase("OpenCriticalActionChatShowsErrorToastOnFailure");
}

IN_PROC_BROWSER_TEST_F(HistoryListTest,
                       OpenCriticalActionChatShowsErrorToastOnRejection) {
  RunTestCase("OpenCriticalActionChatShowsErrorToastOnRejection");
}

IN_PROC_BROWSER_TEST_F(HistoryTest, HistoryAppTest) {
  RunTest("history/history_app_test.js", "runMochaSuite('HistoryAppTest')");
}

// HistoryAppHistorySyncPromoTest is only available outside CrOS and Android.
// Android does not participate in the desktop history sync promo flow, matching
// CrOS.
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(HistoryTest, HistoryAppHistorySyncPromoTest) {
  RunTest("history/history_app_test.js",
          "runMochaSuite('HistoryAppHistorySyncPromoTest')");
}
#endif  // !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

// History Clusters are disabled on Android.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(HistoryTest, GroupViewButton) {
  RunTest("history/history_app_test.js", "runMochaSuite('GroupViewButton')");
}

// Tests the pre-HistoryPageRefresh UI (cr-tabs). Clean-up together with
// features::kHistoryPageRefresh.
class HistoryPageRefreshDisabledTest : public HistoryUIBrowserTest {
 protected:
  HistoryPageRefreshDisabledTest() {
    scoped_feature_list_.InitAndDisableFeature(features::kHistoryPageRefresh);
  }

 private:
  // Nested: overrides the base fixture's feature list.
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(HistoryPageRefreshDisabledTest, Tabs) {
  RunTest("history/history_app_test.js",
          "runMochaSuite('HistoryPageRefreshDisabled')");
}

IN_PROC_BROWSER_TEST_F(HistoryPageRefreshDisabledTest, Item) {
  RunTest("history/history_item_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(HistoryPageRefreshDisabledTest, EmptyState) {
  RunTest("history/history_list_test.js",
          "runMochaTest('HistoryListTest', "
          "'EmptyStateHistoryPageRefreshDisabled');");
}
#endif  // !BUILDFLAG(IS_ANDROID)
