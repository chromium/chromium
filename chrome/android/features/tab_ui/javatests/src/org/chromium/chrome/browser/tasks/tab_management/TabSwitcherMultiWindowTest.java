// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.Matchers.is;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.multiwindow.MultiWindowTestHelper.moveActivityToFront;
import static org.chromium.chrome.browser.multiwindow.MultiWindowTestHelper.waitForSecondChromeTabbedActivity;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.leaveTabSwitcher;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.verifyTabModelTabCount;

import android.os.Build.VERSION_CODES;

import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.ActivityElement;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.MaxAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestHelper;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.Journeys;
import org.chromium.chrome.test.transit.hub.IncognitoTabSwitcherStation;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.hub.TabSwitcherStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.tabmodel.TabCountChangedCondition;
import org.chromium.ui.base.DeviceFormFactor;

/** Tests for Multi-window related behavior in grid tab switcher. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_TAB_MERGING_FOR_TESTING)
@Restriction(DeviceFormFactor.PHONE)
@MaxAndroidSdkLevel(value = VERSION_CODES.R, reason = "https://crbug.com/40215137")
@Batch(Batch.PER_CLASS)
public class TabSwitcherMultiWindowTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();

    private WebPageStation mInitialPage;
    private ChromeTabbedActivity mCta1;
    private ChromeTabbedActivity mCta2;

    @Before
    public void setUp() {
        mInitialPage = mActivityTestRule.startOnBlankPage();
        TabUiTestHelper.verifyTabSwitcherLayoutType(mInitialPage.getActivity());
        mCta1 = mInitialPage.getActivity();
        CriteriaHelper.pollUiThread(mCta1.getTabModelSelector()::isTabStateInitialized);
    }

    @After
    public void tearDown() throws Exception {
        if (mCta2 != null) {
            ApplicationTestUtils.finishActivity(mCta2);
            mCta2 = null;
        }
        if (mCta1 != null) {
            moveActivityToFront(mCta1);
            if (mCta1.getLayoutManager().isLayoutVisible(LayoutType.HUB)) {
                leaveTabSwitcher(mCta1);
            }
        }
    }

    @Test
    @LargeTest
    public void testMoveTabsAcrossWindow_GTS_WithoutGroup() {
        // Initially, we have 4 normal tabs (including the one created at activity start) and 3
        // incognito tabs in mCta1.
        WebPageStation page1 =
                Journeys.prepareTabs(mInitialPage, 4, 3, "about:blank", WebPageStation::newBuilder);
        verifyTabModelTabCount(mCta1, 4, 3);

        // Enter tab switcher in mCta1 in incognito mode.
        IncognitoTabSwitcherStation incognitoTabSwitcher1 = page1.openIncognitoTabSwitcher();
        assertTrue(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mCta1.getTabModelSelector().getCurrentModel().isIncognito()));

        // Before move, there are 3 incognito tabs in mCta1.
        verifyTabSwitcherCardCount(incognitoTabSwitcher1, 3);

        // Move 2 incognito tabs to mCta2.
        page1 = incognitoTabSwitcher1.selectTabAtIndex(0, WebPageStation.newBuilder());
        CtaPageStation page2 = moveTabToNewWindow(page1, /* isIncognito= */ true);
        mCta2 = page2.getActivity();
        page1.bringWindowToFront();
        moveCurrentTabToOtherWindow(page1, page2);
        page1.bringWindowToFront();

        // After move, there are 1 incognito tab in mCta1 and 2 incognito tabs in mCta2.
        incognitoTabSwitcher1 = page1.openIncognitoTabSwitcher();
        verifyTabSwitcherCardCount(incognitoTabSwitcher1, 1);
        page1 = incognitoTabSwitcher1.selectTabAtIndex(0, WebPageStation.newBuilder());
        page2.bringWindowToFront();
        IncognitoTabSwitcherStation incognitoTabSwitcher2 = page2.openIncognitoTabSwitcher();
        verifyTabSwitcherCardCount(incognitoTabSwitcher2, 2);
        verifyTabModelTabCount(mCta1, 4, 1);
        verifyTabModelTabCount(mCta2, 0, 2);

        // Move 1 incognito tab back to mCta1.
        page2 = incognitoTabSwitcher2.selectTabAtIndex(0, WebPageStation.newBuilder());
        moveCurrentTabToOtherWindow(page2, page1);
        page2.bringWindowToFront();

        // After move, there are 2 incognito tabs in mCta1 and 1 incognito tab in mCta2.
        incognitoTabSwitcher2 = page2.openIncognitoTabSwitcher();
        verifyTabSwitcherCardCount(incognitoTabSwitcher2, 1);
        page2 = incognitoTabSwitcher2.selectTabAtIndex(0, WebPageStation.newBuilder());
        page1.bringWindowToFront();
        incognitoTabSwitcher1 = page1.openIncognitoTabSwitcher();
        verifyTabSwitcherCardCount(incognitoTabSwitcher1, 2);
        verifyTabModelTabCount(mCta1, 4, 2);
        verifyTabModelTabCount(mCta2, 0, 1);

        // Switch to normal tab list in mCta1.
        RegularTabSwitcherStation regularTabSwitcher1 =
                incognitoTabSwitcher1.selectRegularTabsPane();
        assertFalse(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mCta1.getTabModelSelector().getCurrentModel().isIncognito()));

        regularTabSwitcher1.selectTabAtIndex(0, WebPageStation.newBuilder());
        page2.finishActivity();
        mCta2 = null;
    }

    @Test
    @MediumTest
    public void testMoveLastIncognitoTab() {
        // Initially, we have 1 normal tab (created in #setup()) and 1 incognito tab in mCta1.
        TabUiTestHelper.addBlankTabs(mCta1, true, 1);
        verifyTabModelTabCount(mCta1, 1, 1);

        // Move the incognito tab to mCta2.
        assertTrue(mCta1.getTabModelSelector().getCurrentModel().isIncognito());
        ChromeTriggers.invokeCustomMenuAction(R.id.move_to_other_window_menu_id, mCta1);
        mCta2 = waitForSecondChromeTabbedActivity(/* isIncognito= */ true);

        int incognitoTabCount1 =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mCta1.getTabModelSelector().getModel(true).getCount());
        assertThat(incognitoTabCount1, is(0));
        int incognitoTabCount2 =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mCta2.getTabModelSelector().getModel(true).getCount());
        assertThat(incognitoTabCount2, is(1));
    }

    private CtaPageStation moveTabToNewWindow(CtaPageStation srcPage, boolean isIncognito) {
        CtaPageStation destPage =
                ChromeTriggers.invokeCustomMenuActionTo(R.id.move_to_other_window_menu_id, srcPage)
                        .waitForAnd(new TabCountChangedCondition(srcPage.getTabModel(), -1))
                        .reach(
                                CtaPageStation.newGenericBuilder()
                                        .withIncognito(isIncognito)
                                        .withActivitySubclassesAllowed()
                                        .inNewWindow());
        destPage.noopTo().waitFor(windowFocusCondition(destPage.getActivityElement()));
        return destPage;
    }

    private void moveCurrentTabToOtherWindow(CtaPageStation srcPage, CtaPageStation destPage) {
        Tab currentTab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> srcPage.getTabModelSelector().getCurrentTab());
        assert currentTab != null : "Expected a current tab in source window";
        MultiWindowTestHelper.moveTabToWindowTo(
                        srcPage.getActivity(), destPage.getActivity(), currentTab)
                .withContext(srcPage)
                .waitFor(
                        new TabCountChangedCondition(srcPage.getTabModel(), -1),
                        new TabCountChangedCondition(destPage.getTabModel(), +1),
                        windowFocusCondition(destPage.getActivityElement()));
    }

    private Condition windowFocusCondition(ActivityElement<ChromeTabbedActivity> activityElement) {
        return SimpleConditions.uiThreadCondition(
                "Window has focus",
                activityElement,
                activity ->
                        Condition.whether(activity.getWindow().getDecorView().hasWindowFocus()));
    }

    private void verifyTabSwitcherCardCount(TabSwitcherStation tabSwitcher, int count) {
        tabSwitcher.recyclerViewElement.check(
                matches(RecyclerViewMatcherUtils.adapterHasItemCount(count)));
    }
}
