// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.ANIMATE_SUPPLEMENTARY_CONTAINER;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.BLOCK_TOUCH_INPUT;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.FOCUS_TAB_INDEX_FOR_ACCESSIBILITY;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.INITIAL_SCROLL_INDEX;

import android.content.Context;
import android.content.res.Configuration;
import android.view.View;
import android.view.ViewGroup;

import org.chromium.base.Callback;
import org.chromium.base.Token;
import org.chromium.base.ValueChangedCallback;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.hub.HubUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab_ui.TabSwitcherCustomViewManager;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tasks.tab_management.PriceMessageService.PriceWelcomeMessageReviewActionProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabActionButtonData.TabActionButtonType;
import org.chromium.chrome.browser.tasks.tab_management.TabGridDialogMediator.DialogController;
import org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.SupplementaryContainerAnimationMetadata;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.TabListEditorController;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListItemOnClickListenerProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.util.motion.MotionEventInfo;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;
import java.util.function.Supplier;

/** Mediator for {@link TabSwitcherPaneCoordinator}. */
@NullMarked
public class TabSwitcherPaneMediator
        implements TabListItemOnClickListenerProvider,
                PriceWelcomeMessageReviewActionProvider,
                TabSwitcherCustomViewManager.Delegate,
                BackPressHandler {
    private final SettableNonNullObservableSupplier<Boolean> mBackPressChangedSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mIsDialogVisibleSupplier =
            ObservableSuppliers.createNonNull(false);
    private final TabActionListener mTabGridDialogOpener =
            new TabActionListener() {
                @Override
                public void run(View view, int tabId, @Nullable MotionEventInfo triggeringMotion) {
                    Tab tab = assumeNonNull(mTabModelSupplier.get()).getTabById(tabId);
                    openTabGroupDialog(
                            tab != null ? TabGroupId.toOptionalToken(tab.getTabGroupId()) : null,
                            /* shouldScroll= */ false);
                    RecordUserAction.record("TabGridDialog.ExpandedFromSwitcher");
                }

                @Override
                public void run(
                        View view, String syncId, @Nullable MotionEventInfo triggeringMotion) {
                    // Intentional no-op.
                }
            };
    private final Callback<TabModel> mOnTabModelChanged =
            new ValueChangedCallback<>(this::onTabModelChanged);
    private final Callback<Boolean> mOnDialogShowingOrAnimatingCallback =
            this::onDialogShowingOrAnimatingChanged;

    private final TabModelObserver mTabModelObserver =
            new TabModelObserver() {
                @Override
                public void tabClosureUndone(Tab tab) {
                    notifyBackPressStateChangedInternal();
                }

                @Override
                public void onFinishingTabClosure(Tab tab, @TabClosingSource int closingSource) {
                    // If tab is closed by the site itself rather than user's input,
                    // onTabClosePending & tabClosureCommitted won't be called.
                    notifyBackPressStateChangedInternal();
                }

                @Override
                public void tabRemoved(Tab tab) {
                    notifyBackPressStateChangedInternal();
                }

                @Override
                public void onTabClosePending(
                        List<Tab> tabs, boolean isAllTabs, @TabClosingSource int closingSource) {
                    notifyBackPressStateChangedInternal();
                }

                @Override
                public void restoreCompleted() {
                    // The tab model just finished restoring. If this pane is visible we should try
                    // to show tabs. `resetWithListOfTabs` will handle any necessary state
                    // complexity
                    // such as incognito reauth.
                    showTabsIfVisible();
                }
            };

    private final BottomSheetObserver mBottomSheetObserver =
            new BottomSheetObserver() {
                @Override
                public void onSheetOpened(@StateChangeReason int reason) {
                    suppressAccessibility(true);
                }

                @Override
                public void onSheetClosed(@StateChangeReason int reason) {
                    suppressAccessibility(false);
                }
            };

    private final Callback<Boolean> mOnAnimatingChanged = this::onAnimatingChanged;
    private final Callback<Boolean> mOnVisibilityChanged = this::onVisibilityChanged;
    private final Callback<Boolean> mNotifyBackPressedCallback =
            _ -> notifyBackPressStateChangedInternal();

    /** Interface for getting scroll positions of tabs. */
    public interface TabIndexLookup {
        /**
         * Returns the scroll position of a tab or tab group from its tab ID in the
         * TabListRecyclerView.
         *
         * @param tabId The ID of the tab to look up.
         */
        int getIndexFromTabId(@TabId int tabId);

        /**
         * Returns the scroll position of a tab group from its tab group ID in the
         * TabListRecyclerView.
         *
         * @param tabGroupId The ID of the tab group to look up.
         */
        int getIndexFromTabGroupId(Token tabGroupId);
    }

    private final Context mContext;
    private final TabSwitcherResetHandler mResetHandler;
    private final MonotonicObservableSupplier<TabModel> mTabModelSupplier;
    private final LazyOneshotSupplier<DialogController> mTabGridDialogControllerSupplier;
    private final PropertyModel mContainerViewModel;
    private final ViewGroup mContainerView;
    private final NonNullObservableSupplier<Boolean> mIsVisibleSupplier;
    private final NonNullObservableSupplier<Boolean> mIsAnimatingSupplier;
    private final Runnable mOnTabSwitcherShown;
    private final Callback<Integer> mOnTabClickCallback;
    private final TabIndexLookup mTabIndexLookup;
    private final BottomSheetController mBottomSheetController;
    private final Runnable mAddOnLayoutChangedAfterInitialScrollListener;
    private @Nullable MonotonicObservableSupplier<TabListEditorController>
            mTabListEditorControllerSupplier;
    private final SettableNonNullObservableSupplier<Boolean> mHubSearchBoxVisibilitySupplier;
    private @Nullable NonNullObservableSupplier<Boolean>
            mCurrentTabListEditorControllerBackSupplier;
    private @Nullable View mCustomView;
    private @Nullable Runnable mCustomViewBackPressRunnable;

    private boolean mTryToShowOnFilterChanged;

    /**
     * @param context The context for retrieving resources.
     * @param resetHandler The reset handler for updating the {@link TabListCoordinator}.
     * @param tabModelSupplier The supplier of the {@link TabModel}. This should usually only ever
     *     be set once.
     * @param tabGridDialogControllerSupplier The supplier of the {@link DialogController}.
     * @param containerViewModel The {@link PropertyModel} for the {@link TabListRecyclerView}.
     * @param containerView The view that hosts the {@link TabListRecyclerView}.
     * @param onTabSwitcherShown Runnable executed once the view becomes visible.
     * @param isVisibleSupplier Supplier for visibility of the pane.
     * @param isAnimatingSupplier Supplier for when the pane is animating in or out of visibility.
     * @param onTabClickCallback Callback to invoke when a tab is clicked.
     * @param tabIndexLookup Lookup for scroll position from tab ID.
     * @param bottomSheetController The {@link BottomSheetController} for the current activity.
     * @param addOnLayoutChangedAfterInitialScrollListener Runnable that adds a listener after an
     *     initial scroll event.
     * @param hubSearchBoxVisibilitySupplier Supplier to control the visibility of the Hub search
     *     box.
     */
    public TabSwitcherPaneMediator(
            Context context,
            TabSwitcherResetHandler resetHandler,
            MonotonicObservableSupplier<TabModel> tabModelSupplier,
            LazyOneshotSupplier<DialogController> tabGridDialogControllerSupplier,
            PropertyModel containerViewModel,
            ViewGroup containerView,
            Runnable onTabSwitcherShown,
            NonNullObservableSupplier<Boolean> isVisibleSupplier,
            NonNullObservableSupplier<Boolean> isAnimatingSupplier,
            Callback<Integer> onTabClickCallback,
            TabIndexLookup tabIndexLookup,
            BottomSheetController bottomSheetController,
            Runnable addOnLayoutChangedAfterInitialScrollListener,
            SettableNonNullObservableSupplier<Boolean> hubSearchBoxVisibilitySupplier) {
        mContext = context;
        mResetHandler = resetHandler;
        mTabIndexLookup = tabIndexLookup;
        mOnTabClickCallback = onTabClickCallback;
        mTabModelSupplier = tabModelSupplier;
        var tabModel = mTabModelSupplier.addSyncObserverAndPostIfNonNull(mOnTabModelChanged);
        mTryToShowOnFilterChanged = tabModel == null || !tabModel.isTabStateInitialized();

        mTabGridDialogControllerSupplier = tabGridDialogControllerSupplier;
        tabGridDialogControllerSupplier.onAvailable(
                tabGridDialogController -> {
                    tabGridDialogController
                            .getHandleBackPressChangedSupplier()
                            .addSyncObserverAndPostIfNonNull(mNotifyBackPressedCallback);
                    tabGridDialogController
                            .getShowingOrAnimationSupplier()
                            .addSyncObserverAndPostIfNonNull(mOnDialogShowingOrAnimatingCallback);
                });

        mContainerViewModel = containerViewModel;
        // TODO(crbug.com/40946413): Remove the containerView dependency. It is only used for adding
        // and
        // removing custom views for incognito reauth and it breaks the intended encapsulation of
        // views not being accessible to the mediator.
        mContainerView = containerView;
        mOnTabSwitcherShown = onTabSwitcherShown;

        mIsVisibleSupplier = isVisibleSupplier;
        isVisibleSupplier.addSyncObserverAndPostIfNonNull(mOnVisibilityChanged);
        mIsAnimatingSupplier = isAnimatingSupplier;
        isAnimatingSupplier.addSyncObserverAndPostIfNonNull(mOnAnimatingChanged);
        mBottomSheetController = bottomSheetController;
        mBottomSheetController.addObserver(mBottomSheetObserver);
        mAddOnLayoutChangedAfterInitialScrollListener =
                addOnLayoutChangedAfterInitialScrollListener;
        mHubSearchBoxVisibilitySupplier = hubSearchBoxVisibilitySupplier;

        notifyBackPressStateChangedInternal();
    }

    /** Destroys the mediator unregistering all its observers. */
    public void destroy() {
        hideDialogs();
        mTabModelSupplier.removeObserver(mOnTabModelChanged);
        removeTabModelObserver(mTabModelSupplier.get());

        mIsVisibleSupplier.removeObserver(mOnVisibilityChanged);
        mIsAnimatingSupplier.removeObserver(mOnAnimatingChanged);
        mBottomSheetController.removeObserver(mBottomSheetObserver);
        DialogController controller = getTabGridDialogController();
        if (controller != null) {
            controller
                    .getHandleBackPressChangedSupplier()
                    .removeObserver(mNotifyBackPressedCallback);
            controller
                    .getShowingOrAnimationSupplier()
                    .removeObserver(mOnDialogShowingOrAnimatingCallback);
        }
        if (mCurrentTabListEditorControllerBackSupplier != null) {
            mCurrentTabListEditorControllerBackSupplier.removeObserver(mNotifyBackPressedCallback);
        }
    }

    /** Returns a supplier that indicates whether any dialogs are visible. */
    public NonNullObservableSupplier<Boolean> getIsDialogVisibleSupplier() {
        return mIsDialogVisibleSupplier;
    }

    /** Requests accessibility focus on the currently selected tab. */
    public void requestAccessibilityFocusOnCurrentTab() {
        mContainerViewModel.set(FOCUS_TAB_INDEX_FOR_ACCESSIBILITY, getCurrentTabIndexInModel());
    }

    /** Scrolls to the currently selected tab. */
    public void setInitialScrollIndexOffset() {
        scrollToTab(getCurrentTabIndexInModel());
    }

    @Override
    public @BackPressResult int handleBackPress() {
        TabListEditorController editorController = getTabListEditorController();
        if (editorController != null && editorController.handleBackPressed()) {
            return BackPressResult.SUCCESS;
        }
        if (mCustomViewBackPressRunnable != null) {
            mCustomViewBackPressRunnable.run();
            return BackPressResult.SUCCESS;
        }

        if (mIsAnimatingSupplier.get()) {
            // crbug.com/40063303: intentionally do nothing to wait for tab-to-GTS transition to be
            // finished. Note this has to be before following if-branch since during transition, the
            // container is still invisible. On tablet, the translation transition replaces the
            // tab-to-GTS (expand/shrink) animation, which does not suffer from the same issue.
            return BackPressResult.SUCCESS;
        }

        if (!mIsVisibleSupplier.get()) {
            assert false : "Invisible container backpress should be handled.";
            return BackPressResult.FAILURE;
        }

        DialogController controller = getTabGridDialogController();
        if (controller != null && controller.handleBackPressed()) {
            return BackPressResult.SUCCESS;
        }

        // The signal to select a tab and exit is handled at the pane level.

        return BackPressResult.FAILURE;
    }

    @Override
    public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
        return mBackPressChangedSupplier;
    }

    @Override
    public @Nullable TabActionListener onTabGroupClicked(Tab tab) {
        if (!ableToOpenDialog(tab)) return null;
        return mTabGridDialogOpener;
    }

    @Override
    public @Nullable TabActionListener onTabGroupClicked(String syncId) {
        // Intentional no-op.
        return null;
    }

    @Override
    public void onTabSelecting(int tabId) {
        mOnTabClickCallback.onResult(tabId);
    }

    @Override
    public @Nullable Boolean isTabGroupSelected(Tab tab, PropertyModel model) {
        return null;
    }

    @Override
    public @Nullable TabActionButtonData getTabGroupActionButtonData(
            Tab tab,
            PropertyModel model,
            Supplier<TabActionListener> defaultOverflowListenerSupplier) {
        return new TabActionButtonData(
                TabActionButtonType.OVERFLOW, defaultOverflowListenerSupplier.get());
    }

    @Override
    public void scrollToTab(int tabIndexInModel) {
        mAddOnLayoutChangedAfterInitialScrollListener.run();
        mContainerViewModel.set(INITIAL_SCROLL_INDEX, tabIndexInModel);
    }

    /**
     * Scrolls to a given tab group by group ID.
     *
     * @param tabGroupId The group ID of the tab group to scroll to.
     */
    public void scrollToTabGroup(Token tabGroupId) {
        int index = mTabIndexLookup.getIndexFromTabGroupId(tabGroupId);
        if (index == TabModel.INVALID_TAB_INDEX) return;

        scrollToTab(index);
    }

    @Override
    public void addCustomView(
            View customView, @Nullable Runnable backPressRunnable, boolean clearTabList) {
        assert mCustomView == null : "Only one custom view may be showing at a time.";

        hideDialogs();

        if (clearTabList) {
            mResetHandler.resetWithListOfTabs(null);
        }

        mContainerView.addView(customView);
        mCustomView = customView;
        mCustomViewBackPressRunnable = backPressRunnable;
        notifyBackPressStateChangedInternal();
    }

    @Override
    public void removeCustomView(View customView) {
        assert mCustomView != null : "No custom view client has added a view.";
        mContainerView.removeView(customView);
        mCustomView = null;
        mCustomViewBackPressRunnable = null;
        notifyBackPressStateChangedInternal();
    }

    void setTabListEditorControllerSupplier(
            MonotonicObservableSupplier<TabListEditorController> tabListEditorControllerSupplier) {
        assert mTabListEditorControllerSupplier == null
                : "setTabListEditorControllerSupplier should be called only once.";
        mTabListEditorControllerSupplier = tabListEditorControllerSupplier;
        mCurrentTabListEditorControllerBackSupplier =
                tabListEditorControllerSupplier.createTransitiveNonNull(
                        false, BackPressHandler::getHandleBackPressChangedSupplier);
        mCurrentTabListEditorControllerBackSupplier.addSyncObserverAndPostIfNonNull(
                mNotifyBackPressedCallback);
    }

    void hideDialogs() {
        DialogController controller = getTabGridDialogController();
        if (controller != null) {
            controller.hideDialog(false);
        }
        TabListEditorController editorController = getTabListEditorController();
        if (editorController != null && editorController.isVisible()) {
            editorController.hide();
        }
    }

    /** Sets the visibility of the Hub search box. */
    void setHubSearchBoxVisibility(boolean isVisible) {
        mHubSearchBoxVisibilitySupplier.set(isVisible);
    }

    /** Translates the pinned strip to make space for the search box. */
    void maybeTranslatePinnedStrip(boolean shouldShowSearchBox, boolean forced) {
        Configuration config = mContext.getResources().getConfiguration();
        boolean isTabletOrLandscape = HubUtils.isScreenWidthTablet(config.screenWidthDp);
        boolean shouldShow = shouldShowSearchBox && !isTabletOrLandscape;

        mContainerViewModel.set(
                ANIMATE_SUPPLEMENTARY_CONTAINER,
                new SupplementaryContainerAnimationMetadata(shouldShow, forced));
    }

    /**
     * Adds or removes the search box space.
     *
     * @param isTabletOrLandscape Whether the device is a tablet or landscape.
     */
    void setIsTabletOrLandscape(boolean isTabletOrLandscape) {
        mContainerViewModel.set(
                TabListContainerProperties.IS_TABLET_OR_LANDSCAPE, isTabletOrLandscape);
    }

    private boolean ableToOpenDialog(Tab tab) {
        TabModel tabModel = mTabModelSupplier.get();
        assumeNonNull(tabModel);
        return tabModel.isIncognito() == tab.isIncognito() && tabModel.isTabInTabGroup(tab);
    }

    /**
     * Opens the tab group dialog for the given tab group ID.
     *
     * @param tabGroupId The tab group ID of the group to show.
     * @param shouldScroll Whether to scroll to the group's card before opening the dialog.
     */
    public void openTabGroupDialog(@Nullable Token tabGroupId, boolean shouldScroll) {
        List<Tab> tabsInGroup =
                assumeNonNull(mTabModelSupplier.get())
                        .getTabsInGroup(TabGroupId.fromOptionalToken(tabGroupId));
        if (tabsInGroup.isEmpty()) {
            tabsInGroup = null;
        } else if (shouldScroll) {
            scrollToTabGroup(assumeNonNull(tabGroupId));
        }
        assumeNonNull(mTabGridDialogControllerSupplier.get()).resetWithListOfTabs(tabsInGroup);
    }

    private void notifyBackPressStateChangedInternal() {
        if (!mIsVisibleSupplier.get()) return;

        mIsDialogVisibleSupplier.set(isDialogVisible());
        mBackPressChangedSupplier.set(shouldInterceptBackPress());
    }

    private boolean isDialogVisible() {
        TabListEditorController editorController = getTabListEditorController();
        if (editorController != null && editorController.isVisible()) {
            return true;
        }
        DialogController dialogController = getTabGridDialogController();
        if (dialogController != null && dialogController.isVisible()) {
            return true;
        }
        return false;
    }

    private boolean shouldInterceptBackPress() {
        if (isDialogVisible()) return true;
        if (mCustomViewBackPressRunnable != null) return true;

        // TODO(crbug.com/40946413) consider restricting to grid + phone only.
        if (mIsAnimatingSupplier.get()) return true;

        // TODO(crbug.com/40946413): Figure out whether we care about tab selection/start surface
        // here.
        return false;
    }

    @Nullable TabListEditorController getTabListEditorController() {
        return mTabListEditorControllerSupplier == null
                ? null
                : mTabListEditorControllerSupplier.get();
    }

    private @Nullable DialogController getTabGridDialogController() {
        var supplier = mTabGridDialogControllerSupplier;
        return !supplier.hasValue() ? null : supplier.get();
    }

    private void removeTabModelObserver(@Nullable TabModel tabModel) {
        if (tabModel == null) return;

        tabModel.removeObserver(mTabModelObserver);
    }

    private void onTabModelChanged(TabModel newTabModel, @Nullable TabModel oldTabModel) {
        removeTabModelObserver(oldTabModel);

        if (newTabModel != null) {
            newTabModel.addObserver(mTabModelObserver);
            // The tab model may already be restored and `restoreCompleted` will be skipped, but
            // this pane is visible. To avoid an empty state, try to show tabs now.
            // `resetWithListOfTabs` will skip in the case the tab model is not initialized so this
            // will no-op if it is racing with `restoreCompleted`. Only do this if in the
            // constructor there was no TabModel or it wasn't initialized.
            if (mTryToShowOnFilterChanged) {
                showTabsIfVisible();
                mTryToShowOnFilterChanged = false;
            }
        }
    }

    private void onAnimatingChanged(boolean animating) {
        updateBlockTouchInput();
        DialogController controller = getTabGridDialogController();
        if (controller != null && animating) {
            controller.hideDialog(true);
        }
        notifyBackPressStateChangedInternal();
    }

    private void onVisibilityChanged(boolean visible) {
        if (visible) {
            mOnTabSwitcherShown.run();
        } else {
            hideDialogs();
        }

        notifyBackPressStateChangedInternal();
    }

    private void onDialogShowingOrAnimatingChanged(boolean showingOrAnimation) {
        updateBlockTouchInput();
    }

    private void updateBlockTouchInput() {
        boolean blockTouchInput = mIsAnimatingSupplier.get() || isDialogShowingOrAnimating();
        mContainerViewModel.set(BLOCK_TOUCH_INPUT, blockTouchInput);
    }

    private boolean isDialogShowingOrAnimating() {
        @Nullable DialogController dialogController = getTabGridDialogController();
        if (dialogController == null) {
            return false;
        }

        return dialogController.getShowingOrAnimationSupplier().get();
    }

    private void showTabsIfVisible() {
        if (mIsVisibleSupplier.get()) {
            mResetHandler.resetWithListOfTabs(
                    assumeNonNull(mTabModelSupplier.get()).getRepresentativeTabList());
            setInitialScrollIndexOffset();
        }
    }

    private int getCurrentTabIndexInModel() {
        TabModel tabModel = assumeNonNull(mTabModelSupplier.get());
        Tab currentTab = tabModel.getCurrentTabSupplier().get();
        return currentTab != null
                ? mTabIndexLookup.getIndexFromTabId(currentTab.getId())
                : TabModel.INVALID_TAB_INDEX;
    }

    private void suppressAccessibility(boolean suppress) {
        mContainerViewModel.set(TabListContainerProperties.SUPPRESS_ACCESSIBILITY, suppress);
    }
}
