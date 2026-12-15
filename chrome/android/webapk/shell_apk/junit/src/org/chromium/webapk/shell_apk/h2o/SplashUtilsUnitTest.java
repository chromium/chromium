// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.webapk.shell_apk.h2o;

import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Robolectric.setupActivity;

import android.app.Activity;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.AdaptiveIconDrawable;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.InsetDrawable;
import android.view.View;
import android.widget.ImageView;
import android.window.SplashScreen;
import android.window.SplashScreenView;

import org.junit.Assert;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;

import org.chromium.webapk.shell_apk.R;

import java.util.concurrent.atomic.AtomicReference;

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
        Activity testActivity = setupActivity(Activity.class);
        View view = SplashUtils.createSplashView(testActivity);

        ColorDrawable background = (ColorDrawable) view.getBackground();

        Assert.assertEquals(Color.parseColor("#202020"), background.getColor());
    }

    @Test
    @Config(sdk = 31)
    public void testCreateSplashViewForS() {
        Activity testActivity = setupActivity(Activity.class);
        View view = SplashUtilsForS.createSplashView(testActivity);
        Assert.assertNotNull(view);
        ImageView iconView = view.findViewById(R.id.splashscreen_icon_view);
        Assert.assertNotNull(iconView);

        // The icon is @drawable/os_splash_icon (26.5% inset for the template's non-maskable icon)
        // on the splash background.
        Assert.assertTrue(iconView.getDrawable() instanceof AdaptiveIconDrawable);
        AdaptiveIconDrawable icon = (AdaptiveIconDrawable) iconView.getDrawable();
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
        Activity testActivity = setupActivity(Activity.class);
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
        Activity testActivity = setupActivity(Activity.class);
        View lightView = new View(testActivity);
        lightView.setBackgroundColor(Color.WHITE);
        Assert.assertEquals(
                Color.WHITE, SplashUtilsForS.getBackgroundColor(lightView, testActivity));

        // Without a color background, fall back to the night mode.
        Assert.assertEquals(
                Color.parseColor("#202020"),
                SplashUtilsForS.getBackgroundColor(new View(testActivity), testActivity));
    }

    /** Test that {@code @drawable/os_splash_icon} insets the template's non-maskable icon. */
    @Test
    @Config(sdk = 31)
    public void testOsSplashIconIsInsetForNonMaskableSplashIcon() {
        Activity testActivity = setupActivity(Activity.class);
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
        Activity testActivity = setupActivity(Activity.class);
        Bitmap bitmap =
                SplashUtils.createAndImmediatelyScreenshotSplashView(
                        testActivity, 100, 100, SplashContentProvider.MAX_TRANSFER_SIZE_BYTES);
        Assert.assertNotNull(bitmap);
        Assert.assertEquals(100, bitmap.getWidth());
        Assert.assertEquals(100, bitmap.getHeight());
    }

    /**
     * Test that SplashUtils#screenshotView() restores the icon's translation after drawing a
     * full-window screenshot, so the on-screen splash view does not move.
     */
    @Test
    @Config(sdk = 31)
    public void testScreenshotViewFullWindowRestoresIconTranslation() {
        Activity testActivity = setupActivity(Activity.class);
        View view = SplashUtilsForS.createSplashView(testActivity);
        view.measure(
                View.MeasureSpec.makeMeasureSpec(100, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(200, View.MeasureSpec.EXACTLY));
        view.layout(0, 0, 100, 200);
        View iconView = view.findViewById(R.id.splashscreen_icon_view);
        iconView.setTranslationX(12f);
        iconView.setTranslationY(-34f);

        Bitmap bitmap =
                SplashUtils.screenshotView(
                        view,
                        /* fullWindow= */ true,
                        SplashContentProvider.MAX_TRANSFER_SIZE_BYTES);

        Assert.assertNotNull(bitmap);
        Assert.assertEquals(12f, iconView.getTranslationX(), 0f);
        Assert.assertEquals(-34f, iconView.getTranslationY(), 0f);
    }

    @Test
    @Config(sdk = 31)
    @SuppressWarnings("DoNotMock") // TODO(567604165): Remove mocking of Views / Activities
    public void testListenForSplashScreenRemovesSplashScreenView() {
        Activity realActivity = setupActivity(Activity.class);
        Activity spyActivity = spy(realActivity);
        SplashScreen mockSplashScreen = mock(SplashScreen.class);
        doReturn(mockSplashScreen).when(spyActivity).getSplashScreen();

        AtomicReference<SplashUtils.Screenshot> capturedScreenshot = new AtomicReference<>();
        SplashUtilsForS.listenForSplashScreen(spyActivity, capturedScreenshot::set);

        ArgumentCaptor<SplashScreen.OnExitAnimationListener> listenerCaptor =
                ArgumentCaptor.forClass(SplashScreen.OnExitAnimationListener.class);
        verify(mockSplashScreen).setOnExitAnimationListener(listenerCaptor.capture());

        // The mock's getIconView() returns null, which exercises the fallback that screenshots
        // the shell's own splash view.
        SplashScreenView mockSplashScreenView = mock(SplashScreenView.class);
        when(mockSplashScreenView.getContext()).thenReturn(realActivity);
        when(mockSplashScreenView.getWidth()).thenReturn(100);
        when(mockSplashScreenView.getHeight()).thenReturn(100);

        listenerCaptor.getValue().onSplashScreenExit(mockSplashScreenView);

        SplashUtils.Screenshot screenshot = capturedScreenshot.get();
        Assert.assertNotNull(screenshot);
        Assert.assertNotNull(screenshot.bitmap);
        Assert.assertEquals(100, screenshot.width);
        Assert.assertEquals(100, screenshot.height);
        verify(mockSplashScreenView).remove();
    }

    /**
     * Test that the window bounds are used for the screenshot size if the OS hands over a {@link
     * SplashScreenView} that has not been laid out yet.
     */
    @Test
    @Config(sdk = 31)
    @SuppressWarnings("DoNotMock") // TODO(567604165): Remove mocking of Views / Activities
    public void testListenForSplashScreenUsesWindowBoundsBeforeLayout() {
        Activity realActivity = setupActivity(Activity.class);
        Activity spyActivity = spy(realActivity);
        SplashScreen mockSplashScreen = mock(SplashScreen.class);
        doReturn(mockSplashScreen).when(spyActivity).getSplashScreen();

        AtomicReference<SplashUtils.Screenshot> capturedScreenshot = new AtomicReference<>();
        SplashUtilsForS.listenForSplashScreen(spyActivity, capturedScreenshot::set);

        ArgumentCaptor<SplashScreen.OnExitAnimationListener> listenerCaptor =
                ArgumentCaptor.forClass(SplashScreen.OnExitAnimationListener.class);
        verify(mockSplashScreen).setOnExitAnimationListener(listenerCaptor.capture());

        // The mock's getWidth() and getHeight() return 0, like a view that has not been laid out.
        SplashScreenView mockSplashScreenView = mock(SplashScreenView.class);
        when(mockSplashScreenView.getContext()).thenReturn(realActivity);

        listenerCaptor.getValue().onSplashScreenExit(mockSplashScreenView);

        Rect windowBounds = realActivity.getWindowManager().getCurrentWindowMetrics().getBounds();
        Assert.assertTrue(windowBounds.width() > 1);
        Assert.assertTrue(windowBounds.height() > 1);

        SplashUtils.Screenshot screenshot = capturedScreenshot.get();
        Assert.assertNotNull(screenshot);
        Assert.assertNotNull(screenshot.bitmap);
        Assert.assertEquals(windowBounds.width(), screenshot.width);
        Assert.assertEquals(windowBounds.height(), screenshot.height);
    }

    /**
     * Test that without enough memory for the screenshot, the launch goes ahead without one and the
     * OS splash screen is still removed.
     */
    @Test
    @Config(sdk = 31)
    @SuppressWarnings("DoNotMock") // TODO(567604165): Remove mocking of Views / Activities
    public void testListenForSplashScreenWithoutMemoryForScreenshot() {
        AtomicReference<SplashUtils.Screenshot> capturedScreenshot = new AtomicReference<>();
        SplashScreen.OnExitAnimationListener exitListener =
                registerExitAnimationListener(capturedScreenshot::set);

        SplashScreenView mockSplashScreenView = mock(SplashScreenView.class);
        when(mockSplashScreenView.getRootView()).thenThrow(new OutOfMemoryError());

        exitListener.onSplashScreenExit(mockSplashScreenView);

        SplashUtils.Screenshot screenshot = capturedScreenshot.get();
        Assert.assertNotNull(screenshot);
        Assert.assertNull(screenshot.bitmap);
        verify(mockSplashScreenView).remove();
    }

    /** Test that the OS splash screen is removed even if the listener throws. */
    @Test
    @Config(sdk = 31)
    @SuppressWarnings("DoNotMock") // TODO(567604165): Remove mocking of Views / Activities
    public void testListenForSplashScreenRemovesSplashScreenViewIfListenerThrows() {
        SplashScreen.OnExitAnimationListener exitListener =
                registerExitAnimationListener(
                        screenshot -> {
                            throw new IllegalStateException();
                        });

        SplashScreenView mockSplashScreenView = mock(SplashScreenView.class);
        when(mockSplashScreenView.getContext()).thenReturn(setupActivity(Activity.class));
        when(mockSplashScreenView.getWidth()).thenReturn(100);
        when(mockSplashScreenView.getHeight()).thenReturn(100);

        Assert.assertThrows(
                IllegalStateException.class,
                () -> exitListener.onSplashScreenExit(mockSplashScreenView));
        verify(mockSplashScreenView).remove();
    }

    /** Calls listenForSplashScreen() and returns the exit animation listener that it registers. */
    @SuppressWarnings("DoNotMock") // TODO(567604165): Remove mocking of Views / Activities
    private static SplashScreen.OnExitAnimationListener registerExitAnimationListener(
            SplashUtilsForS.SplashscreenShownListener listener) {
        Activity spyActivity = spy(setupActivity(Activity.class));
        SplashScreen mockSplashScreen = mock(SplashScreen.class);
        doReturn(mockSplashScreen).when(spyActivity).getSplashScreen();
        SplashUtilsForS.listenForSplashScreen(spyActivity, listener);

        ArgumentCaptor<SplashScreen.OnExitAnimationListener> listenerCaptor =
                ArgumentCaptor.forClass(SplashScreen.OnExitAnimationListener.class);
        verify(mockSplashScreen).setOnExitAnimationListener(listenerCaptor.capture());
        return listenerCaptor.getValue();
    }
}
