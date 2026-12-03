// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.util;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.provider.Settings;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;

import androidx.test.espresso.AppNotIdleException;
import androidx.test.espresso.PerformException;
import androidx.test.espresso.UiController;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.time.Duration;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;
import java.util.function.Function;

/** Unit tests for {@link ForgivingClickAction}. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class ForgivingClickActionUnitTest {
    private static final class FakeUiController implements UiController {
        public final List<MotionEvent> capturedSequenceEvents = new ArrayList<>();
        public final List<Long> loopDelays = new ArrayList<>();
        public int sequenceCalls;
        public int singleEventCalls;

        private final View mTargetView;
        private @Nullable Function<Iterable<MotionEvent>, Boolean> mSequenceHandler;
        private @Nullable Function<MotionEvent, Boolean> mSingleEventHandler;

        FakeUiController(View targetView) {
            mTargetView = targetView;
        }

        void setSequenceHandler(Function<Iterable<MotionEvent>, Boolean> handler) {
            mSequenceHandler = handler;
        }

        void setSingleEventHandler(Function<MotionEvent, Boolean> handler) {
            mSingleEventHandler = handler;
        }

        @Override
        public boolean injectMotionEvent(MotionEvent event) {
            singleEventCalls++;
            if (mSingleEventHandler != null && !mSingleEventHandler.apply(event)) {
                return false;
            }
            mTargetView.dispatchTouchEvent(event);
            return true;
        }

        @Override
        public boolean injectMotionEventSequence(Iterable<MotionEvent> events) {
            sequenceCalls++;
            for (MotionEvent event : events) {
                capturedSequenceEvents.add(event);
            }
            if (mSequenceHandler != null) {
                return mSequenceHandler.apply(events);
            }
            for (MotionEvent event : events) {
                mTargetView.dispatchTouchEvent(event);
            }
            return true;
        }

        @Override
        public boolean injectKeyEvent(KeyEvent event) {
            return true;
        }

        @Override
        public boolean injectString(String str) {
            return true;
        }

        @Override
        public void loopMainThreadUntilIdle() {
            ShadowLooper.idleMainLooper();
        }

        @Override
        public void loopMainThreadForAtLeast(long millisDelay) {
            loopDelays.add(millisDelay);
            ShadowLooper.idleMainLooper(millisDelay, TimeUnit.MILLISECONDS);
        }
    }

    private View mView;
    private FakeUiController mUiController;
    private boolean mClickFired;
    private boolean mLongClickFired;

    @Before
    public void setUp() {
        Settings.Global.putFloat(
                ContextUtils.getApplicationContext().getContentResolver(),
                Settings.Global.ANIMATOR_DURATION_SCALE,
                0.0f);
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        mView = new View(activity);
        activity.setContentView(mView);
        mView.layout(0, 0, 100, 100);
        mView.setOnClickListener(_ -> mClickFired = true);
        mView.setOnLongClickListener(
                _ -> {
                    mLongClickFired = true;
                    return true;
                });
        mUiController = new FakeUiController(mView);
    }

    @Test
    public void testForgivingClick_animationsDisabled_atomicTapWithoutSettleWait() {
        int longPressTimeout = ViewConfiguration.getLongPressTimeout();
        List<Integer> actions = new ArrayList<>();
        List<Long> eventTimes = new ArrayList<>();
        mUiController.setSequenceHandler(
                events -> {
                    for (MotionEvent event : events) {
                        actions.add(event.getActionMasked());
                        eventTimes.add(event.getEventTime());
                        mView.dispatchTouchEvent(event);
                        if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                            ShadowSystemClock.advanceBy(Duration.ofMillis(longPressTimeout + 100));
                        }
                    }
                    return true;
                });

        ForgivingClickAction.forgivingClick().perform(mUiController, mView);
        ShadowLooper.idleMainLooper();

        assertEquals(1, mUiController.sequenceCalls);
        assertEquals(0, mUiController.singleEventCalls);
        assertEquals(List.of(MotionEvent.ACTION_DOWN, MotionEvent.ACTION_UP), actions);
        assertTrue(eventTimes.get(1) - eventTimes.get(0) < longPressTimeout);

        int pressedStateDuration = ViewConfiguration.getPressedStateDuration();
        List<Long> expectedDelays =
                pressedStateDuration > 0 ? List.of((long) pressedStateDuration) : List.of();
        assertEquals(expectedDelays, mUiController.loopDelays);

        assertTrue(mClickFired);
        assertFalse(mLongClickFired);
    }

    @Test
    public void testForgivingClick_animationsEnabled_delegatesToTapSingle() {
        ForgivingClickAction clickAction = ForgivingClickAction.forgivingClick();
        Settings.Global.putFloat(
                ContextUtils.getApplicationContext().getContentResolver(),
                Settings.Global.ANIMATOR_DURATION_SCALE,
                1.0f);

        clickAction.perform(mUiController, mView);
        ShadowLooper.idleMainLooper();

        assertEquals(0, mUiController.sequenceCalls);
        assertTrue(mUiController.singleEventCalls > 0);
        assertTrue(mClickFired);

        long expectedTapSettleWait = (long) (1.5f * ViewConfiguration.getTapTimeout());
        assertTrue(mUiController.loopDelays.contains(expectedTapSettleWait));
    }

    @Test
    public void testForgivingClick_withRollbackAction_usesTapSingle() {
        ForgivingClickAction.forgivingClick(ForgivingClickAction.forgivingClick())
                .perform(mUiController, mView);
        ShadowLooper.idleMainLooper();

        assertEquals(0, mUiController.sequenceCalls);
        assertTrue(mUiController.singleEventCalls > 0);
        assertTrue(mClickFired);
    }

    @Test
    public void testForgivingClick_appNotIdleAfterInjectionCompletes_forgivenAndRecyclesEvents() {
        mUiController.setSequenceHandler(
                _ -> {
                    throw AppNotIdleException.create(
                            List.of("MAIN_LOOPER_HAS_IDLED"), "Animation running");
                });

        ForgivingClickAction.forgivingClick().perform(mUiController, mView);

        assertEquals(1, mUiController.sequenceCalls);
        assertEquals(List.of(), mUiController.loopDelays);
        assertEquals(2, mUiController.capturedSequenceEvents.size());
        for (MotionEvent event : mUiController.capturedSequenceEvents) {
            assertThrows(RuntimeException.class, event::recycle);
        }
    }

    @Test
    public void testForgivingClick_appNotIdleBeforeInjectionCompletes_notForgivenAndNotRecycled() {
        mUiController.setSequenceHandler(
                _ -> {
                    throw AppNotIdleException.create(
                            List.of("MOTION_INJECTION_HAS_COMPLETED", "MAIN_LOOPER_HAS_IDLED"),
                            "Injection incomplete");
                });

        ForgivingClickAction clickAction = ForgivingClickAction.forgivingClick();
        PerformException exception =
                assertThrows(
                        PerformException.class, () -> clickAction.perform(mUiController, mView));
        assertTrue(exception.getCause() instanceof AppNotIdleException);
        assertEquals(2, mUiController.capturedSequenceEvents.size());
        for (MotionEvent event : mUiController.capturedSequenceEvents) {
            event.recycle();
        }
    }

    @Test
    public void testForgivingClick_appNotIdleDuringCancel_notForgivenAndRecyclesEvents() {
        mUiController.setSequenceHandler(_ -> false);
        mUiController.setSingleEventHandler(
                event -> {
                    if (event.getActionMasked() == MotionEvent.ACTION_CANCEL) {
                        throw AppNotIdleException.create(
                                List.of("MAIN_LOOPER_HAS_IDLED"), "Animation running");
                    }
                    return true;
                });

        ForgivingClickAction clickAction = ForgivingClickAction.forgivingClick();
        PerformException exception =
                assertThrows(
                        PerformException.class, () -> clickAction.perform(mUiController, mView));
        assertTrue(exception.getCause() instanceof AppNotIdleException);
        assertEquals(1, mUiController.sequenceCalls);
        assertEquals(1, mUiController.singleEventCalls);
        assertEquals(2, mUiController.capturedSequenceEvents.size());
        for (MotionEvent event : mUiController.capturedSequenceEvents) {
            assertThrows(RuntimeException.class, event::recycle);
        }
    }
}
