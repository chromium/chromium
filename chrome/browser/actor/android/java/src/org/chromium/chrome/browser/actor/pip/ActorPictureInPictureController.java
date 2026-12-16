// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.actor.pip;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.PendingIntent;
import android.app.RemoteAction;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.drawable.Icon;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Rational;
import android.util.Size;
import android.view.ViewGroup;

import androidx.activity.ComponentActivity;
import androidx.annotation.VisibleForTesting;
import androidx.core.content.ContextCompat;
import androidx.core.pip.BasicPictureInPicture;
import androidx.core.pip.PictureInPictureDelegate;
import androidx.lifecycle.Lifecycle;

import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskId;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.actor.ActorUtils;
import org.chromium.chrome.browser.actor.StoppedReason;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceManager;
import org.chromium.chrome.browser.actor.notifications.ActorBroadcastReceiver;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationFactory;
import org.chromium.chrome.browser.actor.ui.R;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions;
import org.chromium.chrome.browser.notifications.permissions.NotificationPermissionChangeNotifier;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.Executor;
import java.util.concurrent.TimeUnit;
import java.util.function.Supplier;

/**
 * Manages PiP transitions for Actor tasks with absolute priority over video PiP. Uses the AndroidX
 * PiP Jetpack library to handle seamless transitions and OS fragmentation.
 */
@NullMarked
public class ActorPictureInPictureController
        implements ActorKeyedService.Observer,
                PictureInPictureDelegate.OnPictureInPictureEventListener {

    private static final String TAG = "ActorPiPController";
    private static final long PIP_EXIT_DELAY_MS = TimeUnit.MINUTES.toMillis(1);

    private final ComponentActivity mActivity;
    private final Supplier<@Nullable Profile> mProfileSupplier;
    private final Supplier<@Nullable ViewGroup> mRootViewSupplier;
    private final Supplier<@Nullable TabModelSelector> mTabModelSelectorSupplier;
    private final Runnable mHideTabSwitcherCallback;
    private final Callback<Boolean> mToggleGlicCallback;
    private final BasicPictureInPicture mPipDelegate;
    private final Size mLastNormalSizeBeforePip;
    private final Callback<Boolean> mOnPipChangedCallback;
    private final Handler mHandler = new Handler(Looper.getMainLooper());

    private final NotificationPermissionChangeNotifier.Observer mNotificationPermissionObserver =
            new NotificationPermissionChangeNotifier.Observer() {
                @Override
                public void onAppNotificationPermissionChanged(boolean enabled) {
                    onNotificationPermissionChanged();
                }

                @Override
                public void onNotificationChannelStateChanged(String channelId, boolean enabled) {
                    if (ChromeChannelDefinitions.ChannelId.ACTOR.equals(channelId)) {
                        onNotificationPermissionChanged();
                    }
                }
            };
    private @Nullable ActorKeyedService mActorService;
    private boolean mInActorPiP;
    private boolean mIsPipEnabled;
    private @Nullable ActorPictureInPictureOverlayCoordinator mPipOverlayCoordinator;
    private @Nullable Runnable mExitPipRunnable;
    private @Nullable Runnable mTabSelectRunnable;
    private @Nullable Tab mActingTab;
    private boolean mReceivedNewIntent;
    private long mPipStartTime;

    /**
     * @param activity The ComponentActivity.
     * @param profileSupplier The supplier for the current Profile.
     * @param rootViewSupplier The supplier for the root view.
     * @param tabModelSelectorSupplier The supplier for the TabModelSelector.
     * @param hideTabSwitcherCallback Callback to exit the tab switcher.
     * @param toggleGlicCallback Callback to toggle Glic UI.
     * @param lastNormalSizeBeforePip The size of the activity before entering PiP.
     * @param onPipChangedCallback Callback to notify when PiP mode changes.
     */
    public ActorPictureInPictureController(
            ComponentActivity activity,
            Supplier<@Nullable Profile> profileSupplier,
            Supplier<@Nullable ViewGroup> rootViewSupplier,
            Supplier<@Nullable TabModelSelector> tabModelSelectorSupplier,
            Runnable hideTabSwitcherCallback,
            Callback<Boolean> toggleGlicCallback,
            Size lastNormalSizeBeforePip,
            Callback<Boolean> onPipChangedCallback) {
        this(
                activity,
                profileSupplier,
                rootViewSupplier,
                tabModelSelectorSupplier,
                hideTabSwitcherCallback,
                toggleGlicCallback,
                lastNormalSizeBeforePip,
                onPipChangedCallback,
                // Use a sequenced runner so async setPictureInPictureParams IPCs stay off the UI
                // thread while preserving FIFO order.
                PostTask.createSequencedTaskRunner(TaskTraits.USER_VISIBLE_MAY_BLOCK));
    }

    @VisibleForTesting
    ActorPictureInPictureController(
            ComponentActivity activity,
            Supplier<@Nullable Profile> profileSupplier,
            Supplier<@Nullable ViewGroup> rootViewSupplier,
            Supplier<@Nullable TabModelSelector> tabModelSelectorSupplier,
            Runnable hideTabSwitcherCallback,
            Callback<Boolean> toggleGlicCallback,
            Size lastNormalSizeBeforePip,
            Callback<Boolean> onPipChangedCallback,
            Executor pipExecutor) {
        mActivity = activity;
        mProfileSupplier = profileSupplier;
        mRootViewSupplier = rootViewSupplier;
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mHideTabSwitcherCallback = hideTabSwitcherCallback;
        mToggleGlicCallback = toggleGlicCallback;
        mLastNormalSizeBeforePip = lastNormalSizeBeforePip;
        mOnPipChangedCallback = onPipChangedCallback;
        // Initialize the AndroidX PiP delegate.
        // Activity extends ComponentActivity, so this is valid.
        mPipDelegate = new BasicPictureInPicture(activity, pipExecutor);
        mPipDelegate.addOnPictureInPictureEventListener(
                ContextCompat.getMainExecutor(activity), this);
        NotificationPermissionChangeNotifier.addObserver(mNotificationPermissionObserver);
        updatePipState();
    }

    /**
     * Called when the Activity receives a new intent.
     *
     * <p>ActorPictureInPictureController will automatically perform a tab routing attempt when PiP
     * exits. In cases where PiP exits due to non-actor initiated intent (e.g. VIEW intent), we
     * should not perform the tab routing.
     *
     * @param intent The new intent.
     */
    public void onNewIntent(Intent intent) {
        boolean isActorIntent =
                intent.getBooleanExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, false);

        // We only record mReceivedNewIntent when actor is in pip and we get intent from somewhere
        // that is not for actor, so in this case we shouldn't open tab.
        if (mInActorPiP && !isActorIntent) {
            mReceivedNewIntent = true;
        }
    }

    /** Checks if there are active Actor tasks and background actuation is not enabled. */
    public boolean shouldEnterPip() {
        if (!ActorUtils.isActorPipSupported()) return false;
        if (mActivity.isFinishing() || mActivity.isDestroyed()) return false;
        ActorKeyedService service = maybeGetActorService();
        if (service == null || service.getActiveTasksCount() <= 0) return false;
        // Checked last because it queries NotificationManager over Binder on the UI thread.
        return !ActorUtils.isBackgroundActuationEnabled();
    }

    // Notification permission decides whether a task runs in the background or in PiP. A change
    // while already in PiP leaves the Pause/Resume actions in place until the next task state
    // change or exitPictureInPicture() refreshes the PiP state.
    private void onNotificationPermissionChanged() {
        if (mInActorPiP) return;
        updatePipState();
    }

    /** Returns the current tab being acted upon by the active Actor task. */
    public @Nullable Tab getCurrentActingTab() {
        TabModelSelector selector = mTabModelSelectorSupplier.get();
        if (selector == null) return null;

        int tabId = getActiveTaskLastActuatedTabId();
        return (tabId != Tab.INVALID_TAB_ID) ? selector.getTabById(tabId) : null;
    }

    /**
     * Returns the ID of the tab most recently acted upon by the current active task, or {@link
     * Tab#INVALID_TAB_ID} if none exists.
     */
    public @TabId int getActiveTaskLastActuatedTabId() {
        maybeGetActorService();
        if (mActorService == null) return Tab.INVALID_TAB_ID;

        ActorTask task = mActorService.getCurrentActiveTask();
        if (task == null) return Tab.INVALID_TAB_ID;

        return task.getLastActuatedTabId();
    }

    /** Lazily retrieves the ActorKeyedService and registers this observer. */
    private @Nullable ActorKeyedService maybeGetActorService() {
        if (mActorService != null) return mActorService;
        Profile profile = mProfileSupplier.get();
        if (profile == null) return null;
        mActorService = ActorKeyedServiceFactory.getForProfile(profile);
        if (mActorService != null) {
            mActorService.addObserver(this);
        }
        return mActorService;
    }

    /** Replaces manual PictureInPictureParams building. */
    public void updatePipState() {
        if (mActivity.isFinishing() || mActivity.isDestroyed()) return;
        boolean active = shouldEnterPip();
        if (!active && !mIsPipEnabled) {
            return;
        }
        // The Jetpack PiP library handles auto-entry (setAutoEnterEnabled) internally
        // on Android 12+ when setEnabled(true) is called.
        try {
            mPipDelegate.setEnabled(active);
            if (active) {
                mPipDelegate.setAspectRatio(new Rational(16, 9));
                updatePausePlayActions();
            } else {
                mPipDelegate.setActions(Collections.emptyList());
            }
            mPipDelegate.commit();
            mIsPipEnabled = active;
        } catch (IllegalStateException | IllegalArgumentException e) {
            Log.e(TAG, "Failed to update PiP state", e);
        }
    }

    /** For entering PiP via fallback in onUserLeaveHint for older devices. */
    public void attemptPictureInPicture() {
        if (!shouldEnterPip()) return;
        try {
            // The Jetpack delegate has already set up the parameters in updatePipState().
            mActivity.enterPictureInPictureMode();
        } catch (IllegalStateException | IllegalArgumentException e) {
            Log.e(TAG, "Failed to enter PiP mode manually", e);
        }
    }

    // ActorKeyedService.Observer implementation
    @Override
    public void onTaskStateChanged(int taskId, @ActorTaskState int newState) {
        // TODO(crbug.com/491976823): Store active task ID and clear on task complete.
        updatePipState();

        ActorKeyedService service = maybeGetActorService();
        ActorTask task = (service != null) ? service.getTask(taskId) : null;

        if (ActorUtils.isCompletedState(newState) || (task != null && task.isCompleted())) {
            stopOffscreenRendering();
            checkAndExitPipIfFinished();
        } else if (shouldEnterPip()) {
            cancelPendingExit();
        }

        if (mInActorPiP && mPipOverlayCoordinator != null) {
            mPipOverlayCoordinator.updateStatus(newState);
        }
    }

    private void checkAndExitPipIfFinished() {
        if (!mInActorPiP) return;

        if (shouldEnterPip()) {
            cancelPendingExit();
            return;
        }

        if (mExitPipRunnable != null) return;

        Log.i(TAG, "No active tasks remaining. Scheduling PiP exit in 1 min.");
        mExitPipRunnable =
                () -> {
                    mExitPipRunnable = null;
                    if (mInActorPiP && !shouldEnterPip()) {
                        Log.i(TAG, "Exiting PiP after 1 min delay.");
                        ActorMetrics.getInstance().setIsInPip(false);
                        mInActorPiP = false;
                        hideOverlay();
                        mActivity.moveTaskToBack(true);
                        ActorMetrics.recordPipStatus(ActorMetrics.ActorPipStatus.EXITED);
                        ActorMetrics.recordPipExitReason(ActorMetrics.ActorPipExitReason.COMPLETED);
                        long duration = SystemClock.elapsedRealtime() - mPipStartTime;
                        ActorMetrics.recordPipDuration(duration);
                    }
                };
        mHandler.postDelayed(mExitPipRunnable, PIP_EXIT_DELAY_MS);
    }

    private void cancelPendingExit() {
        if (mExitPipRunnable != null) {
            mHandler.removeCallbacks(mExitPipRunnable);
            mExitPipRunnable = null;
        }
    }

    private void updatePausePlayActions() {
        maybeGetActorService();
        if (mActorService == null) return;

        ActorTask task = mActorService.getCurrentActiveTask();
        List<RemoteAction> actions = new ArrayList<>();

        if (task != null) {
            RemoteAction action = createPauseResumeActionForState(task.getId(), task.getState());
            if (action != null) {
                actions.add(action);
            }
        }

        mPipDelegate.setActions(actions);
    }

    private @Nullable RemoteAction createPauseResumeActionForState(
            @ActorTaskId int taskId, @ActorTaskState int state) {
        boolean isWorking = ActorUtils.isRunningState(state);
        boolean isPaused = ActorUtils.isPausedState(state);

        if (!isWorking && !isPaused) return null;

        String actionName =
                isPaused
                        ? NotificationConstants.ACTION_ACTOR_RESUME
                        : NotificationConstants.ACTION_ACTOR_PAUSE;

        int iconRes =
                isPaused ? R.drawable.ic_play_arrow_white_24dp : R.drawable.ic_pause_white_24dp;

        String text =
                mActivity.getString(
                        isPaused
                                ? R.string.actor_pip_paused_status
                                : R.string.actor_pip_working_status);

        Intent intent = createIntentForPauseResumeAction(taskId, actionName);

        // Use taskId as the requestCode alongside the profile-scoped intent identifier so
        // pre-registering PictureInPictureParams on another Activity does not reuse a shared
        // PendingIntent and overwrite another Activity's live or pre-registered PiP RemoteAction
        // extras under FLAG_UPDATE_CURRENT.
        PendingIntent pendingIntent =
                PendingIntent.getBroadcast(
                        mActivity,
                        taskId,
                        intent,
                        PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);

        return new RemoteAction(
                Icon.createWithResource(mActivity, iconRes), text, text, pendingIntent);
    }

    /** Handles when the Activity enters/exits PiP. */
    @Override
    public void onPictureInPictureEvent(
            PictureInPictureDelegate.Event event, @Nullable Configuration newConfig) {
        if (event == PictureInPictureDelegate.Event.ENTERED) {
            enterPictureInPicture();
        } else if (event == PictureInPictureDelegate.Event.EXITED) {
            exitPictureInPicture();
        }
    }

    /** Expose to Activity to guarantee UI reset during framework exits. */
    public void onFrameworkExitedPictureInPicture() {
        ThreadUtils.runOnUiThreadBlocking(this::exitPictureInPicture);
    }

    private void enterPictureInPicture() {
        if (!shouldEnterPip()) return;

        if (mTabSelectRunnable != null) {
            mHandler.removeCallbacks(mTabSelectRunnable);
            mTabSelectRunnable = null;
        }

        ActorMetrics.getInstance().setIsInPip(true);

        mInActorPiP = true;
        mPipStartTime = SystemClock.elapsedRealtime();
        mReceivedNewIntent = false;
        mActingTab = getCurrentActingTab();
        ActorMetrics.recordPipStatus(ActorMetrics.ActorPipStatus.ENTERED);
        startOffscreenRendering();
        showOverlay();
        checkAndExitPipIfFinished();

        ActorForegroundServiceManager manager = ActorForegroundServiceManager.getInstance();
        if (manager != null) {
            manager.resendWorkingNotifications();
        }
    }

    private void exitPictureInPicture() {
        if (!mInActorPiP) return;

        ActorMetrics.getInstance().setIsInPip(false);

        mInActorPiP = false;
        ActorMetrics.recordPipStatus(ActorMetrics.ActorPipStatus.EXITED);

        long duration = SystemClock.elapsedRealtime() - mPipStartTime;
        ActorMetrics.recordPipDuration(duration);

        // Delay the tab selection to ensure it runs after onNewIntent has been processed.
        // This allows us to detect if the expansion was caused by a new intent (e.g. launcher icon
        // or external link) vs a manual expand button click.
        mTabSelectRunnable =
                () -> {
                    mTabSelectRunnable = null;
                    if (mActivity
                            .getLifecycle()
                            .getCurrentState()
                            .isAtLeast(Lifecycle.State.STARTED)) {
                        maybeSelectActingTabOnExpand();
                    } else {
                        ActorMetrics.recordPipExitReason(ActorMetrics.ActorPipExitReason.CLOSE);
                    }
                };
        mHandler.post(mTabSelectRunnable);

        // TODO(crbug.com/595223129): Skip this when a BackgroundSession owns mActingTab.
        stopOffscreenRendering();
        hideOverlay();
        updatePipState();
        cancelPendingExit();
    }

    private void maybeSelectActingTabOnExpand() {
        // If the activity was resumed with a new intent that is not an Actor intent (e.g. launcher
        // icon, external link), we should not select the acting tab. This allows the normal
        // Chrome intent handling to take over.
        if (mReceivedNewIntent) {
            mReceivedNewIntent = false;
            ActorMetrics.recordPipExitReason(ActorMetrics.ActorPipExitReason.CLOSE);
            return;
        }

        ActorMetrics.recordPipExitReason(ActorMetrics.ActorPipExitReason.EXPAND);
        ActorMetrics.recordPipUserInteraction(ActorMetrics.ActorPipUserInteraction.EXPAND);
        TabModelSelector selector = mTabModelSelectorSupplier.get();
        if (selector == null) return;

        int tabId = getActiveTaskLastActuatedTabId();
        Tab tab = (tabId != Tab.INVALID_TAB_ID) ? selector.getTabById(tabId) : null;

        if (tab != null) {
            mHideTabSwitcherCallback.run();
            selector.selectModel(tab.isIncognitoBranded());
            TabModelUtils.selectTabById(selector, tabId, TabSelectionType.FROM_USER);

            mToggleGlicCallback.onResult(true);
        }
    }

    private void startOffscreenRendering() {
        if (mActingTab == null || mActingTab.getWebContents() == null) return;

        if (mOnPipChangedCallback != null) mOnPipChangedCallback.onResult(true);
        OffscreenRenderingManager.getInstance()
                .startOffscreenRendering(
                        mActingTab,
                        mLastNormalSizeBeforePip.getWidth(),
                        mLastNormalSizeBeforePip.getHeight());
    }

    private void stopOffscreenRendering() {
        if (mActingTab == null || mActingTab.getWebContents() == null) return;

        OffscreenRenderingManager.getInstance().stopOffscreenRendering(mActingTab);
        if (mOnPipChangedCallback != null) mOnPipChangedCallback.onResult(false);

        mActingTab = null;
    }

    /** Called when the Activity is destroyed. */
    public void destroy() {
        if (mInActorPiP) {
            ActorMetrics.getInstance().setIsInPip(false);
            mInActorPiP = false;
        }
        cancelPendingExit();
        if (mTabSelectRunnable != null) {
            mHandler.removeCallbacks(mTabSelectRunnable);
            mTabSelectRunnable = null;
        }
        if (mPipOverlayCoordinator != null) {
            mPipOverlayCoordinator.destroy();
            mPipOverlayCoordinator = null;
        }

        NotificationPermissionChangeNotifier.removeObserver(mNotificationPermissionObserver);

        if (mActorService != null) {
            // With background actuation, tasks outlive the activity and continue in the
            // foreground service. Check for active tasks first to skip the Binder IPC when idle.
            List<ActorTask> activeTasks = mActorService.getActiveTasks();
            if (!activeTasks.isEmpty() && !ActorUtils.isBackgroundActuationEnabled()) {
                for (ActorTask task : activeTasks) {
                    mActorService.stopTask(task.getId(), StoppedReason.SHUTDOWN);
                }
            }
            mActorService.removeObserver(this);
            mActorService = null;
        }
        mPipDelegate.removeOnPictureInPictureEventListener(this);
        // If the activity is finishing/destroyed, the OS will sweep up PiP parameters
        // automatically.
        if (!mActivity.isFinishing() && !mActivity.isDestroyed()) {
            mPipDelegate.setEnabled(false).setActions(Collections.emptyList()).commit();
        }
        mIsPipEnabled = false;
        // Only release the acting tab; other tabs may still be rendering offscreen for background
        // actuation.
        if (mActingTab != null && mActingTab.getWebContents() != null) {
            // TODO(crbug.com/595223129): Skip this when a BackgroundSession owns mActingTab.
            OffscreenRenderingManager.getInstance().stopOffscreenRendering(mActingTab);
        }
        mActingTab = null;
    }

    @VisibleForTesting
    Intent createIntentForPauseResumeAction(@ActorTaskId int taskId, String actionName) {
        Intent intent = new Intent(mActivity, ActorBroadcastReceiver.class).setAction(actionName);

        Profile profile = mProfileSupplier.get();
        if (profile != null) {
            ProfileTokenUtils.addProfileToIntent(profile, intent);
        }

        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_PAUSE_RESUME_SOURCE,
                ActorMetrics.ActorPauseResumeSource.PIP);
        return intent;
    }

    private void showOverlay() {
        if (mPipOverlayCoordinator == null) {
            ViewGroup parent = mRootViewSupplier.get();
            if (parent == null) return;
            mPipOverlayCoordinator = new ActorPictureInPictureOverlayCoordinator(mActivity, parent);
        }

        assumeNonNull(mPipOverlayCoordinator);
        mPipOverlayCoordinator.setVisibility(true);

        ActorKeyedService service = maybeGetActorService();
        if (service != null) {
            ActorTask task = service.getCurrentActiveTask();
            if (task != null) {
                mPipOverlayCoordinator.updateTitle(task.getTitle());
                mPipOverlayCoordinator.updateStatus(task.getState());
                updatePipState();
            }
        }
    }

    private void hideOverlay() {
        if (mPipOverlayCoordinator != null) {
            mPipOverlayCoordinator.setVisibility(false);
        }
    }

    void setOverlayCoordinatorForTesting(ActorPictureInPictureOverlayCoordinator coordinator) {
        mPipOverlayCoordinator = coordinator;
    }

    public void setInActorPiPForTesting(boolean inPiP) {
        mInActorPiP = inPiP;
    }
}
