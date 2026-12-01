// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.CancelableRunnable;
import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.function.Predicate;

/** Attributes related to {@link TabState} */
@NullMarked
public class TabStateAttributes {

    /** Marker interface for keys used in {@link TabStateAttributesRegistry}. */
    public interface StoreKey {}

    @VisibleForTesting static final long DEFAULT_LOW_PRIORITY_SAVE_DELAY_MS = 30 * 1000L;

    /**
     * Defines the dirtiness states of the tab attributes. Numerical values should be setup such
     * that higher values are more dirty.
     */
    @IntDef({DirtinessState.CLEAN, DirtinessState.UNTIDY, DirtinessState.DIRTY})
    @Retention(RetentionPolicy.SOURCE)
    public @interface DirtinessState {
        /** The state of the tab has no meaningful changes. */
        int CLEAN = 0;

        /** The state of the tab has slight changes. */
        int UNTIDY = 1;

        /** The state of the tab has significant changes. */
        int DIRTY = 2;
    }

    private final ObserverList<Observer> mObservers = new ObserverList<>();
    private final Tab mTab;
    private final TabObserver mTabObserver;

    /** Whether or not the TabState has changed. */
    private @DirtinessState int mDirtinessState = DirtinessState.CLEAN;

    private @Nullable WebContentsObserver mWebContentsObserver;
    private boolean mPendingLowPrioritySave;
    private @Nullable CancelableRunnable mPendingLowPrioritySaveTask;

    /**
     * When this number is greater than zero, all dirty observations are currently being suppressed.
     * Using an int instead of boolean to support reentrancy.
     */
    private int mNumberOpenBatchEdits;

    /** The most dirty end state transition that's been had during the current changes, or null. */
    private @Nullable Integer mPendingDirty;

    /** Allows observing changes for Tab state dirtiness updates. */
    public interface Observer {
        /**
         * Triggered when the tab state dirtiness has changed.
         *
         * @param tab The tab whose state has changed.
         * @param dirtiness Tne state of dirtiness for the tab state.
         */
        void onTabStateDirtinessChanged(Tab tab, @DirtinessState int dirtiness);
    }

    TabStateAttributes(Tab tab, @Nullable @TabCreationState Integer creationState) {
        mTab = tab;
        if (creationState == null
                || creationState == TabCreationState.FROZEN_FOR_LAZY_LOAD
                || tab.getLaunchType() == TabLaunchType.FROM_UNDO_CLOSURE) {
            updateIsDirty(DirtinessState.DIRTY);
        } else if (creationState == TabCreationState.LIVE_IN_FOREGROUND
                || creationState == TabCreationState.LIVE_IN_BACKGROUND) {
            updateIsDirty(DirtinessState.UNTIDY);
        } else {
            assert creationState == TabCreationState.FROZEN_ON_RESTORE;
        }
        // TODO(crbug.com/40242471): Should this also handle mTab.getPendingLoadParams(), and ignore
        //                      URL updates when the URL matches the pending load?
        mTabObserver =
                new TabObserver() {
                    @Override
                    public void onHidden(Tab tab, int reason) {
                        if (!mTab.isClosing() && mDirtinessState == DirtinessState.UNTIDY) {
                            updateIsDirty(DirtinessState.DIRTY);
                        }
                    }

                    @Override
                    public void onClosingStateChanged(Tab tab, boolean closing) {
                        if (!closing && mDirtinessState == DirtinessState.UNTIDY) {
                            updateIsDirty(DirtinessState.DIRTY);
                        }
                    }

                    @Override
                    public void onNavigationEntriesAppended(Tab tab) {
                        updateIsDirty(DirtinessState.DIRTY);
                    }

                    @Override
                    public void onNavigationEntriesDeleted(Tab tab) {
                        updateIsDirty(DirtinessState.DIRTY);
                    }

                    @Override
                    public void onLoadStopped(Tab tab, boolean toDifferentDocument) {
                        // If the tab is a NTP without a navigation state, it may not be marked as
                        // "UNTIDY" here.
                        // We need to save the tab if it belongs to a tab group so set it directly
                        // to "DIRTY".
                        if (isNtpWithoutNavigationState(tab) && tab.getTabGroupId() != null) {
                            updateIsDirtyNotCheckingNtp(DirtinessState.DIRTY);
                            return;
                        }

                        if (mDirtinessState != DirtinessState.UNTIDY) return;

                        if (toDifferentDocument) {
                            updateIsDirty(DirtinessState.DIRTY);
                        } else {
                            if (mPendingLowPrioritySave) return;
                            mPendingLowPrioritySave = true;
                            mPendingLowPrioritySaveTask =
                                    new CancelableRunnable(
                                            () -> {
                                                assert mPendingLowPrioritySave;
                                                if (mDirtinessState == DirtinessState.UNTIDY) {
                                                    updateIsDirty(DirtinessState.DIRTY);
                                                }
                                                mPendingLowPrioritySave = false;
                                                mPendingLowPrioritySaveTask = null;
                                            });
                            PostTask.postDelayedTask(
                                    TaskTraits.UI_DEFAULT,
                                    mPendingLowPrioritySaveTask,
                                    DEFAULT_LOW_PRIORITY_SAVE_DELAY_MS);
                        }
                    }

                    @Override
                    public void onPageLoadFinished(Tab tab, GURL url) {
                        // TODO(crbug.com/40242471): Reconcile the overlapping calls of
                        //                      didFinishNavigationInPrimaryMainFrame,
                        // onPageLoadFinished,
                        //                      and onLoadStopped.
                        updateIsDirty(DirtinessState.UNTIDY);
                    }

                    @Override
                    public void onTitleUpdated(Tab tab) {
                        // TODO(crbug.com/40242471): Is the title of a page normally received before
                        //                      onLoadStopped? If not, this will get marked as
                        // untidy
                        //                      soon after the initial page load.
                        updateIsDirty(DirtinessState.UNTIDY);
                    }

                    @Override
                    public void onActivityAttachmentChanged(
                            Tab tab, @Nullable WindowAndroid window) {
                        if (window == null) return;
                        updateIsDirty(DirtinessState.UNTIDY);
                    }

                    @Override
                    public void onRootIdChanged(Tab tab, int newRootId) {
                        if (!tab.isInitialized()) return;
                        updateIsDirtyNotCheckingNtp(DirtinessState.DIRTY);
                    }

                    @Override
                    public void onTabGroupIdChanged(Tab tab, @Nullable TabGroupId tabGroupId) {
                        if (!tab.isInitialized()) return;
                        updateIsDirtyNotCheckingNtp(DirtinessState.DIRTY);
                    }

                    @Override
                    public void onTabContentSensitivityChanged(
                            Tab tab, boolean contentIsSensitive) {
                        if (!tab.isInitialized()) return;
                        updateIsDirty(DirtinessState.UNTIDY);
                    }

                    @Override
                    public void onTabUnarchived(Tab tab) {
                        if (!tab.isInitialized()) return;
                        updateIsDirtyNotCheckingNtp(DirtinessState.DIRTY);
                    }

                    @Override
                    public void onTabPinnedStateChanged(Tab tab, boolean isPinned) {
                        if (!tab.isInitialized()) return;
                        updateIsDirtyNotCheckingNtp(DirtinessState.DIRTY);
                    }
                };
        mTab.addObserver(mTabObserver);
    }

    /**
     * Start tracking the web contents.
     *
     * @param webContents The web contents to track.
     */
    void beginTracking(WebContents webContents) {
        assert mWebContentsObserver == null;
        mWebContentsObserver =
                new WebContentsObserver(webContents) {
                    @Override
                    public void navigationEntriesChanged() {
                        updateIsDirty(DirtinessState.UNTIDY);
                    }

                    @Override
                    public void didFinishNavigationInPrimaryMainFrame(NavigationHandle navigation) {
                        updateIsDirty(DirtinessState.UNTIDY);
                    }
                };
    }

    /**
     * Clean up web contents observers. This method is required to handle WebContents swapping (e.g.
     * when the tab is reparented or navigation replaces the WebContents) so that we stop observing
     * the old WebContents.
     */
    void cleanupWebContents() {
        if (mWebContentsObserver != null) {
            mWebContentsObserver.observe(/* webContents= */ null);
            mWebContentsObserver = null;
        }
    }

    /**
     * @return true if the {@link TabState} has been changed
     */
    public @DirtinessState int getDirtinessState() {
        return mDirtinessState;
    }

    /** Signals that the tab state is no longer dirty (e.g. has been successfully persisted). */
    public void clearTabStateDirtiness() {
        updateIsDirty(DirtinessState.CLEAN);
    }

    /**
     * Marks all registered {@link TabStateAttributes} on the tab as dirty to trigger storage
     * persistence.
     *
     * @param tab The tab to mark dirty.
     */
    public static void setDirty(@Nullable Tab tab) {
        if (tab == null || tab.isDestroyed() || tab.getUserDataHost() == null) {
            return;
        }
        TabStateAttributesRegistry registry =
                tab.getUserDataHost().getUserData(TabStateAttributesRegistry.class);
        if (registry == null) {
            return;
        }
        for (TabStateAttributes attr : registry.getAllAttributes()) {
            attr.updateIsDirty(DirtinessState.DIRTY);
        }
    }

    void destroy() {
        mTab.removeObserver(mTabObserver);
        cleanupWebContents();
        // Cancel the pending low-priority save task so it stops retaining this object (and the
        // tab/activity it transitively holds) via the static TaskRunnerImpl task queue.
        if (mPendingLowPrioritySaveTask != null) {
            mPendingLowPrioritySaveTask.cancel();
            mPendingLowPrioritySaveTask = null;
        }
    }

    @VisibleForTesting
    // TODO(https://crbug.com/430996004): Reset to package protected after
    // TAB_STORAGE_SQLITE_PROTOTYPE is done.
    public void updateIsDirty(@DirtinessState int dirtiness) {
        updateIsDirtyInternal(
                dirtiness, tab -> isTabUrlContentScheme(tab) || isNtpWithoutNavigationState(tab));
    }

    /**
     * Same as {@link updateIsDirty} but does not check whether the tab is an NTP with navigation
     * state.
     */
    @VisibleForTesting
    void updateIsDirtyNotCheckingNtp(@DirtinessState int dirtiness) {
        updateIsDirtyInternal(dirtiness, TabStateAttributes::isTabUrlContentScheme);
    }

    /**
     * Tries to update {@link DirtinessState} if applicable and notifies observers of any changes.
     *
     * @param dirtiness The new {@link DirtinessState} to set.
     * @param shouldSetToClean A predicate determining whether to set the dirtiness to clean.
     */
    private void updateIsDirtyInternal(
            @DirtinessState int dirtiness, Predicate<Tab> shouldSetToClean) {
        if (mTab.isDestroyed()) return;
        if (dirtiness == mDirtinessState) return;
        if (mTab.isBeingRestored()) return;

        // Do not lower dirtiness to UNTIDY from DIRTY as we should wait for the state to be CLEAN.
        if (dirtiness == DirtinessState.UNTIDY && mDirtinessState == DirtinessState.DIRTY) {
            return;
        }

        if (shouldSetToClean.test(mTab)) {
            if (mDirtinessState == DirtinessState.CLEAN) return;

            mDirtinessState = DirtinessState.CLEAN;
        } else {
            mDirtinessState = dirtiness;
        }

        if (mNumberOpenBatchEdits > 0) {
            updatePendingDirty(mDirtinessState);
        } else {
            // All observers should see the new state, even if it's not the current state anymore.
            @DirtinessState int newState = mDirtinessState;
            for (Observer observer : mObservers) {
                observer.onTabStateDirtinessChanged(mTab, newState);
            }
        }
    }

    private static boolean isTabUrlContentScheme(Tab tab) {
        GURL url = tab.getUrl();
        return url != null && url.getScheme().equals(UrlConstants.CONTENT_SCHEME);
    }

    private static boolean isNtpWithoutNavigationState(Tab tab) {
        GURL url = tab.getUrl();
        return url != null && UrlUtilities.isNtpUrl(url) && !tab.canGoBack() && !tab.canGoForward();
    }

    /**
     * Registers an observer for tab state dirtiness updates.
     *
     * @param obs The observer to be added.
     * @return The current dirtiness state.
     */
    public @DirtinessState int addObserver(Observer obs) {
        mObservers.addObserver(obs);
        return mDirtinessState;
    }

    /**
     * Removes a tab state dirtiness observer.
     *
     * @param obs The observer to be removed.
     */
    public void removeObserver(Observer obs) {
        mObservers.removeObserver(obs);
    }

    /**
     * Temporarily suppress dirty observations while multiple changes are made to this tab. This can
     * be helpful to coalesce multiple changes into a single write to persistent storage. If you
     * call this method you must call {@link #endBatchEdit()} as soon as changes are done being
     * made, otherwise this tab will be left in a broken state.
     */
    public void beginBatchEdit() {
        mNumberOpenBatchEdits++;
    }

    public void endBatchEdit() {
        mNumberOpenBatchEdits--;
        assert mNumberOpenBatchEdits >= 0;
        if (mNumberOpenBatchEdits == 0 && mPendingDirty != null) {
            // Reset mPendingDirty just in case we need to support reentrancy from observers.
            int pendingDirtyCopy = mPendingDirty;
            mPendingDirty = null;
            for (Observer observer : mObservers) {
                observer.onTabStateDirtinessChanged(mTab, pendingDirtyCopy);
            }
        }
    }

    private void updatePendingDirty(@DirtinessState int newDirty) {
        mPendingDirty =
                mPendingDirty == null ? newDirty : Math.max(mPendingDirty.intValue(), newDirty);
    }

    /** Allows overriding the current value for tests. */
    public void setStateForTesting(@DirtinessState int dirtiness) {
        var oldValue = mDirtinessState;
        mDirtinessState = dirtiness;
        ResettersForTesting.register(() -> mDirtinessState = oldValue);
    }
}
