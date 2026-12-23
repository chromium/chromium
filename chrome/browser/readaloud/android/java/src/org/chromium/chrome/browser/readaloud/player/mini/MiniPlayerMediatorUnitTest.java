// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.readaloud.player.mini;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.verify;

import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker.LayerType;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.readaloud.player.VisibilityState;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link MiniPlayerMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class MiniPlayerMediatorUnitTest {
    private static final int HEIGHT_PX = 187;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    private PropertyModel mModel;
    private MiniPlayerMediator mMediator;
    private final View mView = new View(ContextUtils.getApplicationContext());

    @Mock private BottomControlsStacker mBottomControlsStacker;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private MiniPlayerCoordinator mCoordinator;

    @Captor
    private ArgumentCaptor<BrowserControlsStateProvider.Observer> mBrowserControlsObserverCaptor;

    @Before
    public void setUp() {
        doReturn(0).when(mBrowserControlsStateProvider).getBottomControlsHeight();
        doReturn(mBrowserControlsStateProvider).when(mBottomControlsStacker).getBrowserControls();
        mMediator = new MiniPlayerMediator(mBottomControlsStacker);
        mMediator.setCoordinator(mCoordinator);
        verify(mBrowserControlsStateProvider).addObserver(mBrowserControlsObserverCaptor.capture());
        mModel = mMediator.getModel();
    }

    @Test
    public void testInitialModelState() {
        assertEquals(VisibilityState.GONE, mModel.get(Properties.VISIBILITY));
        assertEquals(View.GONE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));
        assertFalse(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));
        assertEquals(mMediator, mModel.get(Properties.MEDIATOR));
    }

    @Test
    public void testDestroy() {
        mMediator.destroy();
        verify(mBrowserControlsStateProvider)
                .removeObserver(eq(mBrowserControlsObserverCaptor.getValue()));
    }

    @Test
    public void testShowAlreadyVisible() {
        mModel.set(Properties.VISIBILITY, VisibilityState.VISIBLE);
        mMediator.show(/* animate= */ false);
        // VISIBILITY should be unchanged.
        assertEquals(VisibilityState.VISIBLE, mModel.get(Properties.VISIBILITY));
    }

    @Test
    public void testShowImmediately() {
        mMediator.show(/* animate= */ false);

        // Layout visibility, CC layer visibility, and overall VisibilityState should be set.
        assertFalse(mModel.get(Properties.ANIMATE_VISIBILITY_CHANGES));
        assertTrue(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));
        assertEquals(VisibilityState.SHOWING, mMediator.getVisibility());
        assertEquals(View.VISIBLE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));

        // Simulate the layout reporting its height.
        mMediator.onHeightKnown(HEIGHT_PX);
        // Bottom controls resize should be triggered.
        verify(mBottomControlsStacker).requestLayerUpdate(eq(false));
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();
        assertEquals(HEIGHT_PX, mModel.get(Properties.HEIGHT));

        // Simulate the bottom controls being resized instantly.
        onControlsOffsetChanged(0, HEIGHT_PX, /* layerYOffset= */ 0);

        // Layout should become opaque.
        assertTrue(mModel.get(Properties.CONTENTS_OPAQUE));

        // Simulate the layout calling back after setting opacity.
        mMediator.onFullOpacityReached(null);
        // Transition is complete.
        assertEquals(VisibilityState.VISIBLE, mMediator.getVisibility());
    }

    @Test
    public void testShowAnimated() {
        mMediator.show(/* animate= */ true);

        // Layout visibility, CC layer visibility, and overall VisibilityState should be set.
        assertTrue(mModel.get(Properties.ANIMATE_VISIBILITY_CHANGES));
        assertTrue(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));
        assertEquals(VisibilityState.SHOWING, mMediator.getVisibility());
        assertEquals(View.VISIBLE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));

        // Simulate the layout reporting its height.
        mMediator.onHeightKnown(HEIGHT_PX);
        // Bottom controls resize should be triggered.
        verify(mBottomControlsStacker).requestLayerUpdate(eq(true));
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();
        assertEquals(HEIGHT_PX, mModel.get(Properties.HEIGHT));

        // Simulate the bottom controls being resized over a few externally driven
        // animation steps.
        // yOffset: HEIGHT -> 0, as layer moving upwards.
        onControlsOffsetChanged(-HEIGHT_PX, 0, /* layerYOffset= */ HEIGHT_PX);
        onControlsOffsetChanged(
                -2 * HEIGHT_PX / 3, HEIGHT_PX / 3, /* layerYOffset= */ 2 * HEIGHT_PX / 3);
        onControlsOffsetChanged(
                -HEIGHT_PX / 3, 2 * HEIGHT_PX / 3, /* layerYOffset= */ HEIGHT_PX / 3);

        // Make sure the next step doesn't start until resizing finishes.
        assertFalse(mModel.get(Properties.CONTENTS_OPAQUE));

        // Browser controls reach their final height.
        onControlsOffsetChanged(0, HEIGHT_PX, /* layerYOffset= */ 0);

        // Layout should become opaque.
        assertTrue(mModel.get(Properties.CONTENTS_OPAQUE));

        // Simulate the layout calling back after fading in.
        mMediator.onFullOpacityReached(null);
        // Transition is complete.
        assertEquals(VisibilityState.VISIBLE, mMediator.getVisibility());
    }

    @Test
    public void testBackgroundColorWithBottomToolbarPresent() {
        mMediator.onBackgroundColorUpdated(0xAABBCCDD);
        doReturn(true).when(mBottomControlsStacker).isLayerVisible(LayerType.BOTTOM_TOOLBAR);
        verify(mBottomControlsStacker, never()).notifyBackgroundColor(anyInt());
        mMediator.show(/* animate= */ true);

        // Simulate the layout reporting its height.
        mMediator.onHeightKnown(HEIGHT_PX);
    }

    @Test
    public void testShowAlreadyShowing() {
        mMediator.show(/* animate= */ true);
        assertEquals(VisibilityState.SHOWING, mMediator.getVisibility());
        assertTrue(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));

        // Showing again should have no effect on the ongoing transition. Reset
        // COMPOSITED_VIEW_VISIBLE so we can make sure show() doesn't change it.
        mModel.set(Properties.COMPOSITED_VIEW_VISIBLE, false);
        mMediator.show(/* animate= */ true);
        assertEquals(VisibilityState.SHOWING, mMediator.getVisibility());
        assertFalse(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));
    }

    @Test
    public void testShowWithDelayedRunnable_GrowBottomControlsDoesntAnimate() {
        mMediator.show(/* animate= */ true);

        // Layout visibility, CC layer visibility, and overall VisibilityState should be set.
        assertTrue(mModel.get(Properties.ANIMATE_VISIBILITY_CHANGES));
        assertTrue(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));
        assertEquals(VisibilityState.SHOWING, mMediator.getVisibility());
        assertEquals(View.VISIBLE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));

        // Simulate the layout reporting its height.
        mMediator.onHeightKnown(HEIGHT_PX);
        // Bottom controls resize should be triggered.
        verify(mBottomControlsStacker).requestLayerUpdate(eq(true));
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsHeight();
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();
        assertEquals(HEIGHT_PX, mModel.get(Properties.HEIGHT));

        // Simulate the bottom controls being resized without an animation
        onBottomControlsHeightChanged(HEIGHT_PX, HEIGHT_PX);
        // onControlsOffsetChanged didn't run, kick in the delayed runnable that
        // will fade in the view;
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        // Layout should become opaque.
        assertTrue(mModel.get(Properties.CONTENTS_OPAQUE));

        // Simulate the layout calling back after fading in.
        mMediator.onFullOpacityReached(null);
        // Transition is complete.
        assertEquals(VisibilityState.VISIBLE, mMediator.getVisibility());
    }

    @Test
    public void testShowWithDelayedRunnable_GrowBottomControlsAnimates() {
        mMediator.onBackgroundColorUpdated(0xAABBCCDD);
        mMediator.show(/* animate= */ true);

        // Layout visibility, CC layer visibility, and overall VisibilityState should be set.
        assertTrue(mModel.get(Properties.ANIMATE_VISIBILITY_CHANGES));
        assertTrue(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));
        assertEquals(VisibilityState.SHOWING, mMediator.getVisibility());
        assertEquals(View.VISIBLE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));

        // Simulate the layout reporting its height.
        mMediator.onHeightKnown(HEIGHT_PX);
        // Bottom controls resize should be triggered.
        verify(mBottomControlsStacker).requestLayerUpdate(eq(true));
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsHeight();
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();

        assertEquals(HEIGHT_PX, mModel.get(Properties.HEIGHT));

        // Simulate the bottom controls being resized with an animation
        onBottomControlsHeightChanged(HEIGHT_PX, HEIGHT_PX);
        onControlsOffsetChanged(-HEIGHT_PX, 0, HEIGHT_PX);
        onControlsOffsetChanged(0, HEIGHT_PX, HEIGHT_PX);
        assertTrue(mModel.get(Properties.CONTENTS_OPAQUE));

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        // The delayed runnable should do nothing, contents should stay opaque
        assertTrue(mModel.get(Properties.CONTENTS_OPAQUE));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testDismissDoesTriggerDelayedRunnable() {
        // Show once.
        mMediator.show(/* animate= */ true);
        mMediator.onHeightKnown(HEIGHT_PX);
        onControlsOffsetChanged(0, HEIGHT_PX, /* layerYOffset= */ 0);
        mMediator.onFullOpacityReached(null);
        assertEquals(VisibilityState.VISIBLE, mMediator.getVisibility());

        reset(mBrowserControlsStateProvider);
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsHeight();
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();

        // Dismiss.
        mMediator.dismiss(/* animate= */ false);
        assertFalse(mModel.get(Properties.ANIMATE_VISIBILITY_CHANGES));
        assertEquals(VisibilityState.HIDING, mMediator.getVisibility());
        // Start by fading out.
        assertFalse(mModel.get(Properties.CONTENTS_OPAQUE));

        Mockito.clearInvocations(mBottomControlsStacker);

        // Simulate the layout calling back after setting its opacity.
        mMediator.onZeroOpacityReached();

        // Layout should be GONE and bottom controls resizing should be triggered.
        assertEquals(View.GONE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));
        verify(mBottomControlsStacker).requestLayerUpdate(eq(false));
        doReturn(0).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();

        onBottomControlsHeightChanged(0, 0);

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertTrue(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));
        assertEquals(VisibilityState.HIDING, mMediator.getVisibility());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testDismissImmediately() {
        // Show once.
        mMediator.show(/* animate= */ true);
        mMediator.onHeightKnown(HEIGHT_PX);
        onControlsOffsetChanged(0, HEIGHT_PX, /* layerYOffset= */ 0);
        mMediator.onFullOpacityReached(null);
        assertEquals(VisibilityState.VISIBLE, mMediator.getVisibility());

        reset(mBrowserControlsStateProvider);
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsHeight();
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();

        // Dismiss.
        mMediator.dismiss(/* animate= */ false);
        assertFalse(mModel.get(Properties.ANIMATE_VISIBILITY_CHANGES));
        assertEquals(VisibilityState.HIDING, mMediator.getVisibility());
        // Start by fading out.
        assertFalse(mModel.get(Properties.CONTENTS_OPAQUE));

        Mockito.clearInvocations(mBottomControlsStacker);

        // Simulate the layout calling back after setting its opacity.
        mMediator.onZeroOpacityReached();

        // Layout should be GONE and bottom controls resizing should be triggered.
        assertEquals(View.GONE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));
        verify(mBottomControlsStacker).requestLayerUpdate(eq(false));
        doReturn(0).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();

        // Simulate the bottom controls being resized instantly.
        onControlsOffsetChanged(0, 0, /* layerYOffset= */ 0);

        // Transition is complete.
        assertFalse(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));
        assertEquals(VisibilityState.GONE, mMediator.getVisibility());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testDismissAnimated() {
        // Show once.
        mMediator.show(/* animate= */ true);
        mMediator.onHeightKnown(HEIGHT_PX);
        onControlsOffsetChanged(0, HEIGHT_PX, /* layerYOffset= */ 0);
        mMediator.onFullOpacityReached(null);
        assertEquals(VisibilityState.VISIBLE, mMediator.getVisibility());

        reset(mBrowserControlsStateProvider);
        reset(mBottomControlsStacker);
        doReturn(mBrowserControlsStateProvider).when(mBottomControlsStacker).getBrowserControls();
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsHeight();
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();

        // Dismiss.
        mMediator.dismiss(/* animate= */ true);
        assertTrue(mModel.get(Properties.ANIMATE_VISIBILITY_CHANGES));
        assertEquals(VisibilityState.HIDING, mMediator.getVisibility());
        // Start by fading out.
        assertFalse(mModel.get(Properties.CONTENTS_OPAQUE));

        // Simulate the layout calling back after fading out.
        mMediator.onZeroOpacityReached();

        // Layout should be GONE and bottom controls resizing should be triggered.
        assertEquals(View.GONE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));
        verify(mBottomControlsStacker).requestLayerUpdate(eq(true));
        doReturn(0).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();

        // Simulate the bottom controls being resized over a few externally driven
        // animation steps.
        onControlsOffsetChanged(0, HEIGHT_PX, /* layerYOffset= */ 0);
        onControlsOffsetChanged(
                -HEIGHT_PX / 3, 2 * HEIGHT_PX / 3, /* layerYOffset= */ HEIGHT_PX / 3);
        onControlsOffsetChanged(
                -2 * HEIGHT_PX / 3, HEIGHT_PX / 3, /* layerYOffset= */ 2 * HEIGHT_PX / 3);

        // Make sure the next step doesn't start until resizing finishes.
        assertTrue(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));

        // Browser controls reach their final height.
        onControlsOffsetChanged(-HEIGHT_PX, 0, /* layerYOffset= */ HEIGHT_PX);

        // Transition is complete.
        assertFalse(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));
        assertEquals(VisibilityState.GONE, mMediator.getVisibility());
    }

    @Test
    public void testDismissAlreadyHiding() {
        // Show once.
        mMediator.show(/* animate= */ true);
        mMediator.onHeightKnown(HEIGHT_PX);
        onControlsOffsetChanged(0, HEIGHT_PX, /* layerYOffset= */ 0);
        mMediator.onFullOpacityReached(null);
        assertEquals(VisibilityState.VISIBLE, mMediator.getVisibility());

        reset(mBrowserControlsStateProvider);
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsHeight();
        doReturn(HEIGHT_PX).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();

        // Dismiss.
        mMediator.dismiss(/* animate= */ true);
        assertEquals(VisibilityState.HIDING, mMediator.getVisibility());
        assertFalse(mModel.get(Properties.CONTENTS_OPAQUE));
        mMediator.onZeroOpacityReached();

        // Dismissing again should have no effect. Reset CONTENTS_OPAQUE to make sure dismiss()
        // doesn't change it.
        mModel.set(Properties.CONTENTS_OPAQUE, true);
        mMediator.dismiss(/* animate= */ true);
        assertTrue(mModel.get(Properties.CONTENTS_OPAQUE));
    }

    @Test
    public void testShowWithOtherBottomControls() {
        final int otherBottomControlsHeight = 134;
        doReturn(otherBottomControlsHeight)
                .when(mBrowserControlsStateProvider)
                .getBottomControlsHeight();

        mMediator.show(/* animate= */ true);
        mMediator.onHeightKnown(HEIGHT_PX);
        assertEquals(View.VISIBLE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));

        // Bottom controls resize should take previous height into account.
        verify(mBottomControlsStacker).requestLayerUpdate(eq(true));

        // Simulate the animated resize.
        onControlsOffsetChanged(-HEIGHT_PX, 0, /* layerYOffset= */ 0);
        onControlsOffsetChanged(
                -2 * HEIGHT_PX / 3, HEIGHT_PX / 3, /* layerYOffset= */ 2 * HEIGHT_PX / 3);
        onControlsOffsetChanged(
                -HEIGHT_PX / 3, 2 * HEIGHT_PX / 3, /* layerYOffset= */ HEIGHT_PX / 3);
        onControlsOffsetChanged(0, HEIGHT_PX, /* layerYOffset= */ 0);
        assertTrue(mModel.get(Properties.CONTENTS_OPAQUE));
    }

    @Test
    public void testShowWithYOffset() {
        final int otherBottomControlsMinHeight = 50;
        doReturn(otherBottomControlsMinHeight)
                .when(mBrowserControlsStateProvider)
                .getBottomControlsHeight();
        doReturn(otherBottomControlsMinHeight)
                .when(mBrowserControlsStateProvider)
                .getBottomControlsMinHeight();
        mMediator.setYOffset(-otherBottomControlsMinHeight);

        mMediator.show(/* animate= */ true);
        mMediator.onHeightKnown(HEIGHT_PX);
        assertEquals(View.VISIBLE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));

        // Bottom controls resize should take previous height into account.
        int totalHeight = otherBottomControlsMinHeight + HEIGHT_PX;
        verify(mBottomControlsStacker).requestLayerUpdate(eq(true));

        // Simulate the animated resize.
        onControlsOffsetChanged(
                -HEIGHT_PX,
                otherBottomControlsMinHeight,
                /* layerYOffset= */ otherBottomControlsMinHeight);
        onControlsOffsetChanged(
                -HEIGHT_PX / 3,
                totalHeight - HEIGHT_PX / 3,
                /* layerYOffset= */ otherBottomControlsMinHeight - HEIGHT_PX / 3);
        onControlsOffsetChanged(0, totalHeight, /* layerYOffset= */ 0);
        assertTrue(mModel.get(Properties.CONTENTS_OPAQUE));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testDismissWithYOffset() {
        final int otherBottomControlsMinHeight = 50;
        final int totalHeight = otherBottomControlsMinHeight + HEIGHT_PX;
        doReturn(otherBottomControlsMinHeight)
                .when(mBrowserControlsStateProvider)
                .getBottomControlsHeight();
        doReturn(otherBottomControlsMinHeight)
                .when(mBrowserControlsStateProvider)
                .getBottomControlsMinHeight();
        mMediator.setYOffset(-otherBottomControlsMinHeight);

        // Show once.
        mMediator.show(/* animate= */ true);
        mMediator.onHeightKnown(HEIGHT_PX);
        onControlsOffsetChanged(0, totalHeight, /* layerYOffset= */ -otherBottomControlsMinHeight);
        mMediator.onFullOpacityReached(null);
        assertEquals(VisibilityState.VISIBLE, mMediator.getVisibility());

        reset(mBrowserControlsStateProvider);
        reset(mBottomControlsStacker);
        doReturn(mBrowserControlsStateProvider).when(mBottomControlsStacker).getBrowserControls();
        doReturn(totalHeight).when(mBrowserControlsStateProvider).getBottomControlsHeight();
        doReturn(totalHeight).when(mBrowserControlsStateProvider).getBottomControlsMinHeight();

        // Dismiss.
        mMediator.dismiss(/* animate= */ true);
        assertTrue(mModel.get(Properties.ANIMATE_VISIBILITY_CHANGES));
        assertEquals(VisibilityState.HIDING, mMediator.getVisibility());
        // Start by fading out.
        assertFalse(mModel.get(Properties.CONTENTS_OPAQUE));

        // Simulate the layout calling back after fading out.
        mMediator.onZeroOpacityReached();

        // Layout should be GONE and bottom controls resizing should be triggered.
        assertEquals(View.GONE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));
        verify(mBottomControlsStacker).requestLayerUpdate(eq(true));
        doReturn(otherBottomControlsMinHeight)
                .when(mBrowserControlsStateProvider)
                .getBottomControlsMinHeight();

        // Simulate the bottom controls being resized over a few externally driven
        // animation steps.
        onControlsOffsetChanged(0, totalHeight, /* layerYOffset= */ -otherBottomControlsMinHeight);
        onControlsOffsetChanged(
                totalHeight - HEIGHT_PX / 3,
                totalHeight - HEIGHT_PX / 3,
                /* layerYOffset= */ -otherBottomControlsMinHeight + HEIGHT_PX / 3);
        onControlsOffsetChanged(
                totalHeight - 2 * HEIGHT_PX / 3,
                totalHeight - 2 * HEIGHT_PX / 3,
                /* layerYOffset= */ -otherBottomControlsMinHeight + 2 * HEIGHT_PX / 3);

        // Make sure the next step doesn't start until resizing finishes.
        assertTrue(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));

        // Browser controls reach their final height.
        onControlsOffsetChanged(
                otherBottomControlsMinHeight,
                otherBottomControlsMinHeight,
                /* layerYOffset= */ HEIGHT_PX);

        // Transition is complete.
        assertFalse(mModel.get(Properties.COMPOSITED_VIEW_VISIBLE));
        assertEquals(VisibilityState.GONE, mMediator.getVisibility());
    }

    @Test
    public void testNotifyShown() {
        // Show once to store height.
        mMediator.show(/* animate= */ true);
        mMediator.onHeightKnown(HEIGHT_PX);
        onControlsOffsetChanged(0, HEIGHT_PX, /* layerYOffset= */ 0);
        mMediator.onFullOpacityReached(mView);
        verify(mCoordinator).onShown(mView);
    }

    // TODO hide during show, show during hide

    @Test
    public void testOnBackgroundColorUpdated() {
        mMediator.onBackgroundColorUpdated(0xAABBCCDD);
        assertEquals(0xAABBCCDD, mModel.get(Properties.BACKGROUND_COLOR_ARGB));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testShowWhileSlidingOut_controlsInBrowser_growsBottomControls() {
        // Show once.
        mMediator.show(/* animate= */ true);
        mMediator.onHeightKnown(HEIGHT_PX);
        onControlsOffsetChanged(0, HEIGHT_PX, /* layerYOffset= */ 0);
        mMediator.onFullOpacityReached(null);
        assertEquals(VisibilityState.VISIBLE, mMediator.getVisibility());

        // Dismiss. With CIB, the view stays visible while it slides out with the bottom controls.
        mMediator.dismiss(/* animate= */ true);
        mMediator.onZeroOpacityReached();
        assertEquals(VisibilityState.HIDING, mMediator.getVisibility());
        assertEquals(View.VISIBLE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));
        Mockito.clearInvocations(mBottomControlsStacker);

        // Show again before it's gone. The view isn't laid out again, so the bottom controls grow
        // right away with the known height.
        mMediator.show(/* animate= */ true);
        assertEquals(VisibilityState.SHOWING, mMediator.getVisibility());
        assertEquals(View.VISIBLE, mModel.get(Properties.ANDROID_VIEW_VISIBILITY));
        verify(mBottomControlsStacker).requestLayerUpdate(eq(true));
    }

    private void onControlsOffsetChanged(
            int bottomOffset, int bottomControlsMinHeightOffset, int layerYOffset) {
        doReturn(bottomOffset).when(mBrowserControlsStateProvider).getBottomControlOffset();
        doReturn(bottomControlsMinHeightOffset)
                .when(mBrowserControlsStateProvider)
                .getBottomControlsMinHeightOffset();

        mMediator.onBrowserControlsOffsetUpdate(layerYOffset);
    }

    private void onBottomControlsHeightChanged(
            int bottomControlContainerHeight, int bottomControlMinHeight) {
        mBrowserControlsObserverCaptor
                .getValue()
                .onBottomControlsHeightChanged(
                        bottomControlContainerHeight, bottomControlMinHeight);
    }

    @Test
    public void testGetBackgroundColor() {
        mMediator.onBackgroundColorUpdated(0xAABBCCDD);
        assertEquals(Integer.valueOf(0xAABBCCDD), mMediator.getBackgroundColor());
    }
}
