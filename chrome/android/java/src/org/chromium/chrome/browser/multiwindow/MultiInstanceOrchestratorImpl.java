// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.chrome.browser.multiwindow.MultiInstanceManager.INVALID_WINDOW_ID;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;

import androidx.annotation.StringRes;

import org.chromium.base.ActivityState;
import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tab_activity_glue.ReparentingTabsTask;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.init.ActivityProfileProvider;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiWindowMetricsUtils.MoveToWindowResult;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabUtils;
import org.chromium.chrome.browser.tabmodel.AsyncTabCreationParams;
import org.chromium.chrome.browser.tabmodel.HeadlessTabModelSelectorImpl;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.Supplier;

/** Implements {@link MultiInstanceOrchestrator} as a singleton. */
@NullMarked
/* package */ final class MultiInstanceOrchestratorImpl implements MultiInstanceOrchestrator {
    private static @Nullable MultiInstanceOrchestratorImpl sInstance;
    private static @Nullable TabReparentingDelegate sTabReparentingDelegateForTesting;

    private final TabReparentingDelegate mTabReparentingDelegate;
    private final Map<Activity, MultiInstanceManager> mActivityMultiInstanceManagerAssignments =
            new HashMap<>();
    // IDs of tasks whose last ChromeTabbedActivity finished in this process. Such tasks can linger
    // in Recents after their activity is destroyed.
    private final Set<Integer> mClosedTabbedTaskIds = new HashSet<>();
    private int mInitializedTabbedActivityCount;

    /** Returns the singleton instance for {@link MultiInstanceOrchestrator}. */
    public static MultiInstanceOrchestrator getInstance() {
        if (sInstance == null) {
            TabReparentingDelegate tabReparentingDelegate =
                    sTabReparentingDelegateForTesting != null
                            ? sTabReparentingDelegateForTesting
                            : new TabReparentingDelegate();
            sInstance = new MultiInstanceOrchestratorImpl(tabReparentingDelegate);
            ResettersForTesting.register(() -> sInstance = null);
        }
        return sInstance;
    }

    /**
     * Returns the singleton instance if it has been created, without creating it. Lets callers that
     * run without the orchestrator (e.g. in tests) skip orchestrator bookkeeping.
     */
    /* package */ static @Nullable MultiInstanceOrchestratorImpl getInstanceIfCreated() {
        return sInstance;
    }

    private MultiInstanceOrchestratorImpl(TabReparentingDelegate tabReparentingDelegate) {
        mTabReparentingDelegate = tabReparentingDelegate;
        ApplicationStatus.registerStateListenerForAllActivities(this::onActivityStateChange);

        TabWindowManagerSingleton.getInstance().addObserver(createTabWindowManagerObserver());
    }

    private TabWindowManager.Observer createTabWindowManagerObserver() {
        return new TabWindowManager.Observer() {
            @Override
            public void onTabModelSelectorAdded(TabModelSelector selector) {
                int windowId =
                        TabWindowManagerSingleton.getInstance().getWindowIdForSelector(selector);
                if (windowId == INVALID_WINDOW_ID
                        || !(selector instanceof HeadlessTabModelSelectorImpl headlessSelector)) {
                    return;
                }

                Profile profile =
                        assertNonNull(headlessSelector.getProfile(/* offTheRecord= */ false));
                MultiInstanceHeadlessTabModelObserver observer =
                        new MultiInstanceHeadlessTabModelObserver(
                                headlessSelector,
                                windowId,
                                ProfileTokenProvider.fromProfile(profile));

                // Clean up the observer if the selector is destroyed.
                selector.addObserver(
                        new TabModelSelectorObserver() {
                            @Override
                            public void onDestroyed() {
                                selector.removeObserver(this);
                                observer.destroy();
                            }
                        });
            }
        };
    }

    @Override
    public void onInitialize(Activity activity, MultiInstanceManager multiInstanceManager) {
        ThreadUtils.assertOnUiThread();
        assert !mActivityMultiInstanceManagerAssignments.containsKey(activity)
                : "A MultiInstanceManager for this Activity already exists.";
        mActivityMultiInstanceManagerAssignments.put(activity, multiInstanceManager);
        if (activity instanceof ChromeTabbedActivity tabbedActivity) {
            mInitializedTabbedActivityCount++;
            if (mInitializedTabbedActivityCount == 1) {
                TabbedStartupCoordinator.processStartupWindow(tabbedActivity);
            }
        }
    }

    @Override
    public void onForegroundBrowserProcessInitialized() {
        // If a ChromeTabbedActivity has already initialized, cold startup window state has already
        // been evaluated.
        if (mInitializedTabbedActivityCount > 0) {
            return;
        }
        TabbedStartupCoordinator.onForegroundBrowserProcessInitialized();
    }

    @Override
    public boolean mayHaveUnloadedIncognitoTabs() {
        ThreadUtils.assertOnUiThread();
        // Share one Recents snapshot to avoid a duplicate ActivityManager IPC sweep.
        Set<Integer> recentTabbedTaskIds =
                MultiWindowUtils.getRecentTabbedTaskIds(ContextUtils.getApplicationContext());
        // Stop tracking closed tasks that have left Recents.
        mClosedTabbedTaskIds.retainAll(recentTabbedTaskIds);
        return MultiWindowUtils.mayHaveUnloadedIncognitoTabs(
                recentTabbedTaskIds, mClosedTabbedTaskIds);
    }

    @Override
    public boolean createNewWindow(
            Activity sourceActivity,
            @Nullable Profile profile,
            @Nullable Bundle additionalIntentExtras,
            @Nullable Bundle startActivityOptions,
            @NewWindowAppSource int source) {
        boolean isIncognito = false;
        if (profile != null && profile.isOffTheRecord()) {
            // Non-primary OTR profiles (e.g. Ephemeral CCT) do not support opening their own
            // windows.
            assert profile.isPrimaryOtrProfile();
            isIncognito = true;
        }

        Intent intent = MultiWindowUtils.createNewWindowIntent(sourceActivity, isIncognito, source);
        if (intent == null) return false;

        if (additionalIntentExtras != null) {
            intent.putExtras(additionalIntentExtras);
        }
        if (profile != null
                && MultiWindowUtils.isMultiInstanceApi31Enabled()
                && ChromeFeatureList.sAndroidMultiprofile.isEnabled()) {
            Profile originalProfile = isIncognito ? profile.getOriginalProfile() : profile;
            ProfileTokenUtils.addProfileToIntent(originalProfile, intent);
        }

        MultiInstanceManager.onMultiInstanceModeStarted();
        try {
            sourceActivity.startActivity(intent, startActivityOptions);
            return true;
        } catch (RuntimeException e) {
            return false;
        }
    }

    @Override
    public boolean focusExistingWindowOrCreateNewForProfile(
            Activity sourceActivity, Profile profile, @NewWindowAppSource int source) {
        ThreadUtils.assertOnUiThread();
        assert !profile.isOffTheRecord() : "profile must be a regular profile.";

        boolean targetIncognitoWindow =
                IncognitoUtils.shouldOpenIncognitoAsWindow()
                        && IncognitoUtils.isIncognitoModeForced(profile);

        if (MultiWindowUtils.isMultiInstanceApi31Enabled()
                && ChromeFeatureList.sAndroidMultiprofile.isEnabled()) {
            ChromeTabbedActivity existingWindow =
                    findMostRecentlyAccessedWindowForProfile(profile, targetIncognitoWindow);
            if (existingWindow != null) {
                int targetTaskId = existingWindow.getTaskId();
                if (existingWindow != sourceActivity
                        && targetTaskId != sourceActivity.getTaskId()) {
                    ApiCompatibilityUtils.moveTaskToFront(sourceActivity, targetTaskId, 0);
                }
                return true;
            }
        }

        Profile targetProfile =
                targetIncognitoWindow ? profile.getOrCreatePrimaryOtrProfile() : profile;
        return createNewWindow(
                sourceActivity,
                targetProfile,
                /* additionalIntentExtras= */ null,
                /* startActivityOptions= */ null,
                source);
    }

    private static @Nullable ChromeTabbedActivity findMostRecentlyAccessedWindowForProfile(
            Profile regularProfile, boolean targetIncognitoWindow) {
        ChromeTabbedActivity bestMatch = null;
        long bestLastAccessedTime = -1;
        // TODO(crbug.com/581783608): Also match background tasks whose Activity was destroyed by
        // Android once each window's profile is persisted in ChromeMultiInstancePersistentStore.
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (!(activity instanceof ChromeTabbedActivity tabbedActivity)) continue;
            if (tabbedActivity.isActivityFinishingOrDestroyed()) continue;
            if (tabbedActivity.getTaskId() == MultiInstanceManager.INVALID_TASK_ID) continue;
            @SupportedProfileType
            int supportedProfileType = tabbedActivity.getSupportedProfileType();
            if (supportedProfileType == SupportedProfileType.UNSET) continue;
            if (supportedProfileType != SupportedProfileType.MIXED
                    && tabbedActivity.isIncognitoWindow() != targetIncognitoWindow) {
                continue;
            }
            if (!matchesOriginalProfile(tabbedActivity, regularProfile)) continue;

            int windowId = tabbedActivity.getWindowId();
            long lastAccessedTime =
                    windowId != INVALID_WINDOW_ID
                            ? ChromeMultiInstancePersistentStore.readLastAccessedTime(windowId)
                            : 0;
            if (bestMatch == null || lastAccessedTime > bestLastAccessedTime) {
                bestMatch = tabbedActivity;
                bestLastAccessedTime = lastAccessedTime;
            }
        }
        return bestMatch;
    }

    private static boolean matchesOriginalProfile(
            ChromeTabbedActivity tabbedActivity, Profile regularProfile) {
        OneshotSupplier<ProfileProvider> profileProviderSupplier =
                tabbedActivity.getProfileProviderSupplier();
        ProfileProvider profileProvider = profileProviderSupplier.get();
        if (profileProvider != null) {
            return regularProfile.equals(profileProvider.getOriginalProfile());
        }
        if (profileProviderSupplier instanceof ActivityProfileProvider activityProfileProvider) {
            return regularProfile
                    .getBaseName()
                    .equals(activityProfileProvider.getProfileToken().getRelativePath());
        }
        return false;
    }

    @Override
    public boolean createNewWindowFromWebContents(
            Activity sourceActivity,
            Profile profile,
            WebContents webContents,
            @Nullable Bundle additionalIntentExtras,
            @Nullable Bundle startActivityOptions,
            @NewWindowAppSource int source) {
        if (!MultiWindowUtils.isMultiInstanceApi31Enabled()) {
            webContents.destroy();
            return false;
        }

        if (!MultiWindowUtils.isWithinInstanceLimit(
                MultiWindowUtils.getAllAppTaskIds(sourceActivity))) {
            var multiInstanceManager = getMultiInstanceManager(sourceActivity);
            if (multiInstanceManager != null) {
                multiInstanceManager.showInstanceCreationLimitMessage();
            }
            webContents.destroy();
            return false;
        }

        return mTabReparentingDelegate.createNewWindowFromWebContents(
                sourceActivity,
                profile,
                webContents,
                additionalIntentExtras,
                startActivityOptions,
                source);
    }

    @Override
    public void moveTabsToNewWindow(
            @Nullable Activity sourceActivity,
            List<Tab> tabs,
            @Nullable Runnable finalizeCallback,
            @NewWindowAppSource int source) {
        if (!MultiWindowUtils.isMultiInstanceApi31Enabled()) return;
        if (tabs.isEmpty()) return;
        if (sourceActivity == null) return;

        if (!MultiWindowUtils.isWithinInstanceLimit(
                MultiWindowUtils.getAllAppTaskIds(sourceActivity))) {
            MultiWindowMetricsUtils.recordMoveTabsToWindowResult(
                    tabs.size(), MoveToWindowResult.MAX_INSTANCES_EXCEEDED);
            var multiInstanceManager = getMultiInstanceManager(sourceActivity);
            if (multiInstanceManager != null) {
                multiInstanceManager.showInstanceCreationLimitMessage();
            }
            return;
        }

        boolean openAdjacently = shouldMoveTabsInAdjacentWindow(sourceActivity, tabs.size());
        mTabReparentingDelegate.reparentTabsToNewWindow(
                tabs,
                INVALID_WINDOW_ID,
                openAdjacently,
                finalizeCallback,
                source,
                /* destGroupTabId= */ Tab.INVALID_TAB_ID);
        MultiWindowMetricsUtils.recordMoveTabsToWindowResult(
                tabs.size(), MoveToWindowResult.NEW_WINDOW);
    }

    @Override
    public void moveTabsToWindowByIdChecked(
            int destWindowId,
            List<Tab> tabs,
            int destTabIndex,
            @TabId int destGroupTabId,
            boolean bringToFront) {
        if (!MultiWindowUtils.isMultiInstanceApi31Enabled()) return;
        if (tabs.isEmpty()) return;
        assert destTabIndex == TabList.INVALID_TAB_INDEX || destGroupTabId == Tab.INVALID_TAB_ID
                : "Only one of destTabIndex or destGroupTabId should be specified.";
        assert ChromeMultiInstancePersistentStore.hasInstance(destWindowId)
                : "Invalid destination window id.";

        // Validate tabs that are being moved to a tab group in the destination window.
        if (BuildConfig.ENABLE_ASSERTS && destGroupTabId != Tab.INVALID_TAB_ID) {
            for (Tab tab : tabs) {
                assert tab.getTabGroupId() == null : "Tab should not be part of a group.";
            }
        }

        Activity destActivity = MultiWindowUtils.getActivityById(destWindowId);
        // Reparent tabs to the activity associated with the specified instance if it is alive. If
        // the instance does not have a live activity, restore it in a new activity to reparent the
        // tabs into.
        if (destActivity instanceof ChromeTabbedActivity tabbedActivity
                && !tabbedActivity.isActivityFinishingOrDestroyed()) {
            mTabReparentingDelegate.reparentTabsToExistingWindow(
                    tabbedActivity, tabs, destTabIndex, destGroupTabId, bringToFront);
            MultiWindowMetricsUtils.recordMoveTabsToWindowResult(
                    tabs.size(), MoveToWindowResult.EXISTING_ACTIVE_WINDOW);
        } else if (destActivity == null || !destActivity.isFinishing()) {
            Activity sourceActivity = TabUtils.getActivity(tabs.get(0));
            boolean openAdjacently =
                    sourceActivity != null
                            && shouldMoveTabsInAdjacentWindow(sourceActivity, tabs.size());
            mTabReparentingDelegate.reparentTabsToNewWindow(
                    tabs,
                    destWindowId,
                    openAdjacently,
                    /* finalizeCallback= */ null,
                    NewWindowAppSource.TAB_REPARENTING_TO_INSTANCE_WITH_NO_ACTIVITY,
                    destGroupTabId);
            MultiWindowMetricsUtils.recordMoveTabsToWindowResult(
                    tabs.size(), MoveToWindowResult.EXISTING_INACTIVE_WINDOW);
        } else {
            MultiWindowMetricsUtils.recordMoveTabsToWindowResult(
                    tabs.size(), MoveToWindowResult.DESTINATION_UNAVAILABLE);
        }
    }

    @Override
    public void moveTabsToOtherWindow(List<Tab> tabs, @NewWindowAppSource int source) {
        if (tabs.isEmpty()) return;
        if (!MultiWindowUtils.isMultiInstanceApi31Enabled()) {
            moveTabsToOtherWindowPreApi31(tabs);
            return;
        }

        @PersistedInstanceType int instanceType = PersistedInstanceType.ACTIVE;
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            instanceType |=
                    (tabs.get(0).isIncognitoBranded()
                            ? PersistedInstanceType.OFF_THE_RECORD
                            : PersistedInstanceType.REGULAR);
        }
        // TODO(crbug.com/573931711): Share pre-fetched appTaskIds with moveTabsToNewWindow().
        int instanceCount = MultiWindowUtils.getInstanceCount(instanceType);

        Activity sourceActivity = TabUtils.getActivity(tabs.get(0));
        MultiInstanceManager multiInstanceManager = getMultiInstanceManager(sourceActivity);
        if (instanceCount <= 1) {
            moveTabsToNewWindow(sourceActivity, tabs, /* finalizeCallback= */ null, source);

            // Close the source instance window, if needed.
            if (multiInstanceManager != null) {
                multiInstanceManager.closeChromeWindowIfEmpty(
                        multiInstanceManager.getCurrentInstanceId());
            }
            return;
        }

        if (multiInstanceManager != null) {
            ((MultiInstanceManagerApi31) multiInstanceManager)
                    .showTargetSelectorDialog(
                            (instanceInfo) -> {
                                if (instanceInfo == null) {
                                    MultiWindowMetricsUtils.recordMoveTabsToWindowResult(
                                            tabs.size(),
                                            MoveToWindowResult.TARGET_SELECTOR_CANCELED);
                                    return;
                                }
                                moveTabsToWindowByIdChecked(
                                        instanceInfo.instanceId,
                                        tabs,
                                        /* destTabIndex= */ TabList.INVALID_TAB_INDEX,
                                        /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                                        /* bringToFront= */ true);
                                // Close the source instance window, if needed.
                                multiInstanceManager.closeChromeWindowIfEmpty(
                                        multiInstanceManager.getCurrentInstanceId());
                            },
                            instanceType,
                            R.string.menu_move_tab_to_other_window);
        }
    }

    @Override
    public void moveTabGroupToNewWindow(
            TabGroupMetadata tabGroupMetadata, @NewWindowAppSource int source) {
        if (!MultiWindowUtils.isMultiInstanceApi31Enabled()) return;

        Activity sourceActivity = MultiWindowUtils.getActivityById(tabGroupMetadata.sourceWindowId);
        if (sourceActivity == null) return;

        if (!MultiWindowUtils.isWithinInstanceLimit(
                MultiWindowUtils.getAllAppTaskIds(sourceActivity))) {
            MultiWindowMetricsUtils.recordMoveTabGroupToWindowResult(
                    MoveToWindowResult.MAX_INSTANCES_EXCEEDED);
            MultiInstanceManager multiInstanceManager = getMultiInstanceManager(sourceActivity);
            if (multiInstanceManager != null) {
                multiInstanceManager.showInstanceCreationLimitMessage();
            }
        } else {
            boolean openAdjacently =
                    shouldMoveTabsInAdjacentWindow(
                            sourceActivity, tabGroupMetadata.tabIdsToUrls.size());
            mTabReparentingDelegate.reparentTabGroupToNewWindow(
                    tabGroupMetadata, INVALID_WINDOW_ID, openAdjacently, source);
            MultiWindowMetricsUtils.recordMoveTabGroupToWindowResult(MoveToWindowResult.NEW_WINDOW);
        }
    }

    @Override
    public void moveTabGroupToWindowByIdChecked(
            int destWindowId,
            TabGroupMetadata tabGroupMetadata,
            int destTabIndex,
            boolean bringToFront) {
        if (!MultiWindowUtils.isMultiInstanceApi31Enabled()) return;

        Activity sourceActivity = MultiWindowUtils.getActivityById(tabGroupMetadata.sourceWindowId);
        Activity destActivity = MultiWindowUtils.getActivityById(destWindowId);
        if (destActivity instanceof ChromeTabbedActivity tabbedActivity
                && !tabbedActivity.isActivityFinishingOrDestroyed()) {
            mTabReparentingDelegate.reparentTabGroupToExistingWindow(
                    tabbedActivity, tabGroupMetadata, destTabIndex, bringToFront);
            MultiWindowMetricsUtils.recordMoveTabGroupToWindowResult(
                    MoveToWindowResult.EXISTING_ACTIVE_WINDOW);
        } else {
            boolean openAdjacently =
                    sourceActivity != null
                            && shouldMoveTabsInAdjacentWindow(
                                    sourceActivity, tabGroupMetadata.tabIdsToUrls.size());
            mTabReparentingDelegate.reparentTabGroupToNewWindow(
                    tabGroupMetadata,
                    destWindowId,
                    openAdjacently,
                    NewWindowAppSource.TAB_REPARENTING_TO_INSTANCE_WITH_NO_ACTIVITY);
            MultiWindowMetricsUtils.recordMoveTabGroupToWindowResult(
                    MoveToWindowResult.EXISTING_INACTIVE_WINDOW);
        }
    }

    @Override
    public void moveTabGroupToOtherWindow(
            TabGroupMetadata tabGroupMetadata, @NewWindowAppSource int source) {
        if (!MultiWindowUtils.isMultiInstanceApi31Enabled()) return;

        // Check the number of instances that the tab group is able to move into.
        @PersistedInstanceType int instanceType = PersistedInstanceType.ACTIVE;
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            instanceType |=
                    (tabGroupMetadata.isIncognito
                            ? PersistedInstanceType.OFF_THE_RECORD
                            : PersistedInstanceType.REGULAR);
        }
        // TODO(crbug.com/573931711): Share pre-fetched appTaskIds with moveTabGroupToNewWindow().
        int instanceCount = MultiWindowUtils.getInstanceCount(instanceType);

        if (instanceCount <= 1) {
            moveTabGroupToNewWindow(tabGroupMetadata, source);
            return;
        }

        Activity sourceActivity = MultiWindowUtils.getActivityById(tabGroupMetadata.sourceWindowId);
        MultiInstanceManagerApi31 multiInstanceManager =
                (MultiInstanceManagerApi31) getMultiInstanceManager(sourceActivity);
        if (multiInstanceManager != null) {
            multiInstanceManager.showTargetSelectorDialog(
                    (instanceInfo) -> {
                        if (instanceInfo == null) {
                            MultiWindowMetricsUtils.recordMoveTabGroupToWindowResult(
                                    MoveToWindowResult.TARGET_SELECTOR_CANCELED);
                            return;
                        }
                        moveTabGroupToWindowByIdChecked(
                                instanceInfo.instanceId,
                                tabGroupMetadata,
                                TabList.INVALID_TAB_INDEX,
                                /* bringToFront= */ true);

                        // Close the source instance window, if needed.
                        multiInstanceManager.closeChromeWindowIfEmpty(
                                tabGroupMetadata.sourceWindowId);
                    },
                    instanceType,
                    R.string.menu_move_group_to_other_window);
        }
    }

    /**
     * Opens a URL in a new or existing window.
     *
     * <p>On Android S+ where multi-instance management is supported, the window in which the URL
     * will be opened will depend on the following criteria, checked in order of priority:
     *
     * <ul>
     *   <li>If there is no other window of a matching profile type, or if {@code preferNew} is
     *       true, a brand-new window will be attempted to be created. An instance creation limit
     *       warning message will be shown on a compatible source activity if instance limit is
     *       reached, and the URL will not be opened.
     *   <li>The target selector dialog will be presented to the user on a compatible source
     *       activity to pick a target window to open the URL in. If the source activity is not
     *       available or compatible for dialog display, or if there is exactly one window of the
     *       target profile type, or if the target window is incognito, the URL will be opened in
     *       the most recently accessed window of the target profile type.
     * </ul>
     *
     * @param sourceActivity The activity initiating the url launch request.
     * @param loadUrlParams The {@link LoadUrlParams} describing the url to open.
     * @param parentTabId The ID of the parent tab, or {@link Tab#INVALID_TAB_ID}.
     * @param preferNew Whether we should prioritize launching the tab in a new window.
     * @param isIncognito Whether the target window should be an incognito window when supported.
     * @return {@code true} if the url launch request was successful, {@code false} otherwise.
     */
    @Override
    public boolean openUrlInOtherWindow(
            Activity sourceActivity,
            LoadUrlParams loadUrlParams,
            int parentTabId,
            boolean preferNew,
            boolean isIncognito) {
        return openUrlsInOtherWindow(
                sourceActivity,
                loadUrlParams,
                /* additionalUrls= */ null,
                parentTabId,
                preferNew,
                isIncognito,
                /* openInTabGroup= */ false);
    }

    @Override
    public boolean openUrlsInOtherWindow(
            Activity sourceActivity,
            LoadUrlParams loadUrlParams,
            @Nullable List<String> additionalUrls,
            int parentTabId,
            boolean preferNew,
            boolean isIncognito,
            boolean openInTabGroup) {
        var targetActivityClass =
                MultiWindowUtils.getInstance().getOpenInOtherWindowActivity(sourceActivity);
        if (targetActivityClass == null) {
            loadUrlParams.destroyAdditionalNavigationParams();
            return false;
        }

        // Defer calling getBasicUrlLaunchIntent() until the launch is ready to proceed, because
        // IntentHandler.createAsyncNewTabIntent() registers loadUrlParams (including its native
        // AdditionalNavigationParams) in AsyncTabParamsManagerSingleton, which would leak if
        // instance limits are exceeded or the target selector dialog is dismissed.
        Supplier<Intent> createIntent =
                () -> {
                    Intent intent =
                            getBasicUrlLaunchIntent(
                                    sourceActivity,
                                    loadUrlParams,
                                    parentTabId,
                                    isIncognito,
                                    targetActivityClass);
                    if (additionalUrls != null && !additionalUrls.isEmpty()) {
                        intent.putExtra(
                                BrowserIntentUtils.EXTRA_ADDITIONAL_URLS,
                                new ArrayList<>(additionalUrls));
                        if (openInTabGroup) {
                            intent.putExtra(
                                    BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP,
                                    true);
                        }
                    }
                    return intent;
                };

        if (!MultiWindowUtils.isMultiInstanceApi31Enabled()) {
            Intent intent = createIntent.get();
            addOpenUrlInNewWindowIntentExtras(
                    sourceActivity, intent, /* isIncognitoWindow= */ false);
            MultiInstanceManager.onMultiInstanceModeStarted();
            sourceActivity.startActivity(intent);
            return true;
        }

        @PersistedInstanceType int targetInstanceType = PersistedInstanceType.ACTIVE;
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            targetInstanceType |=
                    (isIncognito
                            ? PersistedInstanceType.OFF_THE_RECORD
                            : PersistedInstanceType.REGULAR);
        }
        Set<Integer> appTaskIds = MultiWindowUtils.getAllAppTaskIds(sourceActivity);
        int instanceCount = MultiWindowUtils.getInstanceCount(targetInstanceType, appTaskIds);
        boolean isTargetIncognitoWindow =
                IncognitoUtils.shouldOpenIncognitoAsWindow()
                        && ((targetInstanceType & PersistedInstanceType.OFF_THE_RECORD) != 0);

        if (sourceActivity instanceof ChromeTabbedActivity cta) {
            // Exclude the current activity from instance count if it is of the same instance type
            // as the target window, because we will not open the URL in this window even though it
            // is eligible.
            if ((cta.isIncognitoWindow() && isTargetIncognitoWindow)
                    || (!cta.isIncognitoWindow() && !isTargetIncognitoWindow)) {
                instanceCount -= 1;
            }
        }

        var multiInstanceManager =
                (MultiInstanceManagerApi31) getMultiInstanceManager(sourceActivity);
        if (instanceCount == 0 || preferNew) {
            if (!MultiWindowUtils.isWithinInstanceLimit(appTaskIds)) {
                if (multiInstanceManager != null) {
                    multiInstanceManager.showInstanceCreationLimitMessage();
                }
                loadUrlParams.destroyAdditionalNavigationParams();
                return false;
            }
            openUrlInOtherWindowApi31(
                    sourceActivity,
                    createIntent.get(),
                    /* windowId= */ INVALID_WINDOW_ID,
                    isTargetIncognitoWindow);
            return true;
        }

        // Open implicitly in the last accessed window in relevant scenarios as described above.
        if (isTargetIncognitoWindow || instanceCount == 1 || multiInstanceManager == null) {
            int currentInstanceId =
                    sourceActivity instanceof ChromeTabbedActivity cta
                            ? cta.getWindowId()
                            : INVALID_WINDOW_ID;
            int lastAccessedWindowId =
                    MultiWindowUtils.getLastAccessedWindowIdExcludingSelf(
                            currentInstanceId, targetInstanceType);
            assert lastAccessedWindowId != INVALID_WINDOW_ID
                    : "Last accessed window id for the target instance type should be valid.";
            openUrlInOtherWindowApi31(
                    sourceActivity,
                    createIntent.get(),
                    lastAccessedWindowId,
                    isTargetIncognitoWindow);
            return true;
        }

        @StringRes int title = R.string.contextmenu_open_in_other_window;
        multiInstanceManager.showTargetSelectorDialog(
                (instanceInfo) -> {
                    if (instanceInfo == null) {
                        loadUrlParams.destroyAdditionalNavigationParams();
                        return;
                    }
                    openUrlInOtherWindowApi31(
                            sourceActivity,
                            createIntent.get(),
                            instanceInfo.instanceId,
                            /* isIncognitoWindow= */ false);
                },
                targetInstanceType,
                title);
        return true;
    }

    private void moveTabsToOtherWindowPreApi31(List<Tab> tabs) {
        if (tabs.isEmpty()) return;
        Activity sourceActivity = TabUtils.getActivity(tabs.get(0));
        if (sourceActivity == null) return;

        Class<? extends Activity> targetActivity =
                MultiWindowUtils.getInstance().getOpenInOtherWindowActivity(sourceActivity);
        if (targetActivity == null) return;

        Intent intent = new Intent(sourceActivity, targetActivity);
        MultiWindowUtils.setOpenInOtherWindowIntentExtras(intent, sourceActivity, targetActivity);

        MultiInstanceManager.onMultiInstanceModeStarted();
        ReparentingTabsTask.from(tabs)
                .begin(
                        sourceActivity,
                        intent,
                        /* startActivityOptions= */ null,
                        /* finalizeCallback= */ null);
        MultiWindowMetricsUtils.recordMoveTabsToWindowResult(
                tabs.size(), MoveToWindowResult.PRE_API_31);
    }

    private static void openUrlInOtherWindowApi31(
            Activity sourceActivity, Intent intent, int windowId, boolean isIncognitoWindow) {
        boolean preferNew = windowId == INVALID_WINDOW_ID;
        // Launch the url in an existing window if a valid window id is specified.
        if (!preferNew) {
            Activity destActivity = MultiWindowUtils.getActivityById(windowId);
            if (destActivity != null) {
                assert destActivity instanceof ChromeTabbedActivity;
                ((ChromeTabbedActivity) destActivity).onNewIntent(intent);
                ApiCompatibilityUtils.moveTaskToFront(sourceActivity, destActivity.getTaskId(), 0);
                return;
            }
            // Kill the task for the specified window id if it is alive with its activity destroyed,
            // so that we can subsequently start a new activity in a new task for this window. This
            // adequately handles the scenario without leaving orphaned tasks.
            Set<Integer> activeTaskIds = MultiWindowUtils.getAllAppTaskIds(sourceActivity);
            int persistedTaskId = ChromeMultiInstancePersistentStore.readTaskId(windowId);
            if (activeTaskIds.contains(persistedTaskId)) {
                var appTask = AndroidTaskUtils.getAppTaskFromId(sourceActivity, persistedTaskId);
                if (appTask != null) {
                    appTask.finishAndRemoveTask();
                }
            }
        }

        addOpenUrlInNewWindowIntentExtras(sourceActivity, intent, isIncognitoWindow);
        if (preferNew) intent.putExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, true);
        else intent.putExtra(BrowserIntentUtils.EXTRA_WINDOW_ID, windowId);
        MultiInstanceManager.onMultiInstanceModeStarted();
        sourceActivity.startActivity(intent);
    }

    private static Intent getBasicUrlLaunchIntent(
            Activity sourceActivity,
            LoadUrlParams loadUrlParams,
            int parentTabId,
            boolean isIncognito,
            Class<? extends Activity> targetActivity) {
        Intent intent =
                IntentHandler.createAsyncNewTabIntent(
                        new AsyncTabCreationParams(loadUrlParams),
                        parentTabId,
                        TabLaunchType.FROM_CHROME_UI,
                        isIncognito);

        MultiWindowUtils.setOpenInOtherWindowIntentExtras(intent, sourceActivity, targetActivity);
        IntentUtils.addTrustedIntentExtras(intent);
        return intent;
    }

    private static void addOpenUrlInNewWindowIntentExtras(
            Activity sourceActivity, Intent intent, boolean isIncognitoWindow) {
        if (!MultiWindowUtils.shouldOpenInAdjacentWindow(sourceActivity, isIncognitoWindow)) {
            intent.setFlags(intent.getFlags() & ~Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT);
        }
        intent.putExtra(IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE, NewWindowAppSource.URL_LAUNCH);

        if (MultiWindowUtils.isMultiInstanceApi31Enabled()) {
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
            intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, isIncognitoWindow);
        }
    }

    /**
     * Helps determine whether FLAG_ACTIVITY_LAUNCH_ADJACENT needs to be set in the intent to create
     * a new window when tabs are moved.
     */
    private static boolean shouldMoveTabsInAdjacentWindow(
            Activity sourceActivity, int moveTabCount) {
        if (sourceActivity.isInMultiWindowMode()) return true;
        boolean isSourceIncognito = false;
        if (sourceActivity instanceof ChromeTabbedActivity tabbedActivity) {
            isSourceIncognito = tabbedActivity.isIncognitoWindow();
            int totalTabCount = tabbedActivity.getTabModelSelector().getTotalTabCount();
            if (totalTabCount == moveTabCount) {
                // It is likely that some features will finish the source window's activity when the
                // last set of tabs from a fullscreen window are moved. To avoid unexpected system
                // UX to launch the new window adjacently while the source window is getting closed,
                // we will generally avoid setting the flag in this scenario.
                return false;
            }
        }
        return MultiWindowUtils.shouldOpenInAdjacentWindow(sourceActivity, isSourceIncognito);
    }

    private void onActivityStateChange(Activity activity, @ActivityState int newState) {
        if (newState == ActivityState.CREATED && activity instanceof ChromeTabbedActivity) {
            // A relaunched task (e.g. after a plain finish() left it in Recents) keeps its ID.
            mClosedTabbedTaskIds.remove(ApplicationStatus.getTaskId(activity));
        } else if (newState == ActivityState.DESTROYED) {
            MultiInstanceManager removed =
                    mActivityMultiInstanceManagerAssignments.remove(activity);
            if (activity instanceof ChromeTabbedActivity tabbedActivity) {
                if (removed != null) {
                    mInitializedTabbedActivityCount--;
                    assert mInitializedTabbedActivityCount >= 0
                            : "Initialized tabbed activity count cannot be negative.";
                }
                if (tabbedActivity.isFinishing()) {
                    TabbedStartupCoordinator.onWindowClosed(tabbedActivity.getWindowId());
                    maybeRecordTabbedTaskClosed(tabbedActivity);
                }
                // Reset the startup policy reservation only if all initialized tabbed
                // activities have drained and no in-flight activities are currently
                // starting up, preventing races during overlapping window launches.
                if (mInitializedTabbedActivityCount == 0
                        && MultiWindowUtils.getRunningTabbedActivityCount() == 0) {
                    TabbedStartupCoordinator.resetStartupState();
                }
            }
        }
    }

    /**
     * Records the task of a finishing {@link ChromeTabbedActivity} as closed if no other live
     * {@link ChromeTabbedActivity} remains in it. This runs during super.onDestroy(), before
     * onPostDestroy() checks other Recents tasks for incognito tabs, and covers windows whose
     * persisted task ID was cleared or deleted before the task left Recents.
     *
     * <p>On Android 17+ the platform removes a finished task from Recents before onDestroy(), so
     * the task never lingers there and recording it is unnecessary. Remove once minSdk reaches 37.
     */
    private void maybeRecordTabbedTaskClosed(ChromeTabbedActivity closingActivity) {
        int taskId = ApplicationStatus.getTaskId(closingActivity);
        // ApplicationStatus has already dropped |closingActivity| from the running activities.
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (activity instanceof ChromeTabbedActivity
                    && ApplicationStatus.getTaskId(activity) == taskId) {
                return;
            }
        }
        onTabbedTaskClosed(taskId);
    }

    /**
     * Records that the last {@link ChromeTabbedActivity} in a task finished in this process, so
     * that the task is not mistaken for an unloaded window while it lingers in Recents.
     *
     * @param taskId The ID of the closed task.
     */
    /* package */ void onTabbedTaskClosed(int taskId) {
        ThreadUtils.assertOnUiThread();
        if (taskId == MultiWindowUtils.INVALID_TASK_ID) return;
        mClosedTabbedTaskIds.add(taskId);
    }

    /* package */ boolean isTabbedTaskClosedForTesting(int taskId) {
        return mClosedTabbedTaskIds.contains(taskId);
    }

    private @Nullable MultiInstanceManager getMultiInstanceManager(@Nullable Activity activity) {
        if (activity == null) return null;
        // Avoid using the MultiInstanceManager for a finishing activity, even if it exists.
        if (activity.isFinishing()) return null;
        return mActivityMultiInstanceManagerAssignments.getOrDefault(activity, null);
    }

    /* package */ static void setTabReparentingDelegateForTesting(TabReparentingDelegate delegate) {
        sTabReparentingDelegateForTesting = delegate;
        ResettersForTesting.register(() -> sTabReparentingDelegateForTesting = null);
    }

    /* package */ void clearAssignmentsForTesting() {
        mActivityMultiInstanceManagerAssignments.clear();
        mInitializedTabbedActivityCount = 0;
    }
}
