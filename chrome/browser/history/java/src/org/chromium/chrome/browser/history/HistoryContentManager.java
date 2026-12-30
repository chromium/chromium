// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.drawable.Drawable;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.TextUtils;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.view.ViewGroup;

import androidx.annotation.StringDef;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerView.OnScrollListener;
import androidx.recyclerview.widget.RecyclerView.ViewHolder;

import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TimeUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.history.FilterSheetCoordinator.FilterItem;
import org.chromium.chrome.browser.history.HistoryProvider.TimePeriodOption;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.PrefServiceUtil;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager.SignInStateObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.AsyncTabLauncher;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorSupplier;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.browser.ui.signin.signin_promo.HistoryPageSigninPromoDelegate;
import org.chromium.chrome.browser.ui.signin.signin_promo.SigninPromoCoordinator;
import org.chromium.chrome.browser.util.ChromeAccessibilityUtil;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.util.ConversionUtils;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableItemViewHolder;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.critical_actions.OpenConversationResult;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefChangeRegistrar.PrefObserver;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.function.Supplier;

/** Displays and manages the content view / list UI for browsing history. */
@NullMarked
public class HistoryContentManager implements SignInStateObserver, PrefObserver {
    /** Interface for a class that wants to receive updates from this Manager. */
    public interface Observer {
        /**
         * Called after the content view was scrolled.
         *
         * @param loadedMore A boolean indicating if more items were loaded.
         */
        void onScrolledCallback(boolean loadedMore);

        /**
         * Called after a user clicked on a HistoryItem.
         *
         * @param item The item that has been clicked.
         */
        void onItemClicked(HistoryItem item);

        /**
         * Called after a user removed this HistoryItem.
         *
         * @param item The item that has been removed.
         */
        void onItemRemoved(HistoryItem item);

        /** Called after a user clicks the clear data button. */
        void onClearBrowsingDataClicked();

        /** Called to notify when the privacy disclaimer visibility has changed. */
        void onPrivacyDisclaimerHasChanged();

        /** Called after a user clicks the open full Chrome history button. */
        void onOpenFullChromeHistoryClicked();

        /** Called to notify when the user's sign in or pref state has changed. */
        void onUserAccountStateChanged();

        /**
         * Called when history has been deleted by some party external to the currently visible
         * history UI, e.g. via "clear browsing data."
         */
        void onHistoryDeletedExternally();
    }

    private static final int FAVICON_MAX_CACHE_SIZE_BYTES =
            10 * ConversionUtils.BYTES_PER_MEGABYTE; // 10MB
    @VisibleForTesting static final long RETRY_PENDING_WEB_HISTORY_COOLDOWN_MS = 500L;
    // PageTransition value to use for all URL requests triggered by the history page.
    public static final int PAGE_TRANSITION_TYPE = PageTransition.AUTO_BOOKMARK;

    /** Various options for filtering history by actor. */
    @StringDef({ActorFilter.USER, ActorFilter.ACTOR, ActorFilter.ANY})
    @Retention(RetentionPolicy.SOURCE)
    public @interface ActorFilter {
        /** Only visits with source other than `SOURCE_ACTOR` are included. */
        String USER = "userVisits";

        /** Only visits with source `SOURCE_ACTOR` are included. */
        String ACTOR = "actorVisits";

        /** All visits are included. */
        String ANY = "allVisits";
    }

    private static @Nullable HistoryProvider sProviderForTests;
    private static @Nullable Boolean sIsScrollToLoadDisabledForTests;

    private final Activity mActivity;
    private final Observer mObserver;
    private final boolean mIsSeparateActivity;
    private final Profile mProfile;
    private final boolean mIsScrollToLoadDisabled;
    private final boolean mShouldShowClearDataIfAvailable;
    private final HistoryUmaRecorder mUmaRecorder;
    private final @Nullable String mHostName;
    private final @Nullable Runnable mHideSoftKeyboard;

    private final boolean mShowAppFilter;
    private final boolean mShowHostFilter;
    private final boolean mShowClientFilter;
    private final boolean mShowActorFilter;
    private final boolean mShowTimePeriodFilter;

    private final HistoryFilterChip<String> mAppFilter;
    private final HistoryFilterChip<String> mHostFilter;
    private final HistoryFilterChip<List<String>> mClientFilter;
    private final HistoryFilterChip<String> mActorFilter;
    private final HistoryFilterChip<TimePeriodOption> mTimePeriodFilter;
    private final List<HistoryFilterChip<?>> mFilterChips;
    private @Nullable View mResetFiltersButton;
    private boolean mHostInfoListInitialized;
    private boolean mIsDestroyed;
    // Whether a critical action's Gemini conversation is being looked up.
    private boolean mIsOpeningCriticalActionConversation;

    private final @Nullable Supplier<BottomSheetController> mBottomSheetControllerSupplier;
    private final @Nullable SnackbarManager mSnackbarManager;
    private final @Nullable WindowAndroid mWindowAndroid;
    private final @Nullable Supplier<@Nullable Tab> mTabSupplier;
    private final HistoryProvider mHistoryProvider;
    private final CriticalActionLinkoutLauncher mCriticalActionLinkoutLauncher;
    private final AppInfoCache mAppInfoCache;
    private final @Nullable Runnable mOpenHistoryItemCallback;
    // Null when shown in the Page Info UI.
    private final @Nullable SigninPromoCoordinator mHistorySyncPromoCoordinator;
    private final HistoryAdapter mHistoryAdapter;
    private final RecyclerView mRecyclerView;
    private final OnScrollListener mOnScrollListener =
            new OnScrollListener() {
                @Override
                public void onScrolled(RecyclerView recyclerView, int dx, int dy) {
                    onRecyclerViewScrolled(dy);
                }
            };
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mMaybeLoadMoreItemsRunnable = this::maybeLoadMoreItems;
    private LargeIconBridge mLargeIconBridge;
    private final SelectionDelegate<HistoryItem> mSelectionDelegate;
    private boolean mShouldShowPrivacyDisclaimers;
    private final boolean mLaunchedForApp;
    private final PrefChangeRegistrar mPrefChangeRegistrar;
    private final @Nullable String mAppId;

    private long mAppQueryStartMs;
    private long mLastWebHistoryRetryMs = -RETRY_PENDING_WEB_HISTORY_COOLDOWN_MS;
    private final AsyncTabLauncher mRegularAsyncTabLauncher;
    private final AsyncTabLauncher mIncognitoAsyncTabLauncher;
    private final @Nullable HistoryUrlOpener mUrlOpener;

    /**
     * Creates a new HistoryContentManager for the Page Info UI. See {@link
     * #HistoryContentManager()}.
     *
     * <p>The Page Info UI is accessed by clicking the security indicator (e.g., lock icon) in the
     * omnibox for the currently active web page. As opposed to the standard history view, the
     * history UI triggered from the Page Info UI is more lightweight: it provides context about the
     * user's past interactions with this specific site or origin. It also contains less headers and
     * allows less interactions with the history items.
     *
     * @param activity The Activity associated with the HistoryContentManager.
     * @param observer The Observer to receive updates from this manager.
     * @param profile The non-off-the-record Profile associated with this history.
     * @param hostName The hostName to retrieve history entries for, or null for all hosts.
     * @param tabSupplier Supplies the current tab, null if the history UI will be shown in a
     *     separate activity.
     * @param umaRecorder Records UMA user action/histograms.
     * @param historyProvider Provider of methods for querying and managing browsing history.
     * @param regularAsyncTabLauncher Class to launch tabs asynchronously when a history item is
     *     opened in a new tab.
     * @param incognitoAsyncTabLauncher Class to launch incognito tabs asynchronously when a history
     *     item is opened in a new tab.
     * @param criticalActionLinkoutLauncherFactory Creates the launcher of critical action linkouts.
     */
    public static HistoryContentManager createForPageInfo(
            Activity activity,
            Observer observer,
            Profile profile,
            String hostName,
            Supplier<@Nullable Tab> tabSupplier,
            HistoryUmaRecorder umaRecorder,
            HistoryProvider historyProvider,
            AsyncTabLauncher regularAsyncTabLauncher,
            AsyncTabLauncher incognitoAsyncTabLauncher,
            CriticalActionLinkoutLauncher.Factory criticalActionLinkoutLauncherFactory) {

        return new HistoryContentManager(
                /* windowAndroid= */ null,
                activity,
                observer,
                /* isSeparateActivity= */ false,
                /* profile= */ profile,
                /* shouldShowPrivacyDisclaimers= */ true,
                /* shouldShowClearDataIfAvailable= */ false,
                /* canShowSigninPromo= */ false,
                hostName,
                /* selectionDelegate= */ null,
                /* bottomSheetControllerSupplier= */ null,
                /* modalDialogManagerSupplier= */ null,
                /* snackbarManager= */ null,
                /* activityResultTracker= */ null,
                tabSupplier,
                /* hideSoftKeyboard= */ null,
                umaRecorder,
                historyProvider,
                null,
                /* launchedForApp= */ false,
                /* showAppFilter= */ false,
                /* showHostFilter= */ false,
                /* showClientFilter= */ false,
                /* showActorFilter= */ false,
                /* showTimePeriodFilter= */ false,
                /* shouldClusterByDomain= */ false,
                /* openHistoryItemCallback= */ null,
                regularAsyncTabLauncher,
                incognitoAsyncTabLauncher,
                /* urlOpener= */ null,
                criticalActionLinkoutLauncherFactory,
                /* signinAndHistorySyncActivityLauncher= */ null,
                /* deviceLockActivityLauncher= */ null);
    }

    /**
     * Creates a new HistoryContentManager for a standard history view. See {@link
     * #HistoryContentManager()}.
     *
     * <p>The standard history view is able to show the user's entire browsing history, and to allow
     * the users to search, filter, and delete entries across all sites and potentially synced
     * devices. It's different from the Page Info history UI which only shows the user's past
     * interactions with the currently shown web site/origin.
     *
     * @param windowAndroid The current {@link WindowAndroid} showing the history UI.
     * @param activity The Activity associated with the HistoryContentManager.
     * @param observer The Observer to receive updates from this manager.
     * @param isSeparateActivity Whether the history UI will be shown in a separate activity than
     *     the main Chrome activity.
     * @param profile The non-off-the-record Profile associated with this history.
     * @param shouldShowPrivacyDisclaimers Whether the privacy disclaimers should be shown, if
     *     available.
     * @param shouldShowClearDataIfAvailable Whether to show the clear history button if available.
     * @param selectionDelegate A class responsible for handling list item selection, null for
     *     unselectable items.
     * @param bottomSheetController Supplier of the {@link BottomSheetController}.
     * @param modalDialogManagerSupplier Supplier of the {@link ModalDialogManager}.
     * @param snackbarManager The {@link SnackbarManager} used to display snackbars.
     * @param activityResultTracker Tracker of activity results.
     * @param tabSupplier Supplies the current tab, null if the history UI will be shown in a
     *     separate activity.
     * @param umaRecorder Records UMA user action/histograms.
     * @param historyProvider Provider of methods for querying and managing browsing history.
     * @param appId The ID of the application from which the history activity is launched, passed as
     *     the client package name.
     * @param launchedForApp Whether history UI is launched for app-specific history.
     * @param openHistoryItemCallback Optional callback to be invoked when a history item is opened
     *     in the same activity (not called when opened from a separate activity).
     * @param regularAsyncTabLauncher Class to launch tabs asynchronously when a history item is
     *     opened in a new tab.
     * @param incognitoAsyncTabLauncher Class to launch incognito tabs asynchronously when a history
     *     item is opened in a new tab.
     * @param urlOpener Opens history URLs for separate-activity opens and multi-item incognito
     *     opens from HistoryPage/HistoryPane.
     * @param criticalActionLinkoutLauncherFactory Creates the launcher of critical action linkouts.
     * @param signinAndHistorySyncActivityLauncher Launches the sign-in and history sync activity.
     * @param deviceLockActivityLauncher Launches the device lock activity.
     */
    public static HistoryContentManager create(
            WindowAndroid windowAndroid,
            Activity activity,
            Observer observer,
            boolean isSeparateActivity,
            Profile profile,
            boolean shouldShowPrivacyDisclaimers,
            boolean shouldShowClearDataIfAvailable,
            SelectionDelegate<HistoryItem> selectionDelegate,
            Supplier<BottomSheetController> bottomSheetController,
            Supplier<ModalDialogManager> modalDialogManagerSupplier,
            SnackbarManager snackbarManager,
            ActivityResultTracker activityResultTracker,
            @Nullable Supplier<@Nullable Tab> tabSupplier,
            Runnable hideSoftKeyboard,
            HistoryUmaRecorder umaRecorder,
            HistoryProvider historyProvider,
            @Nullable String appId,
            boolean launchedForApp,
            boolean showAppFilter,
            boolean shouldClusterByDomain,
            @Nullable Runnable openHistoryItemCallback,
            AsyncTabLauncher regularAsyncTabLauncher,
            AsyncTabLauncher incognitoAsyncTabLauncher,
            HistoryUrlOpener urlOpener,
            CriticalActionLinkoutLauncher.Factory criticalActionLinkoutLauncherFactory,
            SigninAndHistorySyncActivityLauncher signinAndHistorySyncActivityLauncher,
            DeviceLockActivityLauncher deviceLockActivityLauncher) {

        return new HistoryContentManager(
                windowAndroid,
                activity,
                observer,
                isSeparateActivity,
                profile,
                shouldShowPrivacyDisclaimers,
                shouldShowClearDataIfAvailable,
                /* canShowSigninPromo= */ true,
                /* hostName= */ null,
                selectionDelegate,
                bottomSheetController,
                modalDialogManagerSupplier,
                snackbarManager,
                activityResultTracker,
                tabSupplier,
                hideSoftKeyboard,
                umaRecorder,
                historyProvider,
                appId,
                launchedForApp,
                showAppFilter,
                /* showHostFilter= */ true,
                /* showClientFilter= */ true,
                /* showActorFilter= */ true,
                /* showTimePeriodFilter= */ true,
                shouldClusterByDomain,
                openHistoryItemCallback,
                regularAsyncTabLauncher,
                incognitoAsyncTabLauncher,
                urlOpener,
                criticalActionLinkoutLauncherFactory,
                signinAndHistorySyncActivityLauncher,
                deviceLockActivityLauncher);
    }

    private HistoryContentManager(
            @Nullable WindowAndroid windowAndroid,
            Activity activity,
            Observer observer,
            boolean isSeparateActivity,
            Profile profile,
            boolean shouldShowPrivacyDisclaimers,
            boolean shouldShowClearDataIfAvailable,
            boolean canShowSigninPromo,
            @Nullable String hostName,
            @Nullable SelectionDelegate<HistoryItem> selectionDelegate,
            @Nullable Supplier<BottomSheetController> bottomSheetControllerSupplier,
            @Nullable Supplier<ModalDialogManager> modalDialogManagerSupplier,
            @Nullable SnackbarManager snackbarManager,
            @Nullable ActivityResultTracker activityResultTracker,
            @Nullable Supplier<@Nullable Tab> tabSupplier,
            @Nullable Runnable hideSoftKeyboard,
            HistoryUmaRecorder umaRecorder,
            HistoryProvider historyProvider,
            @Nullable String appId,
            boolean launchedForApp,
            boolean showAppFilter,
            boolean showHostFilter,
            boolean showClientFilter,
            boolean showActorFilter,
            boolean showTimePeriodFilter,
            boolean shouldClusterByDomain,
            @Nullable Runnable openHistoryItemCallback,
            AsyncTabLauncher regularAsyncTabLauncher,
            AsyncTabLauncher incognitoAsyncTabLauncher,
            @Nullable HistoryUrlOpener urlOpener,
            CriticalActionLinkoutLauncher.Factory criticalActionLinkoutLauncherFactory,
            @Nullable SigninAndHistorySyncActivityLauncher signinAndHistorySyncActivityLauncher,
            @Nullable DeviceLockActivityLauncher deviceLockActivityLauncher) {
        assert !profile.isOffTheRecord();
        mActivity = activity;
        mObserver = observer;
        mIsSeparateActivity = isSeparateActivity;
        mProfile = profile;
        mBottomSheetControllerSupplier = bottomSheetControllerSupplier;
        mSnackbarManager = snackbarManager;
        mWindowAndroid = windowAndroid;
        mHideSoftKeyboard = hideSoftKeyboard;
        mShowAppFilter = showAppFilter;
        mShowHostFilter = showHostFilter;
        mShowClientFilter = showClientFilter;
        mShowActorFilter = showActorFilter;
        mShowTimePeriodFilter = showTimePeriodFilter;
        mShouldShowPrivacyDisclaimers = shouldShowPrivacyDisclaimers;
        mShouldShowClearDataIfAvailable = shouldShowClearDataIfAvailable;
        mHostName = hostName;
        mUmaRecorder = umaRecorder;
        mIsScrollToLoadDisabled =
                ChromeAccessibilityUtil.get().isAccessibilityEnabled()
                        || UiUtils.isHardwareKeyboardAttached();
        mAppId = appId;
        mLaunchedForApp = launchedForApp;
        mOpenHistoryItemCallback = openHistoryItemCallback;
        mRegularAsyncTabLauncher = regularAsyncTabLauncher;
        mIncognitoAsyncTabLauncher = incognitoAsyncTabLauncher;
        mUrlOpener = urlOpener;
        mSelectionDelegate =
                selectionDelegate != null
                        ? selectionDelegate
                        : new SelectionDelegate<>() {
                            @Override
                            public boolean toggleSelectionForItem(HistoryItem bookmark) {
                                return false;
                            }

                            @Override
                            public boolean isItemSelected(HistoryItem item) {
                                return false;
                            }

                            @Override
                            public boolean isSelectionEnabled() {
                                return false;
                            }
                        };
        mTabSupplier = tabSupplier;
        mCriticalActionLinkoutLauncher =
                criticalActionLinkoutLauncherFactory.create(
                        activity, profile, modalDialogManagerSupplier, tabSupplier);

        if (canShowSigninPromo) {
            assert signinAndHistorySyncActivityLauncher != null;
            assert deviceLockActivityLauncher != null;
            mHistorySyncPromoCoordinator =
                    new SigninPromoCoordinator(
                            assumeNonNull(windowAndroid),
                            mActivity,
                            profile,
                            assumeNonNull(activityResultTracker),
                            signinAndHistorySyncActivityLauncher,
                            assertNonNull(bottomSheetControllerSupplier),
                            assumeNonNull(modalDialogManagerSupplier).get(),
                            assumeNonNull(snackbarManager),
                            deviceLockActivityLauncher,
                            new HistoryPageSigninPromoDelegate(
                                    mActivity,
                                    profile,
                                    signinAndHistorySyncActivityLauncher,
                                    this::updateHistorySyncPromoVisibility,
                                    /* isCreatedInCct= */ launchedForApp));
        } else {
            mHistorySyncPromoCoordinator = null;
        }

        if (sProviderForTests != null && historyProvider != sProviderForTests) {
            historyProvider.destroy();
        }
        mHistoryProvider = sProviderForTests != null ? sProviderForTests : historyProvider;
        mHistoryAdapter =
                new HistoryAdapter(
                        this,
                        mHistoryProvider,
                        mHistorySyncPromoCoordinator,
                        shouldClusterByDomain);

        boolean hasOtherFilters =
                showHostFilter()
                        || showClientFilter()
                        || showActorFilter()
                        || showTimePeriodFilter();
        int appFilterChipText =
                hasOtherFilters
                        ? R.string.history_app_filter_chip_text
                        : R.string.history_filter_by_app;
        mAppFilter =
                new HistoryFilterChip<>(
                        R.id.app_history_filter_chip,
                        /* chipTextResId= */ appFilterChipText,
                        /* sheetHeaderResId= */ R.string.history_filter_by_app,
                        showAppFilter(),
                        this::onAppFilterUpdated,
                        mUmaRecorder::recordAppFilterSheetOpened);
        mHostFilter =
                new HistoryFilterChip<>(
                        R.id.host_history_filter_chip,
                        /* chipTextResId= */ R.string.history_host_filter_chip_text,
                        /* sheetHeaderResId= */ R.string.history_filter_by_host,
                        showHostFilter(),
                        this::onHostFilterUpdated,
                        mUmaRecorder::recordHostFilterSheetOpened);
        mClientFilter =
                new HistoryFilterChip<>(
                        R.id.client_history_filter_chip,
                        /* chipTextResId= */ R.string.history_client_filter_chip_text,
                        /* sheetHeaderResId= */ R.string.history_filter_by_client,
                        showClientFilter(),
                        this::onClientFilterUpdated,
                        mUmaRecorder::recordDeviceFilterSheetOpened);
        mActorFilter =
                new HistoryFilterChip<>(
                        R.id.actor_history_filter_chip,
                        /* chipTextResId= */ R.string.history_actor_filter_chip_text,
                        /* sheetHeaderResId= */ R.string.history_actor_filter_sheet_header,
                        showActorFilter(),
                        this::onActorFilterUpdated,
                        mUmaRecorder::recordActorFilterSheetOpened);
        mTimePeriodFilter =
                new HistoryFilterChip<>(
                        R.id.time_period_history_filter_chip,
                        /* chipTextResId= */ R.string.history_time_period_filter_chip_text,
                        /* sheetHeaderResId= */ R.string.history_filter_by_time_period,
                        showTimePeriodFilter(),
                        this::onTimePeriodFilterUpdated,
                        mUmaRecorder::recordTimePeriodFilterSheetOpened);
        mFilterChips =
                List.of(mAppFilter, mHostFilter, mClientFilter, mActorFilter, mTimePeriodFilter);
        // The actor filter offers a fixed set of options, so no query is needed to populate it.
        maybeBuildActorInfoList();

        // Create a recycler view.
        mRecyclerView =
                new RecyclerView(new ContextThemeWrapper(mActivity, R.style.VerticalRecyclerView));
        mRecyclerView.setId(R.id.history_page_recycler_view);
        mRecyclerView.setLayoutManager(
                new LinearLayoutManager(mActivity) {
                    @Override
                    public void onLayoutCompleted(RecyclerView.State state) {
                        super.onLayoutCompleted(state);
                        // Skip when no more items can load now: after teardown, while a page is
                        // loading, at the end of history, or with scroll to load disabled.
                        // onQueryHistoryComplete() lays the list out again once more can load.
                        if (mIsDestroyed
                                || isScrollToLoadDisabled()
                                || !mHistoryAdapter.canLoadMoreItems()) {
                            return;
                        }
                        // A page holds a fixed number of visits, which can merge into only a
                        // few entries. RecyclerView only calls onScrolled() after a layout if
                        // the visible range changed, so also check after every layout whether
                        // the list is shown near its end and more items should load. Post the
                        // check, because the adapter can't change during a layout.
                        mHandler.removeCallbacks(mMaybeLoadMoreItemsRunnable);
                        mHandler.post(mMaybeLoadMoreItemsRunnable);
                    }
                });
        mRecyclerView.setAdapter(mHistoryAdapter);
        mRecyclerView.setHasFixedSize(true);

        // Create icon bridge to get icons for each entry.
        mLargeIconBridge = new LargeIconBridge(profile);
        ActivityManager activityManager =
                ((ActivityManager)
                        ContextUtils.getApplicationContext()
                                .getSystemService(Context.ACTIVITY_SERVICE));
        int maxSize =
                Math.min(
                        (activityManager.getMemoryClass() / 4) * ConversionUtils.BYTES_PER_MEGABYTE,
                        FAVICON_MAX_CACHE_SIZE_BYTES);
        mLargeIconBridge.createCache(maxSize);

        // Add the scroll listener for the recycler view.
        mRecyclerView.addOnScrollListener(mOnScrollListener);

        // Create header and footer.
        mHistoryAdapter.generateHeaderItems();
        mHistoryAdapter.generateFooterItems();

        // Listen to changes in sign in state.
        assumeNonNull(IdentityServicesProvider.get().getSigninManager(profile))
                .addSignInStateObserver(this);

        // Create PrefChangeRegistrar to receive notifications on preference changes.
        mPrefChangeRegistrar = PrefServiceUtil.createFor(profile);
        mPrefChangeRegistrar.addObserver(Pref.ALLOW_DELETING_BROWSER_HISTORY, this);
        mPrefChangeRegistrar.addObserver(Pref.INCOGNITO_MODE_AVAILABILITY, this);

        mAppInfoCache = new AppInfoCache(mActivity.getPackageManager());
    }

    /** Tell the HistoryContentManager to start loading items. */
    public void startLoadingItems() {
        // Filtering the adapter to only the results from this particular host.
        mHistoryAdapter.setHostName(mHostName);
        mHistoryAdapter.setAppId(mAppId);
        mHistoryAdapter.startLoadingItems();
    }

    /** Query all app IDs from the history database if required. */
    void maybeQueryApps() {
        if (!showAppFilter()) return;

        mAppQueryStartMs = SystemClock.elapsedRealtime();
        mHistoryAdapter.queryApps();
    }

    /** Query all synced clients if required. */
    void maybeQueryClients() {
        if (!showClientFilter()) return;

        mHistoryAdapter.queryClients();
    }

    /** Query the predefined time period options if required. */
    void maybeQueryTimePeriodOptions() {
        if (!showTimePeriodFilter()) return;

        mHistoryAdapter.queryTimePeriodOptions();
    }

    void onQueryAppsComplete(List<String> items) {
        mUmaRecorder.recordQueryAppDuration(SystemClock.elapsedRealtime() - mAppQueryStartMs);
        buildAppInfoList(items);
    }

    void onQueryClientsComplete(List<HistoryProvider.ClientGroup> items) {
        buildClientInfoList(items);
    }

    void onQueryTimePeriodOptionsComplete(List<TimePeriodOption> items) {
        buildTimePeriodInfoList(items);
    }

    /**
     * Build a list of {@link FilterItem} using the app query result.
     *
     * @param appIds List of app IDs found from the history database.
     */
    private void buildAppInfoList(List<String> appIds) {
        var appInfoList = new ArrayList<FilterItem<String>>();
        for (String appId : appIds) {
            FilterItem<String> appInfo = mAppInfoCache.get(appId);
            // Filter out the app whose info cannot be found. TODO: Consider keeping it with
            // a default app.
            if (appInfo != null) appInfoList.add(appInfo);
        }
        mAppFilter.setItems(appInfoList);
    }

    void maybeUpdateHostInfoList(List<HistoryItem> items) {
        if (!showHostFilter() || mHostInfoListInitialized) return;
        mHostInfoListInitialized = true;
        // TODO(b/558644507): Load the real favicon for each host instead of a generic
        // globe icon, similar to how HistoryItemView uses FaviconHelper/RoundedIconGenerator. The
        // items need to be updated again once the favicons are fetched asynchronously.
        Drawable icon = AppCompatResources.getDrawable(mActivity, R.drawable.ic_language_24);
        // TODO(b/558644507): The host filter list logic should be shared across
        // platforms.
        Set<String> seenHosts = new HashSet<>();
        var hostInfoList = new ArrayList<FilterItem<String>>();
        for (HistoryItem item : items) {
            String host = item.getUrl().getHost();
            if (!TextUtils.isEmpty(host) && seenHosts.add(host)) {
                hostInfoList.add(new FilterItem<>(host, icon, host));
            }
        }
        mHostFilter.setItems(hostInfoList);
    }

    private void buildClientInfoList(List<HistoryProvider.ClientGroup> clients) {
        var clientInfoList = new ArrayList<FilterItem<List<String>>>();
        Drawable icon = AppCompatResources.getDrawable(mActivity, R.drawable.devices_black_24dp);
        for (HistoryProvider.ClientGroup client : clients) {
            if (client.clientIds != null && !client.clientIds.isEmpty()) {
                // A client can be associated with multiple IDs. All of them are used when
                // querying history for the selected client.
                String label =
                        (client.name != null && !client.name.isEmpty())
                                ? client.name
                                : client.clientIds.get(0);
                clientInfoList.add(new FilterItem<>(client.clientIds, icon, label));
            }
        }
        mClientFilter.setItems(clientInfoList);
    }

    /** Build the list of {@link FilterItem}s for the actor filter, if the filter is enabled. */
    private void maybeBuildActorInfoList() {
        if (!showActorFilter()) return;

        var actorInfoList = new ArrayList<FilterItem<String>>();
        actorInfoList.add(
                new FilterItem<>(
                        ActorFilter.USER,
                        AppCompatResources.getDrawable(mActivity, R.drawable.ic_person_24dp),
                        mActivity.getString(R.string.history_actor_filter_user)));
        actorInfoList.add(
                new FilterItem<>(
                        ActorFilter.ACTOR,
                        AppCompatResources.getDrawable(
                                mActivity, R.drawable.ic_arrow_selector_spark_24dp),
                        mActivity.getString(R.string.history_actor_filter_actor)));
        mActorFilter.setItems(actorInfoList);
    }

    /**
     * Build the list of {@link FilterItem}s for the time period filter from the predefined time
     * period options computed by the backend.
     *
     * @param options The time period options, in the order they should be shown.
     */
    private void buildTimePeriodInfoList(List<TimePeriodOption> options) {
        var timePeriodInfoList = new ArrayList<FilterItem<TimePeriodOption>>();
        Drawable icon = AppCompatResources.getDrawable(mActivity, R.drawable.ic_history_24dp);
        for (TimePeriodOption option : options) {
            // The chip's unselected state already means "all time", so the option restricting
            // nothing is not offered as a selectable item in the sheet.
            if (option.id == TimePeriodOptionId.ALL_TIME) continue;
            timePeriodInfoList.add(new FilterItem<>(option, icon, option.label));
        }
        mTimePeriodFilter.setItems(timePeriodInfoList);
    }

    /**
     * @return Whether there are any items to show in the filter UI. Could be false if the query is
     *     not completed or the result indeed is empty.
     */
    boolean hasFilterList() {
        for (HistoryFilterChip<?> chip : mFilterChips) {
            if (chip.isVisible()) return true;
        }
        return false;
    }

    /** Returns the {@link RecyclerView} for this {@link HistoryContentManager}. */
    public RecyclerView getRecyclerView() {
        return mRecyclerView;
    }

    /** Returns the {@link HistoryAdapter} for this {@link HistoryContentManager}. */
    public HistoryAdapter getAdapter() {
        return mHistoryAdapter;
    }

    /** Returns the {@link Context} for the associated history view. */
    public Context getContext() {
        return mActivity;
    }

    /** Returns the HistoryUmaRecorder for recording metrics. */
    HistoryUmaRecorder getUmaRecorder() {
        return mUmaRecorder;
    }

    /** Called when the activity/native page is destroyed. */
    @SuppressWarnings("NullAway")
    public void onDestroyed() {
        mIsDestroyed = true;
        mHandler.removeCallbacks(mMaybeLoadMoreItemsRunnable);
        mRecyclerView.removeOnScrollListener(mOnScrollListener);
        mHistoryAdapter.onDestroyed();
        mLargeIconBridge.destroy();
        mLargeIconBridge = null;
        assumeNonNull(IdentityServicesProvider.get().getSigninManager(mProfile))
                .removeSignInStateObserver(this);
        mPrefChangeRegistrar.destroy();
        if (mHistorySyncPromoCoordinator != null) {
            mHistorySyncPromoCoordinator.destroy();
        }
    }

    /**
     * Check if we want to enable the scrolling to load for recycled view. Noting this function will
     * be called during testing with RecycledView == null. Will return False in such case.
     *
     * @return True if accessibility is enabled or a hardware keyboard is attached.
     */
    boolean isScrollToLoadDisabled() {
        if (sIsScrollToLoadDisabledForTests != null) {
            return sIsScrollToLoadDisabledForTests;
        }

        return mIsScrollToLoadDisabled;
    }

    /**
     * @return The ViewHolder for the HistoryItem.
     */
    ViewHolder getHistoryItemViewHolder(View v) {
        return new SelectableItemViewHolder<>(v, mSelectionDelegate);
    }

    /** Binds the ViewHolder with the given HistoryItem. */
    @SuppressWarnings(
            "unchecked") // ViewHolder param from override; always SelectableItemViewHolder.
    public void bindViewHolderForHistoryItem(ViewHolder holder, HistoryItem item) {
        SelectableItemViewHolder<HistoryItem> selectableHolder =
                (SelectableItemViewHolder<HistoryItem>) holder;
        selectableHolder.displayItem(item);
    }

    /**
     * @return Whether to show the remove button in a HistoryItemView.
     */
    int getRemoveItemButtonVisibility() {
        if (!UserPrefs.get(mProfile).getBoolean(Pref.ALLOW_DELETING_BROWSER_HISTORY)) {
            return View.GONE;
        }
        return !mSelectionDelegate.isSelectionEnabled() ? View.VISIBLE : View.INVISIBLE;
    }

    /**
     * Called to notify the content manager that history has been deleted by some party external to
     * the currently visible history UI, e.g. via "clear browsing data."
     */
    void onHistoryDeletedExternally() {
        mSelectionDelegate.clearSelection();
        mObserver.onHistoryDeletedExternally();
    }

    /**
     * Sets the selectable item mode. Items only selectable if they have a SelectableItemViewHolder.
     *
     * @param active Whether the selection mode is on or not.
     */
    public void setSelectionActive(boolean active) {
        mHistoryAdapter.setSelectionActive(active);
    }

    /**
     * @param shouldShow Whether the privacy disclaimers should be shown, if available.
     */
    public void updatePrivacyDisclaimers(boolean shouldShow) {
        mShouldShowPrivacyDisclaimers = shouldShow;
        mHistoryAdapter.setPrivacyDisclaimer();
    }

    /**
     * @return True if the available privacy disclaimers should be shown. Note that this may return
     *     true even if there are currently no privacy disclaimers.
     */
    boolean getShouldShowPrivacyDisclaimersIfAvailable() {
        return mShouldShowPrivacyDisclaimers;
    }

    /** Called to notify when the privacy disclaimer visibility has changed. */
    void onPrivacyDisclaimerHasChanged() {
        mObserver.onPrivacyDisclaimerHasChanged();
    }

    /**
     * @return True if any privacy disclaimer should be visible, false otherwise.
     */
    boolean hasPrivacyDisclaimers() {
        return mHistoryAdapter.hasPrivacyDisclaimers();
    }

    /**
     * @return True if history UI was launched for the app-specific mode.
     */
    boolean launchedForApp() {
        return HistoryFeatures.isAppSpecificHistoryEnabled() && mLaunchedForApp;
    }

    /**
     * @return True if history page needs to show app filter UI.
     */
    boolean showAppFilter() {
        return HistoryFeatures.isAppSpecificHistoryEnabled() && mShowAppFilter;
    }

    /**
     * @return True if history page needs to show host filter UI.
     */
    boolean showHostFilter() {
        return ChromeFeatureList.sBrowsingHistoryFilterByDomainV2.isEnabled() && mShowHostFilter;
    }

    /**
     * @return True if history page needs to show client filter UI.
     */
    boolean showClientFilter() {
        return mShowClientFilter && BrowsingHistoryBridge.isBrowsingHistoryFilterByDeviceEnabled();
    }

    /**
     * @return True if history page needs to show the actor filter UI.
     */
    boolean showActorFilter() {
        return ChromeFeatureList.sBrowsingHistoryFilterByActor.isEnabled()
                && mShowActorFilter
                && isGlicWebActuationAvailable();
    }

    /**
     * @return True if Glic web actuation is available for the current profile: Glic is enabled and
     *     consented, and the user has turned on actuation on web. Mirrors the check in {@code
     *     history::PopulateGlicDataSource}.
     */
    private boolean isGlicWebActuationAvailable() {
        if (!GlicEnabling.isEnabledAndConsentForProfile(mProfile)) return false;
        GlicKeyedService glicService = GlicKeyedServiceFactory.getForProfile(mProfile);
        return glicService != null && glicService.getUserEnabledActuationOnWeb();
    }

    /**
     * @return True if history page needs to show the time period filter UI.
     */
    boolean showTimePeriodFilter() {
        return ChromeFeatureList.sBrowsingHistoryFilterByTime.isEnabled() && mShowTimePeriodFilter;
    }

    /** returns whether the info header will be available for user upon request. */
    boolean isInfoHeaderAvailable() {
        // Info header becomes available when history was launched for app-specific mode
        // or a set of conditions for privacy disclaimer are all met.
        return launchedForApp() || hasPrivacyDisclaimers();
    }

    /** Called after a user clicks the privacy disclaimer link. */
    void onPrivacyDisclaimerLinkClicked() {
        openUrl(new GURL(UrlConstants.MY_ACTIVITY_URL_IN_HISTORY), null, true, true);
    }

    /**
     * @return True if the clear history data button should be shown.
     */
    boolean getShouldShowClearData() {
        return mShouldShowClearDataIfAvailable
                && UserPrefs.get(mProfile).getBoolean(Pref.ALLOW_DELETING_BROWSER_HISTORY);
    }

    /** Opens the url of each of the visits in the provided list in a new tab. */
    public void openItemsInNewTab(List<HistoryItem> items, boolean isIncognito) {
        if ((mIsSeparateActivity || isIncognito) && items.size() > 1) {
            List<GURL> urls = new ArrayList<>(items.size());
            for (HistoryItem item : items) {
                urls.add(item.getUrl());
            }
            assert mUrlOpener != null;
            mUrlOpener.openUrlsInNewTabs(urls, isIncognito);
        } else {
            for (HistoryItem item : items) {
                openUrl(item.getUrl(), isIncognito, true, false);
            }
            if (mOpenHistoryItemCallback != null) {
                mOpenHistoryItemCallback.run();
            }
        }
    }

    /**
     * Open the provided url.
     *
     * @param url The url to open.
     * @param isIncognito Whether to open the url in an incognito tab. If null, the tab will open in
     *     the current tab model.
     * @param createNewTab Whether a new tab should be created. If false, the item will clobber the
     *     the current tab.
     * @param runCallback Whether to run the callback (if non-null).
     */
    public void openUrl(
            GURL url, @Nullable Boolean isIncognito, boolean createNewTab, boolean runCallback) {
        if (mIsSeparateActivity) {
            assert mUrlOpener != null;
            mUrlOpener.openUrl(url, isIncognito, createNewTab);
            return;
        }

        assert mTabSupplier != null;
        Tab tab = mTabSupplier.get();

        var launcher =
                Boolean.TRUE.equals(isIncognito)
                        ? mIncognitoAsyncTabLauncher
                        : mRegularAsyncTabLauncher;
        // When the history manager is embedded in the hub, there may not be a tab available. In
        // this case, fallback to creating a new one.
        if (tab == null || createNewTab) {
            launcher.launchNewTab(
                    new LoadUrlParams(url, PAGE_TRANSITION_TYPE), TabLaunchType.FROM_LINK, tab);
        } else {
            tab.loadUrl(new LoadUrlParams(url, PAGE_TRANSITION_TYPE));
        }
        if (runCallback && mOpenHistoryItemCallback != null) {
            mOpenHistoryItemCallback.run();
        }
    }

    /**
     * @return The total number of history items in the content view.
     */
    public int getItemCount() {
        return mHistoryAdapter.getItemCount();
    }

    /**
     * Adds the HistoryItem to the list of items being removed and removes it from the adapter. The
     * removal will not be committed until #removeItems() is called.
     *
     * @param item The item to mark for removal.
     */
    public void markItemForRemoval(HistoryItem item) {
        mHistoryAdapter.markItemForRemoval(item);
    }

    /** Removes all items that have been marked for removal through #markItemForRemoval(). */
    public void removeItems() {
        mHistoryAdapter.removeItems();
    }

    /**
     * Called after a user removes this HistoryItem.
     *
     * @param item The item that has been removed.
     */
    public void onItemRemoved(HistoryItem item) {
        mHistoryAdapter.markItemForRemoval(item);
        mHistoryAdapter.removeItems();
        mObserver.onItemRemoved(item);
    }

    void initializeFilterChips(ViewGroup container) {
        for (HistoryFilterChip<?> chip : mFilterChips) {
            chip.bindView(container, mActivity, mBottomSheetControllerSupplier, mHideSoftKeyboard);
        }
        mResetFiltersButton = container.findViewById(R.id.reset_history_filters_button);
        mResetFiltersButton.setOnClickListener(_ -> resetFilters());
        updateResetFiltersButtonVisibility();
    }

    void setFilterChipsEnabled(boolean enabled) {
        for (HistoryFilterChip<?> chip : mFilterChips) {
            chip.setChipEnabled(enabled);
        }
        if (mResetFiltersButton != null) {
            mResetFiltersButton.setEnabled(enabled);
        }
    }

    private void onAppFilterUpdated(@Nullable String appId) {
        if (appId != null) {
            mUmaRecorder.recordAppFilterSelected();
        }
        updateResetFiltersButtonVisibility();
        mHistoryAdapter.updateAppFilter(appId);
    }

    private void onHostFilterUpdated(@Nullable String hostName) {
        if (hostName != null) {
            mUmaRecorder.recordHostFilterSelected();
        }
        updateResetFiltersButtonVisibility();
        mHistoryAdapter.updateHostFilter(hostName);
    }

    private void onClientFilterUpdated(@Nullable List<String> clientIds) {
        if (clientIds != null) {
            mUmaRecorder.recordDeviceFilterSelected();
        }
        updateResetFiltersButtonVisibility();
        mHistoryAdapter.updateClientFilter(clientIds);
    }

    private void onActorFilterUpdated(@Nullable @ActorFilter String actorFilter) {
        if (actorFilter != null) {
            mUmaRecorder.recordActorFilterSelected();
        }
        updateResetFiltersButtonVisibility();
        mHistoryAdapter.updateActorFilter(actorFilter);
    }

    private void onTimePeriodFilterUpdated(@Nullable TimePeriodOption timePeriod) {
        mUmaRecorder.recordTimePeriodFilterSelected(
                timePeriod == null ? TimePeriodOptionId.ALL_TIME : timePeriod.id);
        updateResetFiltersButtonVisibility();
        mHistoryAdapter.updateTimePeriodFilter(timePeriod);
    }

    private void resetFilters() {
        mUmaRecorder.recordClearAllFilters();
        for (HistoryFilterChip<?> chip : mFilterChips) {
            chip.reset();
        }
        updateResetFiltersButtonVisibility();
        mHistoryAdapter.resetFilters();
    }

    private boolean hasAppliedFilter() {
        for (HistoryFilterChip<?> chip : mFilterChips) {
            if (chip.isSelected()) return true;
        }
        return false;
    }

    private void updateResetFiltersButtonVisibility() {
        if (mResetFiltersButton == null) return;
        mResetFiltersButton.setVisibility(hasAppliedFilter() ? View.VISIBLE : View.GONE);
    }

    /**
     * Called to perform a search.
     *
     * @param query The text to search for.
     */
    public void search(String query) {
        mHistoryAdapter.search(query);
    }

    /** Called when a search is ended. */
    public void onEndSearch() {
        for (HistoryFilterChip<?> chip : mFilterChips) {
            chip.reset();
        }
        updateResetFiltersButtonVisibility();
        mHistoryAdapter.onEndSearch();
    }

    /**
     * Called after a user clicks this HistoryItem.
     *
     * @param item The item that has been clicked.
     */
    public void onItemClicked(HistoryItem item) {
        if (item.isClusterHead()) {
            toggleCluster(item);
            return;
        }
        mObserver.onItemClicked(item);
        openUrl(item.getUrl(), null, false, true);
    }

    /**
     * Returns whether the header of the critical actions of history items opens their Gemini
     * conversation in this history UI. It doesn't in Page Info, which can't get out of the way of
     * Gemini or show errors. (Incognito history UIs show a placeholder instead of the list.)
     */
    boolean canOpenCriticalActionsChat() {
        return mHostName == null;
    }

    /**
     * Called when the user clicks the header of {@code item}'s critical actions. Opens the Gemini
     * conversation of the actions, or Gemini Apps Activity if chat linkouts are disabled. Must only
     * be called if {@link #canOpenCriticalActionsChat()}.
     */
    void onCriticalActionsChatClicked(HistoryItem item) {
        assert canOpenCriticalActionsChat();
        List<CriticalAction> actions = item.getCriticalActions();
        if (actions.isEmpty()) return;

        if (!HistoryFeatures.isCriticalActionChatLinkoutsEnabled()) {
            mUmaRecorder.recordCriticalActionsReviewGeminiActivity();
            openUrl(
                    new GURL(UrlConstants.MY_ACTIVITY_GEMINI_APPS_URL),
                    /* isIncognito= */ null,
                    /* createNewTab= */ true,
                    /* runCallback= */ true);
            return;
        }

        // Ignore taps while a conversation is being looked up, e.g. double taps.
        if (mIsOpeningCriticalActionConversation) return;

        mUmaRecorder.recordCriticalActionsGoToGeminiChat();
        mIsOpeningCriticalActionConversation = true;
        // Like on Desktop, all the actions of a visit share its conversation, so the first one
        // identifies it.
        mHistoryProvider.openCriticalActionConversation(
                actions.get(0).getId(),
                getTabForCriticalActionConversation(),
                this::onCriticalActionConversationOpened);
    }

    /**
     * Returns the tab to open a critical action's Gemini conversation on: the current tab of the
     * window's regular tab model. The conversation belongs to the original profile, like the
     * history, and Gemini can't be shown over Incognito tabs. Unlike the tab supplier, which the
     * Hub binds to the tab model selected when it first shows the History pane, this is never
     * stale, and never an Incognito tab. While the Hub shows the History pane, the regular tab
     * model is selected, so this is also the tab the Hub shows once hidden. Returns null if there's
     * no tab model, e.g. in {@link HistoryActivity}, in which case the conversation is opened in
     * the most recently active window.
     */
    private @Nullable Tab getTabForCriticalActionConversation() {
        TabModelSelector selector = TabModelSelectorSupplier.getValueOrNullFrom(mWindowAndroid);
        return selector != null
                ? TabModelUtils.getCurrentTab(selector.getModel(/* incognito= */ false))
                : null;
    }

    private void onCriticalActionConversationOpened(@OpenConversationResult int result) {
        mIsOpeningCriticalActionConversation = false;
        // The conversation is looked up asynchronously, so the history UI may be gone by now.
        if (mIsDestroyed || mActivity.isFinishing() || mActivity.isDestroyed()) return;

        if (result == OpenConversationResult.SUCCESS) {
            // Glic opens in the browser window, so get the history UI out of the way.
            if (mIsSeparateActivity) {
                mActivity.finish();
            } else if (mOpenHistoryItemCallback != null) {
                // E.g. hides the Hub, if the History pane is still shown.
                // TODO(crbug.com/579834304): Gemini is requested expanded while the Hub suppresses
                // tab bottom sheets, so it's shown collapsed once the Hub is hidden. Make
                // TabBottomSheetManagerImpl keep the requested expansion across suppression.
                mOpenHistoryItemCallback.run();
            }
        } else if (mSnackbarManager != null) {
            mSnackbarManager.showSnackbar(
                    Snackbar.make(
                            mActivity.getString(R.string.history_go_to_gemini_chat_error),
                            /* controller= */ null,
                            Snackbar.TYPE_NOTIFICATION,
                            Snackbar.UMA_HISTORY_GEMINI_CHAT_ERROR));
        }
    }

    /** Returns the launcher that opens the review surfaces of critical actions. */
    CriticalActionLinkoutLauncher getCriticalActionLinkoutLauncher() {
        return mCriticalActionLinkoutLauncher;
    }

    /** Toggles the expansion state of a clustered item. */
    public void toggleCluster(HistoryItem item) {
        mHistoryAdapter.toggleCluster(item);
    }

    /**
     * @return The {@link LargeIconBridge} used to fetch large favicons.
     */
    public @Nullable LargeIconBridge getLargeIconBridge() {
        return mLargeIconBridge;
    }

    /** Called after a user clicks the clear data button. */
    void onClearBrowsingDataClicked() {
        mObserver.onClearBrowsingDataClicked();
    }

    /** Called after a user clicks the open full Chrome history button. */
    void onOpenFullChromeHistoryClicked() {
        mObserver.onOpenFullChromeHistoryClicked();
    }

    /** Removes the list header. */
    public void removeHeader() {
        mHistoryAdapter.removeHeader();
    }

    @Override
    public void onSignedIn() {
        mObserver.onUserAccountStateChanged();
        mHistoryAdapter.onSignInStateChange();
    }

    @Override
    public void onSignedOut() {
        mObserver.onUserAccountStateChanged();
        mHistoryAdapter.onSignInStateChange();
    }

    @Override
    public void onPreferenceChange() {
        mObserver.onUserAccountStateChanged();
        mHistoryAdapter.onSignInStateChange();
    }

    private void updateHistorySyncPromoVisibility() {
        mHistoryAdapter.updateHistorySyncPromoVisibility();
    }

    AppInfoCache getAppInfoCache() {
        return mAppInfoCache;
    }

    /**
     * @param provider The {@link HistoryProvider} that is used in place of a real one.
     */
    public static void setProviderForTests(HistoryProvider provider) {
        sProviderForTests = provider;
        ResettersForTesting.register(() -> sProviderForTests = null);
    }

    /**
     * @param isScrollToLoadDisabled Whether scrolling to load is disabled for tests.
     */
    public static void setScrollToLoadDisabledForTesting(boolean isScrollToLoadDisabled) {
        sIsScrollToLoadDisabledForTests = isScrollToLoadDisabled;
        ResettersForTesting.register(() -> sIsScrollToLoadDisabledForTests = null);
    }

    void setPackageManagerForTesting(PackageManager packageManager) {
        mAppInfoCache.setPackageManagerForTesting(packageManager); // IN-TEST
    }

    HistoryFilterChip<String> getAppFilterForTesting() {
        return mAppFilter;
    }

    HistoryFilterChip<String> getHostFilterForTesting() {
        return mHostFilter;
    }

    HistoryFilterChip<List<String>> getClientFilterForTesting() {
        return mClientFilter;
    }

    HistoryFilterChip<String> getActorFilterForTesting() {
        return mActorFilter;
    }

    HistoryFilterChip<TimePeriodOption> getTimePeriodFilterForTesting() {
        return mTimePeriodFilter;
    }

    View getResetFiltersButtonForTesting() {
        return assumeNonNull(mResetFiltersButton);
    }

    @VisibleForTesting
    void onRecyclerViewScrolled(int dy) {
        if (isScrollToLoadDisabled()) {
            return;
        }

        if (!mHistoryAdapter.canLoadMoreItems()) {
            // A continuation may be pending. Only a real downward user scroll (dy > 0, not the
            // onScrolled(0, 0) sent after layout) may skip the backoff delay, throttled so one
            // fling cannot fire multiple retries on fast failures.
            if (dy > 0 && isNearEndOfList()) {
                long nowMs = TimeUtils.elapsedRealtimeMillis();
                if (nowMs - mLastWebHistoryRetryMs >= RETRY_PENDING_WEB_HISTORY_COOLDOWN_MS) {
                    if (mHistoryAdapter.onUserScrolledWhileLoading()) {
                        mLastWebHistoryRetryMs = nowMs;
                    }
                }
            }
            return;
        }

        mObserver.onScrolledCallback(maybeLoadMoreItems());
    }

    /**
     * Loads more items if scroll to load is enabled, more items can be loaded, and the last visible
     * item is close to the end of the list. Never retries a pending Web History request.
     *
     * @return Whether more items were requested.
     */
    private boolean maybeLoadMoreItems() {
        // The adapter drops its HistoryProvider in onDestroyed(), so loading more would crash.
        if (mIsDestroyed) {
            return false;
        }
        if (isScrollToLoadDisabled() || !mHistoryAdapter.canLoadMoreItems() || !isNearEndOfList()) {
            return false;
        }
        mHistoryAdapter.loadMoreItems();
        return true;
    }

    /** Returns whether the last visible item is close to the end of the list. */
    private boolean isNearEndOfList() {
        LinearLayoutManager layoutManager = (LinearLayoutManager) mRecyclerView.getLayoutManager();
        return assumeNonNull(layoutManager).findLastVisibleItemPosition()
                > (mHistoryAdapter.getItemCount() - 25);
    }
}
