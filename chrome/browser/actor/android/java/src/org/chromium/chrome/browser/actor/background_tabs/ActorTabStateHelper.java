// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.background_tabs;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.UserData;
import org.chromium.base.UserDataHost;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorUtils;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingCaller;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabDelegateFactory;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabIdManager;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateAttributes;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncUtils;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Manages tab detachment and transitions from physical activities to offscreen background
 * rendering.
 */
@NullMarked
public class ActorTabStateHelper {
    private static final class BackgroundOffscreenHold implements UserData {
        private static final Class<BackgroundOffscreenHold> USER_DATA_KEY =
                BackgroundOffscreenHold.class;

        private final OffscreenRenderingManager.Hold mHold;

        BackgroundOffscreenHold(OffscreenRenderingManager.Hold hold) {
            mHold = hold;
        }

        @Override
        public void destroy() {
            mHold.close();
        }
    }

    private static final class PipOffscreenHold implements UserData {
        private static final Class<PipOffscreenHold> USER_DATA_KEY = PipOffscreenHold.class;

        private final OffscreenRenderingManager.Hold mHold;

        PipOffscreenHold(OffscreenRenderingManager.Hold hold) {
            mHold = hold;
        }

        @Override
        public void destroy() {
            mHold.close();
        }
    }

    private ActorTabStateHelper() {}

    /**
     * Identifies, detaches, and returns tabs running active tasks from the given selector as
     * background sessions with a specified window ID. For a running task that has no owned tabs
     * yet, at most one pinned Glic context tab is detached (preferring the selected tab if pinned,
     * or the sole pinned tab).
     *
     * @param selector The TabModelSelector of the stopping activity.
     * @param windowId The window ID where the selector is located.
     * @param onTabDetaching Callback invoked for each tab before it is removed from the TabModel,
     *     e.g. to start offscreen rendering.
     * @return A list of prepared BackgroundSession objects.
     */
    public static List<BackgroundSession> detachActiveBackgroundSessions(
            TabModelSelector selector, int windowId, Callback<Tab> onTabDetaching) {
        ThreadUtils.assertOnUiThread();
        TabModel model = selector.getModel(/* incognito= */ false);
        ActorKeyedService service = getActorKeyedService(model);

        if (model == null || service == null || service.getActiveTasksCount() == 0) {
            return Collections.emptyList();
        }

        return findAndDetachActiveSessions(model, service, windowId, onTabDetaching);
    }

    /** Acquires a background-actuation offscreen rendering hold for {@code tab}. */
    public static void acquireOffscreenHold(Tab tab, int width, int height) {
        ThreadUtils.assertOnUiThread();
        if (tab.isDestroyed()) {
            return;
        }
        UserDataHost host = tab.getUserDataHost();
        if (host == null) {
            return;
        }
        BackgroundOffscreenHold existing = host.getUserData(BackgroundOffscreenHold.USER_DATA_KEY);
        if (existing != null) {
            if (existing.mHold.isActive()) {
                return;
            }
            host.removeUserData(BackgroundOffscreenHold.USER_DATA_KEY).destroy();
        }
        WebContents webContents = tab.getWebContents();
        if (webContents == null || webContents.isDestroyed()) {
            return;
        }
        OffscreenRenderingManager.Hold hold =
                OffscreenRenderingManager.getInstance()
                        .acquire(
                                webContents,
                                width,
                                height,
                                OffscreenRenderingCaller.ACTOR_BACKGROUND);
        if (hold != null) {
            if (tab.isDestroyed()) {
                hold.close();
                return;
            }
            BackgroundOffscreenHold current =
                    host.getUserData(BackgroundOffscreenHold.USER_DATA_KEY);
            host.setUserData(
                    BackgroundOffscreenHold.USER_DATA_KEY, new BackgroundOffscreenHold(hold));
            if (current != null) {
                current.destroy();
            }
        }
    }

    /** Releases the background-actuation offscreen rendering hold for {@code tab}, if any. */
    public static void releaseOffscreenHold(Tab tab) {
        ThreadUtils.assertOnUiThread();
        if (tab.isDestroyed()) {
            return;
        }
        UserDataHost host = tab.getUserDataHost();
        if (host == null) {
            return;
        }
        BackgroundOffscreenHold existing = host.getUserData(BackgroundOffscreenHold.USER_DATA_KEY);
        if (existing != null) {
            host.removeUserData(BackgroundOffscreenHold.USER_DATA_KEY);
            existing.destroy();
        }
    }

    /**
     * Acquires a PiP offscreen rendering hold for {@code tab}, replacing any existing PiP hold
     * after the new hold is acquired so the offscreen compositor stays warm.
     */
    public static void acquirePipOffscreenHold(Tab tab, int width, int height) {
        ThreadUtils.assertOnUiThread();
        if (tab.isDestroyed()) {
            return;
        }
        UserDataHost host = tab.getUserDataHost();
        if (host == null) {
            return;
        }
        PipOffscreenHold previous = host.getUserData(PipOffscreenHold.USER_DATA_KEY);
        WebContents webContents = tab.getWebContents();
        OffscreenRenderingManager.Hold newHold = null;
        if (webContents != null && !webContents.isDestroyed()) {
            newHold =
                    OffscreenRenderingManager.getInstance()
                            .acquire(
                                    webContents, width, height, OffscreenRenderingCaller.ACTOR_PIP);
        }
        if (tab.isDestroyed()) {
            if (newHold != null) {
                newHold.close();
            }
            return;
        }
        if (newHold != null) {
            PipOffscreenHold current = host.getUserData(PipOffscreenHold.USER_DATA_KEY);
            host.setUserData(PipOffscreenHold.USER_DATA_KEY, new PipOffscreenHold(newHold));
            if (current != null && current != previous) {
                current.destroy();
            }
        } else if (previous != null
                && host.getUserData(PipOffscreenHold.USER_DATA_KEY) == previous) {
            host.removeUserData(PipOffscreenHold.USER_DATA_KEY);
        }
        if (previous != null) {
            previous.destroy();
        }
    }

    /** Releases the PiP offscreen rendering hold for {@code tab}, if any. */
    public static void releasePipOffscreenHold(Tab tab) {
        ThreadUtils.assertOnUiThread();
        if (tab.isDestroyed()) {
            return;
        }
        UserDataHost host = tab.getUserDataHost();
        if (host == null) {
            return;
        }
        PipOffscreenHold existing = host.getUserData(PipOffscreenHold.USER_DATA_KEY);
        if (existing != null) {
            host.removeUserData(PipOffscreenHold.USER_DATA_KEY);
            existing.destroy();
        }
    }

    /**
     * Iterates over tabs in the model, matches any active tasks (including at most one pinned Glic
     * context tab for running tasks without owned tabs), and performs transitions. Only creates and
     * populates sessions for tabs whose placeholders were inserted correctly.
     */
    private static List<BackgroundSession> findAndDetachActiveSessions(
            TabModel model, ActorKeyedService service, int windowId, Callback<Tab> onTabDetaching) {
        // TODO: Support tabs associated with multiple active tasks. For now, map each tab to
        // the first active task found in iteration order.
        Map<Integer, Integer> activeTabIdToTaskId = new HashMap<>();
        List<ActorTask> runningTablessTasks = new ArrayList<>();
        for (ActorTask task : service.getActiveTasks()) {
            if (task.isCompleted()) continue;
            Set<Integer> tabs = task.getTabs();
            if (!tabs.isEmpty()) {
                for (int tabId : tabs) {
                    activeTabIdToTaskId.putIfAbsent(tabId, task.getId());
                }
            } else {
                // Skip headless tasks without promoted tabs; do not create background sessions for
                // them since their offscreen lifecycle is managed natively by
                // HeadlessWebContentsManager.
                if (!task.isExperimentalTriggering()
                        && !task.hasHeadlessSurface()
                        && ActorUtils.isRunningState(task.getState())) {
                    runningTablessTasks.add(task);
                }
            }
        }

        // Detach at most one pinned context tab per running tab-less task: explicit task.getTabs()
        // ownership always wins, and extra pinned tabs would stay offscreen if the task opens a new
        // tab and leak in ActorBackgroundActuationManager.destroy() (which only stops the last
        // active tab).
        if (!runningTablessTasks.isEmpty()) {
            int selectedTabId = TabModelUtils.getCurrentTabId(model);
            for (ActorTask task : runningTablessTasks) {
                Set<Integer> pinnedTabs = task.getGlicPinnedTabs();
                if (pinnedTabs.isEmpty()) continue;
                if (selectedTabId != Tab.INVALID_TAB_ID && pinnedTabs.contains(selectedTabId)) {
                    activeTabIdToTaskId.putIfAbsent(selectedTabId, task.getId());
                } else if (pinnedTabs.size() == 1) {
                    activeTabIdToTaskId.putIfAbsent(pinnedTabs.iterator().next(), task.getId());
                }
            }
        }

        if (activeTabIdToTaskId.isEmpty()) {
            return Collections.emptyList();
        }

        List<BackgroundSession> sessions = new ArrayList<>();
        TabGroupSyncService syncService = getTabGroupSyncService(model);

        for (Tab originalTab : TabModelUtils.convertTabListToListOfTabs(model)) {
            if (originalTab == null) continue;

            Integer taskId = activeTabIdToTaskId.get(originalTab.getId());
            if (taskId == null) continue;

            int originalIndex = model.indexOf(originalTab);
            boolean wasActive =
                    model.isActiveModel() && TabModelUtils.getCurrentTab(model) == originalTab;

            setTabGroupSyncPaused(syncService, /* isPaused= */ true);
            Tab placeholderTab;
            try {
                placeholderTab = createAndInsertPlaceholder(originalTab, model);
                if (placeholderTab != null) {
                    updateTabGroupSyncMapping(
                            syncService, model, originalTab, placeholderTab.getId());
                    if (wasActive) {
                        int placeholderIndex = model.indexOf(placeholderTab);
                        if (placeholderIndex != TabModel.INVALID_TAB_INDEX) {
                            model.setIndex(placeholderIndex, TabSelectionType.FROM_EXIT);
                        }
                    }
                }
            } finally {
                setTabGroupSyncPaused(syncService, /* isPaused= */ false);
            }

            if (placeholderTab == null) {
                continue;
            }

            BackgroundSession.BackgroundTabData tabData =
                    new BackgroundSession.BackgroundTabData(
                            originalTab, placeholderTab.getId(), originalIndex, windowId);
            BackgroundSession session = BackgroundSession.getSessionForTask(sessions, taskId);
            if (session != null) {
                session.addTabData(tabData);
            } else {
                sessions.add(new BackgroundSession(tabData, taskId));
            }
            // TODO(crbug.com/565409746): Ensure tabs for tasks that are in the PAUSED or
            // NEEDS_USER_ATTENTION state are not moved to offscreen rendering.
            onTabDetaching.onResult(originalTab);

            setTabGroupSyncPaused(syncService, /* isPaused= */ true);
            try {
                // TODO(b/544014273) : Consider canceling the task if detaching tab was not
                // successful
                model.getTabRemover().removeTab(originalTab, /* allowDialog= */ false);
            } finally {
                setTabGroupSyncPaused(syncService, /* isPaused= */ false);
            }
        }

        return sessions;
    }

    /**
     * Returns the {@link ActorKeyedService} instance for the profile associated with the model.
     *
     * @param model The {@link TabModel} to query for profile.
     * @return The {@link ActorKeyedService} instance, or null if not available.
     */
    public static @Nullable ActorKeyedService getActorKeyedServiceForTesting(
            @Nullable TabModel model) {
        return getActorKeyedService(model);
    }

    /**
     * Creates and inserts a dormant placeholder tab in the TabModel at the index immediately
     * following the original tab, duplicating its visual properties and state.
     */
    public static @Nullable Tab createAndInsertPlaceholder(Tab originalTab, TabModel model) {
        ThreadUtils.assertOnUiThread();

        int originalIndex = model.indexOf(originalTab);
        if (originalIndex == TabModel.INVALID_TAB_INDEX) return null;

        TabCreator tabCreator = model.getTabCreator();

        TabState originalState = TabStateExtractor.from(originalTab);
        if (originalState == null) return null;

        int placeholderId = TabIdManager.getInstance().generateValidId(Tab.INVALID_TAB_ID);

        Tab placeholderTab =
                tabCreator.createFrozenTab(
                        originalState,
                        placeholderId,
                        originalIndex + 1,
                        TabLaunchType.FROM_RESTORE);

        if (placeholderTab != null) {
            transferGroupAndPinState(originalTab, placeholderTab, model, originalIndex);
        }

        return placeholderTab;
    }

    /**
     * Prepares a live background tab for foreground display by stopping offscreen rendering and
     * updating its window and delegate factory attachments.
     *
     * @param tab The {@link Tab} to prepare.
     * @param window The target foreground {@link WindowAndroid}.
     * @param tabDelegateFactory The delegate factory for the target window.
     */
    public static void stopOffscreenAndAttachToWindow(
            Tab tab,
            @Nullable WindowAndroid window,
            @Nullable TabDelegateFactory tabDelegateFactory) {
        ThreadUtils.assertOnUiThread();
        releaseOffscreenHold(tab);
        releasePipOffscreenHold(tab);
        if (window != null && tabDelegateFactory != null) {
            tab.updateAttachment(window, tabDelegateFactory);
        }
    }

    /**
     * Symmetrically transfers the grouping and pinning properties from a source tab to a
     * destination tab within the TabModel.
     */
    public static void transferGroupAndPinState(
            Tab sourceTab, Tab destinationTab, TabModel model, int sourceIndex) {
        ThreadUtils.assertOnUiThread();

        if (sourceTab.getIsPinned()) {
            model.pinTab(destinationTab.getId(), /* showUngroupDialog= */ false);
            model.moveTab(destinationTab.getId(), sourceIndex + 1);
        }

        TabGroupId tabGroupId = sourceTab.getTabGroupId();
        if (tabGroupId != null) {
            int indexInGroup = model.getIndexOfTabInGroup(sourceTab);
            model.mergeListOfTabsToExistingGroup(
                    Collections.singletonList(destinationTab),
                    tabGroupId,
                    indexInGroup + 1,
                    TabGroupMergeNotificationType.DONT_NOTIFY);
        }
    }

    private static @Nullable ActorKeyedService getActorKeyedService(@Nullable TabModel model) {
        if (model == null) return null;
        Profile profile = model.getProfile();
        if (profile == null) return null;
        return ActorKeyedServiceFactory.getForProfile(profile.getOriginalProfile());
    }

    // TODO(crbug.com/558754457): Clean up TabGroupSync coordination and decouple Actor
    // from TabGroupSyncService by attaching a UserData marker during restore.
    public static @Nullable TabGroupSyncService getTabGroupSyncService(@Nullable TabModel model) {
        if (!ActorUtils.isTabGroupSyncHandlingEnabled()) {
            return null;
        }
        if (model == null) return null;
        Profile profile = model.getProfile();
        if (profile == null || profile.isOffTheRecord()) {
            return null;
        }
        try {
            if (!TabGroupSyncFeatures.isTabGroupSyncEnabled(profile)) {
                return null;
            }
            return TabGroupSyncServiceFactory.getForProfile(profile);
        } catch (RuntimeException | UnsatisfiedLinkError e) {
            return null;
        }
    }

    /**
     * Sets whether local observation mode for {@link TabGroupSyncService} is paused. Pausing local
     * observation prevents transient tab swaps (like placeholder replacement) from triggering sync
     * deletions or mutations to remote devices.
     *
     * @param syncService The {@link TabGroupSyncService}, or null.
     * @param isPaused True to pause sync observation; false to resume.
     */
    public static void setTabGroupSyncPaused(
            @Nullable TabGroupSyncService syncService, boolean isPaused) {
        if (syncService != null && ActorUtils.isTabGroupSyncHandlingEnabled()) {
            syncService.setLocalObservationMode(!isPaused);
        }
    }

    /**
     * Updates the local Tab ID mapping in {@link TabGroupSyncService} when an in-group tab is
     * swapped with another tab (e.g. placeholder tab replacing original tab, or vice versa).
     *
     * <p>Synced tab groups identify tabs by a persistent sync ID (GUID). On Android, this sync ID
     * is mapped to a local integer tab ID. When an acting tab is swapped with a placeholder tab,
     * its local tab ID changes while representing the same logical tab in the synced group. Without
     * updating this local ID mapping, TabGroupSync would interpret the removal of the old tab ID as
     * a user deletion and propagate that deletion to other synced devices, followed by adding a
     * duplicate tab for the new ID.
     *
     * @param syncService The {@link TabGroupSyncService} instance, or null.
     * @param model The {@link TabModel} containing the tab group.
     * @param sourceTab The tab currently mapped in the sync group.
     * @param destinationTabId The new local tab ID to associate with the existing sync ID.
     */
    public static void updateTabGroupSyncMapping(
            @Nullable TabGroupSyncService syncService,
            TabModel model,
            Tab sourceTab,
            int destinationTabId) {
        if (syncService == null || !ActorUtils.isTabGroupSyncHandlingEnabled()) return;
        LocalTabGroupId localTabGroupId = TabGroupSyncUtils.getLocalTabGroupId(sourceTab);
        if (localTabGroupId == null || !model.containsTabGroup(localTabGroupId.tabGroupId)) {
            return;
        }

        SavedTabGroup savedGroup = syncService.getGroup(localTabGroupId);
        if (savedGroup == null) return;

        for (SavedTabGroupTab savedTab : savedGroup.savedTabs) {
            if (savedTab.localId != null
                    && savedTab.localId == sourceTab.getId()
                    && savedTab.syncId != null) {
                syncService.updateLocalTabId(localTabGroupId, savedTab.syncId, destinationTabId);
                break;
            }
        }
    }

    /**
     * Restores a background session tab to the foreground {@link TabModel}, stopping offscreen
     * rendering, updating window attachment, transferring grouping and pinning properties, and
     * destroying any existing placeholder tab.
     */
    public static void restoreSessionTabToForeground(
            Tab originalTab,
            @TabId int placeholderTabId,
            int originalTabIndex,
            TabModel model,
            WindowAndroid window,
            TabDelegateFactory tabDelegateFactory) {
        stopOffscreenAndAttachToWindow(originalTab, window, tabDelegateFactory);

        if (model.getTabById(originalTab.getId()) != null) {
            return;
        }

        if (model.indexOf(originalTab) == TabModel.INVALID_TAB_INDEX) {
            Tab placeholderTab =
                    placeholderTabId != Tab.INVALID_TAB_ID
                            ? model.getTabById(placeholderTabId)
                            : null;

            int targetIndex;
            boolean wasActive = false;

            if (placeholderTab != null) {
                targetIndex = model.indexOf(placeholderTab);
                assert targetIndex != TabModel.INVALID_TAB_INDEX;
                wasActive = TabModelUtils.getCurrentTab(model) == placeholderTab;
            } else {
                int modelCount = model.getCount();
                targetIndex =
                        originalTabIndex != TabModel.INVALID_TAB_INDEX
                                ? Math.min(originalTabIndex, modelCount)
                                : modelCount;
            }

            TabGroupSyncService syncService = getTabGroupSyncService(model);
            setTabGroupSyncPaused(syncService, /* isPaused= */ true);
            try {
                model.addTab(
                        originalTab,
                        targetIndex,
                        TabLaunchType.FROM_RESTORE,
                        TabCreationState.LIVE_IN_FOREGROUND);

                if (placeholderTab != null) {
                    transferGroupAndPinState(placeholderTab, originalTab, model, targetIndex);
                    updateTabGroupSyncMapping(
                            syncService, model, placeholderTab, originalTab.getId());
                    model.getTabRemover().removeTab(placeholderTab, /* allowDialog= */ false);
                    placeholderTab.destroy();

                    if (wasActive) {
                        TabModelUtils.setIndex(model, model.indexOf(originalTab));
                    }
                }
            } finally {
                setTabGroupSyncPaused(syncService, /* isPaused= */ false);
            }
        }
    }

    /**
     * Removes and destroys a placeholder tab from the TabModel if it exists.
     *
     * @param model The {@link TabModel} containing the placeholder tab.
     * @param placeholderTabId The tab ID of the placeholder tab to remove.
     */
    public static void removePlaceholderTab(@Nullable TabModel model, @TabId int placeholderTabId) {
        if (model == null || placeholderTabId == Tab.INVALID_TAB_ID) return;
        Tab placeholder = model.getTabById(placeholderTabId);
        if (placeholder != null) {
            model.getTabRemover().removeTab(placeholder, /* allowDialog= */ false);
            if (!placeholder.isDestroyed()) {
                placeholder.destroy();
            }
        }
    }

    /**
     * Selects the tab if it is already present in the TabModelSelector and ensures the browsing
     * layout is shown.
     *
     * @param selector The {@link TabModelSelector} to act on.
     * @param layoutManager The {@link LayoutManager} for switching layouts.
     * @param tabId The ID of the tab to select.
     * @return The selected {@link Tab}, or null if not found.
     */
    public static @Nullable Tab selectTabAndShow(
            @Nullable TabModelSelector selector, @Nullable LayoutManager layoutManager, int tabId) {
        if (selector == null) return null;
        Tab target = selector.getTabById(tabId);
        if (target == null || target.isClosing() || target.isDestroyed()) return null;
        selector.selectModel(target.isIncognito());
        TabModel model = selector.getModel(target.isIncognito());
        if (model != null) {
            TabModelUtils.setIndex(model, model.indexOf(target));
        }
        showBrowsingLayoutIfHubShowingOrPending(layoutManager);
        return target;
    }

    /**
     * Shows the browsing layout if the Hub is visible or queued to show next, so a routed tab is
     * not left behind the Hub.
     *
     * @param layoutManager The {@link LayoutManager} for switching layouts.
     */
    public static void showBrowsingLayoutIfHubShowingOrPending(
            @Nullable LayoutManager layoutManager) {
        if (layoutManager == null) return;
        // Closing the last regular tab queues the Hub behind the hiding browsing layout until the
        // next frame, so isLayoutVisible() alone misses it and the Hub would cover the routed tab.
        if (layoutManager.isLayoutVisible(LayoutType.HUB)
                || layoutManager.getNextLayoutType() == LayoutType.HUB) {
            layoutManager.showLayout(LayoutType.BROWSING, /* animate= */ false);
        }
    }

    /**
     * Listens for the tab with the specified ID to be added to the {@link TabModelSelector}, and
     * selects it once added. Automatically cleans up the observer when the tab is added or when tab
     * state initialization completes.
     *
     * @param selector The {@link TabModelSelector} to act on.
     * @param layoutManager The {@link LayoutManager} for switching layouts.
     * @param tabId The ID of the tab to select when added.
     * @param onTabSelected Optional callback invoked with the selected tab once added and shown, or
     *     with null if initialization completes and the tab was not found.
     * @param routingSource The {@link ActorForegroundServiceController.ActorRoutingSource} for the
     *     routing intent; notification-specific fetch status metrics are recorded only for {@link
     *     ActorForegroundServiceController.ActorRoutingSource#NOTIFICATION}.
     */
    public static void listenAndSelectTabOnAdded(
            @Nullable TabModelSelector selector,
            @Nullable LayoutManager layoutManager,
            int tabId,
            @Nullable Callback<@Nullable Tab> onTabSelected,
            @ActorForegroundServiceController.ActorRoutingSource int routingSource) {
        if (tabId == Tab.INVALID_TAB_ID) {
            maybeRecordNotificationFetchTabIdStatus(
                    routingSource, ActorMetrics.ActorFetchTabIdStatus.INVALID_ID);
            if (onTabSelected != null) {
                onTabSelected.onResult(null);
            }
            return;
        }
        if (selector == null) {
            maybeRecordNotificationFetchTabIdStatus(
                    routingSource, ActorMetrics.ActorFetchTabIdStatus.TAB_NOT_FOUND);
            if (onTabSelected != null) {
                onTabSelected.onResult(null);
            }
            return;
        }
        Tab existingTab = selector.getTabById(tabId);
        if (existingTab != null) {
            if (existingTab.isClosing() || existingTab.isDestroyed()) {
                maybeRecordNotificationFetchTabIdStatus(
                        routingSource, ActorMetrics.ActorFetchTabIdStatus.TAB_CLOSED);
                if (onTabSelected != null) {
                    onTabSelected.onResult(null);
                }
                return;
            }
            Tab target = selectTabAndShow(selector, layoutManager, tabId);
            maybeRecordNotificationFetchTabIdStatus(
                    routingSource,
                    target != null
                            ? ActorMetrics.ActorFetchTabIdStatus.SUCCESS
                            : ActorMetrics.ActorFetchTabIdStatus.TAB_NOT_FOUND);
            if (onTabSelected != null) {
                onTabSelected.onResult(target);
            }
            return;
        }
        boolean wasTabStateInitialized = selector.isTabStateInitialized();
        boolean isColdStart = !wasTabStateInitialized;
        long startTimeMs = TimeUtils.uptimeMillis();
        AtomicBoolean isCompleted = new AtomicBoolean(false);
        TabModelSelectorTabModelObserver observer =
                new TabModelSelectorTabModelObserver(selector) {
                    @Override
                    public void didAddTab(
                            Tab tab,
                            @TabLaunchType int type,
                            @TabCreationState int creationState,
                            boolean markedForSelection) {
                        if (isCompleted.get()) return;
                        if (tab.getId() == tabId) {
                            if (tab.isClosing() || tab.isDestroyed()) {
                                destroy();
                                completeTabSelectionOnce(
                                        isCompleted,
                                        onTabSelected,
                                        /* selected= */ null,
                                        ActorMetrics.ActorFetchTabIdStatus.TAB_CLOSED,
                                        startTimeMs,
                                        isColdStart,
                                        routingSource);
                                return;
                            }
                            Tab selected = selectTabAndShow(selector, layoutManager, tabId);
                            destroy();
                            completeTabSelectionOnce(
                                    isCompleted,
                                    onTabSelected,
                                    selected,
                                    selected != null
                                            ? ActorMetrics.ActorFetchTabIdStatus.SUCCESS
                                            : ActorMetrics.ActorFetchTabIdStatus.TAB_NOT_FOUND,
                                    startTimeMs,
                                    isColdStart,
                                    routingSource);
                        }
                    }
                };
        TabModelUtils.runOnTabStateInitialized(
                selector,
                (unused) -> {
                    if (isCompleted.get()) return;
                    Tab tab = selector.getTabById(tabId);
                    if (tab != null) {
                        if (tab.isClosing() || tab.isDestroyed()) {
                            observer.destroy();
                            completeTabSelectionOnce(
                                    isCompleted,
                                    onTabSelected,
                                    /* selected= */ null,
                                    ActorMetrics.ActorFetchTabIdStatus.TAB_CLOSED,
                                    startTimeMs,
                                    isColdStart,
                                    routingSource);
                            return;
                        }
                        Tab selected = selectTabAndShow(selector, layoutManager, tabId);
                        observer.destroy();
                        completeTabSelectionOnce(
                                isCompleted,
                                onTabSelected,
                                selected,
                                selected != null
                                        ? ActorMetrics.ActorFetchTabIdStatus.SUCCESS
                                        : ActorMetrics.ActorFetchTabIdStatus.TAB_NOT_FOUND,
                                startTimeMs,
                                isColdStart,
                                routingSource);
                        return;
                    }
                    // Background tab restoration runs on tab state initialized as well. Post a task
                    // to allow background restoration callbacks to finish adding the tab before
                    // destroying this observer.
                    PostTask.postTask(
                            TaskTraits.UI_DEFAULT,
                            () -> {
                                if (isCompleted.get()) return;
                                Tab postedTab = selector.getTabById(tabId);
                                Tab selected = null;
                                @ActorMetrics.ActorFetchTabIdStatus int status;
                                if (postedTab != null) {
                                    if (postedTab.isClosing() || postedTab.isDestroyed()) {
                                        status = ActorMetrics.ActorFetchTabIdStatus.TAB_CLOSED;
                                    } else {
                                        selected = selectTabAndShow(selector, layoutManager, tabId);
                                        status =
                                                selected != null
                                                        ? ActorMetrics.ActorFetchTabIdStatus.SUCCESS
                                                        : ActorMetrics.ActorFetchTabIdStatus
                                                                .TAB_NOT_FOUND;
                                    }
                                } else {
                                    status =
                                            wasTabStateInitialized
                                                    ? ActorMetrics.ActorFetchTabIdStatus
                                                            .TAB_NOT_FOUND
                                                    : ActorMetrics.ActorFetchTabIdStatus.TIMEOUT;
                                }
                                observer.destroy();
                                completeTabSelectionOnce(
                                        isCompleted,
                                        onTabSelected,
                                        selected,
                                        status,
                                        startTimeMs,
                                        isColdStart,
                                        routingSource);
                            });
                });
    }

    private static void completeTabSelectionOnce(
            AtomicBoolean isCompleted,
            @Nullable Callback<@Nullable Tab> onTabSelected,
            @Nullable Tab selected,
            @ActorMetrics.ActorFetchTabIdStatus int status,
            long startTimeMs,
            boolean isColdStart,
            @ActorForegroundServiceController.ActorRoutingSource int routingSource) {
        if (isCompleted.getAndSet(true)) return;
        maybeRecordNotificationFetchTabIdStatus(routingSource, status);
        if (selected != null) {
            ActorMetrics.recordOnTabAddedLatency(
                    TimeUtils.uptimeMillis() - startTimeMs, isColdStart);
        }
        if (onTabSelected != null) {
            onTabSelected.onResult(selected);
        }
    }

    private static void maybeRecordNotificationFetchTabIdStatus(
            @ActorForegroundServiceController.ActorRoutingSource int routingSource,
            @ActorMetrics.ActorFetchTabIdStatus int status) {
        if (routingSource == ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION) {
            ActorMetrics.recordNotificationFetchTabIdStatus(status);
        }
    }

    /**
     * Marks all tabs in the completed task's background session as dirty so they are asynchronously
     * saved to disk by BackgroundTabPool.
     *
     * @param sessions The list of active background sessions.
     * @param taskId The ID of the completed task.
     */
    public static void persistTabsForCompletedTask(List<BackgroundSession> sessions, int taskId) {
        ThreadUtils.assertOnUiThread();
        BackgroundSession session = BackgroundSession.getSessionForTask(sessions, taskId);
        if (session == null) {
            return;
        }

        for (Tab tab : session.getTabs()) {
            if (tab != null) {
                TabStateAttributes.setDirty(tab);
            }
        }
    }
}
