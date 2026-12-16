// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.ActivityManager.RecentTaskInfo;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.text.TextUtils;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.TrustedWebUtils;
import androidx.core.os.BuildCompat;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorUtils;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.browserservices.SessionDataHolder;
import org.chromium.chrome.browser.browserservices.SessionHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.browserservices.ui.splashscreen.trustedwebactivity.TwaSplashController;
import org.chromium.chrome.browser.customtabs.AppTabsLaunchRouter;
import org.chromium.chrome.browser.customtabs.AuthTabIntentDataProvider;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider;
import org.chromium.chrome.browser.customtabs.CustomTabsConnection;
import org.chromium.chrome.browser.customtabs.content.WebAppLaunchHandler;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicIntentConstants;
import org.chromium.chrome.browser.handoff.HandoffController;
import org.chromium.chrome.browser.handoff.HandoffUtils;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabwindow.TabWindowInfo;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tabwindow.WindowId;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.ui.widget.Toast;
import org.chromium.webapk.lib.common.WebApkConstants;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Set;

/**
 * Dispatches incoming intents to the appropriate activity based on the current configuration and
 * Intent fired.
 */
@NullMarked
public class LaunchIntentDispatcher {
    /** Extra indicating launch mode used. */
    public static final String EXTRA_LAUNCH_MODE =
            "com.google.android.apps.chrome.EXTRA_LAUNCH_MODE";

    private static final String GLIC_EXTERNAL_TRIGGERING_ACTION =
            GlicIntentConstants.ACTION_EXTERNAL_TRIGGERING;

    private static final String TAG = "ActivityDispatcher";

    private final Activity mActivity;
    private final Intent mIntent;
    private final boolean mFromNewIntent;

    @IntDef({Action.CONTINUE, Action.FINISH_ACTIVITY, Action.FINISH_ACTIVITY_REMOVE_TASK})
    @Retention(RetentionPolicy.SOURCE)
    public @interface Action {
        int CONTINUE = 0;
        int FINISH_ACTIVITY = 1;
        int FINISH_ACTIVITY_REMOVE_TASK = 2;
    }

    /**
     * Dispatches the intent to proper tabbed activity. Only handles intents that result in starting
     * a tabbed activity (i.e. one of *TabbedActivity classes).
     *
     * @param currentActivity activity that received the intent
     * @param intent intent to dispatch
     * @return action to take
     */
    public static @Action int dispatchToTabbedActivity(Activity currentActivity, Intent intent) {
        return new LaunchIntentDispatcher(currentActivity, intent).dispatchToTabbedActivity();
    }

    /**
     * Dispatches the intent to CustomTabActivity if the intent is a valid CustomTabActivity intent.
     */
    public static @Action int dispatchToCustomTabActivity(Activity currentActivity, Intent intent) {
        return dispatchToCustomTabActivity(currentActivity, intent, /* fromNewIntent= */ false);
    }

    /**
     * Dispatches the intent to CustomTabActivity if the intent is a valid CustomTabActivity intent.
     *
     * @param currentActivity Activity that received the intent.
     * @param intent Intent to dispatch.
     * @param fromNewIntent Whether the intent arrived via {@link Activity#onNewIntent} on a reused
     *     activity whose caller APIs still reflect its initial launch.
     */
    public static @Action int dispatchToCustomTabActivity(
            Activity currentActivity, Intent intent, boolean fromNewIntent) {
        LaunchIntentDispatcher dispatcher =
                new LaunchIntentDispatcher(currentActivity, intent, fromNewIntent);
        if (!isCustomTabIntent(dispatcher.mIntent)) return Action.CONTINUE;
        if (shouldOverrideAlwaysOpenInBrowser(dispatcher.mIntent)) {
            RecordUserAction.record("CustomTabs.AlwaysOpenInBrowserOverride");
            return dispatcher.dispatchToTabbedActivity();
        }
        if (dispatcher.launchCustomTabActivity()) {
            return Action.FINISH_ACTIVITY;
        } else {
            return Action.CONTINUE;
        }
    }

    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    @IntDef({
        ExternalTriggerDispatchResult.STARTED_BACKGROUND_SERVICE,
        ExternalTriggerDispatchResult.OPENED_FOREGROUND_TAB,
        ExternalTriggerDispatchResult.ROUTED_TASK_INTERRUPT,
        ExternalTriggerDispatchResult.REJECTED_NOT_GOOGLE_SIGNED,
        ExternalTriggerDispatchResult.REJECTED_GLIC_DISABLED_FOR_PROFILE,
        ExternalTriggerDispatchResult.TASK_INTERRUPT_TASK_NOT_FOUND,
        ExternalTriggerDispatchResult.TASK_INTERRUPT_INTENT_CREATION_FAILED,
        ExternalTriggerDispatchResult.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface ExternalTriggerDispatchResult {
        int STARTED_BACKGROUND_SERVICE = 0;
        int OPENED_FOREGROUND_TAB = 1;
        int ROUTED_TASK_INTERRUPT = 2;
        int REJECTED_NOT_GOOGLE_SIGNED = 3;
        int REJECTED_GLIC_DISABLED_FOR_PROFILE = 4;
        int TASK_INTERRUPT_TASK_NOT_FOUND = 5;
        int TASK_INTERRUPT_INTENT_CREATION_FAILED = 6;
        int NUM_ENTRIES = 7;
    }

    private static void recordExternalTriggerDispatchResult(
            @ExternalTriggerDispatchResult int result) {
        RecordHistogram.recordEnumeratedHistogram(
                "Glic.Android.ExternalTriggerIntent.DispatchResult",
                result,
                ExternalTriggerDispatchResult.NUM_ENTRIES);
    }

    /**
     * Dispatches the intent to start ActorForegroundService securely for Glic triggering.
     * Synchronously loads native to check the explicit opt-in state before routing.
     */
    public static @Action int dispatchGlicExternalTrigger(Activity currentActivity, Intent intent) {
        Log.d(TAG, "dispatchGlicExternalTrigger");
        if (!ChromeFeatureList.sGlicBackgroundTriggering.isEnabled()
                || !GLIC_EXTERNAL_TRIGGERING_ACTION.equals(intent.getAction())) {
            return Action.CONTINUE;
        }

        String callingPackage = currentActivity.getCallingPackage();
        // TODO(b/548542183): Check calling package.
        if (ExternalAuthUtils.getInstance().isGoogleSigned(callingPackage)) {

            // Load native before checking consent state and starting the service.
            // TODO(b/548905266): Should move to the foreground service imp if possible.
            ChromeBrowserInitializer.getInstance().handleSynchronousStartup();

            Profile profile = ProfileManager.getLastUsedRegularProfile();

            if (!GlicEnabling.isEnabledForProfile(profile)) {
                currentActivity.setResult(Activity.RESULT_CANCELED);
                recordExternalTriggerDispatchResult(
                        ExternalTriggerDispatchResult.REJECTED_GLIC_DISABLED_FOR_PROFILE);
                return Action.FINISH_ACTIVITY;
            }

            if (!GlicEnabling.experimentalOptInIsNeeded(profile)) {
                // EXTRA_CONVERSATION_ID is only populated for task interrupts of already active
                // tasks.
                String conversationId =
                        IntentUtils.safeGetStringExtra(
                                intent, GlicIntentConstants.EXTRA_CONVERSATION_ID);
                if (!TextUtils.isEmpty(conversationId)
                        && ChromeFeatureList.sActorNotificationIntentRouting.isEnabled()) {
                    return routeTaskInterrupt(currentActivity, profile, conversationId);
                }

                // TODO(b/557413667): It should be possible to warm up Glic instance here as
                // well, in the future.
                if (ActorUtils.isBackgroundActuationEnabled()) {
                    ActorKeyedService actorService =
                            ActorKeyedServiceFactory.getForProfile(profile);
                    if (actorService != null) {
                        actorService.addExternalTriggerPendingTask();
                    }
                    currentActivity.setResult(Activity.RESULT_OK);
                    recordExternalTriggerDispatchResult(
                            ExternalTriggerDispatchResult.STARTED_BACKGROUND_SERVICE);
                    return Action.FINISH_ACTIVITY;
                }
            }

            Intent newTabIntent =
                    ActorForegroundServiceController.get()
                            .createTrustedPendingActorTaskNewTabIntent();
            currentActivity.setResult(Activity.RESULT_OK);
            recordExternalTriggerDispatchResult(
                    ExternalTriggerDispatchResult.OPENED_FOREGROUND_TAB);
            return dispatchToTabbedActivity(currentActivity, newTabIntent);
        } else {
            currentActivity.setResult(Activity.RESULT_CANCELED);
            recordExternalTriggerDispatchResult(
                    ExternalTriggerDispatchResult.REJECTED_NOT_GOOGLE_SIGNED);
            return Action.FINISH_ACTIVITY;
        }
    }

    /**
     * Routes an interrupt for an ongoing task to the window holding the tab it is acting on, so
     * that the user is returned to that tab rather than to a newly opened window.
     */
    private static @Action int routeTaskInterrupt(
            Activity currentActivity, Profile profile, String conversationId) {
        ActorKeyedService actorService = ActorKeyedServiceFactory.getForProfile(profile);
        // The sender may hold a conversation id whose task has already finished.
        ActorTask task =
                actorService == null ? null : actorService.getTaskByConversationId(conversationId);
        if (task == null) {
            currentActivity.setResult(Activity.RESULT_CANCELED);
            recordExternalTriggerDispatchResult(
                    ExternalTriggerDispatchResult.TASK_INTERRUPT_TASK_NOT_FOUND);
            return Action.FINISH_ACTIVITY;
        }

        Intent bringToFrontIntent =
                ActorForegroundServiceController.get()
                        .createTrustedBringTabToFrontIntent(
                                task.getId(),
                                task.getTargetTabId(),
                                task.getGlicConversationId(),
                                task.getState(),
                                ActorForegroundServiceController.ActorRoutingSource
                                        .EXTERNAL_TRIGGER);
        if (bringToFrontIntent == null) {
            currentActivity.setResult(Activity.RESULT_CANCELED);
            recordExternalTriggerDispatchResult(
                    ExternalTriggerDispatchResult.TASK_INTERRUPT_INTENT_CREATION_FAILED);
            return Action.FINISH_ACTIVITY;
        }

        @WindowId int targetWindowId = resolveTargetWindowId(task);
        if (targetWindowId != TabWindowManager.INVALID_WINDOW_ID) {
            if (MultiWindowUtils.launchIntentInInstance(bringToFrontIntent, targetWindowId)) {
                currentActivity.setResult(Activity.RESULT_OK);
                recordExternalTriggerDispatchResult(
                        ExternalTriggerDispatchResult.ROUTED_TASK_INTERRUPT);
                return Action.FINISH_ACTIVITY;
            }
            MultiWindowUtils.finishPersistedAppTask(currentActivity, targetWindowId);
            bringToFrontIntent.putExtra(BrowserIntentUtils.EXTRA_WINDOW_ID, targetWindowId);
            // Without this the launch below targets whichever task is on top rather than the
            // one holding the resolved window.
            bringToFrontIntent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        }

        @Action int action = dispatchToTabbedActivity(currentActivity, bringToFrontIntent);
        if (action != Action.CONTINUE) {
            currentActivity.setResult(Activity.RESULT_OK);
            recordExternalTriggerDispatchResult(
                    ExternalTriggerDispatchResult.ROUTED_TASK_INTERRUPT);
        }
        return action;
    }

    /**
     * Returns the window that should handle the interrupt, or {@link
     * TabWindowManager#INVALID_WINDOW_ID} to let the launch decide.
     */
    private static @WindowId int resolveTargetWindowId(ActorTask task) {
        @TabId int targetTabId = task.getTargetTabId();
        if (targetTabId != Tab.INVALID_TAB_ID) {
            TabWindowInfo windowInfo =
                    TabWindowManagerSingleton.getInstance().getTabWindowInfoById(targetTabId);
            if (windowInfo != null && windowInfo.windowId != TabWindowManager.INVALID_WINDOW_ID) {
                Set<Integer> activeWindowIds =
                        MultiWindowUtils.getUsableInstanceIds(PersistedInstanceType.ACTIVE);
                if (activeWindowIds.contains(windowInfo.windowId)) {
                    return windowInfo.windowId;
                }
            }
        }

        return resolveBackgroundActorWindowId(task.getId());
    }

    /**
     * Returns the active multi-window instance ID recorded for a background Actor task, or {@link
     * TabWindowManager#INVALID_WINDOW_ID} if none is recorded or the window is no longer active.
     */
    public static @WindowId int resolveBackgroundActorWindowId(int taskId) {
        if (taskId == ActorTask.INVALID_TASK_ID) {
            return TabWindowManager.INVALID_WINDOW_ID;
        }
        int backgroundWindowId = ActorForegroundServiceController.get().getWindowIdForTask(taskId);
        if (backgroundWindowId == TabWindowManager.INVALID_WINDOW_ID) {
            return TabWindowManager.INVALID_WINDOW_ID;
        }
        Set<Integer> activeWindowIds =
                MultiWindowUtils.getUsableInstanceIds(PersistedInstanceType.ACTIVE);
        return activeWindowIds.contains(backgroundWindowId)
                ? backgroundWindowId
                : TabWindowManager.INVALID_WINDOW_ID;
    }

    private LaunchIntentDispatcher(Activity activity, Intent intent) {
        this(activity, intent, /* fromNewIntent= */ false);
    }

    private LaunchIntentDispatcher(Activity activity, Intent intent, boolean fromNewIntent) {
        mActivity = activity;
        mIntent = assertNonNull(IntentUtils.sanitizeIntent(intent));
        mFromNewIntent = fromNewIntent;
    }

    /** When started with an intent, maybe pre-resolve the domain. */
    private void maybePrefetchDnsInBackground() {
        if (Intent.ACTION_VIEW.equals(mIntent.getAction())) {
            String maybeUrl = IntentHandler.getUrlFromIntent(mIntent);
            if (maybeUrl != null) {
                WarmupManager.getInstance().maybePrefetchDnsForUrlInBackground(mActivity, maybeUrl);
            }
        }
    }

    /**
     * @return Whether the intent is for launching a Custom Tab.
     */
    public static boolean isCustomTabIntent(Intent intent) {
        if (intent == null) return false;
        Log.w(
                TAG,
                "CustomTabsIntent#shouldAlwaysUseBrowserUI() = %b",
                CustomTabsIntent.shouldAlwaysUseBrowserUI(intent));
        if (CustomTabsIntent.shouldAlwaysUseBrowserUI(intent)
                || (!intent.hasExtra(CustomTabsIntent.EXTRA_SESSION)
                        && !AuthTabIntentDataProvider.isAuthTabIntent(intent))) {
            return false;
        }
        return IntentHandler.getUrlFromIntent(intent) != null;
    }

    /** Creates an Intent that can be used to launch a {@link CustomTabActivity}. */
    public static Intent createCustomTabActivityIntent(Context context, Intent intent) {
        // Use the copy constructor to carry over the myriad of extras.
        String uriString = IntentHandler.getUrlFromIntent(intent);
        assumeNonNull(uriString);
        Uri uri = Uri.parse(uriString);

        Intent newIntent = new Intent(intent);

        if (ChromeFeatureList.isEnabled(ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE)) {
            newIntent.setDataAndType(uri, intent.getType());
        } else {
            newIntent.setAction(Intent.ACTION_VIEW);
            newIntent.setData(uri);
        }
        newIntent.setClassName(context, CustomTabActivity.class.getName());
        // Make sure the result of the CustomTabActivity is forwarded to the client.
        newIntent.addFlags(Intent.FLAG_ACTIVITY_FORWARD_RESULT);

        // Since configureIntentForResizableCustomTab() might change the componenet/class
        // associated with the passed intent, it needs to be called after #setClassName(context,
        // CustomTabActivity.class.getName());
        CustomTabIntentDataProvider.configureIntentForResizableCustomTab(context, newIntent);

        if (clearTopIntentsForCustomTabsEnabled(intent)) {
            // Ensure the new intent is routed into the instance of CustomTabActivity in this task.
            // If the existing CustomTabActivity can't handle the intent, it will re-launch
            // the intent without these flags.
            // If you change this flow, please make sure it works correctly with
            // - "Don't keep activities",
            // - Multiple clients hosting CCTs,
            // - Multiwindow mode.
            Class<? extends Activity> handlerClass =
                    SessionDataHolder.getInstance()
                            .getActiveHandlerClassInCurrentTask(intent, context);
            if (handlerClass != null) {
                newIntent.setClassName(context, handlerClass.getName());
                newIntent.addFlags(
                        Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_CLEAR_TOP);
            }
        }

        // If |uri| is a content:// URI, we want to propagate the URI permissions. This can't be
        // achieved by simply adding the FLAG_GRANT_READ_URI_PERMISSION to the Intent, since the
        // data URI on the Intent isn't |uri|, it just has |uri| as a query parameter.
        if (uri != null && UrlConstants.CONTENT_SCHEME.equals(uri.getScheme())) {
            String packageName = context.getPackageName();
            try {
                context.grantUriPermission(packageName, uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (Exception e) {
                // SecurityException or UndeclaredThrowableException.
                // https://crbug.com/40871591
                Log.w(TAG, "Unable to grant Uri permission", e);
            }
        }

        if (CommandLine.getInstance().hasSwitch(ChromeSwitches.OPEN_CUSTOM_TABS_IN_NEW_TASK)) {
            newIntent.setFlags(newIntent.getFlags() | Intent.FLAG_ACTIVITY_NEW_TASK);
        }

        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.AVOID_TASK_TRAMPOLINES)) {
            // Handle activity started in a new task.
            // See
            // https://developer.android.com/guide/components/activities/tasks-and-back-stack
            if ((newIntent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0
                    || (newIntent.getFlags() & Intent.FLAG_ACTIVITY_NEW_DOCUMENT) != 0) {
                // If a CCT intent triggers First Run, then NEW_TASK will be automatically
                // applied. As part of that, it will inherit the EXCLUDE_FROM_RECENTS bit from
                // ChromeLauncherActivity, so explicitly remove it to ensure the CCT does not
                // get lost in recents.
                newIntent.setFlags(
                        newIntent.getFlags() & ~Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS);

                // Adjacent launch flag, if present, already would have made the launcher
                // activity start on the adajcent screen in multi-window mode. Clear it on the
                // new Intent for the flag to take effect only once.
                newIntent.setFlags(newIntent.getFlags() & ~Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT);

                // Android will try to find and reuse an existing CCT activity in the
                // background. Use this flag to always start a new one instead.
                newIntent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
                // Force a new document to ensure the proper task/stack creation.
                newIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_DOCUMENT);
            }
        }

        return newIntent;
    }

    /**
     * Handles launching a {@link CustomTabActivity}, which will sit on top of a client's activity
     * in the same task. Returns whether an Activity was launched (or brought to the foreground).
     */
    private boolean launchCustomTabActivity() {
        CustomTabsConnection.getInstance()
                .onHandledIntent(SessionHolder.getSessionHolderFromIntent(mIntent), mIntent);

        boolean isCustomTab = true;
        if (IntentHandler.shouldIgnoreIntent(mIntent, mActivity, isCustomTab)) {
            return false;
        }

        // Strip internal verified-data tokens from incoming client intent. Even if stripping is
        // bypassed (e.g., via pre-Android 13 Parcel mismatch), consumers only honor tokens present
        // in WebAppLaunchHandler's in-process store.
        WebAppLaunchHandler.stripVerifiedDataTokens(mIntent);

        // A Tab Switcher launch reuses a live Custom Tab of the same app and account, if any. Use a
        // copy with Chrome-verified calling package extras so the app can't be spoofed.
        if (IntentUtils.safeGetBooleanExtra(
                mIntent, CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, false)) {
            Intent verifiedIntent = new Intent(mIntent);
            maybePutCallingAppPackage(verifiedIntent);
            if (AppTabsLaunchRouter.maybeOpenTabSwitcherInLiveCustomTab(
                    mActivity, verifiedIntent)) {
                return true;
            }
        }

        if (!clearTopIntentsForCustomTabsEnabled(mIntent)) {
            // The old way of delivering intents relies on calling the activity directly via a
            // static reference. It doesn't allow using CLEAR_TOP, and also doesn't work when an
            // intent brings the task to foreground. The condition above is a temporary safety net.
            SessionHandler handler =
                    SessionDataHolder.getInstance().getActiveHandlerForIntent(mIntent);
            if (handler != null && handler.handleIntent(mIntent)) {
                // Bring the task to the foreground.
                // This is necessary because LaunchIntentDispatcher bypasses startActivity (which
                // usually handles foregrounding) when it delegates to this handler.
                ApiCompatibilityUtils.moveTaskToFront(mActivity, handler.getTaskId(), 0);
                return true;
            }
        } else if (SessionDataHolder.getInstance()
                        .getActiveHandlerClassInCurrentTask(mIntent, mActivity)
                == null) {
            // For TWAs, if the handler is not in the current task (e.g. launched from a trampoline
            // activity with different task affinity), route the intent directly to the existing
            // handler and bring its task to the foreground instead of spawning a new document task.
            // Note: The handler is matched by session token, so this relies on the client giving
            // each TWA task its own deterministic session ID. Otherwise multiple TWA tasks of the
            // same app would share a session and this could resolve to the wrong task.
            SessionHandler handler = SessionDataHolder.getInstance().getHandlerForIntent(mIntent);
            if (handler != null) {
                Intent forwardedIntent = new Intent(mIntent);
                forwardedIntent.removeExtra(IntentHandler.EXTRA_CCT_EARLY_NAV);
                maybePutCallingAppPackage(forwardedIntent);
                WebAppLaunchHandler.copyFilePermissions(mActivity, mIntent, forwardedIntent);
                WebAppLaunchHandler.copyShareDataPermissions(mActivity, mIntent, forwardedIntent);
                Uri extraReferrer = mActivity.getReferrer();
                if (extraReferrer != null) {
                    forwardedIntent.putExtra(
                            IntentHandler.EXTRA_ACTIVITY_REFERRER, extraReferrer.toString());
                }
                if (handler.handleIntent(forwardedIntent)) {
                    ApiCompatibilityUtils.moveTaskToFront(mActivity, handler.getTaskId(), 0);
                    return true;
                }
            }
        }

        Intent intent = new Intent(mIntent);
        // Should not be set by external apps, remove if present.
        intent.removeExtra(IntentHandler.EXTRA_CCT_EARLY_NAV);
        maybePutCallingAppPackage(intent);
        boolean startedNavigationEarly = maybeStartNavigation(intent);
        RecordHistogram.recordBooleanHistogram(
                "CustomTabs.Startup.StartedNavigationEarly", startedNavigationEarly);
        if (!startedNavigationEarly) maybePrefetchDnsInBackground();

        if (ChromeFeatureList.isEnabled(ChromeFeatureList.AVOID_TASK_TRAMPOLINES)) {
            // Avoid unnecessarily creating a second new task as we inherit these flags from the
            // sender.
            intent.setFlags(intent.getFlags() & ~Intent.FLAG_ACTIVITY_NEW_TASK);
            intent.setFlags(intent.getFlags() & ~Intent.FLAG_ACTIVITY_NEW_DOCUMENT);

            // If a CCT intent triggers First Run, then NEW_TASK will be automatically applied. As
            // part of that, it will inherit the EXCLUDE_FROM_RECENTS bit from
            // ChromeLauncherActivity, so explicitly remove it to ensure the CCT does not get lost
            // in recents.
            intent.setFlags(intent.getFlags() & ~Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS);

            // Adjacent launch flag, if present, already would have made the launcher activity start
            // on the adajcent screen in multi-window mode. Clear it on the new Intent for the flag
            // to take effect only once.
            intent.setFlags(intent.getFlags() & ~Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT);
        }

        // Create and fire a launch intent.
        Intent launchIntent = createCustomTabActivityIntent(mActivity, intent);

        WebAppLaunchHandler.copyFilePermissions(mActivity, intent, launchIntent);
        WebAppLaunchHandler.copyShareDataPermissions(mActivity, intent, launchIntent);

        Uri extraReferrer = mActivity.getReferrer();

        if (extraReferrer != null) {
            launchIntent.putExtra(IntentHandler.EXTRA_ACTIVITY_REFERRER, extraReferrer.toString());
        }

        // Allow disk writes during startActivity() to avoid strict mode violations on some
        // Samsung devices, see https://crbug.com/41361749.
        if (TwaSplashController.handleIntent(mActivity, launchIntent)) {
            return true;
        }

        mActivity.startActivity(launchIntent, null);
        return true;
    }

    // Pass the target Activity the package name of the calling app.
    // EXTRA_LAUNCHED_FROM_PACKAGE: set only when identity sharing is enabled by the calling app
    // EXTRA_CALLING_ACTIVITY_PACKAGE: from either startActivityForResult or identity sharing
    private void maybePutCallingAppPackage(Intent intent) {
        // Strip EXTRA_CALLING_ACTIVITY_PACKAGE/EXTRA_LAUNCHED_FROM_PACKAGE if present on
        // the original intent so that it cannot be spoofed by CCT client apps.
        IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE);
        IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE);

        // On onNewIntent() of a reused activity (e.g. ChromeTabbedActivity), getCallingPackage()
        // and getLaunchedFromPackage() reflect the initial launch rather than this intent.
        if (mFromNewIntent) return;

        String packageName = mActivity.getCallingPackage();
        String packageNameIdentitySharing = getCallingPackageIdentitySharing();
        if (packageName == null) packageName = packageNameIdentitySharing;
        if (packageName != null) {
            intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, packageName);
        }
        if (packageNameIdentitySharing != null) {
            intent.putExtra(IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE, packageNameIdentitySharing);
        }
    }

    // Unconditionally strips any incoming EXTRA_HANDOFF_TRUST_TOKEN, attaches a nested
    // self-trusted token only when a Handoff form payload arrives via permission-gated
    // HandoffIntentDispatcher, and otherwise strips EXTRA_HANDOFF_PAGE_CONTEXT.
    private void maybeAttachHandoffTrustToken(Intent newIntent) {
        IntentUtils.safeRemoveExtra(newIntent, IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN);
        Intent activityIntent = mActivity.getIntent();
        ComponentName activityComponent =
                activityIntent != null ? activityIntent.getComponent() : null;
        if (Build.VERSION.SDK_INT >= HandoffUtils.HANDOFF_SDK_VERSION
                && mActivity instanceof ChromeLauncherActivity
                && activityComponent != null
                && HandoffController.HANDOFF_INTENT_DISPATCHER_CLASS_NAME.equals(
                        activityComponent.getClassName())
                && IntentHandler.isIntentFromHandoff(newIntent)
                && IntentUtils.safeHasExtra(newIntent, IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT)
                && !IntentUtils.isTrustedIntentFromSelf(newIntent)) {
            Intent trustToken =
                    new Intent().setPackage(ContextUtils.getApplicationContext().getPackageName());
            IntentUtils.addTrustedIntentExtras(trustToken);
            newIntent.putExtra(IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN, trustToken);
        } else {
            IntentUtils.safeRemoveExtra(newIntent, IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT);
        }
    }

    private boolean maybeStartNavigation(Intent intent) {
        if (!ProfileManager.isInitialized()) return false;
        if (IntentHandler.willLaunchIncognitoCustomTab(intent)) return false;
        if (clearTopIntentsForCustomTabsEnabled(intent)
                && SessionDataHolder.getInstance()
                                .getActiveHandlerClassInCurrentTask(intent, mActivity)
                        != null) {
            return false;
        }
        // Not opening into an existing Activity, can start navigation early if a spare tab
        // exists.
        Profile profile = ProfileManager.getLastUsedRegularProfile();
        return CustomTabsConnection.getInstance().startEarlyNavigationInHiddenTab(profile, intent);
    }

    /**
     * Returns client package name obtained from {@link Activity#getLaunchedFromPackage()}. {@code
     * null} if the underlying OS doesn't support the feature.
     */
    private @Nullable String getCallingPackageIdentitySharing() {
        return BuildCompat.isAtLeastU() ? mActivity.getLaunchedFromPackage() : null;
    }

    /** Handles launching a {@link ChromeTabbedActivity}. */
    @SuppressLint("InlinedApi")
    @SuppressWarnings(
            "checkstyle:SystemExitCheck") // Allowed due to https://crbug.com/40578549#comment18.
    private @Action int dispatchToTabbedActivity() {
        maybePrefetchDnsInBackground();

        Intent newIntent = new Intent(mIntent);
        maybeAttachHandoffTrustToken(newIntent);

        if (Intent.ACTION_VIEW.equals(newIntent.getAction())
                && !IntentHandler.wasIntentSenderChrome(newIntent)) {
            if (!chromeTabbedTaskExists(mActivity)) {
                newIntent.putExtra(IntentHandler.EXTRA_STARTED_TABBED_CHROME_TASK, true);
            }
            if ((newIntent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0) {
                // Adjacent launch flag, if present, already would have made the launcher activity
                // start on the adajcent screen in multi-window mode. Clear it on the new Intent for
                // the flag to take effect only once.
                newIntent.setFlags(newIntent.getFlags() & ~Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT);
            }
            maybePutCallingAppPackage(newIntent);
        }

        if (mActivity instanceof ChromeLauncherActivity) {
            newIntent.putExtra(IntentHandler.EXTRA_LAUNCHED_VIA_CHROME_LAUNCHER_ACTIVITY, true);
        }

        Uri extraReferrer = mActivity.getReferrer();
        if (extraReferrer != null) {
            newIntent.putExtra(IntentHandler.EXTRA_ACTIVITY_REFERRER, extraReferrer.toString());
        }

        String targetActivityClassName =
                MultiWindowUtils.getInstance()
                        .getTabbedActivityForIntent(newIntent, mActivity)
                        .getName();
        newIntent.setClassName(
                mActivity.getApplicationContext().getPackageName(), targetActivityClassName);
        newIntent.setFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_RETAIN_IN_RECENTS);

        // If we're already in a new task, don't create a second new task (b/555883506).
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.AVOID_TASK_TRAMPOLINES)
                || !mActivity.isTaskRoot()) {
            newIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        }

        // If the source of an intent containing FLAG_ACTIVITY_MULTIPLE_TASK is Chrome, retain the
        // flag to support multi-instance launch.
        if (IntentUtils.isTrustedIntentFromSelf(mIntent)
                && (mIntent.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK) != 0) {
            newIntent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        }

        Uri uri = newIntent.getData();
        boolean isContentScheme = false;
        if (uri != null && UrlConstants.CONTENT_SCHEME.equals(uri.getScheme())) {
            isContentScheme = true;
            newIntent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        }

        String className = assumeNonNull(newIntent.getComponent()).getClassName();
        assumeNonNull(className);
        if (className.equals(mActivity.getClass().getName())) {
            // We're trying to start activity that is already running - just continue.
            return Action.CONTINUE;
        }

        // This system call is often modified by OEMs and not actionable. http://crbug.com/41258613.
        try {
            mActivity.startActivity(newIntent);
        } catch (SecurityException ex) {
            if (isContentScheme) {
                Toast.makeText(
                                mActivity,
                                R.string.external_app_restricted_access_error,
                                Toast.LENGTH_LONG)
                        .show();
            } else {
                throw ex;
            }
        }

        return Action.FINISH_ACTIVITY;
    }

    /**
     * Checks if a Chrome tabbed task currently exists, either in the foreground or background.
     *
     * @param context The application context.
     * @return whether a Chrome tabbed task is found (either running or in recent tasks).
     */
    public static boolean chromeTabbedTaskExists(Context context) {
        // Fast check for a running Chrome instance.
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (activity instanceof ChromeTabbedActivity) return true;
        }
        // Slightly slower check for an existing task (One IPC, usually ~2ms).
        try {
            Set<RecentTaskInfo> recentTaskInfos =
                    AndroidTaskUtils.getRecentTaskInfosMatchingComponentNames(
                            context, ChromeTabbedActivity.TABBED_MODE_COMPONENT_NAMES);
            return !recentTaskInfos.isEmpty();
        } catch (SecurityException ex) {
            // If we can't query task status, assume a Chrome task exists so this doesn't
            // mistakenly lead to a Chrome task being removed.
            return true;
        }
    }

    private static boolean clearTopIntentsForCustomTabsEnabled(Intent intent) {
        // The new behavior is important for TWAs, but could potentially affect other clients.
        // For now we expose this risky change only to TWAs.
        return IntentUtils.safeGetBooleanExtra(
                intent, TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, false);
    }

    @VisibleForTesting
    static boolean shouldOverrideAlwaysOpenInBrowser(Intent intent) {
        if (!ChromeFeatureList.sCctAlwaysOpenInBrowser.isEnabled()) {
            return false;
        }
        if (!ChromeSharedPreferences.getInstance()
                .readBoolean(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER, false)) {
            return false;
        }
        if (IntentHandler.wasIntentSenderChrome(intent)) {
            return false;
        }
        if (AuthTabIntentDataProvider.isAuthTabIntent(intent)) {
            return false;
        }
        if (clearTopIntentsForCustomTabsEnabled(intent)) {
            return false;
        }
        if (IntentHandler.willLaunchIncognitoCustomTab(intent)) {
            return false;
        }
        if (intent.hasExtra(WebappConstants.EXTRA_ID)
                || intent.hasExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME)) {
            return false;
        }
        if (IntentUtils.safeGetIntExtra(
                        intent, CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.DEFAULT)
                != CustomTabsUiType.DEFAULT) {
            return false;
        }
        if (CustomTabsConnection.getInstance()
                        .extractTargetNetwork(
                                intent, SessionHolder.getSessionHolderFromIntent(intent))
                != null) {
            return false;
        }
        return true;
    }
}
