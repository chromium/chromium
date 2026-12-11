// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.widget;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.graphics.drawable.AnimatedVectorDrawable;
import android.view.LayoutInflater;
import android.widget.FrameLayout;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link IphDialogView}. */
@RunWith(BaseRobolectricTestRunner.class)
public class IphDialogViewUnitTest {
    private Activity mActivity;
    private FrameLayout mRootView;
    private IphDialogView mIphDialogView;
    private TestAnimatedDrawable mDrawable;

    private static class TestAnimatedDrawable extends AnimatedVectorDrawable {
        private boolean mRunning;
        private int mStartCount;
        private int mStopCount;

        @Override
        public void start() {
            mRunning = true;
            mStartCount++;
        }

        @Override
        public void stop() {
            mRunning = false;
            mStopCount++;
        }

        @Override
        public boolean isRunning() {
            return mRunning;
        }
    }

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mRootView = new FrameLayout(mActivity);
        mRootView.setBottom(1000);
        mActivity.setContentView(mRootView);

        mIphDialogView =
                (IphDialogView)
                        LayoutInflater.from(mActivity)
                                .inflate(
                                        R.layout.iph_dialog_layout,
                                        mRootView,
                                        /* attachToRoot= */ false);
        mIphDialogView.setRootView(mRootView);
        mDrawable = new TestAnimatedDrawable();
        mIphDialogView.initialize(mDrawable, "Title", "Description");
    }

    @Test
    public void testStartAndStopIphAnimation() {
        mIphDialogView.startIphAnimation();
        assertTrue(mDrawable.isRunning());
        assertEquals(1, mDrawable.mStartCount);

        mIphDialogView.stopIphAnimation();
        assertFalse(mDrawable.isRunning());
        assertEquals(1, mDrawable.mStopCount);
    }

    @Test
    public void testOnDetachedFromWindow_StopsAnimation() {
        mRootView.addView(mIphDialogView);
        assertNotNull(mIphDialogView.getWindowToken());

        mIphDialogView.startIphAnimation();
        assertTrue(mDrawable.isRunning());

        mRootView.removeView(mIphDialogView);
        assertFalse(mDrawable.isRunning());
        assertEquals(1, mDrawable.mStopCount);
    }

    @Test
    public void testOnDetachedFromWindow_BeforeInitialize_DoesNotThrow() {
        IphDialogView uninitializedView =
                (IphDialogView)
                        LayoutInflater.from(mActivity)
                                .inflate(
                                        R.layout.iph_dialog_layout,
                                        mRootView,
                                        /* attachToRoot= */ false);
        mRootView.addView(uninitializedView);
        assertNotNull(uninitializedView.getWindowToken());
        mRootView.removeView(uninitializedView);
    }
}
