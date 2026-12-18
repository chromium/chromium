// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.isOnlyArchivedMsg;

import android.graphics.Bitmap;
import android.os.Bundle;
import android.util.Pair;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeInfo.AccessibilityAction;

import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver.DidRemoveTabGroupReason;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabGridAccessibilityHelper;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabAlert;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * Abstract delegate handler for {@link TabGroupObserver} and {@link TabObserver} callbacks.
 * Layout-specific subclasses override only the callbacks they handle.
 */
@NullMarked
abstract class TabListLayoutDelegate implements TabGroupObserver, TabObserver {
    protected final TabListMediator mMediator;
    protected final TabListModel mModelList;
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    private final Set<TabGroupId> mRemovingTabGroupIds = new HashSet<>();
    private @Nullable TabGridAccessibilityHelper mAccessibilityHelper;

    TabListLayoutDelegate(TabListMediator mediator, TabListModel modelList) {
        mMediator = mediator;
        mModelList = modelList;
    }

    /**
     * Whether a child tab in a tab group is represented by a group card in the UI. False by
     * default, since only grouped layouts show a tab group as one card.
     *
     * @param tab The {@link Tab} to check.
     * @return Whether the tab is represented by a group card.
     */
    boolean isChildTabRepresentedByGroupCard(Tab tab) {
        return false;
    }

    /** Whether this layout displays Actor tab alert indicators on the tab item. */
    boolean supportsActorTabAlerts() {
        return false;
    }

    /**
     * Whether a row in {@link #mModelList} must be refreshed via {@link TabListModel#update} when
     * its {@link TabProperties#SPLIT_POSITION} changes (e.g. to switch view types in nested lists).
     */
    boolean shouldRefreshRowOnSplitPositionChange() {
        return false;
    }

    /**
     * Resolves the visual alert state indicator (e.g. playing audio) for a tab card or group
     * header.
     *
     * @param tab The tab being evaluated for the card.
     * @param model The property model associated with the tab or group header.
     * @return The {@link TabAlert} that should be displayed, or {@link TabAlert#NONE} if none.
     */
    @TabAlert
    int getAlertState(Tab tab, PropertyModel model) {
        if (!TabProperties.isTabOrTabGroup(model)) return TabAlert.NONE;
        if (TabProperties.isTabGroupHeader(model)) {
            TabGroupId tabGroupHeaderId =
                    assumeNonNull(model.get(TabProperties.TAB_GROUP_HEADER_ID));
            return getAlertStateForGroupHeader(tabGroupHeaderId);
        }
        return getAlertStateForTab(tab);
    }

    /**
     * Resolves the visual alert state indicator (e.g. playing audio) for a single tab card.
     *
     * @param tab The tab being evaluated for the card.
     * @return The {@link TabAlert} that should be displayed, or {@link TabAlert#NONE} if none.
     */
    @TabAlert
    int getAlertStateForTab(Tab tab) {
        @TabAlert int alertState = tab.getAlertState();
        if (alertState == TabAlert.GLIC_ACCESSING
                || alertState == TabAlert.GLIC_SHARING
                || alertState == TabAlert.AI_MODE_SHARING) {
            // Glic accessing and sharing states use dedicated tab underlines on the vertical tab
            // strip and are not shown in the grid tab switcher.
            return TabAlert.NONE;
        }
        if (!supportsActorTabAlerts()
                && (alertState == TabAlert.ACTOR_ACCESSING
                        || alertState == TabAlert.ACTOR_WAITING_ON_USER)) {
            // In the grid tab switcher, Actor states use dedicated thumbnail overlays via
            // TabProperties.ACTOR_UI_STATE rather than card header alert icons.
            return TabAlert.NONE;
        }
        return alertState;
    }

    /**
     * Resolves the visual alert state indicator for a tab group card or header. Defaults to {@link
     * TabAlert#NONE} for layouts where group headers do not display alert indicators.
     *
     * @param tabGroupId The {@link TabGroupId} identifying the tab group.
     * @return The {@link TabAlert} that should be displayed on the group card, or {@link
     *     TabAlert#NONE} if none.
     */
    @TabAlert
    int getAlertStateForGroupHeader(TabGroupId tabGroupId) {
        return TabAlert.NONE;
    }

    /** Returns the insertion index for a new tab card. */
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    abstract int getInsertionIndexOfTab(Tab tab);

    /**
     * Returns the index in {@link #mModelList} of the group card with {@code tabGroupId} and the
     * first {@link Tab} of the group. Will be null if the group card is not present or the group
     * has no tabs.
     */
    @Nullable Pair<Integer, Tab> getIndexAndTabForTabGroupId(@Nullable TabGroupId tabGroupId) {
        if (!mMediator.supportsTabGroups() || tabGroupId == null) return null;

        // Look up the group card directly by group ID and return the first tab in the group.
        int headerIndex = mModelList.indexFromTabGroupId(tabGroupId);
        if (headerIndex == TabModel.INVALID_TAB_INDEX) return null;

        List<Tab> tabs = mMediator.getTabsInGroup(tabGroupId);
        if (tabs.isEmpty()) return null;

        return Pair.create(headerIndex, tabs.get(0));
    }

    /**
     * Handles tab insertion into {@link #mModelList} by resolving the target insertion index,
     * placing the tab after any leading archived message card, and delegating model creation to
     * {@link TabListMediator#addTabCardToModel}. If the tab is already present in the list, returns
     * its existing index without modifying the model.
     *
     * @param tab The {@link Tab} being added.
     * @return The UI index where the tab was inserted, or {@link TabModel#INVALID_TAB_INDEX} if the
     *     tab was not added to the model list (e.g. child tab of a collapsed group).
     */
    // TODO(crbug.com/562590772): Remove these TabModel observer methods, through tabClosureUndone,
    // once all surfaces use TabListDataProvider.
    int onTabAdded(Tab tab) {
        int existingIndex = getIndexFromTabId(tab.getId());
        if (existingIndex != TabModel.INVALID_TAB_INDEX) return existingIndex;

        int newIndex = getInsertionIndexOfTab(tab);

        // Tabs should be inserted only after the archived message card.
        if (newIndex == 0 && isOnlyArchivedMsg(mModelList)) newIndex++;

        if (newIndex == TabList.INVALID_TAB_INDEX) return newIndex;

        mMediator.addTabCardToModel(tab, newIndex);
        return newIndex;
    }

    /**
     * Handles UI model updates when a tab is added to the tab model.
     *
     * @param tab The {@link Tab} being added.
     * @param type The {@link TabLaunchType} indicating how the tab was launched.
     */
    void didAddTab(Tab tab, @TabLaunchType int type) {
        onTabAdded(tab);
    }

    /**
     * Handles UI model updates when a tab closure is undone in the tab model.
     *
     * @param tab The {@link Tab} whose closure was undone.
     */
    void tabClosureUndone(Tab tab) {
        onTabAdded(tab);
    }

    /**
     * Resolves the UI index in {@link #mModelList} of the card that displays the given tab, falling
     * back to the containing group card when the tab has no card of its own.
     *
     * <p>This differs from {@link #getIndexFromTabId} only in legacy GTS, where group cards are
     * keyed by a representative tab ID and therefore cannot be found by a child tab's ID.
     *
     * <p>TODO(crbug.com/517544602): Remove when the flag is cleaned up. Once group cards are keyed
     * by tab group ID, {@link #getIndexFromTabId} resolves child tabs on its own and callers should
     * use it.
     *
     * @param tabId The ID of the tab to locate.
     * @return The UI index in {@link #mModelList}, or {@link TabModel#INVALID_TAB_INDEX} if not
     *     present.
     */
    int getUiIndexForTab(int tabId) {
        return getIndexFromTabId(tabId);
    }

    /**
     * Resolves the UI index in {@link #mModelList} of the card representing the given tab in this
     * layout.
     *
     * @param tabId The ID of the tab to locate.
     * @return The UI index in {@link #mModelList}, or {@link TabModel#INVALID_TAB_INDEX} if not
     *     present.
     */
    int getIndexFromTabId(int tabId) {
        return mModelList.indexFromTabId(tabId);
    }

    /**
     * Resolves the {@link PropertyModel} of the card representing the given tab in this layout.
     *
     * @param tabId The ID of the tab to locate.
     * @return The {@link PropertyModel}, or null if no card represents the tab.
     */
    @Nullable PropertyModel getModelFromTabId(int tabId) {
        int index = getIndexFromTabId(tabId);
        if (index == TabModel.INVALID_TAB_INDEX) return null;
        return mModelList.get(index).model;
    }

    /**
     * Records user action metrics when a tab item is clicked in the UI list.
     *
     * <p>Subclasses can override to customize or suppress metrics (e.g. {@link
     * GroupedLayoutDelegate}).
     *
     * @param tabId The ID of the tab that was selected.
     */
    void recordTabSelection(int tabId) {
        Tab tab = mMediator.getTabById(tabId);
        if (tab != null
                && tab.getIsPinned()
                && mMediator.getComponentId() == TabComponentId.VERTICAL_TABS) {
            RecordUserAction.record("MobileTabSwitched.VerticalTabsPinned");
        } else {
            RecordUserAction.record(
                    "MobileTabSwitched."
                            + TabUiMetricsHelper.getComponentNameForMetrics(
                                    mMediator.getComponentId()));
        }
    }

    /**
     * Handles UI model updates when a tab is selected in the tab model.
     *
     * @param tab The {@link Tab} that was selected.
     * @param type The {@link TabSelectionType} indicating the selection trigger.
     * @param lastId The ID of the previously selected tab.
     */
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
        int oldIndex = getUiIndexForTab(lastId);
        int newIndex = getUiIndexForTab(tab.getId());

        mMediator.setLastSelectedTabListModelIndex(oldIndex);
        mMediator.selectTab(oldIndex, newIndex);
    }

    // TabObserver implementation.

    @Override
    public void onDidStartNavigationInPrimaryMainFrame(Tab tab, NavigationHandle navigationHandle) {
        if (!mMediator.isTrackingTabs()) return;

        // The URL of the tab and the navigation handle can match without it being a
        // same document navigation if the tab had no renderer and needed to start a
        // new one.
        // See https://crbug.com/40862141.
        if (navigationHandle.isSameDocument()
                || UrlUtilities.isNtpUrl(tab.getUrl())
                || tab.getUrl().equals(navigationHandle.getUrl())) {
            return;
        }
        PropertyModel model = getModelFromTabId(tab.getId());
        if (model == null || isChildTabRepresentedByGroupCard(tab)) {
            return;
        }

        model.set(
                TabProperties.FAVICON_FETCHER,
                mMediator.getDefaultFaviconFetcher(tab.isIncognito()));
    }

    @Override
    public void onTitleUpdated(Tab updatedTab) {
        if (!mMediator.isTrackingTabs()) return;

        PropertyModel model = getModelFromTabId(updatedTab.getId());
        // TODO(crbug.com/40136874) The null check for tab here should be redundant once
        // we have resolved the bug.
        if (model == null || mMediator.getTabById(updatedTab.getId()) == null) {
            return;
        }
        updateTabTitleAndDescriptions(updatedTab, model);
    }

    @Override
    public void onLoadStarted(Tab tab, boolean toDifferentDocument) {
        if (!mMediator.isTrackingTabs()) return;
        if (!toDifferentDocument) return;
        updateLoadingState(tab, true);
    }

    @Override
    public void onLoadStopped(Tab tab, boolean toDifferentDocument) {
        if (!mMediator.isTrackingTabs()) return;
        if (!toDifferentDocument) return;
        updateLoadingState(tab, false);
    }

    @Override
    public void onCrash(Tab tab) {
        if (!mMediator.isTrackingTabs()) return;
        updateLoadingState(tab, false);
    }

    @Override
    public void onDestroyed(Tab tab) {
        // Destroyed tabs must not stay observed (e.g. a closed tab that is still part of a group
        // card).
        mMediator.removeObserversForTab(tab);
    }

    /**
     * Updates the favicon for a tab or its representing card when the favicon changes.
     *
     * @param updatedTab The {@link Tab} whose favicon was updated.
     * @param icon The updated favicon {@link Bitmap}, or null.
     * @param iconUrl The {@link GURL} of the updated favicon, or null.
     */
    @Override
    public void onFaviconUpdated(Tab updatedTab, @Nullable Bitmap icon, @Nullable GURL iconUrl) {
        if (!mMediator.isTrackingTabs()) return;
        if (isChildTabRepresentedByGroupCard(updatedTab)) {
            updateGroupThumbnailForTab(updatedTab);
            return;
        }

        PropertyModel model = getModelFromTabId(updatedTab.getId());
        if (model == null) return;
        mMediator.updateFaviconForTab(model, updatedTab, icon, iconUrl);
    }

    /**
     * Updates the title, accessibility descriptions, thumbnail, and favicon for a tab or its
     * representing card when its URL changes.
     *
     * @param updatedTab The {@link Tab} whose URL changed.
     */
    @Override
    public void onUrlUpdated(Tab updatedTab) {
        if (!mMediator.isTrackingTabs()
                || !updatedTab.isInitialized()
                || updatedTab.isDestroyed()) {
            return;
        }
        if (isChildTabRepresentedByGroupCard(updatedTab)) {
            updateGroupThumbnailForTab(updatedTab);
            return;
        }

        PropertyModel model = getModelFromTabId(updatedTab.getId());
        if (model == null) return;

        updateTabTitleAndDescriptions(updatedTab, model);
        mMediator.updateThumbnailFetcher(model, updatedTab.getId());
        mMediator.updateFaviconForTab(model, updatedTab, null, null);
    }

    private void updateTabTitleAndDescriptions(Tab updatedTab, PropertyModel model) {
        model.set(
                TabProperties.TITLE,
                mMediator.getLatestTitleForTabOrGroup(updatedTab, model, /* useDefault= */ true));
        mMediator.updateDescriptionString(model);
        mMediator.updateActionButtonDescriptionString(updatedTab, model);
    }

    /**
     * Updates the alert state indicator for a tab or its representing card when alert state
     * changes.
     *
     * @param updatedTab The {@link Tab} whose alert state changed.
     * @param alertState The new {@link TabAlert} state.
     */
    @Override
    public void onAlertStateChanged(Tab updatedTab, @TabAlert int alertState) {
        if (!mMediator.isTrackingTabs()) return;

        int index = getUiIndexForTab(updatedTab.getId());
        if (index == TabModel.INVALID_TAB_INDEX) return;

        PropertyModel model = mModelList.get(index).model;
        if (model.get(TabProperties.USE_SHRINK_CLOSE_ANIMATION)) {
            return;
        }
        model.set(TabProperties.ALERT_STATE, getAlertState(updatedTab, model));
        if (isChildTabRepresentedByGroupCard(updatedTab)) {
            mMediator.updateDescriptionString(model);
        }
    }

    @Override
    public void onTabPinnedStateChanged(Tab tab, boolean isPinned) {
        if (!mMediator.isTrackingTabs()) return;
        // The data provider sends PIN_STATE for this; see TabListMediator.updatePinState.
        if (mMediator.hasDataProvider()) return;

        int index = getIndexFromTabId(tab.getId());
        if (index == TabModel.INVALID_TAB_INDEX) return;

        // When pinning a tab in a group it will be removed from the group so the index
        // update is unnecessary.
        if (!mMediator.supportsTabGroups()) {
            mMediator.updateTab(index, tab, /* isUpdatingId= */ false, /* quickMode= */ false);
            return;
        }

        int finalIndex =
                mModelList.indexOfNthTabCard(mMediator.getCurrentTabModelChecked().indexOf(tab));
        if (finalIndex == TabModel.INVALID_TAB_INDEX) return;

        ListItem item = mModelList.get(index);
        mModelList.removeAt(index);

        // indexOfNthTabCard returns n + 1 if the index is higher than the number of
        // tabs in the model list.
        // The last valid index to add to is the size of the model list after the
        // removal so we need to clamp to the current size of mModelList.
        finalIndex = Math.min(finalIndex, mModelList.size());
        // Update properties while the item is detached to avoid temporary view type
        // mismatch in the adapter and double-notifications (change + remove).
        mMediator.updateTab(
                item.model, finalIndex, tab, /* isUpdatingId= */ false, /* quickMode= */ false);
        mModelList.add(finalIndex, item);
    }

    @Override
    public void onContentChanged(Tab tab) {
        if (!mMediator.isTrackingTabs()) return;
        if (isChildTabRepresentedByGroupCard(tab)) {
            updateGroupThumbnailForTab(tab);
            return;
        }

        PropertyModel model = getModelFromTabId(tab.getId());
        if (model != null) {
            mMediator.updateActorUiState(model, tab);
        }
    }

    /**
     * Handles UI model updates when a tab's Actor UI state changes.
     *
     * @param updatedTab The {@link Tab} whose Actor UI state changed.
     */
    void onUiTabStateChanged(Tab updatedTab) {
        onContentChanged(updatedTab);
    }

    /**
     * Handles UI model updates when a tab is removed for closure.
     *
     * @param tab The {@link Tab} being removed for closure.
     */
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    void onTabClose(Tab tab) {
        int index = getIndexFromTabId(tab.getId());
        if (index == TabModel.INVALID_TAB_INDEX) return;

        mModelList.removeAt(index);
    }

    /**
     * Prepares layout-specific view properties and animation tags prior to tab closure animation.
     *
     * @param view The clicked close button {@link View}, or null.
     * @param closingTabIndex The UI index of the tab being closed in {@link #mModelList}.
     */
    void prepareTabCloseAnimation(@Nullable View view, int closingTabIndex) {}

    /**
     * Handles UI model updates when a tab is moved in the tab model.
     *
     * @param tab The {@link Tab} that moved.
     * @param newIndex The new index of the tab in the {@link TabModel}.
     * @param curIndex The previous index of the tab in the {@link TabModel}.
     */
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    void didMoveTab(Tab tab, int newIndex, int curIndex) {
        // Standalone tab moves triggered from external sources need to be
        // explicitly synced to the ModelList for GROUPED and NESTED layouts.

        // Intra-group move or merging into group.
        if (tab.getTabGroupId() != null) {
            return;
        }

        int currentUiIndex = getIndexFromTabId(tab.getId());
        if (currentUiIndex == TabModel.INVALID_TAB_INDEX) return;

        // Moving out of a group.
        // This assumes the move event is dispatched before the ungroup event
        // (didMoveTabOutOfGroup) is processed, meaning the UI model still has the
        // old grouping metadata.
        PropertyModel model = mModelList.get(currentUiIndex).model;
        if (TabProperties.isTabInGroup(model) || TabProperties.isTabGroupHeader(model)) {
            return;
        }

        // Standalone tab movement.
        int targetUiIndex = getInsertionIndexOfTab(tab);
        mModelList.moveItem(currentUiIndex, targetUiIndex);
    }

    // TabGroupObserver implementation.

    // TODO(crbug.com/562590772): Remove these TabGroupObserver methods, through didRemoveTabGroup,
    // once all surfaces use TabListDataProvider.
    @Override
    public void didChangeTabGroupTitle(TabGroupId tabGroupId, @Nullable String newTitle) {
        mMediator.updateTabGroupTitle(tabGroupId);
    }

    @Override
    public void didMoveWithinGroup(Tab movedTab, int tabModelOldIndex, int tabModelNewIndex) {
        if (tabModelNewIndex == tabModelOldIndex) return;

        TabModel tabModel = mMediator.getCurrentTabModelChecked();

        // Maintain correct order.
        int curPosition = getIndexFromTabId(movedTab.getId());

        if (!mModelList.isValidIndex(curPosition)) return;

        Tab destinationTab =
                tabModel.getTabAt(
                        tabModelNewIndex > tabModelOldIndex
                                ? tabModelNewIndex - 1
                                : tabModelNewIndex + 1);
        assumeNonNull(destinationTab);
        int newPosition = getIndexFromTabId(destinationTab.getId());

        mModelList.moveItem(curPosition, newPosition);
    }

    @Override
    public void onTabGroupRemoving(TabGroupId tabGroupId) {
        if (!mMediator.supportsTabGroups()) return;
        mRemovingTabGroupIds.add(tabGroupId);
    }

    @Override
    public void didRemoveTabGroup(
            TabGroupId tabGroupId, @DidRemoveTabGroupReason int removalReason) {
        if (!mMediator.supportsTabGroups()) return;
        mRemovingTabGroupIds.remove(tabGroupId);
        int index = mModelList.indexFromTabGroupId(tabGroupId);
        if (index != TabModel.INVALID_TAB_INDEX) {
            mModelList.removeAt(index);
        }
    }

    /**
     * Configures layout-specific group properties on a child tab card model (e.g. group spine
     * styling in NESTED layouts). Defaults to a no-op in layouts that do not style child tab rows.
     *
     * @param tab The {@link Tab} being configured.
     * @param model The {@link PropertyModel} of the child tab card.
     */
    void setupGroupPropertiesForChildTab(Tab tab, PropertyModel model) {}

    /**
     * Returns the {@link ModelType} for tab group cards in this layout. Flat layouts do not have
     * tab groups and use {@link ModelType#TAB}.
     */
    @ModelType
    int getGroupCardType() {
        return ModelType.TAB;
    }

    /**
     * Returns whether the tab group is collapsed in this layout. Flat layouts do not have tab
     * groups and default to true.
     *
     * @param tabGroupId The {@link TabGroupId} identifying the tab group.
     */
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    boolean isGroupCollapsed(TabGroupId tabGroupId) {
        return true;
    }

    /**
     * Returns whether the tab group is currently being removed from the tab model.
     *
     * @param tabGroupId The {@link TabGroupId} identifying the tab group.
     * @return True if the tab group is in the process of being removed.
     */
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    boolean isRemovingTabGroup(@Nullable TabGroupId tabGroupId) {
        return tabGroupId != null && mRemovingTabGroupIds.contains(tabGroupId);
    }

    /** Clears transient tracking state, such as in-flight removing tab group IDs. */
    void reset() {
        mRemovingTabGroupIds.clear();
    }

    /**
     * Called when a tab or group card's selection state is toggled in multi-select mode.
     *
     * @param model The {@link PropertyModel} of the toggled card.
     * @param tabId The ID of the tab associated with the card.
     * @param wasSelected Whether the card was selected prior to the toggle.
     */
    void onTabSelectionToggled(PropertyModel model, int tabId, boolean wasSelected) {}

    /**
     * Returns whether an existing card model and {@code newTab} are in the same tab group
     * represented by this card, allowing the card's tab ID to be updated in place rather than
     * resetting the list. Flat and nested layouts do not share cards across group tabs and default
     * to false.
     *
     * @param model The {@link PropertyModel} of the card in the list.
     * @param newTab The incoming {@link Tab} to be displayed at this position.
     * @return Whether the card model and incoming tab belong to the same group card in this layout.
     */
    // TODO(crbug.com/562590772): Remove this and adjustIndexForTabMovement below once all surfaces
    // use TabListDataProvider.
    boolean areTabsInSameGroup(PropertyModel model, Tab newTab) {
        return false;
    }

    /**
     * Adjusts the proposed insertion UI index if the tab is being moved from an earlier position.
     *
     * <p>If a tab is already present in the UI list (meaning it is being moved rather than newly
     * inserted) and its current UI index is less than the proposed insertion index, removing the
     * tab from its old position will shift all subsequent UI indices down by one. We must decrement
     * the insertion index by one to account for this shift.
     *
     * @param currentIndex The proposed insertion UI index.
     * @param targetTabCurrentIndex The current UI index of the tab being moved, or
     *     TabModel.INVALID_TAB_INDEX if the tab is not currently in the UI list.
     * @return The adjusted insertion UI index.
     */
    protected static int adjustIndexForTabMovement(int currentIndex, int targetTabCurrentIndex) {
        if (targetTabCurrentIndex != TabModel.INVALID_TAB_INDEX
                && currentIndex > targetTabCurrentIndex) {
            return currentIndex - 1;
        }
        return currentIndex;
    }

    /**
     * Sets the accessibility helper used to resolve layout-specific accessibility actions.
     *
     * @param helper The {@link TabGridAccessibilityHelper} instance.
     */
    void setAccessibilityHelper(@Nullable TabGridAccessibilityHelper helper) {
        mAccessibilityHelper = helper;
    }

    /**
     * Allows layout-specific customization of accessibility node info for a given view model.
     *
     * @param host The host view being initialized.
     * @param info The {@link AccessibilityNodeInfo} being populated.
     * @param model The {@link PropertyModel} associated with the view.
     */
    void populateAccessibilityNodeInfo(
            View host, AccessibilityNodeInfo info, @Nullable PropertyModel model) {
        if (mAccessibilityHelper == null
                || model == null
                || !TabProperties.isTabOrTabGroup(model)) {
            return;
        }
        for (AccessibilityAction action : mAccessibilityHelper.getPotentialActionsForView(host)) {
            Pair<Integer, Integer> positions =
                    mAccessibilityHelper.getPositionsOfReorderAction(host, action.getId());
            if (positions != null
                    && positions.first != null
                    && positions.second != null
                    && canReorderToPosition(positions.first, positions.second)) {
                info.addAction(action);
            }
        }
    }

    /**
     * Handles layout-specific accessibility actions.
     *
     * @param host The host view executing the action.
     * @param action The accessibility action ID.
     * @param args Optional bundle arguments.
     * @param model The {@link PropertyModel} associated with the view.
     * @return True if the action was handled, false otherwise.
     */
    boolean performAccessibilityAction(
            View host, int action, @Nullable Bundle args, @Nullable PropertyModel model) {
        if (mAccessibilityHelper != null && mAccessibilityHelper.isReorderAction(action)) {
            Pair<Integer, Integer> positions =
                    mAccessibilityHelper.getPositionsOfReorderAction(host, action);
            if (positions == null
                    || positions.first == null
                    || positions.second == null
                    || !canReorderToPosition(positions.first, positions.second)) {
                return false;
            }
            mModelList.move(positions.first, positions.second);
            RecordUserAction.record("TabGrid.AccessibilityDelegate.Reordered");
            return true;
        }
        return false;
    }

    /**
     * Returns whether a card at {@code sourceIndex} can be reordered to {@code targetIndex}.
     *
     * <p>Reordering is valid if the list supports reordering (it isn't sorted), both indices are
     * valid, both cards represent a tab or tab group, and their pinned status matches.
     *
     * @param sourceIndex The index of the item being moved.
     * @param targetIndex The target index where the item would be moved.
     * @return True if reordering between the two positions is valid, false otherwise.
     */
    boolean canReorderToPosition(int sourceIndex, int targetIndex) {
        if (!mMediator.supportsReorder()) return false;
        if (sourceIndex == targetIndex
                || !mModelList.isValidIndex(sourceIndex)
                || !mModelList.isValidIndex(targetIndex)) {
            return false;
        }
        PropertyModel sourceModel = mModelList.get(sourceIndex).model;
        PropertyModel targetModel = mModelList.get(targetIndex).model;
        if (sourceModel == null
                || targetModel == null
                || !TabProperties.isTabOrTabGroup(sourceModel)
                || !TabProperties.isTabOrTabGroup(targetModel)) {
            return false;
        }
        return TabProperties.isPinnedTab(sourceModel) == TabProperties.isPinnedTab(targetModel);
    }

    void updateGroupThumbnailForTab(Tab tab) {
        // Tab group headers do not display a header favicon; mini-favicons, thumbnails, and
        // Actor UI states inside the 2x2 group card are refreshed by updateThumbnailFetcher.
        int tabId = tab.getId();
        int index = getUiIndexForTab(tabId);
        if (index != TabModel.INVALID_TAB_INDEX) {
            mMediator.updateThumbnailFetcher(mModelList.get(index).model, tabId);
        }
    }

    private void updateLoadingState(Tab tab, boolean isLoading) {
        if (!mMediator.supportsTabLoadingState() || !mMediator.isTrackingTabs()) return;
        PropertyModel model = getModelFromTabId(tab.getId());
        if (model == null) return;
        // Suppress loading indicator for NTP. NTP loads instantly, but the brief load events can
        // trigger visible flickers in Android Views, or get stuck if background tab loading is
        // deferred.
        boolean shouldShowLoadingIndicator = !UrlUtilities.isNtpUrl(tab.getUrl()) && isLoading;
        model.set(TabProperties.IS_LOADING, shouldShowLoadingIndicator);
    }
}
