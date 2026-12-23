// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bottomsheet;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.graphics.Color;
import android.graphics.Rect;
import android.util.DisplayMetrics;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;

import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsAnimationCompat;
import androidx.core.view.WindowInsetsCompat;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.MathUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.GlowSpec;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.HeightMode;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;

/** Unit tests for {@link BottomSheetMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BottomSheetMediatorUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    private final View mContentView = new View(ContextUtils.getApplicationContext());
    private final View mToolbarView = new View(ContextUtils.getApplicationContext());

    private @Mock BottomSheetObserver mObserver;
    private @Mock BottomSheetContent mContent;
    private @Mock BottomSheetSwipeDetector mSwipeDetector;

    private PropertyModel mModel;
    private BottomSheetMediator mMediator;
    private TestSheetContainerDelegate mContainerDelegate;
    private DisplayMetrics mDisplayMetrics;

    @Before
    public void setUp() {
        mModel = new PropertyModel.Builder(BottomSheetProperties.ALL_KEYS).build();
        mDisplayMetrics = ContextUtils.getApplicationContext().getResources().getDisplayMetrics();
        mMediator =
                new BottomSheetMediator(
                        mModel, ContextUtils.getApplicationContext().getResources());
        mContainerDelegate = new TestSheetContainerDelegate();
        mMediator.setSheetContainerDelegate(mContainerDelegate);
        mMediator.setSheetContainerDimensions(500, 1000);
        mMediator.addObserver(mObserver);
        when(mContent.getSheetType()).thenReturn(new BottomSheetType.Builder().build());
    }

    @Test
    public void testPropertyModel() {
        assertEquals(mModel, mMediator.getModelForTesting());
        assertEquals(mMediator, mModel.get(BottomSheetProperties.TOUCH_HANDLER));
    }

    @Test
    public void testObserverRegistration() {
        assertTrue(mMediator.hasObserver(mObserver));

        mMediator.removeObserver(mObserver);
        assertFalse(mMediator.hasObserver(mObserver));
    }

    @Test
    public void testInitialStateAndQueries() {
        assertEquals(SheetState.HIDDEN, mMediator.getSheetState());
        assertEquals(SheetState.NONE, mMediator.getTargetSheetState());
        assertEquals(SheetState.NONE, mMediator.getScrollingStartState());
        assertFalse(mMediator.isSheetOpen());
        assertNull(mMediator.getCurrentSheetContent());
    }

    @Test
    public void testTargetSheetState() {
        mMediator.setTargetSheetState(SheetState.FULL);
        assertEquals(SheetState.FULL, mMediator.getTargetSheetState());

        mMediator.setTargetSheetState(SheetState.NONE);
        assertEquals(SheetState.NONE, mMediator.getTargetSheetState());
    }

    @Test
    public void testSetInternalCurrentState() {
        mMediator.setInternalCurrentState(SheetState.HALF);
        assertEquals(SheetState.HALF, mMediator.getSheetState());
        assertEquals(SheetState.HALF, mModel.get(BottomSheetProperties.CURRENT_SHEET_STATE));
        assertTrue(mModel.get(BottomSheetProperties.SHEET_FOCUSABLE));
        assertFalse(mMediator.isSheetOpen());
        assertTrue(mModel.get(BottomSheetProperties.CONTAINER_TOUCH_ENABLED));

        mMediator.setInternalCurrentState(SheetState.SCROLLING);
        assertEquals(SheetState.SCROLLING, mMediator.getSheetState());
        assertEquals(SheetState.SCROLLING, mModel.get(BottomSheetProperties.CURRENT_SHEET_STATE));
        assertFalse(mModel.get(BottomSheetProperties.CONTAINER_TOUCH_ENABLED));

        mMediator.setInternalCurrentState(SheetState.PEEK);
        assertEquals(SheetState.PEEK, mMediator.getSheetState());
        assertEquals(SheetState.PEEK, mModel.get(BottomSheetProperties.CURRENT_SHEET_STATE));
        assertTrue(mModel.get(BottomSheetProperties.CONTAINER_TOUCH_ENABLED));

        mMediator.setInternalCurrentState(SheetState.FULL);
        assertEquals(SheetState.FULL, mMediator.getSheetState());
        assertEquals(SheetState.FULL, mModel.get(BottomSheetProperties.CURRENT_SHEET_STATE));
        assertTrue(mModel.get(BottomSheetProperties.SHEET_FOCUSABLE));
        assertTrue(mModel.get(BottomSheetProperties.CONTAINER_TOUCH_ENABLED));

        mMediator.setInternalCurrentState(SheetState.HIDDEN);
        assertEquals(SheetState.HIDDEN, mMediator.getSheetState());
        assertEquals(SheetState.HIDDEN, mModel.get(BottomSheetProperties.CURRENT_SHEET_STATE));
        assertTrue(mModel.get(BottomSheetProperties.CONTAINER_TOUCH_ENABLED));
    }

    @Test
    public void testSetSheetStateForTesting() {
        mMediator.setSheetStateForTesting(SheetState.SCROLLING);
        assertEquals(SheetState.SCROLLING, mMediator.getSheetState());
        verify(mObserver, never()).onSheetStateChanged(anyInt(), anyInt());
    }

    @Test
    public void testSetSheetContent_NonNull() {
        GlowSpec glowSpec = new GlowSpec(0xFF112233, GlowSpec.ShadowSize.LONG);
        when(mContent.getContentView()).thenReturn(mContentView);
        when(mContent.getToolbarView()).thenReturn(mToolbarView);
        when(mContent.getSheetBackgroundGlowSpecOverride()).thenReturn(glowSpec);

        mMediator.setSheetContent(mContent);
        assertEquals(mContent, mMediator.getCurrentSheetContent());
        assertEquals(mContentView, mModel.get(BottomSheetProperties.CONTENT_VIEW));
        assertEquals(mToolbarView, mModel.get(BottomSheetProperties.TOOLBAR_VIEW));
        assertEquals(glowSpec, mModel.get(BottomSheetProperties.GLOW_SPEC));
        verify(mObserver, never()).onSheetContentChanged(mContent);

        mMediator.notifySheetContentChanged(mContent);
        verify(mObserver).onSheetContentChanged(mContent);
    }

    @Test
    public void testSetSheetContent_Null() {
        mMediator.setSheetContent(mContent);
        mMediator.setSheetContent(null);
        assertNull(mMediator.getCurrentSheetContent());
        assertNull(mModel.get(BottomSheetProperties.CONTENT_VIEW));
        assertNull(mModel.get(BottomSheetProperties.TOOLBAR_VIEW));
        assertEquals(0, mModel.get(BottomSheetProperties.GLOW_SPEC).color);
        verify(mObserver, never()).onSheetContentChanged(null);

        mMediator.notifySheetContentChanged(null);
        verify(mObserver).onSheetContentChanged(null);
    }

    @Test
    public void testSetSheetContent_GlowSpecFallback() {
        when(mContent.getContentView()).thenReturn(mContentView);
        when(mContent.getToolbarView()).thenReturn(mToolbarView);
        when(mContent.getSheetBackgroundGlowSpecOverride()).thenReturn(null);

        mMediator.setSheetContent(mContent);
        assertEquals(0, mModel.get(BottomSheetProperties.GLOW_SPEC).color);
    }

    @Test
    public void testCloseButton_PopupNonModal() {
        when(mContent.hasCustomScrimLifecycle()).thenReturn(true);
        when(mContent.getSheetType())
                .thenReturn(new BottomSheetType.Builder().setModal(false).build());
        mMediator.updateCloseButton(/* isPopup= */ true, mContent);

        assertTrue(mModel.get(BottomSheetProperties.CLOSE_BUTTON_VISIBILITY));
    }

    @Test
    public void testCloseButton_PopupModal() {
        when(mContent.hasCustomScrimLifecycle()).thenReturn(false);
        when(mContent.getSheetType())
                .thenReturn(new BottomSheetType.Builder().setModal(true).build());
        mMediator.updateCloseButton(/* isPopup= */ true, mContent);

        assertFalse(mModel.get(BottomSheetProperties.CLOSE_BUTTON_VISIBILITY));
    }

    @Test
    public void testCloseButton_NonPopup() {
        when(mContent.hasCustomScrimLifecycle()).thenReturn(true);
        when(mContent.getSheetType())
                .thenReturn(new BottomSheetType.Builder().setModal(false).build());
        mMediator.updateCloseButton(/* isPopup= */ false, mContent);

        assertFalse(mModel.get(BottomSheetProperties.CLOSE_BUTTON_VISIBILITY));
    }

    @Test
    public void testCloseButton_NullContent() {
        mMediator.updateCloseButton(/* isPopup= */ true, null);

        assertFalse(mModel.get(BottomSheetProperties.CLOSE_BUTTON_VISIBILITY));
    }

    @Test
    public void testOnSheetOpened() {
        assertTrue(mMediator.onSheetOpened(StateChangeReason.SWIPE));
        assertTrue(mMediator.isSheetOpen());
        verify(mObserver).onSheetOpened(StateChangeReason.SWIPE);

        assertFalse(mMediator.onSheetOpened(StateChangeReason.SWIPE));
        verify(mObserver).onSheetOpened(StateChangeReason.SWIPE);
    }

    @Test
    public void testOnSheetClosed() {
        assertFalse(mMediator.onSheetClosed(StateChangeReason.NAVIGATION));
        verify(mObserver, never()).onSheetClosed(anyInt());

        assertTrue(mMediator.onSheetOpened(StateChangeReason.SWIPE));
        assertTrue(mMediator.isSheetOpen());
        assertTrue(mMediator.onSheetClosed(StateChangeReason.NAVIGATION));
        assertFalse(mMediator.isSheetOpen());
        verify(mObserver).onSheetClosed(StateChangeReason.NAVIGATION);

        assertFalse(mMediator.onSheetClosed(StateChangeReason.NAVIGATION));
        verify(mObserver).onSheetClosed(StateChangeReason.NAVIGATION);
    }

    @Test
    public void testNotifySheetStateChanged() {
        mMediator.notifySheetStateChanged(SheetState.FULL, StateChangeReason.SWIPE);
        verify(mObserver).onSheetStateChanged(SheetState.FULL, StateChangeReason.SWIPE);
    }

    @Test
    public void testNotifySheetOffsetChanged() {
        mMediator.notifySheetOffsetChanged(0.75f, 300f);
        verify(mObserver).onSheetOffsetChanged(0.75f, 300f);
    }

    @Test
    public void testNotifySheetContentChanged() {
        mMediator.notifySheetContentChanged(mContent);
        verify(mObserver).onSheetContentChanged(mContent);
    }

    @Test
    public void testNotifyContainerSizeChanged() {
        mMediator.setSheetContainerDimensions(1080, 1920);
        mMediator.notifyContainerSizeChanged();
        verify(mObserver).onContainerSizeChanged(1080, 1920);
    }

    @Test
    public void testNotifyContainerBottomMarginChanged() {
        mMediator.notifyContainerBottomMarginChanged(120);
        verify(mObserver).onContainerBottomMarginChanged(120);
    }

    @Test
    public void testNotifySheetBackgroundColorOverrideChanged() {
        mMediator.notifySheetBackgroundColorOverrideChanged();
        verify(mObserver).onSheetBackgroundColorOverrideChanged();
    }

    @Test
    public void testNotifyInsetAnimations() {
        mMediator.notifyBeforeInsetAnimationStart();
        verify(mObserver).beforeInsetAnimationStart();

        mMediator.notifyInsetAnimationEnd();
        verify(mObserver).onInsetAnimationEnd();
    }

    @Test
    public void testDestroy() {
        mMediator.setSheetContent(mContent);
        assertEquals(mContent, mMediator.getCurrentSheetContent());

        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 24);
        mMediator.setKeyboardInsetSupplier(() -> 10);

        mMediator.destroy();
        assertFalse(mMediator.hasObserver(mObserver));
        assertEquals(mContent, mMediator.getCurrentSheetContent());
        assertEquals(0, mMediator.getEdgeToEdgeBottomInset());

        // Verify keyboard inset supplier was reset to () -> 0 rather than masked by max(0, 0 - 10).
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 40);
        assertEquals(
                ViewUtils.dpToPx(
                        ContextUtils.getApplicationContext().getResources().getDisplayMetrics(),
                        40),
                mMediator.getEdgeToEdgeBottomInset());

        mMediator.onSheetOpened(StateChangeReason.SWIPE);
        verify(mObserver, never()).onSheetOpened(anyInt());
    }

    @Test
    public void testGetTargetSheetState_Expanding() {
        float peek = 60f;
        float full = 1000f;

        when(mContent.getPeekHeight()).thenReturn(HeightMode.DEFAULT);
        when(mContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mContent.swipeToDismissEnabled()).thenReturn(true);
        mMediator.setSheetContent(mContent);
        mMediator.setScrollingStartState(SheetState.PEEK);

        // Sheet height at 300 (between peek 60 and half 500) crosses the threshold ((500-60)*0.4 =
        // 176 -> 60+176 = 236).
        int target =
                mMediator.getTargetSheetState(
                        /* sheetHeight= */ 300f, /* yVelocity= */ 0f, peek, full);
        assertEquals(SheetState.HALF, target);

        // Sheet height at 200 has not crossed threshold -> returns prevState PEEK.
        target =
                mMediator.getTargetSheetState(
                        /* sheetHeight= */ 200f, /* yVelocity= */ 0f, peek, full);
        assertEquals(SheetState.PEEK, target);

        // Half state disabled: moves from PEEK to FULL if threshold crossed.
        when(mContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DISABLED);
        target =
                mMediator.getTargetSheetState(
                        /* sheetHeight= */ 600f, /* yVelocity= */ 0f, peek, full);
        assertEquals(SheetState.FULL, target);
    }

    @Test
    public void testGetTargetSheetState_Collapsing() {
        float peek = 60f;
        float full = 1000f;

        when(mContent.getPeekHeight()).thenReturn(HeightMode.DEFAULT);
        when(mContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mContent.swipeToDismissEnabled()).thenReturn(true);
        mMediator.setSheetContent(mContent);
        mMediator.setScrollingStartState(SheetState.HALF);

        // Moving downward from HALF to PEEK (distance 440, threshold 176 -> height < 500 - 176 =
        // 324).
        int target =
                mMediator.getTargetSheetState(
                        /* sheetHeight= */ 200f, /* yVelocity= */ -100f, peek, full);
        assertEquals(SheetState.PEEK, target);

        // Sheet height at 400 has not crossed threshold -> returns prevState HALF.
        target =
                mMediator.getTargetSheetState(
                        /* sheetHeight= */ 400f, /* yVelocity= */ -100f, peek, full);
        assertEquals(SheetState.HALF, target);

        // Sheet height below minOffset -> minSwipableState (HIDDEN if swipeToDismissEnabled).
        target =
                mMediator.getTargetSheetState(
                        /* sheetHeight= */ 0f, /* yVelocity= */ -100f, peek, full);
        assertEquals(SheetState.HIDDEN, target);

        // Sheet height at or above full height -> FULL.
        target =
                mMediator.getTargetSheetState(
                        /* sheetHeight= */ 1000f, /* yVelocity= */ 0f, peek, full);
        assertEquals(SheetState.FULL, target);
    }

    @Test
    public void testHasCrossedThresholdToNextState() {
        float peek = 60f;
        float half = 500f;
        float full = 1000f;

        // Same state returns false.
        assertFalse(
                mMediator.hasCrossedThresholdToNextState(
                        SheetState.PEEK, SheetState.PEEK, 60f, false, peek, half, full));

        // Moving from NONE or SCROLLING always returns true.
        assertTrue(
                mMediator.hasCrossedThresholdToNextState(
                        SheetState.NONE, SheetState.HALF, 200f, false, peek, half, full));
        assertTrue(
                mMediator.hasCrossedThresholdToNextState(
                        SheetState.SCROLLING, SheetState.HALF, 200f, false, peek, half, full));

        // PEEK (60) to HALF (500), distance 440, threshold 40% = 176 -> threshold offset 236.
        assertFalse(
                mMediator.hasCrossedThresholdToNextState(
                        SheetState.PEEK, SheetState.HALF, 200f, false, peek, half, full));
        assertTrue(
                mMediator.hasCrossedThresholdToNextState(
                        SheetState.PEEK, SheetState.HALF, 300f, false, peek, half, full));

        // HALF (500) to PEEK (60), distance -440, threshold 40% = 176 -> threshold offset 324.
        assertFalse(
                mMediator.hasCrossedThresholdToNextState(
                        SheetState.HALF, SheetState.PEEK, 400f, true, peek, half, full));
        assertTrue(
                mMediator.hasCrossedThresholdToNextState(
                        SheetState.HALF, SheetState.PEEK, 200f, true, peek, half, full));
    }

    @Test
    public void testGetThresholdToNextState() {
        // Target state HALF always uses 3-state threshold.
        assertEquals(
                BottomSheetMediator.THRESHOLD_TO_NEXT_STATE_3,
                mMediator.getThresholdToNextState(SheetState.PEEK, SheetState.HALF, false),
                0.001f);

        // Crossing HALF when skipHalfState is true uses 2-state threshold.
        assertEquals(
                BottomSheetMediator.THRESHOLD_TO_NEXT_STATE_2,
                mMediator.getThresholdToNextState(SheetState.FULL, SheetState.PEEK, true),
                0.001f);

        // Crossing HALF when skipHalfState is false uses 3-state threshold.
        when(mContent.skipHalfStateOnScrollingDown()).thenReturn(false);
        mMediator.setSheetContent(mContent);
        assertEquals(
                BottomSheetMediator.THRESHOLD_TO_NEXT_STATE_3,
                mMediator.getThresholdToNextState(SheetState.FULL, SheetState.PEEK, true),
                0.001f);
    }

    @Test
    public void testGetSettleDuration() {
        assertEquals(
                BottomSheetMediator.ANIMATION_DURATION_EXPAND_MS,
                mMediator.getSettleDuration(SheetState.FULL));
        assertEquals(
                BottomSheetMediator.ANIMATION_DURATION_SHRINK_MS,
                mMediator.getSettleDuration(SheetState.HALF));
        assertEquals(
                BottomSheetMediator.ANIMATION_DURATION_SHRINK_MS,
                mMediator.getSettleDuration(SheetState.PEEK));
        assertEquals(
                BottomSheetMediator.ANIMATION_DURATION_SHRINK_MS,
                mMediator.getSettleDuration(SheetState.HIDDEN));
    }

    @Test
    public void testScrollingStartState() {
        assertEquals(SheetState.NONE, mMediator.getScrollingStartState());

        mMediator.setScrollingStartState(SheetState.PEEK);
        assertEquals(SheetState.PEEK, mMediator.getScrollingStartState());

        // Transitioning to a non-scrolling state resets mScrollingStartState to SheetState.NONE.
        mMediator.setInternalCurrentState(SheetState.HALF);
        assertEquals(SheetState.NONE, mMediator.getScrollingStartState());

        // Transitioning to SheetState.SCROLLING preserves the previous state (HALF) as
        // mScrollingStartState.
        mMediator.setInternalCurrentState(SheetState.SCROLLING);
        assertEquals(SheetState.HALF, mMediator.getScrollingStartState());

        // Transitioning to another non-scrolling state resets mScrollingStartState to
        // SheetState.NONE.
        mMediator.setInternalCurrentState(SheetState.FULL);
        assertEquals(SheetState.NONE, mMediator.getScrollingStartState());

        // setSheetStateForTesting updates current state without overwriting mScrollingStartState.
        mMediator.setScrollingStartState(SheetState.HALF);
        mMediator.setSheetStateForTesting(SheetState.SCROLLING);
        assertEquals(SheetState.SCROLLING, mMediator.getSheetState());
        assertEquals(SheetState.HALF, mMediator.getScrollingStartState());
    }

    @Test
    public void testShouldSkipHalfStateOnScrollingDown() {
        // When content is null, skip half state returns true.
        assertTrue(mMediator.shouldSkipHalfStateOnScrollingDown());

        // When content specifies skipHalfStateOnScrollingDown is false.
        when(mContent.skipHalfStateOnScrollingDown()).thenReturn(false);
        mMediator.setSheetContent(mContent);
        assertFalse(mMediator.shouldSkipHalfStateOnScrollingDown());

        // When content specifies skipHalfStateOnScrollingDown is true.
        when(mContent.skipHalfStateOnScrollingDown()).thenReturn(true);
        assertTrue(mMediator.shouldSkipHalfStateOnScrollingDown());
    }

    @Test
    public void testTouchHandlerInterceptionAndTouchEvents() {
        MotionEvent downInside = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 100, 100, 0);
        MotionEvent downOutside = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 100, -10, 0);

        // Outside usable area ignores DOWN.
        assertFalse(mMediator.onInterceptTouchEvent(downOutside));
        assertFalse(mMediator.onTouchEvent(downOutside));

        // Touch disabled acts as black hole.
        mMediator.setTouchEnabled(false);
        assertTrue(mMediator.onInterceptTouchEvent(downInside));
        assertTrue(mMediator.onTouchEvent(downInside));

        mMediator.setTouchEnabled(true);
        mMediator.setIsHidingSupplier(() -> true);
        assertFalse(mMediator.onInterceptTouchEvent(downInside));
    }

    @Test
    public void testIsTouchEventInUsableArea() {
        assertTrue(mMediator.isTouchEventInUsableArea(/* y= */ 50f));
        assertFalse(mMediator.isTouchEventInUsableArea(/* y= */ 0f));
        assertFalse(mMediator.isTouchEventInUsableArea(/* y= */ -10f));
    }

    @Test
    public void testCalculateContentContainerHeight() {
        mMediator.getVisibleViewportRectForTesting().set(0, 0, 1080, 1920);
        when(mContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        mMediator.setSheetContent(mContent);

        // When currentOffset < halfHeight (500f, derived from 0.5 * 1000px container height in
        // setUp()), clamp to halfHeight.
        assertEquals(
                500,
                mMediator.calculateContentContainerHeight(
                        /* fullHeightPx= */ 1000f,
                        /* currentOffsetPx= */ 300f,
                        /* handlebarHeight= */ 0));

        // When currentOffset is between halfHeight and fullHeight, use currentOffset.
        assertEquals(
                800,
                mMediator.calculateContentContainerHeight(
                        /* fullHeightPx= */ 1000f,
                        /* currentOffsetPx= */ 800f,
                        /* handlebarHeight= */ 0));

        // When currentOffset exceeds fullHeight, clamp to fullHeight.
        assertEquals(
                1000,
                mMediator.calculateContentContainerHeight(
                        /* fullHeightPx= */ 1000f,
                        /* currentOffsetPx= */ 1200f,
                        /* handlebarHeight= */ 0));

        // When currentOffset exceeds viewport height, clamp to viewport height.
        assertEquals(
                1920,
                mMediator.calculateContentContainerHeight(
                        /* fullHeightPx= */ 2500f,
                        /* currentOffsetPx= */ 2500f,
                        /* handlebarHeight= */ 0));

        // Handlebar height is subtracted from the resulting height and clamped to >= 0.
        assertEquals(
                786,
                mMediator.calculateContentContainerHeight(
                        /* fullHeightPx= */ 1000f,
                        /* currentOffsetPx= */ 800f,
                        /* handlebarHeight= */ 14));
        assertEquals(
                0,
                mMediator.calculateContentContainerHeight(
                        /* fullHeightPx= */ 1000f,
                        /* currentOffsetPx= */ 800f,
                        /* handlebarHeight= */ 900));
    }

    @Test
    public void testSetContainerHeight() {
        mMediator.setContainerHeight(750);
        assertEquals(750, mMediator.getContainerHeight());
        assertEquals(750, mModel.get(BottomSheetProperties.CONTAINER_HEIGHT));
    }

    @Test
    public void testSetSheetLayoutMode() {
        mMediator.setSheetLayoutMode(BottomSheetView.SheetLayoutMode.DESKTOP_POPUP);
        assertEquals(
                BottomSheetView.SheetLayoutMode.DESKTOP_POPUP,
                mModel.get(BottomSheetProperties.SHEET_LAYOUT_MODE));
        assertFalse(mContainerDelegate.mClipToPadding);
        assertTrue(mContainerDelegate.mAncestorsUnclipped);

        mMediator.setSheetLayoutMode(BottomSheetView.SheetLayoutMode.DESKTOP_FALLBACK);
        assertEquals(
                BottomSheetView.SheetLayoutMode.DESKTOP_FALLBACK,
                mModel.get(BottomSheetProperties.SHEET_LAYOUT_MODE));
        assertTrue(mContainerDelegate.mClipToPadding);
        assertFalse(mContainerDelegate.mAncestorsUnclipped);

        mMediator.setSheetLayoutMode(BottomSheetView.SheetLayoutMode.STANDARD);
        assertEquals(
                BottomSheetView.SheetLayoutMode.STANDARD,
                mModel.get(BottomSheetProperties.SHEET_LAYOUT_MODE));
        assertTrue(mContainerDelegate.mClipToPadding);
        assertFalse(mContainerDelegate.mAncestorsUnclipped);

        mMediator.setSheetLayoutMode(BottomSheetView.SheetLayoutMode.DESKTOP_POPUP);
        assertFalse(mContainerDelegate.mClipToPadding);
        assertTrue(mContainerDelegate.mAncestorsUnclipped);

        mMediator.destroy();
        assertEquals(
                BottomSheetView.SheetLayoutMode.DESKTOP_POPUP,
                mModel.get(BottomSheetProperties.SHEET_LAYOUT_MODE));
        assertTrue(mContainerDelegate.mClipToPadding);
        assertFalse(mContainerDelegate.mAncestorsUnclipped);
    }

    @Test
    public void testSetSheetWidth() {
        mMediator.setSheetWidth(600);
        assertEquals(600, mModel.get(BottomSheetProperties.SHEET_WIDTH_PX));
    }

    @Test
    public void testSwipeToDismissEnabled() {
        when(mContent.swipeToDismissEnabled()).thenReturn(true);
        mMediator.setSheetContent(mContent);
        assertTrue(mMediator.swipeToDismissEnabled());

        when(mContent.swipeToDismissEnabled()).thenReturn(false);
        assertFalse(mMediator.swipeToDismissEnabled());
    }

    @Test
    public void testIsPeekStateEnabled() {
        assertFalse(mMediator.isPeekStateEnabled());

        when(mContent.getPeekHeight()).thenReturn(HeightMode.DISABLED);
        mMediator.setSheetContent(mContent);
        assertFalse(mMediator.isPeekStateEnabled());

        when(mContent.getPeekHeight()).thenReturn(HeightMode.DEFAULT);
        assertTrue(mMediator.isPeekStateEnabled());
    }

    @Test
    public void testIsHalfStateEnabled() {
        assertFalse(mMediator.isHalfStateEnabled());

        when(mContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        mMediator.setSheetContent(mContent);

        assertTrue(mMediator.isHalfStateEnabled());
        BottomSheetMediator.setSmallScreenForTesting(true);
        assertFalse(mMediator.isHalfStateEnabled());
        BottomSheetMediator.setSmallScreenForTesting(false);

        when(mContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DISABLED);
        assertFalse(mMediator.isHalfStateEnabled());
    }

    @Test
    public void testIsFullHeightWrapContent() {
        assertFalse(mMediator.isFullHeightWrapContent());

        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.WRAP_CONTENT);
        mMediator.setSheetContent(mContent);
        assertTrue(mMediator.isFullHeightWrapContent());

        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        assertFalse(mMediator.isFullHeightWrapContent());
    }

    @Test
    public void testIsFullHeightResizeContent() {
        assertFalse(mMediator.isFullHeightResizeContent());

        when(mContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        mMediator.setSheetContent(mContent);
        assertTrue(mMediator.isFullHeightResizeContent());

        BottomSheetMediator.setSmallScreenForTesting(true);
        assertFalse(mMediator.isFullHeightResizeContent());
        BottomSheetMediator.setSmallScreenForTesting(false);

        when(mContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DISABLED);
        assertFalse(mMediator.isFullHeightResizeContent());
    }

    @Test
    public void testGetMinSwipableSheetState() {
        when(mContent.swipeToDismissEnabled()).thenReturn(true);
        when(mContent.getPeekHeight()).thenReturn(HeightMode.DEFAULT);
        mMediator.setSheetContent(mContent);
        assertEquals(SheetState.HIDDEN, mMediator.getMinSwipableSheetState());

        when(mContent.swipeToDismissEnabled()).thenReturn(false);
        assertEquals(SheetState.PEEK, mMediator.getMinSwipableSheetState());

        when(mContent.getPeekHeight()).thenReturn(HeightMode.DISABLED);
        assertEquals(SheetState.HIDDEN, mMediator.getMinSwipableSheetState());
    }

    @Test
    public void testGetOpeningState() {
        assertEquals(SheetState.HIDDEN, mMediator.getOpeningState());

        when(mContent.getPeekHeight()).thenReturn(HeightMode.DEFAULT);
        when(mContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        mMediator.setSheetContent(mContent);
        assertEquals(SheetState.PEEK, mMediator.getOpeningState());

        when(mContent.getPeekHeight()).thenReturn(HeightMode.DISABLED);
        assertEquals(SheetState.HALF, mMediator.getOpeningState());
        BottomSheetMediator.setSmallScreenForTesting(true);
        assertEquals(SheetState.FULL, mMediator.getOpeningState());
        BottomSheetMediator.setSmallScreenForTesting(false);
    }

    @Test
    public void testRatiosAndHeights() {
        assertEquals(0f, mMediator.getHiddenRatio(), 0.001f);
        mMediator.setSheetContainerDimensions(500, 400);
        assertEquals(0.25f, mMediator.getPeekRatio(/* peekHeight= */ 100), 0.001f);
        mMediator.setSheetContainerDimensions(500, 0);
        assertEquals(0f, mMediator.getPeekRatio(/* peekHeight= */ 100), 0.001f);
        mMediator.setSheetContainerDimensions(500, 1000);

        when(mContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        mMediator.setSheetContent(mContent);

        assertEquals(0.75f, mMediator.getHalfRatio(), 0.001f);
        BottomSheetMediator.setSmallScreenForTesting(true);
        assertEquals(0f, mMediator.getHalfRatio(), 0.001f);
        BottomSheetMediator.setSmallScreenForTesting(false);

        when(mContent.getHalfHeightRatio()).thenReturn(0.6f);
        when(mContent.getFullHeightRatio()).thenReturn(0.85f);
        mMediator.setSheetContent(mContent);
        assertEquals(0.6f, mMediator.getHalfRatio(), 0.001f);
    }

    @Test
    public void testGetPeekHeight() {
        when(mContent.getPeekHeight()).thenReturn(HeightMode.DEFAULT);
        when(mContent.showHandlebar()).thenReturn(false);
        mMediator.setSheetContent(mContent);

        assertEquals(
                60, mMediator.getPeekHeight(/* toolbarHeight= */ 60, /* handlebarHeight= */ 16));

        // With handlebar
        when(mContent.showHandlebar()).thenReturn(true);
        assertEquals(
                76, mMediator.getPeekHeight(/* toolbarHeight= */ 60, /* handlebarHeight= */ 16));

        // Custom peek height
        when(mContent.getPeekHeight()).thenReturn(200);
        assertEquals(
                216, mMediator.getPeekHeight(/* toolbarHeight= */ 60, /* handlebarHeight= */ 16));

        // Custom peek height capped to max sheet height
        mMediator.setSheetContainerDimensions(500, 150);
        assertEquals(
                150, mMediator.getPeekHeight(/* toolbarHeight= */ 60, /* handlebarHeight= */ 16));
    }

    @Test
    public void testIsSmallScreen() {
        // At 1000px container height, (1 - 0.75) * 1000 = 250 >= min_full_half_distance -> false.
        assertFalse(mMediator.isSmallScreen());

        // At 200px container height, (1 - 0.75) * 200 = 50 < min_full_half_distance -> true.
        mMediator.setSheetContainerDimensions(500, 200);
        assertTrue(mMediator.isSmallScreen());

        // Custom half ratio 0.25 at 200px -> (1 - 0.25) * 200 = 150 >= 140 -> false.
        when(mContent.getHalfHeightRatio()).thenReturn(0.25f);
        mMediator.setSheetContent(mContent);
        assertFalse(mMediator.isSmallScreen());
    }

    @Test
    public void testGetMaxSheetHeight() {
        mMediator.setSheetContainerDimensions(500, 1000);
        assertEquals(1000, mMediator.getMaxSheetHeight());

        mMediator.setIsLargeFormFactor(true);
        when(mContent.supportsLargeFormFactor()).thenReturn(true);
        mMediator.setSheetContent(mContent);
        int desktopBottomMargin =
                ContextUtils.getApplicationContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);
        assertEquals(1000 - desktopBottomMargin, mMediator.getMaxSheetHeight());
    }

    @Test
    public void testGetMaxSheetWidthAndHorizontalLayout() {
        // Default narrow container (500px <= threshold 680dp) uses full width.
        mMediator.setSheetContainerDimensions(500, 1000);
        assertEquals(500, mMediator.getMaxSheetWidth());
        assertTrue(mMediator.isFullWidth());
        mMediator.sizeAndPositionSheetInParent();
        assertEquals(500, mModel.get(BottomSheetProperties.SHEET_WIDTH_PX));
        assertEquals(0f, mModel.get(BottomSheetProperties.SHEET_TRANSLATION_X), 0.0f);

        // Wide container (> 680dp) uses narrow width when not LFF and not alwaysFullWidth.
        int narrowWidth =
                ContextUtils.getApplicationContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_narrow_width);
        mMediator.setSheetContainerDimensions(1000, 1000);
        assertEquals(narrowWidth, mMediator.getMaxSheetWidth());
        assertFalse(mMediator.isFullWidth());
        mMediator.sizeAndPositionSheetInParent();
        assertEquals(narrowWidth, mModel.get(BottomSheetProperties.SHEET_WIDTH_PX));
        assertEquals(
                (1000 - narrowWidth) / 2f,
                mModel.get(BottomSheetProperties.SHEET_TRANSLATION_X),
                MathUtils.EPSILON);

        // RTL inverts horizontal translation offset.
        try {
            LocalizationUtils.setRtlForTesting(true);
            mMediator.sizeAndPositionSheetInParent();
            assertEquals(
                    -200f,
                    mModel.get(BottomSheetProperties.SHEET_TRANSLATION_X),
                    MathUtils.EPSILON);
        } finally {
            LocalizationUtils.setRtlForTesting(false);
        }

        // alwaysFullWidth overrides narrow width.
        mMediator.setAlwaysFullWidth(true);
        assertEquals(1000, mMediator.getMaxSheetWidth());
        assertTrue(mMediator.isFullWidth());
        mMediator.setAlwaysFullWidth(false);

        // Large form factor popup UI clamps to lffWidth and edgeGap.
        mMediator.setIsLargeFormFactor(true);
        when(mContent.supportsLargeFormFactor()).thenReturn(true);
        mMediator.setSheetContent(mContent);
        int lffWidth =
                ContextUtils.getApplicationContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_large_form_factor_width);
        assertEquals(lffWidth, mMediator.getMaxSheetWidth());

        // Constrained container width clamps LFF width with dedicated edge gap (400 - 2 * 16).
        mMediator.setSheetContainerDimensions(400, 1000);
        assertEquals(368, mMediator.getMaxSheetWidth());
    }

    @Test
    public void testKeyboardStateCaching() {
        mMediator.setInternalCurrentState(SheetState.HALF);
        mMediator.maybeCacheStateForImeAnimation(
                /* typeMask= */ WindowInsetsCompat.Type.ime(), /* isKeyboardShowing= */ false);
        assertEquals(SheetState.HALF, mMediator.getStateBeforeKeyboardShownForTesting());
        assertTrue(mMediator.hasKeyboardTokenForTesting());

        mMediator.resetCachedKeyboardState();
        assertEquals(SheetState.NONE, mMediator.getStateBeforeKeyboardShownForTesting());
        assertFalse(mMediator.hasKeyboardTokenForTesting());
    }

    @Test
    public void testMaybeRevertStateOnLayoutChange() {
        when(mContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        mMediator.setSheetContent(mContent);
        mMediator.setInternalCurrentState(SheetState.HALF);
        mMediator.maybeCacheStateForImeAnimation(
                /* typeMask= */ WindowInsetsCompat.Type.ime(), /* isKeyboardShowing= */ false);

        // When screen height changes, cached state is reset
        assertEquals(
                SheetState.NONE,
                mMediator.maybeRevertStateOnLayoutChange(
                        /* currentDecorHeight= */ 1000,
                        /* previousScreenHeight= */ 900,
                        /* isKeyboardShowing= */ false));
        assertFalse(mMediator.hasKeyboardTokenForTesting());

        // Cache state again
        mMediator.maybeCacheStateForImeAnimation(
                /* typeMask= */ WindowInsetsCompat.Type.ime(), /* isKeyboardShowing= */ false);

        // Keyboard still showing -> no restore
        assertEquals(
                SheetState.NONE,
                mMediator.maybeRevertStateOnLayoutChange(
                        /* currentDecorHeight= */ 1000,
                        /* previousScreenHeight= */ 1000,
                        /* isKeyboardShowing= */ true));
        assertTrue(mMediator.hasKeyboardTokenForTesting());

        // Keyboard dismissed and resize content -> restores cached state
        assertEquals(
                SheetState.HALF,
                mMediator.maybeRevertStateOnLayoutChange(
                        /* currentDecorHeight= */ 1000,
                        /* previousScreenHeight= */ 1000,
                        /* isKeyboardShowing= */ false));
        assertFalse(mMediator.hasKeyboardTokenForTesting());
    }

    @Test
    public void testKeyboardStateCaching_ScrollingWithTargetState() {
        when(mContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        mMediator.setSheetContent(mContent);

        mMediator.setTargetSheetState(SheetState.HALF);
        mMediator.setInternalCurrentState(SheetState.SCROLLING);
        mMediator.maybeCacheStateForImeAnimation(
                /* typeMask= */ WindowInsetsCompat.Type.ime(), /* isKeyboardShowing= */ false);

        assertEquals(SheetState.HALF, mMediator.getStateBeforeKeyboardShownForTesting());
        assertTrue(mMediator.hasKeyboardTokenForTesting());

        mMediator.setTargetSheetState(SheetState.NONE);
        mMediator.setInternalCurrentState(SheetState.FULL);
        assertEquals(
                SheetState.HALF,
                mMediator.maybeRevertStateOnLayoutChange(
                        /* currentDecorHeight= */ 1000,
                        /* previousScreenHeight= */ 1000,
                        /* isKeyboardShowing= */ false));
        assertFalse(mMediator.hasKeyboardTokenForTesting());
        assertEquals(SheetState.NONE, mMediator.getStateBeforeKeyboardShownForTesting());
    }

    @Test
    public void testKeyboardStateCaching_ScrollingWithoutValidTargetSkipsCaching() {
        mMediator.setTargetSheetState(SheetState.NONE);
        mMediator.setInternalCurrentState(SheetState.SCROLLING);
        mMediator.maybeCacheStateForImeAnimation(
                /* typeMask= */ WindowInsetsCompat.Type.ime(), /* isKeyboardShowing= */ false);

        assertEquals(SheetState.NONE, mMediator.getStateBeforeKeyboardShownForTesting());
        assertFalse(mMediator.hasKeyboardTokenForTesting());

        // Repeated onPrepare calls when mTargetState is SCROLLING also skip caching without
        // asserting.
        mMediator.setTargetSheetState(SheetState.SCROLLING);
        mMediator.maybeCacheStateForImeAnimation(
                /* typeMask= */ WindowInsetsCompat.Type.ime(), /* isKeyboardShowing= */ false);
        assertEquals(SheetState.NONE, mMediator.getStateBeforeKeyboardShownForTesting());
        assertFalse(mMediator.hasKeyboardTokenForTesting());

        assertEquals(
                SheetState.NONE,
                mMediator.maybeRevertStateOnLayoutChange(
                        /* currentDecorHeight= */ 1000,
                        /* previousScreenHeight= */ 1000,
                        /* isKeyboardShowing= */ false));
    }

    @Test
    public void testKeyboardStateCaching_ActiveDragWithStaleTargetStateSkipsCaching() {
        when(mSwipeDetector.isScrolling()).thenReturn(true);
        mMediator.setSwipeDetectorForTesting(mSwipeDetector);

        mMediator.setTargetSheetState(SheetState.HALF);
        mMediator.setInternalCurrentState(SheetState.SCROLLING);
        mMediator.maybeCacheStateForImeAnimation(
                /* typeMask= */ WindowInsetsCompat.Type.ime(), /* isKeyboardShowing= */ false);

        assertEquals(SheetState.NONE, mMediator.getStateBeforeKeyboardShownForTesting());
        assertFalse(mMediator.hasKeyboardTokenForTesting());
    }

    @Test
    public void testKeyboardStateCaching_NoneStateSkipsCaching() {
        mMediator.setSheetStateForTesting(SheetState.NONE);
        mMediator.maybeCacheStateForImeAnimation(
                /* typeMask= */ WindowInsetsCompat.Type.ime(), /* isKeyboardShowing= */ false);

        assertEquals(SheetState.NONE, mMediator.getStateBeforeKeyboardShownForTesting());
        assertFalse(mMediator.hasKeyboardTokenForTesting());
    }

    @Test
    public void testSetKeyboardCurtainHeight() {
        mMediator.setKeyboardCurtainHeight(350);
        assertEquals(350, mModel.get(BottomSheetProperties.KEYBOARD_CURTAIN_HEIGHT));
    }

    @Test
    public void testSetBackgroundColor() {
        mMediator.setBackgroundColor(Color.BLUE);
        assertEquals(Color.BLUE, mModel.get(BottomSheetProperties.BACKGROUND_COLOR));
    }

    @Test
    public void testSetAccessibilityPaneTitle() {
        mMediator.setAccessibilityPaneTitle("Sheet Title");
        assertEquals("Sheet Title", mModel.get(BottomSheetProperties.ACCESSIBILITY_PANE_TITLE));
    }

    @Test
    public void testGetBackgroundColor() {
        when(mContent.hasSolidBackgroundColor()).thenReturn(false);
        when(mContent.getPeekHeight()).thenReturn(HeightMode.DISABLED);
        when(mContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DISABLED);
        mMediator.setSheetContent(mContent);

        int color =
                mMediator.getBackgroundColor(
                        /* colorNonModal= */ Color.RED,
                        /* colorModal= */ Color.BLUE,
                        /* maxOffset= */ 1000f,
                        /* minOffset= */ 0f,
                        /* currentOffset= */ 500f);

        // When non resizable, modal color is used
        assertEquals(Color.BLUE, color);
    }

    @Test
    public void testGetBackgroundColor_SolidColorOverride() {
        when(mContent.hasSolidBackgroundColor()).thenReturn(true);
        when(mContent.getSheetBackgroundColorOverride()).thenReturn(Color.GREEN);
        mMediator.setSheetContent(mContent);

        int color =
                mMediator.getBackgroundColor(
                        /* colorNonModal= */ Color.RED,
                        /* colorModal= */ Color.BLUE,
                        /* maxOffset= */ 1000f,
                        /* minOffset= */ 0f,
                        /* currentOffset= */ 500f);

        assertEquals(Color.GREEN, color);
    }

    @Test
    public void testGetAccessibilityStringIdForState() {
        when(mContent.getSheetClosedAccessibilityStringId()).thenReturn(1);
        when(mContent.getSheetHalfHeightAccessibilityStringId()).thenReturn(2);
        when(mContent.getSheetFullHeightAccessibilityStringId()).thenReturn(3);
        when(mContent.getSheetHiddenAccessibilityStringId()).thenReturn(4);
        mMediator.setSheetContent(mContent);

        assertEquals(1, mMediator.getAccessibilityStringIdForState(SheetState.PEEK));
        assertEquals(2, mMediator.getAccessibilityStringIdForState(SheetState.HALF));
        assertEquals(3, mMediator.getAccessibilityStringIdForState(SheetState.FULL));
        assertEquals(4, mMediator.getAccessibilityStringIdForState(SheetState.HIDDEN));
    }

    @Test
    public void testShouldGestureMoveSheet() {
        mMediator.getVisibleViewportRectForTesting().set(0, 0, 1080, 1920);

        // Offset from browser controls > 0 -> false
        assertFalse(
                mMediator.shouldGestureMoveSheet(
                        /* currentX= */ 100f, /* offsetFromBrowserControls= */ 10f));

        // isHiding -> false
        mMediator.setIsHidingSupplier(() -> true);
        assertFalse(
                mMediator.shouldGestureMoveSheet(
                        /* currentX= */ 100f, /* offsetFromBrowserControls= */ 0f));
        mMediator.setIsHidingSupplier(() -> false);

        // isSheetOpen -> true
        mMediator.setIsSheetOpenForTesting(true);
        assertTrue(
                mMediator.shouldGestureMoveSheet(
                        /* currentX= */ 100f, /* offsetFromBrowserControls= */ 0f));
        mMediator.setIsSheetOpenForTesting(false);

        // Within viewport bounds
        mMediator.getVisibleViewportRectForTesting().set(50, 0, 550, 1000);
        assertTrue(
                mMediator.shouldGestureMoveSheet(
                        /* currentX= */ 100f, /* offsetFromBrowserControls= */ 0f));

        // Outside viewport bounds
        assertFalse(
                mMediator.shouldGestureMoveSheet(
                        /* currentX= */ 20f, /* offsetFromBrowserControls= */ 0f));
    }

    @Test
    public void testSheetTranslationProperties() {
        mMediator.setSheetTranslationY(120f);
        assertEquals(120f, mMediator.getSheetTranslationY(), 0.0f);
        assertEquals(120f, mModel.get(BottomSheetProperties.SHEET_TRANSLATION_Y), 0.0f);

        mMediator.setSheetTranslationX(60f);
        assertEquals(60f, mModel.get(BottomSheetProperties.SHEET_TRANSLATION_X), 0.0f);
    }

    @Test
    public void testHandlebarVisible() {
        mMediator.setHandlebarVisible(true);
        assertTrue(mModel.get(BottomSheetProperties.HANDLEBAR_VISIBLE));

        mMediator.setHandlebarVisible(false);
        assertFalse(mModel.get(BottomSheetProperties.HANDLEBAR_VISIBLE));
    }

    @Test
    public void testContentTopMargin() {
        mMediator.setContentTopMargin(40);
        assertEquals(40, mModel.get(BottomSheetProperties.CONTENT_TOP_MARGIN));
    }

    @Test
    public void testVisibleBackgroundHeight() {
        mMediator.setVisibleBackgroundHeight(450);
        assertEquals(450, mModel.get(BottomSheetProperties.VISIBLE_BACKGROUND_HEIGHT));
    }

    @Test
    public void testSheetFocusable() {
        mMediator.setSheetFocusable(true);
        assertTrue(mModel.get(BottomSheetProperties.SHEET_FOCUSABLE));

        mMediator.setSheetFocusable(false);
        assertFalse(mModel.get(BottomSheetProperties.SHEET_FOCUSABLE));
    }

    @Test
    public void testGlowSpec() {
        GlowSpec spec = new GlowSpec(Color.BLUE, GlowSpec.ShadowSize.DEFAULT);
        mMediator.setGlowSpec(spec);
        assertEquals(spec, mModel.get(BottomSheetProperties.GLOW_SPEC));

        when(mContent.getSheetBackgroundGlowSpecOverride()).thenReturn(spec);
        mMediator.setSheetContent(mContent);
        mMediator.setGlowSpec(new GlowSpec(Color.RED, GlowSpec.ShadowSize.DEFAULT));
        mMediator.updateBackgroundGlow();
        assertEquals(spec, mModel.get(BottomSheetProperties.GLOW_SPEC));
    }

    @Test
    public void testContentBottomPadding() {
        mMediator.setContentBottomPadding(80);
        assertEquals(80, mModel.get(BottomSheetProperties.CONTENT_BOTTOM_PADDING));
    }

    @Test
    public void testBackgroundHeight() {
        mMediator.setBackgroundHeight(920);
        assertEquals(920, mModel.get(BottomSheetProperties.BACKGROUND_HEIGHT));
    }

    @Test
    public void testHandlebarClickListener() {
        View.OnClickListener listener = v -> {};
        mMediator.setHandlebarClickListener(listener);
        assertEquals(listener, mModel.get(BottomSheetProperties.HANDLEBAR_CLICK_LISTENER));
    }

    @Test
    public void testToolbarSizeChangedCallback() {
        Runnable callback = () -> {};
        mMediator.setToolbarSizeChangedCallback(callback);
        assertEquals(callback, mModel.get(BottomSheetProperties.TOOLBAR_SIZE_CHANGED_CALLBACK));
    }

    @Test
    public void testUpdateVerticalLayout_StandardMobile() {
        int insetPx = ViewUtils.dpToPx(mDisplayMetrics, 48);
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 48);
        mMediator.setInternalCurrentState(SheetState.HALF);
        mMediator.setSheetTranslationY(123f);

        mMediator.getVisibleViewportRectForTesting().set(0, 0, 1080, 1800);
        mMediator.updateVerticalLayout(
                /* decorHeight= */ 1920,
                /* handlebarHeight= */ 16,
                /* currentOffsetPx= */ 400f,
                /* fullHeightPx= */ 1000f,
                /* stateHeightPx= */ 500);

        // updateVerticalLayout must not mutate SHEET_TRANSLATION_Y directly.
        assertEquals(123f, mModel.get(BottomSheetProperties.SHEET_TRANSLATION_Y), 0.0f);
        assertEquals(16, mModel.get(BottomSheetProperties.CONTENT_TOP_MARGIN));
        assertEquals(
                ViewGroup.LayoutParams.MATCH_PARENT,
                mModel.get(BottomSheetProperties.CONTAINER_HEIGHT));
        assertEquals(insetPx, mModel.get(BottomSheetProperties.CONTENT_BOTTOM_PADDING));
        assertEquals(
                ViewGroup.LayoutParams.MATCH_PARENT,
                mModel.get(BottomSheetProperties.BACKGROUND_HEIGHT));
        assertEquals(0, mModel.get(BottomSheetProperties.VISIBLE_BACKGROUND_HEIGHT));
        assertEquals(1920, mModel.get(BottomSheetProperties.KEYBOARD_CURTAIN_HEIGHT));
    }

    @Test
    public void testCalculateSheetTranslationY() {
        int insetPx = ViewUtils.dpToPx(mDisplayMetrics, 48);
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 48);
        mMediator.setTargetSheetState(SheetState.HALF);
        // translationY = (1000 - 400) + 20 - insetPx
        assertEquals(
                620f - insetPx,
                mMediator.calculateSheetTranslationY(
                        /* currentOffsetPx= */ 400f, /* browserControlsOffset= */ 20f),
                MathUtils.EPSILON);

        // Clamped at >= 0f.
        assertEquals(
                0f,
                mMediator.calculateSheetTranslationY(
                        /* currentOffsetPx= */ 980f, /* browserControlsOffset= */ 0f),
                MathUtils.EPSILON);

        // Even when target state is HIDDEN, bottomInsetAdjustment remains e2eBottomInset while
        // currentOffsetPx >= e2eBottomInset so the sheet does not jump at the start of hide.
        mMediator.setTargetSheetState(SheetState.HIDDEN);
        assertEquals(
                600f - insetPx,
                mMediator.calculateSheetTranslationY(
                        /* currentOffsetPx= */ 400f, /* browserControlsOffset= */ 0f),
                MathUtils.EPSILON);
        // When 0 < currentOffsetPx < e2eBottomInset, bottomInsetAdjustment scales smoothly with
        // fractional currentOffsetPx without integer truncation jitter:
        // translationY = (1000 - 20.5) + 0 - 20.5 = 959.
        assertEquals(
                959f,
                mMediator.calculateSheetTranslationY(
                        /* currentOffsetPx= */ 20.5f, /* browserControlsOffset= */ 0f),
                MathUtils.EPSILON);

        // When currentOffsetPx <= 0, bottomInsetAdjustment is 0 so the sheet is fully hidden.
        assertEquals(
                1000f,
                mMediator.calculateSheetTranslationY(
                        /* currentOffsetPx= */ 0f, /* browserControlsOffset= */ 0f),
                MathUtils.EPSILON);
    }

    @Test
    public void testUpdateVerticalLayout_ResizeContent() {
        when(mContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        mMediator.setSheetContent(mContent);
        mMediator.setInternalCurrentState(SheetState.FULL);

        mMediator.getVisibleViewportRectForTesting().set(0, 0, 1080, 750);
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 250);
        mMediator.updateVerticalLayout(
                /* decorHeight= */ 1920,
                /* handlebarHeight= */ 12,
                /* currentOffsetPx= */ 800f,
                /* fullHeightPx= */ 1000f,
                /* stateHeightPx= */ 1000);

        // Container height clamped by visibleViewportRect.height() (750) minus handlebarHeight (12)
        // and bottom padding 0.
        assertEquals(738, mModel.get(BottomSheetProperties.CONTAINER_HEIGHT));
        assertEquals(0, mModel.get(BottomSheetProperties.CONTENT_BOTTOM_PADDING));
    }

    @Test
    public void testUpdateVerticalLayout_LargeFormFactor() {
        mMediator.setIsLargeFormFactor(true);
        when(mContent.supportsLargeFormFactor()).thenReturn(true);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        mMediator.setSheetContent(mContent);
        mMediator.setInternalCurrentState(SheetState.HALF);

        mMediator.getVisibleViewportRectForTesting().set(0, 0, 1920, 1080);
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 0);
        mMediator.updateVerticalLayout(
                /* decorHeight= */ 1080,
                /* handlebarHeight= */ 20,
                /* currentOffsetPx= */ 450f,
                /* fullHeightPx= */ 900f,
                /* stateHeightPx= */ 450);

        assertEquals(430, mModel.get(BottomSheetProperties.CONTAINER_HEIGHT));
        assertEquals(0, mModel.get(BottomSheetProperties.CONTENT_BOTTOM_PADDING));
        assertEquals(900, mModel.get(BottomSheetProperties.BACKGROUND_HEIGHT));
        assertEquals(450, mModel.get(BottomSheetProperties.VISIBLE_BACKGROUND_HEIGHT));

        // Wrap content on LFF sets CONTAINER_HEIGHT to WRAP_CONTENT.
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.WRAP_CONTENT);
        mMediator.updateVerticalLayout(
                /* decorHeight= */ 1080,
                /* handlebarHeight= */ 20,
                /* currentOffsetPx= */ 300f,
                /* fullHeightPx= */ 300f,
                /* stateHeightPx= */ 0);

        assertEquals(
                ViewGroup.LayoutParams.WRAP_CONTENT,
                mModel.get(BottomSheetProperties.CONTAINER_HEIGHT));
        assertEquals(300, mModel.get(BottomSheetProperties.VISIBLE_BACKGROUND_HEIGHT));
    }

    @Test
    public void testVerticalLayoutHelpers() {
        int insetPx = ViewUtils.dpToPx(mDisplayMetrics, 48);
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 48);
        assertEquals(insetPx, mMediator.calculateContentBottomPadding());

        mMediator.setIsLargeFormFactor(true);
        when(mContent.supportsLargeFormFactor()).thenReturn(true);
        mMediator.setSheetContent(mContent);
        assertEquals(0, mMediator.calculateContentBottomPadding());

        mMediator.updateVisibleBackgroundHeight(
                /* currentOffsetPx= */ 600f, /* fullHeightPx= */ 500f);
        assertEquals(500, mModel.get(BottomSheetProperties.VISIBLE_BACKGROUND_HEIGHT));

        mMediator.setIsLargeFormFactor(false);
        when(mContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        assertEquals(0, mMediator.calculateContentBottomPadding());
    }

    @Test
    public void testGetTargetOrCurrentState() {
        mMediator.setInternalCurrentState(SheetState.PEEK);
        assertEquals(SheetState.PEEK, mMediator.getTargetOrCurrentState());

        mMediator.setTargetSheetState(SheetState.HALF);
        assertEquals(SheetState.HALF, mMediator.getTargetOrCurrentState());

        mMediator.setTargetSheetState(SheetState.SCROLLING);
        assertEquals(SheetState.PEEK, mMediator.getTargetOrCurrentState());

        mMediator.setTargetSheetState(SheetState.NONE);
        mMediator.setInternalCurrentState(SheetState.SCROLLING);
        assertEquals(SheetState.FULL, mMediator.getTargetOrCurrentState());
    }

    @Test
    public void testGetEffectiveEdgeToEdgeBottomInset() {
        int insetPx = ViewUtils.dpToPx(mDisplayMetrics, 48);
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 48);

        // 1. null content in a non-PEEK state returns raw inset.
        mMediator.setSheetContent(null);
        mMediator.setTargetSheetState(SheetState.HALF);
        assertEquals(insetPx, mMediator.getEffectiveEdgeToEdgeBottomInset());

        // 2. Non-covering content (coversBottomControls unstubbed/false) returns raw inset in
        // HALF and FULL.
        mMediator.setSheetContent(mContent);
        mMediator.setTargetSheetState(SheetState.HALF);
        assertEquals(insetPx, mMediator.getEffectiveEdgeToEdgeBottomInset());
        mMediator.setTargetSheetState(SheetState.FULL);
        assertEquals(insetPx, mMediator.getEffectiveEdgeToEdgeBottomInset());

        // 3. Covering content.
        when(mContent.coversBottomControls()).thenReturn(true);

        // Settled PEEK: returns raw inset so peek view remains lifted.
        mMediator.setInternalCurrentState(SheetState.PEEK);
        mMediator.setTargetSheetState(SheetState.NONE);
        assertEquals(insetPx, mMediator.getEffectiveEdgeToEdgeBottomInset());

        // Animated PEEK -> HALF: returns 0 once target state is non-PEEK.
        mMediator.setTargetSheetState(SheetState.HALF);
        assertEquals(0, mMediator.getEffectiveEdgeToEdgeBottomInset());

        // Settled FULL: returns 0.
        mMediator.setInternalCurrentState(SheetState.FULL);
        mMediator.setTargetSheetState(SheetState.NONE);
        assertEquals(0, mMediator.getEffectiveEdgeToEdgeBottomInset());

        // Animated FULL -> PEEK: returns insetPx once target state is PEEK.
        mMediator.setTargetSheetState(SheetState.PEEK);
        assertEquals(insetPx, mMediator.getEffectiveEdgeToEdgeBottomInset());

        // SCROLLING with NONE target: falls back to current non-scrolling state (or FULL),
        // returns 0.
        mMediator.setTargetSheetState(SheetState.NONE);
        mMediator.setInternalCurrentState(SheetState.SCROLLING);
        assertEquals(0, mMediator.getEffectiveEdgeToEdgeBottomInset());
    }

    @Test
    public void testLargeFormFactorAndLayoutMode() {
        assertFalse(mMediator.isLargeFormFactorUiEnabled());
        assertFalse(mMediator.isLargeFormFactorFallbackUiEnabled());
        assertEquals(BottomSheetView.SheetLayoutMode.STANDARD, mMediator.resolveSheetLayoutMode());

        mMediator.setIsLargeFormFactor(true);
        assertFalse(mMediator.isLargeFormFactorUiEnabled());
        assertFalse(mMediator.isLargeFormFactorFallbackUiEnabled());
        assertEquals(BottomSheetView.SheetLayoutMode.STANDARD, mMediator.resolveSheetLayoutMode());

        when(mContent.supportsLargeFormFactor()).thenReturn(true);
        mMediator.setSheetContent(mContent);
        assertTrue(mMediator.isLargeFormFactorUiEnabled());
        assertFalse(mMediator.isLargeFormFactorFallbackUiEnabled());
        assertEquals(
                BottomSheetView.SheetLayoutMode.DESKTOP_POPUP, mMediator.resolveSheetLayoutMode());

        when(mContent.supportsLargeFormFactor()).thenReturn(false);
        assertFalse(mMediator.isLargeFormFactorUiEnabled());
        assertTrue(mMediator.isLargeFormFactorFallbackUiEnabled());
        assertEquals(
                BottomSheetView.SheetLayoutMode.DESKTOP_FALLBACK,
                mMediator.resolveSheetLayoutMode());
    }

    @Test
    public void testSetBottomMargin() {
        AtomicBoolean delegateCalledBeforeObserver = new AtomicBoolean(false);
        TestSheetContainerDelegate delegate =
                new TestSheetContainerDelegate() {
                    @Override
                    public void setContainerMargins(int topMargin, int bottomMargin) {
                        super.setContainerMargins(topMargin, bottomMargin);
                        try {
                            verify(mObserver, never()).onContainerBottomMarginChanged(anyInt());
                            delegateCalledBeforeObserver.set(true);
                        } catch (AssertionError e) {
                            delegateCalledBeforeObserver.set(false);
                        }
                    }
                };
        mMediator.setSheetContainerDelegate(delegate);

        mMediator.setBottomMargin(24);
        assertEquals(24, mMediator.getContainerBottomMargin());
        assertEquals(24, delegate.mBottomMargin);
        assertEquals(1, delegate.mMarginCallCount);
        assertTrue(delegateCalledBeforeObserver.get());
        verify(mObserver, times(1)).onContainerBottomMarginChanged(24);

        // Setting same margin unconditionally invokes delegate (so view params are kept in sync),
        // but does not trigger redundant observer notification.
        mMediator.setBottomMargin(24);
        assertEquals(24, delegate.mBottomMargin);
        assertEquals(2, delegate.mMarginCallCount);
        verify(mObserver, times(1)).onContainerBottomMarginChanged(24);
    }

    @Test
    public void testUpdateContainerBottomMargin_LargeFormFactor() {
        int desktopBottomMargin =
                ContextUtils.getApplicationContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);

        // 1. Initial setBottomMargin(10) -> 10, notifies 10.
        mMediator.setBottomMargin(10);
        assertEquals(10, mMediator.getContainerBottomMargin());
        verify(mObserver, times(1)).onContainerBottomMarginChanged(10);

        // 2. Enable large form factor, but content does not support large form factor -> stays 10,
        // no new notification.
        mMediator.setIsLargeFormFactor(true);
        when(mContent.supportsLargeFormFactor()).thenReturn(false);
        mMediator.setSheetContent(mContent);
        mMediator.updateContainerMargins();
        assertEquals(10, mMediator.getContainerBottomMargin());
        verify(mObserver, times(1)).onContainerBottomMarginChanged(10);

        // 3. Switch to content with supportsLargeFormFactor() == true -> 10 + desktopBottomMargin,
        // notifies.
        when(mContent.supportsLargeFormFactor()).thenReturn(true);
        mMediator.updateContainerMargins();
        assertEquals(10 + desktopBottomMargin, mMediator.getContainerBottomMargin());
        verify(mObserver, times(1)).onContainerBottomMarginChanged(10 + desktopBottomMargin);

        // 4. setBottomMargin(20) while LFF is active -> 20 + desktopBottomMargin, notifies.
        mMediator.setBottomMargin(20);
        assertEquals(20 + desktopBottomMargin, mMediator.getContainerBottomMargin());
        verify(mObserver, times(1)).onContainerBottomMarginChanged(20 + desktopBottomMargin);

        // 5. Switch to content with supportsLargeFormFactor() == false -> drops back to 20,
        // notifies 20.
        when(mContent.supportsLargeFormFactor()).thenReturn(false);
        mMediator.updateContainerMargins();
        assertEquals(20, mMediator.getContainerBottomMargin());
        verify(mObserver, times(1)).onContainerBottomMarginChanged(20);

        // 6. Switch back to supportsLargeFormFactor() == true -> 20 + desktopBottomMargin.
        when(mContent.supportsLargeFormFactor()).thenReturn(true);
        mMediator.updateContainerMargins();
        assertEquals(20 + desktopBottomMargin, mMediator.getContainerBottomMargin());
        verify(mObserver, times(2)).onContainerBottomMarginChanged(20 + desktopBottomMargin);

        // 7. Clear sheet content (null) + updateContainerMargins() -> drops back to 20,
        // notifies 20.
        mMediator.setSheetContent(null);
        mMediator.updateContainerMargins();
        assertEquals(20, mMediator.getContainerBottomMargin());
        verify(mObserver, times(2)).onContainerBottomMarginChanged(20);
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    public void testGetEdgeToEdgeBottomInset() {
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 24);
        mMediator.setKeyboardInsetSupplier(() -> 0);
        // With xxhdpi (density = 3.0), 24dp = 72px.
        assertEquals(72, mMediator.getEdgeToEdgeBottomInset());

        // Keyboard inset of 10px reduces effective bottom inset to 62px.
        mMediator.setKeyboardInsetSupplier(() -> 10);
        assertEquals(62, mMediator.getEdgeToEdgeBottomInset());

        // Large keyboard inset clamps to 0 via Math.max(0, ...).
        mMediator.setKeyboardInsetSupplier(() -> 10_000);
        assertEquals(0, mMediator.getEdgeToEdgeBottomInset());

        // When container bottom margin is non-zero, bottom inset is suppressed (returns 0).
        mMediator.setKeyboardInsetSupplier(() -> 0);
        assertEquals(72, mMediator.getEdgeToEdgeBottomInset());
        mMediator.setBottomMargin(12);
        assertEquals(0, mMediator.getEdgeToEdgeBottomInset());
    }

    @Test
    public void testUpdateViewportFromDisplayFrame() {
        Rect displayFrame = new Rect(0, 0, 1080, 1920);
        int insetPx = ViewUtils.dpToPx(mDisplayMetrics, 80);
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 80);
        when(mContent.coversBottomControls()).thenReturn(false);
        mMediator.setSheetContent(mContent);

        mMediator.updateViewportFromDisplayFrame(displayFrame, /* decorBottom= */ 1920);
        assertEquals(
                new Rect(0, 0, 1080, 1920 - insetPx), mMediator.getVisibleViewportRectForTesting());

        // When content covers bottom controls, system/e2e bottom insets are excluded from the
        // viewport bounds across all states (including while resting in PEEK), keeping container
        // bounds aligned with decor bottom.
        when(mContent.coversBottomControls()).thenReturn(true);
        mMediator.updateViewportFromDisplayFrame(displayFrame, /* decorBottom= */ 1920);
        assertEquals(new Rect(0, 0, 1080, 1920), mMediator.getVisibleViewportRectForTesting());
    }

    @Test
    public void testUpdateViewportFromWindowInsets() {
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(0, 50, 0, 80))
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 200))
                        .build();

        when(mContent.coversBottomControls()).thenReturn(false);
        mMediator.setSheetContent(mContent);

        mMediator.updateViewportFromWindowInsets(
                insets, /* decorWidth= */ 1080, /* decorHeight= */ 1920);
        // Combined bottom inset = max(ime bottom 200, systemBars 80) -> 200.
        // effectiveEdgeToEdgeBottomInset is 0 by default, so max(200, 0) = 200.
        // visibleViewportRect = (0, 0 + top inset 50, 1080 - 0, 1920 - 200 = 1720).
        assertEquals(new Rect(0, 50, 1080, 1720), mMediator.getVisibleViewportRectForTesting());

        // a) edgeToEdgeBottomInset larger than systemBars().bottom wins via Math.max when
        // !coversBottomControls()
        int insetPx = ViewUtils.dpToPx(mDisplayMetrics, 100);
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 100);
        WindowInsetsCompat insetsNoIme =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(0, 50, 0, 80))
                        .build();
        mMediator.updateViewportFromWindowInsets(
                insetsNoIme, /* decorWidth= */ 1080, /* decorHeight= */ 1920);
        assertEquals(
                new Rect(0, 50, 1080, 1920 - insetPx),
                mMediator.getVisibleViewportRectForTesting());

        // b) When coversBottomControls() == true, systemBars and e2e insets are excluded
        // across all states (including while resting in PEEK), while ime().bottom is still
        // respected.
        when(mContent.coversBottomControls()).thenReturn(true);
        mMediator.updateViewportFromWindowInsets(
                insets, /* decorWidth= */ 1080, /* decorHeight= */ 1920);
        // Here, systemBars (80) and e2e (100) are excluded, but ime (200) is respected.
        assertEquals(
                new Rect(0, 50, 1080, 1920 - 200), mMediator.getVisibleViewportRectForTesting());
    }

    @Test
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransitionActive_UnclipsAncestorsAndResetsTranslation() {
        mMediator.setSheetContent(mContent);
        WindowInsetsAnimationCompat.BoundsCompat bounds =
                new WindowInsetsAnimationCompat.BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, 800));
        WindowInsetsCompat openTarget = buildImeInsets(800);
        WindowInsetsCompat midIme = buildImeInsets(400);

        // Standard open -> progress -> end unclips ancestors and resets translation on end.
        WindowInsetsAnimationCompat openAnim = startImeOpenForTest(bounds, openTarget);
        assertTrue(mContainerDelegate.mAncestorsUnclipped);
        assertEquals(600f, mContainerDelegate.mTranslationY, MathUtils.EPSILON);
        assertTrue(mMediator.onProgressImeAnimation(midIme, List.of(openAnim), openTarget));
        assertEquals(300f, mContainerDelegate.mTranslationY, MathUtils.EPSILON);
        mMediator.onEndImeAnimation(openAnim);
        assertFalse(mContainerDelegate.mAncestorsUnclipped);
        assertEquals(0f, mContainerDelegate.mTranslationY, MathUtils.EPSILON);

        // Stale onEnd arriving between close.onPrepare and close.onStart preserves the reversal.
        WindowInsetsAnimationCompat reversedOpen = startImeOpenForTest(bounds, openTarget);
        assertTrue(mMediator.onProgressImeAnimation(midIme, List.of(reversedOpen), openTarget));
        WindowInsetsAnimationCompat closeAnim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 200);
        mMediator.onPrepareImeAnimation(closeAnim.getTypeMask());
        mMediator.onEndImeAnimation(reversedOpen);
        mMediator.setSheetContainerDimensions(500, 2000);
        mMediator.setInternalCurrentState(SheetState.HALF);
        mMediator.setSheetTranslationY(600f);
        mMediator.onStartImeAnimation(closeAnim, bounds, buildImeInsets(0), false);
        assertTrue(mContainerDelegate.mAncestorsUnclipped);
        assertEquals(-300f, mContainerDelegate.mTranslationY, MathUtils.EPSILON);
        mMediator.onEndImeAnimation(closeAnim);
        assertFalse(mContainerDelegate.mAncestorsUnclipped);
        assertEquals(0f, mContainerDelegate.mTranslationY, MathUtils.EPSILON);

        // DESKTOP_POPUP keeps ancestors unclipped after IME end; destroy() resets both.
        mMediator.setSheetLayoutMode(BottomSheetView.SheetLayoutMode.DESKTOP_POPUP);
        WindowInsetsAnimationCompat popupAnim = startImeOpenForTest(bounds, openTarget);
        assertEquals(600f, mContainerDelegate.mTranslationY, MathUtils.EPSILON);
        mMediator.onEndImeAnimation(popupAnim);
        assertTrue(mContainerDelegate.mAncestorsUnclipped);
        assertEquals(0f, mContainerDelegate.mTranslationY, MathUtils.EPSILON);

        startImeOpenForTest(bounds, openTarget);
        assertEquals(600f, mContainerDelegate.mTranslationY, MathUtils.EPSILON);
        mMediator.destroy();
        assertFalse(mContainerDelegate.mAncestorsUnclipped);
        assertEquals(0f, mContainerDelegate.mTranslationY, MathUtils.EPSILON);
    }

    @Test
    public void testTopCornersRounded_ContentAndOpenState() {
        assertTrue(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));

        when(mContent.shouldRoundTopCornersAtPeek()).thenReturn(true);
        when(mContent.getPeekHeight()).thenReturn(100);
        mMediator.setSheetContent(mContent);
        assertTrue(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));

        when(mContent.shouldRoundTopCornersAtPeek()).thenReturn(false);
        when(mContent.getPeekHeight()).thenReturn(HeightMode.DISABLED);
        mMediator.setSheetContent(mContent);
        assertTrue(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));

        when(mContent.getPeekHeight()).thenReturn(100);
        mMediator.setSheetContent(mContent);
        assertFalse(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));

        mMediator.onSheetOpened(StateChangeReason.SWIPE);
        assertTrue(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));

        mMediator.onSheetClosed(StateChangeReason.SWIPE);
        assertFalse(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));

        mMediator.setIsSheetOpenForTesting(true);
        assertTrue(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));
        mMediator.setIsSheetOpenForTesting(false);
        assertFalse(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));

        mMediator.setSheetContent(null);
        assertTrue(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));
    }

    @Test
    public void testTopCornersRounded_WidthAndLayoutMode() {
        when(mContent.shouldRoundTopCornersAtPeek()).thenReturn(false);
        when(mContent.getPeekHeight()).thenReturn(100);
        mMediator.setSheetContent(mContent);
        assertFalse(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));

        mMediator.setSheetContainerDimensions(1000, 1000);
        mMediator.sizeAndPositionSheetInParent();
        assertTrue(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));

        mMediator.setAlwaysFullWidth(true);
        mMediator.sizeAndPositionSheetInParent();
        assertFalse(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));

        mMediator.setSheetLayoutMode(BottomSheetView.SheetLayoutMode.DESKTOP_POPUP);
        assertTrue(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));

        mMediator.setSheetLayoutMode(BottomSheetView.SheetLayoutMode.STANDARD);
        assertFalse(mModel.get(BottomSheetProperties.TOP_CORNERS_ROUNDED));
    }

    @Test
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testUpdateContainerMargins_TopMarginAndImeReset() {
        mMediator.setSheetContent(mContent);
        WindowInsetsAnimationCompat.BoundsCompat bounds =
                new WindowInsetsAnimationCompat.BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, 800));
        WindowInsetsCompat openTarget = buildImeInsets(800);
        startImeOpenForTest(bounds, openTarget);
        assertTrue(mContainerDelegate.mAncestorsUnclipped);
        assertEquals(600f, mContainerDelegate.mTranslationY, MathUtils.EPSILON);

        mMediator.setAppHeaderHeight(40);
        assertEquals(40, mContainerDelegate.mTopMargin);
        assertFalse(mContainerDelegate.mAncestorsUnclipped);
        assertEquals(0f, mContainerDelegate.mTranslationY, MathUtils.EPSILON);

        mMediator.setTopInset(64);
        assertEquals(64, mContainerDelegate.mTopMargin);

        mMediator.setAppHeaderHeight(80);
        assertEquals(80, mContainerDelegate.mTopMargin);

        mMediator.setAppHeaderHeight(0);
        assertEquals(64, mContainerDelegate.mTopMargin);
    }

    @Test
    @Config(sdk = 30)
    public void testGetProjectedContentHeightForIme_EarlyReturnsAndCaptionBarTopInset() {
        WindowInsetsCompat emptyInsets = new WindowInsetsCompat.Builder().build();

        mMediator.setSheetContent(null);
        assertEquals(0, mMediator.getProjectedContentHeightForIme(emptyInsets, 2000, 0, 20));

        when(mContent.getFullHeightRatio()).thenReturn(1.0f);
        mMediator.setSheetContent(mContent);
        mMediator.setInternalCurrentState(SheetState.PEEK);
        assertEquals(0, mMediator.getProjectedContentHeightForIme(emptyInsets, 2000, 0, 20));

        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.WRAP_CONTENT);
        mMediator.setInternalCurrentState(SheetState.FULL);
        assertEquals(0, mMediator.getProjectedContentHeightForIme(emptyInsets, 2000, 0, 20));

        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        when(mContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mContent.getMaxResizeContentHeightRatio()).thenReturn(1.0f);
        when(mContent.coversBottomControls()).thenReturn(false);
        WindowInsetsCompat captionAndImeInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.captionBar(), Insets.of(0, 150, 0, 0))
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 800))
                        .build();
        assertEquals(
                1050, mMediator.getProjectedContentHeightForIme(captionAndImeInsets, 2000, 100, 0));
    }

    @Test
    public void testGetProjectedContentHeightForIme_ResizeAndNonResizeE2eAndLargeFormFactor() {
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        when(mContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mContent.getMaxResizeContentHeightRatio()).thenReturn(0.85f);
        when(mContent.coversBottomControls()).thenReturn(false);
        mMediator.setSheetContent(mContent);
        mMediator.setInternalCurrentState(SheetState.FULL);

        WindowInsetsCompat resizeInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.statusBars(), Insets.of(0, 100, 0, 0))
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 800))
                        .build();
        assertEquals(915, mMediator.getProjectedContentHeightForIme(resizeInsets, 2000, 100, 20));

        when(mContent.getFullHeightRatio()).thenReturn(1.0f);
        int e2eInsetDp = 24;
        int expectedE2ePadding = Math.max(0, ViewUtils.dpToPx(mDisplayMetrics, e2eInsetDp) - 10);
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> e2eInsetDp);
        WindowInsetsCompat shortIme =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 10))
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(0, 0, 0, 100))
                        .build();
        assertEquals(
                2000 - 20 - expectedE2ePadding,
                mMediator.getProjectedContentHeightForIme(shortIme, 2000, 0, 20));

        int desktopMargin =
                ContextUtils.getApplicationContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);
        mMediator.setEdgeToEdgeBottomInsetSupplier(() -> 0);
        mMediator.setIsLargeFormFactor(true);
        when(mContent.supportsLargeFormFactor()).thenReturn(true);
        mMediator.setBottomMargin(0);
        mMediator.setInternalCurrentState(SheetState.HALF);
        WindowInsetsCompat emptyInsets = new WindowInsetsCompat.Builder().build();
        assertEquals(
                Math.round((2000 - 2 * desktopMargin) * 0.5f) - 16,
                mMediator.getProjectedContentHeightForIme(emptyInsets, 2000, 0, 16));
    }

    @Test
    public void testGetFullRatio_WrapContentWithZeroMaxSheetHeightReturnsZero() {
        mMediator.setIsLargeFormFactor(true);
        when(mContent.supportsLargeFormFactor()).thenReturn(true);
        when(mContent.getFullHeightRatio()).thenReturn((float) HeightMode.WRAP_CONTENT);
        mMediator.setSheetContent(mContent);
        mMediator.setSheetContainerDimensions(500, 1);

        assertEquals(0f, mMediator.getFullRatio(100f), 0f);
    }

    private WindowInsetsAnimationCompat startImeOpenForTest(
            WindowInsetsAnimationCompat.BoundsCompat bounds, WindowInsetsCompat openTarget) {
        mMediator.setSheetContainerDimensions(500, 2000);
        mMediator.setInternalCurrentState(SheetState.HALF);
        mMediator.setSheetTranslationY(600f);
        WindowInsetsAnimationCompat anim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 200);
        mMediator.onPrepareImeAnimation(anim.getTypeMask());
        mMediator.setSheetContainerDimensions(500, 1200);
        mMediator.setInternalCurrentState(SheetState.FULL);
        mMediator.setSheetTranslationY(0f);
        mMediator.onStartImeAnimation(anim, bounds, openTarget, false);
        return anim;
    }

    private static WindowInsetsCompat buildImeInsets(int imeBottomPx) {
        return new WindowInsetsCompat.Builder()
                .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, imeBottomPx))
                .build();
    }

    private static class TestSheetContainerDelegate
            implements BottomSheetMediator.SheetContainerDelegate {
        int mTopMargin = -1;
        int mBottomMargin = -1;
        int mMarginCallCount;
        boolean mClipToPadding = true;
        boolean mAncestorsUnclipped;
        float mTranslationY;

        @Override
        public void setContainerMargins(int topMargin, int bottomMargin) {
            mTopMargin = topMargin;
            mBottomMargin = bottomMargin;
            mMarginCallCount++;
        }

        @Override
        public void setContainerClipToPadding(boolean clipToPadding) {
            mClipToPadding = clipToPadding;
        }

        @Override
        public void setAncestorsUnclipped(boolean unclipped) {
            mAncestorsUnclipped = unclipped;
        }

        @Override
        public void setContainerTranslationY(float translationY) {
            mTranslationY = translationY;
        }
    }
}
