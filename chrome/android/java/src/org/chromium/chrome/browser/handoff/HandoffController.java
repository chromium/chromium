// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.handoff;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.HandoffActivityData;
import android.app.HandoffActivityDataRequestInfo;
import android.app.HandoffActivityParams;
import android.content.ComponentName;
import android.content.Intent;
import android.net.Uri;
import android.os.PersistableBundle;
import android.provider.Browser;
import android.util.Base64;

import androidx.annotation.IntDef;

import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ActivityTabProvider.ActivityTabTabObserver;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.PauseResumeWithNativeObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.List;
import java.util.Objects;

/**
 * Orchestrates Handoff integration for a {@link Activity}. This class manages the opt-in state for
 * the Activity and handles data requests from the Android platform.
 */
@NullMarked
@SuppressLint("NewApi")
public class HandoffController implements Destroyable, PauseResumeWithNativeObserver {
    public static final String HANDOFF_INTENT_DISPATCHER_CLASS_NAME =
            "org.chromium.chrome.browser.handoff.HandoffIntentDispatcher";

    @IntDef({
        HandoffEnableTrigger.TAB_SWITCH,
        HandoffEnableTrigger.URL_NAVIGATION,
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface HandoffEnableTrigger {
        int TAB_SWITCH = 0;
        int URL_NAVIGATION = 1;
    }

    private static final long POLICY_CACHE_TTL_MS = 60_000;

    private final Activity mActivity;
    private final ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    private final ActivityTabProvider mActivityTabProvider;
    private final ActivityTabTabObserver mActivityTabTabObserver;
    private final List<HandoffRetentionDelegate> mRetentionDelegates;
    private final Runnable mPendingHandoffUpdateRunnable = this::applyPendingHandoffStateUpdate;

    private @Nullable GURL mTabLastUrlSeen;
    private @Nullable Boolean mIsDisallowedByPolicy;
    private long mPolicyCachedAtMs;
    private @Nullable @HandoffEnableTrigger Integer mPendingUpdateTrigger;
    private boolean mHasSyncedHandoffState;

    public HandoffController(
            Activity activity,
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            ActivityTabProvider activityTabProvider) {
        mActivity = activity;
        mActivityLifecycleDispatcher = activityLifecycleDispatcher;
        mActivityTabProvider = activityTabProvider;
        mRetentionDelegates =
                List.of(
                        new HandoffScrollDelegate(activity, activityTabProvider),
                        new HandoffFormDelegate());
        mActivityLifecycleDispatcher.register(this);
        Tab currentTab = activityTabProvider.get();
        mTabLastUrlSeen =
                (currentTab != null && !currentTab.isIncognitoBranded())
                        ? currentTab.getUrl()
                        : null;

        mActivityTabTabObserver =
                new ActivityTabTabObserver(activityTabProvider) {
                    @Override
                    protected void onObservingDifferentTab(@Nullable Tab tab) {
                        if (tab != null && !tab.isIncognitoBranded()) {
                            mTabLastUrlSeen = tab.getUrl();
                        } else {
                            mTabLastUrlSeen = null;
                        }
                        scheduleHandoffStateUpdate(HandoffEnableTrigger.TAB_SWITCH);
                    }

                    @Override
                    public void onUrlUpdated(Tab tab) {
                        // Ignore duplicate calls to #onUrlUpdate within the same navigation.
                        GURL currentUrl = tab.getUrl();
                        if (Objects.equals(currentUrl, mTabLastUrlSeen)) return;
                        if (tab.isIncognitoBranded()) return;
                        mTabLastUrlSeen = currentUrl;

                        scheduleHandoffStateUpdate(HandoffEnableTrigger.URL_NAVIGATION);
                    }
                };
        // ActivityTabTabObserver only posts an initial callback when a tab is already active;
        // sync explicitly when starting with no active tab so stale system-server state is cleared.
        if (currentTab == null) {
            scheduleHandoffStateUpdate(HandoffEnableTrigger.TAB_SWITCH);
        }
    }

    @Override
    public void destroy() {
        ThreadUtils.getUiThreadHandler().removeCallbacks(mPendingHandoffUpdateRunnable);
        mPendingUpdateTrigger = null;
        mActivityLifecycleDispatcher.unregister(this);
        for (HandoffRetentionDelegate retentionDelegate : mRetentionDelegates) {
            retentionDelegate.destroy();
        }
        mActivityTabTabObserver.destroy();
    }

    ActivityTabTabObserver getActiveTabObserverForTesting() {
        return mActivityTabTabObserver;
    }

    @Override
    public void onResumeWithNative() {
        mIsDisallowedByPolicy = null;
    }

    @Override
    public void onPauseWithNative() {}

    private void scheduleHandoffStateUpdate(@HandoffEnableTrigger int updateType) {
        boolean wasScheduled = mPendingUpdateTrigger != null;
        if (!Integer.valueOf(HandoffEnableTrigger.TAB_SWITCH).equals(mPendingUpdateTrigger)) {
            mPendingUpdateTrigger = updateType;
        }
        if (!wasScheduled) {
            ThreadUtils.getUiThreadHandler().post(mPendingHandoffUpdateRunnable);
        }
    }

    private void applyPendingHandoffStateUpdate() {
        if (mPendingUpdateTrigger == null) return;
        @HandoffEnableTrigger int updateType = mPendingUpdateTrigger;
        mPendingUpdateTrigger = null;
        updateHandoffState(updateType);
    }

    private boolean isDisallowedByPolicyCached() {
        long nowMs = TimeUtils.elapsedRealtimeMillis();
        if (mIsDisallowedByPolicy == null || nowMs - mPolicyCachedAtMs >= POLICY_CACHE_TTL_MS) {
            mIsDisallowedByPolicy = HandoffUtils.isDisallowedByPolicy(mActivity);
            mPolicyCachedAtMs = nowMs;
        }
        return mIsDisallowedByPolicy;
    }

    /**
     * Updates the handoff enablement state for the activity. Handoff is disabled if the user is in
     * Incognito mode, if there is no active tab (e.g. in the tab switcher), or if the current URL
     * is an internal/unsafe scheme.
     */
    private void updateHandoffState(@HandoffEnableTrigger int updateType) {
        if (mActivityTabProvider == null) return;

        Tab tab = mActivityTabProvider.get();
        boolean handoffEnabled =
                HandoffUtils.isHandoffEligibleTab(tab) && !isDisallowedByPolicyCached();
        boolean wasHandoffEnabled = mActivity.isHandoffEnabled();

        // Activity.isHandoffEnabled() reads a per-instance field that starts false on Android 17,
        // while system server keeps ActivityRecord.mHandoffEnabled across recreate() or
        // process-death restore, so always sync once before skipping disabled-to-disabled updates.
        if (!handoffEnabled && !wasHandoffEnabled && mHasSyncedHandoffState) {
            return;
        }
        mHasSyncedHandoffState = true;

        if (handoffEnabled && !wasHandoffEnabled) {
            String histogramName =
                    switch (updateType) {
                        case HandoffEnableTrigger.TAB_SWITCH -> "Android.Handoff.Enabled.TabSwitch";
                        case HandoffEnableTrigger.URL_NAVIGATION ->
                                "Android.Handoff.Enabled.UrlNavigation";
                        default -> null;
                    };
            if (histogramName != null) {
                RecordHistogram.recordBooleanHistogram(histogramName, true);
            }
        } else if (!handoffEnabled && wasHandoffEnabled) {
            RecordUserAction.record("HandoffDisabled");
        }

        if (handoffEnabled) {
            HandoffActivityParams params =
                    new HandoffActivityParams.Builder()
                            .setAllowHandoffWithoutPackageInstalled(true)
                            .build();
            // Reset the handoff state to allow OS to refresh and resurface the handoff icon.
            if (wasHandoffEnabled) {
                mActivity.setHandoffEnabled(false, null);
            }
            mActivity.setHandoffEnabled(true, params);
        } else {
            mActivity.setHandoffEnabled(false, null);
        }
    }

    public @Nullable HandoffActivityData onHandoffActivityDataRequested(
            HandoffActivityDataRequestInfo requestInfo) {
        // 1. Get the active tab.
        Tab tab = mActivityTabProvider.get();
        if (!HandoffUtils.isHandoffEnabled(mActivity, tab)) {
            return null;
        }

        RecordUserAction.record("HandoffDataRequested");

        // 2. Populate retained state from registered delegates and build Handoff data.
        HandoffRetentionDelegate.HandoffStateBuilder builder =
                new HandoffRetentionDelegate.HandoffStateBuilder(tab.getUrl().getSpec());
        for (HandoffRetentionDelegate retentionDelegate : mRetentionDelegates) {
            retentionDelegate.populateHandoffData(tab, builder);
        }
        PersistableBundle extras = buildHandoffExtras(mActivity, builder);
        // Target permission-gated HandoffIntentDispatcher only when form data is attached so
        // LaunchIntentDispatcher can verify the launch did not come from an untrusted local app
        // while keeping IntentDispatcher for URL and scroll Handoff (crrev.com/c/8263223).
        String targetActivityClassName =
                extras.containsKey(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT)
                        ? HANDOFF_INTENT_DISPATCHER_CLASS_NAME
                        : BrowserIntentUtils.CHROME_LAUNCHER_ACTIVITY_CLASS_NAME;
        ComponentName componentName = new ComponentName(mActivity, targetActivityClassName);
        return new HandoffActivityData.Builder(componentName)
                .setFallbackUri(Uri.parse(builder.getUrl()))
                .setExtras(extras)
                .build();
    }

    /**
     * Restores any supported Handoff state from {@code intent} into {@code resultTab}.
     *
     * <p>This entry point is static because {@code ChromeTabbedActivity} processes launch and
     * queued startup intents before {@code RootUiCoordinator} creates {@code HandoffController},
     * and Handoff extras must still be scrubbed even when Handoff is disabled.
     */
    public static void maybeRestoreHandoffState(
            @Nullable Tab resultTab, Intent intent, LoadUrlParams loadUrlParams) {
        HandoffFormDelegate.maybeFillHandoffFormFields(resultTab, intent, loadUrlParams);
    }

    private static PersistableBundle buildHandoffExtras(
            Activity activity, HandoffRetentionDelegate.HandoffStateBuilder builder) {
        PersistableBundle extras = new PersistableBundle();
        extras.putBoolean(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);
        extras.putString(IntentHandler.EXTRA_HANDOFF_URL, builder.getUrl());
        extras.putString(Browser.EXTRA_APPLICATION_ID, activity.getPackageName());
        extras.putBoolean(Browser.EXTRA_CREATE_NEW_TAB, true);
        byte[] pageContext = builder.getPageContext();
        // Attach Base64-encoded PageContext proto if non-empty form fields were extracted.
        if (pageContext != null && pageContext.length > 0) {
            extras.putString(
                    IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT,
                    Base64.encodeToString(pageContext, Base64.NO_WRAP));
        }
        return extras;
    }
}
