// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.background_task_scheduler;

import org.chromium.build.annotations.NullMarked;

/**
 * Generic factory interface to inject into {@link BackgroundTaskSchedulerFactory}.
 * Exposes the interface call for getting the BackgroundTask class instance from the task id.
 */
@NullMarked
public interface BackgroundTaskFactory {
    /**
     * Creates a BackgroundTask class instance for a given task id.
     *
     * @param taskId the task id for which to create a BackgroundTask class instance.
     * @return an instance of the corresponding BackgroundTask class or null if task id is unknown.
     */
    BackgroundTask getBackgroundTaskFromTaskId(int taskId);

    /**
     * Returns whether the app has visible UI. Used to schedule IPCs on background threads in order
     * to avoid jank.
     */
    default boolean hasVisibleActivities() {
        return false;
    }
}
