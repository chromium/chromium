// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.foreground_service;

import android.app.Notification;
import android.content.Intent;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;

import java.util.Set;

/** No-op implementation of {@link ActorForegroundServiceController}. */
@NullMarked
public class NoOpActorForegroundServiceController implements ActorForegroundServiceController {
    private static class Holder {
        private static final NoOpActorForegroundServiceController INSTANCE =
                new NoOpActorForegroundServiceController();
    }

    public static NoOpActorForegroundServiceController getInstance() {
        return Holder.INSTANCE;
    }

    private NoOpActorForegroundServiceController() {}

    @Override
    public void startAndBindService(Runnable onConnected) {}

    @Override
    public void unbindService() {}

    @Override
    public boolean isConnected() {
        return false;
    }

    @Override
    public void startOrUpdateForegroundService(
            int newNotificationId, Notification newNotification) {}

    @Override
    public void stopActorForegroundService(int flags) {}

    @Override
    public void transitionActiveTasksToBackground(TabModelSelector selector) {}

    @Override
    public @Nullable Intent createTrustedBringTabToFrontIntent(
            int taskId,
            @TabId int targetTabId,
            @Nullable String glicConversationId,
            @ActorTaskState int taskState,
            @ActorRoutingSource int routingSource) {
        return null;
    }

    @Override
    public Intent createTrustedPendingActorTaskNewTabIntent() {
        return new Intent();
    }

    @Override
    public boolean isActivityVisibleForTabs(Set<Integer> tabIds) {
        return false;
    }

    @Override
    public boolean isActivityVisibleForTabsIncludingNtp(Set<Integer> tabIds) {
        return false;
    }

    @Override
    public boolean isTabbedActivityVisible() {
        return false;
    }
}
