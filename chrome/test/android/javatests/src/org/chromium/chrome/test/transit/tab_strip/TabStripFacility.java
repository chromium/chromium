// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.tab_strip;

import static org.chromium.base.test.transit.Condition.fulfilled;
import static org.chromium.base.test.transit.Condition.notFulfilled;
import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.build.NullUtil.assumeNonNull;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Element;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.Outcome;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutGroupTitle;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelper;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelperManager;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutTab;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.BasePageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.tab_search.TabSearchOverlayFacility;
import org.chromium.chrome.test.transit.tabmodel.TabGroupCreatedCondition;
import org.chromium.chrome.test.transit.tabmodel.TabModelSelectedCondition;
import org.chromium.chrome.test.transit.tabmodel.TabsPinnedStatusCondition;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.LocalizationUtils;

import java.util.ArrayList;
import java.util.List;

/**
 * The horizontal tab strip of tablets and desktop, entered with {@link
 * CtaPageStation#expectTabStrip()}.
 *
 * <p>Its tabs and buttons are {@link StripViewElement}s: found in the strip model, checked with
 * {@link StripViewCondition} (clickable: a click on the center reaches the view), and clicked with
 * {@link StripLayoutHelperManager#simulateClick}.
 *
 * <p>Strip tabs are {@link StripTabFacility}s, entered with {@link #expectTab(int)}.
 *
 * @param <HostStationT> the type of host {@link CtaPageStation}. The strip isn't shown in the Hub.
 */
@NullMarked
public class TabStripFacility<HostStationT extends CtaPageStation> extends Facility<HostStationT> {
    // Creating and loading a new tab can exceed Transit's default timeout.
    private static final long NEW_TAB_TIMEOUT_MS = 10000L;

    // How far after the new tab button openContextMenu() long-presses.
    private static final float EMPTY_SPACE_OFFSET_DP = 50f;

    public Element<StripLayoutHelperManager> stripLayoutHelperManagerElement;
    public StripViewElement<CompositorButton> newTabButtonElement;

    /** Declared only with tab search on desktop. */
    public @Nullable StripViewElement<CompositorButton> tabSearchButtonElement;

    /** Declared only when there are incognito tabs in this window. */
    public @Nullable StripViewElement<CompositorButton> modelSelectorButtonElement;

    public TabStripFacility() {
        super("TabStripFacility");
    }

    @Initializer
    @Override
    public void declareExtraElements() {
        boolean incognito = mHostStation.isIncognito();
        stripLayoutHelperManagerElement =
                declareEnterConditionAsElement(
                        new StripLayoutHelperManagerCondition(
                                assumeNonNull(mHostStation.getActivityElement())));
        newTabButtonElement =
                declareElement(
                        new StripViewElement<>(
                                stripLayoutHelperManagerElement,
                                incognito,
                                "New tab button",
                                manager ->
                                        manager.getStripLayoutHelper(incognito).getNewTabButton(),
                                /* optional= */ false));
        // See StripLayoutHelper#createTabSearchButton().
        if (ChromeFeatureList.sTabSearchForDesktop.isEnabled()) {
            tabSearchButtonElement =
                    declareElement(
                            new StripViewElement<>(
                                    stripLayoutHelperManagerElement,
                                    incognito,
                                    "Tab search button",
                                    manager ->
                                            manager.getStripLayoutHelper(incognito)
                                                    .getTabSearchButton(),
                                    /* optional= */ false));
        }
        // See StripLayoutTrailingButtonsCoordinator#shouldModelSelectorButtonBeVisible().
        if (!IncognitoUtils.shouldOpenIncognitoAsWindow() && hasIncognitoTabs()) {
            modelSelectorButtonElement =
                    declareElement(
                            new StripViewElement<>(
                                    stripLayoutHelperManagerElement,
                                    incognito,
                                    "Model selector button",
                                    StripLayoutHelperManager::getModelSelectorButton,
                                    /* optional= */ false));
        }
    }

    /**
     * Expects the tab of |tabId| to be clickable on the strip. Its close button is optional, since
     * it's hidden on narrow, pinned or closing tabs.
     */
    public StripTabFacility<HostStationT> expectTab(int tabId) {
        return noopTo().enterFacility(new StripTabFacility<>(this, tabId));
    }

    /** Expects the host Station's tab to be clickable on the strip, see {@link #expectTab(int)}. */
    public StripTabFacility<HostStationT> expectCurrentTab() {
        return expectTab(mHostStation.getTab().getId());
    }

    /** Expects the title of the tab group {@code tabGroupId} to be clickable on the strip. */
    public StripGroupTitleFacility<HostStationT> expectGroupTitle(TabGroupId tabGroupId) {
        return noopTo().enterFacility(new StripGroupTitleFacility<>(this, tabGroupId));
    }

    public StripLayoutHelperManager getStripLayoutHelperManager() {
        return stripLayoutHelperManagerElement.value();
    }

    /** Returns the {@link StripLayoutHelper} of the host Station's model (regular or incognito). */
    public StripLayoutHelper getStripLayoutHelper() {
        return getStripLayoutHelperManager().getStripLayoutHelper(mHostStation.isIncognito());
    }

    /**
     * Outcome: the strip is fully shown and settled, see {@link StripViewCondition}. It's already
     * reached if the strip is settled before the Trigger.
     */
    public Outcome<@Nullable Void> settled() {
        boolean incognito = mHostStation.isIncognito();
        return Outcome.waitFor(
                SimpleConditions.<StripLayoutHelperManager>uiThreadCondition(
                        "Tab strip settled",
                        stripLayoutHelperManagerElement,
                        manager -> {
                            @Nullable String notSettled =
                                    StripViewCondition.whyNotSettled(manager, incognito);
                            return whether(notSettled == null, notSettled);
                        }));
    }

    /** Clicks the new tab button of the regular strip and arrives at the new tab's NTP. */
    public RegularNewTabPageStation openNewTab() {
        assert !mHostStation.isIncognito() : "Use openNewIncognitoTab() on the incognito strip";
        return newTabButtonElement
                .clickTo()
                .withTimeout(NEW_TAB_TIMEOUT_MS)
                .arriveAt(RegularNewTabPageStation.newBuilder().initOpeningNewTab().build());
    }

    /** Clicks the new tab button of the incognito strip and arrives at the new tab's NTP. */
    public IncognitoNewTabPageStation openNewIncognitoTab() {
        assert mHostStation.isIncognito() : "Use openNewTab() on the regular strip";
        return newTabButtonElement
                .clickTo()
                .withTimeout(NEW_TAB_TIMEOUT_MS)
                .arriveAt(IncognitoNewTabPageStation.newBuilder().initOpeningNewTab().build());
    }

    /**
     * Clicks the model selector button and arrives at the selected tab of the other model (regular
     * or incognito).
     *
     * @param destinationBuilder Builder of the expected {@link CtaPageStation}, e.g. {@code
     *     WebPageStation.newBuilder()}.
     * @return the {@link CtaPageStation} of the other model's selected tab.
     */
    public <PageStationT extends CtaPageStation> PageStationT switchModel(
            BasePageStation.Builder<PageStationT> destinationBuilder) {
        return switchModelTo().reach(otherModelSelected(destinationBuilder));
    }

    /** Starts a Trip clicking the model selector button. Reach {@link #otherModelSelected}. */
    public TripBuilder switchModelTo() {
        assert modelSelectorButtonElement != null : "No incognito tabs in this window";
        return modelSelectorButtonElement.clickTo();
    }

    /**
     * Outcome: the other model (regular or incognito) is selected and shows its selected tab.
     *
     * @param destinationBuilder Builder of the expected {@link CtaPageStation}, e.g. {@code
     *     WebPageStation.newBuilder()}.
     */
    public <PageStationT extends CtaPageStation> Outcome<PageStationT> otherModelSelected(
            BasePageStation.Builder<PageStationT> destinationBuilder) {
        boolean expectIncognito = !mHostStation.isIncognito();
        @Nullable Tab otherModelTab =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                TabModelUtils.getCurrentTab(
                                        mHostStation
                                                .getTabModelSelector()
                                                .getModel(expectIncognito)));
        assert otherModelTab != null : "No selected tab in the other model";
        return Outcome.enter(
                        destinationBuilder
                                .withIncognito(expectIncognito)
                                .withTabAlreadySelected(otherModelTab)
                                .build())
                .andWaitFor(
                        new TabModelSelectedCondition(
                                mHostStation.tabModelSelectorElement, expectIncognito));
    }

    /**
     * Long-presses the empty space after the new tab button and opens the tab strip context menu.
     */
    public TabStripContextMenuFacility<HostStationT> openContextMenu() {
        return runOnUiThreadTo(
                        () -> {
                            StripLayoutHelperManager manager =
                                    stripLayoutHelperManagerElement.value();
                            CompositorButton newTabButton = newTabButtonElement.value();
                            // See StripLayoutHelper#getViewAtPositionX().
                            float x =
                                    LocalizationUtils.isLayoutRtl()
                                            ? newTabButton.getDrawX() - EMPTY_SPACE_OFFSET_DP
                                            : newTabButton.getDrawX()
                                                    + newTabButton.getWidth()
                                                    + EMPTY_SPACE_OFFSET_DP;
                            float y = manager.getHeight() / 2;
                            assert x >= 0
                                            && x <= manager.getWidth()
                                            && manager.getClickedViewForTesting(x, y) == null
                                    : "No empty space at x=" + x;
                            manager.simulateLongPress(x, y);
                        })
                .enterFacility(new TabStripContextMenuFacility<>());
    }

    /** Clicks the tab search button and opens the Tab Search overlay. */
    public TabSearchOverlayFacility<HostStationT> openTabSearchOverlay() {
        assert tabSearchButtonElement != null : "Tab search is off";
        return tabSearchButtonElement
                .clickTo()
                .withTimeout(TabSearchOverlayFacility.OPEN_TIMEOUT_MS)
                .enterFacility(new TabSearchOverlayFacility<>());
    }

    /**
     * Pins the unpinned tabs at {@code indices} programmatically and waits until they are pinned
     * and the strip settles.
     */
    public void pinTabsFast(int... indices) {
        assert indices.length > 0 : "Must specify at least one tab index to pin";
        TabModel model = mHostStation.getTabModel();
        List<@TabId Integer> tabIds = new ArrayList<>(indices.length);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (int index : indices) {
                        Tab tab = model.getTabAt(index);
                        assert tab != null : "No tab at index " + index;
                        assert !tab.getIsPinned()
                                : "Tab "
                                        + tab.getId()
                                        + " at index "
                                        + index
                                        + " is already pinned";
                        tabIds.add(tab.getId());
                    }
                });
        mHostStation
                .runOnUiThreadTo(
                        () -> {
                            for (int tabId : tabIds) {
                                model.pinTab(tabId, /* showUngroupDialog= */ false);
                            }
                        })
                .waitForAnd(
                        new TabsPinnedStatusCondition(model, tabIds, /* shouldBePinned= */ true))
                .reach(settled());
    }

    /**
     * Groups the ungrouped tabs at {@code indices} programmatically and waits until the tab group
     * is created and the strip settles.
     */
    public TabGroupId createTabGroupFast(int... indices) {
        assert indices.length > 0 : "Must specify at least one tab index to group";
        TabModel model = mHostStation.getTabModel();
        TabGroupCreatedCondition groupCreated =
                new TabGroupCreatedCondition(mHostStation::getTabModel);
        mHostStation
                .runOnUiThreadTo(
                        () -> {
                            List<Tab> tabs = new ArrayList<>(indices.length);
                            for (int index : indices) {
                                Tab tab = model.getTabAt(index);
                                assert tab != null : "No tab at index " + index;
                                assert tab.getTabGroupId() == null
                                        : "Tab at index " + index + " is already in a group";
                                assert !tabs.contains(tab) : "Duplicate tab index " + index;
                                tabs.add(tab);
                            }
                            Tab destinationTab = tabs.get(0);
                            if (tabs.size() == 1) {
                                model.createSingleTabGroup(destinationTab);
                            } else {
                                model.mergeListOfTabsToGroup(
                                        tabs.subList(1, tabs.size()),
                                        destinationTab,
                                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                            }
                        })
                .waitForAnd(groupCreated)
                .reach(settled());
        return groupCreated.getFromPast();
    }

    /**
     * Collapses the expanded tab group {@code tabGroupId} programmatically and waits until the
     * compositor frame hides its tabs and the strip settles.
     *
     * <p>Only for expanded groups that have at least one visible tab on the strip (so {@link
     * StripLayoutTab#isVisible()} waits for the compositor layout frame) and do not contain the
     * selected tab (collapsing the active tab's group selects an adjacent tab or opens a new tab
     * page, making the host Station inaccurate).
     */
    public void collapseTabGroupFast(TabGroupId tabGroupId) {
        TabModel model = mHostStation.getTabModel();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    List<Tab> groupedTabs = model.getTabsInGroup(tabGroupId);
                    assert !groupedTabs.isEmpty() : "Tab group " + tabGroupId + " does not exist";
                    assert !tabGroupId.equals(mHostStation.getTab().getTabGroupId())
                            : "Group " + tabGroupId + " contains the selected tab";
                    assert !model.getTabGroupCollapsed(tabGroupId)
                            : "Tab group " + tabGroupId + " is already collapsed";
                    StripLayoutHelper helper = getStripLayoutHelper();
                    boolean hasVisibleGroupedTab = false;
                    for (Tab tab : groupedTabs) {
                        StripLayoutTab stripTab = helper.findTabById(tab.getId());
                        if (stripTab != null && stripTab.isVisible()) {
                            hasVisibleGroupedTab = true;
                            break;
                        }
                    }
                    assert hasVisibleGroupedTab
                            : "Group " + tabGroupId + " has no visible tabs on the strip";
                });
        mHostStation
                .runOnUiThreadTo(
                        () -> model.setTabGroupCollapsed(tabGroupId, /* isCollapsed= */ true))
                .waitForAnd(
                        SimpleConditions.<StripLayoutHelperManager>uiThreadCondition(
                                "Tab group " + tabGroupId + " collapsed on strip",
                                stripLayoutHelperManagerElement,
                                manager -> {
                                    StripLayoutHelper helper =
                                            manager.getStripLayoutHelper(
                                                    mHostStation.isIncognito());
                                    StripLayoutGroupTitle groupTitle =
                                            helper.findGroupTitle(tabGroupId.getToken());
                                    if (groupTitle == null || !groupTitle.isCollapsed()) {
                                        return notFulfilled("Group title not collapsed");
                                    }
                                    for (Tab tab : model.getTabsInGroup(tabGroupId)) {
                                        StripLayoutTab stripTab = helper.findTabById(tab.getId());
                                        if (stripTab != null && stripTab.isVisible()) {
                                            return notFulfilled(
                                                    "Grouped tab %d still visible", tab.getId());
                                        }
                                    }
                                    return fulfilled("Grouped tabs hidden on strip");
                                }))
                .reach(settled());
    }

    private boolean hasIncognitoTabs() {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mHostStation
                                        .getTabModelSelector()
                                        .getModel(/* incognito= */ true)
                                        .getCount()
                                > 0);
    }
}
