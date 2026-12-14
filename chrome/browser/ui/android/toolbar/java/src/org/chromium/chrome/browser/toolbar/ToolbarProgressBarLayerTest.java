// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.Resources;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;

import androidx.coordinatorlayout.widget.CoordinatorLayout;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlType;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlVisibility;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.omnibox.UrlBarData;
import org.chromium.chrome.browser.toolbar.top.CaptureReadinessResult;
import org.chromium.chrome.browser.toolbar.top.ResourceFactory;
import org.chromium.chrome.browser.toolbar.top.ResourceFactoryJni;
import org.chromium.chrome.browser.toolbar.top.Toolbar;
import org.chromium.chrome.browser.toolbar.top.ToolbarControlContainer;
import org.chromium.chrome.browser.toolbar.top.ToolbarLayout;
import org.chromium.chrome.browser.toolbar.top.ToolbarPhone;
import org.chromium.chrome.browser.toolbar.top.ToolbarSnapshotDifference;
import org.chromium.components.browser_ui.widget.ClipDrawableProgressBar.DrawingInfo;
import org.chromium.ui.base.TestActivity;

/** Unit tests for {@link ToolbarProgressBarLayer}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ToolbarProgressBarLayerTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private TopControlsStacker mTopControlsStacker;
    @Mock private BottomControlsStacker mBottomControlsStacker;
    @Mock private ResourceFactory.Natives mResourceFactoryJni;
    @Mock private Toolbar mMockToolbar;
    @Mock private ToolbarDataProvider mToolbarDataProvider;

    private Activity mActivity;
    private ToolbarControlContainer mControlContainer;
    private ToolbarProgressBar mProgressBarView;
    private View mProgressBarContainer;
    private View mToolbarHairline;
    private ToolbarLayout mToolbarLayout;

    private ToolbarProgressBarLayer mLayer;
    private @ControlsPosition int mTestControlPosition = ControlsPosition.BOTTOM;
    private SettableMonotonicObservableSupplier<Integer> mTopAnchorViewIdSupplier;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        ResourceFactoryJni.setInstanceForTesting(mResourceFactoryJni);
        mControlContainer = new ToolbarControlContainer(mActivity, /* attrs= */ null);
        mProgressBarView = new ToolbarProgressBar(mActivity, /* attrs= */ null);
        mProgressBarContainer = new View(mActivity);
        CoordinatorLayout contentView = new CoordinatorLayout(mActivity);
        contentView.addView(mProgressBarContainer);
        mToolbarHairline = new View(mActivity);
        mToolbarLayout = new ToolbarPhone(mActivity, /* attrs= */ null);
        mToolbarLayout.setLayoutParams(new ViewGroup.LayoutParams(400, 80));

        mTopAnchorViewIdSupplier = ObservableSuppliers.createMonotonic(Resources.ID_NULL);

        mLayer =
                new ToolbarProgressBarLayer(
                        mControlContainer,
                        mProgressBarContainer,
                        mProgressBarView,
                        mToolbarHairline,
                        () -> mTestControlPosition,
                        mTopAnchorViewIdSupplier,
                        mTopControlsStacker,
                        mBottomControlsStacker,
                        /* isToolbarPositionCustomizationEnabled= */ false,
                        mToolbarLayout);
    }

    @Test
    public void testTopControlVisibility() {
        mProgressBarView.start();
        mTestControlPosition = ControlsPosition.TOP;
        assertEquals(TopControlVisibility.VISIBLE, mLayer.getTopControlVisibility());

        mTestControlPosition = ControlsPosition.BOTTOM;
        assertEquals(TopControlVisibility.HIDDEN, mLayer.getTopControlVisibility());

        mProgressBarView.finish(/* fadeOut= */ false);
        mTestControlPosition = ControlsPosition.TOP;
        assertEquals(TopControlVisibility.HIDDEN, mLayer.getTopControlVisibility());
    }

    @Test
    public void testUpdateTopAnchorView() {
        mTestControlPosition = ControlsPosition.TOP;
        mControlContainer.setId(123);
        mProgressBarContainer.setLayoutParams(
                new CoordinatorLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        // The progress bar anchors to whatever the supplier resolves (the anchor priority ladder
        // now lives in ToolbarManager).
        mTopAnchorViewIdSupplier.set(mControlContainer.getId());
        mLayer.onTopControlLayerHeightChanged(0, 0);
        ShadowLooper.idleMainLooper();
        assertEquals(
                mControlContainer.getId(),
                ((CoordinatorLayout.LayoutParams) mProgressBarContainer.getLayoutParams())
                        .getAnchorId());

        // Bookmark bar Id resolved by the supplier.
        mTopAnchorViewIdSupplier.set(456);
        ShadowLooper.idleMainLooper();
        mLayer.onTopControlLayerHeightChanged(0, 0);
        ShadowLooper.idleMainLooper();
        assertEquals(
                456,
                ((CoordinatorLayout.LayoutParams) mProgressBarContainer.getLayoutParams())
                        .getAnchorId());

        // Tab sharing toolbar Id resolved by the supplier.
        mTopAnchorViewIdSupplier.set(R.id.tab_sharing_toolbar_container);
        ShadowLooper.idleMainLooper();
        mLayer.onTopControlLayerHeightChanged(0, 0);
        ShadowLooper.idleMainLooper();
        assertEquals(
                R.id.tab_sharing_toolbar_container,
                ((CoordinatorLayout.LayoutParams) mProgressBarContainer.getLayoutParams())
                        .getAnchorId());
    }

    @Test
    public void testUpdateTopAnchorView_customizationEnabled() {
        ToolbarProgressBarLayer layer =
                new ToolbarProgressBarLayer(
                        mControlContainer,
                        mProgressBarContainer,
                        mProgressBarView,
                        mToolbarHairline,
                        () -> mTestControlPosition,
                        mTopAnchorViewIdSupplier,
                        mTopControlsStacker,
                        mBottomControlsStacker,
                        /* isToolbarPositionCustomizationEnabled= */ true,
                        mToolbarLayout);

        mTestControlPosition = ControlsPosition.TOP;
        mControlContainer.setId(123);
        CoordinatorLayout.LayoutParams params =
                new CoordinatorLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
        params.setAnchorId(mControlContainer.getId());
        mProgressBarContainer.setLayoutParams(params);

        // When customization is enabled, updateTopAnchorView() bails out early, so the supplier's
        // value is never applied.
        mTopAnchorViewIdSupplier.set(456);
        ShadowLooper.idleMainLooper();
        layer.onTopControlLayerHeightChanged(0, 0);
        assertEquals(
                mControlContainer.getId(),
                ((CoordinatorLayout.LayoutParams) mProgressBarContainer.getLayoutParams())
                        .getAnchorId());
    }

    @Test
    public void testOnProgressBarInfoUpdate_withXOffset() {
        DrawingInfo drawingInfo = new DrawingInfo();
        drawingInfo.progressBarRect.set(0, 0, 100, 10);
        drawingInfo.progressBarBackgroundRect.set(100, 0, 500, 10);
        drawingInfo.progressBarStaticBackgroundRect.set(0, 0, 500, 10);

        ViewGroup.MarginLayoutParams params =
                new ViewGroup.MarginLayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        params.leftMargin = 240;
        mProgressBarContainer.setLayoutParams(params);

        mLayer.onProgressBarInfoUpdate(drawingInfo);

        assertEquals(0, drawingInfo.progressBarRect.left);
        assertEquals(100, drawingInfo.progressBarRect.right);
        assertEquals(100, drawingInfo.progressBarBackgroundRect.left);
        assertEquals(500, drawingInfo.progressBarBackgroundRect.right);
        assertEquals(0, drawingInfo.progressBarStaticBackgroundRect.left);
        assertEquals(500, drawingInfo.progressBarStaticBackgroundRect.right);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER)
    public void testOnProgressBarInfoUpdate_topPosition_ntpToTopScalpTransition() {
        ToolbarControlContainer controlContainer = createInflatedControlContainer();
        View hairline = controlContainer.findViewById(R.id.toolbar_hairline);
        hairline.layout(0, 0, 1080, 3);
        ToolbarProgressBarLayer layer = createTopLayer(controlContainer, hairline);

        // 1. Navigating away from a Custom NTP while still holding the stale Custom-NTP capture
        // (captureHeight = 323, topOffsetInCapture = 173) with TOP_SCALP = 173: ToolbarLayer sits
        // at y = 173 - 173 = 0, so yOffset adds +173 -> 147 + 3 - (5 / 2) + 173 = 321 (screen y =
        // 0 + 321 = 321).
        captureToolbar(controlContainer, /* edgeToEdgeTopPadding= */ 173, /* height= */ 323);
        assertEquals(323, controlContainer.getToolbarCaptureHeight());
        assertEquals(173, controlContainer.getToolbarTopOffsetInCapture());

        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TOOLBAR)).thenReturn(173);
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.PROGRESS_BAR))
                .thenReturn(173 + 147);

        DrawingInfo drawingInfo = new DrawingInfo();
        drawingInfo.progressBarRect.set(0, 0, 500, 5);
        layer.onProgressBarInfoUpdate(drawingInfo);
        assertEquals(321, drawingInfo.progressBarRect.top);

        // 2. Once the fresh web-page capture arrives (captureHeight = 150, topOffsetInCapture = 0),
        // ToolbarLayer moves to y = 173, and yOffset drops to 148 so screen y stays 173 + 148 =
        // 321 (instead of floating at 173 + 321 = 494).
        captureToolbar(controlContainer, /* edgeToEdgeTopPadding= */ 0, /* height= */ 150);
        assertEquals(150, controlContainer.getToolbarCaptureHeight());
        assertEquals(0, controlContainer.getToolbarTopOffsetInCapture());

        drawingInfo = new DrawingInfo();
        drawingInfo.progressBarRect.set(0, 0, 500, 5);
        layer.onProgressBarInfoUpdate(drawingInfo);
        assertEquals(148, drawingInfo.progressBarRect.top);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER)
    public void testOnProgressBarInfoUpdate_topPosition_hiddenHairline() {
        View hairline = new View(mActivity);
        hairline.layout(0, 0, 1080, 3);
        hairline.setVisibility(View.INVISIBLE);
        ToolbarControlContainer controlContainer = createInflatedControlContainer();
        captureToolbar(controlContainer, /* edgeToEdgeTopPadding= */ 0, /* height= */ 150);
        ToolbarProgressBarLayer layer = createTopLayer(controlContainer, hairline);

        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TOOLBAR)).thenReturn(173);
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.PROGRESS_BAR))
                .thenReturn(173 + 147);

        DrawingInfo drawingInfo = new DrawingInfo();
        drawingInfo.progressBarRect.set(0, 0, 500, 5);
        layer.onProgressBarInfoUpdate(drawingInfo);
        // hairlineHeight == 0 when hairline is invisible: 147 + 0 - (5 / 2) = 145.
        assertEquals(145, drawingInfo.progressBarRect.top);

        hairline.setVisibility(View.VISIBLE);
        drawingInfo = new DrawingInfo();
        drawingInfo.progressBarRect.set(0, 0, 500, 5);
        layer.onProgressBarInfoUpdate(drawingInfo);
        assertEquals(148, drawingInfo.progressBarRect.top);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER)
    public void testGetTopAnchoredProgressBarGravity_default() {
        assertEquals(Gravity.CENTER, ToolbarProgressBarLayer.getTopAnchoredProgressBarGravity());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER,
        ChromeFeatureList.APB144_PATCH4
    })
    public void testGetTopAnchoredProgressBarGravity_animatedProgressBar() {
        assertEquals(Gravity.BOTTOM, ToolbarProgressBarLayer.getTopAnchoredProgressBarGravity());
    }

    private ToolbarControlContainer createInflatedControlContainer() {
        ToolbarControlContainer controlContainer =
                (ToolbarControlContainer)
                        mActivity.getLayoutInflater().inflate(R.layout.control_container, null);
        controlContainer.initWithToolbar(R.layout.toolbar_tablet, R.dimen.toolbar_height_no_shadow);
        ViewGroup toolbarView = controlContainer.findViewById(R.id.toolbar);
        when(mToolbarDataProvider.getUrlBarData()).thenReturn(UrlBarData.EMPTY);
        when(mMockToolbar.isReadyForTextureCapture())
                .thenReturn(
                        CaptureReadinessResult.readyWithSnapshotDifference(
                                ToolbarSnapshotDifference.URL_TEXT));
        controlContainer.setPostInitializationDependencies(
                mMockToolbar,
                toolbarView,
                /* isIncognito= */ false,
                /* constraintsSupplier= */ ObservableSuppliers.createNullable(),
                /* tabSupplier= */ () -> null,
                /* compositorInMotionSupplier= */ ObservableSuppliers.alwaysFalse(),
                /* browserStateBrowserControlsVisibilityDelegate= */ null,
                /* layoutStateProviderSupplier= */ new OneshotSupplierImpl<>(),
                /* fullscreenManager= */ null,
                mToolbarDataProvider,
                /* desktopWindowStateManager= */ null,
                mTopControlsStacker);
        return controlContainer;
    }

    private void captureToolbar(
            ToolbarControlContainer controlContainer, int edgeToEdgeTopPadding, int height) {
        when(mMockToolbar.getEdgeToEdgeTopPadding()).thenReturn(edgeToEdgeTopPadding);
        controlContainer.findViewById(R.id.toolbar_container).layout(0, 0, 1080, height);
        controlContainer.getToolbarResourceAdapter().onResourceRequested();
        controlContainer.getToolbarResourceAdapter().triggerBitmapCapture();
    }

    private ToolbarProgressBarLayer createTopLayer(
            ToolbarControlContainer controlContainer, View hairline) {
        mTestControlPosition = ControlsPosition.TOP;
        return new ToolbarProgressBarLayer(
                controlContainer,
                mProgressBarContainer,
                mProgressBarView,
                hairline,
                () -> mTestControlPosition,
                mTopAnchorViewIdSupplier,
                mTopControlsStacker,
                mBottomControlsStacker,
                /* isToolbarPositionCustomizationEnabled= */ true,
                mToolbarLayout);
    }
}
