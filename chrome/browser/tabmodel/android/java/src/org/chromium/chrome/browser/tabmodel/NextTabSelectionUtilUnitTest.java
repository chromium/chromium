// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.Collections;
import java.util.List;

/** Unit tests for {@link NextTabSelectionUtil}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NextTabSelectionUtilUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabModel mTabModel;
    @Mock private TabModel mOtherTabModel;
    @Mock private TabModelDelegate mTabModelDelegate;
    @Mock private NextTabPolicySupplier mNextTabPolicySupplier;
    @Mock private Profile mProfile;
    @Mock private Profile mOtherProfile;

    private final SettableNullableObservableSupplier<Tab> mCurrentTabSupplier =
            ObservableSuppliers.createNullable();
    private int mNextTabId;

    @Before
    public void setUp() {
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);
        lenient().when(mNextTabPolicySupplier.get()).thenReturn(NextTabPolicy.HIERARCHICAL);
        lenient().when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        lenient().when(mTabModelDelegate.getModel(true)).thenReturn(mOtherTabModel);

        lenient().when(mTabModel.getCurrentTabSupplier()).thenReturn(mCurrentTabSupplier);
        lenient().when(mTabModel.getNextTabPolicySupplier()).thenReturn(mNextTabPolicySupplier);

        lenient().when(mOtherTabModel.getCurrentTabSupplier()).thenReturn(mCurrentTabSupplier);
        lenient()
                .when(mOtherTabModel.getNextTabPolicySupplier())
                .thenReturn(mNextTabPolicySupplier);

        mNextTabId = 0;
    }

    private Tab createTab() {
        return createTab(mProfile, 0, Tab.INVALID_TAB_ID);
    }

    private Tab createTab(long activeTimestampMillis) {
        return createTab(mProfile, activeTimestampMillis, Tab.INVALID_TAB_ID);
    }

    private Tab createTab(long activeTimestampMillis, int parentId) {
        return createTab(mProfile, activeTimestampMillis, parentId);
    }

    private Tab createTab(Profile profile, long activeTimestampMillis, int parentId) {
        MockTab tab = MockTab.createAndInitialize(mNextTabId++, profile);
        tab.setTimestampMillis(activeTimestampMillis);
        tab.setParentId(parentId);
        tab.setIsInitialized(true);
        return tab;
    }

    private void setUpTabsInTabModel(TabModel model, List<Tab> allTabs) {
        lenient().when(model.getCount()).thenReturn(allTabs.size());
        lenient().when(model.getTabAt(anyInt())).thenAnswer(inv -> allTabs.get(inv.getArgument(0)));
        lenient()
                .when(model.getTabAtChecked(anyInt()))
                .thenAnswer(inv -> allTabs.get(inv.getArgument(0)));
        lenient().when(model.indexOf(any())).thenAnswer(inv -> allTabs.indexOf(inv.getArgument(0)));
        // Use a new instance of the iterator each time.
        lenient().when(model.iterator()).thenAnswer(inv -> allTabs.iterator());
    }

    private void setUpTabGroup(TabModel model, TabGroupId tabGroupId, List<Tab> tabsInGroup) {
        for (Tab tab : tabsInGroup) {
            ((MockTab) tab).setTabGroupId(tabGroupId);
        }
        lenient().when(model.getTabsInGroup(tabGroupId)).thenReturn(tabsInGroup);
    }

    private void setUpSplitView(TabModel model, SplitTabId splitTabId, List<Tab> tabsInSplit) {
        for (Tab tab : tabsInSplit) {
            ((MockTab) tab).setSplitTabId(splitTabId);
        }
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        lenient()
                .when(model.getSplitTabData(splitTabId))
                .thenReturn(new SplitTabData(splitTabId, tabsInSplit, visualData));
    }

    private void setCurrentTab(Tab tab) {
        mCurrentTabSupplier.set(tab);
    }

    private Tab getNextTabIfClosed(TabModel model, Tab closingTab, boolean uponExit) {
        return getNextTabIfClosed(
                model, Collections.singletonList(closingTab), uponExit, TabCloseType.SINGLE);
    }

    private Tab getNextTabIfClosed(
            TabModel model,
            List<Tab> closingTabs,
            boolean uponExit,
            @TabCloseType int tabCloseType) {
        return NextTabSelectionUtil.getNextTabIfClosed(
                model, mTabModelDelegate, closingTabs, uponExit, tabCloseType);
    }

    @Test
    public void testGetNextTabIfClosed_InactiveModel() {
        when(mOtherTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mOtherTabModel);

        Tab incognitoTab = createTab(mOtherProfile, 0, Tab.INVALID_TAB_ID);
        setUpTabsInTabModel(mOtherTabModel, Collections.singletonList(incognitoTab));
        when(mOtherTabModel.index()).thenReturn(0);

        Tab normalTab = createTab();
        setUpTabsInTabModel(mTabModel, Collections.singletonList(normalTab));
        when(mTabModel.index()).thenReturn(0);

        setCurrentTab(normalTab);

        assertEquals(incognitoTab, getNextTabIfClosed(mTabModel, normalTab, false));
    }

    @Test
    public void testGetNextTabIfClosed_NotCurrentTab() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();

        setCurrentTab(tab0);
        assertEquals(tab0, getNextTabIfClosed(mTabModel, tab1, false));
        assertEquals(tab0, getNextTabIfClosed(mTabModel, tab2, false));

        setCurrentTab(tab1);
        assertEquals(tab1, getNextTabIfClosed(mTabModel, tab0, false));
        assertEquals(tab1, getNextTabIfClosed(mTabModel, tab2, false));

        setCurrentTab(tab2);
        assertEquals(tab2, getNextTabIfClosed(mTabModel, tab0, false));
        assertEquals(tab2, getNextTabIfClosed(mTabModel, tab1, false));
    }

    @Test
    public void testGetNextTabIfClosed_Adjacent() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();

        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2));

        setCurrentTab(tab0);
        assertEquals(tab1, getNextTabIfClosed(mTabModel, tab0, false));

        setCurrentTab(tab1);
        assertEquals(tab2, getNextTabIfClosed(mTabModel, tab1, false));

        setCurrentTab(tab2);
        assertEquals(tab1, getNextTabIfClosed(mTabModel, tab2, false));
    }

    @Test
    public void testGetNextTabIfClosed_LastIncognitoTab() {
        when(mOtherTabModel.isActiveModel()).thenReturn(true);
        when(mOtherTabModel.isIncognitoBranded()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mOtherTabModel);

        Tab incognitoTab0 = createTab(mOtherProfile, 0, Tab.INVALID_TAB_ID);
        setUpTabsInTabModel(mOtherTabModel, Collections.singletonList(incognitoTab0));

        Tab tab0 = createTab();
        Tab tab1 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1));

        setCurrentTab(incognitoTab0);

        when(mTabModel.index()).thenReturn(0);
        assertEquals(tab0, getNextTabIfClosed(mOtherTabModel, incognitoTab0, false));

        when(mTabModel.index()).thenReturn(1);
        assertEquals(tab1, getNextTabIfClosed(mOtherTabModel, incognitoTab0, false));
    }

    @Test
    public void testGetNextTabIfClosed_MostRecentTab() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        // uponExit overrides parent selection.
        Tab tab0 = createTab(10, Tab.INVALID_TAB_ID);
        Tab tab1 = createTab(200, tab0.getId());
        Tab tab2 = createTab(30, tab0.getId());
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2));

        setCurrentTab(tab0);
        assertEquals(tab1, getNextTabIfClosed(mTabModel, tab0, true));

        setCurrentTab(tab1);
        assertEquals(tab2, getNextTabIfClosed(mTabModel, tab1, true));

        setCurrentTab(tab2);
        assertEquals(tab1, getNextTabIfClosed(mTabModel, tab2, true));
    }

    @Test
    public void testGetNextTabIfClosed_InvalidSelection() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        Tab tab0 = createTab();
        setUpTabsInTabModel(mTabModel, Collections.singletonList(tab0));

        setCurrentTab(tab0);
        assertNull(getNextTabIfClosed(mTabModel, tab0, false));
    }

    @Test
    public void testGetNextTabIfClosed_Multiple_NotCurrentTab() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();

        setCurrentTab(tab0);
        List<Tab> closingTabs = List.of(tab1, tab2);
        assertEquals(
                tab0, getNextTabIfClosed(mTabModel, closingTabs, false, TabCloseType.MULTIPLE));

        setCurrentTab(tab3);
        assertEquals(
                tab3, getNextTabIfClosed(mTabModel, closingTabs, false, TabCloseType.MULTIPLE));
    }

    @Test
    public void testGetNextTabIfClosed_Multiple_Adjacent() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();

        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3));

        // Close tabs [1, 2], current is 1. Should select 0.
        setCurrentTab(tab1);
        List<Tab> closingTabs = List.of(tab1, tab2);
        assertEquals(
                tab3, getNextTabIfClosed(mTabModel, closingTabs, false, TabCloseType.MULTIPLE));

        // Close tabs [1, 2], current is 2. Should select 3.
        // The nearby logic depends on the first element of closingTabs.
        setCurrentTab(tab2);
        assertEquals(
                tab3, getNextTabIfClosed(mTabModel, closingTabs, false, TabCloseType.MULTIPLE));

        // Close tabs [0, 1], current is 0. Should select 2.
        setCurrentTab(tab0);
        closingTabs = List.of(tab0, tab1);
        assertEquals(
                tab2, getNextTabIfClosed(mTabModel, closingTabs, false, TabCloseType.MULTIPLE));

        // Close tabs [2, 3], current is 3. Should select 1.
        setCurrentTab(tab3);
        closingTabs = List.of(tab2, tab3);
        assertEquals(
                tab1, getNextTabIfClosed(mTabModel, closingTabs, false, TabCloseType.MULTIPLE));
    }

    @Test
    public void testGetNextTabIfClosed_Multiple_MostRecentTab() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        Tab tab0 = createTab(10);
        Tab tab1 = createTab(40);
        Tab tab2 = createTab(20);
        Tab tab3 = createTab(30);
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3));

        setCurrentTab(tab1);
        List<Tab> closingTabs = List.of(tab1, tab2);
        // Remaining tabs are tab0 (ts=10) and tab3 (ts=30). tab3 is most recent.
        assertEquals(tab3, getNextTabIfClosed(mTabModel, closingTabs, true, TabCloseType.MULTIPLE));
    }

    @Test
    public void testGetNextTabIfClosed_Multiple_InvalidSelection() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        Tab tab0 = createTab();
        Tab tab1 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1));

        setCurrentTab(tab0);
        List<Tab> closingTabs = List.of(tab0, tab1);
        assertNull(getNextTabIfClosed(mTabModel, closingTabs, false, TabCloseType.MULTIPLE));
    }

    @Test
    public void testGetNextTabIfClosed_CloseAll() {
        // Arrange: ([tab0 | tab1], tab2) with tab0 active.
        when(mTabModel.isActiveModel()).thenReturn(true);

        SplitTabId splitTabId = SplitTabId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2));
        setUpSplitView(mTabModel, splitTabId, List.of(tab0, tab1));
        setCurrentTab(tab0);

        // Act & Assert: closing all tabs returns null and skips the Split View lookup.
        assertNull(
                getNextTabIfClosed(
                        mTabModel,
                        List.of(tab0, tab1, tab2),
                        /* uponExit= */ false,
                        TabCloseType.ALL));
        verify(mTabModel, never()).getSplitTabData(any());
    }

    @Test
    public void testFindNearbyNotClosingTab_PrioritizesExpandedTabs() {
        TabGroupId groupId = TabGroupId.generateNew();

        Tab tab0 = createTab();
        ((MockTab) tab0).setTabGroupId(groupId);
        Tab tab1 = createTab();
        Tab tab2 = createTab();

        when(mTabModel.getTabGroupCollapsed(groupId)).thenReturn(true);
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2));

        Tab result = NextTabSelectionUtil.findNearbyNotClosingTab(mTabModel, 1, List.of(tab1));
        assertEquals(tab2, result);
    }

    @Test
    public void testGetNextTabIfClosed_ChildPreference() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        Tab parentTab = createTab();
        Tab currentTab = createTab(0, parentTab.getId());
        Tab childTab = createTab(0, currentTab.getId());

        when(mTabModel.getHierarchicalNextTab(currentTab, List.of(currentTab)))
                .thenReturn(childTab);
        setUpTabsInTabModel(mTabModel, List.of(parentTab, currentTab, childTab));

        setCurrentTab(currentTab);
        assertEquals(childTab, getNextTabIfClosed(mTabModel, currentTab, false));
    }

    @Test
    public void testGetNextTabIfClosed_SiblingPreference() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        Tab parentTab = createTab();
        Tab currentTab = createTab(0, parentTab.getId());
        Tab siblingTab = createTab(0, parentTab.getId());

        when(mTabModel.getHierarchicalNextTab(currentTab, List.of(currentTab)))
                .thenReturn(siblingTab);
        setUpTabsInTabModel(mTabModel, List.of(parentTab, currentTab, siblingTab));

        setCurrentTab(currentTab);
        assertEquals(siblingTab, getNextTabIfClosed(mTabModel, currentTab, false));
    }

    @Test
    public void testGetNextTabIfClosed_PrefersTabInSameGroup() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        TabGroupId groupId = TabGroupId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3));
        setUpTabGroup(mTabModel, groupId, List.of(tab1, tab2));

        // Closing the first tab of the group should select the next tab in the group.
        setCurrentTab(tab1);
        assertEquals(tab2, getNextTabIfClosed(mTabModel, tab1, false));

        // Closing the last tab of the group should select the previous tab in the group rather
        // than the adjacent tab outside of the group.
        setCurrentTab(tab2);
        assertEquals(tab1, getNextTabIfClosed(mTabModel, tab2, false));
    }

    @Test
    public void testGetNextTabIfClosed_SameGroupSkippedWhenGroupCollapsed() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        TabGroupId groupId = TabGroupId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3));
        setUpTabGroup(mTabModel, groupId, List.of(tab1, tab2));
        when(mTabModel.getTabGroupCollapsed(groupId)).thenReturn(true);

        setCurrentTab(tab2);
        assertEquals(tab3, getNextTabIfClosed(mTabModel, tab2, false));
    }

    @Test
    public void testGetNextTabIfClosed_SameGroupSkippedWhenWholeGroupClosing() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        TabGroupId groupId = TabGroupId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3));
        setUpTabGroup(mTabModel, groupId, List.of(tab1, tab2));

        setCurrentTab(tab2);
        List<Tab> closingTabs = List.of(tab1, tab2);
        assertEquals(
                tab3, getNextTabIfClosed(mTabModel, closingTabs, false, TabCloseType.MULTIPLE));
    }

    @Test
    public void testGetNextTabIfClosed_SameGroupWithNonContiguousMultiClose() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        TabGroupId groupId = TabGroupId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3, tab4));
        setUpTabGroup(mTabModel, groupId, List.of(tab1, tab2, tab3));

        // The surviving tab in the group should be selected even though it is not adjacent to the
        // anchor tab in the closing list.
        setCurrentTab(tab3);
        List<Tab> closingTabs = List.of(tab1, tab3);
        assertEquals(
                tab2, getNextTabIfClosed(mTabModel, closingTabs, false, TabCloseType.MULTIPLE));
    }

    @Test
    public void testGetNextTabIfClosed_SameGroupWhenMultiCloseSpansGroupBoundary() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        TabGroupId groupId = TabGroupId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3));
        setUpTabGroup(mTabModel, groupId, List.of(tab1, tab2, tab3));

        // Selection is anchored on the current tab rather than the first closing tab, so closing an
        // ungrouped tab alongside the current grouped tab keeps selection inside the group.
        setCurrentTab(tab3);
        List<Tab> closingTabs = List.of(tab0, tab3);
        assertEquals(
                tab2, getNextTabIfClosed(mTabModel, closingTabs, false, TabCloseType.MULTIPLE));
    }

    @Test
    public void testGetNextTabIfClosed_HierarchicalPreferenceWinsOverSameGroup() {
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);

        TabGroupId groupId = TabGroupId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2));
        setUpTabGroup(mTabModel, groupId, List.of(tab1, tab2));
        when(mTabModel.getHierarchicalNextTab(tab1, List.of(tab1))).thenReturn(tab0);

        setCurrentTab(tab1);
        assertEquals(tab0, getNextTabIfClosed(mTabModel, tab1, false));
    }

    @Test
    public void testGetNextTabIfClosed_UponExitWinsOverSplitViewPartner() {
        // Arrange: (tab0 [ts=200], [tab1 (ts=300) | tab2 (ts=100)]) with tab1 active.
        when(mTabModel.isActiveModel()).thenReturn(true);

        SplitTabId splitTabId = SplitTabId.generateNew();
        Tab tab0 = createTab(/* activeTimestampMillis= */ 200);
        Tab tab1 = createTab(/* activeTimestampMillis= */ 300);
        Tab tab2 = createTab(/* activeTimestampMillis= */ 100);
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2));
        setUpSplitView(mTabModel, splitTabId, List.of(tab1, tab2));
        setCurrentTab(tab1);

        // Act & Assert: closing tab1 upon exit selects most recent tab0 rather than the Split View
        // partner (tab2).
        assertEquals(tab0, getNextTabIfClosed(mTabModel, tab1, /* uponExit= */ true));
    }

    @Test
    public void testGetNextTabIfClosed_SplitViewPartnerWinsOverHierarchicalNextTab() {
        // Arrange: (tab0, [tab1 | tab2], tab1Child) with tab1 active and tab1Child as
        // hierarchical next tab.
        when(mTabModel.isActiveModel()).thenReturn(true);

        SplitTabId splitTabId = SplitTabId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab1Child = createTab(/* activeTimestampMillis= */ 0, /* parentId= */ tab1.getId());
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab1Child));
        setUpSplitView(mTabModel, splitTabId, List.of(tab1, tab2));
        lenient().when(mTabModel.getHierarchicalNextTab(tab1, List.of(tab1))).thenReturn(tab1Child);
        setCurrentTab(tab1);

        // Act & Assert: closing tab1 selects its Split View partner (tab2) over its hierarchical
        // child.
        assertEquals(tab2, getNextTabIfClosed(mTabModel, tab1, /* uponExit= */ false));
    }

    @Test
    public void testGetNextTabIfClosed_SplitViewPartnerWinsOverSameGroup() {
        // Arrange: (tab0, [tab1 | tab2], tab3) where tab1, tab2, tab3 share a tab group and tab2 is
        // active.
        when(mTabModel.isActiveModel()).thenReturn(true);

        SplitTabId splitTabId = SplitTabId.generateNew();
        TabGroupId groupId = TabGroupId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3));
        setUpTabGroup(mTabModel, groupId, List.of(tab1, tab2, tab3));
        setUpSplitView(mTabModel, splitTabId, List.of(tab1, tab2));
        setCurrentTab(tab2);

        // Act & Assert: closing tab2 selects its Split View partner (tab1) over its same-group
        // right neighbor (tab3).
        assertEquals(tab1, getNextTabIfClosed(mTabModel, tab2, /* uponExit= */ false));
    }

    @Test
    public void testGetNextTabIfClosed_PrefersPartnerInSameSplitView() {
        // Arrange: (tab0, [tab1 | tab2], tab3) with tab2 active.
        when(mTabModel.isActiveModel()).thenReturn(true);

        SplitTabId splitTabId = SplitTabId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3));
        setUpSplitView(mTabModel, splitTabId, List.of(tab1, tab2));
        setCurrentTab(tab2);

        // Act & Assert: closing tab2 selects its Split View partner (tab1) over its adjacent right
        // tab (tab3).
        assertEquals(tab1, getNextTabIfClosed(mTabModel, tab2, /* uponExit= */ false));
    }

    @Test
    public void testGetNextTabIfClosed_CloseActiveTabInSplitViewAndOtherTab() {
        // Arrange: (tab0, [tab1 | tab2], tab3) with tab2 active.
        when(mTabModel.isActiveModel()).thenReturn(true);

        SplitTabId splitTabId = SplitTabId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3));
        setUpSplitView(mTabModel, splitTabId, List.of(tab1, tab2));
        setCurrentTab(tab2);

        // Act & Assert: closing tab0 and active tab2 together selects tab2's Split View partner
        // (tab1) over its adjacent right tab (tab3).
        assertEquals(
                tab1,
                getNextTabIfClosed(
                        mTabModel,
                        List.of(tab0, tab2),
                        /* uponExit= */ false,
                        TabCloseType.MULTIPLE));
    }

    @Test
    public void testGetNextTabIfClosed_CloseBothTabsInSplitView() {
        // Arrange: (tab0, [tab1 | tab2], tab3) with tab1 active.
        when(mTabModel.isActiveModel()).thenReturn(true);

        SplitTabId splitTabId = SplitTabId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3));
        setUpSplitView(mTabModel, splitTabId, List.of(tab1, tab2));
        setCurrentTab(tab1);

        // Act & Assert: closing both tabs in Split View selects their adjacent right tab (tab3).
        assertEquals(
                tab3,
                getNextTabIfClosed(
                        mTabModel,
                        List.of(tab1, tab2),
                        /* uponExit= */ false,
                        TabCloseType.MULTIPLE));
    }

    @Test
    public void testGetNextTabIfClosed_SplitViewPartnerAlreadyClosing() {
        // Arrange: (tab0, [tab1 | tab2], tab3) with tab2 active and tab1 already marked closing.
        when(mTabModel.isActiveModel()).thenReturn(true);

        SplitTabId splitTabId = SplitTabId.generateNew();
        Tab tab0 = createTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        ((MockTab) tab1).setClosing(true);
        setUpTabsInTabModel(mTabModel, List.of(tab0, tab1, tab2, tab3));
        setUpSplitView(mTabModel, splitTabId, List.of(tab1, tab2));
        setCurrentTab(tab2);

        // Act & Assert: closing tab2 falls back to its adjacent right tab (tab3), because its Split
        // View partner (tab1) is already closing.
        assertEquals(tab3, getNextTabIfClosed(mTabModel, tab2, /* uponExit= */ false));
    }
}
