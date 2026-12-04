// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import android.util.ArraySet;
import android.util.SparseIntArray;

import org.chromium.base.ThreadUtils.ThreadChecker;
import org.chromium.base.TimeUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureCallback;

import java.util.ArrayList;
import java.util.Collections;
import java.util.Iterator;
import java.util.List;
import java.util.ListIterator;
import java.util.Set;

/**
 * Manages the logic pertaining to tracking pending tab closures for a {@link TabModelImpl}. This
 * class does not directly perform any tab related actions and delegates that work to the {@link
 * PendingTabClosureDelegate} it is provided.
 */
@NullMarked
public class PendingTabClosureManager {
    /**
     * Delegate for applying changes to a {@link TabList} based on the decision logic in {@link
     * PendingTabClosureManager}.
     */
    public interface PendingTabClosureDelegate {
        /**
         * Return {@code tab} to the {@link TabList} at {@code index}.
         *
         * @param tab The tab to insert.
         * @param index The location to insert the tab at.
         */
        void insertUndoneTabClosureAt(Tab tab, int index);

        /**
         * Finalize the closure of a Tab.
         *
         * @param tab The tab to finalize the closure of.
         * @param closingSource The closing source of the tab closure.
         */
        void finalizeClosure(Tab tab, @TabClosingSource int closingSource);

        /**
         * Request to notify observers that {@code tabs} will be closed.
         *
         * @param tabs The list of tabs to close together.
         */
        void notifyOnFinishingMultipleTabClosure(List<Tab> tabs);

        /**
         * Called when a TabClosureEvent is completely cancelled and about to be removed.
         *
         * @param undoCallback The {@link UndoClosureCallback} to run if the event was undone.
         * @param oldToNewTabIds Mapping from pre-close tab IDs to restored tab IDs for the
         *     cancelled tabs (identity mapping for pending closures).
         */
        void notifyOnCancelingTabClosure(
                @Nullable UndoClosureCallback undoCallback, SparseIntArray oldToNewTabIds);

        /** Returns all tabs in the model. */
        List<Tab> getAllTabs();
    }

    /** Represents a set of tabs closed together. */
    static class TabClosureEvent {
        private final List<Tab> mClosingTabs;
        private final Set<Tab> mUnhandledTabs;
        private final SparseIntArray mCancelledTabIds = new SparseIntArray();
        private final @Nullable UndoClosureCallback mUndoCallback;
        private final long mTimestamp;
        private final @TabClosingSource int mTabClosingSource;

        /**
         * @param tabs The list of closing tabs.
         * @param undoCallback The {@link UndoClosureCallback} to run if the event was undone.
         * @param tabClosingSource The closing source of the tab closure.
         */
        public TabClosureEvent(
                List<Tab> tabs,
                @Nullable UndoClosureCallback undoCallback,
                @TabClosingSource int tabClosingSource) {
            mClosingTabs = new ArrayList<>(tabs);
            mUnhandledTabs = new ArraySet<>(mClosingTabs);
            mUndoCallback = undoCallback;
            mTimestamp = TimeUtils.currentTimeMillis();
            mTabClosingSource = tabClosingSource;
        }

        /**
         * @param tab The tab to mark as having closed.
         * @return Whether the tab was removed.
         */
        public boolean markReadyToCommit(Tab tab) {
            return mUnhandledTabs.remove(tab);
        }

        /**
         * @param tab The tab to mark as having been cancelled.
         * @return Whether the event was marked as cancelled.
         */
        public boolean markCancelled(Tab tab) {
            final boolean removed = mUnhandledTabs.remove(tab);
            if (removed) {
                mClosingTabs.remove(tab);
                int id = tab.getId();
                mCancelledTabIds.put(id, id);
            }
            return removed;
        }

        /** Returns true once all tabs have been marked as ready to commit or were cancelled. */
        public boolean allTabsHandled() {
            return mUnhandledTabs.isEmpty();
        }

        /** Returns the list of tabs marked as closing in this event. */
        public List<Tab> getList() {
            return mClosingTabs;
        }

        /** Returns the undo callback. */
        public @Nullable UndoClosureCallback getUndoCallback() {
            return mUndoCallback;
        }

        /** Returns an identity mapping from pre-close to restored tab ID for all cancelled tabs. */
        public SparseIntArray buildCancelledIdentityTabIds() {
            return mCancelledTabIds.clone();
        }

        /** Returns the timestamp (in millis) of the tab closure event. */
        public long getTimestamp() {
            return mTimestamp;
        }

        /** Returns the tab closing source. */
        public @TabClosingSource int getTabClosingSource() {
            return mTabClosingSource;
        }
    }

    private class RewoundList implements TabList {
        /**
         * A list of {@link Tab}s that represents the completely rewound list (if all rewindable
         * closes were undone). If there are no possible rewindable closes this list should match
         * {@link #mTabs}.
         */
        private final List<Tab> mRewoundTabs = new ArrayList<>();

        private final List<Tab> mUnmodifiableRewoundTabs =
                Collections.unmodifiableList(mRewoundTabs);

        @Override
        public boolean isIncognito() {
            return mTabModel.isIncognito();
        }

        @Override
        public boolean isOffTheRecord() {
            return mTabModel.isOffTheRecord();
        }

        @Override
        public boolean isIncognitoBranded() {
            return mTabModel.isIncognitoBranded();
        }

        /**
         * If {@link TabList} has a valid selected tab, this will return that same tab in the
         * context of the rewound list of tabs. If {@link TabList} has no tabs but the rewound list
         * is not empty, it will return 0, the first tab. Otherwise it will return {@link
         * TabList#INVALID_TAB_INDEX}.
         *
         * @return The selected index of the rewound list of tabs (includes all pending closures).
         */
        @Override
        public int index() {
            if (mTabModel.index() != INVALID_TAB_INDEX) {
                return mRewoundTabs.indexOf(TabModelUtils.getCurrentTab(mTabModel));
            }
            if (!mRewoundTabs.isEmpty()) return 0;
            return INVALID_TAB_INDEX;
        }

        @Override
        public int getCount() {
            return mRewoundTabs.size();
        }

        @Override
        public @Nullable Tab getTabAt(int index) {
            if (index < 0 || index >= mRewoundTabs.size()) return null;
            return mRewoundTabs.get(index);
        }

        @Override
        public int indexOf(@Nullable Tab tab) {
            return mRewoundTabs.indexOf(tab);
        }

        @Override
        public Iterator<Tab> iterator() {
            return mUnmodifiableRewoundTabs.iterator();
        }

        /**
         * Resets this list to match the original {@link TabList}. Note that if the {@link TabList}
         * doesn't support pending closures this model will be empty. This should be called whenever
         * {@link TabList}'s list of tabs changes.
         */
        public void resetRewoundState() {
            mRewoundTabs.clear();
            mRewoundTabs.addAll(mDelegate.getAllTabs());
        }

        /**
         * Finds the {@link Tab} specified by {@code tabId} and only returns it if it is actually a
         * {@link Tab} that is in the middle of being closed (which means that it is present in this
         * model but not in {@code mTabModel}.
         *
         * @param tabId The id of the {@link Tab} to search for.
         * @return The {@link Tab} specified by {@code tabId} as long as that tab only exists in
         *     this model and not in {@code mTabModel}. {@code null} otherwise.
         */
        public @Nullable Tab getPendingRewindTab(int tabId) {
            if (!hasPendingClosures() || mTabModel.getTabById(tabId) != null) return null;
            for (Tab tab : mRewoundTabs) {
                if (tab.getId() == tabId) return tab;
            }
            return null;
        }

        /**
         * Adds a {@link Tab} to this internal list.
         *
         * @param tab The {@link Tab} to add.
         * @param index The index to add the tab at.
         */
        public void addTab(Tab tab, int index) {
            mRewoundTabs.add(index, tab);
        }

        /**
         * Removes a {@link Tab} from this internal list.
         *
         * @param tab The {@link Tab} to remove.
         * @return whether the tab was removed.
         */
        public boolean removeTab(Tab tab) {
            return mRewoundTabs.remove(tab);
        }

        /**
         * Destroy all tabs in this model. This will check to see if the tab is already destroyed
         * before destroying it.
         */
        public void destroy() {
            // All tabs pending closure are committed in TabModelImpl#destroy.
            for (Tab tab : mRewoundTabs) {
                if (tab.isInitialized()) tab.destroy();
            }
            mRewoundTabs.clear();
        }

        public boolean hasPendingClosures() {
            return mRewoundTabs.size() > mTabModel.getCount();
        }
    }

    /** Thread checks to root cause crbug.com/40276103. */
    private final ThreadChecker mThreadChecker = new ThreadChecker();

    private boolean mIsCommittingAllTabClosures;

    /** The {@link TabModel} that this {@link PendingTabClosureManager} operates on. */
    private final TabModel mTabModel;

    private final PendingTabClosureDelegate mDelegate;

    /** Representation of a set of tabs that were closed together. */
    private final ArrayList<TabClosureEvent> mTabClosureEvents = new ArrayList<>();

    /**
     * A {@link TabList} that represents the complete list of {@link Tab}s. This is so that certain
     * UI elements can call {@link TabModel#getComprehensiveModel()} to get a full list of {@link
     * Tab}s that includes rewindable entries, as the typical {@link TabModel} does not return
     * rewindable entries.
     */
    private final RewoundList mRewoundList = new RewoundList();

    /**
     * @param tabModel The {@link TabModel} that this manages closing for.
     * @param delegate A {@link PendingTabClosureDelegate} to use to apply cancelled and committed
     *     tab closures.
     */
    public PendingTabClosureManager(TabModel tabModel, PendingTabClosureDelegate delegate) {
        assert tabModel != null;
        assert delegate != null;

        mTabModel = tabModel;
        mDelegate = delegate;
    }

    public void destroy() {
        mThreadChecker.assertOnValidThread();
        assert !mIsCommittingAllTabClosures
                : "Modifying mTabClosureEvents while committing all tab closures.";

        mRewoundList.destroy();
        mTabClosureEvents.clear();
    }

    public void destroyWhileReparentingInProgress() {
        mThreadChecker.assertOnValidThread();
        assert !mIsCommittingAllTabClosures
                : "Modifying mTabClosureEvents while committing all tab closures.";

        mTabClosureEvents.clear();
    }

    /** Resets the state of the rewound list based on {@code mTabModel}. */
    public void resetState() {
        mThreadChecker.assertOnValidThread();
        assert !mIsCommittingAllTabClosures
                : "Modifying mTabClosureEvents while committing all tab closures.";

        assert mTabClosureEvents.isEmpty();
        mRewoundList.resetRewoundState();
    }

    /**
     * Notifies the manager that a tab was added to the model, so the rewound list can be updated.
     * This is an optimization to avoid a full reset of the rewound list.
     *
     * @param tab The tab that was added.
     * @param index The index where the tab was added.
     */
    public void notifyTabAdded(Tab tab, int index) {
        mThreadChecker.assertOnValidThread();
        assert !mIsCommittingAllTabClosures
                : "Modifying mTabClosureEvents while committing all tab closures.";

        assert mTabClosureEvents.isEmpty();
        mRewoundList.addTab(tab, index);
    }

    /**
     * Notifies the manager that a tab was removed from the model without a pending closure (e.g.
     * detached for reparenting), so the rewound list stays in sync.
     *
     * @param tab The tab that was removed.
     */
    public void notifyTabRemoved(Tab tab) {
        mThreadChecker.assertOnValidThread();
        assert !mIsCommittingAllTabClosures
                : "Modifying mTabClosureEvents while committing all tab closures.";
        assert !isTabInClosureEvents(tab) : "Cannot remove a tab with a pending closure event.";

        boolean removed = mRewoundList.removeTab(tab);
        assert removed : "Removed tab was not present in the rewound list.";
    }

    /**
     * Creates a new closure event when pending tabs are closed.
     *
     * @param tabs The list of {@link Tab} that are closing.
     * @param undoCallback The {@link UndoClosureCallback} to run if the event was undone.
     * @param tabClosingSource The closing source of the tab closure.
     */
    public void addTabClosureEvent(
            List<Tab> tabs,
            @Nullable UndoClosureCallback undoCallback,
            @TabClosingSource int tabClosingSource) {
        mThreadChecker.assertOnValidThread();
        assert !mIsCommittingAllTabClosures
                : "Modifying mTabClosureEvents while committing all tab closures.";

        mTabClosureEvents.add(new TabClosureEvent(tabs, undoCallback, tabClosingSource));
    }

    /** Returns the list of rewindable tabs. */
    public TabList getRewoundList() {
        return mRewoundList;
    }

    /**
     * @param tabId The ID of the {@link Tab} to search for.
     * @return whether the list of rewindable tabs contains {@code tabId}.
     */
    public boolean isClosurePending(int tabId) {
        return mRewoundList.getPendingRewindTab(tabId) != null;
    }

    /** Returns whether there are any pending closures in the rewound list. */
    public boolean hasPendingClosures() {
        return mRewoundList.hasPendingClosures();
    }

    /**
     * Marks a {@link Tab} as ready to commit. If it is the last tab of a {@link TabClosureEvent} to
     * be "ready to commit" then the {@link TabClosureEvent} will commit all tabs as closed.
     *
     * @param tabId The ID of the {@link Tab} to mark as ready to commit.
     */
    public void commitTabClosure(int tabId) {
        mThreadChecker.assertOnValidThread();
        assert !mIsCommittingAllTabClosures
                : "Modifying mTabClosureEvents while committing all tab closures.";

        Tab tab = mRewoundList.getPendingRewindTab(tabId);
        if (tab == null) return;

        ListIterator<TabClosureEvent> events = mTabClosureEvents.listIterator();
        while (events.hasNext()) {
            TabClosureEvent event = events.next();
            if (!event.markReadyToCommit(tab)) continue;

            if (event.allTabsHandled()) {
                events.remove();
                commitClosuresInternal(event);
            }
            break;
        }
    }

    /**
     * Marks a {@link Tab} as cancelled and restores it to the {@code mTabModel}.
     *
     * @param tabId The ID of the {@link Tab} to cancel the closure of.
     */
    public void cancelTabClosure(int tabId) {
        mThreadChecker.assertOnValidThread();
        assert !mIsCommittingAllTabClosures
                : "Modifying mTabClosureEvents while committing all tab closures.";

        Tab tab = mRewoundList.getPendingRewindTab(tabId);
        if (tab == null) return;

        ListIterator<TabClosureEvent> events = mTabClosureEvents.listIterator();
        while (events.hasNext()) {
            TabClosureEvent event = events.next();
            if (!event.markCancelled(tab)) continue;

            // Bulk undoing closures is messy so just do it one by one.
            cancelClosureInternal(tab);

            // Remove the event once all tabs in it are gone.
            if (event.allTabsHandled()) {
                events.remove();
                List<Tab> closingTabs = event.getList();
                if (!closingTabs.isEmpty()) {
                    commitClosuresInternal(closingTabs, event.getTabClosingSource());
                }
                mDelegate.notifyOnCancelingTabClosure(
                        event.getUndoCallback(), event.buildCancelledIdentityTabIds());
            }
            break;
        }
    }

    /**
     * Commits all tab closures in the order in which {@link #addTabClosureEvent(List<Tab>)} was
     * called.
     */
    public void commitAllTabClosures() {
        mThreadChecker.assertOnValidThread();
        assert !mIsCommittingAllTabClosures
                : "Modifying mTabClosureEvents while committing all tab closures.";

        mIsCommittingAllTabClosures = true;

        ListIterator<TabClosureEvent> events = mTabClosureEvents.listIterator();
        while (events.hasNext()) {
            TabClosureEvent event = events.next();
            events.remove();
            // This calls notifyOnFinishingMultipleTabClosure once per TabClosureEvent. This is
            // intended so that tabs closed as distinct events are recorded as such.
            commitClosuresInternal(event);
        }

        mIsCommittingAllTabClosures = false;

        assert mTabClosureEvents.isEmpty();
        assert !mRewoundList.hasPendingClosures();
    }

    /**
     * Reverses the most recent {@link #addTabClosureEvent(List<Tab>)} call that hasn't been fully
     * committed or fully cancelled. Caveats: - If any tab closures were cancelled and are in the
     * most recent {@link TabClosureEvent} those tabs will not be opened again. - If any tab closure
     * were marked as ready to commit but the associated {@link TabClosureEvent} has not committed
     * then all tab closures for that event will be opened as the assumption is the most recent
     * close event was desired to be undone.
     */
    boolean openMostRecentlyClosedEntry() {
        mThreadChecker.assertOnValidThread();
        assert !mIsCommittingAllTabClosures
                : "Modifying mTabClosureEvents while committing all tab closures.";

        if (mTabClosureEvents.isEmpty()) return false;

        TabClosureEvent event = mTabClosureEvents.remove(mTabClosureEvents.size() - 1);
        for (Tab tab : event.getList()) {
            cancelClosureInternal(tab);
        }
        return true;
    }

    long getMostRecentClosureTime() {
        mThreadChecker.assertOnValidThread();
        if (mTabClosureEvents.isEmpty()) return TabModel.INVALID_TIMESTAMP;

        TabClosureEvent event = mTabClosureEvents.get(mTabClosureEvents.size() - 1);
        return event.getTimestamp();
    }

    private boolean isTabInClosureEvents(Tab tab) {
        for (TabClosureEvent event : mTabClosureEvents) {
            if (event.getList().contains(tab)) {
                return true;
            }
        }
        return false;
    }

    private void commitClosuresInternal(TabClosureEvent event) {
        commitClosuresInternal(event.getList(), event.getTabClosingSource());
    }

    private void commitClosuresInternal(List<Tab> tabs, @TabClosingSource int closingSource) {
        // Remove tabs first to prevent additional commit attempts in response to closing e.g.
        // UndoBarController when dismissing snackbars. This avoids re-entrancy issues when
        // closing all due to checks at commitTabClosure. This requires all accesses are on the UI
        // thread, but this is already a requirement of TabModelImpl.
        for (Tab tab : tabs) {
            boolean removed = mRewoundList.removeTab(tab);
            // Tabs shouldn't be removed more than once.
            assert removed;
        }
        mDelegate.notifyOnFinishingMultipleTabClosure(tabs);
        for (Tab tab : tabs) {
            mDelegate.finalizeClosure(tab, closingSource);
        }
    }

    private void cancelClosureInternal(Tab tab) {
        tab.setClosing(false);

        // Find a valid previous tab entry so we know what tab to insert after. With the following
        // example, calling cancelTabClosure(4) would need to know to insert after 2. So we have to
        // track across mRewoundTabs and mTabModel and see what the last valid mTabModel entry was
        // (2) when we hit the 4 in the rewound list. An insertIndex of -1 represents the beginning
        // of the list, as this is the index of tab to insert after.
        // mTabModel:   0   2     5
        // mRewoundTabs 0 1 2 3 4 5
        int prevIndex = -1;
        final int stopIndex = mRewoundList.indexOf(tab);
        List<Tab> tabs = mDelegate.getAllTabs();
        for (int rewoundIndex = 0; rewoundIndex < stopIndex; rewoundIndex++) {
            Tab rewoundTab = mRewoundList.getTabAt(rewoundIndex);
            if (prevIndex == tabs.size() - 1) break;
            if (rewoundTab == tabs.get(prevIndex + 1)) prevIndex++;
        }

        // Figure out where to insert the tab. Just add one to prevIndex, as -1 represents the
        // beginning of the list, so we'll insert at 0.
        int insertIndex = prevIndex + 1;
        mDelegate.insertUndoneTabClosureAt(tab, insertIndex);
    }
}
