// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.page;

import static org.junit.Assert.assertNotNull;

import androidx.annotation.Nullable;

import org.chromium.base.ThreadUtils;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.settings.MainSettings;
import org.chromium.chrome.browser.tabbed_mode.TabbedAppMenuPropertiesDelegate;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.test.transit.AppMenuSubmenuFacility;
import org.chromium.chrome.test.transit.CtaAppMenuFacility;
import org.chromium.chrome.test.transit.Journeys;
import org.chromium.chrome.test.transit.TabGroupsSubmenuFacility;
import org.chromium.chrome.test.transit.bookmarks.BookmarksPhoneStation;
import org.chromium.chrome.test.transit.bookmarks.BookmarksTabletStation;
import org.chromium.chrome.test.transit.hub.NewTabGroupDialogFacility;
import org.chromium.chrome.test.transit.hub.TabGroupListBottomSheetFacility;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageAppMenuFacility;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageAppMenuFacility;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.settings.SettingsFacility;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

/**
 * The app menu shown when pressing ("...") in a Tab.
 *
 * <p>Use subclasses to access menu items not shared between all {@link CtaPageStation} types:
 *
 * <ul>
 *   <li>{@link RegularNewTabPageAppMenuFacility}
 *   <li>{@link IncognitoNewTabPageAppMenuFacility}
 *   <li>{@link RegularWebPageAppMenuFacility}
 *   <li>{@link IncognitoWebPageAppMenuFacility}
 * </ul>
 *
 * @param <HostPageStationT> the type of host {@link CtaPageStation} where this app menu is opened.
 */
public class PageAppMenuFacility<HostPageStationT extends CtaPageStation>
        extends CtaAppMenuFacility<HostPageStationT> {
    private static final long DISTILLATION_TIMEOUT_MS = 10000L;

    protected @Nullable Item mNewTab;
    protected @Nullable Item mNewIncognitoTab;
    protected @Nullable Item mNewIncognitoWindow;
    protected @Nullable Item mAddToGroup;
    protected @Nullable Item mReaderMode;
    protected @Nullable Item mFindInPage;
    protected Item mNewWindow;
    protected Item mBookmarks;
    protected @Nullable Item mBookmarksParent;
    protected Item mSettings;

    @Override
    protected void declareItems(ItemsBuilder items) {
        // TODO: Declare top buttons (forward, reload, bookmark, etc.).
        // TODO: Declare more common menu items

        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            if (!mHostStation.isIncognito()) {
                mNewTab = declareMenuItem(items, NEW_TAB_ID);
            } else {
                mNewIncognitoTab = declareMenuItem(items, NEW_INCOGNITO_TAB_ID);
            }
        } else {
            mNewTab = declareMenuItem(items, NEW_TAB_ID);
            mNewIncognitoTab = declareMenuItem(items, NEW_INCOGNITO_TAB_ID);
        }

        mAddToGroup = declareMenuItem(items, ADD_TO_GROUP_ID);

        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            mNewWindow = declareMenuItem(items, NEW_WINDOW_ID);
            mNewIncognitoWindow = declareMenuItem(items, NEW_INCOGNITO_WINDOW_ID);
        }
        mSettings = declareMenuItem(items, SETTINGS_ID);
    }

    /** Select "New tab" from the app menu. If this doesn't exist, select "New window". */
    public RegularNewTabPageStation openNewTab() {
        if (mNewTab != null) {
            return mNewTab.scrollToAndSelectTo()
                    .reach(RegularNewTabPageStation.newBuilder().inNewTab());
        } else {
            assert mNewWindow != null : "App menu does not have 'New tab' or 'New window'";
            return openNewWindow();
        }
    }

    /**
     * Select "New Incognito tab" from the app menu. If this doesn't exist, select "New Incognito
     * window".
     */
    public IncognitoNewTabPageStation openNewIncognitoTab() {
        if (mNewIncognitoTab != null) {
            return mNewIncognitoTab
                    .scrollToAndSelectTo()
                    .reach(IncognitoNewTabPageStation.newBuilder().inNewTab());
        } else {
            assert mNewIncognitoWindow != null
                    : "App menu does not have 'New Incognito tab' or 'New Incognito window'";
            return openNewIncognitoWindow();
        }
    }

    /** Select "New window" from the app menu. */
    public RegularNewTabPageStation openNewWindow() {
        TabbedAppMenuPropertiesDelegate delegate = getTabbedAppMenuPropertiesDelegate();
        assert delegate.shouldShowNewWindow() : "App menu is not expected to show 'New window'";
        return mNewWindow
                .scrollToAndSelectTo()
                .reach(RegularNewTabPageStation.newBuilder().inNewWindow());
    }

    /** Select "New Incognito window" from the app menu. */
    public IncognitoNewTabPageStation openNewIncognitoWindow() {
        TabbedAppMenuPropertiesDelegate delegate = getTabbedAppMenuPropertiesDelegate();
        assert delegate.shouldShowNewIncognitoWindow()
                : "App menu is not expected to show 'New Incognito window'";
        assert mNewIncognitoWindow != null;
        return mNewIncognitoWindow
                .scrollToAndSelectTo()
                .reach(IncognitoNewTabPageStation.newBuilder().inNewWindow());
    }

    /**
     * Select "Add to group" from the app menu. This opens a bottom sheet to add the current tab to
     * a tab group.
     */
    public TabGroupListBottomSheetFacility<HostPageStationT> selectAddToGroupWithBottomSheet() {
        assertNotNull(mAddToGroup);

        // "Add to tab group" menu item doesn't exist if the submenu is enabled in the app menu.
        assert !TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mHostStation.getActivity());

        TabModel tabModel = mHostStation.getTabModel();
        Set<TabGroupId> tabGroupIds =
                ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getAllTabGroupIds());
        return mAddToGroup
                .scrollToAndSelectTo()
                .enterFacility(
                        new TabGroupListBottomSheetFacility<>(
                                new ArrayList<>(tabGroupIds), /* isNewTabGroupRowVisible= */ true));
    }

    /**
     * Select "Add to new group" from the app menu when no other valid destination groups exist.
     * This opens the New Tab Group creation dialog directly without showing the bottom sheet.
     */
    public NewTabGroupDialogFacility<HostPageStationT> selectAddToNewGroupWithoutBottomSheet() {
        assertNotNull(mAddToGroup);
        assert !TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mHostStation.getActivity());
        return mAddToGroup.scrollToAndSelectTo().reach(Journeys.newTabGroupUiFlow());
    }

    /**
     * Select "Add to group" from the app menu when submenus are enabled. This opens the Tab Groups
     * Submenu popup.
     */
    public TabGroupsSubmenuFacility<HostPageStationT> openTabGroupsSubmenu(
            List<String> expectedGroups, List<String> excludedGroups) {
        assertNotNull(mAddToGroup);
        assert TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mHostStation.getActivity());
        return mAddToGroup
                .scrollToAndSelectWithoutClosingTo()
                .enterFacility(
                        new TabGroupsSubmenuFacility<>(this, expectedGroups, excludedGroups));
    }

    private TabbedAppMenuPropertiesDelegate getTabbedAppMenuPropertiesDelegate() {
        return (TabbedAppMenuPropertiesDelegate)
                mHostStation
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getAppMenuCoordinatorForTesting()
                        .getAppMenuPropertiesDelegate();
    }

    /** Select "Bookmarks" from the app menu in tablets. */
    public BookmarksTabletStation openBookmarksTablet() {
        assert DeviceFormFactor.isNonMultiDisplayContextOnTablet(mHostStation.getActivity());
        if (TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mHostStation.getActivity())) {
            AppMenuSubmenuFacility<HostPageStationT> submenu =
                    mBookmarksParent
                            .scrollToAndSelectWithoutClosingTo()
                            .enterFacility(new AppMenuSubmenuFacility<>());
            return submenu.getBookmarksItem()
                    .scrollToAndSelectTo()
                    .exitFacilityAnd(this)
                    .reach(BookmarksTabletStation.newBuilder().inNewTab());
        }
        return mBookmarks
                .scrollToAndSelectTo()
                .reach(BookmarksTabletStation.newBuilder().inNewTab());
    }

    /** Select "Bookmarks" from the app menu in phones. */
    public BookmarksPhoneStation openBookmarksPhone() {
        assert !DeviceFormFactor.isNonMultiDisplayContextOnTablet(mHostStation.getActivity());

        // Submenus aren't currently enabled on phones.
        assert !TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mHostStation.getActivity());

        return mBookmarks.scrollToAndSelectTo().arriveAt(new BookmarksPhoneStation());
    }

    /** Select "Settings" from the app menu. */
    public SettingsFacility<MainSettings> openSettings() {
        return mSettings.scrollToAndSelectTo().reach(SettingsFacility.showing(MainSettings.class));
    }

    /** Select "Find in page" from the app menu. */
    public FindToolbarFacility openFindInPage() {
        assertNotNull(mFindInPage);
        return mFindInPage.scrollToAndSelectTo().enterFacility(new FindToolbarFacility());
    }

    /** Select "Show Reading Mode" from the app menu and wait for the distilled title. */
    public WebPageStation enterReaderMode(String expectedTitle) {
        return mReaderMode
                .scrollToAndSelectTo()
                .withTimeout(DISTILLATION_TIMEOUT_MS)
                .reach(
                        WebPageStation.at("chrome-distiller://")
                                .withExpectedTitle(expectedTitle)
                                .inSameTab(mHostStation));
    }
}
