// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static com.google.common.truth.Truth.assertThat;

import static org.hamcrest.Matchers.is;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.view.View;
import android.view.ViewGroup.LayoutParams;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.annotation.LooperMode;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link DisplayedCondition} layout- and draw-pending checks. */
@RunWith(BaseRobolectricTestRunner.class)
@LooperMode(LooperMode.Mode.PAUSED)
public class DisplayedConditionUnitTest {
    private Activity mActivity;
    private LinearLayout mContainer;
    private TextView mTargetView;
    private TextView mSiblingView;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mContainer = new LinearLayout(mActivity);
        mContainer.setOrientation(LinearLayout.VERTICAL);

        mSiblingView = new TextView(mActivity);
        mSiblingView.setText("Sibling");
        mContainer.addView(
                mSiblingView,
                new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));

        mTargetView = new TextView(mActivity);
        mTargetView.setText("Initial");
        mContainer.addView(
                mTargetView,
                new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));

        mActivity.setContentView(mContainer);
        ShadowLooper.idleMainLooper();
    }

    @Test
    public void testUnfulfilledWhileMatchedViewLayoutRequested() throws Exception {
        DisplayedCondition<TextView> condition =
                new DisplayedCondition<>(
                        withText("Updated longer label"),
                        TextView.class,
                        () -> RootSpec.activityRoot(mActivity),
                        DisplayedCondition.newOptions().build());
        condition.onStartMonitoring();

        mTargetView.setText("Updated longer label");
        assertThat(mTargetView.isLayoutRequested()).isTrue();

        ConditionStatus statusBeforeLayout = condition.check();
        assertThat(statusBeforeLayout.isFulfilled()).isFalse();
        assertThat(statusBeforeLayout.getMessage()).contains("layout requested");

        ShadowLooper.idleMainLooper();
        assertThat(mTargetView.isLayoutRequested()).isFalse();

        ConditionStatus statusAfterLayout = condition.check();
        assertThat(statusAfterLayout.isFulfilled()).isTrue();
    }

    @Test
    public void testUnfulfilledWhileSiblingRequestsRootLayout() throws Exception {
        DisplayedCondition<TextView> condition =
                new DisplayedCondition<>(
                        is(mTargetView),
                        TextView.class,
                        () -> RootSpec.activityRoot(mActivity),
                        DisplayedCondition.newOptions().build());
        condition.onStartMonitoring();

        assertThat(condition.check().isFulfilled()).isTrue();

        mSiblingView.setText("Updated sibling");
        assertThat(mTargetView.isLayoutRequested()).isFalse();
        assertThat(mActivity.getWindow().getDecorView().isLayoutRequested()).isTrue();

        ConditionStatus statusBeforeLayout = condition.check();
        assertThat(statusBeforeLayout.isFulfilled()).isFalse();
        assertThat(statusBeforeLayout.getMessage()).contains("root layout requested");

        ShadowLooper.idleMainLooper();

        ConditionStatus statusAfterLayout = condition.check();
        assertThat(statusAfterLayout.isFulfilled()).isTrue();
    }

    @Test
    public void testExpectGoneWaitsForRootLayoutButIgnoresChildLayoutRequestedFlag()
            throws Exception {
        DisplayedCondition<TextView> condition =
                new DisplayedCondition<>(
                        is(mTargetView),
                        TextView.class,
                        () -> RootSpec.activityRoot(mActivity),
                        DisplayedCondition.newOptions()
                                .withEffectiveVisibility(View.GONE)
                                .withDisplayingAtLeast(0)
                                .build());
        condition.onStartMonitoring();

        mTargetView.setVisibility(View.GONE);
        assertThat(mTargetView.isLayoutRequested()).isTrue();
        assertThat(mActivity.getWindow().getDecorView().isLayoutRequested()).isTrue();

        ConditionStatus statusBeforeLayout = condition.check();
        assertThat(statusBeforeLayout.isFulfilled()).isFalse();
        assertThat(statusBeforeLayout.getMessage()).contains("root layout requested");

        ShadowLooper.idleMainLooper();
        // ViewGroup skips layout() on GONE children, so mTargetView.isLayoutRequested() stays true
        // while the root DecorView clears its flag.
        assertThat(mTargetView.isLayoutRequested()).isTrue();
        assertThat(mActivity.getWindow().getDecorView().isLayoutRequested()).isFalse();

        ConditionStatus statusAfterLayout = condition.check();
        assertThat(statusAfterLayout.isFulfilled()).isTrue();
    }

    @Test
    public void testDirtyViewFulfilledByDefault() throws Exception {
        mActivity.getWindow().getDecorView().draw(new Canvas());
        DisplayedCondition<TextView> condition =
                new DisplayedCondition<>(
                        is(mTargetView),
                        TextView.class,
                        () -> RootSpec.activityRoot(mActivity),
                        DisplayedCondition.newOptions().build());
        condition.onStartMonitoring();

        mTargetView.invalidate();
        assertThat(mTargetView.isDirty()).isTrue();
        assertThat(condition.check().isFulfilled()).isTrue();
    }

    @Test
    public void testUnfulfilledWhileMatchedViewDirty() throws Exception {
        mActivity.getWindow().getDecorView().draw(new Canvas());
        DisplayedCondition<TextView> condition =
                new DisplayedCondition<>(
                        is(mTargetView),
                        TextView.class,
                        () -> RootSpec.activityRoot(mActivity),
                        DisplayedCondition.newOptions().withExpectNotDirty(true).build());
        condition.onStartMonitoring();
        assertThat(condition.check().isFulfilled()).isTrue();

        mTargetView.invalidate();
        assertThat(mTargetView.isLayoutRequested()).isFalse();
        assertThat(mTargetView.isDirty()).isTrue();

        ConditionStatus statusBeforeDraw = condition.check();
        assertThat(statusBeforeDraw.isFulfilled()).isFalse();
        assertThat(statusBeforeDraw.getMessage()).contains("; dirty");
        assertThat(statusBeforeDraw.getMessage()).doesNotContain("root dirty");

        mActivity.getWindow().getDecorView().draw(new Canvas());
        assertThat(mTargetView.isDirty()).isFalse();
        assertThat(condition.check().isFulfilled()).isTrue();
    }

    @Test
    public void testUnfulfilledWhileSiblingInvalidatesRoot() throws Exception {
        mActivity.getWindow().getDecorView().draw(new Canvas());
        DisplayedCondition<TextView> condition =
                new DisplayedCondition<>(
                        is(mTargetView),
                        TextView.class,
                        () -> RootSpec.activityRoot(mActivity),
                        DisplayedCondition.newOptions().withExpectNotDirty(true).build());
        condition.onStartMonitoring();
        assertThat(condition.check().isFulfilled()).isTrue();

        mSiblingView.invalidate();
        assertThat(mTargetView.isDirty()).isFalse();
        assertThat(mActivity.getWindow().getDecorView().isDirty()).isTrue();

        ConditionStatus statusBeforeDraw = condition.check();
        assertThat(statusBeforeDraw.isFulfilled()).isFalse();
        assertThat(statusBeforeDraw.getMessage()).contains("root dirty");

        mActivity.getWindow().getDecorView().draw(new Canvas());
        assertThat(condition.check().isFulfilled()).isTrue();
    }

    @Test
    public void testExpectInvisibleIgnoresChildDirtyFlagOnceRootDrawn() throws Exception {
        mActivity.getWindow().getDecorView().draw(new Canvas());
        mTargetView.invalidate();
        mTargetView.setVisibility(View.INVISIBLE);
        ShadowLooper.idleMainLooper();

        DisplayedCondition<TextView> condition =
                new DisplayedCondition<>(
                        is(mTargetView),
                        TextView.class,
                        () -> RootSpec.activityRoot(mActivity),
                        DisplayedCondition.newOptions()
                                .withEffectiveVisibility(View.INVISIBLE)
                                .withDisplayingAtLeast(0)
                                .withExpectNotDirty(true)
                                .build());
        condition.onStartMonitoring();

        ConditionStatus statusBeforeDraw = condition.check();
        assertThat(statusBeforeDraw.isFulfilled()).isFalse();
        assertThat(statusBeforeDraw.getMessage()).contains("root dirty");

        // Drawing DecorView skips INVISIBLE children (leaving mTargetView.isDirty() true) while
        // clearing DecorView.isDirty().
        mActivity.getWindow().getDecorView().draw(new Canvas());
        assertThat(mTargetView.isDirty()).isTrue();
        assertThat(mActivity.getWindow().getDecorView().isDirty()).isFalse();
        assertThat(condition.check().isFulfilled()).isTrue();
    }

    @Test
    public void testZeroSizedDirtyViewFulfilledWhenRootClean() throws Exception {
        TextView zeroView = new TextView(mActivity);
        mContainer.addView(zeroView, new LayoutParams(0, 0));
        ShadowLooper.idleMainLooper();
        mActivity.getWindow().getDecorView().draw(new Canvas());

        DisplayedCondition<TextView> condition =
                new DisplayedCondition<>(
                        is(zeroView),
                        TextView.class,
                        () -> RootSpec.activityRoot(mActivity),
                        DisplayedCondition.newOptions()
                                .withDisplayingAtLeast(0)
                                .withExpectNotDirty(true)
                                .build());
        condition.onStartMonitoring();

        // View.invalidateInternal sets PFLAG_DIRTY on a 0x0 view without propagating to parent.
        zeroView.invalidate();
        assertThat(zeroView.isDirty()).isTrue();
        assertThat(mActivity.getWindow().getDecorView().isDirty()).isFalse();
        assertThat(condition.check().isFulfilled()).isTrue();
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void testClippedOffscreenDirtyViewFulfilledWhenRootClean() throws Exception {
        FrameLayout clipContainer = new FrameLayout(mActivity);
        clipContainer.setClipChildren(true);
        TextView offscreenView = new TextView(mActivity);
        offscreenView.setText("Offscreen");
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(200, 50);
        lp.topMargin = 500;
        clipContainer.addView(offscreenView, lp);
        mContainer.addView(clipContainer, new LayoutParams(200, 100));
        ShadowLooper.idleMainLooper();

        View decorView = mActivity.getWindow().getDecorView();
        Bitmap bitmap =
                Bitmap.createBitmap(
                        Math.max(1, decorView.getWidth()),
                        Math.max(1, decorView.getHeight()),
                        Bitmap.Config.ARGB_8888);
        decorView.draw(new Canvas(bitmap));

        DisplayedCondition<TextView> condition =
                new DisplayedCondition<>(
                        is(offscreenView),
                        TextView.class,
                        () -> RootSpec.activityRoot(mActivity),
                        DisplayedCondition.newOptions()
                                .withDisplayingAtLeast(0)
                                .withExpectNotDirty(true)
                                .build());
        condition.onStartMonitoring();

        offscreenView.invalidate();
        assertThat(offscreenView.isDirty()).isTrue();
        assertThat(decorView.isDirty()).isTrue();
        ConditionStatus statusBeforeDraw = condition.check();
        assertThat(statusBeforeDraw.isFulfilled()).isFalse();
        assertThat(statusBeforeDraw.getMessage()).contains("; dirty");

        // Drawing DecorView quick-rejects the wholly clipped child (leaving its PFLAG_DIRTY set)
        // while clearing DecorView.isDirty().
        decorView.draw(new Canvas(bitmap));
        assertThat(offscreenView.isDirty()).isTrue();
        assertThat(decorView.isDirty()).isFalse();
        assertThat(condition.check().isFulfilled()).isTrue();
    }

    @Test
    public void testViewElementOptionsInitFromPreservesExpectNotDirty() {
        ViewElement.Options options = ViewElement.expectNotDirtyOption();
        assertThat(options.mExpectNotDirty).isTrue();

        ViewElement.Options copied = ViewElement.newOptions().initFrom(options).build();
        assertThat(copied.mExpectNotDirty).isTrue();

        DisplayedCondition.Options condOptions =
                ViewElement.calculateDisplayedConditionOptions(copied).build();
        assertThat(condOptions.mExpectNotDirty).isTrue();
    }
}
