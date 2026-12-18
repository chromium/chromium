// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.webapk.shell_apk.h2o;

import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.AdaptiveIconDrawable;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.InsetDrawable;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.window.SplashScreen;
import android.window.SplashScreenView;

import org.junit.Assert;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;

import org.chromium.webapk.shell_apk.R;

/** Unit tests for {@link SplashUtils}. */
@RunWith(RobolectricTestRunner.class)
public final class SplashUtilsUnitTest {
    /**
     * Test that SplashUtils sets the correct dark background color when the system is in night
     * mode.
     */
    @Test
    @Config(qualifiers = "night")
    public void testSplashScreenBackgroundWhenNightMode() {
        Activity testActivity = Robolectric.buildActivity(Activity.class).setup().get();
        View view = SplashUtils.createSplashView(testActivity);

        ColorDrawable background = (ColorDrawable) view.getBackground();

        Assert.assertEquals(Color.parseColor("#202020"), background.getColor());
    }

    @Test
    @Config(sdk = 31)
    public void testCreateSplashViewForS() {
        Activity testActivity = Robolectric.buildActivity(Activity.class).setup().get();
        View view = SplashUtilsForS.createSplashView(testActivity);
        Assert.assertNotNull(view);
        ImageView iconView = view.findViewById(R.id.splashscreen_icon_view);
        Assert.assertNotNull(iconView);

        // The icon is @drawable/os_splash_icon (26.5% inset for the template's non-maskable icon)
        // on the splash background.
        Assert.assertTrue(iconView.getDrawable() instanceof AdaptiveIconDrawable);
        AdaptiveIconDrawable icon = (AdaptiveIconDrawable) iconView.getDrawable();
        int expectedIntrinsicSize =
                Math.round(
                        SplashUtilsForS.STARTING_SURFACE_DEFAULT_ICON_SIZE_DP
                                * testActivity.getResources().getDisplayMetrics().density);
        Assert.assertEquals(expectedIntrinsicSize, icon.getIntrinsicWidth());
        Assert.assertEquals(expectedIntrinsicSize, icon.getIntrinsicHeight());
        Assert.assertTrue(icon.getForeground() instanceof InsetDrawable);
        InsetDrawable foreground = (InsetDrawable) icon.getForeground();
        Assert.assertTrue(foreground.getDrawable() instanceof BitmapDrawable);
        foreground.setBounds(0, 0, 1000, 1000);
        Rect padding = new Rect();
        foreground.getPadding(padding);
        Assert.assertEquals(new Rect(265, 265, 265, 265), padding);
        Assert.assertEquals(
                ((ColorDrawable) view.getBackground()).getColor(),
                ((ColorDrawable) icon.getBackground()).getColor());
    }

    @Test
    @Config(sdk = 31, qualifiers = "night")
    public void testCreateSplashViewForSWhenNightMode() {
        Activity testActivity = Robolectric.buildActivity(Activity.class).setup().get();
        View view = SplashUtilsForS.createSplashView(testActivity);
        ImageView iconView = view.findViewById(R.id.splashscreen_icon_view);
        AdaptiveIconDrawable icon = (AdaptiveIconDrawable) iconView.getDrawable();

        Assert.assertEquals(
                Color.parseColor("#202020"), ((ColorDrawable) view.getBackground()).getColor());
        Assert.assertEquals(
                Color.parseColor("#202020"), ((ColorDrawable) icon.getBackground()).getColor());
    }

    /** Test that the icon background follows the view's background, not the night mode. */
    @Test
    @Config(sdk = 31, qualifiers = "night")
    public void testGetBackgroundColorUsesViewBackground() {
        Activity testActivity = Robolectric.buildActivity(Activity.class).setup().get();
        View lightView = new View(testActivity);
        lightView.setBackgroundColor(Color.WHITE);
        Assert.assertEquals(
                Color.WHITE, SplashUtilsForS.getBackgroundColor(lightView, testActivity));

        // Without a color background, fall back to the night mode.
        Assert.assertEquals(
                Color.parseColor("#202020"),
                SplashUtilsForS.getBackgroundColor(new View(testActivity), testActivity));
        Assert.assertEquals(
                Color.parseColor("#202020"),
                SplashUtilsForS.getBackgroundColor(null, testActivity));
    }

    /** Test that {@code @drawable/os_splash_icon} insets the template's non-maskable icon. */
    @Test
    @Config(sdk = 31)
    public void testOsSplashIconIsInsetForNonMaskableSplashIcon() {
        Activity testActivity = Robolectric.buildActivity(Activity.class).setup().get();
        Resources resources = testActivity.getResources();

        Assert.assertFalse(resources.getBoolean(R.bool.is_splash_icon_maskable));
        Assert.assertEquals(
                0.265f, resources.getFraction(R.fraction.splash_icon_inset, 1, 1), 0.0005f);
        // The minting server switches to this value for maskable icons.
        Assert.assertEquals(
                0f,
                resources.getFraction(R.fraction.splash_icon_inset_for_maskable_true, 1, 1),
                0f);
        Assert.assertEquals(
                0.265f,
                resources.getFraction(R.fraction.splash_icon_inset_for_maskable_false, 1, 1),
                0.0005f);

        Drawable drawable = resources.getDrawable(R.drawable.os_splash_icon, null);
        Assert.assertTrue(drawable instanceof InsetDrawable);
        drawable.setBounds(0, 0, 1000, 1000);
        Rect padding = new Rect();
        drawable.getPadding(padding);
        Assert.assertEquals(265, padding.left);
        Assert.assertEquals(265, padding.top);
        Assert.assertEquals(265, padding.right);
        Assert.assertEquals(265, padding.bottom);
    }

    @Test
    @Config(sdk = 31)
    public void testCreateAndImmediatelyScreenshotSplashView() {
        Activity testActivity = Robolectric.buildActivity(Activity.class).setup().get();
        Bitmap bitmap =
                SplashUtils.createAndImmediatelyScreenshotSplashView(
                        testActivity, 100, 100, SplashContentProvider.MAX_TRANSFER_SIZE_BYTES);
        Assert.assertNotNull(bitmap);
        Assert.assertEquals(100, bitmap.getWidth());
        Assert.assertEquals(100, bitmap.getHeight());
    }

    /**
     * Test that SplashUtilsForS#createSplashView() translates the icon to the center of the root
     * view when the splash view is inset inside a parent container (e.g. below a desktop caption
     * bar).
     */
    @Test
    @Config(sdk = 31)
    public void testCreateSplashViewForSCentersIconInRootView() {
        ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class);
        Activity testActivity = controller.get();
        testActivity.setTheme(R.style.SplashTheme);
        controller.create();
        testActivity.getWindow().setDecorFitsSystemWindows(false);

        View splashView = SplashUtilsForS.createSplashView(testActivity);
        View iconView = splashView.findViewById(R.id.splashscreen_icon_view);

        // Nest splashView inside an unpadded container inside the padded parent so splashView's
        // own (left, top) stays (0, 0), matching SplashActivity#setContentView() inside an inset
        // content container.
        FrameLayout contentContainer = new FrameLayout(testActivity);
        contentContainer.addView(
                splashView,
                new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT,
                        FrameLayout.LayoutParams.MATCH_PARENT));

        FrameLayout parent = new FrameLayout(testActivity);
        parent.setPadding(0, 100, 0, 0);
        parent.addView(
                contentContainer,
                new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT,
                        FrameLayout.LayoutParams.MATCH_PARENT));
        testActivity.setContentView(parent);
        controller.visible();

        // Attach to window so View#getLocationOnScreen() reflects child offsets in DecorView.
        // Window center is (50, 150); inset splashView occupies y=[100, 300] with center (50, 200).
        View decorView = testActivity.getWindow().getDecorView();
        decorView.measure(
                View.MeasureSpec.makeMeasureSpec(100, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(300, View.MeasureSpec.EXACTLY));
        decorView.layout(0, 0, 100, 300);

        Assert.assertEquals(0f, iconView.getTranslationX(), 0f);
        Assert.assertEquals(-50f, iconView.getTranslationY(), 0f);

        // Asymmetric horizontal and vertical insets: window center is (100, 150); splashView
        // occupies x=[60, 180], y=[100, 300] with center (120, 200).
        parent.setPadding(60, 100, 20, 0);
        decorView.measure(
                View.MeasureSpec.makeMeasureSpec(200, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(300, View.MeasureSpec.EXACTLY));
        decorView.layout(0, 0, 200, 300);

        Assert.assertEquals(-20f, iconView.getTranslationX(), 0f);
        Assert.assertEquals(-50f, iconView.getTranslationY(), 0f);
    }

    @Test
    @Config(sdk = 31)
    @SuppressWarnings("DoNotMock") // TODO(567604165): Remove mocking of Views / Activities
    public void testSkipSplashScreenExitAnimationRemovesSplashScreenView() {
        Activity realActivity = Robolectric.buildActivity(Activity.class).setup().get();
        Activity spyActivity = spy(realActivity);
        SplashScreen mockSplashScreen = mock(SplashScreen.class);
        doReturn(mockSplashScreen).when(spyActivity).getSplashScreen();

        SplashUtilsForS.skipSplashScreenExitAnimation(spyActivity);

        ArgumentCaptor<SplashScreen.OnExitAnimationListener> listenerCaptor =
                ArgumentCaptor.forClass(SplashScreen.OnExitAnimationListener.class);
        verify(mockSplashScreen).setOnExitAnimationListener(listenerCaptor.capture());

        SplashScreenView mockSplashScreenView = mock(SplashScreenView.class);
        listenerCaptor.getValue().onSplashScreenExit(mockSplashScreenView);
        verify(mockSplashScreenView).remove();
    }

    /**
     * Test that SplashUtils#screenshotView() zeroes the icon's translation while drawing a
     * full-window screenshot and restores it afterward, so the icon is not offset twice in the
     * screenshot and the on-screen splash view does not move.
     */
    @Test
    @Config(sdk = 31)
    public void testScreenshotViewFullWindowRestoresIconTranslation() {
        Activity testActivity = Robolectric.buildActivity(Activity.class).setup().get();
        View view = SplashUtilsForS.createSplashView(testActivity);
        view.measure(
                View.MeasureSpec.makeMeasureSpec(100, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(200, View.MeasureSpec.EXACTLY));
        view.layout(0, 0, 100, 200);
        ImageView iconView = view.findViewById(R.id.splashscreen_icon_view);
        float[] drawnTranslation = {Float.NaN, Float.NaN};
        iconView.setImageDrawable(
                new ColorDrawable() {
                    @Override
                    public void draw(Canvas canvas) {
                        drawnTranslation[0] = iconView.getTranslationX();
                        drawnTranslation[1] = iconView.getTranslationY();
                    }
                });
        iconView.setTranslationX(12f);
        iconView.setTranslationY(-34f);

        Bitmap bitmap =
                SplashUtils.screenshotView(
                        view,
                        /* fullWindow= */ true,
                        SplashContentProvider.MAX_TRANSFER_SIZE_BYTES);

        Assert.assertNotNull(bitmap);
        Assert.assertEquals(0f, drawnTranslation[0], 0f);
        Assert.assertEquals(0f, drawnTranslation[1], 0f);
        Assert.assertEquals(12f, iconView.getTranslationX(), 0f);
        Assert.assertEquals(-34f, iconView.getTranslationY(), 0f);
    }

    /**
     * Test that SplashUtils#screenshotView() zeroes the icon's translation before drawing, returns
     * null, and still restores the icon's translation when drawing throws OutOfMemoryError.
     */
    @Test
    @Config(sdk = 31)
    public void testScreenshotViewOutOfMemoryRestoresIconTranslation() {
        Activity testActivity = Robolectric.buildActivity(Activity.class).setup().get();
        View view = SplashUtilsForS.createSplashView(testActivity);
        view.measure(
                View.MeasureSpec.makeMeasureSpec(100, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(200, View.MeasureSpec.EXACTLY));
        view.layout(0, 0, 100, 200);
        ImageView iconView = view.findViewById(R.id.splashscreen_icon_view);
        float[] drawnTranslation = {Float.NaN, Float.NaN};
        iconView.setImageDrawable(
                new ColorDrawable() {
                    @Override
                    public void draw(Canvas canvas) {
                        drawnTranslation[0] = iconView.getTranslationX();
                        drawnTranslation[1] = iconView.getTranslationY();
                        throw new OutOfMemoryError();
                    }
                });
        iconView.setTranslationX(12f);
        iconView.setTranslationY(-34f);

        Bitmap bitmap =
                SplashUtils.screenshotView(
                        view,
                        /* fullWindow= */ true,
                        SplashContentProvider.MAX_TRANSFER_SIZE_BYTES);

        Assert.assertNull(bitmap);
        Assert.assertEquals(0f, drawnTranslation[0], 0f);
        Assert.assertEquals(0f, drawnTranslation[1], 0f);
        Assert.assertEquals(12f, iconView.getTranslationX(), 0f);
        Assert.assertEquals(-34f, iconView.getTranslationY(), 0f);
    }
}
