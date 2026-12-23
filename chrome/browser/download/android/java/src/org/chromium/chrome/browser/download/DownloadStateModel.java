// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.CallbackController;
import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.download.items.OfflineContentAggregatorFactory;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.components.browser_ui.util.DownloadUtils;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.OfflineContentProvider;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemState;
import org.chromium.components.offline_items_collection.UpdateDelta;

import java.util.ArrayList;
import java.util.Collection;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.TimeUnit;

/**
 * Observes an {@link OfflineContentProvider} once and caches the download items that the download
 * toolbar UI cares about, so several consumers can share one observer and one item cache, and
 * forwards download actions (pause, resume, cancel) back to the provider. The Android analogue of
 * desktop's {@code DownloadBubbleUpdateService}.
 *
 * <p>Only trackable items are reported: transient items (e.g. Background Fetch jobs, which only
 * surface as notifications) and suggested items (e.g. prefetched content) are ignored, as in {@code
 * DownloadMessageUiControllerImpl}. Items from all profiles are tracked.
 *
 * <p>Two sets of items are kept: the active ones, which drive the toolbar button and are reported
 * to observers, and the listed ended ones ({@link #isListedWhenEnded}), including those that ended
 * before the model was created, along with their end timestamps and unactioned completion state,
 * which back the tray's recent list ({@link #getRecentEndedItems}) and the toolbar button's
 * post-completion lingering window ({@link #getLastEndedTimeMs}).
 */
@NullMarked
public class DownloadStateModel implements OfflineContentProvider.Observer, Destroyable {
    /**
     * Ended items (and their linger state) are kept for this long after the download started,
     * matching desktop's {@code kShowItemInBubbleDuration} and {@code GetItemStartTime()} in {@code
     * DownloadBubbleUpdateService}.
     */
    @VisibleForTesting static final long RECENT_WINDOW_MS = TimeUnit.HOURS.toMillis(24);

    /**
     * The most items {@link #getRecentEndedItems} returns, and the most rows the tray lists in
     * total. Mirrors the desktop download bubble's {@code kDefaultMaxNumItemsToShow}.
     */
    public static final int MAX_RECENT_ITEMS = 30;

    private static @Nullable DownloadStateModel sInstance;

    /** Notified synchronously after the cache has been updated. */
    public interface Observer {
        /**
         * A trackable item was added or updated. Items already active when the initial {@link
         * OfflineContentProvider#getAllItems} snapshot arrives are reported here too, with a null
         * {@code previous}; observers added afterwards should read {@link
         * DownloadStateModel#getActiveItems()}. Items that had already ended in the snapshot are
         * not reported here (see {@link #onSnapshotLoaded()}).
         *
         * @param item The latest data for the item.
         * @param previous The item's cached active data before this change, or null if it was not
         *     active.
         */
        default void onItemChanged(OfflineItem item, @Nullable OfflineItem previous) {}

        /**
         * An item was removed.
         *
         * @param id The id of the removed item.
         * @param previous The item's cached data before removal, or null if it was not cached.
         */
        default void onItemRemoved(ContentId id, @Nullable OfflineItem previous) {}

        /**
         * Called once the initial {@link OfflineContentProvider#getAllItems} snapshot has been
         * processed.
         */
        default void onSnapshotLoaded() {}

        /** Called when one or more unactioned completions are marked actioned. */
        default void onCompletionsActioned() {}
    }

    private final OfflineContentProvider mProvider;
    private final ObserverList<Observer> mObservers = new ObserverList<>();

    /** Active items keyed by id, holding the latest data for each. */
    private final Map<ContentId, OfflineItem> mActiveItems = new HashMap<>();

    private final Collection<OfflineItem> mActiveItemsView =
            Collections.unmodifiableCollection(mActiveItems.values());

    /**
     * Listed ended items keyed by id, holding the latest data for each, whether they ended during
     * this session or had already ended in the initial snapshot.
     */
    private final Map<ContentId, OfflineItem> mEndedItems = new HashMap<>();

    /**
     * End timestamp and window visibility for an ended item tracked for button lingering. Only
     * items passing {@link #isVisibleInWindow(OfflineItem, boolean)} for incognito are recorded, so
     * {@code isOffTheRecord} implies the primary off-the-record profile.
     */
    private static final class LingerEntry {
        final long mEndTimeMs;
        private final boolean mIsOffTheRecord;

        LingerEntry(long endTimeMs, boolean isOffTheRecord) {
            mEndTimeMs = endTimeMs;
            mIsOffTheRecord = isOffTheRecord;
        }

        boolean isVisibleInWindow(boolean isIncognitoSelected) {
            return !mIsOffTheRecord || isIncognitoSelected;
        }
    }

    /**
     * End timestamps (epoch ms) and window visibility for listed ended items that may keep the
     * toolbar button lingering: items observed transitioning active -> ended in this session, plus
     * completed snapshot items with a persisted {@link OfflineItem#completionTimeMs}. Subset of
     * {@link #mEndedItems}, subject to the same {@link #RECENT_WINDOW_MS} start-time cutoff so
     * items past the cutoff do not start or sustain lingering on read.
     */
    private final Map<ContentId, LingerEntry> mLingerEntries = new HashMap<>();

    /**
     * Ids of items observed completing in this session that the user has not yet acted on. Subset
     * of {@link #mLingerEntries}.
     */
    private final Set<ContentId> mUnactionedCompletions = new HashSet<>();

    /**
     * Ids reported by observer callbacks before the initial {@link
     * OfflineContentProvider#getAllItems} snapshot arrives; callbacks are fresher than the snapshot
     * and take precedence. Null once the snapshot has been processed.
     */
    private @Nullable Set<ContentId> mIdsUpdatedBeforeSnapshot = new HashSet<>();

    /** Cancels the pending snapshot request on destroy; also asserts destroy runs once. */
    private final CallbackController mCallbackController = new CallbackController();

    /**
     * Returns the process-wide model backed by {@link OfflineContentAggregatorFactory#get()}, so
     * download state survives Activity recreation and is shared across windows, mirroring desktop's
     * {@code DownloadBubbleUpdateService}. Requires native to be initialized; owned by the process
     * (callers must not call {@link #destroy()} on the shared instance).
     */
    public static DownloadStateModel getInstance() {
        ThreadUtils.assertOnUiThread();
        if (sInstance == null) {
            sInstance = new DownloadStateModel(OfflineContentAggregatorFactory.get());
        }
        return sInstance;
    }

    /**
     * Replaces the shared instance for tests and restores the previous one afterwards. Passing
     * {@code null} forces {@link #getInstance()} to create a fresh model (e.g. over a fake provider
     * from {@link OfflineContentAggregatorFactory#setOfflineContentProviderForTests}), which is
     * destroyed on teardown.
     */
    public static void setInstanceForTesting(@Nullable DownloadStateModel instance) {
        DownloadStateModel oldInstance = sInstance;
        sInstance = instance;
        ResettersForTesting.register(
                () -> {
                    if (sInstance != null && sInstance != oldInstance && sInstance != instance) {
                        sInstance.destroy();
                    }
                    sInstance = oldInstance;
                });
    }

    /**
     * Creates a model tracking download state from {@code provider}.
     *
     * @param provider The provider to observe for download state changes.
     */
    public DownloadStateModel(OfflineContentProvider provider) {
        mProvider = provider;
        mProvider.addObserver(this);
        // Seed from items already in flight (e.g. a download started in another window).
        mProvider.getAllItems(mCallbackController.makeCancelable(this::onAllItemsRetrieved));
    }

    /** Adds an observer of item changes. */
    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    /** Removes an observer added via {@link #addObserver}. */
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    /** Returns a live, read-only view of the active (in progress, pending or paused) items. */
    public Collection<OfflineItem> getActiveItems() {
        return mActiveItemsView;
    }

    /**
     * Returns up to {@link #MAX_RECENT_ITEMS} listed ended items a window may surface, started
     * within the last {@link #RECENT_WINDOW_MS}, most recently started first. The cap applies per
     * window, as desktop's does per profile, so other profiles' downloads can't crowd out the
     * window's own.
     *
     * @param isIncognitoSelected Whether the window is showing incognito tabs; see {@link
     *     #isVisibleInWindow}.
     */
    public List<OfflineItem> getRecentEndedItems(boolean isIncognitoSelected) {
        // Items that have aged past the window are never read again, so drop them here rather than
        // hold them for the rest of the session.
        pruneEndedItems(recentCutoffMs());
        List<OfflineItem> recent = new ArrayList<>(mEndedItems.values());
        // Filtered before capping, so the cap applies per window.
        recent.removeIf(item -> !isVisibleInWindow(item, isIncognitoSelected));
        recent.sort((a, b) -> Long.compare(b.creationTimeMs, a.creationTimeMs));
        if (recent.size() > MAX_RECENT_ITEMS) {
            recent.subList(MAX_RECENT_ITEMS, recent.size()).clear();
        }
        return recent;
    }

    /**
     * Returns the latest end timestamp (epoch ms) among tracked ended items started and ended
     * within {@link #RECENT_WINDOW_MS} that a window may surface, or {@code 0} if none exist.
     * Mirrors desktop's {@code DownloadBubbleDisplayInfo::last_completed_time}.
     */
    public long getLastEndedTimeMs(boolean isIncognitoSelected) {
        return getLatestEndTimeMs(isIncognitoSelected, /* unactionedOnly= */ false);
    }

    /**
     * Returns the latest completion timestamp (epoch ms) among unactioned in-session completions
     * started and ended within {@link #RECENT_WINDOW_MS} that a window may surface, or {@code 0} if
     * none exist.
     */
    public long getLastUnactionedCompletionTimeMs(boolean isIncognitoSelected) {
        return getLatestEndTimeMs(isIncognitoSelected, /* unactionedOnly= */ true);
    }

    /**
     * Returns whether {@code id} is an unactioned in-session completion started and ended within
     * {@link #RECENT_WINDOW_MS}.
     */
    public boolean isCompletionUnactioned(ContentId id) {
        if (!mUnactionedCompletions.contains(id)) {
            return false;
        }
        long cutoffMs = recentCutoffMs();
        OfflineItem item = mEndedItems.get(id);
        LingerEntry entry = mLingerEntries.get(id);
        return item != null
                && item.creationTimeMs >= cutoffMs
                && entry != null
                && entry.mEndTimeMs > cutoffMs;
    }

    /** Marks {@code id} as actioned and notifies observers if it was unactioned. */
    public void markCompletionActioned(ContentId id) {
        pruneEndedItems(recentCutoffMs());
        if (mUnactionedCompletions.remove(id)) {
            notifyCompletionsActioned();
        }
    }

    /**
     * Marks all unactioned completions visible in the given window mode as actioned and notifies
     * observers if any were cleared, so other windows also drop the active button colour.
     */
    public void markAllCompletionsActioned(boolean isIncognitoSelected) {
        pruneEndedItems(recentCutoffMs());
        boolean removed =
                mUnactionedCompletions.removeIf(
                        id -> {
                            LingerEntry entry = mLingerEntries.get(id);
                            return entry == null || entry.isVisibleInWindow(isIncognitoSelected);
                        });
        if (removed) {
            notifyCompletionsActioned();
        }
    }

    private void notifyCompletionsActioned() {
        for (Observer observer : mObservers) {
            observer.onCompletionsActioned();
        }
    }

    private long getLatestEndTimeMs(boolean isIncognitoSelected, boolean unactionedOnly) {
        long cutoffMs = recentCutoffMs();
        pruneEndedItems(cutoffMs);
        // Also prune by end time in case clock skew leaves completionTimeMs < creationTimeMs.
        mLingerEntries
                .entrySet()
                .removeIf(
                        entry -> {
                            if (entry.getValue().mEndTimeMs > cutoffMs) {
                                return false;
                            }
                            mUnactionedCompletions.remove(entry.getKey());
                            return true;
                        });
        long latestMs = 0;
        for (Map.Entry<ContentId, LingerEntry> mapEntry : mLingerEntries.entrySet()) {
            if (unactionedOnly && !mUnactionedCompletions.contains(mapEntry.getKey())) {
                continue;
            }
            LingerEntry entry = mapEntry.getValue();
            if (entry.isVisibleInWindow(isIncognitoSelected)) {
                latestMs = Math.max(latestMs, entry.mEndTimeMs);
            }
        }
        return latestMs;
    }

    private void pruneEndedItems(long cutoffMs) {
        mEndedItems
                .entrySet()
                .removeIf(
                        entry -> {
                            if (entry.getValue().creationTimeMs >= cutoffMs) {
                                return false;
                            }
                            mLingerEntries.remove(entry.getKey());
                            mUnactionedCompletions.remove(entry.getKey());
                            return true;
                        });
    }

    /** Pauses an active download. */
    public void pauseDownload(ContentId id) {
        mProvider.pauseDownload(id);
    }

    /** Resumes a paused download or retries an interrupted one. */
    public void resumeDownload(ContentId id) {
        mProvider.resumeDownload(id);
    }

    /** Cancels an active or interrupted download. */
    public void cancelDownload(ContentId id) {
        mProvider.cancelDownload(id);
    }

    /** Stops observing the provider and drops all cached items. */
    @Override
    public void destroy() {
        if (sInstance == this) {
            sInstance = null;
        }
        mCallbackController.destroy();
        mProvider.removeObserver(this);
        mActiveItems.clear();
        mEndedItems.clear();
        mLingerEntries.clear();
        mUnactionedCompletions.clear();
        mObservers.clear();
    }

    /**
     * Returns whether a window may surface {@code item}. As on the Downloads page ({@code
     * OffTheRecordOfflineItemFilter}), regular downloads show in every window, and incognito ones
     * only while the window shows incognito tabs, and only from the primary off-the-record profile
     * those tabs use (e.g. not incognito Custom Tabs'). This keeps incognito downloads out of
     * regular browsing, as desktop's per-profile windows do.
     *
     * @param item The item to check.
     * @param isIncognitoSelected Whether the window is showing incognito tabs.
     */
    public static boolean isVisibleInWindow(OfflineItem item, boolean isIncognitoSelected) {
        if (!item.isOffTheRecord) return true;
        return isIncognitoSelected
                && OtrProfileId.getPrimaryOtrProfileId()
                        .equals(OtrProfileId.deserializeWithoutVerify(item.otrProfileId));
    }

    /**
     * Returns whether {@code item} ended in a state the download UI lists: completed, or
     * interrupted and awaiting a retry, and neither dangerous nor externally removed. As on the
     * Downloads page ({@code InvalidStateOfflineItemFilter}), cancelled, failed, and externally
     * removed ones aren't.
     */
    public static boolean isListedWhenEnded(OfflineItem item) {
        if (isDangerous(item) || item.externallyRemoved) {
            return false;
        }
        return item.state == OfflineItemState.COMPLETE
                || item.state == OfflineItemState.INTERRUPTED;
    }

    /**
     * Returns whether {@code item} is active (in progress, pending or paused) and not dangerous.
     * Like desktop's {@code IsItemInProgress()}, excludes downloads awaiting a warning decision (on
     * Android, those {@link DownloadUtils#shouldDisplayDownloadAsDangerous} shows warning UI for).
     */
    public static boolean isActive(OfflineItem item) {
        if (isDangerous(item)) {
            return false;
        }
        switch (item.state) {
            case OfflineItemState.IN_PROGRESS:
            case OfflineItemState.PENDING:
            case OfflineItemState.PAUSED:
                return true;
            default:
                return false;
        }
    }

    /**
     * Whether {@code item} is dangerous and so has its own warning UI instead of the toolbar UI.
     */
    private static boolean isDangerous(OfflineItem item) {
        return DownloadUtils.shouldDisplayDownloadAsDangerous(item.dangerType, item.state);
    }

    // OfflineContentProvider.Observer implementation:

    @Override
    public void onItemsAdded(List<OfflineItem> items) {
        for (OfflineItem item : items) {
            recordUpdateBeforeSnapshot(item.id);
            onItemChanged(item);
        }
    }

    @Override
    public void onItemUpdated(OfflineItem item, @Nullable UpdateDelta updateDelta) {
        recordUpdateBeforeSnapshot(item.id);
        onItemChanged(item);
    }

    @Override
    public void onItemRemoved(ContentId id) {
        recordUpdateBeforeSnapshot(id);
        removeEndedItem(id);
        OfflineItem previous = mActiveItems.remove(id);
        for (Observer observer : mObservers) {
            observer.onItemRemoved(id, previous);
        }
    }

    private void recordUpdateBeforeSnapshot(@Nullable ContentId id) {
        if (mIdsUpdatedBeforeSnapshot != null && id != null) {
            mIdsUpdatedBeforeSnapshot.add(id);
        }
    }

    private void onAllItemsRetrieved(List<OfflineItem> items) {
        // Requested once in the constructor, so the set is still present.
        Set<ContentId> updatedBeforeSnapshot = assumeNonNull(mIdsUpdatedBeforeSnapshot);
        mIdsUpdatedBeforeSnapshot = null;
        long recentCutoffMs = recentCutoffMs();

        for (OfflineItem item : items) {
            if (!isTrackable(item)) {
                continue;
            }
            // An observer callback already reported a newer state (e.g. completion or removal);
            // seeding from the stale snapshot would leave the item active forever.
            if (updatedBeforeSnapshot.contains(item.id)) {
                continue;
            }
            if (isActive(item)) {
                // Seeded items are reported like newly added ones, so observers need no separate
                // initialization path.
                onItemChanged(item);
            } else if (isListedWhenEnded(item)) {
                if (item.creationTimeMs < recentCutoffMs) {
                    continue;
                }
                ContentId id = assertNonNull(item.id); // Checked by isTrackable().
                mEndedItems.put(id, item);
                // Completed snapshot items with a persisted completion time may keep the toolbar
                // button lingering across a restart (matching desktop's MaybeShowButtonWhenCreated)
                // but are already actioned so they never trigger the active highlight or popup.
                if (item.state == OfflineItemState.COMPLETE
                        && item.completionTimeMs > 0
                        && item.completionTimeMs > recentCutoffMs
                        && isVisibleInWindow(item, /* isIncognitoSelected= */ true)) {
                    mLingerEntries.put(
                            id, new LingerEntry(item.completionTimeMs, item.isOffTheRecord));
                }
            }
        }
        for (Observer observer : mObservers) {
            observer.onSnapshotLoaded();
        }
    }

    private void onItemChanged(OfflineItem item) {
        if (!isTrackable(item)) {
            return;
        }
        ContentId id = assertNonNull(item.id); // Checked by isTrackable().
        OfflineItem previous =
                isActive(item) ? mActiveItems.put(id, item) : mActiveItems.remove(id);
        updateEndedItem(id, item, previous);
        for (Observer observer : mObservers) {
            observer.onItemChanged(item, previous);
        }
    }

    private void updateEndedItem(ContentId id, OfflineItem item, @Nullable OfflineItem previous) {
        if (!isListedWhenEnded(item)) {
            // E.g. a completed item being re-downloaded, or an interrupted one retried or
            // cancelled, is no longer listed.
            removeEndedItem(id);
            return;
        }
        long cutoffMs = recentCutoffMs();
        if (item.creationTimeMs < cutoffMs) {
            removeEndedItem(id);
            return;
        }
        mEndedItems.put(id, item);
        // Only items observed active this session record an end time here; terminal updates for
        // pre-existing downloads (e.g. being opened or renamed) do not start a linger.
        if (previous == null || !isVisibleInWindow(item, /* isIncognitoSelected= */ true)) {
            return;
        }
        // Interrupted downloads have no completionTimeMs; fall back to now so they still linger
        // across Activity recreation and new windows.
        long endTimeMs =
                item.completionTimeMs > 0 ? item.completionTimeMs : TimeUtils.currentTimeMillis();
        if (endTimeMs <= cutoffMs) {
            return;
        }
        mLingerEntries.put(id, new LingerEntry(endTimeMs, item.isOffTheRecord));
        if (item.state == OfflineItemState.COMPLETE) {
            mUnactionedCompletions.add(id);
        }
    }

    private void removeEndedItem(ContentId id) {
        mEndedItems.remove(id);
        mLingerEntries.remove(id);
        mUnactionedCompletions.remove(id);
    }

    /** Returns the cutoff timestamp (epoch ms) for the {@link #RECENT_WINDOW_MS} window. */
    private static long recentCutoffMs() {
        return TimeUtils.currentTimeMillis() - RECENT_WINDOW_MS;
    }

    private static boolean isTrackable(OfflineItem item) {
        return item.id != null && !item.isTransient && !item.isSuggested;
    }
}
