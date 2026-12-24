// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import android.app.Activity;
import android.view.WindowManager;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceManager;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.StartStopWithNativeObserver;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingCaller;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.content_public.browser.WebContents;

import java.util.List;
import java.util.Set;

/** Helper class that keeps the screen on while an Actor task is active. */
@NullMarked
public class ActorTaskHelper implements ActorKeyedService.Observer, StartStopWithNativeObserver {
    private final Activity mActivity;
    private final MonotonicObservableSupplier<Profile> mProfileSupplier;
    private final MonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier;
    private final ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    private final Callback<Profile> mProfileObserver = (p) -> updateKeepScreenOn();
    private @Nullable ActorKeyedService mActorService;
    private boolean mKeepScreenOn;
    private OffscreenRenderingManager.@Nullable Hold mOffscreenHold;

    /**
     * @param activity The {@link Activity} to manage flags for.
     * @param profileSupplier Supplier for the current {@link Profile}.
     * @param tabModelSelectorSupplier Supplier for the current {@link TabModelSelector}.
     * @param activityLifecycleDispatcher Dispatcher for activity lifecycle events.
     */
    public ActorTaskHelper(
            Activity activity,
            MonotonicObservableSupplier<Profile> profileSupplier,
            MonotonicObservableSupplier<TabModelSelector> tabModelSelectorSupplier,
            ActivityLifecycleDispatcher activityLifecycleDispatcher) {
        mActivity = activity;
        mProfileSupplier = profileSupplier;
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mActivityLifecycleDispatcher = activityLifecycleDispatcher;
        mProfileSupplier.addSyncObserverAndCallIfNonNull(mProfileObserver);
        mActivityLifecycleDispatcher.register(this);
    }

    @Override
    public void onTaskStateChanged(int taskId, @ActorTaskState int newState) {
        updateKeepScreenOn();
        if (ActorUtils.isCompletedState(newState)) {
            releaseOffscreenHold();
        }
    }

    private void updateKeepScreenOn() {
        boolean shouldKeepScreenOn = shouldKeepScreenOn();
        if (shouldKeepScreenOn != mKeepScreenOn) {
            mKeepScreenOn = shouldKeepScreenOn;
            // TODO (b/502331292) : Handle setting/unsetting this flag with ReadAloud.
            if (mKeepScreenOn) {
                mActivity.getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            } else {
                mActivity.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            }
        }
    }

    private boolean shouldKeepScreenOn() {
        boolean[] hasActiveTask = new boolean[1];
        forEachRunningTask(task -> hasActiveTask[0] = true);
        return hasActiveTask[0];
    }

    @Override
    public void onStartWithNative() {
        releaseOffscreenHold();
    }

    @Override
    public void onStopWithNative() {
        if (ActorUtils.isBackgroundActuationEnabled()) {
            TabModelSelector selector = mTabModelSelectorSupplier.get();
            assert selector != null;
            ActorForegroundServiceController.get().transitionActiveTasksToBackground(selector);
            if (!ApplicationStatus.hasVisibleActivities()) {
                ActorForegroundServiceManager manager = ActorForegroundServiceManager.getInstance();
                if (manager != null) {
                    manager.resendWorkingNotifications();
                }
            }
        } else if (DeviceInfo.isDesktop()) {
            // TODO(b/537362347): Update method to remove usage of getCurrentActingTab() when
            // refactoring for multi-task.
            OffscreenRenderingManager.Hold newHold = null;
            Tab actingTab = getCurrentActingTab();
            if (actingTab != null) {
                WebContents webContents = actingTab.getWebContents();
                if (webContents != null && !webContents.isDestroyed()) {
                    newHold =
                            OffscreenRenderingManager.getInstance()
                                    .acquire(
                                            webContents,
                                            mActivity.findViewById(android.R.id.content).getWidth(),
                                            mActivity
                                                    .findViewById(android.R.id.content)
                                                    .getHeight(),
                                            OffscreenRenderingCaller.ACTOR_WINDOW_STOPPED);
                }
            }
            OffscreenRenderingManager.Hold previousHold = mOffscreenHold;
            mOffscreenHold = newHold;
            if (previousHold != null) {
                previousHold.close();
            }
        } else {
            // Headless (tabless) tasks do not belong to any window's TabModelSelector, so pause
            // all running tasks once no Chrome activity remains visible.
            boolean noVisibleActivities = !ApplicationStatus.hasVisibleActivities();
            forEachRunningTask(
                    task -> {
                        if (isTaskInCurrentWindow(task) || noVisibleActivities) {
                            task.pause();
                        }
                    });
        }
    }

    @VisibleForTesting
    boolean isTaskInCurrentWindow(ActorTask task) {
        TabModelSelector selector = mTabModelSelectorSupplier.get();
        if (selector == null) return false;
        for (int tabId : task.getTabs()) {
            if (selector.getTabById(tabId) != null) {
                return true;
            }
        }
        return false;
    }

    private void forEachActiveTask(Callback<ActorTask> callback) {
        ActorKeyedService service = maybeGetActorService();
        if (service == null) return;
        for (ActorTask task : service.getActiveTasks()) {
            callback.onResult(task);
        }
    }

    private void forEachRunningTask(Callback<ActorTask> callback) {
        forEachActiveTask(
                task -> {
                    if (ActorUtils.isRunningState(task.getState())) {
                        callback.onResult(task);
                    }
                });
    }

    private @Nullable ActorKeyedService maybeGetActorService() {
        Profile profile = mProfileSupplier.get();
        if (profile == null) return null;

        profile = profile.getOriginalProfile();
        ActorKeyedService currentService = ActorKeyedServiceFactory.getForProfile(profile);

        if (currentService != mActorService) {
            if (mActorService != null) mActorService.removeObserver(this);
            mActorService = currentService;
            if (mActorService != null) mActorService.addObserver(this);
        }
        return mActorService;
    }

    /**
     * Stops any active Actor tasks that belong to this window, then removes observers and clears
     * flags.
     */
    public void destroy() {
        if (!ActorUtils.isBackgroundActuationEnabled()) {
            // Headless (tabless) tasks do not belong to any window's TabModelSelector, so stop
            // windowless active tasks only when the last Chrome window is closing.
            boolean isLastWindowClosing = isLastWindowClosing();
            forEachActiveTask(
                    task -> {
                        if ((isTaskInCurrentWindow(task)
                                        || (isLastWindowClosing && task.getTabs().isEmpty()))
                                && mActorService != null) {
                            mActorService.stopTask(task.getId(), StoppedReason.SHUTDOWN);
                        }
                    });
        }
        releaseOffscreenHold();
        mActivityLifecycleDispatcher.unregister(this);
        mProfileSupplier.removeObserver(mProfileObserver);
        if (mActorService != null) {
            mActorService.removeObserver(this);
            mActorService = null;
        }
        if (mKeepScreenOn) {
            mActivity.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            mKeepScreenOn = false;
        }
    }

    private boolean isLastWindowClosing() {
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (activity != mActivity
                    && !activity.isFinishing()
                    && ApplicationStatus.getStateForActivity(activity) != ActivityState.DESTROYED) {
                return false;
            }
        }
        return true;
    }

    private void releaseOffscreenHold() {
        OffscreenRenderingManager.Hold hold = mOffscreenHold;
        mOffscreenHold = null;
        if (hold != null) {
            hold.close();
        }
    }

    private @Nullable Tab getCurrentActingTab() {
        maybeGetActorService();
        if (mActorService == null) return null;

        TabModelSelector selector = mTabModelSelectorSupplier.get();
        if (selector == null) return null;

        int tabId = getActiveTaskLastActedTabId();
        return (tabId != Tab.INVALID_TAB_ID) ? selector.getTabById(tabId) : null;
    }

    private int getActiveTaskLastActedTabId() {
        maybeGetActorService();
        if (mActorService == null) return Tab.INVALID_TAB_ID;

        // TODO(b/537362347): Update method to remove usage of getCurrentActingTab() when
        // refactoring for multi-task.
        ActorTask task = mActorService.getCurrentActiveTask();
        if (task == null) return Tab.INVALID_TAB_ID;

        Set<Integer> tabIds = task.getLastActedTabs();
        if (!tabIds.isEmpty()) {
            return tabIds.iterator().next();
        }
        return Tab.INVALID_TAB_ID;
    }

    /**
     * Helper to find the tab in a list that was most recently acted on by a task.
     *
     * @param tabs List of candidate tabs.
     * @param taskId The ID of the task, or null.
     * @return The tab matching the task's last acted tabs, or the last tab in the list.
     */
    public static @Nullable Tab getLastActiveTabForTask(List<Tab> tabs, @Nullable Integer taskId) {
        if (tabs == null || tabs.isEmpty()) {
            return null;
        }
        if (taskId != null) {
            Profile profile = tabs.get(0).getProfile();
            if (profile != null) {
                ActorTask task = ActorUtils.getTask(profile, taskId);
                if (task != null) {
                    Set<Integer> lastActedTabs = task.getLastActedTabs();
                    for (Tab tab : tabs) {
                        if (lastActedTabs.contains(tab.getId())) {
                            return tab;
                        }
                    }
                }
            }
        }
        return tabs.get(tabs.size() - 1);
    }
}
