// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_group_sync;

import static org.junit.Assert.assertEquals;

import static org.chromium.base.test.transit.TransitAsserts.assertFinalDestination;

import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.sync.SyncTestRule;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncIntegrationTestHelper.GroupInfo;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncIntegrationTestHelper.TabInfo;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.hub.NewTabGroupDialogFacility;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.hub.TabSwitcherListEditorFacility;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.chrome.test.util.browser.sync.SyncTestUtil;
import org.chromium.components.sync.protocol.SavedTabGroup.SavedTabGroupColor;
import org.chromium.components.sync.protocol.SyncEntity;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.List;

/**
 * On-device sync integration tests for tab group sync from local to remote. These tests use public
 * transit where possible.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "TODO(b/40743432): SyncTestRule doesn't support batching.")
@Restriction(DeviceFormFactor.PHONE)
public class TabGroupSyncLocalToRemoteTest {
    @Rule(order = 0)
    public final SyncTestRule mSyncTestRule = new SyncTestRule();

    @Rule(order = 1)
    public final FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private TabGroupSyncIntegrationTestHelper mHelper;
    private WebPageStation mFirstPage;

    @Before
    public void setUp() {
        mFirstPage = mCtaTestRule.startOnBlankPage();
        mHelper = new TabGroupSyncIntegrationTestHelper(mSyncTestRule, mCtaTestRule);
        mSyncTestRule.setUpAccountAndEnableHistorySync();
        mHelper.assertSyncEntityCount(0);
    }

    @Test
    @MediumTest
    @Feature({"Sync"})
    @DisabledTest(message = "crbug.com/353952795")
    @SuppressWarnings("unchecked") // clickSelectTabs() returns raw TabSwitcherListEditorFacility.
    public void testCreateTabGroup() {
        WebPageStation firstPage = mFirstPage;
        Tab firstTab = firstPage.loadedTabElement.value();
        int firstTabId = firstTab.getId();
        String firstTabTitle = ChromeTabUtils.getTitleOnUiThread(firstTab);
        String firstTabUrl = ChromeTabUtils.getUrlStringOnUiThread(firstTab);

        RegularNewTabPageStation secondPage = firstPage.openNewTabFast();
        Tab secondTab = secondPage.loadedTabElement.value();
        int secondTabId = secondTab.getId();
        String secondTabTitle = ChromeTabUtils.getTitleOnUiThread(secondTab);
        String secondTabUrl = ChromeTabUtils.getUrlStringOnUiThread(secondTab);

        RegularTabSwitcherStation tabSwitcher = secondPage.openRegularTabSwitcher();
        TabSwitcherListEditorFacility<RegularTabSwitcherStation> editor =
                tabSwitcher.openAppMenu().clickSelectTabs();
        editor = editor.addTabToSelection(0, firstTabId);
        editor = editor.addTabToSelection(1, secondTabId);

        String title = "test_tab_group_name";
        NewTabGroupDialogFacility<RegularTabSwitcherStation> dialog =
                editor.openAppMenuWithEditor().groupTabs();
        dialog = dialog.inputName(title);
        dialog = dialog.pickColor(TabGroupColorId.RED);
        dialog.pressDone();

        // Verify sync.
        SyncTestUtil.triggerSyncAndWaitForCompletion(
                mCtaTestRule.getProfile(/* incognito= */ false));
        List<SyncEntity> entities = mHelper.getSyncEntities();
        assertEquals("Number of sync entities don't match", 3, entities.size());
        mHelper.assertSyncEntityCount(3);

        GroupInfo group1 = new GroupInfo(title, SavedTabGroupColor.SAVED_TAB_GROUP_COLOR_RED);
        TabInfo tab1 = new TabInfo(firstTabTitle, firstTabUrl, 1);
        TabInfo tab2 = new TabInfo(secondTabTitle, secondTabUrl, 2);
        GroupInfo[] expectedGroups =
                TabGroupSyncIntegrationTestHelper.createGroupInfos(
                        new GroupInfo[] {group1}, new TabInfo[][] {{tab1, tab2}});
        mHelper.verifySyncEntities(expectedGroups);

        assertFinalDestination(tabSwitcher);
    }
}
