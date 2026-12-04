// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.hub;

import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParent;

import static org.hamcrest.CoreMatchers.allOf;
import static org.hamcrest.CoreMatchers.instanceOf;
import static org.hamcrest.CoreMatchers.is;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.base.test.transit.ViewElement.unscopedOption;
import static org.chromium.chrome.test.util.ChromeTabUtils.getTabCountOnUiThread;

import android.view.View;

import androidx.recyclerview.widget.RecyclerView;

import com.google.errorprone.annotations.CheckReturnValue;

import org.hamcrest.Matcher;

import org.chromium.base.test.transit.TripBuilder;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.transit.ViewSpec;
import org.chromium.base.test.util.ViewActionOnDescendant;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.hub.HubUtils;
import org.chromium.chrome.browser.hub.PaneId;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tasks.tab_management.TabGridView;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.SoftKeyboardFacility;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.BasePageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.tabmodel.TabCountChangedCondition;
import org.chromium.chrome.test.util.TabBinningUtil;

import java.util.List;

/** The base station for Hub tab switcher stations. */
public abstract class TabSwitcherStation extends HubBaseStation {
    public static final Matcher<View> TAB_CLOSE_BUTTON =
            allOf(
                    withId(R.id.action_button),
                    isDescendantOfA(
                            allOf(
                                    withId(R.id.content_view),
                                    withParent(instanceOf(TabGridView.class)))),
                    isDisplayed());
    public static final Matcher<View> TAB_THUMBNAIL =
            allOf(
                    withId(R.id.tab_thumbnail),
                    isDescendantOfA(
                            allOf(
                                    withId(R.id.content_view),
                                    withParent(instanceOf(TabGridView.class)))),
                    isDisplayed());

    public ViewElement<RecyclerView> recyclerViewElement;
    public ViewElement<View> searchElement;
    public ViewElement<View> newTabButtonElement;
    public ViewElement<View> menuButtonElement;

    public TabSwitcherStation(
            boolean isIncognito, boolean regularTabsExist, boolean incognitoTabsExist) {
        super(isIncognito, regularTabsExist, incognitoTabsExist);

        declareElementFactory(
                mActivityElement,
                delayedElements -> {
                    // Unscoped because the bottom bar moves back to the page when leaving the Hub.
                    if (isBottomBarShowing()) {
                        newTabButtonElement =
                                delayedElements.declareView(
                                        withId(R.id.new_tab_button), unscopedOption());
                        delayedElements.declareNoView(
                                toolbarElement.descendant(withId(R.id.toolbar_action_button)));
                    } else {
                        newTabButtonElement =
                                delayedElements.declareView(
                                        toolbarElement.descendant(
                                                withId(R.id.toolbar_action_button)));
                    }
                    if (isBottomBarShowing() && BottomBarConfigUtils.shouldIncludeAppMenuButton()) {
                        menuButtonElement =
                                delayedElements.declareView(
                                        allOf(withId(R.id.menu_button), isDisplayed()),
                                        unscopedOption());
                    } else {
                        menuButtonElement =
                                delayedElements.declareView(
                                        toolbarElement.descendant(withId(R.id.menu_button)));
                    }

                    // Scope to the Hub toolbar: the NTP's fakebox uses the same R.id.search_box,
                    // so an unscoped matcher also matches the page behind the Hub. That makes the
                    // declareNoView() exit condition below impossible to fulfill when leaving the
                    // Hub back to an NTP.
                    ViewSpec<View> searchBox = toolbarElement.descendant(withId(R.id.search_box));
                    ViewSpec<View> searchLoupe =
                            toolbarElement.descendant(withId(R.id.search_loupe));
                    if (shouldHubSearchBoxBeVisible()) {
                        searchElement = delayedElements.declareView(searchLoupe);
                        delayedElements.declareNoView(searchBox);
                    } else {
                        searchElement = delayedElements.declareView(searchBox);
                        delayedElements.declareNoView(searchLoupe);
                    }
                });
    }

    /**
     * Opens the app menu.
     *
     * @return the {@link TabSwitcherAppMenuFacility} for the Hub.
     */
    public TabSwitcherAppMenuFacility openAppMenu() {
        return menuButtonElement
                .clickTo()
                .enterFacility(new TabSwitcherAppMenuFacility<>(mIsIncognito));
    }

    /** Shortcut to open a new tab programmatically as if selecting "New Tab" from the app menu. */
    public RegularNewTabPageStation openNewTabFast() {
        assert !mIsIncognito || !IncognitoUtils.shouldOpenIncognitoAsWindow()
                : "Regular tabs can only be opened in regular (non-incognito) windows.";
        return ChromeTriggers.invokeCustomMenuActionTo(R.id.new_tab_menu_id, this)
                .reach(RegularNewTabPageStation.newBuilder().inNewTab());
    }

    /**
     * Shortcut to open a new incognito tab programmatically as if selecting "New Incognito Tab"
     * from the app menu.
     */
    public IncognitoNewTabPageStation openNewIncognitoTabFast() {
        assert mIsIncognito || !IncognitoUtils.shouldOpenIncognitoAsWindow()
                : "Incognito tabs can only be opened in incognito windows.";
        return ChromeTriggers.invokeCustomMenuActionTo(R.id.new_incognito_tab_menu_id, this)
                .reach(IncognitoNewTabPageStation.newBuilder().inNewTab());
    }

    /**
     * Shortcut to open a new window programmatically as if selecting "New Window" from the app
     * menu.
     */
    public RegularNewTabPageStation openNewWindowFast() {
        return ChromeTriggers.invokeCustomMenuActionTo(R.id.new_window_menu_id, this)
                .reach(RegularNewTabPageStation.newBuilder().inNewWindow());
    }

    /**
     * Shortcut to open a new incognito window programmatically as if selecting "New Incognito
     * Window" from the app menu.
     */
    public IncognitoNewTabPageStation openNewIncognitoWindowFast() {
        return ChromeTriggers.invokeCustomMenuActionTo(R.id.new_incognito_window_menu_id, this)
                .reach(IncognitoNewTabPageStation.newBuilder().inNewWindow());
    }

    /**
     * Opens a new tab programmatically as if selecting "New Tab" from the app menu, or opens a new
     * window if we are currently in an incognito window that cannot open regular tabs.
     */
    public RegularNewTabPageStation openNewTabOrWindowFast() {
        if (IncognitoUtils.shouldOpenIncognitoAsWindow() && mIsIncognito) {
            return openNewWindowFast();
        } else {
            return openNewTabFast();
        }
    }

    /**
     * Opens a new incognito tab programmatically as if selecting "New Incognito Tab" from the app
     * menu, or opens a new incognito window if we are currently in a regular window that cannot
     * open incognito tabs.
     */
    public IncognitoNewTabPageStation openNewIncognitoTabOrWindowFast() {
        if (IncognitoUtils.shouldOpenIncognitoAsWindow() && !mIsIncognito) {
            return openNewIncognitoWindowFast();
        } else {
            return openNewIncognitoTabFast();
        }
    }

    /**
     * @param index The tab index to select.
     * @param destinationBuilder Builder for the specific type of {@link CtaPageStation} expected to
     *     appear.
     * @return Builder of the {@link CtaPageStation} for the tab that was selected.
     */
    public <T extends CtaPageStation> T selectTabAtIndex(
            int index, BasePageStation.Builder<T> destinationBuilder) {
        return selectTabAtCardIndexTo(index)
                .reach(destinationBuilder.withIncognito(mIsIncognito).inSelectedTab());
    }

    /** Click the thumbnail of the card at the given |index| to start a Trip. */
    @CheckReturnValue
    public TripBuilder selectTabAtCardIndexTo(int index) {
        return runTo(
                () ->
                        ViewActionOnDescendant.performOnRecyclerViewNthItemDescendant(
                                is(recyclerViewElement.value()), index, TAB_THUMBNAIL, click()));
    }

    /**
     * Close a tab and end in a destination.
     *
     * @param index The index of the tab to close.
     */
    public <T extends TabSwitcherStation> T closeTabAtIndex(
            int index, Class<T> expectedDestination) {
        TabModelSelector tabModelSelector = tabModelSelectorElement.value();
        boolean incognitoModelSelected = tabModelSelector.isOffTheRecordModelSelected();
        int expectedIncognitoTabs =
                getTabCountOnUiThread(tabModelSelector.getModel(/* incognito= */ true));
        int expectedRegularTabs =
                getTabCountOnUiThread(tabModelSelector.getModel(/* incognito= */ false));

        // By default stay in the same tab switcher state, unless closing the last incognito tab.
        boolean landInIncognitoSwitcher = false;
        if (getPaneId() == PaneId.INCOGNITO_TAB_SWITCHER) {
            assertTrue(incognitoModelSelected);
            expectedIncognitoTabs--;
            if (getTabCountOnUiThread(tabModelSelector.getCurrentModel()) <= 1) {
                landInIncognitoSwitcher = false;
            } else {
                landInIncognitoSwitcher = true;
            }
        } else {
            expectedRegularTabs--;
        }

        T tabSwitcher =
                expectedDestination.cast(
                        HubStationUtils.createHubStation(
                                landInIncognitoSwitcher
                                        ? PaneId.INCOGNITO_TAB_SWITCHER
                                        : PaneId.TAB_SWITCHER,
                                expectedRegularTabs > 0,
                                expectedIncognitoTabs > 0));
        return clickCloseTabOnCardIndexTo(index)
                .waitForAnd(
                        new TabCountChangedCondition(
                                tabModelSelector.getModel(incognitoModelSelected),
                                /* expectedChange= */ -1))
                .arriveAt(tabSwitcher);
    }

    /** Click the close tab button on the tab card at the given |index| to start a Trip. */
    @CheckReturnValue
    public TripBuilder clickCloseTabOnCardIndexTo(int index) {
        return runTo(
                () ->
                        ViewActionOnDescendant.performOnRecyclerViewNthItemDescendant(
                                is(recyclerViewElement.value()), index, TAB_CLOSE_BUTTON, click()));
    }

    /**
     * Returns to the previous tab via the back button.
     *
     * @param destinationBuilder Builder for the specific type of {@link CtaPageStation} expected to
     *     appear.
     * @return the {@link CtaPageStation} that Hub returned to.
     */
    public <T extends CtaPageStation> T leaveHubToPreviousTabViaBack(
            BasePageStation.Builder<T> destinationBuilder) {
        return pressBackTo().reach(destinationBuilder.withIncognito(mIsIncognito).inSelectedTab());
    }

    /** Expect a tab group card to exist. */
    public TabSwitcherGroupCardFacility expectGroupCard(List<Integer> tabIdsInGroup, String title) {
        TabModel currentModel = tabModelElement.value();
        int expectedCardIndex =
                runOnUiThreadBlocking(
                        () -> TabBinningUtil.getBinIndex(currentModel, tabIdsInGroup));
        return noopTo().enterFacility(
                        new TabSwitcherGroupCardFacility(expectedCardIndex, tabIdsInGroup, title));
    }

    /** Expect a tab card to exist. */
    public TabSwitcherTabCardFacility expectTabCard(int tabId, String title) {
        TabModel currentModel = tabModelElement.value();
        int expectedCardIndex =
                runOnUiThreadBlocking(() -> TabBinningUtil.getBinIndex(currentModel, tabId));
        return noopTo().enterFacility(
                        new TabSwitcherTabCardFacility(expectedCardIndex, tabId, title));
    }

    /** Verify the tab switcher card count. */
    public void verifyTabSwitcherCardCount(int count) {
        assertEquals(recyclerViewElement.value().getChildCount(), count);
    }

    public TabSwitcherSearchStation openTabSwitcherSearch() {
        TabSwitcherSearchStation searchStation = new TabSwitcherSearchStation(mIsIncognito);
        SoftKeyboardFacility softKeyboard = new SoftKeyboardFacility();
        searchElement.clickTo().arriveAt(searchStation, softKeyboard);
        softKeyboard.close();
        return searchStation;
    }

    /** Whether the bottom bar is shown in the Hub. */
    public boolean isBottomBarShowing() {
        return BottomBarConfigUtils.isBottomBarEnabled(mActivityElement.value())
                && BottomBarConfigUtils.shouldShowOnGts();
    }

    private boolean shouldHubSearchBoxBeVisible() {
        return HubUtils.isScreenWidthTablet(
                mActivityElement.value().getResources().getConfiguration().screenWidthDp);
    }
}
