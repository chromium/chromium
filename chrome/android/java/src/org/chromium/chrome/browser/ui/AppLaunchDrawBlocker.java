// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui;

import static org.chromium.base.TimeUtils.uptimeMillis;

import android.content.Intent;
import android.text.TextUtils;
import android.view.View;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.homepage.HomepageManager;
import org.chromium.chrome.browser.incognito.IncognitoTabLauncher;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.ConfigurationChangedObserver;
import org.chromium.chrome.browser.lifecycle.InflationObserver;
import org.chromium.chrome.browser.lifecycle.StartStopWithNativeObserver;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore.ActiveTabState;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl;
import org.chromium.components.embedder_support.util.UrlUtilities;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;

/**
 * Helper class for blocking {@link ChromeTabbedActivity} content view draw on launch until the
 * initial tab is available and recording related metrics. It will start blocking the view in
 * #onPostInflationStartup. Once the tab is available, #onActiveTabAvailable should be called stop
 * blocking.
 */
@NullMarked
public class AppLaunchDrawBlocker {
    /** Fallback timeout to prevent indefinite blocking during Activity recreation. */
    @VisibleForTesting static final long RECREATION_DRAW_BLOCK_TIMEOUT_MS = 2000;

    private final ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    private final InflationObserver mInflationObserver;
    private final StartStopWithNativeObserver mStartStopWithNativeObserver;
    private final ConfigurationChangedObserver mConfigurationChangedObserver;
    private final Supplier<View> mViewSupplier;
    private final Supplier<Intent> mIntentSupplier;
    private final Supplier<Boolean> mShouldIgnoreIntentSupplier;
    private final Supplier<Boolean> mIsTabletSupplier;
    private final Supplier<Boolean> mIsFromRecreationSupplier;
    private final Supplier<Boolean> mWillBeRecreatedSupplier;
    private final MonotonicObservableSupplier<Profile> mProfileSupplier;
    private final Supplier<Boolean> mShouldBlockDrawForTabLayoutSupplier;
    private final long mStartTime;
    private final Runnable mRecreationTimeoutRunnable = this::onActiveTabAvailableForRecreation;
    private final Runnable mPendingRecreationTimeoutRunnable =
            () -> mBlockDrawForPendingRecreation = false;

    /** Removes the pre-draw listeners added by {@link ViewDrawBlocker} for this instance. */
    private final List<Runnable> mDrawBlockRemovers = new ArrayList<>();

    /**
     * An app draw blocker that takes care of blocking the draw when we are restoring tabs with
     * Incognito.
     */
    private final IncognitoRestoreAppLaunchDrawBlocker mIncognitoRestoreAppLaunchDrawBlocker;

    /**
     * Whether to return false from #onPreDraw of the content view to prevent drawing the browser UI
     * before the tab is ready.
     */
    private boolean mBlockDrawForInitialTab;

    /** Whether View pre-draw is currently blocked during Activity recreation. */
    private boolean mBlockDrawForRecreation;

    /** Whether pre-draw is blocked while this Activity waits to be destroyed after recreate(). */
    private boolean mBlockDrawForPendingRecreation;

    private boolean mBlockDrawForIncognitoRestore;

    /** Whether View pre-draw is currently blocked until the tab layout is ready. */
    private boolean mBlockDrawForTabLayout;

    /**
     * Constructor for AppLaunchDrawBlocker.
     *
     * @param activityLifecycleDispatcher {@link ActivityLifecycleDispatcher} for the {@link
     *     ChromeTabbedActivity}.
     * @param viewSupplier {@link Supplier<Boolean>} for the Activity's content view.
     * @param intentSupplier The {@link Intent} the app was launched with.
     * @param shouldIgnoreIntentSupplier {@link Supplier<Boolean>} for whether the ignore should be
     *     ignored.
     * @param isTabletSupplier {@link Supplier<Boolean>} for whether the device is a tablet.
     * @param isFromRecreationSupplier {@link Supplier<Boolean>} for whether the activity was
     *     created by a recreation.
     * @param willBeRecreatedSupplier {@link Supplier<Boolean>} for whether the activity has decided
     *     to recreate itself and is waiting to be destroyed.
     * @param profileSupplier {@link MonotonicObservableSupplier} for the current {@link Profile}.
     * @param incognitoRestoreAppLaunchDrawBlockerFactory Factory to create {@link
     *     IncognitoRestoreAppLaunchDrawBlocker}.
     * @param shouldBlockDrawForTabLayoutSupplier {@link Supplier<Boolean>} for whether draw should
     *     be blocked for the tab layout.
     */
    public AppLaunchDrawBlocker(
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            Supplier<View> viewSupplier,
            Supplier<Intent> intentSupplier,
            Supplier<Boolean> shouldIgnoreIntentSupplier,
            Supplier<Boolean> isTabletSupplier,
            Supplier<Boolean> isFromRecreationSupplier,
            Supplier<Boolean> willBeRecreatedSupplier,
            MonotonicObservableSupplier<Profile> profileSupplier,
            IncognitoRestoreAppLaunchDrawBlockerFactory incognitoRestoreAppLaunchDrawBlockerFactory,
            Supplier<Boolean> shouldBlockDrawForTabLayoutSupplier) {
        mActivityLifecycleDispatcher = activityLifecycleDispatcher;
        mViewSupplier = viewSupplier;
        mInflationObserver =
                new InflationObserver() {
                    @Override
                    public void onPreInflationStartup() {}

                    @Override
                    public void onPostInflationStartup() {
                        maybeBlockDrawForInitialTab();
                        maybeBlockDrawForIncognitoRestore();
                        maybeBlockDrawForRecreation();
                        maybeBlockDrawForTabLayout();
                    }
                };
        mActivityLifecycleDispatcher.register(mInflationObserver);
        mStartStopWithNativeObserver =
                new StartStopWithNativeObserver() {
                    @Override
                    public void onStartWithNative() {}

                    @Override
                    public void onStopWithNative() {
                        writeSearchEngineHadLogoPref();
                    }
                };
        mActivityLifecycleDispatcher.register(mStartStopWithNativeObserver);
        mIntentSupplier = intentSupplier;
        mShouldIgnoreIntentSupplier = shouldIgnoreIntentSupplier;
        mIsTabletSupplier = isTabletSupplier;
        mIsFromRecreationSupplier = isFromRecreationSupplier;
        mWillBeRecreatedSupplier = willBeRecreatedSupplier;
        mProfileSupplier = profileSupplier;
        mShouldBlockDrawForTabLayoutSupplier = shouldBlockDrawForTabLayoutSupplier;
        // Observers are notified after the Activity handles the config change, so a recreate()
        // triggered by it (e.g. density change) is already pending here. Block the draw so this
        // Activity doesn't draw another frame at the old configuration before it is destroyed.
        // See https://crbug.com/546666497.
        mConfigurationChangedObserver = newConfig -> maybeBlockDrawForPendingRecreation();
        mActivityLifecycleDispatcher.register(mConfigurationChangedObserver);
        mIncognitoRestoreAppLaunchDrawBlocker =
                incognitoRestoreAppLaunchDrawBlockerFactory.create(
                        intentSupplier,
                        shouldIgnoreIntentSupplier,
                        activityLifecycleDispatcher,
                        this::onIncognitoRestoreUnblockConditionsFired);

        mStartTime = uptimeMillis();
    }

    /** Unregister lifecycle observers. */
    public void destroy() {
        // This class is per-Activity, but the OnPreDrawListeners that ViewDrawBlocker adds for it
        // live on the window's ViewTreeObserver. When the Activity is recreated and its window is
        // preserved for the next instance, a listener whose flag is still set outlives this
        // instance and keeps cancelling the window's draws. Remove the listeners, and clear the
        // flags so that a listener that could not be removed stops blocking.
        for (Runnable remover : mDrawBlockRemovers) remover.run();
        mDrawBlockRemovers.clear();
        mBlockDrawForRecreation = false;
        mBlockDrawForPendingRecreation = false;
        mBlockDrawForInitialTab = false;
        mBlockDrawForIncognitoRestore = false;
        mBlockDrawForTabLayout = false;
        ThreadUtils.getUiThreadHandler().removeCallbacks(mRecreationTimeoutRunnable);
        ThreadUtils.getUiThreadHandler().removeCallbacks(mPendingRecreationTimeoutRunnable);
        mActivityLifecycleDispatcher.unregister(mInflationObserver);
        mActivityLifecycleDispatcher.unregister(mConfigurationChangedObserver);
        mActivityLifecycleDispatcher.unregister(mStartStopWithNativeObserver);
        mIncognitoRestoreAppLaunchDrawBlocker.destroy();
    }

    /** Should be called when the initial tab is available. */
    public void onActiveTabAvailable() {
        mBlockDrawForInitialTab = false;
        RecordHistogram.recordTimesHistogram(
                "Android.AppLaunchDrawBlocker.ActiveTabAvailable", uptimeMillis() - mStartTime);
    }

    /** Should be called when the initial tab is ready during activity recreation. */
    public void onActiveTabAvailableForRecreation() {
        mBlockDrawForRecreation = false;
        ThreadUtils.getUiThreadHandler().removeCallbacks(mRecreationTimeoutRunnable);
    }

    /**
     * A method that is passed as a {@link Runnable} to {@link
     * IncognitoRestoreAppLaunchDrawBlocker}.
     *
     * <p>This gets fired when all the conditions needed to unblock the draw from the Incognito
     * restore are fired.
     */
    @VisibleForTesting
    public void onIncognitoRestoreUnblockConditionsFired() {
        mBlockDrawForIncognitoRestore = false;
    }

    /** Should be called when the tab layout UI (horizontal strip or vertical rail) is ready. */
    public void onTabLayoutAvailable() {
        if (mBlockDrawForTabLayout) {
            RecordHistogram.recordTimesHistogram(
                    "Android.VerticalTabs.TabLayoutAvailable", uptimeMillis() - mStartTime);
            mBlockDrawForTabLayout = false;
        }
    }

    private void writeSearchEngineHadLogoPref() {
        Profile profile = mProfileSupplier.get();
        if (profile == null) return;
        boolean searchEngineHasLogo =
                TemplateUrlServiceFactory.getForProfile(profile.getOriginalProfile())
                        .doesDefaultSearchEngineHaveLogo();
        ChromeSharedPreferences.getInstance()
                .writeBoolean(
                        ChromePreferenceKeys.APP_LAUNCH_SEARCH_ENGINE_HAD_LOGO,
                        searchEngineHasLogo);
    }

    /**
     * Conditionally blocks the draw independently from the other clients for the Incognito restore
     * use-case.
     */
    private void maybeBlockDrawForIncognitoRestore() {
        if (!mIncognitoRestoreAppLaunchDrawBlocker.shouldBlockDraw()) return;
        mBlockDrawForIncognitoRestore = true;
        mDrawBlockRemovers.add(
                ViewDrawBlocker.blockViewDrawUntilReady(
                        mViewSupplier.get(), () -> !mBlockDrawForIncognitoRestore));
    }

    /** Conditionally blocks the draw during Activity recreation. */
    private void maybeBlockDrawForRecreation() {
        if (!mIsFromRecreationSupplier.get()) return;
        mBlockDrawForRecreation = true;
        mDrawBlockRemovers.add(
                ViewDrawBlocker.blockViewDrawUntilReady(
                        mViewSupplier.get(), () -> !mBlockDrawForRecreation));
        ThreadUtils.getUiThreadHandler()
                .postDelayed(mRecreationTimeoutRunnable, RECREATION_DRAW_BLOCK_TIMEOUT_MS);
    }

    /**
     * Blocks the draw if this Activity called recreate() and is waiting to be destroyed. Uses its
     * own flag so that {@link #onActiveTabAvailableForRecreation()} can't lift it before destroy().
     */
    private void maybeBlockDrawForPendingRecreation() {
        if (mBlockDrawForPendingRecreation || !mWillBeRecreatedSupplier.get()) return;
        mBlockDrawForPendingRecreation = true;
        mDrawBlockRemovers.add(
                ViewDrawBlocker.blockViewDrawUntilReady(
                        mViewSupplier.get(), () -> !mBlockDrawForPendingRecreation));
        ThreadUtils.getUiThreadHandler()
                .postDelayed(mPendingRecreationTimeoutRunnable, RECREATION_DRAW_BLOCK_TIMEOUT_MS);
    }

    /** Conditionally blocks the draw until the tab layout UI is ready on cold start. */
    private void maybeBlockDrawForTabLayout() {
        if (!mShouldBlockDrawForTabLayoutSupplier.get()) return;
        mBlockDrawForTabLayout = true;
        View view = mViewSupplier.get();
        mDrawBlockRemovers.add(
                ViewDrawBlocker.blockViewDrawUntilReady(view, () -> !mBlockDrawForTabLayout));
    }

    /** Only block the draw if we believe the initial tab will be the NTP. */
    private void maybeBlockDrawForInitialTab() {
        @ActiveTabState int tabState = TabPersistentStoreImpl.readLastKnownActiveTabStatePref();
        boolean singleUrlBarMode = NewTabPage.isInSingleUrlBarMode(mIsTabletSupplier.get());

        String url = IntentHandler.getUrlFromIntent(mIntentSupplier.get());
        boolean hasValidIntentUrl = !mShouldIgnoreIntentSupplier.get() && !TextUtils.isEmpty(url);
        boolean isNtpUrl = UrlUtilities.isCanonicalizedNtpUrl(url);

        View view = mViewSupplier.get();
        boolean shouldBlockWithoutIntent =
                shouldBlockDrawForNtpOnColdStartWithoutIntent(
                        tabState,
                        HomepageManager.getForContext(view != null ? view.getContext() : null)
                                .isHomepageNonNtp(),
                        singleUrlBarMode);

        if (shouldBlockDrawForNtpOnColdStartWithIntent(
                hasValidIntentUrl,
                isNtpUrl,
                IncognitoTabLauncher.didCreateIntent(mIntentSupplier.get()),
                shouldBlockWithoutIntent)) {
            mBlockDrawForInitialTab = true;
            mDrawBlockRemovers.add(
                    ViewDrawBlocker.blockViewDrawUntilReady(
                            mViewSupplier.get(), () -> !mBlockDrawForInitialTab));
        }
    }

    /**
     * @param lastKnownActiveTabState Last known {@link @ActiveTabState}.
     * @param homepageNonNtp Whether the homepage is Non-Ntp.
     * @param singleUrlBarMode Whether in single UrlBar mode, i.e. the url bar is shown in-line in
     *        the NTP.
     * @return Whether the View draw should be blocked because the NTP will be shown on cold start.
     */
    private boolean shouldBlockDrawForNtpOnColdStartWithoutIntent(
            @ActiveTabState int lastKnownActiveTabState,
            boolean homepageNonNtp,
            boolean singleUrlBarMode) {
        boolean willShowNtp =
                lastKnownActiveTabState == ActiveTabState.NTP
                        || (lastKnownActiveTabState == ActiveTabState.EMPTY && !homepageNonNtp);
        return willShowNtp && singleUrlBarMode;
    }

    /**
     * @param hasValidIntentUrl Whether there is an intent that isn't ignored with a non-empty Url.
     * @param isNtpUrl Whether the intent has NTP Url.
     * @param shouldLaunchIncognitoTab Whether the intent is launching an incognito tab.
     * @param shouldBlockDrawForNtpOnColdStartWithoutIntent Result of
     *        {@link #shouldBlockDrawForNtpOnColdStartWithoutIntent}.
     * @return Whether the View draw should be blocked because the NTP will be shown on cold start.
     */
    private boolean shouldBlockDrawForNtpOnColdStartWithIntent(
            boolean hasValidIntentUrl,
            boolean isNtpUrl,
            boolean shouldLaunchIncognitoTab,
            boolean shouldBlockDrawForNtpOnColdStartWithoutIntent) {
        if (hasValidIntentUrl && isNtpUrl) {
            return !shouldLaunchIncognitoTab;
        } else if (hasValidIntentUrl && !isNtpUrl) {
            return false;
        } else {
            return shouldBlockDrawForNtpOnColdStartWithoutIntent;
        }
    }
}
