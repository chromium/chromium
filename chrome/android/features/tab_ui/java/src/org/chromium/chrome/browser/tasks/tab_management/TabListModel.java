// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.chrome.browser.tasks.tab_management.MessageCardViewProperties.MESSAGE_TYPE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_ALPHA;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_ANIMATION_STATUS;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_TYPE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.ARCHIVED_TAB_GROUP;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.MESSAGE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.TAB;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.TAB_GROUP;
import static org.chromium.chrome.browser.tasks.tab_management.TabProperties.TAB_GROUP_HEADER_ID;
import static org.chromium.chrome.browser.tasks.tab_management.TabProperties.TAB_GROUP_SYNC_ID;
import static org.chromium.chrome.browser.tasks.tab_management.TabProperties.TAB_ID;
import static org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType.ARCHIVED_TABS_MESSAGE;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabGroupItem;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabItem;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListItem;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyListModel;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.List;

/** A {@link PropertyListModel} implementation to keep information about a list of {@link Tab}s. */
@NullMarked
public class TabListModel extends ModelList {
    @IntDef({
        AnimationStatus.SELECTED_CARD_ZOOM_IN,
        AnimationStatus.SELECTED_CARD_ZOOM_OUT,
        AnimationStatus.HOVERED_CARD_ZOOM_IN,
        AnimationStatus.HOVERED_CARD_ZOOM_OUT,
        AnimationStatus.CARD_RESTORE
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface AnimationStatus {
        int CARD_RESTORE = 0;
        int SELECTED_CARD_ZOOM_OUT = 1;
        int SELECTED_CARD_ZOOM_IN = 2;
        int HOVERED_CARD_ZOOM_OUT = 3;
        int HOVERED_CARD_ZOOM_IN = 4;
        int NUM_ENTRIES = 5;
    }

    /** Required properties for each {@link PropertyModel} managed by this {@link ModelList}. */
    public static class CardProperties {
        static final long BASE_ANIMATION_DURATION_MS = 218;

        /** Supported Model type within this ModelList. */
        @IntDef({TAB, MESSAGE, TAB_GROUP, ARCHIVED_TAB_GROUP})
        @Retention(RetentionPolicy.SOURCE)
        @Target(ElementType.TYPE_USE)
        public @interface ModelType {

            /** A single regular tab card. */
            int TAB = 0;

            /** A message card (e.g. promos, iph, price drops). */
            int MESSAGE = 1;

            /**
             * A regular tab group header card. Used to represent headers in layouts containing tab
             * groups.
             */
            int TAB_GROUP = 2;

            /**
             * An archived tab group card. Used exclusively in the Archived Tabs dialog. Cards of
             * this type should not be mixed with TAB_GROUP cards in the same list, as index lookup
             * and count helpers assume they are kept separate.
             */
            int ARCHIVED_TAB_GROUP = 3;
        }

        /** This corresponds to {@link CardProperties.ModelType} */
        public static final PropertyModel.WritableIntDefPropertyKey<ModelType> CARD_TYPE =
                new PropertyModel.WritableIntDefPropertyKey<>(ModelType.TAB);

        public static final PropertyModel.WritableFloatPropertyKey CARD_ALPHA =
                new PropertyModel.WritableFloatPropertyKey();
        public static final PropertyModel.WritableIntPropertyKey CARD_ANIMATION_STATUS =
                new PropertyModel.WritableIntPropertyKey();
    }

    /**
     * @param index The index to check.
     * @return Whether the given index is a valid position in the model list.
     */
    public boolean isValidIndex(int index) {
        return index >= 0 && index < size();
    }

    /**
     * Lookup the position of a tab by its tab ID.
     *
     * @param tabId The tab ID to search for.
     * @return The index within the model list or {@link TabModel.INVALID_TAB_INDEX}.
     */
    public int indexFromTabId(int tabId) {
        for (int i = 0; i < size(); i++) {
            PropertyModel model = get(i).model;
            // This intentionally skips TAB_GROUP cards because this method is meant
            // to find the index of a specific tab, not a group header.
            if (model.get(CARD_TYPE) == TAB && model.get(TAB_ID) == tabId) return i;
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    /** Returns the property model of the first tab card or null if one does not exist. */
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    public @Nullable PropertyModel getFirstTabPropertyModel() {
        for (int i = 0; i < size(); i++) {
            PropertyModel model = get(i).model;
            if (TabProperties.isTabOrTabGroup(model)) {
                return model;
            }
        }
        return null;
    }

    /**
     * Lookup the position of a tab group header by its group ID.
     *
     * @param tabGroupId The group ID to search for.
     * @return The index within the model list or {@link TabModel#INVALID_TAB_INDEX}.
     */
    public int indexFromTabGroupId(TabGroupId tabGroupId) {
        for (int i = 0; i < size(); i++) {
            PropertyModel model = get(i).model;
            if (model.get(CARD_TYPE) == TAB_GROUP
                    && tabGroupId.getToken().equals(model.get(TAB_GROUP_HEADER_ID))) {
                return i;
            }
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    /**
     * Finds the index of a given {@link PropertyModel} in the model list.
     *
     * @param model The {@link PropertyModel} to search for.
     * @return The index within the model list or {@link TabModel#INVALID_TAB_INDEX}.
     */
    public int indexFromModel(@Nullable PropertyModel model) {
        if (model == null) return TabModel.INVALID_TAB_INDEX;
        for (int i = 0; i < size(); i++) {
            if (get(i).model == model) return i;
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    /**
     * Lookup the position of an archived tab group by its sync ID.
     *
     * @param syncId The sync ID to search for.
     * @return The index within the model list or {@link TabModel#INVALID_TAB_INDEX}.
     */
    public int indexFromArchivedTabGroupSyncId(String syncId) {
        for (int i = 0; i < size(); i++) {
            PropertyModel model = get(i).model;
            if (model.get(CARD_TYPE) == ARCHIVED_TAB_GROUP
                    && model.get(TAB_GROUP_SYNC_ID).equals(syncId)) {
                return i;
            }
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    /**
     * Lookup a {@link PropertyModel} for the archived tab group by its sync ID.
     *
     * @param syncId The sync ID to search for.
     * @return The property model in the model list or null.
     */
    public @Nullable PropertyModel getModelFromArchivedTabGroupSyncId(String syncId) {
        for (int i = 0; i < size(); i++) {
            PropertyModel model = get(i).model;
            if (model.get(CARD_TYPE) == ARCHIVED_TAB_GROUP
                    && model.get(TAB_GROUP_SYNC_ID).equals(syncId)) {
                return model;
            }
        }
        return null;
    }

    /** Returns the number of ARCHIVED_TAB_GROUP cards in the TabListModel. */
    public int getArchivedTabGroupCardCount() {
        int tabGroupCardCount = 0;
        for (int i = 0; i < size(); i++) {
            PropertyModel model = get(i).model;
            if (model.get(CARD_TYPE) == ARCHIVED_TAB_GROUP) {
                tabGroupCardCount++;
            }
        }
        return tabGroupCardCount;
    }

    /**
     * Find the Nth TAB card in the {@link TabListModel}.
     *
     * @param n N of the Nth TAB card.
     * @return The index of Nth TAB card in the {@link TabListModel} or the index after the last tab
     *     card if {@code n} exceeds the number of tabs.
     */
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    public int indexOfNthTabCard(int n) {
        if (n < 0) return TabModel.INVALID_TAB_INDEX;
        int tabCount = 0;
        int lastTabIndex = TabModel.INVALID_TAB_INDEX;
        for (int i = 0; i < size(); i++) {
            PropertyModel model = get(i).model;
            if (TabProperties.isTabOrTabGroup(model)) {
                if (tabCount++ == n) return i;
                lastTabIndex = i;
            }
        }
        // If n >= tabCount, we return the index after the last tab. This is used when adding a new
        // tab.
        return lastTabIndex + 1;
    }

    // TabListDataProvider item lookup methods.

    /**
     * Returns the index of the first TAB or TAB_GROUP card in the {@link TabListModel}, i.e. where
     * the tab region begins after any leading non-tab items (e.g. message cards).
     *
     * @return The index of the first tab or tab group card, or {@link #size()} if there are none.
     */
    public int tabRegionStart() {
        for (int i = 0; i < size(); i++) {
            if (TabProperties.isTabOrTabGroup(get(i).model)) return i;
        }
        return size();
    }

    /**
     * Returns whether the given card model represents the given {@link TabListItem}.
     *
     * @param model The card model to check.
     * @param item The data provider item to compare against.
     */
    @VisibleForTesting
    static boolean matchesItem(PropertyModel model, TabListItem item) {
        if (item instanceof TabItem tabItem) {
            return TabProperties.isTabOrTabGroup(model)
                    && !TabProperties.isTabGroupHeader(model)
                    && TabProperties.getTabId(model) == tabItem.getTabId();
        } else if (item instanceof TabGroupItem groupItem) {
            return TabProperties.isTabGroupHeader(model)
                    && groupItem.getTabGroupId().getToken().equals(model.get(TAB_GROUP_HEADER_ID));
        }
        assert false : "Unsupported TabListItem: " + item;
        return false;
    }

    /**
     * Returns whether the tab and tab group cards match {@code items} one-to-one, in order,
     * ignoring non-tab cards such as message cards.
     */
    public boolean matchesItems(List<? extends TabListItem> items) {
        int itemsIndex = 0;
        for (int i = 0; i < size(); i++) {
            PropertyModel model = get(i).model;
            if (!TabProperties.isTabOrTabGroup(model)) continue;
            if (itemsIndex >= items.size() || !matchesItem(model, items.get(itemsIndex))) {
                return false;
            }
            itemsIndex++;
        }
        return itemsIndex == items.size();
    }

    /**
     * Returns the {@link TabListModel} index of the card representing the given item.
     *
     * @param item The data provider item to find.
     * @return The index of the card, or {@link TabModel#INVALID_TAB_INDEX} if there is none. Items
     *     with a null tab or an empty group never got a card, so this is not asserted.
     */
    public int indexFromItem(TabListItem item) {
        for (int i = 0; i < size(); i++) {
            if (matchesItem(get(i).model, item)) {
                return i;
            }
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    /**
     * Resolves the {@link TabListModel} index at which items should be inserted after, or {@link
     * #tabRegionStart()} when {@code after} is null.
     *
     * @param after The item immediately preceding the insertion, or null to insert at the start of
     *     the tab region.
     * @return The insertion index in {@link TabListModel}, or {@link TabModel#INVALID_TAB_INDEX} if
     *     {@code after} is non-null and not found in the model.
     */
    public int resolveInsertionIndex(@Nullable TabListItem after) {
        if (after == null) return tabRegionStart();
        int index = indexFromItem(after);
        assert index != TabModel.INVALID_TAB_INDEX
                : "Anchor item not found in TabListModel: " + after;
        return index == TabModel.INVALID_TAB_INDEX ? index : index + 1;
    }

    // End TabListDataProvider item lookup methods.

    /**
     * Returns the tab group ID of the tab group card at the given index, or null if the index is
     * out of bounds or the card is not a tab group header.
     *
     * @param index The index within the model list.
     * @return The {@link TabGroupId} or null.
     */
    public @Nullable TabGroupId getTabGroupIdForIndex(int index) {
        if (!isValidIndex(index)) return null;
        PropertyModel model = get(index).model;
        return TabProperties.isTabGroupHeader(model)
                ? TabGroupId.fromOptionalToken(model.get(TAB_GROUP_HEADER_ID))
                : null;
    }

    /**
     * Get the number of TAB cards before the given index in TabListModel.
     *
     * @param index The given index in TabListModel.
     * @return The number of TAB cards before the given index.
     */
    public int getTabCardCountsBefore(int index) {
        if (index < 0) return TabModel.INVALID_TAB_INDEX;
        if (index > size()) index = size();
        int tabCount = 0;
        for (int i = 0; i < index; i++) {
            if (TabProperties.isTabOrTabGroup(get(i).model)) tabCount++;
        }
        return tabCount;
    }

    /**
     * Get the index of the last tab before the given index in TabListModel.
     *
     * @param index The given index in TabListModel.
     * @return The index of the tab before the given index in TabListModel.
     */
    public int getTabIndexBefore(int index) {
        for (int i = index - 1; i >= 0; i--) {
            if (TabProperties.isTabOrTabGroup(get(i).model)) return i;
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    /**
     * Get the index that matches a message item that has the given message type.
     *
     * @param messageType The message type to match.
     * @return The index within the model.
     */
    public int lastIndexForMessageItemFromType(
            @TabSwitcherMessageManager.MessageType int messageType) {
        for (int i = size() - 1; i >= 0; i--) {
            PropertyModel model = get(i).model;
            if (model.get(CARD_TYPE) == MESSAGE && model.get(MESSAGE_TYPE) == messageType) {
                return i;
            }
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    /** Get the last index of a message item. */
    public int lastIndexForMessageItem() {
        for (int i = size() - 1; i >= 0; i--) {
            PropertyModel model = get(i).model;
            if (model.get(CARD_TYPE) == MESSAGE) {
                return i;
            }
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    @Override
    public void add(int position, MVCListAdapter.ListItem item) {
        assert validateListItem(item);
        super.add(position, item);
    }

    private boolean validateListItem(MVCListAdapter.ListItem item) {
        try {
            item.model.get(CARD_TYPE);
        } catch (IllegalArgumentException e) {
            return false;
        }
        return true;
    }

    @Override
    public MVCListAdapter.ListItem removeAt(int position) {
        if (position >= 0 && position < size()) {
            destroyTabGroupColorViewProviderIfNotNull(get(position).model);
        }
        return super.removeAt(position);
    }

    /**
     * Moves a single item from {@code srcIndex} to {@code desIndex}. Checks if the indices are
     * valid and different before moving.
     *
     * @param srcIndex The current index of the item.
     * @param desIndex The target destination index.
     */
    public void moveItem(int srcIndex, int desIndex) {
        if (!isValidIndex(srcIndex) || !isValidIndex(desIndex) || srcIndex == desIndex) {
            return;
        }
        move(srcIndex, desIndex);
    }

    @Override
    public void clear() {
        for (int i = 0; i < size(); i++) {
            destroyTabGroupColorViewProviderIfNotNull(get(i).model);
        }
        super.clear();
    }

    private void destroyTabGroupColorViewProviderIfNotNull(PropertyModel model) {
        if (TabProperties.isTabOrTabGroup(model)) {
            @Nullable TabGroupColorViewProvider provider =
                    model.get(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER);
            if (provider != null) {
                provider.destroy();
            }
        }
    }

    /**
     * Sync the {@link TabListModel} with updated information. Update tab id of the item in {@code
     * index} with the current selected {@code tab} of the group.
     *
     * @param selectedTab The current selected tab in the group.
     * @param index The index of the item in {@link TabListModel} that needs to be updated.
     */
    // TODO(crbug.com/517544602): Remove this method when removing the flag.
    void updateTabListModelIdForGroup(Tab selectedTab, int index) {
        if (index < 0 || index >= size()) return;

        PropertyModel propertyModel = get(index).model;
        // TODO(crbug.com/398186407): Consider using getTabPropertyModel() here instead.
        if (propertyModel.get(CARD_TYPE) != TAB) return;

        propertyModel.set(TabProperties.TAB_ID, selectedTab.getId());
    }

    /**
     * This method updates the information in {@link TabListModel} of the selected card when it is
     * selected or deselected.
     *
     * @param index The index of the item in {@link TabListModel} that needs to be updated.
     * @param isSelected Whether the tab is selected or not. If selected, update the corresponding
     *     item in {@link TabListModel} to the selected state. If not, restore it to original state.
     */
    public void updateSelectedCardForSelection(int index, boolean isSelected) {
        @Nullable PropertyModel propertyModel = getModelSupportingAnimations(index);
        if (propertyModel == null) return;

        int status =
                isSelected
                        ? AnimationStatus.SELECTED_CARD_ZOOM_IN
                        : AnimationStatus.SELECTED_CARD_ZOOM_OUT;
        propertyModel.set(CARD_ANIMATION_STATUS, status);
        propertyModel.set(CARD_ALPHA, isSelected ? 0.8f : 1f);
    }

    /**
     * This method updates the information in {@link TabListModel} of a card when a selected card is
     * hovered over it or moved off the previously hovered card.
     *
     * @param index The index of the item in {@link TabListModel} that needs to be updated.
     * @param isHovered Whether a card is hovered over the card represented by `index` or not. If
     *     hovered, update the corresponding item in {@link TabListModel} to the hovered state. If
     *     not, restore it to original state.
     */
    void updateHoveredCardForHover(int index, boolean isHovered) {
        @Nullable PropertyModel propertyModel = getModelSupportingAnimations(index);
        if (propertyModel == null) return;

        int status =
                isHovered
                        ? AnimationStatus.HOVERED_CARD_ZOOM_IN
                        : AnimationStatus.HOVERED_CARD_ZOOM_OUT;
        propertyModel.set(CARD_ANIMATION_STATUS, status);
    }

    private @Nullable PropertyModel getModelSupportingAnimations(int index) {
        if (index < 0 || index >= size()) return null;

        PropertyModel model = get(index).model;

        assert TabProperties.isTabOrTabGroup(model)
                || (model.get(CARD_TYPE) == MESSAGE
                        && model.get(MESSAGE_TYPE) == ARCHIVED_TABS_MESSAGE);
        return model;
    }
}
