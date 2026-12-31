// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.foreground_service;

import android.app.Notification;
import android.content.Intent;
import android.text.TextUtils;

import androidx.annotation.IntDef;

import org.chromium.base.Callback;
import org.chromium.base.IntentUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.glic.GlicIntentConstants;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDelegateFactory;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tabwindow.WindowId;
import org.chromium.ui.base.WindowAndroid;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Set;

/**
 * Interface for controlling the ActorForegroundService lifecycle and interaction from the browser
 * layer.
 */
@NullMarked
public interface ActorForegroundServiceController {
    /** Identifies what triggered an Actor bring-tab-to-front routing intent. */
    @IntDef({
        ActorRoutingSource.INVALID,
        ActorRoutingSource.NOTIFICATION,
        ActorRoutingSource.EXTERNAL_TRIGGER
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface ActorRoutingSource {
        int INVALID = -1;
        int NOTIFICATION = 0;
        int EXTERNAL_TRIGGER = 1;
    }

    /**
     * Starts the service and binds to it.
     *
     * @param onConnected Runnable to be called when the service is connected.
     */
    void startAndBindService(Runnable onConnected);

    /** Unbinds from the service. */
    void unbindService();

    /** Returns whether the service is currently bound and connected. */
    boolean isConnected();

    /**
     * Starts or updates the foreground service with a notification.
     *
     * @param newNotificationId The ID for the new notification.
     * @param newNotification The notification to display.
     */
    void startOrUpdateForegroundService(int newNotificationId, Notification newNotification);

    /** Proxies the stopActorForegroundService call to the bound service. */
    void stopActorForegroundService(int flags);

    /**
     * Transitions active tasks from foreground activity to background rendering.
     *
     * @param selector The TabModelSelector of the stopping activity.
     */
    default void transitionActiveTasksToBackground(TabModelSelector selector) {}

    /** Restores active window background tabs when activity starts or receives intent. */
    default void restoreActiveWindowBackgroundTabs(
            TabModelSelector selector,
            WindowAndroid window,
            TabDelegateFactory tabDelegateFactory) {
        restoreActiveWindowBackgroundTabs(
                selector,
                window,
                tabDelegateFactory,
                /* waitDurationMs= */ 0,
                /* isColdStart= */ false);
    }

    /** Restores active window background tabs when activity starts or receives intent. */
    default void restoreActiveWindowBackgroundTabs(
            TabModelSelector selector,
            WindowAndroid window,
            TabDelegateFactory tabDelegateFactory,
            long waitDurationMs,
            boolean isColdStart) {}

    /** Handles cleanup when a message-triggered task is stopped for a context ID. */
    default void onMessageTriggerTaskStopped(String contextId) {}

    /**
     * Handles task completion by persisting associated background tabs to disk and restoring warm
     * sessions.
     *
     * @param service The {@link ActorKeyedService} that owns the completed task.
     * @param taskId The ID of the completed task.
     */
    default void onTaskCompleted(ActorKeyedService service, int taskId) {}

    /**
     * Returns whether the given task currently has an active background actuation session.
     *
     * @param taskId The ID of the task to check.
     * @return True if the task has an active background session, false otherwise.
     */
    default boolean hasBackgroundSessionForTask(int taskId) {
        return false;
    }

    /** Destroys the background actuation manager and cleans up its resources. */
    default void destroyBackgroundActuationManager() {}

    /**
     * Starts background actuation for the given profile and triggering message ID.
     *
     * @param profile The profile to use.
     * @param glicTriggerMessageId The unique identifier for the triggering message.
     */
    default void startBackgroundActuation(Profile profile, String glicTriggerMessageId) {}

    /**
     * Provisions an offscreen tab on demand for the specified task ID.
     *
     * @param profile The profile to use.
     * @param taskId The task ID.
     * @param callback Callback invoked with the prepared tab, or null if setup failed.
     */
    default void provisionBackgroundTabForTask(
            Profile profile, int taskId, Callback<@Nullable Tab> callback) {
        callback.onResult(null);
    }

    /**
     * Explicitly tears down an unattached offscreen tab provisioned for the specified task ID when
     * the requesting tool was cancelled or destroyed before accepting the tab.
     *
     * @param profile The profile to use.
     * @param taskId The task ID.
     * @param tab The unattached offscreen tab to discard.
     */
    default void discardBackgroundTabForTask(Profile profile, int taskId, Tab tab) {}

    /**
     * Returns the window holding the tab handed off to background actuation for the given task.
     * Such a tab is detached from every window's tab model, so it cannot be found by tab ID alone.
     *
     * @param taskId The task to look up.
     * @return The window ID, or {@link TabWindowManager#INVALID_WINDOW_ID} if the task has no
     *     recorded background tab.
     */
    default int getWindowIdForTask(int taskId) {
        return TabWindowManager.INVALID_WINDOW_ID;
    }

    /**
     * Creates an Intent that tells Chrome to bring an Activity for a particular Tab back to the
     * foreground and show the actor control bottom sheet.
     *
     * @param taskId The ID of the task to route to.
     * @param targetTabId The ID of the tab to bring to front.
     * @param glicConversationId The Glic conversation of the task, if any.
     * @param taskState The current {@link ActorTaskState} of the task.
     * @param routingSource The {@link ActorRoutingSource} that created this intent.
     * @return Created Intent, or null if this controller cannot route to tabs.
     */
    @Nullable Intent createTrustedBringTabToFrontIntent(
            int taskId,
            @TabId int targetTabId,
            @Nullable String glicConversationId,
            @ActorTaskState int taskState,
            @ActorRoutingSource int routingSource);

    /**
     * Creates a trusted Intent to open a new tab on the New Tab Page in Chrome and mark it with
     * {@link GlicIntentConstants#EXTRA_GLIC_PENDING_ACTOR_TASK}.
     *
     * @return Created Intent.
     */
    Intent createTrustedPendingActorTaskNewTabIntent();

    /**
     * Returns true if there is a visible Chrome activity that has one of the tabs, the given task
     * is acting on. If {@code tabIds} is empty, only the focused activity is considered.
     */
    boolean isActivityVisibleForTabs(Set<Integer> tabIds);

    /**
     * Returns true if there is a visible Chrome activity that hosts at least one of the given tabs,
     * including when the current tab is the New Tab Page if {@code tabIds} is empty or contains the
     * current NTP tab ID.
     */
    boolean isActivityVisibleForTabsIncludingNtp(Set<Integer> tabIds);

    /** Returns true if a tabbed activity is currently visible. */
    boolean isTabbedActivityVisible();

    /**
     * Resolves the target tab ID for an Actor routing intent, preferring {@link
     * GlicIntentConstants#EXTRA_CONVERSATION_ID} over {@link
     * NotificationConstants#EXTRA_ACTOR_TASK_ID}. Must be called on the UI thread.
     *
     * @param intent The incoming {@link Intent}.
     * @return The resolved {@link TabId}, or {@link Tab#INVALID_TAB_ID} if none could be resolved.
     */
    static @TabId int resolveActorIntentTabId(@Nullable Intent intent) {
        ActorTask task = resolveActorTask(intent);
        return task != null ? task.getTargetTabId() : Tab.INVALID_TAB_ID;
    }

    /**
     * Returns the active multi-window instance ID recorded for a background Actor task, or {@link
     * TabWindowManager#INVALID_WINDOW_ID} if none is recorded or the window is not in {@code
     * activeWindowIds}.
     */
    static @WindowId int resolveBackgroundActorWindowId(int taskId, Set<Integer> activeWindowIds) {
        if (taskId == ActorTask.INVALID_TASK_ID) {
            return TabWindowManager.INVALID_WINDOW_ID;
        }
        int backgroundWindowId = get().getWindowIdForTask(taskId);
        return backgroundWindowId != TabWindowManager.INVALID_WINDOW_ID
                        && activeWindowIds.contains(backgroundWindowId)
                ? backgroundWindowId
                : TabWindowManager.INVALID_WINDOW_ID;
    }

    /**
     * Resolves the task ID for an Actor routing intent, preferring the live {@link ActorTask}
     * matched by conversation ID or task ID when native/profile state is initialized.
     *
     * @param intent The incoming {@link Intent}.
     * @return The resolved task ID, or {@link ActorTask#INVALID_TASK_ID} if none could be resolved.
     */
    static int resolveActorIntentTaskId(@Nullable Intent intent) {
        if (intent == null) {
            return ActorTask.INVALID_TASK_ID;
        }
        ActorTask task = resolveActorTask(intent);
        if (task != null) {
            return task.getId();
        }
        return IntentUtils.safeGetIntExtra(
                intent, NotificationConstants.EXTRA_ACTOR_TASK_ID, ActorTask.INVALID_TASK_ID);
    }

    private static @Nullable ActorTask resolveActorTask(@Nullable Intent intent) {
        if (intent == null) {
            return null;
        }

        int taskId =
                IntentUtils.safeGetIntExtra(
                        intent,
                        NotificationConstants.EXTRA_ACTOR_TASK_ID,
                        ActorTask.INVALID_TASK_ID);
        String conversationId =
                IntentUtils.safeGetStringExtra(intent, GlicIntentConstants.EXTRA_CONVERSATION_ID);
        if (taskId == ActorTask.INVALID_TASK_ID && TextUtils.isEmpty(conversationId)) {
            return null;
        }

        if (!ProfileManager.isInitialized()) {
            return null;
        }
        Profile profile = ProfileManager.getLastUsedRegularProfile();
        if (profile == null) {
            return null;
        }

        ActorKeyedService service = ActorKeyedServiceFactory.getForProfile(profile);
        if (service == null) {
            return null;
        }

        // A task ID cached by the sender may refer to a task that has already finished.
        ActorTask task =
                TextUtils.isEmpty(conversationId)
                        ? null
                        : service.getTaskByConversationId(conversationId);
        if (task == null && taskId != ActorTask.INVALID_TASK_ID) {
            task = service.getTask(taskId);
        }
        return task;
    }

    /**
     * Returns the {@link ActorRoutingSource} extra from a trusted Chrome intent, or {@link
     * ActorRoutingSource#INVALID} if missing, untrusted, or out of range.
     */
    static @ActorRoutingSource int getActorRoutingSource(@Nullable Intent intent) {
        if (intent == null || !IntentUtils.isTrustedIntentFromSelf(intent)) {
            return ActorRoutingSource.INVALID;
        }
        int routingSource =
                IntentUtils.safeGetIntExtra(
                        intent,
                        NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                        ActorRoutingSource.INVALID);
        switch (routingSource) {
            case ActorRoutingSource.NOTIFICATION:
            case ActorRoutingSource.EXTERNAL_TRIGGER:
                return routingSource;
            default:
                return ActorRoutingSource.INVALID;
        }
    }

    /** Returns the singleton instance. */
    static ActorForegroundServiceController get() {
        if (Holder.sInstanceForTesting != null) return Holder.sInstanceForTesting;
        if (Holder.sInstance != null) return Holder.sInstance;
        ActorForegroundServiceController ret =
                ServiceLoaderUtil.maybeCreate(ActorForegroundServiceController.class);
        if (ret == null) {
            ret = NoOpActorForegroundServiceController.getInstance();
        }
        Holder.sInstance = ret;
        return ret;
    }

    static void setInstanceForTesting(ActorForegroundServiceController controller) {
        Holder.sInstanceForTesting = controller;
        ResettersForTesting.register(() -> Holder.sInstanceForTesting = null);
    }

    class Holder {
        static @Nullable ActorForegroundServiceController sInstance;
        static @Nullable ActorForegroundServiceController sInstanceForTesting;
    }
}
