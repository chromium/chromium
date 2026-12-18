// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;

import org.chromium.base.Callback;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSession;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionWindow;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsGroupListBuilder.BuildResult;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsMetricsHelper.RestoreTabsOnFREPromoShowResult;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.TransportState;
import org.chromium.components.sync.UserSelectableType;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.List;
import java.util.concurrent.TimeUnit;
import java.util.function.Supplier;

/** A class of helper methods that assist in the restore tabs workflow. */
@NullMarked
public class RestoreTabsFeatureHelper {
    private static final long RESTORE_TABS_RECENCY_THRESHOLD_MS = TimeUnit.DAYS.toMillis(7);

    private final ProfileManager.Observer mProfileObserver =
            new ProfileManager.Observer() {
                @Override
                public void onProfileAdded(Profile addedProfile) {}

                @Override
                public void onProfileDestroyed(Profile destroyedProfile) {
                    if (destroyedProfile == mProfile) {
                        destroy();
                    }
                }
            };

    private @Nullable Profile mProfile;
    private @Nullable RestoreTabsController mController;
    private @Nullable RestoreTabsControllerDelegate mDelegate;
    private @Nullable RestoreTabsControllerDelegate mDelegateForTesting;
    private @Nullable ForeignSessionHelper mForeignSessionHelper;

    public RestoreTabsFeatureHelper() {}

    public void destroy() {
        if (mProfile != null) {
            ProfileManager.removeObserver(mProfileObserver);
        }

        Profile profile = mProfile;
        RestoreTabsController controller = mController;
        ForeignSessionHelper helper = mForeignSessionHelper;
        RestoreTabsControllerDelegate delegate = mDelegate;
        mProfile = null;
        mController = null;
        mForeignSessionHelper = null;
        mDelegate = null;

        if (delegate != null && profile != null && !profile.shutdownStarted()) {
            TrackerFactory.getTrackerForProfile(profile)
                    .dismissed(FeatureConstants.RESTORE_TABS_ON_FRE_FEATURE);
        }
        if (controller != null) {
            controller.destroy();
        }
        if (helper != null) {
            helper.destroy();
        }
    }

    /** Check the criteria for displaying the restore tabs promo. */
    public void maybeShowPromo(
            Activity activity,
            @Nullable Profile profile,
            TabCreatorManager tabCreatorManager,
            @Nullable TabModel regularTabModel,
            @Nullable Supplier<@Nullable TabGroupUiActionHandler> tabGroupUiActionHandlerSupplier,
            BottomSheetController bottomSheetController,
            Supplier<Integer> gtsTabListModelSizeSupplier,
            Callback<Integer> scrollGTSToRestoredTabsCallback,
            NonNullObservableSupplier<ModalDialogManager> modalDialogManagerSupplier) {
        destroy();
        if (profile == null || profile.isOffTheRecord() || profile.shutdownStarted()) {
            RestoreTabsMetricsHelper.recordPromoShowResultHistogram(
                    RestoreTabsOnFREPromoShowResult.NULL_PROFILE);
            return;
        }
        Tracker tracker = TrackerFactory.getTrackerForProfile(profile);
        updateTrackerIfFirstStartIsRecent(profile, tracker);
        FeatureProperties featureProperties = new FeatureProperties(UiFormat.BOTTOM_SHEET);
        if (!tracker.wouldTriggerHelpUi(
                FeatureConstants.RESTORE_TABS_ON_FRE_FEATURE, featureProperties)) {
            RestoreTabsMetricsHelper.recordPromoShowResultHistogram(
                    RestoreTabsOnFREPromoShowResult.NOT_ELIGIBLE);
            return;
        }
        mProfile = profile;
        ProfileManager.addObserver(mProfileObserver);
        mForeignSessionHelper = new ForeignSessionHelper(profile);
        if (!mForeignSessionHelper.isTabSyncEnabled()) {
            destroy();

            RestoreTabsMetricsHelper.recordPromoShowResultHistogram(
                    RestoreTabsOnFREPromoShowResult.TAB_SYNC_DISABLED);
            return;
        }
        // Trigger a session sync in the event one has not occurred. This is asynchronous so it may
        // not finish by the time we attempt to show. However, we need to show immediately to avoid
        // showing up after the GTS is already visible to avoid potential misclicks. Triggering
        // this does mean next time the GTS becomes visible we are more likely to have tabs
        // available.
        mForeignSessionHelper.triggerSessionSync();

        // Skip this attempt until synced tab groups load. The check runs before the IPH trigger
        // below, so a skipped attempt does not count toward the show limit.
        if (!isTabGroupSyncReady(profile)) {
            destroy();

            RestoreTabsMetricsHelper.recordPromoShowResultHistogram(
                    RestoreTabsOnFREPromoShowResult.TAB_GROUPS_NOT_READY);
            return;
        }

        // Determines whether the promo is to be shown for the first or second time.
        // To determine if it is the first time that the promo is being triggered, the logic checks
        // if the promo has ever triggered. Since wouldTriggerHelpUi indicates that the promo
        // will be shown if the shouldTriggerHelpUi is called, it is assumed that it will show,
        // hence setting the showCount to 1. If it has already triggered and the same criteria is
        // fulfilled, it can be assumed this will be the second time the promo shows. Note that this
        // logic only works for the 2 count max for promo showing. The hasEverTriggered call must be
        // before the shouldTriggerHelpUi call, otherwise it will always return true.
        int showCount =
                tracker.hasEverTriggered(FeatureConstants.RESTORE_TABS_ON_FRE_FEATURE, false)
                        ? 2
                        : 1;
        RestoreTabsMetricsHelper.setPromoShownCount(showCount);

        // The difference between wouldTriggerHelpUi and shouldTriggerHelpUi is that the latter
        // increments an internal trigger count if it returns true, which means that if it is called
        // successfully, IPH must show. Alternatively, the former lets the logic know if the promo
        // is expected to show, which can help determine if it is being shown for the first or
        // second time.
        List<ForeignSession> sessions = mForeignSessionHelper.getMobileAndTabletForeignSessions();
        boolean hasSyncedTabs = hasValidSyncedDevices(sessions);
        if (hasSyncedTabs && !hasRestorableSyncedTabs(profile, sessions)) {
            destroy();

            RestoreTabsMetricsHelper.recordPromoShowResultHistogram(
                    RestoreTabsOnFREPromoShowResult.NO_RESTORABLE_TABS);
            return;
        }
        if (hasSyncedTabs
                && tracker.shouldTriggerHelpUi(
                        FeatureConstants.RESTORE_TABS_ON_FRE_FEATURE, featureProperties)) {
            createDelegate(
                    activity,
                    profile,
                    tabCreatorManager,
                    regularTabModel,
                    tabGroupUiActionHandlerSupplier,
                    bottomSheetController,
                    gtsTabListModelSizeSupplier,
                    scrollGTSToRestoredTabsCallback,
                    modalDialogManagerSupplier);
            mDelegate.showPromo(sessions);
            RestoreTabsMetricsHelper.recordPromoShowResultHistogram(
                    RestoreTabsOnFREPromoShowResult.SHOWN);
            RestoreTabsMetricsHelper.recordSyncedDevicesCountHistogram(sessions.size());
        } else {
            destroy();

            // This metric covers the situations where:
            // * no tabs are synced.
            // * synced tabs haven't finished syncing.
            RestoreTabsMetricsHelper.recordPromoShowResultHistogram(
                    RestoreTabsOnFREPromoShowResult.NO_SYNCED_TABS);
        }
    }

    @EnsuresNonNull("mDelegate")
    private void createDelegate(
            Activity activity,
            Profile profile,
            TabCreatorManager tabCreatorManager,
            @Nullable TabModel regularTabModel,
            @Nullable Supplier<@Nullable TabGroupUiActionHandler> tabGroupUiActionHandlerSupplier,
            BottomSheetController bottomSheetController,
            Supplier<Integer> gtsTabListModelSizeSupplier,
            Callback<Integer> scrollGTSToRestoredTabsCallback,
            NonNullObservableSupplier<ModalDialogManager> modalDialogManagerSupplier) {
        mDelegate =
                (mDelegateForTesting != null)
                        ? mDelegateForTesting
                        : new RestoreTabsControllerDelegate() {
                            private boolean mWasDismissed;

                            @Override
                            public void showPromo(List<ForeignSession> sessions) {
                                mController =
                                        RestoreTabsControllerFactory.createInstance(
                                                activity,
                                                profile,
                                                tabCreatorManager,
                                                bottomSheetController,
                                                modalDialogManagerSupplier.get());
                                mController.showHomeScreen(
                                        assumeNonNull(mForeignSessionHelper),
                                        sessions,
                                        assumeNonNull(mDelegate));
                            }

                            @Override
                            public void onDismissed() {
                                assert !mWasDismissed : "Promo should only be dismissed once.";
                                mWasDismissed = true;

                                destroy();
                            }

                            @Override
                            public int getGTSTabListModelSize() {
                                return gtsTabListModelSizeSupplier.get();
                            }

                            @Override
                            public void scrollGTSToRestoredTabs(int tabListModelSize) {
                                scrollGTSToRestoredTabsCallback.onResult(tabListModelSize);
                            }

                            @Override
                            public @Nullable TabModel getRegularTabModel() {
                                return regularTabModel;
                            }

                            @Override
                            public @Nullable TabGroupUiActionHandler getTabGroupUiActionHandler() {
                                return tabGroupUiActionHandlerSupplier != null
                                        ? tabGroupUiActionHandlerSupplier.get()
                                        : null;
                            }
                        };
    }

    /**
     * Returns whether the promo can show without waiting for initial tab group sync to complete.
     *
     * <p>Waits while the local tab group store is loading or while initial sync for saved tab
     * groups is still in progress. Fails open once initial sync completes (even across offline
     * restarts before Sync starts) or when tab group sync cannot run (disabled, paused, tabs
     * unselected, or sync reached {@link TransportState#ACTIVE} without starting the saved bridge).
     */
    private boolean isTabGroupSyncReady(Profile profile) {
        if (!ChromeFeatureList.sRestoreTabGroupsOnFre.isEnabled()) return true;
        if (!TabGroupSyncFeatures.isTabGroupSyncEnabled(profile)) return true;

        TabGroupSyncService tabGroupSyncService = TabGroupSyncServiceFactory.getForProfile(profile);
        if (tabGroupSyncService == null) return true;
        // Wait until the local tab group database finishes loading into memory.
        if (!tabGroupSyncService.isInitialized()) return false;
        // Once the saved bridge tracks metadata, initial sync has finished and persisted to disk,
        // so do not wait on Sync startup or incremental updates.
        if (tabGroupSyncService.isSavedBridgeSyncing()) return true;

        SyncService syncService = SyncServiceFactory.getForProfile(profile);
        if (syncService == null) return true;
        if (!syncService.getSelectedTypes().contains(UserSelectableType.TABS)) return true;

        // Wait while Sync is starting or configuring initial data. Fail open if Sync is stopped or
        // already reached ACTIVE without starting the saved bridge (for example, due to an error).
        @TransportState int transportState = syncService.getTransportState();
        return transportState == TransportState.DISABLED
                || transportState == TransportState.PAUSED
                || transportState == TransportState.ACTIVE;
    }

    private boolean hasValidSyncedDevices(List<ForeignSession> sessions) {
        for (ForeignSession session : sessions) {
            for (ForeignSessionWindow window : session.windows) {
                if (window.tabs.size() != 0) {
                    return true;
                }
            }
        }
        return false;
    }

    private boolean hasRestorableSyncedTabs(Profile profile, List<ForeignSession> sessions) {
        if (!ChromeFeatureList.sRestoreTabGroupsOnFre.isEnabled()) {
            return true;
        }
        List<SavedTabGroup> savedGroups =
                RestoreTabsGroupListBuilder.getSavedGroupsForMatching(profile, sessions);
        if (savedGroups.isEmpty()) {
            return true;
        }
        for (ForeignSession session : sessions) {
            BuildResult buildResult =
                    RestoreTabsGroupListBuilder.buildForSession(session, savedGroups);
            if (buildResult.restorableTabCount > 0) {
                return true;
            }
        }
        return false;
    }

    void setRestoreTabsControllerDelegateForTesting(RestoreTabsControllerDelegate delegate) {
        mDelegateForTesting = delegate;
    }

    void updateTrackerIfFirstStartIsRecent(Profile profile, Tracker tracker) {
        long firstInitialized =
                ChromeSharedPreferences.getInstance()
                        .readLong(ChromePreferenceKeys.FIRST_CTA_START_TIMESTAMP, -1L);
        if (firstInitialized == -1L || isTimestampRecent(firstInitialized)) {
            tracker.notifyEvent(EventConstants.RESTORE_TABS_ON_FIRST_RUN_SHOW_PROMO);
        }
    }

    boolean isTimestampRecent(long timestamp) {
        long threshold = System.currentTimeMillis() - RESTORE_TABS_RECENCY_THRESHOLD_MS;
        return timestamp > threshold;
    }
}
