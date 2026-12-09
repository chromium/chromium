// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.os.Build;
import android.os.Looper;
import android.view.ContextThemeWrapper;
import android.view.MotionEvent;
import android.view.SurfaceControl;
import android.view.View;
import android.view.ViewConfiguration;
import android.widget.FrameLayout;
import android.window.InputTransferToken;

import androidx.core.graphics.Insets;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.recyclerview.widget.RecyclerView;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsDropdown.SuggestionLayoutScrollListener;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionsOmtInputAnchor.NativeOmtInputReceiverState;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionsOmtInputAnchor.NativeSurfaceControl;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.base.DeviceInput;

@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.BAKLAVA)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@EnableFeatures(OmniboxFeatureList.OMNIBOX_PREFETCH_SELECTED_SUGGESTIONS_OMT_ANDROID)
public class SuggestionsOmtOverlayViewUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private SuggestionsOmtInputAnchor.Natives mNatives;
    @Mock private InputTransferToken mMainWindowToken;
    @Mock private JniUniquePtr<NativeSurfaceControl> mScopedSurfaceControl;
    @Mock private JniUniquePtr<NativeOmtInputReceiverState> mReceiverState;

    private ActivityController<Activity> mActivityController;
    private Activity mActivity;
    private Context mContext;
    private FrameLayout mParent;
    private OmniboxSuggestionsDropdown mDropdown;
    private SuggestionsOmtOverlayView mOverlayView;

    @Before
    public void setUp() {
        SuggestionsOmtInputAnchorJni.setInstanceForTesting(mNatives);
        DeviceInput.setSupportsPrecisionPointerForTesting(false);
        AccessibilityStateTestHelper.setIsTouchExplorationEnabledForTesting(false);
        mActivityController = Robolectric.buildActivity(Activity.class).setup();
        mActivityController.windowFocusChanged(true);
        mActivity = mActivityController.get();
        mContext = new ContextThemeWrapper(mActivity, R.style.Theme_BrowserUI_DayNight);
        mParent = new FrameLayout(mContext);
        mActivity.setContentView(mParent);
        RobolectricUtil.runAllBackgroundAndUi();
        mDropdown =
                new OmniboxSuggestionsDropdown(
                        mContext, null, new SuggestionLayoutScrollListener(mContext));
        mOverlayView = new SuggestionsOmtOverlayView(mContext, mDropdown);
    }

    @After
    public void tearDown() throws InterruptedException {
        mDropdown.destroy();
        mOverlayView.destroy();
        mOverlayView.getInputThreadForTesting().join();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private static SurfaceControl buildValidSurfaceControl() {
        SurfaceControl surfaceControl =
                new SurfaceControl.Builder().setName("test_overlay").build();
        ResettersForTesting.register(surfaceControl::release);
        return surfaceControl;
    }

    /**
     * Pauses {@code OmniboxOmtInputThread}'s {@link Looper} for tests that inspect intermediate
     * state between UI-thread {@code acquireSurfaceControl} and background {@code
     * registerInputReceiver}. Kept opt-in because Robolectric runs {@code HandlerThread} loopers
     * unpaused by default, and pausing globally would block {@code Thread.join()} in tests that
     * call {@code mOverlayView.destroy()} directly.
     */
    private void pauseInputLooper() {
        Shadows.shadowOf(mOverlayView.getInputThreadForTesting().getLooper()).pause();
    }

    private void idleInputLooper() {
        Shadows.shadowOf(mOverlayView.getInputThreadForTesting().getLooper()).idle();
    }

    /**
     * Stubs {@code registerInputReceiver} while asserting {@link #mScopedSurfaceControl} has not
     * yet been destroyed at call time (since mocking {@code Natives} bypasses JNI Zero's {@code
     * JniUniquePtrImpl#getNativePtr()} use-after-destroy check).
     */
    private void stubRegisterVerifyingLiveSurface() {
        doAnswer(
                        inv -> {
                            verify(mScopedSurfaceControl, never()).destroy();
                            return mReceiverState;
                        })
                .when(mNatives)
                .registerInputReceiver(
                        eq(mScopedSurfaceControl), eq(mMainWindowToken), any(), any());
    }

    private void configureVisibleStationaryDropdown(OmniboxSuggestionsDropdown dropdown) {
        dropdown.setOmtOverlayView(mOverlayView);
        mParent.addView(dropdown, new FrameLayout.LayoutParams(100, 200));
        mOverlayView.attachToParent(mParent);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void enableRtlSupport() {
        // chrome_junit_tests' merged manifest omits android:supportsRtl, so Android ignores
        // setLayoutDirection(LAYOUT_DIRECTION_RTL) unless FLAG_SUPPORTS_RTL is set on the test app.
        ApplicationInfo appInfo = mActivity.getApplicationInfo();
        int previousFlags = appInfo.flags;
        ResettersForTesting.register(() -> appInfo.flags = previousFlags);
        appInfo.flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;
    }

    private void dispatchSystemGestureInsets(int leftZoneWidth, int rightZoneWidth) {
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(
                                WindowInsetsCompat.Type.systemGestures(),
                                Insets.of(
                                        leftZoneWidth,
                                        /* top= */ 0,
                                        rightZoneWidth,
                                        /* bottom= */ 0))
                        .build();
        ViewCompat.dispatchApplyWindowInsets(mParent, insets);
    }

    @Test
    public void testOverlayLifecycle_threadAndAttachment() throws Exception {
        assertNotNull(mOverlayView.getInputThreadForTesting());
        assertNotNull(mOverlayView.getInputHandlerForTesting());
        assertTrue(mOverlayView.getInputThreadForTesting().isAlive());

        mOverlayView.attachToParent(mParent);
        assertEquals(1, mParent.getChildCount());

        mOverlayView.onTouchTransferred();
        assertTrue(mOverlayView.isTouchTransferActive());

        mOverlayView.destroy();
        assertEquals(0, mParent.getChildCount());
        assertFalse(mOverlayView.isTouchTransferActive());
        mOverlayView.getInputThreadForTesting().join();
        assertFalse(mOverlayView.getInputThreadForTesting().isAlive());
    }

    @Test
    public void testOverlayBounds_initialAttachmentAndBoundsUpdate() {
        int endInset = mOverlayView.getEndActionButtonInsetPx();
        mParent.addView(mDropdown, new FrameLayout.LayoutParams(0, 0));
        mOverlayView.attachToParent(mParent);
        RobolectricUtil.runAllBackgroundAndUi();

        var layoutParams = mOverlayView.getLayoutParams();
        assertNotNull(layoutParams);
        assertEquals(0, layoutParams.width);
        assertEquals(0, layoutParams.height);
        assertEquals(0f, mOverlayView.getTranslationX(), /* delta= */ 0f);
        assertEquals(0f, mOverlayView.getTranslationY(), /* delta= */ 0f);
        assertEquals(View.GONE, mOverlayView.getVisibility());

        mDropdown.layout(10, 20, 110, 220);

        layoutParams = mOverlayView.getLayoutParams();
        assertEquals(100 - endInset, layoutParams.width);
        assertEquals(200, layoutParams.height);
        assertEquals(10f, mOverlayView.getTranslationX(), /* delta= */ 0f);
        assertEquals(20f, mOverlayView.getTranslationY(), /* delta= */ 0f);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayBounds_synchronizesOnDropdownResize() {
        int endInset = mOverlayView.getEndActionButtonInsetPx();
        configureVisibleStationaryDropdown(mDropdown);

        var layoutParams = mOverlayView.getLayoutParams();
        assertNotNull(layoutParams);
        assertEquals(100 - endInset, layoutParams.width);
        assertEquals(200, layoutParams.height);

        mDropdown.layout(0, 0, 300, 450);

        layoutParams = mOverlayView.getLayoutParams();
        assertNotNull(layoutParams);
        assertEquals(300 - endInset, layoutParams.width);
        assertEquals(450, layoutParams.height);
    }

    @Test
    public void testOverlayBounds_synchronizesWhenDropdownCollapses() {
        int endInset = mOverlayView.getEndActionButtonInsetPx();
        configureVisibleStationaryDropdown(mDropdown);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        mDropdown.layout(0, 0, 100, 0);

        var layoutParams = mOverlayView.getLayoutParams();
        assertNotNull(layoutParams);
        assertEquals(100 - endInset, layoutParams.width);
        assertEquals(0, layoutParams.height);
        assertEquals(View.GONE, mOverlayView.getVisibility());

        mDropdown.layout(0, 0, 100, 200);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        mDropdown.layout(0, 0, 0, 200);

        layoutParams = mOverlayView.getLayoutParams();
        assertEquals(0, layoutParams.width);
        assertEquals(200, layoutParams.height);
        assertEquals(View.GONE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayBounds_insetsForSystemGesturesAndUpdatesDynamically() {
        int endInset = mOverlayView.getEndActionButtonInsetPx();
        int smallGestureZoneWidth = endInset / 2;
        int largeGestureZoneWidth = endInset + 24;
        int rootWidth = mParent.getRootView().getWidth();
        configureVisibleStationaryDropdown(mDropdown);
        mDropdown.layout(0, 0, rootWidth, 200);

        // Pre-condition: with no system gesture zones, only the end action-button strip is inset.
        assertEquals(0f, mOverlayView.getTranslationX(), /* delta= */ 0f);
        assertEquals(rootWidth - endInset, mOverlayView.getLayoutParams().width);

        // Gesture zone narrower than endInset: left uses zone width, right keeps wider endInset.
        dispatchSystemGestureInsets(smallGestureZoneWidth, smallGestureZoneWidth);
        assertEquals(
                (float) smallGestureZoneWidth, mOverlayView.getTranslationX(), /* delta= */ 0f);
        assertEquals(
                rootWidth - smallGestureZoneWidth - endInset, mOverlayView.getLayoutParams().width);

        // Gesture zone wider than endInset dominates both edges.
        dispatchSystemGestureInsets(largeGestureZoneWidth, largeGestureZoneWidth);
        assertEquals(
                (float) largeGestureZoneWidth, mOverlayView.getTranslationX(), /* delta= */ 0f);
        assertEquals(
                rootWidth - largeGestureZoneWidth - largeGestureZoneWidth,
                mOverlayView.getLayoutParams().width);

        // Clearing gesture zones (e.g., 3-button nav) restores the endInset-only bounds.
        dispatchSystemGestureInsets(/* leftZoneWidth= */ 0, /* rightZoneWidth= */ 0);
        assertEquals(0f, mOverlayView.getTranslationX(), /* delta= */ 0f);
        assertEquals(rootWidth - endInset, mOverlayView.getLayoutParams().width);
    }

    @Test
    public void testOverlayBounds_projectsSystemGesturesRelativeToDropdownPosition() {
        int endInset = mOverlayView.getEndActionButtonInsetPx();
        int leftGestureZoneWidth = 40;
        int rightGestureZoneWidth = endInset + 30;
        int clearedMargin = rightGestureZoneWidth + 10;
        int partialLeftMargin = 20;
        int partialRightMargin = 10;
        int rootWidth = mParent.getRootView().getWidth();
        configureVisibleStationaryDropdown(mDropdown);

        // Dropdown inset past both gesture zones: window gesture zones project to 0 on both sides.
        mDropdown.layout(clearedMargin, 0, rootWidth - clearedMargin, 200);
        int clearedWidth = rootWidth - 2 * clearedMargin;
        dispatchSystemGestureInsets(leftGestureZoneWidth, rightGestureZoneWidth);
        assertEquals((float) clearedMargin, mOverlayView.getTranslationX(), /* delta= */ 0f);
        assertEquals(clearedWidth - endInset, mOverlayView.getLayoutParams().width);

        // Dropdown partially overlapping both zones: pre-condition before inset dispatch.
        mDropdown.layout(partialLeftMargin, 0, rootWidth - partialRightMargin, 200);
        int partialWidth = rootWidth - partialLeftMargin - partialRightMargin;
        assertEquals((float) partialLeftMargin, mOverlayView.getTranslationX(), /* delta= */ 0f);
        assertEquals(partialWidth - endInset, mOverlayView.getLayoutParams().width);

        // Dispatch projects only the overlapping portion of each edge zone into dropdown space.
        dispatchSystemGestureInsets(leftGestureZoneWidth, rightGestureZoneWidth);
        int expectedLeftOverlap = leftGestureZoneWidth - partialLeftMargin;
        int expectedRightOverlap = rightGestureZoneWidth - partialRightMargin;
        assertEquals(
                (float) (partialLeftMargin + expectedLeftOverlap),
                mOverlayView.getTranslationX(),
                /* delta= */ 0f);
        assertEquals(
                partialWidth - expectedLeftOverlap - expectedRightOverlap,
                mOverlayView.getLayoutParams().width);
    }

    @Test
    public void testOverlayBounds_rtlAppliesActionButtonInsetOnLeftSide() {
        enableRtlSupport();
        int endInset = mOverlayView.getEndActionButtonInsetPx();
        int smallGestureZoneWidth = endInset / 2;
        int largeGestureZoneWidth = endInset + 24;
        int rootWidth = mParent.getRootView().getWidth();
        configureVisibleStationaryDropdown(mDropdown);

        // Put the FrameLayout parent itself in RTL and run a real layout traversal so
        // FrameLayout's child gravity (pinned to physical LEFT) is exercised.
        mParent.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
        mDropdown.setLayoutParams(new FrameLayout.LayoutParams(rootWidth, 200));
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(View.LAYOUT_DIRECTION_RTL, mParent.getLayoutDirection());
        assertEquals(View.LAYOUT_DIRECTION_RTL, mDropdown.getLayoutDirection());

        // Narrower gesture zone: left keeps endInset (action buttons on left in RTL), right uses
        // zone width.
        dispatchSystemGestureInsets(smallGestureZoneWidth, smallGestureZoneWidth);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(0, mOverlayView.getLeft());
        assertEquals((float) endInset, mOverlayView.getX(), /* delta= */ 0f);
        assertEquals(
                rootWidth - endInset - smallGestureZoneWidth, mOverlayView.getLayoutParams().width);

        // Gesture zone wider than endInset dominates the left side as well.
        dispatchSystemGestureInsets(largeGestureZoneWidth, largeGestureZoneWidth);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(0, mOverlayView.getLeft());
        assertEquals((float) largeGestureZoneWidth, mOverlayView.getX(), /* delta= */ 0f);
        assertEquals(
                rootWidth - largeGestureZoneWidth - largeGestureZoneWidth,
                mOverlayView.getLayoutParams().width);
    }

    @Test
    public void testOverlayVisibility_hiddenWhenInsetsConsumeEntireDropdownWidth() {
        int endInset = mOverlayView.getEndActionButtonInsetPx();
        int rootWidth = mParent.getRootView().getWidth();
        configureVisibleStationaryDropdown(mDropdown);
        mDropdown.layout(0, 0, rootWidth, 200);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        // Dropdown narrower than endInset clamps width to 0 (never negative) and hides overlay.
        mDropdown.layout(0, 0, endInset - 1, 200);
        assertEquals(0, mOverlayView.getLayoutParams().width);
        assertEquals(View.GONE, mOverlayView.getVisibility());

        // Restoring full width shows the overlay again.
        mDropdown.layout(0, 0, rootWidth, 200);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        // Gesture zone widths strictly exceeding dropdown width clamp width to 0 and hide overlay.
        int overHalfGestureZoneWidth = rootWidth / 2 + 10;
        dispatchSystemGestureInsets(overHalfGestureZoneWidth, overHalfGestureZoneWidth);
        assertEquals(0, mOverlayView.getLayoutParams().width);
        assertEquals(View.GONE, mOverlayView.getVisibility());

        // Clearing gesture zones restores overlay visibility.
        dispatchSystemGestureInsets(/* leftZoneWidth= */ 0, /* rightZoneWidth= */ 0);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayVisibility_visibleWhenDropdownStationaryAndNoPointer() {
        configureVisibleStationaryDropdown(mDropdown);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayVisibility_hiddenWhenDropdownNotVisible() {
        configureVisibleStationaryDropdown(mDropdown);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        mDropdown.setVisibility(View.GONE);
        assertEquals(View.GONE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayVisibility_hiddenWhenDropdownNotShown() {
        configureVisibleStationaryDropdown(mDropdown);
        assertTrue(mDropdown.isShown());
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        mParent.setVisibility(View.INVISIBLE);

        assertFalse(mDropdown.isShown());
        assertEquals(View.GONE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayVisibility_hiddenWhenWindowNotVisible() {
        configureVisibleStationaryDropdown(mDropdown);
        assertEquals(View.VISIBLE, mDropdown.getWindowVisibility());
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        mActivity.getWindow().getDecorView().setVisibility(View.GONE);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(View.GONE, mDropdown.getWindowVisibility());
        assertEquals(View.GONE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayVisibility_hiddenWhenWindowNotFocused() {
        configureVisibleStationaryDropdown(mDropdown);
        assertTrue(mDropdown.hasWindowFocus());
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        mActivityController.windowFocusChanged(false);

        assertFalse(mDropdown.hasWindowFocus());
        assertEquals(View.GONE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayVisibility_remainsVisibleWhenWindowNotFocusedDuringTouchTransfer() {
        configureVisibleStationaryDropdown(mDropdown);
        assertTrue(mDropdown.hasWindowFocus());
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        mOverlayView.onTouchTransferred();
        mActivityController.windowFocusChanged(false);
        mOverlayView.updateOverlayVisualState();

        assertFalse(mDropdown.hasWindowFocus());
        assertTrue(mOverlayView.isTouchTransferActive());
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        mOverlayView.onGestureEnded();
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mOverlayView.isTouchTransferActive());
        assertEquals(View.GONE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayVisibility_hiddenWhenPointingDeviceConnected() {
        configureVisibleStationaryDropdown(mDropdown);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        DeviceInput.setSupportsPrecisionPointerForTesting(true);
        mOverlayView.updateOverlayVisualState();
        assertEquals(View.GONE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayVisibility_hiddenWhenTouchExplorationEnabled() {
        configureVisibleStationaryDropdown(mDropdown);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        AccessibilityStateTestHelper.setIsTouchExplorationEnabledForTesting(true);
        mOverlayView.updateOverlayVisualState();
        assertEquals(View.GONE, mOverlayView.getVisibility());

        AccessibilityStateTestHelper.setIsTouchExplorationEnabledForTesting(false);
        mOverlayView.updateOverlayVisualState();
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayVisibility_hiddenForSessionOnHoverAndReenabledWhenDropdownReappears() {
        configureVisibleStationaryDropdown(mDropdown);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        mOverlayView.onHoverDetected();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(View.GONE, mOverlayView.getVisibility());

        // Remains hidden across layout passes and gestures during the same session.
        mDropdown.layout(0, 0, 120, 220);
        mOverlayView.onGestureEnded();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(View.GONE, mOverlayView.getVisibility());

        // Re-enables the next time the suggestions dropdown is hidden and shown again, and ignores
        // late hover callbacks that arrive while the dropdown is hidden.
        mDropdown.setVisibility(View.GONE);
        mOverlayView.onHoverDetected();
        RobolectricUtil.runAllBackgroundAndUi();
        mDropdown.setVisibility(View.VISIBLE);
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayVisibility_hiddenDuringScroll() {
        configureVisibleStationaryDropdown(mDropdown);
        assertEquals(RecyclerView.SCROLL_STATE_IDLE, mDropdown.getScrollState());
        assertEquals(View.VISIBLE, mOverlayView.getVisibility());

        int touchSlop = ViewConfiguration.get(mContext).getScaledTouchSlop();
        var down =
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_DOWN,
                        10f,
                        100f,
                        0);
        var move =
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 10,
                        MotionEvent.ACTION_MOVE,
                        10f,
                        100f - 2 * touchSlop,
                        0);
        mDropdown.dispatchTouchEvent(down);
        mDropdown.dispatchTouchEvent(move);
        down.recycle();
        move.recycle();

        assertEquals(RecyclerView.SCROLL_STATE_DRAGGING, mDropdown.getScrollState());
        assertEquals(View.GONE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayVisibility_hiddenWhenBoundsEmpty() {
        configureVisibleStationaryDropdown(mDropdown);

        assertEquals(View.VISIBLE, mOverlayView.getVisibility());
        mDropdown.layout(0, 0, 0, 200);
        assertEquals(View.GONE, mOverlayView.getVisibility());
    }

    @Test
    public void testOverlayTouchTransfer_stateManagement() {
        assertFalse(mOverlayView.isTouchTransferActive());

        mOverlayView.onTouchTransferred();
        assertTrue(mOverlayView.isTouchTransferActive());

        mOverlayView.resetTouchTransfer();
        assertFalse(mOverlayView.isTouchTransferActive());

        mOverlayView.onTouchTransferred();
        assertTrue(mOverlayView.isTouchTransferActive());

        mOverlayView.onGestureEnded();
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(mOverlayView.isTouchTransferActive());

        mOverlayView.onTouchTransferred();
        assertTrue(mOverlayView.isTouchTransferActive());

        mOverlayView.surfaceDestroyed(mOverlayView.getHolder());
        assertFalse(mOverlayView.isTouchTransferActive());
    }

    @Test
    public void testFocusSuppression_ignoresFocusLossWhileTouchTransferActive() {
        var child = new View(mContext);
        child.setPressed(true);
        mDropdown.addView(child);
        mDropdown.setOmtOverlayView(mOverlayView);
        mOverlayView.onTouchTransferred();

        mDropdown.dispatchWindowFocusChanged(false);
        assertTrue(child.isPressed());
    }

    @Test
    public void testFocusSuppression_forwardsFocusLossWhenTouchTransferNotActive() {
        var child = new View(mContext);
        child.setPressed(true);
        mDropdown.addView(child);
        mDropdown.setOmtOverlayView(mOverlayView);

        assertFalse(mOverlayView.isTouchTransferActive());
        mDropdown.dispatchWindowFocusChanged(false);
        assertFalse(child.isPressed());
    }

    /**
     * Verifies {@code acquireSurfaceControl} executes synchronously on the UI thread while {@link
     * SurfaceControl#isValid()} is true, and that background {@code registerInputReceiver} still
     * receives the live {@code ScopedSurfaceControl} (and destroys it in {@code finally}) even
     * after the Java {@link SurfaceControl} is released on the UI thread.
     */
    @Test
    public void testSurfaceRegistration_acquiresOnUiThreadAndRegistersAfterJavaSurfaceReleased() {
        pauseInputLooper();
        SurfaceControl surfaceControl = buildValidSurfaceControl();
        assertTrue(surfaceControl.isValid());
        doReturn(mScopedSurfaceControl).when(mNatives).acquireSurfaceControl(surfaceControl);
        stubRegisterVerifyingLiveSurface();

        mOverlayView.registerSurfaceInputReceiver(surfaceControl, mMainWindowToken);
        verify(mNatives).acquireSurfaceControl(surfaceControl);
        verify(mNatives, never()).registerInputReceiver(any(), any(), any(), any());
        verify(mScopedSurfaceControl, never()).destroy();

        // Simulate SurfaceView.releaseSurfaces() releasing the Java handle before mInputHandler
        // runs the queued registration task.
        surfaceControl.release();
        assertFalse(surfaceControl.isValid());
        idleInputLooper();
        verify(mNatives)
                .registerInputReceiver(
                        eq(mScopedSurfaceControl), eq(mMainWindowToken), any(), any());
        verify(mScopedSurfaceControl).destroy();
        verify(mReceiverState, never()).destroy();

        mOverlayView.surfaceDestroyed(mOverlayView.getHolder());
        idleInputLooper();
        verify(mReceiverState).destroy();
    }

    /**
     * Verifies that if {@code surfaceDestroyed()} advances {@code mSurfaceGeneration} while the
     * registration task is still queued, {@code registerInputReceiver} is skipped and {@code
     * finally} still destroys the UI-thread-acquired {@code ScopedSurfaceControl}.
     */
    @Test
    public void testSurfaceRegistration_surfaceDestroyedBeforeTaskRunsSkipsRegisterAndDestroys() {
        pauseInputLooper();
        SurfaceControl surfaceControl = buildValidSurfaceControl();
        assertTrue(surfaceControl.isValid());
        doReturn(mScopedSurfaceControl).when(mNatives).acquireSurfaceControl(surfaceControl);

        mOverlayView.registerSurfaceInputReceiver(surfaceControl, mMainWindowToken);
        verify(mScopedSurfaceControl, never()).destroy();

        mOverlayView.surfaceDestroyed(mOverlayView.getHolder());
        surfaceControl.release();
        assertFalse(surfaceControl.isValid());
        idleInputLooper();

        verify(mNatives, never()).registerInputReceiver(any(), any(), any(), any());
        verify(mScopedSurfaceControl).destroy();
    }

    /**
     * Verifies {@code registerSurfaceInputReceiver} guards against null or already-released {@link
     * SurfaceControl} handles before invoking native {@code acquireSurfaceControl} (which aborts if
     * {@code mNativeObject == 0}).
     */
    @Test
    public void testSurfaceRegistration_skipsAcquireWhenSurfaceControlNullOrReleased() {
        mOverlayView.registerSurfaceInputReceiver(/* surfaceControl= */ null, mMainWindowToken);

        SurfaceControl releasedSurfaceControl = buildValidSurfaceControl();
        assertTrue(releasedSurfaceControl.isValid());
        releasedSurfaceControl.release();
        assertFalse(releasedSurfaceControl.isValid());

        mOverlayView.registerSurfaceInputReceiver(releasedSurfaceControl, mMainWindowToken);
        idleInputLooper();

        verify(mNatives, never()).acquireSurfaceControl(any());
        verify(mNatives, never()).registerInputReceiver(any(), any(), any(), any());
    }

    /**
     * Verifies that if {@code registerSurfaceInputReceiver} is invoked after {@link
     * SuggestionsOmtOverlayView#destroy()} has stopped {@code OmniboxOmtInputThread}, {@code
     * Handler#post} rejection immediately destroys the acquired {@code ScopedSurfaceControl}.
     */
    @Test
    public void testSurfaceRegistration_destroysSurfaceControlWhenInputThreadStopped()
            throws InterruptedException {
        SurfaceControl surfaceControl = buildValidSurfaceControl();
        assertTrue(surfaceControl.isValid());
        doReturn(mScopedSurfaceControl).when(mNatives).acquireSurfaceControl(surfaceControl);

        assertTrue(mOverlayView.getInputThreadForTesting().isAlive());
        mOverlayView.destroy();
        mOverlayView.getInputThreadForTesting().join();
        assertFalse(mOverlayView.getInputThreadForTesting().isAlive());

        mOverlayView.registerSurfaceInputReceiver(surfaceControl, mMainWindowToken);

        verify(mNatives).acquireSurfaceControl(surfaceControl);
        verify(mNatives, never()).registerInputReceiver(any(), any(), any(), any());
        verify(mScopedSurfaceControl).destroy();
    }
}
