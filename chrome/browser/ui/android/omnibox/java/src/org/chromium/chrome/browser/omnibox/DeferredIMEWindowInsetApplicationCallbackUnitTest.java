// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;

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
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowPausedSystemClock;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.insets.InsetObserver.WindowInsetsConsumer.InsetConsumerSource;

import java.lang.ref.WeakReference;
import java.time.Duration;

/** Unit tests for {@link DeferredIMEWindowInsetApplicationCallback}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DeferredIMEWindowInsetApplicationCallbackUnitTest {
    private static final Insets STATUS_BAR_INSETS = Insets.of(0, 62, 0, 0);
    private static final Insets NAV_BAR_INSETS = Insets.of(0, 0, 0, 84);

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private DeferredIMEWindowInsetApplicationCallback mCallback;
    private WindowInsetsCompat.Builder mBaseWindowInsets;
    private WindowInsetsAnimationCompat mAnimation;
    private WindowInsetsAnimationCompat mAnimation2;
    private Activity mActivity;
    private View mView;

    @Mock private Runnable mUpdateRunnable;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private InsetObserver mInsetObserver;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mView = new View(mActivity);
        WeakReference<Activity> activityRef = new WeakReference<>(mActivity);
        lenient().when(mWindowAndroid.getActivity()).thenReturn(activityRef);
        lenient().when(mWindowAndroid.isDestroyed()).thenReturn(false);
        lenient().when(mWindowAndroid.getInsetObserver()).thenReturn(mInsetObserver);
        mAnimation = new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 160);
        mAnimation2 = new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 160);
        mCallback = new DeferredIMEWindowInsetApplicationCallback(mUpdateRunnable);
        mBaseWindowInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.statusBars(), STATUS_BAR_INSETS)
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), NAV_BAR_INSETS);
    }

    @Test
    public void testAnimatedkeyboardShowHide() {
        mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
        mCallback.onPrepare(mAnimation);

        WindowInsetsCompat windowInsets =
                mBaseWindowInsets
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 384))
                        .build();
        WindowInsetsCompat modifiedInsets = mCallback.onApplyWindowInsets(mView, windowInsets);

        assertEquals(Insets.NONE, modifiedInsets.getInsets(WindowInsetsCompat.Type.ime()));
        assertEquals(
                Insets.NONE, modifiedInsets.getInsets(WindowInsetsCompat.Type.navigationBars()));
        verify(mUpdateRunnable, never()).run();

        mCallback.onEnd(mAnimation);
        verify(mUpdateRunnable).run();
        assertEquals(300, mCallback.getCurrentKeyboardHeight());

        mCallback.onPrepare(mAnimation);
        windowInsets =
                mBaseWindowInsets.setInsets(WindowInsetsCompat.Type.ime(), Insets.NONE).build();
        mCallback.onApplyWindowInsets(mView, windowInsets);
        verify(mUpdateRunnable, times(2)).run();
        assertEquals(0, mCallback.getCurrentKeyboardHeight());

        mCallback.onEnd(mAnimation);
        assertEquals(0, mCallback.getCurrentKeyboardHeight());
    }

    @Test
    public void testAnimatedkeyboardShow_noNavBar() {
        mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
        mCallback.onPrepare(mAnimation);

        WindowInsetsCompat windowInsets =
                mBaseWindowInsets
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), Insets.NONE)
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 384))
                        .build();
        WindowInsetsCompat modifiedInsets = mCallback.onApplyWindowInsets(mView, windowInsets);

        assertEquals(Insets.NONE, modifiedInsets.getInsets(WindowInsetsCompat.Type.ime()));
        verify(mUpdateRunnable, never()).run();
    }

    @Test
    public void testAnimatedkeyboardShow_horizontalNavBar() {
        Insets horizontalNavbarInsets = Insets.of(0, 0, 84, 0);

        mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
        mCallback.onPrepare(mAnimation);

        WindowInsetsCompat windowInsets =
                mBaseWindowInsets
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), horizontalNavbarInsets)
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 384))
                        .build();
        WindowInsetsCompat modifiedInsets = mCallback.onApplyWindowInsets(mView, windowInsets);

        assertEquals(
                horizontalNavbarInsets,
                modifiedInsets.getInsets(WindowInsetsCompat.Type.navigationBars()));
        assertEquals(Insets.NONE, modifiedInsets.getInsets(WindowInsetsCompat.Type.ime()));
        verify(mUpdateRunnable, never()).run();
    }

    @Test
    public void testUnanimatedChange_appliedImmediately() {
        WindowInsetsCompat windowInsets =
                mBaseWindowInsets
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 384))
                        .build();
        WindowInsetsCompat modifiedInsets = mCallback.onApplyWindowInsets(mView, windowInsets);

        assertEquals(Insets.NONE, modifiedInsets.getInsets(WindowInsetsCompat.Type.ime()));
        verify(mUpdateRunnable).run();
        assertEquals(300, mCallback.getCurrentKeyboardHeight());
    }

    @Test
    public void testAttachDetach() {
        mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
        verify(mInsetObserver).addWindowInsetsAnimationListener(mCallback);
        verify(mInsetObserver)
                .addInsetsConsumer(
                        mCallback,
                        InsetConsumerSource.DEFERRED_IME_WINDOW_INSET_APPLICATION_CALLBACK);

        mCallback.detach();
        verify(mInsetObserver).removeWindowInsetsAnimationListener(mCallback);
        verify(mInsetObserver).removeInsetsConsumer(mCallback);
    }

    @Test
    public void testAttachDetach_ActivityFinishing() {
        mActivity.finish();
        mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
        verify(mInsetObserver, never()).addWindowInsetsAnimationListener(mCallback);
        verify(mInsetObserver, never())
                .addInsetsConsumer(
                        mCallback,
                        InsetConsumerSource.DEFERRED_IME_WINDOW_INSET_APPLICATION_CALLBACK);

        mCallback.detach();
        verify(mInsetObserver, never()).removeWindowInsetsAnimationListener(mCallback);
        verify(mInsetObserver, never()).removeInsetsConsumer(mCallback);
    }

    @Test
    public void testConcurrentAnimations_respectFinalOnly() {
        mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
        mCallback.onPrepare(mAnimation);

        WindowInsetsCompat windowInsets =
                mBaseWindowInsets
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 384))
                        .build();
        WindowInsetsCompat modifiedInsets = mCallback.onApplyWindowInsets(mView, windowInsets);

        assertEquals(Insets.NONE, modifiedInsets.getInsets(WindowInsetsCompat.Type.ime()));
        verify(mUpdateRunnable, never()).run();

        mCallback.onPrepare(mAnimation2);
        windowInsets =
                mBaseWindowInsets.setInsets(WindowInsetsCompat.Type.ime(), Insets.NONE).build();
        mCallback.onApplyWindowInsets(mView, windowInsets);
        // The hide cancelled out the show, so there's no effective update.
        verify(mUpdateRunnable, never()).run();
        assertEquals(0, mCallback.getCurrentKeyboardHeight());

        mCallback.onEnd(mAnimation2);
        assertEquals(0, mCallback.getCurrentKeyboardHeight());

        // The height change associated with the initial animation should be ignored.
        verify(mUpdateRunnable, never()).run();
        mCallback.onEnd(mAnimation);
        assertEquals(0, mCallback.getCurrentKeyboardHeight());
    }

    @Test
    public void testFocusToImeAnimationStartMetric_recordedOnceOnFirstImePrepare() {
        mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);

        // Non-IME animations must not trigger the metric.
        WindowInsetsAnimationCompat statusBarAnim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.statusBars(), null, 160);
        try (var noRecordWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START)
                        .build()) {
            mCallback.onPrepare(statusBarAnim);
        }

        ShadowPausedSystemClock.advanceBy(Duration.ofMillis(42));

        // First IME animation records the exact elapsed ms once; subsequent IME animations
        // (e.g. hide) in the same focus session do not re-record.
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START, 42)
                        .build()) {
            mCallback.onPrepare(mAnimation);
            mCallback.onPrepare(mAnimation2);
            mCallback.detach();
        }
    }

    @Test
    public void testFocusToImeAnimationStartMetric_recordedAcrossMultipleSessions() {
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecordTimes(
                                OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START, 2)
                        .build()) {
            mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
            mCallback.onPrepare(mAnimation);
            mCallback.detach();

            mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
            mCallback.onPrepare(mAnimation2);
            mCallback.detach();
        }
    }

    @Test
    public void testFocusToImeAnimationStartMetric_notRecordedAfterUnanimatedShow() {
        WindowInsetsCompat visibleImeInsets =
                mBaseWindowInsets
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 384))
                        .build();
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START)
                        .build()) {
            mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
            // IME appears without an animation, then later hides with an animation.
            mCallback.onApplyWindowInsets(mView, visibleImeInsets);
            mCallback.onPrepare(mAnimation);
            mCallback.detach();
        }
    }

    @Test
    public void testFocusToImeAnimationStartMetric_notRecordedWhenDetachedBeforePrepare() {
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START)
                        .build()) {
            mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
            mCallback.detach();
        }
    }

    @Test
    public void testFocusToImeAnimationStartMetric_notRecordedWhenWindowDestroyed() {
        when(mWindowAndroid.isDestroyed()).thenReturn(true);
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START)
                        .build()) {
            mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
            mCallback.onPrepare(mAnimation);
            mCallback.detach();
        }
    }

    @Test
    public void testFocusToImeAnimationStartMetric_notRecordedWhenActivityFinishing() {
        mActivity.finish();
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START)
                        .build()) {
            mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
            mCallback.onPrepare(mAnimation);
            mCallback.detach();
        }
    }

    @Test
    public void testFocusToImeAnimationStartMetric_notRecordedWhenKeyboardAlreadyShowing() {
        WindowInsetsCompat visibleImeInsets =
                mBaseWindowInsets
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 384))
                        .build();
        doAnswer(
                        inv -> {
                            mCallback.onApplyWindowInsets(mView, visibleImeInsets);
                            return null;
                        })
                .when(mInsetObserver)
                .retriggerOnApplyWindowInsets();

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START)
                        .build()) {
            mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
            // Keyboard was already visible; next onPrepare is a hide animation and must not log.
            mCallback.onPrepare(mAnimation);
            mCallback.detach();
        }
    }

    @Test
    public void testFocusToImeAnimationStartMetric_notRecordedWhenAttachedUnarmed() {
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START)
                        .build()) {
            mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ false);
            mCallback.onPrepare(mAnimation);
            mCallback.detach();
        }
    }

    @Test
    public void testFocusToImeAnimationStartMetric_reArmedAfterStandbyRecordsFromReArm() {
        mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ false);
        // Simulate multi-second dwell time in STANDBY / Fusebox picker before active focus.
        ShadowPausedSystemClock.advanceBy(Duration.ofSeconds(5));

        mCallback.armFocusToImeAnimationMetric();
        ShadowPausedSystemClock.advanceBy(Duration.ofMillis(35));

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START, 35)
                        .build()) {
            mCallback.onPrepare(mAnimation);
            mCallback.detach();
        }
    }

    @Test
    public void testFocusToImeAnimationStartMetric_cancelledWhenEnteringStandby() {
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START)
                        .build()) {
            mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ true);
            mCallback.cancelFocusToImeAnimationMetric();
            // Subsequent IME animation (e.g. web page input while in DRAFTING_NO_FOCUS) must not
            // log.
            mCallback.onPrepare(mAnimation);
            mCallback.detach();
        }
    }

    @Test
    public void testFocusToImeAnimationStartMetric_reArmIgnoredWhenDetachedOrImeVisible() {
        // Re-arming while detached is a no-op.
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START)
                        .build()) {
            mCallback.armFocusToImeAnimationMetric();
            mCallback.onPrepare(mAnimation);
        }

        // Re-arming while IME is already visible is a no-op.
        WindowInsetsCompat visibleImeInsets =
                mBaseWindowInsets
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 384))
                        .build();
        doAnswer(
                        inv -> {
                            mCallback.onApplyWindowInsets(mView, visibleImeInsets);
                            return null;
                        })
                .when(mInsetObserver)
                .retriggerOnApplyWindowInsets();

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_FOCUS_TO_IME_ANIMATION_START)
                        .build()) {
            mCallback.attach(mWindowAndroid, /* armFocusToImeMetric= */ false);
            mCallback.armFocusToImeAnimationMetric();
            mCallback.onPrepare(mAnimation);
            mCallback.detach();
        }
    }
}
