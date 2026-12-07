// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.segmentation_platform;

import android.os.Handler;
import android.os.Looper;
import android.util.Pair;

import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.reader_mode.ReaderModeActionRateLimiter;
import org.chromium.chrome.browser.reader_mode.ReaderModeManager;
import org.chromium.chrome.browser.reader_mode.ReaderModeManager.DistillationStatus;
import org.chromium.chrome.browser.reader_mode.ReaderModeMetrics;
import org.chromium.chrome.browser.reader_mode.ReaderModeTabUtils;
import org.chromium.chrome.browser.reader_mode.TabDistillabilityProvider;
import org.chromium.chrome.browser.reader_mode.TabDistillabilityProvider.DistillabilityObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.url.GURL;

import java.util.Objects;

/** Provides reader mode signal for showing contextual page action for a given tab. */
@NullMarked
public class ReaderModeActionProvider implements ContextualPageActionController.ActionProvider {
    // DistillabilityObserver which automatically un/registers itself as an observer when there is a
    // result.
    private class OneshotDistillabilityObserver implements TabObserver, DistillabilityObserver {
        private final Tab mTab;
        private final TabDistillabilityProvider mDistillabilityProvider;
        private final SignalAccumulator mSignalAccumulator;

        private boolean mIsDestroyed;

        OneshotDistillabilityObserver(
                Tab tab,
                TabDistillabilityProvider distillabilityProvider,
                SignalAccumulator signalAccumulator) {
            mTab = tab;
            mDistillabilityProvider = distillabilityProvider;
            mSignalAccumulator = signalAccumulator;

            mTab.addObserver(this);
            if (!isTabPossiblyDistillable(mTab)) {
                onIsPageDistillableResult(
                        mTab,
                        /* isDistillable= */ false,
                        /* isLast= */ true,
                        /* isMobileOptimized= */ false);
            } else {
                useDistillabilityProvider();
            }
        }

        /** Uses the DistillabilityProvider to determine distillability. */
        private void useDistillabilityProvider() {
            // If distillability is already determined, then call the obs method directly. Otherwise
            // register the observer and wait.
            if (mDistillabilityProvider.isDistillabilityDetermined()) {
                PostTask.postTask(
                        TaskTraits.UI_DEFAULT,
                        () ->
                                onIsPageDistillableResult(
                                        mTab,
                                        mDistillabilityProvider.isDistillable(),
                                        /* isLast= */ true,
                                        mDistillabilityProvider.isMobileOptimized()));
            } else {
                mDistillabilityProvider.addObserver(this);
            }
        }

        public void destroy() {
            if (mIsDestroyed) return;
            mIsDestroyed = true;
            mTab.removeObserver(this);
            // No-op when this isn't already added as an observer.
            mDistillabilityProvider.removeObserver(this);
        }

        // TabObserver implementation.

        @Override
        public void onHidden(Tab tab, @TabHidingType int type) {
            destroy();
        }

        @Override
        public void onDestroyed(Tab tab) {
            destroy();
        }

        // DistillabilityObserver implementation.

        @Override
        public void onIsPageDistillableResult(
                Tab tab, boolean isDistillable, boolean isLast, boolean isMobileOptimized) {
            if (!Objects.equals(tab.getUrl(), ReaderModeActionProvider.this.mLastSeenUrl)) {
                return;
            }

            Pair<Boolean, Integer> result =
                    ReaderModeManager.computeDistillationStatus(
                            tab, isDistillable, isMobileOptimized, /* isLast= */ true);
            if (result.first) {
                notifyActionAvailable(
                        tab, result.second == DistillationStatus.POSSIBLE, mSignalAccumulator);
                destroy();
            }
        }

        private boolean hasTimedOut() {
            return mSignalAccumulator.hasTimedOut();
        }
    }

    private @Nullable OneshotDistillabilityObserver mDistillabilityObserver;
    private @Nullable GURL mLastSeenUrl;
    private int mLastTabId = Tab.INVALID_TAB_ID;
    // Whether the rate limiter suppressed the action for the current page. Lets onActionShown()
    // still notify ReaderModeManager, as the accumulator timeout used to, so the Custom Tab
    // message fallback can show.
    private boolean mSuppressedForCurrentPage;
    private final OneshotSupplier<Boolean> mButtonVisibilitySupplier;

    public ReaderModeActionProvider(OneshotSupplier<Boolean> buttonVisibilitySupplier) {
        mButtonVisibilitySupplier = buttonVisibilitySupplier;
    }

    // ContextualPageActionController.ActionProvider implementation.
    @Override
    public void getAction(Tab tab, SignalAccumulator signalAccumulator) {
        if (mDistillabilityObserver != null) {
            mDistillabilityObserver.destroy();
        }
        mSuppressedForCurrentPage = false;

        if (tab == null) return;

        boolean isSameTab = tab.getId() == mLastTabId;
        mLastTabId = tab.getId();

        // If we're on a reading mode page, always show the button to give users a way to exit
        // outside of a "back" navigation.
        if (WebDistillerUrlUtils.isDistilledPage(tab.getUrl())) {
            mLastSeenUrl = tab.getUrl();
            signalAccumulator.setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
            return;
        }

        boolean isExitingReaderMode =
                isSameTab && ReaderModeTabUtils.isExitingReaderMode(mLastSeenUrl, tab.getUrl());
        mLastSeenUrl = tab.getUrl();

        if (isExitingReaderMode) {
            signalAccumulator.setSignal(AdaptiveToolbarButtonVariant.READER_MODE, false);
            return;
        }

        final TabDistillabilityProvider tabDistillabilityProvider =
                TabDistillabilityProvider.get(tab);
        if (tabDistillabilityProvider == null) return;

        // Distillability score isn't available yet. Start observing the provider.
        mDistillabilityObserver =
                new OneshotDistillabilityObserver(
                        tab, tabDistillabilityProvider, signalAccumulator);
    }

    @Override
    public void onActionShown(@Nullable Tab tab, @AdaptiveToolbarButtonVariant int action) {
        if (tab == null) return;

        // Rule out the other action chosen from all the collected signals, but should still handle
        // timed-out or suppressed ones to give a chance to Message UI that could have been held
        // off until now (only for MTB-CCT).
        boolean isReaderMode = action == AdaptiveToolbarButtonVariant.READER_MODE;
        if (!(isReaderMode || hasSignalTimedOut() || mSuppressedForCurrentPage)) {
            return;
        }

        // When on a distilled page, don't count the action as shown and return immediately.
        if (WebDistillerUrlUtils.isDistilledPage(tab.getUrl())) {
            return;
        }

        if (isReaderMode) {
            ReaderModeMetrics.recordReaderModeContextualPageActionEvent(
                    ReaderModeMetrics.ReaderModeContextualPageActionEvent.SHOWN);
            // Always notify the rate limiter that the action was shown to ensure the rate limiting
            // logic is applied.
            boolean isA11yOptedIn =
                    ReaderModeTabUtils.isReaderModeAccessibilitySettingEnabled(tab.getProfile());
            ReaderModeActionRateLimiter.getInstance(tab.getProfile()).onActionShown(isA11yOptedIn);
        }

        new Handler(Looper.getMainLooper())
                .postDelayed(
                        () -> {
                            if (tab.isDestroyed()) {
                                RecordUserAction.record("CustomTabs.ReaderMode.TabDestroyed");
                                return;
                            }

                            ReaderModeManager readerModeManager =
                                    tab.getUserDataHost()
                                            .getUserData(ReaderModeManager.USER_DATA_KEY);
                            if (readerModeManager != null) {
                                readerModeManager.onContextualPageActionShown(
                                        mButtonVisibilitySupplier, isReaderMode);
                            }
                        },
                        /* delayMillis= */ 500);
    }

    private boolean hasSignalTimedOut() {
        return mDistillabilityObserver != null && mDistillabilityObserver.hasTimedOut();
    }

    @Override
    public void destroy() {
        if (mDistillabilityObserver != null) {
            mDistillabilityObserver.destroy();
        }
    }

    private void notifyActionAvailable(
            Tab tab, boolean isDistillable, SignalAccumulator signalAccumulator) {
        ReaderModeMetrics.recordReaderModeContextualPageActionEvent(
                isDistillable
                        ? ReaderModeMetrics.ReaderModeContextualPageActionEvent.ELIGIBLE
                        : ReaderModeMetrics.ReaderModeContextualPageActionEvent.NOT_ELIGIBLE);
        boolean shouldShowAction = isDistillable;
        if (isDistillable) {
            boolean isA11yOptedIn =
                    ReaderModeTabUtils.isReaderModeAccessibilitySettingEnabled(tab.getProfile());
            if (ReaderModeActionRateLimiter.getInstance(tab.getProfile())
                    .isActionSuppressed(isA11yOptedIn)) {
                ReaderModeMetrics.recordReaderModeContextualPageActionEvent(
                        ReaderModeMetrics.ReaderModeContextualPageActionEvent.SUPPRESSED);
                shouldShowAction = false;
                mSuppressedForCurrentPage = true;
            }
        }
        signalAccumulator.setSignal(AdaptiveToolbarButtonVariant.READER_MODE, shouldShowAction);

        long latency = System.currentTimeMillis() - signalAccumulator.getSignalStartTimeMs();
        boolean signalAvailable = !signalAccumulator.hasTimedOut();
        ReaderModeMetrics.recordAnyPageSignalWithinTimeout(signalAvailable);
        ReaderModeMetrics.recordTimeToProvideResultToAccumulator(latency);

        // Record if the signal counted when a page was distillable.
        if (isDistillable) {
            ReaderModeMetrics.recordDistillablePageSignalWithinTimeout(signalAvailable);
        }
        if (tab.getWebContents() != null) {
            new UkmRecorder(tab.getWebContents(), "DomDistiller.Android.DistillabilityLatency")
                    .addMetric("Latency", (int) latency)
                    .record();
        }
    }

    private boolean isTabPossiblyDistillable(@Nullable Tab tab) {
        return tab != null && !tab.getUrl().getSpec().startsWith(UrlConstants.CHROME_SCHEME);
    }
}
