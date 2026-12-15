// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.flags.ChromeFeatureList.GROUP_SUGGESTION_SERVICE;
import static org.chromium.chrome.browser.tab_ui.TabSwitcherGroupSuggestionService.recordGroupSuggestionHistogram;
import static org.chromium.chrome.browser.tasks.tab_management.TabKeyEventHandler.onPageKeyEvent;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.ALL_KEYS;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.BROWSER_CONTROLS_STATE_PROVIDER;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.FETCH_VIEW_BY_INDEX_CALLBACK;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.GET_VISIBLE_RANGE_CALLBACK;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.IS_SCROLLING_SUPPLIER_CALLBACK;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.MODE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.PAGE_KEY_LISTENER;

import android.app.Activity;
import android.content.ComponentCallbacks;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.Rect;
import android.util.Size;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;

import androidx.annotation.DrawableRes;
import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;
import androidx.core.util.Function;
import androidx.core.util.Pair;
import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerView.ViewHolder;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.SysUtils;
import org.chromium.base.TimeUtils.UptimeMillisTimer;
import org.chromium.base.Token;
import org.chromium.base.TraceEvent;
import org.chromium.base.ValueChangedCallback;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.hub.DirectionalScrollListener;
import org.chromium.chrome.browser.hub.HubUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabFavicon;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab_ui.MultiThumbnailCardProvider;
import org.chromium.chrome.browser.tab_ui.RecyclerViewPosition;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.TabListMode;
import org.chromium.chrome.browser.tab_ui.TabSwitcherCustomViewManager;
import org.chromium.chrome.browser.tab_ui.TabSwitcherGroupSuggestionService;
import org.chromium.chrome.browser.tab_ui.TabSwitcherGroupSuggestionService.SuggestionUiEvent;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoBarThrottle;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tasks.tab_management.PriceWelcomeMessageController.PriceMessageUpdateObserver;
import org.chromium.chrome.browser.tasks.tab_management.TabGridContextMenuCoordinator.ShowTabListEditor;
import org.chromium.chrome.browser.tasks.tab_management.TabGridDialogMediator.DialogController;
import org.chromium.chrome.browser.tasks.tab_management.TabGridItemLongPressOrchestrator.CancelLongPressTabItemEventListener;
import org.chromium.chrome.browser.tasks.tab_management.TabListCoordinator.DragObserver;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.TabListEditorController;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListItemOnClickListenerProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.UiType;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageUpdateObserver;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherPaneMediator.TabIndexLookup;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.GroupedTabListDataProvider;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.chrome.browser.tasks.tab_management.labels.SendTabToSelfTabLabeller;
import org.chromium.chrome.browser.tasks.tab_management.labels.TabGroupLabeller;
import org.chromium.chrome.browser.tasks.tab_management.pinned_tabs.PinnedTabStripCoordinator;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.ServiceStatus;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.widget.ViewRectProvider;

import java.util.List;
import java.util.Set;
import java.util.function.Supplier;

/** Coordinator for a {@link TabSwitcherPaneBase}'s UI. */
@NullMarked
public class TabSwitcherPaneCoordinator implements BackPressHandler {
    static final int XR_FADING_EDGE_LENGTH_PX = 24;
    static final boolean CONTEXT_MENU_FOCUSABLE = true;

    private final MessageUpdateObserver mMessageUpdateObserver =
            new MessageUpdateObserver() {
                @Override
                public void onAppendedMessage() {
                    updateBottomPadding();
                }

                @Override
                public void onRemovedMessage() {
                    updateBottomPadding();
                }

                @Override
                public void onRemoveAllAppendedMessage() {
                    updateBottomPadding();
                }

                @Override
                public void onRestoreAllAppendedMessage() {
                    updateBottomPadding();
                }
            };

    private final PriceMessageUpdateObserver mPriceMessageUpdateObserver =
            new PriceMessageUpdateObserver() {
                @Override
                public void onShowPriceWelcomeMessage() {
                    updateBottomPadding();
                }

                @Override
                public void onRemovePriceWelcomeMessage() {
                    updateBottomPadding();
                }

                @Override
                public void onRestorePriceWelcomeMessage() {
                    updateBottomPadding();
                }
            };

    private final ComponentCallbacks mComponentsCallbacks =
            new ComponentCallbacks() {
                @Override
                public void onConfigurationChanged(Configuration configuration) {
                    maybeMakeSpaceForSearchBar();
                }

                @Override
                public void onLowMemory() {}
            };

    private final TabModelObserver mTabModelObserver =
            new TabModelObserver() {
                @Override
                public void didChangePinState(Tab tab) {
                    if (isAnyTabPinned()) {
                        if (mHubSearchBoxVisibilitySupplier.get()) {
                            // If search box is visible either we are at the start of the recycler
                            // view or we had no pinned tabs.
                            updatePinnedTabsStripOnScroll(
                                    /* shouldShowSearchBox= */ true, /* forced= */ true);
                        } else {
                            mPinnedTabsCoordinator.onScrolled();
                        }
                    } else {
                        mMediator.setHubSearchBoxVisibility(true);
                    }
                }
            };
    private final View.OnLayoutChangeListener mOnLayoutChangedAfterInitialScrollListener =
            new View.OnLayoutChangeListener() {
                @Override
                public void onLayoutChange(
                        View view, int i, int i1, int i2, int i3, int i4, int i5, int i6, int i7) {
                    mTabListCoordinator.getContainerView().removeOnLayoutChangeListener(this);
                    view.post(
                            () ->
                                    updatePinnedTabsStripOnScroll(
                                            /* shouldShowSearchBox= */ true, /* forced= */ true));
                }
            };

    private final Activity mActivity;
    private final ProfileProvider mProfileProvider;
    private final Callback<Boolean> mOnVisibilityChanged = this::onVisibilityChanged;
    private final NonNullObservableSupplier<Boolean> mIsVisibleSupplier;
    private final NonNullObservableSupplier<Boolean> mIsAnimatingSupplier;
    private final TabSwitcherPaneMediator mMediator;
    private final Supplier<Boolean> mTabGridDialogVisibilitySupplier = this::isTabGridDialogVisible;
    private final MultiThumbnailCardProvider mMultiThumbnailCardProvider;
    private final TabListCoordinator mTabListCoordinator;
    private final @Nullable GroupedTabListDataProvider mDataProvider;
    private final PropertyModel mContainerViewModel;
    private final PropertyModelChangeProcessor mContainerViewChangeProcessor;
    private final LazyOneshotSupplier<DialogController> mDialogControllerSupplier;
    private final TabListEditorManager mTabListEditorManager;
    private final ViewGroup mParentView;
    private final TabSwitcherMessageManager mMessageManager;
    private final MessageHostDelegate<@MessageType Integer, @UiType Integer> mMessageHostDelegate;
    private final ModalDialogManager mModalDialogManager;
    private final BottomSheetController mBottomSheetController;
    private final Runnable mOnDestroyed;
    private final MonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier;
    private final TabListOnScrollListener mTabListOnScrollListener = new TabListOnScrollListener();
    private final OneshotSupplierImpl<MonotonicObservableSupplier<Boolean>> mIsScrollingSupplier =
            new OneshotSupplierImpl<>();
    private final Callback<EdgeToEdgeController> mOnEdgeToEdgeControllerChangedCallback =
            new ValueChangedCallback<>(this::onEdgeToEdgeControllerChanged);
    private final @Nullable TabGroupLabeller mTabGroupLabeller;
    private final SendTabToSelfTabLabeller mSendTabToSelfTabLabeller;
    private final MonotonicObservableSupplier<TabModel> mTabModelSupplier;
    private final MonotonicObservableSupplier<ShareDelegate> mShareDelegateSupplier;
    private final MonotonicObservableSupplier<TabBookmarker> mTabBookmarkerSupplier;
    private final @Nullable Runnable mOnTabGroupCreation;
    private final Callback<TabModel> mOnTabModelChange = this::onTabModelChange;
    private final SettableNonNullObservableSupplier<Boolean> mIsContextMenuFocusableSupplier =
            ObservableSuppliers.createNonNull(CONTEXT_MENU_FOCUSABLE);
    private final Callback<Boolean> mOnContextMenuFocusableChanged =
            this::onContextMenuFocusableChanged;
    private final NonNullObservableSupplier<Boolean> mHubSearchBoxVisibilitySupplier;
    private final SettableNonNullObservableSupplier<Boolean> mManualSearchBoxAnimationSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Float> mSearchBoxVisibilityFractionSupplier =
            ObservableSuppliers.createNonNull(0.0f);
    private final @Nullable ImageView mPaneHairline;
    private final @Nullable DataSharingTabManager mDataSharingTabManager;
    private final PinnedTabStripCoordinator mPinnedTabsCoordinator;
    private @Nullable TabGridContextMenuCoordinator mContextMenuCoordinator;
    private @Nullable TabGroupListBottomSheetCoordinator mTabGroupListBottomSheetCoordinator;
    private @Nullable TabModel mObservedTabModel;
    private final Callback<Boolean> mShowGroupSuggestionsObserver =
            this::onIsAnimatingChangedForGroupSuggestions;

    /** Lazily initialized when shown. */
    private @Nullable TabGridDialogCoordinator mTabGridDialogCoordinator;

    private @Nullable Function<Integer, View> mFetchViewByIndex;
    private @Nullable Supplier<Pair<Integer, Integer>> mGetVisibleIndex;
    private EdgeToEdgePadAdjuster mEdgeToEdgePadAdjuster;
    private @Nullable DragObserver mDragObserver;
    private @Nullable TabSwitcherGroupSuggestionService mTabSwitcherGroupSuggestionService;
    private int mEdgeToEdgeBottomInsets;

    /**
     * @param activity The {@link Activity} that hosts the pane.
     * @param windowAndroid The {@link WindowAndroid} for the activity.
     * @param profileProvider The provider for profiles.
     * @param tabModelSupplier The supplier of the tab model for this pane.
     * @param tabContentManager For management of thumbnails.
     * @param browserControlsStateProvider For determining thumbnail size.
     * @param scrimManager The scrim component to use for the tab grid dialog.
     * @param snackbarManager The activity-level {@link SnackbarManager}.
     * @param modalDialogManager The modal dialog manager for the activity.
     * @param bottomSheetController The {@link BottomSheetController} for the current activity.
     * @param dataSharingTabManager The {@link DataSharingTabManager} managing communication between
     *     UI and DataSharing services.
     * @param messageManager The {@link TabSwitcherMessageManager} for the message service.
     * @param parentView The view to use as a parent.
     * @param resetHandler The tab list reset handler for the pane.
     * @param isVisibleSupplier The supplier of the pane's visibility.
     * @param isAnimatingSupplier Whether the pane is animating into or out of view.
     * @param onTabClickCallback Callback to invoke when a tab is clicked.
     * @param mode The {@link TabListMode} to use.
     * @param supportsEmptyState Whether empty state UI should be shown when the model is empty.
     * @param onTabGroupCreation Should be run when the UI is used to create a tab group.
     * @param onDestroyed A {@link Runnable} to execute when {@link #destroy()} is invoked.
     * @param edgeToEdgeSupplier Supplier to the {@link EdgeToEdgeController} instance.
     * @param desktopWindowStateManager Manager to get desktop window and app header state.
     * @param shareDelegateSupplier Supplies the {@link ShareDelegate} that will be used to share
     *     the tab's URL when the user selects the "Share" option.
     * @param tabBookmarkerSupplier Supplier of {@link TabBookmarker} for bookmarking a given tab.
     * @param undoBarThrottle Throttle to block undo snackbar.
     * @param setOverlayViewCallback Callback to set the current overlay view.
     * @param tabSwitcherDragHandler An instance of the {@link TabSwitcherDragHandler}.
     * @param hubSearchBoxVisibilitySupplier Used to set the visibility of the hub search box.
     * @param tabWindowManager The {@link TabWindowManager}.
     */
    public TabSwitcherPaneCoordinator(
            Activity activity,
            WindowAndroid windowAndroid,
            ProfileProvider profileProvider,
            MonotonicObservableSupplier<TabModel> tabModelSupplier,
            TabContentManager tabContentManager,
            BrowserControlsStateProvider browserControlsStateProvider,
            ScrimManager scrimManager,
            SnackbarManager snackbarManager,
            ModalDialogManager modalDialogManager,
            BottomSheetController bottomSheetController,
            DataSharingTabManager dataSharingTabManager,
            TabSwitcherMessageManager messageManager,
            ViewGroup parentView,
            TabSwitcherResetHandler resetHandler,
            NonNullObservableSupplier<Boolean> isVisibleSupplier,
            NonNullObservableSupplier<Boolean> isAnimatingSupplier,
            Callback<Integer> onTabClickCallback,
            @TabListMode int mode,
            boolean supportsEmptyState,
            @Nullable Runnable onTabGroupCreation,
            Runnable onDestroyed,
            MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeSupplier,
            @Nullable DesktopWindowStateManager desktopWindowStateManager,
            MonotonicObservableSupplier<ShareDelegate> shareDelegateSupplier,
            MonotonicObservableSupplier<TabBookmarker> tabBookmarkerSupplier,
            UndoBarThrottle undoBarThrottle,
            Callback<@Nullable View> setOverlayViewCallback,
            @Nullable TabSwitcherDragHandler tabSwitcherDragHandler,
            SettableNonNullObservableSupplier<Boolean> hubSearchBoxVisibilitySupplier,
            TabWindowManager tabWindowManager) {
        try (TraceEvent _ = TraceEvent.scoped("TabSwitcherPaneCoordinator.constructor")) {
            mProfileProvider = profileProvider;
            mIsVisibleSupplier = isVisibleSupplier;
            mIsAnimatingSupplier = isAnimatingSupplier;
            mActivity = activity;
            mModalDialogManager = modalDialogManager;
            mBottomSheetController = bottomSheetController;
            mDataSharingTabManager = dataSharingTabManager;
            mParentView = parentView;
            mOnDestroyed = onDestroyed;
            mEdgeToEdgeSupplier = edgeToEdgeSupplier;
            mTabModelSupplier = tabModelSupplier;
            mOnTabGroupCreation = onTabGroupCreation;
            mShareDelegateSupplier = shareDelegateSupplier;
            mTabBookmarkerSupplier = tabBookmarkerSupplier;
            mHubSearchBoxVisibilitySupplier = hubSearchBoxVisibilitySupplier;

            assert mode != TabListMode.BOTTOM_STRIP : "TabListMode.BOTTOM_STRIP not supported.";

            ViewGroup coordinatorView = activity.findViewById(R.id.coordinator);

            PropertyModel containerViewModel =
                    new PropertyModel.Builder(ALL_KEYS)
                            .with(BROWSER_CONTROLS_STATE_PROVIDER, browserControlsStateProvider)
                            .with(MODE, mode)
                            .with(FETCH_VIEW_BY_INDEX_CALLBACK, (f) -> mFetchViewByIndex = f)
                            .with(GET_VISIBLE_RANGE_CALLBACK, (f) -> mGetVisibleIndex = f)
                            .with(IS_SCROLLING_SUPPLIER_CALLBACK, mIsScrollingSupplier::set)
                            .with(
                                    PAGE_KEY_LISTENER,
                                    event ->
                                            onPageKeyEvent(
                                                    event,
                                                    assumeNonNull(mTabModelSupplier.get()),
                                                    /* moveSingleTab= */ false))
                            .with(
                                    TabListContainerProperties.MANUAL_SEARCH_BOX_ANIMATION_SUPPLIER,
                                    mManualSearchBoxAnimationSupplier)
                            .with(
                                    TabListContainerProperties.HUB_SEARCH_BOX_VISIBILITY_SUPPLIER,
                                    hubSearchBoxVisibilitySupplier)
                            .with(
                                    TabListContainerProperties
                                            .SEARCH_BOX_VISIBILITY_FRACTION_SUPPLIER,
                                    mSearchBoxVisibilityFractionSupplier)
                            .build();

            mContainerViewModel = containerViewModel;
            Profile profile = profileProvider.getOriginalProfile();
            mDialogControllerSupplier =
                    LazyOneshotSupplier.fromSupplier(
                            () -> {
                                mTabGridDialogCoordinator =
                                        new TabGridDialogCoordinator(
                                                activity,
                                                windowAndroid,
                                                browserControlsStateProvider,
                                                bottomSheetController,
                                                dataSharingTabManager,
                                                tabModelSupplier,
                                                tabContentManager,
                                                getTabListItemOnClickListenerProvider(),
                                                TabSwitcherPaneCoordinator.this
                                                        ::getTabGridDialogAnimationSourceView,
                                                scrimManager,
                                                mModalDialogManager,
                                                desktopWindowStateManager,
                                                undoBarThrottle,
                                                tabBookmarkerSupplier,
                                                shareDelegateSupplier,
                                                setOverlayViewCallback);
                                mTabGridDialogCoordinator.setPageKeyEvent(
                                        event ->
                                                onPageKeyEvent(
                                                        event,
                                                        assumeNonNull(mTabModelSupplier.get()),
                                                        /* moveSingleTab= */ true));
                                return mTabGridDialogCoordinator.getDialogController();
                            });

            mMediator =
                    new TabSwitcherPaneMediator(
                            mActivity,
                            resetHandler,
                            tabModelSupplier,
                            mDialogControllerSupplier,
                            containerViewModel,
                            parentView,
                            this::onTabSwitcherShown,
                            isVisibleSupplier,
                            isAnimatingSupplier,
                            onTabClickCallback,
                            new TabIndexLookup() {
                                @Override
                                public int getIndexFromTabId(@TabId int tabId) {
                                    return TabSwitcherPaneCoordinator.this.getIndexFromTabId(tabId);
                                }

                                @Override
                                public int getIndexFromTabGroupId(Token tabGroupId) {
                                    return TabSwitcherPaneCoordinator.this.getIndexFromTabGroupId(
                                            tabGroupId);
                                }
                            },
                            bottomSheetController,
                            this::addOnLayoutChangedAfterInitialScrollListener,
                            hubSearchBoxVisibilitySupplier);

            mMultiThumbnailCardProvider =
                    new MultiThumbnailCardProvider(
                            activity,
                            browserControlsStateProvider,
                            tabContentManager,
                            tabModelSupplier,
                            TabFavicon::getBitmap);

            var recyclerViewTimer = new UptimeMillisTimer();

            @DrawableRes
            int emptyImageResId =
                    DeviceFormFactor.isNonMultiDisplayContextOnTablet(activity)
                            ? R.drawable.tablet_tab_switcher_empty_state_illustration
                            : R.drawable.phone_tab_switcher_empty_state_illustration_static;
            mDataProvider =
                    TabUiFeatureUtilities.isTabUiDataVirtualizationEnabled(
                                    TabListLayoutType.GROUPED)
                            ? new GroupedTabListDataProvider(
                                    TabListDataProvider.createSingleModelListSupplier(
                                            tabModelSupplier),
                                    /* supportsGroupExpansion= */ false)
                            : null;
            TabListCoordinator tabListCoordinator =
                    new TabListCoordinator(
                            mode,
                            activity,
                            browserControlsStateProvider,
                            mModalDialogManager,
                            tabModelSupplier,
                            mMultiThumbnailCardProvider,
                            TabListLayoutType.GROUPED,
                            dataSharingTabManager,
                            getTabListItemOnClickListenerProvider(),
                            /* ungroupBarStatusHandler= */ null,
                            TabProperties.TabActionState.CLOSABLE,
                            /* selectionDelegateProvider= */ null,
                            messageManager::getPriceWelcomeMessageController,
                            parentView,
                            /* attachToParent= */ false,
                            TabComponentId.GRID_TAB_SWITCHER,
                            /* onModelTokenChange= */ null,
                            /* emptyViewParent= */ supportsEmptyState ? parentView : null,
                            supportsEmptyState ? emptyImageResId : Resources.ID_NULL,
                            supportsEmptyState
                                    ? R.string.tabswitcher_no_tabs_empty_state
                                    : Resources.ID_NULL,
                            supportsEmptyState
                                    ? R.string.tabswitcher_no_tabs_open_to_visit_different_pages
                                    : Resources.ID_NULL,
                            onTabGroupCreation,
                            /* allowDragAndDrop= */ true,
                            tabSwitcherDragHandler,
                            /* undoBarExplicitTrigger= */ null,
                            /* snackbarManager= */ null,
                            TabListEditorCoordinator.UNLIMITED_SELECTION,
                            mDataProvider);
            mTabListCoordinator = tabListCoordinator;
            TabGridItemLongPressOrchestrator.OnLongPressTabItemEventListener
                    longPressItemEventListener = this::onLongPressOnTabCard;
            tabListCoordinator.setOnLongPressTabItemEventListener(longPressItemEventListener);

            TabListRecyclerView recyclerView = tabListCoordinator.getContainerView();
            // Create a `FrameLayout` to hold both the pinned tab strip and the regular tab
            // list.
            FrameLayout layout =
                    (FrameLayout)
                            LayoutInflater.from(mActivity)
                                    .inflate(
                                            R.layout.tab_switcher_pane_layout,
                                            parentView,
                                            /* attachToParent= */ false);
            parentView.addView(layout);

            FrameLayout tabListContainer = layout.findViewById(R.id.tab_list_container);
            tabListContainer.addView(recyclerView);
            mPaneHairline = layout.findViewById(R.id.pane_hairline);

            // TODO(crbug.com/436614730): Inline the view construction once feature is launched.
            // Create and set up the pinned tab strip, and add it as a sibling of the regular tab
            // list. The pinned tab strip will be positioned above the regular tab list.
            mPinnedTabsCoordinator =
                    new PinnedTabStripCoordinator(
                            mActivity,
                            parentView,
                            tabListCoordinator,
                            mTabModelSupplier,
                            tabBookmarkerSupplier,
                            bottomSheetController,
                            modalDialogManager,
                            onTabGroupCreation);

            mContainerViewModel.set(
                    TabListContainerProperties.IS_PINNED_TAB_STRIP_ANIMATING_SUPPLIER,
                    mPinnedTabsCoordinator.getIsVisibilityAnimationRunningSupplier());

            TabListRecyclerView pinnedTabStripRecyclerView =
                    mPinnedTabsCoordinator.getPinnedTabsRecyclerView();

            FrameLayout pinnedTabsContainer = layout.findViewById(R.id.pinned_tabs_container);
            pinnedTabsContainer.addView(pinnedTabStripRecyclerView);

            maybeMakeSpaceForSearchBar();
            mActivity.registerComponentCallbacks(mComponentsCallbacks);

            if (DeviceInfo.isXr()) {
                recyclerView.setVerticalFadingEdgeEnabled(true);
                recyclerView.setFadingEdgeLength(XR_FADING_EDGE_LENGTH_PX);
            } else {
                mTabListOnScrollListener
                        .getYOffsetNonZeroSupplier()
                        .addSyncObserverAndPostIfNonNull(this::setHairlineVisibility);
            }

            recyclerView.setVisibility(View.VISIBLE);
            recyclerView.setBackgroundColor(Color.TRANSPARENT);
            recyclerView.addOnScrollListener(mTabListOnScrollListener);

            @Nullable DirectionalScrollListener searchBoxVisibilityScrollListener =
                    new DirectionalScrollListener(
                            () -> {
                                // Swipe down -> Moving towards top of list.
                                updatePinnedTabsStripOnScroll(
                                        /* shouldShowSearchBox= */ true, /* forced= */ false);
                            },
                            () -> {
                                // Swipe up -> Moving towards bottom of list.
                                updatePinnedTabsStripOnScroll(
                                        /* shouldShowSearchBox= */ false, /* forced= */ false);
                            });
            // While the DirectionalScrollListener handles continuous scrolling, this is needed
            // to notify the PinnedTabStripCoordinator of the final scroll position once a
            // fling settles, ensuring its internal state is consistent.
            RecyclerView.OnScrollListener scrollStateChangedListener =
                    new RecyclerView.OnScrollListener() {
                        @Override
                        public void onScrollStateChanged(RecyclerView recyclerView, int newState) {
                            super.onScrollStateChanged(recyclerView, newState);

                            if (newState == RecyclerView.SCROLL_STATE_IDLE) {
                                if (isAnyTabPinned()) {
                                    mPinnedTabsCoordinator.onScrolled();
                                }
                            }
                        }
                    };
            recyclerView.addOnScrollListener(searchBoxVisibilityScrollListener);
            recyclerView.addOnScrollListener(scrollStateChangedListener);

            // TODO(agrieve): mTabModelSupplier can be changed to be NonNull assuming
            // that this assumeNonNull() is not a bug.
            mObservedTabModel = assumeNonNull(mTabModelSupplier.get());
            mObservedTabModel.addObserver(mTabModelObserver);

            LinearLayout supplementaryDataContainer =
                    parentView.findViewById(R.id.supplementary_data_container);
            mContainerViewChangeProcessor =
                    PropertyModelChangeProcessor.create(
                            containerViewModel,
                            new TabListContainerViewBinder.ViewHolder(
                                    recyclerView, mPaneHairline, supplementaryDataContainer),
                            TabListContainerViewBinder::bind);
            mEdgeToEdgePadAdjuster =
                    new EdgeToEdgePadAdjuster() {
                        @Override
                        public void overrideBottomInset(int inset) {
                            mEdgeToEdgeBottomInsets = inset;
                            updateBottomPadding();
                        }

                        @Override
                        public void overrideTopInset(@Px int inset) {}

                        @Override
                        public void destroy() {}
                    };
            mEdgeToEdgeSupplier.addSyncObserverAndPostIfNonNull(
                    mOnEdgeToEdgeControllerChangedCallback);

            RecordHistogram.recordTimesHistogram(
                    "Android.TabSwitcher.SetupRecyclerView.Time",
                    recyclerViewTimer.getElapsedMillis());

            mTabListEditorManager =
                    new TabListEditorManager(
                            activity,
                            mModalDialogManager,
                            coordinatorView,
                            snackbarManager,
                            browserControlsStateProvider,
                            tabModelSupplier,
                            tabContentManager,
                            tabListCoordinator,
                            bottomSheetController,
                            onTabGroupCreation,
                            desktopWindowStateManager,
                            mEdgeToEdgeSupplier,
                            () ->
                                    mDataSharingTabManager != null
                                            ? mDataSharingTabManager.getTabGroupUiActionHandler()
                                            : null);
            mMediator.setTabListEditorControllerSupplier(
                    mTabListEditorManager.getControllerSupplier());

            mMessageManager = messageManager;
            mMessageHostDelegate = MessageHostDelegateFactory.build(tabListCoordinator);
            mMessageManager.registerMessageHostDelegate(mMessageHostDelegate);

            CollaborationService collaborationService =
                    CollaborationServiceFactory.getForProfile(profile);
            ServiceStatus serviceStatus = collaborationService.getServiceStatus();
            if (serviceStatus.isAllowedToJoin()) {
                mTabGroupLabeller =
                        new TabGroupLabeller(
                                profile,
                                mTabListCoordinator.getTabListNotificationHandler(),
                                tabModelSupplier);
            } else {
                mTabGroupLabeller = null;
            }
            mSendTabToSelfTabLabeller =
                    new SendTabToSelfTabLabeller(
                            mTabListCoordinator.getTabListNotificationHandler(), tabModelSupplier);

            mOnVisibilityChanged.onResult(
                    isVisibleSupplier.addSyncObserverAndPostIfNonNull(mOnVisibilityChanged));
            mTabModelSupplier.addSyncObserverAndPostIfNonNull(mOnTabModelChange);

            mDragObserver =
                    new DragObserver() {
                        @Override
                        public void onDragStart() {
                            // Prevent the context menu from interfering with tab dragging.
                            mIsContextMenuFocusableSupplier.set(false);
                        }

                        @Override
                        public void onDragEnd() {
                            // Restore default behavior.
                            mIsContextMenuFocusableSupplier.set(CONTEXT_MENU_FOCUSABLE);
                        }
                    };

            mIsContextMenuFocusableSupplier.addSyncObserverAndPostIfNonNull(
                    mOnContextMenuFocusableChanged);
            tabListCoordinator.addDragObserver(mDragObserver);

            if (ChromeFeatureList.sTabSwitcherGroupSuggestionsAndroid.isEnabled()) {
                if (ChromeFeatureList.isEnabled(GROUP_SUGGESTION_SERVICE)) {
                    mTabSwitcherGroupSuggestionService =
                            TabSwitcherGroupSuggestionServiceFactory.build(
                                    activity,
                                    mTabModelSupplier,
                                    profile,
                                    mTabListCoordinator,
                                    assumeNonNull(
                                            messageManager.getTabGroupSuggestionMessageService()),
                                    tabWindowManager);
                }
            }
        }
    }

    /** Destroys the coordinator. */
    @SuppressWarnings("NullAway")
    public void destroy() {
        mIsContextMenuFocusableSupplier.removeObserver(mOnContextMenuFocusableChanged);
        mTabListCoordinator.removeDragObserver(mDragObserver);
        mDragObserver = null;
        mMessageManager.removeObserver(mMessageUpdateObserver);
        PriceWelcomeMessageController priceWelcomeMessageController =
                getPriceWelcomeMessageController();
        if (priceWelcomeMessageController != null) {
            priceWelcomeMessageController.removeObserver(mPriceMessageUpdateObserver);
        }
        mMessageManager.unbind(mTabListCoordinator);
        mMessageManager.unregisterMessageHostDelegate(mMessageHostDelegate);
        mMediator.destroy();
        mTabListCoordinator.onDestroy();
        if (mDataProvider != null) mDataProvider.destroy();
        mContainerViewChangeProcessor.destroy();
        if (mTabGridDialogCoordinator != null) {
            mTabGridDialogCoordinator.destroy();
        }
        mIsVisibleSupplier.removeObserver(mOnVisibilityChanged);
        mMultiThumbnailCardProvider.destroy();
        mTabListEditorManager.destroy();
        mOnDestroyed.run();
        mEdgeToEdgeSupplier.removeObserver(mOnEdgeToEdgeControllerChangedCallback);
        if (mEdgeToEdgePadAdjuster != null && mEdgeToEdgeSupplier.get() != null) {
            mEdgeToEdgeSupplier.get().unregisterAdjuster(mEdgeToEdgePadAdjuster);
            mEdgeToEdgePadAdjuster = null;
        }
        if (mTabGroupLabeller != null) {
            mTabGroupLabeller.destroy();
        }
        mSendTabToSelfTabLabeller.destroy();
        mTabModelSupplier.removeObserver(mOnTabModelChange);
        if (mTabGroupListBottomSheetCoordinator != null) {
            mTabGroupListBottomSheetCoordinator.destroy();
        }
        mIsAnimatingSupplier.removeObserver(mShowGroupSuggestionsObserver);
        if (mTabSwitcherGroupSuggestionService != null) {
            mTabSwitcherGroupSuggestionService.destroy();
        }

        if (mObservedTabModel != null) {
            mObservedTabModel.removeObserver(mTabModelObserver);
            mObservedTabModel = null;
        }

        mPinnedTabsCoordinator.destroy();
        mActivity.unregisterComponentCallbacks(mComponentsCallbacks);
    }

    /**
     * Returns whether the touch at (x, y) (relative to the coordinator's parent view) is on an
     * interactive element.
     */
    public boolean isTouchOnInteractiveElement(float x, float y) {
        if (isEditorVisible() || isTabGridDialogVisible()) {
            return true;
        }

        TabListRecyclerView recyclerView = mTabListCoordinator.getContainerView();
        if (isTouchOnRecyclerViewItem(recyclerView, x, y)) {
            return true;
        }

        TabListRecyclerView pinnedRecyclerView = mPinnedTabsCoordinator.getPinnedTabsRecyclerView();
        return isTouchOnRecyclerViewItem(pinnedRecyclerView, x, y);
    }

    private boolean isTouchOnRecyclerViewItem(TabListRecyclerView recyclerView, float x, float y) {
        if (recyclerView == null || recyclerView.getVisibility() != View.VISIBLE) {
            return false;
        }

        int[] parentLocation = new int[2];
        mParentView.getLocationOnScreen(parentLocation);

        int[] rvLocation = new int[2];
        recyclerView.getLocationOnScreen(rvLocation);

        float rawX = x + parentLocation[0];
        float rawY = y + parentLocation[1];

        float rvX = rawX - rvLocation[0];
        float rvY = rawY - rvLocation[1];

        if (rvX < 0 || rvX > recyclerView.getWidth() || rvY < 0 || rvY > recyclerView.getHeight()) {
            return false;
        }

        return recyclerView.findChildViewUnder(rvX, rvY) != null;
    }

    private boolean isEditorVisible() {
        TabListEditorCoordinator.TabListEditorController controller =
                mTabListEditorManager.getControllerSupplier().get();
        return controller != null && controller.isVisible();
    }

    /** Post native initialization. */
    public void initWithNative() {
        try (TraceEvent _ = TraceEvent.scoped("TabSwitcherPaneCoordinator.initWithNative")) {
            Profile originalProfile = mProfileProvider.getOriginalProfile();
            mTabListCoordinator.initWithNative(originalProfile);
            mMultiThumbnailCardProvider.initWithNative(originalProfile);
        }
    }

    /** Shows the tab list editor. */
    public void showTabListEditor() {
        mTabListEditorManager.showTabListEditor();
    }

    /**
     * Resets the UI with the specified tabs.
     *
     * @param tabList The {@link TabList} to show tabs for.
     */
    public void resetWithListOfTabs(@Nullable List<Tab> tabs) {
        resetTabs(tabs, /* updateMessages= */ true);
    }

    /**
     * Shows {@code tabs} during a swipe preview. Unlike {@link #resetWithListOfTabs}, this does not
     * update message cards, because they belong to the focused pane.
     *
     * @param tabs The tabs to show, or null to clear the list.
     */
    public void showPreviewTabs(@Nullable List<Tab> tabs) {
        resetTabs(tabs, /* updateMessages= */ false);
    }

    private void resetTabs(@Nullable List<Tab> tabs, boolean updateMessages) {
        if (updateMessages) mMessageManager.beforeReset();
        // Quick mode being false here ensures the selected tab's thumbnail gets updated. With Hub
        // the TabListCoordinator no longer triggers thumbnail captures so this shouldn't guard
        // against the large amount of work that is used to.
        mTabListCoordinator.resetWithListOfTabs(
                tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        if (updateMessages) mMessageManager.afterReset(tabs == null ? 0 : tabs.size());
        mTabListOnScrollListener.postUpdate(mTabListCoordinator.getContainerView());
        if (mTabGroupLabeller != null) {
            mTabGroupLabeller.showAll();
        }
        mSendTabToSelfTabLabeller.showAll(tabs);
    }

    /** Performs soft cleanup which removes thumbnails to relieve memory usage. */
    public void softCleanup() {
        mTabListCoordinator.softCleanup();
    }

    /** Performs hard cleanup which saves price drop information. */
    public void hardCleanup() {
        // TODO(crbug.com/40946413): The pre-fork implementation resets the tab list, this seems
        // suboptimal. Consider not doing this.
        resetWithListOfTabs(null);
        mTabListCoordinator.hardCleanup();
    }

    /**
     * Scrolls so that the selected tab in the current model is in the middle of the screen or as
     * close as possible if at the start/end of the recycler view.
     */
    public void setInitialScrollIndexOffset() {
        mMediator.setInitialScrollIndexOffset();
    }

    /** Requests accessibility focus on the current tab. */
    public void requestAccessibilityFocusOnCurrentTab() {
        mMediator.requestAccessibilityFocusOnCurrentTab();
    }

    /** Returns a {@link Supplier} that provides dialog visibility information. */
    public Supplier<Boolean> getTabGridDialogVisibilitySupplier() {
        return mTabGridDialogVisibilitySupplier;
    }

    /** Provides information on whether the tab grid dialog is showing or animating. */
    public @Nullable NonNullObservableSupplier<Boolean>
            getTabGridDialogShowingOrAnimationSupplier() {
        return mTabGridDialogCoordinator != null
                ? mTabGridDialogCoordinator.getShowingOrAnimationSupplier()
                : null;
    }

    /** Provides the tab ID for the most recently swiped tab. */
    public NonNullObservableSupplier<Integer> getRecentlySwipedTabIdSupplier() {
        return mTabListCoordinator.getRecentlySwipedTabSupplier();
    }

    /** Returns whether the TabListEditor needs a clean up. */
    public boolean doesTabListEditorNeedCleanup() {
        @Nullable TabListEditorController controller = mMediator.getTabListEditorController();
        return controller != null && controller.needsCleanUp();
    }

    /** Returns a {@link TabSwitcherCustomViewManager.Delegate} for supplying custom views. */
    public TabSwitcherCustomViewManager.@Nullable Delegate
            getTabSwitcherCustomViewManagerDelegate() {
        return mMediator;
    }

    /** Indicates whether any animator for the {@link TabListRecyclerView} is running. */
    public @Nullable NonNullObservableSupplier<Boolean> getIsRecyclerViewAnimatorRunning() {
        TabListRecyclerView containerView = mTabListCoordinator.getContainerView();
        if (containerView == null) {
            return null;
        }
        return containerView.getIsAnimatorRunningSupplier();
    }

    /** Returns the number of elements in the tab switcher's tab list model. */
    public int getTabSwitcherTabListModelSize() {
        return mTabListCoordinator.getTabListModelSize();
    }

    /** Set the tab switcher's RecyclerViewPosition. */
    public void setTabSwitcherRecyclerViewPosition(RecyclerViewPosition position) {
        mTabListCoordinator.setRecyclerViewPosition(position);
    }

    /**
     * @param tabId The tab ID to get a rect for.
     * @return a {@link Rect} for the tab's thumbnail (may be an empty rect if the tab is not
     *     found).
     */
    public Rect getTabThumbnailRect(int tabId) {
        TabGridDialogCoordinator dialogCoordinator = mTabGridDialogCoordinator;
        if (dialogCoordinator != null && dialogCoordinator.isVisible()) {
            return dialogCoordinator.getTabThumbnailRect(tabId);
        }
        return mTabListCoordinator.getTabThumbnailRect(tabId);
    }

    /** Returns the {@link Rect} of the recyclerview in global coordinates. */
    public Size getThumbnailSize() {
        TabGridDialogCoordinator dialogCoordinator = mTabGridDialogCoordinator;
        if (dialogCoordinator != null && dialogCoordinator.isVisible()) {
            return dialogCoordinator.getThumbnailSize();
        }
        return mTabListCoordinator.getThumbnailSize();
    }

    /**
     * @param tabId The tab ID whose view to wait for.
     * @param r A runnable to be executed on the next layout pass or immediately if one is not
     *     scheduled.
     */
    public void waitForLayoutWithTab(int tabId, Runnable r) {
        TabGridDialogCoordinator dialogCoordinator = mTabGridDialogCoordinator;
        if (dialogCoordinator != null && dialogCoordinator.isVisible()) {
            dialogCoordinator.waitForLayoutWithTab(tabId, r);
            return;
        }
        mTabListCoordinator.waitForLayoutWithTab(tabId, r);
    }

    /**
     * Scrolls to the specified group and animates open a dialog. It is the caller's responsibility
     * to ensure that this pane is showing before calling this.
     *
     * @param tabGroupId The tab group ID of the group.
     */
    public void requestOpenTabGroupDialog(Token tabGroupId) {
        mMediator.openTabGroupDialog(tabGroupId, /* shouldScroll= */ true);
    }

    /** Returns the range (inclusive) of visible view indexes. */
    public @Nullable Pair<Integer, Integer> getVisibleRange() {
        return mGetVisibleIndex == null ? null : mGetVisibleIndex.get();
    }

    /** Returns the root view at a given index. */
    public @Nullable View getViewByIndex(int viewIndex) {
        return mFetchViewByIndex == null ? null : mFetchViewByIndex.apply(viewIndex);
    }

    /** Returns a nested supplier for the scrolling state of the view. */
    public OneshotSupplier<MonotonicObservableSupplier<Boolean>> getIsScrollingSupplier() {
        return mIsScrollingSupplier;
    }

    /**
     * Sets the content sensitivity on the recycler view of the tab switcher.
     *
     * @param contentIsSensitive True if the tab switcher is sensitive.
     */
    public void setTabSwitcherContentSensitivity(boolean contentIsSensitive) {
        mContainerViewModel.set(
                TabListContainerProperties.IS_CONTENT_SENSITIVE, contentIsSensitive);
    }

    /** Returns whether the search box animation is manual. */
    NonNullObservableSupplier<Boolean> getManualSearchBoxAnimationSupplier() {
        return mManualSearchBoxAnimationSupplier;
    }

    /** Returns a fraction for the manual search box animation. */
    NonNullObservableSupplier<Float> getSearchBoxVisibilityFractionSupplier() {
        return mSearchBoxVisibilityFractionSupplier;
    }

    @Override
    public @BackPressResult int handleBackPress() {
        return mMediator.handleBackPress();
    }

    @Override
    public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
        return mMediator.getHandleBackPressChangedSupplier();
    }

    @VisibleForTesting
    @Nullable CancelLongPressTabItemEventListener onLongPressOnTabCard(
            TabGridContextMenuCoordinator tabGridContextMenuCoordinator,
            TabListGroupMenuCoordinator tabListGroupMenuCoordinator,
            @TabId int tabId,
            @Nullable View cardView) {
        TabModel tabModel = mTabModelSupplier.get();
        assumeNonNull(tabModel);
        Tab tab = tabModel.getTabById(tabId);
        if (tab == null || cardView == null) {
            return null;
        }

        ViewRectProvider viewRectProvider =
                new ViewRectProvider(cardView, TabGridViewRectUpdater::new);
        Token groupId = TabGroupId.toOptionalToken(tab.getTabGroupId());
        boolean focusable = mIsContextMenuFocusableSupplier.get();
        if (groupId != null) {
            tabListGroupMenuCoordinator.showMenu(viewRectProvider, groupId, focusable);
            return tabListGroupMenuCoordinator::dismiss;
        } else {
            tabGridContextMenuCoordinator.showMenu(viewRectProvider, tabId, focusable);
            RecordUserAction.record("TabSwitcher.ContextMenu");
            return tabGridContextMenuCoordinator::dismiss;
        }
    }

    private void onContextMenuFocusableChanged(boolean focusable) {
        if (mContextMenuCoordinator == null) {
            boolean isTabModelIncognito = assumeNonNull(mTabModelSupplier.get()).isOffTheRecord();
            RecordHistogram.recordBooleanHistogram(
                    "Android.TabSwitcher.NullContextMenuCoordinatorIsIncognito",
                    isTabModelIncognito);
            return;
        }
        mContextMenuCoordinator.setMenuFocusable(focusable);
    }

    private boolean isTabGridDialogVisible() {
        return mTabGridDialogCoordinator == null ? false : mTabGridDialogCoordinator.isVisible();
    }

    private void onTabSwitcherShown() {
        if (ChromeFeatureList.sTabSwitcherGroupSuggestionsAndroid.isEnabled()
                && mTabSwitcherGroupSuggestionService != null) {
            recordGroupSuggestionHistogram(SuggestionUiEvent.TAB_SWITCHER_OPENED);
            mIsAnimatingSupplier.removeObserver(mShowGroupSuggestionsObserver);
            mIsAnimatingSupplier.addSyncObserver(mShowGroupSuggestionsObserver);
        }

        mTabListCoordinator.attachEmptyView();
    }

    private void onIsAnimatingChangedForGroupSuggestions(boolean isAnimating) {
        if (isAnimating) return;

        mIsAnimatingSupplier.removeObserver(mShowGroupSuggestionsObserver);
        assert mTabSwitcherGroupSuggestionService != null;
        if (ChromeFeatureList.sTabSwitcherGroupSuggestionsTestModeAndroid.isEnabled()) {
            mTabSwitcherGroupSuggestionService.forceTabGroupSuggestion();
        } else {
            mTabSwitcherGroupSuggestionService.maybeShowSuggestions();
        }
    }

    @VisibleForTesting
    @Nullable View getTabGridDialogAnimationSourceView(Token tabGroupId) {
        // Returning null causes the animation to be a fade.
        // Do so if we are animating to show or hide the HubLayout or this is a low end device.
        if (mIsAnimatingSupplier.get() || SysUtils.isLowEndDevice()) return null;

        TabListCoordinator coordinator = mTabListCoordinator;
        int index = coordinator.getIndexFromTabGroupId(tabGroupId);
        if (index == TabModel.INVALID_TAB_INDEX) return null;

        ViewHolder sourceViewHolder =
                coordinator.getContainerView().findViewHolderForAdapterPosition(index);
        // If the view holder is off-screen or recycled, return null so the dialog uses a basic
        // fade animation instead of zooming from an unattached view.
        return sourceViewHolder == null ? null : sourceViewHolder.itemView;
    }

    private void onVisibilityChanged(boolean visible) {
        PriceWelcomeMessageController priceWelcomeMessageController =
                getPriceWelcomeMessageController();
        if (visible) {
            mMessageManager.bind(
                    mTabListCoordinator,
                    mParentView,
                    /* priceWelcomeMessageReviewActionProvider= */ mMediator,
                    mMediator::onTabSelecting);
            mMessageManager.addObserver(mMessageUpdateObserver);
            if (priceWelcomeMessageController != null) {
                priceWelcomeMessageController.addObserver(mPriceMessageUpdateObserver);
            }
            updateBottomPadding();
            mTabListCoordinator.prepareTabListView();
        } else {
            mMessageManager.removeObserver(mMessageUpdateObserver);
            if (priceWelcomeMessageController != null) {
                priceWelcomeMessageController.removeObserver(mPriceMessageUpdateObserver);
            }
            mMessageManager.unbind(mTabListCoordinator);
            updateBottomPadding();
            mTabListCoordinator.postHiding();

            mIsAnimatingSupplier.removeObserver(mShowGroupSuggestionsObserver);
            if (mTabSwitcherGroupSuggestionService != null) {
                mTabSwitcherGroupSuggestionService.clearSuggestions();
            }
        }
    }

    private TabListItemOnClickListenerProvider getTabListItemOnClickListenerProvider() {
        return mMediator;
    }

    private @Nullable PriceWelcomeMessageController getPriceWelcomeMessageController() {
        return mMessageManager.getPriceWelcomeMessageController();
    }

    private @Nullable CancelLongPressTabItemEventListener onLongPressOnTabCard(
            int tabId, @Nullable View cardView) {
        assert mContextMenuCoordinator != null;
        return onLongPressOnTabCard(
                mContextMenuCoordinator,
                assumeNonNull(mTabListCoordinator.getTabListGroupMenuCoordinator()),
                tabId,
                cardView);
    }

    private void onEdgeToEdgeControllerChanged(
            @Nullable EdgeToEdgeController newController,
            @Nullable EdgeToEdgeController oldController) {
        if (oldController != null) {
            oldController.unregisterAdjuster(assumeNonNull(mEdgeToEdgePadAdjuster));
        }
        if (newController != null && mEdgeToEdgePadAdjuster != null) {
            newController.registerAdjuster(mEdgeToEdgePadAdjuster);
        }
    }

    /** Prepares the tab switcher for hiding by detaching observers before exit animation. */
    void prepareHiding() {
        mTabListCoordinator.prepareHiding();
    }

    void showQuickDeleteAnimation(Runnable onAnimationEnd, List<Tab> tabs) {
        Runnable onAnimEnd =
                () -> {
                    onAnimationEnd.run();
                    // Update the pinned tabs bar, as there might be movement of items in the
                    // recycler view.
                    mPinnedTabsCoordinator.onScrolled();
                };
        mTabListCoordinator.showQuickDeleteAnimation(onAnimEnd, tabs);

        // Reveal the search bar if needed.
        updatePinnedTabsStripOnScroll(/* shouldShowSearchBox= */ true, /* forced= */ false);
    }

    /**
     * Returns the tab group ID of the tab group card at the given view index, or null if the card
     * at that index is not a tab group.
     *
     * @param viewIndex The view index in the recycler view.
     * @return The {@link Token} tab group ID or null.
     */
    @Nullable Token getTabGroupIdForIndex(int viewIndex) {
        return mTabListCoordinator.getTabGroupIdForIndex(viewIndex);
    }

    private int getIndexFromTabId(@TabId int tabId) {
        return mTabListCoordinator.getIndexFromTabId(tabId);
    }

    private int getIndexFromTabGroupId(Token tabGroupId) {
        return mTabListCoordinator.getIndexFromTabGroupId(tabGroupId);
    }

    private void updateBottomPadding() {
        mContainerViewModel.set(
                TabListContainerProperties.IS_CLIP_TO_PADDING, mEdgeToEdgeBottomInsets == 0);
        mContainerViewModel.set(TabListContainerProperties.BOTTOM_PADDING, mEdgeToEdgeBottomInsets);
    }

    private void onTabModelChange(TabModel tabModel) {
        if (mObservedTabModel != tabModel) {
            if (mObservedTabModel != null) {
                mObservedTabModel.removeObserver(mTabModelObserver);
            }
            mObservedTabModel = tabModel;
            mObservedTabModel.addObserver(mTabModelObserver);
        }

        if (mTabGroupListBottomSheetCoordinator != null) {
            mTabGroupListBottomSheetCoordinator.destroy();
        }

        TabGroupCreationDialogManager tabGroupCreationDialogManager =
                new TabGroupCreationDialogManager(
                        mActivity, mModalDialogManager, mOnTabGroupCreation);

        Profile profile = tabModel.getProfile();
        if (profile == null) return;

        mTabGroupListBottomSheetCoordinator =
                new TabGroupListBottomSheetCoordinator(
                        mActivity,
                        profile,
                        tabGroupId ->
                                tabGroupCreationDialogManager.showDialog(
                                        tabGroupId.getToken(), tabModel),
                        /* tabMovedCallback= */ null,
                        tabModel,
                        mBottomSheetController,
                        /* supportsShowNewGroup= */ true,
                        /* destroyOnHide= */ false,
                        /* windowAndroid= */ null,
                        mDataSharingTabManager != null
                                ? mDataSharingTabManager.getTabGroupUiActionHandler()
                                : null);

        ShowTabListEditor showTabListEditor =
                tabId -> {
                    mTabListEditorManager.showTabListEditor();
                    TabListEditorController tabListEditorController =
                            mTabListEditorManager.getControllerSupplier().get();
                    if (tabListEditorController != null) {
                        tabListEditorController.selectTabs(
                                Set.of(TabListEditorItemSelectionId.createTabId(tabId)));
                    }
                };
        mContextMenuCoordinator =
                TabGridContextMenuCoordinator.createContextMenuCoordinator(
                        mActivity,
                        mTabBookmarkerSupplier,
                        tabModel,
                        mTabGroupListBottomSheetCoordinator,
                        tabGroupCreationDialogManager,
                        mShareDelegateSupplier,
                        showTabListEditor);
        if (mPaneHairline != null) {
            mPaneHairline.setImageTintList(
                    ColorStateList.valueOf(
                            TabUiThemeProvider.getPaneHairlineColor(
                                    mActivity, profile.isIncognitoBranded())));
        }
    }

    private void addOnLayoutChangedAfterInitialScrollListener() {
        TabListRecyclerView containerView = mTabListCoordinator.getContainerView();
        containerView.addOnLayoutChangeListener(mOnLayoutChangedAfterInitialScrollListener);
        containerView.post(
                () ->
                        updatePinnedTabsStripOnScroll(
                                /* shouldShowSearchBox= */ true, /* forced= */ true));
    }

    private void updatePinnedTabsStripOnScroll(boolean shouldShowSearchBox, boolean forced) {
        mPinnedTabsCoordinator.onScrolled();
        if (shouldShowSearchBox || mPinnedTabsCoordinator.isPinnedTabsBarVisible()) {
            mMediator.maybeTranslatePinnedStrip(shouldShowSearchBox, forced);
        }
    }

    private void maybeMakeSpaceForSearchBar() {
        Configuration config = mActivity.getResources().getConfiguration();
        boolean isTabletOrLandscape = HubUtils.isScreenWidthTablet(config.screenWidthDp);
        mMediator.setIsTabletOrLandscape(isTabletOrLandscape);
        if (isTabletOrLandscape) {
            mMediator.maybeTranslatePinnedStrip(
                    /* shouldShowSearchBox= */ false, /* forced= */ true);
        } else {
            mMediator.maybeTranslatePinnedStrip(
                    /* shouldShowSearchBox= */ true, /* forced= */ true);
        }
    }

    private boolean isAnyTabPinned() {
        return assumeNonNull(mTabModelSupplier.get()).getPinnedTabsCount() > 0;
    }

    private void setHairlineVisibility(boolean isYOffsetNonZero) {
        if (mPaneHairline != null) {
            mContainerViewModel.set(
                    TabListContainerProperties.IS_NON_ZERO_Y_OFFSET, isYOffsetNonZero);
        }
    }

    /** Returns the container view property model for testing. */
    PropertyModel getContainerViewModelForTesting() {
        return mContainerViewModel;
    }

    /** Returns the dialog controller for testing. */
    @Nullable DialogController getTabGridDialogControllerForTesting() {
        return mDialogControllerSupplier.get();
    }

    /** Return the Edge to edge pad adjuster. */
    EdgeToEdgePadAdjuster getEdgeToEdgePadAdjusterForTesting() {
        return mEdgeToEdgePadAdjuster;
    }

    PinnedTabStripCoordinator getPinnedTabsCoordinatorForTesting() {
        return mPinnedTabsCoordinator;
    }

    /* package */ @Nullable TabGridDialogCoordinator getTabGridDialogCoordinatorForTesting() {
        return mTabGridDialogCoordinator;
    }

    public ComponentCallbacks getComponentsCallbacksForTesting() {
        return mComponentsCallbacks;
    }
}
