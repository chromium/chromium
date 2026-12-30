// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.res.Resources;
import android.view.LayoutInflater;
import android.view.MenuItem;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.TextView;

import androidx.appcompat.widget.Toolbar.OnMenuItemClickListener;
import androidx.recyclerview.widget.LinearLayoutManager;

import org.chromium.base.Callback;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.history.FilterSheetCoordinator.FilterItem;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.AsyncTabLauncher;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.SnackbarController;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.widget.DateDividedAdapter.ItemViewType;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableListLayout;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableListToolbar.SearchDelegate;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate.SelectionObserver;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.List;
import java.util.function.Function;
import java.util.function.Supplier;

/** Combines and manages the different UI components of browsing history. */
@NullMarked
public class HistoryManager
        implements OnMenuItemClickListener,
                SelectionObserver<HistoryItem>,
                SearchDelegate,
                SnackbarController,
                HistoryContentManager.Observer,
                BackPressHandler {

    static final String HISTORY_CLUSTERS_VISIBLE_PREF = "history_clusters.visible";

    private final Activity mActivity;
    private final boolean mIsIncognito;
    private final boolean mIsSeparateActivity;
    private final boolean mLaunchedForApp;
    private final HistoryUmaRecorder mUmaRecorder;
    // Null for Incognito profiles, which show a placeholder instead of the History UI.
    private final @Nullable InfoHeaderPref mHeaderPref;
    private final @Nullable String mAppId;

    private final ViewGroup mRootView;
    private ViewGroup mContentView;
    private final @Nullable SelectableListLayout<HistoryItem> mSelectableListLayout;
    private @Nullable HistoryContentManager mContentManager;
    private @Nullable SelectionDelegate<HistoryItem> mSelectionDelegate;
    private @Nullable HistoryManagerToolbar mToolbar;
    private @Nullable HistoryDesktopNavigationCoordinator mDesktopNavigationCoordinator;
    private TextView mEmptyView;
    private final SnackbarManager mSnackbarManager;
    private final SettableMonotonicObservableSupplier<Boolean>
            mShouldShowPrivacyDisclaimerSupplier = ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<Boolean>
            mShouldShowClearBrowsingDataSupplier = ObservableSuppliers.createMonotonic();

    private final SettableNonNullObservableSupplier<Boolean> mBackPressStateSupplier =
            ObservableSuppliers.createNonNull(false);
    private final Callback<Boolean> mBackPressStateObserver = _ -> onBackPressStateChanged();

    private final Profile mProfile;
    private final boolean mIsLargeFormFactorDevice;
    private final HistoryUrlOpener mUrlOpener;

    private boolean mIsSearching;

    /**
     * Creates a new HistoryManager.
     *
     * @param profile The profile launching History.
     * @param windowAndroid The current {@link WindowAndroid} showing the history UI.
     * @param activity The Activity associated with the HistoryManager.
     * @param isSeparateActivity Whether the history UI will be shown in a separate activity than
     *     the main Chrome activity.
     * @param snackbarManager The {@link SnackbarManager} used to display snackbars.
     * @param bottomSheetControllerSupplier Supplier of {@link BottomSheetController} to show app
     *     filter sheet in.
     * @param modalDialogManagerSupplier Supplies the {@link ModalDialogManager}.
     * @param activityResultTracker Tracker of activity results.
     * @param tabSupplier Supplies the current tab, null if the history UI will be shown in a
     *     separate activity.
     * @param historyProviderSupplier Invoked once for non-Incognito profiles to create the {@link
     *     HistoryProvider} owned by this manager.
     * @param umaRecorder Records UMA user action/histograms.
     * @param clientPackageName Package name of the client the history UI is launched on top of.
     * @param shouldShowClearData Whether the 'Clear browsing data' button should be shown.
     * @param launchedForApp Whether history UI is launched for app-specific history.
     * @param showAppFilter Whether history page will show app filter UI.
     * @param shouldClusterByDomain Whether history items should be clustered by domain.
     * @param openHistoryItemCallback Optional callback which is run when a history item is opened
     *     (not called when history manager is in a separate activity).
     * @param edgeToEdgePadAdjusterGenerator Generator of {@link EdgeToEdgePadAdjuster} to update
     *     the edge-to-edge pad.
     * @param regularAsyncTabLauncher Launcher for opening regular tabs asynchronously.
     * @param incognitoAsyncTabLauncher Launcher for opening incognito tabs asynchronously.
     * @param urlOpener Opens history URLs and full Chrome history from a separate activity.
     * @param criticalActionLinkoutLauncherFactory Creates the launcher of critical action linkouts.
     * @param signinAndHistorySyncActivityLauncher Launcher for sign-in and history sync.
     * @param deviceLockActivityLauncher Launcher for the device lock activity.
     */
    @SuppressWarnings("unchecked") // mSelectableListLayout
    public HistoryManager(
            Profile profile,
            WindowAndroid windowAndroid,
            Activity activity,
            boolean isSeparateActivity,
            SnackbarManager snackbarManager,
            Supplier<BottomSheetController> bottomSheetControllerSupplier,
            Supplier<ModalDialogManager> modalDialogManagerSupplier,
            ActivityResultTracker activityResultTracker,
            @Nullable Supplier<@Nullable Tab> tabSupplier,
            Supplier<HistoryProvider> historyProviderSupplier,
            HistoryUmaRecorder umaRecorder,
            @Nullable String clientPackageName,
            boolean shouldShowClearData,
            boolean launchedForApp,
            boolean showAppFilter,
            boolean shouldClusterByDomain,
            @Nullable Runnable openHistoryItemCallback,
            @Nullable Function<View, EdgeToEdgePadAdjuster> edgeToEdgePadAdjusterGenerator,
            AsyncTabLauncher regularAsyncTabLauncher,
            AsyncTabLauncher incognitoAsyncTabLauncher,
            HistoryUrlOpener urlOpener,
            CriticalActionLinkoutLauncher.Factory criticalActionLinkoutLauncherFactory,
            SigninAndHistorySyncActivityLauncher signinAndHistorySyncActivityLauncher,
            DeviceLockActivityLauncher deviceLockActivityLauncher) {
        mProfile = profile;
        mActivity = activity;
        mIsSeparateActivity = isSeparateActivity;
        mSnackbarManager = snackbarManager;
        mIsIncognito = profile.isOffTheRecord();
        mUmaRecorder = umaRecorder;
        mLaunchedForApp = launchedForApp;
        mAppId = clientPackageName;
        mUrlOpener = urlOpener;

        mBackPressStateSupplier.set(false);

        mUmaRecorder.recordOpenHistory();
        // If incognito placeholder is shown, we don't need to create History UI elements.
        if (mIsIncognito) {
            mHeaderPref = null;
            mIsLargeFormFactorDevice = false;
            mSelectableListLayout = null;
            mRootView = getIncognitoHistoryPlaceholderView();
            return;
        }

        PrefService prefService = UserPrefs.get(mProfile);
        // When launched for apps, info header always starts in hidden state.
        mHeaderPref =
                launchedForApp
                        ? new AppHistoryInfoHeaderPref(prefService)
                        : new BrowserHistoryInfoHeaderPref(prefService);
        mRootView = new FrameLayout(mActivity);

        final boolean isDesktopLayoutEnabled =
                ChromeFeatureList.isEnabled(ChromeFeatureList.ANDROID_DESKTOP_HISTORY_LAYOUT);
        int layoutId =
                isDesktopLayoutEnabled ? R.layout.history_main_desktop : R.layout.history_main;

        // 1. Create selectable components.
        ViewGroup mainView = (ViewGroup) LayoutInflater.from(activity).inflate(layoutId, null);
        SelectableListLayout<HistoryItem> selectableListLayout =
                mainView.findViewById(R.id.selectable_list);
        // For the new desktop architecture, the selectable list is embedded in the layout, so it is
        // found via findViewById. The fallback directly casts the mainView for the legacy mobile
        // layout where the list acts as the root view.
        mSelectableListLayout =
                selectableListLayout != null
                        ? selectableListLayout
                        : (SelectableListLayout<HistoryItem>) mainView;
        mSelectionDelegate = new SelectionDelegate<>();
        mSelectionDelegate.addObserver(this);

        // 2. Create HistoryContentManager and initialize recycler view.
        boolean shouldShowInfoHeader = mHeaderPref.isVisible();

        mContentManager =
                HistoryContentManager.create(
                        windowAndroid,
                        mActivity,
                        this,
                        isSeparateActivity,
                        profile,
                        shouldShowInfoHeader,
                        shouldShowClearData,
                        mSelectionDelegate,
                        bottomSheetControllerSupplier,
                        modalDialogManagerSupplier,
                        snackbarManager,
                        activityResultTracker,
                        tabSupplier,
                        () -> assumeNonNull(mToolbar).hideKeyboard(),
                        mUmaRecorder,
                        historyProviderSupplier.get(),
                        clientPackageName,
                        launchedForApp,
                        showAppFilter,
                        shouldClusterByDomain,
                        openHistoryItemCallback,
                        regularAsyncTabLauncher,
                        incognitoAsyncTabLauncher,
                        mUrlOpener,
                        criticalActionLinkoutLauncherFactory,
                        signinAndHistorySyncActivityLauncher,
                        deviceLockActivityLauncher);
        mSelectableListLayout.initializeRecyclerView(
                mContentManager.getAdapter(),
                mContentManager.getRecyclerView(),
                edgeToEdgePadAdjusterGenerator);

        if (isDesktopLayoutEnabled) {
            View navigationPane = mainView.findViewById(R.id.navigation_pane);
            mDesktopNavigationCoordinator =
                    new HistoryDesktopNavigationCoordinator(
                            mActivity,
                            navigationPane,
                            this::showHistoryPane,
                            this::showTabsFromOtherDevicesPane);
        }

        mIsLargeFormFactorDevice = DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity);
        // Search mode can have a header. Let the layout ignore it to return the right item count.
        mSelectableListLayout.ignoreItemTypeForEmptyState(ItemViewType.STANDARD_HEADER);

        mShouldShowPrivacyDisclaimerSupplier.set(
                shouldShowInfoHeader && mContentManager.isInfoHeaderAvailable());
        mShouldShowClearBrowsingDataSupplier.set(mContentManager.getShouldShowClearData());

        // 3. Initialize toolbar.
        mToolbar =
                (HistoryManagerToolbar)
                        mSelectableListLayout.initializeToolbar(
                                R.layout.history_toolbar,
                                mSelectionDelegate,
                                launchedForApp ? R.string.chrome_history : R.string.menu_history,
                                R.id.normal_menu_group,
                                R.id.selection_mode_menu_group,
                                this,
                                isSeparateActivity,
                                launchedForApp
                                        ? R.menu.app_specific_history_manager_menu
                                        : R.menu.history_manager_menu,
                                launchedForApp);
        mToolbar.setDelegate(
                new HistoryManagerToolbar.HistoryToolbarDelegate() {
                    @Override
                    public boolean isDisplayedInSeparateActivity() {
                        return HistoryManager.this.isDisplayedInSeparateActivity();
                    }

                    @Override
                    public boolean shouldShowInfoButton() {
                        return HistoryManager.this.shouldShowInfoButton();
                    }

                    @Override
                    public boolean shouldShowInfoHeaderIfAvailable() {
                        return HistoryManager.this.shouldShowInfoHeaderIfAvailable();
                    }

                    @Override
                    public void recordSelectionEstablished() {
                        HistoryManager.this.recordSelectionEstablished();
                    }

                    @Override
                    public void showIph() {
                        HistoryManager.this.showIph();
                    }

                    @Override
                    public View getListContentView() {
                        return HistoryManager.this.getListContentView();
                    }

                    @Override
                    public void finish() {
                        HistoryManager.this.finish();
                    }

                    @Override
                    public boolean supportsDeletingHistory() {
                        return prefService.getBoolean(Pref.ALLOW_DELETING_BROWSER_HISTORY);
                    }

                    @Override
                    public boolean supportsIncognito() {
                        return IncognitoUtils.isIncognitoModeEnabled(profile);
                    }
                });

        /* If the current device is LFF device w/ physical keyboard attached,
         * then initialize the search box only; Otherwise initialize the whole toolbar
         */
        if (!mIsLargeFormFactorDevice) {
            mToolbar.initializeSearchView(
                    this, R.string.history_manager_search, R.id.search_menu_id);
        } else {
            mToolbar.initializeInlineSearchView(this, R.id.search_menu_id);
            ViewGroup searchBoxContainer =
                    mToolbar.initializeSearchBoxContainer(
                            mSelectableListLayout, R.string.history_manager_search);
            mSelectableListLayout.addInlineSearchBox(searchBoxContainer);
        }

        mToolbar.setInfoMenuItem(R.id.info_menu_id);
        mToolbar.updateInfoMenuItem(shouldShowInfoButton(), shouldShowInfoHeaderIfAvailable());

        // Make the toolbar focusable, so that focus transitions can move out from descendents of
        // the toolbar to the neighboring delete button, and automatically to other items on the
        // HistoryPage such as the list of HistoryItem(s).
        mToolbar.setFocusable(true);

        // 4. Width constrain the SelectableListLayout.
        if (!isDesktopLayoutEnabled) {
            mSelectableListLayout.configureWideDisplayStyle();
        }

        // 5. Initialize empty view.
        initializeEmptyView();

        // 6. Load items.
        mContentManager.startLoadingItems();

        setContentView(mainView);
        mRootView.addView(mContentView);
        mSelectableListLayout
                .getHandleBackPressChangedSupplier()
                .addSyncObserverAndPostIfNonNull(mBackPressStateObserver);

        onBackPressStateChanged(); // Initialize back press State.
        mContentManager.maybeQueryApps();
        mContentManager.maybeQueryClients();
        mContentManager.maybeQueryTimePeriodOptions();

        mContentManager.getAdapter().setIsLargeFormFactorDevice(mIsLargeFormFactorDevice);
    }

    private void initializeEmptyView() {
        int imgResId =
                mLaunchedForApp
                        ? R.drawable.history_app_empty_state_illustration
                        : R.drawable.history_empty_state_illustration;
        int subjResId =
                mLaunchedForApp
                        ? R.string.history_manager_app_specific_empty_state_title
                        : R.string.history_manager_empty_state;
        Resources res = mActivity.getResources();
        String descText;
        if (mLaunchedForApp) {
            assert mAppId != null;
            assumeNonNull(mContentManager);
            FilterItem<String> appInfo = mContentManager.getAppInfoCache().get(mAppId);
            descText =
                    res.getString(
                            R.string.history_manager_app_specific_empty_state_description,
                            appInfo != null ? appInfo.label : "");
        } else {
            descText =
                    res.getString(R.string.history_manager_empty_state_view_or_clear_page_visited);
        }

        mEmptyView =
                assumeNonNull(mSelectableListLayout)
                        .initializeEmptyStateView(imgResId, subjResId, descText);
    }

    /**
     * @return Whether the history manager UI is displayed in a separate activity than the main
     *     Chrome activity.
     */
    public boolean isDisplayedInSeparateActivity() {
        return mIsSeparateActivity;
    }

    @Override
    public boolean onMenuItemClick(MenuItem item) {
        assumeNonNull(mToolbar);
        assumeNonNull(mContentManager);
        assumeNonNull(mSelectableListLayout);
        assumeNonNull(mSelectionDelegate);

        mToolbar.hideOverflowMenu();

        if (item.getItemId() == R.id.close_menu_id && isDisplayedInSeparateActivity()) {
            mActivity.finish();
            return true;
        } else if (item.getItemId() == R.id.selection_mode_open_in_new_tab) {
            openItemsInNewTabs(mSelectionDelegate.getSelectedItemsAsList(), false);
            return true;
        } else if (item.getItemId() == R.id.selection_mode_copy_link) {
            mUmaRecorder.recordCopyLink(mIsSearching);
            Clipboard.getInstance()
                    .setText(mSelectionDelegate.getSelectedItemsAsList().get(0).getUrl().getSpec());
            mSelectionDelegate.clearSelection();
            Snackbar snackbar =
                    Snackbar.make(
                            mActivity.getString(R.string.copied),
                            this,
                            Snackbar.TYPE_NOTIFICATION,
                            Snackbar.UMA_HISTORY_LINK_COPIED);
            mSnackbarManager.showSnackbar(snackbar);
            return true;
        } else if (item.getItemId() == R.id.selection_mode_open_in_incognito) {
            openItemsInNewTabs(mSelectionDelegate.getSelectedItemsAsList(), true);
            return true;
        } else if (item.getItemId() == R.id.selection_mode_delete_menu_id) {
            mUmaRecorder.recordRemoveSelected(mIsSearching);

            for (HistoryItem historyItem : mSelectionDelegate.getSelectedItems()) {
                mContentManager.markItemForRemoval(historyItem);
            }

            mContentManager.removeItems();
            mSelectionDelegate.clearSelection();

            return true;
        } else if (item.getItemId() == R.id.search_menu_id) {
            enterSearchMode(true);
            return true;
        } else if (item.getItemId() == R.id.info_menu_id) {
            toggleInfoHeaderVisibility();
        }
        return false;
    }

    private void enterSearchMode(boolean showKeyboard) {
        assumeNonNull(mContentManager);
        assumeNonNull(mToolbar);
        assumeNonNull(mSelectableListLayout);

        mContentManager.getAdapter().onSearchStart();
        mToolbar.showSearchView(showKeyboard);
        String searchEmptyString = getSearchEmptyString();
        mSelectableListLayout.onStartSearch(
                searchEmptyString, R.string.history_manager_empty_state_view_or_open_more_history);
        mUmaRecorder.recordSearchHistory();
        mIsSearching = true;
    }

    public void setQuery(String query) {
        if (mToolbar == null) {
            // In the Incognito mode, we don't have the query box.
            return;
        }

        if (!mIsLargeFormFactorDevice && !mIsSearching) {
            enterSearchMode(false);
        }
        mToolbar.setSearchText(query);
    }

    private void toggleInfoHeaderVisibility() {
        assumeNonNull(mToolbar);
        assumeNonNull(mContentManager);
        boolean shouldShowInfoHeader =
                !mContentManager.getShouldShowPrivacyDisclaimersIfAvailable();
        assumeNonNull(mHeaderPref).setVisible(shouldShowInfoHeader);
        mToolbar.updateInfoMenuItem(shouldShowInfoButton(), shouldShowInfoHeader);
        mContentManager.updatePrivacyDisclaimers(shouldShowInfoHeader);
        mShouldShowPrivacyDisclaimerSupplier.set(
                shouldShowInfoHeader && mContentManager.isInfoHeaderAvailable());
    }

    private String getSearchEmptyString() {
        if (mLaunchedForApp) {
            return mActivity.getString(R.string.history_manager_app_specific_history_no_results);
        }
        String defaultSearchEngineName = null;
        TemplateUrl dseTemplateUrl =
                TemplateUrlServiceFactory.getForProfile(mProfile)
                        .getDefaultSearchEngineTemplateUrl();
        if (dseTemplateUrl != null) defaultSearchEngineName = dseTemplateUrl.getShortName();
        return defaultSearchEngineName == null
                ? mActivity.getString(R.string.history_manager_no_results_no_dse)
                : mActivity.getString(R.string.history_manager_no_results, defaultSearchEngineName);
    }

    /** Reloads the history items. */
    public void reload() {
        if (mContentManager != null) {
            mContentManager.startLoadingItems();
        }
    }

    private void showHistoryPane() {
        // TODO(crbug.com/546215044): embed the history pane.
    }

    private void showTabsFromOtherDevicesPane() {
        // TODO(crbug.com/546215044): embed the cross device pane.
    }

    /**
     * @return The view that shows the main browsing history UI.
     */
    public ViewGroup getView() {
        return mRootView;
    }

    /**
     * @return The view that shows the list content below toolbar.
     */
    private View getListContentView() {
        return mActivity.findViewById(R.id.list_content);
    }

    /**
     * @return The placeholder view to be shown instead of history UI in incognito mode.
     */
    private ViewGroup getIncognitoHistoryPlaceholderView() {
        ViewGroup placeholderView =
                (ViewGroup)
                        LayoutInflater.from(mActivity)
                                .inflate(R.layout.incognito_history_placeholder, null);
        ImageButton dismissButton =
                placeholderView.findViewById(R.id.close_history_placeholder_button);
        if (mIsSeparateActivity) {
            dismissButton.setOnClickListener(_ -> mActivity.finish());
        } else {
            dismissButton.setVisibility(View.GONE);
        }
        placeholderView.setFocusable(true);
        placeholderView.setFocusableInTouchMode(true);
        // Prevent Android's default focus highlight scrim from tinting the placeholder container.
        placeholderView.setDefaultFocusHighlightEnabled(false);
        return placeholderView;
    }

    private void setContentView(ViewGroup contentView) {
        mContentView = contentView;
        onBackPressStateChanged();
    }

    /** Called when the activity/native page is destroyed. */
    public void onDestroyed() {
        if (mIsIncognito) {
            // If Incognito placeholder is shown no need to call any destroy method.
            return;
        }

        if (mDesktopNavigationCoordinator != null) {
            mDesktopNavigationCoordinator.destroy();
            mDesktopNavigationCoordinator = null;
        }

        if (mSelectionDelegate != null) {
            mSelectionDelegate.removeObserver(this);
        }

        if (mSelectableListLayout != null) {
            mSelectableListLayout
                    .getHandleBackPressChangedSupplier()
                    .removeObserver(mBackPressStateObserver);
            mSelectableListLayout.onDestroyed();
            assumeNonNull(mContentManager).onDestroyed();
        }
    }

    // BackPressHandler implementation.
    @Override
    public @BackPressResult int handleBackPress() {
        return onBackPressed() ? BackPressResult.SUCCESS : BackPressResult.FAILURE;
    }

    @Override
    public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
        return mBackPressStateSupplier;
    }

    private void onBackPressStateChanged() {
        assumeNonNull(mSelectableListLayout);
        mBackPressStateSupplier.set(
                mSelectableListLayout.getHandleBackPressChangedSupplier().get());
    }

    @Override
    public void onSearchTextChanged(String query) {
        assumeNonNull(mSelectionDelegate);
        boolean isLargeScreenWithKeyboard =
                DeviceInput.supportsKeyboard(mActivity)
                        && DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity);
        if (isLargeScreenWithKeyboard && mSelectionDelegate.isSelectionEnabled()) {
            mSelectionDelegate.clearSelection();
        }
        assumeNonNull(mContentManager).search(query);
    }

    @Override
    public void onEndSearch() {
        assumeNonNull(mContentManager).onEndSearch();
        assumeNonNull(mSelectableListLayout).onEndSearch();
        mIsSearching = false;
    }

    /**
     * @return The SelectableListLayout that displays HistoryItems.
     */
    public @Nullable SelectableListLayout<HistoryItem> getSelectableListLayout() {
        return mSelectableListLayout;
    }

    protected void finish() {
        mActivity.finish();
    }

    private void openItemsInNewTabs(List<HistoryItem> items, boolean isIncognito) {
        mUmaRecorder.recordOpenInTabs(mIsSearching, isIncognito);
        assumeNonNull(mContentManager).openItemsInNewTab(items, isIncognito);
    }

    /**
     * Called when the user presses the back key. This is only going to be called when the history
     * UI is shown in a separate activity rather inside a tab.
     *
     * @return True if manager handles this event, false if it decides to ignore.
     */
    private boolean onBackPressed() {
        if (mIsIncognito || mSelectableListLayout == null) {
            // If Incognito placeholder is shown, the back press should handled by HistoryActivity.
            return false;
        }
        return mSelectableListLayout.onBackPressed();
    }

    /**
     * @return True if info menu item should be shown on history toolbar, false otherwise.
     */
    private boolean shouldShowInfoButton() {
        assumeNonNull(mContentManager);
        assumeNonNull(mSelectionDelegate);
        assumeNonNull(mToolbar);
        LinearLayoutManager layoutManager =
                (LinearLayoutManager) mContentManager.getRecyclerView().getLayoutManager();
        // Before the RecyclerView binds its items, LinearLayoutManager#firstVisibleItemPosition()
        // returns {@link RecyclerView#NO_POSITION}. If #findVisibleItemPosition() returns
        // NO_POSITION, the current adapter position should not prevent the info button from being
        // displayed if all of the other criteria is met. See crbug.com/41339744#comment4.
        boolean firstAdapterItemScrolledOff =
                assumeNonNull(layoutManager).findFirstVisibleItemPosition() > 0;

        return !firstAdapterItemScrolledOff
                && mContentManager.isInfoHeaderAvailable()
                && mContentManager.getItemCount() > 0
                && !mToolbar.isSearching()
                && !mSelectionDelegate.isSelectionEnabled();
    }

    private void showIph() {
        AppSpecificHistoryIphController iphController =
                new AppSpecificHistoryIphController(mActivity, () -> mProfile);
        iphController.maybeShowIph();
    }

    /**
     * @return True if the available privacy disclaimers should be shown. Note that this may return
     *     true even if there are currently no privacy disclaimers.
     */
    private boolean shouldShowInfoHeaderIfAvailable() {
        return assumeNonNull(mContentManager).getShouldShowPrivacyDisclaimersIfAvailable();
    }

    private void recordSelectionEstablished() {
        mUmaRecorder.recordSelectionEstablished(mIsSearching);
    }

    @Override
    public void onSelectionStateChange(List<HistoryItem> selectedItems) {
        assumeNonNull(mContentManager)
                .setSelectionActive(assumeNonNull(mSelectionDelegate).isSelectionEnabled());
    }

    @Override
    public void onAction(@Nullable Object actionData) {
        // Handler for the link copied snackbar. Do nothing.
    }

    @Override
    public void onDismissNoAction(@Nullable Object actionData) {
        // Handler for the link copied snackbar. Do nothing.
    }

    // HistoryContentManager.Observer
    @Override
    public void onScrolledCallback(boolean loadedMore) {
        // Show info button if available if first visible position is close to info header;
        // otherwise hide info button.
        assumeNonNull(mToolbar)
                .updateInfoMenuItem(shouldShowInfoButton(), shouldShowInfoHeaderIfAvailable());
        if (loadedMore) {
            mUmaRecorder.recordLoadMoreOnScroll(mIsSearching);
        }
    }

    // HistoryContentManager.Observer
    @Override
    public void onItemClicked(HistoryItem item) {
        mUmaRecorder.recordOpenItem(mIsSearching);
    }

    // HistoryContentManager.Observer
    @Override
    public void onItemRemoved(HistoryItem item) {
        mUmaRecorder.recordRemoveItem(mIsSearching);
        assumeNonNull(mSelectionDelegate);
        if (mSelectionDelegate.isItemSelected(item)) {
            mSelectionDelegate.toggleSelectionForItem(item);
        }
    }

    // HistoryContentManager.Observer
    @Override
    public void onClearBrowsingDataClicked() {
        mUmaRecorder.recordClearBrowsingData();
        // Opens the clear browsing data preference.
        SettingsNavigation settingsNavigation =
                SettingsNavigationFactory.createSettingsNavigation();
        settingsNavigation.startSettings(
                mActivity, SettingsNavigation.SettingsFragment.CLEAR_BROWSING_DATA);
    }

    // HistoryContentManager.Observer
    @Override
    public void onPrivacyDisclaimerHasChanged() {
        assumeNonNull(mToolbar);
        assumeNonNull(mContentManager);
        mToolbar.updateInfoMenuItem(shouldShowInfoButton(), shouldShowInfoHeaderIfAvailable());
        mShouldShowPrivacyDisclaimerSupplier.set(
                mContentManager.getShouldShowPrivacyDisclaimersIfAvailable()
                        && mContentManager.isInfoHeaderAvailable());
    }

    @Override
    public void onOpenFullChromeHistoryClicked() {
        mUrlOpener.openFullChromeHistory();
        mUmaRecorder.recordOpenFullHistory();
    }

    // HistoryContentManager.Observer
    @Override
    public void onUserAccountStateChanged() {
        assumeNonNull(mToolbar).onSignInStateChange();
        mShouldShowClearBrowsingDataSupplier.set(
                assumeNonNull(mContentManager).getShouldShowClearData());
    }

    // HistoryContentManager.Observer
    @Override
    public void onHistoryDeletedExternally() {}

    TextView getEmptyViewForTests() {
        return mEmptyView;
    }

    public @Nullable HistoryContentManager getContentManagerForTests() {
        return mContentManager;
    }

    @Nullable SelectionDelegate<HistoryItem> getSelectionDelegateForTests() {
        return mSelectionDelegate;
    }

    @Nullable HistoryManagerToolbar getToolbarForTests() {
        return mToolbar;
    }

    InfoHeaderPref getInfoHeaderPrefForTests() {
        return assumeNonNull(mHeaderPref);
    }
}
