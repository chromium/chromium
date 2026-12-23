// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.drawable.Animatable;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.view.View;
import android.widget.FrameLayout;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.GraphicsMode;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.ui.signin.R;
import org.chromium.ui.modelutil.PropertyModel;

/** Tests for {@link FullscreenSigninViewBinder} and {@link FullscreenSigninProperties}. */
@RunWith(BaseRobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class FullscreenSigninViewBinderTest {
    private ActivityController<Activity> mActivityController;
    private FrameLayout mRootView;
    private FullscreenSigninView mView;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(Activity.class).setup();
        mActivityController.windowFocusChanged(true);
        Activity activity = mActivityController.get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mRootView = new FrameLayout(activity);
        activity.setContentView(mRootView);
        RobolectricUtil.runAllBackgroundAndUi();
        mView =
                (FullscreenSigninView)
                        activity.getLayoutInflater()
                                .inflate(R.layout.fullscreen_signin_portrait_view, null);
    }

    @After
    public void tearDown() {
        mActivityController.destroy();
    }

    @Test
    public void testCreateModel_animationInitiallyHidden() {
        mView.getAnimationView().setVisibility(View.VISIBLE);
        PropertyModel model =
                FullscreenSigninProperties.createModel(
                        () -> {},
                        () -> {},
                        () -> {},
                        true,
                        0,
                        "Title",
                        "Subtitle",
                        "Dismiss",
                        false);
        assertFalse(model.get(FullscreenSigninProperties.SHOW_ANIMATION));
        FullscreenSigninViewBinder.bind(model, mView, FullscreenSigninProperties.SHOW_ANIMATION);
        assertEquals(View.GONE, mView.getAnimationView().getVisibility());
    }

    @Test
    public void testBindShowAnimation_visible() {
        mView.getAnimationView().setVisibility(View.GONE);
        PropertyModel model =
                new PropertyModel.Builder(FullscreenSigninProperties.ALL_KEYS)
                        .with(FullscreenSigninProperties.SHOW_ANIMATION, true)
                        .build();
        FullscreenSigninViewBinder.bind(model, mView, FullscreenSigninProperties.SHOW_ANIMATION);
        assertEquals(View.VISIBLE, mView.getAnimationView().getVisibility());
    }

    @Test
    public void testBindShowAnimation_gone() {
        mView.getAnimationView().setVisibility(View.VISIBLE);
        PropertyModel model =
                new PropertyModel.Builder(FullscreenSigninProperties.ALL_KEYS)
                        .with(FullscreenSigninProperties.SHOW_ANIMATION, false)
                        .build();
        FullscreenSigninViewBinder.bind(model, mView, FullscreenSigninProperties.SHOW_ANIMATION);
        assertEquals(View.GONE, mView.getAnimationView().getVisibility());
    }

    @Test
    public void testBindProfilePicture() {
        Drawable drawable = new ColorDrawable(Color.RED);
        PropertyModel model =
                new PropertyModel.Builder(FullscreenSigninProperties.ALL_KEYS)
                        .with(FullscreenSigninProperties.PROFILE_PICTURE, drawable)
                        .build();
        FullscreenSigninViewBinder.bind(model, mView, FullscreenSigninProperties.PROFILE_PICTURE);
        assertSame(drawable, mView.getIcon().getDrawable());
    }

    @Test
    public void testBindShowSigninProgressSpinner_restartsIndeterminateAnimation() {
        class TestAnimatableDrawable extends ColorDrawable implements Animatable {
            boolean mRunning;

            @Override
            public void start() {
                mRunning = true;
            }

            @Override
            public void stop() {
                mRunning = false;
            }

            @Override
            public boolean isRunning() {
                return mRunning;
            }
        }

        TestAnimatableDrawable drawable = new TestAnimatableDrawable();
        mView.getSigninProgressSpinner().setIndeterminateDrawable(drawable);
        PropertyModel model =
                new PropertyModel.Builder(FullscreenSigninProperties.ALL_KEYS)
                        .with(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER, true)
                        .build();

        // While detached, binding should not start the indeterminate drawable animation.
        FullscreenSigninViewBinder.bind(
                model, mView, FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER);
        assertEquals(View.VISIBLE, mView.getSigninProgressSpinner().getVisibility());
        assertFalse(drawable.isRunning());

        mRootView.addView(mView);
        RobolectricUtil.runAllBackgroundAndUi();
        model.set(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER, false);
        drawable.stop();
        FullscreenSigninViewBinder.bind(
                model, mView, FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER);
        assertEquals(View.GONE, mView.getSigninProgressSpinner().getVisibility());
        assertFalse(drawable.isRunning());

        model.set(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER, true);
        FullscreenSigninViewBinder.bind(
                model, mView, FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER);
        assertEquals(View.VISIBLE, mView.getSigninProgressSpinner().getVisibility());
        assertTrue(drawable.isRunning());
    }
}
