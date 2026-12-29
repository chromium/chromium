// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.hub;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.RETURNS_SELF;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Intent;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.TextView;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameter;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameters;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.hub.HubColorMixer.ColorBlendProgress;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButtonCoordinator;
import org.chromium.chrome.browser.ui.actions.button.DisplayButtonData;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityClient;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.BackPressResult;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.base.TestActivity;

import java.util.Arrays;
import java.util.Collection;
import java.util.concurrent.atomic.AtomicReference;

/** Tests for {@link HubCoordinator}. */
@RunWith(ParameterizedRobolectricTestRunner.class)
public class HubCoordinatorUnitTest {
    // All the tests in this file will run twice, once for isXrDevice=true and once for
    // isXrDevice=false. Expect all the tests with the same results on XR devices too.
    // The setup ensures the correct environment is configured for each run.
    @Parameters
    public static Collection<Object[]> data() {
        return Arrays.asList(new Object[][] {{true}, {false}});
    }

    @Parameter(0)
    public boolean mIsXrDevice;

    private static final int TAB_ID = 7;
    private static final int HUB_SIZE_PX = 1000;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule public BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Mock private Tab mTab;
    @Mock private HubLayoutController mHubLayoutController;
    @Mock private Pane mTabSwitcherPane;
    @Mock private Pane mIncognitoTabSwitcherPane;
    @Mock private MenuButtonCoordinator mMenuButtonCoordinator;
    @Mock private DisplayButtonData mReferenceButtonData;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private Profile mProfile;
    @Mock private Tracker mTracker;
    @Mock private SearchActivityClient mSearchActivityClient;
    @Mock private HubColorMixer mHubColorMixer;
    private final SettableNonNullObservableSupplier<Boolean> mHubVisibilitySupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mTabSwitcherBackPressSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean>
            mIncognitoTabSwitcherBackPressSupplier = ObservableSuppliers.createNonNull(false);
    private final SettableNullableObservableSupplier<Tab> mTabSupplier =
            ObservableSuppliers.createNullable();
    private final SettableMonotonicObservableSupplier<Integer> mPreviousLayoutTypeSupplier =
            ObservableSuppliers.createMonotonic();
    private SettableMonotonicObservableSupplier<DisplayButtonData> mReferenceButtonDataSupplier;
    private final SettableNonNullObservableSupplier<Boolean> mRegularHubSearchEnabledStateSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean>
            mIncognitoHubSearchEnabledStateSupplier = ObservableSuppliers.createNonNull(false);
    private final OneshotSupplierImpl<ProfileProvider> mProfileProviderSupplier =
            new OneshotSupplierImpl<>();
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableNullableObservableSupplier<ColorBlendProgress>
            mSwipeAnimationProgressSupplier = ObservableSuppliers.createNullable();
    private PaneManager mPaneManager;
    private ActivityController<TestActivity> mActivityController;
    private FrameLayout mRootView;
    private HubCoordinator mHubCoordinator;

    @Before
    public void setUp() {
        DeviceInfo.setIsXrForTesting(mIsXrDevice);

        TrackerFactory.setTrackerForTests(mTracker);
        mReferenceButtonDataSupplier = ObservableSuppliers.createMonotonic(mReferenceButtonData);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        mProfileProviderSupplier.set(mProfileProvider);
        when(mTabSwitcherPane.getPaneId()).thenReturn(PaneId.TAB_SWITCHER);
        when(mTabSwitcherPane.getColorScheme()).thenReturn(HubColorScheme.DEFAULT);
        when(mTabSwitcherPane.getHandleBackPressChangedSupplier())
                .thenReturn(mTabSwitcherBackPressSupplier);
        when(mTabSwitcherPane.getActionButtonDataSupplier())
                .thenReturn(ObservableSuppliers.alwaysNull());
        when(mTabSwitcherPane.getReferenceButtonDataSupplier())
                .thenReturn(mReferenceButtonDataSupplier);
        when(mTabSwitcherPane.getHubSearchEnabledStateSupplier())
                .thenReturn(mRegularHubSearchEnabledStateSupplier);
        when(mTabSwitcherPane.getHubSearchBoxVisibilitySupplier())
                .thenReturn(ObservableSuppliers.alwaysFalse());
        when(mIncognitoTabSwitcherPane.getPaneId()).thenReturn(PaneId.INCOGNITO_TAB_SWITCHER);
        when(mIncognitoTabSwitcherPane.getColorScheme()).thenReturn(HubColorScheme.INCOGNITO);
        when(mIncognitoTabSwitcherPane.getHandleBackPressChangedSupplier())
                .thenReturn(mIncognitoTabSwitcherBackPressSupplier);
        when(mIncognitoTabSwitcherPane.getActionButtonDataSupplier())
                .thenReturn(ObservableSuppliers.alwaysNull());
        when(mIncognitoTabSwitcherPane.getReferenceButtonDataSupplier())
                .thenReturn(mReferenceButtonDataSupplier);
        when(mIncognitoTabSwitcherPane.getHubSearchEnabledStateSupplier())
                .thenReturn(mIncognitoHubSearchEnabledStateSupplier);
        when(mIncognitoTabSwitcherPane.getHubSearchBoxVisibilitySupplier())
                .thenReturn(ObservableSuppliers.alwaysFalse());
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isIncognito()).thenReturn(false);
        when(mHubLayoutController.getPreviousLayoutTypeSupplier())
                .thenReturn(mPreviousLayoutTypeSupplier);
        when(mHubLayoutController.getIsAnimatingSupplier())
                .thenReturn(ObservableSuppliers.alwaysFalse());
        when(mHubLayoutController.getIsHidingSupplier())
                .thenReturn(ObservableSuppliers.alwaysFalse());

        PaneListBuilder builder =
                new PaneListBuilder(new DefaultPaneOrderController())
                        .registerPane(
                                PaneId.TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mTabSwitcherPane))
                        .registerPane(
                                PaneId.INCOGNITO_TAB_SWITCHER,
                                LazyOneshotSupplier.fromValue(mIncognitoTabSwitcherPane));
        mPaneManager =
                spy(
                        new PaneManagerImpl(
                                builder,
                                mHubVisibilitySupplier,
                                /* defaultPaneId= */ PaneId.TAB_SWITCHER));

        assertTrue(mPaneManager.focusPane(PaneId.TAB_SWITCHER));
        assertEquals(mTabSwitcherPane, mPaneManager.getFocusedPaneSupplier().get());
        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        onActivity(mActivityController.get());
    }

    private void onActivity(TestActivity activity) {
        mRootView = new FrameLayout(activity);
        activity.setContentView(mRootView);

        mHubCoordinator =
                new HubCoordinator(
                        activity,
                        mProfileProviderSupplier,
                        mRootView,
                        mPaneManager,
                        mHubLayoutController,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mSearchActivityClient,
                        mEdgeToEdgeSupplier,
                        mHubColorMixer,
                        mSwipeAnimationProgressSupplier,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
        RobolectricUtil.runAllBackgroundAndUi();
        mRootView.getChildCount();
        assertNotEquals(0, mRootView.getChildCount());
    }

    @After
    public void tearDown() {
        mHubCoordinator.destroy();
        assertEquals(0, mRootView.getChildCount());
        assertFalse(mTabSwitcherBackPressSupplier.hasObservers());
        assertFalse(mPreviousLayoutTypeSupplier.hasObservers());
        assertFalse(mIncognitoTabSwitcherBackPressSupplier.hasObservers());
        assertFalse(mTabSupplier.hasObservers());
        assertFalse(mPaneManager.getFocusedPaneSupplier().hasObservers());
        assertFalse(mHubCoordinator.getPaneTransitionProgressSupplierForTesting().hasObservers());
        mActivityController.close();
    }

    @Test
    public void testFocusedPaneBackPress() {
        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());

        when(mTabSwitcherPane.handleBackPress())
                .thenReturn(BackPressResult.SUCCESS)
                .thenReturn(BackPressResult.FAILURE);
        mTabSwitcherBackPressSupplier.set(true);

        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.SUCCESS, mHubCoordinator.handleBackPress());
        verify(mTabSwitcherPane).handleBackPress();

        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.FAILURE, mHubCoordinator.handleBackPress());
        verify(mTabSwitcherPane, times(2)).handleBackPress();

        mTabSwitcherBackPressSupplier.set(false);
        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());
    }

    @Test
    public void testChangePaneBackPress() {
        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());

        // Tab switcher pane is focused.
        when(mTabSwitcherPane.handleBackPress()).thenReturn(BackPressResult.SUCCESS);
        mTabSwitcherBackPressSupplier.set(true);

        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.SUCCESS, mHubCoordinator.handleBackPress());
        verify(mTabSwitcherPane).handleBackPress();

        mTabSwitcherBackPressSupplier.set(false);
        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());

        // Change to incognito tab switcher.
        when(mIncognitoTabSwitcherPane.handleBackPress()).thenReturn(BackPressResult.SUCCESS);
        mIncognitoTabSwitcherBackPressSupplier.set(true);

        assertTrue(mPaneManager.focusPane(PaneId.INCOGNITO_TAB_SWITCHER));
        assertEquals(mIncognitoTabSwitcherPane, mPaneManager.getFocusedPaneSupplier().get());
        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.SUCCESS, mHubCoordinator.handleBackPress());
        verify(mIncognitoTabSwitcherPane).handleBackPress();

        mIncognitoTabSwitcherBackPressSupplier.set(false);

        // Back to tab switcher.
        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.SUCCESS, mHubCoordinator.handleBackPress());
        assertEquals(mTabSwitcherPane, mPaneManager.getFocusedPaneSupplier().get());

        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());
    }

    @Test
    public void testBackNavigationBetweenPanes() {
        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());

        assertTrue(mPaneManager.focusPane(PaneId.INCOGNITO_TAB_SWITCHER));
        assertEquals(mIncognitoTabSwitcherPane, mPaneManager.getFocusedPaneSupplier().get());
        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());

        assertEquals(BackPressResult.SUCCESS, mHubCoordinator.handleBackPress());
        assertEquals(mTabSwitcherPane, mPaneManager.getFocusedPaneSupplier().get());
        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());
    }

    @Test
    public void testBackNavigationBetweenPanesOnEscapeKeyPressNotTriggered() {
        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());

        assertTrue(mPaneManager.focusPane(PaneId.INCOGNITO_TAB_SWITCHER));
        assertEquals(mIncognitoTabSwitcherPane, mPaneManager.getFocusedPaneSupplier().get());
        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());

        assertEquals(false, mHubCoordinator.handleEscPress());
        assertEquals(mIncognitoTabSwitcherPane, mPaneManager.getFocusedPaneSupplier().get());
        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());
    }

    @Test
    public void testBackNavigationWithNullTab() {
        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.FAILURE, mHubCoordinator.handleBackPress());

        mTabSupplier.set(mTab);
        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());
        mTabSupplier.set(null);

        assertEquals(BackPressResult.FAILURE, mHubCoordinator.handleBackPress());
        verify(mHubLayoutController, never()).selectTabAndHideHubLayout(anyInt());
    }

    @Test
    public void testBackNavigationWithNullTabOnEscapeKeyPress() {
        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());
        assertEquals(false, mHubCoordinator.handleEscPress());

        mTabSupplier.set(mTab);
        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());
        mTabSupplier.set(null);

        assertEquals(false, mHubCoordinator.handleEscPress());
        verify(mHubLayoutController, never()).selectTabAndHideHubLayout(anyInt());
    }

    @Test
    public void testBackNavigationWithTab() {
        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.FAILURE, mHubCoordinator.handleBackPress());

        mTabSupplier.set(mTab);
        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());

        assertEquals(BackPressResult.SUCCESS, mHubCoordinator.handleBackPress());
        verify(mHubLayoutController).selectTabAndHideHubLayout(eq(TAB_ID));
    }

    @Test
    public void testBackNavigationWithTabOnEscapeKeyPress() {
        assertFalse(mHubCoordinator.getHandleBackPressChangedSupplier().get());
        assertEquals(false, mHubCoordinator.handleEscPress());

        mTabSupplier.set(mTab);
        assertTrue(mHubCoordinator.getHandleBackPressChangedSupplier().get());

        assertEquals(true, mHubCoordinator.handleEscPress());
        verify(mHubLayoutController).selectTabAndHideHubLayout(eq(TAB_ID));
    }

    @Test
    public void testCloseButtonWithTab() {
        UserActionTester userActionTester = new UserActionTester();
        mTabSupplier.set(mTab);

        View closeButton = mRootView.findViewById(R.id.toolbar_close_button);
        if (mIsXrDevice) {
            assertNull(closeButton);
            return;
        }
        assertNotNull(closeButton);
        closeButton.performClick();

        verify(mHubLayoutController).selectTabAndHideHubLayout(eq(TAB_ID));
        verify(mTabSwitcherPane, never()).createNewTab();
        assertEquals(1, userActionTester.getActionCount("Hub.CloseButtonPressed"));
    }

    @Test
    public void testCloseButtonWithNullTab() {
        UserActionTester userActionTester = new UserActionTester();
        mTabSupplier.set(null);

        View closeButton = mRootView.findViewById(R.id.toolbar_close_button);
        if (mIsXrDevice) {
            assertNull(closeButton);
            return;
        }
        assertNotNull(closeButton);
        closeButton.performClick();

        verify(mHubLayoutController, never()).selectTabAndHideHubLayout(anyInt());
        verify(mTabSwitcherPane).createNewTab();
        assertEquals(1, userActionTester.getActionCount("Hub.CloseButtonPressed"));
    }

    @Test
    public void testFocusPane() {
        clearInvocations(mPaneManager);
        mHubCoordinator.focusPane(PaneId.TAB_SWITCHER);
        verify(mPaneManager).focusPane(PaneId.TAB_SWITCHER);
    }

    @Test
    public void testSelectTabAndHideHub() {
        int tabId = 5;
        mHubCoordinator.selectTabAndHideHub(tabId);
        verify(mHubLayoutController).selectTabAndHideHubLayout(tabId);
    }

    @Test
    public void testBottomToolbarDelegate_Null() {
        // By default, no bottom toolbar delegate is set.
        assertNull(mHubCoordinator.getHubBottomToolbarCoordinatorForTesting());
    }

    @Test
    public void testBottomToolbarDelegate_EmptyDelegate() {
        // Set EmptyHubBottomToolbarDelegate for testing
        EmptyHubBottomToolbarDelegate emptyDelegate = new EmptyHubBottomToolbarDelegate();
        HubBottomToolbarDelegateFactory.setDelegateForTesting(emptyDelegate);

        ActivityController<TestActivity> activityController =
                Robolectric.buildActivity(TestActivity.class).setup();
        TestActivity activity = activityController.get();
        mRootView = new FrameLayout(activity);
        activity.setContentView(mRootView);

        // Create coordinator with empty delegate
        HubCoordinator coordinator =
                new HubCoordinator(
                        activity,
                        mProfileProviderSupplier,
                        mRootView,
                        mPaneManager,
                        mHubLayoutController,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mSearchActivityClient,
                        mEdgeToEdgeSupplier,
                        mHubColorMixer,
                        mSwipeAnimationProgressSupplier,
                        null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);

        // EmptyDelegate.isBottomToolbarEnabled() returns false,
        // so no bottom toolbar coordinator should be created
        assertNull(coordinator.getHubBottomToolbarCoordinatorForTesting());

        coordinator.destroy();
        activityController.close();
    }

    @Test
    public void testBottomToolbarDelegate_EnabledDelegate() {
        // Create a custom delegate that reports as enabled
        HubBottomToolbarDelegate enabledDelegate =
                new EmptyHubBottomToolbarDelegate() {
                    @Override
                    public boolean isBottomToolbarEnabled() {
                        return true;
                    }
                };
        HubBottomToolbarDelegateFactory.setDelegateForTesting(enabledDelegate);

        ActivityController<TestActivity> activityController =
                Robolectric.buildActivity(TestActivity.class).setup();
        TestActivity activity = activityController.get();
        mRootView = new FrameLayout(activity);
        activity.setContentView(mRootView);

        // Create coordinator with enabled delegate
        HubCoordinator coordinator =
                new HubCoordinator(
                        activity,
                        mProfileProviderSupplier,
                        mRootView,
                        mPaneManager,
                        mHubLayoutController,
                        mTabSupplier,
                        mMenuButtonCoordinator,
                        mSearchActivityClient,
                        mEdgeToEdgeSupplier,
                        mHubColorMixer,
                        mSwipeAnimationProgressSupplier,
                        null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);

        assertNotNull(coordinator.getHubBottomToolbarCoordinatorForTesting());

        coordinator.destroy();
        activityController.close();
    }

    @Test
    public void onSwipeSwitchComplete_recordsHistograms() {
        var leftSwipeWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.Hub.PaneSwiped.Left", PaneId.TAB_SWITCHER)
                        .expectNoRecords("Android.Hub.PaneSwiped.Right")
                        .build();
        mHubCoordinator.onSwipeSwitchComplete(true);
        leftSwipeWatcher.assertExpected("Expected a left swipe to be recorded.");

        var rightSwipeWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.Hub.PaneSwiped.Right", PaneId.INCOGNITO_TAB_SWITCHER)
                        .expectNoRecords("Android.Hub.PaneSwiped.Left")
                        .build();
        mHubCoordinator.onSwipeSwitchComplete(false);
        rightSwipeWatcher.assertExpected("Expected a right swipe to be recorded.");
    }

    @Test
    public void onSwipeSwitchComplete_switchesToNextPane() {
        mHubCoordinator.onSwipeSwitchComplete(true);
        verify(mPaneManager).focusPane(PaneId.INCOGNITO_TAB_SWITCHER);
    }

    @Test
    public void onSwipeSwitchComplete_switchesToPreviousPane() {
        assertTrue(mPaneManager.focusPane(PaneId.INCOGNITO_TAB_SWITCHER));
        clearInvocations(mPaneManager);
        mHubCoordinator.onSwipeSwitchComplete(false);
        verify(mPaneManager).focusPane(PaneId.TAB_SWITCHER);
    }

    @Test
    public void onSwipeSwitchComplete_doesNotWrapAround() {
        // At first pane, swiping right (to previous) should not switch or emit histograms.
        var rightSwipeWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Hub.PaneSwiped.Right")
                        .expectNoRecords("Android.Hub.PaneSwiped.Left")
                        .build();
        clearInvocations(mPaneManager);
        mHubCoordinator.onSwipeSwitchComplete(false);
        verify(mPaneManager, never()).focusPane(anyInt());
        rightSwipeWatcher.assertExpected();

        // At last pane, swiping left (to next) should not switch or emit histograms.
        assertTrue(mPaneManager.focusPane(PaneId.INCOGNITO_TAB_SWITCHER));
        clearInvocations(mPaneManager);
        var leftSwipeWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Hub.PaneSwiped.Right")
                        .expectNoRecords("Android.Hub.PaneSwiped.Left")
                        .build();
        mHubCoordinator.onSwipeSwitchComplete(true);
        verify(mPaneManager, never()).focusPane(anyInt());
        leftSwipeWatcher.assertExpected();
    }

    @Test
    public void prepareAndGetAdjacentPaneView_edgePanesReturnNull() {
        mHubVisibilitySupplier.set(true);
        FrameLayout tabSwitcherView = new FrameLayout(mActivityController.get());
        FrameLayout incognitoTabSwitcherView = new FrameLayout(mActivityController.get());
        when(mTabSwitcherPane.getRootView()).thenReturn(tabSwitcherView);
        when(mIncognitoTabSwitcherPane.getRootView()).thenReturn(incognitoTabSwitcherView);

        // At first pane (TAB_SWITCHER), swiping right has no previous pane so returns null.
        assertNull(mHubCoordinator.prepareAndGetAdjacentPaneView(/* isSwipeLeft= */ false));

        // Swiping left has next pane (INCOGNITO_TAB_SWITCHER).
        assertEquals(
                incognitoTabSwitcherView,
                mHubCoordinator.prepareAndGetAdjacentPaneView(/* isSwipeLeft= */ true));
        verify(mIncognitoTabSwitcherPane).notifyLoadHint(LoadHint.PREVIEW);

        // Move to last pane (INCOGNITO_TAB_SWITCHER).
        assertTrue(mPaneManager.focusPane(PaneId.INCOGNITO_TAB_SWITCHER));

        // Swiping left has no next pane so returns null.
        assertNull(mHubCoordinator.prepareAndGetAdjacentPaneView(/* isSwipeLeft= */ true));

        // Swiping right has previous pane (TAB_SWITCHER).
        clearInvocations(mTabSwitcherPane);
        assertEquals(
                tabSwitcherView,
                mHubCoordinator.prepareAndGetAdjacentPaneView(/* isSwipeLeft= */ false));
        verify(mTabSwitcherPane).notifyLoadHint(LoadHint.PREVIEW);
    }

    @Test
    public void onSwipeSwitchCancel_setsLoadHintToWarm() {
        mHubVisibilitySupplier.set(true);
        mHubCoordinator.prepareAndGetAdjacentPaneView(/* isSwipeLeft= */ true);
        clearInvocations(mIncognitoTabSwitcherPane);

        mHubCoordinator.onSwipeSwitchCancel(true);

        verify(mIncognitoTabSwitcherPane).notifyLoadHint(LoadHint.WARM);
    }

    @Test
    public void onSwipeSwitchCancel_adjacentPaneChanged_warmsPreviewedPane() {
        mHubVisibilitySupplier.set(true);
        assertTrue(mPaneManager.focusPane(PaneId.INCOGNITO_TAB_SWITCHER));
        mHubCoordinator.prepareAndGetAdjacentPaneView(/* isSwipeLeft= */ false);
        clearInvocations(mTabSwitcherPane);

        // No pane is adjacent in this direction, so only the remembered preview gets WARM.
        mHubCoordinator.onSwipeSwitchCancel(/* isSwipeLeft= */ true);

        verify(mTabSwitcherPane).notifyLoadHint(LoadHint.WARM);
    }

    @Test
    public void onSwipeSwitchComplete_previewedPaneFocused_notWarmed() {
        mHubVisibilitySupplier.set(true);
        mHubCoordinator.prepareAndGetAdjacentPaneView(/* isSwipeLeft= */ true);
        clearInvocations(mIncognitoTabSwitcherPane);

        mHubCoordinator.onSwipeSwitchComplete(true);

        verify(mIncognitoTabSwitcherPane, never()).notifyLoadHint(LoadHint.WARM);
    }

    @Test
    public void destroy_duringPreview_warmsPreviewedPane() {
        mHubVisibilitySupplier.set(true);
        mHubCoordinator.prepareAndGetAdjacentPaneView(/* isSwipeLeft= */ true);
        clearInvocations(mIncognitoTabSwitcherPane);

        mHubCoordinator.destroy();

        verify(mIncognitoTabSwitcherPane).notifyLoadHint(LoadHint.WARM);
    }

    @Test
    public void testOnSwipeDragProgress_blendsColors() {
        mHubCoordinator.onSwipeDragProgress(0.5f, true);
        ColorBlendProgress progress = mSwipeAnimationProgressSupplier.get();
        assertNotNull(progress);
        assertEquals(HubColorScheme.DEFAULT, progress.startScheme);
        assertEquals(HubColorScheme.INCOGNITO, progress.endScheme);
        assertEquals(0.5f, progress.fraction, 0.0f);
    }

    @Test
    public void testOnSwipeSwitchCancel_resetsColorBlendProgress() {
        mHubCoordinator.onSwipeSwitchCancel(true);
        assertNull(mSwipeAnimationProgressSupplier.get());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_SWIPE_TO_SWITCH_PANE + ":animate_search_box/true")
    public void testOnSwipeDragProgress_publishesPaneTransition() {
        mHubCoordinator.onSwipeDragProgress(0.5f, true);

        assertEquals(
                new PaneTransitionProgress(
                        PaneId.TAB_SWITCHER, PaneId.INCOGNITO_TAB_SWITCHER, 0.5f, true),
                getPaneTransitionProgress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_SWIPE_TO_SWITCH_PANE + ":animate_search_box/false")
    public void testOnSwipeDragProgress_searchBoxAnimationDisabled_noPaneTransition() {
        mHubCoordinator.onSwipeDragProgress(0.5f, true);

        assertNull(getPaneTransitionProgress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_SWIPE_TO_SWITCH_PANE + ":animate_search_box/true")
    public void testOnSwipeSwitchComplete_endsPaneTransitionAfterFocusChange() {
        AtomicReference<PaneTransitionProgress> transitionOnFocusChange = new AtomicReference<>();
        Callback<Pane> onFocusChange =
                pane -> transitionOnFocusChange.set(getPaneTransitionProgress());
        mHubCoordinator.onSwipeDragProgress(1.0f, true);
        mPaneManager.getFocusedPaneSupplier().addSyncObserver(onFocusChange);

        mHubCoordinator.onSwipeSwitchComplete(true);
        mPaneManager.getFocusedPaneSupplier().removeObserver(onFocusChange);

        assertNotNull(transitionOnFocusChange.get());
        assertNull(getPaneTransitionProgress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_SWIPE_TO_SWITCH_PANE + ":animate_search_box/true")
    public void testOnSwipeSwitchComplete_noNextPane_endsPaneTransition() {
        mHubCoordinator.onSwipeDragProgress(0.5f, true);
        // Focus moves to the last pane before the swipe completes, so there is no next pane.
        assertTrue(mPaneManager.focusPane(PaneId.INCOGNITO_TAB_SWITCHER));

        mHubCoordinator.onSwipeSwitchComplete(true);

        assertNull(getPaneTransitionProgress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_SWIPE_TO_SWITCH_PANE + ":animate_search_box/true")
    public void testOnSwipeSwitchCancel_endsPaneTransition() {
        mHubCoordinator.onSwipeDragProgress(0.5f, true);

        mHubCoordinator.onSwipeSwitchCancel(true);

        assertNull(getPaneTransitionProgress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_SWIPE_TO_SWITCH_PANE + ":animate_search_box/true")
    public void testOnSlideTransitionProgress_publishesPaneTransition() {
        mHubCoordinator.onSlideTransitionProgress(
                PaneId.TAB_SWITCHER, PaneId.INCOGNITO_TAB_SWITCHER, 0.5f, true);

        assertEquals(
                new PaneTransitionProgress(
                        PaneId.TAB_SWITCHER, PaneId.INCOGNITO_TAB_SWITCHER, 0.5f, true),
                getPaneTransitionProgress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_SWIPE_TO_SWITCH_PANE + ":animate_search_box/true")
    public void testOnSlideTransitionEnd_endsPaneTransition() {
        mHubCoordinator.onSlideTransitionProgress(
                PaneId.TAB_SWITCHER, PaneId.INCOGNITO_TAB_SWITCHER, 0.5f, true);

        mHubCoordinator.onSlideTransitionEnd();

        assertNull(getPaneTransitionProgress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_SWIPE_TO_SWITCH_PANE + ":animate_search_box/false")
    public void testOnSlideTransitionProgress_searchBoxAnimationDisabled_noPaneTransition() {
        mHubCoordinator.onSlideTransitionProgress(
                PaneId.TAB_SWITCHER, PaneId.INCOGNITO_TAB_SWITCHER, 0.5f, true);

        assertNull(getPaneTransitionProgress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_SWIPE_TO_SWITCH_PANE + ":animate_search_box/true")
    public void testFocusPane_slideStartsFromPreviousPane() {
        TestActivity activity = mActivityController.get();
        when(mTabSwitcherPane.getRootView()).thenReturn(new FrameLayout(activity));
        when(mIncognitoTabSwitcherPane.getRootView()).thenReturn(new FrameLayout(activity));
        assertTrue(mPaneManager.focusPane(PaneId.INCOGNITO_TAB_SWITCHER));
        layOutHub();

        // The pane host's focus observer starts the slide, which reports its first frame at once.
        assertTrue(mPaneManager.focusPane(PaneId.TAB_SWITCHER));

        assertEquals(
                new PaneTransitionProgress(
                        PaneId.INCOGNITO_TAB_SWITCHER, PaneId.TAB_SWITCHER, 0f, false),
                getPaneTransitionProgress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_SWIPE_TO_SWITCH_PANE + ":animate_search_box/true")
    public void testOnSwipeDragProgress_toolbarShowsIncomingPaneHint() {
        mHubCoordinator.onSwipeDragProgress(0.6f, true);

        TextView searchBoxText = mRootView.findViewById(R.id.search_box_text);
        assertEquals(
                mActivityController.get().getString(R.string.hub_search_empty_hint_incognito),
                searchBoxText.getHint());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENABLE_SWIPE_TO_SWITCH_PANE + ":animate_search_box/true")
    public void testOpenSearchFromKeyboardShortcut_blockedDuringPaneTransition() {
        HubUtils.setIsTabletForTesting(true);
        mRegularHubSearchEnabledStateSupplier.set(true);
        var intentBuilder = mock(SearchActivityClient.IntentBuilder.class, RETURNS_SELF);
        when(mSearchActivityClient.newIntentBuilder()).thenReturn(intentBuilder);
        when(intentBuilder.build()).thenReturn(new Intent());

        mHubCoordinator.onSlideTransitionProgress(
                PaneId.TAB_SWITCHER, PaneId.INCOGNITO_TAB_SWITCHER, 0.5f, true);
        assertFalse(mHubCoordinator.openSearchFromKeyboardShortcut());
        mHubCoordinator.onSlideTransitionEnd();

        assertTrue(mHubCoordinator.openSearchFromKeyboardShortcut());
        verify(mSearchActivityClient).requestOmniboxForResult(any());
    }

    private void layOutHub() {
        int spec = View.MeasureSpec.makeMeasureSpec(HUB_SIZE_PX, View.MeasureSpec.EXACTLY);
        mRootView.measure(spec, spec);
        mRootView.layout(0, 0, HUB_SIZE_PX, HUB_SIZE_PX);
    }

    private @Nullable PaneTransitionProgress getPaneTransitionProgress() {
        return mHubCoordinator.getPaneTransitionProgressSupplierForTesting().get();
    }
}
