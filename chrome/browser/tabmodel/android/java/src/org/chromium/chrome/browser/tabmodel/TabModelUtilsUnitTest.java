// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static android.os.Looper.getMainLooper;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModelSelector;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.test.util.MockitoHelper;

import java.util.List;

/** Tests for {@link TabModelUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabModelUtilsUnitTest {
    private static final int TAB_ID = 5;
    private static final int ARCHIVED_TAB_ID = 6;
    private static final int INCOGNITO_TAB_ID = 7;
    private static final int UNUSED_TAB_ID = 9;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private Tab mTab;
    @Mock private Tab mArchivedTab;
    @Mock private Tab mIncognitoTab;
    @Mock private Callback<TabModelSelector> mTabModelSelectorCallback;
    @Mock private WindowAndroid mWindowAndroid;

    @Captor private ArgumentCaptor<TabModelSelectorObserver> mTabModelSelectorObserverCaptor;

    private MockTabModelSelector mTabModelSelector;
    private MockTabModelSelector mArchivedTabModelSelector;
    private MockTabModel mTabModel;
    private MockTabModel mArchivedTabModel;
    private MockTabModel mIncognitoTabModel;

    @Before
    public void setUp() {
        MockitoHelper.forwardBind(mTabModelSelectorCallback);
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        when(mArchivedTab.getId()).thenReturn(ARCHIVED_TAB_ID);
        when(mArchivedTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        when(mArchivedTab.getProfile()).thenReturn(mProfile);
        when(mIncognitoTab.getId()).thenReturn(INCOGNITO_TAB_ID);
        when(mIncognitoTab.isIncognito()).thenReturn(true);
        when(mIncognitoTab.isOffTheRecord()).thenReturn(true);
        mTabModelSelector = spy(new MockTabModelSelector(mProfile, mIncognitoProfile, 0, 0, null));
        mArchivedTabModelSelector =
                spy(new MockTabModelSelector(mProfile, mIncognitoProfile, 0, 0, null));
        TabModelSelectorSupplier.setInstanceForTesting(mTabModelSelector);

        mTabModel = (MockTabModel) mTabModelSelector.getModel(false);
        mTabModel.addTab(
                mTab,
                TabList.INVALID_TAB_INDEX,
                TabLaunchType.FROM_LINK,
                TabCreationState.LIVE_IN_BACKGROUND);
        mArchivedTabModel = (MockTabModel) mArchivedTabModelSelector.getModel(false);
        mArchivedTabModel.addTab(
                mArchivedTab,
                TabList.INVALID_TAB_INDEX,
                TabLaunchType.FROM_LINK,
                TabCreationState.LIVE_IN_BACKGROUND);
        mIncognitoTabModel = (MockTabModel) mTabModelSelector.getModel(true);
        mIncognitoTabModel.addTab(
                mIncognitoTab,
                TabList.INVALID_TAB_INDEX,
                TabLaunchType.FROM_LINK,
                TabCreationState.LIVE_IN_BACKGROUND);
    }

    @Test
    public void testGetTabIndexById() {
        assertEquals(0, TabModelUtils.getTabIndexById(mTabModel, TAB_ID));
        assertEquals(
                TabList.INVALID_TAB_INDEX, TabModelUtils.getTabIndexById(mTabModel, UNUSED_TAB_ID));
    }

    @Test
    public void testSelectTabById() {
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());
        TabModelUtils.selectTabById(mTabModelSelector, TAB_ID, TabSelectionType.FROM_USER);
        assertEquals(TAB_ID, mTabModel.getTabAt(mTabModel.index()).getId());
    }

    @Test
    public void testSelectTabByIdIncognito() {
        assertEquals(TabList.INVALID_TAB_INDEX, mIncognitoTabModel.index());
        TabModelUtils.selectTabById(
                mTabModelSelector, INCOGNITO_TAB_ID, TabSelectionType.FROM_USER);
        assertEquals(
                INCOGNITO_TAB_ID, mIncognitoTabModel.getTabAt(mIncognitoTabModel.index()).getId());
    }

    @Test
    public void testSelectTabByIdNoOpInvalidTabId() {
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());
        TabModelUtils.selectTabById(
                mTabModelSelector, Tab.INVALID_TAB_ID, TabSelectionType.FROM_USER);
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());
    }

    @Test
    public void testSelectTabByIdNoOpNotFound() {
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());
        TabModelUtils.selectTabById(mTabModelSelector, UNUSED_TAB_ID, TabSelectionType.FROM_USER);
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());
    }

    @Test
    public void testSelectTabById_WithTabModel() {
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());
        TabModelUtils.selectTabById(mTabModel, TAB_ID, TabSelectionType.FROM_USER);
        assertEquals(TAB_ID, mTabModel.getTabAt(mTabModel.index()).getId());
    }

    @Test
    public void testSelectTabById_WithTabModel_NoOpNullModel() {
        TabModelUtils.selectTabById((TabModel) null, TAB_ID, TabSelectionType.FROM_USER);
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());
    }

    @Test
    public void testSelectTabById_WithTabModel_NoOpInvalidTabId() {
        TabModel mockModel = mock(TabModel.class);
        TabModelUtils.selectTabById(mockModel, Tab.INVALID_TAB_ID, TabSelectionType.FROM_USER);
        verify(mockModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testSelectTabById_WithTabModel_NoOpNotFound() {
        TabModel mockModel = mock(TabModel.class);
        TabModelUtils.selectTabById(mockModel, UNUSED_TAB_ID, TabSelectionType.FROM_USER);
        verify(mockModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testRunOnTabStateInitializedCallback() {
        mTabModelSelector.markTabStateInitialized();
        TabModelUtils.runOnTabStateInitialized(mTabModelSelector, mTabModelSelectorCallback);
        verify(mTabModelSelectorCallback).onResult(mTabModelSelector);
    }

    @Test
    public void testRunOnTabStateInitializedObserver() {
        TabModelUtils.runOnTabStateInitialized(mTabModelSelector, mTabModelSelectorCallback);
        verify(mTabModelSelector).addObserver(mTabModelSelectorObserverCaptor.capture());
        verify(mTabModelSelectorCallback, never()).onResult(mTabModelSelector);
        mTabModelSelector.markTabStateInitialized();
        verify(mTabModelSelectorCallback).onResult(mTabModelSelector);
        verify(mTabModelSelector).removeObserver(eq(mTabModelSelectorObserverCaptor.getValue()));
    }

    @Test
    public void testRunOnTabStateInitializedRemoveObserverWhenDestroyed() {
        TabModelUtils.runOnTabStateInitialized(mTabModelSelector, mTabModelSelectorCallback);
        verify(mTabModelSelector).addObserver(mTabModelSelectorObserverCaptor.capture());
        verify(mTabModelSelector, never())
                .removeObserver(eq(mTabModelSelectorObserverCaptor.getValue()));
        mTabModelSelector.destroy();
        verify(mTabModelSelector).removeObserver(eq(mTabModelSelectorObserverCaptor.getValue()));
    }

    private final SettableMonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier =
            ObservableSuppliers.createMonotonic();

    @Test
    public void testOnInitializedTabModelSelector_AlreadyInit() {
        mTabModelSelector.markTabStateInitialized();
        mTabModelSelectorSupplier.set(mTabModelSelector);
        TabModelUtils.onInitializedTabModelSelector(mTabModelSelectorSupplier)
                .onAvailable(mTabModelSelectorCallback);
        shadowOf(getMainLooper()).idle();
        verify(mTabModelSelectorCallback).onResult(any());
    }

    @Test
    public void testOnInitializedTabModelSelector_LateSet() {
        mTabModelSelector.markTabStateInitialized();
        TabModelUtils.onInitializedTabModelSelector(mTabModelSelectorSupplier)
                .onAvailable(mTabModelSelectorCallback);
        mTabModelSelectorSupplier.set(mTabModelSelector);
        shadowOf(getMainLooper()).idle();
        verify(mTabModelSelectorCallback).onResult(any());
    }

    @Test
    public void testOnInitializedTabModelSelector_LateInit() {
        TabModelUtils.onInitializedTabModelSelector(mTabModelSelectorSupplier)
                .onAvailable(mTabModelSelectorCallback);
        mTabModelSelectorSupplier.set(mTabModelSelector);
        mTabModelSelector.markTabStateInitialized();
        shadowOf(getMainLooper()).idle();
        verify(mTabModelSelectorCallback).onResult(any());
    }

    @Test
    public void testOnInitializedTabModelSelector_BothLate() {
        mTabModelSelectorSupplier.set(mTabModelSelector);
        TabModelUtils.onInitializedTabModelSelector(mTabModelSelectorSupplier)
                .onAvailable(mTabModelSelectorCallback);
        mTabModelSelector.markTabStateInitialized();
        shadowOf(getMainLooper()).idle();
        verify(mTabModelSelectorCallback).onResult(any());
    }

    @After
    public void tearDown() {
        ArchivedTabModelSelectorHolder.setInstanceFn(/* archivedTabModelSelectorFn= */ null);
    }

    @Test
    public void testGetTabModelByTab() {
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());
        TabModel tabModel = TabModelUtils.getTabModelByTab(mTab);
        assertEquals(mTabModelSelector.getCurrentModel(), tabModel);
    }

    @Test
    public void testGetTabModelByTab_Archived() {
        ArchivedTabModelSelectorHolder.setInstanceFn((profile) -> mArchivedTabModelSelector);
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());
        TabModel tabModel = TabModelUtils.getTabModelByTab(mArchivedTab);
        assertEquals(mArchivedTabModelSelector.getCurrentModel(), tabModel);
    }

    @Test
    public void testGetTabModelByTab_ArchivedNullFn() {
        ArchivedTabModelSelectorHolder.setInstanceFn(/* archivedTabModelSelectorFn= */ null);
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());
        TabModel tabModel = TabModelUtils.getTabModelByTab(mArchivedTab);
        assertEquals(mTabModelSelector.getCurrentModel(), tabModel);
    }

    @Test
    public void testGetTabModelByTab_ArchivedFnReturnsNull() {
        ArchivedTabModelSelectorHolder.setInstanceFn((profile) -> null);
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());
        TabModel tabModel = TabModelUtils.getTabModelByTab(mArchivedTab);
        assertEquals(mTabModelSelector.getCurrentModel(), tabModel);
    }

    @Test
    public void testHasUnpinnedTabs() {
        assertTrue(TabModelUtils.hasUnpinnedTabs(mTabModel));
        when(mTab.getIsPinned()).thenReturn(true);
        assertFalse(TabModelUtils.hasUnpinnedTabs(mTabModel));
    }

    @Test
    public void testGetUnpinnedTabs() {
        Tab unpinnedTab = mock(Tab.class);
        when(unpinnedTab.getId()).thenReturn(10);
        when(unpinnedTab.getIsPinned()).thenReturn(false);
        when(mTab.getIsPinned()).thenReturn(true);
        mTabModel.addTab(
                unpinnedTab,
                TabList.INVALID_TAB_INDEX,
                TabLaunchType.FROM_LINK,
                TabCreationState.LIVE_IN_BACKGROUND);

        List<Tab> unpinnedOnly = TabModelUtils.getUnpinnedTabs(mTabModel);
        assertEquals(List.of(unpinnedTab), unpinnedOnly);
    }

    @Test
    public void testSelectRelativeTab_skipsCollapsedGroups() {
        TabGroupId collapsedGroup1 = TabGroupId.generateNew();
        TabGroupId collapsedGroup2 = TabGroupId.generateNew();
        TabGroupId collapsedGroup3 = TabGroupId.generateNew();
        TabGroupId expandedGroup = TabGroupId.generateNew();

        // Layout: [0: collapsed1, 1: ungrouped, 2: collapsed2, 3: collapsed2, 4: expanded,
        //          5: expanded, 6: ungrouped, 7: collapsed3]
        TabModel tabModel =
                setUpMockTabModel(
                        new TabGroupId[] {
                            collapsedGroup1,
                            null,
                            collapsedGroup2,
                            collapsedGroup2,
                            expandedGroup,
                            expandedGroup,
                            null,
                            collapsedGroup3
                        },
                        List.of(collapsedGroup1, collapsedGroup2, collapsedGroup3));

        // Forward from 1 skips collapsed2 (2, 3) with a single collapsed-state query and lands on
        // expanded group tab 4.
        when(tabModel.index()).thenReturn(1);
        assertSelectsRelativeTab(tabModel, /* forward= */ true, 4);
        verify(tabModel, times(1)).getTabGroupCollapsed(collapsedGroup2);

        // Forward from 4 steps within the multi-tab expanded group to 5.
        when(tabModel.index()).thenReturn(4);
        assertSelectsRelativeTab(tabModel, /* forward= */ true, 5);

        // Forward from 5 leaves the expanded group to ungrouped tab 6.
        when(tabModel.index()).thenReturn(5);
        assertSelectsRelativeTab(tabModel, /* forward= */ true, 6);

        // Forward from 6 wraps past adjacent collapsed groups (7: collapsed3, 0: collapsed1) to 1.
        when(tabModel.index()).thenReturn(6);
        assertSelectsRelativeTab(tabModel, /* forward= */ true, 1);

        // Backward from 5 steps within the multi-tab expanded group to 4.
        when(tabModel.index()).thenReturn(5);
        assertSelectsRelativeTab(tabModel, /* forward= */ false, 4);

        // Backward from 4 skips collapsed2 (3, 2) with a single query and lands on index 1.
        when(tabModel.index()).thenReturn(4);
        assertSelectsRelativeTab(tabModel, /* forward= */ false, 1);
        verify(tabModel, times(1)).getTabGroupCollapsed(collapsedGroup2);

        // Backward from 1 wraps past adjacent collapsed groups (0: collapsed1, 7: collapsed3) to 6.
        when(tabModel.index()).thenReturn(1);
        assertSelectsRelativeTab(tabModel, /* forward= */ false, 6);
    }

    @Test
    public void testSelectRelativeTab_onlyCurrentTabUncollapsed_noOps() {
        TabGroupId collapsedGroup = TabGroupId.generateNew();
        TabModel tabModel =
                setUpMockTabModel(
                        new TabGroupId[] {null, collapsedGroup, collapsedGroup},
                        List.of(collapsedGroup));
        when(tabModel.index()).thenReturn(0);

        assertSelectRelativeTabNoOp(tabModel, /* forward= */ true);
        assertSelectRelativeTabNoOp(tabModel, /* forward= */ false);
    }

    @Test
    public void testSelectRelativeTab_currentTabCollapsed_selectsUncollapsedTab() {
        TabGroupId collapsedGroup = TabGroupId.generateNew();
        TabModel tabModel =
                setUpMockTabModel(
                        new TabGroupId[] {null, collapsedGroup, collapsedGroup},
                        List.of(collapsedGroup));
        when(tabModel.index()).thenReturn(1);

        assertSelectsRelativeTab(tabModel, /* forward= */ true, 0);
        assertSelectsRelativeTab(tabModel, /* forward= */ false, 0);
    }

    @Test
    public void testSelectRelativeTab_skipsNullTab() {
        TabModel tabModel = setUpMockTabModel(new TabGroupId[] {null, null, null}, List.of());
        when(tabModel.getTabAt(1)).thenReturn(null);

        when(tabModel.index()).thenReturn(0);
        assertSelectsRelativeTab(tabModel, /* forward= */ true, 2);

        when(tabModel.index()).thenReturn(2);
        assertSelectsRelativeTab(tabModel, /* forward= */ false, 0);

        // When the only other slot is null, both directions are no-ops.
        TabModel onlyOtherSlotNull = setUpMockTabModel(new TabGroupId[] {null, null}, List.of());
        when(onlyOtherSlotNull.getTabAt(1)).thenReturn(null);
        when(onlyOtherSlotNull.index()).thenReturn(0);
        assertSelectRelativeTabNoOp(onlyOtherSlotNull, /* forward= */ true);
        assertSelectRelativeTabNoOp(onlyOtherSlotNull, /* forward= */ false);
    }

    @Test
    public void testSelectRelativeTab_allTabsCollapsed_noOps() {
        TabGroupId collapsedGroup = TabGroupId.generateNew();
        TabModel tabModel =
                setUpMockTabModel(
                        new TabGroupId[] {collapsedGroup, collapsedGroup}, List.of(collapsedGroup));
        when(tabModel.index()).thenReturn(0);

        assertSelectRelativeTabNoOp(tabModel, /* forward= */ true);
        verify(tabModel, times(1)).getTabGroupCollapsed(collapsedGroup);
        assertSelectRelativeTabNoOp(tabModel, /* forward= */ false);
        verify(tabModel, times(1)).getTabGroupCollapsed(collapsedGroup);
    }

    @Test
    public void testSelectRelativeTab_outOfBoundsActiveIndex_noOps() {
        TabGroupId collapsedGroup = TabGroupId.generateNew();
        TabModel tabModel =
                setUpMockTabModel(
                        new TabGroupId[] {collapsedGroup, collapsedGroup}, List.of(collapsedGroup));

        for (int outOfBoundsIndex : new int[] {TabList.INVALID_TAB_INDEX, -2, 2}) {
            when(tabModel.index()).thenReturn(outOfBoundsIndex);
            assertSelectRelativeTabNoOp(tabModel, /* forward= */ true);
            assertSelectRelativeTabNoOp(tabModel, /* forward= */ false);
        }
    }

    @Test
    public void testSelectRelativeTab_emptyModel_noOps() {
        TabModel tabModel = setUpMockTabModel(new TabGroupId[0], List.of());
        when(tabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);

        assertSelectRelativeTabNoOp(tabModel, /* forward= */ true);
        verify(tabModel, never()).index();
        assertSelectRelativeTabNoOp(tabModel, /* forward= */ false);
        verify(tabModel, never()).index();
    }

    @Test
    public void testSelectRelativeTab_singleTab_noOps() {
        TabModel tabModel = setUpMockTabModel(new TabGroupId[] {null}, List.of());
        when(tabModel.index()).thenReturn(0);

        assertSelectRelativeTabNoOp(tabModel, /* forward= */ true);
        verify(tabModel, never()).index();
        assertSelectRelativeTabNoOp(tabModel, /* forward= */ false);
        verify(tabModel, never()).index();
    }

    @Test
    public void testSelectTabByVisibleIndex_skipsCollapsedGroups() {
        TabGroupId collapsedGroup1 = TabGroupId.generateNew();
        TabGroupId collapsedGroup2 = TabGroupId.generateNew();
        TabGroupId expandedGroup = TabGroupId.generateNew();

        // Layout: [0: collapsed1, 1: collapsed1, 2: ungrouped, 3: collapsed2, 4: expanded,
        //          5: expanded, 6: ungrouped]
        // Non-collapsed tabs are at model indices 2, 4, 5, 6.
        TabModel tabModel =
                setUpMockTabModel(
                        new TabGroupId[] {
                            collapsedGroup1,
                            collapsedGroup1,
                            null,
                            collapsedGroup2,
                            expandedGroup,
                            expandedGroup,
                            null
                        },
                        List.of(collapsedGroup1, collapsedGroup2));

        assertSelectsTabByVisibleIndex(tabModel, 0, 2);
        verify(tabModel, times(1)).getTabGroupCollapsed(collapsedGroup1);

        assertSelectsTabByVisibleIndex(tabModel, 1, 4);
        assertSelectsTabByVisibleIndex(tabModel, 2, 5);
        verify(tabModel, times(1)).getTabGroupCollapsed(expandedGroup);

        assertSelectsTabByVisibleIndex(tabModel, 3, 6);
    }

    @Test
    public void testSelectTabByVisibleIndex_skipsNullTab() {
        TabModel tabModel = setUpMockTabModel(new TabGroupId[] {null, null, null}, List.of());
        when(tabModel.getTabAt(1)).thenReturn(null);

        assertSelectsTabByVisibleIndex(tabModel, 0, 0);
        assertSelectsTabByVisibleIndex(tabModel, 1, 2);
        assertSelectTabByVisibleIndexNoOp(tabModel, 2);
    }

    @Test
    public void testSelectTabByVisibleIndex_outOfRange_noOps() {
        TabGroupId collapsedGroup = TabGroupId.generateNew();
        // 1 non-collapsed tab out of 3 total.
        TabModel tabModel =
                setUpMockTabModel(
                        new TabGroupId[] {collapsedGroup, null, collapsedGroup},
                        List.of(collapsedGroup));

        assertSelectTabByVisibleIndexNoOp(tabModel, 1);
        assertSelectTabByVisibleIndexNoOp(tabModel, 3);
        assertSelectTabByVisibleIndexNoOp(tabModel, TabList.INVALID_TAB_INDEX);
    }

    @Test
    public void testSelectTabByVisibleIndex_emptyModel_noOps() {
        TabModel tabModel = setUpMockTabModel(new TabGroupId[0], List.of());
        assertSelectTabByVisibleIndexNoOp(tabModel, 0);
    }

    @Test
    public void testSelectTabByVisibleIndex_allTabsCollapsed_noOps() {
        TabGroupId collapsedGroup = TabGroupId.generateNew();
        TabModel tabModel =
                setUpMockTabModel(
                        new TabGroupId[] {collapsedGroup, collapsedGroup}, List.of(collapsedGroup));

        assertSelectTabByVisibleIndexNoOp(tabModel, 0);
        verify(tabModel, times(1)).getTabGroupCollapsed(collapsedGroup);
    }

    @Test
    public void testSelectLastTab_skipsCollapsedGroups() {
        TabGroupId collapsedGroup = TabGroupId.generateNew();
        TabGroupId expandedGroup = TabGroupId.generateNew();

        // Layout: [0: ungrouped, 1: expanded, 2: collapsed, 3: collapsed]
        TabModel tabModel =
                setUpMockTabModel(
                        new TabGroupId[] {null, expandedGroup, collapsedGroup, collapsedGroup},
                        List.of(collapsedGroup));

        assertSelectsLastTab(tabModel, 1);
        verify(tabModel, times(1)).getTabGroupCollapsed(collapsedGroup);
    }

    @Test
    public void testSelectLastTab_skipsNullTab() {
        TabModel tabModel = setUpMockTabModel(new TabGroupId[] {null, null, null}, List.of());
        when(tabModel.getTabAt(2)).thenReturn(null);
        assertSelectsLastTab(tabModel, 1);

        TabModel allNullModel = setUpMockTabModel(new TabGroupId[] {null, null}, List.of());
        when(allNullModel.getTabAt(0)).thenReturn(null);
        when(allNullModel.getTabAt(1)).thenReturn(null);
        assertSelectLastTabNoOp(allNullModel);
    }

    @Test
    public void testSelectLastTab_singleTab_selectsIndexZero() {
        TabModel tabModel = setUpMockTabModel(new TabGroupId[] {null}, List.of());
        assertSelectsLastTab(tabModel, 0);
    }

    @Test
    public void testSelectLastTab_emptyModel_noOps() {
        TabModel tabModel = setUpMockTabModel(new TabGroupId[0], List.of());
        assertSelectLastTabNoOp(tabModel);
    }

    @Test
    public void testSelectLastTab_allTabsCollapsed_noOps() {
        TabGroupId collapsedGroup = TabGroupId.generateNew();
        TabModel tabModel =
                setUpMockTabModel(
                        new TabGroupId[] {collapsedGroup, collapsedGroup}, List.of(collapsedGroup));

        assertSelectLastTabNoOp(tabModel);
        verify(tabModel, times(1)).getTabGroupCollapsed(collapsedGroup);
    }

    private static TabModel setUpMockTabModel(
            TabGroupId[] tabGroupIds, List<TabGroupId> collapsedGroups) {
        TabModel tabModel = mock(TabModel.class);
        when(tabModel.getCount()).thenReturn(tabGroupIds.length);
        for (int i = 0; i < tabGroupIds.length; i++) {
            Tab tab = mock(Tab.class);
            when(tab.getTabGroupId()).thenReturn(tabGroupIds[i]);
            when(tabModel.getTabAt(i)).thenReturn(tab);
        }
        for (TabGroupId groupId : collapsedGroups) {
            when(tabModel.getTabGroupCollapsed(groupId)).thenReturn(true);
        }
        return tabModel;
    }

    private static void assertSelectsRelativeTab(
            TabModel tabModel, boolean forward, int expectedIndex) {
        clearInvocations(tabModel);
        TabModelUtils.selectRelativeTab(tabModel, forward);
        verify(tabModel).setIndex(expectedIndex, TabSelectionType.FROM_USER);
    }

    private static void assertSelectRelativeTabNoOp(TabModel tabModel, boolean forward) {
        clearInvocations(tabModel);
        TabModelUtils.selectRelativeTab(tabModel, forward);
        verify(tabModel, never()).setIndex(anyInt(), anyInt());
    }

    private static void assertSelectsTabByVisibleIndex(
            TabModel tabModel, int targetVisibleIndex, int expectedIndex) {
        clearInvocations(tabModel);
        TabModelUtils.selectTabByVisibleIndex(tabModel, targetVisibleIndex);
        verify(tabModel).setIndex(expectedIndex, TabSelectionType.FROM_USER);
    }

    private static void assertSelectTabByVisibleIndexNoOp(
            TabModel tabModel, int targetVisibleIndex) {
        clearInvocations(tabModel);
        TabModelUtils.selectTabByVisibleIndex(tabModel, targetVisibleIndex);
        verify(tabModel, never()).setIndex(anyInt(), anyInt());
    }

    private static void assertSelectsLastTab(TabModel tabModel, int expectedIndex) {
        clearInvocations(tabModel);
        TabModelUtils.selectLastTab(tabModel);
        verify(tabModel).setIndex(expectedIndex, TabSelectionType.FROM_USER);
    }

    private static void assertSelectLastTabNoOp(TabModel tabModel) {
        clearInvocations(tabModel);
        TabModelUtils.selectLastTab(tabModel);
        verify(tabModel, never()).setIndex(anyInt(), anyInt());
    }
}
