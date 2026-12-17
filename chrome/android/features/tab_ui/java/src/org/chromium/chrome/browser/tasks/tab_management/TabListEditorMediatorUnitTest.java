// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyList;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.ItemPickerSelectionHandler;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.NavigationProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.ResetHandler;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.TabActionState;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate.SelectionObserver;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Objects;
import java.util.Set;

/** Unit tests for {@link TabListEditorMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class TabListEditorMediatorUnitTest {
    private static final TabListEditorItemSelectionId TAB_ID_1 =
            TabListEditorItemSelectionId.createTabId(1);
    private static final TabListEditorItemSelectionId TAB_ID_2 =
            TabListEditorItemSelectionId.createTabId(2);
    private static final int APP_HEADER_HEIGHT = 10;
    private static final int TOP_INSET = 64;
    private static final int RESET_TOP_INSET = 0;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private DesktopWindowStateManager mDesktopWindowStateManager;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;
    @Mock private SelectionDelegate<TabListEditorItemSelectionId> mSelectionDelegate;
    @Mock private TabListCoordinator mTabListCoordinator;
    @Mock private ResetHandler mResetHandler;
    @Mock private TabModel mTabModel;
    @Mock private Profile mProfile;
    @Mock private NavigationProvider mNavigationProvider;
    @Mock private SnackbarManager mSnackbarManager;

    private final SettableNonNullObservableSupplier<Boolean> mEnableDoneButtonSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();
    private final ItemPickerSelectionHandler mItemPickerSelectionHandler =
            new ItemPickerSelectionHandler() {
                @Override
                public NonNullObservableSupplier<Boolean> getEnableDoneButtonSupplier() {
                    return mEnableDoneButtonSupplier;
                }

                @Override
                public void onSelectionStateChange(
                        Set<TabListEditorItemSelectionId> selectedItems) {
                    mEnableDoneButtonSupplier.set(
                            !Objects.equals(mInitialSelectedItems, selectedItems));
                }

                @Override
                public void finishSelection(List<TabListEditorItemSelectionId> selectedItems) {}
            };

    private Context mContext;
    private TabListEditorLayout mTabListEditorLayout;
    private PropertyModel mModel;
    private TabListEditorMediator mMediator;
    private MonotonicObservableSupplier<TabModel> mTabModelSupplier;

    @Captor
    private ArgumentCaptor<SelectionObserver<TabListEditorItemSelectionId>>
            mSelectionObserverCaptor;

    @Captor private ArgumentCaptor<TabModelObserver> mTabModelObserverCaptor;
    @Captor private ArgumentCaptor<EdgeToEdgePadAdjuster> mEdgeToEdgePadAdjusterCaptor;

    private Set<TabListEditorItemSelectionId> mInitialSelectedItems;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mTabModelSupplier = ObservableSuppliers.createNonNull(mTabModel);
        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);

        when(mTabModel.isIncognito()).thenReturn(false);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mProfile.isOffTheRecord()).thenReturn(false);
        mTabListEditorLayout =
                (TabListEditorLayout)
                        LayoutInflater.from(mContext)
                                .inflate(R.layout.tab_list_editor_layout, /* root= */ null);
        mModel = new PropertyModel.Builder(TabListEditorProperties.ALL_KEYS).build();

        setupMediator(TabListEditorCreationMode.FULL_SCREEN, TabListLayoutType.FLAT);
    }

    // Mockito.reset() has a generic varargs parameter.
    @SuppressWarnings("unchecked")
    private void setupMediator(
            @TabListEditorCreationMode int mode, @TabListLayoutType int layoutType) {
        if (mMediator != null) {
            mMediator.destroy();
        }
        mModel = new PropertyModel.Builder(TabListEditorProperties.ALL_KEYS).build();
        reset(mSelectionDelegate, mEdgeToEdgeController);

        ItemPickerSelectionHandler itemPickerSelectionHandler =
                mode == TabListEditorCreationMode.ITEM_PICKER ? mItemPickerSelectionHandler : null;

        mMediator =
                new TabListEditorMediator(
                        mContext,
                        mTabModelSupplier,
                        mModel,
                        mSelectionDelegate,
                        layoutType,
                        mSnackbarManager,
                        /* bottomSheetController= */ null,
                        mTabListEditorLayout,
                        TabActionState.SELECTABLE,
                        mDesktopWindowStateManager,
                        mEdgeToEdgeSupplier,
                        mode,
                        itemPickerSelectionHandler);
        mMediator.initializeWithTabListCoordinator(mTabListCoordinator, mResetHandler);
        mMediator.setNavigationProvider(mNavigationProvider);

        // Verify times(1) is correct because we reset the mock first.
        verify(mSelectionDelegate, times(1)).addObserver(mSelectionObserverCaptor.capture());
        verify(mEdgeToEdgeController, times(1))
                .registerAdjuster(mEdgeToEdgePadAdjusterCaptor.capture());
    }

    private void triggerSelection(Set<TabListEditorItemSelectionId> selectedItems) {
        mSelectionObserverCaptor.getValue().onSelectionStateChange(List.copyOf(selectedItems));
    }

    @After
    public void tearDown() {
        mMediator.destroy();
    }

    @Test
    public void testTopMarginOnAppHeaderStateChange() {
        AppHeaderState state = mock(AppHeaderState.class);
        when(state.getAppHeaderHeight()).thenReturn(APP_HEADER_HEIGHT);

        mMediator.onAppHeaderStateChanged(state);

        assertEquals(APP_HEADER_HEIGHT, mModel.get(TabListEditorProperties.TOP_MARGIN));
    }

    @Test
    public void testTopMarginOnEdgeToEdgeTopInsetChange() {
        EdgeToEdgeController newController = mock(EdgeToEdgeController.class);
        mEdgeToEdgeSupplier.set(newController);
        verify(mEdgeToEdgeController).unregisterAdjuster(mEdgeToEdgePadAdjusterCaptor.getValue());
        verify(newController).registerAdjuster(mEdgeToEdgePadAdjusterCaptor.capture());

        mEdgeToEdgePadAdjusterCaptor.getValue().overrideTopInset(TOP_INSET);
        assertEquals(TOP_INSET, mModel.get(TabListEditorProperties.TOP_MARGIN));

        AppHeaderState state = mock(AppHeaderState.class);
        when(state.getAppHeaderHeight()).thenReturn(APP_HEADER_HEIGHT);
        mMediator.onAppHeaderStateChanged(state);
        assertEquals(TOP_INSET + APP_HEADER_HEIGHT, mModel.get(TabListEditorProperties.TOP_MARGIN));

        mEdgeToEdgePadAdjusterCaptor.getValue().overrideTopInset(RESET_TOP_INSET);
        assertEquals(APP_HEADER_HEIGHT, mModel.get(TabListEditorProperties.TOP_MARGIN));

        mMediator.destroy();
        verify(newController).unregisterAdjuster(mEdgeToEdgePadAdjusterCaptor.getValue());
        assertFalse(mEdgeToEdgeSupplier.hasObservers());
    }

    @Test
    public void testSelectTabs() {
        Set<TabListEditorItemSelectionId> itemIds =
                Set.of(TabListEditorItemSelectionId.createTabId(1));
        mMediator.selectTabs(itemIds);
        verify(mSelectionDelegate).setSelectedItems(itemIds);
        verify(mResetHandler).resetWithListOfTabs(anyList(), eq(null), eq(null), eq(true));
    }

    @Test
    public void testSelectAll_GroupedLayout_usesTabGroupIdForGroups() {
        setupMediator(TabListEditorCreationMode.FULL_SCREEN, TabListLayoutType.GROUPED);
        TabGroupId groupId = TabGroupId.generateNew();
        Tab ungroupedTab = mock(Tab.class);
        when(ungroupedTab.getId()).thenReturn(1);
        Tab groupedTab = mock(Tab.class);
        when(groupedTab.getId()).thenReturn(2);
        when(groupedTab.getTabGroupId()).thenReturn(groupId);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(new HashSet<>());

        mMediator.show(
                List.of(ungroupedTab, groupedTab), List.of(), /* recyclerViewPosition= */ null);
        mMediator.selectAll();

        verify(mSelectionDelegate)
                .setSelectedItems(
                        Set.of(
                                TabListEditorItemSelectionId.createTabId(1),
                                TabListEditorItemSelectionId.createTabGroupId(groupId)));
    }

    @Test
    public void testSelectAll_FlatLayout_usesTabIdForGroupedTabs() {
        TabGroupId groupId = TabGroupId.generateNew();
        Tab groupedTab = mock(Tab.class);
        when(groupedTab.getId()).thenReturn(2);
        when(groupedTab.getTabGroupId()).thenReturn(groupId);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(new HashSet<>());

        mMediator.show(List.of(groupedTab), List.of(), /* recyclerViewPosition= */ null);
        mMediator.selectAll();

        verify(mSelectionDelegate)
                .setSelectedItems(Set.of(TabListEditorItemSelectionId.createTabId(2)));
    }

    @Test
    public void testShow_ClearsPreviousSelection() {
        mMediator.show(new ArrayList<>(), new ArrayList<>(), /* recyclerViewPosition= */ null);

        InOrder inOrder = inOrder(mSelectionDelegate, mResetHandler);
        inOrder.verify(mSelectionDelegate).clearSelection();
        inOrder.verify(mResetHandler)
                .resetWithListOfTabs(anyList(), anyList(), eq(null), eq(false));
    }

    @Test
    public void testConfigureToolbar_NonItemPickerMode() {
        // Test in the default FULL_SCREEN mode.
        setupMediator(TabListEditorCreationMode.FULL_SCREEN, TabListLayoutType.FLAT);
        mMediator.show(new ArrayList<>(), new ArrayList<>(), /* recyclerViewPosition= */ null);

        assertFalse(mModel.get(TabListEditorProperties.DONE_BUTTON_VISIBILITY));
        assertFalse(mModel.get(TabListEditorProperties.IS_DONE_BUTTON_ENABLED));
    }

    @Test
    public void testItemPicker_DifferentSelection() {
        setupMediator(TabListEditorCreationMode.ITEM_PICKER, TabListLayoutType.FLAT);
        mMediator.show(new ArrayList<>(), new ArrayList<>(), /* recyclerViewPosition= */ null);

        assertTrue(mModel.get(TabListEditorProperties.DONE_BUTTON_VISIBILITY));
        assertFalse(mModel.get(TabListEditorProperties.IS_DONE_BUTTON_ENABLED));

        // Initial selection contains a tab.
        mInitialSelectedItems = Set.of(TAB_ID_1);
        mMediator.selectTabs(mInitialSelectedItems);

        // Mock current selection contains different tab.
        Set<TabListEditorItemSelectionId> currentSelection = Set.of(TAB_ID_2);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(currentSelection);

        triggerSelection(currentSelection);

        assertTrue(mModel.get(TabListEditorProperties.DONE_BUTTON_VISIBILITY));
        assertTrue(mModel.get(TabListEditorProperties.IS_DONE_BUTTON_ENABLED));
    }

    @Test
    public void testSelection_SingleContext_CheckmarkSync() {
        setupMediator(TabListEditorCreationMode.ITEM_PICKER, TabListLayoutType.FLAT);

        PropertyModel model1 =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(TabProperties.TAB_ID, 1)
                        .with(TabProperties.IS_SELECTED, true)
                        .build();
        PropertyModel model2 =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(TabProperties.TAB_ID, 2)
                        .with(TabProperties.IS_SELECTED, false)
                        .build();

        TabListModel modelList = new TabListModel();
        modelList.add(new MVCListAdapter.ListItem(TabProperties.UiType.TAB, model1));
        modelList.add(new MVCListAdapter.ListItem(TabProperties.UiType.TAB, model2));
        when(mTabListCoordinator.getTabListModel()).thenReturn(modelList);

        triggerSelection(Set.of(TAB_ID_2));

        assertFalse(model1.get(TabProperties.IS_SELECTED));
        assertTrue(model2.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testWillCloseTabs_GoesBackWhenNotClosable() {
        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        mMediator.setTabActionState(TabActionState.SELECTABLE);
        observer.willCloseTabs(List.of(mock(Tab.class)), false, false);
        verify(mNavigationProvider).goBack();
    }

    @Test
    public void testWillCloseTabs_DoesNotGoBackWhenClosable() {
        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        mMediator.setTabActionState(TabActionState.CLOSABLE);
        observer.willCloseTabs(List.of(mock(Tab.class)), false, false);
        verify(mNavigationProvider, never()).goBack();
    }
}
