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
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ActivityTabProvider.ActivityTabTabObserver;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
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
public class HandoffController implements Destroyable {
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

    private final Activity mActivity;
    private final TabModelSelector mTabModelSelector;
    private final ActivityTabProvider mActivityTabProvider;
    private final Delegate mDelegate;
    private final ActivityTabTabObserver mActivityTabTabObserver;
    private final List<HandoffRetentionDelegate> mRetentionDelegates;
    private final Callback<@Nullable Tab> mCurrentTabObserver =
            _ -> updateHandoffState(HandoffEnableTrigger.TAB_SWITCH);

    private @Nullable GURL mTabLastUrlSeen;

    /** Delegate interface for Android Handoff system APIs. */
    interface Delegate {
        void setHandoffEnabled(Activity activity, boolean enabled);

        boolean isHandoffEnabled(Activity activity);

        @Nullable Object buildHandoffActivityData(
                ComponentName componentName, String url, PersistableBundle extras);
    }

    private static class DelegateImpl implements Delegate {
        @Override
        public void setHandoffEnabled(Activity activity, boolean enabled) {
            HandoffActivityParams params =
                    new HandoffActivityParams.Builder()
                            .setAllowHandoffWithoutPackageInstalled(true)
                            .build();
            activity.setHandoffEnabled(enabled, params);
        }

        @Override
        public boolean isHandoffEnabled(Activity activity) {
            return activity.isHandoffEnabled();
        }

        @Override
        public Object buildHandoffActivityData(
                ComponentName componentName, String url, PersistableBundle extras) {
            return new HandoffActivityData.Builder(componentName)
                    .setFallbackUri(Uri.parse(url))
                    .setExtras(extras)
                    .build();
        }
    }

    public HandoffController(
            Activity activity,
            TabModelSelector tabModelSelector,
            ActivityTabProvider activityTabProvider) {
        this(activity, tabModelSelector, activityTabProvider, new DelegateImpl());
    }

    @VisibleForTesting
    HandoffController(
            Activity activity,
            TabModelSelector tabModelSelector,
            ActivityTabProvider activityTabProvider,
            Delegate delegate) {
        mActivity = activity;
        mTabModelSelector = tabModelSelector;
        mActivityTabProvider = activityTabProvider;
        mDelegate = delegate;
        mRetentionDelegates =
                List.of(
                        new HandoffScrollDelegate(activity, activityTabProvider),
                        new HandoffFormDelegate());
        mTabModelSelector.getCurrentTabSupplier().addSyncObserver(mCurrentTabObserver);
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
                        updateHandoffState(HandoffEnableTrigger.TAB_SWITCH);
                    }

                    @Override
                    public void onUrlUpdated(Tab tab) {
                        // Ignore duplicate calls to #onUrlUpdate within the same navigation.
                        GURL currentUrl = tab.getUrl();
                        if (Objects.equals(currentUrl, mTabLastUrlSeen)) return;
                        if (tab.isIncognitoBranded()) return;
                        mTabLastUrlSeen = currentUrl;

                        updateHandoffState(HandoffEnableTrigger.URL_NAVIGATION);
                    }
                };
    }

    @Override
    public void destroy() {
        for (HandoffRetentionDelegate retentionDelegate : mRetentionDelegates) {
            retentionDelegate.destroy();
        }
        mActivityTabTabObserver.destroy();
        mTabModelSelector.getCurrentTabSupplier().removeObserver(mCurrentTabObserver);
    }

    ActivityTabTabObserver getActiveTabObserverForTesting() {
        return mActivityTabTabObserver;
    }

    /**
     * Updates the handoff enablement state for the activity. Handoff is disabled if the user is in
     * Incognito mode, if there is no active tab (e.g. in the tab switcher), or if the current URL
     * is an internal/unsafe scheme.
     */
    private void updateHandoffState(@HandoffEnableTrigger int updateType) {
        if (mActivityTabProvider == null) return;

        Tab tab = mActivityTabProvider.get();
        boolean handoffEnabled = HandoffUtils.isHandoffEnabled(mActivity, tab);
        boolean wasHandoffEnabled = mDelegate.isHandoffEnabled(mActivity);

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

        // 3. Resets the handoff state to allow OS to refresh and resurface the handoff icon.
        if (handoffEnabled && wasHandoffEnabled) {
            mDelegate.setHandoffEnabled(mActivity, false);
        }

        // 4. Update handoff state via delegate.
        mDelegate.setHandoffEnabled(mActivity, handoffEnabled);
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
        return (HandoffActivityData)
                mDelegate.buildHandoffActivityData(componentName, builder.getUrl(), extras);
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
