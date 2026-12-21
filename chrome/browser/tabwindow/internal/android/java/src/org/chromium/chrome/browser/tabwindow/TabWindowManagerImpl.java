// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabwindow;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ActivityManager.AppTask;
import android.content.Context;
import android.util.Pair;
import android.util.SparseArray;

import androidx.annotation.IntDef;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.CallbackController;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncUtils;
import org.chromium.chrome.browser.tabmodel.AsyncTabParams;
import org.chromium.chrome.browser.tabmodel.AsyncTabParamsManager;
import org.chromium.chrome.browser.tabmodel.EmptyTabModel;
import org.chromium.chrome.browser.tabmodel.MismatchedIndicesHandler;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabGroupVisualDataStore;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.ArrayList;
import java.util.Collection;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Manages multiple {@link TabModelSelector} instances, each owned by different {@link Activity}s.
 *
 * <p>Also manages tabs being reparented in AsyncTabParamsManager.
 */
@NullMarked
public class TabWindowManagerImpl implements TabWindowManager {

    public static final String TAG_MULTI_INSTANCE = "MultiInstance";

    /**
     * Bounded grace window allowing slow {@link Activity#recreate()} or tab-reparenting IPC to
     * attach the replacement {@link Activity} before falling back to headless selectors or full
     * teardown, matching {@code ArchivedTabModelOrchestrator}.
     */
    static final long RECREATION_GRACE_PERIOD_MS = 5000;

    /**
     * Debugging enums representing activity state in {@link #assertIndicesMatch}. These values are
     * persisted to logs. Entries should not be renumbered and numeric values should never be
     * reused.
     */
    @Retention(RetentionPolicy.SOURCE)
    @IntDef({
        PreAssignedActivityState.UNKNOWN,
        PreAssignedActivityState.NOT_IN_APP_TASK_IS_FINISHING,
        PreAssignedActivityState.NOT_IN_APP_TASK_NOT_FINISHING,
        PreAssignedActivityState.IN_APP_TASK_SAME_TASK_IS_FINISHING,
        PreAssignedActivityState.IN_APP_TASK_SAME_TASK_NOT_FINISHING,
        PreAssignedActivityState.IN_APP_TASK_DIFFERENT_TASK_IS_FINISHING,
        PreAssignedActivityState.IN_APP_TASK_DIFFERENT_TASK_NOT_FINISHING,
    })
    @interface PreAssignedActivityState {
        int UNKNOWN = 0;
        int NOT_IN_APP_TASK_IS_FINISHING = 1;
        int NOT_IN_APP_TASK_NOT_FINISHING = 2;
        int IN_APP_TASK_SAME_TASK_IS_FINISHING = 3;
        int IN_APP_TASK_SAME_TASK_NOT_FINISHING = 4;
        int IN_APP_TASK_DIFFERENT_TASK_IS_FINISHING = 5;
        int IN_APP_TASK_DIFFERENT_TASK_NOT_FINISHING = 6;
        int NUM_ENTRIES = 7;
    }

    @Retention(RetentionPolicy.SOURCE)
    @IntDef({
        AllTabState.UNINITIALIZED,
        AllTabState.PENDING_RELOAD,
        AllTabState.INITIALIZED,
    })
    private @interface AllTabState {
        int UNINITIALIZED = 0;
        int PENDING_RELOAD = 1;
        int INITIALIZED = 2;
    }

    // LINT.IfChange(ArchivedTabCleanupGate)
    // These values are persisted to logs. Entries should not be renumbered and numeric values
    // should never be reused.
    @Retention(RetentionPolicy.SOURCE)
    @Target(ElementType.TYPE_USE)
    @IntDef({
        ArchivedTabCleanupGate.LIVE_SELECTOR,
        ArchivedTabCleanupGate.SNAPSHOT,
        ArchivedTabCleanupGate.UNKNOWN_ABORTED,
        ArchivedTabCleanupGate.INCOGNITO_EXEMPT,
    })
    @interface ArchivedTabCleanupGate {
        int LIVE_SELECTOR = 0;
        int SNAPSHOT = 1;
        int UNKNOWN_ABORTED = 2;
        int INCOGNITO_EXEMPT = 3;
        int NUM_ENTRIES = 4;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/tab/enums.xml:ArchivedTabCleanupGate)

    private final Map<@WindowId Integer, TabModelSelector> mWindowIdToSelectors = new HashMap<>();
    private final Map<TabModelSelector, @WindowId Integer> mSelectorsToWindowId = new HashMap<>();
    private final ObserverList<Observer> mObservers = new ObserverList<>();

    // Selectors exclusively exist in one of the three following maps.
    private final Map<TabModelSelector, Destroyable> mHeadlessAssignments = new HashMap<>();
    private final Map<Activity, TabModelSelector> mActivityAssignments = new HashMap<>();
    private final Map<TabModelSelector, Integer> mCustomTabsSelectors = new HashMap<>();

    private final ActivityStateListener mActivityStateListener = this::onActivityStateChange;
    private final ProfileManager.Observer mProfileObserver =
            new ProfileManager.Observer() {
                @Override
                public void onProfileAdded(Profile profile) {}

                @Override
                public void onProfileDestroyed(Profile profile) {
                    if (profile.isOffTheRecord()) return;
                    shutdownHeadlessSelectorsOf(profile);
                }
            };
    private final TabModelSelectorFactory mSelectorFactory;
    private final AsyncTabParamsManager mAsyncTabParamsManager;
    private final int mMaxSelectors;
    private final CallbackController mCallbackController = new CallbackController();

    private static final class PendingRecreation {
        final CallbackController mTimer;
        // Owning regular Profile, or null if its ProfileProvider had not resolved before teardown.
        final @Nullable Profile mProfile;
        final int mTaskId;
        final Class<? extends Activity> mActivityClass;

        PendingRecreation(
                CallbackController timer,
                @Nullable Profile profile,
                int taskId,
                Class<? extends Activity> activityClass) {
            mTimer = timer;
            mProfile = profile;
            mTaskId = taskId;
            mActivityClass = activityClass;
        }
    }

    // Windows whose host Activity was destroyed for recreation/reparenting and are within
    // RECREATION_GRACE_PERIOD_MS awaiting a replacement Activity. Each value cancels that window's
    // grace-period expiration task when it reattaches, is abandoned, or loaded state resets.
    private final Map<@WindowId Integer, PendingRecreation> mPendingRecreationTimers =
            new HashMap<>();
    // Registered Activities that signaled programmatic Activity#recreate() (where
    // Activity#isChangingConfigurations() may be false) before their DESTROYED callback arrives;
    // consumed on DESTROYED or cleared on state reset.
    private final Set<Activity> mRecreatingActivities = new HashSet<>();

    private @Nullable TabModelSelector mArchivedTabModelSelector;
    private @Nullable Set<@TabId Integer> mArchivedTabIdSnapshot;
    private final Set<Profile> mKeepAllTabModelsLoadedProfiles = new HashSet<>();
    private final Set<Profile> mPendingRestoreCompleteProfiles = new LinkedHashSet<>();
    private final Set<Profile> mPendingOrphanCleanupProfiles = new LinkedHashSet<>();
    private boolean mHasDeletedOrphanedTabGroupData;
    // Closed windows left unloaded because their owner was unknown or destroyed. Holds back cleanup
    // that needs every window loaded until each of them loads again or loaded state resets.
    private final Set<@WindowId Integer> mSkippedHeadlessReloadWindowIds = new HashSet<>();
    private @AllTabState int mAllTabState = AllTabState.UNINITIALIZED;
    private boolean mTabStateInitialized;
    private boolean mIsDestroyed;

    TabWindowManagerImpl(
            TabModelSelectorFactory selectorFactory,
            AsyncTabParamsManager asyncTabParamsManager,
            int maxSelectors) {
        mSelectorFactory = selectorFactory;
        mAsyncTabParamsManager = asyncTabParamsManager;
        mMaxSelectors = maxSelectors;
        ApplicationStatus.registerStateListenerForAllActivities(mActivityStateListener);
        ProfileManager.addObserver(mProfileObserver);
    }

    @Override
    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
        if (mTabStateInitialized) observer.onTabStateInitialized();
    }

    @Override
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    @Override
    public @Nullable Pair<@WindowId Integer, TabModelSelector> requestSelector(
            Activity activity,
            ModalDialogManager modalDialogManager,
            OneshotSupplier<ProfileProvider> profileProviderSupplier,
            TabCreatorManager tabCreatorManager,
            NextTabPolicySupplier nextTabPolicySupplier,
            MismatchedIndicesHandler mismatchedIndicesHandler,
            @WindowId int windowId,
            @SupportedProfileType int supportedProfileType) {
        if (windowId == INVALID_WINDOW_ID) return null;

        // Return the already existing selector if found.
        if (mActivityAssignments.get(activity) != null) {
            TabModelSelector assignedSelector = mActivityAssignments.get(activity);
            for (Integer i : mSelectorsToWindowId.values()) {
                if (assumeNonNull(mWindowIdToSelectors.get(i)) == assignedSelector) {
                    @WindowId
                    int existingWindowId =
                            assertIndicesMatch(
                                    windowId,
                                    i,
                                    "Activity already mapped; ",
                                    activity,
                                    mismatchedIndicesHandler);
                    var res = Pair.create(existingWindowId, assignedSelector);
                    Log.i(
                            TAG_MULTI_INSTANCE,
                            "Returning existing selector with window id: "
                                    + res
                                    + ". Requested window id: "
                                    + windowId);
                    return res;
                }
            }
            // The following log statement is used in tools/android/build_speed/benchmark.py. Please
            // update the string there if this string is updated.
            throw new IllegalStateException(
                    "TabModelSelector is assigned to an Activity but has no mapped window id.");
        }

        @WindowId int originalWindowId = windowId;
        if (mWindowIdToSelectors.get(windowId) != null && !shutdownIfHeadlessInternal(windowId)) {
            // Find the next valid/empty window id, preferring slots that are not mid-recreation or
            // skipped, since both still belong to a window with persisted tabs.
            @WindowId int fallbackWindowId = INVALID_WINDOW_ID;
            for (int i = 0; i < mMaxSelectors; i++) {
                if (mWindowIdToSelectors.get(i) != null) continue;
                if (!mPendingRecreationTimers.containsKey(i)
                        && !mSkippedHeadlessReloadWindowIds.contains(i)) {
                    fallbackWindowId = i;
                    break;
                }
                if (fallbackWindowId == INVALID_WINDOW_ID) {
                    fallbackWindowId = i;
                }
            }
            if (fallbackWindowId != INVALID_WINDOW_ID) {
                windowId = fallbackWindowId;
            }
        }

        // Too many activities going at once.
        if (mWindowIdToSelectors.get(windowId) != null) return null;

        @WindowId
        int assignedWindowId =
                assertIndicesMatch(
                        originalWindowId,
                        windowId,
                        "Window id in use; ",
                        activity,
                        mismatchedIndicesHandler);
        TabModelSelector selector =
                mSelectorFactory.buildTabbedSelector(
                        activity,
                        modalDialogManager,
                        profileProviderSupplier,
                        tabCreatorManager,
                        nextTabPolicySupplier,
                        supportedProfileType);

        mActivityAssignments.put(activity, selector);
        Pair<@WindowId Integer, TabModelSelector> res =
                Pair.<@WindowId Integer, TabModelSelector>create(assignedWindowId, selector);
        Log.i(
                TAG_MULTI_INSTANCE,
                "Returning new selector for " + activity + " with window id: " + res);
        registerSelector(assignedWindowId, selector);
        // Learning a window's owner can unblock other profiles' broadcasts.
        profileProviderSupplier.runSyncOrOnAvailable(
                mCallbackController.makeCancelable(
                        _ -> {
                            if (mSelectorsToWindowId.containsKey(selector)) {
                                onSelectorTabStateInitialized();
                            }
                        }));
        return res;
    }

    @Override
    public @Nullable TabModelSelector requestSelectorWithoutActivity(
            @WindowId int windowId, Profile profile) {
        if (windowId == INVALID_WINDOW_ID) return null;

        if (mWindowIdToSelectors.containsKey(windowId)) {
            return mWindowIdToSelectors.get(windowId);
        }

        Profile regularProfile = profile.isOffTheRecord() ? profile.getOriginalProfile() : profile;
        Pair<TabModelSelector, Destroyable> pair =
                mSelectorFactory.buildHeadlessSelector(windowId, regularProfile);
        TabModelSelector selector = pair.first;
        mHeadlessAssignments.put(selector, pair.second);
        registerSelector(windowId, selector);
        return selector;
    }

    private void registerSelector(@WindowId int windowId, TabModelSelector selector) {
        mWindowIdToSelectors.put(windowId, selector);
        mSelectorsToWindowId.put(selector, windowId);
        cancelWindowRecreationTimer(windowId);
        mSkippedHeadlessReloadWindowIds.remove(windowId);
        if (!selector.isTabStateInitialized() && mAllTabState == AllTabState.INITIALIZED) {
            mAllTabState = AllTabState.PENDING_RELOAD;
        }
        for (Observer obs : mObservers) obs.onTabModelSelectorAdded(selector);
        TabModelUtils.runOnTabStateInitialized(
                mCallbackController.makeCancelable(this::onSelectorTabStateInitialized), selector);
    }

    @Override
    public boolean shutdownIfHeadless(@WindowId int windowId) {
        if (!shutdownIfHeadlessInternal(windowId)) return false;
        onSelectorTabStateInitialized();
        return true;
    }

    private boolean shutdownIfHeadlessInternal(@WindowId int windowId) {
        if (!mWindowIdToSelectors.containsKey(windowId)) return false;
        TabModelSelector selector = mWindowIdToSelectors.get(windowId);

        if (!mHeadlessAssignments.containsKey(selector)) return false;

        Destroyable shutdown = mHeadlessAssignments.remove(selector);
        mWindowIdToSelectors.remove(windowId);
        mSelectorsToWindowId.remove(selector);
        assumeNonNull(shutdown).destroy();
        return true;
    }

    /**
     * Check whether the requested and originally assigned window id for the current
     * Activity/TabModelSelector are the same, and potentially reassign the window id to match the
     * requested window id.
     */
    private @WindowId int assertIndicesMatch(
            @WindowId int requestedWindowId,
            @WindowId int originallyAssignedWindowId,
            String type,
            Activity newActivity,
            MismatchedIndicesHandler mismatchedIndicesHandler) {
        @WindowId int assignedWindowId = originallyAssignedWindowId;
        if (requestedWindowId == originallyAssignedWindowId) {
            return assignedWindowId;
        }

        if (mismatchedIndicesHandler.skipIndexReassignment()) {
            return assignedWindowId;
        }

        boolean assertMismatch = !BuildConfig.IS_FOR_TEST && BuildConfig.ENABLE_ASSERTS;
        boolean forceReportMismatch =
                ChromeFeatures.TabWindowManagerReportIndicesMismatch.isEnabled();
        if (!forceReportMismatch && !assertMismatch) {
            return assignedWindowId;
        }

        TabModelSelector selectorAtRequestedWindowId = mWindowIdToSelectors.get(requestedWindowId);
        Activity activityAtRequestedWindowId = null;
        for (Activity mappedActivity : mActivityAssignments.keySet()) {
            if (mActivityAssignments.get(mappedActivity).equals(selectorAtRequestedWindowId)) {
                activityAtRequestedWindowId = mappedActivity;
                break;
            }
        }

        String message =
                type
                        + "Requested "
                        + requestedWindowId
                        + " and originally assigned "
                        + originallyAssignedWindowId
                        + " new activity: "
                        + newActivity
                        + " new activity task id: "
                        + newActivity.getTaskId()
                        + " new activity is finishing? "
                        + newActivity.isFinishing()
                        + " activity at requested window id: "
                        + activityAtRequestedWindowId;
        if (activityAtRequestedWindowId == null) {
            recordUmaForAssertIndicesMatch(PreAssignedActivityState.UNKNOWN, false);
        } else {
            int activityAtRequestedWindowIdTaskId = activityAtRequestedWindowId.getTaskId();
            boolean isFinishing = activityAtRequestedWindowId.isFinishing();

            message +=
                    " ApplicationStatus activity state: "
                            + ApplicationStatus.getStateForActivity(activityAtRequestedWindowId)
                            + " activity task Id: "
                            + activityAtRequestedWindowIdTaskId
                            + " activity is finishing? "
                            + isFinishing
                            + " tasks: [";
            ActivityManager activityManager =
                    (ActivityManager)
                            activityAtRequestedWindowId.getSystemService(Context.ACTIVITY_SERVICE);

            boolean isInAppTask = false;
            for (AppTask task : activityManager.getAppTasks()) {
                ActivityManager.RecentTaskInfo info = AndroidTaskUtils.getTaskInfoFromTask(task);
                if (info == null) {
                    message += "null info;";
                    continue;
                }
                message += info + ";\n";
                if (info.taskId == activityAtRequestedWindowIdTaskId) {
                    isInAppTask = true;
                }
            }

            message += "]";

            boolean isSameTask = activityAtRequestedWindowIdTaskId == newActivity.getTaskId();
            message +=
                    " Activity at requested window id is in app tasks? "
                            + isInAppTask
                            + ", is in same task? "
                            + isSameTask;

            // Try to reassign the originally assigned window id to match the requested window id.
            assignedWindowId =
                    reassignWindowId(
                            mismatchedIndicesHandler,
                            activityAtRequestedWindowId,
                            requestedWindowId,
                            originallyAssignedWindowId,
                            isInAppTask,
                            isSameTask);
            message +=
                    " Reassigned window id for new activity? "
                            + (assignedWindowId != originallyAssignedWindowId);

            @PreAssignedActivityState
            int state = getPreAssignedActivityState(isInAppTask, isSameTask, isFinishing);
            recordUmaForAssertIndicesMatch(state, assignedWindowId != originallyAssignedWindowId);
        }

        assert BuildConfig.IS_FOR_TEST || requestedWindowId == assignedWindowId : message;
        Log.i(TAG_MULTI_INSTANCE, message);
        return assignedWindowId;
    }

    private @PreAssignedActivityState int getPreAssignedActivityState(
            boolean isInAppTask, boolean isSameTask, boolean isFinishing) {
        if (!isInAppTask) {
            return isFinishing
                    ? PreAssignedActivityState.NOT_IN_APP_TASK_IS_FINISHING
                    : PreAssignedActivityState.NOT_IN_APP_TASK_NOT_FINISHING;
        }
        if (isSameTask) {
            return isFinishing
                    ? PreAssignedActivityState.IN_APP_TASK_SAME_TASK_IS_FINISHING
                    : PreAssignedActivityState.IN_APP_TASK_SAME_TASK_NOT_FINISHING;
        }
        return isFinishing
                ? PreAssignedActivityState.IN_APP_TASK_DIFFERENT_TASK_IS_FINISHING
                : PreAssignedActivityState.IN_APP_TASK_DIFFERENT_TASK_NOT_FINISHING;
    }

    private void recordUmaForAssertIndicesMatch(
            @PreAssignedActivityState int state, boolean windowIdReassigned) {
        String histogramSuffix =
                windowIdReassigned
                        ? ASSERT_INDICES_MATCH_HISTOGRAM_SUFFIX_REASSIGNED
                        : ASSERT_INDICES_MATCH_HISTOGRAM_SUFFIX_NOT_REASSIGNED;
        String histogramName = ASSERT_INDICES_MATCH_HISTOGRAM_NAME + histogramSuffix;
        RecordHistogram.recordEnumeratedHistogram(
                histogramName, state, PreAssignedActivityState.NUM_ENTRIES);
    }

    private @WindowId int reassignWindowId(
            MismatchedIndicesHandler mismatchedIndicesHandler,
            Activity activityAtRequestedWindowId,
            @WindowId int requestedWindowId,
            @WindowId int originallyAssignedWindowIdForNewActivity,
            boolean isActivityAtRequestedWindowIdInAppTasks,
            boolean isActivityAtRequestedWindowIdInSameTask) {
        boolean handled =
                mismatchedIndicesHandler.handleMismatchedIndices(
                        activityAtRequestedWindowId,
                        isActivityAtRequestedWindowIdInAppTasks,
                        isActivityAtRequestedWindowIdInSameTask);
        if (!handled) return originallyAssignedWindowIdForNewActivity;
        @WindowId
        int releasedWindowId =
                clearSelectorAndWindowIdAssignments(
                        activityAtRequestedWindowId, /* keepHeadless= */ false);
        if (releasedWindowId == INVALID_WINDOW_ID) {
            // If the window id mapping is already cleared for |activityAtRequestedWindowId| by this
            // time, simply return the requested window id.
            return requestedWindowId;
        }
        assert releasedWindowId == requestedWindowId
                : "Released activity window id should match the requested window id.";
        return requestedWindowId;
    }

    @Override
    public int getIdForWindow(Activity activity) {
        TabModelSelector selector = mActivityAssignments.get(activity);
        return getWindowIdForSelectorChecked(selector);
    }

    @Override
    public int getNumberOfAssignedTabModelSelectors() {
        return mActivityAssignments.size();
    }

    @Override
    public int getIncognitoTabCount() {
        int count = 0;
        for (TabModelSelector selector : getAllTabModelSelectors()) {
            if (selector != null) {
                count += selector.getModel(true).getCount();
            }
        }

        for (TabModelSelector selector : getCustomTabsTabModelSelectors()) {
            if (selector != null) {
                count += selector.getModel(/* incognito= */ true).getCount();
            }
        }

        // Count tabs that are moving between activities (e.g. a tab that was recently reparented
        // and hasn't been attached to its new activity yet).
        SparseArray<AsyncTabParams> asyncTabParams = mAsyncTabParamsManager.getAsyncTabParams();
        for (int i = 0; i < asyncTabParams.size(); i++) {
            Tab tab = asyncTabParams.valueAt(i).getTabToReparent();
            if (tab != null && tab.isIncognito()) count++;
        }
        return count;
    }

    @Override
    public @Nullable TabModel getTabModelForTab(Tab tab) {
        for (TabModelSelector selector : getAllTabModelSelectors()) {
            if (selector != null) {
                TabModel tabModel = selector.getModelForTabId(tab.getId());
                if (tabModel != null) return tabModel;
            }
        }

        for (TabModelSelector selector : getCustomTabsTabModelSelectors()) {
            if (selector != null) {
                TabModel tabModel = selector.getModelForTabId(tab.getId());
                if (tabModel != null) return tabModel;
            }
        }

        if (mArchivedTabModelSelector != null) {
            TabModel tabModel = mArchivedTabModelSelector.getModelForTabId(tab.getId());
            if (tabModel != null) return tabModel;
        }

        return null;
    }

    @Override
    public @Nullable Tab getTabById(@TabId int tabId) {
        return getTabByIdInternal(tabId);
    }

    @Override
    public @Nullable Tab getTabById(@TabId int tabId, @WindowId int windowId) {
        @Nullable TabModelSelector selector = getTabModelSelectorById(windowId);
        return getTabFromTabModelSelector(selector, tabId);
    }

    @Override
    public @Nullable TabWindowInfo getTabWindowInfoById(@TabId int tabId) {
        for (Map.Entry<@WindowId Integer, TabModelSelector> entry :
                mWindowIdToSelectors.entrySet()) {
            TabModelSelector selector = entry.getValue();
            for (TabModel tabModel : selector.getModels()) {
                @Nullable final Tab tab = tabModel.getTabById(tabId);
                if (tab != null) {
                    return new TabWindowInfo(entry.getKey(), selector, tabModel, tab);
                }
            }
        }

        for (TabModelSelector selector : getCustomTabsTabModelSelectors()) {
            for (TabModel tabModel : selector.getModels()) {
                @Nullable final Tab tab = tabModel.getTabById(tabId);
                if (tab != null) {
                    return new TabWindowInfo(INVALID_WINDOW_ID, selector, tabModel, tab);
                }
            }
        }

        if (mArchivedTabModelSelector != null) {
            for (TabModel tabModel : mArchivedTabModelSelector.getModels()) {
                @Nullable final Tab tab = tabModel.getTabById(tabId);
                if (tab != null) {
                    return new TabWindowInfo(
                            INVALID_WINDOW_ID, mArchivedTabModelSelector, tabModel, tab);
                }
            }
        }

        return null;
    }

    @Override
    public @Nullable List<Tab> getGroupedTabsByWindow(
            @WindowId int windowId, TabGroupId tabGroupId, boolean isIncognito) {
        @Nullable TabModelSelector tabModelSelector = getTabModelSelectorById(windowId);
        if (tabModelSelector == null) return null;

        return tabModelSelector.getModel(isIncognito).getTabsInGroup(tabGroupId);
    }

    @Override
    public @Nullable TabModelSelector getTabModelSelectorById(@WindowId int windowId) {
        return mWindowIdToSelectors.get(windowId);
    }

    @Override
    public @WindowId int getWindowIdForSelector(TabModelSelector selector) {
        @WindowId Integer windowId = mSelectorsToWindowId.get(selector);
        if (windowId == null) return INVALID_WINDOW_ID;
        return windowId;
    }

    @Override
    public Collection<TabModelSelector> getAllTabModelSelectors() {
        return mSelectorsToWindowId.keySet();
    }

    @Override
    public ProfileTabWindowLookup forProfile(Profile profile) {
        return new ProfileTabWindowLookupImpl(this, profile);
    }

    @Override
    public void registerCustomTabsTabModelSelector(int taskId, TabModelSelector selector) {
        mCustomTabsSelectors.put(selector, taskId);
    }

    @Override
    public void unregisterCustomTabsTabModelSelector(TabModelSelector selector) {
        mCustomTabsSelectors.remove(selector);
    }

    @Override
    public Collection<TabModelSelector> getCustomTabsTabModelSelectors() {
        return mCustomTabsSelectors.keySet();
    }

    @Override
    public int getTaskIdForCustomTab(TabModelSelector selector) {
        return mCustomTabsSelectors.getOrDefault(selector, INVALID_TASK_ID);
    }

    @Override
    public void setArchivedTabModelSelector(@Nullable TabModelSelector archivedTabModelSelector) {
        mArchivedTabIdSnapshot = null;
        mArchivedTabModelSelector = archivedTabModelSelector;
        if (archivedTabModelSelector != null) {
            if (!archivedTabModelSelector.isTabStateInitialized()
                    && mAllTabState == AllTabState.INITIALIZED) {
                mAllTabState = AllTabState.PENDING_RELOAD;
            }
            TabModelUtils.runOnTabStateInitialized(
                    mCallbackController.makeCancelable(this::maybeMarkAllModelStateInitialized),
                    archivedTabModelSelector);
        } else if (mAllTabState == AllTabState.PENDING_RELOAD) {
            maybeMarkAllModelStateInitialized();
        }
    }

    @Override
    public void onArchivedTabModelSelectorDestroyed(
            TabModelSelector selector, @Nullable Set<@TabId Integer> archivedTabIdSnapshot) {
        if (mArchivedTabModelSelector != selector) return;
        mArchivedTabModelSelector = null;
        mArchivedTabIdSnapshot =
                archivedTabIdSnapshot == null
                        ? null
                        : Collections.unmodifiableSet(new HashSet<>(archivedTabIdSnapshot));
        if (mAllTabState == AllTabState.PENDING_RELOAD) {
            maybeMarkAllModelStateInitialized();
        }
    }

    @Override
    public @Nullable Set<@TabId Integer> getArchivedTabIdSnapshot() {
        return mArchivedTabIdSnapshot;
    }

    private @ArchivedTabCleanupGate int getArchivedCleanupGate() {
        if (mArchivedTabModelSelector != null
                && mArchivedTabModelSelector.isTabStateInitialized()) {
            return ArchivedTabCleanupGate.LIVE_SELECTOR;
        }
        if (mArchivedTabIdSnapshot != null) {
            return ArchivedTabCleanupGate.SNAPSHOT;
        }
        return ArchivedTabCleanupGate.UNKNOWN_ABORTED;
    }

    private boolean canTabArtifactBeDeleted(@TabId int tabId, String abortedHistogramName) {
        @ArchivedTabCleanupGate int gate = getArchivedCleanupGate();
        RecordHistogram.recordEnumeratedHistogram(
                "Tabs.ArchivedTabCleanupGate", gate, ArchivedTabCleanupGate.NUM_ENTRIES);
        boolean aborted = gate == ArchivedTabCleanupGate.UNKNOWN_ABORTED;
        RecordHistogram.recordBooleanHistogram(abortedHistogramName, aborted);
        return !aborted
                && !hasPendingWindowRecreationOrReload()
                && (mArchivedTabIdSnapshot == null || !mArchivedTabIdSnapshot.contains(tabId))
                && getTabByIdInternal(tabId) == null;
    }

    @Override
    public boolean canTabStateBeDeleted(@TabId int tabId, boolean isIncognito) {
        if (isIncognito) {
            RecordHistogram.recordEnumeratedHistogram(
                    "Tabs.ArchivedTabCleanupGate",
                    ArchivedTabCleanupGate.INCOGNITO_EXEMPT,
                    ArchivedTabCleanupGate.NUM_ENTRIES);
            return !hasPendingWindowRecreationOrReload() && getTabByIdInternal(tabId) == null;
        }
        return canTabArtifactBeDeleted(tabId, "Tabs.TabStateCleanupAbortedByArchive2");
    }

    @Override
    public boolean canTabThumbnailBeDeleted(@TabId int tabId) {
        return canTabArtifactBeDeleted(tabId, "Tabs.TabThumbnailCleanupAbortedByArchive2");
    }

    @Override
    public boolean isCleanupReady() {
        return getArchivedCleanupGate() != ArchivedTabCleanupGate.UNKNOWN_ABORTED
                && !hasPendingWindowRecreationOrReload();
    }

    @Override
    public void keepAllTabModelsLoaded(Set<Integer> windowIds, Profile profile) {
        assert !profile.isOffTheRecord();
        if (profile.shutdownStarted() || mKeepAllTabModelsLoadedProfiles.contains(profile)) {
            return;
        }

        // TODO(crbug.com/581783608): Load only windows owned by profile once persisted windows
        // record their owner. Callers pass every profile's windows, so other profiles' unloaded
        // windows load under profile, which deleteOrphanedTabGroupData() currently relies on.
        for (@WindowId int windowId : windowIds) {
            if (!mWindowIdToSelectors.containsKey(windowId)
                    && !mPendingRecreationTimers.containsKey(windowId)) {
                requestSelectorWithoutActivity(windowId, profile);
            }
        }

        mKeepAllTabModelsLoadedProfiles.add(profile);
        mPendingRestoreCompleteProfiles.add(profile);
        mPendingOrphanCleanupProfiles.add(profile);
        onSelectorTabStateInitialized();
    }

    @Override
    public void notifyActivityRecreating(Activity activity) {
        if (mActivityAssignments.containsKey(activity)) {
            mRecreatingActivities.add(activity);
        }
    }

    private void onSelectorTabStateInitialized() {
        pruneShutdownProfiles();

        boolean hasReadyWork = false;
        for (Profile profile : mPendingRestoreCompleteProfiles) {
            if (findBroadcastableRegularModel(profile) != null
                    && !hasPendingWindowRecreationOrReload(profile)) {
                hasReadyWork = true;
                break;
            }
        }
        if (areAllWindowsLoaded()) {
            if (!mPendingOrphanCleanupProfiles.isEmpty()) {
                hasReadyWork = true;
            }
            if (!mTabStateInitialized && !mKeepAllTabModelsLoadedProfiles.isEmpty()) {
                mTabStateInitialized = true;
                for (Observer observer : mObservers) {
                    observer.onTabStateInitialized();
                }
            }
        }
        if (hasReadyWork) {
            // TODO(https://crbug.com/420738506): Remove this post once the order is flipped.
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    mCallbackController.makeCancelable(this::maybeRunPendingRestoreCompleteTasks));
        }
        maybeMarkAllModelStateInitialized();
    }

    private void maybeRunPendingRestoreCompleteTasks() {
        pruneShutdownProfiles();
        for (Profile profile : new ArrayList<>(mPendingRestoreCompleteProfiles)) {
            TabModel broadcastModel = findBroadcastableRegularModel(profile);
            if (broadcastModel == null || hasPendingWindowRecreationOrReload(profile)) {
                continue;
            }
            mPendingRestoreCompleteProfiles.remove(profile);
            broadcastModel.broadcastSessionRestoreComplete();
        }
        if (!areAllWindowsLoaded() || mPendingOrphanCleanupProfiles.isEmpty()) return;

        // TODO(crbug.com/581783608): Scope unmapOrphanedTabGroups() to each profile's selectors
        // once keepAllTabModelsLoaded() receives per-profile window IDs. Until then, check every
        // loaded selector because it may load one profile's window under another, and extra models
        // only keep mappings.
        List<TabModelSelector> allSelectors = new ArrayList<>(mSelectorsToWindowId.keySet());
        for (Profile profile : new ArrayList<>(mPendingOrphanCleanupProfiles)) {
            mPendingOrphanCleanupProfiles.remove(profile);
            unmapOrphanedTabGroups(profile, allSelectors);
        }
        // TODO(crbug.com/598277067): Consolidate this cleanup into PersistentStoreCleaner.
        if (!mHasDeletedOrphanedTabGroupData) {
            mHasDeletedOrphanedTabGroupData = true;
            deleteOrphanedTabGroupData(allSelectors);
        }
    }

    @Override
    public boolean isAllTabStateInitialized() {
        return mAllTabState == AllTabState.INITIALIZED;
    }

    @Override
    public @Nullable TabModelSelector getArchivedTabModelSelector() {
        return mArchivedTabModelSelector;
    }

    void destroy() {
        if (mIsDestroyed) return;
        mIsDestroyed = true;
        mCallbackController.destroy();
        ApplicationStatus.unregisterActivityStateListener(mActivityStateListener);
        ProfileManager.removeObserver(mProfileObserver);
        resetLoadedTabModelsState(/* clearArchivedSelector= */ true);
        mActivityAssignments.clear();
        mWindowIdToSelectors.clear();
        mSelectorsToWindowId.clear();
        mCustomTabsSelectors.clear();
        mObservers.clear();
    }

    private void maybeMarkAllModelStateInitialized() {
        // During initial startup (UNINITIALIZED), conservatively wait while archived tab state is
        // unknown (neither an initialized archived selector nor a teardown snapshot is present).
        // During a subsequent reload (PENDING_RELOAD), the archived selector may legitimately
        // remain null (e.g., idle teardown or archived tabs disabled), so only wait when a
        // non-null archived selector has not finished initializing.
        boolean waitingForArchived =
                mAllTabState == AllTabState.UNINITIALIZED
                        ? getArchivedCleanupGate() == ArchivedTabCleanupGate.UNKNOWN_ABORTED
                        : (mArchivedTabModelSelector != null
                                && !mArchivedTabModelSelector.isTabStateInitialized());
        if (!mTabStateInitialized
                || mAllTabState == AllTabState.INITIALIZED
                || waitingForArchived
                || !areAllWindowsLoaded()) {
            return;
        }

        mAllTabState = AllTabState.INITIALIZED;
        for (Observer observer : mObservers) {
            observer.onAllTabModelStateInitialized();
        }
    }

    private boolean hasPendingWindowRecreationOrReload() {
        return hasPendingWindowRecreationOrReload(/* profileFilter= */ null);
    }

    private void unmapOrphanedTabGroups(
            Profile profile, List<TabModelSelector> tabModelSelectorList) {
        for (TabModelSelector selector : tabModelSelectorList) {
            // This process is async and it's possible something was shut down during
            // the wait for all these tab models to init. In that case, just bail and
            // try again next restart. This clean up is optional.
            if (!mSelectorsToWindowId.containsKey(selector)) {
                return;
            }
        }
        TabGroupSyncService tabGroupSyncService = TabGroupSyncServiceFactory.getForProfile(profile);
        if (tabGroupSyncService == null) return;

        List<TabModel> tabModelList = new ArrayList<>();
        for (TabModelSelector selector : tabModelSelectorList) {
            tabModelList.add(selector.getModel(/* incognito= */ false));
        }
        TabGroupSyncUtils.unmapLocalIdsNotInTabModelList(tabGroupSyncService, tabModelList);
    }

    private void deleteOrphanedTabGroupData(List<TabModelSelector> tabModelSelectors) {
        Set<String> tabGroupIdTokenStrings = new HashSet<>();
        for (TabModelSelector selector : tabModelSelectors) {
            if (!mSelectorsToWindowId.containsKey(selector)) {
                return;
            }
            for (boolean isIncognito : List.of(false, true)) {
                TabModel tabModel = selector.getModel(isIncognito);
                for (TabGroupId tabGroupId : tabModel.getAllTabGroupIds()) {
                    tabGroupIdTokenStrings.add(tabGroupId.toString());
                }
            }
        }
        TabGroupVisualDataStore.deleteTabGroupDataExcluding(tabGroupIdTokenStrings);
    }

    private void onActivityStateChange(Activity activity, @ActivityState int newState) {
        if (newState != ActivityState.DESTROYED) return;

        boolean isNotifiedRecreating = mRecreatingActivities.remove(activity);
        TabModelSelector selector = mActivityAssignments.get(activity);
        if (selector == null) {
            if (activity.isFinishing()) {
                @WindowId int abandonedWindowId = findPendingRecreationWindowId(activity);
                if (abandonedWindowId != INVALID_WINDOW_ID) {
                    PendingRecreation pending =
                            assumeNonNull(cancelWindowRecreationTimer(abandonedWindowId));
                    onRecreatingWindowExpired(abandonedWindowId, pending.mProfile);
                    return;
                }
            }
            if (mPendingRecreationTimers.isEmpty()
                    && ApplicationStatus.isEveryActivityDestroyed()) {
                resetLoadedTabModelsState(/* clearArchivedSelector= */ true);
            }
            return;
        }

        boolean isRecreating =
                !activity.isFinishing()
                        && (activity.isChangingConfigurations()
                                || selector.isReparentingInProgress()
                                || isNotifiedRecreating);
        @WindowId
        int windowId =
                clearSelectorAndWindowIdAssignments(activity, /* keepHeadless= */ !isRecreating);
        if (isRecreating && windowId != INVALID_WINDOW_ID) {
            cancelWindowRecreationTimer(windowId);
            // Still valid after TabModelSelector#destroy(), which ChromeActivity runs first.
            Profile ownerProfile = selector.getProfile(/* offTheRecord= */ false);
            CallbackController timer = new CallbackController();
            mPendingRecreationTimers.put(
                    windowId,
                    new PendingRecreation(
                            timer,
                            ownerProfile,
                            ApplicationStatus.getTaskId(activity),
                            activity.getClass()));
            if (mAllTabState == AllTabState.INITIALIZED) {
                mAllTabState = AllTabState.PENDING_RELOAD;
            }
            PostTask.postDelayedTask(
                    TaskTraits.UI_DEFAULT,
                    timer.makeCancelable(
                            () -> {
                                mPendingRecreationTimers.remove(windowId);
                                onRecreatingWindowExpired(windowId, ownerProfile);
                            }),
                    RECREATION_GRACE_PERIOD_MS);
        } else if (!mActivityAssignments.isEmpty()) {
            onSelectorTabStateInitialized();
        } else if (mPendingRecreationTimers.isEmpty()) {
            // TODO(dtrainor): Move TabModelSelector#destroy() calls here.
            resetLoadedTabModelsState(
                    /* clearArchivedSelector= */ ApplicationStatus.isEveryActivityDestroyed());
        }
    }

    private @WindowId int findPendingRecreationWindowId(Activity activity) {
        if (mPendingRecreationTimers.isEmpty()) return INVALID_WINDOW_ID;
        int taskId = ApplicationStatus.getTaskId(activity);
        if (taskId == INVALID_TASK_ID) return INVALID_WINDOW_ID;
        Class<? extends Activity> activityClass = activity.getClass();
        for (Map.Entry<@WindowId Integer, PendingRecreation> entry :
                mPendingRecreationTimers.entrySet()) {
            PendingRecreation pending = entry.getValue();
            if (pending.mTaskId == taskId && pending.mActivityClass == activityClass) {
                return entry.getKey();
            }
        }
        return INVALID_WINDOW_ID;
    }

    private @Nullable PendingRecreation cancelWindowRecreationTimer(@WindowId int windowId) {
        PendingRecreation pending = mPendingRecreationTimers.remove(windowId);
        if (pending != null) {
            pending.mTimer.destroy();
        }
        return pending;
    }

    private void onRecreatingWindowExpired(
            @WindowId int expiredWindowId, @Nullable Profile ownerProfile) {
        if (mPendingRecreationTimers.isEmpty() && mActivityAssignments.isEmpty()) {
            resetLoadedTabModelsState(
                    /* clearArchivedSelector= */ ApplicationStatus.isEveryActivityDestroyed());
            return;
        }
        maybeReloadHeadless(expiredWindowId, ownerProfile);
        if (!mActivityAssignments.isEmpty()) {
            onSelectorTabStateInitialized();
        }
    }

    private void resetLoadedTabModelsState(boolean clearArchivedSelector) {
        destroyAllHeadlessSelectors();
        for (PendingRecreation pending : mPendingRecreationTimers.values()) {
            pending.mTimer.destroy();
        }
        mPendingRecreationTimers.clear();
        mRecreatingActivities.clear();
        mKeepAllTabModelsLoadedProfiles.clear();
        mPendingRestoreCompleteProfiles.clear();
        mPendingOrphanCleanupProfiles.clear();
        mHasDeletedOrphanedTabGroupData = false;
        mSkippedHeadlessReloadWindowIds.clear();
        mAllTabState = AllTabState.UNINITIALIZED;
        mTabStateInitialized = false;
        if (clearArchivedSelector) {
            mArchivedTabModelSelector = null;
            mArchivedTabIdSnapshot = null;
            for (Observer observer : mObservers) {
                observer.onAllWindowsDestroyed();
            }
        }
    }

    private void destroyAllHeadlessSelectors() {
        for (TabModelSelector selector : new ArrayList<>(mHeadlessAssignments.keySet())) {
            Destroyable shutdown = mHeadlessAssignments.remove(selector);
            @WindowId int windowId = getWindowIdForSelectorChecked(selector);
            if (windowId != INVALID_WINDOW_ID && mWindowIdToSelectors.get(windowId) == selector) {
                mWindowIdToSelectors.remove(windowId);
            }
            mSelectorsToWindowId.remove(selector);
            if (shutdown != null) {
                shutdown.destroy();
            }
        }
    }

    private @WindowId int clearSelectorAndWindowIdAssignments(
            Activity activity, boolean keepHeadless) {
        TabModelSelector selector = mActivityAssignments.remove(activity);
        if (selector == null) return INVALID_WINDOW_ID;
        mRecreatingActivities.remove(activity);
        @WindowId int windowId = getWindowIdForSelectorChecked(selector);
        if (windowId >= 0) {
            mWindowIdToSelectors.remove(windowId);
            mSelectorsToWindowId.remove(selector);
            if (keepHeadless) {
                maybeReloadHeadless(windowId, selector.getProfile(/* offTheRecord= */ false));
            }
        }
        return windowId;
    }

    // Shuts down headless selectors bound to a destroyed profile's services. Their windows stay
    // persisted, so they are skipped rather than treated as gone.
    private void shutdownHeadlessSelectorsOf(Profile profile) {
        for (TabModelSelector selector : new ArrayList<>(mHeadlessAssignments.keySet())) {
            if (!profile.equals(selector.getProfile(/* offTheRecord= */ false))) continue;
            @WindowId int windowId = getWindowIdForSelectorChecked(selector);
            if (shutdownIfHeadlessInternal(windowId)) markWindowSkippedForCleanup(windowId);
        }
    }

    private void markWindowSkippedForCleanup(@WindowId int windowId) {
        mSkippedHeadlessReloadWindowIds.add(windowId);
        if (mAllTabState == AllTabState.INITIALIZED) {
            mAllTabState = AllTabState.PENDING_RELOAD;
        }
    }

    private void pruneShutdownProfiles() {
        mKeepAllTabModelsLoadedProfiles.removeIf(Profile::shutdownStarted);
        mPendingRestoreCompleteProfiles.removeIf(Profile::shutdownStarted);
        mPendingOrphanCleanupProfiles.removeIf(Profile::shutdownStarted);
    }

    private boolean areAllWindowsLoaded() {
        return !mSelectorsToWindowId.isEmpty()
                && mSkippedHeadlessReloadWindowIds.isEmpty()
                && !hasPendingWindowRecreationOrReload();
    }

    // Reloads a closed window headlessly under its owner in keep-loaded mode. Never falls back to
    // another profile, since HeadlessTabModelOrchestrator binds tab group sync and tab storage to
    // the profile it is given; records the window as skipped instead when its owner is unknown or
    // shutting down, or once every keep-loaded profile has shut down after tab state initialized.
    private void maybeReloadHeadless(@WindowId int windowId, @Nullable Profile ownerProfile) {
        if (mActivityAssignments.isEmpty() && mPendingRecreationTimers.isEmpty()) return;
        pruneShutdownProfiles();
        if (mKeepAllTabModelsLoadedProfiles.isEmpty()) {
            if (mTabStateInitialized) {
                markWindowSkippedForCleanup(windowId);
            }
            return;
        }
        if (ownerProfile == null || ownerProfile.shutdownStarted()) {
            markWindowSkippedForCleanup(windowId);
        } else {
            requestSelectorWithoutActivity(windowId, ownerProfile);
        }
    }

    private @Nullable TabModel findBroadcastableRegularModel(Profile profile) {
        for (TabModelSelector selector : mSelectorsToWindowId.keySet()) {
            if (!profile.equals(selector.getProfile(/* offTheRecord= */ false))) continue;
            TabModel model = selector.getModel(/* incognito= */ false);
            if (!(model instanceof EmptyTabModel)) {
                return model;
            }
        }
        return null;
    }

    private boolean hasPendingWindowRecreationOrReload(@Nullable Profile profileFilter) {
        for (PendingRecreation pending : mPendingRecreationTimers.values()) {
            if (profileFilter == null
                    || pending.mProfile == null
                    || profileFilter.equals(pending.mProfile)) {
                return true;
            }
        }
        for (TabModelSelector selector : mSelectorsToWindowId.keySet()) {
            if (selector.isTabStateInitialized()) continue;
            if (profileFilter == null) return true;
            Profile selectorProfile = selector.getProfile(/* offTheRecord= */ false);
            if (selectorProfile == null || profileFilter.equals(selectorProfile)) {
                return true;
            }
        }
        return false;
    }

    @Nullable Tab getAsyncTabById(@TabId int tabId) {
        AsyncTabParams asyncTabParams = mAsyncTabParamsManager.getAsyncTabParams().get(tabId);
        return asyncTabParams != null ? asyncTabParams.getTabToReparent() : null;
    }

    private @Nullable Tab getTabByIdInternal(@TabId int tabId) {
        for (TabModelSelector selector : getAllTabModelSelectors()) {
            @Nullable final Tab tab = getTabFromTabModelSelector(selector, tabId);
            if (tab != null) return tab;
        }

        for (TabModelSelector selector : getCustomTabsTabModelSelectors()) {
            @Nullable final Tab tab = getTabFromTabModelSelector(selector, tabId);
            if (tab != null) return tab;
        }

        return getTabFromOtherSource(tabId);
    }

    private @Nullable Tab getTabFromTabModelSelector(
            @Nullable TabModelSelector selector, @TabId int tabId) {
        if (selector == null) return null;
        return selector.getTabById(tabId);
    }

    private @Nullable Tab getTabFromOtherSource(@TabId int tabId) {
        Tab asyncTab = getAsyncTabById(tabId);
        if (asyncTab != null) return asyncTab;
        return getTabFromTabModelSelector(mArchivedTabModelSelector, tabId);
    }

    private @WindowId int getWindowIdForSelectorChecked(@Nullable TabModelSelector selector) {
        if (selector == null) return TabWindowManager.INVALID_WINDOW_ID;
        @WindowId Integer windowId = mSelectorsToWindowId.get(selector);
        return windowId == null || windowId == -1 ? TabWindowManager.INVALID_WINDOW_ID : windowId;
    }
}
