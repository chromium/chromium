// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;

import java.lang.ref.WeakReference;
import java.util.HashSet;
import java.util.Set;

/** Represents an ongoing actor interaction. This class is a wrapper around the native ActorTask. */
@JNINamespace("actor")
@NullMarked
public class ActorTask {
    public static final int INVALID_TASK_ID = -1;

    private long mNativeTask;
    // Last state and tab IDs read from the native task. Kept so getState(),
    // getLastActuatedTabId(), and getTargetTabId() can keep reporting the real terminal state
    // (finished / failed / cancelled) and target tab after the native task has been destroyed.
    private @ActorTaskState int mLastKnownState = ActorTaskState.CREATED;
    private @TabId int mLastKnownActuatedTabId = Tab.INVALID_TAB_ID;
    private @TabId int mLastKnownTargetTabId = Tab.INVALID_TAB_ID;
    private final int mId;
    private final String mTitle;
    private final WeakReference<Profile> mProfile;
    private @Nullable String mGlicConversationId;
    private final boolean mIsExperimentalTriggering;

    @VisibleForTesting
    @CalledByNative
    public ActorTask(
            long nativeTask,
            int id,
            @JniType("std::string") String title,
            Profile profile,
            @Nullable @JniType("std::optional<std::string>") String glicConversationId,
            boolean isExperimentalTriggering) {
        mNativeTask = nativeTask;
        mId = id;
        mTitle = title;
        mProfile = new WeakReference<>(profile);
        mGlicConversationId = glicConversationId;
        mIsExperimentalTriggering = isExperimentalTriggering;
    }

    /** Returns whether this task was initiated via Glic experimental triggering. */
    public boolean isExperimentalTriggering() {
        return mIsExperimentalTriggering;
    }

    /**
     * @return The unique ID of the task.
     */
    public int getId() {
        return mId;
    }

    /**
     * @return The conversation ID associated with this task, if any.
     */
    public @Nullable String getGlicConversationId() {
        if (mGlicConversationId == null && mNativeTask != 0) {
            mGlicConversationId = ActorTaskJni.get().getGlicConversationId(mNativeTask);
        }
        return mGlicConversationId;
    }

    /**
     * @return The user-visible title of the task.
     */
    public String getTitle() {
        return mTitle;
    }

    /**
     * @return The name of the current action being executed.
     */
    public String getCurrentActionName() {
        if (mNativeTask == 0) return "";
        return ActorTaskJni.get().getCurrentActionName(mNativeTask);
    }

    /**
     * @return Current ActorTask::State. Once the native task has been destroyed this reports the
     *     last state seen while it was alive. Returning a fixed value here is not safe: CREATED is
     *     treated as a running state by {@link ActorUtils#isRunningState}, so reporting it for a
     *     finished task makes callers believe the task is still active.
     */
    public @ActorTaskState int getState() {
        if (mNativeTask != 0) {
            mLastKnownState = ActorTaskJni.get().getState(mNativeTask);
        }
        return mLastKnownState;
    }

    public boolean isCompleted() {
        if (mNativeTask == 0) return true;
        return ActorTaskJni.get().isCompleted(mNativeTask);
    }

    /** True if the actor is currently performing actions. */
    public boolean isUnderActorControl() {
        if (mNativeTask == 0) return false;
        return ActorTaskJni.get().isUnderActorControl(mNativeTask);
    }

    /** Triggers ActorTask::Pause(from_actor=false). */
    public void pause() {
        if (mNativeTask == 0) return;
        ActorTaskJni.get().pause(mNativeTask);
    }

    /** Triggers ActorTask::Resume(). */
    public void resume() {
        if (mNativeTask == 0) return;
        ActorTaskJni.get().resume(mNativeTask);
    }

    /** Similar to pause, explicitly taking control. */
    public void takeOverTask() {
        pause();
    }

    /** Get set of tabs it is acting on. */
    public Set<Integer> getTabs() {
        if (mNativeTask == 0) return new HashSet<>();
        return toTabIdSet(ActorTaskJni.get().getTabs(mNativeTask));
    }

    /** Returns the set of tab IDs pinned as context in the task's Glic instance. */
    public Set<Integer> getGlicPinnedTabs() {
        if (mNativeTask == 0) return new HashSet<>();
        return toTabIdSet(ActorTaskJni.get().getGlicPinnedTabs(mNativeTask));
    }

    /** Get set of tabs it acted on by the last call to Act. */
    public Set<Integer> getLastActedTabs() {
        if (mNativeTask == 0) return new HashSet<>();
        return toTabIdSet(ActorTaskJni.get().getLastActedTabs(mNativeTask));
    }

    /**
     * @return The ID of the tab most recently added or actuated on, or Tab.INVALID_TAB_ID if none.
     *     Unlike {@link #getTabs()} and {@link #getLastActedTabs()}, this ID is preserved after
     *     task completion as long as the underlying tab is still open.
     */
    public @TabId int getLastActuatedTabId() {
        if (mNativeTask != 0) {
            mLastKnownActuatedTabId = ActorTaskJni.get().getLastActuatedTabId(mNativeTask);
        }
        return mLastKnownActuatedTabId;
    }

    /**
     * Returns the target tab ID for bringing to the front, preferring the most recently actuated
     * tab, or falling back to any tab associated with the task. Returns {@link Tab#INVALID_TAB_ID}
     * if none exists.
     */
    public @TabId int getTargetTabId() {
        @TabId int lastActuatedTabId = getLastActuatedTabId();
        if (lastActuatedTabId != Tab.INVALID_TAB_ID) {
            return lastActuatedTabId;
        }
        if (mNativeTask != 0) {
            int[] tabIds = ActorTaskJni.get().getTabs(mNativeTask);
            mLastKnownTargetTabId =
                    (tabIds == null || tabIds.length == 0) ? Tab.INVALID_TAB_ID : tabIds[0];
        }
        return mLastKnownTargetTabId;
    }

    /**
     * @param tabId The tab ID to check if the task is acting on.
     * @return true if the task is acting on the given tab, false otherwise.
     */
    public boolean isActingOnTab(int tabId) {
        if (mNativeTask == 0) return false;
        return ActorTaskJni.get().isActingOnTab(mNativeTask, tabId);
    }

    /** Returns true if the task is currently associated with any headless surface. */
    public boolean hasHeadlessSurface() {
        if (mNativeTask == 0) return false;
        return ActorTaskJni.get().hasHeadlessSurface(mNativeTask);
    }

    /**
     * @return The {@link Profile} associated with this task.
     */
    public @Nullable Profile getProfile() {
        return mProfile.get();
    }

    @VisibleForTesting
    @CalledByNative
    public void clearNativePtr() {
        if (mNativeTask != 0) {
            mLastKnownState = ActorTaskJni.get().getState(mNativeTask);
            mLastKnownActuatedTabId = ActorTaskJni.get().getLastActuatedTabId(mNativeTask);
            int[] tabIds = ActorTaskJni.get().getTabs(mNativeTask);
            mLastKnownTargetTabId =
                    (tabIds == null || tabIds.length == 0) ? Tab.INVALID_TAB_ID : tabIds[0];
        }
        mNativeTask = 0;
    }

    private static Set<Integer> toTabIdSet(int @Nullable [] tabIds) {
        Set<Integer> tabs = new HashSet<>();
        if (tabIds != null) {
            for (int id : tabIds) {
                tabs.add(id);
            }
        }
        return tabs;
    }

    /** Native methods for ActorTask. */
    @NativeMethods
    public interface Natives {
        @Nullable
        @JniType("std::optional<std::string>")
        String getGlicConversationId(long nativeActorTaskAndroid);

        @JniType("std::string")
        String getCurrentActionName(long nativeActorTaskAndroid);

        int getState(long nativeActorTaskAndroid);

        boolean isCompleted(long nativeActorTaskAndroid);

        boolean isUnderActorControl(long nativeActorTaskAndroid);

        void pause(long nativeActorTaskAndroid);

        void resume(long nativeActorTaskAndroid);

        @JniType("std::vector<int32_t>")
        int[] getTabs(long nativeActorTaskAndroid);

        @JniType("std::vector<int32_t>")
        int[] getGlicPinnedTabs(long nativeActorTaskAndroid);

        @JniType("std::vector<int32_t>")
        int[] getLastActedTabs(long nativeActorTaskAndroid);

        int getLastActuatedTabId(long nativeActorTaskAndroid);

        boolean isActingOnTab(long nativeActorTaskAndroid, int tabId);

        boolean hasHeadlessSurface(long nativeActorTaskAndroid);
    }
}
