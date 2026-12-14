// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.omt_prefetch;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.Context;
import android.os.Build;
import android.view.ContextThemeWrapper;
import android.view.SurfaceControl;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.window.InputTransferToken;

import androidx.core.graphics.Insets;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.test.filters.SmallTest;

import org.jni_zero.JniPtr;
import org.jni_zero.JniUniquePtr;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.ClassRule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.ScalableTimeout;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsDropdown;
import org.chromium.chrome.browser.omnibox.suggestions.omt_prefetch.SuggestionsOmtInputAnchor.NativeOmtInputReceiverState;
import org.chromium.chrome.browser.omnibox.suggestions.omt_prefetch.SuggestionsOmtInputAnchor.NativeSurfaceControl;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.test.util.BlankUiTestActivity;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/**
 * On-device unit tests for {@link SuggestionsOmtOverlayView} exercising {@link SurfaceView} {@link
 * SurfaceControl} lifecycle transitions across the UI thread and {@code OmniboxOmtInputThread}
 * against native NDK {@code ASurfaceControl_fromJava} / {@code ASurfaceControl_release} / {@code
 * AInputReceiver} registration.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@MinAndroidSdkLevel(Build.VERSION_CODES.BAKLAVA)
public class SuggestionsOmtOverlayViewUiTest {
    private static final long LATCH_TIMEOUT_MS = ScalableTimeout.scaleTimeout(5_000);
    private static final int DROPDOWN_HEIGHT_PX = 300;

    @ClassRule
    public static final BaseActivityTestRule<BlankUiTestActivity> sActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    private static Activity sActivity;
    private static FrameLayout sContentView;

    private OmniboxSuggestionsDropdown mDropdown;
    private SuggestionsOmtOverlayView mOverlayView;

    @BeforeClass
    public static void setupSuite() {
        NativeLibraryTestUtils.loadNativeLibraryNoBrowserProcess();
        sActivityTestRule.launchActivity(null);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    sActivity = sActivityTestRule.getActivity();
                    sContentView = new FrameLayout(sActivity);
                    sContentView.setLayoutParams(
                            new FrameLayout.LayoutParams(
                                    ViewGroup.LayoutParams.MATCH_PARENT,
                                    ViewGroup.LayoutParams.MATCH_PARENT));
                    sActivity.setContentView(sContentView);
                    ResettersForTesting.register(
                            () -> {
                                sContentView.removeAllViews();
                                sContentView = null;
                                sActivity = null;
                            });
                });
        // SuggestionsOmtOverlayView#updateOverlayVisualState() hides the overlay until the host
        // window receives focus, which arrives asynchronously after launchActivity().
        CriteriaHelper.pollUiThread(() -> sContentView.hasWindowFocus());
    }

    @Before
    public void setUp() {
        // Android x64 emulators attach a virtual QEMU SOURCE_MOUSE device, which otherwise causes
        // SuggestionsOmtOverlayView#updateOverlayVisualState() to keep the touch overlay GONE.
        DeviceInput.setSupportsPrecisionPointerForTesting(false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    sContentView.removeAllViews();
                    Context themedContext =
                            new ContextThemeWrapper(sActivity, R.style.Theme_BrowserUI_DayNight);
                    mDropdown = new OmniboxSuggestionsDropdown(themedContext, /* attrs= */ null);
                    mDropdown.setVisibility(View.GONE);
                    sContentView.addView(
                            mDropdown,
                            new FrameLayout.LayoutParams(
                                    ViewGroup.LayoutParams.MATCH_PARENT, DROPDOWN_HEIGHT_PX));
                    mOverlayView = new SuggestionsOmtOverlayView(themedContext, mDropdown);
                    mOverlayView.attachToParent(sContentView);
                    mDropdown.setOmtOverlayView(mOverlayView);
                    ResettersForTesting.register(
                            () -> {
                                Thread inputThread = mOverlayView.getInputThreadForTesting();
                                mDropdown.destroy();
                                // quitSafely() stops OmniboxOmtInputThread asynchronously; join it
                                // so queued JniUniquePtr#destroy() tasks finish before the runner
                                // executes LifetimeAssert.assertAllInstancesDestroyedForTesting().
                                try {
                                    inputThread.join(LATCH_TIMEOUT_MS);
                                } catch (InterruptedException e) {
                                    Thread.currentThread().interrupt();
                                }
                                if (inputThread.isAlive()) {
                                    throw new IllegalStateException(
                                            "OmniboxOmtInputThread did not terminate on destroy()");
                                }
                                mOverlayView = null;
                                mDropdown = null;
                                sContentView.removeAllViews();
                            });
                });
    }

    private static BlockingNativesBarrier installBlockingNativesBarrier() {
        // Capture the default SuggestionsOmtInputAnchorJni instance before installing sOverride so
        // the barrier can forward to GEN_JNI methods without recursion. ResettersForTesting runs in
        // LIFO order, so mAllowNativeRegister.countDown() unblocks OmniboxOmtInputThread before
        // setUp()'s resetter calls inputThread.join() if an assertion fails mid-test.
        SuggestionsOmtInputAnchor.Natives natives = SuggestionsOmtInputAnchorJni.get();
        BlockingNativesBarrier barrier = new BlockingNativesBarrier(natives);
        SuggestionsOmtInputAnchorJni.setInstanceForTesting(barrier);
        ResettersForTesting.register(barrier.mAllowNativeRegister::countDown);
        return barrier;
    }

    private void postBlockingTaskToInputHandler(
            CountDownLatch handlerBlocked, CountDownLatch unblockHandler) {
        ResettersForTesting.register(unblockHandler::countDown);
        mOverlayView
                .getInputHandlerForTesting()
                .post(
                        () -> {
                            handlerBlocked.countDown();
                            try {
                                unblockHandler.await(LATCH_TIMEOUT_MS, TimeUnit.MILLISECONDS);
                            } catch (InterruptedException e) {
                                Thread.currentThread().interrupt();
                            }
                        });
    }

    private void setDropdownVisibilityOnUiThread(int visibility) {
        ThreadUtils.runOnUiThreadBlocking(() -> mDropdown.setVisibility(visibility));
    }

    private int getOverlayVisibilityOnUiThread() {
        return ThreadUtils.runOnUiThreadBlocking(mOverlayView::getVisibility);
    }

    private boolean awaitInputHandlerIdle() throws InterruptedException {
        CountDownLatch latch = new CountDownLatch(1);
        mOverlayView.getInputHandlerForTesting().post(latch::countDown);
        return latch.await(LATCH_TIMEOUT_MS, TimeUnit.MILLISECONDS);
    }

    private void dispatchDropdownEdgeGestureZonesOnUiThread(int leftOverlap, int rightOverlap) {
        int[] dropdownLocation = new int[2];
        mDropdown.getLocationInWindow(dropdownLocation);
        int leftOffset = dropdownLocation[0];
        int rightOffset =
                Math.max(
                        0,
                        mDropdown.getRootView().getWidth() - (leftOffset + mDropdown.getWidth()));
        int left = leftOverlap > 0 ? leftOffset + leftOverlap : 0;
        int right = rightOverlap > 0 ? rightOffset + rightOverlap : 0;
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(
                                WindowInsetsCompat.Type.systemGestures(),
                                Insets.of(left, /* top= */ 0, right, /* bottom= */ 0))
                        .build();
        ViewCompat.dispatchApplyWindowInsets(sContentView, insets);
    }

    /**
     * Exercises the interleaving where {@code OmniboxOmtInputThread} passes {@code
     * mSurfaceGeneration} validation and pauses right before native registration while the UI
     * thread hides the dropdown and {@code SurfaceView.releaseSurfaces()} zeroes the Java {@link
     * SurfaceControl}'s {@code mNativeObject}. Resuming {@code OmniboxOmtInputThread} verifies the
     * UI-thread-acquired {@code ScopedSurfaceControl} keeps native registration valid and allows a
     * subsequent session to recover.
     */
    @Test
    @SmallTest
    @Feature("Omnibox")
    public void testSurfaceDestroyedBeforeNativeRegister_doesNotCrashOnReleasedSurfaceControl()
            throws InterruptedException {
        BlockingNativesBarrier barrier = installBlockingNativesBarrier();
        assertEquals(View.GONE, getOverlayVisibilityOnUiThread());

        setDropdownVisibilityOnUiThread(View.VISIBLE);
        assertTrue(barrier.mEnteredRegister.await(LATCH_TIMEOUT_MS, TimeUnit.MILLISECONDS));
        assertEquals(View.VISIBLE, getOverlayVisibilityOnUiThread());
        assertEquals(1, barrier.mAcquireCount.get());
        SurfaceControl surfaceControl =
                ThreadUtils.runOnUiThreadBlocking(mOverlayView::getSurfaceControl);
        assertNotNull(surfaceControl);
        assertTrue(surfaceControl.isValid());

        // Hide on UI thread while OmniboxOmtInputThread is paused right before native registration.
        setDropdownVisibilityOnUiThread(View.GONE);
        assertEquals(View.GONE, getOverlayVisibilityOnUiThread());
        assertFalse(surfaceControl.isValid());

        barrier.mAllowNativeRegister.countDown();
        assertTrue(awaitInputHandlerIdle());

        // Verify a subsequent visibility session acquires and registers a live receiver cleanly.
        setDropdownVisibilityOnUiThread(View.VISIBLE);
        CriteriaHelper.pollUiThread(() -> mOverlayView.getHolder().getSurface().isValid());
        assertTrue(awaitInputHandlerIdle());
        assertEquals(View.VISIBLE, getOverlayVisibilityOnUiThread());
        assertEquals(2, barrier.mAcquireCount.get());
        assertEquals(2, barrier.mRegisterCallCount.get());
        assertTrue(barrier.mLastRegisterSucceeded.get());
    }

    /**
     * Exercises the complementary race where {@code surfaceCreated()} acquires {@code
     * ScopedSurfaceControl} on the UI thread, then {@code surfaceDestroyed()} advances {@code
     * mSurfaceGeneration} before the queued task starts on {@code OmniboxOmtInputThread}. Verifies
     * {@code registerInputReceiver} is skipped while {@code finally} still releases the native
     * {@code ASurfaceControl} handle (checked via {@code LifetimeAssert} on teardown).
     */
    @Test
    @SmallTest
    @Feature("Omnibox")
    public void testSurfaceDestroyedWhileInputThreadBlocked_skipsRegisterAndReleasesSurfaceControl()
            throws InterruptedException {
        BlockingNativesBarrier barrier = installBlockingNativesBarrier();
        CountDownLatch handlerBlocked = new CountDownLatch(1);
        CountDownLatch unblockInputThread = new CountDownLatch(1);
        postBlockingTaskToInputHandler(handlerBlocked, unblockInputThread);
        assertTrue(handlerBlocked.await(LATCH_TIMEOUT_MS, TimeUnit.MILLISECONDS));
        assertEquals(View.GONE, getOverlayVisibilityOnUiThread());

        setDropdownVisibilityOnUiThread(View.VISIBLE);
        AtomicReference<SurfaceControl> surfaceRef = new AtomicReference<>();
        CriteriaHelper.pollUiThread(
                () -> {
                    SurfaceControl sc = mOverlayView.getSurfaceControl();
                    if (sc == null || !sc.isValid()) return false;
                    surfaceRef.set(sc);
                    return true;
                });
        assertEquals(View.VISIBLE, getOverlayVisibilityOnUiThread());
        assertEquals(1, barrier.mAcquireCount.get());

        // Destroy the surface before the queued registration task runs on OmniboxOmtInputThread.
        setDropdownVisibilityOnUiThread(View.GONE);
        assertEquals(View.GONE, getOverlayVisibilityOnUiThread());
        assertFalse(surfaceRef.get().isValid());

        // Unblock OmniboxOmtInputThread and verify the stale generation skips native registration
        // while finally still destroys ScopedSurfaceControl (checked by LifetimeAssert on
        // teardown).
        unblockInputThread.countDown();
        assertTrue(awaitInputHandlerIdle());
        assertEquals(0, barrier.mRegisterCallCount.get());
    }

    @Test
    @SmallTest
    @Feature("Omnibox")
    public void testOverlayBounds_updatesDynamicallyWithSystemGestures() {
        setDropdownVisibilityOnUiThread(View.VISIBLE);
        CriteriaHelper.pollUiThread(() -> mDropdown.getWidth() > 0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    int dropdownWidth = mDropdown.getWidth();
                    int dropdownLeft = mDropdown.getLeft();
                    int endInset = mOverlayView.getEndActionButtonInsetPx();
                    int smallGestureZoneWidth = endInset / 2;
                    int largeGestureZoneWidth = endInset + 40;
                    boolean isRtl = mDropdown.getLayoutDirection() == View.LAYOUT_DIRECTION_RTL;

                    assertEquals(View.VISIBLE, mOverlayView.getVisibility());

                    // Gesture zone narrower than endInset: end edge keeps wider endInset.
                    dispatchDropdownEdgeGestureZonesOnUiThread(
                            smallGestureZoneWidth, smallGestureZoneWidth);
                    assertEquals(
                            (float) (dropdownLeft + (isRtl ? endInset : smallGestureZoneWidth)),
                            mOverlayView.getTranslationX(),
                            /* delta= */ 0f);
                    assertEquals(
                            dropdownWidth - smallGestureZoneWidth - endInset,
                            mOverlayView.getLayoutParams().width);

                    // Gesture zone wider than endInset dominates both edges.
                    dispatchDropdownEdgeGestureZonesOnUiThread(
                            largeGestureZoneWidth, largeGestureZoneWidth);
                    assertEquals(
                            (float) (dropdownLeft + largeGestureZoneWidth),
                            mOverlayView.getTranslationX(),
                            /* delta= */ 0f);
                    assertEquals(
                            dropdownWidth - largeGestureZoneWidth - largeGestureZoneWidth,
                            mOverlayView.getLayoutParams().width);

                    // Clearing gesture zones (e.g., 3-button nav) leaves only the endInset margin.
                    dispatchDropdownEdgeGestureZonesOnUiThread(
                            /* leftOverlap= */ 0, /* rightOverlap= */ 0);
                    assertEquals(
                            (float) (dropdownLeft + (isRtl ? endInset : 0)),
                            mOverlayView.getTranslationX(),
                            /* delta= */ 0f);
                    assertEquals(dropdownWidth - endInset, mOverlayView.getLayoutParams().width);
                });
    }

    /**
     * Forwarding {@link SuggestionsOmtInputAnchor.Natives} wrapper that delegates every call to the
     * JNI implementation while synchronizing {@code OmniboxOmtInputThread} right after {@link
     * SuggestionsOmtOverlayView} passes {@code mSurfaceGeneration} validation.
     *
     * <p>This eliminates thread-timing sleeps or CPU contention while still executing the unmocked
     * native {@code AcquireSurfaceControl}, {@code RegisterInputReceiver}, and {@code
     * ASurfaceControl_release} code paths.
     */
    private static final class BlockingNativesBarrier implements SuggestionsOmtInputAnchor.Natives {
        final CountDownLatch mEnteredRegister = new CountDownLatch(1);
        final CountDownLatch mAllowNativeRegister = new CountDownLatch(1);
        final AtomicInteger mAcquireCount = new AtomicInteger();
        final AtomicInteger mRegisterCallCount = new AtomicInteger();
        final AtomicBoolean mLastRegisterSucceeded = new AtomicBoolean();
        private final SuggestionsOmtInputAnchor.Natives mNatives;

        BlockingNativesBarrier(SuggestionsOmtInputAnchor.Natives natives) {
            mNatives = natives;
        }

        @Override
        public @Nullable JniUniquePtr<NativeSurfaceControl> acquireSurfaceControl(
                SurfaceControl surfaceControl) {
            JniUniquePtr<NativeSurfaceControl> result =
                    mNatives.acquireSurfaceControl(surfaceControl);
            if (result != null) {
                mAcquireCount.incrementAndGet();
            }
            return result;
        }

        @Override
        public @Nullable JniUniquePtr<NativeOmtInputReceiverState> registerInputReceiver(
                JniPtr<NativeSurfaceControl> surfaceControl,
                InputTransferToken mainWindowToken,
                Runnable onTouchTransferred,
                Runnable onHoverDetected) {
            mEnteredRegister.countDown();
            // Return null rather than throwing AssertionError on OmniboxOmtInputThread: an uncaught
            // exception on a background HandlerThread triggers Android's global crash handler and
            // aborts the entire @Batch(PER_CLASS) instrumentation process.
            try {
                if (!mAllowNativeRegister.await(LATCH_TIMEOUT_MS, TimeUnit.MILLISECONDS)) {
                    return null;
                }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                return null;
            }
            mRegisterCallCount.incrementAndGet();
            JniUniquePtr<NativeOmtInputReceiverState> state =
                    mNatives.registerInputReceiver(
                            surfaceControl, mainWindowToken, onTouchTransferred, onHoverDetected);
            mLastRegisterSucceeded.set(state != null);
            return state;
        }
    }
}
