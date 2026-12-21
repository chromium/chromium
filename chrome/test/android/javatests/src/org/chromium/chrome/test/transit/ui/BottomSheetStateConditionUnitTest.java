// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.ui;

import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.containsString;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;
import android.view.Window;
import android.widget.FrameLayout;
import android.widget.TextView;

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
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.ConditionWaiter;
import org.chromium.base.test.transit.ConditionWithResult;
import org.chromium.base.test.transit.ConditionalState.Phase;
import org.chromium.base.test.transit.Station;
import org.chromium.base.test.transit.TrafficControl;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.util.ScalableTimeout;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.ui.base.ActivityWindowAndroid;

import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link BottomSheetStateCondition} and {@link BottomSheetFacility}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BottomSheetStateConditionUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ActivityWindowAndroid mWindowAndroid;
    @Mock private BottomSheetController mController;
    @Mock private BottomSheetContent mContent;

    private final UnownedUserDataHost mUserDataHost = new UnownedUserDataHost();
    private FakeChromeActivity mActivity;
    private boolean mRegisteredActivityStatus;

    private static class FakeChromeActivity extends ChromeTabbedActivity {
        private @Nullable ActivityWindowAndroid mWindowAndroid;
        private @Nullable Window mWindow;
        private boolean mFinishing;
        private boolean mDestroyed;

        @Override
        public @Nullable ActivityWindowAndroid getWindowAndroid() {
            return mWindowAndroid;
        }

        @Override
        public @Nullable Window getWindow() {
            return mWindow;
        }

        @Override
        public boolean isFinishing() {
            return mFinishing;
        }

        @Override
        public boolean isDestroyed() {
            return mDestroyed;
        }
    }

    private static class TestChromeStation extends Station<FakeChromeActivity> {
        TestChromeStation() {
            super(FakeChromeActivity.class);
        }
    }

    @Before
    public void setUp() {
        mActivity = new FakeChromeActivity();
        mActivity.mWindowAndroid = mWindowAndroid;
        BottomSheetControllerProvider.setInstanceForTesting(mController);
    }

    @After
    public void tearDown() {
        TrafficControl.hopOffPublicTransit();
        if (mRegisteredActivityStatus) {
            ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.DESTROYED);
            mRegisteredActivityStatus = false;
        }
    }

    private static void runTransition(Runnable transition) throws Throwable {
        AtomicReference<Throwable> thrown = new AtomicReference<>();
        Thread thread = new Thread(transition);
        thread.setUncaughtExceptionHandler((t, e) -> thrown.set(e));
        thread.setDaemon(true);
        thread.start();
        long timeoutMs = ScalableTimeout.scaleTimeout(2 * ConditionWaiter.MAX_TIME_TO_POLL);
        long deadlineNanos = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(timeoutMs);
        while (thread.isAlive()) {
            ShadowLooper.idleMainLooper();
            thread.join(5);
            if (thread.isAlive() && System.nanoTime() > deadlineNanos) {
                thread.interrupt();
                thread.join(100);
                if (thrown.get() != null) {
                    throw thrown.get();
                }
                fail("Timed out waiting for transition after " + timeoutMs + "ms");
            }
        }
        ShadowLooper.idleMainLooper();
        if (thrown.get() != null) {
            throw thrown.get();
        }
    }

    @Test
    public void testForStates_settledMatchReturnsController() throws Exception {
        when(mController.getSheetState()).thenReturn(SheetState.HALF);
        when(mController.getTargetSheetState()).thenReturn(SheetState.NONE);
        when(mController.getCurrentSheetContent()).thenReturn(mContent);

        BottomSheetStateCondition condition =
                BottomSheetStateCondition.forStates(
                        () -> mActivity, SheetState.HALF, SheetState.FULL);
        var result = condition.resolveWithSuppliers();

        assertTrue(result.getStatus().isFulfilled());
        assertSame(mController, result.getResult());
        assertThat(result.getStatus().getMessage(), containsString("state=HALF"));
        assertThat(result.getStatus().getMessage(), containsString("target=NONE"));
        assertThat(result.getStatus().getMessage(), containsString("content=present"));
    }

    @Test
    public void testForStates_animatingFromMatchingStateIsNotFulfilled() throws Exception {
        when(mController.getSheetState()).thenReturn(SheetState.FULL);
        when(mController.getTargetSheetState()).thenReturn(SheetState.HALF);

        BottomSheetStateCondition condition =
                BottomSheetStateCondition.forStates(() -> mActivity, SheetState.FULL);
        ConditionStatus status = condition.check();

        assertFalse(status.isFulfilled());
        assertFalse(status.isError());
        assertFalse(status.isAwaiting());
        assertThat(status.getMessage(), containsString("state=FULL"));
        assertThat(status.getMessage(), containsString("target=HALF"));
    }

    @Test
    public void testForStates_wrongOrScrollingStateIsNotFulfilled() throws Exception {
        BottomSheetStateCondition condition =
                BottomSheetStateCondition.forStates(
                        () -> mActivity, SheetState.HALF, SheetState.FULL);

        when(mController.getSheetState()).thenReturn(SheetState.SCROLLING);
        when(mController.getTargetSheetState()).thenReturn(SheetState.FULL);
        ConditionStatus scrolling = condition.check();
        assertFalse(scrolling.isFulfilled());
        assertFalse(scrolling.isError());
        assertFalse(scrolling.isAwaiting());
        assertThat(scrolling.getMessage(), containsString("state=SCROLLING"));
        assertThat(scrolling.getMessage(), containsString("target=FULL"));

        when(mController.getSheetState()).thenReturn(SheetState.PEEK);
        when(mController.getTargetSheetState()).thenReturn(SheetState.NONE);
        ConditionStatus wrongSettled = condition.check();
        assertFalse(wrongSettled.isFulfilled());
        assertFalse(wrongSettled.isError());
        assertFalse(wrongSettled.isAwaiting());
        assertThat(wrongSettled.getMessage(), containsString("state=PEEK"));
        assertThat(wrongSettled.getMessage(), containsString("target=NONE"));
    }

    @Test
    public void testForStates_missingDependenciesAreAwaiting() throws Exception {
        // Null Activity via dependOnSupplier.
        BottomSheetStateCondition nullActivity =
                BottomSheetStateCondition.forStates(() -> null, SheetState.FULL);
        assertTrue(nullActivity.check().isAwaiting());

        // Non-monotonic supplier returning null on the second get() call.
        AtomicInteger calls = new AtomicInteger();
        BottomSheetStateCondition flappingActivity =
                BottomSheetStateCondition.forStates(
                        () -> calls.getAndIncrement() == 0 ? mActivity : null, SheetState.FULL);
        assertTrue(flappingActivity.check().isAwaiting());

        // Null WindowAndroid.
        mActivity.mWindowAndroid = null;
        BottomSheetStateCondition nullWindow =
                BottomSheetStateCondition.forStates(() -> mActivity, SheetState.FULL);
        assertTrue(nullWindow.check().isAwaiting());

        // Null BottomSheetController.
        mActivity.mWindowAndroid = mWindowAndroid;
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUserDataHost);
        BottomSheetControllerProvider.setInstanceForTesting(null);
        BottomSheetStateCondition nullController =
                BottomSheetStateCondition.forStates(() -> mActivity, SheetState.FULL);
        assertTrue(nullController.check().isAwaiting());
    }

    @Test
    public void testForStates_finishingOrDestroyedHostIsError() throws Exception {
        mActivity.mFinishing = true;
        BottomSheetStateCondition finishing =
                BottomSheetStateCondition.forStates(() -> mActivity, SheetState.FULL);
        assertTrue(finishing.check().isError());

        mActivity.mFinishing = false;
        mActivity.mDestroyed = true;
        BottomSheetStateCondition destroyed =
                BottomSheetStateCondition.forStates(() -> mActivity, SheetState.FULL);
        assertTrue(destroyed.check().isError());

        mActivity.mDestroyed = false;
        when(mWindowAndroid.isDestroyed()).thenReturn(true);
        BottomSheetStateCondition destroyedWindow =
                BottomSheetStateCondition.forStates(() -> mActivity, SheetState.FULL);
        assertTrue(destroyedWindow.check().isError());
    }

    @Test
    public void testForStates_validationRejectsInvalidDuplicateAndNullArgs() {
        assertThrows(
                IllegalArgumentException.class,
                () -> BottomSheetStateCondition.forStates(() -> mActivity, SheetState.NONE));
        assertThrows(
                IllegalArgumentException.class,
                () -> BottomSheetStateCondition.forStates(() -> mActivity, SheetState.HIDDEN));
        assertThrows(
                IllegalArgumentException.class,
                () -> BottomSheetStateCondition.forStates(() -> mActivity, SheetState.SCROLLING));
        assertThrows(
                IllegalArgumentException.class,
                () -> BottomSheetStateCondition.forStates(() -> mActivity, 99));
        assertThrows(
                IllegalArgumentException.class,
                () ->
                        BottomSheetStateCondition.forStates(
                                () -> mActivity, SheetState.FULL, SheetState.FULL));
        assertThrows(
                NullPointerException.class,
                () ->
                        BottomSheetStateCondition.forStates(
                                () -> mActivity, SheetState.FULL, (int[]) null));
    }

    @Test
    public void testForHidden_returnsPlainConditionAndChecksSettledHidden() throws Exception {
        Condition condition = BottomSheetStateCondition.forHidden(() -> mActivity);
        assertFalse(condition instanceof ConditionWithResult);

        // Settled HIDDEN with null content -> fulfilled.
        when(mController.getSheetState()).thenReturn(SheetState.HIDDEN);
        when(mController.getTargetSheetState()).thenReturn(SheetState.NONE);
        when(mController.getCurrentSheetContent()).thenReturn(null);
        ConditionStatus dismissed = condition.check();
        assertTrue(dismissed.isFulfilled());
        assertThat(dismissed.getMessage(), containsString("content=null"));

        // Suppressed sheet (HIDDEN + NONE, non-null content) -> still fulfilled.
        when(mController.getCurrentSheetContent()).thenReturn(mContent);
        ConditionStatus suppressed = condition.check();
        assertTrue(suppressed.isFulfilled());
        assertThat(suppressed.getMessage(), containsString("content=present"));

        // Animating out of HIDDEN -> not fulfilled.
        when(mController.getTargetSheetState()).thenReturn(SheetState.HALF);
        assertFalse(condition.check().isFulfilled());

        // Visible settled state -> not fulfilled.
        when(mController.getSheetState()).thenReturn(SheetState.HALF);
        when(mController.getTargetSheetState()).thenReturn(SheetState.NONE);
        assertFalse(condition.check().isFulfilled());
    }

    @Test
    public void testForHidden_tornDownHostIsFulfilled() throws Exception {
        mActivity.mFinishing = true;
        assertTrue(BottomSheetStateCondition.forHidden(() -> mActivity).check().isFulfilled());

        mActivity.mFinishing = false;
        mActivity.mDestroyed = true;
        assertTrue(BottomSheetStateCondition.forHidden(() -> mActivity).check().isFulfilled());

        mActivity.mDestroyed = false;
        when(mWindowAndroid.isDestroyed()).thenReturn(true);
        assertTrue(BottomSheetStateCondition.forHidden(() -> mActivity).check().isFulfilled());
    }

    @Test
    public void testForHidden_nullActivityOrMissingWindowOrControllerIsAwaiting() throws Exception {
        ConditionStatus nullActivity = BottomSheetStateCondition.forHidden(() -> null).check();
        assertTrue(nullActivity.isAwaiting());
        assertFalse(nullActivity.isFulfilled());

        mActivity.mWindowAndroid = null;
        ConditionStatus nullWindow = BottomSheetStateCondition.forHidden(() -> mActivity).check();
        assertTrue(nullWindow.isAwaiting());
        assertFalse(nullWindow.isFulfilled());

        mActivity.mWindowAndroid = mWindowAndroid;
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUserDataHost);
        BottomSheetControllerProvider.setInstanceForTesting(null);
        ConditionStatus nullController =
                BottomSheetStateCondition.forHidden(() -> mActivity).check();
        assertTrue(nullController.isAwaiting());
        assertFalse(nullController.isFulfilled());
    }

    @Test
    public void testDescriptionsAndSheetStateToString() {
        assertEquals(
                "Bottom sheet is settled in PEEK",
                BottomSheetStateCondition.forStates(() -> mActivity, SheetState.PEEK)
                        .buildDescription());
        assertEquals(
                "Bottom sheet is settled in HALF or FULL",
                BottomSheetStateCondition.forStates(
                                () -> mActivity, SheetState.HALF, SheetState.FULL)
                        .buildDescription());
        assertEquals(
                "Bottom sheet is settled in PEEK, HALF, or FULL",
                BottomSheetStateCondition.forStates(
                                () -> mActivity, SheetState.PEEK, SheetState.HALF, SheetState.FULL)
                        .buildDescription());
        assertEquals(
                "Bottom sheet is settled in HIDDEN (or absent)",
                BottomSheetStateCondition.forHidden(() -> mActivity).buildDescription());

        assertEquals("NONE", BottomSheetStateCondition.sheetStateToString(SheetState.NONE));
        assertEquals("HIDDEN", BottomSheetStateCondition.sheetStateToString(SheetState.HIDDEN));
        assertEquals("PEEK", BottomSheetStateCondition.sheetStateToString(SheetState.PEEK));
        assertEquals("HALF", BottomSheetStateCondition.sheetStateToString(SheetState.HALF));
        assertEquals("FULL", BottomSheetStateCondition.sheetStateToString(SheetState.FULL));
        assertEquals(
                "SCROLLING", BottomSheetStateCondition.sheetStateToString(SheetState.SCROLLING));
        assertEquals("UNKNOWN(99)", BottomSheetStateCondition.sheetStateToString(99));
    }

    @Test
    public void testBottomSheetFacility_constructorInvariantsAndUnboundAsserts() {
        BottomSheetFacility<?> sheet = new BottomSheetFacility<>();
        assertNotNull(sheet.bottomSheetElement);
        assertNotNull(sheet.bottomSheetViewElement);
        assertNotNull(sheet.bottomSheetControllerElement);
        assertEquals("BSC/BottomSheetController", sheet.bottomSheetControllerElement.getId());

        // Checking conditions before binding to a host Station must assert (not return fulfilled).
        Condition enterCondition = sheet.bottomSheetControllerElement.createEnterCondition();
        Condition exitCondition = sheet.bottomSheetControllerElement.createExitCondition();
        assertThrows(AssertionError.class, enterCondition::check);
        assertThrows(AssertionError.class, exitCondition::check);

        BottomSheetFacility<?> peekSheet = new BottomSheetFacility<>(SheetState.PEEK);
        assertThrows(IllegalStateException.class, peekSheet::dismiss);
        BottomSheetFacility<?> peekOrHalfSheet =
                new BottomSheetFacility<>(SheetState.PEEK, SheetState.HALF);
        assertThrows(IllegalStateException.class, peekOrHalfSheet::dismiss);
        assertThrows(
                IllegalArgumentException.class, () -> new BottomSheetFacility<>(SheetState.HIDDEN));
    }

    @Test
    public void testBottomSheetFacility_enterReplaceAndExitTransitions() throws Throwable {
        Activity backingActivity = Robolectric.buildActivity(Activity.class).setup().get();
        FrameLayout sheetContainer = new FrameLayout(backingActivity);
        sheetContainer.setId(R.id.sheet_container);
        sheetContainer.setVisibility(View.GONE);
        // BottomSheetCoordinator detaches R.id.bottom_sheet when no content is attached, and some
        // sheet contents reuse R.id.bottom_sheet on a nested view.
        FrameLayout bottomSheetView = new FrameLayout(backingActivity);
        bottomSheetView.setId(R.id.bottom_sheet);
        FrameLayout nestedContent = new FrameLayout(backingActivity);
        nestedContent.setId(R.id.bottom_sheet);
        TextView titleView = new TextView(backingActivity);
        titleView.setText("Sheet title");
        nestedContent.addView(titleView);
        bottomSheetView.addView(nestedContent);
        backingActivity.setContentView(sheetContainer);
        ShadowLooper.idleMainLooper();

        mActivity.mWindow = backingActivity.getWindow();
        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.RESUMED);
        mRegisteredActivityStatus = true;

        AtomicInteger sheetState = new AtomicInteger(SheetState.HIDDEN);
        AtomicInteger targetState = new AtomicInteger(SheetState.NONE);
        when(mController.getSheetState()).thenAnswer(inv -> sheetState.get());
        when(mController.getTargetSheetState()).thenAnswer(inv -> targetState.get());

        TestChromeStation station = new TestChromeStation();
        runTransition(() -> TrafficControl.hopOnAt(mActivity, station));

        // Enter in PEEK.
        BottomSheetFacility<TestChromeStation> peekSheet =
                new BottomSheetFacility<>(SheetState.PEEK);
        runTransition(
                () ->
                        station.runOnUiThreadTo(
                                        () -> {
                                            sheetContainer.setVisibility(View.VISIBLE);
                                            sheetContainer.addView(bottomSheetView);
                                            sheetState.set(SheetState.PEEK);
                                            targetState.set(SheetState.NONE);
                                        })
                                .enterFacility(peekSheet));
        assertEquals(Phase.ACTIVE, peekSheet.getPhase());
        assertSame(sheetContainer, peekSheet.bottomSheetElement.value());
        assertSame(bottomSheetView, peekSheet.bottomSheetViewElement.value());
        assertSame(mController, peekSheet.bottomSheetControllerElement.value());

        // Replace PEEK with FULL without passing through HIDDEN, using public
        // declareDescendantView() directly on a concrete BottomSheetFacility.
        BottomSheetFacility<TestChromeStation> fullSheet =
                new BottomSheetFacility<>(SheetState.FULL);
        ViewElement<TextView> titleElement =
                fullSheet.declareDescendantView(TextView.class, withText("Sheet title"));
        runTransition(
                () ->
                        peekSheet
                                .runOnUiThreadTo(() -> sheetState.set(SheetState.FULL))
                                .replaceFacility(fullSheet));
        assertEquals(Phase.FINISHED, peekSheet.getPhase());
        assertEquals(Phase.ACTIVE, fullSheet.getPhase());
        assertSame(sheetContainer, fullSheet.bottomSheetElement.value());
        assertSame(bottomSheetView, fullSheet.bottomSheetViewElement.value());
        assertSame(mController, fullSheet.bottomSheetControllerElement.value());
        assertSame(titleView, titleElement.value());

        // While active with R.id.sheet_container VISIBLE, detaching R.id.bottom_sheet leaves
        // bottomSheetElement fulfilled while bottomSheetViewElement remains unfulfilled.
        sheetContainer.removeView(bottomSheetView);
        ShadowLooper.idleMainLooper();
        assertTrue(fullSheet.bottomSheetElement.createEnterCondition().check().isFulfilled());
        assertFalse(fullSheet.bottomSheetViewElement.createEnterCondition().check().isFulfilled());
        sheetContainer.addView(bottomSheetView);
        ShadowLooper.idleMainLooper();

        // Exit condition stays unfulfilled while visible, then fulfills on settled HIDDEN + GONE
        // with R.id.bottom_sheet detached.
        assertFalse(
                fullSheet.bottomSheetControllerElement.createExitCondition().check().isFulfilled());
        runTransition(
                () ->
                        fullSheet
                                .runOnUiThreadTo(
                                        () -> {
                                            sheetContainer.removeView(bottomSheetView);
                                            sheetContainer.setVisibility(View.GONE);
                                            sheetState.set(SheetState.HIDDEN);
                                            targetState.set(SheetState.NONE);
                                        })
                                .exitFacility());
        assertEquals(Phase.FINISHED, fullSheet.getPhase());
    }
}
