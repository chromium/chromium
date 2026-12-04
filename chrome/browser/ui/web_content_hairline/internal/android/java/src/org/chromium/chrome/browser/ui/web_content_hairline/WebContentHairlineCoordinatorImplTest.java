// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.web_content_hairline;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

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
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.HeightType;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiId;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs.SideUiSize;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.ui.base.TestActivity;

import java.util.Collections;
import java.util.Map;

/** Unit tests for {@link WebContentHairlineCoordinatorImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.SIDE_PANEL_TOP_HAIRLINE_REFACTOR_ANDROID)
public class WebContentHairlineCoordinatorImplTest {

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private SideUiStateProvider mSideUiStateProvider;
    @Mock private IncognitoStateProvider mIncognitoStateProvider;
    @Mock private TopControlsStacker mTopControlsStacker;

    private static final int HAIRLINE_HEIGHT = 1;

    private WebContentHairlineCoordinatorImpl mCoordinator;

    private View mTopHairline;
    private View mLeftHairline;
    private View mTopLeftRoundedCorner;
    private View mRightHairline;
    private View mTopRightRoundedCorner;
    private View mBottomLeftRoundedCorner;

    private WebContentHairlineContainer mHairlineContainer;
    private MarginLayoutParams mLayoutParams;

    @Before
    public void setUp() {
        TestActivity activity = Robolectric.buildActivity(TestActivity.class).setup().get();

        FrameLayout parent = new FrameLayout(activity);
        ViewStub hairlineContainerStub = new ViewStub(activity);
        parent.addView(hairlineContainerStub, new FrameLayout.LayoutParams(0, 0));

        mCoordinator =
                new WebContentHairlineCoordinatorImpl(
                        mBrowserControlsStateProvider,
                        mSideUiStateProvider,
                        mIncognitoStateProvider,
                        mTopControlsStacker,
                        hairlineContainerStub);

        WebContentHairlineContainer hairlineContainer =
                (WebContentHairlineContainer) parent.getChildAt(0);
        mHairlineContainer = hairlineContainer;
        mLayoutParams = (MarginLayoutParams) hairlineContainer.getLayoutParams();

        mTopHairline = hairlineContainer.getTopHairline();
        mLeftHairline = hairlineContainer.getLeftHairline();
        mTopLeftRoundedCorner = hairlineContainer.getTopLeftRoundedCorner();
        mRightHairline = hairlineContainer.getRightHairline();
        mTopRightRoundedCorner = hairlineContainer.getTopRightRoundedCorner();
        mBottomLeftRoundedCorner = hairlineContainer.getBottomLeftRoundedCorner();
    }

    @Test
    public void testDestroy() {
        ArgumentCaptor<BrowserControlsStateProvider.Observer> controlsObserverCaptor =
                ArgumentCaptor.forClass(BrowserControlsStateProvider.Observer.class);
        verify(mBrowserControlsStateProvider).addObserver(controlsObserverCaptor.capture());

        ArgumentCaptor<SideUiObserver> sideUiObserverCaptor =
                ArgumentCaptor.forClass(SideUiObserver.class);
        verify(mSideUiStateProvider).addObserver(sideUiObserverCaptor.capture());

        ArgumentCaptor<IncognitoStateProvider.IncognitoStateObserver> incognitoObserverCaptor =
                ArgumentCaptor.forClass(IncognitoStateProvider.IncognitoStateObserver.class);
        verify(mIncognitoStateProvider)
                .addIncognitoStateObserverAndTrigger(incognitoObserverCaptor.capture());

        mCoordinator.destroy();
        verify(mBrowserControlsStateProvider).removeObserver(controlsObserverCaptor.getValue());
        verify(mSideUiStateProvider).removeObserver(sideUiObserverCaptor.getValue());
        verify(mIncognitoStateProvider).removeObserver(incognitoObserverCaptor.getValue());
    }

    @Test
    public void testTopControlsHeightChangedUpdatesMargin() {
        BrowserControlsStateProvider.Observer observer = captureBrowserControlsObserver();

        // 1. Non-zero offset and side UI showing: show top hairline.
        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(true);
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(100f);
        observer.onTopControlsHeightChanged(100, 0);

        assertEquals("Top margin should be updated.", 100, mLayoutParams.topMargin);
        assertEquals(View.VISIBLE, mTopHairline.getVisibility());

        // 2. Zero offset: hide top hairline.
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(0f);
        observer.onTopControlsHeightChanged(0, 0);

        assertEquals("Top margin should be updated to 0.", 0, mLayoutParams.topMargin);
        assertEquals(View.INVISIBLE, mTopHairline.getVisibility());
    }

    @Test
    public void testControlsOffsetChangedUpdatesMargin() {
        BrowserControlsStateProvider.Observer observer = captureBrowserControlsObserver();

        // 1. Non-zero offset and side UI showing: show top hairline.
        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(true);
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(50f);
        observer.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);

        assertEquals("Top margin should be updated.", 50, mLayoutParams.topMargin);
        assertEquals(View.VISIBLE, mTopHairline.getVisibility());

        // 2. Zero offset: hide top hairline.
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(0f);
        observer.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);

        assertEquals("Top margin should be updated to 0.", 0, mLayoutParams.topMargin);
        assertEquals(View.INVISIBLE, mTopHairline.getVisibility());
    }

    @Test
    public void testControlsOffsetChangedSkipsMarginWhenNoSideUiShowing() {
        BrowserControlsStateProvider.Observer controlsObserver = captureBrowserControlsObserver();
        SideUiObserver sideUiObserver = captureSideUiObserver();

        // No side UI showing: the margin isn't updated and no layout is requested.
        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(false);
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(50f);
        clearLayoutRequest();
        controlsObserver.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);

        assertEquals("Top margin should not be updated.", 0, mLayoutParams.topMargin);
        assertFalse(mHairlineContainer.isLayoutRequested());
        assertEquals(View.INVISIBLE, mTopHairline.getVisibility());

        // Once a side UI shows, the margin catches up.
        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(true);
        sideUiObserver.onSideUiSpecsChangeCompleted(
                new SideUiSpecs(Map.of(AnchorSide.RIGHT, new SideUiSize(100, HeightType.TOOLBAR))),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        assertEquals("Top margin should be updated.", 50, mLayoutParams.topMargin);
        assertEquals(View.VISIBLE, mTopHairline.getVisibility());
    }

    @Test
    public void testControlsOffsetChangedSkipsLayoutWhenMarginUnchanged() {
        BrowserControlsStateProvider.Observer observer = captureBrowserControlsObserver();

        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(true);
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(50f);
        observer.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        assertEquals(50, mLayoutParams.topMargin);

        // Same offset again: no layout is requested.
        clearLayoutRequest();
        observer.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        assertFalse(mHairlineContainer.isLayoutRequested());

        // New offset: the margin is updated and a layout is requested.
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(60f);
        observer.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        assertEquals(60, mLayoutParams.topMargin);
        assertTrue(mHairlineContainer.isLayoutRequested());
    }

    @Test
    public void testSideUiSpecsChangeCompletedUpdatesTopHairline() {
        SideUiObserver observer = captureSideUiObserver();

        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(true);
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(100f);
        observer.onSideUiSpecsChangeCompleted(
                new SideUiSpecs(Map.of(AnchorSide.LEFT, new SideUiSize(100, HeightType.TOOLBAR))),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        assertEquals("Top margin should be updated.", 100, mLayoutParams.topMargin);
        assertEquals(View.VISIBLE, mTopHairline.getVisibility());

        // Once no side UI is showing, the top hairline should be hidden.
        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(false);
        observer.onSideUiSpecsChangeCompleted(
                new SideUiSpecs(Collections.emptyMap()),
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        assertEquals(View.INVISIBLE, mTopHairline.getVisibility());
    }

    @Test
    public void testHairlineVisibilityChangesDuringTransitions() {
        SideUiObserver observer = captureSideUiObserver();

        // 1. Assert initially INVISIBLE.
        assertEquals(View.INVISIBLE, mLeftHairline.getVisibility());
        assertEquals(View.INVISIBLE, mTopLeftRoundedCorner.getVisibility());
        assertEquals(View.INVISIBLE, mRightHairline.getVisibility());
        assertEquals(View.INVISIBLE, mTopRightRoundedCorner.getVisibility());
        assertEquals(View.INVISIBLE, mBottomLeftRoundedCorner.getVisibility());

        // 2. Show left SideUI.
        SideUiSpecs showLeftSpecs =
                new SideUiSpecs(Map.of(AnchorSide.LEFT, new SideUiSize(100, HeightType.TOOLBAR)));
        observer.onSideUiSpecsChangeCompleted(
                showLeftSpecs,
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        assertEquals(View.VISIBLE, mLeftHairline.getVisibility());
        assertEquals(View.VISIBLE, mTopLeftRoundedCorner.getVisibility());
        assertEquals(View.INVISIBLE, mRightHairline.getVisibility());
        assertEquals(View.INVISIBLE, mTopRightRoundedCorner.getVisibility());
        assertEquals(View.INVISIBLE, mBottomLeftRoundedCorner.getVisibility());

        // 3. Hide left SideUI and show right SideUI.
        SideUiSpecs showRightSpecs =
                new SideUiSpecs(Map.of(AnchorSide.RIGHT, new SideUiSize(50, HeightType.TOOLBAR)));
        observer.onSideUiSpecsChangeCompleted(
                showRightSpecs,
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        assertEquals(View.INVISIBLE, mLeftHairline.getVisibility());
        assertEquals(View.INVISIBLE, mTopLeftRoundedCorner.getVisibility());
        assertEquals(View.VISIBLE, mRightHairline.getVisibility());
        assertEquals(View.VISIBLE, mTopRightRoundedCorner.getVisibility());
        assertEquals(View.INVISIBLE, mBottomLeftRoundedCorner.getVisibility());

        // 4. Hide right SideUI.
        SideUiSpecs hideAllSpecs = new SideUiSpecs(Collections.emptyMap());
        observer.onSideUiSpecsChangeCompleted(
                hideAllSpecs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        assertEquals(View.INVISIBLE, mLeftHairline.getVisibility());
        assertEquals(View.INVISIBLE, mTopLeftRoundedCorner.getVisibility());
        assertEquals(View.INVISIBLE, mRightHairline.getVisibility());
        assertEquals(View.INVISIBLE, mTopRightRoundedCorner.getVisibility());
        assertEquals(View.INVISIBLE, mBottomLeftRoundedCorner.getVisibility());
    }

    @Test
    public void testHairlineVisibilityForVerticalTabs() {
        SideUiObserver observer = captureSideUiObserver();

        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(100f);
        when(mSideUiStateProvider.isSideUiShowing(SideUiId.VERTICAL_TABS)).thenReturn(true);

        SideUiSpecs showLeftSpecs =
                new SideUiSpecs(Map.of(AnchorSide.LEFT, new SideUiSize(100, HeightType.TOOLBAR)));
        observer.onSideUiSpecsChangeCompleted(
                showLeftSpecs,
                UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        assertEquals(View.INVISIBLE, mLeftHairline.getVisibility());
        assertEquals(View.INVISIBLE, mTopLeftRoundedCorner.getVisibility());
        assertEquals(View.INVISIBLE, mRightHairline.getVisibility());
        assertEquals(View.INVISIBLE, mTopRightRoundedCorner.getVisibility());
        assertEquals(View.VISIBLE, mBottomLeftRoundedCorner.getVisibility());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SIDE_PANEL_TOP_HAIRLINE_REFACTOR_ANDROID)
    public void testTopHairlineHiddenWhenFeatureDisabled() {
        BrowserControlsStateProvider.Observer observer = captureBrowserControlsObserver();

        // Even with non-zero offset and side UI showing, if the feature is disabled,
        // the top hairline must remain INVISIBLE.
        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(true);
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(100f);
        observer.onTopControlsHeightChanged(100, 0);

        assertEquals("Top margin should still be updated.", 100, mLayoutParams.topMargin);
        assertEquals(View.INVISIBLE, mTopHairline.getVisibility());
    }

    @Test
    public void testControlsOffsetChangedUpdatesMargin_whenBookmarkBarIsShowing() {
        BrowserControlsStateProvider.Observer observer = captureBrowserControlsObserver();

        when(mSideUiStateProvider.isAnySideUiShowing()).thenReturn(true);
        when(mTopControlsStacker.isLayerAtBottom(TopControlType.BOOKMARK_BAR)).thenReturn(true);
        when(mBrowserControlsStateProvider.getTopControlsHairlineHeight())
                .thenReturn(HAIRLINE_HEIGHT);
        when(mBrowserControlsStateProvider.getTopVisibleContentOffset()).thenReturn(100f);
        observer.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);

        assertEquals(
                "Top margin should subtract hairline height when bookmark bar is showing.",
                100 - HAIRLINE_HEIGHT,
                mLayoutParams.topMargin);
        assertEquals(View.VISIBLE, mTopHairline.getVisibility());
    }

    /** Lays out the hairline container to clear any pending layout request. */
    private void clearLayoutRequest() {
        mHairlineContainer.layout(0, 0, 100, 100);
        assertFalse(mHairlineContainer.isLayoutRequested());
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
}
