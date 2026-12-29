// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tasks.tab_management.MessageCardViewProperties.MESSAGE_TYPE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_ALPHA;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_TYPE;
import static org.chromium.chrome.browser.tasks.tab_management.TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER;
import static org.chromium.chrome.browser.tasks.tab_management.TabProperties.TAB_ID;
import static org.chromium.chrome.browser.tasks.tab_management.TabProperties.THUMBNAIL_FETCHER;
import static org.chromium.chrome.browser.tasks.tab_management.UiTypeHelper.isLargeMessageCard;
import static org.chromium.chrome.browser.tasks.tab_management.UiTypeHelper.isMessageCard;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ObjectAnimator;
import android.app.Activity;
import android.content.ComponentCallbacks;
import android.content.Context;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.os.Handler;
import android.text.TextUtils;
import android.util.Pair;
import android.util.Size;
import android.util.SparseIntArray;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeInfo.AccessibilityAction;

import androidx.annotation.IdRes;
import androidx.annotation.IntDef;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.recyclerview.widget.GridLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.base.Callback;
import org.chromium.base.CollectionUtil;
import org.chromium.base.DeviceInfo;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ValueChangedCallback;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController.UiTabState;
import org.chromium.chrome.browser.actor.ui.TabIndicatorStatus;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.compositor.overlays.strip.TabUnderlineManager;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.price_tracking.PriceTrackingUtilities;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.quick_delete.QuickDeleteAnimationGradientDrawable;
import org.chromium.chrome.browser.tab.SplitViewPosition;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.state.ShoppingPersistedTabData;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabListFaviconProvider;
import org.chromium.chrome.browser.tab_ui.TabListFaviconProvider.TabFaviconFetcher;
import org.chromium.chrome.browser.tab_ui.ThumbnailFetcher;
import org.chromium.chrome.browser.tab_ui.ThumbnailProvider;
import org.chromium.chrome.browser.tab_ui.ThumbnailProvider.MultiThumbnailMetadata;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoBarExplicitTrigger;
import org.chromium.chrome.browser.tabmodel.SplitTabData;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabClosureParamsUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupColorUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelActionListener;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tasks.tab_management.PriceMessageService.PriceTabData;
import org.chromium.chrome.browser.tasks.tab_management.TabActionButtonData.TabActionButtonType;
import org.chromium.chrome.browser.tasks.tab_management.TabGridItemLongPressOrchestrator.OnLongPressTabItemEventListener;
import org.chromium.chrome.browser.tasks.tab_management.TabGridItemTouchHelperCallback.OnDropOnArchivalMessageCardEventListener;
import org.chromium.chrome.browser.tasks.tab_management.TabGridItemTouchHelperCallback.UngroupBarStatusHandler;
import org.chromium.chrome.browser.tasks.tab_management.TabGridView.QuickDeleteAnimationStatus;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.AnimationStatus;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.TabActionState;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.UiType;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType;
import org.chromium.chrome.browser.tasks.tab_management.TabUiMetricsHelper.TabListEditorActionMetricGroups;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabGroupItem;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabItem;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataObserver;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataObserver.PayloadType;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListItem;
import org.chromium.chrome.browser.tasks.tab_management.labels.TabCardLabelData;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabListProperties.RailCollapseState;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.util.TextResolver;
import org.chromium.components.browser_ui.util.motion.MotionEventInfo;
import org.chromium.components.browser_ui.widget.list_view.ListViewTouchTracker;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.CollaborationServiceLeaveOrDeleteEntryPoint;
import org.chromium.components.collaboration.CollaborationServiceShareOrManageEntryPoint;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.tab_group_sync.EitherId.EitherGroupId;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabAlert;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.ListObservable;
import org.chromium.ui.modelutil.ListObservable.ListObserver;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.recyclerview.widget.ItemTouchHelper2;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.TreeMap;
import java.util.function.Supplier;

/**
 * Mediator for business logic for the tab grid. This class should be initialized with a list of
 * tabs and a TabModel to observe for changes and should not have any logic around what the list
 * signifies. TODO(yusufo): Move some of the logic here to a parent component to make the above
 * true.
 */
@NullMarked
public class TabListMediator implements TabListNotificationHandler {
    /**
     * An interface to expose functionality needed to support reordering in grid layouts in
     * accessibility mode.
     */
    public interface TabGridAccessibilityHelper {
        /**
         * This method gets the possible actions for reordering a tab in grid layout.
         *
         * @param view The host view that triggers the accessibility action.
         * @return The list of possible {@link AccessibilityAction}s for host view.
         */
        List<AccessibilityAction> getPotentialActionsForView(View view);

        /**
         * This method gives the previous and target position of current reordering based on the
         * host view and current action.
         *
         * @param view The host view that triggers the accessibility action.
         * @param action The id of the action.
         * @return {@link Pair} that contains previous and target position of this action.
         */
        Pair<Integer, Integer> getPositionsOfReorderAction(View view, int action);

        /**
         * This method returns whether the given action is a type of the reordering actions.
         *
         * @param action The accessibility action.
         * @return Whether the given action is a reordering action.
         */
        boolean isReorderAction(int action);
    }

    /**
     * An interface to get a SelectionDelegate that contains the selected items for a selectable tab
     * list.
     */
    public interface SelectionDelegateProvider<E> {
        SelectionDelegate<E> getSelectionDelegate();
    }

    /** An interface to get the onClickListener when clicking on a tab list item. */
    public interface TabListItemOnClickListenerProvider {
        /**
         * Returns the {@link TabActionListener} to handle a tab group card click, or null if not
         * supported.
         */
        @Nullable TabActionListener onTabGroupClicked(TabGroupId tabGroupId);

        /**
         * Returns the {@link TabActionListener} to handle a tab group card click. If the given
         * syncId is not able to create a group, return null.
         */
        @Nullable TabActionListener onTabGroupClicked(String syncId);

        /**
         * Returns whether the given tab group card should show as selected. If this returns null,
         * falls back to the default selection behavior.
         */
        @Nullable Boolean isTabGroupSelected(Tab tab, PropertyModel model);

        /**
         * Returns the {@link TabActionButtonData} for a tab group card. If this returns null, the
         * card will not show any action button.
         */
        @Nullable TabActionButtonData getTabGroupActionButtonData(
                Tab tab,
                PropertyModel model,
                Supplier<TabActionListener> defaultOverflowListenerSupplier);

        /**
         * Run additional actions on tab selection.
         *
         * @param tabId The ID of selected {@link Tab}.
         */
        void onTabSelecting(int tabId);
    }

    /** Defines the structural geometry and visual packaging policy for the TabList. */
    @IntDef({
        TabListLayoutType.FLAT,
        TabListLayoutType.GROUPED,
        TabListLayoutType.NESTED,
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface TabListLayoutType {
        /**
         * Standard flat grid or list. Does not visually package tabs into clusters or headers.
         * Surfaces using this layout: - {@link TabGroupUiCoordinator} (Bottom Tab Strip) - {@link
         * TabGridDialogCoordinator} (Inside the Group Popup) - {@link TabListEditorCoordinator}
         * (Flat selection mode)
         */
        int FLAT = 0;

        /**
         * Clustered grid. Visually merges an entire group of tabs into a single proxy tile model.
         * Surfaces using this layout: - {@link TabSwitcherPaneCoordinator} (Grid Tab Switcher) -
         * {@link TabListEditorCoordinator} (Grouped selection mode) - {@link
         * ArchivedTabsDialogCoordinator} (Archived tabs selection mode)
         */
        int GROUPED = 1;

        /**
         * Hierarchical list. Uses dedicated group header models with physically inline child
         * models. Surfaces using this layout: - {@link
         * org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabListCoordinator}
         * (Vertical Tabs)
         */
        int NESTED = 2;
    }

    /** Interface for toggling whether item animations will run on the recycler view. */
    interface RecyclerViewItemAnimationToggle {
        void setDisableItemAnimations(boolean state);
    }

    /** Provides capability to asynchronously acquire {@link ShoppingPersistedTabData} */
    static class ShoppingPersistedTabDataFetcher {
        protected final Tab mTab;
        protected final @Nullable Supplier<@Nullable PriceWelcomeMessageController>
                mPriceWelcomeMessageControllerSupplier;

        /**
         * @param tab {@link Tab} {@link ShoppingPersistedTabData} will be acquired for.
         * @param priceWelcomeMessageControllerSupplier to show the price welcome message.
         */
        ShoppingPersistedTabDataFetcher(
                Tab tab,
                @Nullable Supplier<@Nullable PriceWelcomeMessageController>
                        priceWelcomeMessageControllerSupplier) {
            mTab = tab;
            mPriceWelcomeMessageControllerSupplier = priceWelcomeMessageControllerSupplier;
        }

        /**
         * Asynchronously acquire {@link ShoppingPersistedTabData}
         *
         * @param callback {@link Callback} to pass {@link ShoppingPersistedTabData} back in
         */
        public void fetch(Callback<@Nullable ShoppingPersistedTabData> callback) {
            ShoppingPersistedTabData.from(
                    mTab,
                    (res) -> {
                        callback.onResult(res);
                        maybeShowPriceWelcomeMessage(res);
                    });
        }

        @VisibleForTesting
        void maybeShowPriceWelcomeMessage(
                @Nullable ShoppingPersistedTabData shoppingPersistedTabData) {
            // Avoid inserting message while RecyclerView is computing a layout.
            new Handler()
                    .post(
                            () -> {
                                if (!PriceTrackingUtilities.isPriceWelcomeMessageCardEnabled(
                                                mTab.getProfile())
                                        || (mPriceWelcomeMessageControllerSupplier == null)
                                        || (mPriceWelcomeMessageControllerSupplier.get() == null)
                                        || (shoppingPersistedTabData == null)
                                        || (shoppingPersistedTabData.getPriceDrop() == null)) {
                                    return;
                                }
                                mPriceWelcomeMessageControllerSupplier
                                        .get()
                                        .showPriceWelcomeMessage(
                                                new PriceTabData(
                                                        mTab.getId(),
                                                        shoppingPersistedTabData.getPriceDrop()));
                            });
        }
    }

    @IntDef({
        TabClosedFrom.TAB_STRIP,
        TabClosedFrom.GRID_TAB_SWITCHER,
        TabClosedFrom.GRID_TAB_SWITCHER_GROUP,
        TabClosedFrom.VERTICAL_TABS,
        TabClosedFrom.VERTICAL_TABS_GROUP
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface TabClosedFrom {
        int TAB_STRIP = 0;
        // int TAB_GRID_SHEET = 1;  // Obsolete
        int GRID_TAB_SWITCHER = 2;
        int GRID_TAB_SWITCHER_GROUP = 3;
        int VERTICAL_TABS = 4;
        int VERTICAL_TABS_GROUP = 5;
    }

    private static final String TAG = "TabListMediator";
    private static @Nullable TabGroupCreationDialogManager sTabGroupCreationDialogManagerForTesting;
    private final SparseIntArray mTabClosedFrom = new SparseIntArray();

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    private final Callback<@Nullable TabModel> mOnTabModelChanged =
            new ValueChangedCallback<>(this::onTabModelChanged);
    private final TabOverflowMenuCoordinator.OnItemClickedCallback<TabGroupId>
            mOnTabGroupMenuItemClickedCallback = this::onTabGroupMenuItemClicked;
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    private final Callback<List<Tab>> mForegroundTabsObserver = this::onLegacyForegroundTabsChanged;
    private final Activity mActivity;
    private final TabListModel mModelList;
    private final @Nullable ModalDialogManager mModalDialogManager;
    private final NullableObservableSupplier<TabModel> mCurrentTabModelSupplier;
    private final @Nullable ThumbnailProvider mThumbnailProvider;
    private final TabListFaviconProvider mTabListFaviconProvider;
    private final @Nullable SelectionDelegateProvider<TabListEditorItemSelectionId>
            mSelectionDelegateProvider;
    private final @Nullable TabListItemOnClickListenerProvider mTabListItemOnClickListenerProvider;
    private final @Nullable UngroupBarStatusHandler mUngroupBarStatusHandler;
    private final @Nullable Supplier<@Nullable PriceWelcomeMessageController>
            mPriceWelcomeMessageControllerSupplier;
    private final @Nullable DataSharingTabManager mDataSharingTabManager;
    private final TabModelObserver mTabModelObserver;
    private final TabListDataObserver mTabListDataObserver;
    private final TabListLayoutDelegate mTabListLayoutDelegate;
    private final TabListObserverManager mObserverManager;
    private final TabActionListener mTabClosedListener;
    private final TabGridItemTouchHelperCallback mTabGridItemTouchHelperCallback;
    private final @Nullable TabMultiSelectHelper mMultiSelectHelper;
    private final @Nullable UndoBarExplicitTrigger mUndoBarExplicitTrigger;
    private final @Nullable SnackbarManager mSnackbarManager;
    private final @Nullable NonNullObservableSupplier<@RailCollapseState Integer>
            mRailCollapseStateSupplier;
    private final @Nullable Callback<@RailCollapseState Integer> mRailCollapseStateObserver;
    private final int mAllowedSelectionCount;
    private final @TabListLayoutType int mLayoutType;
    private final TabListConfig mTabListConfig;
    private final @Nullable TabUnderlineManager mTabUnderlineManager;

    private int mLastSelectedTabListModelIndex = TabList.INVALID_TAB_INDEX;
    private @TabComponentId int mComponentId;
    private @TabActionState int mTabActionState;
    private @Nullable Profile mOriginalProfile;
    private @Nullable TabGroupSyncService mTabGroupSyncService;
    private @Nullable DataSharingService mDataSharingService;
    private @Nullable CollaborationService mCollaborationService;
    private @Nullable TabListGroupMenuCoordinator mTabListGroupMenuCoordinator;
    private @Nullable Size mDefaultGridCardSize;
    private @Nullable ComponentCallbacks mComponentCallbacks;
    private @Nullable GridLayoutManager mGridLayoutManager;
    // Set to true after a `resetWithListOfTabs` that used a non-null list of tabs. Remains true
    // until `prepareHiding`/`postHiding` is invoked or the mediator is destroyed. While true, this
    // mediator is actively tracking updates to a TabModel.
    private boolean mTrackingTabs;
    private RecyclerViewItemAnimationToggle mRecyclerViewItemAnimationToggle;
    private @Nullable ListObserver<Void> mListObserver;
    private View.AccessibilityDelegate mAccessibilityDelegate;
    private int mCurrentSpanCount;
    private @Nullable OnLongPressTabItemEventListener mOnLongPressTabItemEventListener;
    private boolean mSuppressUpdateLayout;
    private boolean mInBatchReset;
    private @Nullable Boolean mTrackPricesOnTabsEnabledForBatch;

    // The quickMode value from the latest resetWithListOfTabs that requested a data reset from the
    // TabListDataProvider. Consumed by onProviderDataReset.
    private boolean mPendingQuickMode;

    /**
     * Bitmask of actor visual properties used to detect state transitions that require rebinding or
     * re-fetching tab thumbnails.
     */
    @IntDef(
            flag = true,
            value = {
                ActorVisualStateFlag.NONE,
                ActorVisualStateFlag.ACTIVE,
                ActorVisualStateFlag.GLOW_VISIBLE,
                ActorVisualStateFlag.PAUSED,
                ActorVisualStateFlag.INDICATOR_VISIBLE,
            })
    @Retention(RetentionPolicy.SOURCE)
    private @interface ActorVisualStateFlag {
        /** No actor visual state is active on the tab. */
        int NONE = 0;

        /** The tab has an active actor visual state. */
        int ACTIVE = 1 << 0;

        /** The actor border glow is visible on the tab card. */
        int GLOW_VISIBLE = 1 << 1;

        /** The actor task associated with the tab is paused. */
        int PAUSED = 1 << 2;

        /** The actor tab indicator icon is visible. */
        int INDICATOR_VISIBLE = 1 << 3;
    }

    private final SparseIntArray mActorVisualStates = new SparseIntArray();

    private final ActorUiTabController.Observer mActorObserver =
            new ActorUiTabController.Observer() {
                @Override
                public void onUiTabStateChanged(UiTabState state) {
                    if (!mTrackingTabs) return;
                    Tab tab = getTabById(state.tabId);
                    if (tab == null) return;

                    @ActorVisualStateFlag
                    int nextVisualState =
                            tab.isNativePage()
                                    ? ActorVisualStateFlag.NONE
                                    : getActorVisualStateKey(state);
                    int prevVisualState = mActorVisualStates.get(state.tabId, -1);
                    if (prevVisualState == nextVisualState) return;

                    mActorVisualStates.put(state.tabId, nextVisualState);
                    mTabListLayoutDelegate.onUiTabStateChanged(tab);
                }
            };

    private final TabUnderlineManager.Observer mTabUnderlineObserver =
            new TabUnderlineManager.Observer() {
                @Override
                public void onIndicatorStateChanged(int tabId, boolean isActive) {
                    PropertyModel model = getModelFromTabId(tabId);
                    if (model != null) {
                        model.set(TabProperties.IS_GLIC_ACTIVE, isActive);
                    }
                }

                @Override
                public void onResetAnimationCycle(int tabId) {}
            };

    private final TabActionListener mTabSelectedListener =
            new TabActionListener() {
                @Override
                public void run(View view, int tabId, @Nullable MotionEventInfo triggeringMotion) {
                    if (getIndexFromTabId(tabId) == TabModel.INVALID_TAB_INDEX) {
                        return;
                    }

                    mTabListLayoutDelegate.recordTabSelection(tabId);
                    if (mMultiSelectHelper != null) {
                        int modifiers = triggeringMotion != null ? triggeringMotion.metaState : 0;
                        if (mMultiSelectHelper.handleTabClick(
                                getTabModelForTabId(tabId), tabId, modifiers)) {
                            return;
                        }
                    }
                    handleTabSelection(tabId);
                }

                @Override
                public void run(
                        View view, String syncId, @Nullable MotionEventInfo triggeringMotion) {
                    // Intentional no-op.
                }
            };

    private final TabActionListener mSelectableTabOnClickListener =
            new TabActionListener() {
                @Override
                public void run(View view, int tabId, @Nullable MotionEventInfo triggeringMotion) {
                    PropertyModel model = getModelFromTabId(tabId);
                    if (model == null) return;

                    boolean wasSelected = model.get(TabProperties.IS_SELECTED);
                    if (!wasSelected
                            && mAllowedSelectionCount > 0
                            && getCurrentSelectionCount() >= mAllowedSelectionCount) {
                        showLimitSnackbar();
                        return;
                    }
                    dismissLimitSnackbar();
                    SelectionDelegate<TabListEditorItemSelectionId> selectionDelegate =
                            getTabSelectionDelegate();
                    assert selectionDelegate != null;
                    selectionDelegate.toggleSelectionForItem(TabProperties.getSelectionId(model));

                    TabUiMetricsHelper.recordSelectionEditorActionMetrics(
                            wasSelected
                                    ? TabListEditorActionMetricGroups.UNSELECTED
                                    : TabListEditorActionMetricGroups.SELECTED);

                    model.set(TabProperties.IS_SELECTED, !wasSelected);

                    mTabListLayoutDelegate.onTabSelectionToggled(model, tabId, wasSelected);
                }

                @Override
                public void run(
                        View view, String syncId, @Nullable MotionEventInfo triggeringMotion) {
                    SelectionDelegate<TabListEditorItemSelectionId> selectionDelegate =
                            getTabSelectionDelegate();
                    assert selectionDelegate != null;
                    selectionDelegate.toggleSelectionForItem(
                            TabListEditorItemSelectionId.createTabGroupSyncId(syncId));

                    @Nullable PropertyModel model =
                            mModelList.getModelFromArchivedTabGroupSyncId(syncId);
                    if (model == null) return;

                    boolean wasSelected = model.get(TabProperties.IS_SELECTED);
                    model.set(TabProperties.IS_SELECTED, !wasSelected);
                    TabUiMetricsHelper.recordSelectionEditorActionMetrics(
                            wasSelected
                                    ? TabListEditorActionMetricGroups.UNSELECTED
                                    : TabListEditorActionMetricGroups.SELECTED);

                    assumeNonNull(mTabGroupSyncService);
                    SavedTabGroup tabGroup = mTabGroupSyncService.getGroup(syncId);
                    if (tabGroup != null) {
                        updateThumbnailFetcherForSavedTabGroup(model, tabGroup);
                    }
                }
            };

    private final TabActionListener mContextClickTabItemEventListener =
            new TabActionListener() {
                @Override
                public void run(View view, int tabId, @Nullable MotionEventInfo triggeringMotion) {
                    if (mOnLongPressTabItemEventListener == null) return;
                    mOnLongPressTabItemEventListener.onLongPressEvent(tabId, view);
                }

                @Override
                public void run(
                        View view, String syncId, @Nullable MotionEventInfo triggeringMotion) {
                    // No-op.
                }
            };

    /**
     * Construct the Mediator with the given Models and observing hooks from the given
     * ChromeActivity.
     *
     * @param activity The activity used to get some configuration information.
     * @param modelList The {@link TabListModel} to keep state about a list of {@link Tab}s.
     * @param modalDialogManager The {@link ModalDialogManager} for managing dialog lifecycles.
     * @param tabModelSupplier Used to fetch the filter that provides tab group information.
     * @param thumbnailProvider {@link ThumbnailProvider} to provide screenshot related details.
     * @param tabListFaviconProvider Provider for all favicon related drawables.
     * @param selectionDelegateProvider Provider for a {@link SelectionDelegate} that is used for a
     *     selectable list. It's null when selection is not possible.
     * @param tabListItemOnClickListenerProvider Provides click listeners for regular tabs and tab
     *     group cards.
     * @param tabListConfig Configuration policies and visual capabilities (e.g. nested tab groups,
     *     message cards, etc).
     * @param ungroupBarStatusHandler A handler to update the ungroup bar status.
     * @param priceWelcomeMessageControllerSupplier A supplier of a controller to show
     *     PriceWelcomeMessage.
     * @param componentId The {@link TabComponentId} identifying the parent UI container hosting
     *     this tab list.
     * @param initialTabActionState The initial {@link TabActionState} to use for the shown tabs.
     *     Must always be CLOSABLE for {@link UiType#STRIP}.
     * @param dataSharingTabManager The service used to initiate data sharing.
     * @param onTabGroupCreation Should be run when the UI is used to create a tab group.
     * @param undoBarExplicitTrigger Interface to explicitly trigger the undo closure snackbar.
     * @param snackbarManager The manager to show snackbars.
     * @param allowedSelectionCount The maximum number of tabs that can be selected at once.
     * @param onDragStateChangedListener Listener for drag state changes.
     */
    public TabListMediator(
            Activity activity,
            TabListModel modelList,
            @Nullable ModalDialogManager modalDialogManager,
            NullableObservableSupplier<TabModel> tabModelSupplier,
            @Nullable ThumbnailProvider thumbnailProvider,
            TabListFaviconProvider tabListFaviconProvider,
            @Nullable SelectionDelegateProvider<TabListEditorItemSelectionId>
                    selectionDelegateProvider,
            @Nullable TabListItemOnClickListenerProvider tabListItemOnClickListenerProvider,
            TabListConfig tabListConfig,
            @Nullable UngroupBarStatusHandler ungroupBarStatusHandler,
            @Nullable Supplier<@Nullable PriceWelcomeMessageController>
                    priceWelcomeMessageControllerSupplier,
            @TabComponentId int componentId,
            @TabActionState int initialTabActionState,
            @Nullable DataSharingTabManager dataSharingTabManager,
            @Nullable Runnable onTabGroupCreation,
            @Nullable UndoBarExplicitTrigger undoBarExplicitTrigger,
            @Nullable SnackbarManager snackbarManager,
            int allowedSelectionCount,
            Runnable onDragStateChangedListener) {
        mActivity = activity;
        mModelList = modelList;
        mModalDialogManager = modalDialogManager;
        mCurrentTabModelSupplier = tabModelSupplier;
        mThumbnailProvider = thumbnailProvider;
        mTabListFaviconProvider = tabListFaviconProvider;
        mSelectionDelegateProvider = selectionDelegateProvider;
        mTabListItemOnClickListenerProvider = tabListItemOnClickListenerProvider;
        mLayoutType = tabListConfig.layoutType;
        mRailCollapseStateSupplier = tabListConfig.railCollapseStateSupplier;
        mTabListConfig = tabListConfig;
        mTabUnderlineManager = tabListConfig.tabUnderlineManager;
        if (mTabUnderlineManager != null) {
            mTabUnderlineManager.addObserver(mTabUnderlineObserver);
        }
        mUngroupBarStatusHandler = ungroupBarStatusHandler;
        mPriceWelcomeMessageControllerSupplier = priceWelcomeMessageControllerSupplier;
        mComponentId = componentId;
        mTabActionState = initialTabActionState;
        mDataSharingTabManager = dataSharingTabManager;
        mUndoBarExplicitTrigger = undoBarExplicitTrigger;
        mSnackbarManager = snackbarManager;
        mAllowedSelectionCount = allowedSelectionCount;
        if (tabListConfig.supportsModifierMultiSelect) {
            assert supportsReorder();
            mMultiSelectHelper = new TabMultiSelectHelper(this::handleTabSelection);
        } else {
            mMultiSelectHelper = null;
        }

        switch (mLayoutType) {
            case TabListLayoutType.FLAT:
                mTabListLayoutDelegate = new FlatLayoutDelegate(this, mModelList);
                break;
            case TabListLayoutType.GROUPED:
                mTabListLayoutDelegate =
                        new GroupedLayoutDelegate(this, mModelList, mThumbnailProvider);
                break;
            case TabListLayoutType.NESTED:
                mTabListLayoutDelegate = new NestedLayoutDelegate(this, mModelList);
                break;
            default:
                throw new IllegalArgumentException("Unsupported layout type: " + mLayoutType);
        }
        mObserverManager = new TabListObserverManager(mTabListLayoutDelegate);

        // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
        mTabModelObserver =
                new TabModelObserver() {
                    @Override
                    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
                        assert mTrackingTabs;

                        int tabId = tab.getId();
                        if (tabId == lastId) return;

                        mTabListLayoutDelegate.didSelectTab(tab, type, lastId);
                    }

                    @Override
                    public void tabClosureCommitted(Tab tab) {
                        mTabClosedFrom.delete(tab.getId());
                    }

                    @Override
                    public void tabClosureUndone(Tab tab) {
                        assert mTrackingTabs;

                        addObserversForTab(tab);
                        mTabListLayoutDelegate.tabClosureUndone(tab);
                        recordUndoCloseMetrics(tab.getId());
                    }

                    @Override
                    public void onTabsSelectionChanged() {
                        if (!mTabListConfig.supportsModifierMultiSelect) return;

                        TabModel tabModel = mCurrentTabModelSupplier.get();
                        if (tabModel == null) return;

                        for (int i = 0; i < mModelList.size(); i++) {
                            PropertyModel model = mModelList.get(i).model;
                            if (model.getAllSetProperties().contains(TabProperties.TAB_ID)) {
                                boolean isMultiSelected =
                                        tabModel.isTabMultiSelected(
                                                model.get(TabProperties.TAB_ID));
                                model.set(TabProperties.IS_MULTI_SELECTED, isMultiSelected);
                            }
                        }
                    }

                    @Override
                    public void didAddTab(
                            Tab tab,
                            @TabLaunchType int type,
                            @TabCreationState int creationState,
                            boolean markedForSelection) {
                        assert mTrackingTabs;

                        TabModel tabModel = mCurrentTabModelSupplier.get();
                        if (tabModel == null || !tabModel.isTabStateInitialized()) {
                            return;
                        }

                        addObserversForTab(tab);
                        mTabListLayoutDelegate.didAddTab(tab, type);
                    }

                    @Override
                    public void didMoveTab(Tab tab, int newIndex, int curIndex) {
                        assert mTrackingTabs;

                        mTabListLayoutDelegate.didMoveTab(tab, newIndex, curIndex);
                    }

                    @Override
                    public void didRemoveTabForClosure(Tab tab) {
                        assert mTrackingTabs;

                        removeObserversForTab(tab);
                        mTabListLayoutDelegate.onTabClose(tab);
                    }

                    @Override
                    public void tabRemoved(Tab tab) {
                        assert mTrackingTabs;

                        removeObserversForTab(tab);
                        mTabListLayoutDelegate.onTabClose(tab);
                    }

                    @Override
                    public void didChangePinState(Tab tab) {
                        int index = getIndexFromTabId(tab.getId());
                        if (index != TabModel.INVALID_TAB_INDEX) {
                            mModelList
                                    .get(index)
                                    .model
                                    .set(TabProperties.IS_PINNED, tab.getIsPinned());
                            int targetIndex = mTabListLayoutDelegate.getInsertionIndexOfTab(tab);
                            mModelList.moveItem(index, targetIndex);
                        }
                    }

                    @Override
                    public void onSplitTabAdded(
                            SplitTabId splitId, List<Tab> tabs, SplitTabVisualData visualData) {
                        assert mTrackingTabs;
                        onLegacySplitTabUpdated(tabs);
                    }

                    @Override
                    public void onSplitTabRemoved(SplitTabId splitId, List<Tab> tabs) {
                        assert mTrackingTabs;
                        onLegacySplitTabUpdated(tabs);
                    }

                    @Override
                    public void onSplitTabContentsChanged(
                            SplitTabId splitId, List<Tab> prevTabs, List<Tab> newTabs) {
                        assert mTrackingTabs;
                        onLegacySplitTabUpdated(newTabs);
                        for (Tab tab : prevTabs) {
                            if (!containsTabId(newTabs, tab.getId())) {
                                PropertyModel model = getModelFromTabId(tab.getId());
                                if (model != null && !TabProperties.isTabGroupHeader(model)) {
                                    updateSplitPropertiesForTab(tab, model);
                                }
                            }
                        }
                    }
                };

        mTabListDataObserver =
                new TabListDataObserver() {
                    @Override
                    public void onDataReset(List<? extends TabListItem> items) {
                        onProviderDataReset(items);
                    }

                    @Override
                    public void onItemsInserted(
                            List<? extends TabListItem> items, @Nullable TabListItem after) {
                        onProviderItemsInserted(items, after);
                    }

                    @Override
                    public void onItemsRemoved(List<? extends TabListItem> items) {
                        onProviderItemsRemoved(items);
                    }

                    @Override
                    public void onItemsMoved(
                            List<? extends TabListItem> items, @Nullable TabListItem after) {
                        onProviderItemsMoved(items, after);
                    }

                    @Override
                    public void onItemUpdated(TabListItem item, @PayloadType int payload) {
                        onProviderItemUpdated(item, payload);
                    }

                    @Override
                    public void onTabClosureUndone(@TabId int tabId) {
                        // The card and its observers were already restored by the preceding
                        // onItemsInserted.
                        recordUndoCloseMetrics(tabId);
                    }

                    @Override
                    public void onTabClosureCommitted(@TabId int tabId) {
                        mTabClosedFrom.delete(tabId);
                    }
                };

        mTabClosedListener =
                new TabActionListener() {
                    @Override
                    public void run(
                            View view, int tabId, @Nullable MotionEventInfo triggeringMotion) {
                        // TODO(crbug.com/40638921): Consider disabling all touch events during
                        // animation.

                        int closingTabIndex = getIndexFromTabId(tabId);
                        if (closingTabIndex == TabModel.INVALID_TAB_INDEX) return;

                        TabModel tabModel = getTabModelForTabId(tabId);
                        if (tabModel == null) return;
                        Tab closingTab = tabModel.getTabById(tabId);
                        if (closingTab == null) return;

                        mTabListLayoutDelegate.prepareTabCloseAnimation(view, closingTabIndex);

                        @TabClosingSource int tabClosingSource = mTabListConfig.tabClosingSource;

                        setUseShrinkCloseAnimation(tabId, /* useShrinkCloseAnimation= */ true);
                        boolean allowUndo = TabClosureParamsUtils.shouldAllowUndo(triggeringMotion);
                        if (mTabListLayoutDelegate.isChildTabRepresentedByGroupCard(closingTab)) {
                            onGroupClosedFrom(tabId);
                            TabUiUtils.closeTabGroup(
                                    tabModel,
                                    closingTab.getTabGroupId(),
                                    tabClosingSource,
                                    allowUndo,
                                    /* hideTabGroups= */ true,
                                    getOnMaybeTabClosedCallback(tabId));
                            return;
                        }

                        onTabClosedFrom(tabId, mComponentId);
                        TabClosureParams closureParams =
                                TabClosureParams.closeTab(closingTab)
                                        .allowUndo(allowUndo)
                                        .tabClosingSource(tabClosingSource)
                                        .build();

                        @Nullable TabModelActionListener listener =
                                TabUiUtils.buildMaybeDidCloseTabListener(
                                        getOnMaybeTabClosedCallback(tabId));
                        tabModel.getTabRemover()
                                .closeTabs(closureParams, /* allowDialog= */ true, listener);

                        if (mComponentId == TabComponentId.ARCHIVED_TABS_DIALOG
                                && mUndoBarExplicitTrigger != null) {
                            mUndoBarExplicitTrigger.triggerSnackbarForTab(closingTab);
                        }
                    }

                    @Override
                    public void run(
                            View view, String syncId, @Nullable MotionEventInfo triggeringMotion) {
                        int index = mModelList.indexFromArchivedTabGroupSyncId(syncId);
                        if (index == TabModel.INVALID_TAB_INDEX) return;

                        @Nullable PropertyModel model =
                                mModelList.getModelFromArchivedTabGroupSyncId(syncId);
                        if (model != null) {
                            assumeNonNull(mTabGroupSyncService);
                            SavedTabGroup tabGroup = mTabGroupSyncService.getGroup(syncId);
                            assumeNonNull(tabGroup);
                            Long archivalTimeMs = tabGroup.archivalTimeMs;

                            // If the tab group is archived, run archival reset logic and remove the
                            // tab group from the model list.
                            if (archivalTimeMs != null) {
                                model.set(TabProperties.USE_SHRINK_CLOSE_ANIMATION, true);
                                mModelList.removeAt(index);
                                mTabGroupSyncService.updateArchivalStatus(syncId, false);

                                if (mUndoBarExplicitTrigger != null) {
                                    mUndoBarExplicitTrigger.triggerSnackbarForSavedTabGroup(syncId);
                                }

                                RecordUserAction.record(
                                        "TabGroups.ArchivedTabGroupManualCloseOnInactiveSurface");
                                RecordHistogram.recordCount1000Histogram(
                                        "TabGroups.ArchivedTabGroupManualCloseOnInactiveSurface.TabGroupTabCount",
                                        tabGroup.savedTabs.size());
                            }
                        }
                    }
                };

        TabActionListener swipeSafeTabActionListener =
                new TabActionListener() {
                    @Override
                    public void run(
                            View view, int tabId, @Nullable MotionEventInfo triggeringMotion) {
                        // The DefaultItemAnimator is prone to crashing in combination with the
                        // swipe animation when closing the last tab. Avoid this issue by disabling
                        // the default item animation for the duration of the removal of the last
                        // tab. This is a framework issue. For more details see crbug.com/40223318.
                        // Counts the list's tab cards, so it works for any number of TabModels.
                        boolean shouldDisableItemAnimations =
                                mModelList.getTabCardCountsBefore(mModelList.size()) <= 1;
                        if (shouldDisableItemAnimations) {
                            mRecyclerViewItemAnimationToggle.setDisableItemAnimations(true);
                        }

                        mTabClosedListener.run(view, tabId, /* triggeringMotion= */ null);

                        // It is necessary to post the restoration as otherwise any animation
                        // triggered by removing the tab will still use the animator as they are
                        // also posted to the UI thread.
                        if (shouldDisableItemAnimations) {
                            new Handler()
                                    .post(
                                            () ->
                                                    mRecyclerViewItemAnimationToggle
                                                            .setDisableItemAnimations(false));
                        }
                    }

                    @Override
                    public void run(
                            View view, String syncId, @Nullable MotionEventInfo triggeringMotion) {
                        // Swipe is disabled in the {@link ArchivedTabsDialogCoordinator}
                        // implementation of the TabListMediator. Intentional no-op.
                    }
                };

        var tabGroupCreationDialogManager =
                sTabGroupCreationDialogManagerForTesting != null
                        ? sTabGroupCreationDialogManagerForTesting
                        : new TabGroupCreationDialogManager(
                                activity, assumeNonNull(modalDialogManager), onTabGroupCreation);
        String componentName = TabUiMetricsHelper.getComponentNameForMetrics(componentId);
        mTabGridItemTouchHelperCallback =
                new TabGridItemTouchHelperCallback(
                        activity,
                        tabGroupCreationDialogManager,
                        mModelList,
                        this::getTabModelForCard,
                        new TabSwipeHandler(mModelList, swipeSafeTabActionListener, componentName),
                        mUngroupBarStatusHandler,
                        componentName,
                        mLayoutType,
                        onDragStateChangedListener);

        if (mRailCollapseStateSupplier != null) {
            mRailCollapseStateObserver = this::onRailCollapseStateChanged;
            mRailCollapseStateSupplier.addSyncObserverAndCallIfNonNull(mRailCollapseStateObserver);
        } else {
            mRailCollapseStateObserver = null;
        }
    }

    /** Returns whether the mediator is actively tracking tabs. */
    boolean isTrackingTabs() {
        return mTrackingTabs;
    }

    /** Returns whether the tab list supports displaying tab groups. */
    boolean supportsTabGroups() {
        return mTabListConfig.supportsTabGroups;
    }

    /** Returns whether the list is driven by a {@link TabListDataProvider}. */
    boolean hasDataProvider() {
        return mTabListConfig.dataProvider != null;
    }

    /** Returns whether cards in the list can be reordered, which sorted lists don't allow. */
    boolean supportsReorder() {
        return mTabListConfig.dataProvider == null || mTabListConfig.dataProvider.supportsReorder();
    }

    /** Returns whether the tab list supports displaying tab loading state. */
    boolean supportsTabLoadingState() {
        return mTabListConfig.supportsTabLoadingState;
    }

    /**
     * Returns the currently active {@link TabModel} from {@link #mCurrentTabModelSupplier},
     * asserting that the supplier returned a non-null model.
     */
    TabModel getCurrentTabModelChecked() {
        TabModel tabModel = mCurrentTabModelSupplier.get();
        assert tabModel != null;
        return tabModel;
    }

    /**
     * Returns whether the tabs shown are incognito branded, from the {@link TabListDataProvider}'s
     * TabModels, or from the current TabModel without a provider.
     */
    private boolean isIncognitoBranded() {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) return dataProvider.isIncognitoBranded();
        return getCurrentTabModelChecked().isIncognitoBranded();
    }

    /**
     * Returns whether the tabs shown are off the record, from the {@link TabListDataProvider}'s
     * TabModels, or from the current TabModel without a provider.
     */
    private boolean isOffTheRecord() {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) return dataProvider.isOffTheRecord();
        return getCurrentTabModelChecked().isOffTheRecord();
    }

    /**
     * Returns the Profile of the tabs shown, from the {@link TabListDataProvider}'s TabModels, or
     * from the current TabModel without a provider. Null when there is no Profile yet.
     */
    private @Nullable Profile getProfile() {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) return dataProvider.getProfile();
        return getCurrentTabModelChecked().getProfile();
    }

    /**
     * Returns the tab with {@code tabId}, or null if there is none. Looks in every TabModel the
     * {@link TabListDataProvider} observes, or in the current TabModel without a provider.
     */
    @Nullable Tab getTabById(@TabId int tabId) {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) return dataProvider.getTabById(tabId);
        return getCurrentTabModelChecked().getTabById(tabId);
    }

    /**
     * Returns the TabModel that holds the tab with {@code tabId}, or null if none of the {@link
     * TabListDataProvider}'s TabModels holds it. Returns the current TabModel without a provider.
     */
    private @Nullable TabModel getTabModelForTabId(@TabId int tabId) {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) return dataProvider.getTabModelForTabId(tabId);
        return getCurrentTabModelChecked();
    }

    /**
     * Returns the tab to highlight: the {@link TabListDataProvider}'s selected tab, so cards match
     * its selection updates, or the current TabModel's current tab without a provider.
     */
    private @Nullable Tab getHighlightedTab() {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) return dataProvider.getSelectedTab();
        return TabModelUtils.getCurrentTab(getCurrentTabModelChecked());
    }

    private boolean isTabInForeground(Tab tab, PropertyModel model) {
        // Group header cards receive a member tab's ID in TAB_ID.
        if (TabProperties.isTabGroupHeader(model)) return false;
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        List<Tab> foregroundTabs =
                dataProvider != null
                        ? dataProvider.getForegroundTabs()
                        : getCurrentTabModelChecked().getForegroundTabsSupplier().get();
        return containsTabId(foregroundTabs, tab.getId());
    }

    private static boolean containsTabId(List<Tab> tabs, @TabId int tabId) {
        for (int i = 0; i < tabs.size(); i++) {
            if (tabs.get(i).getId() == tabId) return true;
        }
        return false;
    }

    /**
     * Returns the TabModel that holds the tab group with {@code tabGroupId}, or null if none of the
     * {@link TabListDataProvider}'s TabModels holds it. Without a provider, returns the current
     * TabModel if it holds the group, else null.
     */
    private @Nullable TabModel getTabModelForTabGroupId(TabGroupId tabGroupId) {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) return dataProvider.getTabModelForTabGroupId(tabGroupId);
        TabModel tabModel = getCurrentTabModelChecked();
        return tabModel.containsTabGroup(tabGroupId) ? tabModel : null;
    }

    /**
     * Returns the TabModel that holds what the card {@code model} shows: the tab group's TabModel
     * for a group header card, else the tab's. Returns null if none holds it.
     */
    @Nullable TabModel getTabModelForCard(PropertyModel model) {
        if (TabProperties.isTabGroupHeader(model)) {
            TabGroupId tabGroupHeaderId =
                    assumeNonNull(model.get(TabProperties.TAB_GROUP_HEADER_ID));
            return getTabModelForTabGroupId(tabGroupHeaderId);
        }
        return getTabModelForTabId(TabProperties.getTabId(model));
    }

    /**
     * Returns the tabs in the tab group with {@code tabGroupId}, or an empty list if there are
     * none. Looks in every TabModel the {@link TabListDataProvider} observes, or in the current
     * TabModel without a provider.
     */
    List<Tab> getTabsInGroup(TabGroupId tabGroupId) {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) return dataProvider.getTabsInGroup(tabGroupId);
        return getCurrentTabModelChecked().getTabsInGroup(tabGroupId);
    }

    /**
     * Returns how many tabs are in the tab group with {@code tabGroupId}, or 0 if there are none.
     * Looks in every TabModel the {@link TabListDataProvider} observes, or in the current TabModel
     * without a provider.
     */
    int getTabCountForGroup(TabGroupId tabGroupId) {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) return dataProvider.getTabCountForGroup(tabGroupId);
        return getCurrentTabModelChecked().getTabCountForGroup(tabGroupId);
    }

    /**
     * Returns the color of the tab group with {@code tabGroupId}, or {@link TabGroupColorId#GREY}
     * if there is none. Looks in every TabModel the {@link TabListDataProvider} observes, or in the
     * current TabModel without a provider.
     */
    @TabGroupColorId
    int getTabGroupColor(TabGroupId tabGroupId) {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) return dataProvider.getTabGroupColor(tabGroupId);
        return getCurrentTabModelChecked().getTabGroupColorWithFallback(tabGroupId);
    }

    /**
     * Returns the title the user set for the tab group with {@code tabGroupId}, or {@link
     * TabGroupTitleUtils#UNSET_TAB_GROUP_TITLE} if there is none. Looks in every TabModel the
     * {@link TabListDataProvider} observes, or in the current TabModel without a provider.
     */
    private String getTabGroupTitle(TabGroupId tabGroupId) {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) return dataProvider.getTabGroupTitle(tabGroupId);
        return getCurrentTabModelChecked().getTabGroupTitle(tabGroupId);
    }

    /**
     * Returns the title to show for the tab group with {@code tabGroupId}: the title the user set,
     * or a default based on how many of its tabs aren't closing.
     */
    private String getDisplayableTabGroupTitle(Context context, TabGroupId tabGroupId) {
        return TabGroupTitleUtils.getDisplayableTitle(
                context, getTabGroupTitle(tabGroupId), () -> getTabsInGroup(tabGroupId));
    }

    /**
     * @param onLongPressTabItemEventListener to handle long press events on tabs.
     */
    public void setOnLongPressTabItemEventListener(
            @Nullable OnLongPressTabItemEventListener onLongPressTabItemEventListener) {
        mOnLongPressTabItemEventListener = onLongPressTabItemEventListener;
        mTabGridItemTouchHelperCallback.setOnLongPressTabItemEventListener(
                onLongPressTabItemEventListener);
    }

    @Nullable
    public OnLongPressTabItemEventListener getOnLongPressTabItemEventListenerForTesting() {
        return mOnLongPressTabItemEventListener;
    }

    /**
     * @param listener the handler for dropping tabs on top of an archival message card.
     */
    public void setOnDropOnArchivalMessageCardEventListener(
            @Nullable OnDropOnArchivalMessageCardEventListener listener) {
        mTabGridItemTouchHelperCallback.setOnDropOnArchivalMessageCardEventListener(listener);
    }

    @Initializer
    void setRecyclerViewItemAnimationToggle(
            RecyclerViewItemAnimationToggle recyclerViewItemAnimationToggle) {
        mRecyclerViewItemAnimationToggle = recyclerViewItemAnimationToggle;
    }

    /**
     * @param size The default size to use for any new Tab cards.
     */
    void setDefaultGridCardSize(Size size) {
        mDefaultGridCardSize = size;
    }

    /** Returns the default size to use for any tab cards. */
    @Nullable Size getDefaultGridCardSize() {
        return mDefaultGridCardSize;
    }

    void setLastSelectedTabListModelIndex(int index) {
        mLastSelectedTabListModelIndex = index;
    }

    void selectTab(int oldIndex, int newIndex) {
        if (mModelList.isValidIndex(oldIndex)) {
            PropertyModel oldModel = mModelList.get(oldIndex).model;
            int lastId = oldModel.get(TAB_ID);
            oldModel.set(TabProperties.IS_SELECTED, false);
            if (mTabListConfig.requiresThumbnailUpdateOnDeselect && mTrackingTabs) {
                updateThumbnailFetcher(oldModel, lastId);
            }
        }

        if (mModelList.isValidIndex(newIndex)) {
            PropertyModel newModel = mModelList.get(newIndex).model;
            int newId = newModel.get(TAB_ID);
            newModel.set(TabProperties.IS_SELECTED, true);
            if (mTrackingTabs) {
                updateThumbnailFetcher(newModel, newId);
            }
        }
    }

    @Initializer
    public void initWithNative(Profile originalProfile) {
        assert !originalProfile.isOffTheRecord() : "Expecting a non-incognito profile.";
        mOriginalProfile = originalProfile;
        mTabListFaviconProvider.initWithNative(originalProfile);

        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) {
            dataProvider.addObserver(mTabListDataObserver);
        } else {
            mCurrentTabModelSupplier.addSyncObserverAndCallIfNonNull(mOnTabModelChanged);
        }

        mTabGroupSyncService = TabGroupSyncServiceFactory.getForProfile(originalProfile);
        if (mTabGroupSyncService != null) {
            mDataSharingService = DataSharingServiceFactory.getForProfile(originalProfile);
        }
        mCollaborationService = CollaborationServiceFactory.getForProfile(originalProfile);

        // Right now we need to update layout only if there is a price welcome message card in tab
        // switcher.
        if (mTabListConfig.supportsMessageCards
                && mTabActionState != TabActionState.SELECTABLE
                && PriceTrackingFeatures.isPriceAnnotationsEnabled(originalProfile)) {
            mListObserver =
                    new ListObserver<>() {
                        @Override
                        public void onItemRangeInserted(
                                ListObservable source, int index, int count) {
                            updateLayout();
                        }

                        @Override
                        public void onItemRangeRemoved(
                                ListObservable source, int index, int count) {
                            updateLayout();
                        }

                        @Override
                        public void onItemRangeChanged(
                                ListObservable<Void> source,
                                int index,
                                int count,
                                @Nullable Void payload) {
                            updateLayout();
                        }

                        @Override
                        public void onItemMoved(ListObservable source, int curIndex, int newIndex) {
                            updateLayout();
                        }
                    };
            mModelList.addObserver(mListObserver);
        }
    }

    private void recordUndoCloseMetrics(int tabId) {
        int fromIndex = mTabClosedFrom.indexOfKey(tabId);
        if (fromIndex < 0) return;

        @TabClosedFrom int from = mTabClosedFrom.valueAt(fromIndex);
        switch (from) {
            case TabClosedFrom.TAB_STRIP:
                RecordUserAction.record("TabStrip.UndoCloseTab");
                break;
            case TabClosedFrom.GRID_TAB_SWITCHER:
                RecordUserAction.record("GridTabSwitch.UndoCloseTab");
                break;
            case TabClosedFrom.GRID_TAB_SWITCHER_GROUP:
                RecordUserAction.record("GridTabSwitcher.UndoCloseTabGroup");
                break;
            case TabClosedFrom.VERTICAL_TABS:
                RecordUserAction.record("Android.VerticalTabs.UndoCloseTab");
                break;
            case TabClosedFrom.VERTICAL_TABS_GROUP:
                RecordUserAction.record("Android.VerticalTabs.UndoCloseTabGroup");
                break;
            default:
                assert false : "tabClosureUndone for tab that closed from an unknown UI";
        }
        mTabClosedFrom.removeAt(fromIndex);
    }

    private void onTabClosedFrom(int tabId, @TabComponentId int componentId) {
        @TabClosedFrom int from;
        if (componentId == TabComponentId.TAB_STRIP) {
            from = TabClosedFrom.TAB_STRIP;
        } else if (componentId == TabComponentId.GRID_TAB_SWITCHER) {
            from = TabClosedFrom.GRID_TAB_SWITCHER;
        } else if (componentId == TabComponentId.VERTICAL_TABS) {
            from = TabClosedFrom.VERTICAL_TABS;
        } else {
            Log.w(TAG, "Attempting to close tab from Unknown UI: %s", componentId);
            return;
        }
        mTabClosedFrom.put(tabId, from);
    }

    private void onGroupClosedFrom(int tabId) {
        @TabClosedFrom int from;
        if (mComponentId == TabComponentId.GRID_TAB_SWITCHER) {
            from = TabClosedFrom.GRID_TAB_SWITCHER_GROUP;
        } else if (mComponentId == TabComponentId.VERTICAL_TABS) {
            from = TabClosedFrom.VERTICAL_TABS_GROUP;
        } else {
            Log.w(TAG, "Attempting to close tab group from Unknown UI: %s", mComponentId);
            return;
        }
        mTabClosedFrom.put(tabId, from);
    }

    // TODO(crbug.com/517544602): Delete this helper when removing the feature flag.
    private List<Integer> getRelatedTabIds(int id) {
        TabModel tabModel = mCurrentTabModelSupplier.get();
        if (tabModel == null) return Collections.emptyList();

        List<Tab> relatedTabs = tabModel.getRelatedTabList(id);
        List<@TabId Integer> tabIds = new ArrayList<>(relatedTabs.size());
        for (Tab tab : relatedTabs) {
            tabIds.add(tab.getId());
        }
        return tabIds;
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    private boolean areTabsUnchanged(@Nullable List<Tab> tabs) {
        int tabsCount = 0;
        for (int i = 0; i < mModelList.size(); i++) {
            if (TabProperties.isTabOrTabGroup(mModelList.get(i).model)) {
                tabsCount += 1;
            }
        }
        if (tabs == null) {
            return tabsCount == 0;
        }
        if (tabs.size() != tabsCount) return false;
        int tabsIndex = 0;
        for (int i = 0; i < mModelList.size(); i++) {
            PropertyModel model = mModelList.get(i).model;
            if (!TabProperties.isTabOrTabGroup(model)) continue;

            Tab tab = tabs.get(tabsIndex++);
            // Reset the list if group membership or card type changed so a TAB_GROUP card is not
            // updated in place for an ungrouped tab and left unfindable by tab ID.
            TabGroupId tabGroupId = mTabListConfig.supportsTabGroups ? tab.getTabGroupId() : null;
            TabGroupId modelGroupId = mModelList.getTabGroupIdForIndex(i);
            if (!Objects.equals(tabGroupId, modelGroupId)) return false;
            if (tabGroupId == null && model.get(CARD_TYPE) != ModelType.TAB) return false;

            if (TabProperties.getTabId(model) != tab.getId()
                    && !mTabListLayoutDelegate.areTabsInSameGroup(model, tab)) {
                return false;
            }
        }
        return true;
    }

    /**
     * Initialize the component with a list of tabs to show in a grid.
     *
     * @param tabs The list of tabs to be shown.
     * @param tabGroupSyncIds The list of syncIds tied to {@link SavedTabGroup}s to be shown.
     * @param quickMode Whether to skip capturing the selected live tab for the thumbnail.
     */
    public void resetWithListOfTabs(
            @Nullable List<Tab> tabs, @Nullable List<String> tabGroupSyncIds, boolean quickMode) {
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        mTrackingTabs = tabs != null;
        if (tabs == null) removeTabObservers();

        if (dataProvider != null) {
            assert tabGroupSyncIds == null
                    : "Saved tab group sync IDs are not yet supported with TabListDataProvider.";
            if (tabs == null) {
                mPendingQuickMode = false;
                dataProvider.stop();
                clearProviderTabCards();
                return;
            }
            recordPriceAnnotationsEnabledMetrics();
            mPendingQuickMode = quickMode;
            dataProvider.requestDataReset();
            return;
        }

        TabModel tabModel = mCurrentTabModelSupplier.get();
        if (tabs == null) removeTabModelObservers(tabModel);

        mInBatchReset = true;
        mTrackPricesOnTabsEnabledForBatch = null;

        // TODO(crbug.com/562590772): Remove this legacy TabModel-backed path once all surfaces use
        // TabListDataProvider. Saved tab groups (tabGroupSyncIds) move with archived tabs.
        if (tabs != null) {
            assert tabModel != null;
            addObservers(tabModel, tabs);
            recordPriceAnnotationsEnabledMetrics();
        }
        // Only update tabs in place if there are no saved tab groups to be shown.
        if (tabGroupSyncIds == null && areTabsUnchanged(tabs)) {
            if (tabs == null) {
                mInBatchReset = false;
                mTrackPricesOnTabsEnabledForBatch = null;
                return;
            }

            int tabsIndex = 0;
            for (int i = 0; i < mModelList.size() && tabsIndex < tabs.size(); i++) {
                PropertyModel model = mModelList.get(i).model;
                if (!TabProperties.isTabOrTabGroup(model)) continue;

                Tab tab = tabs.get(tabsIndex++);
                // Update the id instead of reset the tab list when the tab group's selected tab id
                // changed.
                boolean updateId = model.get(TAB_ID) != tab.getId();
                updateTab(model, i, tab, updateId, quickMode);
            }
            mLastSelectedTabListModelIndex = TabList.INVALID_TAB_INDEX;
            mInBatchReset = false;
            mTrackPricesOnTabsEnabledForBatch = null;
            return;
        }

        assert !mSuppressUpdateLayout;
        mSuppressUpdateLayout = true;

        mModelList.clear();
        mTabListLayoutDelegate.reset();
        mLastSelectedTabListModelIndex = TabList.INVALID_TAB_INDEX;

        if (tabs == null && tabGroupSyncIds == null) {
            mSuppressUpdateLayout = false;
            mInBatchReset = false;
            mTrackPricesOnTabsEnabledForBatch = null;
            return;
        }

        if (tabs != null) {
            assumeNonNull(tabModel); // Asserted above already.
            int insertionIndex = 0;
            for (Tab tab : tabs) {
                // This item represents a tab group in the list if the tab belongs to a group and
                // the switcher layout is configured to represent the tab as a group header.
                addTabCardToModel(tab, insertionIndex);

                // Flatten nested child tabs immediately below the group header if the group is
                // expanded.
                PropertyModel model = mModelList.get(insertionIndex).model;
                if (TabProperties.isTabGroupHeader(model)
                        && !TabProperties.isTabGroupCollapsed(model)) {
                    TabGroupId tabGroupId = tab.getTabGroupId();
                    assumeNonNull(tabGroupId);
                    insertionIndex += insertChildTabs(tabGroupId, insertionIndex);
                }
                insertionIndex++;
            }
        }

        // The current design has tab groups types inserted at the start of the model list.
        assumeNonNull(mTabGroupSyncService);
        if (tabGroupSyncIds != null) {
            for (int i = 0; i < tabGroupSyncIds.size(); i++) {
                SavedTabGroup savedTabGroup = mTabGroupSyncService.getGroup(tabGroupSyncIds.get(i));
                assumeNonNull(savedTabGroup);
                addSavedTabGroupInfoToModel(savedTabGroup, i);
            }
        }

        mInBatchReset = false;
        mTrackPricesOnTabsEnabledForBatch = null;
        mSuppressUpdateLayout = false;
        updateLayout();
    }

    /**
     * Toggles the collapsed/expanded state of a tab group inside the TabModel that holds it.
     *
     * @param tabGroupId The ID of the tab group.
     */
    public void toggleTabGroupExpansion(TabGroupId tabGroupId) {
        TabModel tabModel = getTabModelForTabGroupId(tabGroupId);
        if (tabModel == null) return;
        // The header card is updated in the same callback as the TabModel, on both paths.
        int headerIndex = mModelList.indexFromTabGroupId(tabGroupId);
        if (headerIndex == TabModel.INVALID_TAB_INDEX) return;

        boolean isCollapsed = TabProperties.isTabGroupCollapsed(mModelList.get(headerIndex).model);
        boolean newCollapsedState = !isCollapsed;

        tabModel.setTabGroupCollapsed(tabGroupId, newCollapsedState, /* animate= */ false);

        if (mComponentId == TabComponentId.VERTICAL_TABS) {
            RecordHistogram.recordBooleanHistogram(
                    "Android.VerticalTabs.TabGroupCollapsed", newCollapsedState);
        }
    }

    /** Prepares the tab list for hiding by detaching observers before the exit animation. */
    void prepareHiding() {
        if (!mTrackingTabs) return;
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) {
            mPendingQuickMode = false;
            dataProvider.stop();
        } else {
            removeTabModelObservers(mCurrentTabModelSupplier.get());
        }
        removeTabObservers();
        mTrackingTabs = false;
    }

    void postHiding() {
        prepareHiding();
        mTabGridItemTouchHelperCallback.clearCardState();
    }

    /**
     * @see TabSwitcherMediator.ResetHandler#softCleanup
     */
    void softCleanup() {
        assert !mTrackingTabs;
        for (int i = 0; i < mModelList.size(); i++) {
            PropertyModel model = mModelList.get(i).model;
            if (TabProperties.isTabOrTabGroup(model)) {
                updateThumbnailFetcher(model, Tab.INVALID_TAB_ID);
                model.set(TabProperties.FAVICON_FETCHER, null);
            }
        }
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    void updateTab(int index, Tab tab, boolean isUpdatingId, boolean quickMode) {
        if (!mModelList.isValidIndex(index)) return;

        updateTab(mModelList.get(index).model, index, tab, isUpdatingId, quickMode);
    }

    void updateTab(
            PropertyModel model, int index, Tab tab, boolean isUpdatingId, boolean quickMode) {
        if (isUpdatingId) {
            model.set(TabProperties.TAB_ID, tab.getId());
        } else {
            // Group Header's TAB_ID is not required to match the active child's ID.
            assert TabProperties.isTabGroupHeader(model)
                    || TabProperties.getTabId(model) == tab.getId();
        }

        TabGroupId tabGroupId = tab.getTabGroupId();
        @TabGroupColorId int tabGroupColorId = TabGroupColorId.GREY;
        // Only resolve group color if the tab is in a tab group and the list shows groups.
        // Otherwise updateTabGroupProperties clears group properties.
        if (tabGroupId != null && mTabListConfig.supportsTabGroups) {
            tabGroupColorId = getTabGroupColor(tabGroupId);
        }

        updateTabGroupProperties(model, tabGroupId, tabGroupColorId);
        model.set(TabProperties.SHOULD_SHOW_PRICE_DROP_TOOLTIP, false);
        model.set(
                TabProperties.TITLE,
                getLatestTitleForTabOrGroup(tab, model, /* useDefault= */ true));
        model.set(TabProperties.IS_PINNED, tab.getIsPinned());
        @TabAlert int alertState = mTabListLayoutDelegate.getAlertState(tab, model);
        model.set(TabProperties.ALERT_STATE, alertState);

        bindTabActionStateProperties(model.get(TabProperties.TAB_ACTION_STATE), tab, model);

        setupPersistedTabDataFetcherForTab(tab, model);

        updateFaviconForTab(model, tab, null, null);

        updateActorUiState(model, tab);
        model.set(TabProperties.IS_IN_FOREGROUND, isTabInForeground(tab, model));
        updateSplitPropertiesForTab(tab, model);

        boolean forceUpdate = model.get(TabProperties.IS_SELECTED) && !quickMode;
        boolean forceUpdateLastSelected =
                mTabListConfig.requiresThumbnailUpdateOnDeselect
                        && index == mLastSelectedTabListModelIndex
                        && !quickMode;
        // TODO(crbug.com/40273706): Fetching thumbnail for group is expensive, we should consider
        // to improve it.
        if (mThumbnailProvider != null
                && mTrackingTabs
                && (model.get(THUMBNAIL_FETCHER) == null
                        || forceUpdate
                        || isUpdatingId
                        || forceUpdateLastSelected
                        || tabGroupId != null)) {
            updateThumbnailFetcher(model, tab.getId());
        }
    }

    void updateActorUiState(PropertyModel model, Tab tab) {
        if (TabProperties.isTabGroupHeader(model) || tab.isIncognito()) {
            if (model.get(TabProperties.ACTOR_UI_STATE) != null) {
                model.set(TabProperties.ACTOR_UI_STATE, null);
            }
            return;
        }
        UiTabState nextState = null;
        if (!tab.isNativePage()) {
            ActorUiTabController controller = ActorUiTabController.from(tab);
            UiTabState state = controller == null ? null : controller.getUiTabState();
            if (TabListViewBinderUtils.isActorActive(state)) {
                nextState = state;
            }
        }
        @ActorVisualStateFlag int nextVisualState = getActorVisualStateKey(nextState);
        mActorVisualStates.put(tab.getId(), nextVisualState);
        UiTabState prevState = model.get(TabProperties.ACTOR_UI_STATE);
        if (getActorVisualStateKey(prevState) == nextVisualState) {
            return;
        }
        model.set(TabProperties.ACTOR_UI_STATE, nextState);
    }

    private static @ActorVisualStateFlag int getActorVisualStateKey(@Nullable UiTabState state) {
        if (!TabListViewBinderUtils.isActorActive(state)) {
            return ActorVisualStateFlag.NONE;
        }
        @ActorVisualStateFlag int key = ActorVisualStateFlag.ACTIVE;
        if (TabListViewBinderUtils.isActorGlowVisible(state)) {
            key |= ActorVisualStateFlag.GLOW_VISIBLE;
        }
        if (state != null && state.isPaused) {
            key |= ActorVisualStateFlag.PAUSED;
        }
        if (state != null && state.tabIndicator != TabIndicatorStatus.NONE) {
            key |= ActorVisualStateFlag.INDICATOR_VISIBLE;
        }
        return key;
    }

    /** Returns whether {@code tab} is in a tab group, whichever TabModel holds it. */
    boolean isTabInTabGroup(Tab tab) {
        return tab.getTabGroupId() != null;
    }

    /** Returns the callback that hosts the logic for swipe and drag related actions. */
    ItemTouchHelper2.SimpleCallback getItemTouchHelperCallback(
            final float swipeToDismissThreshold,
            final float mergeThreshold,
            final float ungroupThreshold) {
        assert supportsReorder();
        mTabGridItemTouchHelperCallback.setupCallback(
                swipeToDismissThreshold, mergeThreshold, ungroupThreshold);
        return mTabGridItemTouchHelperCallback;
    }

    void registerOrientationListener(GridLayoutManager manager) {
        mComponentCallbacks =
                new ComponentCallbacks() {
                    @Override
                    public void onConfigurationChanged(Configuration newConfig) {
                        updateSpanCount(manager, newConfig.screenWidthDp);
                        if (mTabListConfig.supportsMessageCards
                                && mTabActionState != TabActionState.SELECTABLE) {
                            updateLayout();
                        }
                    }

                    @Override
                    public void onLowMemory() {}
                };
        mActivity.registerComponentCallbacks(mComponentCallbacks);
        mGridLayoutManager = manager;
    }

    /**
     * Update the grid layout span count and span size lookup base on orientation.
     *
     * @param manager The {@link GridLayoutManager} used to update the span count.
     * @param screenWidthDp The screnWidth based on which we update the span count.
     * @return whether the span count changed.
     */
    boolean updateSpanCount(GridLayoutManager manager, int screenWidthDp) {
        final int oldSpanCount = manager.getSpanCount();
        final int newSpanCount = getSpanCount(screenWidthDp);
        manager.setSpanCount(newSpanCount);
        manager.setSpanSizeLookup(
                new GridLayoutManager.SpanSizeLookup() {
                    @Override
                    public int getSpanSize(int position) {
                        return getSpanCountForItem(manager, position);
                    }
                });
        mCurrentSpanCount = newSpanCount;
        return oldSpanCount != newSpanCount;
    }

    int getCurrentSpanCount() {
        return mCurrentSpanCount;
    }

    /**
     * Span count is computed based on screen width for tablets and orientation for phones. When in
     * multi-window mode on phone, the span count is fixed to 2 to keep tab card size reasonable.
     */
    @VisibleForTesting
    int getSpanCount(int screenWidthDp) {
        if (DeviceInfo.isXr()) {
            // The layout span count is restricted to medium on XR immersive devices to display
            // larger tab thumbnails, despite the large screen width.
            return TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_MEDIUM;
        }
        if (DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity)) {
            return screenWidthDp < TabListCoordinator.MAX_SCREEN_WIDTH_COMPACT_DP
                    ? TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_COMPACT
                    : screenWidthDp < TabListCoordinator.MAX_SCREEN_WIDTH_MEDIUM_DP
                            ? TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_MEDIUM
                            : TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_LARGE;
        }
        return screenWidthDp < TabListCoordinator.MAX_SCREEN_WIDTH_COMPACT_DP
                ? TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_COMPACT
                : TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_MEDIUM;
    }

    private boolean shouldExposeAccessibilitySelectedState() {
        return mComponentId == TabComponentId.GRID_TAB_SWITCHER
                || mComponentId == TabComponentId.TAB_GRID_DIALOG_IN_SWITCHER
                || mComponentId == TabComponentId.TAB_GRID_DIALOG_FROM_STRIP;
    }

    /**
     * Sets up the {@link View.AccessibilityDelegate} for tab list accessibility actions.
     *
     * @param helper The {@link TabGridAccessibilityHelper} used to setup accessibility support.
     */
    @Initializer
    public void setupAccessibilityDelegate(TabGridAccessibilityHelper helper) {
        mTabListLayoutDelegate.setAccessibilityHelper(helper);
        mAccessibilityDelegate =
                new View.AccessibilityDelegate() {
                    @Override
                    public void onInitializeAccessibilityNodeInfo(
                            View host, AccessibilityNodeInfo info) {
                        super.onInitializeAccessibilityNodeInfo(host, info);
                        Context context = host.getContext();
                        PropertyModel model = getModelForView(host);

                        // 1. Layout-specific accessibility info and reorder actions.
                        mTabListLayoutDelegate.populateAccessibilityNodeInfo(host, info, model);

                        // Expose the active tab/group selection state in grid tab surfaces without
                        // interfering with the tab list editor's checked state.
                        if (shouldExposeAccessibilitySelectedState()
                                && model != null
                                && TabProperties.isTabOrTabGroup(model)
                                && model.get(TabProperties.TAB_ACTION_STATE)
                                        == TabActionState.CLOSABLE) {
                            info.setSelected(model.get(TabProperties.IS_SELECTED));
                        }

                        // 2. Context menu actions.
                        info.addAction(AccessibilityAction.ACTION_LONG_CLICK);
                        if (context != null
                                && model != null
                                && TabProperties.isTabGroupHeader(model)) {
                            String groupTitle = model.get(TabProperties.TITLE);
                            if (TextUtils.isEmpty(groupTitle)) {
                                TabGroupId groupId =
                                        assumeNonNull(model.get(TabProperties.TAB_GROUP_HEADER_ID));
                                groupTitle = getDisplayableTabGroupTitle(context, groupId);
                            }
                            info.addAction(
                                    new AccessibilityAction(
                                            R.id.tab_context_menu,
                                            context.getString(
                                                    R.string.tab_group_menu_accessibility_text,
                                                    groupTitle)));
                        }
                    }

                    @Override
                    public boolean performAccessibilityAction(
                            View host, int action, @Nullable Bundle args) {
                        PropertyModel model = getModelForView(host);
                        if (mTabListLayoutDelegate.performAccessibilityAction(
                                host, action, args, model)) {
                            return true;
                        }

                        if (action == R.id.tab_context_menu
                                || action == AccessibilityAction.ACTION_LONG_CLICK.getId()
                                || action == AccessibilityAction.ACTION_CONTEXT_CLICK.getId()) {
                            if (mOnLongPressTabItemEventListener != null) {
                                int tabId =
                                        model != null
                                                ? TabProperties.getTabId(model)
                                                : Tab.INVALID_TAB_ID;
                                mOnLongPressTabItemEventListener.onLongPressEvent(tabId, host);
                                return true;
                            }
                        }

                        return super.performAccessibilityAction(host, action, args);
                    }
                };
    }

    private @Nullable PropertyModel getModelForView(View host) {
        if (host.getParent() instanceof RecyclerView rv) {
            RecyclerView.ViewHolder vh = rv.getChildViewHolder(host);
            if (vh instanceof SimpleRecyclerViewAdapter.ViewHolder simpleVh) {
                return simpleVh.model;
            } else {
                int pos = rv.getChildAdapterPosition(host);
                if (mModelList.isValidIndex(pos)) {
                    return mModelList.get(pos).model;
                }
            }
        }
        return null;
    }

    /** Destroy any members that needs clean up. */
    public void destroy() {
        if (mListObserver != null) {
            mModelList.removeObserver(mListObserver);
        }
        removeTabObservers();
        TabListDataProvider dataProvider = mTabListConfig.dataProvider;
        if (dataProvider != null) {
            dataProvider.removeObserver(mTabListDataObserver);
        } else {
            removeTabModelObservers(mCurrentTabModelSupplier.get());
            mCurrentTabModelSupplier.removeObserver(mOnTabModelChanged);
        }

        if (mComponentCallbacks != null) {
            mActivity.unregisterComponentCallbacks(mComponentCallbacks);
        }

        if (mRailCollapseStateSupplier != null && mRailCollapseStateObserver != null) {
            mRailCollapseStateSupplier.removeObserver(mRailCollapseStateObserver);
        }

        if (mTabUnderlineManager != null) {
            mTabUnderlineManager.removeObserver(mTabUnderlineObserver);
        }

        mTabClosedFrom.clear();
        mObserverManager.destroy();
    }

    void setTabActionState(@TabActionState int tabActionState) {
        if (mTabActionState == tabActionState) return;
        mTabActionState = tabActionState;
        assumeNonNull(getTabSelectionDelegate()).clearSelection();

        for (int i = 0; i < mModelList.size(); i++) {
            ListItem item = mModelList.get(i);
            if (item.type != UiType.TAB && item.type != UiType.TAB_GROUP) continue;
            // Unbind the current TabActionState properties.
            PropertyModel model = item.model;
            unbindTabActionStateProperties(model);

            model.set(TabProperties.TAB_ACTION_STATE, mTabActionState);
            if (item.type == UiType.TAB) {
                Tab tab = getTabForIndex(i);
                if (tab == null) continue;
                bindTabActionStateProperties(tabActionState, tab, model);
            } else if (item.type == UiType.TAB_GROUP) {
                if (model.get(CARD_TYPE) == ModelType.ARCHIVED_TAB_GROUP) {
                    assumeNonNull(mTabGroupSyncService);
                    SavedTabGroup savedTabGroup =
                            mTabGroupSyncService.getGroup(
                                    model.get(TabProperties.TAB_GROUP_SYNC_ID));
                    if (savedTabGroup != null) {
                        bindTabGroupActionStateProperties(savedTabGroup, model);
                    }
                }
            } else {
                assert false : "Unexpected itemId type.";
            }
        }
    }

    private void unbindTabActionStateProperties(PropertyModel model) {
        model.set(TabProperties.IS_SELECTED, false);
        for (WritableObjectPropertyKey<?> propertyKey :
                TabProperties.TAB_ACTION_STATE_OBJECT_KEYS) {
            model.set(propertyKey, null);
        }
    }

    private @Nullable TabActionButtonData getTabActionButtonData(
            Tab tab, PropertyModel model, @TabActionState int tabActionState) {
        if (tabActionState == TabActionState.SELECTABLE) {
            return new TabActionButtonData(
                    TabActionButtonType.SELECT, mSelectableTabOnClickListener);
        }
        if (TabProperties.isTabGroupHeader(model)) {
            TabGroupId tabGroupId = assumeNonNull(model.get(TabProperties.TAB_GROUP_HEADER_ID));
            if (mTabListItemOnClickListenerProvider != null) {
                return mTabListItemOnClickListenerProvider.getTabGroupActionButtonData(
                        tab, model, () -> getTabGroupOverflowMenuClickListener(tabGroupId));
            }
            return new TabActionButtonData(
                    TabActionButtonType.OVERFLOW, getTabGroupOverflowMenuClickListener(tabGroupId));
        }

        if (tab.getIsPinned()) {
            return new TabActionButtonData(TabActionButtonType.PIN, /* tabActionListener= */ null);
        }

        return new TabActionButtonData(TabActionButtonType.CLOSE, mTabClosedListener);
    }

    private TabActionListener getTabGroupOverflowMenuClickListener(TabGroupId tabGroupId) {
        if (mTabListGroupMenuCoordinator == null) {
            boolean isOffTheRecord = isOffTheRecord();
            TabGroupSyncService tabGroupSyncService = isOffTheRecord ? null : mTabGroupSyncService;
            assert mCollaborationService != null;
            CollaborationService collaborationService =
                    isOffTheRecord
                            ? CollaborationServiceFactory.getForProfile(assumeNonNull(getProfile()))
                            : mCollaborationService;
            mTabListGroupMenuCoordinator =
                    new TabListGroupMenuCoordinator(
                            mOnTabGroupMenuItemClickedCallback,
                            this::isIncognitoBranded,
                            this::isOffTheRecord,
                            tabGroupSyncService,
                            collaborationService,
                            mActivity);
        }
        return mTabListGroupMenuCoordinator.getTabGroupActionListener(tabGroupId);
    }

    private @Nullable TabActionListener getTabClickListener(
            PropertyModel model, @TabActionState int tabActionState) {
        if (tabActionState == TabActionState.SELECTABLE) {
            return mSelectableTabOnClickListener;
        } else {
            if (TabProperties.isTabGroupHeader(model)
                    && mTabListItemOnClickListenerProvider != null) {
                return mTabListItemOnClickListenerProvider.onTabGroupClicked(
                        assumeNonNull(model.get(TabProperties.TAB_GROUP_HEADER_ID)));
            } else {
                return mTabSelectedListener;
            }
        }
    }

    /** Returns the coordinator that manages the overflow menu for tab group cards in the GTS. */
    public @Nullable TabListGroupMenuCoordinator getTabListGroupMenuCoordinator() {
        return mTabListGroupMenuCoordinator;
    }

    private @Nullable TabActionListener getTabLongClickListener(
            @TabActionState int tabActionState) {
        return tabActionState == TabActionState.SELECTABLE ? mSelectableTabOnClickListener : null;
    }

    private @Nullable TabActionListener getTabContextClickListener(
            @TabActionState int tabActionState) {
        if (!mTabListConfig.supportsTabContextClick) {
            return null;
        }
        return tabActionState != TabActionState.SELECTABLE
                ? mContextClickTabItemEventListener
                : null;
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @TabActionState
    int getTabActionState() {
        return mTabActionState;
    }

    @TabComponentId
    int getComponentId() {
        return mComponentId;
    }

    void bindTabActionStateProperties(
            @TabActionState int tabActionState, Tab tab, PropertyModel model) {
        model.set(TabProperties.IS_SELECTED, isTabSelected(tab, model, tabActionState));

        model.set(
                TabProperties.TAB_ACTION_BUTTON_DATA,
                getTabActionButtonData(tab, model, tabActionState));
        model.set(TabProperties.TAB_CLICK_LISTENER, getTabClickListener(model, tabActionState));
        model.set(TabProperties.TAB_LONG_CLICK_LISTENER, getTabLongClickListener(tabActionState));
        model.set(
                TabProperties.TAB_CONTEXT_CLICK_LISTENER,
                getTabContextClickListener(tabActionState));
        model.set(TabProperties.TAB_HOVER_LISTENER, mTabListConfig.tabHoverListener);

        updateDescriptionString(model);
        updateActionButtonDescriptionString(tab, model);
    }

    private void updateSplitPropertiesForTab(@Nullable Tab tab, PropertyModel model) {
        // Clear split keys for group headers, non-split tabs, or tabs removed from a split
        // (including closing tabs already detached from their TabModel, where tab is null).
        SplitTabData splitData = getSplitTabData(tab, model);
        int indexInSplit = tab != null && splitData != null ? splitData.tabs.indexOf(tab) : -1;
        if (splitData == null || splitData.tabs.size() != 2 || indexInSplit == -1) {
            applySplitProperties(
                    model, /* splitId= */ null, SplitViewPosition.NONE, /* partnerModel= */ null);
            return;
        }

        // Resolve this pane's position and look up its partner card if already in mModelList.
        // In GROUPED layout, getModelFromTabId() can transiently return a group card while a
        // split is mid-merge or mid-ungroup, so treat group headers as no partner.
        @SplitViewPosition
        int position = indexInSplit == 0 ? SplitViewPosition.START : SplitViewPosition.END;
        PropertyModel partnerModel =
                getModelFromTabId(splitData.tabs.get(1 - indexInSplit).getId());
        if (partnerModel != null && TabProperties.isTabGroupHeader(partnerModel)) {
            partnerModel = null;
        }

        // Only the START card holds SPLIT_PARTNER_MODEL (used by the unified split card binder).
        applySplitProperties(
                model,
                splitData.splitId,
                position,
                position == SplitViewPosition.START ? partnerModel : null);

        // During initial list population, START is inserted before END exists in mModelList; once
        // END arrives, back-fill START's SPLIT_PARTNER_MODEL so the pair is linked.
        if (position == SplitViewPosition.END && partnerModel != null) {
            partnerModel.set(TabProperties.SPLIT_PARTNER_MODEL, model);
        }
    }

    private @Nullable SplitTabData getSplitTabData(@Nullable Tab tab, PropertyModel model) {
        if (tab == null || TabProperties.isTabGroupHeader(model)) return null;
        SplitTabId splitId = tab.getSplitTabId();
        if (splitId == null) return null;
        TabModel tabModel = getTabModelForTabId(tab.getId());
        return tabModel != null ? tabModel.getSplitTabData(splitId) : null;
    }

    private void applySplitProperties(
            PropertyModel model,
            @Nullable SplitTabId splitId,
            @SplitViewPosition int position,
            @Nullable PropertyModel partnerModel) {
        @SplitViewPosition int oldPosition = model.get(TabProperties.SPLIT_POSITION);
        model.set(TabProperties.SPLIT_TAB_ID, splitId);
        model.set(TabProperties.SPLIT_POSITION, position);
        model.set(TabProperties.SPLIT_PARTNER_MODEL, partnerModel);

        if (mTabListLayoutDelegate.shouldRefreshRowOnSplitPositionChange()
                && oldPosition != position) {
            int index = mModelList.indexFromModel(model);
            if (index != TabModel.INVALID_TAB_INDEX) {
                mModelList.update(index, mModelList.get(index));
            }
        }
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    private void onLegacySplitTabUpdated(List<Tab> tabs) {
        for (Tab tab : tabs) {
            PropertyModel model = getModelFromTabId(tab.getId());
            if (model != null && !TabProperties.isTabGroupHeader(model)) {
                updateSplitPropertiesForTab(tab, model);
            }
        }
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    private void onLegacyForegroundTabsChanged(List<Tab> foregroundTabs) {
        if (!mTrackingTabs) return;
        for (int i = 0; i < mModelList.size(); i++) {
            PropertyModel model = mModelList.get(i).model;
            if (!model.containsKey(TabProperties.IS_IN_FOREGROUND)
                    || TabProperties.isTabGroupHeader(model)) {
                continue;
            }
            boolean isInForeground = containsTabId(foregroundTabs, model.get(TabProperties.TAB_ID));
            model.set(TabProperties.IS_IN_FOREGROUND, isInForeground);
        }
    }

    private void bindTabGroupActionStateProperties(
            SavedTabGroup savedTabGroup, PropertyModel model) {
        boolean isSelectableState = mTabActionState == TabActionState.SELECTABLE;

        TabActionButtonData tabActionButtonData =
                isSelectableState
                        ? new TabActionButtonData(
                                TabActionButtonType.SELECT, mSelectableTabOnClickListener)
                        : new TabActionButtonData(TabActionButtonType.CLOSE, mTabClosedListener);
        assumeNonNull(mTabListItemOnClickListenerProvider);
        TabActionListener tabClickListener =
                isSelectableState
                        ? mSelectableTabOnClickListener
                        : mTabListItemOnClickListenerProvider.onTabGroupClicked(
                                assumeNonNull(savedTabGroup.syncId));
        TabActionListener tabLongClickListener =
                isSelectableState ? mSelectableTabOnClickListener : null;

        model.set(TabProperties.TAB_ACTION_BUTTON_DATA, tabActionButtonData);
        model.set(TabProperties.TAB_CLICK_LISTENER, tabClickListener);
        model.set(TabProperties.TAB_LONG_CLICK_LISTENER, tabLongClickListener);

        if (mTabActionState != TabActionState.SELECTABLE) {
            updateTabGroupDescriptionString(savedTabGroup, model);
            updateTabGroupActionButtonDescriptionString(savedTabGroup, model);
        }
    }

    private void handleTabSelection(int tabId) {
        if (mTabListItemOnClickListenerProvider != null) {
            mTabListItemOnClickListenerProvider.onTabSelecting(tabId);
        } else {
            TabModelUtils.selectTabById(
                    getTabModelForTabId(tabId), tabId, TabSelectionType.FROM_USER);
        }
    }

    private boolean isTabSelected(
            Tab tab, PropertyModel model, @TabActionState int tabActionState) {
        if (tabActionState == TabActionState.SELECTABLE) {
            SelectionDelegate<TabListEditorItemSelectionId> selectionDelegate =
                    getTabSelectionDelegate();
            assert selectionDelegate != null : "Null selection delegate while in SELECTABLE state.";
            return selectionDelegate.isItemSelected(TabProperties.getSelectionId(model));
        } else {
            // Check if the tab group card should show as selected. The click listener provider
            // can override this behavior.
            if (TabProperties.isTabGroupHeader(model)) {
                TabGroupId tabGroupId = tab.getTabGroupId();
                if (tabGroupId != null) {
                    if (mTabListItemOnClickListenerProvider != null) {
                        @Nullable Boolean selectedOverride =
                                mTabListItemOnClickListenerProvider.isTabGroupSelected(tab, model);
                        if (selectedOverride != null) {
                            return selectedOverride;
                        }
                    }

                    // A tab group card is selected if the current tab belongs to this group.
                    Tab currentTab = getHighlightedTab();
                    return currentTab != null && tabGroupId.equals(currentTab.getTabGroupId());
                }
            }
            Tab currentTab = getHighlightedTab();
            return currentTab != null && currentTab.getId() == tab.getId();
        }
    }

    /**
     * Constructs and inserts the UI property model for a newly added tab at the specified index. If
     * the tab belongs to a tab group (in non-FLAT layouts), delegates to {@link
     * #addTabInfoToModelForGroup}; otherwise delegates to {@link #addTabInfoToModelForTab} as an
     * individual tab card.
     *
     * @param tab The {@link Tab} to add to the model list.
     * @param index The UI index in {@link #mModelList} where the card should be inserted.
     */
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    void addTabCardToModel(Tab tab, int index) {
        boolean isTabGroup = isTabInTabGroup(tab) && mTabListConfig.supportsTabGroups;
        if (isTabGroup) {
            TabGroupId tabGroupId = tab.getTabGroupId();
            assumeNonNull(tabGroupId);
            addTabInfoToModelForGroup(
                    tab, tabGroupId, index, mTabListLayoutDelegate.isGroupCollapsed(tabGroupId));
        } else {
            addTabInfoToModelForTab(tab, index);
        }
    }

    private PropertyModel addTabInfoToModel(
            Tab tab,
            int index,
            @CardProperties.ModelType int cardType,
            @Nullable TabGroupId tabGroupHeaderId) {
        PropertyModel tabInfo =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(TabProperties.TAB_ACTION_STATE, mTabActionState)
                        .with(TabProperties.TAB_ID, tab.getId())
                        .with(TabProperties.TAB_GROUP_HEADER_ID, tabGroupHeaderId)
                        .with(TabProperties.IS_INCOGNITO, tab.isIncognito())
                        .with(TabProperties.FAVICON_FETCHER, null)
                        .with(TabProperties.FAVICON_FETCHED, false)
                        .with(TabProperties.IS_SELECTED, false)
                        .with(CARD_ALPHA, 1f)
                        .with(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.CARD_RESTORE)
                        .with(TabProperties.TAB_SELECTION_DELEGATE, getTabSelectionDelegate())
                        .with(TabProperties.ACCESSIBILITY_DELEGATE, mAccessibilityDelegate)
                        .with(CARD_TYPE, cardType)
                        .with(TabProperties.VISIBILITY, View.VISIBLE)
                        .with(TabProperties.ACTOR_UI_STATE, null)
                        .with(TabProperties.IS_GLIC_ACTIVE, false)
                        .with(TabProperties.IS_PINNED, tab.getIsPinned())
                        .with(TabProperties.ALERT_STATE, TabAlert.NONE)
                        .with(TabProperties.SHOW_THUMBNAIL_SPINNER, false)
                        .build();

        updateActorUiState(tabInfo, tab);
        tabInfo.set(TabProperties.IS_IN_FOREGROUND, isTabInForeground(tab, tabInfo));
        updateSplitPropertiesForTab(tab, tabInfo);

        if (mRailCollapseStateSupplier != null) {
            tabInfo.set(TabProperties.RAIL_COLLAPSE_STATE, mRailCollapseStateSupplier.get());
        }

        @UiType int tabUiType = mTabListConfig.tabUiType;
        if (index >= mModelList.size()) {
            mModelList.add(new ListItem(tabUiType, tabInfo));
        } else {
            mModelList.add(index, new ListItem(tabUiType, tabInfo));
        }

        if (mThumbnailProvider != null && mDefaultGridCardSize != null) {
            tabInfo.set(TabProperties.GRID_CARD_SIZE, mDefaultGridCardSize);
        }

        return tabInfo;
    }

    /**
     * Builds and inserts a {@link PropertyModel} for an individual tab card at the given UI index,
     * binding metadata fetchers (favicon, thumbnail, persisted tab data) and applying
     * layout-specific child properties.
     *
     * @param tab The {@link Tab} to represent in the model list.
     * @param index The target UI index where the tab card model will be inserted.
     */
    void addTabInfoToModelForTab(Tab tab, int index) {
        assert index != TabModel.INVALID_TAB_INDEX;

        PropertyModel tabInfo =
                addTabInfoToModel(tab, index, ModelType.TAB, /* tabGroupHeaderId= */ null);

        mTabListLayoutDelegate.setupGroupPropertiesForChildTab(tab, tabInfo);
        tabInfo.set(
                TabProperties.TITLE,
                getLatestTitleForTabOrGroup(tab, tabInfo, /* useDefault= */ false));
        @TabAlert int alertState = mTabListLayoutDelegate.getAlertStateForTab(tab);
        tabInfo.set(TabProperties.ALERT_STATE, alertState);
        tabInfo.set(TabProperties.SHOULD_SHOW_PRICE_DROP_TOOLTIP, false);
        tabInfo.set(TabProperties.USE_SHRINK_CLOSE_ANIMATION, false);
        tabInfo.set(
                TabProperties.QUICK_DELETE_ANIMATION_STATUS,
                QuickDeleteAnimationStatus.TAB_RESTORE);
        if (!mTabListFaviconProvider.isInitialized()) {
            tabInfo.set(
                    TabProperties.FAVICON_FETCHER,
                    mTabListFaviconProvider.getDefaultFaviconFetcher(tab.isIncognito()));
        }
        tabInfo.set(TabProperties.IS_LOADING, false);

        setupPersistedTabDataFetcherForTab(tab, tabInfo);

        updateFaviconForTab(tabInfo, tab, null, null);

        bindTabActionStateProperties(mTabActionState, tab, tabInfo);

        if (mTrackingTabs) {
            updateThumbnailFetcher(tabInfo, tab.getId());
        }
    }

    /**
     * Builds and inserts a {@link PropertyModel} for a tab group card or header at the given UI
     * index. Configures group properties including color, title fallback, collapsed state, and
     * delegates selection state to {@link #bindTabActionStateProperties}.
     *
     * @param tab A {@link Tab} in the group.
     * @param tabGroupId The {@link TabGroupId} identifying the tab group.
     * @param index The target UI index where the group card or header will be inserted.
     * @param isCollapsed Whether the group is collapsed.
     */
    void addTabInfoToModelForGroup(Tab tab, TabGroupId tabGroupId, int index, boolean isCollapsed) {
        assert index != TabModel.INVALID_TAB_INDEX;
        @TabGroupColorId int colorId = getTabGroupColor(tabGroupId);

        int cardType = mTabListLayoutDelegate.getGroupCardType();
        PropertyModel groupInfo = addTabInfoToModel(tab, index, cardType, tabGroupId);

        // Group Header Specific properties
        // TODO(crbug.com/517544602): Consolidate group header property initialization after
        // flipping the feature flag to eliminate redundant writes across addTabInfoToModel,
        // updateTabGroupProperties, and this method.
        groupInfo.set(TabProperties.TAB_GROUP_ID, null);
        updateTabGroupProperties(groupInfo, tabGroupId, colorId);
        groupInfo.set(
                TabProperties.TITLE,
                getLatestTitleForTabOrGroup(tab, groupInfo, /* useDefault= */ true));
        groupInfo.set(TabProperties.IS_COLLAPSED, isCollapsed);
        groupInfo.set(TabProperties.FAVICON_FETCHER, null);
        @TabAlert int alertState = mTabListLayoutDelegate.getAlertStateForGroupHeader(tabGroupId);
        groupInfo.set(TabProperties.ALERT_STATE, alertState);

        bindTabActionStateProperties(mTabActionState, tab, groupInfo);

        if (mTrackingTabs) {
            updateThumbnailFetcher(groupInfo, tab.getId());
        }
    }

    private void addSavedTabGroupInfoToModel(SavedTabGroup savedTabGroup, int index) {
        assert savedTabGroup != null;
        String title =
                TextUtils.isEmpty(savedTabGroup.title)
                        ? TabGroupTitleUtils.getDefaultTitle(
                                mActivity, savedTabGroup.savedTabs.size())
                        : savedTabGroup.title;

        int cardType =
                savedTabGroup.archivalTimeMs != null
                        ? ModelType.ARCHIVED_TAB_GROUP
                        : ModelType.TAB_GROUP;
        PropertyModel tabGroupInfo =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GROUP_GRID)
                        .with(TabProperties.TAB_ACTION_STATE, mTabActionState)
                        .with(TabProperties.TAB_GROUP_SYNC_ID, savedTabGroup.syncId)
                        .with(TabProperties.TITLE, title)
                        .with(TabProperties.IS_INCOGNITO, false)
                        .with(TabProperties.FAVICON_FETCHER, null)
                        .with(TabProperties.IS_SELECTED, false)
                        .with(CARD_ALPHA, 1f)
                        .with(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.CARD_RESTORE)
                        .with(TabProperties.TAB_SELECTION_DELEGATE, getTabSelectionDelegate())
                        .with(TabProperties.ACCESSIBILITY_DELEGATE, mAccessibilityDelegate)
                        .with(CARD_TYPE, cardType)
                        .with(
                                TabProperties.QUICK_DELETE_ANIMATION_STATUS,
                                QuickDeleteAnimationStatus.TAB_RESTORE)
                        .with(TabProperties.VISIBILITY, View.VISIBLE)
                        .with(TabProperties.USE_SHRINK_CLOSE_ANIMATION, false)
                        .with(TabProperties.ALERT_STATE, TabAlert.NONE)
                        .build();

        bindTabGroupActionStateProperties(savedTabGroup, tabGroupInfo);

        mModelList.add(index, new ListItem(UiType.TAB_GROUP, tabGroupInfo));

        String syncId = savedTabGroup.syncId;
        assumeNonNull(syncId);
        updateTabGroupColorViewProvider(
                EitherGroupId.createSyncId(syncId), tabGroupInfo, savedTabGroup.color);
        assumeNonNull(mDefaultGridCardSize);
        tabGroupInfo.set(TabProperties.GRID_CARD_SIZE, mDefaultGridCardSize);

        updateThumbnailFetcherForSavedTabGroup(tabGroupInfo, savedTabGroup);
    }

    /**
     * Inserts the child tabs of a group into the list model.
     *
     * @param tabGroupId The ID of the tab group.
     * @param headerIndex The index of the group header card.
     * @return The number of child tabs added to the list.
     */
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    int insertChildTabs(TabGroupId tabGroupId, int headerIndex) {
        TabModel tabModel = getCurrentTabModelChecked();
        List<Tab> children = tabModel.getTabsInGroup(tabGroupId);
        for (int i = 0; i < children.size(); i++) {
            Tab childTab = children.get(i);
            int childIndex = headerIndex + 1 + i;
            addTabInfoToModelForTab(childTab, childIndex);
        }
        return children.size();
    }

    /**
     * Updates the accessibility content description string resolver for the given tab or group
     * card.
     *
     * @param model The {@link PropertyModel} representing the tab or group card.
     */
    void updateDescriptionString(PropertyModel model) {
        if (!mTabListConfig.supportsTabGroups || mTabActionState == TabActionState.SELECTABLE) {
            return;
        }
        TextResolver contentDescriptionResolver =
                (context) -> {
                    TabGroupId tabGroupId = model.get(TabProperties.TAB_GROUP_HEADER_ID);
                    if (tabGroupId == null) {
                        if (mComponentId == TabComponentId.ARCHIVED_TABS_DIALOG) {
                            Tab currentTab = getTabById(model.get(TAB_ID));
                            if (currentTab == null) return "";
                            return context.getString(
                                    R.string.accessibility_restore_tab,
                                    getTabTitleOrUrl(currentTab));
                        }
                        return "";
                    }
                    int numTabsInGroup = getTabCountForGroup(tabGroupId);
                    if (numTabsInGroup == 0) return "";
                    String title = getTabGroupTitle(tabGroupId);
                    Resources res = context.getResources();
                    @TabGroupColorId int colorId = getTabGroupColor(tabGroupId);
                    @StringRes
                    int colorDescRes =
                            TabGroupColorPickerUtils
                                    .getTabGroupColorPickerItemColorAccessibilityString(colorId);
                    String colorDesc = res.getString(colorDescRes);
                    String description;
                    if (!TabProperties.isTabGroupCollapsed(model)) {
                        description =
                                TextUtils.isEmpty(title)
                                        ? res.getQuantityString(
                                                R.plurals.accessibility_dialog_back_button,
                                                numTabsInGroup,
                                                numTabsInGroup)
                                        : res.getQuantityString(
                                                R.plurals
                                                        .accessibility_dialog_back_button_with_group_name,
                                                numTabsInGroup,
                                                title,
                                                numTabsInGroup);
                    } else if (TabUiUtils.isDataSharingFunctionalityEnabled()
                            && hasCollaboration(tabGroupId)) {
                        TabCardLabelData tabCardLabelData =
                                model.get(TabProperties.TAB_CARD_LABEL_DATA);
                        CharSequence tabCardLabelDesc = "";
                        if (tabCardLabelData != null) {
                            tabCardLabelDesc =
                                    tabCardLabelData.resolveContentDescriptionWithTextFallback(
                                            context);
                        }
                        if (TextUtils.isEmpty(tabCardLabelDesc)) {
                            description =
                                    TextUtils.isEmpty(title)
                                            ? res.getQuantityString(
                                                    R.plurals
                                                            .accessibility_expand_shared_tab_group_with_color,
                                                    numTabsInGroup,
                                                    numTabsInGroup,
                                                    colorDesc)
                                            : res.getQuantityString(
                                                    R.plurals
                                                            .accessibility_expand_shared_tab_group_with_group_name_with_color,
                                                    numTabsInGroup,
                                                    title,
                                                    numTabsInGroup,
                                                    colorDesc);
                        } else {
                            description =
                                    TextUtils.isEmpty(title)
                                            ? res.getQuantityString(
                                                    R.plurals
                                                            .accessibility_expand_shared_tab_group_with_color_with_card_label,
                                                    numTabsInGroup,
                                                    numTabsInGroup,
                                                    colorDesc,
                                                    tabCardLabelDesc)
                                            : res.getQuantityString(
                                                    R.plurals
                                                            .accessibility_expand_shared_tab_group_with_group_name_with_color_with_card_label,
                                                    numTabsInGroup,
                                                    title,
                                                    numTabsInGroup,
                                                    colorDesc,
                                                    tabCardLabelDesc);
                        }
                    } else {
                        description =
                                TextUtils.isEmpty(title)
                                        ? res.getQuantityString(
                                                R.plurals.accessibility_expand_tab_group_with_color,
                                                numTabsInGroup,
                                                numTabsInGroup,
                                                colorDesc)
                                        : res.getQuantityString(
                                                R.plurals
                                                        .accessibility_expand_tab_group_with_group_name_with_color,
                                                numTabsInGroup,
                                                title,
                                                numTabsInGroup,
                                                colorDesc);
                    }
                    String alertStateString = getAlertStateAccessibilityString(model, res);
                    if (!TextUtils.isEmpty(alertStateString)) {
                        description += " " + alertStateString;
                    }
                    return description;
                };
        model.set(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER, contentDescriptionResolver);
    }

    private void updateTabGroupDescriptionString(SavedTabGroup savedTabGroup, PropertyModel model) {
        TextResolver contentDescriptionResolver =
                (context) -> {
                    Resources res = context.getResources();
                    @StringRes
                    int colorDescRes =
                            TabGroupColorPickerUtils
                                    .getTabGroupColorPickerItemColorAccessibilityString(
                                            savedTabGroup.color);
                    String colorDesc = res.getString(colorDescRes);
                    int numTabsInGroup = savedTabGroup.savedTabs.size();
                    // The default string to return for now with TabGroup card type and
                    // archivalTimeMs not null, indicating an archived tab group.
                    return TextUtils.isEmpty(savedTabGroup.title)
                            ? res.getQuantityString(
                                    R.plurals.accessibility_restore_tab_group_with_color,
                                    numTabsInGroup,
                                    numTabsInGroup,
                                    colorDesc)
                            : res.getQuantityString(
                                    R.plurals
                                            .accessibility_restore_tab_group_with_group_name_with_color,
                                    numTabsInGroup,
                                    savedTabGroup.title,
                                    numTabsInGroup,
                                    colorDesc);
                };
        model.set(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER, contentDescriptionResolver);
    }

    /**
     * Updates the action button description text resolver for the given tab or group card.
     *
     * @param tab The {@link Tab} associated with the card.
     * @param model The {@link PropertyModel} representing the tab or group card.
     */
    void updateActionButtonDescriptionString(Tab tab, PropertyModel model) {
        if (mTabActionState == TabActionState.SELECTABLE) return;

        TabGroupId tabGroupId = model.get(TabProperties.TAB_GROUP_HEADER_ID);
        if (tabGroupId != null) {
            model.set(
                    TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER,
                    getActionButtonDescriptionTextResolver(tabGroupId));
            return;
        }

        TextResolver descriptionTextResolver =
                (Context context) ->
                        context.getString(
                                R.string.accessibility_tabstrip_btn_close_tab,
                                getTabTitleOrUrl(tab));
        model.set(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER, descriptionTextResolver);
    }

    private void updateTabGroupActionButtonDescriptionString(
            SavedTabGroup savedTabGroup, PropertyModel model) {
        TextResolver descriptionTextResolver =
                (context) -> {
                    Resources res = context.getResources();
                    @StringRes
                    int colorDescRes =
                            TabGroupColorPickerUtils
                                    .getTabGroupColorPickerItemColorAccessibilityString(
                                            savedTabGroup.color);
                    String colorDesc = res.getString(colorDescRes);
                    int numTabsInGroup = savedTabGroup.savedTabs.size();
                    // The default string to return for now with TabGroup card type and
                    // archivalTimeMs not null, indicating an archived tab group.
                    return TextUtils.isEmpty(savedTabGroup.title)
                            ? res.getQuantityString(
                                    R.plurals.accessibility_close_tab_group_button_with_color,
                                    numTabsInGroup,
                                    numTabsInGroup,
                                    colorDesc)
                            : res.getQuantityString(
                                    R.plurals
                                            .accessibility_close_tab_group_button_with_group_name_with_color,
                                    numTabsInGroup,
                                    savedTabGroup.title,
                                    numTabsInGroup,
                                    colorDesc);
                };
        model.set(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER, descriptionTextResolver);
    }

    @Nullable
    private SelectionDelegate<TabListEditorItemSelectionId> getTabSelectionDelegate() {
        return mSelectionDelegateProvider == null
                ? null
                : mSelectionDelegateProvider.getSelectionDelegate();
    }

    private int getCurrentSelectionCount() {
        var selectionDelegate = getTabSelectionDelegate();
        return selectionDelegate == null ? 0 : selectionDelegate.getSelectedItems().size();
    }

    private String getTabTitleOrUrl(Tab tab) {
        String title = tab.getTitle();
        if (TextUtils.isEmpty(title)) {
            WebContents webContents = tab.getWebContents();
            if (webContents != null
                    && !webContents.isDestroyed()
                    && webContents.getNavigationController().isInitialNavigation()) {
                return "";
            }
            String url = tab.getUrl().getSpec();
            return TextUtils.isEmpty(url) ? "" : url;
        }
        return title;
    }

    /**
     * Returns the latest title for the given tab or its tab group. If the tab is in a group (and
     * the layout supports groups), this returns the title of the tab group. If the tab is a single
     * tab and its title is empty, returns an empty string while the tab's {@link WebContents} is on
     * its initial navigation, or falls back to the tab's URL otherwise.
     *
     * @param tab The tab to get the title for.
     * @param model The {@link PropertyModel} associated with the tab or tab group. If null, group
     *     status is determined from the tab and layout type.
     * @param useDefault Whether to use a default displayable title (e.g. "2 tabs") if the group
     *     title is empty.
     * @return The latest title for the tab or its group, the URL fallback, or an empty string.
     */
    @VisibleForTesting
    String getLatestTitleForTabOrGroup(Tab tab, @Nullable PropertyModel model, boolean useDefault) {
        boolean isTabGroup;
        if (model == null) {
            isTabGroup = mTabListConfig.supportsTabGroups && isTabInTabGroup(tab);
        } else {
            isTabGroup = TabProperties.isTabGroupHeader(model);
        }

        if (isTabGroup) {
            TabGroupId tabGroupId = tab.getTabGroupId();
            assumeNonNull(tabGroupId);
            if (useDefault) {
                return getDisplayableTabGroupTitle(mActivity, tabGroupId);
            } else {
                return getTabGroupTitle(tabGroupId);
            }
        }

        return getTabTitleOrUrl(tab);
    }

    private void setupPersistedTabDataFetcherForTab(Tab tab, PropertyModel model) {
        if (mTabListConfig.supportsMessageCards && !tab.isIncognito()) {
            if (isTrackPricesOnTabsEnabled() && !isTabInTabGroup(tab)) {
                model.set(
                        TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER,
                        new ShoppingPersistedTabDataFetcher(
                                tab, mPriceWelcomeMessageControllerSupplier));
            } else {
                model.set(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER, null);
            }
        } else {
            model.set(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER, null);
        }
    }

    private boolean isTrackPricesOnTabsEnabled() {
        assert mOriginalProfile != null;
        if (mTrackPricesOnTabsEnabledForBatch != null) {
            return mTrackPricesOnTabsEnabledForBatch;
        }
        boolean enabled = PriceTrackingUtilities.isTrackPricesOnTabsEnabled(mOriginalProfile);
        if (mInBatchReset) {
            mTrackPricesOnTabsEnabledForBatch = enabled;
        }
        return enabled;
    }

    void updateFaviconForTab(
            PropertyModel model, Tab tab, @Nullable Bitmap icon, @Nullable GURL iconUrl) {
        if (TabProperties.isTabGroupHeader(model)) {
            model.set(TabProperties.FAVICON_FETCHER, null);
            return;
        }
        if (!mTabListFaviconProvider.isInitialized()) {
            return;
        }

        // If there is an available icon, we fetch favicon synchronously; otherwise asynchronously.
        if (icon != null && iconUrl != null) {
            model.set(
                    TabProperties.FAVICON_FETCHER,
                    mTabListFaviconProvider.getFaviconFromBitmapFetcher(icon, iconUrl));
            return;
        }

        TabFaviconFetcher fetcher = mTabListFaviconProvider.getFaviconForTabFetcher(tab);
        model.set(TabProperties.FAVICON_FETCHER, fetcher);
    }

    /**
     * Returns the default favicon fetcher for the given incognito state.
     *
     * @param isIncognito Whether the tab is incognito.
     * @return The default {@link TabFaviconFetcher}.
     */
    TabFaviconFetcher getDefaultFaviconFetcher(boolean isIncognito) {
        return mTabListFaviconProvider.getDefaultFaviconFetcher(isIncognito);
    }

    /**
     * Inserts a special {@link ListItem} at given index of the current {@link TabListModel}.
     *
     * @param index The index of the {@link ListItem} to be inserted, or TabList.INVALID_TAB_INDEX
     *     to ignore.
     * @param uiType The view type the model will bind to.
     * @param model The model that will be bound to a view.
     */
    void addSpecialItemToModel(int index, @UiType int uiType, PropertyModel model) {
        if (index < 0 || index > mModelList.size()) {
            return;
        }
        mModelList.add(index, new ListItem(uiType, model));
    }

    /**
     * Removes a special {@link ListItem} that has the given {@code uiType} and/or its {@link
     * PropertyModel} has the given {@code itemIdentifier} from the current {@link TabListModel}.
     *
     * @param uiType The uiType to match.
     * @param itemIdentifier The itemIdentifier to match. This can be obsoleted if the {@link
     *     ListItem} does not need additional identifier.
     */
    void removeSpecialItemFromModelList(@UiType int uiType, @MessageType int itemIdentifier) {
        int index = TabModel.INVALID_TAB_INDEX;
        if (isMessageCard(uiType)) {
            if (itemIdentifier == MessageType.ALL) {
                while (mModelList.lastIndexForMessageItem() != TabModel.INVALID_TAB_INDEX) {
                    index = mModelList.lastIndexForMessageItem();
                    mModelList.removeAt(index);
                }
                return;
            }
            index = mModelList.lastIndexForMessageItemFromType(itemIdentifier);
        }

        if (index == TabModel.INVALID_TAB_INDEX) return;

        assert validateItemAt(index, uiType, itemIdentifier);
        mModelList.removeAt(index);
    }

    /**
     * Removes a {@link ListItem} that has the given {@code uiType} and the {@link PropertyModel}
     * has the given {@link TabListEditorItemSelectionId}.
     *
     * @param uiType The uiType to match.
     * @param itemId The itemId to match.
     */
    void removeListItemFromModelList(@UiType int uiType, TabListEditorItemSelectionId itemId) {
        int index = TabModel.INVALID_TAB_INDEX;
        if (uiType == UiType.TAB_GROUP && itemId.isTabGroupSyncId()) {
            String syncId = itemId.getTabGroupSyncId();
            assumeNonNull(syncId);
            index = mModelList.indexFromArchivedTabGroupSyncId(syncId);
        }

        if (index == TabModel.INVALID_TAB_INDEX) return;
        mModelList.removeAt(index);
    }

    /**
     * Retrieves the span count in the GridLayoutManager for the item at a given index.
     *
     * @param manager The GridLayoutManager the span count is retrieved from.
     * @param index The index of the item in the model list.
     */
    int getSpanCountForItem(GridLayoutManager manager, int index) {
        @UiType int itemType = mModelList.get(index).type;

        if (isMessageCard(itemType)) {
            return manager.getSpanCount();
        }
        return 1;
    }

    private boolean validateItemAt(int index, @UiType int uiType, @MessageType int itemIdentifier) {
        PropertyModel model = mModelList.get(index).model;
        return isMessageCard(uiType)
                && mModelList.get(index).type == uiType
                && model.containsKeyEqualTo(MESSAGE_TYPE, itemIdentifier);
    }

    /**
     * The PriceWelcomeMessage should be in view when user enters the tab switcher, so we put it
     * exactly below the currently selected tab.
     *
     * @return Where the PriceWelcomeMessage should be inserted in the {@link TabListModel} when
     *     user enters the tab switcher, or TabList.INVALID_TAB_INDEX if message cards are not
     *     supported.
     */
    int getPriceWelcomeMessageInsertionIndex() {
        if (!mTabListConfig.supportsMessageCards) {
            return TabList.INVALID_TAB_INDEX;
        }
        assert mGridLayoutManager != null;
        int spanCount = mGridLayoutManager.getSpanCount();
        int indexAfterLastTab = mModelList.getTabIndexBefore(mModelList.size()) + 1;
        Tab highlightedTab = getHighlightedTab();
        if (highlightedTab == null) return indexAfterLastTab;
        int selectedTabIndex = mTabListLayoutDelegate.getUiIndexForTab(highlightedTab.getId());
        if (selectedTabIndex == TabModel.INVALID_TAB_INDEX) {
            return indexAfterLastTab;
        }
        int indexBelowSelectedTab = (selectedTabIndex / spanCount + 1) * spanCount;
        return Math.min(indexBelowSelectedTab, indexAfterLastTab);
    }

    /**
     * Update the layout of tab switcher to make it compact. Because now we have messages within the
     * tabs like PriceMessage and these messages take up the entire row, some operations like
     * closing a tab above the message card will leave a blank grid, so we need to update the
     * layout.
     */
    @VisibleForTesting
    void updateLayout() {
        if (mSuppressUpdateLayout) {
            return;
        }
        // Right now we need to update layout only if there is a price welcome message card in tab
        // switcher.
        if (!mTabListConfig.supportsMessageCards) {
            return;
        }
        if (mOriginalProfile == null
                || !PriceTrackingUtilities.isPriceWelcomeMessageCardEnabled(mOriginalProfile)
                || isOffTheRecord()) {
            return;
        }
        assert mGridLayoutManager != null;
        int spanCount = mGridLayoutManager.getSpanCount();
        GridLayoutManager.SpanSizeLookup spanSizeLookup = mGridLayoutManager.getSpanSizeLookup();
        int spanSizeSumForCurrentRow = 0;
        int index = 0;
        for (; index < mModelList.size(); index++) {
            spanSizeSumForCurrentRow += spanSizeLookup.getSpanSize(index);
            if (spanSizeSumForCurrentRow == spanCount) {
                // This row is compact, we clear and recount the spanSize for next row.
                spanSizeSumForCurrentRow = 0;
            } else if (spanSizeSumForCurrentRow > spanCount) {
                // Find a blank grid and break.
                if (isLargeMessageCard(mModelList.get(index).type)) break;
                spanSizeSumForCurrentRow = 0;
            }
        }
        if (spanSizeSumForCurrentRow <= spanCount) return;
        int blankSize = spanCount - (spanSizeSumForCurrentRow - spanSizeLookup.getSpanSize(index));
        for (int i = index + 1; i < mModelList.size(); i++) {
            if (spanSizeLookup.getSpanSize(i) > blankSize) continue;
            mModelList.move(i, index);
            // We should return after one move because once item moved, updateLayout() will be
            // called again.
            return;
        }
    }

    @VisibleForTesting
    void recordPriceAnnotationsEnabledMetrics() {
        if (!mTabListConfig.supportsMessageCards
                || isOffTheRecord()
                || !mTabListConfig.supportsTabGroups
                || mOriginalProfile == null
                || !PriceTrackingFeatures.isPriceAnnotationsEligible(mOriginalProfile)) {
            return;
        }
        PrefService prefs = UserPrefs.get(mOriginalProfile);
        if (System.currentTimeMillis()
                        - prefs.getLong(Pref.PRICE_TRACKING_ANNOTATIONS_ENABLED_METRICS_TIMESTAMP)
                >= PriceTrackingFeatures.getAnnotationsEnabledMetricsWindowDurationMilliSeconds()) {
            RecordHistogram.recordBooleanHistogram(
                    "Commerce.PriceDrop.AnnotationsEnabled", isTrackPricesOnTabsEnabled());
            prefs.setLong(
                    Pref.PRICE_TRACKING_ANNOTATIONS_ENABLED_METRICS_TIMESTAMP,
                    System.currentTimeMillis());
        }
    }

    /**
     * @param tabId the {@link Tab} to find the group index of.
     * @return the index for the tab group within {@link mModelList}
     */
    // TODO(crbug.com/517544602): Delete this legacy fallback method when removing the feature
    // flag.
    int getIndexForTabIdWithRelatedTabs(int tabId) {
        List<Integer> relatedTabIds = getRelatedTabIds(tabId);
        if (!relatedTabIds.isEmpty()) {
            for (int i = 0; i < mModelList.size(); i++) {
                PropertyModel model = mModelList.get(i).model;
                if (!TabProperties.isTabOrTabGroup(model)) continue;

                int modelTabId = model.get(TAB_ID);
                if (relatedTabIds.contains(modelTabId)) {
                    return i;
                }
            }
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    /**
     * Resolves the UI index in the model list of the card representing the given tab.
     *
     * @param tabId The ID of the tab to locate.
     * @return The UI index in the model list, or {@link TabModel#INVALID_TAB_INDEX} if not found.
     */
    int getIndexFromTabId(int tabId) {
        return mTabListLayoutDelegate.getIndexFromTabId(tabId);
    }

    /**
     * Resolves the UI index in the model list of the card representing the given tab group.
     *
     * @param tabGroupId The {@link TabGroupId} of the tab group to locate.
     * @return The UI index in the model list, or {@link TabModel#INVALID_TAB_INDEX} if not found.
     */
    int getIndexFromTabGroupId(TabGroupId tabGroupId) {
        int index = mModelList.indexFromTabGroupId(tabGroupId);
        if (index != TabModel.INVALID_TAB_INDEX) {
            return index;
        }
        // Fallback for legacy representative tab cards when CARD_TYPE is TAB.
        if (!TabUiFeatureUtilities.isAndroidTabUiRefactorEnabled()) {
            TabModel tabModel = mCurrentTabModelSupplier.get();
            if (tabModel == null) return TabModel.INVALID_TAB_INDEX;
            int tabId = TabGroupUtils.getFirstTabIdInGroup(tabModel, tabGroupId);
            if (tabId == Tab.INVALID_TAB_ID) return TabModel.INVALID_TAB_INDEX;
            return getIndexForTabIdWithRelatedTabs(tabId);
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    /**
     * Resolves the {@link PropertyModel} of the card representing the given tab.
     *
     * @param tabId The ID of the tab to locate.
     * @return The {@link PropertyModel} in the model list, or null if not found.
     */
    @Nullable PropertyModel getModelFromTabId(int tabId) {
        return mTabListLayoutDelegate.getModelFromTabId(tabId);
    }

    /** Provides the tab ID for the most recently swiped tab. */
    NonNullObservableSupplier<Integer> getRecentlySwipedTabSupplier() {
        return mTabGridItemTouchHelperCallback.getRecentlySwipedTabIdSupplier();
    }

    /**
     * If the specified tab is part of a tab group, returns the UI index of the corresponding group
     * header.
     *
     * @param tabId The ID of the tab to look up.
     * @return The UI index of the group header, or {@link TabModel#INVALID_TAB_INDEX} if not found.
     */
    public int getGroupHeaderIndexForTabId(int tabId) {
        Tab tab = getTabById(tabId);
        if (tab != null) {
            TabGroupId tabGroupId = tab.getTabGroupId();
            if (tabGroupId != null) {
                return mModelList.indexFromTabGroupId(tabGroupId);
            }
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    @Nullable Tab getTabForIndex(int index) {
        return getTabById(mModelList.get(index).model.get(TabProperties.TAB_ID));
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    private void onTabModelChanged(@Nullable TabModel newTabModel, @Nullable TabModel oldTabModel) {
        removeTabObservers();
        removeTabModelObservers(oldTabModel);

        // The observers will be bound to the newFilter's when the model is reset for with tabs for
        // that filter for the first time. Doing this on the first reset after changing models
        // makes sense as otherwise we will be observing updates when the mModelList contains tabs
        // for the oldFilter which can result in invalid updates.
    }

    /**
     * Attaches tab lifecycle, actor UI state, and underline management observers to the given tab
     * so that subsequent state changes synchronize to its UI model.
     *
     * @param tab The {@link Tab} to observe.
     */
    void addObserversForTab(Tab tab) {
        mObserverManager.addTabObserver(tab);

        if (!tab.isIncognito()) {
            ActorUiTabController controller = ActorUiTabController.from(tab);
            if (controller != null) {
                controller.addObserver(mActorObserver);

                if (!mInBatchReset) {
                    PropertyModel model = getModelFromTabId(tab.getId());
                    if (model != null) {
                        updateActorUiState(model, tab);
                    }
                }
            }
        }

        if (mTabUnderlineManager != null && !tab.isIncognito()) {
            mTabUnderlineManager.registerTab(tab);
        }
    }

    void removeObserversForTab(Tab tab) {
        mObserverManager.removeTabObserver(tab);

        mActorVisualStates.delete(tab.getId());
        ActorUiTabController controller = ActorUiTabController.from(tab);
        if (controller != null) controller.removeObserver(mActorObserver);

        if (mTabUnderlineManager != null) {
            mTabUnderlineManager.unregisterTab(tab.getId());
        }
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    private void addObservers(TabModel tabModel, List<Tab> tabs) {
        boolean supportsTabGroups = mTabListConfig.supportsTabGroups;
        for (Tab tab : tabs) {
            TabGroupId tabGroupId = tab.getTabGroupId();
            // When tab groups are supported, `tabs` only contains one entry per group.
            if (supportsTabGroups && tabGroupId != null) {
                for (Tab groupTab : tabModel.getTabsInGroup(tabGroupId)) {
                    addObserversForTab(groupTab);
                }
            } else {
                addObserversForTab(tab);
            }
        }

        tabModel.addObserver(mTabModelObserver);
        mObserverManager.addTabGroupObserver(tabModel);
        tabModel.getForegroundTabsSupplier().addSyncObserver(mForegroundTabsObserver);
    }

    /**
     * Removes the observers that {@link #addObserversForTab} added, from every observed tab. These
     * can come from TabModels other than the current one when a provider is set.
     */
    private void removeTabObservers() {
        // The observer manager returns a copy since removeObserversForTab() mutates the observed
        // set.
        for (Tab tab : mObserverManager.getObservedTabs()) {
            removeObserversForTab(tab);
        }
    }

    /** Removes the {@code tabModel} observers that {@link #addObservers} added. */
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    private void removeTabModelObservers(@Nullable TabModel tabModel) {
        if (tabModel == null) return;
        tabModel.removeObserver(mTabModelObserver);
        mObserverManager.removeTabGroupObserver(tabModel);
        tabModel.getForegroundTabsSupplier().removeObserver(mForegroundTabsObserver);
    }

    // TabListDataProvider consumer methods.

    /** Removes all tab and tab group cards, leaving non-tab items such as message cards. */
    private void clearProviderTabCards() {
        for (int i = mModelList.size() - 1; i >= 0; i--) {
            if (TabProperties.isTabOrTabGroup(mModelList.get(i).model)) {
                mModelList.removeAt(i);
            }
        }
        mLastSelectedTabListModelIndex = TabList.INVALID_TAB_INDEX;
    }

    /**
     * Rebuilds the tab and tab group cards from a full snapshot emitted by the {@link
     * TabListDataProvider}, preserving any non-tab items (e.g. message cards).
     *
     * @param items The snapshot of items to display, in display order.
     */
    private void onProviderDataReset(List<? extends TabListItem> items) {
        boolean quickMode = mPendingQuickMode;
        mPendingQuickMode = false;
        if (!mTrackingTabs) return;
        removeTabObservers();

        boolean itemsUnchanged = mModelList.matchesItems(items);
        if (!itemsUnchanged) {
            beginProviderUpdate();
            clearProviderTabCards();
            mTabListLayoutDelegate.reset();
        }

        mInBatchReset = true;
        mTrackPricesOnTabsEnabledForBatch = null;
        if (itemsUnchanged) {
            int itemsIndex = 0;
            for (int i = 0; i < mModelList.size(); i++) {
                PropertyModel model = mModelList.get(i).model;
                if (!TabProperties.isTabOrTabGroup(model)) continue;
                boolean applied =
                        addOrUpdateCardForItem(
                                items.get(itemsIndex), i, /* updateInPlace= */ true, quickMode);
                // The snapshot matched the cards and its items resolve through the same provider,
                // so every item resolves.
                assert applied;
                itemsIndex++;
            }
        } else {
            insertProviderItems(items, mModelList.tabRegionStart());
        }
        mInBatchReset = false;
        mTrackPricesOnTabsEnabledForBatch = null;

        if (itemsUnchanged) {
            mLastSelectedTabListModelIndex = TabList.INVALID_TAB_INDEX;
        } else {
            endProviderUpdate();
        }
    }

    /**
     * Inserts cards for items emitted by the {@link TabListDataProvider} and attaches per-tab
     * observers.
     *
     * @param items The items to insert, in display order.
     * @param after The item immediately preceding the insertion, or null to insert at the start of
     *     the tab region.
     */
    private void onProviderItemsInserted(
            List<? extends TabListItem> items, @Nullable TabListItem after) {
        if (!mTrackingTabs) return;

        int insertionIndex = mModelList.resolveInsertionIndex(after);
        if (insertionIndex == TabModel.INVALID_TAB_INDEX) return;

        beginProviderUpdate();
        insertProviderItems(items, insertionIndex);
        endProviderUpdate();
    }

    /**
     * Moves cards for items moved by the {@link TabListDataProvider}. Moved items keep their tabs,
     * so per-tab observers are unchanged.
     *
     * @param items The items that were moved, in display order.
     * @param after The item immediately preceding the moved items after the move, or null if they
     *     moved to the start of the tab region.
     */
    private void onProviderItemsMoved(
            List<? extends TabListItem> items, @Nullable TabListItem after) {
        if (!mTrackingTabs) return;

        beginProviderUpdate();
        // An expanded group arrives as one move: its header followed by its child tabs (see
        // GroupedTabListDataProvider#moveGroupItem). Place each card after the previous one so
        // the group stays contiguous.
        TabListItem anchor = after;
        for (TabListItem item : items) {
            int from = mModelList.indexFromItem(item);
            if (from == TabModel.INVALID_TAB_INDEX) continue;
            int to = mModelList.resolveInsertionIndex(anchor);
            if (to == TabModel.INVALID_TAB_INDEX) break;
            // The target index counts the moved card; moveItem removes it first.
            if (from < to) to--;
            mModelList.moveItem(from, to);
            anchor = item;
        }
        endProviderUpdate();
    }

    /**
     * Removes cards for items removed by the {@link TabListDataProvider} and detaches per-tab
     * observers, including for tabs already removed from the {@link TabModel}.
     *
     * @param items The items that were removed.
     */
    private void onProviderItemsRemoved(List<? extends TabListItem> items) {
        if (!mTrackingTabs) return;

        beginProviderUpdate();
        for (TabListItem item : items) {
            int index = mModelList.indexFromItem(item);
            if (index != TabModel.INVALID_TAB_INDEX) {
                mModelList.removeAt(index);
            }

            if (item instanceof TabItem tabItem) {
                Tab tab = mObserverManager.getObservedTabById(tabItem.getTabId());
                if (tab == null) continue;
                // A tab merged into a group is removed as a TabItem but is still shown by the
                // group card, so keep observing it.
                if (getTabById(tab.getId()) != null
                        && mTabListLayoutDelegate.isChildTabRepresentedByGroupCard(tab)) {
                    continue;
                }
                removeObserversForTab(tab);
            } else if (item instanceof TabGroupItem groupItem) {
                // The observer manager returns a copy since removeObserversForTab() mutates the
                // observed set.
                for (Tab tab : mObserverManager.getObservedTabsInGroup(groupItem.getTabGroupId())) {
                    removeObserversForTab(tab);
                }
            } else {
                assert false : "Unsupported TabListItem: " + item;
            }
        }
        endProviderUpdate();
    }

    /**
     * Applies an in-place property update for an item updated by the {@link TabListDataProvider}.
     * The card is not inserted, removed, or moved, so layout updates are not suppressed.
     *
     * @param item The item that was updated.
     * @param payload The {@link PayloadType} describing which aspect of the item changed.
     */
    private void onProviderItemUpdated(TabListItem item, @PayloadType int payload) {
        if (!mTrackingTabs) return;

        if (item instanceof TabGroupItem groupItem) {
            TabGroupId tabGroupId = groupItem.getTabGroupId();
            switch (payload) {
                case PayloadType.TITLE -> updateTabGroupTitle(tabGroupId);
                case PayloadType.COLOR ->
                        mTabListLayoutDelegate.didChangeTabGroupColor(
                                tabGroupId, getTabGroupColor(tabGroupId));
                case PayloadType.COLLAPSED ->
                        updateTabGroupCollapsed(tabGroupId, groupItem.isCollapsed());
                case PayloadType.TAB_GROUP_ORDER -> updateTabGroupThumbnail(tabGroupId);
                case PayloadType.GROUP_MEMBERSHIP -> updateTabGroupMembership(groupItem);
                case PayloadType.SELECTION -> updateSelection(groupItem);
                default -> {}
            }
            return;
        }
        if (item instanceof TabItem tabItem) {
            switch (payload) {
                case PayloadType.GROUP_MEMBERSHIP -> updateTabItemGroupMembership(tabItem);
                case PayloadType.SELECTION -> updateSelection(tabItem);
                case PayloadType.PIN_STATE -> updatePinState(tabItem);
                case PayloadType.MULTI_SELECTION -> updateMultiSelection(tabItem);
                case PayloadType.FOREGROUND -> updateForeground(tabItem);
                case PayloadType.SPLIT_STATE -> updateSplitState(tabItem);
                default -> {}
            }
        } else {
            assert false : "Unsupported TabListItem: " + item;
        }
    }

    /** Suppresses layout updates while applying a batch of provider changes to the model list. */
    private void beginProviderUpdate() {
        assert !mSuppressUpdateLayout;
        mSuppressUpdateLayout = true;
    }

    /**
     * Re-enables layout updates after a provider batch, updates the layout, and clears the cached
     * selected index since cards may have shifted.
     */
    private void endProviderUpdate() {
        mSuppressUpdateLayout = false;
        updateLayout();
        mLastSelectedTabListModelIndex = TabList.INVALID_TAB_INDEX;
    }

    /**
     * Inserts cards for {@code items} starting at {@code insertionIndex} and attaches per-tab
     * observers.
     */
    private void insertProviderItems(List<? extends TabListItem> items, int insertionIndex) {
        for (TabListItem item : items) {
            if (addOrUpdateCardForItem(
                    item, insertionIndex, /* updateInPlace= */ false, /* quickMode= */ false)) {
                insertionIndex++;
            }
        }
    }

    /**
     * Shows {@code item} as the card at {@code cardIndex} and starts observing its tabs.
     *
     * <p>If {@code updateInPlace} is true, refreshes the existing card at {@code cardIndex} with
     * the item's current tab data and keeps its model. Otherwise inserts a new card at {@code
     * cardIndex}. A tab group card is filled from the group's first tab.
     *
     * @param item The tab or tab group to show.
     * @param cardIndex The card to refresh, or where to insert the new card.
     * @param updateInPlace Whether to refresh the existing card instead of inserting one.
     * @param quickMode Whether to skip the forced thumbnail refresh of the selected and last
     *     selected cards. Only used when refreshing in place.
     * @return False if the item's tabs no longer exist, so no card was added or refreshed.
     */
    private boolean addOrUpdateCardForItem(
            TabListItem item, int cardIndex, boolean updateInPlace, boolean quickMode) {
        if (item instanceof TabItem tabItem) {
            Tab tab = getTabById(tabItem.getTabId());
            if (tab == null) return false;
            if (updateInPlace) {
                updateTabInPlace(cardIndex, tab, quickMode);
            } else {
                addTabInfoToModelForTab(tab, cardIndex);
            }
            addObserversForTab(tab);
            return true;
        } else if (item instanceof TabGroupItem groupItem) {
            TabGroupId tabGroupId = groupItem.getTabGroupId();
            List<Tab> groupTabs = getTabsInGroup(tabGroupId);
            if (groupTabs.isEmpty()) return false;
            Tab firstTab = groupTabs.get(0);
            boolean isCollapsed = groupItem.isCollapsed();
            if (updateInPlace) {
                mModelList.get(cardIndex).model.set(TabProperties.IS_COLLAPSED, isCollapsed);
                updateTabInPlace(cardIndex, firstTab, quickMode);
            } else {
                addTabInfoToModelForGroup(firstTab, tabGroupId, cardIndex, isCollapsed);
            }
            // Observe member tabs only when the group card stands in for them (GROUPED). NESTED
            // group headers don't show member tab state.
            if (mTabListLayoutDelegate.isChildTabRepresentedByGroupCard(firstTab)) {
                for (Tab groupTab : groupTabs) {
                    addObserversForTab(groupTab);
                }
            }
            return true;
        }
        assert false : "Unsupported TabListItem: " + item;
        return false;
    }

    /**
     * Updates the card at {@code index} in place for {@code tab}, updating the card's tab id if the
     * primary tab changed.
     */
    private void updateTabInPlace(int index, Tab tab, boolean quickMode) {
        PropertyModel model = mModelList.get(index).model;
        updateTab(model, index, tab, model.get(TAB_ID) != tab.getId(), quickMode);
    }

    // End TabListDataProvider consumer methods.

    /**
     * @param itemIdentifier The itemIdentifier to match.
     * @return whether a special {@link ListItem} with the given {@code itemIdentifier} for its
     *     {@link PropertyModel} exists in the current {@link TabListModel}.
     */
    boolean specialItemExistsInModel(@MessageType int itemIdentifier) {
        if (itemIdentifier == MessageType.ALL) {
            return mModelList.lastIndexForMessageItem() != TabModel.INVALID_TAB_INDEX;
        }
        return mModelList.lastIndexForMessageItemFromType(itemIdentifier)
                != TabModel.INVALID_TAB_INDEX;
    }

    /**
     * Prepare and run the Quick Delete animation on the tab list.
     *
     * @param onAnimationEnd Runnable that is invoked when the animation is completed.
     * @param tabs The tabs to fade with the animation. These tabs will get closed after the
     *     animation is complete.
     * @param recyclerView The {@link TabListRecyclerView} that is showing the tab list UI.
     */
    public void showQuickDeleteAnimation(
            Runnable onAnimationEnd, List<Tab> tabs, TabListRecyclerView recyclerView) {
        recyclerView.setBlockTouchInput(true);
        Drawable originalForeground = recyclerView.getForeground();

        // Prepare the tabs that will be hidden by the animation.
        TreeMap<Integer, List<PropertyModel>> bottomValuesToPropertyModels = new TreeMap<>();
        getOrderOfTabsForQuickDeleteAnimation(recyclerView, tabs, bottomValuesToPropertyModels);

        setQuickDeleteAnimationStatusForPropertyModels(
                CollectionUtil.flatten(bottomValuesToPropertyModels.values()),
                QuickDeleteAnimationStatus.TAB_PREPARE);

        // Create the gradient drawable and prepare the animator.
        int tabGridHeight = recyclerView.getHeight();
        int intersectionHeight =
                QuickDeleteAnimationGradientDrawable.getAnimationsIntersectionHeight(tabGridHeight);
        QuickDeleteAnimationGradientDrawable gradientDrawable =
                QuickDeleteAnimationGradientDrawable.createQuickDeleteWipeAnimationDrawable(
                        mActivity, tabGridHeight, isIncognitoBranded());

        ObjectAnimator wipeAnimation = gradientDrawable.createWipeAnimator(tabGridHeight);

        wipeAnimation.addUpdateListener(
                valueAnimator -> {
                    if (bottomValuesToPropertyModels.isEmpty()) return;

                    float value = (float) valueAnimator.getAnimatedValue();
                    int bottomVal = bottomValuesToPropertyModels.lastKey();
                    if (bottomVal >= Math.round(value) + intersectionHeight) {
                        setQuickDeleteAnimationStatusForPropertyModels(
                                assumeNonNull(bottomValuesToPropertyModels.get(bottomVal)),
                                QuickDeleteAnimationStatus.TAB_HIDE);
                        bottomValuesToPropertyModels.remove(bottomVal);
                    }
                });

        wipeAnimation.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationEnd(Animator animation) {
                        recyclerView.setBlockTouchInput(false);
                        recyclerView.setForeground(originalForeground);
                        onAnimationEnd.run();
                    }
                });

        recyclerView.setForeground(gradientDrawable);
        wipeAnimation.start();
    }

    // TabListNotificationHandler implementation.
    @Override
    public void updateTabStripNotificationBubble(
            Set<Integer> tabIdsToBeUpdated, boolean hasUpdate) {
        assert mTabListConfig.tabUiType == UiType.STRIP
                : "Notification bubbles are only supported for strip mode.";

        Callback<PropertyModel> updateTabStripItemCallback =
                (model) -> model.set(TabProperties.HAS_NOTIFICATION_BUBBLE, hasUpdate);

        forAllTabListItems(tabIdsToBeUpdated, updateTabStripItemCallback);
    }

    @Override
    public void updateTabCardLabels(Map<Integer, @Nullable TabCardLabelData> labelData) {
        assert mTabListConfig.tabUiType == UiType.TAB
                : "Tab card labels are only supported for tab card UI type.";

        Callback<PropertyModel> updateTabCardLabel =
                (model) -> {
                    int tabId = TabProperties.getTabId(model);
                    model.set(TabProperties.TAB_CARD_LABEL_DATA, labelData.get(tabId));
                };
        forAllTabListItems(labelData.keySet(), updateTabCardLabel);
    }

    @Override
    public void updateTabGroupCardLabels(Map<TabGroupId, @Nullable TabCardLabelData> labelData) {
        assert mTabListConfig.tabUiType == UiType.TAB
                : "Tab card labels are only supported for tab card UI type.";

        for (int i = 0; i < mModelList.size(); i++) {
            PropertyModel model = mModelList.get(i).model;
            if (!TabProperties.isTabGroupHeader(model)) continue;

            TabGroupId tabGroupId = assumeNonNull(model.get(TabProperties.TAB_GROUP_HEADER_ID));
            if (labelData.containsKey(tabGroupId)) {
                model.set(TabProperties.TAB_CARD_LABEL_DATA, labelData.get(tabGroupId));
                updateDescriptionString(model);
            }
        }
    }

    private void forAllTabListItems(
            Set<Integer> tabIdsToBeUpdated, Callback<PropertyModel> updateCallback) {
        for (int i = 0; i < mModelList.size(); i++) {
            PropertyModel model = mModelList.get(i).model;
            if (!TabProperties.isTabOrTabGroup(model)) continue;

            int tabId = TabProperties.getTabId(model);
            if (tabIdsToBeUpdated.contains(tabId)) {
                updateCallback.onResult(model);
                updateDescriptionString(model);
            }
        }
    }

    /**
     * Gets the order of tabs to be hidden with the animation starting from the bottom up.
     *
     * @param recyclerView to get the position of tabs within the {@link TabListRecyclerView}.
     * @param tabs The tabs to fade with the animation.
     * @param bottomValuesToPropertyModels the {@link TreeMap} to map a list of sorted bottom values
     *     to tabs that have these bottom values.
     */
    @VisibleForTesting
    void getOrderOfTabsForQuickDeleteAnimation(
            TabListRecyclerView recyclerView,
            List<Tab> tabs,
            TreeMap<Integer, List<PropertyModel>> bottomValuesToPropertyModels) {
        Set<Tab> filteredTabs = filterQuickDeleteTabsForAnimation(tabs);

        for (Tab tab : filteredTabs) {
            int index = getIndexFromTabId(tab.getId());
            if (index == TabModel.INVALID_TAB_INDEX) {
                continue;
            }
            Rect tabRect = recyclerView.getRectOfCurrentThumbnail(index);

            // Ignore tabs that are outside the screen view.
            if (tabRect == null) continue;

            int bottom = tabRect.bottom;
            PropertyModel model = mModelList.get(index).model;

            if (bottomValuesToPropertyModels.containsKey(bottom)) {
                bottomValuesToPropertyModels.get(bottom).add(model);
            } else {
                bottomValuesToPropertyModels.put(bottom, new ArrayList<>(List.of(model)));
            }
        }
    }

    /**
     * @param tabs The full list of tabs that will be closed with Quick Delete.
     * @return a filtered list of unique tabs that the animation should run on. This will ignore
     *     grouped tabs unless all tabs in the group are included in the list of tabs to be closed.
     */
    private Set<Tab> filterQuickDeleteTabsForAnimation(List<Tab> tabs) {
        Set<Tab> unfilteredTabs = new HashSet<>(tabs);
        Set<Tab> filteredTabs = new HashSet<>();
        Set<TabGroupId> checkedTabGroupIds = new HashSet<>();

        for (Tab tab : tabs) {
            if (!isTabInTabGroup(tab)) {
                filteredTabs.add(tab);
                continue;
            }

            TabGroupId tabGroupId = assumeNonNull(tab.getTabGroupId());
            if (!checkedTabGroupIds.add(tabGroupId)) continue;

            List<Tab> groupTabs = getTabsInGroup(tabGroupId);
            if (!groupTabs.isEmpty() && unfilteredTabs.containsAll(groupTabs)) {
                if (TabUiFeatureUtilities.isAndroidTabUiRefactorEnabled()) {
                    // Group cards are resolved directly by group ID.
                    filteredTabs.add(tab);
                } else {
                    TabModel tabModel = getCurrentTabModelChecked();
                    Tab groupTab =
                            tabModel.getRepresentativeTabAt(tabModel.representativeIndexOf(tab));
                    if (groupTab != null) {
                        filteredTabs.add(groupTab);
                    }
                }
            }
        }

        return filteredTabs;
    }

    private void setQuickDeleteAnimationStatusForPropertyModels(
            List<PropertyModel> models, @QuickDeleteAnimationStatus int animationStatus) {
        for (PropertyModel model : models) {
            model.set(TabProperties.QUICK_DELETE_ANIMATION_STATUS, animationStatus);
        }
    }

    /**
     * Handles item selections from the 3-dot overflow menu on a tab group card (via {@link
     * TabListGroupMenuCoordinator}).
     *
     * @param menuId The resource ID of the selected menu item.
     * @param tabGroupId The {@link TabGroupId} of the target tab group.
     * @param collaborationId The collaboration ID if the group is shared, or null.
     * @param listViewTouchTracker Tracker for touch/mouse interaction metadata on the menu list.
     */
    @VisibleForTesting
    void onTabGroupMenuItemClicked(
            @IdRes int menuId,
            TabGroupId tabGroupId,
            @Nullable String collaborationId,
            @Nullable ListViewTouchTracker listViewTouchTracker) {
        TabModel tabModel = getTabModelForTabGroupId(tabGroupId);
        if (tabModel == null) return;

        EitherGroupId eitherId = EitherGroupId.createLocalId(new LocalTabGroupId(tabGroupId));

        if (menuId == R.id.close_tab_group || menuId == R.id.delete_tab_group) {
            int tabId =
                    TabUiFeatureUtilities.isAndroidTabUiRefactorEnabled()
                            ? TabGroupUtils.getFirstTabIdInGroup(tabModel, tabGroupId)
                            : tabModel.getGroupLastShownTabId(tabGroupId);
            if (tabId == Tab.INVALID_TAB_ID) return;

            boolean hideTabGroups = menuId == R.id.close_tab_group;
            if (hideTabGroups) {
                RecordUserAction.record("TabGroupItemMenu.Close");
            } else {
                RecordUserAction.record("TabGroupItemMenu.Delete");
            }

            boolean allowUndo = TabClosureParamsUtils.shouldAllowUndo(listViewTouchTracker);

            @TabClosingSource int tabClosingSource = mTabListConfig.tabClosingSource;

            setUseShrinkCloseAnimation(tabId, /* useShrinkCloseAnimation= */ true);
            onGroupClosedFrom(tabId);
            TabUiUtils.closeTabGroup(
                    tabModel,
                    tabGroupId,
                    tabClosingSource,
                    allowUndo,
                    hideTabGroups,
                    getOnMaybeTabClosedCallback(tabId));
        } else if (menuId == R.id.edit_group_name) {
            RecordUserAction.record("TabGroupItemMenu.Rename");
            renameTabGroup(tabModel, tabGroupId);
        } else if (menuId == R.id.ungroup_tab) {
            RecordUserAction.record("TabGroupItemMenu.Ungroup");
            TabUiUtils.ungroupTabGroup(tabModel, tabGroupId);
        } else if (menuId == R.id.delete_shared_group) {
            RecordUserAction.record("TabGroupItemMenu.DeleteShared");
            assumeNonNull(mDataSharingTabManager);
            mDataSharingTabManager.leaveOrDeleteFlow(
                    eitherId,
                    CollaborationServiceLeaveOrDeleteEntryPoint.ANDROID_TAB_GROUP_ITEM_MENU_DELETE);
        } else if (menuId == R.id.leave_group) {
            RecordUserAction.record("TabGroupItemMenu.LeaveShared");
            assumeNonNull(mDataSharingTabManager);
            mDataSharingTabManager.leaveOrDeleteFlow(
                    eitherId,
                    CollaborationServiceLeaveOrDeleteEntryPoint.ANDROID_TAB_GROUP_ITEM_MENU_LEAVE);
        } else if (menuId == R.id.share_group || menuId == R.id.manage_sharing) {
            assert mDataSharingTabManager != null;
            if (menuId == R.id.share_group) {
                RecordUserAction.record("TabGroupItemMenu.ShareGroup");
            } else {
                RecordUserAction.record("TabGroupItemMenu.ManageSharing");
            }
            mDataSharingTabManager.createOrManageFlow(
                    eitherId,
                    CollaborationServiceShareOrManageEntryPoint.TAB_GROUP_ITEM_MENU_SHARE,
                    /* createGroupFinishedCallback= */ null);
        }
    }

    private void renameTabGroup(TabModel tabModel, TabGroupId tabGroupId) {
        assert mModalDialogManager != null;

        var tabGroupVisualDataDialogManager =
                new TabGroupVisualDataDialogManager(
                        mActivity,
                        mModalDialogManager,
                        TabGroupVisualDataDialogManager.DialogType.TAB_GROUP_EDIT,
                        R.string.tab_group_rename_dialog_title);

        ModalDialogProperties.Controller dialogController =
                new ModalDialogProperties.Controller() {
                    @Override
                    public void onClick(PropertyModel model, int buttonType) {
                        if (buttonType == ModalDialogProperties.ButtonType.POSITIVE
                                && !tabGroupVisualDataDialogManager.validateCurrentGroupTitle()) {
                            tabGroupVisualDataDialogManager.focusCurrentGroupTitle();
                            return;
                        }

                        final @DialogDismissalCause int cause;
                        if (buttonType == ModalDialogProperties.ButtonType.POSITIVE) {
                            cause = DialogDismissalCause.POSITIVE_BUTTON_CLICKED;
                        } else {
                            cause = DialogDismissalCause.NEGATIVE_BUTTON_CLICKED;
                        }
                        assumeNonNull(mModalDialogManager);
                        mModalDialogManager.dismissDialog(model, cause);
                    }

                    @Override
                    public void onDismiss(PropertyModel model, int dismissalCause) {
                        if (dismissalCause == DialogDismissalCause.POSITIVE_BUTTON_CLICKED) {
                            boolean stillExists = tabModel.containsTabGroup(tabGroupId);
                            @TabGroupColorId
                            int oldColorId = tabModel.getTabGroupColorWithFallback(tabGroupId);
                            @TabGroupColorId
                            int currentColorId =
                                    tabGroupVisualDataDialogManager.getCurrentColorId();
                            boolean didChangeColor = oldColorId != currentColorId;
                            if (didChangeColor) {
                                if (stillExists) {
                                    tabModel.setTabGroupColor(tabGroupId, currentColorId);
                                }
                                RecordUserAction.record("TabGroup.RenameDialog.ColorChanged");
                            }

                            String initialGroupTitle =
                                    tabGroupVisualDataDialogManager.getInitialGroupTitle();
                            String inputGroupTitle =
                                    tabGroupVisualDataDialogManager.getCurrentGroupTitle();
                            boolean didChangeTitle =
                                    !Objects.equals(initialGroupTitle, inputGroupTitle);
                            // This check must be included in case the user has a null title
                            // which is displayed as a tab count and chooses not to change it.
                            if (didChangeTitle) {
                                if (stillExists) {
                                    tabModel.setTabGroupTitle(tabGroupId, inputGroupTitle);
                                }
                                RecordUserAction.record("TabGroup.RenameDialog.TitleChanged");
                            }
                        }

                        tabGroupVisualDataDialogManager.onHideDialog();
                    }
                };

        tabGroupVisualDataDialogManager.showDialog(tabGroupId, tabModel, dialogController);
    }

    /**
     * Returns a {@link TextResolver} for the action menu button on a tab group card.
     *
     * @param tabGroupId The {@link TabGroupId} identifying the tab group.
     * @return The {@link TextResolver} resolving the action button description.
     */
    private TextResolver getActionButtonDescriptionTextResolver(TabGroupId tabGroupId) {
        return (context) -> {
            if (getTabCountForGroup(tabGroupId) == 0) return "";

            Resources res = context.getResources();
            @TabGroupColorId int colorId = getTabGroupColor(tabGroupId);
            @StringRes
            int colorDescRes =
                    TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                            colorId);
            String colorDesc = res.getString(colorDescRes);
            String descriptionTitle = getDisplayableTabGroupTitle(context, tabGroupId);
            if (!TabUiUtils.isDataSharingFunctionalityEnabled() || !hasCollaboration(tabGroupId)) {
                return res.getString(
                        R.string
                                .accessibility_open_tab_group_overflow_menu_with_group_name_with_color,
                        descriptionTitle,
                        colorDesc);
            } else {
                return res.getString(
                        R.string
                                .accessibility_open_shared_tab_group_overflow_menu_with_group_name_with_color,
                        descriptionTitle,
                        colorDesc);
            }
        };
    }

    /**
     * Checks if the given tab group is being shared.
     *
     * @param tabGroupId The {@link TabGroupId} identifying the tab group.
     * @return Whether the tab group has an active, valid collaboration ID.
     */
    private boolean hasCollaboration(TabGroupId tabGroupId) {
        if (isOffTheRecord()) return false;

        TabGroupSyncService tabGroupSyncService = null;
        if (mOriginalProfile != null
                && TabGroupSyncFeatures.isTabGroupSyncEnabled(mOriginalProfile)) {
            tabGroupSyncService = TabGroupSyncServiceFactory.getForProfile(mOriginalProfile);
        }
        String collaborationId =
                TabShareUtils.getCollaborationIdOrNull(tabGroupId, tabGroupSyncService);
        return TabShareUtils.isCollaborationIdValid(collaborationId);
    }

    private void setUseShrinkCloseAnimation(int tabId, boolean useShrinkCloseAnimation) {
        if (!mTabListConfig.supportsShrinkCloseAnimation) return;

        PropertyModel model = getModelFromTabId(tabId);
        if (model != null) {
            model.set(TabProperties.USE_SHRINK_CLOSE_ANIMATION, useShrinkCloseAnimation);
        }
    }

    @VisibleForTesting
    @Nullable Callback<Boolean> getOnMaybeTabClosedCallback(int tabId) {
        Tab tab = getTabById(tabId);
        if (tab == null) return null;

        return (didClose) -> {
            if (!didClose) {
                mTabClosedFrom.delete(tabId);
                setUseShrinkCloseAnimation(tabId, /* useShrinkCloseAnimation= */ false);
                int modelIndex = getIndexFromTabId(tabId);
                if (modelIndex != TabModel.INVALID_TAB_INDEX) {
                    resetSwipe(modelIndex);
                }
                return;
            }

            RecordUserAction.record(
                    "MobileTabClosed."
                            + TabUiMetricsHelper.getComponentNameForMetrics(mComponentId));

            // Special case in defense of a group not being completely closed. We need to find the
            // group by the tab's old root ID or tab group ID.
            if (!mTabListConfig.supportsTabGroups) return;

            TabGroupId tabGroupId = tab.getTabGroupId();
            int index;
            if (TabUiFeatureUtilities.isAndroidTabUiRefactorEnabled()) {
                index =
                        tabGroupId != null
                                ? mModelList.indexFromTabGroupId(tabGroupId)
                                : getIndexFromTabId(tab.getId());
            } else {
                index = getIndexForTabIdWithRelatedTabs(tab.getId());
            }
            if (mModelList.isValidIndex(index)) {
                if (mTabListConfig.supportsShrinkCloseAnimation) {
                    mModelList
                            .get(index)
                            .model
                            .set(TabProperties.USE_SHRINK_CLOSE_ANIMATION, false);
                }
                resetSwipe(index);
            }
        };
    }

    private void resetSwipe(int index) {
        if (!mModelList.isValidIndex(index)) return;
        // The view element has been removed. We need to bring that back. This is done by just
        // triggering a model update for that index.
        mModelList.update(index, mModelList.get(index));
    }

    void setThumbnailSpinnerVisibility(Tab tab, boolean isVisible) {
        assert mLayoutType == TabListLayoutType.FLAT;
        int index = getIndexFromTabId(tab.getId());
        if (index == TabModel.INVALID_TAB_INDEX) return;

        PropertyModel model = mModelList.get(index).model;

        model.set(TabProperties.SHOW_THUMBNAIL_SPINNER, isVisible);
        if (!isVisible) {
            updateThumbnailFetcher(model, tab.getId());
        }
    }

    void updateThumbnailFetcher(PropertyModel model, int tabId) {
        if (mThumbnailProvider == null) return;

        ThumbnailFetcher oldFetcher = model.get(THUMBNAIL_FETCHER);
        if (oldFetcher != null) oldFetcher.cancel();

        ThumbnailFetcher newFetcher = null;
        if (tabId != Tab.INVALID_TAB_ID) {
            if (getTabById(tabId) == null) return;

            MultiThumbnailMetadata metadata;
            TabGroupId tabGroupId = model.get(TabProperties.TAB_GROUP_HEADER_ID);
            if (tabGroupId != null) {
                List<Tab> groupTabs = getTabsInGroup(tabGroupId);
                if (groupTabs.isEmpty()) return;

                @TabGroupColorId int tabGroupColor = getTabGroupColor(tabGroupId);
                List<Integer> actingTabIds = new ArrayList<>();
                // Group headers display active indicators for all member tabs.
                for (Tab groupTab : groupTabs) {
                    if (groupTab.isClosing() || groupTab.isDestroyed()) {
                        continue;
                    }
                    if (groupTab.isNativePage()) {
                        mActorVisualStates.put(groupTab.getId(), ActorVisualStateFlag.NONE);
                        continue;
                    }
                    ActorUiTabController controller = ActorUiTabController.from(groupTab);
                    if (controller != null) {
                        UiTabState state = controller.getUiTabState();
                        mActorVisualStates.put(groupTab.getId(), getActorVisualStateKey(state));
                        if (state != null && state.tabIndicator != TabIndicatorStatus.NONE) {
                            actingTabIds.add(groupTab.getId());
                        }
                    }
                }
                metadata =
                        MultiThumbnailMetadata.createMetadataForTabGroup(
                                tabGroupId, isIncognitoBranded(), tabGroupColor, actingTabIds);
            } else {
                metadata = MultiThumbnailMetadata.createMetadataForSingleTab(tabId);
            }
            newFetcher = new ThumbnailFetcher(mThumbnailProvider, metadata);
        }
        model.set(THUMBNAIL_FETCHER, newFetcher);
    }

    private void updateThumbnailFetcherForSavedTabGroup(
            PropertyModel model, SavedTabGroup savedTabGroup) {
        if (mThumbnailProvider == null) return;

        ThumbnailFetcher oldFetcher = model.get(THUMBNAIL_FETCHER);
        if (oldFetcher != null) oldFetcher.cancel();

        List<GURL> urlList = new ArrayList<>();
        for (SavedTabGroupTab savedTab : savedTabGroup.savedTabs) {
            urlList.add(savedTab.url);
        }

        boolean isIncognito = isIncognitoBranded();
        ThumbnailFetcher newFetcher =
                new ThumbnailFetcher(
                        mThumbnailProvider,
                        MultiThumbnailMetadata.createMetadataForSavedTabGroup(
                                urlList, isIncognito, savedTabGroup.color));
        model.set(THUMBNAIL_FETCHER, newFetcher);
    }

    /**
     * Resolves the latest title for a tab group and updates the corresponding group header card's
     * title and accessibility descriptions in {@link #mModelList}.
     *
     * @param tabGroupId The {@link TabGroupId} of the tab group to update.
     */
    void updateTabGroupTitle(TabGroupId tabGroupId) {
        @Nullable Pair<Integer, Tab> headerIndexAndTab =
                mTabListLayoutDelegate.getIndexAndTabForTabGroupId(tabGroupId);
        if (headerIndexAndTab == null) return;
        PropertyModel headerModel = mModelList.get(headerIndexAndTab.first).model;
        Tab tab = headerIndexAndTab.second;
        // Do not trust the `newTitle`, it may be necessary to apply a default/fallback.
        String title = getLatestTitleForTabOrGroup(tab, headerModel, /* useDefault= */ true);
        headerModel.set(TabProperties.TITLE, title);
        updateDescriptionString(headerModel);
        updateActionButtonDescriptionString(tab, headerModel);
    }

    /**
     * Sets the collapsed flag on the group header card. Child rows are added or removed by separate
     * provider events.
     */
    private void updateTabGroupCollapsed(TabGroupId tabGroupId, boolean isCollapsed) {
        int headerIndex = mModelList.indexFromTabGroupId(tabGroupId);
        if (headerIndex == TabModel.INVALID_TAB_INDEX) return;
        PropertyModel model = mModelList.get(headerIndex).model;
        if (!model.containsKey(TabProperties.IS_COLLAPSED)) return;
        model.set(TabProperties.IS_COLLAPSED, isCollapsed);
    }

    /**
     * Refreshes the group card's thumbnail after its tabs are reordered. Skipped when the group
     * isn't shown as a single card (e.g. NESTED), where the child card move arrives separately.
     */
    private void updateTabGroupThumbnail(TabGroupId tabGroupId) {
        @Nullable Pair<Integer, Tab> indexAndTab =
                mTabListLayoutDelegate.getIndexAndTabForTabGroupId(tabGroupId);
        if (indexAndTab == null) return;
        Tab tab = indexAndTab.second;
        if (!mTabListLayoutDelegate.isChildTabRepresentedByGroupCard(tab)) return;
        updateThumbnailFetcher(mModelList.get(indexAndTab.first).model, tab.getId());
    }

    /**
     * Refreshes the group card after tabs join or leave the group, and stops observing members that
     * left, e.g. a closed tab pending undo.
     */
    private void updateTabGroupMembership(TabGroupItem groupItem) {
        int index = mModelList.indexFromItem(groupItem);
        if (index == TabModel.INVALID_TAB_INDEX) return;
        TabGroupId tabGroupId = groupItem.getTabGroupId();
        List<Tab> groupTabs = getTabsInGroup(tabGroupId);
        // The observer manager returns a copy since removeObserversForTab() mutates the observed
        // set.
        for (Tab tab : mObserverManager.getObservedTabsInGroup(tabGroupId)) {
            if (!groupTabs.contains(tab)) removeObserversForTab(tab);
        }
        addOrUpdateCardForItem(groupItem, index, /* updateInPlace= */ true, /* quickMode= */ false);
    }

    /**
     * Updates a tab card's group properties (group id, color and header id) after the tab moves
     * into or out of a group. Only sent in NESTED when the tab already has its own card, e.g. a row
     * dragged out of or into an expanded group. In GTS or a collapsed group the card is added or
     * removed instead. The group card's own refresh comes from {@link #updateTabGroupMembership}.
     */
    private void updateTabItemGroupMembership(TabItem tabItem) {
        int index = mModelList.indexFromItem(tabItem);
        if (index == TabModel.INVALID_TAB_INDEX) return;
        Tab tab = getTabById(tabItem.getTabId());
        if (tab == null) return;
        PropertyModel model = mModelList.get(index).model;
        mTabListLayoutDelegate.setupGroupPropertiesForChildTab(tab, model);
        bindTabActionStateProperties(mTabActionState, tab, model);
    }

    /**
     * Moves the selection highlight to or from the item's card. Providers send the deselect before
     * the select.
     */
    private void updateSelection(TabListItem item) {
        int index = mModelList.indexFromItem(item);
        if (index == TabModel.INVALID_TAB_INDEX) return;
        if (item.isSelected()) {
            selectTab(/* oldIndex= */ TabModel.INVALID_TAB_INDEX, /* newIndex= */ index);
        } else {
            setLastSelectedTabListModelIndex(index);
            selectTab(/* oldIndex= */ index, /* newIndex= */ TabModel.INVALID_TAB_INDEX);
        }
    }

    /**
     * Updates a tab card's pin state and action button. Re-inserts the card when groups are
     * supported so view types that depend on pin state are rebound, matching {@link
     * TabListLayoutDelegate#onTabPinnedStateChanged}. The provider's move event has already put the
     * card at its final index, so the re-insert uses the same index.
     */
    private void updatePinState(TabItem tabItem) {
        int index = mModelList.indexFromItem(tabItem);
        if (index == TabModel.INVALID_TAB_INDEX) return;
        Tab tab = getTabById(tabItem.getTabId());
        if (tab == null) return;
        ListItem listItem = mModelList.get(index);
        // Detach while updating so the adapter doesn't see a view type change (vertical tabs pick
        // PINNED_TAB from IS_PINNED) or get a change and a remove for the same item. Matches
        // TabListLayoutDelegate#onTabPinnedStateChanged.
        boolean reinsert = supportsTabGroups();
        if (reinsert) {
            beginProviderUpdate();
            mModelList.removeAt(index);
        }
        listItem.model.set(TabProperties.IS_PINNED, tabItem.isPinned());
        bindTabActionStateProperties(mTabActionState, tab, listItem.model);
        if (reinsert) {
            mModelList.add(index, listItem);
            endProviderUpdate();
        }
    }

    /** Updates a tab card's multi-selection highlight. */
    private void updateMultiSelection(TabItem tabItem) {
        if (!mTabListConfig.supportsModifierMultiSelect) return;
        int index = mModelList.indexFromItem(tabItem);
        if (index == TabModel.INVALID_TAB_INDEX) return;
        mModelList.get(index).model.set(TabProperties.IS_MULTI_SELECTED, tabItem.isMultiSelected());
    }

    private void updateForeground(TabItem tabItem) {
        int index = mModelList.indexFromItem(tabItem);
        if (index == TabModel.INVALID_TAB_INDEX) return;
        mModelList.get(index).model.set(TabProperties.IS_IN_FOREGROUND, tabItem.isInForeground());
    }

    private void updateSplitState(TabItem tabItem) {
        int index = mModelList.indexFromItem(tabItem);
        if (index == TabModel.INVALID_TAB_INDEX) return;
        updateSplitPropertiesForTab(getTabById(tabItem.getTabId()), mModelList.get(index).model);
    }

    /**
     * Resets all tab group visual properties on the given model and destroys any attached {@link
     * TabGroupColorViewProvider}.
     *
     * @param model The {@link PropertyModel} from which group properties should be removed.
     */
    void clearTabGroupProperties(PropertyModel model) {
        @Nullable TabGroupColorViewProvider provider = model.get(TAB_GROUP_COLOR_VIEW_PROVIDER);
        model.set(TabProperties.TAB_GROUP_ID, null);
        model.set(TabProperties.TAB_GROUP_CARD_COLOR, null);
        model.set(TabProperties.TAB_GROUP_HEADER_ID, null);
        model.set(TAB_GROUP_COLOR_VIEW_PROVIDER, null);
        model.set(CARD_TYPE, ModelType.TAB);
        if (provider != null) provider.destroy();
    }

    /**
     * Updates group visual styling (such as group color provider and group header/card IDs) on a
     * tab's property model based on its group membership and the active layout.
     *
     * @param model The {@link PropertyModel} associated with the tab.
     * @param tabGroupId The {@link TabGroupId} identifying the group, or null if the tab is
     *     ungrouped.
     * @param colorId The {@link TabGroupColorId} to apply to the group indicators.
     */
    void updateTabGroupProperties(
            PropertyModel model, @Nullable TabGroupId tabGroupId, @TabGroupColorId int colorId) {
        if (!mTabListConfig.supportsTabGroups || tabGroupId == null) {
            clearTabGroupProperties(model);
            return;
        }

        if (model.get(TabProperties.TAB_GROUP_ID) == null) {
            model.set(TabProperties.TAB_GROUP_HEADER_ID, tabGroupId);
            model.set(CARD_TYPE, mTabListLayoutDelegate.getGroupCardType());
        } else {
            model.set(TabProperties.TAB_GROUP_HEADER_ID, null);
        }

        updateTabGroupColorViewProvider(
                EitherGroupId.createLocalId(new LocalTabGroupId(tabGroupId)), model, colorId);
    }

    void updateTabGroupColorViewProvider(
            EitherGroupId groupId, PropertyModel model, @TabGroupColorId int colorId) {
        // Dynamically created tab groups default to a collapsed state. Only initialize
        // this property if the card was not already representing a tab group.
        if (model.containsKey(TabProperties.IS_COLLAPSED)
                && model.get(TabProperties.TAB_GROUP_CARD_COLOR) == null) {
            model.set(TabProperties.IS_COLLAPSED, true);
        }
        // Set tab group color.
        model.set(TabProperties.TAB_GROUP_CARD_COLOR, colorId);
        assert colorId != TabGroupColorUtils.INVALID_COLOR_ID
                : "Tab in tab group should always have valid colors.";
        assert mTabListConfig.tabUiType != UiType.STRIP
                : "Tab group colors are not applicable to strip mode.";

        @Nullable TabGroupColorViewProvider provider = model.get(TAB_GROUP_COLOR_VIEW_PROVIDER);
        if (provider == null) {
            boolean isIncognitoBranded = isIncognitoBranded();
            provider =
                    new TabGroupColorViewProvider(
                            mActivity,
                            groupId,
                            isIncognitoBranded,
                            colorId,
                            mTabGroupSyncService,
                            mDataSharingService,
                            assumeNonNull(mCollaborationService));
            model.set(TAB_GROUP_COLOR_VIEW_PROVIDER, provider);
        } else {
            provider.setTabGroupId(groupId);
            provider.setTabGroupColorId(colorId);
        }
    }

    /**
     * Updates the UI properties of child tabs when their group color changes.
     *
     * @param tabGroupId The ID of the tab group.
     * @param newColor The new color of the tab group.
     */
    void updateColorForChildTabs(TabGroupId tabGroupId, @TabGroupColorId int newColor) {
        EitherGroupId eitherGroupId = EitherGroupId.createLocalId(new LocalTabGroupId(tabGroupId));
        boolean foundGroup = false;
        for (int i = 0; i < mModelList.size(); i++) {
            PropertyModel childModel = mModelList.get(i).model;
            if (TabProperties.isTabInGroup(childModel)
                    && tabGroupId.equals(childModel.get(TabProperties.TAB_GROUP_ID))) {
                updateTabGroupColorViewProvider(eitherGroupId, childModel, newColor);
                foundGroup = true;
            } else if (foundGroup) {
                break;
            }
        }
    }

    private void showLimitSnackbar() {
        if (mSnackbarManager == null) return;

        String message =
                mActivity
                        .getResources()
                        .getQuantityString(
                                R.plurals.tab_item_picker_limit_reached,
                                mAllowedSelectionCount,
                                mAllowedSelectionCount);

        Snackbar snackbar =
                Snackbar.make(
                        message,
                        null,
                        Snackbar.TYPE_NOTIFICATION,
                        Snackbar.UMA_TAB_PICKER_LIMIT_REACHED);
        boolean isIncognito = isIncognitoBranded();
        snackbar.setBackgroundColor(ChromeColors.getInverseBgColor(mActivity, isIncognito));

        int textAppearanceResId =
                isIncognito
                        ? R.style.TextAppearance_TextMedium_Primary_Baseline_Dark
                        : R.style.TextAppearance_TextMedium_OnInverseSurface;
        snackbar.setTextAppearance(textAppearanceResId);

        mSnackbarManager.showSnackbar(snackbar);
    }

    private void dismissLimitSnackbar() {
        if (mSnackbarManager == null) return;
        mSnackbarManager.dismissAllSnackbars();
    }

    // TODO(crbug.com/456216687): Refactor a11y labels.
    private String getAlertStateAccessibilityString(PropertyModel model, Resources res) {
        @TabAlert
        int alertState =
                model.containsKey(TabProperties.ALERT_STATE)
                        ? model.get(TabProperties.ALERT_STATE)
                        : TabAlert.NONE;
        return switch (alertState) {
            case TabAlert.AUDIO_PLAYING -> res.getString(R.string.accessibility_tab_group_audible);
            case TabAlert.AUDIO_MUTING -> res.getString(R.string.accessibility_tab_group_muted);
            case TabAlert.AUDIO_RECORDING, TabAlert.MEDIA_RECORDING, TabAlert.VIDEO_RECORDING ->
                    res.getString(R.string.accessibility_tab_group_recording);
            case TabAlert.TAB_CAPTURING, TabAlert.DESKTOP_CAPTURING ->
                    res.getString(R.string.accessibility_tab_group_sharing);
            case TabAlert.PIP_PLAYING ->
                    res.getString(R.string.accessibility_tab_group_picture_in_picture);
            default -> "";
        };
    }

    private void onRailCollapseStateChanged(@RailCollapseState int railCollapseState) {
        for (ListItem item : mModelList) {
            if (TabProperties.isTabOrTabGroup(item.model)) {
                item.model.set(TabProperties.RAIL_COLLAPSE_STATE, railCollapseState);
            }
        }
    }

    View.AccessibilityDelegate getAccessibilityDelegateForTesting() {
        return mAccessibilityDelegate;
    }

    void setComponentIdForTesting(@TabComponentId int componentId) {
        var oldValueId = mComponentId;
        mComponentId = componentId;
        ResettersForTesting.register(() -> mComponentId = oldValueId);
    }

    static void setTabGroupCreationDialogManagerForTesting(TabGroupCreationDialogManager manager) {
        sTabGroupCreationDialogManagerForTesting = manager;
        ResettersForTesting.register(() -> sTabGroupCreationDialogManagerForTesting = null);
    }
}
