// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.webapk.shell_apk.h2o;

import static org.chromium.webapk.shell_apk.h2o.SplashUtils.createScaledBitmapAndCanvas;

import android.app.Activity;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.drawable.AdaptiveIconDrawable;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.os.Build.VERSION_CODES;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.ImageView;

import androidx.annotation.RequiresApi;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.webapk.shell_apk.R;
import org.chromium.webapk.shell_apk.WebApkUtils;

/** Contains splash screen related utility methods that require Android S APIs. */
@NullMarked
class SplashUtilsForS {
    private SplashUtilsForS() {}

    /** A listener for the Android S+ splash screen. */
    public interface SplashscreenShownListener {
        /**
         * Called once the splash screen has been shown and a screenshot has been created. {@link
         * android.window.SplashScreenView#remove()} is called right after this returns.
         */
        void onSplashScreenShown(SplashUtils.Screenshot screenshot);
    }

    /** Registers a listener for the Android S splash screen. */
    @RequiresApi(api = VERSION_CODES.S)
    public static void listenForSplashScreen(
            Activity activity, SplashscreenShownListener listener) {
        activity.getSplashScreen()
                .setOnExitAnimationListener(
                        splashView -> {
                            try {
                                Resources resources = activity.getResources();
                                int backgroundColor =
                                        WebApkUtils.inDarkMode(activity)
                                                ? WebApkUtils.getColor(
                                                        resources,
                                                        R.color.dark_background_color_non_empty)
                                                : WebApkUtils.getColor(
                                                        resources,
                                                        R.color.background_color_non_empty);
                                SplashUtils.Screenshot screenshot;
                                try {
                                    screenshot =
                                            screenshotSplashScreenView(
                                                    splashView,
                                                    splashView.getIconView(),
                                                    backgroundColor,
                                                    SplashContentProvider.MAX_TRANSFER_SIZE_BYTES);
                                } catch (OutOfMemoryError e) {
                                    // Launch without a screenshot rather than crash.
                                    screenshot = new SplashUtils.Screenshot(null, 0, 0);
                                }
                                listener.onSplashScreenShown(screenshot);
                            } finally {
                                splashView.remove();
                            }
                        });
    }

    /**
     * Renders a screenshot of the passed-in Android S {@link android.window.SplashScreenView}
     * suitable for Chrome to display for a seamless WebAPK shell-to-Chrome transition.
     *
     * <p>The screenshot spans the full window, including the system and caption bar regions, so the
     * root window bounds are used. If the view has not finished layout yet, the window bounds from
     * {@link android.view.WindowManager} are used.
     *
     * <p>When {@code iconView} is valid, it is drawn at its offset relative to the window bounds so
     * that non-origin freeform desktop windows remain properly centered. If the OS starting window
     * omits {@code iconView} or provides it before layout ({@code 0x0}), this method falls back to
     * inflating and screenshotting the shell's own splash view via {@link
     * SplashUtils#createAndImmediatelyScreenshotSplashView}.
     *
     * @return The screenshot together with the logical size of the area that it covers.
     */
    @RequiresApi(api = VERSION_CODES.S)
    private static SplashUtils.Screenshot screenshotSplashScreenView(
            View splashView, @Nullable View iconView, int backgroundColor, int maxSizeBytes) {
        View boundsView = splashView;
        View rootView = splashView.getRootView();
        if (rootView != null && rootView.getWidth() > 0 && rootView.getHeight() > 0) {
            boundsView = rootView;
        }
        int width = boundsView.getWidth();
        int height = boundsView.getHeight();
        if (width <= 0 || height <= 0) {
            // The OS can hand over the SplashScreenView before it has been laid out. Use the
            // Activity's window bounds instead.
            Context context = splashView.getContext();
            if (context instanceof Activity) {
                Rect bounds =
                        ((Activity) context)
                                .getWindowManager()
                                .getCurrentWindowMetrics()
                                .getBounds();
                width = bounds.width();
                height = bounds.height();
            }
        }
        width = Math.max(1, width);
        height = Math.max(1, height);

        // On warm launches, rapid restarts, or desktop windowing, WindowManager can provide a
        // starting window with a null iconView or before layout finishes (0x0). In that case,
        // screenshot our own splash view so we don't display a blank splash screen without an
        // icon.
        if (iconView == null || iconView.getWidth() <= 0 || iconView.getHeight() <= 0) {
            return new SplashUtils.Screenshot(
                    SplashUtils.createAndImmediatelyScreenshotSplashView(
                            splashView.getContext(), width, height, maxSizeBytes),
                    width,
                    height);
        }

        // Instead of taking a screenshot of the splash view and cutting it down to size, we found
        // it easier to create a canvas of the correct size, fill it with the background color and
        // then just draw the app icon in the appropriate place.
        SplashUtils.BitmapAndCanvas pair = createScaledBitmapAndCanvas(width, height, maxSizeBytes);

        Paint paint = new Paint();
        paint.setColor(backgroundColor);
        pair.canvas.drawRect(0, 0, width, height, paint);

        int[] iconLoc = new int[2];
        int[] boundsLoc = new int[2];
        iconView.getLocationOnScreen(iconLoc);
        boundsView.getLocationOnScreen(boundsLoc);
        pair.canvas.translate(iconLoc[0] - boundsLoc[0], iconLoc[1] - boundsLoc[1]);
        iconView.draw(pair.canvas);
        return new SplashUtils.Screenshot(pair.bitmap, width, height);
    }

    /**
     * Creates a View with a splash screen.
     *
     * <p>Unlike {@link SplashUtils#createSplashView}, this splash screen will be an approximation
     * of the splash screen generated by Android S+ (the main difference being that there is no app
     * title).
     *
     * <p>This is used when the browser has been killed by Android for memory reasons, but the shell
     * APK is still alive. When this happens we want to show a splash screen, but no longer have
     * access to the one that was used to launch the shell APK (since we don't want to keep the
     * ~12MB (see MAX_TRANSFER_SIZE_BYTES) image around for longer than needed). We create an
     * approximation of the Android S splash screen instead (which is good enough since the user
     * will never see them side by side).
     *
     * <p>In addition, this view is also used by {@link SplashActivity} during launch while
     * selecting and launching the host browser.
     *
     * <p>Once attached to a window, the icon is centered on the full window (including the system
     * and caption bar regions) so that it matches the OS starting window, even if this view is
     * inset from the system bars.
     */
    static View createSplashView(Context context) {
        View view = LayoutInflater.from(context).inflate(R.layout.splash_screen_view, null);
        ImageView imageView = view.findViewById(R.id.splashscreen_icon_view);
        Drawable icon = getOsSplashIcon(context.getResources());
        if (icon != null && imageView != null) {
            // Mask the icon like the OS starting window does so that it doesn't change when this
            // view replaces that window. AdaptiveIconDrawable paints transparent pixels black, so
            // fill its background layer with the view's background.
            imageView.setImageDrawable(
                    new AdaptiveIconDrawable(
                            new ColorDrawable(getBackgroundColor(view, context)), icon));
        }
        if (imageView != null) {
            view.addOnLayoutChangeListener(
                    (v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
                        View rootView = v.getRootView();
                        if (rootView != null
                                && rootView != v
                                && rootView.getWidth() > 0
                                && rootView.getHeight() > 0) {
                            int[] rootLoc = new int[2];
                            int[] viewLoc = new int[2];
                            rootView.getLocationOnScreen(rootLoc);
                            v.getLocationOnScreen(viewLoc);
                            int topInDecor = viewLoc[1] - rootLoc[1];
                            int leftInDecor = viewLoc[0] - rootLoc[0];
                            float targetCenterY = rootView.getHeight() / 2f;
                            float currentCenterY = topInDecor + v.getHeight() / 2f;
                            imageView.setTranslationY(targetCenterY - currentCenterY);
                            float targetCenterX = rootView.getWidth() / 2f;
                            float currentCenterX = leftInDecor + v.getWidth() / 2f;
                            imageView.setTranslationX(targetCenterX - currentCenterX);
                        }
                    });
        }
        return view;
    }

    private static @Nullable Drawable getOsSplashIcon(Resources resources) {
        try {
            return resources.getDrawable(R.drawable.os_splash_icon, null);
        } catch (Resources.NotFoundException e) {
            return null;
        }
    }

    /**
     * Returns the background color of the splash view. Use this rather than {@link
     * WebApkUtils#inDarkMode}: WebAPKs minted without the -night resources show a light splash
     * screen even in dark mode.
     */
    static int getBackgroundColor(View view, Context context) {
        Drawable background = view.getBackground();
        if (background instanceof ColorDrawable) {
            return ((ColorDrawable) background).getColor();
        }
        Resources resources = context.getResources();
        return WebApkUtils.inDarkMode(context)
                ? WebApkUtils.getColor(resources, R.color.dark_background_color_non_empty)
                : WebApkUtils.getColor(resources, R.color.background_color_non_empty);
    }
}
