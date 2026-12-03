// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.hub;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.RETURNS_SELF;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Intent;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.FrameLayout.LayoutParams;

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
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButtonCoordinator;
import org.chromium.chrome.browser.ui.actions.button.DisplayButtonData;
import org.chromium.chrome.browser.ui.actions.button.FullButtonData;
import org.chromium.chrome.browser.ui.bottombar.BottomBarHostManager;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.ParentOverrideSlot;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityClient;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController.MenuOrKeyboardActionHandler;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;

/** Unit tests for {@link HubManagerImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HubManagerImplUnitTest {
    private static final int TAB_ID = 8;
    private static final int TOP_INSET = 64;
    private static final int STATUS_INDICATOR_HEIGHT = 20;
    private static final int RESET_TOP_INSET = 0;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BackPressManager mBackPressManager;
    @Mock private Tab mTab;
    @Mock private Pane mTabSwitcherPane;
    @Mock private MenuOrKeyboardActionHandler mTabSwitcherMenuOrKeyboardActionHandler;
    @Mock private Pane mIncognitoTabSwitcherPane;
    @Mock private MenuOrKeyboardActionHandler mIncognitoTabSwitcherMenuOrKeyboardActionHandler;
    @Mock private HubLayoutController mHubLayoutController;
    @Mock private MenuOrKeyboardActionController mMenuOrKeyboardActionController;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private MenuButtonCoordinator mMenuButtonCoordinator;
    @Mock private HubShowPaneHelper mHubShowPaneHelper;
    @Mock private DisplayButtonData mReferenceButtonData;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private Profile mProfile;
    @Mock private Tracker mTracker;
    @Mock private SearchActivityClient mSearchActivityClient;
    @Mock private BottomBarHostManager mBottomBarHostManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;

    @Captor private ArgumentCaptor<NonNullObservableSupplier<Integer>> mMarginSupplierCaptor;
    @Captor private ArgumentCaptor<EdgeToEdgePadAdjuster> mEdgeToEdgePadAdjusterCaptor;
    @Captor private ArgumentCaptor<MenuOrKeyboardActionHandler> mMenuActionHandlerCaptor;

    private final ViewGroup mTabSwitcherPaneView =
            new FrameLayout(ContextUtils.getApplicationContext());
    private final ViewGroup mIncognitoTabSwitcherPaneView =
            new FrameLayout(ContextUtils.getApplicationContext());

    private final MonotonicObservableSupplier<Integer> mPreviousLayoutTypeSupplier =
            ObservableSuppliers.alwaysNull();
    private final SettableNullableObservableSupplier<Tab> mTabSupplier =
            ObservableSuppliers.createNullable();
    private SettableMonotonicObservableSupplier<DisplayButtonData> mReferenceButtonDataSupplier;
    private final SettableMonotonicObservableSupplier<FullButtonData> mActionButtonDataSupplier =
            ObservableSuppliers.createMonotonic();
    private final OneshotSupplierImpl<ProfileProvider> mProfileProviderSupplier =
            new OneshotSupplierImpl<>();
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();

    private ActivityController<TestActivity> mActivityController;
    private Activity mActivity;
    private FrameLayout mRootView;

    @Before
    public void setUp() {
        TrackerFactory.setTrackerForTests(mTracker);
        mReferenceButtonDataSupplier = ObservableSuppliers.createMonotonic(mReferenceButtonData);
        mProfileProviderSupplier.set(mProfileProvider);
        when(mTabSwitcherPane.getPaneId()).thenReturn(PaneId.TAB_SWITCHER);
        when(mTabSwitcherPane.getColorScheme()).thenReturn(HubColorScheme.DEFAULT);
        when(mTabSwitcherPane.getReferenceButtonDataSupplier())
                .thenReturn(mReferenceButtonDataSupplier);
        when(mTabSwitcherPane.getHubSearchEnabledStateSupplier())
                .thenReturn(ObservableSuppliers.alwaysTrue());
        when(mTabSwitcherPane.getActionButtonDataSupplier()).thenReturn(mActionButtonDataSupplier);
        when(mTabSwitcherPane.getRootView()).thenReturn(mTabSwitcherPaneView);
        when(mTabSwitcherPane.getMenuOrKeyboardActionHandler())
                .thenReturn(mTabSwitcherMenuOrKeyboardActionHandler);
        when(mTabSwitcherPane.getHubSearchBoxVisibilitySupplier())
                .thenReturn(ObservableSuppliers.alwaysTrue());
        when(mIncognitoTabSwitcherPane.getPaneId()).thenReturn(PaneId.INCOGNITO_TAB_SWITCHER);
        when(mIncognitoTabSwitcherPane.getColorScheme()).thenReturn(HubColorScheme.INCOGNITO);
        when(mIncognitoTabSwitcherPane.getReferenceButtonDataSupplier())
                .thenReturn(mReferenceButtonDataSupplier);
        when(mIncognitoTabSwitcherPane.getHubSearchEnabledStateSupplier())
                .thenReturn(ObservableSuppliers.alwaysTrue());
        when(mIncognitoTabSwitcherPane.getActionButtonDataSupplier())
                .thenReturn(mActionButtonDataSupplier);
        when(mIncognitoTabSwitcherPane.getRootView()).thenReturn(mIncognitoTabSwitcherPaneView);
        when(mIncognitoTabSwitcherPane.getMenuOrKeyboardActionHandler())
                .thenReturn(mIncognitoTabSwitcherMenuOrKeyboardActionHandler);
        when(mIncognitoTabSwitcherPane.getHubSearchBoxVisibilitySupplier())
                .thenReturn(ObservableSuppliers.alwaysTrue());

        when(mHubLayoutController.getPreviousLayoutTypeSupplier())
                .thenReturn(mPreviousLayoutTypeSupplier);
        when(mHubLayoutController.getIsAnimatingSupplier())
                .thenReturn(ObservableSuppliers.alwaysFalse());
        when(mHubLayoutController.getIsHidingSupplier())
                .thenReturn(ObservableSuppliers.alwaysFalse());

        when(mTab.getId()).thenReturn(TAB_ID);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);

        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        mActivity = mActivityController.get();
        mRootView = new FrameLayout(mActivity);
        mActivity.setContentView(mRootView);
    }

    @After
    public void tearDown() {
        mActivityController.close();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testSnackbarBottomMargin_WithBottomToolbar() {
        ChromeFeatureList.sAndroidBottomBarShowBottomBarOnGts.setForTesting(true);

        PaneListBuilder builder =
                new PaneListBuilder(new DefaultPaneOrderController())
                        .registerPane(
                                PaneId.TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mTabSwitcherPane))
                        .registerPane(
                                PaneId.INCOGNITO_TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mIncognitoTabSwitcherPane));
        HubManagerImpl hubManager =
                new HubManagerImpl(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
        hubManager.getPaneManager().focusPane(PaneId.TAB_SWITCHER);

        HubController hubController = hubManager.getHubController();
        hubController.setHubLayoutController(mHubLayoutController);

        hubController.onHubLayoutShow();

        verify(mSnackbarManager)
                .pushParentViewOverride(
                        eq(ParentOverrideSlot.HUB), any(), mMarginSupplierCaptor.capture());

        assertNotNull(mMarginSupplierCaptor.getValue());
        assertEquals(Integer.valueOf(0), mMarginSupplierCaptor.getValue().get());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testSnackbarBottomMargin_WithoutBottomToolbar() {
        ChromeFeatureList.sAndroidBottomBarShowBottomBarOnGts.setForTesting(false);

        PaneListBuilder builder =
                new PaneListBuilder(new DefaultPaneOrderController())
                        .registerPane(
                                PaneId.TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mTabSwitcherPane))
                        .registerPane(
                                PaneId.INCOGNITO_TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mIncognitoTabSwitcherPane));
        HubManagerImpl hubManager =
                new HubManagerImpl(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
        hubManager.getPaneManager().focusPane(PaneId.TAB_SWITCHER);

        HubController hubController = hubManager.getHubController();
        hubController.setHubLayoutController(mHubLayoutController);

        hubController.onHubLayoutShow();

        verify(mSnackbarManager)
                .pushParentViewOverride(eq(ParentOverrideSlot.HUB), any(), isNull());
    }

    @Test
    public void testHubControllerWithBottomBarHostManager() {
        ChromeFeatureList.sAndroidBottomBarShowBottomBarOnGts.setForTesting(true);

        PaneListBuilder builder =
                new PaneListBuilder(new DefaultPaneOrderController())
                        .registerPane(
                                PaneId.TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mTabSwitcherPane))
                        .registerPane(
                                PaneId.INCOGNITO_TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mIncognitoTabSwitcherPane));
        HubManagerImpl hubManager =
                new HubManagerImpl(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
        hubManager.getPaneManager().focusPane(PaneId.TAB_SWITCHER);

        HubController hubController = hubManager.getHubController();
        hubController.setHubLayoutController(mHubLayoutController);

        hubController.onHubLayoutShow();
        verify(mBottomBarHostManager).takeOwnership(eq(BottomBarHostManager.Host.HUB), any());

        hubController.onHubLayoutDoneHiding();
        verify(mBottomBarHostManager).resetOwnership();
    }

    @Test
    public void testCreatesPaneManager() {
        PaneListBuilder builder =
                new PaneListBuilder(new DefaultPaneOrderController())
                        .registerPane(
                                PaneId.TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mTabSwitcherPane))
                        .registerPane(
                                PaneId.INCOGNITO_TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mIncognitoTabSwitcherPane));
        HubManager hubManager =
                HubManagerFactory.createHubManager(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);

        PaneManager paneManager = hubManager.getPaneManager();
        assertNotNull(paneManager);
        assertNull(paneManager.getFocusedPaneSupplier().get());
        assertTrue(paneManager.focusPane(PaneId.TAB_SWITCHER));
        assertEquals(mTabSwitcherPane, paneManager.getFocusedPaneSupplier().get());
    }

    @Test
    public void testHubController() {
        PaneListBuilder builder =
                new PaneListBuilder(new DefaultPaneOrderController())
                        .registerPane(
                                PaneId.TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mTabSwitcherPane))
                        .registerPane(
                                PaneId.INCOGNITO_TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mIncognitoTabSwitcherPane));
        HubManagerImpl hubManager =
                new HubManagerImpl(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
        hubManager.getPaneManager().focusPane(PaneId.TAB_SWITCHER);

        HubController hubController = hubManager.getHubController();
        hubController.setHubLayoutController(mHubLayoutController);
        assertNull(hubManager.getHubCoordinatorForTesting());

        hubController.onHubLayoutShow();
        HubCoordinator coordinator = hubManager.getHubCoordinatorForTesting();
        assertNotNull(coordinator);
        verify(mBackPressManager).addHandler(eq(coordinator), eq(BackPressHandler.Type.HUB));
        verify(mTabSwitcherPane).setPaneHubController(coordinator);
        verify(mMenuOrKeyboardActionController)
                .registerMenuOrKeyboardActionHandler(mTabSwitcherMenuOrKeyboardActionHandler);

        FrameLayout containerView = hubController.getContainerView();
        assertNotNull(containerView);
        verify(mSnackbarManager).pushParentViewOverride(eq(ParentOverrideSlot.HUB), any(), any());

        // Attach the container to the parent view.
        mRootView.addView(containerView);
        assertEquals(mRootView, containerView.getParent());

        hubManager.getPaneManager().focusPane(PaneId.INCOGNITO_TAB_SWITCHER);
        verify(mTabSwitcherPane).setPaneHubController(null);
        verify(mSnackbarManager).popParentViewOverride(ParentOverrideSlot.HUB);
        verify(mMenuOrKeyboardActionController)
                .unregisterMenuOrKeyboardActionHandler(mTabSwitcherMenuOrKeyboardActionHandler);
        verify(mIncognitoTabSwitcherPane).setPaneHubController(coordinator);
        verify(mSnackbarManager, times(2))
                .pushParentViewOverride(eq(ParentOverrideSlot.HUB), any(), any());
        verify(mMenuOrKeyboardActionController)
                .registerMenuOrKeyboardActionHandler(
                        mIncognitoTabSwitcherMenuOrKeyboardActionHandler);

        hubController.onHubLayoutDoneHiding();
        assertNull(hubManager.getHubCoordinatorForTesting());
        verify(mBackPressManager).removeHandler(eq(coordinator));
        verify(mIncognitoTabSwitcherPane).setPaneHubController(null);
        verify(mSnackbarManager, times(2)).popParentViewOverride(ParentOverrideSlot.HUB);

        // Container is still attached and will be removed separately.
        assertEquals(mRootView, containerView.getParent());
    }

    @Test
    public void testBackNavigation() {
        PaneListBuilder builder = new PaneListBuilder(new DefaultPaneOrderController());
        HubManagerImpl hubManager =
                new HubManagerImpl(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
        HubController hubController = hubManager.getHubController();
        hubController.setHubLayoutController(mHubLayoutController);

        assertFalse(hubController.onHubLayoutBackPressed());

        hubController.onHubLayoutShow();

        assertFalse(hubController.onHubLayoutBackPressed());

        mTabSupplier.set(mTab);
        assertTrue(hubController.onHubLayoutBackPressed());

        verify(mHubLayoutController).selectTabAndHideHubLayout(eq(TAB_ID));
    }

    @Test
    public void testConsumeTouchEvents() {
        PaneListBuilder builder =
                new PaneListBuilder(new DefaultPaneOrderController())
                        .registerPane(
                                PaneId.TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mTabSwitcherPane))
                        .registerPane(
                                PaneId.INCOGNITO_TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mIncognitoTabSwitcherPane));
        HubManagerImpl hubManager =
                new HubManagerImpl(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
        hubManager.getPaneManager().focusPane(PaneId.TAB_SWITCHER);

        HubController hubController = hubManager.getHubController();
        hubController.setHubLayoutController(mHubLayoutController);
        hubController.onHubLayoutShow();

        FrameLayout containerView = hubController.getContainerView();
        long eventTime = SystemClock.uptimeMillis();
        assertTrue(
                containerView.onTouchEvent(
                        MotionEvent.obtain(
                                eventTime + 100,
                                eventTime,
                                MotionEvent.ACTION_DOWN,
                                /* x= */ 100,
                                /* y= */ 100,
                                0)));
    }

    @Test
    public void testStatusIndicatorHeight() {
        PaneListBuilder builder =
                new PaneListBuilder(new DefaultPaneOrderController())
                        .registerPane(
                                PaneId.TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mTabSwitcherPane))
                        .registerPane(
                                PaneId.INCOGNITO_TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mIncognitoTabSwitcherPane));
        HubManagerImpl hubManager =
                new HubManagerImpl(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
        hubManager.getPaneManager().focusPane(PaneId.TAB_SWITCHER);

        HubController hubController = hubManager.getHubController();
        hubController.setHubLayoutController(mHubLayoutController);
        hubController.onHubLayoutShow();

        int statusIndicatorHeight = 50;
        hubManager.setStatusIndicatorHeight(statusIndicatorHeight);
        FrameLayout containerView = hubController.getContainerView();
        assertEquals(
                statusIndicatorHeight, ((LayoutParams) containerView.getLayoutParams()).topMargin);

        mRootView.addView(containerView);
        assertEquals(
                statusIndicatorHeight, ((LayoutParams) containerView.getLayoutParams()).topMargin);

        statusIndicatorHeight = 0;
        hubManager.setStatusIndicatorHeight(statusIndicatorHeight);
        assertEquals(
                statusIndicatorHeight, ((LayoutParams) containerView.getLayoutParams()).topMargin);

        mRootView.removeView(containerView);
        assertEquals(
                statusIndicatorHeight, ((LayoutParams) containerView.getLayoutParams()).topMargin);
    }

    @Test
    public void testAppHeaderHeight() {
        PaneListBuilder builder =
                new PaneListBuilder(new DefaultPaneOrderController())
                        .registerPane(
                                PaneId.TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mTabSwitcherPane))
                        .registerPane(
                                PaneId.INCOGNITO_TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mIncognitoTabSwitcherPane));
        HubManagerImpl hubManager =
                new HubManagerImpl(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
        hubManager.getPaneManager().focusPane(PaneId.TAB_SWITCHER);

        HubController hubController = hubManager.getHubController();
        hubController.setHubLayoutController(mHubLayoutController);
        hubController.onHubLayoutShow();

        int appHeaderHeight = 75;
        hubManager.setAppHeaderHeight(appHeaderHeight);
        FrameLayout containerView = hubController.getContainerView();
        assertEquals(appHeaderHeight, ((LayoutParams) containerView.getLayoutParams()).topMargin);

        mRootView.addView(containerView);
        assertEquals(appHeaderHeight, ((LayoutParams) containerView.getLayoutParams()).topMargin);

        appHeaderHeight = 0;
        hubManager.setAppHeaderHeight(appHeaderHeight);
        assertEquals(appHeaderHeight, ((LayoutParams) containerView.getLayoutParams()).topMargin);

        mRootView.removeView(containerView);
        assertEquals(appHeaderHeight, ((LayoutParams) containerView.getLayoutParams()).topMargin);
    }

    @Test
    public void testSelectTabAndHideHub() {
        PaneListBuilder builder = new PaneListBuilder(new DefaultPaneOrderController());
        HubManagerImpl hubManager =
                new HubManagerImpl(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);

        // Safe before layout controller is attached.
        hubManager.selectTabAndHideHub(TAB_ID);
        verify(mHubLayoutController, never()).selectTabAndHideHubLayout(anyInt());

        HubController hubController = hubManager.getHubController();
        hubController.setHubLayoutController(mHubLayoutController);

        hubManager.selectTabAndHideHub(TAB_ID);
        verify(mHubLayoutController).selectTabAndHideHubLayout(TAB_ID);
    }

    @Test
    public void testEdgeToEdgeTopInset() {
        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        PaneListBuilder builder =
                new PaneListBuilder(new DefaultPaneOrderController())
                        .registerPane(
                                PaneId.TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mTabSwitcherPane));
        HubManagerImpl hubManager =
                new HubManagerImpl(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
        hubManager.getPaneManager().focusPane(PaneId.TAB_SWITCHER);

        verify(mEdgeToEdgeController).registerAdjuster(mEdgeToEdgePadAdjusterCaptor.capture());

        HubController hubController = hubManager.getHubController();
        hubController.setHubLayoutController(mHubLayoutController);
        hubController.onHubLayoutShow();

        FrameLayout containerView = hubController.getContainerView();

        mEdgeToEdgePadAdjusterCaptor.getValue().overrideTopInset(TOP_INSET);
        assertEquals(TOP_INSET, ((LayoutParams) containerView.getLayoutParams()).topMargin);

        hubManager.setStatusIndicatorHeight(STATUS_INDICATOR_HEIGHT);
        assertEquals(
                TOP_INSET + STATUS_INDICATOR_HEIGHT,
                ((LayoutParams) containerView.getLayoutParams()).topMargin);

        mEdgeToEdgePadAdjusterCaptor.getValue().overrideTopInset(RESET_TOP_INSET);
        assertEquals(
                STATUS_INDICATOR_HEIGHT,
                ((LayoutParams) containerView.getLayoutParams()).topMargin);

        hubManager.destroy();
        verify(mEdgeToEdgeController).unregisterAdjuster(mEdgeToEdgePadAdjusterCaptor.getValue());
    }

    @Test
    public void testFindInPageShortcut() {
        var isAnimatingSupplier = ObservableSuppliers.createNonNull(false);
        var isHidingSupplier = ObservableSuppliers.createNonNull(false);
        var paneBackPressSupplier = ObservableSuppliers.createNonNull(false);
        when(mHubLayoutController.getIsAnimatingSupplier()).thenReturn(isAnimatingSupplier);
        when(mHubLayoutController.getIsHidingSupplier()).thenReturn(isHidingSupplier);
        when(mTabSwitcherPane.getHandleBackPressChangedSupplier())
                .thenReturn(paneBackPressSupplier);
        when(mTabSwitcherPane.getMenuOrKeyboardActionHandler()).thenReturn(null);
        var intentBuilder = mock(SearchActivityClient.IntentBuilder.class, RETURNS_SELF);
        when(mSearchActivityClient.newIntentBuilder()).thenReturn(intentBuilder);
        when(intentBuilder.build()).thenReturn(new Intent());

        PaneListBuilder builder =
                new PaneListBuilder(new DefaultPaneOrderController())
                        .registerPane(
                                PaneId.TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mTabSwitcherPane));
        HubManagerImpl hubManager =
                new HubManagerImpl(
                        mActivity,
                        mProfileProviderSupplier,
                        builder,
                        mBackPressManager,
                        mMenuOrKeyboardActionController,
                        mSnackbarManager,
                        mBottomSheetController,
                        mBottomBarHostManager,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mHubShowPaneHelper,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
        hubManager.getPaneManager().focusPane(PaneId.TAB_SWITCHER);

        HubController hubController = hubManager.getHubController();
        hubController.setHubLayoutController(mHubLayoutController);
        hubController.onHubLayoutShow();

        verify(mMenuOrKeyboardActionController)
                .registerMenuOrKeyboardActionHandler(mMenuActionHandlerCaptor.capture());
        MenuOrKeyboardActionHandler hubHandler = mMenuActionHandlerCaptor.getValue();

        assertFalse(hubHandler.handleMenuOrKeyboardAction(R.id.find_in_page_id, true));

        when(mBottomSheetController.isSheetOpen()).thenReturn(true);
        assertFalse(hubHandler.handleMenuOrKeyboardAction(R.id.find_in_page_id, false));
        when(mBottomSheetController.isSheetOpen()).thenReturn(false);

        when(mBackPressManager.has(BackPressHandler.Type.ARCHIVED_TABS_DIALOG)).thenReturn(true);
        assertFalse(hubHandler.handleMenuOrKeyboardAction(R.id.find_in_page_id, false));
        when(mBackPressManager.has(BackPressHandler.Type.ARCHIVED_TABS_DIALOG)).thenReturn(false);

        hubController.getContainerView().setVisibility(View.INVISIBLE);
        assertFalse(hubHandler.handleMenuOrKeyboardAction(R.id.find_in_page_id, false));
        hubController.getContainerView().setVisibility(View.VISIBLE);

        isAnimatingSupplier.set(true);
        assertFalse(hubHandler.handleMenuOrKeyboardAction(R.id.find_in_page_id, false));
        isAnimatingSupplier.set(false);

        isHidingSupplier.set(true);
        assertFalse(hubHandler.handleMenuOrKeyboardAction(R.id.find_in_page_id, false));
        isHidingSupplier.set(false);

        paneBackPressSupplier.set(true);
        assertFalse(hubHandler.handleMenuOrKeyboardAction(R.id.find_in_page_id, false));
        paneBackPressSupplier.set(false);

        assertTrue(hubHandler.handleMenuOrKeyboardAction(R.id.find_in_page_id, false));
        verify(mSearchActivityClient).requestOmniboxForResult(any());

        hubController.onHubLayoutDoneHiding();
        verify(mMenuOrKeyboardActionController).unregisterMenuOrKeyboardActionHandler(hubHandler);
        assertFalse(hubHandler.handleMenuOrKeyboardAction(R.id.find_in_page_id, false));
    }
}
