// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.notifications;

import org.chromium.base.Callback;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorMetrics.ActorNotificationPermissionGrantSource;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskId;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.actor.ActorUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;

import java.util.HashSet;
import java.util.Set;

/**
 * Observes {@link ActorKeyedService} task state changes in the current window and triggers {@link
 * ActorNotificationEnablingMessageController} when an Actor task starts.
 */
@NullMarked
public class ActorNotificationEnablingTaskObserver
        implements ActorKeyedService.Observer,
                ActorNotificationEnablingMessageController.Observer,
                Destroyable {
    private final MonotonicObservableSupplier<Profile> mProfileSupplier;
    private final MonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier;
    private final ActorNotificationEnablingMessageController mMessageController;
    private final Callback<Profile> mProfileObserver = this::onProfileAvailable;
    private final Set<Integer> mHandledTaskIds = new HashSet<>();

    private @Nullable ActorKeyedService mActorKeyedService;

    /**
     * Constructs a task-start observer that drives {@link
     * ActorNotificationEnablingMessageController}.
     *
     * @param profileSupplier Supplier for the current {@link Profile}.
     * @param tabModelSelectorSupplier Supplier for the current window's {@link TabModelSelector}.
     * @param messageController The window's {@link ActorNotificationEnablingMessageController}.
     */
    public ActorNotificationEnablingTaskObserver(
            MonotonicObservableSupplier<Profile> profileSupplier,
            MonotonicObservableSupplier<TabModelSelector> tabModelSelectorSupplier,
            ActorNotificationEnablingMessageController messageController) {
        mProfileSupplier = profileSupplier;
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mMessageController = messageController;
        mMessageController.setObserver(this);

        mProfileSupplier.addSyncObserverAndCallIfNonNull(mProfileObserver);
    }

    private void onProfileAvailable(@Nullable Profile profile) {
        if (profile == null || mActorKeyedService != null) {
            return;
        }
        mActorKeyedService = ActorKeyedServiceFactory.getForProfile(profile.getOriginalProfile());
        if (mActorKeyedService != null) {
            mActorKeyedService.addObserver(this);
            mProfileSupplier.removeObserver(mProfileObserver);
        }
    }

    @Override
    public void onTaskStateChanged(@ActorTaskId int taskId, @ActorTaskState int newState) {
        if (mActorKeyedService == null) {
            return;
        }
        if (ActorUtils.isCompletedState(newState)) {
            mMessageController.dismissMessageForTask(taskId);
            mHandledTaskIds.remove(taskId);
            return;
        }
        if (!ActorUtils.isRunningState(newState) || mHandledTaskIds.contains(taskId)) {
            return;
        }

        ActorTask task = mActorKeyedService.getTask(taskId);
        if (task == null || task.isCompleted() || !isTaskInCurrentWindow(task)) {
            return;
        }

        mHandledTaskIds.add(taskId);
        mMessageController.maybeShowMessageForTask(taskId);
    }

    @Override
    public void destroy() {
        mProfileSupplier.removeObserver(mProfileObserver);
        if (mActorKeyedService != null) {
            mActorKeyedService.removeObserver(this);
            mActorKeyedService = null;
        }
        mMessageController.removeObserver(this);
        mHandledTaskIds.clear();
    }

    @Override
    public void onPermissionGrantedForTask(@ActorTaskId int taskId) {
        // Tasks leave mHandledTaskIds when they complete, so a grant after the task ended is not
        // counted. The message shows at most once per task, so a task has at most one such grant.
        if (!mHandledTaskIds.contains(taskId)) return;
        ActorMetrics.recordNotificationPermissionGrantedDuringTask(
                ActorNotificationPermissionGrantSource.ENABLING_MESSAGE);
    }

    private boolean isTaskInCurrentWindow(ActorTask task) {
        TabModelSelector selector = mTabModelSelectorSupplier.get();
        if (selector == null) {
            return false;
        }
        for (int tabId : task.getTabs()) {
            if (selector.getTabById(tabId) != null) {
                return true;
            }
        }
        return false;
    }
}
