// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import android.content.Context;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.util.DisplayMetrics;
import android.view.Display;
import android.view.WindowManager;
import android.view.WindowMetrics;

import androidx.annotation.Px;
import androidx.annotation.RequiresApi;

import org.chromium.base.ContextUtils;
import org.chromium.base.StrictModeContext;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Locale;
import java.util.Objects;
import java.util.regex.Pattern;

/**
 * Immutable specification of a simulated display: width and height in pixels, and density in dpi.
 *
 * <p>The values are validated on construction against the limits the OS applies to overlay
 * displays. The OS silently ignores an overlay display outside those limits, so a spec that would
 * be ignored fails here instead.
 *
 * <p>Use one of the presets, or construct a custom spec when a test needs specific geometry.
 */
@NullMarked
public final class DisplaySpec {
    /** Smallest width or height, in pixels, the OS accepts for an overlay display. */
    public static final @Px int MIN_SIZE_PX = 100;

    /** Largest width or height, in pixels, the OS accepts for an overlay display. */
    public static final @Px int MAX_SIZE_PX = 4096;

    /** Lowest density the OS accepts for an overlay display: {@link DisplayMetrics#DENSITY_LOW}. */
    public static final int MIN_DENSITY_DPI = DisplayMetrics.DENSITY_LOW;

    /**
     * Highest density the OS accepts for an overlay display: {@link
     * DisplayMetrics#DENSITY_XXXHIGH}.
     */
    public static final int MAX_DENSITY_DPI = DisplayMetrics.DENSITY_XXXHIGH;

    /** A standard 1080p external monitor: 1920x1080 px at 160 dpi (1920x1080 dp). */
    public static final DisplaySpec FHD_LANDSCAPE_160 = new DisplaySpec(1920, 1080, 160);

    /**
     * A phone-sized display: 1080x2400 px at 420 dpi (about 411x914 dp). Its smallest width is
     * below the 600 dp tablet threshold, so per-display phone-versus-tablet decisions flip even
     * though the host device is a desktop.
     */
    public static final DisplaySpec PHONE_SIZED = new DisplaySpec(1080, 2400, 420);

    /**
     * A rotated 27-inch QHD external monitor: 1440x2560 px at 149 dpi (about 1546x2749 dp).
     * Exercises portrait orientation and a non-standard density.
     */
    public static final DisplaySpec QHD_PORTRAIT_149 = new DisplaySpec(1440, 2560, 149);

    /**
     * Characters the OS accepts in an overlay display's {@code unique_id}. An id with any other
     * character, such as an upper-case letter or a hyphen, makes the OS drop the whole display.
     */
    private static final Pattern UNIQUE_ID_PATTERN = Pattern.compile("[a-z0-9_]+");

    private static final String FLAG_EXTERNAL = "external";
    private static final String FLAG_UNIQUE_ID_PREFIX = "unique_id=";
    private static final String FLAG_DISABLE_WINDOW_INTERACTION = "disable_window_interaction";

    // ---- Instance state ----

    private final int mWidthPx;
    private final int mHeightPx;
    private final int mDensityDpi;

    /**
     * @param widthPx Width in pixels, from {@link #MIN_SIZE_PX} to {@link #MAX_SIZE_PX}.
     * @param heightPx Height in pixels, from {@link #MIN_SIZE_PX} to {@link #MAX_SIZE_PX}.
     * @param densityDpi Density in dpi, from {@link #MIN_DENSITY_DPI} to {@link #MAX_DENSITY_DPI}.
     * @throws IllegalArgumentException if any value is outside its range.
     */
    public DisplaySpec(@Px int widthPx, @Px int heightPx, int densityDpi)
            throws IllegalArgumentException {
        checkRange("width", widthPx, MIN_SIZE_PX, MAX_SIZE_PX);
        checkRange("height", heightPx, MIN_SIZE_PX, MAX_SIZE_PX);
        checkRange("density", densityDpi, MIN_DENSITY_DPI, MAX_DENSITY_DPI);
        mWidthPx = widthPx;
        mHeightPx = heightPx;
        mDensityDpi = densityDpi;
    }

    /**
     * Returns a spec matching the device's primary display: its width, height and density, read
     * when this is called.
     *
     * <p>The values come from {@link WindowManager#getCurrentWindowMetrics()} of a window context
     * on the primary display, which is not attached to any window and so reports the whole display
     * area.
     *
     * @throws IllegalArgumentException if the primary display is outside the overlay limits.
     * @throws IllegalStateException below Android 14, where window metrics carry no density.
     */
    public static DisplaySpec sameAsPrimary()
            throws IllegalArgumentException, IllegalStateException {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            throw new IllegalStateException("sameAsPrimary() needs Android 14 or later");
        }
        WindowMetrics metrics = getPrimaryWindowMetrics();
        Rect bounds = metrics.getBounds();
        return new DisplaySpec(bounds.width(), bounds.height(), getDensityDpi(metrics));
    }

    /**
     * Returns a 1920x1080 px spec whose density differs from the device's primary display: 240 dpi
     * if the primary display is at 160 dpi, and 160 dpi otherwise. The primary display's density is
     * read when this is called, as in {@link #sameAsPrimary()}.
     *
     * <p>Moving a window to a display of different density makes the OS recreate its activity
     * unless the activity handles density changes itself.
     *
     * @throws IllegalStateException below Android 14, where window metrics carry no density.
     */
    public static DisplaySpec differentDensityFromPrimary() throws IllegalStateException {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            throw new IllegalStateException(
                    "differentDensityFromPrimary() needs Android 14 or later");
        }
        int primaryDensityDpi = getDensityDpi(getPrimaryWindowMetrics());
        return new DisplaySpec(1920, 1080, primaryDensityDpi == 160 ? 240 : 160);
    }

    /**
     * Returns the {@link WindowMetrics} of a window context on the primary display, which is not
     * attached to any window and so reports the whole display area.
     *
     * @throws IllegalStateException if the primary display is not available.
     */
    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    private static WindowMetrics getPrimaryWindowMetrics() throws IllegalStateException {
        Context context = ContextUtils.getApplicationContext();
        DisplayManager displayManager = context.getSystemService(DisplayManager.class);
        Display primary = displayManager.getDisplay(Display.DEFAULT_DISPLAY);
        if (primary == null) {
            throw new IllegalStateException("The primary display is not available");
        }

        Context windowContext;
        // `createWindowContext` on some devices writes to disk. See crbug.com/1408587.
        try (StrictModeContext ignored = StrictModeContext.allowAllThreadPolicies()) {
            windowContext =
                    context.createWindowContext(
                            primary, WindowManager.LayoutParams.TYPE_APPLICATION, null);
        }
        return windowContext.getSystemService(WindowManager.class).getCurrentWindowMetrics();
    }

    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    private static int getDensityDpi(WindowMetrics metrics) {
        return Math.round(metrics.getDensity() * DisplayMetrics.DENSITY_DEFAULT);
    }

    /** Returns the width in pixels. */
    public @Px int getWidthPx() {
        return mWidthPx;
    }

    /** Returns the height in pixels. */
    public @Px int getHeightPx() {
        return mHeightPx;
    }

    /** Returns the density in dpi. */
    public int getDensityDpi() {
        return mDensityDpi;
    }

    /**
     * Encodes this spec as one entry of the {@code overlay_display_devices} global setting, with
     * the {@code external}, {@code unique_id} and {@code disable_window_interaction} flags.
     *
     * @param uniqueId The display's unique id. Only lower-case letters, digits and underscores.
     * @throws IllegalArgumentException if {@code uniqueId} is empty or has any other character.
     */
    String toOverlaySetting(String uniqueId) throws IllegalArgumentException {
        if (!isValidUniqueId(uniqueId)) {
            throw new IllegalArgumentException(
                    "Invalid unique_id \""
                            + uniqueId
                            + "\": only lower-case letters, digits and underscores are allowed");
        }
        return String.format(
                Locale.US,
                "%dx%d/%d,%s,%s%s,%s",
                mWidthPx,
                mHeightPx,
                mDensityDpi,
                FLAG_EXTERNAL,
                FLAG_UNIQUE_ID_PREFIX,
                uniqueId,
                FLAG_DISABLE_WINDOW_INTERACTION);
    }

    /** Returns whether the OS accepts {@code uniqueId} as an overlay display's unique id. */
    static boolean isValidUniqueId(String uniqueId) {
        return UNIQUE_ID_PATTERN.matcher(uniqueId).matches();
    }

    private static void checkRange(String name, int value, int min, int max)
            throws IllegalArgumentException {
        if (value < min || value > max) {
            throw new IllegalArgumentException(
                    String.format(
                            Locale.US,
                            "Display %s %d is outside the overlay display limits [%d, %d]",
                            name,
                            value,
                            min,
                            max));
        }
    }

    @Override
    public boolean equals(@Nullable Object other) {
        if (this == other) return true;
        if (!(other instanceof DisplaySpec)) return false;
        DisplaySpec that = (DisplaySpec) other;
        return mWidthPx == that.mWidthPx
                && mHeightPx == that.mHeightPx
                && mDensityDpi == that.mDensityDpi;
    }

    @Override
    public int hashCode() {
        return Objects.hash(mWidthPx, mHeightPx, mDensityDpi);
    }

    @Override
    public String toString() {
        return String.format(Locale.US, "DisplaySpec{%dx%d/%d}", mWidthPx, mHeightPx, mDensityDpi);
    }
}
