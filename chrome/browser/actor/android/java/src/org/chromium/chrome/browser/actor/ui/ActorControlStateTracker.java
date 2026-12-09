// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.ui;

import android.text.TextUtils;

import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskId;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.actor.ActorUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicInstanceHelper;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSupplierObserver;

import java.util.Set;

/** Tracks the state of Actor tasks and GLIC instances to determine PeekView UI state. */
@NullMarked
public class ActorControlStateTracker
        implements ActorKeyedService.Observer, GlicInstanceHelper.Observer {

    private static final String TAG = "ActorControlTracker";

    /** Observer for state changes. */
    public interface Observer {
        /** Called when the underlying task or conversation state changes. */
        void onStateChanged();
    }

    private final ObserverList<Observer> mObservers = new ObserverList<>();
    private final Callback<Profile> mProfileObserver;
    private final MonotonicObservableSupplier<Profile> mProfileSupplier;
    private final TabSupplierObserver mTabObserver;

    private @Nullable ActorKeyedService mActorKeyedService;
    private @Nullable GlicInstanceHelper mGlicInstanceHelper;
    private @Nullable Integer mTrackedTaskId;
    private @Nullable Integer mCompletedTaskId;
    private @Nullable String mTrackedConversationId;

    private String mActiveTaskTitle = "";

    // The latest known state of the active task. This is tracked locally so that the state
    // remains available even if the active task object is cleared upon task completion.
    private @Nullable @ActorTaskState Integer mLatestTaskState;

    // The ID of the tab that Actor was last acting on. This is used to switch to the actuating tab
    // when the user clicks the actor control button in the WAITING state.
    private int mActuatedTabId = Tab.INVALID_TAB_ID;

    // The ID of the current active tab.
    private int mCurrentTabId = Tab.INVALID_TAB_ID;

    /**
     * Constructs a new {@link ActorControlStateTracker}.
     *
     * @param profileSupplier The {@link MonotonicObservableSupplier} for the profile.
     * @param tabSupplier The {@link NullableObservableSupplier<Tab>} for the tab. This supplies the
     *     currently active tab in the current activity. It provides the active tab regardless of
     *     mode (regular or incognito), updating when the user switches modes or tabs.
     */
    public ActorControlStateTracker(
            MonotonicObservableSupplier<Profile> profileSupplier,
            NullableObservableSupplier<Tab> tabSupplier) {
        mProfileSupplier = profileSupplier;

        mProfileObserver = this::onProfileAdded;
        mProfileSupplier.addSyncObserverAndCallIfNonNull(mProfileObserver);

        mTabObserver =
                new TabSupplierObserver(tabSupplier, /* shouldTrigger= */ true) {
                    @Override
                    protected void onObservingDifferentTab(@Nullable Tab tab) {
                        mCurrentTabId = tab != null ? tab.getId() : Tab.INVALID_TAB_ID;
                        GlicInstanceHelper previousHelper = mGlicInstanceHelper;
                        if (mGlicInstanceHelper != null) {
                            mGlicInstanceHelper.removeObserver(ActorControlStateTracker.this);
                            mGlicInstanceHelper = null;
                        }
                        if (tab != null && !tab.isOffTheRecord()) {
                            mGlicInstanceHelper = GlicInstanceHelper.from(tab);
                            if (mGlicInstanceHelper != null) {
                                mGlicInstanceHelper.addObserver(ActorControlStateTracker.this);
                            }
                        }
                        if (mGlicInstanceHelper != previousHelper
                                && TextUtils.isEmpty(mTrackedConversationId)) {
                            resetTaskState();
                        }
                        onInstanceChanged();
                    }
                };
    }

    /** Adds an observer to be notified of state changes. */
    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
        observer.onStateChanged();
    }

    /** Removes an observer. */
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    private void onProfileAdded(Profile profile) {
        ActorKeyedService previousService = mActorKeyedService;
        if (mActorKeyedService != null) {
            mActorKeyedService.removeObserver(this);
            mActorKeyedService = null;
        }
        if (profile != null && profile.isNativeInitialized() && !profile.isOffTheRecord()) {
            mActorKeyedService = ActorKeyedServiceFactory.getForProfile(profile);
            if (mActorKeyedService != null) {
                mActorKeyedService.addObserver(this);
            }
        }
        if (mActorKeyedService != previousService) {
            resetTaskState();
        }
        onInstanceChanged();
    }

    private void updateState() {
        for (Observer observer : mObservers) {
            observer.onStateChanged();
        }
    }

    /**
     * Called when the state of the task changes.
     *
     * @param taskId The ID of the task that changed.
     * @param newState The new state of the task.
     */
    @Override
    public void onTaskStateChanged(@ActorTaskId int taskId, @ActorTaskState int newState) {
        if (mActorKeyedService == null) {
            return;
        }

        ActorTask task = mActorKeyedService.getTask(taskId);

        // Determine if this event belongs to the active conversation
        boolean isCurrentTask = (mTrackedTaskId != null && mTrackedTaskId == taskId);
        boolean isNewAssociatedTask =
                (mTrackedTaskId == null
                        && mGlicInstanceHelper != null
                        && taskId == mGlicInstanceHelper.getTaskId());

        // Ignore background task events
        if (!isCurrentTask && !isNewAssociatedTask) {
            return;
        }

        boolean isWaitingCompletion = isWaitingCompletionState(newState);

        mLatestTaskState = newState;

        // TODO(crbug.com/503370476): Use ActorUiStateManager to track when tasks are finished,
        // instead of checking activeTask and the newState.
        if (task != null) {
            mTrackedTaskId = taskId;
            mActiveTaskTitle = task.getTitle();
            Set<Integer> tabs = task.getLastActedTabs();
            mActuatedTabId = tabs.isEmpty() ? Tab.INVALID_TAB_ID : tabs.iterator().next();
        } else if (!ActorUtils.isCompletedState(newState)) {
            // If the active task is null but the task has not been completed, we are in an invalid
            // state. Clear PeekView content and reset task-related variables.
            mActiveTaskTitle = "";
            mActuatedTabId = Tab.INVALID_TAB_ID;
            Log.w(
                    TAG,
                    "Active task is null but task has not been completed. newState: %d",
                    newState);
        }

        if (task != null || isWaitingCompletion) {
            mTrackedConversationId =
                    mGlicInstanceHelper != null ? mGlicInstanceHelper.getConversationId() : null;
        }
        if (isWaitingCompletion) {
            mCompletedTaskId = taskId;
        } else if (task != null) {
            mCompletedTaskId = null;
        }

        updateState();

        // Clear only the tracked task ID on FINISHED/FAILED so the title and completion state
        // remain available for the WAITING peek view until acknowledged or switched away.
        if (newState == ActorTaskState.CANCELLED) {
            resetTaskState();
        } else if (isWaitingCompletion) {
            mTrackedTaskId = null;
        }
    }

    @Override
    public void onTaskStepProgressUpdated(@ActorTaskId int taskId, String stepProgress) {
        if (!ChromeFeatureList.sActorStepProgressNotification.isEnabled()) {
            return;
        }
        // A step arriving outside a running state must not re-run the WAITING auto-expand.
        if (mTrackedTaskId == null
                || mTrackedTaskId != taskId
                || mLatestTaskState == null
                || !ActorUtils.isRunningState(mLatestTaskState)) {
            return;
        }
        updateState();
    }

    /** Called when the GLIC instance changes. */
    @Override
    public void onInstanceChanged() {
        ActorTask task = getActiveTaskAssociatedWithCurrentConversation();
        if (task != null) {
            resetTaskState();
            onTaskStateChanged(task.getId(), task.getState());
            return;
        }

        // Preserve completed WAITING state across the instance update (taskId == 0) that follows
        // task completion for the same conversation.
        if (!shouldPreserveCompletedTaskState()) {
            resetTaskState();
        } else if (TextUtils.isEmpty(mTrackedConversationId) && mGlicInstanceHelper != null) {
            String currentConversationId = mGlicInstanceHelper.getConversationId();
            if (!TextUtils.isEmpty(currentConversationId)) {
                mTrackedConversationId = currentConversationId;
            }
        }
        updateState();
    }

    /** Cleans up observers and suppliers. */
    public void destroy() {
        if (mActorKeyedService != null) {
            mActorKeyedService.removeObserver(this);
        }
        if (mGlicInstanceHelper != null) {
            mGlicInstanceHelper.removeObserver(this);
        }
        if (mTabObserver != null) {
            mTabObserver.destroy();
        }
        if (mProfileSupplier != null && mProfileObserver != null) {
            mProfileSupplier.removeObserver(mProfileObserver);
        }
        resetTaskState();
    }

    @Override
    public void onCompletedTaskAcknowledged(@ActorTaskId int taskId) {
        if (mCompletedTaskId != null && mCompletedTaskId == taskId) {
            resetTaskState();
            updateState();
        }
    }

    /** Clears the completed task state after the user acknowledges it. */
    public void clearWaitingState() {
        Integer completedTaskId = mCompletedTaskId;
        ActorKeyedService service = mActorKeyedService;
        resetTaskState();
        updateState();
        if (service != null && completedTaskId != null) {
            service.acknowledgeCompletedTask(completedTaskId);
        }
    }

    /** Returns the ID of the tab that Actor was last acting on. */
    public int getActuatedTabId() {
        return mActuatedTabId;
    }

    /** Returns whether the current active tab is the tab that Actor was last acting on. */
    public boolean isCurrentTabActuatedTab() {
        return mActuatedTabId != Tab.INVALID_TAB_ID && mActuatedTabId == mCurrentTabId;
    }

    /** Returns the title of the active task. */
    public String getActiveTaskTitle() {
        return mActiveTaskTitle;
    }

    /** Returns the title of the current conversation. */
    public String getConversationTitle() {
        return mGlicInstanceHelper != null ? mGlicInstanceHelper.getConversationTitle() : "";
    }

    /** Returns whether there is a GLIC instance for the current tab. */
    public boolean hasGlicInstance() {
        return mGlicInstanceHelper != null;
    }

    /**
     * Returns whether there is an active task or a recently completed task associated with the
     * current conversation.
     */
    public boolean isActiveTaskAssociatedWithConversation() {
        return getActiveTaskAssociatedWithCurrentConversation() != null
                || (mLatestTaskState != null && ActorUtils.isCompletedState(mLatestTaskState));
    }

    /** Returns the latest known state of the active task, or null if no task active. */
    public @Nullable @ActorTaskState Integer getLatestTaskState() {
        return mLatestTaskState;
    }

    /** Returns the active task associated with the current conversation, or null if none. */
    public @Nullable ActorTask getActiveTaskAssociatedWithCurrentConversation() {
        if (mActorKeyedService == null || mGlicInstanceHelper == null) {
            return null;
        }
        int taskId = mGlicInstanceHelper.getTaskId();
        if (taskId <= 0) {
            return null;
        }
        return mActorKeyedService.getTask(taskId);
    }

    private static boolean isWaitingCompletionState(@ActorTaskState int state) {
        return state == ActorTaskState.FINISHED || state == ActorTaskState.FAILED;
    }

    private boolean shouldPreserveCompletedTaskState() {
        if (mLatestTaskState == null || !isWaitingCompletionState(mLatestTaskState)) {
            return false;
        }
        if (mActorKeyedService == null
                || mGlicInstanceHelper == null
                || mCompletedTaskId == null
                || mActorKeyedService.isCompletedTaskAcknowledged(mCompletedTaskId)) {
            return false;
        }
        return TextUtils.isEmpty(mTrackedConversationId)
                || mTrackedConversationId.equals(mGlicInstanceHelper.getConversationId());
    }

    private void resetTaskState() {
        mTrackedTaskId = null;
        mCompletedTaskId = null;
        mTrackedConversationId = null;
        mLatestTaskState = null;
        mActiveTaskTitle = "";
        mActuatedTabId = Tab.INVALID_TAB_ID;
    }
}
