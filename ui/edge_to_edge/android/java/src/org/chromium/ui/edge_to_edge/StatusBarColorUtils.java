// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.edge_to_edge;

import android.app.Activity;
import android.app.ActivityManager;
import android.graphics.Color;
import android.os.Build;
import android.view.View;
import android.view.Window;

import androidx.annotation.ColorInt;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.UiUtils;
import org.chromium.ui.util.ColorUtils;

import java.util.Map;
import java.util.WeakHashMap;

/** Utility methods for setting the device status bar color and task description colors. */
@NullMarked
public final class StatusBarColorUtils {
    private static final class TaskDescriptionColors {
        final @ColorInt int mPrimaryColor;
        final @ColorInt int mBackgroundColor;

        TaskDescriptionColors(@ColorInt int primaryColor, @ColorInt int backgroundColor) {
            mPrimaryColor = primaryColor;
            mBackgroundColor = backgroundColor;
        }

        @Override
        public boolean equals(@Nullable Object obj) {
            return obj instanceof TaskDescriptionColors other
                    && mPrimaryColor == other.mPrimaryColor
                    && mBackgroundColor == other.mBackgroundColor;
        }

        @Override
        public int hashCode() {
            return 31 * mPrimaryColor + mBackgroundColor;
        }
    }

    private static final Map<Activity, TaskDescriptionColors> sTaskDescriptionColors =
            new WeakHashMap<>();

    private StatusBarColorUtils() {}

    /**
     * Set device status bar to a given color. Also, set the status bar icons to a dark color if
     * needed.
     *
     * @param edgeToEdgeSystemBarColorHelper The interface that draws system bar color for Edge to
     *     Edge.
     * @param activity The current Activity.
     * @param color The color that the status bar should be set to.
     */
    public static void setStatusBarColor(
            @Nullable EdgeToEdgeSystemBarColorHelper edgeToEdgeSystemBarColorHelper,
            Activity activity,
            @ColorInt int color) {
        TaskDescriptionColors currentColors = sTaskDescriptionColors.get(activity);
        @ColorInt
        int backgroundColor =
                currentColors != null ? currentColors.mBackgroundColor : Color.TRANSPARENT;
        setStatusBarColor(
                edgeToEdgeSystemBarColorHelper,
                activity,
                color,
                /* forceLightIconColor= */ false,
                backgroundColor);
    }

    /**
     * Set device status bar to a given color. Also, set the status bar icons to a dark color if
     * needed.
     *
     * @param edgeToEdgeSystemBarColorHelper The interface that draws system bar color for Edge to
     *     Edge.
     * @param activity The current Activity.
     * @param color The color that the status bar should be set to.
     * @param forceLightIconColor Force to use light icon color.
     * @param taskDescriptionBackgroundColor The background color for {@link
     *     ActivityManager.TaskDescription} on Android T+ (or {@link Color#TRANSPARENT} if unset).
     */
    public static void setStatusBarColor(
            @Nullable EdgeToEdgeSystemBarColorHelper edgeToEdgeSystemBarColorHelper,
            Activity activity,
            @ColorInt int color,
            boolean forceLightIconColor,
            @ColorInt int taskDescriptionBackgroundColor) {
        setStatusBarColor(
                edgeToEdgeSystemBarColorHelper,
                activity,
                color,
                color,
                forceLightIconColor,
                taskDescriptionBackgroundColor);
    }

    /**
     * Set device status bar to a given color while computing status bar icon contrast from a
     * separate background color when needed.
     *
     * @param edgeToEdgeSystemBarColorHelper The interface that draws system bar color for Edge to
     *     Edge.
     * @param activity The current Activity.
     * @param color The color that the status bar should be set to.
     * @param iconContrastColor The background color behind the status bar icons used by {@code
     *     edgeToEdgeSystemBarColorHelper} to determine icon contrast when {@code
     *     forceLightIconColor} is false.
     * @param forceLightIconColor Force to use light icon color.
     * @param taskDescriptionBackgroundColor The background color for {@link
     *     ActivityManager.TaskDescription} on Android T+ (or {@link Color#TRANSPARENT} if unset).
     */
    public static void setStatusBarColor(
            @Nullable EdgeToEdgeSystemBarColorHelper edgeToEdgeSystemBarColorHelper,
            Activity activity,
            @ColorInt int color,
            @ColorInt int iconContrastColor,
            boolean forceLightIconColor,
            @ColorInt int taskDescriptionBackgroundColor) {
        Window window = activity.getWindow();
        final View root = window.getDecorView().getRootView();
        boolean needsDarkStatusBarIcons = !ColorUtils.shouldUseLightForegroundOnBackground(color);
        // The helper is the single source of truth whenever it is allowed to color the status
        // bar. Otherwise fall back to writing the window directly, matching legacy Tabbed Chrome.
        if (edgeToEdgeSystemBarColorHelper != null
                && edgeToEdgeSystemBarColorHelper.canSetStatusBarColor()) {
            if (iconContrastColor == color) {
                edgeToEdgeSystemBarColorHelper.setStatusBarColor(color, forceLightIconColor);
            } else {
                edgeToEdgeSystemBarColorHelper.setStatusBarColor(
                        color, iconContrastColor, forceLightIconColor);
            }
        } else {
            UiUtils.setStatusBarIconColor(root, needsDarkStatusBarIcons);
            UiUtils.setStatusBarColor(window, color);
        }

        @ColorInt int opaqueColor = ColorUtils.getOpaqueColor(color);
        TaskDescriptionColors newColors =
                new TaskDescriptionColors(opaqueColor, taskDescriptionBackgroundColor);

        if (!newColors.equals(sTaskDescriptionColors.get(activity))) {
            sTaskDescriptionColors.put(activity, newColors);
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                ActivityManager.TaskDescription.Builder builder =
                        new ActivityManager.TaskDescription.Builder()
                                .setPrimaryColor(opaqueColor)
                                .setStatusBarColor(opaqueColor);
                if (taskDescriptionBackgroundColor != Color.TRANSPARENT) {
                    builder.setBackgroundColor(taskDescriptionBackgroundColor);
                }
                activity.setTaskDescription(builder.build());
            } else {
                activity.setTaskDescription(
                        new ActivityManager.TaskDescription(null, null, opaqueColor));
            }
        }
    }
}
