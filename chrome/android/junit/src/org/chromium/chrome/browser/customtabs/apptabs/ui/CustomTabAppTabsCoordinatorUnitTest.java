// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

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
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModel;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.RecyclerViewPosition;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.NavigationProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.TabListEditorController;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListItemOnClickListenerProvider;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Unit tests for {@link CustomTabAppTabsCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabAppTabsCoordinatorUnitTest {
    private static final int TAB_ID_1 = 10;
    private static final int TAB_ID_2 = 20;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private SnackbarManager mSnackbarManager;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private TabContentManager mTabContentManager;
    @Mock private CustomTabAppTabsMediator.Delegate mDelegate;
    @Mock private CustomTabAppTabModel mTabModel;
    @Mock private Tab mTab1;
    @Mock private Tab mTab2;
    @Mock private TabListEditorCoordinator mTabListEditorCoordinator;
    @Mock private TabListEditorController mTabListEditorController;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;

    @Captor private ArgumentCaptor<RecyclerViewPosition> mPositionCaptor;
    @Captor private ArgumentCaptor<NavigationProvider> mNavigationProviderCaptor;
    @Captor private ArgumentCaptor<TabListItemOnClickListenerProvider> mClickHandlerCaptor;

    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();
    private TestActivity mActivity;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        when(mTabListEditorCoordinator.getController()).thenReturn(mTabListEditorController);
        when(mTab1.getId()).thenReturn(TAB_ID_1);
        when(mTab2.getId()).thenReturn(TAB_ID_2);
    }

    /** Returns a coordinator over a snapshot of {@code tabs} that uses the mock editor. */
    private CustomTabAppTabsCoordinator createCoordinator(Tab... tabs) {
        List<Tab> tabList = Arrays.asList(tabs);
        when(mTabModel.getCount()).thenReturn(tabList.size());
        when(mTabModel.iterator()).thenAnswer(invocation -> tabList.iterator());
        for (Tab tab : tabList) {
            when(mTabModel.getTabById(tab.getId())).thenReturn(tab);
        }
        CustomTabAppTabsCoordinator coordinator =
                spy(
                        new CustomTabAppTabsCoordinator(
                                mActivity,
                                mSnackbarManager,
                                mModalDialogManager,
                                mEdgeToEdgeSupplier,
                                mTabContentManager,
                                mTabModel,
                                mDelegate));
        doReturn(mTabListEditorCoordinator).when(coordinator).createTabListEditorCoordinator(any());
        return coordinator;
    }

    private TabListItemOnClickListenerProvider captureClickHandler(
            CustomTabAppTabsCoordinator coordinator) {
        verify(coordinator).createTabListEditorCoordinator(mClickHandlerCaptor.capture());
        return mClickHandlerCaptor.getValue();
    }

    @Test
    public void show_showsTabsScrolledToNewest() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1, mTab2);

        coordinator.show();

        assertEquals(R.id.cct_app_tabs_root, coordinator.getView().getId());
        verify(mTabListEditorController)
                .show(
                        eq(List.of(mTab1, mTab2)),
                        eq(Collections.emptyList()),
                        mPositionCaptor.capture());
        assertEquals(1, mPositionCaptor.getValue().getPosition());
        assertEquals(0, mPositionCaptor.getValue().getOffset());
    }

    @Test
    public void show_emptySnapshot_showsEmptyStateWithoutScrolling() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator();

        coordinator.show();

        verify(mTabListEditorController)
                .show(eq(Collections.emptyList()), eq(Collections.emptyList()), isNull());
    }

    @Test
    public void show_closedLiveTab_isNotShown() {
        when(mTab1.isDestroyed()).thenReturn(true);
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1, mTab2);

        coordinator.show();

        verify(mTabListEditorController)
                .show(eq(List.of(mTab2)), eq(Collections.emptyList()), mPositionCaptor.capture());
        assertEquals(0, mPositionCaptor.getValue().getPosition());
    }

    @Test
    public void show_setsEmptyStateStringsBeforeShowing() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1);

        coordinator.show();

        InOrder order = inOrder(mTabListEditorCoordinator, mTabListEditorController);
        order.verify(mTabListEditorCoordinator)
                .overrideEmptyStateStrings(
                        R.string.tabswitcher_no_tabs_empty_state,
                        R.string.tabswitcher_no_tabs_open_to_visit_different_pages);
        order.verify(mTabListEditorController).show(any(), any(), any());
    }

    @Test
    public void show_replacesMultiSelectTitleAndDescriptionsAfterShowing() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1);

        coordinator.show();

        InOrder titleOrder = inOrder(mTabListEditorController);
        titleOrder.verify(mTabListEditorController).show(any(), any(), any());
        titleOrder
                .verify(mTabListEditorController)
                .setToolbarTitle(mActivity.getString(R.string.tab_switcher_button_label));
        InOrder descriptionOrder = inOrder(mTabListEditorController, mTabListEditorCoordinator);
        descriptionOrder.verify(mTabListEditorController).show(any(), any(), any());
        descriptionOrder
                .verify(mTabListEditorCoordinator)
                .overrideContentDescriptions(R.string.accessibility_tab_switcher, R.string.back);
    }

    @Test
    public void show_edgeToEdge_padsBottomInsetUntilDestroyed() {
        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1);

        coordinator.show();
        ShadowLooper.idleMainLooper();
        verify(mEdgeToEdgeController).registerAdjuster(any());

        coordinator.destroy();
        verify(mEdgeToEdgeController).unregisterAdjuster(any());
    }

    @Test
    public void tabCardClick_reportsPickedTab() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1, mTab2);
        coordinator.show();

        captureClickHandler(coordinator).onTabSelecting(TAB_ID_2);

        verify(mDelegate).onTabPicked(TAB_ID_2);
    }

    @Test
    public void clickHandler_flatLayout_hasNoTabGroupBehavior() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1);
        coordinator.show();

        TabListItemOnClickListenerProvider clickHandler = captureClickHandler(coordinator);
        PropertyModel model = new PropertyModel();
        assertNull(clickHandler.onTabGroupClicked(TabGroupId.generateNew()));
        assertNull(clickHandler.onTabGroupClicked("sync_id"));
        assertNull(clickHandler.isTabGroupSelected(mTab1, model));
        assertNull(clickHandler.getTabGroupActionButtonData(mTab1, model, () -> null));
    }

    @Test
    public void toolbarBack_dismisses() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1);
        coordinator.show();
        verify(mTabListEditorController).setNavigationProvider(mNavigationProviderCaptor.capture());

        mNavigationProviderCaptor.getValue().goBack();

        verify(mDelegate).onDismissed();
    }

    @Test
    public void handleBackPressed_dismisses() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1);
        coordinator.show();

        assertTrue(coordinator.handleBackPressed());

        verify(mDelegate).onDismissed();
    }

    @Test
    public void handleBackPressed_afterDestroy_isNotHandled() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1);
        coordinator.destroy();

        assertFalse(coordinator.handleBackPressed());

        verify(mDelegate, never()).onDismissed();
    }

    @Test
    public void destroy_visibleEditor_hidesAndDestroysEditorBeforeModel() {
        when(mTabListEditorController.isVisible()).thenReturn(true);
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1);
        coordinator.show();

        coordinator.destroy();

        InOrder order = inOrder(mTabListEditorController, mTabListEditorCoordinator, mTabModel);
        order.verify(mTabListEditorController).hide();
        order.verify(mTabListEditorCoordinator).destroy();
        order.verify(mTabModel).destroy();
    }

    @Test
    public void destroy_hiddenEditor_skipsHide() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1);
        coordinator.show();

        coordinator.destroy();

        verify(mTabListEditorController, never()).hide();
        verify(mTabListEditorCoordinator).destroy();
        verify(mTabModel).destroy();
    }

    @Test
    public void destroy_beforeShow_destroysModel() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1);

        coordinator.destroy();

        verify(coordinator, never()).createTabListEditorCoordinator(any());
        verify(mTabModel).destroy();
    }

    @Test
    public void destroy_alreadyDestroyed_isNoOp() {
        CustomTabAppTabsCoordinator coordinator = createCoordinator(mTab1);
        coordinator.show();
        coordinator.destroy();

        coordinator.destroy();

        verify(mTabListEditorCoordinator).destroy();
        verify(mTabModel).destroy();
    }
}
