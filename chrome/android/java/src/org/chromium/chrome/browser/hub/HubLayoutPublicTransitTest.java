// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.hub;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.test.transit.TransitAsserts.assertFinalDestination;
import static org.chromium.base.test.transit.TransitAsserts.assertFinalDestinations;
import static org.chromium.base.test.transit.Triggers.runOnUiThreadTo;
import static org.chromium.chrome.browser.flags.ChromeFeatureList.START_SURFACE_RETURN_TIME;

import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mockito;

import org.chromium.base.FeatureOverrides;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.ActivityElement;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.educational_tip.EducationalTipModuleUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.setup_list.SetupListManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.hub.IncognitoTabSwitcherStation;
import org.chromium.chrome.test.transit.hub.NewTabGroupDialogFacility;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.hub.TabSwitcherAppMenuFacility;
import org.chromium.chrome.test.transit.hub.TabSwitcherListEditorFacility;
import org.chromium.chrome.test.transit.layouts.LayoutTypeVisibleCondition;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.List;

/** Public transit instrumentation/integration test of Hub. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DisableFeatures(TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_STARTUP_PROMOS})
@Batch(Batch.PER_CLASS)
public class HubLayoutPublicTransitTest {
    @Rule
    public AutoResetCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();

    @Before
    public void setUp() {
        SetupListManager setupListManager = Mockito.mock(SetupListManager.class);
        Mockito.when(setupListManager.isSetupListActive()).thenReturn(false);
        SetupListManager.setInstanceForTesting(setupListManager);
        EducationalTipModuleUtils.setEducationalTipActiveForTesting(false);
    }

    @Test
    @LargeTest
    @DisabledTest(message = "crbug.com/567353272")
    public void testEnterAndExitHub() {
        WebPageStation firstPage = mCtaTestRule.startOnBlankPage();
        RegularTabSwitcherStation tabSwitcher = firstPage.openRegularTabSwitcher();

        firstPage = tabSwitcher.leaveHubToPreviousTabViaBack(WebPageStation.newBuilder());

        assertFinalDestination(firstPage);
    }

    @Test
    @LargeTest
    public void testEnterHubAndLeaveViaAppMenuNewTab() {
        WebPageStation firstPage = mCtaTestRule.startOnBlankPage();
        RegularTabSwitcherStation tabSwitcher = firstPage.openRegularTabSwitcher();

        TabSwitcherAppMenuFacility appMenu = tabSwitcher.openAppMenu();
        RegularNewTabPageStation newTab = appMenu.openNewTab();

        assertFinalDestination(newTab);
    }

    @Test
    @LargeTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/562154748
    @DisabledTest(message = "crbug.com/567353272")
    public void testEnterHubAndLeaveViaAppMenuNewIncognitoTab() {
        WebPageStation firstPage = mCtaTestRule.startOnBlankPage();
        RegularTabSwitcherStation tabSwitcher = firstPage.openRegularTabSwitcher();

        TabSwitcherAppMenuFacility appMenu = tabSwitcher.openAppMenu();
        IncognitoNewTabPageStation newIncognitoTab = appMenu.openNewIncognitoTabOrWindow();

        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            assertFinalDestinations(tabSwitcher, newIncognitoTab);
        } else {
            assertFinalDestination(newIncognitoTab);
        }
    }

    @Test
    @LargeTest
    // TODO(crbug.com/457847264): Test disabled for Incognito windowing.
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testChangeTabSwitcherPanes() {
        IncognitoTabSwitcherStation incognitoTabSwitcher =
                mCtaTestRule
                        .startOnBlankPage()
                        .openNewIncognitoTabFast()
                        .openIncognitoTabSwitcher();

        RegularTabSwitcherStation regularTabSwitcher = incognitoTabSwitcher.selectRegularTabsPane();
        incognitoTabSwitcher = regularTabSwitcher.selectIncognitoTabsPane();

        // Go back to a PageStation for AutoResetCtaTransitTestRule to reset state.
        incognitoTabSwitcher.selectTabAtIndex(0, IncognitoNewTabPageStation.newBuilder());
    }

    @Test
    @LargeTest
    @DisabledTest(message = "crbug.com/567353272")
    public void testTabGroupPane_newTabGroup() {
        WebPageStation firstPage = mCtaTestRule.startOnBlankPage();
        int firstTabId = firstPage.loadedTabElement.value().getId();
        RegularTabSwitcherStation tabSwitcher = firstPage.openRegularTabSwitcher();
        TabSwitcherListEditorFacility<RegularTabSwitcherStation> editor =
                tabSwitcher.openAppMenu().clickSelectTabs();
        editor = editor.addTabToSelection(0, firstTabId);

        NewTabGroupDialogFacility<RegularTabSwitcherStation> dialog =
                editor.openAppMenuWithEditor().groupTabs();
        dialog = dialog.inputName("test_tab_group_name");
        dialog = dialog.pickColor(TabGroupColorId.RED);
        dialog.pressDone();

        RegularNewTabPageStation finalStation =
                tabSwitcher
                        .selectTabGroupsPane()
                        .createNewTabGroup()
                        .pressDoneAsPartOfFlow()
                        // Go back to a PageStation for AutoResetCtaTransitTestRule to reset state.
                        .openNewRegularTab();
        assertFinalDestination(finalStation);
    }

    @Test
    @LargeTest
    @DisabledTest(message = "crbug.com/567353272")
    public void testRegularTabSwitcher_newTabGroup() {
        WebPageStation firstPage = mCtaTestRule.startOnBlankPage();
        RegularNewTabPageStation finalPage =
                firstPage
                        .openRegularTabSwitcher()
                        .openAppMenu()
                        .openNewTabGroup()
                        .pressDoneAsPartOfFlow()
                        // Go back to a PageStation for AutoResetCtaTransitTestRule to reset state.
                        .openNewRegularTab();

        assertFinalDestination(finalPage);
    }

    @Test
    @LargeTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511286726
    @DisabledTest(message = "crbug.com/567353272")
    public void testIncognitoTabSwitcherStation_newTabGroup() {
        WebPageStation firstPage = mCtaTestRule.startOnBlankPage();
        IncognitoNewTabPageStation incognitoNewTabPageStation =
                firstPage
                        .openNewIncognitoTabOrWindowFast()
                        .openIncognitoTabSwitcher()
                        .openAppMenu()
                        .openNewTabGroup()
                        .pressDoneAsPartOfFlow()
                        .openNewIncognitoTab();

        // Go back to a PageStation for AutoResetCtaTransitTestRule to reset state.
        // Reset not needed for incognito window.
        if (!IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            RegularNewTabPageStation secondPage =
                    incognitoNewTabPageStation.openAppMenu().openNewTab();
            assertFinalDestination(secondPage);
        } else {
            assertFinalDestinations(firstPage, incognitoNewTabPageStation);
        }
    }

    @Test
    @LargeTest
    @EnableFeatures({START_SURFACE_RETURN_TIME})
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testExitHubOnStartSurfaceAsNtp() {
        FeatureOverrides.overrideParam(
                ChromeFeatures.StartSurfaceReturnTime.NAME,
                ChromeFeatures.StartSurfaceReturnTimeTabletSecs.NAME,
                0);

        WebPageStation blankPage = mCtaTestRule.startOnBlankPage();
        RegularNewTabPageStation newTabPage = blankPage.openNewTabFast();
        RegularTabSwitcherStation tabSwitcher = newTabPage.openRegularTabSwitcher();
        blankPage = tabSwitcher.selectTabAtIndex(0, WebPageStation.newBuilder());
        tabSwitcher = blankPage.openRegularTabSwitcher();

        newTabPage =
                mCtaTestRule
                        .pauseAndResumeActivityTo(tabSwitcher)
                        .withTimeout(ActivityElement.NEW_TASK_TIMEOUT_MS)
                        .arriveAt(
                                RegularNewTabPageStation.newBuilder()
                                        .initSelectingExistingTab()
                                        .build());

        assertFinalDestination(newTabPage);
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW)
    public void testSplitViewVisibility_EnterAndExitHubHidesAndShowsBothPanes() {
        // Arrange: create a foreground Split View (tab0, tab1) with tab1 active.
        WebPageStation page0 = mCtaTestRule.startOnBlankPage();
        Tab tab0 = page0.getTab();
        WebPageStation page1 = page0.openFakeLinkToWebPage("about:blank");
        Tab tab1 = page1.getTab();
        TabModelSelector selector = mCtaTestRule.getActivity().getTabModelSelector();
        TabModel regularModel = selector.getModel(/* incognito= */ false);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                regularModel.createSplit(
                                        List.of(tab0, tab1),
                                        new SplitTabVisualData(
                                                SplitTabLayout.SIDE_BY_SIDE,
                                                /* splitRatio= */ 0.5f)));
        assertNotNull(splitTabId);
        assertFalse(ThreadUtils.runOnUiThreadBlocking(tab0::isHidden));
        assertFalse(ThreadUtils.runOnUiThreadBlocking(tab1::isHidden));
        assertEquals(
                List.of(tab0, tab1),
                ThreadUtils.runOnUiThreadBlocking(
                        () -> selector.getForegroundTabsSupplier().get()));

        var layoutManager = mCtaTestRule.getActivity().getLayoutManager();

        // Act & Assert 1: entering Hub hides both Split View panes.
        showLayout(layoutManager, LayoutType.HUB);
        assertTrue(ThreadUtils.runOnUiThreadBlocking(tab0::isHidden));
        assertTrue(ThreadUtils.runOnUiThreadBlocking(tab1::isHidden));

        // Act & Assert 2: exiting Hub back to browsing shows both Split View panes.
        showLayout(layoutManager, LayoutType.BROWSING);
        assertFalse(ThreadUtils.runOnUiThreadBlocking(tab0::isHidden));
        assertFalse(ThreadUtils.runOnUiThreadBlocking(tab1::isHidden));
        assertEquals(
                List.of(tab0, tab1),
                ThreadUtils.runOnUiThreadBlocking(
                        () -> selector.getForegroundTabsSupplier().get()));
    }

    /**
     * Switches to {@code layoutType} without animation and waits for the transition to complete.
     *
     * <p>Uses a 10-second timeout instead of {@code LayoutTestUtils.startShowingAndWaitForLayout}
     * (which uses Public Transit's 5-second default) because showing a tab can stall the browser
     * compositor for up to 5 seconds while waiting for the renderer's first frame, which races the
     * default timeout and can cause flaky tests.
     */
    private static void showLayout(LayoutManager layoutManager, @LayoutType int layoutType) {
        runOnUiThreadTo(() -> layoutManager.showLayout(layoutType, /* animate= */ false))
                .withPossiblyAlreadyFulfilled()
                .withTimeout(10000L)
                .waitFor(new LayoutTypeVisibleCondition(layoutManager, layoutType));
    }
}
