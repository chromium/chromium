// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import static android.os.Build.VERSION.SDK_INT;
import static android.os.Build.VERSION.SDK_INT_FULL;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tabwindow.TabWindowManager.INVALID_WINDOW_ID;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ActivityManager.AppTask;
import android.app.ActivityManager.RecentTaskInfo;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.res.Resources;
import android.graphics.Rect;
import android.os.Build;
import android.os.Build.VERSION_CODES;
import android.os.Build.VERSION_CODES_FULL;
import android.os.Bundle;
import android.os.PersistableBundle;
import android.provider.Browser;
import android.text.TextUtils;
import android.util.Pair;
import android.util.SparseBooleanArray;
import android.util.SparseIntArray;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ActivityState;
import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.IntentUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.TriState;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.ServiceImpl;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.ChromeTabbedActivity2;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tabmodel.TabModelOrchestrator;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.CloseWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedEntriesManagerTrackerFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabmodel.TabPersistenceUtils;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tabwindow.WindowId;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.chrome.browser.util.MultiInstanceUtils;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.messages.MessageIdentifier;
import org.chromium.components.messages.PrimaryActionClickBehavior;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.components.url_formatter.UrlFormatter;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.Toast;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.function.Supplier;

/**
 * Utilities for detecting multi-window/multi-instance support.
 *
 * <p>Thread-safe: This class may be accessed from any thread.
 */
@NullMarked
public class MultiWindowUtils implements ActivityStateListener {
    /** {@link ServiceImpl} implementation of {@link MultiWindowIntentDelegate}. */
    @ServiceImpl(MultiWindowIntentDelegate.class)
    public static final class MultiWindowIntentDelegateImpl implements MultiWindowIntentDelegate {
        @Override
        public boolean launchIntentInInstance(Intent intent, int instanceId) {
            return MultiWindowUtils.launchIntentInInstance(intent, instanceId);
        }

        @Override
        public void prepareNewWindowIntent(Intent intent, Activity sourceActivity) {
            Class<? extends Activity> targetActivity =
                    MultiWindowUtils.getInstance().getOpenInOtherWindowActivity(sourceActivity);
            if (targetActivity != null) {
                MultiWindowUtils.setOpenInOtherWindowIntentExtras(
                        intent, sourceActivity, targetActivity);
            }

            if (MultiWindowUtils.isMultiInstanceApi31Enabled()) {
                intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
                intent.putExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, true);
            }
        }

        @Override
        public boolean isOpenInNewWindowSupported(@Nullable Activity activity) {
            boolean supportedPreApi31 =
                    activity != null
                            && !MultiWindowUtils.isMultiInstanceApi31Enabled()
                            && MultiWindowUtils.getInstance()
                                    .isLinkNavigationToOtherWindowSupported(activity);
            return MultiWindowUtils.isLinkNavigationToNewWindowSupported() || supportedPreApi31;
        }
    }

    public static final int INVALID_TASK_ID = MultiInstanceManager.INVALID_TASK_ID;

    public static final String PERSISTENT_STATE_ID = "persistent_state_id";

    static final String HISTOGRAM_PERSISTENT_STATE_ID_VERIFICATION =
            "Android.MultiInstance.PersistAcrossReboots.IdVerification";
    static final String HISTOGRAM_LAUNCH_IN_INSTANCE_EARLY_FAILURE =
            "Android.Intent.LaunchInInstance.EarlyFailureReason";
    static final String HISTOGRAM_LAUNCH_IN_INSTANCE_APP_TASK_RESULT =
            "Android.Intent.LaunchInInstance.AppTaskStartActivity.Result";
    static final String HISTOGRAM_LAUNCH_IN_INSTANCE_SAFE_START_RESULT =
            "Android.Intent.LaunchInInstance.SafeStartActivity.Result";

    static @Nullable Integer sMaxInstancesForTesting;

    private static MultiWindowUtils sInstance = new MultiWindowUtils();
    private static @Nullable Supplier<Activity> sActivitySupplierForTesting;
    private static @Nullable Map<Integer, Activity> sActivityByWindowIdForTesting;
    private static @Nullable Integer sLastAccessedWindowIdForTesting;

    private static @Nullable Integer sInstanceCountForTesting;
    private static @Nullable Integer sVisibleTabbedTaskCountForTesting;
    private static @Nullable Boolean sMultiInstanceApi31EnabledForTesting;
    private static @Nullable Boolean sIsMultiInstanceApi31Enabled;
    private static @Nullable Set<Integer> sAppTaskIdsForTesting;

    // Used to keep track of whether ChromeTabbedActivity2 is running. A tri-state int is
    // used in case both activities die in the background and MultiWindowUtils is recreated.
    private @TriState int mTabbedActivity2TaskRunning;
    private @Nullable WeakReference<ChromeTabbedActivity> mLastResumedTabbedActivity;
    private boolean mIsInMultiWindowModeForTesting;

    // Note: these values must match the AndroidMultiWindowActivityType enum in enums.xml.
    @IntDef({MultiWindowActivityType.ENTER, MultiWindowActivityType.EXIT})
    @Retention(RetentionPolicy.SOURCE)
    private @interface MultiWindowActivityType {
        int ENTER = 0;
        int EXIT = 1;
    }

    // Note: these values must match the AndroidMultiWindowState enum in enums.xml.
    @IntDef({MultiWindowState.SINGLE_WINDOW, MultiWindowState.MULTI_WINDOW})
    @Retention(RetentionPolicy.SOURCE)
    private @interface MultiWindowState {
        int SINGLE_WINDOW = 0;
        int MULTI_WINDOW = 1;
    }

    // LINT.IfChange(persistent_state_id_verification)
    @IntDef({
        PersistentStateIdVerification.NO_PERSISTENT_STATE_NOR_ID,
        PersistentStateIdVerification.MISSING_PERSISTENT_STATE,
        PersistentStateIdVerification.MISSING_PERSISTENT_STATE_ID,
        PersistentStateIdVerification.PERSISTENT_STATE_MATCH,
        PersistentStateIdVerification.PERSISTENT_STATE_MISMATCH,
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface PersistentStateIdVerification {
        // These values are used for UMA. Don't reuse or reorder values.
        // If you add something, update NUM_ENTRIES.
        int NO_PERSISTENT_STATE_NOR_ID = 0;
        int MISSING_PERSISTENT_STATE = 1;
        int MISSING_PERSISTENT_STATE_ID = 2;
        int PERSISTENT_STATE_MATCH = 3;
        int PERSISTENT_STATE_MISMATCH = 4;
        int NUM_ENTRIES = 5;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:persistent_state_id_verification)

    protected MultiWindowUtils() {}

    /**
     * @return Whether the new launch mode 'singleInstancePerTask' is configured to allow multiple
     *     instantiation of Chrome instance.
     */
    public static boolean isMultiInstanceApi31Enabled() {
        if (sMultiInstanceApi31EnabledForTesting != null) {
            return sMultiInstanceApi31EnabledForTesting;
        }
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return false;
        if (ChromeFeatureList.sCacheIsMultiInstanceApi31Enabled.isEnabled()
                && sIsMultiInstanceApi31Enabled != null) {
            return sIsMultiInstanceApi31Enabled;
        }

        Context context = ContextUtils.getApplicationContext();
        String packageName = context.getPackageName();
        String className = ChromeTabbedActivity.class.getCanonicalName();
        ComponentName comp = new ComponentName(packageName, className);
        try {
            ActivityInfo info = context.getPackageManager().getActivityInfo(comp, 0);
            int launchMode = info == null ? ActivityInfo.LAUNCH_MULTIPLE : info.launchMode;
            boolean isSingleInstancePerTaskConfigured =
                    launchMode == ActivityInfo.LAUNCH_SINGLE_INSTANCE_PER_TASK;
            sIsMultiInstanceApi31Enabled = isSingleInstancePerTaskConfigured;
            return isSingleInstancePerTaskConfigured;
        } catch (PackageManager.NameNotFoundException e) {
            return false;
        }
    }

    /**
     * @return The maximum number of instances that a user is allowed to create.
     */
    public static int getMaxInstances() {
        if (sMaxInstancesForTesting != null) {
            return sMaxInstancesForTesting;
        }

        if (!isMultiInstanceApi31Enabled()) {
            return TabWindowManager.MAX_SELECTORS_LEGACY;
        }

        if (DeviceInfo.isDesktop()) {
            return TabWindowManager.MAX_SELECTORS_1000;
        }

        if (!MultiInstanceUtils.isLowMemoryDevice()) {
            return TabWindowManager.MAX_SELECTORS_20;
        }
        return TabWindowManager.MAX_SELECTORS_S;
    }

    /** Returns the singleton instance of MultiWindowUtils. */
    public static MultiWindowUtils getInstance() {
        return sInstance;
    }

    /**
     * @param activity The {@link Activity} to check.
     * @return Whether or not {@code activity} is currently in Android N+ multi-window mode.
     */
    public boolean isInMultiWindowMode(@Nullable Activity activity) {
        if (mIsInMultiWindowModeForTesting) return true;
        if (activity == null) return false;

        return activity.isInMultiWindowMode();
    }

    /**
     * @param activity The {@link Activity} to check.
     * @return Whether the system currently supports multiple displays, requiring Android Q+.
     */
    public boolean isInMultiDisplayMode(Activity activity) {
        // TODO(crbug.com/41378391): Consider supporting more displays.
        return ApiCompatibilityUtils.getTargetableDisplayIds(activity).size() == 2;
    }

    public void setIsInMultiWindowModeForTesting(boolean isInMultiWindowMode) {
        mIsInMultiWindowModeForTesting = isInMultiWindowMode;
        ResettersForTesting.register(() -> mIsInMultiWindowModeForTesting = false);
    }

    /** Determines whether opening a URL in a new window should be allowed. */
    public static boolean isLinkNavigationToNewWindowSupported() {
        // Automotive is currently restricted to a single window.
        if (DeviceInfo.isAutomotive()) return false;

        // On Android S+ where multi-instance management is supported, allow this option if instance
        // limit is not reached.
        return isWithinInstanceLimit(new LiveTaskLookup());
    }

    /** Determines whether opening a URL in an incognito window should be allowed. */
    public static boolean isLinkNavigationToIncognitoWindowSupported() {
        // Automotive is currently restricted to a single window.
        if (DeviceInfo.isAutomotive()) return false;
        if (!IncognitoUtils.shouldOpenIncognitoAsWindow()) return false;

        LiveTaskLookup liveTasks = new LiveTaskLookup();
        int incognitoInstanceCount =
                getInstanceCount(
                        PersistedInstanceType.OFF_THE_RECORD | PersistedInstanceType.ACTIVE,
                        liveTasks);
        return incognitoInstanceCount > 0 || isWithinInstanceLimit(liveTasks);
    }

    /**
     * Determines whether opening a URL in another window should be allowed.
     *
     * @param activity The current activity that is the source of the URL.
     */
    public boolean isLinkNavigationToOtherWindowSupported(Activity activity) {
        // Automotive is currently restricted to a single window.
        if (DeviceInfo.isAutomotive()) return false;

        if (isMultiInstanceApi31Enabled()) {
            // On Android S+ where multi-instance management is supported, support this option when
            // instance limit is reached and new window creation is forbidden, as long as at least
            // one other active window of the same profile type exists.
            @PersistedInstanceType int instanceType = PersistedInstanceType.ACTIVE;
            if (IncognitoUtils.shouldOpenIncognitoAsWindow()
                    && activity instanceof ChromeTabbedActivity tabbedActivity) {
                if (tabbedActivity.isIncognitoWindow()) {
                    // Do not support navigation from one incognito window to another because there
                    // is no favorable means to pick another incognito window.
                    return false;
                }
                instanceType |= PersistedInstanceType.REGULAR;
            }
            LiveTaskLookup liveTasks = new LiveTaskLookup();
            if (isWithinInstanceLimit(liveTasks)) return false;

            int activeInstanceCount = getInstanceCount(instanceType, liveTasks);
            return activeInstanceCount > 1;
        }
        return isOpenInOtherWindowSupportedPreApi31(activity);
    }

    /**
     * Determines whether moving a tab to another window should be allowed.
     *
     * @param activity that is initiating tab move.
     * @param tabModelSelector {@link TabModelSelector} to check the selected tab model.
     * @return whether the given activity currently supports moving tabs to the other window.
     */
    public boolean isMoveToOtherWindowSupported(
            Activity activity, TabModelSelector tabModelSelector) {
        // Not supported on automotive devices.
        if (DeviceInfo.isAutomotive()) return false;

        if (isMultiInstanceApi31Enabled()) {
            @PersistedInstanceType int instanceType = PersistedInstanceType.ACTIVE;
            if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
                instanceType |=
                        tabModelSelector.isIncognitoBrandedModelSelected()
                                ? PersistedInstanceType.OFF_THE_RECORD
                                : PersistedInstanceType.REGULAR;
            }
            return getInstanceCount(instanceType) > 1;
        }
        return isOpenInOtherWindowSupportedPreApi31(activity);
    }

    private boolean isOpenInOtherWindowSupportedPreApi31(Activity sourceActivity) {
        assert !isMultiInstanceApi31Enabled()
                : "Method should be invoked when multi-instance support is disabled.";
        // On Android S- where multi-instance management is not supported, support launching a URL
        // or tab in another window when:
        // 1. The current window is in multi-window or multi-display mode, AND
        // 2. The current window is a supported source activity type.
        if (!isInMultiWindowMode(sourceActivity) && !isInMultiDisplayMode(sourceActivity)) {
            return false;
        }
        return getOpenInOtherWindowActivity(sourceActivity) != null;
    }

    /**
     * Determines whether the instance limit is reached on Android S+ devices.
     *
     * @param appTaskIds Pre-fetched task IDs from {@link #getAllAppTaskIds(Context)}.
     * @return {@code true} if instance limit is not reached, {@code false} otherwise.
     */
    /* package */ static boolean isWithinInstanceLimit(Set<Integer> appTaskIds) {
        return isWithinInstanceLimit(new LiveTaskLookup(appTaskIds));
    }

    private static boolean isWithinInstanceLimit(LiveTaskLookup liveTasks) {
        if (!isMultiInstanceApi31Enabled()) return false;
        return getInstanceCount(PersistedInstanceType.ACTIVE, liveTasks) < getMaxInstances();
    }

    /**
     * See if Chrome can get itself into multi-window mode.
     *
     * @return {@code True} if Chrome can get itself into multi-window mode.
     */
    /* package */ static boolean canEnterMultiWindowMode() {
        // Automotive is currently restricted to a single window.
        if (DeviceInfo.isAutomotive()) return false;

        // Auto screen splitting works from sc-v2.
        boolean aospMultiWindowModeSupported = Build.VERSION.SDK_INT >= VERSION_CODES.S_V2;
        boolean customMultiWindowModeSupported =
                Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
                        && Build.MANUFACTURER.toUpperCase(Locale.ENGLISH).equals("SAMSUNG");
        return aospMultiWindowModeSupported || customMultiWindowModeSupported;
    }

    /**
     * Returns the activity to use when handling "open in other window" or "move to other window".
     * Returns null if the current activity doesn't support opening/moving tabs to another activity.
     */
    public @Nullable Class<? extends Activity> getOpenInOtherWindowActivity(
            @Nullable Activity current) {
        // Use always ChromeTabbedActivity when multi-instance support in S+ is enabled.
        if (isMultiInstanceApi31Enabled()) return ChromeTabbedActivity.class;

        if (current instanceof ChromeTabbedActivity2) {
            // If a second ChromeTabbedActivity is created, MultiWindowUtils needs to listen for
            // activity state changes to facilitate determining which ChromeTabbedActivity should
            // be used for intents.
            ApplicationStatus.registerStateListenerForAllActivities(sInstance);
            return ChromeTabbedActivity.class;
        } else if (current instanceof ChromeTabbedActivity) {
            mTabbedActivity2TaskRunning = TriState.TRUE;
            ApplicationStatus.registerStateListenerForAllActivities(sInstance);
            return ChromeTabbedActivity2.class;
        } else {
            return null;
        }
    }

    /**
     * Sets extras on the intent used when handling "open in other window" or "move to other
     * window". Specifically, sets the class, adds the launch adjacent flag, and adds extras so that
     * Chrome behaves correctly when the back button is pressed.
     *
     * @param intent The intent to set details on.
     * @param context The context of the activity firing the intent.
     * @param targetActivity The class of the activity receiving the intent.
     */
    public static void setOpenInOtherWindowIntentExtras(
            Intent intent, Context context, Class<? extends Activity> targetActivity) {
        intent.setClass(context, targetActivity);
        intent.addFlags(Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT);

        // Remove LAUNCH_ADJACENT flag if we want to start CTA, but it's already running.
        // If already running CTA was started via .Main activity alias, starting it again with
        // LAUNCH_ADJACENT will create another CTA instance with just a single tab. There doesn't
        // seem to be a reliable way to check if an activity was started via an alias, so we're
        // removing the flag if any CTA instance is running. See crbug.com/40543122 for details.
        if (!isMultiInstanceApi31Enabled()
                && targetActivity.equals(ChromeTabbedActivity.class)
                && isPrimaryTabbedActivityRunning()) {
            intent.setFlags(intent.getFlags() & ~Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT);
        }

        // Let Chrome know that this intent is from Chrome, so that it does not close the app when
        // the user presses 'back' button.
        intent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());
        intent.putExtra(Browser.EXTRA_CREATE_NEW_TAB, true);
    }

    /**
     * Creates a new ChromeTabbedActivity to replace a ChromeTabbedActivity2 that survived an
     * upgrade from Android R.
     *
     * @param context The application context of the activity firing the intent.
     * @param windowId The id of the instance for which a new activity will be created. Set this to
     *     {@code #INVALID_WINDOW_ID} to create a brand new window.
     * @param startActivityOptions The {@link Bundle} that will be used to start the activity.
     */
    public static void relaunchChromeTabbedActivity2(
            Context context, int windowId, @Nullable Bundle startActivityOptions) {
        Intent intent =
                createNewWindowIntent(
                        context,
                        windowId,
                        /* preferNew= */ windowId == INVALID_WINDOW_ID,
                        /* openAdjacently= */ false,
                        NewWindowAppSource.ANDROID_S_UPDATE);
        context.startActivity(intent, startActivityOptions);
    }

    /* package */ static Intent createNewWindowIntent(
            Context context,
            int windowId,
            boolean preferNew,
            boolean openAdjacently,
            @NewWindowAppSource int source) {
        assert isMultiInstanceApi31Enabled();
        Intent intent = new Intent(context, ChromeTabbedActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        if (windowId != INVALID_WINDOW_ID) {
            intent.putExtra(BrowserIntentUtils.EXTRA_WINDOW_ID, windowId);
        }
        if (preferNew) intent.putExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, true);
        if (openAdjacently) intent.addFlags(Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT);
        intent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());
        intent.putExtra(Browser.EXTRA_CREATE_NEW_TAB, true);
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE, source);
        return intent;
    }

    @VisibleForTesting
    /* package */ static @Nullable Intent createNewWindowIntent(
            Activity sourceActivity, boolean isIncognito, @NewWindowAppSource int source) {
        boolean isInMultiWindowMode = getInstance().isInMultiWindowMode(sourceActivity);
        boolean isInMultiDisplayMode = getInstance().isInMultiDisplayMode(sourceActivity);

        if (isMultiInstanceApi31Enabled()) {
            boolean openAdjacently =
                    (canEnterMultiWindowMode() || isInMultiWindowMode || isInMultiDisplayMode)
                            && shouldOpenInAdjacentWindow(sourceActivity, isIncognito);

            Intent intent =
                    createNewWindowIntent(
                            sourceActivity,
                            INVALID_WINDOW_ID,
                            /* preferNew= */ true,
                            openAdjacently,
                            source);
            intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, isIncognito);
            return intent;
        }

        assert !isIncognito : "Opening an incognito window isn't supported";
        assert isInMultiWindowMode || isInMultiDisplayMode
                : "Current windowing mode doesn't support opening a new window";

        Class<? extends Activity> targetActivity =
                getInstance().getOpenInOtherWindowActivity(sourceActivity);
        if (targetActivity == null) return null;

        Intent intent = new Intent(sourceActivity, targetActivity);
        setOpenInOtherWindowIntentExtras(intent, sourceActivity, targetActivity);

        intent.putExtra(IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE, source);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        if (shouldOpenInAdjacentWindow(sourceActivity, isIncognito)) {
            intent.addFlags(Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT);
        }

        return intent;
    }

    /**
     * @param intent The {@link Intent} to determine whether creation of a new instance is
     *     preferred.
     * @return {@code true} if creation of a new instance from {@code intent} is preferred, {@code
     *     false} otherwise.
     */
    public static boolean getExtraPreferNewFromIntent(Intent intent) {
        // Default to creating a new instance when FLAG_ACTIVITY_MULTIPLE_TASK is set. This is
        // required to fulfill new window creation requests initiated for MAIN intents from the OS.
        // This logic is gated behind the OS version that includes a fix that this assumption is
        // dependent on, see crbug.com/436477060 for more details.
        int flags = intent.getFlags();
        boolean preferNew = false;
        if (SDK_INT >= VERSION_CODES.BAKLAVA) {
            preferNew =
                    SDK_INT_FULL > VERSION_CODES_FULL.BAKLAVA
                            && Intent.ACTION_MAIN.equals(intent.getAction())
                            && (flags & Intent.FLAG_ACTIVITY_MULTIPLE_TASK) != 0
                            && (flags & Intent.FLAG_ACTIVITY_NEW_TASK) != 0;
        }
        return IntentUtils.safeGetBooleanExtra(
                intent, BrowserIntentUtils.EXTRA_PREFER_NEW, preferNew);
    }

    /**
     * Returns the number of restorable Chrome instances of a given type that are not marked for
     * deletion.
     *
     * @param type The {@link PersistedInstanceType} of instances to count.
     * @return The number of restorable Chrome instances not marked for deletion; an instance is
     *     considered restorable if it has tabs or is associated with a live task. An instance
     *     marked for deletion is restorable, but not usable unless restored.
     */
    public static int getInstanceCount(@PersistedInstanceType int type) {
        return getInstanceCount(type, new LiveTaskLookup());
    }

    /**
     * Lazily answers whether a persisted task ID is live for one query. INVALID_TASK_ID is never
     * live and running tabbed activity tasks always are; any other ID fetches and caches {@link
     * #getAllAppTaskIds(Context)}, so ActivityManager#getAppTasks() runs at most once. Relies on
     * {@link #getAllAppTaskInfos(Context)} excluding INVALID_TASK_ID and always including running
     * tabbed activity tasks.
     */
    public static final class LiveTaskLookup {
        private @Nullable Set<Integer> mRunningTaskIds;
        private @Nullable Set<Integer> mAllAppTaskIds;

        public LiveTaskLookup() {
            mAllAppTaskIds = sAppTaskIdsForTesting;
        }

        private LiveTaskLookup(Set<Integer> preFetchedAppTaskIds) {
            mAllAppTaskIds = preFetchedAppTaskIds;
        }

        boolean isLive(int taskId) {
            if (mAllAppTaskIds != null) return mAllAppTaskIds.contains(taskId);
            if (taskId == INVALID_TASK_ID) return false;
            if (mRunningTaskIds == null) mRunningTaskIds = getRunningTabbedActivityTaskIds();
            if (mRunningTaskIds.contains(taskId)) return true;
            mAllAppTaskIds = getAllAppTaskIds(ContextUtils.getApplicationContext());
            return mAllAppTaskIds.contains(taskId);
        }
    }

    private static boolean matchesProfileType(@PersistedInstanceType int type, int instanceId) {
        boolean includeOtr = (type & PersistedInstanceType.OFF_THE_RECORD) != 0;
        boolean includeRegular = (type & PersistedInstanceType.REGULAR) != 0;
        if (!includeOtr && !includeRegular) return true;
        @SupportedProfileType
        int profileType = ChromeMultiInstancePersistentStore.readProfileType(instanceId);
        if (includeOtr && profileType != SupportedProfileType.OFF_THE_RECORD) return false;
        if (includeRegular && profileType != SupportedProfileType.REGULAR) return false;
        return true;
    }

    /**
     * Overload that accepts pre-fetched appTaskIds to avoid redundant Binder IPC calls to
     * ActivityManager.getAppTasks(). Use this when calling getInstanceCount() multiple times to
     * share a single IPC result.
     */
    /* package */ static int getInstanceCount(
            @PersistedInstanceType int type, Set<Integer> appTaskIds) {
        return getInstanceCount(type, new LiveTaskLookup(appTaskIds));
    }

    /* package */ static int getInstanceCount(
            @PersistedInstanceType int type, LiveTaskLookup liveTasks) {
        if (sInstanceCountForTesting != null) {
            return sInstanceCountForTesting;
        }
        if (!isMultiInstanceApi31Enabled()) return 0;

        boolean includeActive = (type & PersistedInstanceType.ACTIVE) != 0;
        boolean includeInactive = (type & PersistedInstanceType.INACTIVE) != 0;
        assert !includeActive || !includeInactive
                : "To filter both ACTIVE and INACTIVE instance types, use"
                        + " PersistedInstanceType.ANY.";
        int count = 0;
        for (Integer id : ChromeMultiInstancePersistentStore.readAllInstanceIds()) {
            if (ChromeMultiInstancePersistentStore.readMarkedForDeletion(id)) continue;
            if (!matchesProfileType(type, id)) continue;
            int taskId = ChromeMultiInstancePersistentStore.readTaskId(id);
            if (includeActive) {
                if (liveTasks.isLive(taskId)) count++;
            } else if (includeInactive) {
                if (!hasNoNormalTabs(id) && !liveTasks.isLive(taskId)) count++;
            } else if (!hasNoNormalTabs(id) || liveTasks.isLive(taskId)) {
                count++;
            }
        }
        return count;
    }

    /**
     * Returns whether the in-app window manager is deprecated and closed windows are surfaced in
     * Recent Tabs instead.
     */
    public static boolean isWindowManagerDeprecated() {
        return ChromeFeatureList.isEnabled(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
                || DeviceInfo.isDesktop();
    }

    /**
     * @return Whether the app menu 'Manage windows' should be shown.
     */
    public static boolean shouldShowManageWindowsMenu() {
        if (isWindowManagerDeprecated()) {
            return false;
        }
        return getInstanceCount(PersistedInstanceType.ANY) > 1;
    }

    /**
     * @return Whether the IPH for Chrome's window manager should be shown.
     */
    public static boolean shouldShowInstanceSwitcherIph() {
        if (isWindowManagerDeprecated()) {
            return false;
        }
        int instanceCount = getInstanceCount(PersistedInstanceType.ANY);
        int threshold = DeviceInfo.isDesktop() ? 10 : 1;
        return instanceCount > threshold;
    }

    /**
     * Determines whether the IPH for the Recent Tabs UI that lists closed windows, should be shown.
     *
     * @return Whether the IPH for Recent Tabs should be shown.
     */
    public static boolean shouldShowRecentTabsIph() {
        if (!isWindowManagerDeprecated()) {
            return false;
        }
        int inactiveInstanceCount = getInstanceCount(PersistedInstanceType.INACTIVE);
        return inactiveInstanceCount > 0;
    }

    // Keep restorability criteria (normal tabs or live task) in sync with getInstanceCount().
    static boolean isRestorableInstance(Set<Integer> appTaskIds, int index) {
        int taskId = ChromeMultiInstancePersistentStore.readTaskId(index);
        boolean isActiveTask = appTaskIds.contains(taskId);
        return ChromeMultiInstancePersistentStore.readNormalTabCount(index) != 0 || isActiveTask;
    }

    @Override
    public void onActivityStateChange(Activity activity, int newState) {
        if (newState == ActivityState.RESUMED && activity instanceof ChromeTabbedActivity) {
            mLastResumedTabbedActivity = new WeakReference<>((ChromeTabbedActivity) activity);
        }
    }

    /**
     * Determines the name of an activity from its {@link RecentTaskInfo}.
     *
     * @param taskInfo The RecentTaskInfo to get the name of.
     */
    /* package */ static String getActivityNameFromTask(@Nullable RecentTaskInfo taskInfo) {
        if (taskInfo == null || taskInfo.baseActivity == null) return "";

        String baseActivity = taskInfo.baseActivity.getClassName();
        // Contrary to the documentation taskInfo.baseActivity for the .LauncherMain
        // activity alias is the alias itself, and not the implementation. Filed b/66729258;
        // for now translate the alias manually.
        if (TextUtils.equals(baseActivity, BrowserIntentUtils.MAIN_LAUNCHER_ACTIVITY_NAME)) {
            baseActivity = ChromeTabbedActivity.class.getName();
        }
        return baseActivity;
    }

    /**
     * @param current Current activity trying to find another foreground activity that was accessed
     *     last.
     * @return ChromeTabbedActivity instance of the task that is running in foreground. {@code null}
     *     if there is no such task.
     */
    public static @Nullable Activity getForegroundWindowActivity(Activity current) {
        if (sActivitySupplierForTesting != null) {
            return sActivitySupplierForTesting.get();
        }
        List<Activity> runningActivities = ApplicationStatus.getRunningActivities();
        int currentTaskId = current.getTaskId();
        long mostRecentAccessTime = 0;
        Activity selectedActivity = null;
        // The outer loop finds a visible task.
        for (Activity activity : runningActivities) {
            int taskId = activity.getTaskId();
            if (taskId == currentTaskId || !isActivityVisible(activity)) {
                continue;
            }
            // The inner loop finds the ChromeTabbedActivity within the visible task.
            // This ChromeTabbedActivity may not be visible.
            for (Activity a : runningActivities) {
                if (a.getTaskId() == taskId && a instanceof ChromeTabbedActivity cta) {
                    int windowId = cta.getWindowId();
                    long lastAccessedTime =
                            ChromeMultiInstancePersistentStore.readLastAccessedTime(windowId);
                    if (lastAccessedTime > mostRecentAccessTime) {
                        mostRecentAccessTime = lastAccessedTime;
                        selectedActivity = a;
                    }
                }
            }
        }
        return selectedActivity;
    }

    /**
     * @param instanceId The id of the instance.
     * @return The {@link SupportedProfileType} of the instance.
     */
    public static @SupportedProfileType int readProfileType(int instanceId) {
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            return ChromeMultiInstancePersistentStore.readProfileType(instanceId);
        } else {
            return SupportedProfileType.MIXED;
        }
    }

    /**
     * Returns the {@link SupportedProfileType} of the last active ChromeTabbedActivity task. If no
     * Chrome tasks are active, returns {@link SupportedProfileType.REGULAR}.
     */
    public static @SupportedProfileType int getLastActiveTabbedActivityProfileType(
            Context context) {
        if (!IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            return SupportedProfileType.MIXED;
        }

        ActivityManager activityManager =
                (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        List<AppTask> appTasks = activityManager.getAppTasks();

        Set<Integer> instanceIds = ChromeMultiInstancePersistentStore.readAllInstanceIds();
        Map<Integer, Integer> taskIdToInstanceId = new HashMap<>();
        for (int instanceId : instanceIds) {
            int persistedTaskId = ChromeMultiInstancePersistentStore.readTaskId(instanceId);
            if (persistedTaskId != INVALID_TASK_ID) {
                taskIdToInstanceId.put(persistedTaskId, instanceId);
            }
        }

        for (AppTask task : appTasks) {
            RecentTaskInfo info = AndroidTaskUtils.getTaskInfoFromTask(task);
            if (info == null) continue;

            String baseActivity = getActivityNameFromTask(info);
            if (TextUtils.equals(baseActivity, ChromeTabbedActivity.class.getName())) {
                Integer instanceId = taskIdToInstanceId.get(info.taskId);
                if (instanceId != null) {
                    return ChromeMultiInstancePersistentStore.readProfileType(instanceId);
                }
            }
        }
        return SupportedProfileType.REGULAR;
    }

    /**
     * Verifies that the persistent state passed in Activity creation matches the persistent state
     * associated with the current instance. This is to verify that the OS supplied the correct
     * state, and not an outdated bundle.
     *
     * @param instanceId The id of the instance.
     * @param persistentState The {@link PersistableBundle} passed to the instance in #onCreate().
     */
    public static void verifyLatestPersistentStateId(
            int instanceId, @Nullable PersistableBundle persistentState) {
        boolean containsPersistentStateId =
                ChromeMultiInstancePersistentStore.containsLatestPersistentStateId(instanceId);
        int latestPersistentStateId =
                ChromeMultiInstancePersistentStore.readLatestPersistentStateId(instanceId);
        if (persistentState == null || instanceId == INVALID_WINDOW_ID) {
            RecordHistogram.recordEnumeratedHistogram(
                    HISTOGRAM_PERSISTENT_STATE_ID_VERIFICATION,
                    containsPersistentStateId
                            ? PersistentStateIdVerification.MISSING_PERSISTENT_STATE
                            : PersistentStateIdVerification.NO_PERSISTENT_STATE_NOR_ID,
                    PersistentStateIdVerification.NUM_ENTRIES);
            return;
        }

        if (!containsPersistentStateId) {
            RecordHistogram.recordEnumeratedHistogram(
                    HISTOGRAM_PERSISTENT_STATE_ID_VERIFICATION,
                    PersistentStateIdVerification.MISSING_PERSISTENT_STATE_ID,
                    PersistentStateIdVerification.NUM_ENTRIES);
            return;
        }

        RecordHistogram.recordEnumeratedHistogram(
                HISTOGRAM_PERSISTENT_STATE_ID_VERIFICATION,
                latestPersistentStateId == persistentState.getInt(PERSISTENT_STATE_ID)
                        ? PersistentStateIdVerification.PERSISTENT_STATE_MATCH
                        : PersistentStateIdVerification.PERSISTENT_STATE_MISMATCH,
                PersistentStateIdVerification.NUM_ENTRIES);
    }

    /**
     * @param instanceId The id of the instance.
     * @param latestPersistentStateId The id of the latest {@link PersistableBundle} associated with
     *     this instance.
     */
    public static void writeLatestPersistentStateId(int instanceId, int latestPersistentStateId) {
        ChromeMultiInstancePersistentStore.writeLatestPersistentStateId(
                instanceId, latestPersistentStateId);
    }

    /**
     * Removes the instance info for the given index.
     *
     * @param index The instance index.
     * @param source The source of the window closure.
     */
    /* package */ static void removeInstanceInfo(int index, @CloseWindowAppSource int source) {
        assert isMultiInstanceApi31Enabled();
        ChromeMultiInstancePersistentStore.deleteInstanceState(index);
        RecordHistogram.recordEnumeratedHistogram(
                MultiInstanceManager.CLOSE_WINDOW_APP_SOURCE_HISTOGRAM,
                source,
                CloseWindowAppSource.NUM_ENTRIES);
    }

    /**
     * Writes the tab count for the given index.
     *
     * @param index The instance index.
     * @param selector The TabModelSelector to get the tab counts from.
     */
    /* package */ static void writeTabCount(int index, TabModelSelector selector) {
        if (!selector.isTabStateInitialized()) return;
        int tabCount = selector.getModel(false).getCount();
        int incognitoTabCount = selector.getModel(true).getCount();
        ChromeMultiInstancePersistentStore.writeTabCount(index, tabCount, incognitoTabCount);
        if (tabCount == 0) {
            ChromeMultiInstancePersistentStore.writeActiveTabUrl(index, "");
            ChromeMultiInstancePersistentStore.writeActiveTabTitle(index, "");
        }
    }

    /**
     * Writes the active tab info for the given index.
     *
     * @param index The instance index.
     * @param selector The TabModelSelector to get the tab models.
     * @param activeTab The active tab, if any.
     */
    /* package */ static void writeActiveTabInfo(
            int index, TabModelSelector selector, @Nullable Tab activeTab) {
        Tab urlTab = null;
        if (activeTab != null) {
            ChromeMultiInstancePersistentStore.writeIncognitoSelected(
                    index, activeTab.isIncognito());
            urlTab =
                    activeTab.isIncognito()
                            ? TabModelUtils.getCurrentTab(selector.getModel(false))
                            : activeTab;
        }

        if (urlTab != null) {
            ChromeMultiInstancePersistentStore.writeActiveTabUrl(
                    index, urlTab.getOriginalUrl().getSpec());
            ChromeMultiInstancePersistentStore.writeActiveTabTitle(index, urlTab.getTitle());
        } else {
            ChromeMultiInstancePersistentStore.writeActiveTabUrl(index, "");
            ChromeMultiInstancePersistentStore.writeActiveTabTitle(index, "");
        }
    }

    /**
     * Determines if multiple instances of Chrome are running.
     *
     * @param context The current Context, used to retrieve the ActivityManager system service.
     * @return True if multiple instances of Chrome are running.
     */
    public boolean areMultipleChromeInstancesRunning(Context context) {
        // Check if both tasks are running.
        boolean tabbedTaskRunning = false;
        boolean tabbed2TaskRunning = false;
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (activity.getClass().equals(ChromeTabbedActivity.class)) {
                tabbedTaskRunning = true;
            } else if (activity.getClass().equals(ChromeTabbedActivity2.class)) {
                tabbed2TaskRunning = true;
            }
        }
        if (tabbedTaskRunning && tabbed2TaskRunning) return true;

        // If a task isn't running check if it is in recents since another instance could be
        // recovered from there.
        ActivityManager activityManager =
                (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        List<AppTask> appTasks = activityManager.getAppTasks();
        for (AppTask task : appTasks) {
            String baseActivity =
                    getActivityNameFromTask(AndroidTaskUtils.getTaskInfoFromTask(task));

            if (TextUtils.equals(baseActivity, ChromeTabbedActivity.class.getName())) {
                tabbedTaskRunning = true;
            } else if (TextUtils.equals(baseActivity, ChromeTabbedActivity2.class.getName())) {
                tabbed2TaskRunning = true;
            }
        }
        return tabbedTaskRunning && tabbed2TaskRunning;
    }

    /**
     * Determines the correct ChromeTabbedActivity class to use for an incoming intent.
     *
     * @param intent The incoming intent that is starting ChromeTabbedActivity.
     * @param context The current Context, used to retrieve the ActivityManager system service.
     * @return The ChromeTabbedActivity to use for the incoming intent.
     */
    public Class<? extends ChromeTabbedActivity> getTabbedActivityForIntent(
            @Nullable Intent intent, Context context) {
        // 0. Use always ChromeTabbedActivity when multi-instance support in S+ is enabled.
        if (isMultiInstanceApi31Enabled()) return ChromeTabbedActivity.class;

        // 1. Exit early if ChromeTabbedActivity2 isn't running.
        if (mTabbedActivity2TaskRunning == TriState.FALSE) {
            return ChromeTabbedActivity.class;
        }

        // 2. If the intent has a window id set, use that.
        if (intent != null
                && IntentUtils.safeHasExtra(intent, BrowserIntentUtils.EXTRA_WINDOW_ID)) {
            int windowId =
                    IntentUtils.safeGetIntExtra(intent, BrowserIntentUtils.EXTRA_WINDOW_ID, 0);
            if (windowId == 1) return ChromeTabbedActivity.class;
            if (windowId == 2) return ChromeTabbedActivity2.class;
        }

        // 3. If only one ChromeTabbedActivity is currently in Android recents, use it.
        boolean tabbed2TaskRunning =
                isActivityTaskInRecents(ChromeTabbedActivity2.class.getName(), context);

        // Exit early if ChromeTabbedActivity2 isn't running.
        if (!tabbed2TaskRunning) {
            mTabbedActivity2TaskRunning = TriState.FALSE;
            return ChromeTabbedActivity.class;
        }

        boolean tabbedTaskRunning =
                isActivityTaskInRecents(ChromeTabbedActivity.class.getName(), context);
        if (!tabbedTaskRunning) {
            return ChromeTabbedActivity2.class;
        }

        // 4. If only one of the ChromeTabbedActivity's is currently visible use it.
        // e.g. ChromeTabbedActivity is docked to the top of the screen and another app is docked
        // to the bottom.

        // Find the activities.
        Activity tabbedActivity = null;
        Activity tabbedActivity2 = null;
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (activity.getClass().equals(ChromeTabbedActivity.class)) {
                tabbedActivity = activity;
            } else if (activity.getClass().equals(ChromeTabbedActivity2.class)) {
                tabbedActivity2 = activity;
            }
        }

        // Determine if only one is visible.
        boolean tabbedActivityVisible = isActivityVisible(tabbedActivity);
        boolean tabbedActivity2Visible = isActivityVisible(tabbedActivity2);
        if (tabbedActivityVisible ^ tabbedActivity2Visible) {
            if (tabbedActivityVisible) return ChromeTabbedActivity.class;
            return ChromeTabbedActivity2.class;
        }

        // 5. Use the ChromeTabbedActivity that was resumed most recently if it's still running.
        if (mLastResumedTabbedActivity != null) {
            ChromeTabbedActivity lastResumedActivity = mLastResumedTabbedActivity.get();
            if (lastResumedActivity != null) {
                Class<?> lastResumedClassName = lastResumedActivity.getClass();
                if (lastResumedClassName.equals(ChromeTabbedActivity.class)) {
                    return ChromeTabbedActivity.class;
                }
                if (lastResumedClassName.equals(ChromeTabbedActivity2.class)) {
                    return ChromeTabbedActivity2.class;
                }
            }
        }

        // 6. Default to regular ChromeTabbedActivity.
        return ChromeTabbedActivity.class;
    }

    /**
     * @param className The class name of the Activity to look for in Android recents
     * @param context The current Context, used to retrieve the ActivityManager system service.
     * @return True if the Activity still has a task in Android recents, regardless of whether
     *         the Activity has been destroyed.
     */
    private boolean isActivityTaskInRecents(String className, Context context) {
        ActivityManager activityManager =
                (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        List<AppTask> appTasks = activityManager.getAppTasks();
        for (AppTask task : appTasks) {
            String baseActivity =
                    getActivityNameFromTask(AndroidTaskUtils.getTaskInfoFromTask(task));

            if (TextUtils.equals(baseActivity, className)) return true;
        }
        return false;
    }

    /**
     * @param activity The Activity whose visibility to test.
     * @return True iff the given Activity is currently visible.
     */
    public static boolean isActivityVisible(@Nullable Activity activity) {
        if (activity == null) return false;
        int activityState = ApplicationStatus.getStateForActivity(activity);
        // In Android N multi-window mode, only one activity is resumed at a time. The other
        // activity visible on the screen will be in the paused state. Activities not visible on
        // the screen will be stopped or destroyed.
        return activityState == ActivityState.RESUMED || activityState == ActivityState.PAUSED;
    }

    /**
     * @return A map taskID : boolean containing the visible tasks.
     */
    public static SparseBooleanArray getVisibleTasks() {
        SparseBooleanArray visibleTasks = new SparseBooleanArray();
        List<Activity> activities = ApplicationStatus.getRunningActivities();
        for (Activity activity : activities) {
            if (isActivityVisible(activity)) visibleTasks.put(activity.getTaskId(), true);
        }
        return visibleTasks;
    }

    /**
     * @param currentActivity Current {@link Activity} in the foreground.
     * @return Whether there is an activity, other than the current one, that is running in the
     *     foreground.
     */
    public boolean isChromeRunningInAdjacentWindow(Activity currentActivity) {
        return getForegroundWindowActivity(currentActivity) != null;
    }

    /**
     * @return The number of visible tasks running ChromeTabbedActivity.
     */
    public static int getVisibleTabbedTaskCount() {
        return getVisibleTabbedTaskCount(SupportedProfileType.UNSET);
    }

    /**
     * @param profileType The {@link SupportedProfileType} to filter ChromeTabbedActivity tasks by,
     *     or {@link SupportedProfileType#UNSET} to count all ChromeTabbedActivity tasks.
     * @return The number of visible tasks running ChromeTabbedActivity matching {@code
     *     profileType}.
     */
    public static int getVisibleTabbedTaskCount(@SupportedProfileType int profileType) {
        if (sVisibleTabbedTaskCountForTesting != null) {
            return sVisibleTabbedTaskCountForTesting;
        }
        SparseBooleanArray ctaTasks = getAllChromeTabbedTasks(profileType);
        SparseBooleanArray visibleTasks = getVisibleTasks();
        int visibleCtaCount = 0;
        for (int i = 0; i < visibleTasks.size(); ++i) {
            int task = visibleTasks.keyAt(i);
            if (ctaTasks.get(task) && visibleTasks.valueAt(i)) visibleCtaCount++;
        }
        return visibleCtaCount;
    }

    private static SparseBooleanArray getAllChromeTabbedTasks(
            @SupportedProfileType int profileType) {
        SparseBooleanArray ctaTasks = new SparseBooleanArray();
        List<Activity> activities = ApplicationStatus.getRunningActivities();
        for (Activity activity : activities) {
            if (activity instanceof ChromeTabbedActivity tabbedActivity
                    && (profileType == SupportedProfileType.UNSET
                            || tabbedActivity.getSupportedProfileType() == profileType)) {
                ctaTasks.put(activity.getTaskId(), true);
            }
        }
        return ctaTasks;
    }

    @VisibleForTesting
    public @TriState int getTabbedActivity2TaskRunning() {
        return mTabbedActivity2TaskRunning;
    }

    /**
     * @return Whether ChromeTabbedActivity (exact activity, not a subclass of) is currently
     *         running.
     */
    private static boolean isPrimaryTabbedActivityRunning() {
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (activity.getClass().equals(ChromeTabbedActivity.class)) return true;
        }
        return false;
    }

    /**
     * Records user actions and ukms associated with entering and exiting Android N multi-window
     * mode. For second activity, records separate user actions for entering/exiting multi-window
     * mode to avoid recording the same action twice when two instances are running, but still
     * records same UKM since two instances have two different tabs.
     *
     * @param isInMultiWindowMode True if the activity is in multi-window mode.
     * @param isDeferredStartup True if the activity is deferred startup.
     * @param isFirstActivity True if the activity is the first activity in multi-window mode.
     * @param tab The current activity {@link Tab}.
     */
    public static void recordMultiWindowModeChanged(
            boolean isInMultiWindowMode,
            boolean isDeferredStartup,
            boolean isFirstActivity,
            @Nullable Tab tab) {
        boolean isMultiInstanceApi31Enabled = isMultiInstanceApi31Enabled();
        if (isFirstActivity) {
            if (isInMultiWindowMode) {
                if (isMultiInstanceApi31Enabled) {
                    long startTime = ChromeMultiInstancePersistentStore.readMultiWindowStartTime();
                    if (startTime == 0) {
                        RecordUserAction.record("Android.MultiWindowMode.Enter2");
                        long current = TimeUtils.currentTimeMillis();
                        ChromeMultiInstancePersistentStore.writeMultiWindowStartTime(current);
                    }
                } else {
                    RecordUserAction.record("Android.MultiWindowMode.Enter2");
                }
            } else {
                if (isMultiInstanceApi31Enabled) {
                    long startTime = ChromeMultiInstancePersistentStore.readMultiWindowStartTime();
                    if (startTime > 0) {
                        RecordUserAction.record("Android.MultiWindowMode.Exit2");
                        ChromeMultiInstancePersistentStore.writeMultiWindowStartTime(0);
                    }
                } else {
                    RecordUserAction.record("Android.MultiWindowMode.Exit2");
                }
            }
        } else {
            if (isDeferredStartup) {
                RecordUserAction.record("Android.MultiWindowMode.MultiInstance.Enter");
            } else if (isInMultiWindowMode) {
                RecordUserAction.record("Android.MultiWindowMode.Enter-SecondInstance");
            } else {
                RecordUserAction.record("Android.MultiWindowMode.Exit-SecondInstance");
            }
        }

        if (tab == null || tab.isIncognito() || tab.getWebContents() == null) return;

        new UkmRecorder(tab.getWebContents(), "Android.MultiWindowChangeActivity")
                .addMetric(
                        "ActivityType",
                        isInMultiWindowMode
                                ? MultiWindowActivityType.ENTER
                                : MultiWindowActivityType.EXIT)
                .record();
    }

    /**
     * Records the ukms about if the activity is in multi-window mode when the activity is shown.
     *
     * @param activity The current Context, used to retrieve the ActivityManager system service.
     * @param tab The current activity {@link Tab}.
     */
    public void recordMultiWindowStateUkm(Activity activity, @Nullable Tab tab) {
        if (tab == null || tab.isIncognito() || tab.getWebContents() == null) return;

        new UkmRecorder(tab.getWebContents(), "Android.MultiWindowState")
                .addMetric(
                        "WindowState",
                        isInMultiWindowMode(activity)
                                ? MultiWindowState.MULTI_WINDOW
                                : MultiWindowState.SINGLE_WINDOW)
                .record();
    }

    /**
     * @param type A bit-int representing one or more {@link PersistedInstanceType}s.
     * @return A set of instance ids of the specified {@code type} that are not marked for deletion.
     */
    public static Set<Integer> getUsableInstanceIds(@PersistedInstanceType int type) {
        return getUsableInstanceIds(type, new LiveTaskLookup());
    }

    /**
     * Overload that shares a {@link LiveTaskLookup} across multiple queries so {@code
     * ActivityManager#getAppTasks()} runs at most once and is skipped when running activities or
     * {@code INVALID_TASK_ID} satisfy the query.
     */
    public static Set<Integer> getUsableInstanceIds(
            @PersistedInstanceType int type, LiveTaskLookup liveTasks) {
        Set<Integer> ids = getPersistedInstanceIds(type, liveTasks);
        Set<Integer> usableIds = new HashSet<>();
        for (int id : ids) {
            if (!ChromeMultiInstancePersistentStore.readMarkedForDeletion(id)) {
                usableIds.add(id);
            }
        }
        return usableIds;
    }

    /**
     * @return The instance ID of the Chrome window with a running activity that was accessed last.
     */
    public static int getInstanceIdForViewIntent() {
        return getLastAccessedWindowIdInternal(
                /* includeRunningActivitiesOnly= */ true,
                /* idToExclude= */ INVALID_WINDOW_ID,
                PersistedInstanceType.ANY);
    }

    /**
     * @return The instance ID of the Chrome window that was last accessed. This will return {@code
     *     INVALID_WINDOW_ID} if no persisted instance state is found.
     */
    public static int getLastAccessedWindowId() {
        return getLastAccessedWindowIdInternal(
                /* includeRunningActivitiesOnly= */ false,
                /* idToExclude= */ INVALID_WINDOW_ID,
                PersistedInstanceType.ANY);
    }

    /**
     * @param currentInstanceId The id of the current instance.
     * @param targetInstanceType The {@link PersistedInstanceType} to determine the search pool for
     *     the last accessed id.
     * @return The instance ID of the Chrome window that was last accessed. This will return {@code
     *     INVALID_WINDOW_ID} if no other eligible window is found.
     */
    /* package */ static int getLastAccessedWindowIdExcludingSelf(
            int currentInstanceId, @PersistedInstanceType int targetInstanceType) {
        return getLastAccessedWindowIdInternal(
                /* includeRunningActivitiesOnly= */ false, currentInstanceId, targetInstanceType);
    }

    /**
     * Returns the instance ID of the most recently accessed window from {@code candidateIds}, or
     * {@link #INVALID_WINDOW_ID} if none is found.
     */
    public static int getLastAccessedWindowId(Set<Integer> candidateIds) {
        return selectLastAccessedWindowId(
                candidateIds,
                /* includeRunningActivitiesOnly= */ false,
                /* idToExclude= */ INVALID_WINDOW_ID);
    }

    private static int getLastAccessedWindowIdInternal(
            boolean includeRunningActivitiesOnly,
            int idToExclude,
            @PersistedInstanceType int targetInstanceType) {
        if (sLastAccessedWindowIdForTesting != null) return sLastAccessedWindowIdForTesting;
        if (!isMultiInstanceApi31Enabled()) return INVALID_WINDOW_ID;

        return selectLastAccessedWindowId(
                getPersistedInstanceIds(targetInstanceType),
                includeRunningActivitiesOnly,
                idToExclude);
    }

    private static int selectLastAccessedWindowId(
            Set<Integer> candidateIds, boolean includeRunningActivitiesOnly, int idToExclude) {
        if (sLastAccessedWindowIdForTesting != null) return sLastAccessedWindowIdForTesting;

        int lastAccessedWindowId = INVALID_WINDOW_ID;
        if (!isMultiInstanceApi31Enabled()) return lastAccessedWindowId;

        long maxAccessedTime = 0;

        SparseIntArray windowIdsOfRunningTabbedActivities = null;
        if (includeRunningActivitiesOnly) {
            windowIdsOfRunningTabbedActivities = getWindowIdsOfRunningTabbedActivities();
        }

        for (int id : candidateIds) {
            if (id == idToExclude) continue;
            if (includeRunningActivitiesOnly) {
                int windowId = assumeNonNull(windowIdsOfRunningTabbedActivities).indexOfValue(id);
                if (windowId < 0) continue;
            }

            long accessedTime = ChromeMultiInstancePersistentStore.readLastAccessedTime(id);
            if (accessedTime > maxAccessedTime) {
                maxAccessedTime = accessedTime;
                lastAccessedWindowId = id;
            }
        }
        return lastAccessedWindowId;
    }

    /**
     * Gets instance ids filtered by one or more specified {@link PersistedInstanceType}s. To get
     * all persisted ids irrespective of type, use {@link PersistedInstanceType.ANY}.
     *
     * @param type A bit-int representing one or more {@link PersistedInstanceType}s.
     * @return A set of instance ids of the specified {@code type}.
     */
    /* package */ static Set<Integer> getPersistedInstanceIds(int type) {
        return getPersistedInstanceIds(type, new LiveTaskLookup());
    }

    /**
     * Overload that accepts pre-fetched appTaskIds to avoid redundant Binder IPC calls to
     * ActivityManager.getAppTasks().
     */
    /* package */ static Set<Integer> getPersistedInstanceIds(
            int type, Set<Integer> activeTaskIds) {
        return getPersistedInstanceIds(type, new LiveTaskLookup(activeTaskIds));
    }

    private static Set<Integer> getPersistedInstanceIds(int type, LiveTaskLookup liveTasks) {
        Set<Integer> allIds = ChromeMultiInstancePersistentStore.readAllInstanceIds();
        if (type == PersistedInstanceType.ANY) return allIds;

        Set<Integer> filteredIds = new HashSet<>();
        boolean includeActive = (type & PersistedInstanceType.ACTIVE) != 0;
        boolean includeInactive = (type & PersistedInstanceType.INACTIVE) != 0;
        assert !includeActive || !includeInactive
                : "To filter both ACTIVE and INACTIVE instance types, use"
                        + " PersistedInstanceType.ANY.";
        for (Integer id : allIds) {
            if (!matchesProfileType(type, id)) continue;
            if (includeActive || includeInactive) {
                int persistedTaskId = ChromeMultiInstancePersistentStore.readTaskId(id);
                boolean isLive = liveTasks.isLive(persistedTaskId);
                if (includeActive && !isLive) continue;
                if (includeInactive && isLive) continue;
            }
            filteredIds.add(id);
        }
        return filteredIds;
    }

    /* package */ static SparseIntArray getWindowIdsOfRunningTabbedActivities() {
        List<Activity> activities = ApplicationStatus.getRunningActivities();
        var windowIdsOfRunningTabbedActivities = new SparseIntArray();
        for (Activity activity : activities) {
            if (!(activity instanceof ChromeTabbedActivity tabbedActivity)) continue;
            int windowId = tabbedActivity.getWindowId();
            windowIdsOfRunningTabbedActivities.put(windowId, windowId);
        }
        return windowIdsOfRunningTabbedActivities;
    }

    /**
     * Determines whether a new window should be opened adjacently (split-screen) or in full screen.
     *
     * <p>Different-mode window launches (regular-to-incognito or incognito-to-regular) are forced
     * to open in full screen if the {@link ChromeFeatureList#INCOGNITO_AS_WINDOW_FULL_SCREEN}
     * feature is enabled. Default behavior is to always open adjacently.
     *
     * @param activity The current activity initiating the launch.
     * @param isTargetIncognito Whether the target window to be opened is incognito.
     * @return {@code false} when the new window should be opened in full screen, {@code true} when
     *     it should be opened adjacently (split-screen).
     */
    /* package */ static boolean shouldOpenInAdjacentWindow(
            Activity activity, boolean isTargetIncognito) {
        // Always open adjacently if the current activity is in multi-windowing mode.
        if (activity.isInMultiWindowMode()) return true;
        boolean isSourceIncognito = false;
        if (activity instanceof ChromeTabbedActivity cta) {
            isSourceIncognito = cta.isIncognitoWindow();
        }
        if (isSourceIncognito != isTargetIncognito
                && IncognitoUtils.isIncognitoAsWindowFullScreenEnabled()) {
            return false;
        }
        return true;
    }

    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    // LINT.IfChange(LaunchInInstanceEarlyFailureReason)
    @IntDef({
        LaunchInInstanceEarlyFailureReason.ACTIVITY_NOT_FOUND_OR_WRONG_TYPE,
        LaunchInInstanceEarlyFailureReason.INVALID_TASK_ID,
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface LaunchInInstanceEarlyFailureReason {
        int ACTIVITY_NOT_FOUND_OR_WRONG_TYPE = 0;
        int INVALID_TASK_ID = 1;
        int NUM_ENTRIES = 2;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:LaunchInInstanceEarlyFailureReason)

    /**
     * Launch the given intent in an existing ChromeTabbedActivity instance.
     *
     * @param intent The intent to launch.
     * @param instanceId ID of the instance to launch the intent in.
     * @return Whether the intent was launched successfully.
     */
    public static boolean launchIntentInInstance(Intent intent, int instanceId) {
        Activity activity = getActivityById(instanceId);
        if (!(activity instanceof ChromeTabbedActivity)) {
            RecordHistogram.recordEnumeratedHistogram(
                    HISTOGRAM_LAUNCH_IN_INSTANCE_EARLY_FAILURE,
                    LaunchInInstanceEarlyFailureReason.ACTIVITY_NOT_FOUND_OR_WRONG_TYPE,
                    LaunchInInstanceEarlyFailureReason.NUM_ENTRIES);
            return false;
        }
        int taskId = activity.getTaskId();
        if (taskId == INVALID_TASK_ID) {
            RecordHistogram.recordEnumeratedHistogram(
                    HISTOGRAM_LAUNCH_IN_INSTANCE_EARLY_FAILURE,
                    LaunchInInstanceEarlyFailureReason.INVALID_TASK_ID,
                    LaunchInInstanceEarlyFailureReason.NUM_ENTRIES);
            return false;
        }

        // Launch the intent in the existing activity and bring the task to foreground if it is
        // alive. AppTask.startActivity() is used to robustly bring specific tasks to the front,
        // which helps bypass Android's Background Activity Launch (BAL) restrictions when a
        // notification is tapped while the target activity is backgrounded (minimized).
        AppTask appTask = AndroidTaskUtils.getAppTaskFromId(activity, taskId);
        if (appTask != null) {
            Intent launchIntent = new Intent(intent);
            launchIntent.setClass(ContextUtils.getApplicationContext(), activity.getClass());
            boolean success =
                    isMultiInstanceApi31Enabled()
                            ? launchIntentViaAppTask(launchIntent, appTask)
                            : launchIntentViaSafeStartActivity(launchIntent);
            if (success) return true;
        }

        // Fallback: If the OS lost the AppTask record or startActivity failed,
        // manually inject the intent and attempt a best effort move to front.
        ((ChromeTabbedActivity) activity).onNewIntent(intent);
        ApiCompatibilityUtils.moveTaskToFront(activity, taskId, 0);
        return true;
    }

    /**
     * Finishes and removes the persisted {@link AppTask} for {@code windowId} when it is still in
     * Recents without a live {@link Activity}, so a replacement task can be started for the same
     * window without orphaning the old task or hitting the max-window limit.
     *
     * @param context The context used to query {@link ActivityManager} tasks.
     * @param windowId The window ID whose stale persisted task should be finished.
     */
    public static void finishPersistedAppTask(Context context, @WindowId int windowId) {
        if (!isMultiInstanceApi31Enabled() || windowId == INVALID_WINDOW_ID) return;
        if (getActivityById(windowId) != null) return;
        int persistedTaskId = ChromeMultiInstancePersistentStore.readTaskId(windowId);
        if (persistedTaskId == INVALID_TASK_ID) return;
        Activity activity = ContextUtils.activityFromContext(context);
        if (activity != null && activity.getTaskId() == persistedTaskId) {
            return;
        }
        AppTask appTask;
        if (sAppTaskIdsForTesting != null) {
            appTask =
                    sAppTaskIdsForTesting.contains(persistedTaskId)
                            ? AndroidTaskUtils.getAppTaskFromId(context, persistedTaskId)
                            : null;
        } else {
            appTask = getAppTasksById(context).get(persistedTaskId);
        }
        if (appTask != null) {
            appTask.finishAndRemoveTask();
            ChromeMultiInstancePersistentStore.removeTaskId(windowId);
        }
    }

    private static boolean launchIntentViaAppTask(Intent launchIntent, AppTask appTask) {
        // Remove NEW_TASK to prevent the OS from spawning a duplicate instance,
        // and strictly target the existing activity class.
        launchIntent.removeFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            appTask.startActivity(ContextUtils.getApplicationContext(), launchIntent, null);
            RecordHistogram.recordBooleanHistogram(
                    HISTOGRAM_LAUNCH_IN_INSTANCE_APP_TASK_RESULT, true);
            return true;
        } catch (Exception e) {
            RecordHistogram.recordBooleanHistogram(
                    HISTOGRAM_LAUNCH_IN_INSTANCE_APP_TASK_RESULT, false);
            return false;
        }
    }

    private static boolean launchIntentViaSafeStartActivity(Intent launchIntent) {
        // On older Android versions or devices where multi-instance is not enabled, the OS
        // enforces strict singleTask checks on AppTask.startActivity() and throws an
        // exception if the task is not empty. However, since these versions do not support
        // multiple tasks for the same ChromeTabbedActivity class, we can safely fallback
        // to Context.startActivity() with NEW_TASK, which will inherently route to the
        // correct task and still bypass BAL restrictions.
        launchIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        boolean success =
                IntentUtils.safeStartActivity(ContextUtils.getApplicationContext(), launchIntent);
        RecordHistogram.recordBooleanHistogram(
                HISTOGRAM_LAUNCH_IN_INSTANCE_SAFE_START_RESULT, success);
        return success;
    }

    /**
     * Launch an intent in another window. It it unknown to our caller if the other window currently
     * exists in recent apps or not. This method will attempt to discern this and take the
     * appropriate action.
     *
     * @param context The context used to launch the intent.
     * @param intent The intent to launch.
     * @param windowId The id to identify the target window/activity.
     */
    public static void launchIntentInMaybeClosedWindow(
            Context context, Intent intent, @WindowId int windowId) {
        if (!isMultiInstanceApi31Enabled()) return;

        // TODO(https://crbug.com/415375532): Remove the need for this to be a public method, and
        // fold all of this functionality into a shared single public method with
        // #launchIntentInInstance.
        if (launchIntentInInstance(intent, windowId)) return;

        intent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        intent.putExtra(BrowserIntentUtils.EXTRA_WINDOW_ID, windowId);
        IntentUtils.safeStartActivity(context, intent);
    }

    /**
     * @param activity The {@link Activity} associated with the current context.
     * @return The instance ID of the Chrome window where the link intent will be launched.
     *     INVALID_WINDOW_ID will be returned if fewer than the maximum number of active instances
     *     are open. The instance ID associated with the specified, valid activity will be returned
     *     if the maximum number of active instances is open.
     */
    public static int getInstanceIdForLinkIntent(Activity activity) {
        // INVALID_WINDOW_ID indicates that a new instance will be used to launch the link intent.
        int instanceCount = getInstanceCount(PersistedInstanceType.ACTIVE);
        if (instanceCount < getMaxInstances()) return INVALID_WINDOW_ID;
        int windowId = TabWindowManagerSingleton.getInstance().getIdForWindow(activity);
        assert windowId != INVALID_WINDOW_ID
                : "A valid instance ID was not found for the specified activity.";
        return windowId;
    }

    /**
     * Records count of tabs with shared preference before Chrome is paused and becomes invisible to
     * the user. The value stored is only used for relaunching chrome and it may not be accurate if
     * Chrome remains active in the foreground or background without being terminated.
     *
     * @param tabModelSelector The current {@link TabModelSelector}.
     * @param windowId The id of the window.
     * @param isRecreating Whether the current activity is recreating.
     */
    public static void recordTabCountForRelaunchWhenActivityPaused(
            TabModelSelector tabModelSelector, int windowId, boolean isRecreating) {
        List<TabModel> models = tabModelSelector.getModels();
        int totalCount = 0;
        for (TabModel model : models) {
            for (Tab tab : model) {
                if (!TabPersistenceUtils.shouldSkipTab(tab, isRecreating)) {
                    totalCount++;
                }
            }
        }
        ChromeMultiInstancePersistentStore.writeTabCountForRelaunch(windowId, totalCount);
    }

    /**
     * Returns the total number of tabs for relaunch across both regular and incognito browsing
     * modes from persisted state.
     *
     * @param windowId The id of the window.
     */
    public static int getTabCountForRelaunchFromPersistentStore(int windowId) {
        return ChromeMultiInstancePersistentStore.readTabCountForRelaunch(windowId);
    }

    /**
     * Shows a toast notifying the user that the maximum number of windows has been reached.
     *
     * @param context The context to show the toast with.
     */
    public static void showInstanceCreationLimitToast(Context context) {
        String text =
                context.getString(
                        R.string.multi_instance_creation_limit_message_toast, getMaxInstances());
        Toast.makeText(context, text, Toast.LENGTH_LONG).show();
    }

    /**
     * Creates and shows a message to notify a user that a new window cannot be created because
     * {@link MultiWindowUtils#getMaxInstances()} activities already exist.
     *
     * @param messageDispatcher The {@link MessageDispatcher} to enqueue the message.
     * @param context The current context.
     * @param primaryActionRunnable The {@link Runnable} that will be executed when the message
     *     primary action button is clicked.
     * @param dismissCallback The {@link Runnable} that will be executed when the message is
     *     dismissed.
     */
    public static void showInstanceCreationLimitMessage(
            MessageDispatcher messageDispatcher,
            Context context,
            Runnable primaryActionRunnable,
            Runnable dismissCallback) {

        Resources resources = context.getResources();
        PropertyModel message =
                new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                        .with(
                                MessageBannerProperties.MESSAGE_IDENTIFIER,
                                MessageIdentifier.MULTI_INSTANCE_CREATION_LIMIT)
                        .with(
                                MessageBannerProperties.TITLE,
                                resources.getString(
                                        R.string.multi_instance_creation_limit_message_title,
                                        getMaxInstances()))
                        .with(
                                MessageBannerProperties.DESCRIPTION,
                                resources.getString(
                                        R.string.multi_instance_creation_limit_message_description))
                        .with(MessageBannerProperties.ICON_RESOURCE_ID, R.drawable.ic_chrome)
                        .with(
                                MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                resources.getString(R.string.multi_instance_message_button))
                        .with(
                                MessageBannerProperties.ON_PRIMARY_ACTION,
                                () -> {
                                    primaryActionRunnable.run();
                                    return PrimaryActionClickBehavior.DISMISS_IMMEDIATELY;
                                })
                        .with(MessageBannerProperties.ON_DISMISSED, _ -> dismissCallback.run())
                        .build();

        messageDispatcher.enqueueWindowScopedMessage(message, false);
    }

    /**
     * Moves the activity to the given bounds.
     *
     * @param activity The activity to move.
     * @param bounds The bounds to move the activity to.
     */
    public static void moveActivityToBounds(Activity activity, Rect bounds) {
        final AppTask appTask = AndroidTaskUtils.getAppTaskFromId(activity, activity.getTaskId());
        if (appTask == null) {
            return;
        }

        final Pair<DisplayAndroid, Rect> localCoordinates =
                DisplayUtil.convertGlobalDipToLocalPxCoordinates(bounds);
        if (localCoordinates == null) {
            return;
        }

        final DisplayAndroid display = localCoordinates.first;
        final Rect localBounds = localCoordinates.second;

        AndroidTaskUtils.moveTaskTo(
                appTask,
                display.getDisplayId(),
                DisplayUtil.clampWindowToDisplay(localBounds, display));
    }

    /**
     * Gets an {@link Activity} associated with the given window id.
     *
     * @param windowId The window id of the required activity.
     * @return The {@link Activity} associated with the given window id.
     */
    public static @Nullable Activity getActivityById(int windowId) {
        if (sActivityByWindowIdForTesting != null
                && sActivityByWindowIdForTesting.containsKey(windowId)) {
            return sActivityByWindowIdForTesting.get(windowId);
        }

        TabWindowManager windowManager = TabWindowManagerSingleton.getInstance();
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (windowId == windowManager.getIdForWindow(activity)) return activity;
        }
        return null;
    }

    /**
     * Returns the persisted encoded profile token associated with a window instance.
     *
     * @param instanceId Instance id of the Chrome window.
     * @return The persisted encoded profile token, or {@code null} if none is available.
     */
    public static @Nullable String getProfileTokenForWindow(int instanceId) {
        // TODO(crbug.com/581917375): Implement via multi-instance profile store.
        return null;
    }

    /**
     * Returns whether the on-startup window policy is supported on the current device.
     *
     * @return {@code true} if supported; {@code false} otherwise.
     */
    public static boolean isOnStartupWindowPolicySupported() {
        return DeviceInfo.isDesktop();
    }

    /**
     * Returns whether the On startup settings UI feature is enabled on desktop.
     *
     * @return {@code true} if the feature is enabled; {@code false} otherwise.
     */
    public static boolean isOnStartupSettingsUiDesktopEnabled() {
        return ChromeFeatureList.sOnStartupSettingsUiDesktop.isEnabled() && DeviceInfo.isDesktop();
    }

    /**
     * Returns whether syncing or locally enforcing the session restore-on-startup user preference
     * is supported.
     *
     * @return {@code true} if supported; {@code false} otherwise.
     */
    public static boolean isRestoreOnStartupPrefSupported() {
        return DeviceInfo.isDesktop();
    }

    /**
     * Returns whether session restore after crash is enabled.
     *
     * @return {@code true} if the feature is enabled; {@code false} otherwise.
     */
    public static boolean isSessionRestoreAfterCrashEnabled() {
        return ChromeFeatureList.sSessionRestoreAfterCrash.isEnabled() || DeviceInfo.isDesktop();
    }

    /* package */ static int getRunningTabbedActivityCount() {
        int numActivities = 0;
        List<Activity> activities = ApplicationStatus.getRunningActivities();
        for (Activity activity : activities) {
            if (activity instanceof ChromeTabbedActivity) numActivities++;
        }
        return numActivities;
    }

    /**
     * Returns whether any unloaded Chrome tabbed task in Android Recents may still hold incognito
     * tabs. See {@link MultiInstanceOrchestrator#mayHaveUnloadedIncognitoTabs()}.
     *
     * <p>Fails safe (returns {@code true}) when persisted instance/tab-count state is unavailable,
     * including all unloaded tasks when {@link #isMultiInstanceApi31Enabled()} is false.
     *
     * @param recentTabbedTaskIds IDs of Chrome tabbed tasks in Recents, from {@link
     *     #getRecentTabbedTaskIds(Context)}.
     * @param closedTabbedTaskIds IDs of tasks whose last {@link ChromeTabbedActivity} already
     *     finished in this process, which are excluded even if they linger in Recents.
     */
    /* package */ static boolean mayHaveUnloadedIncognitoTabs(
            Set<Integer> recentTabbedTaskIds, Set<Integer> closedTabbedTaskIds) {
        SparseBooleanArray loadedTabbedTasks = getTabStateInitializedChromeTabbedTasks();
        // Make sure to consider running tasks that may not be in Recents.
        Set<Integer> candidateTaskIds = new HashSet<>(recentTabbedTaskIds);
        candidateTaskIds.addAll(getRunningTabbedActivityTaskIds());
        Set<Integer> unloadedTaskIds = new HashSet<>();
        for (int taskId : candidateTaskIds) {
            // An unidentifiable task cannot be matched to persisted state, and matching on
            // INVALID_TASK_ID would hit unrelated instances without a task ID. Fail safe.
            if (taskId == INVALID_TASK_ID) return true;
            if (!loadedTabbedTasks.get(taskId) && !closedTabbedTaskIds.contains(taskId)) {
                unloadedTaskIds.add(taskId);
            }
        }
        if (unloadedTaskIds.isEmpty()) return false;
        if (!isMultiInstanceApi31Enabled()) return true;

        Set<Integer> mappedTaskIds = new HashSet<>();
        for (int instanceId : ChromeMultiInstancePersistentStore.readAllInstanceIds()) {
            int taskId = ChromeMultiInstancePersistentStore.readTaskId(instanceId);
            if (!unloadedTaskIds.contains(taskId)) continue;
            // Check every instance mapped to the task; stale data may map more than one.
            if (mayHaveIncognitoTabs(instanceId)) return true;
            mappedTaskIds.add(taskId);
        }
        unloadedTaskIds.removeAll(mappedTaskIds);
        // Fail safe for unloaded tasks without persisted instance state.
        return !unloadedTaskIds.isEmpty();
    }

    /**
     * Returns the tasks whose live {@link ChromeTabbedActivity} instances have all finished
     * restoring tab state. A live activity that is still starting up may not have registered its
     * IncognitoTabHost or loaded its persisted incognito tabs yet, so its task must still be
     * treated as unloaded.
     */
    private static SparseBooleanArray getTabStateInitializedChromeTabbedTasks() {
        SparseBooleanArray loadedTasks = new SparseBooleanArray();
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (!(activity instanceof ChromeTabbedActivity tabbedActivity)) continue;
            // Read the selector off the orchestrator rather than via getTabModelSelector(): when
            // createTabModels() fails at the window limit, tab models are marked initialized with
            // a null selector while the activity awaits async destruction.
            TabModelOrchestrator orchestrator =
                    tabbedActivity.getTabModelOrchestratorSupplier().get();
            TabModelSelector selector =
                    orchestrator != null ? orchestrator.getTabModelSelector() : null;
            boolean isLoaded =
                    orchestrator != null
                            && orchestrator.areTabModelsInitialized()
                            && selector != null
                            && selector.isTabStateInitialized();
            int taskId = ApplicationStatus.getTaskId(tabbedActivity);
            // A task is loaded only if every live tabbed activity in it is loaded.
            loadedTasks.put(taskId, isLoaded && loadedTasks.get(taskId, true));
        }
        return loadedTasks;
    }

    /**
     * Returns whether the instance may hold incognito tabs, based on its persisted state. Fails
     * safe (returns {@code true}) when no incognito tab count has been persisted.
     */
    /* package */ static boolean mayHaveIncognitoTabs(int instanceId) {
        if (readProfileType(instanceId) == SupportedProfileType.REGULAR) return false;
        // Tab counts are only persisted once tab state is initialized.
        return !ChromeMultiInstancePersistentStore.hasIncognitoTabCount(instanceId)
                || ChromeMultiInstancePersistentStore.readIncognitoTabCount(instanceId) > 0;
    }

    /**
     * Returns the IDs of Chrome tabbed tasks in Android Recents, using a single {@link
     * ActivityManager#getAppTasks()} sweep so the result can be shared across callers.
     *
     * <p>Unlike {@link #getAllAppTaskIds(Context)}, the result may contain {@link #INVALID_TASK_ID}
     * for unidentifiable tasks, so that callers can fail safe on them.
     */
    /* package */ static Set<Integer> getRecentTabbedTaskIds(Context context) {
        Set<Integer> taskIds = new HashSet<>();
        for (Pair<AppTask, RecentTaskInfo> task :
                AndroidTaskUtils.getRecentAppTasksMatchingComponentNames(
                        context,
                        ChromeTabbedActivity.TABBED_MODE_COMPONENT_NAMES,
                        /* matchTopAndBaseActivities= */ true)) {
            taskIds.add(task.second.taskId);
        }
        return taskIds;
    }

    /* package */ static Set<Integer> getAllAppTaskIds(Context context) {
        if (sAppTaskIdsForTesting != null) {
            return sAppTaskIdsForTesting;
        }
        return getAllAppTaskInfos(context).keySet();
    }

    /* package */ static Map<Integer, @Nullable RecentTaskInfo> getAllAppTaskInfos(
            Context context) {
        if (sAppTaskIdsForTesting != null) {
            Map<Integer, @Nullable RecentTaskInfo> results = new HashMap<>();
            for (Integer taskId : sAppTaskIdsForTesting) {
                results.put(taskId, null);
            }
            return results;
        }

        ActivityManager activityManager =
                (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        List<AppTask> appTasks = activityManager.getAppTasks();
        Map<Integer, @Nullable RecentTaskInfo> results = new HashMap<>();
        for (AppTask task : appTasks) {
            ActivityManager.RecentTaskInfo info = AndroidTaskUtils.getTaskInfoFromTask(task);
            if (info != null && info.taskId != INVALID_TASK_ID) {
                results.put(info.taskId, info);
            }
        }
        // ActivityManager#getAppTasks() can omit the task of a tabbed activity that was launched
        // into split-screen mode or just created. Treat the tasks of running, non-finishing tabbed
        // activities as live so their persisted instance-task mappings are not dropped as invalid.
        // LiveTaskLookup relies on INVALID_TASK_ID being excluded and this set being
        // unconditionally included.
        for (int taskId : getRunningTabbedActivityTaskIds()) {
            if (!results.containsKey(taskId)) {
                results.put(taskId, null);
            }
        }
        return results;
    }

    // Uses cached ApplicationStatus#getTaskId() on the UI thread to avoid Binder IPCs, falling
    // back to Activity#getTaskId() off-thread to avoid its race with ActivityState.DESTROYED.
    private static Set<Integer> getRunningTabbedActivityTaskIds() {
        Set<Integer> taskIds = new HashSet<>();
        boolean onUiThread = ThreadUtils.runningOnUiThread();
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (!(activity instanceof ChromeTabbedActivity) || activity.isFinishing()) continue;
            int taskId = onUiThread ? ApplicationStatus.getTaskId(activity) : activity.getTaskId();
            if (taskId != INVALID_TASK_ID) {
                taskIds.add(taskId);
            }
        }
        return taskIds;
    }

    /* package */ static boolean hasNoNormalTabs(int windowId) {
        return ChromeMultiInstancePersistentStore.readNormalTabCount(windowId) == 0;
    }

    /* package */ static boolean hasRestorableRegularTabs(int instanceId) {
        int normalTabCount = ChromeMultiInstancePersistentStore.readNormalTabCount(instanceId);

        if (normalTabCount > 1) return true;
        if (normalTabCount == 0) return false;

        String activeUrl = ChromeMultiInstancePersistentStore.readActiveTabUrl(instanceId);
        return !isNtpUrlForRestore(activeUrl);
    }

    /** Whether a persisted active tab URL counts as the NTP for crash recovery. */
    /* package */ static boolean isNtpUrlForRestore(@Nullable String url) {
        return UrlUtilities.isNtpUrl(UrlFormatter.fixupUrl(url));
    }

    /**
     * Notifies the Recent Tabs UI of instance closures. This method is expected to be called upon
     * initial reception of a user, system or app initiated signal to close instances.
     *
     * @param instanceIds The list of ids of the instances that were closed.
     * @param isPermanentDeletion Whether the instances are permanently deleted.
     */
    /* package */ static void notifyInstancesClosed(
            List<Integer> instanceIds, boolean isPermanentDeletion) {
        // Note that instance state (for e.g. taskId) may not be updated if a live activity for the
        // closed instance was finished, because activity destruction is asynchronous.
        // We will create an InstanceInfo synchronously with adequate information about the closed
        // instance, without relying on completion of an asynchronous activity destruction that may
        // be initiated during this time.
        List<InstanceInfo> instanceInfoList = new ArrayList<>();
        for (int instanceId : instanceIds) {
            // Do not update the Recent Tabs page if the closed window has no restorable regular
            // tabs.
            if (!hasRestorableRegularTabs(instanceId)) {
                continue;
            }
            long lastAccessedTime =
                    ChromeMultiInstancePersistentStore.readLastAccessedTime(instanceId);
            long persistedClosureTime =
                    ChromeMultiInstancePersistentStore.readClosureTime(instanceId);
            long closureTime = persistedClosureTime;
            if (!isPermanentDeletion) {
                // Resolve fallback closureTime for non-permanent closures and skip instances
                // without a valid timestamp.
                closureTime = persistedClosureTime > 0 ? persistedClosureTime : lastAccessedTime;
                if (closureTime <= 0) {
                    continue;
                }
            }
            InstanceInfo instanceInfo =
                    new InstanceInfo(
                            instanceId,
                            /* taskId= */ INVALID_TASK_ID,
                            InstanceInfo.Type.OTHER,
                            assumeNonNull(
                                    ChromeMultiInstancePersistentStore.readActiveTabUrl(
                                            instanceId)),
                            assumeNonNull(
                                    ChromeMultiInstancePersistentStore.readActiveTabTitle(
                                            instanceId)),
                            ChromeMultiInstancePersistentStore.readCustomTitle(instanceId),
                            ChromeMultiInstancePersistentStore.readNormalTabCount(instanceId),
                            ChromeMultiInstancePersistentStore.readIncognitoTabCount(instanceId),
                            ChromeMultiInstancePersistentStore.readIncognitoSelected(instanceId),
                            lastAccessedTime,
                            closureTime);
            instanceInfoList.add(instanceInfo);
        }

        if (!instanceInfoList.isEmpty()) {
            if (!isPermanentDeletion) {
                sortRecentlyClosedInstances(instanceInfoList);
            }
            RecentlyClosedEntriesManagerTrackerFactory.getInstance()
                    .onInstancesClosed(instanceInfoList, isPermanentDeletion);
        }
    }

    /* package */ static void sortRecentlyClosedInstances(List<InstanceInfo> instances) {
        instances.sort(
                (info1, info2) ->
                        compareRecentlyClosedTimestamps(
                                info1.closureTime,
                                info1.lastAccessedTime,
                                info2.closureTime,
                                info2.lastAccessedTime));
    }

    /* package */ static int compareRecentlyClosedTimestamps(
            long closureTime1, long lastAccessedTime1, long closureTime2, long lastAccessedTime2) {
        long resolvedClosureTime1 = closureTime1 > 0 ? closureTime1 : lastAccessedTime1;
        long resolvedClosureTime2 = closureTime2 > 0 ? closureTime2 : lastAccessedTime2;
        int closureComparison = Long.compare(resolvedClosureTime2, resolvedClosureTime1);
        if (closureComparison != 0) {
            return closureComparison;
        }
        return Long.compare(lastAccessedTime2, lastAccessedTime1);
    }

    /* package */ static Map<Integer, AppTask> getAppTasksById(Context context) {
        Map<Integer, AppTask> results = new HashMap<>();
        ActivityManager activityManager =
                (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        if (activityManager == null) return results;
        List<AppTask> appTasks = activityManager.getAppTasks();
        for (AppTask task : appTasks) {
            ActivityManager.RecentTaskInfo info = AndroidTaskUtils.getTaskInfoFromTask(task);
            if (info != null && info.taskId != INVALID_TASK_ID) {
                results.put(info.taskId, task);
            }
        }
        return results;
    }

    /* package */ static void setAppTaskIdsForTesting(Set<Integer> appTaskIds) {
        sAppTaskIdsForTesting = appTaskIds;
        ResettersForTesting.register(() -> sAppTaskIdsForTesting = null);
    }

    /* package */ static void addAppTaskIdForTesting(int appTaskId) {
        if (sAppTaskIdsForTesting == null) {
            sAppTaskIdsForTesting = new HashSet<>();
        }
        sAppTaskIdsForTesting.add(appTaskId);
        ResettersForTesting.register(() -> sAppTaskIdsForTesting = null);
    }

    public static void setInstanceForTesting(MultiWindowUtils instance) {
        var oldValue = sInstance;
        sInstance = instance;
        ResettersForTesting.register(() -> sInstance = oldValue);
    }

    public static void setInstanceCountForTesting(int instanceCount) {
        sInstanceCountForTesting = instanceCount;
        ResettersForTesting.register(() -> sInstanceCountForTesting = null);
    }

    public static void setVisibleTabbedTaskCountForTesting(
            @Nullable Integer visibleTabbedTaskCount) {
        sVisibleTabbedTaskCountForTesting = visibleTabbedTaskCount;
        ResettersForTesting.register(() -> sVisibleTabbedTaskCountForTesting = null);
    }

    public static void setMaxInstancesForTesting(int maxInstances) {
        sMaxInstancesForTesting = maxInstances;
        ResettersForTesting.register(() -> sMaxInstancesForTesting = null);
    }

    public static void setMultiInstanceApi31EnabledForTesting(boolean value) {
        sMultiInstanceApi31EnabledForTesting = value;
        ResettersForTesting.register(() -> sMultiInstanceApi31EnabledForTesting = null);
    }

    public static void setActivitySupplierForTesting(Supplier<Activity> supplier) {
        sActivitySupplierForTesting = supplier;
        ResettersForTesting.register(() -> sActivitySupplierForTesting = null);
    }

    public static void setActivityByWindowIdForTesting(int windowId, Activity activity) {
        if (sActivityByWindowIdForTesting == null) {
            sActivityByWindowIdForTesting = new HashMap<>();
        }
        sActivityByWindowIdForTesting.put(windowId, activity);
        ResettersForTesting.register(() -> sActivityByWindowIdForTesting = null);
    }

    public static void setLastAccessedWindowIdForTesting(int lastAccessedWindowId) {
        sLastAccessedWindowIdForTesting = lastAccessedWindowId;
        ResettersForTesting.register(() -> sLastAccessedWindowIdForTesting = null);
    }
}
