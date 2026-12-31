// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import android.app.Activity;
import android.app.Notification;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.IBinder;
import android.text.TextUtils;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.ServiceImpl;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.actor.background_tabs.ActorTabStateHelper;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationFactory;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicIntentConstants;
import org.chromium.chrome.browser.init.AsyncInitializationActivity;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDelegateFactory;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorSupplier;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.WindowAndroid;

import java.util.Set;

/** Android implementation of {@link ActorForegroundServiceController}. */
@NullMarked
@ServiceImpl(ActorForegroundServiceController.class)
public class ActorForegroundServiceControllerImpl implements ActorForegroundServiceController {
    private static final String TAG = "ActorFgsController";
    private @Nullable ActorBackgroundActuationManager mBackgroundActuationManager;
    private @Nullable Runnable mOnConnectedRunnable;
    private @Nullable ActorForegroundServiceImpl mBoundService;

    private final ServiceConnection mConnection =
            new ServiceConnection() {
                @Override
                public void onServiceConnected(ComponentName className, IBinder service) {
                    if (service instanceof ActorForegroundServiceImpl.LocalBinder binder) {
                        mBoundService = binder.getService();
                    } else {
                        Log.w(TAG, "Unexpected binder type.");
                    }

                    if (mOnConnectedRunnable != null) {
                        mOnConnectedRunnable.run();
                    }
                }

                @Override
                public void onServiceDisconnected(ComponentName componentName) {
                    if (BuildConfig.ENABLE_ASSERTS) {
                        Log.i(TAG, "Service disconnected: " + componentName);
                    }
                    mBoundService = null;
                    destroyBackgroundActuationManager();
                }
            };

    @Override
    public void startAndBindService(Runnable onConnected) {
        ensureBackgroundActuationManagerCreated();
        mOnConnectedRunnable = onConnected;
        Context context = ContextUtils.getApplicationContext();
        ActorForegroundServiceImpl.startActorForegroundService(context);
        Intent intent = new Intent(context, ActorForegroundService.class);
        context.bindService(intent, mConnection, Context.BIND_AUTO_CREATE);
    }

    @Override
    public void unbindService() {
        ContextUtils.getApplicationContext().unbindService(mConnection);
        mBoundService = null;
        mOnConnectedRunnable = null;
        destroyBackgroundActuationManager();
    }

    @Override
    public boolean isConnected() {
        return mBoundService != null;
    }

    @Override
    public void startOrUpdateForegroundService(
            int newNotificationId, Notification newNotification) {
        if (mBoundService == null) {
            if (BuildConfig.ENABLE_ASSERTS) {
                Log.i(TAG, "Cannot update foreground service: not connected.");
            }
            return;
        }
        ensureBackgroundActuationManagerCreated();
        mBoundService.startOrUpdateForegroundService(newNotificationId, newNotification);
    }

    @Override
    public void stopActorForegroundService(int flags) {
        if (mBoundService == null) {
            if (BuildConfig.ENABLE_ASSERTS) {
                Log.w(TAG, "Cannot stop foreground service: not connected.");
            }
            return;
        }
        mBoundService.stopActorForegroundService(flags);
    }

    @Override
    public void transitionActiveTasksToBackground(TabModelSelector selector) {
        ThreadUtils.assertOnUiThread();
        if (mBoundService == null) return;
        assert mBackgroundActuationManager != null;
        mBackgroundActuationManager.transitionActiveTasksToBackground(selector);
    }

    @Override
    public void restoreActiveWindowBackgroundTabs(
            TabModelSelector selector,
            WindowAndroid window,
            TabDelegateFactory tabDelegateFactory,
            long waitDurationMs,
            boolean isColdStart) {
        ThreadUtils.assertOnUiThread();
        if (mBackgroundActuationManager == null) return;
        int activeWindowId =
                TabWindowManagerSingleton.getInstance().getWindowIdForSelector(selector);
        if (activeWindowId == TabWindowManager.INVALID_WINDOW_ID) return;

        mBackgroundActuationManager.restoreActiveWindowBackgroundTabs(
                selector, activeWindowId, window, tabDelegateFactory, waitDurationMs, isColdStart);
    }

    @Override
    public void destroyBackgroundActuationManager() {
        if (mBackgroundActuationManager != null) {
            mBackgroundActuationManager.destroy();
            mBackgroundActuationManager = null;
        }
    }

    @Override
    public void startBackgroundActuation(Profile profile, String glicTriggerMessageId) {
        ThreadUtils.assertOnUiThread();
        if (isTabbedActivityVisible()) {
            ActorKeyedService actorService = ActorKeyedServiceFactory.getForProfile(profile);
            if (actorService != null) {
                Tab appendedTab = generateForegroundTabForTask();
                if (appendedTab != null) {
                    actorService.setTabReady(appendedTab, glicTriggerMessageId);
                } else {
                    actorService.notifyBackgroundSetupFailed(glicTriggerMessageId);
                }
            }
            return;
        }
        if (DeviceInfo.isDesktop()) {
            ActorKeyedService actorService = ActorKeyedServiceFactory.getForProfile(profile);
            if (actorService != null) {
                actorService.notifyBackgroundSetupFailed(glicTriggerMessageId);
            }
            return;
        }
        ensureBackgroundActuationManagerCreated();
        assert mBackgroundActuationManager != null;
        mBackgroundActuationManager.startBackgroundActuation(profile, glicTriggerMessageId);
    }

    @Override
    public void provisionBackgroundTabForTask(
            Profile profile, int taskId, Callback<@Nullable Tab> callback) {
        ThreadUtils.assertOnUiThread();
        if (!ActorUtils.isBackgroundActuationEnabled()) {
            callback.onResult(null);
            return;
        }
        ensureBackgroundActuationManagerCreated();
        assert mBackgroundActuationManager != null;
        mBackgroundActuationManager.provisionBackgroundTabForTask(profile, taskId, callback);
    }

    @Override
    public void discardBackgroundTabForTask(Profile profile, int taskId, Tab tab) {
        ThreadUtils.assertOnUiThread();
        if (mBackgroundActuationManager != null) {
            mBackgroundActuationManager.discardBackgroundTabForTask(profile, taskId, tab);
        }
    }

    @Override
    public int getWindowIdForTask(int taskId) {
        return mBackgroundActuationManager != null
                ? mBackgroundActuationManager.getWindowIdForTask(taskId)
                : TabWindowManager.INVALID_WINDOW_ID;
    }

    @Override
    public @Nullable Intent createTrustedBringTabToFrontIntent(
            int taskId,
            @TabId int targetTabId,
            @Nullable String glicConversationId,
            @ActorTaskState int taskState,
            @ActorRoutingSource int routingSource) {
        assert routingSource != ActorRoutingSource.INVALID;
        Intent intent =
                IntentHandler.createTrustedBringTabToFrontIntent(
                        targetTabId,
                        routingSource == ActorRoutingSource.NOTIFICATION
                                ? IntentHandler.BringToFrontSource.NOTIFICATION
                                : IntentHandler.BringToFrontSource.INVALID);
        intent.putExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, true);
        if (ChromeFeatureList.sActorNotificationIntentRouting.isEnabled()
                && !TextUtils.isEmpty(glicConversationId)) {
            intent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, glicConversationId);
        }
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, taskState);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE, routingSource);
        return intent;
    }

    @Override
    public Intent createTrustedPendingActorTaskNewTabIntent() {
        Context context = ContextUtils.getApplicationContext();
        Intent intent =
                IntentHandler.createTrustedOpenNewTabIntent(context, /* incognito= */ false);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.putExtra(GlicIntentConstants.EXTRA_GLIC_PENDING_ACTOR_TASK, true);
        return intent;
    }

    @Override
    public boolean isActivityVisibleForTabs(Set<Integer> tabIds) {
        return isActivityVisibleForTabs(tabIds, /* allowNtp= */ false);
    }

    @Override
    public boolean isActivityVisibleForTabsIncludingNtp(Set<Integer> tabIds) {
        return isActivityVisibleForTabs(tabIds, /* allowNtp= */ true);
    }

    private boolean isActivityVisibleForTabs(Set<Integer> tabIds, boolean allowNtp) {
        ThreadUtils.assertOnUiThread();
        // TODO(crbug.com/494093802): When the task first starts and ends, getTabs is empty, so
        // there is no way to tell which window shows the task. Only trust the focused window then.
        if (tabIds.isEmpty()) {
            Activity focusedActivity = ApplicationStatus.getLastTrackedFocusedActivity();
            return focusedActivity != null
                    && isWindowVisibleForTabs(focusedActivity, tabIds, allowNtp);
        }

        // Check every window, not just the focused one: in split screen and desktop windowing,
        // unfocused windows stay visible.
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (isWindowVisibleForTabs(activity, tabIds, allowNtp)) return true;
        }
        return false;
    }

    private static boolean isWindowVisibleForTabs(
            Activity activity, Set<Integer> tabIds, boolean allowNtp) {
        if (!(activity instanceof AsyncInitializationActivity asyncInitActivity)) return false;
        if (!isActivityVisible(asyncInitActivity)) return false;

        // Only set when window occlusion optimizations are enabled. Covers desktop windows that
        // stay resumed while another window fully covers them.
        WindowAndroid window = asyncInitActivity.getWindowAndroid();
        if (window == null || window.getOcclusionSupplier().get()) return false;

        // Custom tabs and webapps also have a TabModelSelector, but only tabbed windows get a
        // TabWindowManager window ID.
        TabModelSelector selector = TabModelSelectorSupplier.getValueOrNullFrom(window);
        TabWindowManager tabWindowManager = TabWindowManagerSingleton.getInstanceIfCreated();
        if (selector == null
                || selector.isIncognitoBrandedModelSelected()
                || tabWindowManager == null
                || tabWindowManager.getWindowIdForSelector(selector)
                        == TabWindowManager.INVALID_WINDOW_ID) {
            return false;
        }

        // If the user is on the NTP, there are no visible indicators of a background task, so
        // treat it as not visible unless allowNtp is enabled for this NTP tab (or tabIds is empty).
        Tab currentTab = selector.getCurrentTab();
        if (currentTab != null && UrlUtilities.isNtpUrl(currentTab.getUrl())) {
            boolean isNtpAllowed =
                    allowNtp && (tabIds.isEmpty() || tabIds.contains(currentTab.getId()));
            if (!isNtpAllowed) return false;
        }

        if (tabIds.isEmpty()) return true;

        for (int tabId : tabIds) {
            if (selector.getTabById(tabId) != null) return true;
        }

        return false;
    }

    @Override
    public boolean isTabbedActivityVisible() {
        ThreadUtils.assertOnUiThread();
        int windowId = MultiWindowUtils.getInstanceIdForViewIntent();
        if (windowId == TabWindowManager.INVALID_WINDOW_ID) return false;

        Activity activity = MultiWindowUtils.getActivityById(windowId);
        if (activity == null) return false;

        return isActivityVisible(activity);
    }

    private static boolean isActivityVisible(Activity activity) {
        if (activity.isInPictureInPictureMode()) return false;
        if (activity.isFinishing() || activity.isDestroyed()) return false;

        int state = ApplicationStatus.getStateForActivity(activity);
        return state == ActivityState.STARTED
                || state == ActivityState.RESUMED
                || state == ActivityState.PAUSED;
    }

    private static @Nullable Tab generateForegroundTabForTask() {
        int windowId = MultiWindowUtils.getInstanceIdForViewIntent();
        Activity activity = MultiWindowUtils.getActivityById(windowId);
        if (activity instanceof AsyncInitializationActivity) {
            TabModelSelector selector =
                    TabModelSelectorSupplier.getValueOrNullFrom(
                            ((AsyncInitializationActivity) activity).getWindowAndroid());
            if (selector != null) {
                Tab lastActiveTab = selector.getCurrentTab();
                if (lastActiveTab != null
                        && !lastActiveTab.isIncognito()
                        && UrlUtilities.isNtpUrl(lastActiveTab.getUrl())) {
                    return lastActiveTab;
                }
                TabModel model = selector.getModel(false);
                if (model != null) {
                    TabCreator tabCreator = model.getTabCreator();
                    if (tabCreator != null) {
                        return tabCreator.createNewTab(
                                new LoadUrlParams("about:blank"),
                                TabLaunchType.FROM_TAB_LIST_INTERFACE_BACKGROUND,
                                null);
                    }
                }
            }
        }
        return null;
    }

    @Override
    public void onMessageTriggerTaskStopped(String contextId) {
        // If a background session is active for the task and no associated actor task yet,
        // it needs to be cleaned up here.
        if (mBackgroundActuationManager != null) {
            mBackgroundActuationManager.cleanupContext(contextId);
        }
    }

    @Override
    public void onTaskCompleted(ActorKeyedService service, int taskId) {
        ThreadUtils.assertOnUiThread();
        if (mBackgroundActuationManager != null) {
            ActorTabStateHelper.persistTabsForCompletedTask(
                    mBackgroundActuationManager.getBackgroundSessions(), taskId);
            mBackgroundActuationManager.onTaskCompleted(service, taskId);
        }
    }

    @Override
    public boolean hasBackgroundSessionForTask(int taskId) {
        return mBackgroundActuationManager != null
                && mBackgroundActuationManager.hasBackgroundSessionForTask(taskId);
    }

    public @Nullable ActorBackgroundActuationManager getBackgroundActuationManager() {
        return mBackgroundActuationManager;
    }

    public void setBackgroundManagerForTesting(
            @Nullable ActorBackgroundActuationManager backgroundManager) {
        mBackgroundActuationManager = backgroundManager;
    }

    public ServiceConnection getServiceConnectionForTesting() {
        return mConnection;
    }

    private void ensureBackgroundActuationManagerCreated() {
        if (mBackgroundActuationManager == null) {
            mBackgroundActuationManager = new ActorBackgroundActuationManager();
        }
    }
}
