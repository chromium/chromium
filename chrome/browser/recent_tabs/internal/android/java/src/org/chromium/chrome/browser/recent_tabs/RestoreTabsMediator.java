// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static org.chromium.build.NullUtil.assumeNonNull;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSession;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionTab;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsGroupListBuilder.BuildResult;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsGroupListBuilder.ReviewEntry;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsGroupRestorer.RestoreItem;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsMetricsHelper.RestoreTabsOnFREBackPressType;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsMetricsHelper.RestoreTabsOnFREDeviceRestoredFrom;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsMetricsHelper.RestoreTabsOnFRERestoredTabsResult;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsMetricsHelper.RestoreTabsOnFREResultAction;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.DetailItemType;
import org.chromium.chrome.browser.recent_tabs.ui.ForeignSessionItemProperties;
import org.chromium.chrome.browser.recent_tabs.ui.RestoreTabsDetailScreenCoordinator;
import org.chromium.chrome.browser.recent_tabs.ui.RestoreTabsPromoScreenCoordinator;
import org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties;
import org.chromium.chrome.browser.recent_tabs.ui.TabItemProperties;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Contains the logic to set the state of the model and react to events like clicks. */
@NullMarked
public class RestoreTabsMediator {
    private final Map<PropertyModel, ReviewEntry> mGroupEntries = new HashMap<>();

    // These fields are all effectively final and are set in initialize().
    private PropertyModel mModel;
    private Profile mProfile;
    private TabCreatorManager mTabCreatorManager;
    private @Nullable BottomSheetController mBottomSheetController;
    private BottomSheetObserver mBottomSheetDismissedObserver;

    private @Nullable RestoreTabsControllerDelegate mDelegate;
    private @Nullable ForeignSessionHelper mForeignSessionHelper;
    private @Nullable ForeignSession mDefaultSelectedSession;

    /**
     * Initialize mediator with required dependencies.
     *
     * @param model A {@link PropertyModel} that holds the {@link RestoreTabsProperties}.
     * @param profile The {@link Profile} for the current user.
     * @param tabCreatorManager A {@link TabCreatorManager} instance to restore tabs.
     * @param bottomSheetController The {@link BottomSheetController} used to show/hide the sheet.
     *     Optional, as this class can be used as a base class for the {@link
     *     RestoreTabsDialogMediator} that does not provide it.
     */
    @Initializer
    public void initialize(
            PropertyModel model,
            Profile profile,
            TabCreatorManager tabCreatorManager,
            @Nullable BottomSheetController bottomSheetController) {
        mModel = model;
        mProfile = profile;
        mTabCreatorManager = tabCreatorManager;
        mBottomSheetController = bottomSheetController;

        mModel.set(RestoreTabsProperties.HOME_SCREEN_DELEGATE, createHomeScreenDelegate());
        mModel.set(
                RestoreTabsProperties.DETAIL_SCREEN_BACK_CLICK_HANDLER,
                () -> {
                    setCurrentScreen(RestoreTabsProperties.ScreenType.HOME_SCREEN);
                    RestoreTabsMetricsHelper.recordBackPressTypeMetrics(
                            RestoreTabsOnFREBackPressType.BACK_BUTTON);
                });

        mBottomSheetDismissedObserver =
                new BottomSheetObserver() {
                    @Override
                    public void onSheetClosed(@BottomSheetController.StateChangeReason int reason) {
                        dismiss();
                        assumeNonNull(mBottomSheetController)
                                .removeObserver(mBottomSheetDismissedObserver);

                        switch (reason) {
                            case BottomSheetController.StateChangeReason.SWIPE:
                                RestoreTabsMetricsHelper.recordResultActionHistogram(
                                        RestoreTabsOnFREResultAction.DISMISSED_SWIPE);
                                RestoreTabsMetricsHelper.recordResultActionMetrics(
                                        RestoreTabsOnFREResultAction.DISMISSED_SWIPE);
                                RestoreTabsMetricsHelper.recordRestoredTabsResultHistogram(
                                        RestoreTabsOnFRERestoredTabsResult.NONE);
                                break;
                            case BottomSheetController.StateChangeReason.TAP_SCRIM:
                                RestoreTabsMetricsHelper.recordResultActionHistogram(
                                        RestoreTabsOnFREResultAction.DISMISSED_SCRIM);
                                RestoreTabsMetricsHelper.recordResultActionMetrics(
                                        RestoreTabsOnFREResultAction.DISMISSED_SCRIM);
                                RestoreTabsMetricsHelper.recordRestoredTabsResultHistogram(
                                        RestoreTabsOnFRERestoredTabsResult.NONE);
                                break;
                        }
                    }
                };
    }

    public void destroy() {
        if (mBottomSheetController != null) {
            mBottomSheetController.removeObserver(mBottomSheetDismissedObserver);
        }
        mDelegate = null;
        mForeignSessionHelper = null;
        mGroupEntries.clear();
        mModel.set(RestoreTabsProperties.VISIBLE, false);
    }

    /** Returns an implementation the RestoreTabsPromoScreen.Delegate interface. */
    RestoreTabsPromoScreenCoordinator.Delegate createHomeScreenDelegate() {
        return new RestoreTabsPromoScreenCoordinator.Delegate() {
            @Override
            public void onShowDeviceList() {
                setCurrentScreen(RestoreTabsProperties.ScreenType.DEVICE_SCREEN);
                RestoreTabsMetricsHelper.recordDeviceSelectionScreenMetrics();
            }

            @Override
            public void onAllTabsChosen() {
                restoreChosenTabs();
                RestoreTabsMetricsHelper.recordRestoredViaPromoScreenMetrics();
            }

            @Override
            public void onReviewTabsChosen() {
                setCurrentScreen(RestoreTabsProperties.ScreenType.REVIEW_TABS_SCREEN);
                RestoreTabsMetricsHelper.recordReviewTabsScreenMetrics();
            }
        };
    }

    public void showHomeScreen(
            ForeignSessionHelper foreignSessionHelper,
            List<ForeignSession> sessions,
            RestoreTabsControllerDelegate delegate) {
        if (mModel.get(RestoreTabsProperties.CURRENT_SCREEN)
                == RestoreTabsProperties.ScreenType.HOME_SCREEN) {
            return;
        }

        assert foreignSessionHelper != null && delegate != null && sessions.size() != 0;
        mDelegate = delegate;
        mForeignSessionHelper = foreignSessionHelper;
        setDeviceListItems(sessions);

        // On initialization, the current screen is not set to prevent re-setting the home screen at
        // this call site. Some property keys like HOME_SCREEN_DELEGATE are set after initialization
        // and with the streamlined binding of keys based on screen type, logic for those keys will
        // not be run until the home screen is set here, re-binding all the screen relevant keys.
        setCurrentScreen(RestoreTabsProperties.ScreenType.HOME_SCREEN);
        mModel.set(RestoreTabsProperties.VISIBLE, true);
    }

    /**
     * If set to true, requests to show the bottom sheet. Otherwise, requests to hide the sheet.
     *
     * @param isVisible A boolean indicating whether to show or hide the sheet.
     * @param content The bottom sheet content to show/hide.
     * @return True if the request was successful, false otherwise.
     */
    public boolean setVisible(boolean isVisible, BottomSheetContent content) {
        assert mBottomSheetController != null;
        if (!isVisible) {
            mBottomSheetController.hideContent(content, true);
            return true;
        }
        @ShowContentResult
        int result =
                mBottomSheetController.requestShowContentWithResult(content, /* animate= */ true);
        if (result == ShowContentResult.SHOWN) {
            mBottomSheetController.addObserver(mBottomSheetDismissedObserver);
            return true;
        }
        if (result == ShowContentResult.QUEUED) {
            mBottomSheetController.hideContent(content, /* animate= */ false);
        }
        return false;
    }

    /** Dismiss the bottom sheet */
    public void dismiss() {
        if (!mModel.get(RestoreTabsProperties.VISIBLE)) {
            if (mDelegate != null) {
                mDelegate.onDismissed();
            }
            return;
        } // If already dismissed, then skip setting visible to false.

        mModel.set(RestoreTabsProperties.VISIBLE, false);
        if (mDelegate != null) {
            mDelegate.onDismissed();
        }
    }

    /**
     * Sets the device items and creates the corresponding models for the device item entries on the
     * device profiles page. If there is a selected device profile prior to calling this method, the
     * device with the same tag remains selected. If no prior selection was made or this tag no
     * longer exists, the most recent device with restorable tabs is selected (falling back to the
     * most recent device).
     *
     * @param sessions The list of ForeignSession to set as device profiles.
     */
    @VisibleForTesting
    public void setDeviceListItems(List<ForeignSession> sessions) {
        assert sessions != null && sessions.size() != 0;

        ForeignSession previousSelection = mModel.get(RestoreTabsProperties.SELECTED_DEVICE);

        // Sort the incoming list of foreign sessions by the most recent modified time.
        Collections.sort(
                sessions,
                (ForeignSession s1, ForeignSession s2) ->
                        Long.compare(s2.modifiedTime, s1.modifiedTime));

        // Load synced tab groups once for all sessions and reuse each session's BuildResult.
        List<SavedTabGroup> savedGroups =
                RestoreTabsGroupListBuilder.getSavedGroupsForMatching(mProfile, sessions);

        // Populate all model entries and prefer the most recent session with restorable tabs as
        // the default selection when no previous selection matches.
        ForeignSession firstRestorableSession = null;
        BuildResult firstRestorableBuildResult = null;
        ForeignSession matchedPreviousSelection = null;
        BuildResult matchedPreviousBuildResult = null;
        BuildResult firstSessionBuildResult = null;
        ModelList sessionItems = mModel.get(RestoreTabsProperties.DEVICE_MODEL_LIST);
        sessionItems.clear();
        for (ForeignSession session : sessions) {
            BuildResult buildResult =
                    RestoreTabsGroupListBuilder.buildForSession(session, savedGroups);
            if (firstSessionBuildResult == null) {
                firstSessionBuildResult = buildResult;
            }
            int restorableTabCount = buildResult.restorableTabCount;
            if (firstRestorableSession == null && restorableTabCount > 0) {
                firstRestorableSession = session;
                firstRestorableBuildResult = buildResult;
            }
            if (previousSelection != null && session.tag.equals(previousSelection.tag)) {
                matchedPreviousSelection = session;
                matchedPreviousBuildResult = buildResult;
            }
            PropertyModel model =
                    ForeignSessionItemProperties.create(
                            /* session= */ session,
                            /* numRestorableTabs= */ restorableTabCount,
                            /* isSelected= */ false,
                            /* onClickListener= */ () -> {
                                setSelectedDeviceItem(session);
                                setCurrentScreen(RestoreTabsProperties.ScreenType.HOME_SCREEN);

                                if (session != mDefaultSelectedSession) {
                                    RestoreTabsMetricsHelper
                                            .recordNonDefaultDeviceSelectionMetrics();
                                }
                            });
            sessionItems.add(new ListItem(DetailItemType.DEVICE, model));
        }

        // Set the default selected session for metrics collection to the most recent session with
        // restorable tabs, falling back to the most recent session if none has restorable tabs.
        mDefaultSelectedSession =
                firstRestorableSession != null ? firstRestorableSession : sessions.get(0);
        ForeignSession newSelection;
        BuildResult newSelectionBuildResult;
        if (matchedPreviousSelection != null) {
            newSelection = matchedPreviousSelection;
            newSelectionBuildResult = matchedPreviousBuildResult;
        } else if (firstRestorableSession != null) {
            newSelection = firstRestorableSession;
            newSelectionBuildResult = firstRestorableBuildResult;
        } else {
            newSelection = sessions.get(0);
            newSelectionBuildResult = firstSessionBuildResult;
        }
        setSelectedDeviceItem(newSelection, newSelectionBuildResult);
    }

    /**
     * Sets the selected device profile and updates the IS_SELECTED entry in the models of the
     * device item entries on the device profiles page.
     *
     * @param selectedSession The device that is to be selected.
     */
    @VisibleForTesting
    public void setSelectedDeviceItem(ForeignSession selectedSession) {
        setSelectedDeviceItem(selectedSession, /* prebuiltResult= */ null);
    }

    private void setSelectedDeviceItem(
            ForeignSession selectedSession, @Nullable BuildResult prebuiltResult) {
        assert selectedSession != null;
        mModel.set(RestoreTabsProperties.SELECTED_DEVICE, selectedSession);

        ModelList allItems = mModel.get(RestoreTabsProperties.DEVICE_MODEL_LIST);
        for (ListItem item : allItems) {
            boolean isSelected =
                    selectedSession.equals(
                            item.model.get(ForeignSessionItemProperties.SESSION_PROFILE));
            item.model.set(ForeignSessionItemProperties.IS_SELECTED, isSelected);
        }

        // After selecting a device, rebuild all the tab list items for the new selection.
        setTabListItems(prebuiltResult);
    }

    /**
     * Sets the tab items and creates the corresponding models for the tab item entries on the tab
     * list page. All tabs will be selected by default.
     */
    @VisibleForTesting
    public void setTabListItems() {
        setTabListItems(/* prebuiltResult= */ null);
    }

    private void setTabListItems(@Nullable BuildResult prebuiltResult) {
        // TODO(crbug.com/40262659): Refactor ForeignSessionHelper to retrieve only the
        // necessary data instead of preloading all the sessions.
        ForeignSession session = mModel.get(RestoreTabsProperties.SELECTED_DEVICE);
        assert session != null;

        // Populate all model entries.
        ModelList tabItems = mModel.get(RestoreTabsProperties.REVIEW_TABS_MODEL_LIST);
        tabItems.clear();
        mGroupEntries.clear();
        mModel.set(RestoreTabsProperties.NUM_TABS_DESELECTED, 0);

        BuildResult result =
                prebuiltResult != null
                        ? prebuiltResult
                        : RestoreTabsGroupListBuilder.buildForSession(mProfile, session);
        for (ReviewEntry entry : result.entries) {
            if (entry.isGroup()) {
                tabItems.add(createGroupListItem(entry));
            } else {
                tabItems.add(createTabListItem(entry.tabs.get(0)));
            }
        }
        mModel.set(RestoreTabsProperties.NUM_RESTORABLE_TABS, result.restorableTabCount);
    }

    private ListItem createTabListItem(ForeignSessionTab tab) {
        PropertyModel model = TabItemProperties.create(/* tab= */ tab, /* isSelected= */ true);
        model.set(TabItemProperties.ON_CLICK_LISTENER, () -> toggleTabSelectedState(model));
        return new ListItem(DetailItemType.TAB, model);
    }

    private ListItem createGroupListItem(ReviewEntry entry) {
        PropertyModel model =
                TabGroupItemProperties.create(
                        entry.title,
                        entry.colorId,
                        entry.tabs.size(),
                        entry.alreadyOpen,
                        /* isSelected= */ !entry.alreadyOpen,
                        /* onExpandClickListener= */ this::toggleGroupExpanded,
                        /* onSelectClickListener= */ this::toggleGroupSelectedState);
        mGroupEntries.put(model, entry);
        return new ListItem(DetailItemType.TAB_GROUP, model);
    }

    private void toggleGroupExpanded(PropertyModel groupModel) {
        ReviewEntry entry = mGroupEntries.get(groupModel);
        if (entry == null) return;

        ModelList tabItems = mModel.get(RestoreTabsProperties.REVIEW_TABS_MODEL_LIST);
        int headerIndex = findItemIndex(tabItems, groupModel);
        if (headerIndex == -1) return;

        boolean wasExpanded = groupModel.get(TabGroupItemProperties.IS_EXPANDED);
        groupModel.set(TabGroupItemProperties.IS_EXPANDED, !wasExpanded);
        if (!wasExpanded) {
            List<ListItem> children = new ArrayList<>(entry.tabs.size());
            for (ForeignSessionTab tab : entry.tabs) {
                children.add(
                        new ListItem(
                                DetailItemType.TAB_GROUP_CHILD,
                                TabItemProperties.createGroupChild(tab)));
            }
            tabItems.addAll(children, headerIndex + 1);
        } else {
            tabItems.removeRange(headerIndex + 1, entry.tabs.size());
        }
    }

    private void toggleGroupSelectedState(PropertyModel groupModel) {
        ReviewEntry entry = mGroupEntries.get(groupModel);
        if (entry == null || entry.alreadyOpen) return;

        boolean wasSelected = groupModel.get(TabGroupItemProperties.IS_SELECTED);
        groupModel.set(TabGroupItemProperties.IS_SELECTED, !wasSelected);
        int delta = wasSelected ? entry.tabs.size() : -entry.tabs.size();
        mModel.set(
                RestoreTabsProperties.NUM_TABS_DESELECTED,
                mModel.get(RestoreTabsProperties.NUM_TABS_DESELECTED) + delta);
    }

    private static int findItemIndex(ModelList list, PropertyModel targetModel) {
        for (int i = 0; i < list.size(); i++) {
            if (list.get(i).model == targetModel) return i;
        }
        return -1;
    }

    /**
     * Toggles the selected tab and updates the IS_SELECTED entry in the models of the tab entries
     * on the tab list page. Also updates the NUM_TABS_DESELECTED entry in the general model to
     * track the deselect/select option
     *
     * @param model The property model from TabItemProperties that is associated with the tab that
     *     is having its selection toggled.
     */
    @VisibleForTesting
    public void toggleTabSelectedState(PropertyModel model) {
        assert model.get(TabItemProperties.FOREIGN_SESSION_TAB) != null;
        boolean wasSelected = model.get(TabItemProperties.IS_SELECTED);
        model.set(TabItemProperties.IS_SELECTED, !wasSelected);

        // If the tab was selected then it will get deselected, and vice versa.
        int numTabsDeselected = mModel.get(RestoreTabsProperties.NUM_TABS_DESELECTED);
        if (wasSelected) {
            numTabsDeselected++;
        } else {
            numTabsDeselected--;
        }

        mModel.set(RestoreTabsProperties.NUM_TABS_DESELECTED, numTabsDeselected);
    }

    /**
     * Selects the currently shown screen on the bottomsheet.
     * @param screenType A {@link RestoreTabsProperties.ScreenType} that defines the screen to be
     *         shown.
     */
    @VisibleForTesting
    public void setCurrentScreen(int screenType) {
        if (screenType == RestoreTabsProperties.ScreenType.DEVICE_SCREEN) {
            mModel.set(
                    RestoreTabsProperties.DETAIL_SCREEN_MODEL_LIST,
                    mModel.get(RestoreTabsProperties.DEVICE_MODEL_LIST));
            mModel.set(
                    RestoreTabsProperties.DETAIL_SCREEN_TITLE,
                    R.string.restore_tabs_device_screen_sheet_title);
            mModel.set(RestoreTabsProperties.REVIEW_TABS_SCREEN_DELEGATE, null);
        } else if (screenType == RestoreTabsProperties.ScreenType.REVIEW_TABS_SCREEN) {
            mModel.set(
                    RestoreTabsProperties.DETAIL_SCREEN_MODEL_LIST,
                    mModel.get(RestoreTabsProperties.REVIEW_TABS_MODEL_LIST));
            mModel.set(
                    RestoreTabsProperties.DETAIL_SCREEN_TITLE,
                    R.string.restore_tabs_review_tabs_screen_sheet_title);
            mModel.set(
                    RestoreTabsProperties.REVIEW_TABS_SCREEN_DELEGATE,
                    createReviewTabsScreenDelegate());
        } else {
            mModel.set(RestoreTabsProperties.DETAIL_SCREEN_MODEL_LIST, null);
        }

        mModel.set(RestoreTabsProperties.CURRENT_SCREEN, screenType);
    }

    /** Returns an implementation of the RestoreTabsDetailScreen.Delegate interface. */
    private RestoreTabsDetailScreenCoordinator.Delegate createReviewTabsScreenDelegate() {
        return new RestoreTabsDetailScreenCoordinator.Delegate() {
            // If all tabs are selected this will present a deselect all option, otherwise it will
            // present a select all option.
            @Override
            public void onChangeSelectionStateForAllTabs() {
                int numRestorableTabs = mModel.get(RestoreTabsProperties.NUM_RESTORABLE_TABS);
                if (numRestorableTabs == 0) return;

                ModelList allItems = mModel.get(RestoreTabsProperties.REVIEW_TABS_MODEL_LIST);
                boolean allTabsSelected =
                        mModel.get(RestoreTabsProperties.NUM_TABS_DESELECTED) == 0;
                for (ListItem item : allItems) {
                    if (item.type == DetailItemType.TAB) {
                        item.model.set(TabItemProperties.IS_SELECTED, !allTabsSelected);
                    } else if (item.type == DetailItemType.TAB_GROUP
                            && !item.model.get(TabGroupItemProperties.ALREADY_OPEN)) {
                        item.model.set(TabGroupItemProperties.IS_SELECTED, !allTabsSelected);
                    }
                }

                // If all tabs are currently selected, then they will be deselected and vice versa.
                if (allTabsSelected) {
                    mModel.set(RestoreTabsProperties.NUM_TABS_DESELECTED, numRestorableTabs);
                } else {
                    mModel.set(RestoreTabsProperties.NUM_TABS_DESELECTED, 0);
                }
            }

            @Override
            public void onSelectedTabsChosen() {
                restoreChosenTabs();
                RestoreTabsMetricsHelper.recordRestoredViaReviewTabsScreenMetrics();
            }
        };
    }

    private void restoreChosenTabs() {
        if (!mModel.get(RestoreTabsProperties.VISIBLE)) {
            return; // Dismiss only if not dismissed yet.
        }

        List<ForeignSessionTab> tabs = new ArrayList<>();
        List<RestoreItem> restoreItems = new ArrayList<>();
        int alreadyOpenGroupCount = 0;
        ModelList selectedTabs = mModel.get(RestoreTabsProperties.REVIEW_TABS_MODEL_LIST);
        for (ListItem item : selectedTabs) {
            if (item.type == DetailItemType.TAB && item.model.get(TabItemProperties.IS_SELECTED)) {
                ForeignSessionTab tab = item.model.get(TabItemProperties.FOREIGN_SESSION_TAB);
                tabs.add(tab);
                restoreItems.add(RestoreItem.forTab(tab));
            } else if (item.type == DetailItemType.TAB_GROUP) {
                if (item.model.get(TabGroupItemProperties.ALREADY_OPEN)) {
                    alreadyOpenGroupCount++;
                } else if (item.model.get(TabGroupItemProperties.IS_SELECTED)) {
                    ReviewEntry entry = mGroupEntries.get(item.model);
                    if (entry != null) {
                        tabs.addAll(entry.tabs);
                        restoreItems.add(
                                RestoreItem.forGroup(assumeNonNull(entry.groupSyncId), entry.tabs));
                    }
                }
            }
        }

        // Get the tab switcher's current tab list model size.
        RestoreTabsControllerDelegate delegate = assumeNonNull(mDelegate);
        int currentGTSTabListModelSize = delegate.getGTSTabListModelSize();

        // TODO(crbug.com/464253696): Consider adding a spinner if restoring the tabs becomes
        // a batched process.
        assert tabs.size() > 0 && mForeignSessionHelper != null;
        ForeignSession selectedDevice = mModel.get(RestoreTabsProperties.SELECTED_DEVICE);
        TabModel regularTabModel = delegate.getRegularTabModel();
        boolean hasStandardRegularTabModel =
                regularTabModel != null
                        && regularTabModel.getTabModelType() == TabModelType.STANDARD;
        if (ChromeFeatureList.sRestoreTabGroupsOnFre.isEnabled() && hasStandardRegularTabModel) {
            TabGroupSyncService service =
                    TabGroupSyncFeatures.isTabGroupSyncEnabled(mProfile)
                            ? TabGroupSyncServiceFactory.getForProfile(mProfile)
                            : null;
            TabGroupSyncService initializedService =
                    service != null && service.isInitialized() ? service : null;
            TabGroupUiActionHandler actionHandler = delegate.getTabGroupUiActionHandler();
            RestoreTabsGroupRestorer restorer =
                    new RestoreTabsGroupRestorer(
                            mForeignSessionHelper,
                            assumeNonNull(regularTabModel),
                            initializedService,
                            actionHandler);
            RestoreTabsGroupRestorer.Result result = restorer.restore(selectedDevice, restoreItems);
            RestoreTabsGroupMetricsHelper.recordTabGroupRestorationMetrics(
                    selectedDevice, initializedService, result, alreadyOpenGroupCount);
        } else {
            mForeignSessionHelper.openForeignSessionTabsAsBackgroundTabs(
                    tabs, selectedDevice, mTabCreatorManager);
        }

        if (hasStandardRegularTabModel) {
            RestoreTabsGroupMetricsHelper.recordDuplicateTabsAfterRestore(
                    assumeNonNull(regularTabModel));
        }

        TrackerFactory.getTrackerForProfile(mProfile)
                .notifyEvent(EventConstants.RESTORE_TABS_PROMO_USED);

        recordTabRestorationMetrics(tabs, mModel.get(RestoreTabsProperties.NUM_RESTORABLE_TABS));
        mModel.set(RestoreTabsProperties.VISIBLE, false);

        // After restoration scroll GTS to the first restored tab in the tab list.
        delegate.scrollGTSToRestoredTabs(currentGTSTabListModelSize);
    }

    private void recordTabRestorationMetrics(List<ForeignSessionTab> tabs, int eligibleTabCount) {
        assert eligibleTabCount != 0;
        float tabsRestoredPercentage = (float) tabs.size() / (float) eligibleTabCount * 100;
        RestoreTabsMetricsHelper.recordEligibleTabsForRestoreCountHistogram(eligibleTabCount);
        RestoreTabsMetricsHelper.recordTabsRestoredCountHistogram(tabs.size());
        RestoreTabsMetricsHelper.recordTabsRestoredPercentageHistogram(
                Math.round(tabsRestoredPercentage));

        if (mModel.get(RestoreTabsProperties.SELECTED_DEVICE) == mDefaultSelectedSession) {
            if (mModel.get(RestoreTabsProperties.DEVICE_MODEL_LIST).size() == 1) {
                RestoreTabsMetricsHelper.recordDeviceRestoredFromHistogram(
                        RestoreTabsOnFREDeviceRestoredFrom.SINGLE_DEVICE);
            } else {
                RestoreTabsMetricsHelper.recordDeviceRestoredFromHistogram(
                        RestoreTabsOnFREDeviceRestoredFrom.DEFAULT);
            }
        } else {
            RestoreTabsMetricsHelper.recordDeviceRestoredFromHistogram(
                    RestoreTabsOnFREDeviceRestoredFrom.NON_DEFAULT);
        }

        if (tabs.size() == eligibleTabCount) {
            RestoreTabsMetricsHelper.recordRestoredTabsResultHistogram(
                    RestoreTabsOnFRERestoredTabsResult.ALL);
        } else {
            RestoreTabsMetricsHelper.recordRestoredTabsResultHistogram(
                    RestoreTabsOnFRERestoredTabsResult.SUBSET);
        }

        RestoreTabsMetricsHelper.recordResultActionHistogram(RestoreTabsOnFREResultAction.ACCEPTED);
        RestoreTabsMetricsHelper.recordResultActionMetrics(RestoreTabsOnFREResultAction.ACCEPTED);
    }
}
