// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import android.annotation.SuppressLint;
import android.text.TextUtils;

import org.chromium.base.ApplicationState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ApplicationStateListener;
import org.chromium.base.Callback;
import org.chromium.base.LocaleUtils;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.accessibility.settings.DeviceAccessibilitySettingsHandlerFactory;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge;
import org.chromium.chrome.browser.browsing_data.BrowsingDataType;
import org.chromium.chrome.browser.browsing_data.TimePeriod;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.metrics.UmaUtils;
import org.chromium.chrome.browser.metrics.VariationsSession;
import org.chromium.chrome.browser.notifications.NotificationPlatformBridge;
import org.chromium.chrome.browser.notifications.chime.ChimeDelegate;
import org.chromium.chrome.browser.partnercustomizations.PartnerBrowserCustomizations;
import org.chromium.chrome.browser.password_manager.PasswordManagerLifecycleHelper;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.privacy.settings.PasswordEchoSettingHandlerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.profiles.ProfileManagerUtils;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.safety_hub.SafetyHubFetchServiceFactory;
import org.chromium.chrome.browser.translate.TranslateBridge;
import org.chromium.chrome.browser.util.DefaultBrowserInfo;
import org.chromium.components.browser_ui.accessibility.FontSizePrefs;
import org.chromium.components.browser_ui.share.ShareImageFileUtils;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Tracks the foreground session state for the Chrome activities. */
@NullMarked
public class ChromeActivitySessionTracker {

    @SuppressLint("StaticFieldLeak")
    private static @MonotonicNonNull ChromeActivitySessionTracker sInstance;

    private final OmahaServiceStartDelayer mOmahaServiceStartDelayer =
            new OmahaServiceStartDelayer();

    // Used to trigger variation changes (such as seed fetches) upon application foregrounding.
    private final VariationsSession mVariationsSession;

    private final ProfileKeyedMap<Boolean> mStartupProfileTasksCompleted =
            new ProfileKeyedMap<>(
                    ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL,
                    ProfileKeyedMap.noRequiredCleanupAction());

    private boolean mIsInitialized;
    private boolean mIsStarted;

    /** Returns the activity session tracker for Chrome. */
    public static ChromeActivitySessionTracker getInstance() {
        ThreadUtils.assertOnUiThread();

        if (sInstance == null) sInstance = new ChromeActivitySessionTracker();
        return sInstance;
    }

    /**
     * Constructor exposed for extensibility only.
     *
     * @see #getInstance()
     */
    protected ChromeActivitySessionTracker() {
        VariationsSession session = ServiceLoaderUtil.maybeCreate(VariationsSession.class);
        if (session == null) {
            session = new VariationsSession();
        }
        mVariationsSession = session;
    }

    /**
     * Asynchronously returns the value of the "restrict" URL param that the variations service
     * should use for variation seed requests.
     *
     * @param callback Callback that will be called with the param value when available.
     */
    public void getVariationsRestrictModeValue(Callback<String> callback) {
        mVariationsSession.getRestrictModeValue(callback);
    }

    /**
     * Returns the latest country according to the current variations state. Null if not available.
     */
    public @Nullable String getVariationsLatestCountry() {
        return mVariationsSession.getLatestCountry();
    }

    /** Handle any initialization that occurs once native has been loaded. */
    public void initializeWithNative() {
        ThreadUtils.assertOnUiThread();

        if (mIsInitialized) return;
        mIsInitialized = true;
        assert !mIsStarted;

        mVariationsSession.initializeWithNative();
        ApplicationStatus.registerApplicationStateListener(createApplicationStateListener());
    }

    /**
     * Each top-level activity (those extending {@link ChromeActivity}) should call this during its
     * onStart phase. When called for the first time, this marks the beginning of a foreground
     * session and initializes the appropriate app-level and profile-level tasks.
     *
     * <p>The app-level tasks will only be completed once per foreground session (e.g. until {@link
     * #onForegroundSessionEnd()} is called).
     *
     * <p>The profile-level tasks will be completed once per profile per foreground session. Within
     * a single foreground session, subsequent calls to this method with the same profile will be
     * no-ops.
     */
    public void onStartWithNative(OneshotSupplier<ProfileProvider> profileProviderSupplier) {
        ThreadUtils.assertOnUiThread();

        if (!mIsStarted) {
            mIsStarted = true;

            assert mIsInitialized;
            handlePerAppForegroundSessionStart();
        }

        profileProviderSupplier.runSyncOrOnAvailable(
                (profileProvider) -> {
                    if (!mIsStarted) return;

                    mStartupProfileTasksCompleted.getForProfile(
                            profileProvider.getOriginalProfile(),
                            this::handlePerProfileForegroundSessionStart);
                });
    }

    /**
     * Called when a top-level Chrome activity (ChromeTabbedActivity, CustomTabActivity) is started
     * in foreground. It will not be called again when other Chrome activities take over (see
     * onStart()), that is, when correct activity calls startActivity() for another Chrome activity.
     */
    private void handlePerAppForegroundSessionStart() {
        try (TraceEvent te =
                TraceEvent.scoped(
                        "ChromeActivitySessionTracker.handlePerAppForegroundSessionStart")) {
            UmaUtils.recordForegroundStartTimeWithNative();
            ChromeLocalizationUtils.recordUiLanguageStatus();
            mVariationsSession.start();
            mOmahaServiceStartDelayer.onForegroundSessionStart();
            new ChimeDelegate().startSession();
            PasswordManagerLifecycleHelper.getInstance().onStartForegroundSession();

            // Track the ratio of Chrome startups that are caused by notification clicks.
            // TODO(johnme): Add other reasons (and switch to recordEnumeratedHistogram).
            RecordHistogram.recordBooleanHistogram(
                    "Startup.BringToForegroundReason",
                    NotificationPlatformBridge.wasNotificationRecentlyClicked());
        }
    }

    /**
     * Handles per-profile per-foreground session startup tasks. For the lifetime of a foreground
     * session, this will be called at most once per profile.
     */
    private boolean handlePerProfileForegroundSessionStart(Profile profile) {
        try (TraceEvent te =
                TraceEvent.scoped(
                        "ChromeActivitySessionTracker.handlePerProfileForegroundSessionStart")) {
            if (ChromeFeatureList.sOffloadStartupSettingsObservers.isEnabled()) {
                // Defer initial password-echo Settings query and ContentObserver registration off
                // the synchronous foreground startup path.
                PostTask.postTask(
                        TaskTraits.UI_BEST_EFFORT,
                        () -> {
                            if (!mIsStarted || profile.shutdownStarted()) return;
                            PasswordEchoSettingHandlerFactory.getForProfile(profile)
                                    .updatePasswordEchoState();
                        });
            } else {
                PasswordEchoSettingHandlerFactory.getForProfile(profile).updatePasswordEchoState();
            }
            FontSizePrefs.setFontScaleFactor(UserPrefs.get(profile));
            DeviceAccessibilitySettingsHandlerFactory.getForProfile(profile)
                    .updateFontWeightAdjustment();
            updateAcceptLanguages(profile);
            // Defer daily background password-check job scheduling off the synchronous onStart
            // critical path so it does not compete with the initial UI frame.
            PostTask.postTask(
                    TaskTraits.UI_BEST_EFFORT,
                    () -> {
                        if (!mIsStarted || profile.shutdownStarted()) return;
                        SafetyHubFetchServiceFactory.getForProfile(profile)
                                .onForegroundSessionStart();
                    });
        }
        return true; // Return a non-null value to ensure ProfileKeyedMap tracks this was completed.
    }

    /**
     * Called when last of Chrome activities is stopped, ending the foreground session. This will
     * not be called when a Chrome activity is stopped because another Chrome activity takes over.
     * This is ensured by ActivityStatus, which switches to track new activity when its started and
     * will not report the old one being stopped (see createStateListener() below).
     */
    private void onForegroundSessionEnd() {
        if (!mIsStarted) return;
        UmaUtils.recordBackgroundTimeWithNative();
        ProfileManagerUtils.flushPersistentDataForAllProfiles();
        mIsStarted = false;
        mOmahaServiceStartDelayer.onForegroundSessionEnd();

        IntentHandler.clearPendingReferrer();
        IntentHandler.clearPendingIncognitoUrl();
        DefaultBrowserInfo.resetDefaultInfoTask();

        for (Profile profile : mStartupProfileTasksCompleted.getTrackedProfiles()) {
            Tracker tracker = TrackerFactory.getTrackerForProfile(profile);
            tracker.notifyEvent(EventConstants.FOREGROUND_SESSION_DESTROYED);
        }
        mStartupProfileTasksCompleted.destroy();
    }

    private void onForegroundActivityDestroyed() {
        if (ApplicationStatus.isEveryActivityDestroyed()) {
            // These will all be re-initialized when a new Activity starts / upon next use.
            PartnerBrowserCustomizations.destroy();
            ShareImageFileUtils.clearSharedImages();
        }
    }

    private ApplicationStateListener createApplicationStateListener() {
        return newState -> {
            if (newState == ApplicationState.HAS_STOPPED_ACTIVITIES) {
                onForegroundSessionEnd();
            } else if (newState == ApplicationState.HAS_DESTROYED_ACTIVITIES) {
                onForegroundActivityDestroyed();
            }
        };
    }

    /**
     * Update the accept languages after changing Android locale setting. Doing so kills the
     * Activities but it doesn't kill the Application, so this should be called in {@link #onStart}
     * instead of {@link #initialize}.
     */
    private void updateAcceptLanguages(Profile profile) {
        String currentLocale = LocaleUtils.getDefaultLocaleListString();
        PrefService prefs = UserPrefs.get(profile);
        String previousLocale = prefs.getString(Pref.LAST_SYSTEM_LOCALE);
        if (TextUtils.isEmpty(previousLocale)) previousLocale = null;
        ChromeLocalizationUtils.recordLocaleUpdateStatus(previousLocale, currentLocale);
        if (!TextUtils.equals(previousLocale, currentLocale)) {
            prefs.setString(Pref.LAST_SYSTEM_LOCALE, currentLocale);
            TranslateBridge.resetAcceptLanguages(profile, currentLocale);
            if (previousLocale != null) {
                // Clear cache so that accept-languages change can be applied immediately.
                // TODO(changwan): The underlying BrowsingDataRemover::Remove() is an asynchronous
                // call. So cache-clearing may not be effective if URL rendering can happen before
                // OnBrowsingDataRemoverDone() is called, in which case we may have to reload as
                // well. Check if it can happen.
                BrowsingDataBridge.getForProfile(profile)
                        .clearBrowsingData(
                                null, new int[] {BrowsingDataType.CACHE}, TimePeriod.ALL_TIME);
            }
        }
    }

    /** Returns the {@link OmahaServiceStartDelayer} for the browser process. */
    public OmahaServiceStartDelayer getOmahaServiceStartDelayerForTesting() {
        return mOmahaServiceStartDelayer;
    }
}
