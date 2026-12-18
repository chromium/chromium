// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.top;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assume.assumeFalse;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.graphics.Color;
import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.MathUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.BuildConfig;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsOffsetTagsInfo;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.theme.ToolbarThemeColorProvider;
import org.chromium.chrome.browser.toolbar.ToolbarProgressBar;
import org.chromium.components.browser_ui.widget.ClipDrawableProgressBar.DrawingInfo;
import org.chromium.ui.modelutil.PropertyModel;

/** Tests for the top toolbar overlay's mediator (composited version of the top toolbar). */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
public class TopToolbarOverlayMediatorTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    private Context mContext;
    @Mock private LayoutStateProvider mLayoutStateProvider;
    @Mock private BrowserControlsVisibilityManager mBrowserControlsVisibilityManager;
    @Mock private ToolbarThemeColorProvider mToolbarThemeColorProvider;
    @Mock private Tab mTab;
    @Mock private Tab mTab2;
    private ToolbarProgressBar mProgressBar;

    @Captor private ArgumentCaptor<TabObserver> mTabObserverCaptor;

    @Captor
    private ArgumentCaptor<BrowserControlsStateProvider.Observer> mBrowserControlsObserverCaptor;

    @Captor private ArgumentCaptor<LayoutStateObserver> mLayoutObserverCaptor;

    private final SettableMonotonicObservableSupplier<Tab> mTabSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableNonNullObservableSupplier<Integer> mBottomToolbarControlsOffsetSupplier =
            ObservableSuppliers.createNonNull(0);
    private final SettableNonNullObservableSupplier<Boolean> mSuppressToolbarSceneLayerSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableMonotonicObservableSupplier<Long> mCaptureResourceIdSupplier =
            ObservableSuppliers.createMonotonic();
    private TopToolbarOverlayMediator mMediator;
    private PropertyModel mModel;

    @Before
    public void beforeTest() {
        mContext = ContextUtils.getApplicationContext();
        mContext.setTheme(R.style.Theme_BrowserUI_DayNight);
        TopToolbarOverlayMediator.setToolbarBackgroundColorForTesting(Color.RED);
        TopToolbarOverlayMediator.setUrlBarColorForTesting(Color.BLUE);
        TopToolbarOverlayMediator.setIsTabletForTesting(false);
        mProgressBar = new ToolbarProgressBar(mContext, /* attrs= */ null);

        mModel =
                new PropertyModel.Builder(TopToolbarOverlayProperties.ALL_KEYS)
                        .with(TopToolbarOverlayProperties.RESOURCE_ID, 0)
                        .with(TopToolbarOverlayProperties.URL_BAR_RESOURCE_ID, 0)
                        .with(TopToolbarOverlayProperties.LEGACY_CONTENT_OFFSET, 0)
                        .with(TopToolbarOverlayProperties.SHOW_SHADOW, true)
                        .with(
                                TopToolbarOverlayProperties.TOOLBAR_BACKGROUND_COLOR,
                                Color.TRANSPARENT)
                        .with(TopToolbarOverlayProperties.URL_BAR_COLOR, Color.TRANSPARENT)
                        .with(TopToolbarOverlayProperties.PROGRESS_BAR_INFO, null)
                        .build();

        mMediator =
                new TopToolbarOverlayMediator(
                        mModel,
                        mContext,
                        mLayoutStateProvider,
                        (info) -> {},
                        mTabSupplier,
                        mBrowserControlsVisibilityManager,
                        mToolbarThemeColorProvider,
                        mBottomToolbarControlsOffsetSupplier,
                        mSuppressToolbarSceneLayerSupplier,
                        LayoutType.BROWSING,
                        /* manualVisibilityControl= */ false,
                        mCaptureResourceIdSupplier,
                        mProgressBar);

        mMediator.setIsAndroidViewVisible(true);

        // Ensure the observer is added to the initial tab.
        setTabSupplierTab(mTab);

        verify(mTab).addObserver(mTabObserverCaptor.capture());
        verify(mBrowserControlsVisibilityManager)
                .addObserver(mBrowserControlsObserverCaptor.capture());
        verify(mLayoutStateProvider).addObserver(mLayoutObserverCaptor.capture());
        verify(mToolbarThemeColorProvider).addThemeColorObserver(mMediator);

        mLayoutObserverCaptor.getValue().onStartedShowing(LayoutType.BROWSING);
    }

    /** Set the tab that will be returned by the supplier and trigger the observer event. */
    private void setTabSupplierTab(Tab tab) {
        mTabSupplier.set(tab);
    }

    @Test
    public void testShadowVisibilityWhenControlsOffsetChanges() {
        when(mBrowserControlsVisibilityManager.getBrowserControlHiddenRatio()).thenReturn(0.0f);
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);

        assertTrue(
                "Shadow should be visible.", mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));

        when(mBrowserControlsVisibilityManager.getBrowserControlHiddenRatio()).thenReturn(0.5f);
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(100, 0, false, 0, 0, false, false, false);

        assertTrue(
                "Shadow should be visible.", mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));
    }

    private void testShadowVisibility_androidViewForceHidden() {
        mMediator.setIsAndroidViewVisible(true);

        assertTrue(
                "Shadow should be visible.", mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));

        mMediator.setIsAndroidViewVisible(false);

        assertTrue(
                "Shadow should be visible.", mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));
    }

    @Test
    public void testShadowVisibility_androidViewForceHidden_bciv_enabled() {
        testShadowVisibility_androidViewForceHidden();
    }

    private void testShadowVisibility_suppressToolbarCaptures() {
        mBrowserControlsObserverCaptor.getValue().onAndroidControlsVisibilityChanged(View.VISIBLE);
        assertTrue(
                "Shadow should be visible.", mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));

        mBrowserControlsObserverCaptor
                .getValue()
                .onAndroidControlsVisibilityChanged(View.INVISIBLE);
        assertTrue(
                "Shadow should be visible.", mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));
    }

    @Test
    public void testShadowVisibility_suppressToolbarCaptures_bciv_enabled() {
        testShadowVisibility_suppressToolbarCaptures();
    }

    private void testShadowVisibility_suppressToolbarCaptures_initialState() {
        when(mBrowserControlsVisibilityManager.getAndroidControlsVisibility())
                .thenReturn(View.VISIBLE);

        mMediator =
                new TopToolbarOverlayMediator(
                        mModel,
                        mContext,
                        mLayoutStateProvider,
                        (info) -> {},
                        mTabSupplier,
                        mBrowserControlsVisibilityManager,
                        mToolbarThemeColorProvider,
                        mBottomToolbarControlsOffsetSupplier,
                        mSuppressToolbarSceneLayerSupplier,
                        LayoutType.BROWSING,
                        /* manualVisibilityControl= */ false,
                        mCaptureResourceIdSupplier,
                        mProgressBar);
        mMediator.setIsAndroidViewVisible(true);

        assertTrue(
                "Shadow should be visible.", mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));
    }

    @Test
    public void testShadowVisibility_suppressToolbarCaptures_initialState_bciv_enabled() {
        testShadowVisibility_suppressToolbarCaptures_initialState();
    }

    @Test
    // TODO(https://crbug.com/556322774): when cleaning up APB, keep the bug fix to pass this test.
    @EnableFeatures(ChromeFeatureList.ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER)
    public void testProgressUpdate_phone_fromTabObserver() {
        // TODO(crbug.com/525121986): Failing on Desktop Android.
        assumeFalse(BuildConfig.IS_DESKTOP_ANDROID);

        mModel.set(TopToolbarOverlayProperties.PROGRESS_BAR_INFO, null);

        mTabObserverCaptor.getValue().onLoadProgressChanged(mTab, 0.25f);

        assertNull(
                "The progress bar data should be null.",
                mModel.get(TopToolbarOverlayProperties.PROGRESS_BAR_INFO));

        // Ensure the progress is correct on tab switch.
        mTabObserverCaptor.getValue().onLoadProgressChanged(mTab, 0.f);
        setTabSupplierTab(mTab2);
    }

    @Test
    public void testProgressUpdate_phone_fromProgressBar() {
        // TODO(crbug.com/525121986): Failing on Desktop Android.
        assumeFalse(BuildConfig.IS_DESKTOP_ANDROID);

        mModel.set(TopToolbarOverlayProperties.PROGRESS_BAR_INFO, null);

        // The progress bar starts at alpha 0; making it visible notifies its observers.
        mProgressBar.setAlpha(1.0f);

        assertNotNull(
                "The progress bar data should be populated.",
                mModel.get(TopToolbarOverlayProperties.PROGRESS_BAR_INFO));
    }

    @Test
    public void testProgressUpdate_tablet() {
        TopToolbarOverlayMediator.setIsTabletForTesting(true);
        mModel.set(TopToolbarOverlayProperties.PROGRESS_BAR_INFO, null);

        mTabObserverCaptor.getValue().onLoadProgressChanged(mTab, 0.25f);

        assertNull(
                "The progress bar data should be still be empty.",
                mModel.get(TopToolbarOverlayProperties.PROGRESS_BAR_INFO));
    }

    @Test
    // TODO(https://crbug.com/556322774): when cleaning up APB, keep the bug fix to pass this test.
    @EnableFeatures(ChromeFeatureList.ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER)
    public void testProgressUpdate_tablet_fromProgressBar() {
        // TODO(crbug.com/525121986): Failing on Desktop Android.
        assumeFalse(BuildConfig.IS_DESKTOP_ANDROID);

        TopToolbarOverlayMediator.setIsTabletForTesting(true);
        mModel.set(TopToolbarOverlayProperties.PROGRESS_BAR_INFO, null);

        // The progress bar starts at alpha 0; making it visible notifies its observers.
        mProgressBar.setAlpha(1.0f);

        assertNotNull(
                "The progress bar data should not be empty.",
                mModel.get(TopToolbarOverlayProperties.PROGRESS_BAR_INFO));
    }

    @Test(expected = AssertionError.class)
    public void testManualVisibility_flagNotSet() {
        // If the manual visibility flag was not set in the constructor, expect as assert if someone
        // attempts to set it.
        mMediator.setManualVisibility(false);
    }

    @Test
    public void testManualVisibility() {
        mMediator.setVisibilityManuallyControlledForTesting(true);

        // Set the manual visibility to true and modify things that would otherwise change it.
        mMediator.setManualVisibility(true);
        mMediator.setIsAndroidViewVisible(true);

        assertTrue(
                "Shadow should be visible.", mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));
        assertTrue("View should be visible.", mModel.get(TopToolbarOverlayProperties.VISIBLE));

        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(100, 0, false, 0, 0, false, false, false);

        assertTrue(
                "Shadow should be visible.", mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));
        assertTrue("View should be visible.", mModel.get(TopToolbarOverlayProperties.VISIBLE));

        // Set the manual visibility to false and modify things that would otherwise change it.
        mMediator.setManualVisibility(false);

        // Note that an invisible view implies invisible shadow as well.
        assertFalse("View should be invisible.", mModel.get(TopToolbarOverlayProperties.VISIBLE));

        mMediator.setIsAndroidViewVisible(false);

        assertFalse("View should be invisible.", mModel.get(TopToolbarOverlayProperties.VISIBLE));

        mMediator.setVisibilityManuallyControlledForTesting(false);
    }

    @Test
    public void testToolbarHairlineSuppressed() {
        mMediator.setIsAndroidViewVisible(false);
        assertTrue(
                "Shadow should be visible initially.",
                mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));

        mMediator.onToolbarHairlineSuppressedChanged(true);
        assertFalse(
                "Shadow should be hidden when hairline is suppressed.",
                mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));

        mMediator.onToolbarHairlineSuppressedChanged(false);
        assertTrue(
                "Shadow should be restored when hairline is unsuppressed.",
                mModel.get(TopToolbarOverlayProperties.SHOW_SHADOW));
    }

    @Test
    public void testAnonymize_suppressToolbarCaptures_nativePage() {
        assertFalse(mModel.get(TopToolbarOverlayProperties.ANONYMIZE));
        doReturn(true).when(mTab2).isNativePage();

        setTabSupplierTab(mTab2);

        assertTrue(mModel.get(TopToolbarOverlayProperties.ANONYMIZE));

        verify(mTab2).addObserver(mTabObserverCaptor.capture());
        doReturn(false).when(mTab2).isNativePage();
        mTabObserverCaptor.getValue().onContentChanged(mTab2);

        assertFalse(mModel.get(TopToolbarOverlayProperties.ANONYMIZE));
    }

    @Test
    public void testSuppressVisibility() {
        assertTrue("View should be visible.", mModel.get(TopToolbarOverlayProperties.VISIBLE));

        mSuppressToolbarSceneLayerSupplier.set(true);
        assertFalse("View should be gone.", mModel.get(TopToolbarOverlayProperties.VISIBLE));

        mSuppressToolbarSceneLayerSupplier.set(false);
        assertTrue("View should be visible.", mModel.get(TopToolbarOverlayProperties.VISIBLE));
    }

    @Test
    public void testInitialVisibility_suppressedBeforeConstruction() {
        doReturn(LayoutType.BROWSING).when(mLayoutStateProvider).getActiveLayoutType();
        mSuppressToolbarSceneLayerSupplier.set(true);

        PropertyModel model =
                new PropertyModel.Builder(TopToolbarOverlayProperties.ALL_KEYS)
                        .with(TopToolbarOverlayProperties.RESOURCE_ID, 0)
                        .with(TopToolbarOverlayProperties.URL_BAR_RESOURCE_ID, 0)
                        .with(TopToolbarOverlayProperties.LEGACY_CONTENT_OFFSET, 0)
                        .with(TopToolbarOverlayProperties.SHOW_SHADOW, true)
                        .with(
                                TopToolbarOverlayProperties.TOOLBAR_BACKGROUND_COLOR,
                                Color.TRANSPARENT)
                        .with(TopToolbarOverlayProperties.URL_BAR_COLOR, Color.TRANSPARENT)
                        .with(TopToolbarOverlayProperties.PROGRESS_BAR_INFO, null)
                        .with(TopToolbarOverlayProperties.VISIBLE, true)
                        .build();

        TopToolbarOverlayMediator mediator =
                new TopToolbarOverlayMediator(
                        model,
                        mContext,
                        mLayoutStateProvider,
                        (info) -> {},
                        mTabSupplier,
                        mBrowserControlsVisibilityManager,
                        mToolbarThemeColorProvider,
                        mBottomToolbarControlsOffsetSupplier,
                        mSuppressToolbarSceneLayerSupplier,
                        LayoutType.BROWSING,
                        /* manualVisibilityControl= */ false,
                        mCaptureResourceIdSupplier,
                        mProgressBar);

        assertFalse(
                "View should be hidden when suppressed before construction.",
                model.get(TopToolbarOverlayProperties.VISIBLE));

        mSuppressToolbarSceneLayerSupplier.set(false);
        assertTrue(
                "View should become visible when unsuppressed.",
                model.get(TopToolbarOverlayProperties.VISIBLE));

        mediator.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testUpdateVisibility_controlsInBrowser_hiddenOnValidLayout() {
        // The browser positions the controls, so only the Android toolbar is drawn even though the
        // overlay is on a valid layout.
        assertFalse(
                "View should be hidden when the browser positions the controls.",
                mModel.get(TopToolbarOverlayProperties.VISIBLE));

        mLayoutObserverCaptor.getValue().onStartedShowing(LayoutType.BROWSING);
        assertFalse(
                "View should stay hidden on layout change.",
                mModel.get(TopToolbarOverlayProperties.VISIBLE));

        mTabObserverCaptor.getValue().onContentChanged(mTab);
        assertFalse(
                "View should stay hidden on content change.",
                mModel.get(TopToolbarOverlayProperties.VISIBLE));

        mSuppressToolbarSceneLayerSupplier.set(true);
        mSuppressToolbarSceneLayerSupplier.set(false);
        assertFalse(
                "View should stay hidden after unsuppressing.",
                mModel.get(TopToolbarOverlayProperties.VISIBLE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testManualVisibility_controlsInBrowser() {
        mMediator.setVisibilityManuallyControlledForTesting(true);

        // Manually controlled overlays (e.g. the toolbar swipe's toolbars) are still drawn.
        mMediator.setManualVisibility(true);
        assertTrue("View should be visible.", mModel.get(TopToolbarOverlayProperties.VISIBLE));

        mMediator.setManualVisibility(false);
        assertFalse("View should be invisible.", mModel.get(TopToolbarOverlayProperties.VISIBLE));

        mMediator.setVisibilityManuallyControlledForTesting(false);
        assertFalse(
                "View should be hidden once no longer manually controlled.",
                mModel.get(TopToolbarOverlayProperties.VISIBLE));
    }

    @Test
    public void testOffsetTagAndConstraintChanges() {
        BrowserControlsOffsetTagsInfo originalOffsetTag = new BrowserControlsOffsetTagsInfo();
        int offset = -10;
        doReturn(offset).when(mBrowserControlsVisibilityManager).getContentOffset();

        mMediator.updateOffsetTag(originalOffsetTag);

        BrowserControlsOffsetTagsInfo newOffsetTag = new BrowserControlsOffsetTagsInfo();
        doReturn(ControlsPosition.TOP)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mBrowserControlsObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, newOffsetTag, 0, false);
        assertEquals(
                "Original offset tag should not changed by onOffsetTagsInfoChanged.",
                originalOffsetTag.getTopControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        doReturn(ControlsPosition.BOTTOM)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mBrowserControlsObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, newOffsetTag, 0, false);
        assertEquals(
                "Offset tag should be changed by onOffsetTagsInfoChanged for bottom controls.",
                newOffsetTag.getBottomControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));
    }

    @Test
    public void testDestroy() {
        assertTrue(mBottomToolbarControlsOffsetSupplier.hasObservers());
        assertTrue(mSuppressToolbarSceneLayerSupplier.hasObservers());
        verify(mLayoutStateProvider, never()).removeObserver(mLayoutObserverCaptor.getValue());
        verify(mBrowserControlsVisibilityManager, never())
                .removeObserver(mBrowserControlsObserverCaptor.getValue());
        assertTrue(mCaptureResourceIdSupplier.hasObservers());

        mMediator.destroy();

        verify(mToolbarThemeColorProvider).removeThemeColorObserver(mMediator);
        assertFalse(mTabSupplier.hasObservers());
        assertFalse(mBottomToolbarControlsOffsetSupplier.hasObservers());
        assertFalse(mSuppressToolbarSceneLayerSupplier.hasObservers());
        verify(mLayoutStateProvider).removeObserver(mLayoutObserverCaptor.getValue());
        verify(mBrowserControlsVisibilityManager)
                .removeObserver(mBrowserControlsObserverCaptor.getValue());
        assertFalse(mCaptureResourceIdSupplier.hasObservers());

        mModel.set(TopToolbarOverlayProperties.PROGRESS_BAR_INFO, null);
        mProgressBar.setAlpha(1.0f);
        assertNull(mModel.get(TopToolbarOverlayProperties.PROGRESS_BAR_INFO));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER)
    @DisableFeatures(ChromeFeatureList.APB144_PATCH6)
    public void testDestroy_cancelsProgressBarAnimation() {
        DrawingInfo drawingInfo = new DrawingInfo();
        drawingInfo.visible = true;
        mModel.set(TopToolbarOverlayProperties.PROGRESS_BAR_INFO, drawingInfo);

        mTabObserverCaptor.getValue().onLoadProgressChanged(mTab, 0.25f);
        assertTrue(mMediator.getProgressBarAnimationForTesting().isStarted());

        mMediator.destroy();
        assertFalse(mMediator.getProgressBarAnimationForTesting().isStarted());

        mProgressBar.setAlpha(1.0f);
        mProgressBar.start();
        mProgressBar.setProgress(0.5f);
        assertFalse(mMediator.getProgressBarAnimationForTesting().isStarted());
    }

    @Test
    public void testCaptureResourceId() {
        long captureResourceId = 1234;
        mCaptureResourceIdSupplier.set(captureResourceId);
        assertEquals(
                captureResourceId, mModel.get(TopToolbarOverlayProperties.CAPTURE_RESOURCE_ID));
    }

    @Test
    public void testContentOffset() {
        int offset = -10;
        int height = 150;
        doReturn(offset).when(mBrowserControlsVisibilityManager).getContentOffset();
        doReturn(height).when(mBrowserControlsVisibilityManager).getTopControlsHeight();
        doReturn(ControlsPosition.TOP)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mBrowserControlsObserverCaptor.getValue().onControlsPositionChanged(ControlsPosition.TOP);

        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        assertEquals(
                TopToolbarOverlayMediator.INVALID_CONTENT_OFFSET,
                mModel.get(TopToolbarOverlayProperties.LEGACY_CONTENT_OFFSET),
                MathUtils.EPSILON);
    }

    @Test
    public void testContentOffset_manuallyControlled() {
        mMediator.setVisibilityManuallyControlledForTesting(true);

        int height = 150;
        doReturn(height).when(mBrowserControlsVisibilityManager).getTopControlsHeight();
        doReturn(ControlsPosition.TOP)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mBrowserControlsObserverCaptor.getValue().onControlsPositionChanged(ControlsPosition.TOP);

        // When requestNewFrame is false, applyContentOffsetToModel receives getTopControlsHeight().
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(
                        0, 0, false, 0, 0, false, /* requestNewFrame= */ false, false);
        assertEquals(
                (float) height,
                mModel.get(TopToolbarOverlayProperties.LEGACY_CONTENT_OFFSET),
                MathUtils.EPSILON);

        // When requestNewFrame is true, applyContentOffsetToModel receives getContentOffset().
        int contentOffset = 200;
        doReturn(contentOffset).when(mBrowserControlsVisibilityManager).getContentOffset();
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(
                        0, 0, false, 0, 0, false, /* requestNewFrame= */ true, false);
        assertEquals(
                (float) contentOffset,
                mModel.get(TopToolbarOverlayProperties.LEGACY_CONTENT_OFFSET),
                MathUtils.EPSILON);
    }

    @Test
    public void testContentOffset_ControlsAtBottom() {
        float height = 700.0f;
        mMediator.setViewportHeight(height);
        mBottomToolbarControlsOffsetSupplier.set(0);
        doReturn(0).when(mBrowserControlsVisibilityManager).getTopControlsHairlineHeight();
        doReturn(ControlsPosition.BOTTOM)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();

        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        assertEquals(
                700.0f,
                mModel.get(TopToolbarOverlayProperties.LEGACY_CONTENT_OFFSET),
                MathUtils.EPSILON);
    }

    @Test
    public void testContentOffset_ControlsAtBottom_compensatesForHairlineAboveToolbar() {
        // The bottom-anchored capture has the hairline above the toolbar, but ToolbarLayer
        // assumes it is below. The content offset must therefore be shifted up by the hairline
        // height so the composited toolbar lines up with the Android view.
        float height = 700.0f;
        int hairlineHeight = 3;
        int bottomControlsOffset = -126;
        mMediator.setViewportHeight(height);
        doReturn(hairlineHeight)
                .when(mBrowserControlsVisibilityManager)
                .getTopControlsHairlineHeight();
        doReturn(ControlsPosition.BOTTOM)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();

        mBottomToolbarControlsOffsetSupplier.set(bottomControlsOffset);
        assertEquals(
                height + bottomControlsOffset - hairlineHeight,
                mModel.get(TopToolbarOverlayProperties.LEGACY_CONTENT_OFFSET),
                MathUtils.EPSILON);
    }

    @Test
    public void testOffsetTagDuringHeightAnimation() {
        BrowserControlsOffsetTagsInfo originalOffsetTag = new BrowserControlsOffsetTagsInfo();
        mMediator.updateOffsetTag(originalOffsetTag);

        // Set position to BOTTOM.
        doReturn(ControlsPosition.BOTTOM)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsPositionChanged(ControlsPosition.BOTTOM);

        // Verify initial state is set to bottom tag.
        assertEquals(
                originalOffsetTag.getBottomControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        // Trigger bottom controls height animation started.
        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationStarted();

        // Verify the tag in mModel is cleared (null) during animation.
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        // Trigger tag/constraint change during animation.
        BrowserControlsOffsetTagsInfo newOffsetTag = new BrowserControlsOffsetTagsInfo();
        mBrowserControlsObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, newOffsetTag, 0, false);

        // Verify the model tag remains null during animation (it is not prematurely overwritten).
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        // Trigger bottom controls height animation ended.
        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationEnded();

        // Verify the tag in mModel is restored to the latest tag (newOffsetTag) after animation.
        assertEquals(
                newOffsetTag.getBottomControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));
    }

    @Test
    public void testOffsetTag_animatedSwapToTop_attachesTopTagDuringBottomAnimation() {
        BrowserControlsOffsetTagsInfo offsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        doReturn(ControlsPosition.BOTTOM)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mMediator.updateOffsetTag(offsetTagsInfo);
        assertEquals(
                offsetTagsInfo.getBottomControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        // BrowserControlsManager starts the bottom height animation before it updates the
        // position.
        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationStarted();
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        doReturn(ControlsPosition.TOP)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mBrowserControlsObserverCaptor.getValue().onControlsPositionChanged(ControlsPosition.TOP);

        // The top tag must be attached before the first frame at the new position, while the
        // bottom height animation is still running.
        assertEquals(
                offsetTagsInfo.getTopControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationEnded();
        assertEquals(
                offsetTagsInfo.getTopControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));
    }

    @Test
    public void testOffsetTag_animatedSwapToBottom_clearsTopTagDuringBottomAnimation() {
        BrowserControlsOffsetTagsInfo offsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        doReturn(ControlsPosition.TOP)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mMediator.updateOffsetTag(offsetTagsInfo);

        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationStarted();
        assertEquals(
                offsetTagsInfo.getTopControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        doReturn(ControlsPosition.BOTTOM)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsPositionChanged(ControlsPosition.BOTTOM);

        // The stale top tag must not stay attached to the bottom-anchored toolbar.
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationEnded();
        assertEquals(
                offsetTagsInfo.getBottomControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));
    }

    @Test
    public void testOffsetTag_animatedSwapToBottom_visibilityForced_noTag() {
        // With forced visibility the renderer provides no offset tags (TTOM doesn't query
        // isVisibilityForced() directly).
        BrowserControlsOffsetTagsInfo offsetTagsInfo =
                new BrowserControlsOffsetTagsInfo(null, null, null);
        doReturn(ControlsPosition.TOP)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mMediator.updateOffsetTag(offsetTagsInfo);
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationStarted();
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        doReturn(ControlsPosition.BOTTOM)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsPositionChanged(ControlsPosition.BOTTOM);
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationEnded();
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));
    }

    @Test
    public void testOffsetTag_bottomAnimationWhileTop_appliesNewTagImmediately() {
        BrowserControlsOffsetTagsInfo offsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        doReturn(ControlsPosition.TOP)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mMediator.updateOffsetTag(offsetTagsInfo);

        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationStarted();

        BrowserControlsOffsetTagsInfo newOffsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        mMediator.updateOffsetTag(newOffsetTagsInfo);
        assertEquals(
                newOffsetTagsInfo.getTopControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));
    }

    @Test
    public void testOffsetTag_bottomAnimationWhileTop_clearsTagImmediately() {
        BrowserControlsOffsetTagsInfo offsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        doReturn(ControlsPosition.TOP)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mMediator.updateOffsetTag(offsetTagsInfo);

        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationStarted();
        assertEquals(
                offsetTagsInfo.getTopControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        // TopControlsStacker clears the tag via prepForHeightAdjustmentAnimation() before a top
        // controls height animation, which may overlap with the bottom controls height animation.
        mMediator.updateOffsetTag(null);
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));
    }

    @Test
    public void testThemeColorChanged() {
        // Clear testing overrides to allow mock invocation
        TopToolbarOverlayMediator.setToolbarBackgroundColorForTesting(null);
        TopToolbarOverlayMediator.setUrlBarColorForTesting(null);

        int color = Color.GREEN;
        when(mToolbarThemeColorProvider.getToolbarBackgroundColor(mTab)).thenReturn(color);

        mMediator.onThemeColorChanged(color, false);

        assertEquals(color, mModel.get(TopToolbarOverlayProperties.TOOLBAR_BACKGROUND_COLOR));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER)
    public void testProgressUpdate_refreshesOnLayoutAndCaptureUpdates() {
        int[] callbackCount = new int[1];
        int[] modelUpdateCount = new int[1];
        TopToolbarOverlayMediator mediator =
                createMediatorForProgressBarTest(callbackCount, modelUpdateCount);
        BrowserControlsStateProvider.Observer browserControlsObserver =
                mBrowserControlsObserverCaptor.getValue();
        TabObserver tabObserver = mTabObserverCaptor.getValue();

        int countAfterInit = callbackCount[0];
        int modelCountAfterInit = modelUpdateCount[0];

        browserControlsObserver.onTopControlsHeightChanged(
                /* topControlsHeight= */ 320, /* topControlsMinHeight= */ 173);
        assertEquals(countAfterInit + 1, callbackCount[0]);
        assertEquals(modelCountAfterInit + 1, modelUpdateCount[0]);

        mediator.setYOffset(173.0f);
        assertEquals(countAfterInit + 2, callbackCount[0]);
        assertEquals(modelCountAfterInit + 2, modelUpdateCount[0]);

        // Unchanged Y_OFFSET does not re-trigger progress update.
        mediator.setYOffset(173.0f);
        assertEquals(countAfterInit + 2, callbackCount[0]);
        assertEquals(modelCountAfterInit + 2, modelUpdateCount[0]);

        tabObserver.onContentChanged(mTab);
        assertEquals(countAfterInit + 3, callbackCount[0]);
        assertEquals(modelCountAfterInit + 3, modelUpdateCount[0]);

        mCaptureResourceIdSupplier.set(42L);
        assertEquals(countAfterInit + 4, callbackCount[0]);
        assertEquals(modelCountAfterInit + 4, modelUpdateCount[0]);

        browserControlsObserver.onControlsPositionChanged(ControlsPosition.BOTTOM);
        assertEquals(countAfterInit + 5, callbackCount[0]);
        assertEquals(modelCountAfterInit + 5, modelUpdateCount[0]);

        mediator.destroy();
    }

    private TopToolbarOverlayMediator createMediatorForProgressBarTest(
            int[] callbackCount, int[] modelUpdateCount) {
        mMediator.destroy();
        mModel.addObserver(
                (source, key) -> {
                    if (key == TopToolbarOverlayProperties.PROGRESS_BAR_INFO) {
                        modelUpdateCount[0]++;
                    }
                });
        TopToolbarOverlayMediator mediator =
                new TopToolbarOverlayMediator(
                        mModel,
                        mContext,
                        mLayoutStateProvider,
                        (info) -> {
                            callbackCount[0]++;
                            info.progressBarBackgroundColor = Color.TRANSPARENT;
                        },
                        mTabSupplier,
                        mBrowserControlsVisibilityManager,
                        mToolbarThemeColorProvider,
                        mBottomToolbarControlsOffsetSupplier,
                        mSuppressToolbarSceneLayerSupplier,
                        LayoutType.BROWSING,
                        /* manualVisibilityControl= */ false,
                        mCaptureResourceIdSupplier,
                        mProgressBar);
        verify(mBrowserControlsVisibilityManager, atLeastOnce())
                .addObserver(mBrowserControlsObserverCaptor.capture());
        verify(mTab, atLeastOnce()).addObserver(mTabObserverCaptor.capture());
        return mediator;
    }

    @Test
    public void testOffsetTag_topHeightAnimation_clearsAndRestoresTopTag() {
        BrowserControlsOffsetTagsInfo offsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        doReturn(ControlsPosition.BOTTOM)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mMediator.updateOffsetTag(offsetTagsInfo);

        // Simulate animated BOTTOM -> TOP switch where both top and bottom height animations start
        // and TopControlsStacker clears the offset tag during the top height animation.
        doReturn(ControlsPosition.TOP)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mBrowserControlsObserverCaptor.getValue().onTopControlsHeightAnimationStarted();
        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationStarted();
        mMediator.updateOffsetTag(null);
        mBrowserControlsObserverCaptor.getValue().onControlsPositionChanged(ControlsPosition.TOP);
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        // Observer order 1: TopControlsStacker restores the tag before this mediator sees
        // onTopControlsHeightAnimationEnded(). Tag stays suppressed until the animation ends.
        mMediator.updateOffsetTag(offsetTagsInfo);
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        mBrowserControlsObserverCaptor.getValue().onTopControlsHeightAnimationEnded();
        assertEquals(
                offsetTagsInfo.getTopControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        // Observer order 2: onTopControlsHeightAnimationEnded() runs before TopControlsStacker
        // re-supplies the tag. Tag stays null until TopControlsStacker supplies it.
        mBrowserControlsObserverCaptor.getValue().onTopControlsHeightAnimationStarted();
        mMediator.updateOffsetTag(null);
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        mBrowserControlsObserverCaptor.getValue().onTopControlsHeightAnimationEnded();
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        mMediator.updateOffsetTag(offsetTagsInfo);
        assertEquals(
                offsetTagsInfo.getTopControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));
    }

    @Test
    public void testOffsetTag_atTop_doesNotBypassTopControlsStacker() {
        BrowserControlsOffsetTagsInfo offsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        doReturn(ControlsPosition.TOP)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mBrowserControlsObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, offsetTagsInfo, 0, false);

        // TopControlsStacker intentionally clears the tag at TOP (e.g. scrolling disabled).
        mMediator.updateOffsetTag(null);
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        // Ending a bottom or top height animation or receiving a TOP position callback must not
        // fall back to mLatestOffsetTagsInfo and re-attach the top tag.
        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationStarted();
        mBrowserControlsObserverCaptor.getValue().onBottomControlsHeightAnimationEnded();
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        mBrowserControlsObserverCaptor.getValue().onTopControlsHeightAnimationStarted();
        mBrowserControlsObserverCaptor.getValue().onTopControlsHeightAnimationEnded();
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        mBrowserControlsObserverCaptor.getValue().onControlsPositionChanged(ControlsPosition.TOP);
        assertNull(mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));

        // Switching to BOTTOM falls back to mLatestOffsetTagsInfo since this mediator owns tag
        // application at BOTTOM.
        doReturn(ControlsPosition.BOTTOM)
                .when(mBrowserControlsVisibilityManager)
                .getControlsPosition();
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsPositionChanged(ControlsPosition.BOTTOM);
        assertEquals(
                offsetTagsInfo.getBottomControlsOffsetTag(),
                mModel.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));
    }
}
