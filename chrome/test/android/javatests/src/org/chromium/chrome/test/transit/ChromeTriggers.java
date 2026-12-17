// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;

import com.google.errorprone.annotations.CheckReturnValue;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Conditions;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.Station;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabUtils;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.hub.UndoSnackbarFacility;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.PageLoadStoppedCondition;
import org.chromium.chrome.test.transit.tabmodel.TabStateInitializedCondition;

/** Collection of Chrome-specific Triggers to start Transitions. */
public class ChromeTriggers {
    /**
     * Invoke a menu action from the app menu to perform a Transition.
     *
     * <p>Use this when the App menu is just a means to test something else. When the App Menu is
     * relevant, use one of the {@link AppMenuFacility} subclasses instead. This trigger calls the
     * handler directly and doesn't actually open the app menu. The direct call is faster since no
     * UI is involved and a good shortcut to speed up tests.
     */
    @CheckReturnValue
    public static TripBuilder invokeCustomMenuActionTo(
            int menuId, Station<? extends ChromeActivity> station) {
        return station.runTo(() -> invokeCustomMenuAction(menuId, station.getActivity()));
    }

    /**
     * Same as {@link #invokeCustomMenuActionTo(int, Station)}, for test utils and tests that don't
     * hold a Station for {@code activity}.
     */
    @CheckReturnValue
    public static TripBuilder invokeCustomMenuActionTo(int menuId, ChromeActivity activity) {
        return Triggers.runTo(() -> invokeCustomMenuAction(menuId, activity));
    }

    /**
     * Calls the menu handler of {@code activity} directly, without a Transition, for callers that
     * wait for the result themselves.
     *
     * <p>Use this when the App menu is just a means to test something else. When the App Menu is
     * relevant, use one of the {@link AppMenuFacility} subclasses instead.
     *
     * @throws AssertionError if the menu action isn't handled.
     */
    public static void invokeCustomMenuAction(int menuId, ChromeActivity activity) {
        // Assert on the instrumentation thread so the message isn't lost in a wrapped exception.
        boolean handled =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> activity.onMenuOrKeyboardAction(menuId, /* fromMenu= */ true));
        if (!handled) {
            throw new AssertionError(
                    "Menu action not handled: "
                            + activity.getResources().getResourceEntryName(menuId));
        }
    }

    /**
     * Closes all regular and incognito tabs programmatically and arrives at the regular tab
     * switcher.
     *
     * @param station The current Station.
     * @param facilities Facilities expected after closing, e.g. an {@link UndoSnackbarFacility}.
     */
    public static RegularTabSwitcherStation closeAllTabsProgrammatically(
            Station<ChromeTabbedActivity> station, Facility<?>... facilities) {
        TabModelSelector selector = station.getActivity().getTabModelSelector();
        return station.runOnUiThreadTo(
                        () -> {
                            TabClosureParams params =
                                    TabClosureParams.closeAllTabs()
                                            .uponExit(false)
                                            .tabClosingSource(TabClosingSource.GRID_TAB_SWITCHER)
                                            .build();
                            selector.getModel(/* incognito= */ false)
                                    .getTabRemover()
                                    .closeTabs(params, /* allowDialog= */ false);
                            selector.getModel(/* incognito= */ true)
                                    .getTabRemover()
                                    .closeTabs(params, /* allowDialog= */ false);
                        })
                .waitForAnd(
                        Conditions.equalsCondition(
                                "total tab count", selector::getTotalTabCount, 0))
                .arriveAt(new RegularTabSwitcherStation(), facilities);
    }

    /**
     * Selects the tab at |index| in the current tab model of |activity| programmatically and hops
     * on at it.
     *
     * <p>For tests that don't hold a page Station; those should use {@link
     * CtaPageStation#selectTabFast}. Waits for the tab state to be initialized first, since
     * selecting a tab before tabs are restored (e.g. after Activity recreation) does nothing.
     */
    public static CtaPageStation selectTabProgrammatically(
            ChromeTabbedActivity activity, int index) {
        TabModelSelector selector = activity.getTabModelSelector();
        Triggers.noopTo().waitFor(new TabStateInitializedCondition(() -> selector));
        TabModel tabModel = ThreadUtils.runOnUiThreadBlocking(selector::getCurrentModel);
        Tab tab = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(index));
        assertNotNull("No tab at index " + index, tab);
        assertNotEquals(
                "Tab at index " + index + " is already selected",
                index,
                (int) ThreadUtils.runOnUiThreadBlocking(tabModel::index));
        CtaPageStation page =
                Triggers.runOnUiThreadTo(() -> TabModelUtils.setIndex(tabModel, index))
                        .reach(
                                CtaPageStation.newGenericBuilder()
                                        .withIncognito(tabModel.isIncognitoBranded())
                                        .inSelectedTab()
                                        .hoppingOnAt(activity));
        // The page's TabSelectedCondition is fulfilled by any selected tab.
        assertEquals(tab, page.getTab());
        return page;
    }

    /**
     * Close the current tab of |station|'s current TabModel programmatically, without undo.
     *
     * <p>Also works while the tab switcher is showing, when there is no activity tab.
     */
    @CheckReturnValue
    public static TripBuilder closeCurrentTabTo(Station<ChromeTabbedActivity> station) {
        return closeCurrentTabTo(station, TabClosingSource.UNKNOWN);
    }

    /** {@link #closeCurrentTabTo(Station)} with an explicit closing source. */
    @CheckReturnValue
    public static TripBuilder closeCurrentTabTo(
            Station<ChromeTabbedActivity> station, @TabClosingSource int source) {
        return closeCurrentTabTo(station, station.getActivity(), source);
    }

    /**
     * {@link #closeCurrentTabTo(Station)} for Stations that are not bound to a
     * ChromeTabbedActivity, e.g. a Settings page shown in a tab.
     */
    @CheckReturnValue
    public static TripBuilder closeCurrentTabTo(Station<?> station, ChromeTabbedActivity activity) {
        return closeCurrentTabTo(station, activity, TabClosingSource.UNKNOWN);
    }

    /**
     * {@link #closeCurrentTabTo(Station, ChromeTabbedActivity)} with an explicit closing source.
     */
    @CheckReturnValue
    public static TripBuilder closeCurrentTabTo(
            Station<?> station, ChromeTabbedActivity activity, @TabClosingSource int source) {
        return closeCurrentTabTo(activity, source).withContext(station);
    }

    /**
     * {@link #closeCurrentTabTo(Station)} for tests that don't hold a Station.
     *
     * <p>Wait for the close with {@code waitFor(new TabClosingCondition(...))}.
     */
    @CheckReturnValue
    public static TripBuilder closeCurrentTabTo(ChromeTabbedActivity activity) {
        return closeCurrentTabTo(activity, TabClosingSource.UNKNOWN);
    }

    /** {@link #closeCurrentTabTo(ChromeTabbedActivity)} with an explicit closing source. */
    @CheckReturnValue
    public static TripBuilder closeCurrentTabTo(
            ChromeTabbedActivity activity, @TabClosingSource int source) {
        return Triggers.runOnUiThreadTo(
                () -> {
                    TabModel model = activity.getCurrentTabModel();
                    Tab tab = TabModelUtils.getCurrentTab(model);
                    assertNotNull("No current tab to close", tab);
                    model.getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(tab)
                                            .allowUndo(false)
                                            .tabClosingSource(source)
                                            .build(),
                                    /* allowDialog= */ false);
                });
    }

    /**
     * Switches |tab| to the desktop user agent programmatically to start a Trip and waits for the
     * resulting reload to stop.
     *
     * <p>|tab| must be a non-native page not already using the desktop user agent (check {@link
     * TabUtils#isUsingDesktopUserAgent} first, since desktop/tablets may already use it).
     */
    @CheckReturnValue
    public static TripBuilder switchToDesktopUserAgentTo(Tab tab) {
        return Triggers.runOnUiThreadTo(
                        () -> {
                            assertFalse(
                                    "Tab is already using desktop user agent",
                                    TabUtils.isUsingDesktopUserAgent(tab.getWebContents()));
                            assertFalse(
                                    "Native page will not reload on user agent switch",
                                    tab.isNativePage());
                            TabUtils.switchUserAgent(tab, /* switchToDesktop= */ true);
                        })
                .waitForAnd(new PageLoadStoppedCondition(tab, /* expectedUrl= */ null));
    }
}
