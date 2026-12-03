// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.toolbar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import android.content.Context;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.OnLayoutChangeListener;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.coordinatorlayout.widget.CoordinatorLayout;
import androidx.coordinatorlayout.widget.CoordinatorLayout.LayoutParams;
import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsAnimationCompat;
import androidx.core.view.WindowInsetsAnimationCompat.BoundsCompat;
import androidx.core.view.WindowInsetsCompat;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.browser_controls.BrowserControlsSizer;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.omnibox.LocationBar;
import org.chromium.chrome.browser.toolbar.MiniOriginBarController.MiniOriginState;
import org.chromium.chrome.browser.toolbar.MiniOriginBarController.MiniOriginWindowInsetsAnimationListener;
import org.chromium.chrome.browser.toolbar.ToolbarPositionControllerTest.FakeKeyboardVisibilityDelegate;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.ContentPriority;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.widget.TouchEventObserver;
import org.chromium.content.browser.input.ImeAdapterImpl;
import org.chromium.content.browser.webcontents.WebContentsImpl;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.insets.InsetObserver;

import java.util.Collections;
import java.util.function.BooleanSupplier;

@RunWith(BaseRobolectricTestRunner.class)
public class MiniOriginBarControllerTest {

    private static final int CONTROL_CONTAINER_WIDTH = 400;
    private static final int FULL_TOOLBAR_HEIGHT = 56;
    private static final float DELTA = 0.0001f;
    @Rule public MockitoRule mMockitoJUnit = MockitoJUnit.rule();

    @Mock private ControlContainer mControlContainer;
    @Mock private LocationBar mLocationBar;
    @Mock private BrowserControlsSizer mBrowserControlsSizer;
    @Mock private InsetObserver mInsetObserver;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private BottomSheetContent mBottomSheetContent;
    @Mock private WebContentsImpl mWebContents;
    @Mock private ImeAdapterImpl mImeAdapter;
    @Captor ArgumentCaptor<TouchEventObserver> mTouchEventObserverCaptor;
    @Captor private ArgumentCaptor<BottomSheetObserver> mBottomSheetObserverCaptor;

    private Context mContext;
    private FrameLayout mLocationBarView;
    private View mControlContainerView;
    private final CoordinatorLayout.LayoutParams mControlContainerLayoutParams =
            new LayoutParams(CONTROL_CONTAINER_WIDTH, 120);
    private final FrameLayout.LayoutParams mLocationBarLayoutParams =
            new FrameLayout.LayoutParams(200, 100, Gravity.TOP);
    private final FormFieldFocusedSupplier mIsFormFieldFocused = new FormFieldFocusedSupplier();
    private final FakeKeyboardVisibilityDelegate mKeyboardVisibilityDelegate =
            new FakeKeyboardVisibilityDelegate();
    private MiniOriginBarController mMiniOriginBarController;
    private final SettableNonNullObservableSupplier<Boolean> mSuppressToolbarSceneLayerSupplier =
            ObservableSuppliers.createNonNull(false);
    SettableNonNullObservableSupplier<Integer> mControlContainerTranslationSupplier =
            ObservableSuppliers.createNonNull(0);

    private final SettableNonNullObservableSupplier<Boolean> mIsKeyboardAccessorySheetShowing =
            ObservableSuppliers.createNonNull(false);

    private final WindowInsetsAnimationCompat mImeAnimation =
            new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 160);
    private final WindowInsetsAnimationCompat mNonImeAnimation =
            new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.systemBars(), null, 160);
    private boolean mOmniboxFocused;
    private final BooleanSupplier mIsOmniboxFocusedSupplier = () -> mOmniboxFocused;

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        mLocationBarView = new FrameLayout(mContext);
        mLocationBarView.setLayoutParams(mLocationBarLayoutParams);
        mControlContainerView = new View(mContext);
        mControlContainerView.layout(0, 0, CONTROL_CONTAINER_WIDTH, 120);
        mControlContainerLayoutParams.gravity = Gravity.TOP;
        doReturn(ControlsPosition.TOP).when(mBrowserControlsSizer).getControlsPosition();
        doReturn(mControlContainerLayoutParams).when(mControlContainer).mutateLayoutParams();
        doReturn(mLocationBarView).when(mLocationBar).getContainerView();
        doReturn(mControlContainerView).when(mControlContainer).getView();
        doReturn(FULL_TOOLBAR_HEIGHT).when(mControlContainer).getToolbarHeight();
        doReturn(mImeAdapter).when(mWebContents).getOrSetUserData(eq(ImeAdapterImpl.class), any());
        mIsFormFieldFocused.onWebContentsChanged(mWebContents);
        mMiniOriginBarController = createMiniOriginBarController();
        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
    }

    private MiniOriginBarController createMiniOriginBarController() {
        return new MiniOriginBarController(
                mLocationBar,
                mIsFormFieldFocused,
                mBottomSheetController,
                mKeyboardVisibilityDelegate,
                mContext,
                mControlContainer,
                mSuppressToolbarSceneLayerSupplier,
                mBrowserControlsSizer,
                mInsetObserver,
                mControlContainerTranslationSupplier,
                mIsKeyboardAccessorySheetShowing,
                mIsOmniboxFocusedSupplier);
    }

    @Test
    public void testUpdateMiniOriginBarState() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);

        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        verify(mLocationBar, never()).setShowOriginOnly(anyBoolean());

        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        verify(mLocationBar).setShowOriginOnly(true);
        verify(mLocationBar).setUrlBarUsesSmallText(true);
        verify(mLocationBar).setMiniOriginMode(true);
        CoordinatorLayout.LayoutParams miniLayoutParams =
                (CoordinatorLayout.LayoutParams) mLocationBarView.getLayoutParams();
        assertEquals(Gravity.CENTER_VERTICAL, miniLayoutParams.gravity);
        assertEquals(ViewGroup.LayoutParams.WRAP_CONTENT, miniLayoutParams.width);

        final int miniOriginBarHeight =
                mContext.getResources().getDimensionPixelSize(R.dimen.mini_origin_bar_height);
        final int hairlineHeight =
                mContext.getResources().getDimensionPixelSize(R.dimen.toolbar_hairline_height);
        assertEquals(miniOriginBarHeight, miniLayoutParams.height);
        assertEquals(miniOriginBarHeight + hairlineHeight, mControlContainerLayoutParams.height);
        verify(mControlContainer).doSynchronousLayout(false);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        clearInvocations(mControlContainer);
        mKeyboardVisibilityDelegate.setVisibilityForTests(false);
        verify(mLocationBar).setShowOriginOnly(false);
        verify(mLocationBar).setUrlBarUsesSmallText(false);
        verify(mLocationBar).setMiniOriginMode(false);
        assertEquals(LayoutParams.WRAP_CONTENT, mControlContainerLayoutParams.height);
        verify(mControlContainer).doSynchronousLayout(false);
        assertSame(mLocationBarLayoutParams, mLocationBarView.getLayoutParams());
        assertEquals(Gravity.TOP, mLocationBarLayoutParams.gravity);
        assertEquals(MiniOriginState.READY, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testUpdateMiniOriginBarState_CobrowseSheet() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);

        doReturn(mBottomSheetContent).when(mBottomSheetController).getCurrentSheetContent();
        doReturn(ContentPriority.COBROWSE).when(mBottomSheetContent).getPriority();
        doReturn(SheetState.HALF).when(mBottomSheetController).getSheetState();

        mBottomSheetObserverCaptor.getValue().onSheetStateChanged(SheetState.HALF, 0);

        mIsFormFieldFocused.onNodeAttributeUpdated(false, false);
        verify(mLocationBar, never()).setShowOriginOnly(anyBoolean());

        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        verify(mLocationBar).setShowOriginOnly(true);
        verify(mLocationBar).setUrlBarUsesSmallText(true);
        verify(mLocationBar).setMiniOriginMode(true);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testUpdateMiniOriginBarState_CobrowseSheet_PeekingOrHidden() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);

        doReturn(mBottomSheetContent).when(mBottomSheetController).getCurrentSheetContent();
        doReturn(ContentPriority.COBROWSE).when(mBottomSheetContent).getPriority();
        doReturn(SheetState.PEEK).when(mBottomSheetController).getSheetState();

        mBottomSheetObserverCaptor.getValue().onSheetStateChanged(SheetState.PEEK, 0);

        mIsFormFieldFocused.onNodeAttributeUpdated(false, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        assertEquals(
                MiniOriginState.NOT_READY, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testUpdateMiniOriginBarState_CobrowseSheet_DynamicTransition() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);

        doReturn(mBottomSheetContent).when(mBottomSheetController).getCurrentSheetContent();
        doReturn(ContentPriority.COBROWSE).when(mBottomSheetContent).getPriority();
        doReturn(SheetState.HALF).when(mBottomSheetController).getSheetState();

        mBottomSheetObserverCaptor.getValue().onSheetStateChanged(SheetState.HALF, 0);

        mIsFormFieldFocused.onNodeAttributeUpdated(false, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        // Transition to PEEK state
        doReturn(SheetState.PEEK).when(mBottomSheetController).getSheetState();
        mBottomSheetObserverCaptor.getValue().onSheetStateChanged(SheetState.PEEK, 0);

        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        mKeyboardVisibilityDelegate.setVisibilityForTests(false);
        assertEquals(
                MiniOriginState.NOT_READY, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testFormFieldFocusLostFromShowing() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        mIsFormFieldFocused.onNodeAttributeUpdated(false, false);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        mKeyboardVisibilityDelegate.setVisibilityForTests(false);
        assertEquals(
                MiniOriginState.NOT_READY, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testDestroy() {
        assertEquals(1, shadowOf(mControlContainerView).getOnLayoutChangeListeners().size());
        assertEquals(1, shadowOf(mLocationBarView).getOnLayoutChangeListeners().size());

        mMiniOriginBarController.destroy();
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        verify(mLocationBar, never()).setShowOriginOnly(true);
        assertEquals(0, shadowOf(mControlContainerView).getOnLayoutChangeListeners().size());
        assertEquals(0, shadowOf(mLocationBarView).getOnLayoutChangeListeners().size());
    }

    @Test
    public void testDestroy_afterLocationBarDestroyed() {
        assertEquals(1, shadowOf(mLocationBarView).getOnLayoutChangeListeners().size());

        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        // LocationBarCoordinator.destroy() clears its container view reference before
        // MiniOriginBarController.destroy() runs in ToolbarManager.destroy().
        doReturn(null).when(mLocationBar).getContainerView();

        // A width change in the teardown gap must not NPE via mLocationBar.getContainerView().
        mLocationBarView.layout(0, 0, 200, 50);

        mMiniOriginBarController.destroy();
        assertEquals(0, shadowOf(mLocationBarView).getOnLayoutChangeListeners().size());
    }

    @Test
    public void testTouchEventHidesKeyboard() {
        verify(mControlContainer).addTouchEventObserver(mTouchEventObserverCaptor.capture());
        MotionEvent clickEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0);

        TouchEventObserver observer = mTouchEventObserverCaptor.getValue();
        assertFalse(observer.onInterceptTouchEvent(clickEvent));

        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);

        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        verify(mLocationBar).setShowOriginOnly(true);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        assertTrue(observer.onInterceptTouchEvent(clickEvent));
        verify(mImeAdapter).resetAndHideKeyboard();
    }

    @Test
    public void testFormFieldFocusWithOmniboxFocused() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        mOmniboxFocused = true;
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        assertEquals(
                MiniOriginState.NOT_READY, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testAnimateWithKeyboard_notReadyForAnimation() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        final MiniOriginWindowInsetsAnimationListener animationListener =
                mMiniOriginBarController.getAnimationListenerForTesting();
        final BoundsCompat bounds = new BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, 40));

        animationListener.onPrepare(mImeAnimation);
        animationListener.onStart(mImeAnimation, bounds);
        assertEquals(
                MiniOriginState.NOT_READY, mMiniOriginBarController.getCurrentStateForTesting());

        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        animationListener.onPrepare(mImeAnimation);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        animationListener.onStart(mImeAnimation, bounds);
        assertEquals(
                MiniOriginState.ANIMATING, mMiniOriginBarController.getCurrentStateForTesting());

        animationListener.onEnd(mImeAnimation);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
        mIsKeyboardAccessorySheetShowing.set(true);
        assertEquals(
                MiniOriginState.SHOWING_WITH_ACCESSORY_SHEET,
                mMiniOriginBarController.getCurrentStateForTesting());

        animationListener.onPrepare(mImeAnimation);
        assertEquals(
                MiniOriginState.SHOWING_WITH_ACCESSORY_SHEET,
                mMiniOriginBarController.getCurrentStateForTesting());

        mIsKeyboardAccessorySheetShowing.set(false);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testSkipAnimation() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
        assertEquals(
                MiniOriginBarController.LOCATION_BAR_FINAL_SCALE,
                mLocationBarView.getScaleX(),
                DELTA);
        assertEquals(
                MiniOriginBarController.LOCATION_BAR_FINAL_SCALE,
                mLocationBarView.getScaleY(),
                DELTA);
    }

    @Test
    public void testAnimateWithKeyboard() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);

        final MiniOriginWindowInsetsAnimationListener animationListener =
                mMiniOriginBarController.getAnimationListenerForTesting();
        final int finalKeyboardHeight = 100;
        final BoundsCompat bounds =
                new BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, finalKeyboardHeight));

        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);

        final int locationBarStartPosition = 50;
        mLocationBarLayoutParams.leftMargin = locationBarStartPosition;
        final int locationBarMiniWidth = 100;
        mLocationBarView.setMinimumWidth(locationBarMiniWidth);
        // Preset a non-default pivot so that asserting the pivot is meaningful.
        mLocationBarView.setPivotX(7f);
        float finalLocationBarWidth =
                locationBarMiniWidth * MiniOriginBarController.LOCATION_BAR_FINAL_SCALE;
        final float finalX = (CONTROL_CONTAINER_WIDTH - finalLocationBarWidth) / 2;
        final float positionDelta = finalX - locationBarStartPosition;
        // The url bar height is smaller than the total height of the mobar due to vertical
        // margin.
        final float urlBarHeight =
                mContext.getResources().getDimensionPixelSize(R.dimen.mini_origin_bar_height) - 6;
        doReturn(urlBarHeight).when(mLocationBar).getUrlBarHeight();

        animationListener.onPrepare(mImeAnimation);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        animationListener.onStart(mImeAnimation, bounds);
        assertEquals(
                MiniOriginState.ANIMATING, mMiniOriginBarController.getCurrentStateForTesting());

        int currentKeyboardHeight = 10;
        final int systemBarsHeight = 13;
        WindowInsetsCompat.Builder insetsBuilder =
                new WindowInsetsCompat.Builder()
                        .setInsets(
                                WindowInsetsCompat.Type.ime(),
                                Insets.of(0, 0, 0, currentKeyboardHeight))
                        .setInsets(
                                WindowInsetsCompat.Type.systemBars(),
                                Insets.of(0, 0, 0, systemBarsHeight));
        WindowInsetsCompat insets = insetsBuilder.build();

        mImeAnimation.setFraction(0.1f);
        animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
        assertEquals(
                finalKeyboardHeight - currentKeyboardHeight,
                (int) mControlContainerTranslationSupplier.get());
        assertLocationBarTransform(
                locationBarStartPosition + mImeAnimation.getFraction() * positionDelta,
                1.0f
                        - mImeAnimation.getFraction()
                                / MiniOriginBarController.LOCATION_BAR_SCALE_DENOMINATOR);
        assertEquals(urlBarHeight / 2, mLocationBarView.getPivotY(), DELTA);
        assertEquals(0.0f, mLocationBarView.getPivotX(), DELTA);

        currentKeyboardHeight = 40;
        insets =
                insetsBuilder
                        .setInsets(
                                WindowInsetsCompat.Type.ime(),
                                Insets.of(0, 0, 0, currentKeyboardHeight))
                        .build();
        mImeAnimation.setFraction(0.4f);
        animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
        assertEquals(
                finalKeyboardHeight - currentKeyboardHeight,
                (int) mControlContainerTranslationSupplier.get());
        assertLocationBarTransform(
                locationBarStartPosition + mImeAnimation.getFraction() * positionDelta,
                1.0f
                        - mImeAnimation.getFraction()
                                / MiniOriginBarController.LOCATION_BAR_SCALE_DENOMINATOR);

        currentKeyboardHeight = 90;
        insets =
                insetsBuilder
                        .setInsets(
                                WindowInsetsCompat.Type.ime(),
                                Insets.of(0, 0, 0, currentKeyboardHeight))
                        .build();
        mImeAnimation.setFraction(0.9f);
        animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
        assertEquals(
                finalKeyboardHeight - currentKeyboardHeight,
                (int) mControlContainerTranslationSupplier.get());
        assertLocationBarTransform(
                locationBarStartPosition + mImeAnimation.getFraction() * positionDelta,
                1.0f
                        - mImeAnimation.getFraction()
                                / MiniOriginBarController.LOCATION_BAR_SCALE_DENOMINATOR);

        animationListener.onEnd(mImeAnimation);
        assertEquals(0, (int) mControlContainerTranslationSupplier.get());
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
        assertLocationBarTransform(
                locationBarStartPosition + positionDelta,
                MiniOriginBarController.LOCATION_BAR_FINAL_SCALE);

        // Simulate hiding the keyboard
        mKeyboardVisibilityDelegate.setVisibilityForTests(false);

        animationListener.onPrepare(mImeAnimation);
        animationListener.onStart(mImeAnimation, bounds);
        assertEquals(
                MiniOriginState.ANIMATING, mMiniOriginBarController.getCurrentStateForTesting());
        mImeAnimation.setFraction(0.1f);
        animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
        assertEquals(
                -currentKeyboardHeight + systemBarsHeight,
                (int) mControlContainerTranslationSupplier.get());
        assertLocationBarTransform(
                locationBarStartPosition + (1.0f - mImeAnimation.getFraction()) * positionDelta,
                1.0f
                        - (1.0f - mImeAnimation.getFraction())
                                / MiniOriginBarController.LOCATION_BAR_SCALE_DENOMINATOR);

        currentKeyboardHeight = 45;
        insets =
                insetsBuilder
                        .setInsets(
                                WindowInsetsCompat.Type.ime(),
                                Insets.of(0, 0, 0, currentKeyboardHeight))
                        .build();
        mImeAnimation.setFraction(0.6f);
        animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
        assertEquals(
                -currentKeyboardHeight + systemBarsHeight,
                (int) mControlContainerTranslationSupplier.get());
        assertLocationBarTransform(
                locationBarStartPosition + (1.0f - mImeAnimation.getFraction()) * positionDelta,
                1.0f
                        - (1.0f - mImeAnimation.getFraction())
                                / MiniOriginBarController.LOCATION_BAR_SCALE_DENOMINATOR);

        animationListener.onEnd(mImeAnimation);
        assertEquals(MiniOriginState.READY, mMiniOriginBarController.getCurrentStateForTesting());
        assertEquals(0, (int) mControlContainerTranslationSupplier.get());
        assertLocationBarTransform(0.0f, 1.0f);
    }

    @Test
    public void testAnimateWithKeyboard_RTL() {
        LocalizationUtils.setRtlForTesting(true);
        try {
            doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
            mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);

            final MiniOriginWindowInsetsAnimationListener animationListener =
                    mMiniOriginBarController.getAnimationListenerForTesting();
            final int finalKeyboardHeight = 100;
            final BoundsCompat bounds =
                    new BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, finalKeyboardHeight));

            mIsFormFieldFocused.onNodeAttributeUpdated(true, false);

            final int locationBarStartPosition = 50; // leftMargin
            final int rightMargin = 50;
            mLocationBarLayoutParams.leftMargin = locationBarStartPosition;
            mLocationBarLayoutParams.rightMargin = rightMargin;

            final int locationBarMiniWidth = 100;
            mLocationBarView.setMinimumWidth(locationBarMiniWidth);

            float finalLocationBarWidth =
                    locationBarMiniWidth * MiniOriginBarController.LOCATION_BAR_FINAL_SCALE;

            // Calculate RTL specific coordinates and translations
            float baseLayoutLeftX = CONTROL_CONTAINER_WIDTH - locationBarMiniWidth;
            float targetAbsoluteLeftX = (CONTROL_CONTAINER_WIDTH - finalLocationBarWidth) / 2f;

            final float startX = locationBarStartPosition - baseLayoutLeftX;
            final float finalTranslationX = targetAbsoluteLeftX - baseLayoutLeftX;
            final float positionDelta = finalTranslationX - startX;

            // The url bar height is smaller than the total height of the mobar due to vertical
            // margin.
            final float urlBarHeight =
                    mContext.getResources().getDimensionPixelSize(R.dimen.mini_origin_bar_height)
                            - 6;
            doReturn(urlBarHeight).when(mLocationBar).getUrlBarHeight();

            animationListener.onPrepare(mImeAnimation);
            mKeyboardVisibilityDelegate.setVisibilityForTests(true);
            animationListener.onStart(mImeAnimation, bounds);
            assertEquals(
                    MiniOriginState.ANIMATING,
                    mMiniOriginBarController.getCurrentStateForTesting());

            int currentKeyboardHeight = 10;
            final int systemBarsHeight = 13;
            WindowInsetsCompat.Builder insetsBuilder =
                    new WindowInsetsCompat.Builder()
                            .setInsets(
                                    WindowInsetsCompat.Type.ime(),
                                    Insets.of(0, 0, 0, currentKeyboardHeight))
                            .setInsets(
                                    WindowInsetsCompat.Type.systemBars(),
                                    Insets.of(0, 0, 0, systemBarsHeight));
            WindowInsetsCompat insets = insetsBuilder.build();

            // --- PROGRESS 0.1 ---
            mImeAnimation.setFraction(0.1f);
            animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
            assertEquals(
                    finalKeyboardHeight - currentKeyboardHeight,
                    (int) mControlContainerTranslationSupplier.get());
            assertLocationBarTransform(
                    startX + mImeAnimation.getFraction() * positionDelta,
                    1.0f
                            - mImeAnimation.getFraction()
                                    / MiniOriginBarController.LOCATION_BAR_SCALE_DENOMINATOR);
            assertEquals(urlBarHeight / 2, mLocationBarView.getPivotY(), DELTA);

            // --- PROGRESS 0.4 ---
            currentKeyboardHeight = 40;
            insets =
                    insetsBuilder
                            .setInsets(
                                    WindowInsetsCompat.Type.ime(),
                                    Insets.of(0, 0, 0, currentKeyboardHeight))
                            .build();
            mImeAnimation.setFraction(0.4f);
            animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
            assertEquals(
                    finalKeyboardHeight - currentKeyboardHeight,
                    (int) mControlContainerTranslationSupplier.get());
            assertLocationBarTransform(
                    startX + mImeAnimation.getFraction() * positionDelta,
                    1.0f
                            - mImeAnimation.getFraction()
                                    / MiniOriginBarController.LOCATION_BAR_SCALE_DENOMINATOR);

            // --- PROGRESS 0.9 ---
            currentKeyboardHeight = 90;
            insets =
                    insetsBuilder
                            .setInsets(
                                    WindowInsetsCompat.Type.ime(),
                                    Insets.of(0, 0, 0, currentKeyboardHeight))
                            .build();
            mImeAnimation.setFraction(0.9f);
            animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
            assertEquals(
                    finalKeyboardHeight - currentKeyboardHeight,
                    (int) mControlContainerTranslationSupplier.get());
            assertLocationBarTransform(
                    startX + mImeAnimation.getFraction() * positionDelta,
                    1.0f
                            - mImeAnimation.getFraction()
                                    / MiniOriginBarController.LOCATION_BAR_SCALE_DENOMINATOR);

            // --- END ---
            animationListener.onEnd(mImeAnimation);
            assertEquals(0, (int) mControlContainerTranslationSupplier.get());
            assertEquals(
                    MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
            assertLocationBarTransform(
                    startX + positionDelta, MiniOriginBarController.LOCATION_BAR_FINAL_SCALE);

            // --- Simulate hiding the keyboard ---
            mKeyboardVisibilityDelegate.setVisibilityForTests(false);

            animationListener.onPrepare(mImeAnimation);
            animationListener.onStart(mImeAnimation, bounds);
            assertEquals(
                    MiniOriginState.ANIMATING,
                    mMiniOriginBarController.getCurrentStateForTesting());

            // --- HIDE PROGRESS 0.1 ---
            mImeAnimation.setFraction(0.1f);
            animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
            assertEquals(
                    -currentKeyboardHeight + systemBarsHeight,
                    (int) mControlContainerTranslationSupplier.get());
            assertLocationBarTransform(
                    startX + (1.0f - mImeAnimation.getFraction()) * positionDelta,
                    1.0f
                            - (1.0f - mImeAnimation.getFraction())
                                    / MiniOriginBarController.LOCATION_BAR_SCALE_DENOMINATOR);

            // --- HIDE PROGRESS 0.6 ---
            currentKeyboardHeight = 45;
            insets =
                    insetsBuilder
                            .setInsets(
                                    WindowInsetsCompat.Type.ime(),
                                    Insets.of(0, 0, 0, currentKeyboardHeight))
                            .build();
            mImeAnimation.setFraction(0.6f);
            animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
            assertEquals(
                    -currentKeyboardHeight + systemBarsHeight,
                    (int) mControlContainerTranslationSupplier.get());
            assertLocationBarTransform(
                    startX + (1.0f - mImeAnimation.getFraction()) * positionDelta,
                    1.0f
                            - (1.0f - mImeAnimation.getFraction())
                                    / MiniOriginBarController.LOCATION_BAR_SCALE_DENOMINATOR);

            // --- HIDE END ---
            animationListener.onEnd(mImeAnimation);
            assertEquals(
                    MiniOriginState.READY, mMiniOriginBarController.getCurrentStateForTesting());
            assertEquals(0, (int) mControlContainerTranslationSupplier.get());
            assertLocationBarTransform(0.0f, 1.0f);

        } finally {
            // Ensure we reset the RTL state so other tests are not affected
            LocalizationUtils.setRtlForTesting(false);
        }
    }

    @Test
    public void testAnimateWithKeyboard_animationWithZeroMaxHeight() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        final MiniOriginWindowInsetsAnimationListener animationListener =
                mMiniOriginBarController.getAnimationListenerForTesting();

        final BoundsCompat bounds = new BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, 0));

        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);

        animationListener.onPrepare(mImeAnimation);
        animationListener.onStart(mImeAnimation, bounds);
        assertEquals(MiniOriginState.READY, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testLoseFormFocusDuringAnimation() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        final MiniOriginWindowInsetsAnimationListener animationListener =
                mMiniOriginBarController.getAnimationListenerForTesting();
        final BoundsCompat bounds = new BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, 100));

        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);

        animationListener.onPrepare(mImeAnimation);
        animationListener.onStart(mImeAnimation, bounds);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        assertEquals(
                MiniOriginState.ANIMATING, mMiniOriginBarController.getCurrentStateForTesting());

        mIsFormFieldFocused.onNodeAttributeUpdated(false, false);
        assertEquals(
                MiniOriginState.NOT_READY, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testAnimateWithKeyboard_animationFinishesInStartingState() {
        // Predictive back gestures can cause an IME hide animation to run but finish with the IME
        // still showing if the gesture is cancelled.

        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        final MiniOriginWindowInsetsAnimationListener animationListener =
                mMiniOriginBarController.getAnimationListenerForTesting();

        final int finalKeyboardHeight = 100;
        final BoundsCompat bounds =
                new BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, finalKeyboardHeight));

        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);

        animationListener.onPrepare(mImeAnimation);
        animationListener.onStart(mImeAnimation, bounds);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        assertEquals(
                MiniOriginState.ANIMATING, mMiniOriginBarController.getCurrentStateForTesting());

        animationListener.onEnd(mImeAnimation);
        assertEquals(0, (int) mControlContainerTranslationSupplier.get());
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        // Simulate the beginning of an animation hiding the keyboard

        animationListener.onPrepare(mImeAnimation);
        assertEquals(
                MiniOriginState.ANIMATING, mMiniOriginBarController.getCurrentStateForTesting());

        mKeyboardVisibilityDelegate.setVisibilityForTests(false);
        animationListener.onStart(mImeAnimation, bounds);

        int currentKeyboardHeight = 90;
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(
                                WindowInsetsCompat.Type.ime(),
                                Insets.of(0, 0, 0, currentKeyboardHeight))
                        .build();
        animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
        assertEquals(-currentKeyboardHeight, (int) mControlContainerTranslationSupplier.get());

        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        animationListener.onEnd(mImeAnimation);
        assertEquals(0, (int) mControlContainerTranslationSupplier.get());
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testAnimateWithKeyboard_endEarly() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        final MiniOriginWindowInsetsAnimationListener animationListener =
                mMiniOriginBarController.getAnimationListenerForTesting();

        final int finalKeyboardHeight = 100;
        final BoundsCompat bounds =
                new BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, finalKeyboardHeight));
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);

        animationListener.onPrepare(mImeAnimation);
        animationListener.onStart(mImeAnimation, bounds);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        animationListener.onEnd(mImeAnimation);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
        assertEquals(
                MiniOriginBarController.LOCATION_BAR_FINAL_SCALE,
                mLocationBarView.getScaleX(),
                DELTA);

        // Simulate the beginning of an animation hiding the keyboard
        animationListener.onPrepare(mImeAnimation);
        mKeyboardVisibilityDelegate.setVisibilityForTests(false);
        animationListener.onStart(mImeAnimation, bounds);

        final int miniOriginBarHeight =
                mContext.getResources().getDimensionPixelSize(R.dimen.mini_origin_bar_height);
        int currentKeyboardHeight = FULL_TOOLBAR_HEIGHT - miniOriginBarHeight;
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(
                                WindowInsetsCompat.Type.ime(),
                                Insets.of(0, 0, 0, currentKeyboardHeight))
                        .build();
        animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));

        assertEquals(MiniOriginState.READY, mMiniOriginBarController.getCurrentStateForTesting());
        assertEquals(0, (int) mControlContainerTranslationSupplier.get());
        assertEquals(1.0f, mLocationBarView.getScaleX(), DELTA);
        assertEquals(1.0f, mLocationBarView.getScaleY(), DELTA);
    }

    @Test
    public void testOmniboxFocused() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);

        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mOmniboxFocused = true;

        final MiniOriginWindowInsetsAnimationListener animationListener =
                mMiniOriginBarController.getAnimationListenerForTesting();

        animationListener.onPrepare(mImeAnimation);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        verify(mLocationBar, never()).setShowOriginOnly(anyBoolean());
    }

    @Test
    public void testOmniboxFocusCausesPositionChangeToBottom() {
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        mOmniboxFocused = true;
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);

        assertEquals(
                MiniOriginState.NOT_READY, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testAnimationReplacement() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        final MiniOriginWindowInsetsAnimationListener animationListener =
                mMiniOriginBarController.getAnimationListenerForTesting();

        final int finalKeyboardHeight = 100;
        final BoundsCompat bounds =
                new BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, finalKeyboardHeight));
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);

        animationListener.onPrepare(mImeAnimation);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        animationListener.onStart(mImeAnimation, bounds);

        int currentKeyboardHeight = 50;
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(
                                WindowInsetsCompat.Type.ime(),
                                Insets.of(0, 0, 0, currentKeyboardHeight))
                        .build();
        mImeAnimation.setFraction(0.5f);
        animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));

        // Start a second animation, this time hiding the keyboard.
        final WindowInsetsAnimationCompat secondImeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 160);
        mKeyboardVisibilityDelegate.setVisibilityForTests(false);
        animationListener.onStart(secondImeAnimation, bounds);

        secondImeAnimation.setFraction(0.5f);
        animationListener.onProgress(insets, Collections.singletonList(secondImeAnimation));
        assertEquals(-currentKeyboardHeight, (int) mControlContainerTranslationSupplier.get());
        assertTrue(mSuppressToolbarSceneLayerSupplier.get());

        animationListener.onEnd(secondImeAnimation);
        assertFalse(mSuppressToolbarSceneLayerSupplier.get());
    }

    @Test
    public void testAnimationCancel() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        final MiniOriginWindowInsetsAnimationListener animationListener =
                mMiniOriginBarController.getAnimationListenerForTesting();

        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);

        animationListener.onPrepare(mImeAnimation);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testAnimateWithKeyboard_splitScreenZeroMaxHeightWithKeyboardShowing() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        final MiniOriginWindowInsetsAnimationListener animationListener =
                mMiniOriginBarController.getAnimationListenerForTesting();

        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);

        clearInvocations(mControlContainer);
        clearInvocations(mLocationBar);

        mLocationBarView.setPadding(0, 0, 12, 0);
        boolean[] locationBarUpdatedBeforeSyncLayout = {false};
        doAnswer(
                        invocation -> {
                            locationBarUpdatedBeforeSyncLayout[0] =
                                    mLocationBarView.getLayoutParams()
                                                    instanceof CoordinatorLayout.LayoutParams
                                            && mLocationBarView.getPaddingRight() == 0;
                            return null;
                        })
                .when(mControlContainer)
                .doSynchronousLayout(false);

        animationListener.onPrepare(mImeAnimation);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        animationListener.onStart(mImeAnimation, new BoundsCompat(Insets.NONE, Insets.NONE));
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
        InOrder inOrder = inOrder(mLocationBar, mControlContainer);
        inOrder.verify(mLocationBar).setUrlBarUsesSmallText(true);
        inOrder.verify(mControlContainer).doSynchronousLayout(false);
        assertTrue(locationBarUpdatedBeforeSyncLayout[0]);
    }

    @Test
    public void testLayoutChangeListener() {
        // Make the location bar want to be larger than the space available so that its measured
        // size reflects the AT_MOST measure specs.
        mLocationBarView.setMinimumWidth(10000);
        mLocationBarView.setMinimumHeight(10000);

        // Put the controller into SHOWING state.
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
        assertEquals(CONTROL_CONTAINER_WIDTH, mLocationBarView.getMeasuredWidth());

        // Trigger layout change with a new width.
        final int newWidth = 800;
        mControlContainerView.layout(0, 0, newWidth, 100);

        // Verify recomputeLayouts measures the location bar with the new width.
        final int newLocationBarHeight =
                mContext.getResources().getDimensionPixelSize(R.dimen.mini_origin_bar_height);
        assertEquals(newWidth, mLocationBarView.getMeasuredWidth());
        assertEquals(newLocationBarHeight, mLocationBarView.getMeasuredHeight());
    }

    @Test
    public void testHideMiniOriginBar_resetsTranslationAndRestoresLayoutBeforeSyncLayout() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        // Modify translation and scale during showing state.
        mLocationBarView.setTranslationX(123.0f);
        mLocationBarView.setScaleX(0.75f);
        mLocationBarView.setScaleY(0.75f);

        clearInvocations(mControlContainer);
        clearInvocations(mLocationBar);

        // Hide mini origin bar.
        mKeyboardVisibilityDelegate.setVisibilityForTests(false);

        assertEquals(MiniOriginState.READY, mMiniOriginBarController.getCurrentStateForTesting());
        // Verify translationX, scaleX, scaleY reset to default.
        assertEquals(0.0f, mLocationBarView.getTranslationX(), DELTA);
        assertEquals(1.0f, mLocationBarView.getScaleX(), DELTA);
        assertEquals(1.0f, mLocationBarView.getScaleY(), DELTA);
        assertSame(mLocationBarLayoutParams, mLocationBarView.getLayoutParams());

        // Verify child UrlBar text size is restored before synchronous layout.
        InOrder inOrder = inOrder(mLocationBar, mControlContainer);
        inOrder.verify(mLocationBar).setUrlBarUsesSmallText(false);
        inOrder.verify(mControlContainer).doSynchronousLayout(false);
    }

    @Test
    public void testRecomputeLayouts_narrowOrZeroWidthControlContainer() {
        final int narrowWidth = 50;
        final int measuredLocationBarWidth = 100;
        FrameLayout customLocationBarView =
                new FrameLayout(mContext) {
                    @Override
                    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                        setMeasuredDimension(measuredLocationBarWidth, 50);
                    }
                };
        customLocationBarView.setLayoutParams(mLocationBarLayoutParams);
        mMiniOriginBarController.destroy();
        doReturn(customLocationBarView).when(mLocationBar).getContainerView();
        mMiniOriginBarController = createMiniOriginBarController();

        OnLayoutChangeListener listener =
                shadowOf(mControlContainerView).getOnLayoutChangeListeners().iterator().next();

        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);

        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        // When control container width is 0, recomputeLayouts measures and updates without crash.
        mControlContainerView.layout(0, 0, 0, 100);
        listener.onLayoutChange(
                mControlContainerView, 0, 0, 0, 100, 0, 0, CONTROL_CONTAINER_WIDTH, 100);

        // When control container width is narrower than measured location bar width,
        // recomputeLayouts updates cleanly without crashing.
        mControlContainerView.layout(0, 0, narrowWidth, 100);
        listener.onLayoutChange(mControlContainerView, 0, 0, narrowWidth, 100, 0, 0, 0, 100);

        // In RTL, verify recomputeLayouts updates cleanly without crashing.
        LocalizationUtils.setRtlForTesting(true);
        try {
            final int rtlWidth = narrowWidth + 1;
            mControlContainerView.layout(0, 0, rtlWidth, 100);
            listener.onLayoutChange(
                    mControlContainerView, 0, 0, rtlWidth, 100, 0, 0, narrowWidth, 100);
        } finally {
            LocalizationUtils.setRtlForTesting(false);
        }
    }

    @Test
    public void testNonObscuringSoftKeyboardShowAndHide() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);

        mKeyboardVisibilityDelegate.setVisibilityForTests(
                /* isObscuring= */ false, /* isVisible= */ true);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        mKeyboardVisibilityDelegate.setVisibilityForTests(
                /* isObscuring= */ false, /* isVisible= */ false);
        assertEquals(MiniOriginState.READY, mMiniOriginBarController.getCurrentStateForTesting());

        mKeyboardVisibilityDelegate.setVisibilityForTests(
                /* isObscuring= */ false, /* isVisible= */ true);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        mKeyboardVisibilityDelegate.setVisibilityForTests(
                /* isObscuring= */ false, /* isVisible= */ false);
        assertEquals(MiniOriginState.READY, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testDockedToFloatingTransition() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        mKeyboardVisibilityDelegate.setVisibilityForTests(
                /* isObscuring= */ false, /* isVisible= */ true);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        final MiniOriginWindowInsetsAnimationListener animationListener =
                mMiniOriginBarController.getAnimationListenerForTesting();
        final BoundsCompat bounds = new BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, 100));
        animationListener.onPrepare(mImeAnimation);
        animationListener.onStart(mImeAnimation, bounds);
        assertEquals(
                MiniOriginState.ANIMATING, mMiniOriginBarController.getCurrentStateForTesting());

        int currentKeyboardHeight = 90;
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(
                                WindowInsetsCompat.Type.ime(),
                                Insets.of(0, 0, 0, currentKeyboardHeight))
                        .build();
        mImeAnimation.setFraction(0.5f);
        animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));
        assertEquals(-currentKeyboardHeight, (int) mControlContainerTranslationSupplier.get());

        animationListener.onEnd(mImeAnimation);
        assertEquals(0, (int) mControlContainerTranslationSupplier.get());
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testAccessorySheetReplacementAndDismissal() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        mKeyboardVisibilityDelegate.setVisibilityForTests(
                /* isObscuring= */ true, /* isVisible= */ false);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        mIsKeyboardAccessorySheetShowing.set(true);
        assertEquals(
                MiniOriginState.SHOWING_WITH_ACCESSORY_SHEET,
                mMiniOriginBarController.getCurrentStateForTesting());

        mKeyboardVisibilityDelegate.setVisibilityForTests(
                /* isObscuring= */ false, /* isVisible= */ false);
        mIsKeyboardAccessorySheetShowing.set(false);
        assertEquals(MiniOriginState.READY, mMiniOriginBarController.getCurrentStateForTesting());
    }

    @Test
    public void testLocationBarWidthChangeWhileShowing_LTR() {
        verifyLocationBarWidthChangeWhileShowing(/* isRtl= */ false);
    }

    @Test
    public void testLocationBarWidthChangeWhileShowing_RTL() {
        verifyLocationBarWidthChangeWhileShowing(/* isRtl= */ true);
    }

    @Test
    public void testLocationBarWidthChangeWhileAnimating_LTR() {
        verifyLocationBarWidthChangeWhileAnimating(/* isRtl= */ false);
    }

    @Test
    public void testLocationBarWidthChangeWhileAnimating_RTL() {
        verifyLocationBarWidthChangeWhileAnimating(/* isRtl= */ true);
    }

    @Test
    public void testLocationBarWidthChangeWhileShowingWithAccessorySheet() {
        final int shortWidth = 100;
        final int widerWidth = 340;
        final int miniOriginBarHeight =
                mContext.getResources().getDimensionPixelSize(R.dimen.mini_origin_bar_height);
        mLocationBarView.setMinimumWidth(shortWidth);
        layoutLocationBar(shortWidth, miniOriginBarHeight, /* isRtl= */ false);

        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        mIsKeyboardAccessorySheetShowing.set(true);
        assertEquals(
                MiniOriginState.SHOWING_WITH_ACCESSORY_SHEET,
                mMiniOriginBarController.getCurrentStateForTesting());

        layoutLocationBar(widerWidth, miniOriginBarHeight, /* isRtl= */ false);
        assertLocationBarCenteredWithinContainer(widerWidth, /* isRtl= */ false);
    }

    @Test
    public void testLocationBarWidthChangeWhileHidden_noOp() {
        final int miniOriginBarHeight =
                mContext.getResources().getDimensionPixelSize(R.dimen.mini_origin_bar_height);
        // Set non-zero leftMargin and non-default transform sentinels so any unintended transform
        // update while hidden would overwrite translationX and pivotX.
        mLocationBarLayoutParams.leftMargin = 50;
        final float presetTranslationX = 12.0f;
        final float presetPivotX = 7.0f;
        mLocationBarView.setTranslationX(presetTranslationX);
        mLocationBarView.setPivotX(presetPivotX);

        // Layout changes in NOT_READY must not apply mini origin transforms.
        layoutLocationBar(100, miniOriginBarHeight, /* isRtl= */ false);
        layoutLocationBar(CONTROL_CONTAINER_WIDTH, miniOriginBarHeight, /* isRtl= */ false);
        assertEquals(
                MiniOriginState.NOT_READY, mMiniOriginBarController.getCurrentStateForTesting());
        assertLocationBarTransform(presetTranslationX, 1.0f);
        assertEquals(presetPivotX, mLocationBarView.getPivotX(), DELTA);

        // Layout changes in READY before showing must not apply mini origin transforms.
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
        mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        assertEquals(MiniOriginState.READY, mMiniOriginBarController.getCurrentStateForTesting());

        layoutLocationBar(200, miniOriginBarHeight, /* isRtl= */ false);
        assertLocationBarTransform(presetTranslationX, 1.0f);
        assertEquals(presetPivotX, mLocationBarView.getPivotX(), DELTA);

        // Show and hide mini origin bar, then verify subsequent layout changes do not re-apply
        // mini origin transforms.
        mLocationBarView.setMinimumWidth(100);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        assertEquals(MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());

        mKeyboardVisibilityDelegate.setVisibilityForTests(false);
        assertEquals(MiniOriginState.READY, mMiniOriginBarController.getCurrentStateForTesting());
        assertLocationBarTransform(0.0f, 1.0f);

        mLocationBarView.setTranslationX(presetTranslationX);
        mLocationBarView.setPivotX(presetPivotX);
        layoutLocationBar(CONTROL_CONTAINER_WIDTH, miniOriginBarHeight, /* isRtl= */ false);
        assertLocationBarTransform(presetTranslationX, 1.0f);
        assertEquals(presetPivotX, mLocationBarView.getPivotX(), DELTA);
    }

    private void verifyLocationBarWidthChangeWhileShowing(boolean isRtl) {
        LocalizationUtils.setRtlForTesting(isRtl);
        try {
            final int shortWidth = 100;
            final int intermediateWidth = 320;
            final int fullWidth = CONTROL_CONTAINER_WIDTH;
            final int narrowerWidth = 80;
            final int miniOriginBarHeight =
                    mContext.getResources().getDimensionPixelSize(R.dimen.mini_origin_bar_height);
            mLocationBarView.setMinimumWidth(shortWidth);
            layoutLocationBar(shortWidth, miniOriginBarHeight, isRtl);

            doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
            mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
            mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
            mKeyboardVisibilityDelegate.setVisibilityForTests(true);
            assertEquals(
                    MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
            assertLocationBarCenteredWithinContainer(shortWidth, isRtl);

            // Expand to an intermediate width (< CONTROL_CONTAINER_WIDTH, keeping baseLayoutLeftX
            // non-zero in RTL) while control container bounds stay unchanged.
            layoutLocationBar(intermediateWidth, miniOriginBarHeight, isRtl);
            assertLocationBarCenteredWithinContainer(intermediateWidth, isRtl);

            // Expand to full control container width.
            layoutLocationBar(fullWidth, miniOriginBarHeight, isRtl);
            assertLocationBarCenteredWithinContainer(fullWidth, isRtl);

            // Shrink location bar width while still showing.
            mLocationBarView.setMinimumWidth(narrowerWidth);
            layoutLocationBar(narrowerWidth, miniOriginBarHeight, isRtl);
            assertLocationBarCenteredWithinContainer(narrowerWidth, isRtl);
        } finally {
            LocalizationUtils.setRtlForTesting(false);
        }
    }

    private void verifyLocationBarWidthChangeWhileAnimating(boolean isRtl) {
        LocalizationUtils.setRtlForTesting(isRtl);
        try {
            final int startPosition = 20;
            final int shortWidth = 100;
            final int widerWidth = 320;
            final int miniOriginBarHeight =
                    mContext.getResources().getDimensionPixelSize(R.dimen.mini_origin_bar_height);
            mLocationBarLayoutParams.leftMargin = startPosition;
            mLocationBarView.setMinimumWidth(shortWidth);
            layoutLocationBar(shortWidth, miniOriginBarHeight, isRtl);

            doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsSizer).getControlsPosition();
            mMiniOriginBarController.onControlsPositionChanged(ControlsPosition.BOTTOM);
            mIsFormFieldFocused.onNodeAttributeUpdated(true, false);

            final MiniOriginWindowInsetsAnimationListener animationListener =
                    mMiniOriginBarController.getAnimationListenerForTesting();
            final BoundsCompat bounds = new BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, 100));
            animationListener.onPrepare(mImeAnimation);
            mKeyboardVisibilityDelegate.setVisibilityForTests(true);
            animationListener.onStart(mImeAnimation, bounds);
            assertEquals(
                    MiniOriginState.ANIMATING,
                    mMiniOriginBarController.getCurrentStateForTesting());

            WindowInsetsCompat insets =
                    new WindowInsetsCompat.Builder()
                            .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 50))
                            .build();
            mImeAnimation.setFraction(0.5f);
            animationListener.onProgress(insets, Collections.singletonList(mImeAnimation));

            final float expectedScale =
                    1.0f - 0.5f / MiniOriginBarController.LOCATION_BAR_SCALE_DENOMINATOR;
            final float shortStartX =
                    startPosition - (isRtl ? CONTROL_CONTAINER_WIDTH - shortWidth : 0);
            final float shortFinalX = expectedCenteredTranslationX(shortWidth, isRtl);
            assertLocationBarTransform(
                    shortStartX + 0.5f * (shortFinalX - shortStartX), expectedScale);

            // Widen location bar mid-animation, updating both startX (in RTL) and finalX.
            layoutLocationBar(widerWidth, miniOriginBarHeight, isRtl);
            final float widerStartX =
                    startPosition - (isRtl ? CONTROL_CONTAINER_WIDTH - widerWidth : 0);
            final float widerFinalX = expectedCenteredTranslationX(widerWidth, isRtl);
            assertLocationBarTransform(
                    widerStartX + 0.5f * (widerFinalX - widerStartX), expectedScale);

            animationListener.onEnd(mImeAnimation);
            assertEquals(
                    MiniOriginState.SHOWING, mMiniOriginBarController.getCurrentStateForTesting());
            assertLocationBarCenteredWithinContainer(widerWidth, isRtl);
        } finally {
            LocalizationUtils.setRtlForTesting(false);
        }
    }

    private void layoutLocationBar(int width, int height, boolean isRtl) {
        int left = isRtl ? CONTROL_CONTAINER_WIDTH - width : 0;
        mLocationBarView.layout(left, 0, left + width, height);
    }

    private float expectedCenteredTranslationX(int width, boolean isRtl) {
        float baseLayoutLeftX = isRtl ? CONTROL_CONTAINER_WIDTH - width : 0;
        float scaledWidth = width * MiniOriginBarController.LOCATION_BAR_FINAL_SCALE;
        return (CONTROL_CONTAINER_WIDTH - scaledWidth) / 2f - baseLayoutLeftX;
    }

    private void assertLocationBarCenteredWithinContainer(int width, boolean isRtl) {
        assertLocationBarTransform(
                expectedCenteredTranslationX(width, isRtl),
                MiniOriginBarController.LOCATION_BAR_FINAL_SCALE);
        float scaledWidth = width * MiniOriginBarController.LOCATION_BAR_FINAL_SCALE;
        float visualLeft = mLocationBarView.getLeft() + mLocationBarView.getTranslationX();
        assertTrue(visualLeft >= 0.0f);
        assertTrue(visualLeft + scaledWidth <= CONTROL_CONTAINER_WIDTH);
    }

    private void assertLocationBarTransform(float translationX, float scale) {
        assertEquals(translationX, mLocationBarView.getTranslationX(), DELTA);
        assertEquals(scale, mLocationBarView.getScaleX(), DELTA);
        assertEquals(scale, mLocationBarView.getScaleY(), DELTA);
    }
}
