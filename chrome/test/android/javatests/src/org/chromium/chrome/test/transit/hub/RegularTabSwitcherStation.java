// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.hub;

import static androidx.test.espresso.matcher.ViewMatchers.isSelected;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.junit.Assert.assertEquals;

import static org.chromium.chrome.test.util.ChromeTabUtils.getTabCountOnUiThread;

import android.view.View;

import org.hamcrest.Matcher;

import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.Outcome;
import org.chromium.base.test.transit.Station;
import org.chromium.base.test.transit.ViewElementMatchesCondition;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.hub.PaneId;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.tabmodel.TabClosingCondition;

/** Regular tab switcher pane station. */
public class RegularTabSwitcherStation extends TabSwitcherStation {
    public static final Matcher<View> EMPTY_STATE_TEXT =
            withText(R.string.tabswitcher_no_tabs_empty_state);

    public RegularTabSwitcherStation() {
        super(/* isIncognito= */ false);

        assert regularTabsButtonElement != null;
        declareEnterCondition(
                new ViewElementMatchesCondition(regularTabsButtonElement, isSelected()));
    }

    // TODO(crbug.com/428030649): Remove after migrating callers.
    /**
     * @deprecated Use {@link #RegularTabSwitcherStation()} instead.
     */
    @Deprecated
    public RegularTabSwitcherStation(boolean regularTabsExist, boolean incognitoTabsExist) {
        this();
    }

    // TODO(crbug.com/428030649): Remove after migrating callers.
    /**
     * @deprecated Use {@link #RegularTabSwitcherStation()} instead.
     */
    @Deprecated
    public static RegularTabSwitcherStation from(TabModelSelector selector) {
        return new RegularTabSwitcherStation();
    }

    /**
     * Outcome: the current tab of |origin|'s current TabModel starts closing and the regular tab
     * switcher shows.
     *
     * <p>Static because |origin| can be the tab switcher itself.
     */
    public static Outcome<RegularTabSwitcherStation> afterClosingTab(
            Station<ChromeTabbedActivity> origin) {
        ChromeTabbedActivity activity = origin.getActivity();
        return Outcome.enter(new RegularTabSwitcherStation())
                .andWaitFor(new TabClosingCondition(activity::getCurrentTabModel));
    }

    // TODO(crbug.com/428030649): Remove after migrating callers.
    /**
     * @deprecated Use {@link #afterClosingTab(Station)} instead.
     */
    @Deprecated
    public static Outcome<RegularTabSwitcherStation> afterClosingTab(
            Station<ChromeTabbedActivity> origin,
            boolean regularTabsExist,
            boolean incognitoTabsExist) {
        return afterClosingTab(origin);
    }

    /**
     * Outcome: the last tab of |origin| closes and the empty regular tab switcher shows.
     *
     * <p>Asserts no other tab would be selected instead: |origin|'s tab is the last regular tab, or
     * the last incognito tab when there are no regular tabs.
     */
    public static Outcome<RegularTabSwitcherStation> afterClosingLastTab(CtaPageStation origin) {
        TabModelSelector tabModelSelector = origin.getTabModelSelector();
        int regularTabCount =
                getTabCountOnUiThread(tabModelSelector.getModel(/* incognito= */ false));
        if (origin.isIncognito()) {
            int incognitoTabCount =
                    getTabCountOnUiThread(tabModelSelector.getModel(/* incognito= */ true));
            incognitoTabCount--;
            assertEquals(
                    "Another incognito tab should be selected instead of entering the tab switcher",
                    0,
                    incognitoTabCount);
        } else {
            regularTabCount--;
        }
        assertEquals(
                "Another regular tab should be selected instead of entering the tab switcher",
                0,
                regularTabCount);
        return afterClosingTab(origin);
    }

    @Override
    public @PaneId int getPaneId() {
        return PaneId.TAB_SWITCHER;
    }

    @Override
    @SuppressWarnings("unchecked") // Covariant return: raw parent → parameterized subclass.
    public TabSwitcherAppMenuFacility<RegularTabSwitcherStation> openAppMenu() {
        return super.openAppMenu();
    }

    /** Open a new tab using the New Tab action button. */
    public RegularNewTabPageStation openNewTab() {
        return newTabButtonElement
                .clickTo()
                .reach(RegularNewTabPageStation.newBuilder().inNewTab());
    }

    public ArchiveMessageCardFacility expectArchiveMessageCard() {
        return noopTo().enterFacility(
                        new ArchiveMessageCardFacility(/* tabSwitcherStation= */ this));
    }

    /** Expect the empty state view to be displayed when there are no regular tabs. */
    public Facility<RegularTabSwitcherStation> expectEmptyState() {
        var emptyState = new Facility<RegularTabSwitcherStation>("EmptyState");
        emptyState.declareView(EMPTY_STATE_TEXT);
        return noopTo().enterFacility(emptyState);
    }
}
