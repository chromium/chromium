// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.searchwidget;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Intent;
import android.net.Uri;
import android.provider.Browser;
import android.text.TextUtils;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;

import androidx.annotation.ColorInt;
import androidx.annotation.IdRes;
import androidx.annotation.IntDef;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.core.app.ActivityOptionsCompat;

import org.jni_zero.CheckDiscard;

import org.chromium.base.Callback;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneShotCallback;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.DeferredStartupHandler;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator.LeaseReason;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.init.ActivityProfileProvider;
import org.chromium.chrome.browser.init.AsyncInitializationActivity;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.locale.LocaleManager;
import org.chromium.chrome.browser.metrics.StartupMetricsTracker;
import org.chromium.chrome.browser.metrics.UmaActivityObserver;
import org.chromium.chrome.browser.omnibox.BackKeyBehaviorDelegate;
import org.chromium.chrome.browser.omnibox.LocationBarCoordinator;
import org.chromium.chrome.browser.omnibox.LocationBarEmbedder;
import org.chromium.chrome.browser.omnibox.LocationBarEmbedderUiOverrides;
import org.chromium.chrome.browser.omnibox.UrlFocusChangeListener;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxLoadUrlParams;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxActionDelegateImpl;
import org.chromium.chrome.browser.password_manager.ManagePasswordsReferrer;
import org.chromium.chrome.browser.password_manager.PasswordManagerLauncher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabwindow.TabWindowInfo;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tabwindow.WindowId;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.SnackbarManageable;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.IntentOrigin;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.ResolutionType;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.SearchType;
import org.chromium.chrome.browser.ui.system.StatusBarColorController;
import org.chromium.components.browser_ui.modaldialog.AppModalPresenter;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.ui.AsyncViewStub;
import org.chromium.ui.base.ActivityKeyboardVisibilityDelegate;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.KeyNavigationUtil;
import org.chromium.ui.base.WindowAndroid.IntentCallback;
import org.chromium.ui.edge_to_edge.EdgeToEdgeManager;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSystemBarColorHelper;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.ref.WeakReference;

/** Queries the user's default search engine and shows autocomplete suggestions. */
@NullMarked
public class SearchActivity extends AsyncInitializationActivity
        implements SnackbarManageable,
                BackKeyBehaviorDelegate,
                UrlFocusChangeListener,
                UmaActivityObserver.UmaSessionAwareActivity {
    // Shared with other org.chromium.chrome.browser.searchwidget classes.
    protected static final String TAG = "searchwidget";

    public static final String EXTRA_FROM_SEARCH_ACTIVITY =
            "org.chromium.chrome.browser.searchwidget.FROM_SEARCH_ACTIVITY";

    @VisibleForTesting
    /* package */ static final String USED_ANY_FROM_SEARCH_WIDGET = "SearchWidget.WidgetSelected";

    @VisibleForTesting
    /* package */ static final String USED_TEXT_FROM_SHORTCUTS_WIDGET =
            "QuickActionSearchWidget.TextQuery";

    @VisibleForTesting
    /* package */ static final String USED_VOICE_FROM_SHORTCUTS_WIDGET =
            "QuickActionSearchWidget.VoiceQuery";

    @VisibleForTesting
    /* package */ static final String USED_LENS_FROM_SHORTCUTS_WIDGET =
            "QuickActionSearchWidget.LensQuery";

    @VisibleForTesting
    /* package */ static final String USED_TEXT_FROM_HUB_WIDGET = "HubSearchWidget.Query";

    @VisibleForTesting
    /* package */ static final String HISTOGRAM_LAUNCHED_WITH_QUERY =
            "Android.Omnibox.SearchActivity.LaunchedWithQuery";

    @VisibleForTesting
    /* package */ static final String HISTOGRAM_INTENT_ORIGIN =
            "Android.Omnibox.SearchActivity.IntentOrigin";

    private static final String HISTOGRAM_REQUESTED_SEARCH_TYPE = //
            "Android.Omnibox.SearchActivity.RequestedSearchType";
    private static final String HISTOGRAM_INTENT_ACTIVITY_PRESENT =
            "Android.Omnibox.SearchActivity.ActivityPresent";

    @VisibleForTesting
    /* package */ static final String HISTOGRAM_NAVIGATION_TARGET_TYPE =
            "Android.Omnibox.SearchActivity.NavigationTargetType";

    @VisibleForTesting
    /* package */ static final String HISTOGRAM_SESSION_TERMINATION_REASON =
            "Android.Omnibox.SearchActivity.SessionTerminationReason";

    // NOTE: This is used to capture HISTOGRAM_NAVIGATION_TARGET_TYPE.
    // Do not shuffle or reassign values.
    @VisibleForTesting
    @IntDef({
        NavigationTargetType.URL,
        NavigationTargetType.SEARCH,
        NavigationTargetType.NATIVE_PAGE,
        NavigationTargetType.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface NavigationTargetType {
        int URL = 0;
        int SEARCH = 1;
        int NATIVE_PAGE = 2;
        int COUNT = 3;
    }

    // NOTE: This is used to capture HISTOGRAM_SESSION_TERMINATION_REASON.
    // Do not shuffle or reassign values.
    // LINT.IfChange(TerminationReason)
    @IntDef({
        TerminationReason.NAVIGATION,
        TerminationReason.UNSPECIFIED,
        TerminationReason.TAP_OUTSIDE,
        TerminationReason.BACK_KEY_PRESSED,
        TerminationReason.OMNIBOX_FOCUS_LOST,
        TerminationReason.ACTIVITY_FOCUS_LOST,
        TerminationReason.FRE_NOT_COMPLETED,
        TerminationReason.CUSTOM_BACK_ARROW,
        TerminationReason.BRING_TAB_TO_FRONT,
        TerminationReason.BRING_TAB_GROUP_TO_FRONT,
        TerminationReason.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface TerminationReason {
        int NAVIGATION = 0;
        int UNSPECIFIED = 1;
        int TAP_OUTSIDE = 2;
        int BACK_KEY_PRESSED = 3;
        int OMNIBOX_FOCUS_LOST = 4;
        int ACTIVITY_FOCUS_LOST = 5;
        int FRE_NOT_COMPLETED = 6;
        int CUSTOM_BACK_ARROW = 7;
        int BRING_TAB_TO_FRONT = 8;
        int BRING_TAB_GROUP_TO_FRONT = 9;
        int COUNT = 10;
    }

    // LINT.ThenChange(/tools/metrics/histograms/metadata/android/enums.xml:SearchActivityTerminationReason)

    /** Notified about events happening inside a SearchActivity. */
    public static class SearchActivityDelegate {
        /**
         * Called when {@link SearchActivity#triggerLayoutInflation} is deciding whether to continue
         * loading the native library immediately.
         *
         * @return Whether or not native initialization should proceed immediately.
         */
        boolean shouldDelayNativeInitialization() {
            return false;
        }

        /**
         * Called to launch the search engine dialog if it's needed.
         *
         * @param activity Activity that is launching the dialog.
         * @param profile The {@link Profile} to use for querying search engines.
         * @param onSearchEngineFinalized Called when the dialog has been dismissed.
         */
        void showSearchEngineDialogIfNeeded(
                Activity activity, Profile profile, Callback<Boolean> onSearchEngineFinalized) {
            LocaleManager.getInstance()
                    .showSearchEnginePromoIfNeeded(
                            activity, profile.getOriginalProfile(), onSearchEngineFinalized);
        }

        /** Called when {@link SearchActivity#finishDeferredInitialization} is done. */
        void onFinishDeferredInitialization() {}
    }

    /** Notified about events happening for the SearchActivity. */
    private static @Nullable SearchActivityDelegate sDelegate;

    // The search session currently served by this activity. Null until the first handleNewIntent(),
    // then replaced on every new intent.
    @Nullable SearchActivitySession mCurrentSession;

    private final StartupMetricsTracker mStartupMetricsTracker;
    private final SearchUiCoordinator mSearchUiCoordinator;
    // SearchBoxDataProvider is passed to several child components upon construction.
    // Ensure we don't accidentally introduce disconnection by keeping only a single live instance
    // here.
    private final SearchBoxDataProvider mSearchBoxDataProvider = new SearchBoxDataProvider();

    private SnackbarManager mSnackbarManager;
    private final SettableMonotonicObservableSupplier<Profile> mProfileSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier =
            ObservableSuppliers.createMonotonic();
    private UmaActivityObserver mUmaActivityObserver;
    private @Nullable Destroyable mArchivedTabsLease;

    public SearchActivity() {
        mStartupMetricsTracker =
                new StartupMetricsTracker(mTabModelSelectorSupplier, SupplierUtils.alwaysFalse());
        mSearchUiCoordinator = new SearchUiCoordinator(this, mSearchBoxDataProvider);
    }

    @Override
    protected boolean shouldDelayBrowserStartup() {
        return true;
    }

    @Override
    protected boolean shouldClearIntentWhenRecreated() {
        return false;
    }

    @Override
    protected ActivityWindowAndroid createWindowAndroid() {
        return new ActivityWindowAndroid(
                this,
                /* listenToActivityState= */ true,
                new ActivityKeyboardVisibilityDelegate(new WeakReference<>(this)),
                /* activityTopResumedSupported= */ false,
                getIntentRequestTracker(),
                getInsetObserver(),
                /* occlusionTrackingAllowed= */ true) {
            @Override
            public @Nullable ModalDialogManager getModalDialogManager() {
                return SearchActivity.this.getModalDialogManager();
            }

            @Override
            public int showCancelableIntent(
                    Intent intent, @Nullable IntentCallback callback, @Nullable Integer errorId) {
                return super.showCancelableIntent(
                        intent, bindCallbackToCurrentSession(callback), errorId);
            }
        };
    }

    /**
     * Wraps the result callback of a child activity (e.g. Camera or a file picker) so that the
     * result is dropped if a new intent started a different session in the meantime.
     *
     * @param callback The callback to receive the result, if still relevant.
     * @return The wrapped callback, or {@code callback} itself if no wrapping is needed.
     */
    @VisibleForTesting
    /* package */ @Nullable IntentCallback bindCallbackToCurrentSession(
            @Nullable IntentCallback callback) {
        if (callback == null
                || mCurrentSession == null
                || !ChromeFeatureList.sOneStepAimAccess.isEnabled()) {
            return callback;
        }

        SearchActivitySession launchingSession = mCurrentSession;
        return (resultCode, data) -> {
            if (launchingSession != mCurrentSession) return;
            callback.onIntentCompleted(resultCode, data);
        };
    }

    @Override
    protected ModalDialogManager createModalDialogManager() {
        return new ModalDialogManager(
                new AppModalPresenter(this), ModalDialogManager.ModalDialogType.APP);
    }

    @Override
    protected void triggerLayoutInflation() {
        enableHardwareAcceleration();
        boolean isIncognito = SearchActivityUtils.getIntentIncognitoStatus(getIntent());
        mSearchBoxDataProvider.initialize(
                this, /* isIncognitoBranded= */ isIncognito, /* isOffTheRecord= */ isIncognito);

        ViewGroup rootView = (ViewGroup) getWindow().getDecorView().getRootView();
        // Setting fitsSystemWindows to false ensures that the root view doesn't consume the
        // insets.
        rootView.setFitsSystemWindows(false);

        var contentView = createContentView();
        setContentView(contentView);
        mStartupMetricsTracker.registerSearchActivityViewObserver(contentView);
        mSnackbarManager =
                new SnackbarManager(
                        this,
                        assertNonNull(contentView.findViewById(R.id.bottom_container)),
                        null,
                        null,
                        getModalDialogManager());

        // Creates {@link LocationBarCoordinator}, {@link SearchBoxDataProvider}, and {@link
        // LocationBarEmbedderUiOverrides} in addition to handling other UI specific logic.
        mSearchUiCoordinator.initialize(
                contentView,
                assertNonNull(findViewById(R.id.control_container)),
                assertNonNull(getWindowAndroid()),
                mProfileSupplier,
                mSnackbarManager,
                getModalDialogManagerSupplier(),
                getLifecycleDispatcher(),
                mTabModelSelectorSupplier,
                this::loadUrl,
                this,
                this::bringTabGroupToFront,
                createOmniboxActionDelegate(),
                /* backPressManager= */ null,
                getLocationBarEmbedder());
        mSearchUiCoordinator.addUrlFocusChangeListener(this);
        getOnBackPressedDispatcher()
                .addCallback(this, mSearchUiCoordinator.getBackPressManager().getCallback());

        // Kick off everything needed for the user to type into the box.
        handleNewIntent(getIntent(), false);

        // Kick off loading of the native library.
        if (!getActivityDelegate().shouldDelayNativeInitialization()) {
            mHandler.post(this::startDelayedNativeInitialization);
        }

        onInitialLayoutInflationComplete();
    }

    /**
     * Process newly received intent.
     *
     * @param intent the intent to be processed
     * @param activityPresent whether activity was already showing when the intent was received
     */
    @Initializer
    @VisibleForTesting
    /* package */ void handleNewIntent(Intent intent, boolean activityPresent) {
        setIntent(intent);
        SearchActivitySession session = beginSession(intent);
        @IntentOrigin int intentOrigin = session.intentOrigin;
        @SearchType int searchType = session.searchType;

        if (mUmaActivityObserver != null) mUmaActivityObserver.endUmaSession();
        mUmaActivityObserver =
                new UmaActivityObserver(this, getLifecycleDispatcher(), ActivityType.TABBED);

        RecordHistogram.recordEnumeratedHistogram(
                HISTOGRAM_INTENT_ORIGIN, intentOrigin, IntentOrigin.COUNT);
        RecordHistogram.recordEnumeratedHistogram(
                HISTOGRAM_REQUESTED_SEARCH_TYPE, searchType, SearchType.COUNT);
        RecordHistogram.recordBooleanHistogram(HISTOGRAM_INTENT_ACTIVITY_PRESENT, activityPresent);

        recordUsage(intentOrigin, searchType);

        LocationBarEmbedderUiOverrides locationBarUiOverrides =
                mSearchUiCoordinator.getLocationBarUiOverrides();

        switch (intentOrigin) {
            case IntentOrigin.QUICK_ACTION_SEARCH_WIDGET:
                locationBarUiOverrides
                        .setLensEntrypointAllowed(true)
                        .setVoiceEntrypointAllowed(true);
                mSearchBoxDataProvider.setPageClassification(
                        PageClassification.ANDROID_SHORTCUTS_WIDGET);
                break;

            case IntentOrigin.HUB:
                // Lens/voice input aren't supported for hub search.
                locationBarUiOverrides
                        .setLensEntrypointAllowed(false)
                        .setVoiceEntrypointAllowed(false)
                        .setEmbedderControlledHint(true);
                mSearchBoxDataProvider.setPageClassification(PageClassification.ANDROID_HUB);
                setHubSearchBoxVisualElements();
                break;

            case IntentOrigin.SEARCH_WIDGET:
            // fallthrough

            default:
                locationBarUiOverrides
                        .setLensEntrypointAllowed(false)
                        .setVoiceEntrypointAllowed(true);
                mSearchBoxDataProvider.setPageClassification(
                        PageClassification.ANDROID_SEARCH_WIDGET);
                break;
        }

        beginQuery(session);
    }

    /**
     * Begins a new search session for the incoming intent, ending any existing session first.
     *
     * @param intent The incoming search intent.
     */
    private SearchActivitySession beginSession(Intent intent) {
        endSession();
        SearchActivitySession session = SearchActivityUtils.getIntentSession(intent);
        mCurrentSession = session;
        mSearchBoxDataProvider.setCurrentUrl(session.currentUrl);
        maybeAcquireArchivedTabsLease();
        return session;
    }

    /**
     * Ends the current session, if any.
     *
     * <p>Clears the active Omnibox input and Fusebox session state so drafts and prior-session
     * controllers are torn down before the next session starts.
     */
    private void endSession() {
        releaseArchivedTabsLease();
        if (mCurrentSession == null) return;
        mSearchUiCoordinator.getLocationBarCoordinator().setUrlBarFocus(null);
        mCurrentSession = null;
    }

    @Override
    protected OneshotSupplier<ProfileProvider> createProfileProvider() {
        boolean isIncognito = SearchActivityUtils.getIntentIncognitoStatus(getIntent());
        ActivityProfileProvider profileProvider =
                new ActivityProfileProvider(
                        getLifecycleDispatcher(), ProfileTokenUtils.getProfileToken(getIntent()));
        profileProvider.runSyncOrOnAvailable(
                (provider) -> {
                    if (isActivityFinishingOrDestroyed()) return;
                    if (provider.getOriginalProfile().shutdownStarted()) {
                        // Close the activity if its profile is already being destroyed.
                        finish();
                        return;
                    }
                    mProfileSupplier.set(ProfileProvider.getOrCreateProfile(provider, isIncognito));
                });
        return profileProvider;
    }

    @Override
    public void finishNativeInitialization() {
        super.finishNativeInitialization();

        Profile profile = mProfileSupplier.get();
        if (profile != null) {
            finishNativeInitializationWithProfile(profile);
        } else {
            new OneShotCallback<>(
                    mProfileSupplier,
                    newProfile -> {
                        if (isDestroyed()) return;
                        finishNativeInitializationWithProfile(newProfile);
                    });
        }
    }

    private void finishNativeInitializationWithProfile(Profile profile) {
        assumeNonNull(mCurrentSession);
        if (mCurrentSession.intentOrigin == IntentOrigin.HUB) {
            setHubSearchBoxUrlBarElements();
            maybeAcquireArchivedTabsLease();
        }

        // Force the user to choose a search engine if they have to.
        final Callback<Boolean> onSearchEngineFinalizedCallback =
                (result) -> {
                    if (isActivityFinishingOrDestroyed()) return;

                    if (result == null || !result.booleanValue()) {
                        Log.e(TAG, "User failed to select a default search engine.");
                        finish(TerminationReason.FRE_NOT_COMPLETED, /* loadUrlParams= */ null);
                        return;
                    }

                    mHandler.post(this::finishDeferredInitialization);
                };
        getActivityDelegate()
                .showSearchEngineDialogIfNeeded(
                        SearchActivity.this, profile, onSearchEngineFinalizedCallback);
    }

    // OverrideBackKeyBehaviorDelegate implementation.
    @Override
    public boolean handleBackKeyPressed() {
        finish(TerminationReason.BACK_KEY_PRESSED, /* loadUrlParams= */ null);
        return true;
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (!ChromeFeatures.KeyboardEscBackNavigation.isEnabled()
                || !KeyNavigationUtil.isEscape(event)) {
            return super.dispatchKeyEvent(event);
        }

        BackPressManager manager = mSearchUiCoordinator.getBackPressManager();
        if (Boolean.TRUE.equals(manager.processEscapeKeyEvent())) {
            return true;
        }
        // Escape key was not consumed by any active handler (e.g. to clear suggestions),
        // so we treat it as a back press to exit the activity.
        handleBackKeyPressed();
        return true;
    }

    @VisibleForTesting
    void finishDeferredInitialization() {
        DeferredStartupHandler.getInstance().queueDeferredTasksOnIdleHandler();
        assumeNonNull(mCurrentSession);
        mSearchUiCoordinator
                .getSearchBox()
                .onDeferredStartup(mCurrentSession.searchType, assertNonNull(getWindowAndroid()));
        getActivityDelegate().onFinishDeferredInitialization();
    }

    @Override
    protected View getViewToBeDrawnBeforeInitializingNative() {
        return mSearchUiCoordinator.getSearchBox();
    }

    @Override
    public void onNewIntent(Intent newIntent, Intent oldIntent) {
        super.onNewIntent(newIntent, oldIntent);
        if (shouldRecreateForIntent(oldIntent, newIntent)) {
            recreate();
            return;
        }
        handleNewIntent(newIntent, true);
    }

    private static boolean shouldRecreateForIntent(Intent oldIntent, Intent newIntent) {
        if (!TextUtils.equals(
                ProfileTokenUtils.getProfileToken(oldIntent),
                ProfileTokenUtils.getProfileToken(newIntent))) {
            return true;
        }
        return SearchActivityUtils.getIntentIncognitoStatus(oldIntent)
                != SearchActivityUtils.getIntentIncognitoStatus(newIntent);
    }

    @Override
    public void onPauseWithNative() {
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES)) {
            umaSessionEnd();
        }
        super.onPauseWithNative();
    }

    @Override
    public void onStopWithNative() {
        super.onStopWithNative();
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES)) {
            umaSessionEnd();
        }
    }

    @Override
    public void onResumeWithNative() {
        // Start a new UMA session for the new activity.
        umaSessionResume();

        // Inform the actity lifecycle observers. Among other things, the observers record
        // metrics pertaining to the "resumed" activity. This needs to happens after
        // umaSessionResume has closed the old UMA record, pertaining to the previous
        // (backgrounded) activity, and opened a new one pertaining to the "resumed" activity.
        super.onResumeWithNative();
    }

    /** Initiate new UMA session, associating metrics with appropriate Activity type. */
    private void umaSessionResume() {
        mUmaActivityObserver.startUmaSession(null, getWindowAndroid());
    }

    /** Mark that the UMA session has ended. */
    private void umaSessionEnd() {
        mUmaActivityObserver.endUmaSession();
    }

    @Override
    public SnackbarManager getSnackbarManager() {
        return mSnackbarManager;
    }

    private void beginQuery(SearchActivitySession session) {
        RecordHistogram.recordBooleanHistogram(
                HISTOGRAM_LAUNCHED_WITH_QUERY, !TextUtils.isEmpty(session.query));

        mSearchUiCoordinator.beginQuery(session, getWindowAndroid());
        updateSystemBarColors();
    }

    /**
     * Sets the status and navigation bar colors to match the background color of the search UI
     * anchor view.
     *
     * <p>This lives here rather than in {@link SearchUiCoordinator} because the coordinator is also
     * embedded in windows it does not own (e.g. the tab search overlay).
     */
    private void updateSystemBarColors() {
        @ColorInt int anchorViewColor = mSearchUiCoordinator.getAnchorBackgroundColor();

        EdgeToEdgeManager edgeToEdgeManager = getEdgeToEdgeManager();
        @Nullable EdgeToEdgeSystemBarColorHelper systemBarColorHelper =
                edgeToEdgeManager != null
                        ? edgeToEdgeManager.getEdgeToEdgeSystemBarColorHelper()
                        : null;
        StatusBarColorController.setStatusBarColor(systemBarColorHelper, this, anchorViewColor);
        if (systemBarColorHelper != null) {
            systemBarColorHelper.setNavigationBarColor(anchorViewColor);
        }
    }

    @SuppressWarnings("NullAway")
    @Override
    protected void onDestroy() {
        endSession();
        mSearchUiCoordinator.removeUrlFocusChangeListener(this);
        mSearchUiCoordinator.destroy();
        mSearchBoxDataProvider.destroy();
        mHandler.removeCallbacksAndMessages(null);
        if (mSnackbarManager != null) {
            mSnackbarManager.destroy();
            mSnackbarManager = null;
        }
        super.onDestroy();
    }

    private void maybeAcquireArchivedTabsLease() {
        if (isActivityFinishingOrDestroyed()
                || mCurrentSession == null
                || mCurrentSession.intentOrigin != IntentOrigin.HUB) {
            return;
        }
        Profile profile = mProfileSupplier.get();
        if (profile == null || profile.isOffTheRecord() || mArchivedTabsLease != null) {
            return;
        }
        Destroyable lease =
                ArchivedTabModelOrchestrator.acquireLease(profile, LeaseReason.SEARCH_OVERLAY);
        if (lease == null) {
            return;
        }
        ArchivedTabModelOrchestrator orchestrator =
                ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(profile);
        if (orchestrator != null && !orchestrator.isTabStateInitialized()) {
            Destroyable initObserver =
                    orchestrator.runOnTabStateInitialized(this::refreshAutocompleteForArchivedTabs);
            mArchivedTabsLease =
                    () -> {
                        initObserver.destroy();
                        lease.destroy();
                    };
        } else {
            mArchivedTabsLease = lease;
        }
    }

    private void releaseArchivedTabsLease() {
        if (mArchivedTabsLease != null) {
            mArchivedTabsLease.destroy();
            mArchivedTabsLease = null;
        }
    }

    private void refreshAutocompleteForArchivedTabs() {
        if (isActivityFinishingOrDestroyed()) return;
        mSearchUiCoordinator.getLocationBarCoordinator().refreshAutocomplete();
    }

    @Override
    public boolean shouldStartGpuProcess() {
        return true;
    }

    @Override
    public void onUrlFocusChange(boolean hasFocus) {
        if (hasFocus) {
            mSearchUiCoordinator.getLocationBarCoordinator().setUrlFocusChangeInProgress(false);
        }
    }

    private void setHubSearchBoxUrlBarElements() {
        boolean isIncognito = mSearchBoxDataProvider.isIncognitoBranded();
        @StringRes int regularHintTextRes = R.string.hub_search_empty_hint;
        @StringRes
        int hintTextRes =
                isIncognito ? R.string.hub_search_empty_hint_incognito : regularHintTextRes;
        mSearchUiCoordinator
                .getLocationBarCoordinator()
                .getUrlBarCoordinator()
                .setUrlBarHintText(getResources().getString(hintTextRes));
    }

    /* package */ boolean loadUrl(OmniboxLoadUrlParams params, boolean isIncognito) {
        finish(TerminationReason.NAVIGATION, params);
        return true;
    }

    private void openChromeBrowser(@Nullable OmniboxLoadUrlParams params) {
        Intent intent = SearchActivityUtils.createIntentForStartActivity(params);
        if (intent == null) return;

        if (mCurrentSession != null && mCurrentSession.intentOrigin == IntentOrigin.SEARCH_WIDGET) {
            intent.putExtra(SearchWidgetProvider.EXTRA_FROM_SEARCH_WIDGET, true);
        }

        if (mSearchBoxDataProvider.isIncognitoBranded()) {
            intent.putExtra(Browser.EXTRA_APPLICATION_ID, getApplicationContext().getPackageName());
            intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true);
            IntentUtils.addTrustedIntentExtras(intent);
        }

        // Tell Chrome which window started the search, so it can open the result there.
        @WindowId int windowId = SearchActivityUtils.getIntentOriginWindow(getIntent());
        if (windowId != TabWindowManager.INVALID_WINDOW_ID) {
            intent.putExtra(BrowserIntentUtils.EXTRA_WINDOW_ID, windowId);
        }

        Profile profile = mProfileSupplier.get();
        if (profile != null) {
            ProfileTokenUtils.maybeAddOriginalProfileToIntent(profile, intent);
        }

        IntentUtils.safeStartActivity(
                this,
                intent,
                ActivityOptionsCompat.makeCustomAnimation(
                                this, android.R.anim.fade_in, android.R.anim.fade_out)
                        .toBundle());

        if (params != null) {
            RecordUserAction.record("SearchWidget.SearchMade");
            LocaleManager.getInstance()
                    .recordLocaleBasedSearchMetrics(true, params.url, params.transitionType);
        }
    }

    private void setHubSearchBoxVisualElements() {
        mSearchUiCoordinator
                .getLocationBarCoordinator()
                .getStatusCoordinator()
                .setOnStatusIconNavigateBackButtonPress(
                        (View v) -> {
                            finish(TerminationReason.CUSTOM_BACK_ARROW, /* loadUrlParams= */ null);
                        });
    }

    @VisibleForTesting
    /* package */ ViewGroup createContentView() {
        return (ViewGroup) getLayoutInflater().inflate(R.layout.search_activity, null, false);
    }

    /**
     * Terminate search session, invoking animations appropriate for the session type, and recording
     * session termination reason.
     *
     * <p>This method should be called instead of {@link finish()}.
     *
     * @param reason the reason session was terminated
     * @param loadUrlParams parameters specifying what page to load, when reason is NAVIGATION.
     */
    @VisibleForTesting
    /* package */ void finish(
            @TerminationReason int reason, @Nullable OmniboxLoadUrlParams loadUrlParams) {
        if (isFinishing()) return;

        if (loadUrlParams != null) {
            recordNavigationTargetType(new GURL(loadUrlParams.url));
        }

        var exitAnimationRes = 0;
        switch (SearchActivityUtils.getResolutionType(getIntent())) {
            case ResolutionType.SEND_TO_CALLER:
                // Return loadUrlParams to sender. Null value will report canceled action.
                SearchActivityUtils.resolveOmniboxRequestForResult(this, loadUrlParams);
                exitAnimationRes = android.R.anim.fade_out;
                break;

            case ResolutionType.OPEN_IN_CHROME:
                // Open Chrome and load page only when selection was made.
                if (loadUrlParams != null) openChromeBrowser(loadUrlParams);
                exitAnimationRes = R.anim.activity_close_exit;
                break;

            case ResolutionType.OPEN_OR_LAUNCH_CHROME:
                // Always open Chrome. When loadUrlParams is null, we will simply resume where the
                // user left off.
                openChromeBrowser(loadUrlParams);
                exitAnimationRes = android.R.anim.fade_out;
                break;
        }

        recordEnumeratedHistogramWithIntentOriginBreakdown(
                HISTOGRAM_SESSION_TERMINATION_REASON, reason, TerminationReason.COUNT);

        super.finish();
        overridePendingTransition(0, exitAnimationRes);
        releaseArchivedTabsLease();
    }

    @Override
    public void finish() {
        finish(TerminationReason.UNSPECIFIED, /* loadUrlParams= */ null);
    }

    @VisibleForTesting
    /* package */ static void recordUsage(@IntentOrigin int origin, @SearchType int searchType) {
        var name =
                switch (origin) {
                    case IntentOrigin.SEARCH_WIDGET -> USED_ANY_FROM_SEARCH_WIDGET;

                    case IntentOrigin.QUICK_ACTION_SEARCH_WIDGET ->
                            switch (searchType) {
                                case SearchType.TEXT -> USED_TEXT_FROM_SHORTCUTS_WIDGET;
                                case SearchType.VOICE -> USED_VOICE_FROM_SHORTCUTS_WIDGET;
                                case SearchType.LENS -> USED_LENS_FROM_SHORTCUTS_WIDGET;
                                default -> null;
                            };

                    case IntentOrigin.HUB -> USED_TEXT_FROM_HUB_WIDGET;
                    default -> null;
                };

        if (name != null) RecordUserAction.record(name);
    }

    private static SearchActivityDelegate getActivityDelegate() {
        ThreadUtils.checkUiThread();
        if (sDelegate == null) sDelegate = new SearchActivityDelegate();
        return sDelegate;
    }

    /** See {@link #sDelegate}. */
    static void setDelegateForTests(SearchActivityDelegate delegate) {
        var oldValue = sDelegate;
        sDelegate = delegate;
        ResettersForTesting.register(() -> sDelegate = oldValue);
    }

    @VisibleForTesting
    void recordNavigationTargetType(GURL url) {
        var templateSvc =
                TemplateUrlServiceFactory.getForProfile(assertNonNull(mProfileSupplier.get()));
        boolean isSearch =
                templateSvc != null
                        && templateSvc.isSearchResultsPageFromDefaultSearchProvider(url);
        boolean isNative =
                NativePage.isNativePageUrl(
                        url, /* isIncognito= */ false, /* hasPdfDownload= */ false);

        int targetType =
                isNative
                        ? NavigationTargetType.NATIVE_PAGE
                        : isSearch ? NavigationTargetType.SEARCH : NavigationTargetType.URL;

        recordEnumeratedHistogramWithIntentOriginBreakdown(
                HISTOGRAM_NAVIGATION_TARGET_TYPE, targetType, NavigationTargetType.COUNT);
    }

    /**
     * An extension of {@link RecordHistogram.recordEnumeratedHistogram} that captures the value
     * with an additional breakdown by {@link IntentOrigin}.
     *
     * <p>The break down may not be captured if the histogram is recorded ahead of origin being
     * identified (e.g. the activity was terminated before it was able to process the intent).
     *
     * @param histogramName the name of histogram to record
     * @param sample the sample value to record
     * @param max the maximum value the histogram can take
     */
    private void recordEnumeratedHistogramWithIntentOriginBreakdown(
            String histogramName, int sample, int max) {
        RecordHistogram.recordEnumeratedHistogram(histogramName, sample, max);

        if (mCurrentSession != null) {
            String suffix =
                    switch (mCurrentSession.intentOrigin) {
                        case IntentOrigin.QUICK_ACTION_SEARCH_WIDGET -> ".ShortcutsWidget";
                        case IntentOrigin.LAUNCHER -> ".Launcher";
                        case IntentOrigin.HUB -> ".Hub";
                        case IntentOrigin.WEB_SEARCH -> ".WebSearch";
                        default -> ".SearchWidget";
                    };
            RecordHistogram.recordEnumeratedHistogram(histogramName + suffix, sample, max);
        }
    }

    private boolean bringTabToFront(TabWindowInfo tabWindowInfo, GURL url) {
        finish(TerminationReason.BRING_TAB_TO_FRONT, /* loadUrlParams= */ null);
        IntentHandler.bringTabToFront(tabWindowInfo.tab);
        return true;
    }

    private void bringTabGroupToFront(String tabGroupId) {
        finish(TerminationReason.BRING_TAB_GROUP_TO_FRONT, /* loadUrlParams= */ null);
        IntentHandler.bringTabGroupToFront(tabGroupId);
    }

    private OmniboxActionDelegateImpl createOmniboxActionDelegate() {
        return new OmniboxActionDelegateImpl(
                this,
                () -> mSearchBoxDataProvider.getTab(),
                // TODO(ender): phase out callbacks when the modules below are components.
                // Open URL in an existing, else new regular tab.
                url -> {
                    Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
                    intent.setComponent(
                            new ComponentName(
                                    getApplicationContext(), ChromeLauncherActivity.class));
                    intent.putExtra(WebappConstants.REUSE_URL_MATCHING_TAB_ELSE_NEW_TAB, true);
                    startActivity(intent);
                },
                // Open Incognito Tab callback:
                () -> startActivity(IntentHandler.createTrustedOpenNewTabIntent(this, true)),
                // Open Password Settings callback:
                () ->
                        PasswordManagerLauncher.showPasswordSettings(
                                this,
                                assumeNonNull(mProfileSupplier.get()).getOriginalProfile(),
                                ManagePasswordsReferrer.CHROME_SETTINGS,
                                getModalDialogManagerSupplier().asNonNull().get(),
                                /* managePasskeys= */ false),
                // Open Quick Delete Dialog callback:
                null,
                TabWindowManagerSingleton::getInstance,
                this::bringTabToFront);
    }

    private LocationBarEmbedder getLocationBarEmbedder() {
        return new LocationBarEmbedder() {
            @Override
            public @Nullable AsyncViewStub getSuggestionsContainerStub() {
                return findViewById(R.id.search_activity_suggestions_container_stub);
            }

            @Override
            public @IdRes int getSuggestionsContainerInflatedViewId() {
                return R.id.search_activity_suggestions_container;
            }
        };
    }

    /* package */ void setLocationBarCoordinatorForTesting(LocationBarCoordinator coordinator) {
        mSearchUiCoordinator.setLocationBarCoordinator(coordinator);
    }

    /* package */ void setBackPressManagerForTesting(BackPressManager manager) {
        mSearchUiCoordinator.setBackPressManager(manager);
    }

    public LocationBarCoordinator getLocationBarCoordinatorForTesting() {
        return mSearchUiCoordinator.getLocationBarCoordinator();
    }

    /* package */ SearchBoxDataProvider getSearchBoxDataProviderForTesting() {
        return mSearchBoxDataProvider;
    }

    /* package */ LocationBarEmbedderUiOverrides getEmbedderUiOverridesForTesting() {
        return mSearchUiCoordinator.getLocationBarUiOverrides();
    }

    /* package */ MonotonicObservableSupplier<Profile> getProfileSupplierForTesting() {
        return mProfileSupplier;
    }

    /* package */ void setLocationBarLayoutForTesting(SearchActivityLocationBarLayout layout) {
        mSearchUiCoordinator.setSearchBox(layout);
    }

    /* package */ void setUmaActivityObserverForTesting(UmaActivityObserver observer) {
        mUmaActivityObserver = observer;
    }

    /* package */ void setAnchorViewForTesting(View anchorView) {
        mSearchUiCoordinator.setAnchorView(anchorView);
    }

    /* package */ void setControlContainerForTesting(View controlContainer) {
        mSearchUiCoordinator.setControlContainer(controlContainer);
    }

    @Override
    @SuppressWarnings("MissingSuperCall")
    public void onTopResumedActivityChanged(boolean isTopResumedActivity) {
        super_onTopResumedActivityChanged(isTopResumedActivity);

        // For hub search use in split screen and multi window mode, search activity should be
        // dismissed when focus is lost to prevent focus from causing the suggestion list to flicker
        // on window toggling.
        if (!isTopResumedActivity
                && mCurrentSession != null
                && mCurrentSession.intentOrigin == IntentOrigin.HUB) {
            finish(TerminationReason.ACTIVITY_FOCUS_LOST, null);
            return;
        }

        // TODO(crbug.com/329702834): Ensure showing Suggestions when activity resumes.
        // This may only happen when user enters tab switcher, and immediately returns to the
        // SearchActivity.
        if (!isTopResumedActivity) {
            // Keep the draft (typed text, Fusebox attachments), e.g. while Camera or a file picker
            // is on top. endSession() discards it when a new session starts.
            if (!ChromeFeatureList.sOneStepAimAccess.isEnabled()) {
                mSearchUiCoordinator.getSearchBox().clearOmniboxFocus();
            }
        } else {
            // A no-op for a retained draft: the Omnibox still has focus.
            mSearchUiCoordinator.getSearchBox().requestOmniboxFocus();
        }
    }

    @CheckDiscard("Isolated for testing; should be inlined by Proguard")
    /* package */ void super_onTopResumedActivityChanged(boolean isTopResumedActivity) {
        super.onTopResumedActivityChanged(isTopResumedActivity);
    }
}
