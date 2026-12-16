// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.web_content_hairline;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.util.ArrayMap;
import android.view.View;
import android.view.ViewGroup.MarginLayoutParams;
import android.view.ViewStub;
import android.widget.FrameLayout;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider.IncognitoStateObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.HeightType;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiId;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs.SideUiSize;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.ui.base.TestActivity;

import java.util.List;
import java.util.Map;

/** Unit tests for {@link WebContentHairlineCoordinatorImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.SIDE_PANEL_TOP_HAIRLINE_REFACTOR_ANDROID)
public class WebContentHairlineCoordinatorImplTest {

    private static final int HAIRLINE_HEIGHT = 1;
    private static final float EPSILON = 0.001f;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private SideUiStateProvider mSideUiStateProvider;
    @Mock private IncognitoStateProvider mIncognitoStateProvider;
    @Mock private TopControlsStacker mTopControlsStacker;

    private TestActivity mActivity;
    private WebContentHairlineCoordinatorImpl mCoordinator;
    private WebContentHairlineContainer mHairlineContainer;
    private MarginLayoutParams mLayoutParams;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        FrameLayout parent = new FrameLayout(mActivity);
        ViewStub hairlineContainerStub = new ViewStub(mActivity);
        parent.addView(hairlineContainerStub, new FrameLayout.LayoutParams(0, 0));

        mCoordinator =
                new WebContentHairlineCoordinatorImpl(
                        mBrowserControlsStateProvider,
                        mSideUiStateProvider,
                        mIncognitoStateProvider,
                        mTopControlsStacker,
                        hairlineContainerStub);

        mHairlineContainer = (WebContentHairlineContainer) parent.getChildAt(0);
        mLayoutParams = (MarginLayoutParams) mHairlineContainer.getLayoutParams();
    }

    @Test
    public void testDestroy() {
        BrowserControlsStateProvider.Observer controlsObserver = captureBrowserControlsObserver();
        SideUiObserver sideUiObserver = captureSideUiObserver();
        IncognitoStateObserver incognitoObserver = captureIncognitoObserver();

        mCoordinator.destroy();
        verify(mBrowserControlsStateProvider).removeObserver(controlsObserver);
        verify(mSideUiStateProvider).removeObserver(sideUiObserver);
        verify(mIncognitoStateProvider).removeObserver(incognitoObserver);
    }

    @Test
    public void testTopControlsChangesUpdateMarginAndTopHairline() {
        BrowserControlsStateProvider.Observer observer = captureBrowserControlsObserver();

        // 1. Height change with non-zero offset and side UI showing: shows top edge.
        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(true);
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(100f);
        observer.onTopControlsHeightChanged(
                /* topControlsHeight= */ 100, /* topControlsMinHeight= */ 0);

        assertEquals("Top margin should be updated.", 100, mLayoutParams.topMargin);
        assertTrue(getSingleVisibleSpec(mHairlineContainer).shouldDrawTopEdge());

        // 2. Offset change skips relayout when unchanged, and updates margin when changed.
        clearLayoutRequest(mHairlineContainer);
        triggerControlsOffsetChanged(observer);
        assertFalse(mHairlineContainer.isLayoutRequested());

        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(50f);
        triggerControlsOffsetChanged(observer);
        assertEquals("Top margin should be updated.", 50, mLayoutParams.topMargin);
        assertTrue(mHairlineContainer.isLayoutRequested());
        assertTrue(getSingleVisibleSpec(mHairlineContainer).shouldDrawTopEdge());

        // 3. Zero offset hides top hairline and resets margin to 0.
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(0f);
        triggerControlsOffsetChanged(observer);
        assertEquals("Top margin should be updated to 0.", 0, mLayoutParams.topMargin);
        assertAllFramesHidden(mHairlineContainer);
    }

    @Test
    public void testControlsOffsetChangedSkipsMarginWhenNoSideUiShowing() {
        BrowserControlsStateProvider.Observer controlsObserver = captureBrowserControlsObserver();
        SideUiObserver sideUiObserver = captureSideUiObserver();

        // No side UI showing: the margin isn't updated and no layout is requested.
        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(false);
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(50f);
        clearLayoutRequest(mHairlineContainer);
        triggerControlsOffsetChanged(controlsObserver);

        assertEquals("Top margin should not be updated.", 0, mLayoutParams.topMargin);
        assertFalse(mHairlineContainer.isLayoutRequested());
        assertAllFramesHidden(mHairlineContainer);

        // Once a side UI shows, the margin catches up.
        SideUiSpecs rightSpecs = sideUiSpecs(/* leftWidth= */ 0, /* rightWidth= */ 100);
        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(true);
        when(mSideUiStateProvider.getCurrentSideUiSpecs()).thenReturn(rightSpecs);
        sideUiObserver.onSideUiSpecsChangeCompleted(
                rightSpecs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        assertEquals("Top margin should be updated.", 50, mLayoutParams.topMargin);
        assertTrue(getSingleVisibleSpec(mHairlineContainer).shouldDrawTopEdge());
    }

    @Test
    public void testSinglePaneSpecUpdatesForSideUiChanges() {
        SideUiObserver observer = captureSideUiObserver();
        UiUpdateRequest request =
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true);
        float expectedRadius = mActivity.getResources().getDimension(R.dimen.rounded_corner_radius);
        float expectedBottomLeftRadius =
                mActivity.getResources().getDimension(R.dimen.bottom_left_rounded_corner_radius);

        // 1. Show left SideUI.
        SideUiSpecs leftSpecs = sideUiSpecs(/* leftWidth= */ 100, /* rightWidth= */ 0);
        when(mSideUiStateProvider.getCurrentSideUiSpecs()).thenReturn(leftSpecs);
        observer.onSideUiSpecsChangeCompleted(leftSpecs, request);
        WebContentPaneFrameSpec leftSpec = getSingleVisibleSpec(mHairlineContainer);
        assertTrue(leftSpec.shouldDrawLeftEdge());
        assertEquals(expectedRadius, leftSpec.getTopLeftRadiusPx(), EPSILON);
        assertFalse(leftSpec.shouldDrawRightEdge());
        assertEquals(0f, leftSpec.getTopRightRadiusPx(), EPSILON);
        assertEquals(0f, leftSpec.getBottomLeftRadiusPx(), EPSILON);
        assertFalse(leftSpec.shouldUseRailSurfaceForBottomLeft());

        // 2. Show left Vertical Tabs + right SideUI: bottom-left rail mask only + right stroke.
        SideUiSpecs vtAndRightSpecs = sideUiSpecs(/* leftWidth= */ 100, /* rightWidth= */ 50);
        when(mSideUiStateProvider.isSideUiShowing(SideUiId.VERTICAL_TABS)).thenReturn(true);
        when(mSideUiStateProvider.getCurrentSideUiSpecs()).thenReturn(vtAndRightSpecs);
        observer.onSideUiSpecsChangeCompleted(vtAndRightSpecs, request);
        WebContentPaneFrameSpec vtAndRightSpec = getSingleVisibleSpec(mHairlineContainer);
        assertFalse(vtAndRightSpec.shouldDrawLeftEdge());
        assertEquals(0f, vtAndRightSpec.getTopLeftRadiusPx(), EPSILON);
        assertTrue(vtAndRightSpec.shouldDrawRightEdge());
        assertEquals(expectedRadius, vtAndRightSpec.getTopRightRadiusPx(), EPSILON);
        assertEquals(expectedBottomLeftRadius, vtAndRightSpec.getBottomLeftRadiusPx(), EPSILON);
        assertTrue(vtAndRightSpec.shouldUseRailSurfaceForBottomLeft());

        // 3. Hide all SideUI, then re-show identical specs to verify cache invalidation.
        SideUiSpecs emptySpecs = sideUiSpecs(/* leftWidth= */ 0, /* rightWidth= */ 0);
        when(mSideUiStateProvider.isSideUiShowing(SideUiId.VERTICAL_TABS)).thenReturn(false);
        when(mSideUiStateProvider.getCurrentSideUiSpecs()).thenReturn(emptySpecs);
        observer.onSideUiSpecsChangeCompleted(emptySpecs, request);
        assertAllFramesHidden(mHairlineContainer);

        when(mSideUiStateProvider.isSideUiShowing(SideUiId.VERTICAL_TABS)).thenReturn(true);
        when(mSideUiStateProvider.getCurrentSideUiSpecs()).thenReturn(vtAndRightSpecs);
        observer.onSideUiSpecsChangeCompleted(vtAndRightSpecs, request);
        assertEquals(vtAndRightSpec, getSingleVisibleSpec(mHairlineContainer));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SIDE_PANEL_TOP_HAIRLINE_REFACTOR_ANDROID)
    public void testTopHairlineHiddenWhenFeatureDisabled() {
        BrowserControlsStateProvider.Observer observer = captureBrowserControlsObserver();

        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(true);
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(100f);
        observer.onTopControlsHeightChanged(
                /* topControlsHeight= */ 100, /* topControlsMinHeight= */ 0);

        assertEquals("Top margin should still be updated.", 100, mLayoutParams.topMargin);
        assertAllFramesHidden(mHairlineContainer);
    }

    @Test
    public void testControlsOffsetChangedUpdatesMargin_whenBookmarkBarIsShowing() {
        BrowserControlsStateProvider.Observer observer = captureBrowserControlsObserver();

        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(true);
        when(mTopControlsStacker.isLayerAtBottom(TopControlType.BOOKMARK_BAR)).thenReturn(true);
        when(mBrowserControlsStateProvider.getTopControlsHairlineHeight())
                .thenReturn(HAIRLINE_HEIGHT);
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(100f);
        triggerControlsOffsetChanged(observer);

        assertEquals(
                "Top margin should subtract hairline height when bookmark bar is showing.",
                100 - HAIRLINE_HEIGHT,
                mLayoutParams.topMargin);
        assertTrue(getSingleVisibleSpec(mHairlineContainer).shouldDrawTopEdge());
    }

    private static SideUiSpecs sideUiSpecs(int leftWidth, int rightWidth) {
        Map<Integer, SideUiSize> map = new ArrayMap<>();
        if (leftWidth > 0) map.put(AnchorSide.LEFT, new SideUiSize(leftWidth, HeightType.TOOLBAR));
        if (rightWidth > 0) {
            map.put(AnchorSide.RIGHT, new SideUiSize(rightWidth, HeightType.TOOLBAR));
        }
        return new SideUiSpecs(map);
    }

    private static WebContentPaneFrameSpec getSingleVisibleSpec(
            WebContentHairlineContainer container) {
        List<WebContentPaneFrameView> views = container.getFrameViewsForTesting();
        assertEquals("Expected one frame view.", 1, views.size());
        assertEquals(View.VISIBLE, views.get(0).getVisibility());
        WebContentPaneFrameSpec spec = views.get(0).getSpecForTesting();
        assertNotNull(spec);
        return spec;
    }

    private static void assertAllFramesHidden(WebContentHairlineContainer container) {
        assertTrue(container.getFrameViewsForTesting().isEmpty());
    }

    /** Lays out the hairline container to clear any pending layout request. */
    private static void clearLayoutRequest(WebContentHairlineContainer container) {
        container.layout(0, 0, 100, 100);
        assertFalse(container.isLayoutRequested());
    }

    private static void triggerControlsOffsetChanged(
            BrowserControlsStateProvider.Observer observer) {
        observer.onControlsOffsetChanged(
                /* topOffset= */ 0,
                /* topControlsMinHeightOffset= */ 0,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ 0,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);
    }

    private BrowserControlsStateProvider.Observer captureBrowserControlsObserver() {
        ArgumentCaptor<BrowserControlsStateProvider.Observer> observerCaptor =
                ArgumentCaptor.forClass(BrowserControlsStateProvider.Observer.class);
        verify(mBrowserControlsStateProvider).addObserver(observerCaptor.capture());
        return observerCaptor.getValue();
    }

    private SideUiObserver captureSideUiObserver() {
        ArgumentCaptor<SideUiObserver> observerCaptor =
                ArgumentCaptor.forClass(SideUiObserver.class);
        verify(mSideUiStateProvider).addObserver(observerCaptor.capture());
        return observerCaptor.getValue();
    }

    private IncognitoStateObserver captureIncognitoObserver() {
        ArgumentCaptor<IncognitoStateObserver> observerCaptor =
                ArgumentCaptor.forClass(IncognitoStateObserver.class);
        verify(mIncognitoStateProvider)
                .addIncognitoStateObserverAndTrigger(observerCaptor.capture());
        return observerCaptor.getValue();
    }
}
