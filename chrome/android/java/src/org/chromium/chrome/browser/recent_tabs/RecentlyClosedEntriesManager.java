// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static org.chromium.build.NullUtil.assumeNonNull;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.base.Callback;
import org.chromium.base.JniOnceCallback;
import org.chromium.base.JniRepeatingCallback;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.StrictModeContext;
import org.chromium.base.TimeUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.multiwindow.InstanceInfo;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.CloseWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.ntp.TitleUtil;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl.ClosedWindowTabInfo;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.TimeUnit;

/**
 * Manages a list of recently closed tabs or windows. Window closure events will be dictated by the
 * MultiInstanceManager, while other single / group / bulk tab closure events will be dictated by
 * the TabRestoreService. This class is responsible for synchronizing and collectively managing
 * entries from both sources.
 */
@NullMarked
public class RecentlyClosedEntriesManager {
    public static final int MAX_RECENTLY_CLOSED_TABS_AND_WINDOWS = 25;
    private static final long SIX_MONTHS_MS = TimeUnit.DAYS.toMillis(6 * 30);
    private static @Nullable RecentlyClosedTabManager sRecentlyClosedTabManagerForTests;
    private static @Nullable Integer sMaxEntriesForTests;

    private final TabModel mRegularTabModel;
    private final Profile mProfile;

    private final MultiInstanceManager mMultiInstanceManager;

    private @Nullable RecentlyClosedTabManager mRecentlyClosedTabManager;

    private List<RecentlyClosedEntry> mRecentlyClosedEntries = new ArrayList<>();
    private final Map<Integer, List<RecentlyClosedTab>> mCachedTabsForClosedWindows =
            new HashMap<>();
    private @Nullable Callback<List<RecentlyClosedEntry>> mEntriesUpdatedCallback;

    /** Callback to native for updates to the entry list. */
    private @Nullable JniRepeatingCallback<Long> mNativeUpdatedCallback;

    private ProfileManager.@Nullable Observer mProfileObserver;

    /**
     * Helper class for the getRecentlyClosedWindowInternal() method. Calls a callback when the tab
     * state is initialized. Similar to {@code TabModelUtils.runOnTabStateInitialized()} but calls
     * the callback when destroyed so the C++ side is always notified. The timestamp is the time in
     * milliseconds since the UNIX epoch when the window containing the tab model was closed. The
     * instance ID is from the Chrome Activity for the window.
     */
    static class TabStateInitializedObserver implements TabModelSelectorObserver {
        private final TabModelSelector mTabModelSelector;
        private final long mTimestamp;
        private final int mInstanceId;
        private @Nullable JniOnceCallback<@Nullable RecentlyClosedWindowMetadata> mCallback;

        TabStateInitializedObserver(
                TabModelSelector selector,
                long timestamp,
                int instanceId,
                JniOnceCallback<@Nullable RecentlyClosedWindowMetadata> callback) {
            assert callback != null;
            mTabModelSelector = selector;
            mTimestamp = timestamp;
            mInstanceId = instanceId;
            mCallback = callback;
            mTabModelSelector.addObserver(this);
        }

        @Override
        public void onTabStateInitialized() {
            // Call the callback with the TabModelSelector.
            assumeNonNull(mCallback);
            RecentlyClosedWindowMetadata result = new RecentlyClosedWindowMetadata();
            result.tabModel = mTabModelSelector.getCurrentModel();
            result.timestamp = mTimestamp;
            result.instanceId = mInstanceId;
            mCallback.onResult(result);
            // Set the callback to null to indicate we ran it.
            mCallback = null;
            mTabModelSelector.removeObserver(this);
        }

        @Override
        public void onDestroyed() {
            // If the callback wasn't called, notify the C++ side so it can continue.
            if (mCallback != null) {
                mCallback.onResult(null);
                mCallback = null;
            }
            mTabModelSelector.removeObserver(this);
        }
    }

    /**
     * @param multiInstanceManager The {@link MultiInstanceManager} instance used to observe window
     *     closures and restore windows.
     * @param tabModelSelector The selector that owns the Tab Model to access restored tabs.
     */
    /* package */ RecentlyClosedEntriesManager(
            MultiInstanceManager multiInstanceManager, TabModelSelector tabModelSelector) {
        mMultiInstanceManager = multiInstanceManager;
        mRegularTabModel = tabModelSelector.getModel(/* incognito= */ false);
        // TODO: Move this profile extraction logic inside RecentlyClosedTabManager.
        mProfile = assumeNonNull(mRegularTabModel.getProfile());
        if (!mProfile.shutdownStarted()) {
            mRecentlyClosedTabManager =
                    sRecentlyClosedTabManagerForTests != null
                            ? sRecentlyClosedTabManagerForTests
                            : new RecentlyClosedBridge(mProfile, tabModelSelector);
            mRecentlyClosedTabManager.setEntriesUpdatedRunnable(this::updateRecentlyClosedEntries);
            mProfileObserver =
                    new ProfileManager.Observer() {
                        @Override
                        public void onProfileAdded(Profile profile) {}

                        @Override
                        public void onProfileDestroyed(Profile destroyedProfile) {
                            if (destroyedProfile == mProfile) {
                                RecentlyClosedEntriesManagerTrackerImpl.getInstance()
                                        .destroy(RecentlyClosedEntriesManager.this);
                            }
                        }
                    };
            ProfileManager.addObserver(mProfileObserver);
        }
    }

    /**
     * @return Most up-to-date list of recently closed entries.
     */
    public List<RecentlyClosedEntry> getRecentlyClosedEntries() {
        return mRecentlyClosedEntries;
    }

    /**
     * Sets a callback to be fired on updates. Callbacks are scoped to the provided {@code profile}.
     * The callback is fired with the native browser context of the RecentlyClosedEntriesManager
     * being updated.
     */
    @CalledByNative
    public static void setNativeUpdatedCallback(
            @JniType("Profile*") Profile profile,
            @JniType("base::RepeatingCallback<void(int64_t)>")
                    JniRepeatingCallback<Long> callback) {
        // All managers are notified about each window update, so just use the first one that
        // matches the browser context.
        Set<RecentlyClosedEntriesManager> managers =
                RecentlyClosedEntriesManagerTrackerImpl.getInstance().getManagers();
        for (RecentlyClosedEntriesManager manager : managers) {
            if (manager.mProfile == profile) {
                manager.mNativeUpdatedCallback = callback;
                return;
            }
        }
    }

    /** Clears the callback to be fired on updates. */
    @CalledByNative
    public static void clearNativeUpdatedCallback(@JniType("Profile*") Profile profile) {
        Set<RecentlyClosedEntriesManager> managers =
                RecentlyClosedEntriesManagerTrackerImpl.getInstance().getManagers();
        for (RecentlyClosedEntriesManager manager : managers) {
            if (manager.mProfile == profile && manager.mNativeUpdatedCallback != null) {
                manager.mNativeUpdatedCallback.destroy();
                manager.mNativeUpdatedCallback = null;
            }
        }
    }

    /**
     * Returns the TabModel and other metadata via callback for a recently closed window with the
     * given instance ID. If the instance ID is {@code TabWindowManager.INVALID_WINDOW_ID}, the most
     * recently closed window is returned. If no window is found the callback is invoked with null.
     */
    @CalledByNative
    public static void getRecentlyClosedWindow(
            int instanceId,
            @JniType("base::OnceCallback<void(jni_zero::JavaRef<JRecentlyClosedWindowMetadata>)>&&")
                    JniOnceCallback<@Nullable RecentlyClosedWindowMetadata> callback) {
        Set<RecentlyClosedEntriesManager> managers =
                RecentlyClosedEntriesManagerTrackerImpl.getInstance().getManagers();
        if (managers.isEmpty()) {
            callback.onResult(null);
            return;
        }

        // All managers are notified about each window close, so pick the first one.
        RecentlyClosedEntriesManager manager = managers.iterator().next();

        // Move from static to instance method to simplify using inner classes.
        manager.getRecentlyClosedWindowInternal(instanceId, callback);
    }

    @VisibleForTesting
    public void getRecentlyClosedWindowInternal(
            int instanceId, JniOnceCallback<@Nullable RecentlyClosedWindowMetadata> callback) {
        // Look up recently closed windows.
        List<RecentlyClosedWindow> windows = getRecentlyClosedWindows();
        if (windows.isEmpty()) {
            callback.onResult(null);
            return;
        }

        // Look for the window.
        RecentlyClosedWindow window = null;
        if (instanceId == TabWindowManager.INVALID_WINDOW_ID) {
            // Use the first window. Entries are sorted by close time, most recently closed first.
            window = windows.get(0);
        } else {
            // Search for a window with matching instance id.
            for (RecentlyClosedWindow w : windows) {
                if (w.getInstanceId() == instanceId) {
                    window = w;
                    break;
                }
            }
        }

        // Return an error if no window was found.
        if (window == null) {
            callback.onResult(null);
            return;
        }

        // Milliseconds since UNIX epoch when this entry was created.
        final long timestamp = window.getTimestamp();

        // Get the window's instance ID in case we looked it up with instanceId == -1.
        final int windowInstanceId = window.getInstanceId();

        // Get the TabModelSelector for the closed window.
        TabModelSelector selector =
                TabWindowManagerSingleton.getInstance()
                        .getTabModelSelectorById(window.getInstanceId());
        if (selector == null) {
            callback.onResult(null);
            return;
        }

        // If the tab state is initialized, run the callback now. Post it as a task so it's
        // always async from the C++ side, which simplifies the calling code.
        if (selector.isTabStateInitialized()) {
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    () -> {
                        RecentlyClosedWindowMetadata result = new RecentlyClosedWindowMetadata();
                        result.tabModel = selector.getCurrentModel();
                        result.timestamp = timestamp;
                        result.instanceId = windowInstanceId;
                        callback.onResult(result);
                    });
            return;
        }

        // Otherwise wait for tab state to be initialized. The observer adds and removes itself.
        new TabStateInitializedObserver(selector, timestamp, windowInstanceId, callback);
    }

    /** Records when the user last reopened an entry picked from a recently closed list. */
    public static void recordReopen(Profile profile) {
        UserPrefs.get(profile)
                .setLong(
                        Pref.RECENTLY_CLOSED_LAST_REOPEN_TIME_UNIX_EPOCH_MILLIS,
                        TimeUtils.currentTimeMillis());
    }

    /**
     * Updates the list of recently closed entries by merging list of closed windows and closed
     * tabs/groups.
     */
    public void updateRecentlyClosedEntries() {
        RecentlyClosedTabManager recentlyClosedTabManager = mRecentlyClosedTabManager;
        if (recentlyClosedTabManager == null) return;
        List<RecentlyClosedEntry> sessionRecentlyClosedEntries =
                assumeNonNull(
                        recentlyClosedTabManager.getRecentlyClosedEntries(
                                getRecentlyClosedMaxEntry()));
        getRecentlyClosedTabsAndWindows(recentlyClosedTabManager, sessionRecentlyClosedEntries);

        if (mEntriesUpdatedCallback != null) {
            mEntriesUpdatedCallback.onResult(mRecentlyClosedEntries);
        }
    }

    /**
     * Restores a recently closed tab into the current regular tab model.
     *
     * @param tab The recently closed tab o be restored.
     * @param windowDisposition Indicating how to open the tab (new window, current tab, etc).
     */
    public void openRecentlyClosedTab(RecentlyClosedTab tab, int windowDisposition) {
        if (mRecentlyClosedTabManager == null) return;
        mRecentlyClosedTabManager.openRecentlyClosedTab(mRegularTabModel, tab, windowDisposition);
        recordReopen(mProfile);
    }

    /**
     * Finds a recently closed entry by its ID. This method iterates through the cached recently
     * closed entries to find the one with the matching ID. Use of this method is discouraged if you
     * have access to the {@link RecentlyClosedEntry} object directly.
     *
     * @param id The session ID of the tab/group, or the instance ID of the window.
     * @param isInstanceId True if searching for a window by instance ID, false otherwise.
     * @return The {@link RecentlyClosedEntry} if found, or null otherwise.
     */
    public @Nullable RecentlyClosedEntry findRecentlyClosedEntry(int id, boolean isInstanceId) {
        for (RecentlyClosedEntry entry : getRecentlyClosedEntries()) {
            if (isInstanceId) {
                if (entry instanceof RecentlyClosedWindow window && window.getInstanceId() == id) {
                    return window;
                }
            } else if (entry instanceof SessionRecentlyClosedEntry sessionEntry) {
                if (sessionEntry.getSessionId() == id) {
                    return sessionEntry;
                }
                // TODO(crbug.com/509065810): We might be able to make searching for tabs inside
                // groups faster by using a different path for tab groups. We have access to
                // both the parent group entry as well as the exact tab entry.
                // TODO(crbug.com/509065811): Consider adding an interface that allows us to call
                // {@link getTabs()} so that we can combine these blocks.
                if (sessionEntry instanceof TabGroupContainer container) {
                    for (RecentlyClosedTab tab : container.getTabs()) {
                        if (tab.getSessionId() == id) {
                            return tab;
                        }
                    }
                }
            }
        }
        return null;
    }

    /**
     * Opens a recently closed entry, delegating to the {@link MultiInstanceManager} if entry is a
     * window, otherwise delegating to {@link RecentlyClosedTabManager}.
     *
     * @param entry The entry (window, bulk event, or group) to be restored.
     */
    public void openRecentlyClosedEntry(RecentlyClosedEntry entry) {
        if (mRecentlyClosedTabManager == null) return;
        if (entry instanceof SessionRecentlyClosedEntry) {
            mRecentlyClosedTabManager.openRecentlyClosedEntry(mRegularTabModel, entry);
            recordReopen(mProfile);
        } else if (entry instanceof RecentlyClosedWindow closedWindow) {
            if (canRestoreWindow()) {
                mMultiInstanceManager.openWindow(
                        closedWindow.getInstanceId(), NewWindowAppSource.RECENT_TABS);
            } else {
                mMultiInstanceManager.showInstanceCreationLimitMessage();
            }
            recordReopen(mProfile);
        }
    }

    /**
     * Opens the most recently closed entry. If the entry is a {@link RecentlyClosedWindow} and max
     * number of instances already exists, this will restore the next most recently closed
     * non-window entry if it exists.
     *
     * <p>Note that we will not use {@link #getRecentlyClosedEntries()} to determine the most
     * recently closed entry. This is because we need to consider pending tab closures in addition
     * to closures managed by TabRestoreService and MultiInstanceManager.
     *
     * @param newWindowSource The {@link NewWindowAppSource} to track the source of window
     *     restoration, used for metrics.
     */
    public void openMostRecentlyClosedEntry(@NewWindowAppSource int newWindowSource) {
        if (mRecentlyClosedTabManager == null) return;
        RecentlyClosedEntriesManagerTrackerImpl tracker =
                RecentlyClosedEntriesManagerTrackerImpl.getInstance();
        if (tracker.shouldOpenMostRecentTabEntryNext()) {
            tracker.setOpenMostRecentTabEntryNext(false);
            mRegularTabModel.openMostRecentlyClosedEntry();
            return;
        }

        long mostRecentTabClosureTime = mRegularTabModel.getMostRecentClosureTime();
        List<RecentlyClosedWindow> recentlyClosedWindows = getRecentlyClosedWindows();

        boolean closedWindowExists = !recentlyClosedWindows.isEmpty();
        boolean closedTabEventExists = mostRecentTabClosureTime != TabModel.INVALID_TIMESTAMP;

        // Nothing to restore.
        if (!closedWindowExists && !closedTabEventExists) return;

        // Tab and window entries are both available for restoration.
        if (closedWindowExists && closedTabEventExists) {
            RecentlyClosedWindow mostRecentlyClosedWindow = recentlyClosedWindows.get(0);
            if (mostRecentlyClosedWindow.getTimestamp() >= mostRecentTabClosureTime
                    && canRestoreWindow()) {
                mMultiInstanceManager.openWindow(
                        mostRecentlyClosedWindow.getInstanceId(), newWindowSource);
                if (mostRecentTabClosureTime == 0) {
                    // Mark tab event with timestamp 0 as next most recent entry to open.
                    tracker.setOpenMostRecentTabEntryNext(true);
                }
            } else {
                mRegularTabModel.openMostRecentlyClosedEntry();
            }
            return;
        }

        // Only window entries are available for restoration.
        if (closedWindowExists && canRestoreWindow()) {
            RecentlyClosedWindow mostRecentlyClosedWindow = recentlyClosedWindows.get(0);
            mMultiInstanceManager.openWindow(
                    mostRecentlyClosedWindow.getInstanceId(), newWindowSource);
            return;
        }

        // Only tab entries are available for restoration.
        mRegularTabModel.openMostRecentlyClosedEntry();
    }

    /**
     * Sets the callback to be invoked when the list of recently closed entries has been updated.
     *
     * @param callback The {@link Callback} that will receive the updated list of {@link
     *     RecentlyClosedEntry} objects.
     */
    public void setEntriesUpdatedCallback(@Nullable Callback<List<RecentlyClosedEntry>> callback) {
        if (mRecentlyClosedTabManager == null) return;
        mEntriesUpdatedCallback = callback;
    }

    /** Clears the list of recently closed entries. */
    public void clearRecentlyClosedEntries() {
        if (mRecentlyClosedTabManager == null) return;
        List<InstanceInfo> instanceInfoList = mMultiInstanceManager.getRecentlyClosedInstances();
        List<Integer> instanceIds = new ArrayList<>();
        for (InstanceInfo instanceInfo : instanceInfoList) {
            instanceIds.add(instanceInfo.instanceId);
        }
        mMultiInstanceManager.closeWindows(instanceIds, CloseWindowAppSource.RECENT_TABS);
        mRecentlyClosedTabManager.clearRecentlyClosedEntries();
        clearTabListCache();
    }

    @VisibleForTesting
    public int getRecentlyClosedMaxEntry() {
        if (sMaxEntriesForTests != null) {
            return sMaxEntriesForTests;
        }
        return MAX_RECENTLY_CLOSED_TABS_AND_WINDOWS;
    }

    /**
     * Notifies relevant listeners (for e.g. Recent Tabs page) when windows are closed.
     *
     * @param windows The windows that were just closed.
     * @param isPermanentDeletion Whether the windows are permanently deleted. If {@code false}, the
     *     windows will be added as the most recently closed entries.
     */
    @VisibleForTesting
    public void onWindowsClosed(List<RecentlyClosedWindow> windows, boolean isPermanentDeletion) {
        if (mRecentlyClosedTabManager == null) return;
        // First, remove the entries from the current position in the list if they exist.
        List<Integer> instanceIds = new ArrayList<>(windows.size());
        for (RecentlyClosedWindow window : windows) {
            instanceIds.add(window.getInstanceId());
        }
        removeWindowEntries(instanceIds);

        // If inactive windows were explicitly closed by the user, add them to the top of the list.
        if (!isPermanentDeletion) {
            mRecentlyClosedEntries.addAll(0, windows);
        }

        // Remove the excess entries from the list, and clean up the storage.
        if (mRecentlyClosedEntries.size() > MAX_RECENTLY_CLOSED_TABS_AND_WINDOWS) {
            List<Integer> excessInstanceIds = new ArrayList<>();
            int excessSessionEntriesCount = 0;

            while (mRecentlyClosedEntries.size() > MAX_RECENTLY_CLOSED_TABS_AND_WINDOWS) {
                RecentlyClosedEntry excessEntry =
                        mRecentlyClosedEntries.remove(mRecentlyClosedEntries.size() - 1);
                if (excessEntry instanceof SessionRecentlyClosedEntry) {
                    excessSessionEntriesCount++;
                } else if (excessEntry instanceof RecentlyClosedWindow excessWindow) {
                    int excessId = excessWindow.getInstanceId();
                    excessInstanceIds.add(excessId);
                    mCachedTabsForClosedWindows.remove(excessId);
                }
            }

            if (excessSessionEntriesCount > 0) {
                mRecentlyClosedTabManager.clearLeastRecentlyUsedClosedEntries(
                        /* numToRemove= */ excessSessionEntriesCount);
            }
            if (excessInstanceIds.size() > 0) {
                mMultiInstanceManager.closeWindows(
                        excessInstanceIds, CloseWindowAppSource.RECENTLY_CLOSED_LIMIT_EXCEEDED);
            }

            assert mRecentlyClosedEntries.size() <= MAX_RECENTLY_CLOSED_TABS_AND_WINDOWS;
        }

        if (mEntriesUpdatedCallback != null) {
            mEntriesUpdatedCallback.onResult(mRecentlyClosedEntries);
        }

        if (mNativeUpdatedCallback != null) {
            mNativeUpdatedCallback.onResult(mProfile.getNativeBrowserContextPointer());
        }
    }

    /**
     * Notifies relevant listeners (for e.g. Recent Tabs page) when a window is restored.
     *
     * @param instanceId The id of the instance that was restored.
     */
    @VisibleForTesting
    public void onWindowRestored(int instanceId) {
        if (mRecentlyClosedTabManager == null) return;
        removeWindowEntries(Collections.singletonList(instanceId));
        mCachedTabsForClosedWindows.remove(instanceId);
        if (mEntriesUpdatedCallback != null) {
            mEntriesUpdatedCallback.onResult(mRecentlyClosedEntries);
        }

        if (mNativeUpdatedCallback != null) {
            mNativeUpdatedCallback.onResult(mProfile.getNativeBrowserContextPointer());
        }
    }

    private void removeWindowEntries(List<Integer> instanceIds) {
        mRecentlyClosedEntries.removeIf(
                entry ->
                        entry instanceof RecentlyClosedWindow window
                                && instanceIds.contains(window.getInstanceId()));
    }

    /**
     * Should be called when this object is no longer needed. Performs necessary listener tear down.
     */
    /* package */ void destroy() {
        if (mProfileObserver != null) {
            ProfileManager.removeObserver(mProfileObserver);
            mProfileObserver = null;
        }

        if (mRecentlyClosedTabManager != null) {
            mRecentlyClosedTabManager.destroy();
            mRecentlyClosedTabManager = null;
        }

        mEntriesUpdatedCallback = null;

        if (mNativeUpdatedCallback != null) {
            mNativeUpdatedCallback.destroy();
            mNativeUpdatedCallback = null;
        }
    }

    private void getRecentlyClosedTabsAndWindows(
            RecentlyClosedTabManager recentlyClosedTabManager,
            @Nullable List<RecentlyClosedEntry> recentlyClosedSessionEntries) {
        List<RecentlyClosedWindow> recentlyClosedWindows = getRecentlyClosedWindows();
        // Cleanup old session entries.
        recentlyClosedSessionEntries =
                removeInvalidSessionEntries(recentlyClosedTabManager, recentlyClosedSessionEntries);

        mRecentlyClosedEntries = new ArrayList<>();

        int windowEntrySize = recentlyClosedWindows.size();
        int sessionEntrySize = recentlyClosedSessionEntries.size();
        int windowCount = 0;
        int sessionEntryCount = 0;
        while (windowCount + sessionEntryCount < getRecentlyClosedMaxEntry()
                && (windowCount < windowEntrySize || sessionEntryCount < sessionEntrySize)) {
            RecentlyClosedEntry window = null;
            if (windowCount < windowEntrySize) {
                window = recentlyClosedWindows.get(windowCount);
            }

            RecentlyClosedEntry tab = null;
            if (sessionEntryCount < sessionEntrySize) {
                tab = recentlyClosedSessionEntries.get(sessionEntryCount);
            }

            assert window != null || tab != null;
            if (window == null) {
                mRecentlyClosedEntries.add(tab);
                sessionEntryCount++;
                continue;
            }

            if (tab == null) {
                mRecentlyClosedEntries.add(window);
                windowCount++;
                continue;
            }

            assumeNonNull(window);
            assumeNonNull(tab);

            long t1 = window.getTimestamp();
            long t2 = tab.getTimestamp();
            boolean isWindowNewer = t2 > 0 && t1 >= t2;
            if (isWindowNewer) {
                // Window is more recently closed than tab entry with a valid timestamp.
                mRecentlyClosedEntries.add(window);
                windowCount++;
            } else if (t2 > 0) {
                // Tab entry with a valid timestamp is more recently closed than the window.
                mRecentlyClosedEntries.add(tab);
                sessionEntryCount++;
            } else {
                // Tab entry timestamp is 0. Examine next tab entry.
                if (sessionEntryCount + 1 < sessionEntrySize) {
                    RecentlyClosedEntry nextTab =
                            recentlyClosedSessionEntries.get(sessionEntryCount + 1);

                    long t3 = nextTab.getTimestamp();
                    boolean isNextTabNewer = t3 > 0 && t3 >= t1;
                    if (isNextTabNewer) {
                        // Prioritize tab entry with timestamp = 0, since next tab entry is more
                        // recent than the most recently closed window.
                        mRecentlyClosedEntries.add(tab);
                        sessionEntryCount++;
                        continue;
                    }
                }

                // If the next tab is not available OR is not more recently closed than the most
                // recently closed window OR has a timestamp of 0 then add both the most recently
                // closed window and the tab entry with timestamp 0.
                mRecentlyClosedEntries.add(window);
                windowCount++;
                if (windowCount + sessionEntryCount < getRecentlyClosedMaxEntry()) {
                    // Add tab entry with timestamp = 0 if within limit.
                    mRecentlyClosedEntries.add(tab);
                    sessionEntryCount++;
                }
            }
        }

        // Clean up the excess least recently used entries.
        if (windowCount < windowEntrySize) {
            List<Integer> instanceIdsToClose = new ArrayList<>();
            for (int i = windowCount; i < recentlyClosedWindows.size(); i++) {
                instanceIdsToClose.add(recentlyClosedWindows.get(i).getInstanceId());
            }
            mMultiInstanceManager.closeWindows(
                    instanceIdsToClose, CloseWindowAppSource.RECENT_TABS);
        }
        if (sessionEntryCount < sessionEntrySize) {
            recentlyClosedTabManager.clearLeastRecentlyUsedClosedEntries(
                    /* numToRemove= */ sessionEntrySize - sessionEntryCount);
        }
    }

    /* Removes session entries whose retention period has expired and clears them from storage. */
    private List<RecentlyClosedEntry> removeInvalidSessionEntries(
            RecentlyClosedTabManager recentlyClosedTabManager,
            @Nullable List<RecentlyClosedEntry> sessionEntries) {
        if (sessionEntries == null) return new ArrayList<>();
        int currentIndex = 0;
        int size = sessionEntries.size();
        while (currentIndex < size) {
            long timestampMs = sessionEntries.get(currentIndex).getTimestamp();
            if (timestampMs > 0 && (TimeUtils.currentTimeMillis() - timestampMs) > SIX_MONTHS_MS) {
                break;
            }
            currentIndex++;
        }

        // Clear the current and all subsequent entries since their retention period has expired.
        if (currentIndex < size) {
            recentlyClosedTabManager.clearLeastRecentlyUsedClosedEntries(size - currentIndex);
        }

        return sessionEntries.subList(0, currentIndex);
    }

    private List<RecentlyClosedWindow> getRecentlyClosedWindows() {
        List<InstanceInfo> instanceInfoList = mMultiInstanceManager.getRecentlyClosedInstances();
        List<RecentlyClosedWindow> recentlyClosedWindows = new ArrayList<>();

        for (InstanceInfo info : instanceInfoList) {
            assert info.closureTime > 0 : "Expected a valid window closure time.";
            recentlyClosedWindows.add(
                    new RecentlyClosedWindow(
                            info.closureTime,
                            info.instanceId,
                            info.url,
                            info.customTitle,
                            info.title,
                            info.tabCount));
        }
        return recentlyClosedWindows;
    }

    private static boolean canRestoreWindow() {
        int instanceCount = MultiWindowUtils.getInstanceCount(PersistedInstanceType.ACTIVE);
        int instanceLimit = MultiWindowUtils.getMaxInstances();
        return instanceCount < instanceLimit;
    }

    /**
     * Returns the list of tabs that were in the given closed window.
     *
     * @param window The recently closed window to query tabs for.
     * @return A list of {@link RecentlyClosedTab}s that were in the window.
     */
    public List<RecentlyClosedTab> getTabsForClosedWindow(RecentlyClosedWindow window) {
        int instanceId = window.getInstanceId();
        List<RecentlyClosedTab> cachedTabs = mCachedTabsForClosedWindows.get(instanceId);
        if (cachedTabs != null) {
            return cachedTabs;
        }

        // Fallback to synchronous I/O if cache is cold. It's not ideal to perform I/O on UI thread,
        // but this should seldom happen.
        List<ClosedWindowTabInfo> infoList;
        try (StrictModeContext ignored = StrictModeContext.allowDiskReads()) {
            infoList = TabPersistentStoreImpl.getTabListForClosedWindow(instanceId);
        }
        List<RecentlyClosedTab> tabs = convertClosedWindowTabInfoList(window, infoList);
        mCachedTabsForClosedWindows.put(instanceId, tabs);

        return tabs;
    }

    /**
     * Triggers an async pre-fetch of the tabs for the given closed window.
     *
     * @param window The closed window to pre-fetch tabs for.
     */
    public void preFetchTabsForWindow(RecentlyClosedWindow window) {
        int instanceId = window.getInstanceId();
        if (mCachedTabsForClosedWindows.containsKey(instanceId)) {
            return;
        }

        mCachedTabsForClosedWindows.put(instanceId, null);
        TabPersistentStoreImpl.getTabListForClosedWindow(
                instanceId,
                (infoList) -> {
                    if (!mCachedTabsForClosedWindows.containsKey(instanceId)
                            || mCachedTabsForClosedWindows.get(instanceId) != null) {
                        return;
                    }
                    List<RecentlyClosedTab> tabs = convertClosedWindowTabInfoList(window, infoList);
                    mCachedTabsForClosedWindows.put(instanceId, tabs);
                });
    }

    private List<RecentlyClosedTab> convertClosedWindowTabInfoList(
            RecentlyClosedWindow window, List<ClosedWindowTabInfo> infoList) {
        List<RecentlyClosedTab> tabs = new ArrayList<>();
        for (ClosedWindowTabInfo info : infoList) {
            // Use the active tab's title if this tab was the active one when the window was closed,
            // otherwise use the tab's URL to display a fallback from TitleUtil.
            String title = info.isActive ? window.getActiveTabTitle() : "";
            title = TitleUtil.getTitleForDisplay(title, info.url);

            tabs.add(
                    new RecentlyClosedTab(
                            info.id,
                            window.getTimestamp(),
                            title,
                            info.url,
                            /* tabGroupId= */ null));
        }
        return tabs;
    }

    /** Clears the cached tab lists for closed windows. */
    public void clearTabListCache() {
        mCachedTabsForClosedWindows.clear();
    }

    public static void setRecentlyClosedTabManagerForTests(
            @Nullable RecentlyClosedTabManager manager) {
        RecentlyClosedTabManager oldValue = sRecentlyClosedTabManagerForTests;
        sRecentlyClosedTabManagerForTests = manager;
        ResettersForTesting.register(() -> sRecentlyClosedTabManagerForTests = oldValue);
    }

    public static void setMaxEntriesForTests(int maxEntries) {
        sMaxEntriesForTests = maxEntries;
        ResettersForTesting.register(() -> sMaxEntriesForTests = null);
    }
}
