// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.usage_stats;

import android.app.Activity;
import android.util.ArrayMap;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Log;
import org.chromium.base.Promise;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.DestroyObserver;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.function.Supplier;

/**
 * Public interface for all usage stats related functionality. All calls to instances of
 * UsageStatsService must be made on the UI thread.
 */
@NullMarked
public class UsageStatsService implements Destroyable {
    private static final String TAG = "UsageStatsService";

    private static final ProfileKeyedMap<UsageStatsService> sProfileMap =
            ProfileKeyedMap.createMapOfDestroyables(
                    ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL);

    private final Profile mProfile;
    private final EventTracker mEventTracker;
    private final SuspensionTracker mSuspensionTracker;
    private final TokenTracker mTokenTracker;
    private final UsageStatsBridge mBridge;
    // PageViewObservers are scoped to a given ChromeTabbedActivity, but UsageStatsService isn't.
    // Maps each observer to its cleanup action (unregistering from ActivityLifecycleDispatcher and
    // destroying the observer) so whichever of the Activity or Profile is destroyed first tears it
    // down without retaining the other.
    private final Map<PageViewObserver, Runnable> mPageViewObservers;

    private final DigitalWellbeingClient mClient;
    private boolean mIsDestroyed;

    /** Return the {@link UsageStatsService} for the given {@link Profile}. */
    public static UsageStatsService getForProfile(Profile profile) {
        return sProfileMap.getForProfile(profile, UsageStatsService::new);
    }

    /**
     * Creates a UsageStatsService for the given Activity.
     *
     * @param activity The activity in which page view events are occurring.
     * @param lifecycleDispatcher The lifecycle dispatcher for {@code activity}, used to destroy the
     *     created {@link PageViewObserver} when the activity is destroyed.
     * @param profile The {@link Profile} associated with the activity.
     * @param activityTabProvider The provider of the active tab for the activity.
     * @param tabContentManagerSupplier Supplier of the manager providing tab thumbnail snapshots.
     */
    public static void createPageViewObserverIfEnabled(
            Activity activity,
            ActivityLifecycleDispatcher lifecycleDispatcher,
            Profile profile,
            ActivityTabProvider activityTabProvider,
            Supplier<TabContentManager> tabContentManagerSupplier) {
        getForProfile(profile)
                .createPageViewObserver(
                        activity,
                        lifecycleDispatcher,
                        activityTabProvider,
                        tabContentManagerSupplier);
    }

    @VisibleForTesting
    UsageStatsService(Profile profile) {
        mProfile = profile;
        mBridge = new UsageStatsBridge(mProfile, this);
        mEventTracker = new EventTracker(mBridge);
        mSuspensionTracker = new SuspensionTracker(mBridge, mProfile);
        mTokenTracker = new TokenTracker(mBridge);
        mPageViewObservers = new ArrayMap<>();

        DigitalWellbeingClient client = ServiceLoaderUtil.maybeCreate(DigitalWellbeingClient.class);
        if (client == null) {
            client = new DigitalWellbeingClient();
        }
        mClient = client;

        mSuspensionTracker
                .getAllSuspendedWebsites()
                .then(
                        (suspendedSites) -> {
                            notifyObserversOfSuspensions(suspendedSites, true);
                        });
    }

    @Override
    public void destroy() {
        ThreadUtils.assertOnUiThread();
        if (mIsDestroyed) return;
        mIsDestroyed = true;

        List<Runnable> cleanups = new ArrayList<>(mPageViewObservers.values());
        mPageViewObservers.clear();
        for (Runnable cleanup : cleanups) {
            cleanup.run();
        }

        // Native teardown cancels pending database callbacks. Unblock reads and reject writes.
        mBridge.destroy();
        mEventTracker.destroy();
        mTokenTracker.destroy();
        mSuspensionTracker.destroy();
    }

    public SuspensionTracker getSuspensionTracker() {
        return mSuspensionTracker;
    }

    /**
     * Create a {@link PageViewObserver} for the given tab model selector and activity.
     *
     * @param activity The activity in which page view events are occurring.
     * @param lifecycleDispatcher The lifecycle dispatcher for {@code activity}.
     * @param activityTabProvider The provider of the active tab for the activity.
     * @param tabContentManagerSupplier Supplier of the manager providing tab thumbnail snapshots.
     * @return The observer, or null if the service or Activity is shutting down.
     */
    @VisibleForTesting
    @Nullable PageViewObserver createPageViewObserver(
            Activity activity,
            ActivityLifecycleDispatcher lifecycleDispatcher,
            ActivityTabProvider activityTabProvider,
            Supplier<TabContentManager> tabContentManagerSupplier) {
        ThreadUtils.assertOnUiThread();
        if (mIsDestroyed || lifecycleDispatcher.isActivityFinishingOrDestroyed()) return null;
        PageViewObserver observer =
                new PageViewObserver(
                        activity,
                        activityTabProvider.asObservable(),
                        mEventTracker,
                        mTokenTracker,
                        mSuspensionTracker,
                        tabContentManagerSupplier);
        // Tie the observer's lifetime to both the Activity and this UsageStatsService: whichever
        // is destroyed first unregisters the DestroyObserver and destroys the observer so neither
        // retains the other.
        DestroyObserver destroyObserver =
                new DestroyObserver() {
                    @Override
                    public void onDestroy() {
                        mPageViewObservers.remove(observer);
                        observer.destroy();
                    }
                };
        lifecycleDispatcher.register(destroyObserver);
        mPageViewObservers.put(
                observer,
                () -> {
                    lifecycleDispatcher.unregister(destroyObserver);
                    observer.destroy();
                });
        return observer;
    }

    /**
     * @return Whether the user has authorized DW to access usage stats data.
     */
    boolean getOptInState() {
        ThreadUtils.assertOnUiThread();
        if (mIsDestroyed) return false;
        return UserPrefs.get(mProfile).getBoolean(Pref.USAGE_STATS_ENABLED);
    }

    /** Sets the user's opt in state. */
    void setOptInState(boolean state) {
        ThreadUtils.assertOnUiThread();
        if (mIsDestroyed) return;
        boolean oldState = getOptInState();
        if (oldState == state) return;

        UserPrefs.get(mProfile).setBoolean(Pref.USAGE_STATS_ENABLED, state);

        mClient.notifyOptInStateChange(state);

        if (!state) {
            getAllSuspendedWebsitesAsync()
                    .then(
                            (suspendedSites) -> {
                                setWebsitesSuspendedAsync(suspendedSites, false);
                            });
            getAllTrackedTokensAsync()
                    .then(
                            (tokens) -> {
                                for (String token : tokens) stopTrackingTokenAsync(token);
                            });
        }

        @UsageStatsMetricsEvent
        int event = state ? UsageStatsMetricsEvent.OPT_IN : UsageStatsMetricsEvent.OPT_OUT;
        UsageStatsMetricsReporter.reportMetricsEvent(event);
    }

    /** Query for all events that occurred in the half-open range [start, end) */
    public Promise<List<WebsiteEvent>> queryWebsiteEventsAsync(long start, long end) {
        ThreadUtils.assertOnUiThread();
        return mEventTracker.queryWebsiteEvents(start, end);
    }

    /** Get all tokens that are currently being tracked. */
    public Promise<List<String>> getAllTrackedTokensAsync() {
        ThreadUtils.assertOnUiThread();
        return mTokenTracker.getAllTrackedTokens();
    }

    /**
     * Start tracking a full-qualified domain name(FQDN), returning the token used to identify it.
     * If the FQDN is already tracked, this will return the existing token.
     */
    public Promise<String> startTrackingWebsiteAsync(String fqdn) {
        ThreadUtils.assertOnUiThread();
        return mTokenTracker.startTrackingWebsite(fqdn);
    }

    /**
     * Stops tracking the site associated with the given token. If the token was not associated with
     * a site, this does nothing.
     */
    public Promise<@Nullable Void> stopTrackingTokenAsync(String token) {
        ThreadUtils.assertOnUiThread();
        return mTokenTracker.stopTrackingToken(token);
    }

    /** Suspend or unsuspend every site in FQDNs, depending on the value of {@code suspended}. */
    public Promise<@Nullable Void> setWebsitesSuspendedAsync(
            List<String> fqdns, boolean suspended) {
        ThreadUtils.assertOnUiThread();
        notifyObserversOfSuspensions(fqdns, suspended);

        return mSuspensionTracker.setWebsitesSuspended(fqdns, suspended);
    }

    /** @return all the sites that are currently suspended. */
    public Promise<List<String>> getAllSuspendedWebsitesAsync() {
        ThreadUtils.assertOnUiThread();
        return mSuspensionTracker.getAllSuspendedWebsites();
    }

    public void onAllHistoryDeleted() {
        ThreadUtils.assertOnUiThread();
        if (mIsDestroyed) return;
        UsageStatsMetricsReporter.reportMetricsEvent(UsageStatsMetricsEvent.CLEAR_ALL_HISTORY);
        if (getOptInState()) {
            mClient.notifyAllHistoryCleared();
        }
        clearWithRetryOnce(
                mEventTracker::clearAll, "Failed to clear all events for history deletion");
    }

    public void onHistoryDeletedInRange(long startTimeMs, long endTimeMs) {
        ThreadUtils.assertOnUiThread();
        if (mIsDestroyed) return;
        UsageStatsMetricsReporter.reportMetricsEvent(UsageStatsMetricsEvent.CLEAR_HISTORY_RANGE);
        // endTimeMs could be Long.MAX_VALUE, which doesn't play well when converting into a
        // Timestamp proto. It doesn't make any sense to delete into the future, so we can
        // reasonably cap endTimeMs at now.
        long effectiveEndTimeMs = Math.min(endTimeMs, System.currentTimeMillis());
        if (getOptInState()) {
            mClient.notifyHistoryDeletion(startTimeMs, effectiveEndTimeMs);
        }
        clearWithRetryOnce(
                () -> mEventTracker.clearRange(startTimeMs, effectiveEndTimeMs),
                "Failed to clear range of events for history deletion");
    }

    public void onHistoryDeletedForDomains(List<String> fqdns) {
        ThreadUtils.assertOnUiThread();
        if (mIsDestroyed) return;
        UsageStatsMetricsReporter.reportMetricsEvent(UsageStatsMetricsEvent.CLEAR_HISTORY_DOMAIN);
        if (getOptInState()) {
            mClient.notifyHistoryDeletion(fqdns);
        }
        clearWithRetryOnce(
                () -> mEventTracker.clearDomains(fqdns),
                "Failed to clear domain events for history deletion");
    }

    private void clearWithRetryOnce(
            Supplier<Promise<@Nullable Void>> clearOp, String errorMessage) {
        clearOp.get()
                .except(
                        (exception) -> {
                            if (mIsDestroyed) return;
                            // Retry once; if the subsequent attempt fails, log the failure and move
                            // on.
                            clearOp.get().except((inner) -> Log.e(TAG, errorMessage));
                        });
    }

    // The below methods are dummies that are only being retained to avoid breaking the downstream
    // build. TODO(pnoland): remove these once the downstream change that converts to using promises
    // lands.
    public List<WebsiteEvent> queryWebsiteEvents(long start, long end) {
        return new ArrayList<>();
    }

    public List<String> getAllTrackedTokens() {
        return new ArrayList<>();
    }

    public String startTrackingWebsite(String fqdn) {
        return "1";
    }

    public void stopTrackingToken(String token) {}

    public void setWebsitesSuspended(List<String> fqdns, boolean suspended) {}

    public List<String> getAllSuspendedWebsites() {
        return new ArrayList<>();
    }

    private void notifyObserversOfSuspensions(List<String> fqdns, boolean suspended) {
        for (PageViewObserver observer : mPageViewObservers.keySet()) {
            for (String fqdn : fqdns) {
                observer.notifySiteSuspensionChanged(fqdn, suspended);
            }
        }
    }
}
