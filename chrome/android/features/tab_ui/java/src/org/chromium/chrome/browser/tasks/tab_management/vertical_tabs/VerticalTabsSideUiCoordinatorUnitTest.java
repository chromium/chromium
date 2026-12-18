// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management.vertical_tabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabsSideUiCoordinator.VIEW_WIDTH_DP;

import android.app.Activity;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.transition.ChangeBounds;
import android.transition.Fade;
import android.transition.Transition;
import android.transition.TransitionSet;
import android.transition.TransitionValues;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.annotation.Px;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabListCoordinator.ExternalDragObserver;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabListProperties.RailCollapseState;
import org.chromium.chrome.browser.ui.side_ui.SideUiContainer;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.HeightType;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiId;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs.SideUiSize;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils.WindowWidthBoundary;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;

import java.util.Map;

/** Unit tests for {@link VerticalTabsSideUiCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class VerticalTabsSideUiCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    private final Profile mProfile = TestProfile.createRegular();

    @Mock private VerticalTabListCoordinator mMockTabListCoordinator;
    @Mock private SideUiCoordinator mMockSideUiCoordinator;
    @Mock private Tab mTab;
    @Mock private WindowAndroid mMockWindowAndroid;

    private VerticalTabRailCollapseController mCollapseController;
    private int mTabListFactoryCallCount;
    private VerticalTabsSideUiCoordinator mCoordinator;
    private ActivityController<Activity> mActivityController;
    private Activity mActivity;
    private View mTabListView;
    private @Px int mWideWindowWidth;
    private @Px int mMediumWindowWidth;
    private @Px int mNarrowWindowWidth;
    private @Px int mExpandedRailWidth;
    private @Px int mCollapsedRailWidth;
    private final SettableNonNullObservableSupplier<Boolean> mIsVerticalTabsActiveSupplier =
            ObservableSuppliers.createNonNull(false);

    @Before
    public void setUp() {
        PrefService prefService = PrefService.createForTesting();
        // The registered default.
        prefService.setBoolean(Pref.VERTICAL_TABS_EXPAND_ON_HOVER_ENABLED, true);
        UserPrefs.setPrefServiceForTesting(mProfile, prefService);
        DeviceInput.setSupportsPrecisionPointerForTesting(true);
        mActivityController = Robolectric.buildActivity(Activity.class).setup();
        mActivity = mActivityController.get();
        mWideWindowWidth = ViewUtils.dpToPx(mActivity, 800);
        mMediumWindowWidth = ViewUtils.dpToPx(mActivity, 600);
        mNarrowWindowWidth = ViewUtils.dpToPx(mActivity, 500);
        mExpandedRailWidth = ViewUtils.dpToPx(mActivity, VIEW_WIDTH_DP);
        mCollapsedRailWidth =
                ViewUtils.dpToPx(mActivity, VerticalTabsSideUiCoordinator.COLLAPSED_WIDTH_DP);
        // Initialize window width to wide before mCoordinator creation to avoid
        // triggering a layout change event during constructor setup.
        setWindowWidthPx(mWideWindowWidth);
        mTabListView = new View(mActivity);
        when(mMockTabListCoordinator.getView()).thenReturn(mTabListView);
        doAnswer(
                        invocation -> {
                            SideUiContainer container = invocation.getArgument(0);
                            assertNotNull(container.getView());
                            return null;
                        })
                .when(mMockSideUiCoordinator)
                .registerSideUiContainer(any());
        createCoordinator();
    }

    private void createCoordinator() {
        mCoordinator =
                new VerticalTabsSideUiCoordinator(
                        mActivity,
                        mMockWindowAndroid,
                        mMockSideUiCoordinator,
                        collapseController -> {
                            mTabListFactoryCallCount++;
                            assertSame(mCollapseController, collapseController);
                            return mMockTabListCoordinator;
                        },
                        mIsVerticalTabsActiveSupplier,
                        mProfile);
        mCollapseController = mCoordinator.getCollapseControllerForTesting();
    }

    @After
    public void tearDown() {
        if (mCoordinator != null) {
            mCoordinator.destroy();
        }
        // toggleCollapseState() and resizes persist user preferences; reset them between tests.
        VerticalTabUtils.resetSharedPrefsForTesting();
    }

    @Test
    public void testOnLayoutConstraintsUpdated_UpdatesAutoHiddenSupplier() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        mCoordinator.onLayoutConstraintsUpdated(
                mCollapsedRailWidth - 1, mWideWindowWidth, /* isFullscreen= */ false);
        assertTrue(mCoordinator.getIsAutoHiddenSupplier().get());
        assertTrue(mCollapseController.isForcedCollapsed());

        // Fullscreen ignores layout constraint updates rather than clearing or setting auto-hide or
        // forced-collapsed state.
        mCoordinator.onLayoutConstraintsUpdated(
                mExpandedRailWidth, mWideWindowWidth, /* isFullscreen= */ true);
        assertTrue(mCoordinator.getIsAutoHiddenSupplier().get());
        assertTrue(mCollapseController.isForcedCollapsed());

        mCoordinator.onLayoutConstraintsUpdated(
                mExpandedRailWidth, mWideWindowWidth, /* isFullscreen= */ false);
        assertFalse(mCoordinator.getIsAutoHiddenSupplier().get());
        assertFalse(mCollapseController.isForcedCollapsed());

        mCoordinator.onLayoutConstraintsUpdated(
                /* availableWidth= */ 0, mWideWindowWidth, /* isFullscreen= */ true);
        assertFalse(mCoordinator.getIsAutoHiddenSupplier().get());
        assertFalse(mCollapseController.isForcedCollapsed());

        mCoordinator.onLayoutConstraintsUpdated(
                /* availableWidth= */ 0, mWideWindowWidth, /* isFullscreen= */ false);
        assertTrue(mCoordinator.getIsAutoHiddenSupplier().get());
        assertTrue(mCollapseController.isForcedCollapsed());

        mCoordinator.setVisible(/* show= */ false, /* suppressAnimations= */ false);
        assertFalse(mCoordinator.getIsAutoHiddenSupplier().get());
    }

    @Test
    public void testRegistration() {
        // Constructor is called in setUp(), verify registration happened.
        verify(mMockSideUiCoordinator).addObserver(mCoordinator);
        verify(mMockSideUiCoordinator).registerSideUiContainer(mCoordinator);
    }

    @Test
    public void testDestroy() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        mCoordinator.onUiUpdateCompleted(
                /* oldReservedWidth= */ 0,
                /* newReservedWidth= */ 100,
                HeightType.NOT_APPLICABLE,
                HeightType.TOOLBAR);
        assertTrue(mIsVerticalTabsActiveSupplier.get());

        mCoordinator.destroy();
        verify(mMockSideUiCoordinator).removeObserver(mCoordinator);
        verify(mMockSideUiCoordinator).unregisterSideUiContainer(mCoordinator);
        verify(mMockTabListCoordinator).destroy();
        assertFalse(mIsVerticalTabsActiveSupplier.get());

        // Layout constraint updates triggered while destroying (e.g. resuming a paused container)
        // are ignored.
        mCoordinator.onLayoutConstraintsUpdated(
                /* availableWidth= */ 0, mWideWindowWidth, /* isFullscreen= */ false);
        assertFalse(mCoordinator.getIsAutoHiddenSupplier().get());
        assertFalse(mCollapseController.isForcedCollapsed());
    }

    @Test
    public void testGetView() {
        View view = mCoordinator.getView();
        assertNotNull(view);
        assertTrue(view instanceof FrameLayout);
    }

    @Test
    public void testGetAnchorSide() {
        assertEquals(AnchorSide.LEFT, mCoordinator.getAnchorSide());
    }

    @Test
    public void testDetermineMinWidth() {
        enableManualResize();
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        mCoordinator.onResizeCommitted(ViewUtils.dpToPx(mActivity, 300));
        clearInvocations(mMockTabListCoordinator);

        assertEquals(
                Integer.valueOf(mCollapsedRailWidth),
                mCoordinator.determineMinWidth(/* isFullscreen= */ false));
        assertNull(mCoordinator.determineMinWidth(/* isFullscreen= */ true));
        assertFalse(mCoordinator.getIsAutoHiddenSupplier().get());
        verify(mMockTabListCoordinator, never()).setRailCollapseState(anyInt());
    }

    @Test
    public void testDetermineShowableSize() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        clearInvocations(mMockTabListCoordinator);

        assertEquals(
                new SideUiSize(mExpandedRailWidth, HeightType.TOOLBAR),
                mCoordinator.determineShowableSize(
                        /* availableWidth= */ mExpandedRailWidth,
                        /* windowWidth= */ mWideWindowWidth,
                        /* isFullscreen= */ false));
        assertEquals(
                new SideUiSize(0, HeightType.NOT_APPLICABLE),
                mCoordinator.determineShowableSize(
                        /* availableWidth= */ mExpandedRailWidth,
                        /* windowWidth= */ mWideWindowWidth,
                        /* isFullscreen= */ true));
        assertEquals(
                new SideUiSize(mCollapsedRailWidth, HeightType.TOOLBAR),
                mCoordinator.determineShowableSize(
                        /* availableWidth= */ mCollapsedRailWidth,
                        /* windowWidth= */ mNarrowWindowWidth,
                        /* isFullscreen= */ false));
        assertEquals(
                new SideUiSize(0, HeightType.NOT_APPLICABLE),
                mCoordinator.determineShowableSize(
                        /* availableWidth= */ mCollapsedRailWidth - 1,
                        /* windowWidth= */ mWideWindowWidth,
                        /* isFullscreen= */ false));

        // Pure sizing query: neither auto-hidden nor collapse state is mutated.
        assertFalse(mCoordinator.getIsAutoHiddenSupplier().get());
        assertFalse(mCollapseController.isForcedCollapsed());
        assertEquals(RailCollapseState.EXPANDED, mCoordinator.getRailCollapseStateForTesting());
        verify(mMockTabListCoordinator, never()).setRailCollapseState(anyInt());
    }

    @Test
    public void testDetermineShowableSize_collapsedState() {
        mCollapseController.toggleCollapseState();

        // Available width smaller than expanded rail width (240dp), but >= collapsed rail width
        // (76dp)
        assertEquals(
                new SideUiSize(mCollapsedRailWidth, HeightType.TOOLBAR),
                mCoordinator.determineShowableSize(
                        /* availableWidth= */ mCollapsedRailWidth + 10,
                        /* windowWidth= */ mWideWindowWidth,
                        /* isFullscreen= */ false));
    }

    @Test
    public void testHasContentToShow() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        assertTrue(mCoordinator.hasContentToShow(mTab));

        mCoordinator.setVisible(/* show= */ false, /* suppressAnimations= */ false);
        assertFalse(mCoordinator.hasContentToShow(mTab));
    }

    @Test
    public void testSetRenderedWidth() {
        mCoordinator.setRenderedWidth(150);
        ViewGroup.LayoutParams layoutParams = mCoordinator.getView().getLayoutParams();
        assertNotNull(layoutParams);
        assertEquals(150, layoutParams.width);
    }

    @Test
    public void testOnUiUpdateCompleted() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        mCoordinator.onUiUpdateCompleted(
                /* oldReservedWidth= */ 0,
                /* newReservedWidth= */ 100,
                HeightType.NOT_APPLICABLE,
                HeightType.TOOLBAR);
        assertTrue(mIsVerticalTabsActiveSupplier.get());

        // When hiding with animation, supplier remains true until onUiUpdateCompleted.
        SideUiSpecs specs = new SideUiSpecs(100, HeightType.TOOLBAR);
        when(mMockSideUiCoordinator.getCurrentSideUiSpecs()).thenReturn(specs);
        mCoordinator.setVisible(/* show= */ false, /* suppressAnimations= */ false);
        assertTrue(mIsVerticalTabsActiveSupplier.get());

        mCoordinator.onUiUpdateCompleted(
                /* oldReservedWidth= */ 100,
                /* newReservedWidth= */ 0,
                HeightType.TOOLBAR,
                HeightType.NOT_APPLICABLE);
        assertFalse(mIsVerticalTabsActiveSupplier.get());
    }

    @Test
    public void testOnUiUpdateCompleted_SideUiAlreadyHiddenFallback() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        mCoordinator.onUiUpdateCompleted(
                /* oldReservedWidth= */ 0,
                /* newReservedWidth= */ 100,
                HeightType.NOT_APPLICABLE,
                HeightType.TOOLBAR);
        assertTrue(mIsVerticalTabsActiveSupplier.get());

        // When side UI width is already 0, hiding updates supplier immediately as a fallback.
        SideUiSpecs specs = new SideUiSpecs(0, HeightType.NOT_APPLICABLE);
        when(mMockSideUiCoordinator.getCurrentSideUiSpecs()).thenReturn(specs);
        mCoordinator.setVisible(/* show= */ false, /* suppressAnimations= */ false);
        assertFalse(mIsVerticalTabsActiveSupplier.get());
    }

    @Test
    public void testActiveSupplierRemainsTrueWhenAutoHidden() {
        // Enable Vertical Tabs.
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        mCoordinator.onUiUpdateCompleted(
                /* oldReservedWidth= */ 0,
                /* newReservedWidth= */ 100,
                HeightType.NOT_APPLICABLE,
                HeightType.TOOLBAR);
        assertTrue(mIsVerticalTabsActiveSupplier.get());

        // Simulate auto-hide during narrow window resize (newWidth = 0).
        mCoordinator.onUiUpdateCompleted(
                /* oldReservedWidth= */ 100,
                /* newReservedWidth= */ 0,
                HeightType.TOOLBAR,
                HeightType.NOT_APPLICABLE);

        // Supplier must remain true when auto-hidden to prevent Horizontal Tab Strip popup.
        assertTrue(mIsVerticalTabsActiveSupplier.get());
    }

    @Test
    public void testCollapseToggle() {
        // Initial state: expanded
        assertEquals(RailCollapseState.EXPANDED, mCoordinator.getRailCollapseStateForTesting());
        assertShowableWidth(mExpandedRailWidth, mWideWindowWidth);

        // Collapse requested
        mCollapseController.toggleCollapseState();
        assertEquals(RailCollapseState.COLLAPSED, mCoordinator.getRailCollapseStateForTesting());
        assertShowableWidth(mCollapsedRailWidth, mWideWindowWidth);
        verify(mMockSideUiCoordinator).updateUi(any(SideUiCoordinator.UiUpdateRequest.class));

        // Expand again
        mCollapseController.toggleCollapseState();
        assertEquals(RailCollapseState.EXPANDED, mCoordinator.getRailCollapseStateForTesting());
        assertShowableWidth(mExpandedRailWidth, mWideWindowWidth);
    }

    @Test
    public void testHoverExpandAndCollapse() {
        // Collapse the rail
        mCollapseController.toggleCollapseState();
        assertEquals(RailCollapseState.COLLAPSED, mCoordinator.getRailCollapseStateForTesting());
        assertShowableWidth(mCollapsedRailWidth, mWideWindowWidth);
        verify(mMockSideUiCoordinator).updateUi(any(SideUiCoordinator.UiUpdateRequest.class));

        // Hover enter: the rail renders expanded over the web contents, but keeps reserving its
        // collapsed width so nothing outside the rail moves.
        mCollapseController.setHovering(true);
        assertEquals(
                RailCollapseState.EXPANDED_FOR_HOVERING,
                mCoordinator.getRailCollapseStateForTesting());
        assertShowableSize(mCollapsedRailWidth, mExpandedRailWidth, mWideWindowWidth);
        verify(mMockSideUiCoordinator, times(2))
                .updateUi(any(SideUiCoordinator.UiUpdateRequest.class));

        // Hover exit: rail collapses back
        mCollapseController.setHovering(false);
        assertEquals(RailCollapseState.COLLAPSED, mCoordinator.getRailCollapseStateForTesting());
        assertShowableSize(mCollapsedRailWidth, mCollapsedRailWidth, mWideWindowWidth);
        verify(mMockSideUiCoordinator, times(3))
                .updateUi(any(SideUiCoordinator.UiUpdateRequest.class));
    }

    @Test
    public void testPinRailWhenHoverExpanded() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        clearInvocations(mMockSideUiCoordinator);
        // Start in COLLAPSED
        mCollapseController.toggleCollapseState();
        assertEquals(RailCollapseState.COLLAPSED, mCoordinator.getRailCollapseStateForTesting());
        verify(mMockSideUiCoordinator, times(1))
                .updateUi(any(SideUiCoordinator.UiUpdateRequest.class));

        // Hover expand
        mCollapseController.setHovering(true);
        assertEquals(
                RailCollapseState.EXPANDED_FOR_HOVERING,
                mCoordinator.getRailCollapseStateForTesting());
        verify(mMockSideUiCoordinator, times(2))
                .updateUi(any(SideUiCoordinator.UiUpdateRequest.class));

        // User clicks expand chevron button to open pinned rail. The rail keeps the same rendered
        // width, but now reserves it, so the web contents shrink for the first time.
        mCollapseController.toggleCollapseState();
        assertEquals(RailCollapseState.EXPANDED, mCoordinator.getRailCollapseStateForTesting());
        assertShowableSize(mExpandedRailWidth, mExpandedRailWidth, mWideWindowWidth);
        verify(mMockSideUiCoordinator, times(3))
                .updateUi(any(SideUiCoordinator.UiUpdateRequest.class));

        // The new state reaches the rail only once that Side UI update is applied.
        verify(mMockTabListCoordinator, never()).setRailCollapseState(RailCollapseState.EXPANDED);
        mCoordinator.onSideUiSpecsChangeStarted(
                specs(mExpandedRailWidth, mExpandedRailWidth),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ false));
        verify(mMockTabListCoordinator).setVerticalTabsReservedWidth(mExpandedRailWidth);
        verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.EXPANDED);
    }

    @Test
    public void testExpandOnHover_OnlyExpandedRailSupportsManualResize() {
        enableManualResize();
        enableExpandOnHover();
        assertEquals(RailCollapseState.EXPANDED, mCoordinator.getRailCollapseStateForTesting());
        assertTrue(mCoordinator.supportsManualResize());

        mCollapseController.toggleCollapseState();
        assertFalse(mCoordinator.supportsManualResize());

        mCollapseController.setHovering(true);
        assertFalse(mCoordinator.supportsManualResize());

        mCollapseController.setHovering(false);
        assertFalse(mCoordinator.supportsManualResize());

        mCollapseController.toggleCollapseState();
        assertTrue(mCoordinator.supportsManualResize());
    }

    @Test
    public void testResizeHandleWidth_MatchesRailHorizontalPadding() {
        assertEquals(
                Integer.valueOf(
                        mActivity
                                .getResources()
                                .getDimensionPixelSize(
                                        R.dimen.vertical_tabs_rail_horizontal_margin)),
                mCoordinator.getResizeHandleWidthPx());
    }

    @Test
    public void testResizeHandleBarInset_MatchesScrollbarInset() {
        Resources res = mActivity.getResources();
        int scrollbarInsetFromRailEdge =
                res.getDimensionPixelSize(R.dimen.vertical_tabs_rail_horizontal_margin)
                        + res.getDimensionPixelSize(R.dimen.vertical_tabs_scrollbar_margin_end);
        assertEquals(
                Integer.valueOf(scrollbarInsetFromRailEdge),
                mCoordinator.getResizeHandleBarInsetPx());
    }

    @Test
    public void testHoverExpanded_IgnoresUserResizedWidth() {
        enableManualResize();
        mCoordinator.onResizeCommitted(ViewUtils.dpToPx(mActivity, 300));
        mCollapseController.toggleCollapseState();
        assertEquals(RailCollapseState.COLLAPSED, mCoordinator.getRailCollapseStateForTesting());

        // The hover overlay always renders at the fixed container width.
        mCollapseController.setHovering(true);
        assertShowableSize(mCollapsedRailWidth, mExpandedRailWidth, mWideWindowWidth);
    }

    @Test
    public void testHoverExpanded_IgnoresDynamicWindowWidth() {
        // A medium window auto-resizes the expanded rail below the fixed container width.
        setWindowWidthPx(mMediumWindowWidth);
        assertTrue(determineShowableSize(mMediumWindowWidth).mRenderedWidth < mExpandedRailWidth);

        mCollapseController.toggleCollapseState();
        assertEquals(RailCollapseState.COLLAPSED, mCoordinator.getRailCollapseStateForTesting());

        // The hover overlay always renders at the fixed container width.
        mCollapseController.setHovering(true);
        assertShowableSize(mCollapsedRailWidth, mExpandedRailWidth, mMediumWindowWidth);
    }

    @Test
    public void testOnPreSideUiSpecsChange_Resize() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        SideUiSpecs currentSpecs = new SideUiSpecs(mExpandedRailWidth, 0);
        when(mMockSideUiCoordinator.getCurrentSideUiSpecs()).thenReturn(currentSpecs);

        SideUiSpecs newSpecs = new SideUiSpecs(mCollapsedRailWidth, 0);
        Transition transition =
                mCoordinator.onPreSideUiSpecsChange(
                        newSpecs,
                        UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        assertNotNull(transition);
        TransitionSet transitionSet = (TransitionSet) transition;
        assertEquals(2, transitionSet.getTransitionCount());
        assertTrue(transitionSet.getTransitionAt(0) instanceof ChangeBounds);
        assertTrue(transitionSet.getTransitionAt(1) instanceof Fade);
        verify(mMockTabListCoordinator).setInTransition(true);
    }

    @Test
    public void testOnPreSideUiSpecsChange_OnlyTargetsRailViews() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        // Place the rail next to views outside of it (e.g. the toolbar and the bookmark bar).
        FrameLayout windowRoot = new FrameLayout(mActivity);
        FrameLayout outsideContainer = new FrameLayout(mActivity);
        View outsideChild = new View(mActivity);
        outsideContainer.addView(outsideChild);
        windowRoot.addView(outsideContainer);
        windowRoot.addView(mCoordinator.getView());

        when(mMockSideUiCoordinator.getCurrentSideUiSpecs())
                .thenReturn(new SideUiSpecs(mExpandedRailWidth, 0));
        Transition transition =
                mCoordinator.onPreSideUiSpecsChange(
                        new SideUiSpecs(mCollapsedRailWidth, 0),
                        UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        assertNotNull(transition);

        // Rail views are captured.
        for (View view : new View[] {mCoordinator.getView(), mTabListView}) {
            TransitionValues values = new TransitionValues(view);
            transition.captureStartValues(values);
            assertFalse(values.values.isEmpty());
        }

        // Views outside the rail are not captured.
        for (View view : new View[] {windowRoot, outsideContainer, outsideChild}) {
            TransitionValues values = new TransitionValues(view);
            transition.captureStartValues(values);
            assertTrue(values.values.isEmpty());
        }
    }

    @Test
    public void testOnPreSideUiSpecsChange_HoverEnterFollowsRenderedWidth() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        // Collapsed and not overlaying anything yet.
        when(mMockSideUiCoordinator.getCurrentSideUiSpecs())
                .thenReturn(specs(mCollapsedRailWidth, mCollapsedRailWidth));

        // Hover enter: the reserved width is unchanged, only the rendered width grows, and the
        // rail's contents must still animate to it.
        Transition transition =
                mCoordinator.onPreSideUiSpecsChange(
                        specs(mCollapsedRailWidth, mExpandedRailWidth),
                        UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        assertNotNull(transition);
        verify(mMockTabListCoordinator).setInTransition(true);
    }

    @Test
    public void testOnPreSideUiSpecsChange_PinningHoverExpandedRailKeepsRailStill() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        // Expanded on hover over the web contents.
        when(mMockSideUiCoordinator.getCurrentSideUiSpecs())
                .thenReturn(specs(mCollapsedRailWidth, mExpandedRailWidth));

        // Pinning it only reserves what is already rendered, so the rail itself does not move. The
        // web contents and the toolbar still animate, driven by their own Side UI observers.
        assertNull(
                mCoordinator.onPreSideUiSpecsChange(
                        specs(mExpandedRailWidth, mExpandedRailWidth),
                        UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true)));
        verify(mMockTabListCoordinator, never()).setInTransition(true);
    }

    @Test
    public void testOnPreSideUiSpecsChange_PinningHoverExpandedRailToDifferentWidthAnimates() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        // Expanded on hover over the web contents, at the fixed hover width.
        when(mMockSideUiCoordinator.getCurrentSideUiSpecs())
                .thenReturn(specs(mCollapsedRailWidth, mExpandedRailWidth));

        // Pinning it at a different width (e.g. a user-resized width) changes the rendered width,
        // so the rail's contents animate to it.
        @Px int pinnedWidth = (mCollapsedRailWidth + mExpandedRailWidth) / 2;
        Transition transition =
                mCoordinator.onPreSideUiSpecsChange(
                        specs(pinnedWidth, pinnedWidth),
                        UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        assertNotNull(transition);
        verify(mMockTabListCoordinator).setInTransition(true);
    }

    @Test
    public void testOnSideUiSpecsChangeCompleted_ResetsInTransition() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        SideUiSpecs newSpecs = new SideUiSpecs(mCollapsedRailWidth, 0);
        mCoordinator.onSideUiSpecsChangeCompleted(
                newSpecs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        verify(mMockTabListCoordinator).setInTransition(false);

        mCoordinator.onSideUiSpecsChangeCompleted(
                newSpecs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ false));
        verify(mMockTabListCoordinator, times(2)).setInTransition(false);
    }

    @Test
    public void testOnPreSideUiSpecsChange_Show() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        SideUiSpecs currentSpecs = new SideUiSpecs(0, 0);
        when(mMockSideUiCoordinator.getCurrentSideUiSpecs()).thenReturn(currentSpecs);

        SideUiSpecs newSpecs = new SideUiSpecs(mExpandedRailWidth, 0);
        assertNull(
                mCoordinator.onPreSideUiSpecsChange(
                        newSpecs,
                        UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true)));
        verify(mMockTabListCoordinator, never()).setInTransition(true);
    }

    @Test
    public void testOnPreSideUiSpecsChange_Hide() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        SideUiSpecs currentSpecs = new SideUiSpecs(mExpandedRailWidth, 0);
        when(mMockSideUiCoordinator.getCurrentSideUiSpecs()).thenReturn(currentSpecs);

        SideUiSpecs newSpecs = new SideUiSpecs(0, 0);
        assertNull(
                mCoordinator.onPreSideUiSpecsChange(
                        newSpecs,
                        UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true)));
        verify(mMockTabListCoordinator, never()).setInTransition(true);
    }

    @Test
    public void testDeferredStateApplication_OnSideUiSpecsChangeStarted() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        // Trigger collapse request
        mCollapseController.toggleCollapseState();

        // Verify setRailCollapseState is NOT called immediately
        verify(mMockTabListCoordinator, never()).setRailCollapseState(anyInt());

        // Trigger specs change started (static resize case)
        mCoordinator.onSideUiSpecsChangeStarted(
                new SideUiSpecs(0, 0),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        // Verify setRailCollapseState is now called with COLLAPSED
        verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.COLLAPSED);
    }

    @Test
    public void testNarrowWindow_AutoCollapsesAndDisablesButton() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        // When window is narrow (< 504dp), determineShowableSize returns collapsed width and
        // onLayoutConstraintsUpdated auto-collapses.
        setWindowWidthPx(mNarrowWindowWidth);
        assertShowableWidth(mCollapsedRailWidth, mNarrowWindowWidth);
        updateLayoutConstraints(mNarrowWindowWidth);
        verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.COLLAPSED);
        verify(mMockTabListCoordinator).setCollapseButtonEnabled(false);
        clearInvocations(mMockTabListCoordinator);

        // onSideUiSpecsChangeStarted() should maintain auto-collapse and disabled collapse button.
        mCoordinator.onSideUiSpecsChangeStarted(
                new SideUiSpecs(mCollapsedRailWidth, 0),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.COLLAPSED);
        verify(mMockTabListCoordinator).setCollapseButtonEnabled(false);
        clearInvocations(mMockTabListCoordinator);

        // When window is wide (>= 504dp), determineShowableSize returns expanded width.
        setWindowWidthPx(mWideWindowWidth);
        assertShowableWidth(mExpandedRailWidth, mWideWindowWidth);
        updateLayoutConstraints(mWideWindowWidth);
        clearInvocations(mMockTabListCoordinator);

        // onSideUiSpecsChangeStarted() should restore expanded state and re-enable collapse button.
        mCoordinator.onSideUiSpecsChangeStarted(
                new SideUiSpecs(mExpandedRailWidth, 0),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.EXPANDED);
        verify(mMockTabListCoordinator).setCollapseButtonEnabled(true);
    }

    @Test
    public void testNarrowWindow_AlreadyCollapsed_ReenablesButtonOnWindowExpanded() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        // Collapse rail manually while in wide window.
        mCollapseController.toggleCollapseState();
        clearInvocations(mMockTabListCoordinator);

        // Shrink window to narrow (< 504dp). onLayoutConstraintsUpdated updates button state for
        // empty spec diff.
        setWindowWidthPx(mNarrowWindowWidth);
        assertShowableWidth(mCollapsedRailWidth, mNarrowWindowWidth);
        updateLayoutConstraints(mNarrowWindowWidth);
        verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.COLLAPSED);
        verify(mMockTabListCoordinator).setCollapseButtonEnabled(false);
        clearInvocations(mMockTabListCoordinator);

        // Expand window back to wide (>= 504dp). Specs diff is empty (76dp -> 76dp),
        // onLayoutConstraintsUpdated re-enables button.
        setWindowWidthPx(mWideWindowWidth);
        assertShowableWidth(mCollapsedRailWidth, mWideWindowWidth);
        updateLayoutConstraints(mWideWindowWidth);
        verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.COLLAPSED);
        verify(mMockTabListCoordinator).setCollapseButtonEnabled(true);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testAutoResize_ScalesWidthWithWindow() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        setWindowWidthPx(mMediumWindowWidth);
        int minWebContentsWidthPx =
                ViewUtils.dpToPx(mActivity, SideUiCoordinator.MIN_WEB_CONTENTS_WIDTH_DP);
        int availableWidthPx = mMediumWindowWidth - minWebContentsWidthPx;
        int expectedMediumWidth =
                Math.min(
                        mExpandedRailWidth,
                        Math.min(
                                Math.round(
                                        mMediumWindowWidth
                                                * VerticalTabUtils.EXPANDED_WINDOW_WIDTH_RATIO),
                                availableWidthPx));
        assertShowableWidth(expectedMediumWidth, mMediumWindowWidth);
        updateLayoutConstraints(mMediumWindowWidth);
        clearInvocations(mMockTabListCoordinator);
        mCoordinator.onSideUiSpecsChangeStarted(
                new SideUiSpecs(expectedMediumWidth, 0),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.EXPANDED);
        verify(mMockTabListCoordinator).setCollapseButtonEnabled(true);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testAutoResize_BelowMinWebContents_HidesVerticalTabs() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        @Px int hiddenWindowWidth = ViewUtils.dpToPx(mActivity, 400);
        setWindowWidthPx(hiddenWindowWidth);
        assertShowableWidth(0, hiddenWindowWidth);
        updateLayoutConstraints(hiddenWindowWidth);
        clearInvocations(mMockTabListCoordinator);
        mCoordinator.onSideUiSpecsChangeStarted(
                new SideUiSpecs(0, 0),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.COLLAPSED);
        verify(mMockTabListCoordinator).setCollapseButtonEnabled(false);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testAutoResize_NarrowWindowThreshold_CollapsesRail() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        // Threshold: max(412 + 92, round(92 / 0.33)) = 504dp.
        // 503dp (< 504dp) -> Narrow: Rail collapses and collapse button is disabled.
        @Px int narrowWidthPx = ViewUtils.dpToPx(mActivity, 503);
        setWindowWidthPx(narrowWidthPx);
        assertShowableWidth(mCollapsedRailWidth, narrowWidthPx);
        updateLayoutConstraints(narrowWidthPx);
        clearInvocations(mMockTabListCoordinator);
        mCoordinator.onSideUiSpecsChangeStarted(
                new SideUiSpecs(mCollapsedRailWidth, 0),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.COLLAPSED);
        verify(mMockTabListCoordinator).setCollapseButtonEnabled(false);

        // 504dp (>= 504dp) -> Not narrow: Rail expands with auto-resize width (92dp) and button is
        // enabled.
        @Px int wideWidthPx = ViewUtils.dpToPx(mActivity, 504);
        setWindowWidthPx(wideWidthPx);
        @Px int expectedExpandedWidthPx = ViewUtils.dpToPx(mActivity, 92);
        assertShowableWidth(expectedExpandedWidthPx, wideWidthPx);
        updateLayoutConstraints(wideWidthPx);
        clearInvocations(mMockTabListCoordinator);
        mCoordinator.onSideUiSpecsChangeStarted(
                new SideUiSpecs(expectedExpandedWidthPx, 0),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.EXPANDED);
        verify(mMockTabListCoordinator).setCollapseButtonEnabled(true);
    }

    @Test
    public void testRequestKeyboardFocus_DelegatesToTabListCoordinator() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        mCoordinator.requestKeyboardFocus();
        verify(mMockTabListCoordinator).requestKeyboardFocus();
    }

    @Test
    public void testToggleCollapseState_DelegatesToCollapseController() {
        assertEquals(RailCollapseState.EXPANDED, mCoordinator.getRailCollapseStateForTesting());

        mCoordinator.toggleCollapseState();
        assertEquals(RailCollapseState.COLLAPSED, mCoordinator.getRailCollapseStateForTesting());

        mCoordinator.toggleCollapseState();
        assertEquals(RailCollapseState.EXPANDED, mCoordinator.getRailCollapseStateForTesting());
    }

    @Test
    public void testContainsKeyboardFocus() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        assertFalse(mCoordinator.containsKeyboardFocus());

        mTabListView.setFocusableInTouchMode(true);
        mTabListView.requestFocus();
        assertTrue(mCoordinator.containsKeyboardFocus());

        when(mMockTabListCoordinator.getView()).thenReturn(null);
        assertFalse(mCoordinator.containsKeyboardFocus());
    }

    @Test
    public void testOpenKeyboardFocusedContextMenu_DelegatesToTabListCoordinator() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        // Without focus, returns false without delegating.
        assertFalse(mCoordinator.openKeyboardFocusedContextMenu());
        verify(mMockTabListCoordinator, never()).openKeyboardFocusedContextMenu();

        // With focus, delegates to tab list coordinator.
        mTabListView.setFocusableInTouchMode(true);
        mTabListView.requestFocus();

        when(mMockTabListCoordinator.openKeyboardFocusedContextMenu()).thenReturn(true);
        assertTrue(mCoordinator.openKeyboardFocusedContextMenu());
        verify(mMockTabListCoordinator).openKeyboardFocusedContextMenu();

        when(mMockTabListCoordinator.openKeyboardFocusedContextMenu()).thenReturn(false);
        assertFalse(mCoordinator.openKeyboardFocusedContextMenu());
    }

    @Test
    public void testSupportsManualResize() {
        // On by default.
        assertTrue(mCoordinator.supportsManualResize());

        // A user-collapsed rail can still be manually resized.
        mCollapseController.toggleCollapseState();
        assertTrue(mCoordinator.supportsManualResize());

        // Can be turned off via the feature param.
        FeatureOverrides.newBuilder()
                .param(ChromeFeatureList.ANDROID_VERTICAL_TABS, "manual_resize", false)
                .apply();
        assertFalse(mCoordinator.supportsManualResize());
    }

    @Test
    public void testSupportsManualResize_ForcedCollapsedWindow() {
        enableManualResize();

        // A window too narrow to expand forces the rail collapsed, which removes the handle.
        mCoordinator.onLayoutConstraintsUpdated(
                mCollapsedRailWidth, mNarrowWindowWidth, /* isFullscreen= */ false);
        assertFalse(mCoordinator.supportsManualResize());
    }

    @Test
    public void testOnResizeLive_AppliesProposedWidth() {
        enableManualResize();

        @Px int proposedWidth = ViewUtils.dpToPx(mActivity, 300);
        mCoordinator.onResizeLive(proposedWidth);

        assertShowableWidth(proposedWidth, mWideWindowWidth);
    }

    @Test
    public void testOnResizeLive_ClampsToMaxWidth() {
        enableManualResize();

        mCoordinator.onResizeLive(ViewUtils.dpToPx(mActivity, 10000));
        assertShowableWidth(
                ViewUtils.dpToPx(mActivity, VerticalTabUtils.MAX_EXPANDED_WIDTH_DP),
                ViewUtils.dpToPx(mActivity, 2000));
    }

    @Test
    public void testOnResizeLive_MinimumWidthStaysExpanded() {
        enableManualResize();

        mCoordinator.onResizeLive(
                ViewUtils.dpToPx(mActivity, VerticalTabUtils.MIN_EXPANDED_WIDTH_DP));
        assertEquals(RailCollapseState.EXPANDED, mCoordinator.getRailCollapseStateForTesting());
        assertShowableWidth(
                ViewUtils.dpToPx(mActivity, VerticalTabUtils.MIN_EXPANDED_WIDTH_DP),
                mWideWindowWidth);
    }

    @Test
    public void testOnResizeLive_CollapsesAndExpandsDuringDrag() {
        enableManualResize();

        // Dragging below the collapse threshold collapses the rail before the drag is released,
        // without persisting the collapsed state yet.
        mCoordinator.onResizeLive(ViewUtils.dpToPx(mActivity, 40));
        assertEquals(RailCollapseState.COLLAPSED, mCoordinator.getRailCollapseStateForTesting());
        assertShowableWidth(mCollapsedRailWidth, mWideWindowWidth);
        assertFalse(VerticalTabUtils.isRailCollapsedFromSharedPref());

        // Dragging back out expands the rail again within the same drag.
        mCoordinator.onResizeLive(ViewUtils.dpToPx(mActivity, 200));
        assertEquals(RailCollapseState.EXPANDED, mCoordinator.getRailCollapseStateForTesting());
        assertShowableWidth(ViewUtils.dpToPx(mActivity, 200), mWideWindowWidth);
    }

    @Test
    public void testOnResizeCommitted_KeepsLiveCollapsedState() {
        enableManualResize();
        VerticalTabUtils.setUserResizedWidthDpInSharedPref(200);

        mCoordinator.onResizeLive(ViewUtils.dpToPx(mActivity, 40));
        mCoordinator.onResizeCommitted(ViewUtils.dpToPx(mActivity, 40));

        assertTrue(VerticalTabUtils.isRailCollapsedFromSharedPref());
        assertEquals(RailCollapseState.COLLAPSED, mCoordinator.getRailCollapseStateForTesting());
        // The expanded width is kept for when the rail is expanded again.
        assertEquals(200, VerticalTabUtils.getUserResizedWidthDpFromSharedPref());
    }

    @Test
    public void testOnResizeCommitted_CancelRestoresExpandedState() {
        enableManualResize();

        // The drag collapses the rail, then the gesture is cancelled, which commits the width the
        // drag started from.
        mCoordinator.onResizeLive(ViewUtils.dpToPx(mActivity, 40));
        mCoordinator.onResizeCommitted(ViewUtils.dpToPx(mActivity, VIEW_WIDTH_DP));

        assertFalse(VerticalTabUtils.isRailCollapsedFromSharedPref());
        assertEquals(RailCollapseState.EXPANDED, mCoordinator.getRailCollapseStateForTesting());
    }

    @Test
    public void testOnResizeCommitted_PersistsWidthAndExpandsFromCollapsed() {
        enableManualResize();
        mCollapseController.toggleCollapseState();
        assertTrue(VerticalTabUtils.isRailCollapsedFromSharedPref());

        mCoordinator.onResizeLive(ViewUtils.dpToPx(mActivity, 200));
        mCoordinator.onResizeCommitted(ViewUtils.dpToPx(mActivity, 300));

        assertFalse(VerticalTabUtils.isRailCollapsedFromSharedPref());
        assertEquals(RailCollapseState.EXPANDED, mCoordinator.getRailCollapseStateForTesting());
        assertEquals(300, VerticalTabUtils.getUserResizedWidthDpFromSharedPref());
        // The persisted width is used once the drag is over.
        assertShowableWidth(ViewUtils.dpToPx(mActivity, 300), mWideWindowWidth);
    }

    @Test
    public void testUserResizedWidth_KeptPerWindowAndWrittenOnTopResumed() {
        enableManualResize();
        mCoordinator.onResizeCommitted(ViewUtils.dpToPx(mActivity, 300));

        // Another window becomes active and persists a different width.
        VerticalTabUtils.setUserResizedWidthDpInSharedPref(350);

        // This window keeps its own width.
        assertShowableWidth(ViewUtils.dpToPx(mActivity, 300), mWideWindowWidth);

        // Losing top resumed does not write.
        mCoordinator.onActivityTopResumedChanged(false);
        assertEquals(350, VerticalTabUtils.getUserResizedWidthDpFromSharedPref());

        // Becoming top resumed writes this window's width, so a new window inherits it.
        mCoordinator.onActivityTopResumedChanged(true);
        assertEquals(300, VerticalTabUtils.getUserResizedWidthDpFromSharedPref());
    }

    @Test
    public void testUserResizedWidth_RestoredFromSharedPreferences() {
        enableManualResize();
        mCoordinator.destroy();
        VerticalTabUtils.setUserResizedWidthDpInSharedPref(300);

        createCoordinator();

        assertShowableWidth(ViewUtils.dpToPx(mActivity, 300), mWideWindowWidth);
    }

    @Test
    public void testObservesWindowUntilDestroyed() {
        verify(mMockWindowAndroid).addActivityStateObserver(mCoordinator);
        mCoordinator.destroy();
        verify(mMockWindowAndroid).removeActivityStateObserver(mCoordinator);
        verify(mMockWindowAndroid).removeActivityStateObserver(mCollapseController);
        mCoordinator = null;
    }

    @Test
    public void testOnResizeCommitted_BelowMinimumCollapsesRail() {
        enableManualResize();

        mCoordinator.onResizeCommitted(ViewUtils.dpToPx(mActivity, 40));

        assertTrue(VerticalTabUtils.isRailCollapsedFromSharedPref());
        assertEquals(RailCollapseState.COLLAPSED, mCoordinator.getRailCollapseStateForTesting());
        assertShowableWidth(mCollapsedRailWidth, mWideWindowWidth);
    }

    @Test
    public void testExternalDragStarted_PausesSideUiAndDefersCollapseState() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        ExternalDragObserver observer = captureExternalDragObserver();

        observer.onExternalDragStarted();

        verify(mMockSideUiCoordinator).pauseSideUiUpdates(SideUiId.VERTICAL_TABS);
        // The collapse state is deferred: a forced collapse is recorded but not applied.
        mCollapseController.setWindowWidthBoundary(WindowWidthBoundary.FORCED_COLLAPSED);
        verify(mMockTabListCoordinator, never()).setRailCollapseState(anyInt());
        assertEquals(
                RailCollapseState.COLLAPSED, mCollapseController.getEffectiveRailCollapseState());
    }

    @Test
    public void testExternalDragEnded_ResumesSideUiThenAppliesCollapseStateOnPostedTask() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        ExternalDragObserver observer = captureExternalDragObserver();
        observer.onExternalDragStarted();
        mCollapseController.setWindowWidthBoundary(WindowWidthBoundary.FORCED_COLLAPSED);

        observer.onExternalDragEnded();

        // Nothing happens inside the drag-end dispatch.
        verify(mMockSideUiCoordinator, never()).resumeSideUiUpdates(anyInt());
        verify(mMockTabListCoordinator, never()).setRailCollapseState(anyInt());

        ShadowLooper.runUiThreadTasks();

        InOrder inOrder = inOrder(mMockSideUiCoordinator, mMockTabListCoordinator);
        inOrder.verify(mMockSideUiCoordinator).resumeSideUiUpdates(SideUiId.VERTICAL_TABS);
        inOrder.verify(mMockTabListCoordinator).setRailCollapseState(RailCollapseState.COLLAPSED);
        verify(mMockTabListCoordinator, times(1)).setRailCollapseState(anyInt());
    }

    @Test
    public void testExternalDragEnded_NewDragBeforePostedTask_StaysFrozen() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        ExternalDragObserver observer = captureExternalDragObserver();
        observer.onExternalDragStarted();
        observer.onExternalDragEnded();
        observer.onExternalDragStarted();
        when(mMockTabListCoordinator.isExternalDragInProgress()).thenReturn(true);

        ShadowLooper.runUiThreadTasks();

        verify(mMockSideUiCoordinator, never()).resumeSideUiUpdates(anyInt());
        mCollapseController.setWindowWidthBoundary(WindowWidthBoundary.FORCED_COLLAPSED);
        verify(mMockTabListCoordinator, never()).setRailCollapseState(anyInt());

        // The second drag ends and posts its own task.
        when(mMockTabListCoordinator.isExternalDragInProgress()).thenReturn(false);
        observer.onExternalDragEnded();
        ShadowLooper.runUiThreadTasks();
        // Unfrozen exactly once, applying the state recorded during the drags.
        verify(mMockSideUiCoordinator, times(1)).resumeSideUiUpdates(SideUiId.VERTICAL_TABS);
        verify(mMockTabListCoordinator, times(1)).setRailCollapseState(RailCollapseState.COLLAPSED);
    }

    @Test
    public void testExternalDragEnded_DestroyedBeforePostedTask_DoesNotResume() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        ExternalDragObserver observer = captureExternalDragObserver();
        observer.onExternalDragStarted();
        observer.onExternalDragEnded();

        mCoordinator.destroy();
        ShadowLooper.runUiThreadTasks();

        // Unregistering is what resumes a paused container on destroy.
        verify(mMockSideUiCoordinator).unregisterSideUiContainer(mCoordinator);
        verify(mMockSideUiCoordinator, never()).resumeSideUiUpdates(anyInt());
    }

    @Test
    public void testDestroy_ClearsExternalDragObserverBeforeDestroyingList() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        mCoordinator.destroy();

        InOrder inOrder = inOrder(mMockTabListCoordinator);
        inOrder.verify(mMockTabListCoordinator).setExternalDragObserver(null);
        inOrder.verify(mMockTabListCoordinator).destroy();
    }

    @Test
    public void testOnPreSideUiSpecsChange_Frozen_NoTransition() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        when(mMockSideUiCoordinator.areSideUiUpdatesPaused(SideUiId.VERTICAL_TABS))
                .thenReturn(true);
        SideUiSpecs currentSpecs = new SideUiSpecs(mExpandedRailWidth, 0);
        when(mMockSideUiCoordinator.getCurrentSideUiSpecs()).thenReturn(currentSpecs);

        // A width change that would animate if the rail were not frozen.
        SideUiSpecs newSpecs = new SideUiSpecs(mCollapsedRailWidth, 0);
        assertNull(
                mCoordinator.onPreSideUiSpecsChange(
                        newSpecs,
                        UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ false)));
        verify(mMockTabListCoordinator, never()).setInTransition(true);
    }

    @Test
    public void testTabList_NotBuiltUntilShown() {
        assertEquals(0, mTabListFactoryCallCount);
        assertEquals(0, ((ViewGroup) mCoordinator.getView()).getChildCount());

        mCoordinator.setVisible(/* show= */ false, /* suppressAnimations= */ false);
        assertEquals(0, mTabListFactoryCallCount);
    }

    @Test
    public void testTabList_BuiltOnceOnFirstShowAndReused() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        assertEquals(1, mTabListFactoryCallCount);
        ViewGroup rootView = (ViewGroup) mCoordinator.getView();
        assertEquals(1, rootView.getChildCount());
        assertEquals(mTabListView, rootView.getChildAt(0));

        mCoordinator.setVisible(/* show= */ false, /* suppressAnimations= */ false);
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);
        assertEquals(1, mTabListFactoryCallCount);
        assertEquals(1, rootView.getChildCount());
    }

    @Test
    public void testTabList_BuiltBeforeSideUiUpdate() {
        mCoordinator.setVisible(/* show= */ true, /* suppressAnimations= */ false);

        InOrder inOrder = inOrder(mMockTabListCoordinator, mMockSideUiCoordinator);
        inOrder.verify(mMockTabListCoordinator).setExternalDragObserver(any());
        inOrder.verify(mMockSideUiCoordinator).updateUi(any(UiUpdateRequest.class));
    }

    @Test
    public void testDestroy_BeforeTabListBuilt() {
        mCoordinator.destroy();

        assertEquals(0, mTabListFactoryCallCount);
        verifyNoInteractions(mMockTabListCoordinator);
        verify(mMockSideUiCoordinator).unregisterSideUiContainer(mCoordinator);
    }

    @Test
    public void testCallsBeforeTabListBuilt_DoNotReachTabList() {
        mCoordinator.requestKeyboardFocus();
        assertFalse(mCoordinator.containsKeyboardFocus());
        assertFalse(mCoordinator.openKeyboardFocusedContextMenu());
        mCollapseController.toggleCollapseState();
        mCoordinator.onSideUiSpecsChangeStarted(
                new SideUiSpecs(/* leftContainerWidth= */ 0, /* rightContainerWidth= */ 0),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        mCoordinator.onSideUiSpecsChangeCompleted(
                new SideUiSpecs(/* leftContainerWidth= */ 0, /* rightContainerWidth= */ 0),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        when(mMockSideUiCoordinator.getCurrentSideUiSpecs())
                .thenReturn(new SideUiSpecs(mExpandedRailWidth, /* rightContainerWidth= */ 0));
        assertNull(
                mCoordinator.onPreSideUiSpecsChange(
                        new SideUiSpecs(mCollapsedRailWidth, /* rightContainerWidth= */ 0),
                        UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true)));

        assertEquals(0, mTabListFactoryCallCount);
        verifyNoInteractions(mMockTabListCoordinator);
    }

    private void enableManualResize() {
        FeatureOverrides.newBuilder()
                .param(ChromeFeatureList.ANDROID_VERTICAL_TABS, "manual_resize", true)
                .apply();
    }

    /** Enables expand-on-hover on a desktop device, keeping manual resize enabled. */
    private void enableExpandOnHover() {
        DeviceInfo.setIsDesktopForTesting(true);
        FeatureOverrides.newBuilder()
                .param(ChromeFeatureList.ANDROID_VERTICAL_TABS, "manual_resize", true)
                .param(ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", true)
                .apply();
    }

    private void assertShowableWidth(@Px int expectedWidth, @Px int windowWidth) {
        assertEquals(expectedWidth, determineShowableSize(windowWidth).mReservedWidth);
    }

    private void assertShowableSize(
            @Px int expectedReservedWidth, @Px int expectedRenderedWidth, @Px int windowWidth) {
        assertEquals(
                new SideUiSize(expectedReservedWidth, expectedRenderedWidth, HeightType.TOOLBAR),
                determineShowableSize(windowWidth));
    }

    private @Px int getAvailableWidth(@Px int windowWidth) {
        int minWebContentsWidthPx =
                ViewUtils.dpToPx(mActivity, SideUiCoordinator.MIN_WEB_CONTENTS_WIDTH_DP);
        return Math.max(windowWidth - minWebContentsWidthPx, 0);
    }

    private SideUiSize determineShowableSize(@Px int windowWidth) {
        return mCoordinator.determineShowableSize(
                getAvailableWidth(windowWidth), windowWidth, /* isFullscreen= */ false);
    }

    private void updateLayoutConstraints(@Px int windowWidth) {
        mCoordinator.onLayoutConstraintsUpdated(
                getAvailableWidth(windowWidth), windowWidth, /* isFullscreen= */ false);
    }

    /** Returns specs for the rail, which is anchored to the left, with no other container. */
    private SideUiSpecs specs(@Px int reservedWidth, @Px int renderedWidth) {
        return new SideUiSpecs(
                Map.of(
                        AnchorSide.LEFT,
                        new SideUiSize(reservedWidth, renderedWidth, HeightType.TOOLBAR)));
    }

    private void setWindowWidthPx(@Px int widthPx) {
        Configuration config = new Configuration(mActivity.getResources().getConfiguration());
        config.screenWidthDp = ViewUtils.pxToDp(mActivity, widthPx);
        mActivityController.configurationChange(config);
    }

    /** Returns the {@link ExternalDragObserver} the coordinator registered with the list. */
    private ExternalDragObserver captureExternalDragObserver() {
        ArgumentCaptor<ExternalDragObserver> captor =
                ArgumentCaptor.forClass(ExternalDragObserver.class);
        verify(mMockTabListCoordinator).setExternalDragObserver(captor.capture());
        return captor.getValue();
    }
}
