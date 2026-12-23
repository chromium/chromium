// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.TextUtils;

import androidx.annotation.StringDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.IntentUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.customtabs.features.TabInteractionRecorder;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.PauseResumeWithNativeObserver;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.function.Supplier;

/** Handles recording User Metrics for Custom Tab Activity. */
@NullMarked
public class CustomTabActivityLifecycleUmaTracker implements PauseResumeWithNativeObserver {
    /**
     * Identifier used for last CCT client App. Used as suffix for histogram
     * "CustomTabs.RetainableSessionsV2.TimeBetweenLaunch".
     */
    @StringDef({
        ClientIdentifierType.DIFFERENT,
        ClientIdentifierType.MIXED,
        ClientIdentifierType.REFERRER,
        ClientIdentifierType.PACKAGE_NAME
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface ClientIdentifierType {
        String DIFFERENT = ".Different";
        String MIXED = ".Mixed";
        String REFERRER = ".Referrer";
        String PACKAGE_NAME = ".PackageName";
    }

    private final BrowserServicesIntentDataProvider mIntentDataProvider;
    private final Supplier<@Nullable Bundle> mSavedInstanceStateSupplier;
    private final OneshotSupplier<ProfileProvider> mProfileProviderSupplier;
    private final Activity mActivity;

    private boolean mIsInitialResume = true;

    private void recordIncognitoLaunchReason() {
        // TODO(crbug.com/352525607): Separate Ephemeral and Incognito CCT metrics.
        @BrowserServicesIntentDataProvider.IncognitoCctCallerId
        int incognitoCctCallerId = mIntentDataProvider.getFeatureIdForMetricsCollection();

        RecordHistogram.recordEnumeratedHistogram(
                "CustomTabs.IncognitoCctCallerId",
                incognitoCctCallerId,
                BrowserServicesIntentDataProvider.IncognitoCctCallerId.NUM_ENTRIES);
    }

    private void recordUserAction() {
        if (mIntentDataProvider.isOpenedByChrome()) {
            RecordUserAction.record("ChromeGeneratedCustomTab.StartedInitially");
        } else {
            RecordUserAction.record("CustomTabs.StartedInitially");
        }
    }

    private void recordMetrics() {
        if (mIntentDataProvider.isOffTheRecord()) {
            recordIncognitoLaunchReason();
        }
    }

    public CustomTabActivityLifecycleUmaTracker(
            Activity activity,
            BrowserServicesIntentDataProvider intentDataProvider,
            Supplier<@Nullable Bundle> savedInstanceStateSupplier,
            OneshotSupplier<ProfileProvider> profileProviderSupplier,
            ActivityLifecycleDispatcher lifecycleDispatcher) {
        mIntentDataProvider = intentDataProvider;
        mActivity = activity;
        mSavedInstanceStateSupplier = savedInstanceStateSupplier;
        mProfileProviderSupplier = profileProviderSupplier;

        lifecycleDispatcher.register(this);
    }

    @Override
    public void onResumeWithNative() {
        if (mSavedInstanceStateSupplier.get() != null || !mIsInitialResume) {
            if (mIntentDataProvider.isOpenedByChrome()) {
                RecordUserAction.record("ChromeGeneratedCustomTab.StartedReopened");
            } else {
                RecordUserAction.record("CustomTabs.StartedReopened");
            }
        } else {
            // Off-the-record (incognito and ephemeral) Custom Tabs don't persist their URL or
            // session metadata, so they don't record the metrics that rely on it.
            ProfileProvider profileProvider = mProfileProviderSupplier.get();
            if (!mIntentDataProvider.isOffTheRecord() && profileProvider != null) {
                recordForLastLaunch(profileProvider.getOriginalProfile());
            }

            recordUserAction();
            recordMetrics();
        }

        mIsInitialResume = false;
    }

    @Override
    public void onPauseWithNative() {}

    private void recordForLastLaunch(Profile profile) {
        PrefService prefs = UserPrefs.get(profile);
        String lastUrl = prefs.getString(Pref.CUSTOM_TABS_LAST_URL);
        String urlToLoad = mIntentDataProvider.getUrlToLoad();
        boolean launchWithSameUrl = !TextUtils.isEmpty(lastUrl) && lastUrl.equals(urlToLoad);
        if (launchWithSameUrl) {
            RecordUserAction.record("CustomTabsMenuOpenSameUrl");
        } else {
            prefs.setString(Pref.CUSTOM_TABS_LAST_URL, urlToLoad == null ? "" : urlToLoad);
        }

        String clientPackage = mIntentDataProvider.getClientPackageName();
        String referrer = getReferrerUriString(mActivity);
        int taskId = mActivity.getTaskId();

        recordForRetainableSessions(clientPackage, referrer, taskId, prefs, launchWithSameUrl);
        TabInteractionRecorder.resetTabInteractionRecords(profile);
    }

    /**
     * Update profile prefs and record histogram when a retainable CCT session is launched back to
     * back with same embedded app and URL, and user action was seen in the previous CCT.
     *
     * @param clientPackage Package name get from CCT service
     * @param referrer Referrer of the CCT activity.
     * @param taskId The task Id of CCT activity.
     * @param prefs The profile prefs of the CCT's regular profile.
     */
    @VisibleForTesting
    static void recordForRetainableSessions(
            @Nullable String clientPackage,
            @Nullable String referrer,
            int taskId,
            PrefService prefs,
            boolean launchWithSameUrl) {
        String prevClientPackage = prefs.getString(Pref.CUSTOM_TABS_LAST_CLIENT_PACKAGE);
        String prevReferrer = prefs.getString(Pref.CUSTOM_TABS_LAST_REFERRER);
        int prevTaskId = prefs.getInteger(Pref.CUSTOM_TABS_LAST_TASK_ID);

        updateSessionPreferences(prefs, clientPackage, referrer, taskId);

        if (!launchWithSameUrl || !prefs.getBoolean(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION)) {
            return;
        }

        String histogramSuffix =
                getClientIdentifierType(
                        clientPackage,
                        prevClientPackage,
                        referrer,
                        prevReferrer,
                        taskId,
                        prevTaskId);
        String histogramPrefix = "CustomTabs.RetainableSessionsV2.TimeBetweenLaunch";
        long time = SystemClock.uptimeMillis();
        long lastClosedTime = prefs.getLong(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP);
        if (lastClosedTime != 0 && lastClosedTime < time) {
            RecordHistogram.recordLongTimesHistogram(
                    histogramPrefix + histogramSuffix, time - lastClosedTime);
        }
    }

    /**
     * Get the referrer for the given activity. If the activity is launched through launcher
     * activity, the referrer is set through {@link IntentHandler#EXTRA_ACTIVITY_REFERRER}; if not,
     * check {@link Activity#getReferrer()}; if both return empty, fallback to {@link
     * IntentHandler#getReferrerUrlIncludingExtraHeaders(Intent)}. TODO(crbug.com/40234088): Move
     * this to IntentHandler.
     */
    static @Nullable String getReferrerUriString(Activity activity) {
        if (activity == null || activity.getIntent() == null) {
            return "";
        }

        Intent intent = activity.getIntent();
        String extraReferrer =
                IntentUtils.safeGetStringExtra(intent, IntentHandler.EXTRA_ACTIVITY_REFERRER);
        if (extraReferrer != null) {
            return extraReferrer;
        }

        Uri activityReferrer = activity.getReferrer();
        if (activityReferrer != null) {
            return activityReferrer.toString();
        }
        return IntentHandler.getReferrerUrlIncludingExtraHeaders(intent);
    }

    /**
     * Updates the profile prefs for CCT session restore such that the current session is what will
     * be compared back to as the previous session in the next potentially restorable Custom Tab
     * activity.
     *
     * @param prefs The profile prefs of the CCT's regular profile.
     * @param clientPackage Package name from CCT service.
     * @param referrer Referrer of the CCT activity.
     * @param taskId The task Id of CCT activity.
     */
    static void updateSessionPreferences(
            PrefService prefs,
            @Nullable String clientPackage,
            @Nullable String referrer,
            int taskId) {
        prefs.setInteger(Pref.CUSTOM_TABS_LAST_TASK_ID, taskId);
        if (TextUtils.isEmpty(clientPackage) && TextUtils.isEmpty(referrer)) {
            prefs.clearPref(Pref.CUSTOM_TABS_LAST_CLIENT_PACKAGE);
            prefs.clearPref(Pref.CUSTOM_TABS_LAST_REFERRER);
        } else if (TextUtils.isEmpty(clientPackage)) {
            prefs.clearPref(Pref.CUSTOM_TABS_LAST_CLIENT_PACKAGE);
            prefs.setString(Pref.CUSTOM_TABS_LAST_REFERRER, assumeNonNull(referrer));
        } else {
            prefs.setString(Pref.CUSTOM_TABS_LAST_CLIENT_PACKAGE, clientPackage);
            prefs.clearPref(Pref.CUSTOM_TABS_LAST_REFERRER);
        }
    }

    /**
     * Returns the type of Custom Tab session being launched with regards to if it can be restored.
     * All sessions with ClientIdentifierType != 'DIFFERENT' are restorable. The embedded app is
     * determined through taskId + package name combination. For the package name to use, this
     * function will bias clientPackage if provided, otherwise fallback to referrer.
     *
     * @param clientPackage the client package CCT is currently launched from, if it can be known.
     * @param prevClientPackage the client package the last CCT was launched from.
     * @param referrer the referrer for the current CCT activity, if it can be known.
     * @param prevReferrer the referrer for the last CCT activity, if one exists.
     * @param taskId the taskId of the current CCT activity.
     * @param prevTaskId taskId for the previous CCT activity, if one exists.
     * @return ClientIdentifier for the CCT client app.
     */
    static String getClientIdentifierType(
            @Nullable String clientPackage,
            @Nullable String prevClientPackage,
            @Nullable String referrer,
            @Nullable String prevReferrer,
            int taskId,
            int prevTaskId) {
        boolean hasClientPackage = !TextUtils.isEmpty(clientPackage);
        boolean hasReferrer = !TextUtils.isEmpty(referrer);
        String clientIdType = ClientIdentifierType.DIFFERENT;
        if (hasClientPackage && TextUtils.equals(clientPackage, prevClientPackage)) {
            clientIdType = ClientIdentifierType.PACKAGE_NAME;
        } else if (hasReferrer
                && TextUtils.equals(referrer, prevReferrer)
                && prevTaskId == taskId) {
            clientIdType = ClientIdentifierType.REFERRER;
        } else if (hasClientPackage || prevTaskId == taskId) {
            String currentPackage =
                    hasClientPackage ? clientPackage : Uri.parse(referrer).getHost();
            String prevPackage =
                    !TextUtils.isEmpty(prevClientPackage)
                            ? prevClientPackage
                            : Uri.parse(prevReferrer).getHost();

            if (TextUtils.equals(currentPackage, prevPackage)
                    && !TextUtils.isEmpty(currentPackage)) {
                clientIdType = ClientIdentifierType.MIXED;
            }
        }
        return clientIdType;
    }
}
