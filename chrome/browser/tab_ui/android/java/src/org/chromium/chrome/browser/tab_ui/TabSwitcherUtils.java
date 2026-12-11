// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_ui;

import static org.chromium.build.NullUtil.assertNonNull;

import androidx.annotation.IntDef;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.Token;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.tab_group_sync.OpeningSource;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

/** Utility methods for TabSwitcher related actions. */
@NullMarked
public class TabSwitcherUtils {
    // These values are persisted to logs. Entries should not be renumbered and numeric values
    // should never be reused.
    // LINT.IfChange(HubShowReason)
    @IntDef({
        HubShowReason.TOOLBAR_BUTTON,
        HubShowReason.BOTTOM_BAR_BUTTON,
        HubShowReason.TOOLBAR_SWIPE,
        HubShowReason.TAB_CLOSED,
        HubShowReason.TABS_ALL_CLOSING,
        HubShowReason.EMPTY_TAB_MODEL_SWITCH,
        HubShowReason.INCOGNITO_REAUTH,
        HubShowReason.QUICK_DELETE,
        HubShowReason.EDUCATIONAL_TIP,
        HubShowReason.TIPS_NOTIFICATION,
        HubShowReason.HUB_SEARCH_TAB_GROUP,
        HubShowReason.DATA_SHARING,
        HubShowReason.SEND_TAB_TO_SELF,
        HubShowReason.ACTIVITY_RECREATION,
        HubShowReason.OMNIBOX_URL,
        HubShowReason.INTENT
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target(ElementType.TYPE_USE)
    public @interface HubShowReason {
        /** Clicks on the toolbar tab switcher button on phone or tablet. */
        int TOOLBAR_BUTTON = 0;

        /** Clicks on the bottom bar tab switcher button. */
        int BOTTOM_BAR_BUTTON = 1;

        /** Vertical swipe gesture on the toolbar to enter the Hub. */
        int TOOLBAR_SWIPE = 2;

        /** Closing the last tab in the active tab model. */
        int TAB_CLOSED = 3;

        /** Closing all tabs in the regular tab model. */
        int TABS_ALL_CLOSING = 4;

        /** Switching to the regular tab model when it has zero tabs. */
        int EMPTY_TAB_MODEL_SWITCH = 5;

        /** Tapping "See other tabs" on the Incognito reauth screen in a tabbed activity. */
        int INCOGNITO_REAUTH = 6;

        /** Triggering Quick Delete before navigating to the tab switcher. */
        int QUICK_DELETE = 7;

        /**
         * Opened via a Magic Stack educational tip action delegate, e.g., {@code openHubPane} or
         * {@code openTabGroupIphDialog}; individual tip clicks are tracked separately by Magic
         * Stack module metrics.
         */
        int EDUCATIONAL_TIP = 8;

        /** Tapping a Tips notification CTA that navigates to the tab switcher. */
        int TIPS_NOTIFICATION = 9;

        /** Selecting a tab group suggestion from Hub search. */
        int HUB_SEARCH_TAB_GROUP = 10;

        /** Opening a shared tab group or collaboration dialog in the tab switcher. */
        int DATA_SHARING = 11;

        /** Opening the tab switcher from a Send Tab to Self notification fallback. */
        int SEND_TAB_TO_SELF = 12;

        /** Restoring the Hub layout after activity recreation. */
        int ACTIVITY_RECREATION = 13;

        /** Navigating to a grid tab switcher URL from the omnibox. */
        int OMNIBOX_URL = 14;

        /** Receiving a Chrome intent with {@code EXTRA_OPEN_REGULAR_OVERVIEW_MODE}. */
        int INTENT = 15;

        int NUM_ENTRIES = 16;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:HubShowReason)

    /**
     * Records the reason the Hub was shown unless the Hub is currently visible (and not starting to
     * hide) or already queued to be shown.
     *
     * @param layoutStateProvider The {@link LayoutStateProvider} used to check Hub visibility.
     * @param reason The {@link HubShowReason} for showing the Hub.
     */
    public static void recordHubShowReason(
            LayoutStateProvider layoutStateProvider, @HubShowReason int reason) {
        if (layoutStateProvider.isLayoutVisible(LayoutType.HUB)
                && !layoutStateProvider.isLayoutStartingToHide(LayoutType.HUB)) {
            return;
        }
        if (layoutStateProvider.getNextLayoutType() == LayoutType.HUB) return;

        RecordHistogram.recordEnumeratedHistogram(
                "Android.Hub.ShowReason", reason, HubShowReason.NUM_ENTRIES);
    }

    /**
     * Records the {@link HubShowReason} and shows {@link LayoutType#HUB}.
     *
     * @param layoutManager The {@link LayoutManager} used to check Hub visibility and show the Hub.
     * @param animate Whether the transition should be animated if the layout supports it.
     * @param reason The {@link HubShowReason} for showing the Hub.
     */
    public static void showHubLayout(
            LayoutManager layoutManager, boolean animate, @HubShowReason int reason) {
        recordHubShowReason(layoutManager, reason);
        layoutManager.showLayout(LayoutType.HUB, animate);
    }

    /**
     * Returns whether the Grid Tab Switcher should be disabled. True when the
     * DisableGridTabSwitcher feature flag is enabled on Desktop Android.
     *
     * <p>In test environments, this defaults to false unless explicitly overridden via
     * {@code @EnableFeatures} or {@link FeatureOverrides}.
     *
     * <p>TODO(crbug.com/545634112): This may also be considered for tablets behind a different
     * flag.
     */
    public static boolean isGridTabSwitcherDisabled() {
        if (!DeviceInfo.isDesktop()) {
            return false;
        }
        if (BuildConfig.IS_FOR_TEST) {
            Boolean testValue =
                    FeatureOverrides.getTestValueForFeature(
                            ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER);
            if (testValue == null) {
                return false;
            }
            return testValue;
        }
        return ChromeFeatureList.sDisableGridTabSwitcher.isEnabled();
    }

    /**
     * A method to navigate to tab switcher.
     *
     * @param layoutManager A {@link LayoutManagerChrome} used to watch for scene changes.
     * @param animate Whether the transition should be animated if the layout supports it.
     * @param reason The {@link HubShowReason} for navigating to the tab switcher.
     * @param onNavigationFinished Runnable to run after navigation to TabSwitcher is finished.
     */
    public static void navigateToTabSwitcher(
            LayoutManager layoutManager,
            boolean animate,
            @HubShowReason int reason,
            @Nullable Runnable onNavigationFinished) {
        if (isGridTabSwitcherDisabled() || layoutManager.isLayoutVisible(LayoutType.HUB)) {
            if (onNavigationFinished != null) {
                onNavigationFinished.run();
            }
            return;
        }

        layoutManager.addObserver(
                new LayoutStateObserver() {
                    @Override
                    public void onFinishedShowing(int layoutType) {
                        if (layoutType == LayoutType.HUB) {
                            layoutManager.removeObserver(this);
                            if (onNavigationFinished != null) {
                                onNavigationFinished.run();
                            }
                        }
                    }
                });

        showHubLayout(layoutManager, animate, reason);
    }

    /**
     * Brings focus to a tab group identified by its sync ID.
     *
     * <p>If the tab group is currently closed locally, it will first be opened via the {@link
     * TabGroupUiActionHandler}.
     *
     * <p>When the Grid Tab Switcher / Hub is disabled (e.g., on Desktop Android), this selects the
     * group's currently selected or first tab in the {@link TabModel} to focus the group on the tab
     * strip. Otherwise, it invokes {@code requestOpenTabGroupDialog} to present the tab group
     * dialog inside the tab switcher.
     *
     * @param syncId The sync ID of the tab group, which may or may not correspond to an open group.
     * @param tabGroupSyncService Service used to retrieve sync group metadata and convert sync IDs
     *     to local IDs.
     * @param tabGroupUiActionHandler Handler used to open closed tab groups.
     * @param tabModel The tab model used to resolve the group's selected or first tab and update
     *     tab selection when the tab switcher is disabled.
     * @param requestOpenTabGroupDialog Callback invoked with the tab group ID to display the tab
     *     group dialog when the tab switcher is enabled.
     */
    public static void focusTabGroup(
            String syncId,
            TabGroupSyncService tabGroupSyncService,
            TabGroupUiActionHandler tabGroupUiActionHandler,
            TabModel tabModel,
            Callback<Token> requestOpenTabGroupDialog) {
        SavedTabGroup syncGroup = tabGroupSyncService.getGroup(syncId);
        if (syncGroup == null) return;

        if (syncGroup.localId == null) {
            tabGroupUiActionHandler.openTabGroup(
                    assertNonNull(syncGroup.syncId), OpeningSource.OPENED_FROM_REVISIT_UI);
            syncGroup = tabGroupSyncService.getGroup(syncId);
            assert syncGroup != null;
            assert syncGroup.localId != null;
        }

        Token tabGroupId = syncGroup.localId.tabGroupId.getToken();
        if (!tabModel.containsTabGroup(TabGroupId.fromOptionalToken(tabGroupId))) return;
        if (isGridTabSwitcherDisabled()) {
            Tab tab =
                    TabGroupUtils.getSelectedOrFirstTabInGroup(
                            tabModel, TabGroupId.fromOptionalToken(tabGroupId));
            if (tab != null) {
                tabModel.setIndex(tabModel.indexOf(tab), TabSelectionType.FROM_USER);
            }
            return;
        }
        requestOpenTabGroupDialog.onResult(tabGroupId);
    }

    /**
     * Helper method to hide the tab switcher if it is showing, and brings focus to the given tab.
     * If another tab was showing, it switches to the given tab.
     *
     * @param tabId The ID of the tab that it should switch to.
     */
    public static void hideTabSwitcherAndShowTab(
            int tabId,
            @Nullable TabModelSelector tabModelSelector,
            @Nullable LayoutManager layoutManager) {
        if (tabModelSelector == null) return;

        TabModel tabModel = tabModelSelector.getModel(/* incognito= */ false);
        Tab tab = tabModel.getTabById(tabId);
        // If the backend sends us a non-existent tab ID, we should safely ignore.
        if (tab == null) return;

        tabModelSelector.selectModel(/* incognito= */ false);
        tabModel.setIndex(tabModel.indexOf(tab), TabSelectionType.FROM_USER);

        // If the tab-switcher is displayed, hide it to show the tab.
        if (layoutManager != null && layoutManager.isLayoutVisible(LayoutType.HUB)) {
            layoutManager.showLayout(LayoutType.BROWSING, /* animate= */ false);
        }
    }
}
