// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme.chrome_colors;

import android.content.Context;
import android.graphics.drawable.Drawable;

import androidx.annotation.ColorInt;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Objects;

@NullMarked
/** A subclass of NtpThemeColorInfo, manually created by the user from a hex string. */
public class NtpThemeColorFromHexInfo extends NtpThemeColorInfo {
    public final @ColorInt @Nullable Integer backgroundColorLight;
    public final @ColorInt @Nullable Integer backgroundColorDark;
    public final @ColorInt int primaryColorLight;
    public final @ColorInt int primaryColorDark;

    /**
     * Create a NtpThemeColorFromHexInfo.
     *
     * @param backgroundColor The background color, or null if unset (resolved lazily from the
     *     Activity's default NTP background color).
     * @param primaryColor The primary color.
     */
    public NtpThemeColorFromHexInfo(
            @ColorInt @Nullable Integer backgroundColor, @ColorInt int primaryColor) {
        this(backgroundColor, backgroundColor, primaryColor, primaryColor);
    }

    /**
     * Create a NtpThemeColorFromHexInfo.
     *
     * @param backgroundColorLight The background color in light mode, or null if unset.
     * @param backgroundColorDark The background color in dark mode, or null if unset.
     * @param primaryColorLight The primary color in light mode.
     * @param primaryColorDark The primary color in dark mode.
     */
    public NtpThemeColorFromHexInfo(
            @ColorInt @Nullable Integer backgroundColorLight,
            @ColorInt @Nullable Integer backgroundColorDark,
            @ColorInt int primaryColorLight,
            @ColorInt int primaryColorDark) {
        super();
        this.backgroundColorLight = backgroundColorLight;
        this.backgroundColorDark = backgroundColorDark;
        this.primaryColorLight = primaryColorLight;
        this.primaryColorDark = primaryColorDark;
    }

    @Override
    public Drawable createIconDrawable(Context context) {
        @ColorInt
        int backgroundColor =
                backgroundColorLight != null
                        ? backgroundColorLight
                        : NtpThemeColorUtils.getDefaultBackgroundColor(context);
        @ColorInt int highlightColor = calculateHighlightColorForColorPalette(primaryColorLight);
        return NtpThemeColorUtils.createColoredCircle(
                context, backgroundColor, primaryColorLight, highlightColor);
    }

    @Override
    public boolean equals(@Nullable Object obj) {
        if (obj == null) return false;

        if (obj instanceof NtpThemeColorFromHexInfo other) {
            return primaryColorLight == other.primaryColorLight
                    && primaryColorDark == other.primaryColorDark
                    && Objects.equals(backgroundColorLight, other.backgroundColorLight)
                    && Objects.equals(backgroundColorDark, other.backgroundColorDark);
        }
        return false;
    }

    @Override
    public int hashCode() {
        return Objects.hash(
                super.hashCode(),
                primaryColorLight,
                primaryColorDark,
                backgroundColorLight,
                backgroundColorDark);
    }
}
