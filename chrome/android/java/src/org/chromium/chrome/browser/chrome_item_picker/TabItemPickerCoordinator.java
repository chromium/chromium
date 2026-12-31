// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.chrome_item_picker;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.os.SystemClock;
import android.view.ViewGroup;

import androidx.activity.ComponentActivity;
import androidx.activity.OnBackPressedCallback;
import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;
import androidx.collection.ArraySet;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.CallbackUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabmodel.HeadlessBrowserControlsStateProvider;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxTabUtils;
import org.chromium.chrome.browser.page_content_annotations.PageContentExtractionService;
import org.chromium.chrome.browser.page_content_annotations.PageContentExtractionServiceFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.utilities.OnDemandBackgroundTabCaptureConfig;
import org.chromium.chrome.browser.tab.utilities.TabLoadingService;
import org.chromium.chrome.browser.tab.utilities.TabLoadingService.LoadIfNeededCallback;
import org.chromium.chrome.browser.tab.utilities.TabLoadingService.LoadResult;
import org.chromium.chrome.browser.tab_ui.RecyclerViewPosition;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.IncognitoTabModel;
import org.chromium.chrome.browser.tabmodel.IncognitoTabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tasks.tab_management.TabComponentId;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.ItemPickerSelectionHandler;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.TabListEditorController;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCreationMode;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorItemSelectionId;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties;
import org.chromium.chrome.browser.tasks.tab_management.TabUiFeatureUtilities;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.FlatTabListDataProvider;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.components.browser_ui.modaldialog.AppModalPresenter;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;

/** Provides access to, and management of, Tab data for the {@link ChromeItemPickerActivity}. */
@NullMarked
public class TabItemPickerCoordinator {
    private final int mWindowId;
    private final OneshotSupplier<Profile> mProfileSupplier;
    private final CallbackController mCallbackController;
    private final Activity mActivity;
    private final ViewGroup mRootView;
    private final ViewGroup mContainerView;
    private final SnackbarManager mSnackbarManager;
    private final OnBackPressedCallback mBackPressCallback;
    private final Callback<Boolean> mBackPressEnabledObserver;
    private final ArrayList<Integer> mPreselectedTabIds;
    private final Set<TabListEditorItemSelectionId> mInitialSelectedTabIds = new HashSet<>();
    private final int mAllowedSelectionCount;
    private final boolean mIncludePdfTabs;
    private final boolean mIncludeNtpTabs;
    private final boolean mShouldShowSelectTabsIph;
    private final Set<Integer> mCachedTabIdsSet = new HashSet<>();
    private final Set<Integer> mEligibleTabIds = new HashSet<>();
    private @Nullable Callback<Boolean> mSuccessCallback;
    private @Nullable TabModelSelector mTabModelSelector;
    private @Nullable TabModelSelectorObserver mTabModelSelectorObserver;
    private @Nullable IncognitoTabModelObserver mIncognitoTabModelObserver;
    private @Nullable TabListEditorCoordinator mTabListEditorCoordinator;
    private @Nullable TabListDataProvider mDataProvider;
    private @Nullable ItemPickerNavigationProvider mNavigationProvider;
    private @Nullable TabContentManager mTabContentManager;

    public TabItemPickerCoordinator(
            OneshotSupplier<Profile> profileSupplier,
            int windowId,
            Activity activity,
            SnackbarManager snackbarManager,
            ViewGroup rootView,
            ViewGroup containerView,
            ArrayList<Integer> preselectedTabIds,
            int allowedSelectionCount,
            boolean includePdfTabs,
            boolean includeNtpTabs,
            boolean shouldShowSelectTabsIph) {

        mProfileSupplier = profileSupplier;
        mWindowId = windowId;
        mActivity = activity;
        mSnackbarManager = snackbarManager;
        mRootView = rootView;
        mContainerView = containerView;
        mPreselectedTabIds = preselectedTabIds;
        mAllowedSelectionCount = allowedSelectionCount;
        mIncludePdfTabs = includePdfTabs;
        mIncludeNtpTabs = includeNtpTabs;
        mShouldShowSelectTabsIph = shouldShowSelectTabsIph;

        mBackPressCallback =
                new OnBackPressedCallback(/* enabled= */ false) {
                    @Override
                    public void handleOnBackPressed() {
                        if (mTabListEditorCoordinator != null) {
                            mTabListEditorCoordinator.getController().handleBackPress();
                        }
                    }
                };
        mBackPressEnabledObserver = mBackPressCallback::setEnabled;
        mCallbackController = new CallbackController();
    }

    private void runSuccessCallbackIfSame(boolean success, Callback<Boolean> successCallback) {
        if (mSuccessCallback == successCallback) {
            runSuccessCallback(success);
        }
    }

    private void runSuccessCallback(boolean success) {
        if (mSuccessCallback != null) {
            mSuccessCallback.onResult(success);
            mSuccessCallback = null;
        }
    }

    /**
     * Shows the Tab Item Picker UI.
     *
     * @param successCallback invoked with a false value if the picker cannot be shown or true
     *     otherwise.
     */
    void showTabItemPicker(Callback<Boolean> successCallback) {
        runSuccessCallback(false);
        mSuccessCallback = successCallback;

        mProfileSupplier.onAvailable(
                mCallbackController.makeCancelable(
                        (profile) -> {
                            if (mWindowId == TabWindowManager.INVALID_WINDOW_ID) {
                                runSuccessCallbackIfSame(false, successCallback);
                                return;
                            }
                            showTabItemPickerWithProfile(profile, mWindowId, successCallback);
                        }));
    }

    /**
     * Requests and initializes the TabModelSelector instance for a specific window using {@link
     * TabWindowManagerSingleton#requestSelectorWithoutActivity()} to access the list of tabs
     * without requiring a live {@code ChromeTabbedActivity}.
     *
     * @param profile The Profile instance required to scope the tab data.
     * @param windowId The ID of the Chrome window to load the selector for. This ID is used by
     *     {@code requestSelectorWithoutActivity()} to ensure the tab model is loaded and usable,
     *     with or without an activity holding the tab model loaded
     * @param successCallback The callback to execute once the tab model is available and the UI
     *     will show.
     */
    private void showTabItemPickerWithProfile(
            Profile profile, int windowId, Callback<Boolean> successCallback) {

        // Request the headless TabModelSelector instance.
        mTabModelSelector =
                TabWindowManagerSingleton.getInstance()
                        .requestSelectorWithoutActivity(windowId, profile);

        if (mTabModelSelector == null) {
            runSuccessCallbackIfSame(false, successCallback);
            return;
        }

        boolean isIncognito = profile.isIncognitoBranded();
        TabModel tabModel = mTabModelSelector.getModel(isIncognito);
        if (tabModel == null || tabModel.getProfile() == null) {
            // TODO(crbug.com/490050233): Investigate why profile is becoming null in incognito
            // mode during split screen.
            runSuccessCallbackIfSame(false, successCallback);
            return;
        }

        // Wait for tab data (state from disk) to be fully initialized.
        TabModelUtils.runOnTabStateInitialized(
                mTabModelSelector,
                mCallbackController.makeCancelable(
                        (@Nullable TabModelSelector s) -> {
                            Profile currentProfile = mProfileSupplier.get();
                            boolean loaded = s != null && currentProfile != null;
                            runSuccessCallbackIfSame(loaded, successCallback);
                            if (loaded) {
                                assumeNonNull(s);
                                mTabListEditorCoordinator = createTabListEditorCoordinator(s);

                                assumeNonNull(currentProfile);
                                showTabsOnInitalLoad(currentProfile, s);
                            }
                        }));
    }

    /** Fetches the list of tabs to be displayed and shows the editor UI. */
    private void showTabsOnInitalLoad(Profile profile, TabModelSelector tabModelSelector) {
        // TODO(crbug.com/457858995): Use common tab filters.

        // Observe for model destruction as we shouldn't keep the picker around if the model it is
        // bound to is destroyed.
        mTabModelSelectorObserver =
                new TabModelSelectorObserver() {
                    @Override
                    public void onDestroyed() {
                        cancelPicker();
                        tabModelSelector.removeObserver(this);
                    }
                };
        tabModelSelector.addObserver(mTabModelSelectorObserver);
        if (profile.isIncognitoBranded()) {
            var incognitoTabModel =
                    (IncognitoTabModel) tabModelSelector.getModel(/* incognito= */ true);
            mIncognitoTabModelObserver =
                    new IncognitoTabModelObserver() {
                        @Override
                        public void didBecomeEmpty() {
                            cancelPicker();
                            incognitoTabModel.removeIncognitoObserver(this);
                        }
                    };
            incognitoTabModel.addIncognitoObserver(mIncognitoTabModelObserver);

            // Early out as incognito tabs are not cached.
            onCachedTabIdsRetrieved(new long[0]);
            return;
        }

        PageContentExtractionService pageContentExtractionService =
                PageContentExtractionServiceFactory.getForProfile(profile);
        pageContentExtractionService.getAllCachedTabIds(this::onCachedTabIdsRetrieved);
    }

    @VisibleForTesting
    void onCachedTabIdsRetrieved(long[] cachedTabIds) {
        if (mTabModelSelector == null) return;

        Profile profile = mProfileSupplier.get();
        if (profile == null) {
            showEditorUi(new ArrayList<>());
            return;
        }

        TabModel tabModel = mTabModelSelector.getModel(profile.isIncognitoBranded());

        List<Tab> tabsToShow = new ArrayList<>();
        for (long id : cachedTabIds) {
            mCachedTabIdsSet.add((int) id);
        }

        int activeTabCount = 0;
        int cachedTabCount = 0;
        int backgroundTabCount = 0;
        // We cannot load background tabs in headless mode since the tabs are not attached to an
        // activity and thus cannot be loaded.
        boolean allowBackgroundTabContextCapture =
                tabModel.getTabModelType() == TabModelType.STANDARD;
        mEligibleTabIds.clear();
        for (Tab tab : tabModel) {
            // TODO(crbug.com/458152854): Allow reloading of tabs.
            boolean isActive = FuseboxTabUtils.isTabActive(tab);
            int tabId = tab.getId();
            boolean isCached = mCachedTabIdsSet.contains(tabId);
            if (isTabEligibleForPicker(tab)
                    && (allowBackgroundTabContextCapture || isActive || isCached)) {
                tabsToShow.add(tab);
                mEligibleTabIds.add(tabId);
                if (isActive) activeTabCount++;
                if (isCached) cachedTabCount++;
                if (!isActive && !isCached) backgroundTabCount++;
            }
        }
        RecordHistogram.recordCount100Histogram(
                "Android.TabItemPicker.ActiveTabs.Count", activeTabCount);
        RecordHistogram.recordCount100Histogram(
                "Android.TabItemPicker.CachedTabs.Count", cachedTabCount);
        RecordHistogram.recordCount100Histogram(
                "Android.TabItemPicker.BackgroundTabs.Count", backgroundTabCount);
        showEditorUi(tabsToShow);
    }

    /** Returns whether the given tab can be shown in the picker. */
    private boolean isTabEligibleForPicker(@Nullable Tab tab) {
        if (tab == null) return false;
        // Show preselected tabs even when they cannot be attached, so the user can see and uncheck
        // them.
        if (mPreselectedTabIds.contains(tab.getId())) return true;
        if (FuseboxTabUtils.isTabEligibleForAttachment(tab)) return true;
        if (mIncludeNtpTabs && !tab.isIncognitoBranded() && UrlUtilities.isNtpUrl(tab.getUrl())) {
            return true;
        }
        // Local PDFs have a chrome-native:// URL, so they are not eligible above.
        return mIncludePdfTabs && !tab.isIncognitoBranded() && isPdfTab(tab);
    }

    /** Returns whether the given tab is displaying a native PDF page. */
    private static boolean isPdfTab(Tab tab) {
        NativePage nativePage = tab.getNativePage();
        return nativePage != null && nativePage.isPdf();
    }

    private void showEditorUi(List<Tab> tabs) {
        if (mTabListEditorCoordinator == null || mTabModelSelector == null) return;

        TabListEditorController controller = mTabListEditorCoordinator.getController();

        RecordHistogram.recordCount100Histogram(
                "Android.TabItemPicker.SelectableTabs.Count", tabs.size());

        if (mActivity instanceof ComponentActivity componentActivity) {
            // Add the callback to the Dispatcher
            componentActivity
                    .getOnBackPressedDispatcher()
                    .addCallback(componentActivity, mBackPressCallback);
        }

        controller
                .getHandleBackPressChangedSupplier()
                .addSyncObserverAndPostIfNonNull(mBackPressEnabledObserver);

        Tab currentTab = mTabModelSelector.getCurrentTab();
        int currentTabIndex = 0;
        if (currentTab != null) {
            int indexInFilteredList = tabs.indexOf(currentTab);
            if (indexInFilteredList != -1) {
                currentTabIndex = indexInFilteredList;
            }
        } else if (!tabs.isEmpty()) {
            // Find the last opened tab.
            Tab mostRecentTab = tabs.get(0);
            for (int i = 1; i < tabs.size(); i++) {
                Tab tab = tabs.get(i);
                // It is important to check if the tab is active, because we only want to scroll to
                // something that's been opened in our current session.
                if (tab.getTimestampMillis() > mostRecentTab.getTimestampMillis()
                        && FuseboxTabUtils.isTabActive(tab)) {
                    mostRecentTab = tab;
                }
            }
            currentTabIndex = tabs.indexOf(mostRecentTab);
        }
        RecyclerViewPosition position = new RecyclerViewPosition(currentTabIndex, 0);

        controller.show(
                tabs,
                /* tabGroupSyncIds= */ Collections.emptyList(),
                /* recyclerViewPosition= */ position);
        boolean hasPreselectedTabs = selectPreselectedTabs(controller);
        Profile profile = mProfileSupplier.get();
        if (mShouldShowSelectTabsIph
                && !tabs.isEmpty()
                && !hasPreselectedTabs
                && profile != null
                && !profile.isOffTheRecord()) {
            mTabListEditorCoordinator.maybeShowSelectTabsIph();
        }
    }

    /**
     * Preselects any tabs from {@link #mPreselectedTabIds} that are shown in the picker and records
     * them in {@link #mInitialSelectedTabIds}. Tab IDs that are not shown, such as closed tabs, are
     * dropped so the selection never exceeds what the user can see and uncheck.
     *
     * @return Whether at least one tab was preselected.
     */
    private boolean selectPreselectedTabs(TabListEditorController controller) {
        if (mPreselectedTabIds.isEmpty()) return false;
        for (Integer id : mPreselectedTabIds) {
            if (id != null && mEligibleTabIds.contains(id)) {
                mInitialSelectedTabIds.add(TabListEditorItemSelectionId.createTabId(id));
            }
        }
        controller.selectTabs(new HashSet<>(mInitialSelectedTabIds));
        return !mInitialSelectedTabIds.isEmpty();
    }

    private void notifyIphNewTabsSelected() {
        if (mTabListEditorCoordinator != null) {
            mTabListEditorCoordinator.notifyIphNewTabsSelected();
        }
    }

    /** Cancels the item picker activity. */
    void cancelPicker() {
        int selectedCount =
                mNavigationProvider != null ? mNavigationProvider.getSelectedItemsCount() : 0;
        RecordHistogram.recordCount100Histogram(
                "Android.TabItemPicker.Cancel.SelectedTabs.Count", selectedCount);
        int cancelledLoadsCount =
                mNavigationProvider != null ? mNavigationProvider.getCancelledLoadsCount() : 0;
        RecordHistogram.recordCount100Histogram(
                "Android.TabItemPicker.Cancel.CancelledLoads.Count", cancelledLoadsCount);
        int netCancelledTabsCount =
                mNavigationProvider != null ? mNavigationProvider.getNetCancelledTabsCount() : 0;
        RecordHistogram.recordCount100Histogram(
                "Android.TabItemPicker.Cancel.NetCancelledTabs.Count", netCancelledTabsCount);
        if (cancelledLoadsCount > 0 && mNavigationProvider != null) {
            RecordHistogram.recordBooleanHistogram(
                    "Android.TabItemPicker.CancelledTabReselected",
                    mNavigationProvider.hasReselectedCancelledTab());
        }

        if (mActivity instanceof ChromeItemPickerActivity cipa) {
            cipa.finishWithCancel();
        } else {
            mActivity.finish();
        }
    }

    // LINT.IfChange(TabItemPickerThumbnailCaptureResult)
    @IntDef({
        ThumbnailCaptureResult.LIVE_CAPTURED,
        ThumbnailCaptureResult.CAPTURE_EMPTY,
        ThumbnailCaptureResult.LOAD_FAILED,
        ThumbnailCaptureResult.CANCELLED_PRESERVED
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface ThumbnailCaptureResult {
        int LIVE_CAPTURED = 0;
        int CAPTURE_EMPTY = 1;
        int LOAD_FAILED = 2;
        int CANCELLED_PRESERVED = 3;
        int NUM_ENTRIES = 4;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:TabItemPickerThumbnailCaptureResult)

    public static class ItemPickerNavigationProvider
            implements TabListEditorCoordinator.NavigationProvider, ItemPickerSelectionHandler {

        private final SettableNonNullObservableSupplier<Boolean> mEnableDoneButtonSupplier =
                ObservableSuppliers.createNonNull(false);
        private final Activity mActivity;
        private final MonotonicObservableSupplier<TabListEditorController> mControllerSupplier;
        private final TabModelSelector mTabModelSelector;
        private final TabContentManager mTabContentManager;
        private final Set<Integer> mCachedTabIds;
        private final Set<TabListEditorItemSelectionId> mInitialSelectedTabIds;
        private final Runnable mCancelRunnable;
        private final Runnable mNotifyIphNewTabsSelectedRunnable;
        private final Map<Tab, Long> mLoadingTabsToStartTimes = new HashMap<>();
        private final TabItemPickerOffscreenRenderer mOffscreenRenderer;
        private final LoadIfNeededCallback mLoadIfNeededCallback = this::onTabLoadFinished;
        private final Set<Integer> mCancelledTabIds = new ArraySet<>();

        private boolean mIsDestroyed;
        private int mSelectedItemsCount;
        private int mCancelledLoadsCount;
        private boolean mHasReselectedCancelledTab;

        public ItemPickerNavigationProvider(
                Activity activity,
                MonotonicObservableSupplier<TabListEditorController> controllerSupplier,
                TabModelSelector tabModelSelector,
                TabContentManager tabContentManager,
                Set<Integer> cachedTabIds,
                Set<TabListEditorItemSelectionId> initialSelectedTabIds,
                Runnable cancelRunnable,
                Runnable notifyIphNewTabsSelectedRunnable) {
            mActivity = activity;
            mControllerSupplier = controllerSupplier;
            mTabModelSelector = tabModelSelector;
            mTabContentManager = tabContentManager;
            mCachedTabIds = cachedTabIds;
            mInitialSelectedTabIds = initialSelectedTabIds;
            mCancelRunnable = cancelRunnable;
            mNotifyIphNewTabsSelectedRunnable = notifyIphNewTabsSelectedRunnable;
            mSelectedItemsCount = initialSelectedTabIds.size();
            mOffscreenRenderer = new TabItemPickerOffscreenRenderer(activity);
        }

        /** Returns the number of currently selected items in the picker. */
        public int getSelectedItemsCount() {
            return mSelectedItemsCount;
        }

        /**
         * Returns the total (gross) count of on-demand tab load cancellation operations triggered
         * during this picker session. An individual tab increments this count each time it is
         * deselected.
         */
        public int getCancelledLoadsCount() {
            return mCancelledLoadsCount;
        }

        /**
         * Returns the net count of background tabs that were cancelled and remained unselected at
         * the end of this picker session. Tabs that were deselected but subsequently re-selected
         * are excluded.
         */
        public int getNetCancelledTabsCount() {
            return mCancelledTabIds.size();
        }

        /** Returns whether any previously cancelled tab was re-selected during this session. */
        public boolean hasReselectedCancelledTab() {
            return mHasReselectedCancelledTab;
        }

        @Override
        public void onSelectionStateChange(Set<TabListEditorItemSelectionId> selectedItems) {
            mSelectedItemsCount = selectedItems.size();
            boolean hasSelectionChanged = !Objects.equals(mInitialSelectedTabIds, selectedItems);
            mEnableDoneButtonSupplier.set(hasSelectionChanged);

            if (OnDemandBackgroundTabCaptureConfig.isCancelLoadOnDeselectionEnabled()) {
                Set<Integer> selectedTabIds = new ArraySet<>();
                for (TabListEditorItemSelectionId item : selectedItems) {
                    if (item.isTabId()) {
                        selectedTabIds.add(item.getTabId());
                    }
                }

                List<Tab> tabsToCancel = new ArrayList<>();
                for (Tab loadingTab : mLoadingTabsToStartTimes.keySet()) {
                    if (!selectedTabIds.contains(loadingTab.getId())) {
                        tabsToCancel.add(loadingTab);
                    }
                }
                // Cancelling notifies mLoadIfNeededCallback with LoadResult.CANCELLED, which
                // performs the teardown and mutates mLoadingTabsToStartTimes, so the tabs must
                // be collected before cancelling any of them.
                TabLoadingService tabLoadingService = TabLoadingService.getInstance();
                for (Tab tabToCancel : tabsToCancel) {
                    tabLoadingService.cancelLoadIfNeeded(tabToCancel);
                }
            }

            // The maximum number of tabs that can be selected is determined by
            // mAllowedSelectionCount, which should always be sufficiently small that there is
            // no point caching which tabs have already been loaded. It is also safer to update
            // each time as the OS may kill background tabs at any time.
            for (TabListEditorItemSelectionId item : selectedItems) {
                assert item.isTabId();
                maybeTriggerTabReloadAndThumbnailFetch(item.getTabId());
            }
        }

        /**
         * Triggers a tab reload and thumbnail fetch if the tab is not cached and is eligible.
         *
         * @param tabId The ID of the tab to potentially reload.
         */
        private void maybeTriggerTabReloadAndThumbnailFetch(int tabId) {
            // If the tab is already cached, we don't need to do anything.
            if (mCachedTabIds.contains(tabId)) {
                return;
            }

            Tab tab = mTabModelSelector.getTabById(tabId);
            // PDF and NTP tabs are not reloaded here. PDF content is read from the file rather
            // than from a renderer, and NTPs are native/internal surfaces with no web content to
            // fetch.
            if (tab == null
                    || isPdfTab(tab)
                    || !FuseboxTabUtils.isTabEligibleForAttachment(tab)
                    || FuseboxTabUtils.hasLoadedContent(tab)) {
                return;
            }

            if (mCancelledTabIds.remove(tabId)) {
                mHasReselectedCancelledTab = true;
            }

            // Avoid double-observing the same tab if it's already being loaded.
            if (mLoadingTabsToStartTimes.containsKey(tab)) {
                return;
            }

            TabLoadingService tabLoadingService = TabLoadingService.getInstance();
            if (!tabLoadingService.queueLoadIfNeeded(tab)) {
                return;
            }

            mOffscreenRenderer.startOffscreenRenderingIfNeeded(tab);

            if (!OnDemandBackgroundTabCaptureConfig.isCancelLoadOnDeselectionEnabled()) {
                // Clear the thumbnail to avoid showing a stale thumbnail immediately after
                // selection. When cancellation is enabled the thumbnail is instead retained until
                // the load genuinely fails, so that cancelling leaves the existing one intact.
                mTabContentManager.removeTabThumbnail(tab.getId(), /* forceRemoval= */ true);
            }

            mLoadingTabsToStartTimes.put(tab, SystemClock.elapsedRealtime());
            tabLoadingService.addLoadIfNeededCallback(tab, mLoadIfNeededCallback);

            // Show a spinner while the thumbnail is being fetched/generated.
            var controller = mControllerSupplier.get();
            if (controller != null) {
                controller.setThumbnailSpinnerVisibility(tab, /* isVisible= */ true);
            }
        }

        // LINT.IfChange(TabItemPickerLoadResult)
        private static String getLoadResultString(@LoadResult int result) {
            switch (result) {
                case LoadResult.SUCCESS:
                    return "Success";
                case LoadResult.FAILURE:
                    return "Failure";
                case LoadResult.CRASH:
                    return "Crash";
                case LoadResult.DESTROYED:
                    return "Destroyed";
                case LoadResult.CANCELLED:
                    return "Cancelled";
                default:
                    return "Unknown";
            }
        }

        // LINT.ThenChange(//tools/metrics/histograms/metadata/android/histograms.xml:TabItemPickerLoadResult)

        /**
         * Handles completion of a tab load request from {@link TabLoadingService}.
         *
         * <p>On success, proceeds to capture and cache the tab thumbnail via {@link
         * TabContentManager}. Offscreen rendering is kept active during thumbnail capture and torn
         * down upon thumbnail callback completion.
         *
         * <p>On any other result offscreen rendering is stopped immediately and the loading spinner
         * is hidden. The stale thumbnail is additionally discarded when the load genuinely failed,
         * but retained on {@link LoadResult#CANCELLED} so a deselected card keeps its image.
         *
         * <p>Once this coordinator itself has been destroyed only offscreen rendering is torn down,
         * since the picker UI it would otherwise update is already gone.
         */
        private void onTabLoadFinished(Tab tab, @LoadResult int result) {
            if (mIsDestroyed) {
                mOffscreenRenderer.stopOffscreenRenderingIfNeeded(tab);
                return;
            }

            if (result == LoadResult.CANCELLED) {
                mCancelledLoadsCount++;
                mCancelledTabIds.add(tab.getId());
            }

            Long startTime = mLoadingTabsToStartTimes.remove(tab);
            if (startTime != null) {
                long duration = SystemClock.elapsedRealtime() - startTime;
                String resultStr = getLoadResultString(result);
                RecordHistogram.recordMediumTimesHistogram(
                        "Android.TabItemPicker.OnDemandLoadDuration." + resultStr, duration);
            }

            if (result != LoadResult.SUCCESS) {
                @ThumbnailCaptureResult
                int captureResult =
                        result == LoadResult.CANCELLED
                                ? ThumbnailCaptureResult.CANCELLED_PRESERVED
                                : ThumbnailCaptureResult.LOAD_FAILED;
                RecordHistogram.recordEnumeratedHistogram(
                        "Android.TabItemPicker.ThumbnailCaptureResult",
                        captureResult,
                        ThumbnailCaptureResult.NUM_ENTRIES);

                // Drop the stale thumbnail only when the load actually failed, so the card falls
                // back to a placeholder. Cancellation deliberately leaves it intact. This must
                // happen before hiding the spinner, which triggers a thumbnail re-fetch. When
                // cancellation is disabled the thumbnail was already cleared at selection time.
                if (result != LoadResult.CANCELLED
                        && OnDemandBackgroundTabCaptureConfig.isCancelLoadOnDeselectionEnabled()) {
                    mTabContentManager.removeTabThumbnail(tab.getId(), /* forceRemoval= */ true);
                }
                mOffscreenRenderer.stopOffscreenRenderingIfNeeded(tab);
                var controller = mControllerSupplier.get();
                if (controller != null) {
                    controller.setThumbnailSpinnerVisibility(tab, /* isVisible= */ false);
                }
                return;
            }

            long thumbnailStartTime = SystemClock.elapsedRealtime();
            mTabContentManager.cacheTabThumbnailWithCallback(
                    tab,
                    /* returnBitmap= */ true,
                    bitmap -> {
                        mOffscreenRenderer.stopOffscreenRenderingIfNeeded(tab);
                        if (mIsDestroyed) {
                            return;
                        }

                        long thumbnailDuration = SystemClock.elapsedRealtime() - thumbnailStartTime;
                        RecordHistogram.recordMediumTimesHistogram(
                                "Android.TabItemPicker.OnDemandThumbnailFetchDuration",
                                thumbnailDuration);

                        @ThumbnailCaptureResult
                        int captureResult =
                                bitmap != null
                                        ? ThumbnailCaptureResult.LIVE_CAPTURED
                                        : ThumbnailCaptureResult.CAPTURE_EMPTY;
                        RecordHistogram.recordEnumeratedHistogram(
                                "Android.TabItemPicker.ThumbnailCaptureResult",
                                captureResult,
                                ThumbnailCaptureResult.NUM_ENTRIES);

                        var controller = mControllerSupplier.get();
                        if (controller != null) {
                            controller.setThumbnailSpinnerVisibility(tab, /* isVisible= */ false);
                        }
                    });
        }

        /** Cleans up observers and state. */
        public void destroy() {
            long currentTime = SystemClock.elapsedRealtime();
            TabLoadingService tabLoadingService = TabLoadingService.getInstance();
            for (var entry : mLoadingTabsToStartTimes.entrySet()) {
                Tab tab = entry.getKey();
                if (tab != null) {
                    // Only stop observing. The loads themselves are deliberately left running:
                    // the picker is torn down right after the user confirms a selection, and
                    // cancelling here would abort the loads for the tabs they just picked.
                    tabLoadingService.removeLoadIfNeededCallback(tab, mLoadIfNeededCallback);
                }

                long duration = currentTime - entry.getValue();
                RecordHistogram.recordMediumTimesHistogram(
                        "Android.TabItemPicker.OnDemandLoadDuration.Abandoned", duration);
            }
            mLoadingTabsToStartTimes.clear();
            mOffscreenRenderer.destroy();
            mIsDestroyed = true;
        }

        @Override
        public NonNullObservableSupplier<Boolean> getEnableDoneButtonSupplier() {
            return mEnableDoneButtonSupplier;
        }

        @Override
        public void goBack() {
            var controller = mControllerSupplier.get();
            assert controller != null;
            if (controller.isVisible()) {
                controller.hide();
            }

            mCancelRunnable.run();
        }

        @Override
        public void finishSelection(List<TabListEditorItemSelectionId> selectedItems) {
            int activePickedCount = 0;
            int cachedPickedCount = 0;

            for (TabListEditorItemSelectionId item : selectedItems) {
                if (!item.isTabId()) continue;

                int tabId = item.getTabId();
                Tab tab = mTabModelSelector.getTabById(tabId);

                if (FuseboxTabUtils.hasLoadedContent(tab)) {
                    activePickedCount++;
                }
                if (mCachedTabIds.contains(tabId)) {
                    cachedPickedCount++;
                }
            }
            RecordHistogram.recordCount100Histogram(
                    "Android.TabItemPicker.SelectedTabs.Count", selectedItems.size());
            RecordHistogram.recordCount100Histogram(
                    "Android.TabItemPicker.ActiveTabsPicked.Count", activePickedCount);
            RecordHistogram.recordCount100Histogram(
                    "Android.TabItemPicker.CachedTabsPicked.Count", cachedPickedCount);
            RecordHistogram.recordCount100Histogram(
                    "Android.TabItemPicker.CancelledLoads.Count", mCancelledLoadsCount);
            RecordHistogram.recordCount100Histogram(
                    "Android.TabItemPicker.NetCancelledTabs.Count", mCancelledTabIds.size());
            if (mCancelledLoadsCount > 0) {
                RecordHistogram.recordBooleanHistogram(
                        "Android.TabItemPicker.CancelledTabReselected", mHasReselectedCancelledTab);
            }
            if (!mInitialSelectedTabIds.containsAll(selectedItems)) {
                mNotifyIphNewTabsSelectedRunnable.run();
            }
            var controller = mControllerSupplier.get();
            assert controller != null;
            controller.hideByAction();

            // Route the result to the Activity's success handler.
            if (mActivity instanceof ChromeItemPickerActivity cipa) {
                cipa.finishWithSelectedItems(selectedItems);
            } else {
                mActivity.finish();
            }
        }

        public TabItemPickerOffscreenRenderer getOffscreenRendererForTesting() {
            return mOffscreenRenderer;
        }
    }

    /** Creates a TabModel supplier required by the TabListEditorCoordinator. */
    private NullableObservableSupplier<TabModel> createTabModelSupplier(
            TabModelSelector tabModelSelector) {
        boolean isIncognito = assumeNonNull(mProfileSupplier.get()).isIncognitoBranded();
        TabModel curTabModel = tabModelSelector.getModel(isIncognito);
        return curTabModel == null
                ? ObservableSuppliers.alwaysNull()
                : ObservableSuppliers.createNonNull(curTabModel);
    }

    /** Creates a TabContentManager instance required by the TabListEditorCoordinator. */
    private TabContentManager createTabContentManager(
            TabModelSelector selector, BrowserControlsStateProvider browserControlsStateProvider) {
        if (mTabContentManager != null) {
            mTabContentManager.destroy();
        }
        TabContentManager tabContentManager =
                new TabContentManager(
                        mActivity,
                        browserControlsStateProvider,
                        /* snapshotsEnabled= */ true,
                        selector::getTabById,
                        TabWindowManagerSingleton.getInstance());
        tabContentManager.initWithNative();
        mTabContentManager = tabContentManager;
        return tabContentManager;
    }

    /** Cleans up the TabListEditorCoordinator and releases resources. */
    public void destroy() {
        if (mNavigationProvider != null) {
            mNavigationProvider.destroy();
        }
        if (mTabListEditorCoordinator != null) {
            mTabListEditorCoordinator
                    .getController()
                    .getHandleBackPressChangedSupplier()
                    .removeObserver(mBackPressEnabledObserver);
            mTabListEditorCoordinator.destroy();
        }
        if (mDataProvider != null) {
            mDataProvider.destroy();
            mDataProvider = null;
        }
        if (mTabContentManager != null) {
            mTabContentManager.destroy();
            mTabContentManager = null;
        }
        if (mTabModelSelector != null && mTabModelSelectorObserver != null) {
            mTabModelSelector.removeObserver(mTabModelSelectorObserver);
            if (mIncognitoTabModelObserver != null
                    && mTabModelSelector.getModel(true)
                            instanceof IncognitoTabModel incognitoTabModel) {
                incognitoTabModel.removeIncognitoObserver(mIncognitoTabModelObserver);
            }
        }
        runSuccessCallback(false);
        mBackPressCallback.remove();
        mCallbackController.destroy();
    }

    /**
     * Creates a provider that shows only the tabs the picker found eligible, or null when the flag
     * is off. The eligible set is filled before the editor is shown.
     */
    @VisibleForTesting
    @Nullable TabListDataProvider createDataProvider(
            NullableObservableSupplier<TabModel> tabModelSupplier) {
        if (!TabUiFeatureUtilities.isTabUiDataVirtualizationEnabled(TabListLayoutType.FLAT)) {
            return null;
        }
        return new FlatTabListDataProvider(
                TabListDataProvider.createSingleModelListSupplier(tabModelSupplier),
                /* highlightTabModelSupplier= */ null,
                tab -> mEligibleTabIds.contains(tab.getId()),
                /* comparator= */ null,
                /* supportsMultipleModels= */ false);
    }

    /** Creates a TabListEditorCoordinator with set configurations for the Tab Picker UI. */
    @VisibleForTesting
    TabListEditorCoordinator createTabListEditorCoordinator(TabModelSelector selector) {
        NullableObservableSupplier<TabModel> tabModelSupplier = createTabModelSupplier(selector);
        BrowserControlsStateProvider browserControlStateProvider =
                new HeadlessBrowserControlsStateProvider();
        TabContentManager tabContentManager =
                createTabContentManager(selector, browserControlStateProvider);
        ModalDialogManager modalDialogManager =
                new ModalDialogManager(new AppModalPresenter(mActivity), ModalDialogType.APP);

        SettableMonotonicObservableSupplier<TabListEditorController> controllerSupplier =
                ObservableSuppliers.createMonotonic();
        mNavigationProvider =
                new ItemPickerNavigationProvider(
                        mActivity,
                        controllerSupplier,
                        assumeNonNull(mTabModelSelector),
                        tabContentManager,
                        mCachedTabIdsSet,
                        mInitialSelectedTabIds,
                        this::cancelPicker,
                        this::notifyIphNewTabsSelected);

        mDataProvider = createDataProvider(tabModelSupplier);

        TabListEditorCoordinator coordinator =
                new TabListEditorCoordinator(
                        mActivity,
                        mRootView,
                        mContainerView,
                        browserControlStateProvider,
                        tabModelSupplier,
                        tabContentManager,
                        CallbackUtils.emptyCallback(),
                        TabListLayoutType.FLAT,
                        mSnackbarManager,
                        /* bottomSheetController= */ null,
                        TabProperties.TabActionState.SELECTABLE,
                        /* tabListItemOnClickListenerProvider= */ null,
                        modalDialogManager,
                        /* desktopWindowStateManager= */ null,
                        /* edgeToEdgeSupplier= */ null,
                        TabListEditorCreationMode.ITEM_PICKER,
                        mNavigationProvider,
                        /* undoBarExplicitTrigger= */ null,
                        TabComponentId.TAB_LIST_EDITOR,
                        mAllowedSelectionCount,
                        mDataProvider);

        controllerSupplier.set(coordinator.getController());
        coordinator.getController().setNavigationProvider(mNavigationProvider);

        return coordinator;
    }

    public @Nullable ItemPickerNavigationProvider getItemPickerNavigationProviderForTesting() {
        return mNavigationProvider;
    }

    public void setNavigationProviderForTesting(ItemPickerNavigationProvider navigationProvider) {
        mNavigationProvider = navigationProvider;
    }
}
