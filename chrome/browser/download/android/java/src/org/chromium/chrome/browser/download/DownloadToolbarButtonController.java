// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import android.os.Handler;
import android.os.Looper;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.MathUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.lifetime.DestroyChecker;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.download.DownloadToolbarButtonMetrics.ButtonState;
import org.chromium.chrome.browser.download.DownloadToolbarButtonState.IconState;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider.IncognitoStateObserver;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemState;

import java.util.concurrent.TimeUnit;

/**
 * Derives the state of the download toolbar button from the items cached by a {@link
 * DownloadStateModel}. Mirrors the desktop download bubble; see {@code DownloadDisplayController}
 * in {@code chrome/browser/download/bubble/} as the behavioural reference.
 *
 * <p>The button is shown while any trackable item is active (in progress, pending or paused, and
 * not dangerous; see {@link DownloadStateModel#isActive}). Once the last active item completes or
 * is interrupted it stays visible for {@link #AUTO_HIDE_DELAY_MS} then hides; cancelled and failed
 * items, which the download UI doesn't list ({@link DownloadStateModel#isListedWhenEnded}), don't
 * keep it. If every tracked item is removed or stops being listed before then, it hides
 * immediately. After a download completes the icon is drawn in the active colour for {@link
 * #ACTIVE_AFTER_COMPLETE_MS}, or until the user acts on the button via {@link #markActioned()}.
 *
 * <p>Items are tracked regardless of profile, but the published state only reflects those the
 * window may surface ({@link DownloadStateModel#isVisibleInWindow}), so e.g. an incognito download
 * is not shown while regular tabs are.
 */
@NullMarked
public class DownloadToolbarButtonController implements DownloadStateModel.Observer, Destroyable {
    /**
     * How long the button stays visible after the last active download ends. Mirrors desktop's
     * {@code kToolbarIconVisibilityTimeInterval}.
     */
    @VisibleForTesting static final long AUTO_HIDE_DELAY_MS = TimeUnit.MINUTES.toMillis(60);

    /**
     * How long the icon stays in the active colour after a download completes, unless the user acts
     * on the button first. Mirrors desktop's {@code kToolbarIconActiveTimeInterval}.
     */
    @VisibleForTesting static final long ACTIVE_AFTER_COMPLETE_MS = TimeUnit.MINUTES.toMillis(1);

    private final DownloadStateModel mModel;
    private final IncognitoStateProvider mIncognitoStateProvider;
    private final IncognitoStateObserver mIncognitoStateObserver = this::onIncognitoStateChanged;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final SettableNonNullObservableSupplier<DownloadToolbarButtonState> mStateSupplier =
            ObservableSuppliers.createNonNull(DownloadToolbarButtonState.HIDDEN);

    private final Runnable mAutoHideRunnable = this::onAutoHideTimeout;

    /** Epoch ms when {@link #mAutoHideRunnable} is scheduled to fire, or {@code 0} if none. */
    private long mScheduledAutoHideDeadlineMs;

    private final Runnable mInactiveRunnable = this::onInactiveTimeout;

    /** Epoch ms when {@link #mInactiveRunnable} is scheduled to fire, or {@code 0} if none. */
    private long mScheduledInactiveDeadlineMs;

    private final DestroyChecker mDestroyChecker = new DestroyChecker();

    /** Whether the window is showing incognito tabs, per {@link #mIncognitoStateProvider}. */
    private boolean mIsIncognitoSelected;

    /**
     * Whether {@link DownloadToolbarButtonMetrics#recordShown()} has fired for the current show
     * cycle; reset when the button hides (other than on a tab-mode switch) or when no active or
     * lingering ended items remain.
     */
    private boolean mHasRecordedShown;

    /**
     * When hidden on a tab-mode switch while only lingering items remain in the other mode, their
     * latest end timestamp so an expired linger doesn't suppress the next show cycle, or {@code 0}.
     */
    private long mHiddenShownCycleLastEndedMs;

    /**
     * Creates a controller deriving the button state from {@code model}.
     *
     * @param model The model to observe for download state changes. Must outlive this controller.
     * @param incognitoStateProvider Tells whether the window is showing incognito tabs, which
     *     decides which items the published state reflects. Must outlive this controller.
     */
    public DownloadToolbarButtonController(
            DownloadStateModel model, IncognitoStateProvider incognitoStateProvider) {
        mModel = model;
        mIncognitoStateProvider = incognitoStateProvider;
        // Triggers synchronously, so the state published below already reflects the window.
        mIncognitoStateProvider.addIncognitoStateObserverAndTrigger(mIncognitoStateObserver);
        mModel.addObserver(this);
        // The shared model may already hold active or lingering items (e.g. from another window
        // or before Activity recreation).
        publishState();
    }

    /** Returns a supplier of the state the download toolbar button should currently display. */
    public NonNullObservableSupplier<DownloadToolbarButtonState> getStateSupplier() {
        return mStateSupplier;
    }

    /** Records that the user clicked the toolbar button in its current state. */
    public void recordButtonClicked() {
        if (mDestroyChecker.isDestroyed()) {
            return;
        }
        DownloadToolbarButtonState state = mStateSupplier.get();
        if (!state.shouldShow) {
            return;
        }
        @ButtonState int buttonState;
        if (state.iconState == IconState.PROGRESS) {
            buttonState = ButtonState.IN_PROGRESS;
        } else if (state.isActive) {
            buttonState = ButtonState.COMPLETE_ACTIVE;
        } else {
            buttonState = ButtonState.COMPLETE_INACTIVE;
        }
        DownloadToolbarButtonMetrics.recordClicked(buttonState);
    }

    /**
     * Records that the user has acted on the button (e.g. opened the downloads UI from it), which
     * ends the active colour window of any recent completion visible in this window.
     */
    public void markActioned() {
        if (mDestroyChecker.isDestroyed()) {
            return;
        }
        mModel.markCompletionsActioned(mIsIncognitoSelected);
        // Reconcile even if markCompletionsActioned() was a no-op (e.g. an ended item aged past
        // the 24h cutoff before the timers fired); publishState() deduplicates unchanged states.
        publishState();
    }

    /**
     * Stops observing the model, cancels any pending timers and resets the supplier to {@link
     * DownloadToolbarButtonState#HIDDEN} so observers that outlive this controller do not keep a
     * stale state.
     */
    @Override
    public void destroy() {
        mDestroyChecker.destroy();
        cancelAutoHide();
        cancelInactive();
        mModel.removeObserver(this);
        mIncognitoStateProvider.removeObserver(mIncognitoStateObserver);
        // Reset rather than destroy the supplier: destroying would null the value of a non-null
        // supplier, which is unsafe for any observer that reads it after this point.
        publishState();
    }

    // DownloadStateModel.Observer implementation:

    @Override
    public void onItemChanged(OfflineItem item, @Nullable OfflineItem previous) {
        publishState();
    }

    @Override
    public void onItemRemoved(ContentId id, @Nullable OfflineItem previous) {
        publishState();
    }

    @Override
    public void onSnapshotLoaded() {
        publishState();
    }

    @Override
    public void onCompletionsActioned() {
        publishState();
    }

    /**
     * Republishes for the window's new tab mode. Timers and tracking follow the items' own
     * timestamps in the model.
     */
    private void onIncognitoStateChanged(boolean isIncognitoSelected) {
        if (mIsIncognitoSelected == isIncognitoSelected) return;
        mIsIncognitoSelected = isIncognitoSelected;
        publishState(/* isTabModeSwitch= */ true);
    }

    private void scheduleAutoHide(long lastEndedTimeMs, long nowMs) {
        long deadlineMs = lastEndedTimeMs + AUTO_HIDE_DELAY_MS;
        if (mScheduledAutoHideDeadlineMs == deadlineMs) {
            return;
        }
        cancelAutoHide();
        mScheduledAutoHideDeadlineMs = deadlineMs;
        mHandler.postDelayed(
                mAutoHideRunnable, remainingDurationMs(lastEndedTimeMs, AUTO_HIDE_DELAY_MS, nowMs));
    }

    private void cancelAutoHide() {
        mScheduledAutoHideDeadlineMs = 0;
        mHandler.removeCallbacks(mAutoHideRunnable);
    }

    private void scheduleInactive(long lastCompletionTimeMs, long nowMs) {
        long deadlineMs = lastCompletionTimeMs + ACTIVE_AFTER_COMPLETE_MS;
        if (mScheduledInactiveDeadlineMs == deadlineMs) {
            return;
        }
        cancelInactive();
        mScheduledInactiveDeadlineMs = deadlineMs;
        mHandler.postDelayed(
                mInactiveRunnable,
                remainingDurationMs(lastCompletionTimeMs, ACTIVE_AFTER_COMPLETE_MS, nowMs));
    }

    private void cancelInactive() {
        mScheduledInactiveDeadlineMs = 0;
        mHandler.removeCallbacks(mInactiveRunnable);
    }

    private void onInactiveTimeout() {
        if (mDestroyChecker.isDestroyed()) {
            return;
        }
        mScheduledInactiveDeadlineMs = 0;
        publishState();
    }

    private void onAutoHideTimeout() {
        if (mDestroyChecker.isDestroyed()) {
            return;
        }
        mScheduledAutoHideDeadlineMs = 0;
        publishState();
    }

    private void publishState() {
        publishState(/* isTabModeSwitch= */ false);
    }

    /**
     * Recomputes the button state, notifies observers if it changed and keeps the auto-hide and
     * inactive timers in step with the model's timestamps: auto-hide runs for the remaining {@link
     * #AUTO_HIDE_DELAY_MS} after the latest visible ended item (as desktop's {@code
     * kToolbarIconVisibilityTimeInterval}), and inactive runs for the remaining {@link
     * #ACTIVE_AFTER_COMPLETE_MS} after the latest unactioned completion.
     *
     * @param isTabModeSwitch Whether this publish is due to switching between regular and incognito
     *     tabs; a hide caused by that switch does not end the Shown metric cycle.
     */
    private void publishState(boolean isTabModeSwitch) {
        long nowMs = TimeUtils.currentTimeMillis();
        // The model may outlive this controller, so a destroyed controller publishes HIDDEN
        // rather than deriving a state from the model's items.
        DownloadToolbarButtonState state =
                mDestroyChecker.isDestroyed()
                        ? DownloadToolbarButtonState.HIDDEN
                        : computeState(nowMs);
        boolean wasShowing = mStateSupplier.get().shouldShow;
        // Check hidden-cycle expiry before any branch can overwrite mHiddenShownCycleLastEndedMs
        // (e.g. a background incognito download arriving while on regular tabs).
        if (mHiddenShownCycleLastEndedMs > 0
                && remainingDurationMs(mHiddenShownCycleLastEndedMs, AUTO_HIDE_DELAY_MS, nowMs)
                        == 0) {
            mHasRecordedShown = false;
            mHiddenShownCycleLastEndedMs = 0;
        }
        if (state.shouldShow) {
            mHiddenShownCycleLastEndedMs = 0;
            if (!mHasRecordedShown) {
                mHasRecordedShown = true;
                DownloadToolbarButtonMetrics.recordShown();
            }
        } else if (wasShowing && !isTabModeSwitch) {
            // A real hide ends the cycle.
            mHasRecordedShown = false;
            mHiddenShownCycleLastEndedMs = 0;
        } else if (mHasRecordedShown) {
            // Updates while already hidden (e.g. progress ticks after switching away from
            // incognito) end the cycle once no active or lingering items remain for either mode.
            if (hasAnyActiveItemThisWindowCanShow()) {
                mHiddenShownCycleLastEndedMs = 0;
            } else {
                long lastEndedMs = mModel.getLastEndedTimeMs(/* isIncognitoSelected= */ true);
                if (remainingDurationMs(lastEndedMs, AUTO_HIDE_DELAY_MS, nowMs) > 0) {
                    mHiddenShownCycleLastEndedMs = lastEndedMs;
                } else {
                    mHasRecordedShown = false;
                    mHiddenShownCycleLastEndedMs = 0;
                }
            }
        }
        boolean lingering = state.shouldShow && state.iconState == IconState.COMPLETE;
        if (!lingering) {
            cancelAutoHide();
            cancelInactive();
        } else {
            scheduleAutoHide(mModel.getLastEndedTimeMs(mIsIncognitoSelected), nowMs);
            long lastUnactionedMs = mModel.getLastUnactionedCompletionTimeMs(mIsIncognitoSelected);
            if (remainingDurationMs(lastUnactionedMs, ACTIVE_AFTER_COMPLETE_MS, nowMs) > 0) {
                scheduleInactive(lastUnactionedMs, nowMs);
            } else {
                cancelInactive();
            }
        }
        // Notify observers last so re-entrant calls (e.g. markActioned() or destroy()) see final
        // metrics and timers and cannot have their timer updates clobbered.
        if (!state.equals(mStateSupplier.get())) {
            mStateSupplier.set(state);
        }
    }

    private boolean hasAnyActiveItemThisWindowCanShow() {
        for (OfflineItem item : mModel.getActiveItems()) {
            if (DownloadStateModel.isVisibleInWindow(item, /* isIncognitoSelected= */ true)) {
                return true;
            }
        }
        return false;
    }

    /**
     * Derives the button state purely from the model's active items and ended/unactioned
     * timestamps, so it can be recomputed after any change without tracking what changed. Only
     * items the window may surface count. Mirrors {@code
     * DownloadDisplayController::UpdateToolbarButtonState} on desktop.
     *
     * <ul>
     *   <li>Nothing active and nothing lingering: {@link DownloadToolbarButtonState#HIDDEN}.
     *   <li>Nothing active but an item ended within {@link #AUTO_HIDE_DELAY_MS}: the button lingers
     *       showing the complete icon, active only while a recent completion is unactioned.
     *   <li>Anything active: the progress icon, active unless every item is paused, with the count
     *       and aggregate progress of the active items.
     * </ul>
     */
    private DownloadToolbarButtonState computeState(long nowMs) {
        // Aggregate progress as DownloadBubbleUpdateService::CacheManager::GetProgressInfo does:
        // items whose total size is unknown make the overall progress uncertain and are excluded
        // from the percentage.
        int downloadCount = 0;
        int pausedCount = 0;
        long receivedBytes = 0;
        long totalBytes = 0;
        boolean progressCertain = true;
        for (OfflineItem item : mModel.getActiveItems()) {
            if (!DownloadStateModel.isVisibleInWindow(item, mIsIncognitoSelected)) continue;
            downloadCount++;
            if (item.state == OfflineItemState.PAUSED) {
                pausedCount++;
            }
            if (item.totalSizeBytes <= 0) {
                progressCertain = false;
                continue;
            }
            receivedBytes += item.receivedBytes;
            totalBytes += item.totalSizeBytes;
        }
        if (downloadCount > 0) {
            int progressPercent = 0;
            if (totalBytes > 0) {
                progressPercent = (int) MathUtils.clamp(receivedBytes * 100 / totalBytes, 0, 100);
            }
            return new DownloadToolbarButtonState(
                    /* shouldShow= */ true,
                    IconState.PROGRESS,
                    // Only when every active item is paused does the icon go inactive, as on
                    // desktop.
                    /* isActive= */ pausedCount < downloadCount,
                    downloadCount,
                    progressPercent,
                    progressCertain);
        }

        // Nothing active: linger if anything the window may surface ended within the window.
        long lastEndedMs = mModel.getLastEndedTimeMs(mIsIncognitoSelected);
        if (remainingDurationMs(lastEndedMs, AUTO_HIDE_DELAY_MS, nowMs) <= 0) {
            return DownloadToolbarButtonState.HIDDEN;
        }
        long lastUnactionedMs = mModel.getLastUnactionedCompletionTimeMs(mIsIncognitoSelected);
        boolean isActive =
                remainingDurationMs(lastUnactionedMs, ACTIVE_AFTER_COMPLETE_MS, nowMs) > 0;
        return new DownloadToolbarButtonState(
                /* shouldShow= */ true,
                IconState.COMPLETE,
                isActive,
                /* downloadCount= */ 0,
                /* progressPercent= */ 0,
                /* progressCertain= */ true);
    }

    /**
     * Returns the remaining duration in {@code [0, durationMs]} at {@code nowMs} for an interval
     * starting at {@code startTimeMs}, or {@code 0} if absent or elapsed. A start time in the
     * future (e.g. clock moved back) counts as just started.
     */
    private static long remainingDurationMs(long startTimeMs, long durationMs, long nowMs) {
        if (startTimeMs <= 0) {
            return 0;
        }
        long elapsedMs = MathUtils.clamp(nowMs - startTimeMs, 0, durationMs);
        return durationMs - elapsedMs;
    }
}
