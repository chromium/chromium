// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.background_task_scheduler;

import org.jni_zero.JNINamespace;
import org.jni_zero.NativeMethods;

import org.chromium.base.FeatureMap;
import org.chromium.base.MutableFlagWithSafeDefault;
import org.chromium.build.annotations.NullMarked;

/** Java accessor for state of BackgroundTaskScheduler feature flags. */
@JNINamespace("background_task")
@NullMarked
public final class BackgroundTaskSchedulerFeatureMap extends FeatureMap {
    public static final String BACKGROUND_TASK_SCHEDULER_ASYNC_IPC =
            "BackgroundTaskSchedulerAsyncIpc";

    private static final BackgroundTaskSchedulerFeatureMap sInstance =
            new BackgroundTaskSchedulerFeatureMap();

    /**
     * Safe to query before native initialization (returns false until native FeatureList is
     * initialized, then caches the native flag value).
     */
    public static final MutableFlagWithSafeDefault BACKGROUND_TASK_SCHEDULER_ASYNC_IPC_FLAG =
            sInstance.mutableFlagWithSafeDefault(BACKGROUND_TASK_SCHEDULER_ASYNC_IPC, false);

    private BackgroundTaskSchedulerFeatureMap() {}

    /** Returns the singleton {@link BackgroundTaskSchedulerFeatureMap}. */
    public static BackgroundTaskSchedulerFeatureMap getInstance() {
        return sInstance;
    }

    /** Convenience method to call {@link #isEnabledInNative(String)} statically. */
    public static boolean isEnabled(String featureName) {
        return getInstance().isEnabledInNative(featureName);
    }

    @Override
    protected long getNativeMap() {
        return BackgroundTaskSchedulerFeatureMapJni.get().getNativeMap();
    }

    @NativeMethods
    interface Natives {
        long getNativeMap();
    }
}
