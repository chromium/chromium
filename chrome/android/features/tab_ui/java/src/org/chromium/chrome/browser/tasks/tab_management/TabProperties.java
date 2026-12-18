// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_ALPHA;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_ANIMATION_STATUS;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_TYPE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.ARCHIVED_TAB_GROUP;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.TAB;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.TAB_GROUP;

import android.util.Size;
import android.view.View.AccessibilityDelegate;

import androidx.annotation.IntDef;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController.UiTabState;
import org.chromium.chrome.browser.tab.SplitViewPosition;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabListFaviconProvider;
import org.chromium.chrome.browser.tab_ui.ThumbnailFetcher;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.ShoppingPersistedTabDataFetcher;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties;
import org.chromium.chrome.browser.tasks.tab_management.labels.TabCardLabelData;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabItemHoverController.TabHoverListener;
import org.chromium.components.browser_ui.util.TextResolver;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabAlert;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModel.ReadableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableIntDefPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableIntPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

/** List of properties to designate information about a single tab. */
@NullMarked
public class TabProperties {
    /** IDs for possible types of UI in the tab list. */
    @Target(ElementType.TYPE_USE)
    @IntDef({
        UiType.TAB,
        UiType.STRIP,
        UiType.TAB_GROUP,
        UiType.PRICE_MESSAGE,
        UiType.INCOGNITO_REAUTH_PROMO_MESSAGE,
        UiType.ARCHIVED_TABS_IPH_MESSAGE,
        UiType.ARCHIVED_TABS_MESSAGE,
        UiType.TAB_GROUP_SUGGESTION_MESSAGE,
        UiType.IPH_MESSAGE,
        UiType.COLLABORATION_ACTIVITY_MESSAGE,
        UiType.PINNED_TAB
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface UiType {
        int TAB = 0;
        int STRIP = 1;
        int TAB_GROUP = 2;

        // Message Cards
        int PRICE_MESSAGE = 3;
        int INCOGNITO_REAUTH_PROMO_MESSAGE = 4;
        int ARCHIVED_TABS_MESSAGE = 5;
        int ARCHIVED_TABS_IPH_MESSAGE = 6;
        int TAB_GROUP_SUGGESTION_MESSAGE = 7;
        int IPH_MESSAGE = 8;
        int COLLABORATION_ACTIVITY_MESSAGE = 9;
        int PINNED_TAB = 10;
    }

    /** IDs for possible tab action states. */
    @IntDef({TabActionState.UNSET, TabActionState.SELECTABLE, TabActionState.CLOSABLE})
    @Retention(RetentionPolicy.SOURCE)
    public @interface TabActionState {
        int UNSET = 0;
        int SELECTABLE = 1;
        int CLOSABLE = 2;
    }

    /**
     * States for showing the tab card highlight. Used to prevent showing animations upon a tab card
     * being recycled and rebound.
     */
    @Target(ElementType.TYPE_USE)
    @IntDef({
        TabCardHighlightState.TO_BE_HIGHLIGHTED,
        TabCardHighlightState.HIGHLIGHTED,
        TabCardHighlightState.NOT_HIGHLIGHTED
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface TabCardHighlightState {
        /** The card is not highlighted. Triggers a fade-out animation if previously highlighted. */
        int NOT_HIGHLIGHTED = 0;

        /**
         * A transient state that triggers a fade-in animation. The state should be set to {@link
         * TabCardHighlightState#HIGHLIGHTED} immediately after to represent the final state.
         */
        int TO_BE_HIGHLIGHTED = 1;

        /** The card is statically highlighted without any animation. */
        int HIGHLIGHTED = 2;
    }

    /** The {@link TabActionState} for the view, either CLOSABLE or SELECTABLE. */
    public static final WritableIntDefPropertyKey<TabActionState> TAB_ACTION_STATE =
            new WritableIntDefPropertyKey<>(TabActionState.UNSET);

    // TODO(crbug.com/415829966): Combine TAB_ID and TAB_GROUP_SYNC_ID among other identifiers like
    // TabGroupId into a single value-type object that can be consolidated into one key.
    public static final WritableIntPropertyKey TAB_ID = new WritableIntPropertyKey();

    public static final ReadableBooleanPropertyKey IS_INCOGNITO = new ReadableBooleanPropertyKey();

    public static final WritableObjectPropertyKey<TabActionListener> TAB_CLICK_LISTENER =
            new WritableObjectPropertyKey<>();

    public static final WritableObjectPropertyKey<TabActionListener> TAB_LONG_CLICK_LISTENER =
            new WritableObjectPropertyKey<>();
    public static final WritableObjectPropertyKey<TabActionListener> TAB_CONTEXT_CLICK_LISTENER =
            new WritableObjectPropertyKey<>();

    public static final WritableIntDefPropertyKey<TabCardHighlightState> HIGHLIGHT_STATE =
            new WritableIntDefPropertyKey<>(TabCardHighlightState.NOT_HIGHLIGHTED);

    public static final WritableBooleanPropertyKey IS_PINNED = new WritableBooleanPropertyKey();

    public static final WritableBooleanPropertyKey IS_COLLAPSED = new WritableBooleanPropertyKey();

    public static final WritableIntPropertyKey RAIL_COLLAPSE_STATE = new WritableIntPropertyKey();

    public static final WritableObjectPropertyKey<Float> DRAGGING_Y =
            new WritableObjectPropertyKey<>();

    public static final WritableObjectPropertyKey<TabGroupId> TAB_GROUP_ID =
            new WritableObjectPropertyKey<>();

    public static final WritableObjectPropertyKey<TabGroupId> TAB_GROUP_HEADER_ID =
            new WritableObjectPropertyKey<>();

    public static final WritableObjectPropertyKey<TabActionButtonData> TAB_ACTION_BUTTON_DATA =
            new WritableObjectPropertyKey<>();

    // TODO(crbug.com/365973166): Move this to `TabStripProperties` when it is created.
    /**
     * Indicator that a {@link TabProperties.FAVICON_FETCHER} has completed fetching a favicon. Only
     * used by TabStrip for the {@link TabStripSnapshotter}.
     */
    public static final WritableBooleanPropertyKey FAVICON_FETCHED =
            new WritableBooleanPropertyKey();

    /** Property for lazily fetching favicons when required by an item in a UI. */
    public static final WritableObjectPropertyKey<TabListFaviconProvider.TabFaviconFetcher>
            FAVICON_FETCHER = new WritableObjectPropertyKey<>();

    /** Indicator that the tab is currently loading resources. */
    public static final WritableBooleanPropertyKey IS_LOADING = new WritableBooleanPropertyKey();

    public static final WritableObjectPropertyKey<ThumbnailFetcher> THUMBNAIL_FETCHER =
            new WritableObjectPropertyKey<>(true);

    public static final WritableBooleanPropertyKey SHOW_THUMBNAIL_SPINNER =
            new WritableBooleanPropertyKey();

    public static final WritableObjectPropertyKey<Size> GRID_CARD_SIZE =
            new WritableObjectPropertyKey<>();

    public static final WritableObjectPropertyKey<Size> PINNED_STRIP_ITEM_SIZE =
            new WritableObjectPropertyKey<>();

    public static final WritableObjectPropertyKey<String> TITLE = new WritableObjectPropertyKey<>();

    public static final WritableBooleanPropertyKey IS_SELECTED = new WritableBooleanPropertyKey();
    public static final WritableBooleanPropertyKey IS_MULTI_SELECTED =
            new WritableBooleanPropertyKey();

    public static final WritableObjectPropertyKey<SelectionDelegate<TabListEditorItemSelectionId>>
            TAB_SELECTION_DELEGATE = new WritableObjectPropertyKey<>();

    public static final WritableObjectPropertyKey<AccessibilityDelegate> ACCESSIBILITY_DELEGATE =
            new WritableObjectPropertyKey<>();

    public static final WritableObjectPropertyKey<TextResolver> CONTENT_DESCRIPTION_TEXT_RESOLVER =
            new WritableObjectPropertyKey<>();

    public static final WritableObjectPropertyKey<TextResolver>
            ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER = new WritableObjectPropertyKey<>();

    public static final WritableObjectPropertyKey<ShoppingPersistedTabDataFetcher>
            SHOPPING_PERSISTED_TAB_DATA_FETCHER = new WritableObjectPropertyKey<>(true);

    public static final WritableBooleanPropertyKey SHOULD_SHOW_PRICE_DROP_TOOLTIP =
            new WritableBooleanPropertyKey();

    public static final WritableIntPropertyKey QUICK_DELETE_ANIMATION_STATUS =
            new WritableIntPropertyKey();

    public static final WritableIntPropertyKey VISIBILITY = new WritableIntPropertyKey();

    public static final WritableBooleanPropertyKey USE_SHRINK_CLOSE_ANIMATION =
            new WritableBooleanPropertyKey();

    // TODO(crbug.com/365972761): Move this to `TabGroupProperties` when it is created.
    /**
     * Provides a view for the tab group color. In list mode this is shown alongside the row. In
     * grid mode this replaces the favicon image view. {@code #destroy()} must be invoked on this
     * object before it is nulled out or the property model as a whole is removed.
     */
    public static final WritableObjectPropertyKey<TabGroupColorViewProvider>
            TAB_GROUP_COLOR_VIEW_PROVIDER = new WritableObjectPropertyKey<>();

    public static final PropertyModel.WritableObjectPropertyKey<@TabGroupColorId Integer>
            TAB_GROUP_CARD_COLOR = new PropertyModel.WritableObjectPropertyKey<>();

    // TODO(crbug.com/365973166): Move this to `TabStripProperties` when it is created.
    public static final WritableBooleanPropertyKey HAS_NOTIFICATION_BUBBLE =
            new WritableBooleanPropertyKey();

    public static final WritableObjectPropertyKey<TabCardLabelData> TAB_CARD_LABEL_DATA =
            new WritableObjectPropertyKey<>(/* skipEquality= */ true);

    // TODO(crbug.com/410841414): Consider updating the property to use a syncId (current
    // implementation) and/or TabGroupIds.
    // TODO(crbug.com/415829966): Combine TAB_ID and TAB_GROUP_SYNC_ID among other identifiers like
    // TabGroupId into a single value-type object that can be consolidated into one key.
    /** The {@link SavedTabGroup} syncId associated with tab groups shown on the Tab Grid. */
    public static final WritableObjectPropertyKey<String> TAB_GROUP_SYNC_ID =
            new WritableObjectPropertyKey<>();

    /** The {@link TabAlert} state of the tab. */
    public static final WritableIntDefPropertyKey<TabAlert> ALERT_STATE =
            new WritableIntDefPropertyKey<>(TabAlert.NONE);

    /** Whether Glic context sharing is active for the tab. */
    public static final WritableBooleanPropertyKey IS_GLIC_ACTIVE =
            new WritableBooleanPropertyKey();

    /** The {@link ActorUiTabController.UiTabState} indicator of the tab. */
    public static final WritableObjectPropertyKey<UiTabState> ACTOR_UI_STATE =
            new WritableObjectPropertyKey<>();

    /** Listener for hover state changes on tabs and tab group headers. */
    public static final WritableObjectPropertyKey<TabHoverListener> TAB_HOVER_LISTENER =
            new WritableObjectPropertyKey<>();

    /**
     * Whether this tab is currently visible in the foreground (including both panes of an active
     * Split View).
     */
    public static final WritableBooleanPropertyKey IS_IN_FOREGROUND =
            new WritableBooleanPropertyKey();

    /** Position of this tab within a Split View bonded card pair. */
    public static final WritableIntDefPropertyKey<SplitViewPosition> SPLIT_POSITION =
            new WritableIntDefPropertyKey<>(SplitViewPosition.NONE);

    /**
     * The {@link SplitTabId} identifying the Split View this tab belongs to, or null if not split.
     */
    public static final WritableObjectPropertyKey<SplitTabId> SPLIT_TAB_ID =
            new WritableObjectPropertyKey<>();

    /**
     * For the first tab in a Split View, holds the {@link PropertyModel} of its partner (second)
     * tab so a single Split View card can bind both tabs.
     */
    public static final WritableObjectPropertyKey<PropertyModel> SPLIT_PARTNER_MODEL =
            new WritableObjectPropertyKey<>();

    private static final PropertyKey[] COMMON_KEYS_TAB_AND_GROUP_GRID =
            new PropertyKey[] {
                ALERT_STATE,
                DRAGGING_Y,
                IS_INCOGNITO,
                IS_SELECTED,
                IS_MULTI_SELECTED,
                TAB_CLICK_LISTENER,
                TAB_LONG_CLICK_LISTENER,
                TAB_CONTEXT_CLICK_LISTENER,
                TAB_ACTION_BUTTON_DATA,
                FAVICON_FETCHED,
                FAVICON_FETCHER,
                GRID_CARD_SIZE,
                PINNED_STRIP_ITEM_SIZE,
                THUMBNAIL_FETCHER,
                SHOW_THUMBNAIL_SPINNER,
                TITLE,
                CARD_ALPHA,
                CARD_ANIMATION_STATUS,
                TAB_SELECTION_DELEGATE,
                ACCESSIBILITY_DELEGATE,
                CARD_TYPE,
                CONTENT_DESCRIPTION_TEXT_RESOLVER,
                ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER,
                QUICK_DELETE_ANIMATION_STATUS,
                TAB_GROUP_COLOR_VIEW_PROVIDER,
                TAB_GROUP_CARD_COLOR,
                VISIBILITY,
                USE_SHRINK_CLOSE_ANIMATION,
                ACTOR_UI_STATE,
                RAIL_COLLAPSE_STATE
            };

    // TAB_ACTION_STATE must always be the first property as keys are iterated in order. TAB_ID must
    // be the second key in the list.
    public static final PropertyKey[] ALL_KEYS_TAB_GRID =
            PropertyModel.concatKeys(
                    new PropertyKey[] {
                        TAB_ACTION_STATE,
                        TAB_ID,
                        SHOPPING_PERSISTED_TAB_DATA_FETCHER,
                        SHOULD_SHOW_PRICE_DROP_TOOLTIP,
                        HAS_NOTIFICATION_BUBBLE,
                        TAB_CARD_LABEL_DATA,
                        HIGHLIGHT_STATE,
                        IS_PINNED,
                        IS_COLLAPSED,
                        IS_GLIC_ACTIVE,
                        TAB_GROUP_ID,
                        TAB_GROUP_HEADER_ID,
                        IS_LOADING,
                        TAB_HOVER_LISTENER,
                        IS_IN_FOREGROUND,
                        SPLIT_PARTNER_MODEL,
                        SPLIT_POSITION,
                        SPLIT_TAB_ID
                    },
                    COMMON_KEYS_TAB_AND_GROUP_GRID);

    // TAB_ACTION_STATE must always be the first property as keys are iterated in order.
    public static final PropertyKey[] ALL_KEYS_TAB_GROUP_GRID =
            PropertyModel.concatKeys(
                    new PropertyKey[] {
                        TAB_ACTION_STATE, TAB_GROUP_SYNC_ID,
                    },
                    COMMON_KEYS_TAB_AND_GROUP_GRID);

    public static final PropertyKey[] ALL_KEYS_TAB_STRIP =
            new PropertyKey[] {
                TAB_ID,
                IS_INCOGNITO,
                TAB_CLICK_LISTENER,
                TAB_ACTION_BUTTON_DATA,
                FAVICON_FETCHED,
                FAVICON_FETCHER,
                IS_SELECTED,
                TITLE,
                HAS_NOTIFICATION_BUBBLE
            };

    public static final WritableObjectPropertyKey[] TAB_ACTION_STATE_OBJECT_KEYS =
            new WritableObjectPropertyKey[] {
                TAB_ACTION_BUTTON_DATA,
                TAB_CLICK_LISTENER,
                TAB_LONG_CLICK_LISTENER,
                TAB_CONTEXT_CLICK_LISTENER,
                ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER,
                CONTENT_DESCRIPTION_TEXT_RESOLVER,
            };

    public static final PropertyKey[] ALL_KEYS_VERTICAL_TAB =
            new PropertyKey[] {
                // go/keep-sorted start
                ACCESSIBILITY_DELEGATE,
                ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER,
                ALERT_STATE,
                CARD_TYPE,
                CONTENT_DESCRIPTION_TEXT_RESOLVER,
                DRAGGING_Y,
                FAVICON_FETCHER,
                IS_COLLAPSED,
                IS_GLIC_ACTIVE,
                IS_INCOGNITO,
                IS_IN_FOREGROUND,
                IS_LOADING,
                IS_MULTI_SELECTED,
                IS_PINNED,
                IS_SELECTED,
                RAIL_COLLAPSE_STATE,
                SPLIT_PARTNER_MODEL,
                SPLIT_POSITION,
                SPLIT_TAB_ID,
                TAB_ACTION_BUTTON_DATA,
                TAB_ACTION_STATE,
                TAB_CLICK_LISTENER,
                TAB_CONTEXT_CLICK_LISTENER,
                TAB_GROUP_CARD_COLOR,
                TAB_GROUP_COLOR_VIEW_PROVIDER,
                TAB_GROUP_HEADER_ID,
                TAB_GROUP_ID,
                TAB_HOVER_LISTENER,
                TAB_ID,
                TAB_LONG_CLICK_LISTENER,
                TITLE
                // go/keep-sorted end
            };

    /** Returns whether the given model represents a pinned tab. */
    public static boolean isPinnedTab(PropertyModel model) {
        return isTabOrTabGroup(model) && model.containsKey(IS_PINNED) && model.get(IS_PINNED);
    }

    /** Returns whether the given model is a TAB, TAB_GROUP, or ARCHIVED_TAB_GROUP card. */
    public static boolean isTabOrTabGroup(PropertyModel model) {
        @CardProperties.ModelType int type = model.get(CARD_TYPE);
        return type == TAB || type == TAB_GROUP || type == ARCHIVED_TAB_GROUP;
    }

    /** Returns whether the given model is a tab group header card. */
    public static boolean isTabGroupHeader(PropertyModel model) {
        return isTabOrTabGroup(model)
                && model.containsKey(TAB_GROUP_HEADER_ID)
                && model.get(TAB_GROUP_HEADER_ID) != null;
    }

    /** Returns whether the given group header model is collapsed. */
    public static boolean isTabGroupCollapsed(PropertyModel model) {
        return isTabGroupHeader(model)
                && model.containsKey(IS_COLLAPSED)
                && Boolean.TRUE.equals(model.get(IS_COLLAPSED));
    }

    /** Returns whether the given model represents a nested child tab within a group. */
    public static boolean isTabInGroup(PropertyModel model) {
        return isTabOrTabGroup(model)
                && model.containsKey(TAB_GROUP_ID)
                && model.get(TAB_GROUP_ID) != null;
    }

    /** Returns the tab ID associated with the given model, or {@link Tab#INVALID_TAB_ID}. */
    public static int getTabId(PropertyModel model) {
        return isTabOrTabGroup(model) && model.containsKey(TAB_ID)
                ? model.get(TAB_ID)
                : Tab.INVALID_TAB_ID;
    }

    /** Returns the selection ID associated with the given card model. */
    static TabListEditorItemSelectionId getSelectionId(PropertyModel model) {
        String syncId = model.containsKey(TAB_GROUP_SYNC_ID) ? model.get(TAB_GROUP_SYNC_ID) : null;
        if (syncId != null) {
            return TabListEditorItemSelectionId.createTabGroupSyncId(syncId);
        }
        if (isTabGroupHeader(model)) {
            return TabListEditorItemSelectionId.createTabGroupId(
                    assumeNonNull(model.get(TAB_GROUP_HEADER_ID)));
        }
        return TabListEditorItemSelectionId.createTabId(model.get(TAB_ID));
    }
}
