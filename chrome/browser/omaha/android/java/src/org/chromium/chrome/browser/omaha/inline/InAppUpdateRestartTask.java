// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omaha.inline;

import android.content.Context;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import com.google.android.gms.tasks.Task;
import com.google.android.play.core.appupdate.AppUpdateManager;
import com.google.android.play.core.appupdate.AppUpdateManagerFactory;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omaha.inline.InAppUpdatePolicy.RestartMode;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostUtils;
import org.chromium.components.background_task_scheduler.BackgroundTask;
import org.chromium.components.background_task_scheduler.TaskParameters;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * Background task that silently installs a downloaded in-app update while Chrome is in the
 * background. When the persisted downloaded flag is set and Chrome has no visible activities,
 * incognito tabs, or active foreground services, it invokes {@link
 * AppUpdateManager#completeUpdate()}. An active foreground service is the only non-terminal skip:
 * the task finishes and reschedules itself with capped exponential backoff.
 *
 * <p>The task does not call {@link AppUpdateManager#getAppUpdateInfo()} first. That query depends
 * on a Play server round trip, so while offline it cannot report a downloaded update: depending on
 * the Play Core client, Play either fails it or answers "no update available". {@code
 * completeUpdate()} reads only Play's local state, so it works offline and reports a missing
 * download itself.
 *
 * <p>Note: This task runs in a cold background JobScheduler process without native libraries
 * loaded. Never call native-backed {@code ChromeFeatureList} methods (such as {@code isEnabled()}
 * or {@code getFieldTrialParam*()}) or other native/{@code Profile} code; use {@code CachedFlag},
 * {@code CachedFeatureParam}, and {@code SharedPreferences} instead.
 *
 * <p>Events recorded by this task in a cold Java-only process may be lost if Google Play replaces
 * the package and kills the process before native initializes in that process, so
 * CompleteUpdateCalled undercounts the dismiss-from-Recents case. The final install outcome should
 * be measured at the next launch.
 */
@NullMarked
public class InAppUpdateRestartTask implements BackgroundTask {
    @VisibleForTesting
    static final String HISTOGRAM_EVENT = "Android.InAppUpdate.BackgroundRestart.Event";

    // Same tag as the rest of the in-app update flow so one logcat filter covers it.
    private static final String TAG = "InAppUpdateFlow";

    @IntDef({
        PreconditionResult.OK,
        PreconditionResult.SKIPPED_TERMINAL,
        PreconditionResult.SKIPPED_FOREGROUND_SERVICE
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface PreconditionResult {
        int OK = 0;
        int SKIPPED_TERMINAL = 1;
        int SKIPPED_FOREGROUND_SERVICE = 2;
    }

    private static @Nullable AppUpdateManager sAppUpdateManagerForTesting;

    // BackgroundTaskJobService removes the task on stop; a late taskFinished() hits
    // "non-current task". Volatile because it is read on the background worker thread before
    // invoking Play Core.
    private volatile boolean mStopped;

    public static void setAppUpdateManagerForTesting(@Nullable AppUpdateManager manager) {
        sAppUpdateManagerForTesting = manager;
        ResettersForTesting.register(() -> sAppUpdateManagerForTesting = null);
    }

    @Override
    public boolean onStartTask(
            Context context, TaskParameters taskParameters, TaskFinishedCallback callback) {
        InAppUpdateRestartScheduler.onTaskStarted();
        Log.i(TAG, "InAppUpdateRestartTask.onStartTask");

        int retryCount =
                taskParameters.getExtras().getInt(InAppUpdateRestartScheduler.EXTRA_RETRY_COUNT, 0);

        @PreconditionResult int preconditions = checkPreconditions(/* isInitialCheck= */ true);
        if (preconditions != PreconditionResult.OK) {
            if (preconditions == PreconditionResult.SKIPPED_FOREGROUND_SERVICE) {
                // Post after returning false so BackgroundTaskJobService finishes tearing down the
                // current job before the same job ID is rescheduled.
                PostTask.postTask(
                        TaskTraits.UI_DEFAULT,
                        () ->
                                InAppUpdateRestartScheduler.scheduleForegroundServiceRetry(
                                        retryCount));
            }
            return false;
        }

        Context appContext =
                context.getApplicationContext() != null ? context.getApplicationContext() : context;
        AppUpdateManager testManager = sAppUpdateManagerForTesting;
        // Initialize Play Core and trigger completeUpdate() off the JobService main thread so
        // Play Core's PackageManager IPCs and HandlerThread startup do not block onStartJob().
        // USER_VISIBLE_MAY_BLOCK avoids prolonging the JobScheduler wakelock and narrows the
        // window for Chrome to be launched before completeUpdate() runs.
        PostTask.postTask(
                TaskTraits.USER_VISIBLE_MAY_BLOCK,
                () ->
                        runCompleteUpdateOnBackgroundThread(
                                appContext, testManager, retryCount, callback));

        return true;
    }

    private void runCompleteUpdateOnBackgroundThread(
            Context appContext,
            @Nullable AppUpdateManager testManager,
            int retryCount,
            TaskFinishedCallback callback) {
        if (mStopped) {
            return;
        }
        AppUpdateManager manager;
        try {
            manager =
                    testManager != null ? testManager : AppUpdateManagerFactory.create(appContext);
            if (mStopped) {
                return;
            }
            // Re-check thread-safe preconditions after Play Core setup: onStartTask() already
            // cleared the scheduled flag, so state changes while this worker was queued will not
            // cancel the job via onStopTask().
            @PreconditionResult int preconditions = checkPreconditions(/* isInitialCheck= */ false);
            if (preconditions != PreconditionResult.OK) {
                // When retrying for a foreground service, finish first so BackgroundTaskJobService
                // removes the current task before rescheduling the same job ID.
                Runnable afterFinish =
                        preconditions == PreconditionResult.SKIPPED_FOREGROUND_SERVICE
                                ? () ->
                                        InAppUpdateRestartScheduler.scheduleForegroundServiceRetry(
                                                retryCount)
                                : null;
                finishTaskOnUiThread(callback, afterFinish);
                return;
            }
        } catch (RuntimeException e) {
            // Setup exceptions finish the job without recording COMPLETE_UPDATE_FAILED so the
            // failure bucket stays a subset of COMPLETE_UPDATE_CALLED.
            Log.e(TAG, "InAppUpdateRestartTask: Failed to prepare completeUpdate", e);
            finishTaskOnUiThread(callback, /* afterFinish= */ null);
            return;
        }
        if (mStopped) {
            return;
        }
        Log.i(TAG, "InAppUpdateRestartTask: Calling completeUpdate().");
        recordEvent(InAppUpdateBackgroundRestartEvent.COMPLETE_UPDATE_CALLED);
        try {
            InAppUpdateInstaller.completeUpdate(manager)
                    .addOnCompleteListener(
                            completeTask -> onCompleteUpdateResult(completeTask, callback));
        } catch (RuntimeException e) {
            Log.e(TAG, "InAppUpdateRestartTask: Failed to call completeUpdate", e);
            recordEvent(InAppUpdateBackgroundRestartEvent.COMPLETE_UPDATE_FAILED);
            finishTaskOnUiThread(callback, /* afterFinish= */ null);
        }
    }

    private void finishTaskOnUiThread(
            TaskFinishedCallback callback, @Nullable Runnable afterFinish) {
        PostTask.postTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    if (!mStopped) {
                        callback.taskFinished(false);
                        if (afterFinish != null) {
                            afterFinish.run();
                        }
                    }
                });
    }

    @Override
    public boolean onStopTask(Context context, TaskParameters taskParameters) {
        Log.i(TAG, "InAppUpdateRestartTask.onStopTask");
        mStopped = true;
        return false;
    }

    private void onCompleteUpdateResult(Task<Void> completeTask, TaskFinishedCallback callback) {
        ThreadUtils.assertOnUiThread();
        if (mStopped) {
            return;
        }

        Exception completeException = completeTask.getException();
        if (completeTask.isSuccessful()) {
            Log.i(TAG, "InAppUpdateRestartTask: completeUpdate() succeeded.");
        } else if (InAppUpdateInstaller.isDownloadNotPresent(completeException)) {
            // Play no longer holds the download that the flag referred to, for example after it
            // installed the update itself or removed an old download. InAppUpdateInstaller leaves
            // the flag cleared, so no further task is scheduled for it.
            Log.i(TAG, "InAppUpdateRestartTask: Play holds no downloaded update.");
            recordEvent(InAppUpdateBackgroundRestartEvent.COMPLETE_UPDATE_DOWNLOAD_NOT_PRESENT);
        } else {
            if (completeException != null) {
                Log.e(TAG, "InAppUpdateRestartTask: completeUpdate() failed", completeException);
            } else {
                Log.e(TAG, "InAppUpdateRestartTask: completeUpdate() failed");
            }
            recordEvent(InAppUpdateBackgroundRestartEvent.COMPLETE_UPDATE_FAILED);
        }
        callback.taskFinished(false);
    }

    private static @PreconditionResult int checkPreconditions(boolean isInitialCheck) {
        if (!InAppUpdatePolicy.isUpdateDownloaded()) {
            Log.i(TAG, "InAppUpdateRestartTask: Update not downloaded.");
            recordEvent(InAppUpdateBackgroundRestartEvent.SKIPPED_NOT_DOWNLOADED);
            return PreconditionResult.SKIPPED_TERMINAL;
        }

        if (isInitialCheck && InAppUpdatePolicy.getRestartMode() == RestartMode.SNACKBAR) {
            Log.i(TAG, "InAppUpdateRestartTask: Mode is snackbar, skipping.");
            return PreconditionResult.SKIPPED_TERMINAL;
        }

        // The browser process initializes ApplicationStatus in Application.onCreate, so this is
        // defensive; an uninitialized ApplicationStatus means no activity exists in this process.
        if (ApplicationStatus.isInitialized() && ApplicationStatus.hasVisibleActivities()) {
            Log.i(TAG, "InAppUpdateRestartTask: Activity visible, skipping.");
            recordEvent(InAppUpdateBackgroundRestartEvent.SKIPPED_VISIBLE_AT_RUN);
            return PreconditionResult.SKIPPED_TERMINAL;
        }

        // IncognitoTabHostRegistry is unsynchronized and must only be read on the UI thread.
        if (isInitialCheck && IncognitoTabHostUtils.doIncognitoTabsExist()) {
            Log.i(TAG, "InAppUpdateRestartTask: Incognito tabs open, skipping.");
            recordEvent(InAppUpdateBackgroundRestartEvent.SKIPPED_INCOGNITO);
            return PreconditionResult.SKIPPED_TERMINAL;
        }

        if (InAppUpdatePolicy.isForegroundServiceActive()) {
            Log.i(TAG, "InAppUpdateRestartTask: Foreground service active, skipping.");
            recordEvent(InAppUpdateBackgroundRestartEvent.SKIPPED_FOREGROUND_SERVICE);
            return PreconditionResult.SKIPPED_FOREGROUND_SERVICE;
        }

        return PreconditionResult.OK;
    }

    /** Records to {@link #HISTOGRAM_EVENT}; shared with {@link InAppUpdateRestartScheduler}. */
    static void recordEvent(@InAppUpdateBackgroundRestartEvent int event) {
        RecordHistogram.recordEnumeratedHistogram(
                HISTOGRAM_EVENT, event, InAppUpdateBackgroundRestartEvent.COUNT);
    }
}
