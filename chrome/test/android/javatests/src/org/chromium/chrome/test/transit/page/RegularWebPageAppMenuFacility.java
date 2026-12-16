// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.page;

import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.tabbed_mode.TabbedAppMenuPropertiesDelegate;
import org.chromium.chrome.test.transit.quick_delete.QuickDeleteDialogFacility;

/** The app menu shown when pressing ("...") in a regular Tab showing a web page. */
public class RegularWebPageAppMenuFacility extends PageAppMenuFacility<WebPageStation> {
    public Item mQuickDelete;
    private Item mDesktopSite;

    @Override
    protected void declareItems(ItemsBuilder items) {
        mNewTab = declareMenuItem(items, NEW_TAB_ID);
        if (!IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            mNewIncognitoTab = declareMenuItem(items, NEW_INCOGNITO_TAB_ID);
        }

        boolean isSubmenusEnabled =
                TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mHostStation.getActivity());

        if (isSubmenusEnabled) {
            mAddToGroup = declarePossibleMenuItem(items, TAB_GROUPS_PARENT_ID);
        } else {
            mAddToGroup = declareMenuItem(items, ADD_TO_GROUP_ID);
        }

        mNewWindow = declarePossibleMenuItem(items, NEW_WINDOW_ID);
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            mNewIncognitoWindow = declareMenuItem(items, NEW_INCOGNITO_WINDOW_ID);
        }

        if (isSubmenusEnabled) {
            declarePossibleMenuItem(items, HISTORY_PARENT_ID);
            mBookmarksParent = declareMenuItem(items, BOOKMARKS_PARENT_ID);
            declarePossibleMenuItem(items, HELP_PARENT_ID);
            declarePossibleMenuItem(items, SAVE_AND_SHARE_PARENT_ID);
            mQuickDelete = declarePossibleMenuItem(items, DELETE_BROWSING_DATA_ID);
            declarePossibleMenuItem(items, DOWNLOADS_ID);
            mFindInPage = declarePossibleMenuItem(items, FIND_IN_PAGE_ID);
        } else {
            declareMenuItem(items, HISTORY_ID);
            mQuickDelete = declareMenuItem(items, DELETE_BROWSING_DATA_ID);
            declareMenuItem(items, DOWNLOADS_ID);
            mBookmarks = declareMenuItem(items, BOOKMARKS_ID);
            declareMenuItem(items, RECENT_TABS_ID);
            declareMenuItem(items, SHARE_ID);
            mFindInPage = declareMenuItem(items, FIND_IN_PAGE_ID);
            declareMenuItem(items, HELP_AND_FEEDBACK_ID);
        }
        declarePossibleStubMenuItem(items, GLIC_ID);
        declarePossibleStubMenuItem(items, TRANSLATE_ID);
        mReaderMode = declarePossibleMenuItem(items, READER_MODE_ID);

        declarePossibleStubMenuItem(items, ADD_TO_HOME_SCREEN_UNIVERSAL_INSTALL_ID);

        mDesktopSite = declarePossibleMenuItem(items, DESKTOP_SITE_ID);

        mSettings = declareMenuItem(items, SETTINGS_ID);
    }

    /** Select "Desktop site" from the app menu to toggle it, and wait for the page to reload. */
    public void toggleDesktopSite() {
        mDesktopSite
                .scrollToAndSelectTo()
                .waitForAnd(
                        new PageLoadStoppedCondition(
                                mHostStation.getTab(), /* expectedUrl= */ null))
                .complete();
    }

    /** Select "Clear browsing data" from the app menu. */
    public QuickDeleteDialogFacility clearBrowsingData() {
        return mQuickDelete.scrollToAndSelectTo().enterFacility(createQuickDeleteDialogFacility());
    }
}
