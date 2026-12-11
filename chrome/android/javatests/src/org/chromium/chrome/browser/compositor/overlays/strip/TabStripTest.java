// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.base.test.transit.SimpleConditions.uiThreadCondition;
import static org.chromium.chrome.test.util.ChromeTabUtils.getIndexOnUiThread;
import static org.chromium.chrome.test.util.ChromeTabUtils.getTabCountOnUiThread;

import android.os.Build;
import android.view.MotionEvent;
import android.view.View;

import androidx.test.filters.LargeTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimationHandler;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabHoverCardView;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeProvider;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.Journeys;
import org.chromium.chrome.test.transit.hub.UndoSnackbarFacility;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.tab_strip.TabStripFacility;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.Collections;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutionException;

/** Test suite for the TabStrip and making sure it properly represents the TabModel backend. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@DisableIf.Device(DeviceFormFactor.AUTOMOTIVE) // crbug.com/462592111
public class TabStripTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Before
    public void setUp() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    CompositorAnimationHandler.setTestingMode(false);
                    dismissAllSnackbars();
                    LocalizationUtils.setRtlForTesting(false);
                });
        resetTabStripsOnUiThread();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    CompositorAnimationHandler.setTestingMode(false);
                    dismissAllSnackbars();
                    LocalizationUtils.setRtlForTesting(false);
                });
        resetTabStripsOnUiThread();
    }

    /** Starts on a blank page and opens {@code numTabs} more blank tabs after it. */
    private WebPageStation openBlankTabs(int numTabs) {
        return Journeys.createRegularTabsWithWebPages(
                mActivityTestRule.startOnBlankPage(), blankUrls(numTabs));
    }

    /**
     * Opens enough regular blank tabs in one fast Trip so the regular tab strip overflows by at
     * least {@code requiredOverflowDp} regardless of tablet or desktop display width.
     */
    private WebPageStation openBlankTabsToOverflow(
            TabStripFacility<?> initialStrip, float requiredOverflowDp) {
        StripLayoutHelper strip =
                initialStrip
                        .getStripLayoutHelperManager()
                        .getStripLayoutHelper(/* incognito= */ false);
        int tabsToOpen =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            float effectiveMinTabWidth =
                                    StripLayoutUtils.getMinTabWidthDp()
                                            - StripLayoutUtils.TAB_OVERLAP_WIDTH_DP;
                            return Math.max(
                                    1,
                                    (int)
                                            Math.ceil(
                                                    (strip.getWidthForTesting()
                                                                    + requiredOverflowDp)
                                                            / effectiveMinTabWidth));
                        });
        WebPageStation lastTab =
                Journeys.createTabsFast(
                        initialStrip.getHostStation(),
                        blankUrls(tabsToOpen),
                        /* isIncognito= */ false,
                        WebPageStation::newBuilder);
        resetTabStripsOnUiThread();
        float scrollOffsetLimit =
                ThreadUtils.runOnUiThreadBlocking(strip::getScrollOffsetLimitForTesting);
        Assert.assertTrue(
                "Tab strip should overflow by at least "
                        + requiredOverflowDp
                        + "dp (limit="
                        + scrollOffsetLimit
                        + ")",
                scrollOffsetLimit <= -requiredOverflowDp);
        return lastTab;
    }

    /**
     * Opens enough regular blank tabs in one fast Trip so an edge tab (first or last) can be
     * scrolled completely off-screen.
     */
    private WebPageStation openBlankTabsToHideEdgeTab(TabStripFacility<?> initialStrip) {
        float requiredOverflowDp =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> StripLayoutUtils.getMinTabWidthDp() * 2 + 100.f);
        return openBlankTabsToOverflow(initialStrip, requiredOverflowDp);
    }

    private static List<String> blankUrls(int numTabs) {
        return Collections.nCopies(numTabs, ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
    }

    private void resetTabStripsOnUiThread() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeTabbedActivity activity = mActivityTestRule.getActivity();
                    if (activity == null || activity.getLayoutManager() == null) return;
                    StripLayoutHelperManager manager =
                            activity.getLayoutManager().getStripLayoutHelperManager();
                    if (manager == null) return;
                    manager.updateHelperEndMargins();
                    for (boolean incognito : new boolean[] {false, true}) {
                        StripLayoutHelper helper = manager.getStripLayoutHelper(incognito);
                        helper.finishAnimationsAndPushTabUpdates();
                        helper.finishScrollForTesting();
                        helper.updateLayout(LayoutManagerImpl.time());
                        helper.finishAnimations();
                        helper.clearHoverState();
                    }
                });
    }

    private void dismissAllSnackbars() {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        if (activity == null) return;
        SnackbarManager snackbarManager = activity.getSnackbarManagerSupplier().get();
        if (snackbarManager != null) {
            snackbarManager.dismissAllSnackbars();
        }
    }

    /**
     * Tests that the initial state of the system is good. This is so the default TabStrips match
     * the TabModels and we do not have to test this in further tests.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testInitialState() throws Exception {
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        compareAllTabStripsWithModel(mActivityTestRule.startOnBlankPage().expectTabStrip());
    }

    /**
     * Tests that pressing the new tab button creates a new tab, properly updating the selected
     * index.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip", "Main"})
    public void testNewTabButtonWithOneTab() throws Exception {
        CtaPageStation page = mActivityTestRule.startOnBlankPage();
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "Expected original tab to be selected",
                0,
                getIndexOnUiThread(
                        mActivityTestRule.getActivity().getTabModelSelector().getModel(false)));

        page = page.expectTabStrip().openNewTab();

        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "Expected two tabs to exist",
                2,
                getTabCountOnUiThread(
                        mActivityTestRule.getActivity().getTabModelSelector().getModel(false)));
        compareAllTabStripsWithModel(page.expectTabStrip());
        Assert.assertEquals(
                "Expected second tab to be selected",
                1,
                getIndexOnUiThread(
                        mActivityTestRule.getActivity().getTabModelSelector().getModel(false)));
    }

    /**
     * Tests that pressing the new tab button creates a new tab when many exist, properly updating
     * the selected index.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testNewTabButtonWithManyTabs() throws Exception {
        WebPageStation lastTab = openBlankTabs(3);
        CtaPageStation firstTab =
                lastTab.selectTabFast(
                        ThreadUtils.runOnUiThreadBlocking(() -> lastTab.getTabModel().getTabAt(0)),
                        WebPageStation::newBuilder);
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "Expected original tab to be selected",
                0,
                getIndexOnUiThread(
                        mActivityTestRule.getActivity().getTabModelSelector().getModel(false)));
        var tabStrip = firstTab.expectTabStrip();
        compareAllTabStripsWithModel(tabStrip);

        firstTab = tabStrip.openNewTab();

        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "Expected five tabs to exist",
                5,
                getTabCountOnUiThread(
                        mActivityTestRule.getActivity().getTabModelSelector().getModel(false)));
        Assert.assertEquals(
                "Expected last tab to be selected",
                4,
                getIndexOnUiThread(
                        mActivityTestRule.getActivity().getTabModelSelector().getModel(false)));
        compareAllTabStripsWithModel(firstTab.expectTabStrip());
    }

    /** Tests that creating a new tab from the menu properly updates the TabStrip. */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testNewTabFromMenu() throws Exception {
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        WebPageStation blank = mActivityTestRule.startOnBlankPage();
        compareAllTabStripsWithModel(blank.expectTabStrip());
        RegularNewTabPageStation ntp = blank.openNewTabFast();
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "Expected two tabs to exist",
                2,
                getTabCountOnUiThread(
                        mActivityTestRule.getActivity().getTabModelSelector().getModel(false)));
        compareAllTabStripsWithModel(ntp.expectTabStrip());
    }

    /**
     * Tests that creating a new incognito from the menu properly updates the TabStrips and
     * activates the incognito TabStrip.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testNewIncognitoTabFromMenuAtNormalStrip() throws Exception {
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertFalse(
                "Expected normal strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        IncognitoNewTabPageStation incognitoNtp =
                mActivityTestRule.startOnBlankPage().openNewIncognitoTabFast();
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        compareAllTabStripsWithModel(incognitoNtp.expectTabStrip());
        Assert.assertTrue(
                "Expected incognito strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        Assert.assertEquals(
                "Expected normal model to have one tab",
                1,
                getTabCountOnUiThread(
                        mActivityTestRule.getActivity().getTabModelSelector().getModel(false)));
        Assert.assertEquals(
                "Expected incognito model to have one tab",
                1,
                getTabCountOnUiThread(
                        mActivityTestRule.getActivity().getTabModelSelector().getModel(true)));
    }

    /**
     * Tests that opening an incognito window from a regular window and creating another incognito
     * tab via its new tab button updates only the incognito window.
     */
    @Test
    @LargeTest
    @Feature({"TabStrip"})
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    @MinAndroidSdkLevel(Build.VERSION_CODES.S)
    @RequiresRestart("Spawns a second window")
    public void testNewIncognitoTab_OpenIncognitoAsNewWindow() throws Exception {
        Assert.assertTrue(
                "Expected incognito-as-window to be enabled",
                IncognitoUtils.shouldOpenIncognitoAsWindow());
        WebPageStation regularPage = mActivityTestRule.startOnBlankPage();
        IncognitoNewTabPageStation incognitoNtp = regularPage.openNewIncognitoTabOrWindowFast();
        Assert.assertNotEquals(
                "Incognito tab should open in a separate window.",
                regularPage.getActivity(),
                incognitoNtp.getActivity());

        var incognitoTabStrip = incognitoNtp.expectTabStrip();
        compareAllTabStripsWithModel(incognitoTabStrip);
        Assert.assertEquals(
                "Expected regular window to still have one tab",
                1,
                getTabCountOnUiThread(regularPage.getTabModel()));
        Assert.assertEquals(
                "Expected incognito window to have one tab",
                1,
                getTabCountOnUiThread(incognitoNtp.getTabModel()));

        IncognitoNewTabPageStation secondIncognitoNtp = incognitoTabStrip.openNewIncognitoTab();
        compareAllTabStripsWithModel(secondIncognitoNtp.expectTabStrip());
        Assert.assertEquals(
                "Expected incognito window to have two tabs",
                2,
                getTabCountOnUiThread(secondIncognitoNtp.getTabModel()));
        Assert.assertEquals(
                "Expected second incognito tab to be selected",
                1,
                getIndexOnUiThread(secondIncognitoNtp.getTabModel()));
        Assert.assertEquals(
                "Expected regular window to still have one tab",
                1,
                getTabCountOnUiThread(regularPage.getTabModel()));
    }

    /** Tests that selecting a tab properly selects the new tab. */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testSelectWithTwoTabs() throws Exception {
        CtaPageStation page = mActivityTestRule.startOnBlankPage().openNewTabFast();
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "The second tab is not selected",
                1,
                getIndexOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        page = selectTab(page.expectTabStrip(), 0);
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "The first tab is not selected",
                0,
                getIndexOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        compareAllTabStripsWithModel(page.expectTabStrip());
    }

    /**
     * Tests that selecting a tab properly selects the new tab with many present. This lets us also
     * check that the visible tab ordering is correct.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testSelectWithManyTabs() throws Exception {
        WebPageStation page = openBlankTabs(4);
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "The last tab is not selected",
                4,
                getIndexOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        var tabStrip = page.expectTabStrip();
        compareAllTabStripsWithModel(tabStrip);
        // Note: if the tab is not visible, this will fail. Currently that's not a problem, because
        // the devices we test on are wide enough.
        page = selectTab(tabStrip, 0);
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "The middle tab is not selected",
                0,
                getIndexOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        compareAllTabStripsWithModel(page.expectTabStrip());
    }

    /**
     * Tests that clicking the title of a tab group holding every tab, including the selected one,
     * collapses the group and opens a new tab page outside of it, and that clicking the title again
     * expands the group.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testClickGroupTitleCollapsesAndExpandsGroup() throws Exception {
        WebPageStation page = openBlankTabs(1);
        TabModel model = page.getTabModel();
        int[] groupedTabIds =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> new int[] {model.getTabAt(0).getId(), model.getTabAt(1).getId()});
        var tabStrip = page.expectTabStrip();
        TabGroupId groupId = tabStrip.createTabGroupFast(0, 1);

        // No expanded tab is left to select, so collapsing the selected tab's group opens a new tab
        // page. Like TabStripFacility#openNewTab(), allow extra time to create and load it.
        RegularNewTabPageStation ntp =
                tabStrip.expectGroupTitle(groupId)
                        .titleElement
                        .clickTo()
                        .withTimeout(10000L)
                        .reach(RegularNewTabPageStation.newBuilder().inNewTab());
        Assert.assertEquals("Expected a new tab to be opened", 3, getTabCountOnUiThread(model));
        var ntpTabStrip = ntp.expectTabStrip();
        var groupTitle = ntpTabStrip.expectGroupTitle(groupId);
        StripLayoutHelper stripHelper = ntpTabStrip.getStripLayoutHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            "Tab group should be collapsed", model.getTabGroupCollapsed(groupId));
                    Assert.assertTrue(
                            "Strip group title should be collapsed",
                            groupTitle.titleElement.value().isCollapsed());
                    Assert.assertNull(
                            "New tab page should not join the collapsed group",
                            ntp.getTab().getTabGroupId());
                    for (int tabId : groupedTabIds) {
                        StripLayoutTab stripTab = stripHelper.findTabById(tabId);
                        Assert.assertNotNull("Grouped strip tab should still exist", stripTab);
                        Assert.assertTrue(
                                "Grouped strip tab should be collapsed", stripTab.isCollapsed());
                        Assert.assertFalse(
                                "Collapsed strip tab should be hidden", stripTab.isVisible());
                    }
                });

        // Clicking the collapsed title expands the group and shows its tabs again. Wait for the
        // expansion itself too, since the strip is already settled before the click.
        groupTitle
                .titleElement
                .clickTo()
                .waitForAnd(
                        uiThreadCondition(
                                "Tab group expanded",
                                () -> whether(!model.getTabGroupCollapsed(groupId))))
                .reach(ntpTabStrip.settled());
        for (int tabId : groupedTabIds) {
            ntpTabStrip.expectTab(tabId);
        }
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(
                            "Strip group title should be expanded",
                            groupTitle.titleElement.value().isCollapsed());
                    for (int tabId : groupedTabIds) {
                        StripLayoutTab stripTab = stripHelper.findTabById(tabId);
                        Assert.assertNotNull("Grouped strip tab should exist", stripTab);
                        Assert.assertFalse(
                                "Grouped strip tab should be expanded", stripTab.isCollapsed());
                    }
                });
        Assert.assertEquals(
                "Fallback NTP should remain selected after expanding group",
                2,
                getIndexOnUiThread(model));
        compareAllTabStripsWithModel(ntpTabStrip);
    }

    /**
     * Tests closing a tab when there are two tabs open. The remaining tab should still be selected.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testCloseTabWithTwoTabs() throws Exception {
        CtaPageStation secondTab = mActivityTestRule.startOnBlankPage().openNewTabFast();
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "There are not two tabs present",
                2,
                getTabCountOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        Assert.assertEquals(
                "The second tab is not selected",
                1,
                getIndexOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        int initialSelectedId = mActivityTestRule.getActivityTab().getId();
        var tabStrip = secondTab.expectTabStrip();
        closeTab(tabStrip, 0);
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "There is not one tab present",
                1,
                getTabCountOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        Assert.assertEquals(
                "The wrong tab index is selected after close",
                0,
                getIndexOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        Assert.assertEquals(
                "Same tab not still selected",
                initialSelectedId,
                mActivityTestRule.getActivityTab().getId());
        compareAllTabStripsWithModel(tabStrip);
    }

    /**
     * Tests closing a tab when there are many tabs open. The remaining tab should still be
     * selected, even if the index has changed.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testCloseTabWithManyTabs() throws Exception {
        // Open 3 tabs total so inactive tabs stay at least StripLayoutTabDelegate.TAB_WIDTH_MEDIUM
        // (156dp) wide and keep their close buttons visible on narrow tablets and foldables.
        WebPageStation page = openBlankTabs(2);
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "There are not three tabs present",
                3,
                getTabCountOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        Assert.assertEquals(
                "The last tab is not selected",
                2,
                getIndexOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        int initialSelectedId = mActivityTestRule.getActivityTab().getId();
        var tabStrip = page.expectTabStrip();
        closeTab(tabStrip, 0);
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "There are not two tabs present",
                2,
                getTabCountOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        Assert.assertEquals(
                "The wrong tab index is selected after close",
                1,
                getIndexOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        Assert.assertEquals(
                "Same tab not still selected",
                initialSelectedId,
                mActivityTestRule.getActivityTab().getId());
        compareAllTabStripsWithModel(tabStrip);
    }

    /**
     * Tests that closing an inactive tab with the strip close button and pressing Undo restores the
     * tab at its original index and keeps the tab strip in sync with the tab model.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testCloseTabAndUndo() throws Exception {
        // Open 3 tabs total so inactive tabs keep their close buttons visible on narrow tablets
        // and foldables.
        WebPageStation page = openBlankTabs(2);
        TabModel model = page.getTabModel();
        int middleTabId = ThreadUtils.runOnUiThreadBlocking(() -> model.getTabAt(1).getId());

        var tabStrip = page.expectTabStrip();
        closeTab(tabStrip, 0);
        Assert.assertEquals("There are not two tabs present", 2, getTabCountOnUiThread(model));

        page.noopTo().enterFacility(new UndoSnackbarFacility<>("Closed")).pressUndo();

        Assert.assertEquals("There are not three tabs present", 3, getTabCountOnUiThread(model));
        // Look up the restored tab by index, since UndoableTabClosureRework gives it a new id.
        int restoredTabId = ThreadUtils.runOnUiThreadBlocking(() -> model.getTabAt(0).getId());
        int tabIdAtIndex1 = ThreadUtils.runOnUiThreadBlocking(() -> model.getTabAt(1).getId());
        Assert.assertEquals("Closed tab not restored at index 0", middleTabId, tabIdAtIndex1);
        Assert.assertEquals(
                "The wrong tab index is selected after undo", 2, getIndexOnUiThread(model));
        tabStrip.expectTab(restoredTabId);
        compareAllTabStripsWithModel(tabStrip);
    }

    /**
     * Tests that closing the selected tab properly closes the current tab and updates to a new
     * selected tab.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testCloseSelectedTab() throws Exception {
        CtaPageStation page = mActivityTestRule.startOnBlankPage().openNewTabFast();
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "There are not two tabs present",
                2,
                getTabCountOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        Assert.assertEquals(
                "The second tab is not selected",
                1,
                getIndexOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        int newSelectionId =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mActivityTestRule
                                        .getActivity()
                                        .getCurrentTabModel()
                                        .getTabAt(0)
                                        .getId());
        page = page.expectTabStrip().expectCurrentTab().closeSelected(WebPageStation.newBuilder());
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "There is not one tab present",
                1,
                getTabCountOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        Assert.assertEquals(
                "The wrong tab index is selected after close",
                0,
                getIndexOnUiThread(mActivityTestRule.getActivity().getCurrentTabModel()));
        Assert.assertEquals(
                "New tab not selected", newSelectionId, mActivityTestRule.getActivityTab().getId());
        compareAllTabStripsWithModel(page.expectTabStrip());
    }

    /** Tests that selecting "Close all tabs" from the tab menu closes all tabs. */
    /**
     * Tests that pressing the incognito toggle button properly switches between the incognito and
     * normal TabStrips.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testToggleIncognitoMode() throws Exception {
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertFalse(
                "Expected normal strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        IncognitoNewTabPageStation incognitoNtp =
                mActivityTestRule.startOnBlankPage().openNewIncognitoTabFast();
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertTrue(
                "Expected incognito strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        var incognitoTabStrip = incognitoNtp.expectTabStrip();
        compareAllTabStripsWithModel(incognitoTabStrip);
        WebPageStation regularPage = incognitoTabStrip.switchModel(WebPageStation.newBuilder());
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertFalse(
                "Expected normal strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        var regularTabStrip = regularPage.expectTabStrip();
        compareAllTabStripsWithModel(regularTabStrip);
        incognitoNtp = regularTabStrip.switchModel(IncognitoNewTabPageStation.newBuilder());
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertTrue(
                "Expected incognito strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
    }

    /**
     * Tests that closing the last incognito tab properly closes the incognito TabStrip and switches
     * to the normal TabStrip.
     */
    @Test
    @LargeTest
    @Feature({"TabStrip"})
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    // TODO(crbug.com/435241931): Remove this test once desktop-like incognito window feature is
    // launched.
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testCloseLastIncognitoTab() {
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertFalse(
                "Expected normal strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        CtaPageStation page = mActivityTestRule.startOnBlankPage().openNewIncognitoTabFast();
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertTrue(
                "Expected incognito strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        page =
                page.expectTabStrip()
                        .expectCurrentTab()
                        .closeLastIncognitoTab(WebPageStation.newBuilder());
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertFalse(
                "Expected normal strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        Assert.assertEquals(
                "Expected incognito strip to have no tabs",
                0,
                getTabCountOnUiThread(
                        mActivityTestRule.getActivity().getTabModelSelector().getModel(true)));
    }

    @Test
    @LargeTest
    @Feature({"TabStrip"})
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    @RequiresRestart("Spawns a second window and alters focused activity")
    public void testCloseLastIncognitoTab_OpenIncognitoAsNewWindow() {
        // Create a regular window and verify.
        Assert.assertFalse(
                "Expected normal strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        Assert.assertEquals(
                "There should be only one window",
                1,
                ApplicationStatus.getRunningActivities().size());

        // Open one incognito tab in a new window.
        IncognitoNewTabPageStation incognitoNtp =
                mActivityTestRule.startOnBlankPage().openNewIncognitoTabOrWindowFast();
        Tab incognitoTab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> incognitoNtp.getActivity().getActivityTab());
        mActivityTestRule
                .getActivityTestRule()
                .setActivity(
                        (ChromeTabbedActivity) ApplicationStatus.getLastTrackedFocusedActivity());

        // Verify incognito tab is opened in a new window.
        Assert.assertEquals(
                "Incognito tab should be opened as a new window",
                2,
                ApplicationStatus.getRunningActivities().size());
        Assert.assertTrue(
                "Expected incognito strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        Assert.assertEquals(
                "Expected incognito activity to have 1 tab",
                1,
                getTabCountOnUiThread(
                        incognitoNtp.getActivity().getTabModelSelector().getModel(true)));
        Assert.assertEquals(
                "Expected incognito activity is the focused activity",
                mActivityTestRule.getActivity(),
                incognitoNtp.getActivity());

        // Close the incognito tab and verify the activity/window is also closed.
        incognitoNtp
                .expectTabStrip()
                .expectTab(incognitoTab.getId())
                .closeLastTabOfIncognitoWindow();

        // Ensure the incognito window/activity are closed and only the normal window/activity is
        // still active.
        mActivityTestRule
                .getActivityTestRule()
                .setActivity(
                        (ChromeTabbedActivity) ApplicationStatus.getLastTrackedFocusedActivity());
        Assert.assertFalse(
                "Expected normal strip to be active",
                mActivityTestRule
                        .getActivity()
                        .getTabModelSelector()
                        .isIncognitoBrandedModelSelected());
        Assert.assertEquals(
                "Expected normal strip to have 1 tab",
                1,
                getTabCountOnUiThread(
                        mActivityTestRule.getActivity().getTabModelSelector().getModel(false)));
        Assert.assertEquals(
                "There should be only one window",
                1,
                ApplicationStatus.getRunningActivities().size());
    }

    /**
     * Test that switching a tab and quickly changing the model stays on the correct new tab/model
     * when the tab finishes loading (when the GL overlay goes away).
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    // TODO(crbug.com/435241931): Remove this test once desktop-like incognito window feature is
    // launched.
    @DisableFeatures({
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW,
    })
    public void testTabSelectionViewDoesNotBreakModelSwitch() {
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertFalse(
                "Expected normal strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        IncognitoNewTabPageStation incognitoNtp =
                mActivityTestRule.startOnBlankPage().openNewIncognitoTabFast();
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertTrue(
                "Expected incognito strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        Tab firstIncognitoTab = incognitoNtp.getTab();
        CtaPageStation page =
                incognitoNtp
                        .openNewIncognitoTabFast()
                        .selectTabFast(firstIncognitoTab, IncognitoNewTabPageStation::newBuilder);

        page = page.expectTabStrip().switchModel(WebPageStation.newBuilder());

        Assert.assertFalse(
                "Expected normal strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
    }

    /**
     * Tests tapping the incognito button when an incognito tab is present and checks scrolls to
     * make the selected tab visible.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    // TODO(crbug.com/435241931): Remove this test once desktop-like incognito window feature is
    // launched.
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testScrollingStripStackersWithIncognito() throws Exception {
        // Open an incognito tab to switch to the incognito model.
        IncognitoNewTabPageStation incognitoNtp =
                mActivityTestRule.startOnBlankPage().openNewIncognitoTabFast();

        // Open enough regular tabs to cause the tab strip to scroll.
        WebPageStation page = openBlankTabsToHideEdgeTab(incognitoNtp.expectTabStrip());
        var tabStrip = page.expectTabStrip();

        // Check scrolling tab strip
        checkTabStrips(tabStrip);
        StripLayoutHelper stripHelper = tabStrip.getStripLayoutHelper();

        // Scroll so the selected tab is not visible.
        assertSetTabStripScrollOffset(tabStrip, 0);
        TabModel model = mActivityTestRule.getActivity().getTabModelSelector().getModel(false);
        StripLayoutTab tab =
                stripHelper.findTabById(
                        ThreadUtils.runOnUiThreadBlocking(
                                () -> model.getTabAt(model.getCount() - 1).getId()));
        assertTabVisibility(false, tab);

        // Create visibility callback helper.
        final CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(
                            new StripLayoutTab.Observer() {
                                @Override
                                public void onVisibilityChanged(boolean visible) {
                                    // Notify the callback when tab becomes visible.
                                    if (visible) helper.notifyCalled();
                                }
                            });
                });

        // Open another incognito tab to switch to the incognito model.
        IncognitoNewTabPageStation secondIncognitoNtp = page.openNewIncognitoTabFast();

        // Switch tab models to switch back to the regular tab strip.
        page = secondIncognitoNtp.expectTabStrip().switchModel(WebPageStation.newBuilder());

        // Wait for selected tab to be visible.
        helper.waitForCallback(0);
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testScrollingStripStackersWithLastTabSelected() throws Exception {
        testScrollingStripStackersWithLastTabSelected(/* isRtl= */ false);
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip", "RTL"})
    public void testScrollingStripStackersWithLastTabSelectedRtl() throws Exception {
        testScrollingStripStackersWithLastTabSelected(/* isRtl= */ true);
    }

    /**
     * This verifies that the strip scrolls correctly when last tab is selected.
     *
     * @param isRtl whether to test RTL layouts.
     */
    private void testScrollingStripStackersWithLastTabSelected(boolean isRtl)
            throws ExecutionException {
        WebPageStation startPage = mActivityTestRule.startOnBlankPage();
        Tab firstModelTab = startPage.getTab();
        ThreadUtils.runOnUiThreadBlocking(() -> LocalizationUtils.setRtlForTesting(isRtl));
        resetTabStripsOnUiThread();

        // Open enough regular tabs to cause the strip to scroll.
        WebPageStation page = openBlankTabsToHideEdgeTab(startPage.expectTabStrip());

        // Check scrolling tab strip and verify tab 0 scrolled off screen.
        var stripFacility = page.expectTabStrip();
        checkTabStrips(stripFacility);
        StripLayoutTab firstStripTab =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                stripFacility
                                        .getStripLayoutHelper()
                                        .findTabById(firstModelTab.getId()));
        assertTabVisibility(false, firstStripTab);
    }

    /** Verifies that the strip scrolls correctly and the correct index is selected. */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testScrollingStripStackersWithFirstTabSelected() throws Exception {
        // Open enough regular tabs so tab 0 can be scrolled completely off screen.
        WebPageStation startPage = mActivityTestRule.startOnBlankPage();
        Tab firstModelTab = startPage.getTab();
        WebPageStation lastTab = openBlankTabsToHideEdgeTab(startPage.expectTabStrip());

        // Select the first tab by setting the index directly. It may not be visible, so don't
        // try to tap on it.
        CtaPageStation page = lastTab.selectTabFast(firstModelTab, WebPageStation::newBuilder);

        // Check scrolling tab strip
        var stripFacility = page.expectTabStrip();
        checkTabStrips(stripFacility);

        StripLayoutHelper tabStrip = stripFacility.getStripLayoutHelper();
        StripLayoutTab selectedLayoutTab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> tabStrip.findTabById(firstModelTab.getId()));

        // Create visibility callback helper.
        final CallbackHelper helper = new CallbackHelper();
        StripLayoutTab.Observer observer =
                visible -> {
                    // Notify the helper when tab becomes hidden.
                    if (!visible) helper.notifyCalled();
                };
        ThreadUtils.runOnUiThreadBlocking(() -> selectedLayoutTab.addObserver(observer));
        try {
            // Scroll so the first tab is off screen and the selected tab may or may not be visible
            // with the ScrollingStripStacker.
            int scrollLimit =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> (int) tabStrip.getScrollOffsetLimitForTesting());
            assertSetTabStripScrollOffset(stripFacility, scrollLimit);

            // Tab should now be hidden.
            helper.waitForCallback(0);

            assertTabVisibility(false, selectedLayoutTab);
        } finally {
            ThreadUtils.runOnUiThreadBlocking(() -> selectedLayoutTab.removeObserver(observer));
        }
    }

    /**
     * Verifies that the strip scrolls correctly and the correct index when a middle tab is
     * selected.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testScrollingStripStackersWithMiddleTabSelected() throws Exception {
        // Open enough regular tabs so the middle tab starts off-screen when scrolled to the end,
        // ensuring selecting it actually scrolls the tab strip on wide tablets and desktop.
        WebPageStation startPage = mActivityTestRule.startOnBlankPage();
        var initialStrip = startPage.expectTabStrip();
        StripLayoutHelper strip = initialStrip.getStripLayoutHelper();
        float requiredOverflowDp =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> strip.getWidthForTesting() + StripLayoutUtils.getMinTabWidthDp() * 2);
        WebPageStation lastTab = openBlankTabsToOverflow(initialStrip, requiredOverflowDp);

        Tab middleModelTab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> lastTab.getTabModel().getTabAt(lastTab.getTabModel().getCount() / 2));
        StripLayoutTab middleStripTab =
                ThreadUtils.runOnUiThreadBlocking(() -> strip.findTabById(middleModelTab.getId()));
        assertTabVisibility(false, middleStripTab);

        // Select a middle tab by setting the index directly. It is off-screen, so don't
        // try to tap on it.
        CtaPageStation page = lastTab.selectTabFast(middleModelTab, WebPageStation::newBuilder);

        // Check scrolling tab strip
        checkTabStrips(page.expectTabStrip());
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testScrollingStripStackerFadeOpacity() throws Exception {
        testScrollingStripStackerFadeOpacity(/* isRtl= */ false);
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip", "RTL"})
    public void testScrollingStripStackerFadeOpacityRtl() throws Exception {
        testScrollingStripStackerFadeOpacity(/* isRtl= */ true);
    }

    /**
     * Test that the right and left tab strip fades are fully visible, partially visible or hidden
     * at various scroll positions.
     *
     * @param isRtl whether to test RTL layouts.
     */
    private void testScrollingStripStackerFadeOpacity(boolean isRtl) throws ExecutionException {
        WebPageStation startPage = mActivityTestRule.startOnBlankPage();
        ThreadUtils.runOnUiThreadBlocking(() -> LocalizationUtils.setRtlForTesting(isRtl));
        resetTabStripsOnUiThread();
        var initialStrip = startPage.expectTabStrip();

        // Check scrolling tab strip
        checkTabStrips(initialStrip);

        // Open enough regular tabs to cause the strip to scroll well past the fade threshold so
        // both partial and full fade states can be verified regardless of display width.
        WebPageStation lastTab =
                openBlankTabsToOverflow(
                        initialStrip, 2 * StripLayoutHelper.FADE_FULL_OPACITY_THRESHOLD_DP);
        var stripFacility = lastTab.expectTabStrip();
        StripLayoutHelper tabStrip = stripFacility.getStripLayoutHelper();

        // In RTL the expectation for left/right fade opacities is swapped.
        boolean isLeft = !LocalizationUtils.isLayoutRtl();

        // Initially the right fade (in LTR) should be hidden and the left fade should be visible.
        assertTabStripFadeFullyHidden(tabStrip, !isLeft);
        assertTabStripFadeFullyVisible(tabStrip, isLeft);

        // Scroll a little below the scroll offset limit causing the right fade (in LTR) to be
        // at partial opacity.
        float scrollLimit =
                ThreadUtils.runOnUiThreadBlocking(tabStrip::getScrollOffsetLimitForTesting);
        assertSetTabStripScrollOffset(
                stripFacility,
                (int) (scrollLimit + StripLayoutHelper.FADE_FULL_OPACITY_THRESHOLD_DP / 2));
        assertTabStripFadePartiallyVisible(tabStrip, !isLeft);
        assertTabStripFadeFullyVisible(tabStrip, isLeft);

        // Scroll a little above 0 causing the left fade (in LTR) to be at partial opacity.
        assertSetTabStripScrollOffset(
                stripFacility, (int) (0 - StripLayoutHelper.FADE_FULL_OPACITY_THRESHOLD_DP / 2));
        assertTabStripFadeFullyVisible(tabStrip, !isLeft);
        assertTabStripFadePartiallyVisible(tabStrip, isLeft);

        // Scroll to 0 causing the left fade (in LTR) to be hidden.
        assertSetTabStripScrollOffset(stripFacility, 0);
        assertTabStripFadeFullyHidden(tabStrip, isLeft);
        assertTabStripFadeFullyVisible(tabStrip, !isLeft);
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testScrollingStripStackerScrollsToSelectedTab() throws Exception {
        testScrollingStripStackerScrollsToSelectedTab(/* isRtl= */ false);
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip", "RTL"})
    public void testScrollingStripStackerScrollsToSelectedTabRtl() throws Exception {
        testScrollingStripStackerScrollsToSelectedTab(/* isRtl= */ true);
    }

    /**
     * Test that selecting a tab that isn't currently visible causes the ScrollingStripStacker to
     * scroll to make it visible.
     *
     * @param isRtl whether to test RTL layouts.
     */
    private void testScrollingStripStackerScrollsToSelectedTab(boolean isRtl) throws Exception {
        WebPageStation startPage = mActivityTestRule.startOnBlankPage();
        ThreadUtils.runOnUiThreadBlocking(() -> LocalizationUtils.setRtlForTesting(isRtl));
        resetTabStripsOnUiThread();
        var tabStrip = startPage.expectTabStrip();

        // Check scrolling tab strip
        checkTabStrips(tabStrip);

        // Open enough regular tabs to hide the tab at index 0.
        Tab tab0 = startPage.getTab();
        final StripLayoutTab tab = tabStrip.expectCurrentTab().getStripLayoutTab();
        WebPageStation lastTab = openBlankTabsToHideEdgeTab(tabStrip);

        // Assert the tab at index 0 is not visible.
        assertTabVisibility(false, tab);

        // Create visibility callback helper.
        final CallbackHelper helper = new CallbackHelper();
        StripLayoutTab.Observer observer =
                visible -> {
                    // Notify the helper when tab becomes visible.
                    if (visible) helper.notifyCalled();
                };
        ThreadUtils.runOnUiThreadBlocking(() -> tab.addObserver(observer));
        try {
            // Select tab 0.
            lastTab.selectTabFast(tab0, WebPageStation::newBuilder);

            // Tab should now be visible.
            helper.waitForCallback(0);
        } finally {
            ThreadUtils.runOnUiThreadBlocking(() -> tab.removeObserver(observer));
        }
    }

    /**
     * Test that the draw positions for tabs match expectations at various scroll positions when
     * using the ScrollingStripStacker.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"TabStrip"})
    public void testScrollingStripStackerTabOffsets() throws Exception {
        WebPageStation blank = mActivityTestRule.startOnBlankPage();

        // Open enough regular tabs so tab 0 is scrolled off screen and the strip can scroll by
        // -500dp regardless of display width.
        Tab firstModelTab = blank.getTab();
        var initialStrip = blank.expectTabStrip();
        checkTabStrips(initialStrip);
        StripLayoutHelper strip = initialStrip.getStripLayoutHelper();

        WebPageStation page = openBlankTabsToOverflow(initialStrip, 500.f);

        // Set up some variables.
        StripLayoutTab[] tabs =
                ThreadUtils.runOnUiThreadBlocking(strip::getStripLayoutTabsForTesting);
        int expectedTabCount = getTabCountOnUiThread(page.getTabModel());
        float tabWidth = ThreadUtils.runOnUiThreadBlocking(tabs[0]::getWidth);
        float tabDrawWidth = tabWidth - StripLayoutUtils.TAB_OVERLAP_WIDTH_DP;

        // Disable animations. The animation that normally runs when scrolling the tab strip makes
        // this test flaky.
        ThreadUtils.runOnUiThreadBlocking(() -> CompositorAnimationHandler.setTestingMode(true));

        final CallbackHelper visibleHelper = new CallbackHelper();
        final CallbackHelper notVisibleHelper = new CallbackHelper();
        StripLayoutTab.Observer observer =
                visible -> {
                    if (visible) {
                        visibleHelper.notifyCalled();
                    } else {
                        notVisibleHelper.notifyCalled();
                    }
                };
        try {
            ThreadUtils.runOnUiThreadBlocking(() -> tabs[0].addObserver(observer));

            // Switch to the first tab and wait until it's visible.
            CtaPageStation firstTab = page.selectTabFast(firstModelTab, WebPageStation::newBuilder);
            visibleHelper.waitForCallback(0);

            // Check initial model validity.
            var tabStrip = firstTab.expectTabStrip();
            compareAllTabStripsWithModel(tabStrip);

            // Assert getStripLayoutTabs() returns the expected number of tabs.
            Assert.assertEquals(
                    "Unexpected number of StripLayoutTabs.", expectedTabCount, tabs.length);

            // Scroll tab strip to 0 and check tab positions relative to the strip's start margin.
            assertSetTabStripScrollOffset(tabStrip, 0);
            float startX =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> strip.getLeftBound() + strip.getReservedStartMarginForTesting());
            for (int i = 0; i < tabs.length; i++) {
                assertTabDrawX(startX + i * tabDrawWidth, tabs[i], i);
            }

            // Scroll tab strip a little and check tab draw positions.
            assertSetTabStripScrollOffset(tabStrip, -25);
            for (int i = 0; i < tabs.length; i++) {
                assertTabDrawX(startX + i * tabDrawWidth - 25.f, tabs[i], i);
            }

            // Scroll tab strip a lot and check tab draw positions.
            assertSetTabStripScrollOffset(tabStrip, -500);
            for (int i = 0; i < tabs.length; i++) {
                assertTabDrawX(startX + i * tabDrawWidth - 500.f, tabs[i], i);
            }

            // Wait for the first tab in the strip to no longer be visible.
            notVisibleHelper.waitForCallback(0);
        } finally {
            ThreadUtils.runOnUiThreadBlocking(() -> tabs[0].removeObserver(observer));
        }
    }

    /** Tests that switching tabs hides keyboard. */
    @Test
    @LargeTest
    // Soft keyboard is suppressed on Android Desktop (crbug.com/488115473).
    @Restriction(DeviceFormFactor.ONLY_TABLET)
    @Feature({"TabStrip", "IME"})
    public void testSwitchingTabsHidesKeyboard() throws Throwable {
        WebPageStation page =
                mActivityTestRule.startOnWebPage(
                        "data:text/html;charset=utf-8,<html><head></head><body><form>"
                                + "<input type='text' id='input0'></form></body></html>");
        DOMUtils.clickNode(page.webContentsElement.value(), "input0");
        assertWaitForKeyboardStatus(true);

        InstrumentationRegistry.getInstrumentation().waitForIdleSync();

        CtaPageStation newTab = page.expectTabStrip().openNewTab();

        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        Assert.assertEquals(
                "Expected two tabs to exist", 2, getTabCountOnUiThread(newTab.getTabModel()));

        assertWaitForKeyboardStatus(false);
    }

    /**
     * Tests hover enter/move/exit events associated with the tabs on the tab strip (with the tab
     * strip redesign folio treatment enabled, for maximum coverage).
     */
    @Test
    @LargeTest
    @Feature({"TabStrip"})
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testHoverOnTabStripTabs() throws Exception {
        // Open a few regular tabs.
        WebPageStation page = openBlankTabs(4);

        // Select tabs to hover on.
        TabModel model = mActivityTestRule.getActivity().getTabModelSelector().getModel(false);
        var tabStrip = page.expectTabStrip();
        StripLayoutTab tab1 =
                tabStrip.expectTab(
                                ThreadUtils.runOnUiThreadBlocking(() -> model.getTabAt(1).getId()))
                        .getStripLayoutTab();
        StripLayoutTab tab2 =
                tabStrip.expectTab(
                                ThreadUtils.runOnUiThreadBlocking(() -> model.getTabAt(2).getId()))
                        .getStripLayoutTab();

        // Simulate a hover into tab1.
        StripLayoutHelperManager stripLayoutHelperManager = tabStrip.getStripLayoutHelperManager();
        Assert.assertNotNull(
                "Hover card ViewStub should not be inflated before first hover event.",
                stripLayoutHelperManager.getTabHoverCardViewStubForTesting().getParent());
        float xEnter = tab1.getDrawX() + tab1.getWidth() / 2;
        float yEnter = tab1.getDrawY() + tab1.getHeight() / 2;
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        stripLayoutHelperManager.simulateHoverEventForTesting(
                                MotionEvent.ACTION_HOVER_ENTER, xEnter, yEnter));

        // Verify that the card view is inflated as expected.
        var hoverCardView =
                stripLayoutHelperManager
                        .getActiveStripLayoutHelper()
                        .getTabHoverCardViewForTesting();
        Assert.assertNotNull(
                "Hover card view should be set in normal StripLayoutHelper instance.",
                stripLayoutHelperManager
                        .getStripLayoutHelper(false)
                        .getTabHoverCardViewForTesting());

        // Verify that the card view background color is correctly set.
        Assert.assertEquals(
                "Hover card background color is incorrect.",
                TabUiThemeProvider.getTabHoverCardBackgroundTintList(
                        hoverCardView.getContext(), false),
                hoverCardView.getBackgroundTintList());

        StripLayoutTab lastHoveredTab =
                stripLayoutHelperManager.getActiveStripLayoutHelper().getLastHoveredTab();
        Assert.assertEquals("The last hovered tab is not set correctly.", tab1, lastHoveredTab);
        Assert.assertFalse("|mFolioAttached| for tab1 should be false.", tab1.getFolioAttached());
        Assert.assertEquals(
                "tab1 container bottom margin should match.",
                StripLayoutTabDelegate.FOLIO_DETACHED_BOTTOM_MARGIN_DP,
                tab1.getBottomMargin(),
                0.f);

        // Simulate a subsequent hover into the adjacent tab (tab2).
        float xMove = tab2.getDrawX() + tab2.getWidth() / 3;
        float yMove = tab2.getDrawY() + tab2.getHeight() / 3;
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        stripLayoutHelperManager.simulateHoverEventForTesting(
                                MotionEvent.ACTION_HOVER_MOVE, xMove, yMove));
        lastHoveredTab = stripLayoutHelperManager.getActiveStripLayoutHelper().getLastHoveredTab();
        Assert.assertEquals("The last hovered tab is not set correctly.", tab2, lastHoveredTab);
        Assert.assertFalse("|mFolioAttached| for tab2 should be false.", tab2.getFolioAttached());
        Assert.assertEquals(
                "tab2 container bottom margin should match.",
                StripLayoutTabDelegate.FOLIO_DETACHED_BOTTOM_MARGIN_DP,
                tab2.getBottomMargin(),
                0.f);

        // Simulate a subsequent hover outside tab2.
        float xExit = tab2.getDrawX() + 2 * tab2.getWidth();
        float yExit = tab2.getDrawY() + 2 * tab2.getHeight();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        stripLayoutHelperManager.simulateHoverEventForTesting(
                                MotionEvent.ACTION_HOVER_EXIT, xExit, yExit));
        lastHoveredTab = stripLayoutHelperManager.getActiveStripLayoutHelper().getLastHoveredTab();
        Assert.assertNull("The last hovered tab is not set correctly.", lastHoveredTab);
    }

    /** Tests hover cards shown in standard as well as incognito tab models. */
    @Test
    @LargeTest
    @Feature({"TabStrip"})
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testHoverOnTabStrip_switchTabModel() throws Exception {
        // Open regular tabs.
        WebPageStation page = openBlankTabs(2);

        // Select a tab to hover on.
        TabModel model = mActivityTestRule.getActivity().getTabModelSelector().getModel(false);
        var tabStrip = page.expectTabStrip();
        StripLayoutTab standardTab =
                tabStrip.expectTab(
                                ThreadUtils.runOnUiThreadBlocking(() -> model.getTabAt(1).getId()))
                        .getStripLayoutTab();

        // Simulate a hover into standardTab.
        StripLayoutHelperManager stripLayoutHelperManager = tabStrip.getStripLayoutHelperManager();
        float standardXEnter = standardTab.getDrawX() + standardTab.getWidth() / 2;
        float standardYEnter = standardTab.getDrawY() + standardTab.getHeight() / 2;
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        stripLayoutHelperManager.simulateHoverEventForTesting(
                                MotionEvent.ACTION_HOVER_ENTER, standardXEnter, standardYEnter));

        // Verify that the card view background color is correctly set.
        var hoverCardView =
                stripLayoutHelperManager
                        .getActiveStripLayoutHelper()
                        .getTabHoverCardViewForTesting();
        Assert.assertNotNull(
                "Hover card view should be set in normal StripLayoutHelper instance.",
                stripLayoutHelperManager
                        .getStripLayoutHelper(false)
                        .getTabHoverCardViewForTesting());
        Assert.assertEquals(
                "Hover card background color is incorrect.",
                TabUiThemeProvider.getTabHoverCardBackgroundTintList(
                        hoverCardView.getContext(), false),
                hoverCardView.getBackgroundTintList());

        // Open an incognito tab from the menu.
        IncognitoNewTabPageStation incognitoPage = page.openNewIncognitoTabFast();
        StripLayoutTab incognitoTab =
                incognitoPage.expectTabStrip().expectCurrentTab().getStripLayoutTab();

        // Simulate a hover into incognitoTab.
        float incognitoXEnter = incognitoTab.getDrawX() + incognitoTab.getWidth() / 2;
        float incognitoYEnter = incognitoTab.getDrawY() + incognitoTab.getHeight() / 2;
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        stripLayoutHelperManager.simulateHoverEventForTesting(
                                MotionEvent.ACTION_HOVER_ENTER, incognitoXEnter, incognitoYEnter));

        // Verify that the card view background color is correctly set.
        hoverCardView =
                stripLayoutHelperManager
                        .getActiveStripLayoutHelper()
                        .getTabHoverCardViewForTesting();
        Assert.assertNotNull(
                "Hover card view should be set in incognito StripLayoutHelper instance.",
                stripLayoutHelperManager
                        .getStripLayoutHelper(true)
                        .getTabHoverCardViewForTesting());
        Assert.assertEquals(
                "Hover card background color is incorrect.",
                TabUiThemeProvider.getTabHoverCardBackgroundTintList(
                        hoverCardView.getContext(), true),
                hoverCardView.getBackgroundTintList());
    }

    /** Tests hover cards shown in a separate incognito window. */
    @Test
    @LargeTest
    @Feature({"TabStrip"})
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    @MinAndroidSdkLevel(Build.VERSION_CODES.S)
    @RequiresRestart("Spawns a second window")
    public void testHoverOnTabStrip_OpenIncognitoAsNewWindow() {
        // Hover cards only show for inactive tabs, so open two tabs in a new incognito window.
        WebPageStation regularPage = mActivityTestRule.startOnBlankPage();
        IncognitoNewTabPageStation firstIncognitoPage =
                regularPage.openNewIncognitoTabOrWindowFast();
        Assert.assertNotEquals(
                "Incognito tab should open in a separate window.",
                regularPage.getActivity(),
                firstIncognitoPage.getActivity());
        int inactiveTabId = firstIncognitoPage.getTab().getId();
        var incognitoTabStrip = firstIncognitoPage.openNewIncognitoTabFast().expectTabStrip();

        var hoverCardView = hoverTabAndWaitForHoverCard(incognitoTabStrip, inactiveTabId);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        Assert.assertEquals(
                                "Hover card background color is incorrect.",
                                TabUiThemeProvider.getTabHoverCardBackgroundTintList(
                                        hoverCardView.getContext(), /* isIncognito= */ true),
                                hoverCardView.getBackgroundTintList()));
    }

    /** Tests that the tab hover state is cleared when the activity is paused. */
    @Test
    @LargeTest
    @Feature({"TabStrip"})
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @RequiresRestart(
            "Inflates hover card ViewStub and invokes onPauseWithNative/onResumeWithNative")
    public void testTabHoverStateClearedOnActivityPause() throws Exception {
        // Hover cards are only shown for inactive tabs, so open two tabs and hover on tab 0.
        WebPageStation page = openBlankTabs(1);
        var tabStrip = page.expectTabStrip();
        int inactiveTabId =
                ThreadUtils.runOnUiThreadBlocking(() -> page.getTabModel().getTabAt(0).getId());
        var hoverCardView = hoverTabAndWaitForHoverCard(tabStrip, inactiveTabId);
        StripLayoutHelperManager stripLayoutHelperManager = tabStrip.getStripLayoutHelperManager();

        // Simulate activity pause.
        // Note: This doesn't really pause the activity; it just triggers the code
        // that *would* be called if the activity were to be paused. We'll need to
        // balance this with an onResumeWithNative call before ending the test.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule.getActivity().onPauseWithNative();
                });

        try {
            // Validate that the hover card disappears and hovered state clears on pause.
            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(
                                "Hover card should be hidden.",
                                hoverCardView.getVisibility(),
                                Matchers.is(View.GONE));
                        Criteria.checkThat(
                                "The last hovered tab should be cleared on pause.",
                                stripLayoutHelperManager
                                        .getActiveStripLayoutHelper()
                                        .getLastHoveredTab(),
                                Matchers.nullValue());
                    });
        } finally {
            // Simulate activity resume.
            // Note: This doesn't really resume the activity; it just triggers the code
            // that *would* be called if the activity were to be resumed. The code above
            // pretended to pause the activity. We need this simulated resume so that
            // any book-keeping being performed by the activity balances out when the
            // activity is paused, and ultimately destroyed, as this test shuts down.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mActivityTestRule.getActivity().onResumeWithNative();
                    });
        }
    }

    /** Hovers inactive strip tab {@code tabId} and waits for its delayed hover card to show. */
    private TabHoverCardView hoverTabAndWaitForHoverCard(TabStripFacility<?> tabStrip, int tabId) {
        StripLayoutTab tab = tabStrip.expectTab(tabId).getStripLayoutTab();
        StripLayoutHelperManager manager = tabStrip.getStripLayoutHelperManager();
        TabHoverCardView hoverCardView =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            manager.simulateHoverEventForTesting(
                                    MotionEvent.ACTION_HOVER_ENTER,
                                    tab.getDrawX() + tab.getWidth() / 2,
                                    tab.getDrawY() + tab.getHeight() / 2);
                            return manager.getActiveStripLayoutHelper()
                                    .getTabHoverCardViewForTesting();
                        });
        Assert.assertNotNull("Hover card view should be inflated.", hoverCardView);
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                "Hover card should be visible.",
                                hoverCardView.getVisibility(),
                                Matchers.is(View.VISIBLE)));
        return hoverCardView;
    }

    /**
     * Clicks the strip tab at {@code index} and arrives at its web page.
     *
     * @param tabStrip The active {@link TabStripFacility}.
     * @param index The tab index to select in {@code tabStrip}'s tab model.
     * @return The {@link WebPageStation} for the selected tab.
     */
    private WebPageStation selectTab(TabStripFacility<?> tabStrip, int index) {
        int id =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> tabStrip.getHostStation().getTabModel().getTabAt(index).getId());
        return tabStrip.expectTab(id).select(WebPageStation.newBuilder());
    }

    /**
     * Clicks the close button of the strip tab at {@code index}, which is not selected.
     *
     * @param tabStrip The active {@link TabStripFacility}.
     * @param index The tab index to close in {@code tabStrip}'s tab model.
     */
    private void closeTab(TabStripFacility<?> tabStrip, int index) {
        int id =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> tabStrip.getHostStation().getTabModel().getTabAt(index).getId());
        tabStrip.expectTab(id).close();
    }

    /**
     * Compares a TabView with the corresponding model Tab. This tries to compare as many features
     * as possible making sure the TabView properly mirrors the Tab it represents.
     *
     * @param selector The TabModelSelector of the window that owns {@code manager}.
     * @param manager The StripLayoutHelperManager of the current Station's TabStripFacility.
     * @param incognito Whether or not this tab is incognito or not.
     * @param id The id of the tab to compare.
     */
    protected void compareTabViewWithModel(
            TabModelSelector selector, StripLayoutHelperManager manager, boolean incognito, int id)
            throws ExecutionException {
        TabModel model = selector.getModel(incognito);
        Tab tab = ThreadUtils.runOnUiThreadBlocking(() -> model.getTabById(id));
        StripLayoutHelper tabStrip = manager.getStripLayoutHelper(incognito);
        StripLayoutTab tabView = tabStrip.findTabById(id);

        Assert.assertTrue(
                "One of Tab and TabView does not exist",
                (tabView == null && tab == null) || (tabView != null && tab != null));

        if (tabView == null || tab == null) return;

        Assert.assertEquals("The IDs are not identical", tabView.getTabId(), tab.getId());

        assertTabVisibility(tabStrip, tabView);

        int tabIndexOnStrip =
                StripLayoutUtils.findIndexForTab(tabStrip.getStripLayoutTabsForTesting(), id);
        int tabIndexInModel = ThreadUtils.runOnUiThreadBlocking(() -> model.indexOf(tab));
        Assert.assertEquals(
                "The tab is not in the proper position ", tabIndexInModel, tabIndexOnStrip);

        if (ThreadUtils.runOnUiThreadBlocking(() -> TabModelUtils.getCurrentTab(model)) == tab
                && selector.isIncognitoSelected() == incognito) {
            int activeTabIndex = ThreadUtils.runOnUiThreadBlocking(() -> model.indexOf(tab));
            int activeStripTabIndex =
                    ThreadUtils.runOnUiThreadBlocking(() -> tabStrip.getActiveStripTabIndex());
            Assert.assertEquals(
                    "ChromeTab is not in the proper activation state",
                    activeTabIndex,
                    activeStripTabIndex);
        }

        // TODO(dtrainor): Compare favicon bitmaps?  Only compare a few pixels.
    }

    /**
     * Compares an entire TabStrip with the corresponding TabModel. This tries to compare as many
     * features as possible, including checking all of the tabs through compareTabViewWithModel. It
     * also checks that the incognito indicator is visible if the incognito tab is showing.
     *
     * @param tabStrip The TabStripFacility of the current Station.
     * @param incognito Whether or not to check the incognito or normal TabStrip.
     */
    protected void compareTabStripWithModel(TabStripFacility<?> tabStrip, boolean incognito)
            throws ExecutionException {
        TabModelSelector selector = tabStrip.getHostStation().getTabModelSelector();
        TabModel model = selector.getModel(incognito);
        StripLayoutHelperManager manager = tabStrip.getStripLayoutHelperManager();
        StripLayoutHelper strip = manager.getStripLayoutHelper(incognito);
        StripLayoutHelper activeStrip = manager.getActiveStripLayoutHelper();
        TabModel activeModel = selector.getCurrentModel();

        if (activeModel.isIncognito() == incognito) {
            Assert.assertEquals("TabStrip is not in the right visible state", strip, activeStrip);
        } else {
            Assert.assertTrue("TabStrip is not in the right visible state", model != activeModel);
        }

        CompositorButton incognitoIndicator = manager.getModelSelectorButton();
        if (!IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            if (activeModel.isIncognitoBranded()) {
                Assert.assertNotNull(
                        "Incognito indicator null in incognito mode", incognitoIndicator);
                Assert.assertTrue(
                        "Incognito indicator not visible in incognito mode",
                        incognitoIndicator.isVisible());
            } else if (getTabCountOnUiThread(selector.getModel(true)) == 0) {
                Assert.assertFalse(
                        "Incognito indicator visible in non incognito mode",
                        incognitoIndicator.isVisible());
            }
        } else {
            Assert.assertNull("Incognito indicator should be null.", incognitoIndicator);
        }

        for (int i = 0; i < getTabCountOnUiThread(model); ++i) {
            final int index = i;
            compareTabViewWithModel(
                    selector,
                    manager,
                    incognito,
                    ThreadUtils.runOnUiThreadBlocking(() -> model.getTabAt(index).getId()));
        }
    }

    /**
     * Compares all TabStrips with the corresponding TabModels. This also checks if the incognito
     * toggle is visible if necessary.
     *
     * @param tabStrip The TabStripFacility of the current Station.
     */
    protected void compareAllTabStripsWithModel(TabStripFacility<?> tabStrip)
            throws ExecutionException {
        compareTabStripWithModel(tabStrip, true);
        compareTabStripWithModel(tabStrip, false);
    }

    /** Check scrolling tab strip validity and auto-scrolling. */
    private void checkTabStrips(TabStripFacility<?> tabStrip) throws ExecutionException {
        TabModel model = tabStrip.getHostStation().getTabModel();
        int selectedTabIndex = getIndexOnUiThread(model);

        resetTabStripsOnUiThread();

        // Assert that the same tab is still selected.
        Assert.assertEquals(
                "The correct tab is not selected.", selectedTabIndex, getIndexOnUiThread(model));

        // Compare all TabStrips with corresponding TabModels.
        compareAllTabStripsWithModel(tabStrip);

        // The scrollingStripStacker should auto-scroll to make the selected tab visible.
        StripLayoutTab selectedLayoutTab =
                tabStrip.getStripLayoutHelperManager()
                        .getStripLayoutHelper(model.isIncognito())
                        .findTabById(
                                ThreadUtils.runOnUiThreadBlocking(
                                        () -> model.getTabAt(selectedTabIndex).getId()));
        assertTabVisibility(true, selectedLayoutTab);
    }

    /**
     * Scrolls the tab strip to the desired position and checks for validity.
     *
     * @param tabStrip The TabStripFacility of the current Station.
     * @param scrollOffset The end scroll position for the tab strip.
     */
    private void assertSetTabStripScrollOffset(TabStripFacility<?> tabStrip, final int scrollOffset)
            throws ExecutionException {
        StripLayoutHelperManager manager = tabStrip.getStripLayoutHelperManager();
        float actualScrollOffset =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            StripLayoutHelper strip = manager.getActiveStripLayoutHelper();
                            strip.setScrollOffsetForTesting(scrollOffset);
                            return strip.getScrollOffset();
                        });

        Assert.assertEquals("Tab strip scroll incorrect.", scrollOffset, actualScrollOffset, 0);
        compareAllTabStripsWithModel(tabStrip);
    }

    private float getTabStripFadeOpacityOnUiThread(StripLayoutHelper strip, boolean isLeft) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> isLeft ? strip.getLeftFadeOpacity() : strip.getRightFadeOpacity());
    }

    /**
     * Asserts that the left or right fade is fully hidden.
     *
     * @param strip The active StripLayoutHelper.
     * @param isLeft Whether the left fade should be checked.
     */
    private void assertTabStripFadeFullyHidden(StripLayoutHelper strip, boolean isLeft) {
        String side = isLeft ? "Left" : "Right";
        Assert.assertEquals(
                side + " tab strip fade visibility is incorrect.",
                0.f,
                getTabStripFadeOpacityOnUiThread(strip, isLeft),
                0);
    }

    /**
     * Asserts that the left or right fade is fully visible.
     *
     * @param strip The active StripLayoutHelper.
     * @param isLeft Whether the left fade should be checked.
     */
    private void assertTabStripFadeFullyVisible(StripLayoutHelper strip, boolean isLeft) {
        String side = isLeft ? "Left" : "Right";
        Assert.assertEquals(
                side + " tab strip fade visibility is incorrect.",
                1.f,
                getTabStripFadeOpacityOnUiThread(strip, isLeft),
                0);
    }

    /**
     * Asserts that the left or right fade is partially visible.
     *
     * @param strip The active StripLayoutHelper.
     * @param isLeft Whether the left fade should be checked.
     */
    private void assertTabStripFadePartiallyVisible(StripLayoutHelper strip, boolean isLeft) {
        String side = isLeft ? "Left" : "Right";
        float opacity = getTabStripFadeOpacityOnUiThread(strip, isLeft);
        Assert.assertTrue(
                side
                        + " tab strip fade expected to be partially visible (opacity="
                        + opacity
                        + ").",
                opacity > 0.f && opacity < 1.f);
    }

    /**
     * Checks visible percentage and visibility for the given tab. Should only be called when the
     * ScrollingStripStacker is in use.
     *
     * @param tabStrip The StripLayoutHelper that owns the tab.
     * @param tabView The StripLayoutTab associated with the tab to check.
     */
    private void assertTabVisibility(final StripLayoutHelper tabStrip, final StripLayoutTab tabView)
            throws ExecutionException {
        // Only tabs that can currently be seen on the screen should be visible.
        Boolean shouldBeVisible =
                ThreadUtils.runOnUiThreadBlocking(
                        new Callable<>() {
                            @Override
                            public Boolean call() {
                                return (tabView.getDrawX() + tabView.getWidth())
                                                >= tabStrip.getVisibleLeftBound()
                                        && tabView.getDrawX() <= tabStrip.getVisibleRightBound();
                            }
                        });
        assertTabVisibility(shouldBeVisible, tabView);
    }

    /**
     * Asserts whether a tab should be visible.
     *
     * @param shouldBeVisible Whether the tab should be visible.
     * @param tabView The StripLayoutTab associated with the tab to check.
     */
    private void assertTabVisibility(final Boolean shouldBeVisible, final StripLayoutTab tabView)
            throws ExecutionException {
        Boolean isVisible =
                ThreadUtils.runOnUiThreadBlocking(
                        new Callable<>() {
                            @Override
                            public Boolean call() {
                                return tabView.isVisible();
                            }
                        });

        Assert.assertEquals(
                "ChromeTab " + (shouldBeVisible ? "should" : "should not") + " be visible.",
                shouldBeVisible,
                isVisible);
    }

    /**
     * Asserts that the tab has the expected draw X position.
     *
     * @param expectedDrawX The expected draw X position.
     * @param tabView The StripLayoutTab associated with the tab to check.
     * @param index The index for the tab.
     */
    private void assertTabDrawX(float expectedDrawX, final StripLayoutTab tabView, int index)
            throws ExecutionException {
        Float tabDrawX =
                ThreadUtils.runOnUiThreadBlocking(
                        new Callable<>() {
                            @Override
                            public Float call() {
                                return tabView.getDrawX();
                            }
                        });

        Assert.assertEquals(
                "Incorrect draw position for tab at " + index, expectedDrawX, tabDrawX, 0.05f);
    }

    /**
     * Asserts that we get the keyboard status to be shown or hidden.
     *
     * @param expectsShown Whether shown status is expected.
     */
    private void assertWaitForKeyboardStatus(final boolean expectsShown) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mActivityTestRule
                                    .getKeyboardDelegate()
                                    .isKeyboardObscuring(
                                            mActivityTestRule.getActivityTab().getView()),
                            Matchers.is(expectsShown));
                });
    }
}
