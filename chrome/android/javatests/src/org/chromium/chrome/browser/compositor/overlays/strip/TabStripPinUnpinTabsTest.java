// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.base.test.transit.SimpleConditions.uiThreadCondition;
import static org.chromium.base.test.transit.ViewFinder.waitForView;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.PINNED_TAB_WIDTH_DP;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.TAB_OVERLAP_WIDTH_DP;

import androidx.test.filters.LargeTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.Journeys;
import org.chromium.chrome.test.transit.hub.UndoSnackbarFacility;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.tab_strip.TabStripFacility;
import org.chromium.chrome.test.transit.tabmodel.TabsPinnedStatusCondition;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;

/** Instrumentation tests for pinning and unpinning tabs on LFF tab strip */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
@DisableIf.Device(DeviceFormFactor.AUTOMOTIVE) // crbug.com/462592111
public class TabStripPinUnpinTabsTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private static final int TAB_COUNT = 5;
    private static final float PINNED_TAB_WIDTH_WITHOUT_OVERLAP =
            PINNED_TAB_WIDTH_DP - TAB_OVERLAP_WIDTH_DP;

    private TabStripFacility<CtaPageStation> mTabStrip;
    private StripLayoutHelper mStripLayoutHelper;
    private TabModel mTabModel;
    private float mStartOffset;

    @Before
    public void setUp() {
        // One tab is already created by startOnBlankPage().
        CtaPageStation page =
                Journeys.createTabsFast(
                        mActivityTestRule.startOnBlankPage(),
                        Collections.nCopies(
                                TAB_COUNT - 1, ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL),
                        /* isIncognito= */ false,
                        WebPageStation::newBuilder);
        mTabStrip = page.expectTabStrip();
        mStripLayoutHelper = mTabStrip.getStripLayoutHelper();
        mTabModel = page.getTabModel();
        mStartOffset =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mStripLayoutHelper.getStripLayoutTabsForTesting()[0].getDrawX());
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> mTabModel.clearMultiSelection(/* notifyObservers= */ false));
    }

    @Test
    @LargeTest
    public void testPinAndUnpin_OneByOne() {
        int lastPinnedIndex = 0;
        float expectedDrawX = mStartOffset;

        // Pin all tabs one by one via tab context menu.
        while (lastPinnedIndex < TAB_COUNT) {
            int tabIdToPin =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> {
                                StripLayoutTab tabToPin =
                                        mStripLayoutHelper
                                                .getStripLayoutTabsForTesting()[TAB_COUNT - 1];
                                assertFalse("Tab should not be pinned.", tabToPin.getIsPinned());
                                return tabToPin.getTabId();
                            });
            pinOrUnpinViaMenu(TAB_COUNT - 1, List.of(tabIdToPin), /* shouldBePinned= */ true);

            // Verify the tab is pinned, moved to the front and has correct width.
            final int pinnedIndex = lastPinnedIndex;
            final float pinnedDrawX = expectedDrawX;
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            verifyTabIsPinned(
                                    mStripLayoutHelper.getStripLayoutTabsForTesting()[pinnedIndex],
                                    tabIdToPin,
                                    pinnedDrawX));
            expectedDrawX += PINNED_TAB_WIDTH_WITHOUT_OVERLAP;
            lastPinnedIndex++;
        }

        while (lastPinnedIndex > 0) {
            lastPinnedIndex--;
            expectedDrawX -= PINNED_TAB_WIDTH_WITHOUT_OVERLAP;
            int tabIdToUnpin =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> {
                                StripLayoutTab tabToUnpin =
                                        mStripLayoutHelper.getStripLayoutTabsForTesting()[0];
                                assertTrue("Tab should be pinned.", tabToUnpin.getIsPinned());
                                return tabToUnpin.getTabId();
                            });
            pinOrUnpinViaMenu(
                    /* tabIndex= */ 0, List.of(tabIdToUnpin), /* shouldBePinned= */ false);

            // Verify the tab is unpinned, moved to the back and has correct width.
            final int unpinnedIndex = lastPinnedIndex;
            final float unpinnedDrawX = expectedDrawX;
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        StripLayoutTab tab =
                                mStripLayoutHelper.getStripLayoutTabsForTesting()[unpinnedIndex];
                        assertEquals(
                                "Unpinned tab should appear at the back.",
                                tabIdToUnpin,
                                tab.getTabId());
                        verifyTabIsUnpinned(tab, unpinnedDrawX);
                    });
        }
    }

    @Test
    @LargeTest
    public void testCloseAndRestorePinnedTab() {
        mTabStrip.pinTabsFast(0, 1, 2, 3, 4);

        String closeLabel =
                mActivityTestRule.getActivity().getResources().getString(R.string.close);
        for (int i = 0; i < TAB_COUNT; i++) {
            showMenu(i);

            // Verify the "Close" option is showing in tab context menu, then close the tab.
            UndoSnackbarFacility<CtaPageStation> undoSnackbar =
                    new UndoSnackbarFacility<>("Closed");
            waitForView(withText(closeLabel))
                    .clickTo()
                    .exitStateAnd()
                    .enterFacilityAnd(undoSnackbar)
                    .waitForAnd(
                            uiThreadCondition(
                                    "Tab closed",
                                    () -> whether(mTabModel.getCount() == TAB_COUNT - 1)))
                    .reach(mTabStrip.settled());

            // Verify the "Undo" snackbar is showing, then undo the closed tab.
            undoSnackbar
                    .pressUndoTo()
                    .waitForAnd(
                            uiThreadCondition(
                                    "Tab restored",
                                    () -> whether(mTabModel.getCount() == TAB_COUNT)))
                    .reach(mTabStrip.settled());

            // Verify all tabs remain pinned in both the model and the strip after undo.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertEquals(
                                "All tabs should be pinned in model.",
                                TAB_COUNT,
                                mTabModel.getPinnedTabsCount());
                        for (StripLayoutTab tab :
                                mStripLayoutHelper.getStripLayoutTabsForTesting()) {
                            assertTrue("Strip tab should be pinned.", tab.getIsPinned());
                        }
                    });
        }
    }

    @Test
    @LargeTest
    public void testPinGroupedTab() {
        // Group last two tabs.
        int firstGroupedIndex = 3;
        int secondGroupedIndex = 4;
        mTabStrip.createTabGroupFast(firstGroupedIndex, secondGroupedIndex);

        // Verify group is created with the last two tabs.
        int tabIdToPin =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            StripLayoutTab tabToPin =
                                    mStripLayoutHelper
                                            .getStripLayoutTabsForTesting()[firstGroupedIndex];
                            var tab = mTabModel.getTabById(tabToPin.getTabId());
                            assertEquals(firstGroupedIndex, mTabModel.indexOf(tab));
                            assertFalse(tabToPin.getIsPinned());
                            assertNotNull(tab.getTabGroupId());
                            return tabToPin.getTabId();
                        });

        // Open menu and pin tab.
        pinOrUnpinViaMenu(firstGroupedIndex, List.of(tabIdToPin), /* shouldBePinned= */ true);

        // Verify the tab is ungrouped, pinned, moved to the front, and has the correct width.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var tab = mTabModel.getTabById(tabIdToPin);
                    assertFalse("Tab should be ungrouped.", mTabModel.isTabInTabGroup(tab));
                    assertEquals(0, mTabModel.indexOf(tab));
                    verifyTabIsPinned(
                            mStripLayoutHelper.getStripLayoutTabsForTesting()[0],
                            tabIdToPin,
                            /* expectedDrawX= */ mStartOffset);
                });
    }

    @Test
    @LargeTest
    public void testPinAndUnpin_AllTabs() {
        pinAndUnpinMultiSelectedTabs(/* pinMenuTabIndex= */ 0, selectTabIndices(0, 1, 2, 3, 4));
    }

    @Test
    @LargeTest
    public void testPinAndUnpin_MultipleTabs() {
        pinAndUnpinMultiSelectedTabs(/* pinMenuTabIndex= */ 4, selectTabIndices(3, 4));
    }

    @Test
    @LargeTest
    public void testPinAndUnpin_MultipleTabs_MixedPinnedUnPinned_PinTabs() {
        mTabStrip.pinTabsFast(0);
        pinAndUnpinMultiSelectedTabs(/* pinMenuTabIndex= */ 4, selectTabIndices(0, 3, 4));
    }

    private void pinAndUnpinMultiSelectedTabs(int pinMenuTabIndex, List<Integer> tabIds) {
        // Show menu to bulk pin tabs.
        pinOrUnpinViaMenu(pinMenuTabIndex, tabIds, /* shouldBePinned= */ true);
        verifyAllTabsState(tabIds);

        // Show menu to bulk unpin tabs.
        pinOrUnpinViaMenu(/* tabIndex= */ 0, tabIds, /* shouldBePinned= */ false);
        verifyAllTabsState(List.of());
    }

    private List<Integer> selectTabIndices(int... indices) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
                    Set<Integer> tabIdSet = new LinkedHashSet<>();
                    for (int index : indices) {
                        tabIdSet.add(tabs[index].getTabId());
                    }
                    mTabModel.setTabsMultiSelected(tabIdSet, /* isSelected= */ true);
                    return new ArrayList<>(tabIdSet);
                });
    }

    private void showMenu(int tabIndex) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    StripLayoutTab tab =
                            mStripLayoutHelper.getStripLayoutTabsForTesting()[tabIndex];
                    float x = tab.getDrawX() + tab.getWidth() / 2;
                    float y = tab.getDrawY() + tab.getHeight() / 2;
                    mTabStrip.getStripLayoutHelperManager().simulateLongPress(x, y);
                });
    }

    private void pinOrUnpinViaMenu(int tabIndex, List<Integer> tabIds, boolean shouldBePinned) {
        String label =
                mActivityTestRule
                        .getActivity()
                        .getResources()
                        .getQuantityString(
                                shouldBePinned
                                        ? R.plurals.pin_tabs_menu_item
                                        : R.plurals.unpin_tabs_menu_item,
                                tabIds.size());
        showMenu(tabIndex);
        waitForView(withText(label))
                .clickTo()
                .exitStateAnd()
                .waitForAnd(new TabsPinnedStatusCondition(mTabModel, tabIds, shouldBePinned))
                .reach(mTabStrip.settled());
    }

    private void verifyAllTabsState(List<Integer> expectedPinnedTabIds) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
                    float expectedDrawX = mStartOffset;
                    for (int i = 0; i < tabs.length; i++) {
                        if (i < expectedPinnedTabIds.size()) {
                            verifyTabIsPinned(tabs[i], expectedPinnedTabIds.get(i), expectedDrawX);
                            expectedDrawX += PINNED_TAB_WIDTH_WITHOUT_OVERLAP;
                        } else {
                            verifyTabIsUnpinned(tabs[i], expectedDrawX);
                            expectedDrawX += tabs[i].getWidth() - TAB_OVERLAP_WIDTH_DP;
                        }
                    }
                });
    }

    private void verifyTabIsPinned(StripLayoutTab tab, int expectedTabId, float expectedDrawX) {
        assertEquals("Pinned tab should appear at front.", expectedTabId, tab.getTabId());
        assertTrue("Tab should be pinned.", tab.getIsPinned());
        assertEquals("Pinned tab width is incorrect.", PINNED_TAB_WIDTH_DP, tab.getWidth(), 0.1f);
        assertEquals("Pinned tab drawX is incorrect.", expectedDrawX, tab.getDrawX(), 0.1f);
    }

    private void verifyTabIsUnpinned(StripLayoutTab tab, float expectedDrawX) {
        assertFalse("Tab should not be pinned.", tab.getIsPinned());
        assertTrue("Unpinned tab width is incorrect.", PINNED_TAB_WIDTH_DP < tab.getWidth());
        assertEquals("Unpinned tab drawX is incorrect.", expectedDrawX, tab.getDrawX(), 0.1f);
    }
}
