// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.widget;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.PopupWindow;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowView;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.R;
import org.chromium.ui.theme.FillInContextThemeWrapper;
import org.chromium.ui.widget.AnchoredPopupWindow.HorizontalOrientation;
import org.chromium.ui.widget.AnchoredPopupWindow.SpecCalculator;
import org.chromium.ui.widget.AnchoredPopupWindow.VerticalOrientation;

import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link AnchoredPopupWindow}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = ShadowView.class)
public final class AnchoredPopupWindowTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ChromePopupWindow mPopupWindow;
    @Mock private PopupWindow.OnDismissListener mClientDismissListener;
    @Mock private UiWidgetFactory mUiWidgetFactory;

    private Activity mActivity;
    private Drawable mDrawable;
    private FrameLayout mContentView;
    private View mView;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mDrawable = new ColorDrawable(Color.RED);
        mView = new View(mActivity);
        mActivity.setContentView(mView);
        mContentView = new FrameLayout(mActivity);
        setContentViewSize(/* width= */ 500, /* height= */ 500);

        UiWidgetFactory.setInstance(mUiWidgetFactory);
        when(mUiWidgetFactory.createPopupWindow(any())).thenReturn(mPopupWindow);
        when(mPopupWindow.getBackground()).thenReturn(mock(Drawable.class));
        when(mPopupWindow.getContentView()).thenReturn(mContentView);
    }

    @After
    public void tearDown() {
        mActivity.finish();
        UiWidgetFactory.setInstance(null);
    }

    @Test
    public void calculateAnimationStyleStartTop() {
        assertEquals(
                "Position below right -> animate from start top.",
                R.style.AnchoredPopupAnimStartTop,
                AnchoredPopupWindow.calculateAnimationStyle(
                        /* isPositionBelow= */ true, /* isPositionToLeft= */ false));
    }

    @Test
    public void calculateAnimationStyleStartBottom() {
        assertEquals(
                "Position above right -> animate from start bottom.",
                R.style.AnchoredPopupAnimStartBottom,
                AnchoredPopupWindow.calculateAnimationStyle(
                        /* isPositionBelow= */ false, /* isPositionToLeft= */ false));
    }

    @Test
    public void calculateAnimationStyleEndTop() {
        assertEquals(
                "Position below left -> animate from end top.",
                R.style.AnchoredPopupAnimEndTop,
                AnchoredPopupWindow.calculateAnimationStyle(
                        /* isPositionBelow= */ true, /* isPositionToLeft= */ true));
    }

    @Test
    public void calculateAnimationStyleEndBottom() {
        assertEquals(
                "Position above left -> animate from end bottom.",
                R.style.AnchoredPopupAnimEndBottom,
                AnchoredPopupWindow.calculateAnimationStyle(
                        /* isPositionBelow= */ false, /* isPositionToLeft= */ true));
    }

    @Test
    public void setAnimateFromAnchor() {
        AnchoredPopupWindow popupWindow =
                createAnchorPopupWindow(/* allowNonTouchableSize= */ true);
        popupWindow.setAnimateFromAnchor(true);
        popupWindow.showPopupWindow();
        verify(mPopupWindow).setAnimationStyle(anyInt());
    }

    @Test
    public void setInputMethodMode_delegatesToPopupWindow() {
        AnchoredPopupWindow popupWindow =
                createAnchorPopupWindow(/* allowNonTouchableSize= */ true);
        popupWindow.setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
        verify(mPopupWindow).setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
    }

    @Test
    public void setSoftInputMode_delegatesToPopupWindow() {
        AnchoredPopupWindow popupWindow =
                createAnchorPopupWindow(/* allowNonTouchableSize= */ true);
        popupWindow.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING);
        verify(mPopupWindow).setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING);
    }

    @Test
    public void setAnimationStyleNotOverrideByAnimateFromAnchor() {
        AnchoredPopupWindow popupWindow =
                createAnchorPopupWindow(/* allowNonTouchableSize= */ true);
        popupWindow.setAnimationStyle(R.style.PopupWindowAnimDropdown);
        verify(mPopupWindow).setAnimationStyle(R.style.PopupWindowAnimDropdown);

        popupWindow.setAnimateFromAnchor(true);
        popupWindow.showPopupWindow();
        // setAnimationStyle should only called once, since #setAnimateFromAnchor is no-op.
        verify(mPopupWindow, times(1)).setAnimationStyle(anyInt());
    }

    @Test
    public void testVerySmallPopupsDoNotShow() {
        when(mPopupWindow.isShowing()).thenReturn(false);
        setContentViewSize(/* width= */ 1, /* height= */ 1);

        AnchoredPopupWindow anchoredPopupWindow = createAnchorPopupWindow();
        anchoredPopupWindow.show();

        verify(mPopupWindow, never()).update(anyInt(), anyInt(), anyInt(), anyInt());
    }

    @Test
    public void testAllowVerySmallPopups() {
        when(mPopupWindow.isShowing()).thenReturn(false);
        setContentViewSize(/* width= */ 1, /* height= */ 1);

        AnchoredPopupWindow anchoredPopupWindow = createAnchorPopupWindow();
        anchoredPopupWindow.setAllowNonTouchableSize(true);
        anchoredPopupWindow.show();

        verify(mPopupWindow, times(1)).update(anyInt(), anyInt(), anyInt(), anyInt());
    }

    @Test
    public void testWebContentsRectChangesUpdatesPopup() {
        when(mPopupWindow.isShowing()).thenReturn(false);
        setContentViewSize(/* width= */ 800, /* height= */ 200);

        RectProvider anchorRectProvider = new RectProvider(new Rect(0, 0, 1000, 1000));
        RectProvider visibleWebContentsRectSupplier = new RectProvider(new Rect(0, 100, 1000, 900));
        AnchoredPopupWindow anchoredPopupWindow =
                new AnchoredPopupWindow.Builder(
                                mActivity, mView, mDrawable, () -> mContentView, anchorRectProvider)
                        .setViewportRectProvider(visibleWebContentsRectSupplier)
                        .build();

        anchoredPopupWindow.show();

        verify(mPopupWindow, times(1)).update(anyInt(), anyInt(), anyInt(), anyInt());
        clearInvocations(mPopupWindow);

        // changing the rect should retrigger popup updates.
        visibleWebContentsRectSupplier.setRect(new Rect(0, 100, 1000, 500));

        verify(mPopupWindow, times(1)).update(anyInt(), anyInt(), anyInt(), anyInt());
    }

    // This is a temporary test that used to ensure the completeness of builder migraiton.
    @Test
    public void testBuilder() {
        RectProvider anchorRectProvider = new RectProvider(new Rect(0, 0, 1000, 1000));
        RectProvider viewportRectProvider = new RectProvider(new Rect(0, 100, 1000, 900));
        PopupWindow.OnDismissListener dismissListener = mock(PopupWindow.OnDismissListener.class);
        View.OnTouchListener touchListener = mock(View.OnTouchListener.class);
        AnchoredPopupWindow.LayoutObserver layoutObserver =
                mock(AnchoredPopupWindow.LayoutObserver.class);
        when(mPopupWindow.isFocusable()).thenReturn(true);
        when(mPopupWindow.getElevation()).thenReturn(20f);

        new AnchoredPopupWindow.Builder(
                        mActivity, mView, mDrawable, () -> mContentView, anchorRectProvider)
                .setViewportRectProvider(viewportRectProvider)
                .addOnDismissListener(dismissListener)
                .setTouchInterceptor(touchListener)
                .setLayoutObserver(layoutObserver)
                .setMargin(10)
                .setMaxWidth(200)
                .setMaxHeight(400)
                .setDesiredContentSize(150, 300)
                .setPreferredVerticalOrientation(VerticalOrientation.ABOVE)
                .setPreferredHorizontalOrientation(HorizontalOrientation.CENTER)
                .setDismissOnTouchInteraction(true)
                .setVerticalOverlapAnchor(true)
                .setHorizontalOverlapAnchor(true)
                .setUpdateOrientationOnChange(true)
                .setSmartAnchorWithMaxWidth(true)
                .setAllowNonTouchableSize(true)
                .setAnimationStyle(R.style.PopupWindowAnimDropdown)
                .setAnimateFromAnchor(true)
                .setFocusable(true)
                .setElevation(20f)
                .build();

        verify(mUiWidgetFactory).createPopupWindow(any());
    }

    @Test
    public void testCustomSpecCalculatorIsCalled() {
        RectProvider anchorRectProvider = new RectProvider(new Rect(0, 0, 100, 100));

        SpecCalculator mockCalculator = mock(SpecCalculator.class);
        // Return a valid PopupSpec to prevent NullPointerException
        AnchoredPopupWindow.PopupSpec fakeSpec =
                new AnchoredPopupWindow.PopupSpec(
                        new Rect(), mock(AnchoredPopupWindow.PopupPositionParams.class));
        when(mockCalculator.getPopupWindowSpec(
                        any(),
                        any(),
                        any(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean()))
                .thenReturn(fakeSpec);

        AnchoredPopupWindow popupWindow =
                new AnchoredPopupWindow.Builder(
                                mActivity, mView, mDrawable, () -> mContentView, anchorRectProvider)
                        .setSpecCalculator(mockCalculator)
                        .build();

        popupWindow.show();

        verify(mockCalculator)
                .getPopupWindowSpec(
                        any(),
                        any(),
                        any(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean());
    }

    @Test
    public void testPopupResizesOnRotationFromPortraitToLandscape() {
        when(mPopupWindow.isShowing()).thenReturn(false);
        setContentViewSize(/* width= */ 800, /* height= */ 200);

        // Initial portrait viewport (width: 400px, height: 1000px).
        RectProvider viewportRectProvider = new RectProvider(new Rect(0, 0, 400, 1000));
        AnchoredPopupWindow popupWindow =
                new AnchoredPopupWindow.Builder(
                                mActivity,
                                mView,
                                mDrawable,
                                () -> mContentView,
                                new RectProvider(new Rect(0, 0, 100, 100)))
                        .setViewportRectProvider(viewportRectProvider)
                        .setAllowNonTouchableSize(true)
                        .setUpdateOrientationOnChange(true)
                        .setSmartAnchorWithMaxWidth(true)
                        .setMaxWidth(1000)
                        .build();

        popupWindow.show();
        when(mPopupWindow.isShowing()).thenReturn(true);
        clearInvocations(mPopupWindow);

        // Rotate to landscape: Viewport width expands from 400px -> 800px.
        viewportRectProvider.setRect(new Rect(0, 0, 800, 600));
        verify(mPopupWindow).update(anyInt(), anyInt(), eq(800), anyInt());
    }

    @Test
    public void testSetInputMethodMode_builder() {
        new AnchoredPopupWindow.Builder(
                        mActivity,
                        mView,
                        mDrawable,
                        () -> mContentView,
                        new RectProvider(new Rect(0, 0, 100, 100)))
                .setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED)
                .build();

        verify(mPopupWindow).setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
    }

    @Test
    public void testSetSoftInputMode_builder() {
        new AnchoredPopupWindow.Builder(
                        mActivity,
                        mView,
                        mDrawable,
                        () -> mContentView,
                        new RectProvider(new Rect(0, 0, 100, 100)))
                .setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING)
                .build();

        verify(mPopupWindow).setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING);
    }

    @Test
    public void testSetMaxHeight() {
        RectProvider anchorRectProvider = new RectProvider(new Rect(0, 0, 100, 100));
        RectProvider viewportRectProvider = new RectProvider(new Rect(0, 0, 1000, 1000));
        AnchoredPopupWindow popupWindow =
                new AnchoredPopupWindow.Builder(
                                mActivity, mView, mDrawable, () -> mContentView, anchorRectProvider)
                        .setViewportRectProvider(viewportRectProvider)
                        .setMaxHeight(400)
                        .build();

        popupWindow.show();
        // The content view wants to be 500px tall, but is constrained by the max height.
        assertEquals(400, mContentView.getMeasuredHeight());
    }

    private void setContentViewSize(int width, int height) {
        mContentView.setMinimumWidth(width);
        mContentView.setMinimumHeight(height);
    }

    @Test
    public void testViewBuilderReceivesThemeWrapperContext() {
        RectProvider anchorRectProvider = new RectProvider(new Rect(0, 0, 100, 100));
        AtomicReference<Context> receivedContext = new AtomicReference<>();
        AnchoredPopupWindow popup =
                new AnchoredPopupWindow.Builder(
                                mActivity,
                                mView,
                                mDrawable,
                                (context) -> {
                                    receivedContext.set(context);
                                    return mContentView;
                                },
                                anchorRectProvider)
                        .build();

        popup.show();
        assertNotNull(receivedContext.get());
        assertTrue(receivedContext.get() instanceof FillInContextThemeWrapper);
    }

    @Test
    public void testContentViewRebuiltOnShowAfterDismiss() {
        RectProvider anchorRectProvider = new RectProvider(new Rect(0, 0, 100, 100));
        AtomicInteger buildCount = new AtomicInteger();
        AnchoredPopupWindow popup =
                new AnchoredPopupWindow.Builder(
                                mActivity,
                                mView,
                                mDrawable,
                                (context) -> {
                                    buildCount.incrementAndGet();
                                    return new FrameLayout(context);
                                },
                                anchorRectProvider)
                        .build();

        popup.show();
        assertEquals(1, buildCount.get());

        popup.dismiss();
        assertNull(popup.getContentView());

        popup.show();
        assertEquals(2, buildCount.get());
        assertNotNull(popup.getContentView());
    }

    @Test
    public void testViewBuilderIncompatibleActivityContextAsserts() {
        Activity otherActivity = Robolectric.buildActivity(Activity.class).setup().get();
        try {
            RectProvider anchorRectProvider = new RectProvider(new Rect(0, 0, 100, 100));
            AnchoredPopupWindow popup =
                    new AnchoredPopupWindow.Builder(
                                    mActivity,
                                    mView,
                                    mDrawable,
                                    (unused) -> new FrameLayout(otherActivity),
                                    anchorRectProvider)
                            .build();

            AssertionError error = Assert.assertThrows(AssertionError.class, popup::show);
            assertTrue(
                    error.getMessage()
                            .contains("Popup contentView context is not from the same Activity"));
        } finally {
            otherActivity.finish();
        }
    }

    @Test
    public void testViewBuilderNonActivityContextDoesNotAssert() {
        RectProvider anchorRectProvider = new RectProvider(new Rect(0, 0, 100, 100));
        AnchoredPopupWindow popup =
                new AnchoredPopupWindow.Builder(
                                mActivity,
                                mView,
                                mDrawable,
                                (unused) -> new FrameLayout(ContextUtils.getApplicationContext()),
                                anchorRectProvider)
                        .build();

        popup.show();
        assertNotNull(popup.getContentView());
    }

    @Test
    public void testDismissOnScreenSizeChange_detachesOnExternalDismiss() {
        View rootView = mView.getRootView();
        AnchoredPopupWindow popup = createAnchorPopupWindow(/* allowNonTouchableSize= */ true);
        popup.setDismissOnScreenSizeChange(true);

        popup.show();
        rootView.layout(0, 0, rootView.getWidth() / 2, rootView.getHeight() / 2);
        verify(mPopupWindow).dismiss();

        clearInvocations(mPopupWindow);
        popup.show();
        popup.onDismissForTesting(/* byInsideTouch= */ false);
        rootView.layout(0, 0, rootView.getWidth() / 2, rootView.getHeight() / 2);
        verify(mPopupWindow, never()).dismiss();
    }

    @Test
    public void testShow_BadTokenExceptionDismissesAndStopsObserving() {
        RectProvider anchorRectProvider = new RectProvider(new Rect(0, 100, 100, 150));
        AnchoredPopupWindow popupWindow =
                createPopupWithDismissLifecycle(
                        new AtomicBoolean(true),
                        anchorRectProvider,
                        /* updateOrientationOnChange= */ false);

        popupWindow.show();

        assertFalse(popupWindow.isShowing());
        verify(mClientDismissListener, never()).onDismiss();
        verify(mPopupWindow).dismiss();

        clearInvocations(mPopupWindow);
        anchorRectProvider.setRect(new Rect(0, 200, 100, 250));
        verify(mPopupWindow, never()).update(anyInt(), anyInt(), anyInt(), anyInt());

        ShadowLooper.runUiThreadTasks();
        verify(mClientDismissListener, times(1)).onDismiss();
    }

    @Test
    public void testShow_BadTokenExceptionThenDismissBeforeLooper_notifiesSynchronouslyOnce() {
        RectProvider anchorRectProvider = new RectProvider(new Rect(0, 100, 100, 150));
        AnchoredPopupWindow popupWindow =
                createPopupWithDismissLifecycle(
                        new AtomicBoolean(true),
                        anchorRectProvider,
                        /* updateOrientationOnChange= */ false);

        popupWindow.show();
        verify(mClientDismissListener, never()).onDismiss();

        popupWindow.dismiss();
        verify(mClientDismissListener, times(1)).onDismiss();

        ShadowLooper.runUiThreadTasks();
        verify(mClientDismissListener, times(1)).onDismiss();
    }

    @Test
    public void testShow_BadTokenExceptionThenReshowAndDismiss_notifiesOnce() {
        AtomicBoolean throwOnShowAtLocation = new AtomicBoolean(true);
        RectProvider anchorRectProvider = new RectProvider(new Rect(0, 100, 100, 150));
        AnchoredPopupWindow popupWindow =
                createPopupWithDismissLifecycle(
                        throwOnShowAtLocation,
                        anchorRectProvider,
                        /* updateOrientationOnChange= */ false);

        popupWindow.show();
        assertFalse(popupWindow.isShowing());
        verify(mClientDismissListener, never()).onDismiss();

        throwOnShowAtLocation.set(false);
        popupWindow.show();
        assertTrue(popupWindow.isShowing());

        ShadowLooper.runUiThreadTasks();
        verify(mClientDismissListener, never()).onDismiss();

        popupWindow.dismiss();
        assertFalse(popupWindow.isShowing());

        ShadowLooper.runUiThreadTasks();
        verify(mClientDismissListener, times(1)).onDismiss();
    }

    @Test
    public void testUpdatePopupLayout_BadTokenExceptionOnRepositionDismisses() {
        AtomicBoolean throwOnShowAtLocation = new AtomicBoolean(false);
        setContentViewSize(/* width= */ 200, /* height= */ 200);
        RectProvider anchorRectProvider = new RectProvider(new Rect(0, 100, 100, 150));
        AnchoredPopupWindow popupWindow =
                createPopupWithDismissLifecycle(
                        throwOnShowAtLocation,
                        anchorRectProvider,
                        /* updateOrientationOnChange= */ true);

        popupWindow.show();
        assertTrue(popupWindow.isShowing());
        clearInvocations(mPopupWindow);

        // Next showAtLocation throws BadTokenException; moving anchor near bottom flips
        // isPositionBelow from true to false, forcing dismiss + re-show in updatePopupLayout().
        throwOnShowAtLocation.set(true);
        anchorRectProvider.setRect(new Rect(0, 800, 100, 850));

        assertFalse(popupWindow.isShowing());
        verify(mClientDismissListener, never()).onDismiss();
        verify(mPopupWindow, never()).update(anyInt(), anyInt(), anyInt(), anyInt());

        anchorRectProvider.setRect(new Rect(0, 700, 100, 750));
        verify(mPopupWindow, never()).update(anyInt(), anyInt(), anyInt(), anyInt());

        ShadowLooper.runUiThreadTasks();
        verify(mClientDismissListener, times(1)).onDismiss();
    }

    private AnchoredPopupWindow createPopupWithDismissLifecycle(
            AtomicBoolean throwOnShowAtLocation,
            RectProvider anchorRectProvider,
            boolean updateOrientationOnChange) {
        AtomicBoolean isShowing = new AtomicBoolean(false);
        AtomicReference<PopupWindow.OnDismissListener> capturedDismissListener =
                new AtomicReference<>();
        doAnswer(
                        invocation -> {
                            capturedDismissListener.set(invocation.getArgument(0));
                            return null;
                        })
                .when(mPopupWindow)
                .setOnDismissListener(any());
        when(mPopupWindow.isShowing()).thenAnswer(_ -> isShowing.get());
        doAnswer(
                        _ -> {
                            // AOSP PopupWindow.showAtLocation sets mIsShowing = true before
                            // WindowManagerGlobal.addView throws BadTokenException.
                            isShowing.set(true);
                            if (throwOnShowAtLocation.get()) {
                                throw new WindowManager.BadTokenException();
                            }
                            return null;
                        })
                .when(mPopupWindow)
                .showAtLocation(any(View.class), anyInt(), anyInt(), anyInt());
        doAnswer(
                        _ -> {
                            if (isShowing.compareAndSet(true, false)
                                    && capturedDismissListener.get() != null) {
                                capturedDismissListener.get().onDismiss();
                            }
                            return null;
                        })
                .when(mPopupWindow)
                .dismiss();

        return new AnchoredPopupWindow.Builder(
                        mActivity, mView, mDrawable, () -> mContentView, anchorRectProvider)
                .setViewportRectProvider(new RectProvider(new Rect(0, 0, 1000, 1000)))
                .setUpdateOrientationOnChange(updateOrientationOnChange)
                .addOnDismissListener(mClientDismissListener)
                .build();
    }

    private AnchoredPopupWindow createAnchorPopupWindow() {
        return createAnchorPopupWindow(/* allowNonTouchableSize= */ false);
    }

    private AnchoredPopupWindow createAnchorPopupWindow(boolean allowNonTouchableSize) {
        RectProvider provider = new RectProvider(new Rect(0, 0, 0, 0));
        AnchoredPopupWindow popup =
                new AnchoredPopupWindow.Builder(
                                mActivity, mView, mDrawable, () -> mContentView, provider)
                        .build();
        popup.setAllowNonTouchableSize(allowNonTouchableSize);
        return popup;
    }
}
