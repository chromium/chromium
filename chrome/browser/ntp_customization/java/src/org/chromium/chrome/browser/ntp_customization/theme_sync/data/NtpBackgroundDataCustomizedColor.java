// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme_sync.data;

import android.content.Context;
import android.graphics.drawable.Drawable;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.json.JSONException;
import org.json.JSONObject;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorFromHexInfo;

import java.util.Objects;

/** Data class for NTP customized background color. */
@NullMarked
public class NtpBackgroundDataCustomizedColor extends NtpBackgroundDataBase {
    @VisibleForTesting static final String PRIMARY_COLOR_LIGHT_MODE_KEY = "primaryColorLight";
    @VisibleForTesting static final String PRIMARY_COLOR_DARK_MODE_KEY = "primaryColorDark";

    @VisibleForTesting
    static final String NTP_BACKGROUND_COLOR_LIGHT_MODE_KEY = "ntpBackgroundColorLight";

    @VisibleForTesting
    static final String NTP_BACKGROUND_COLOR_DARK_MODE_KEY = "ntpBackgroundColorDark";

    private final NtpThemeColorFromHexInfo mNtpThemeColorFromHexInfo;

    /**
     * @param platformType The type of platform where this NTP background data comes from.
     * @param primaryColorLight The primary color in light mode.
     * @param primaryColorDark The primary color in dark mode.
     * @param ntpBackgroundColorLight The background color in light mode, or null if unset.
     * @param ntpBackgroundColorDark The background color in dark mode, or null if unset.
     */
    public NtpBackgroundDataCustomizedColor(
            @PlatformType int platformType,
            @ColorInt int primaryColorLight,
            @ColorInt int primaryColorDark,
            @ColorInt @Nullable Integer ntpBackgroundColorLight,
            @ColorInt @Nullable Integer ntpBackgroundColorDark) {
        this(
                platformType,
                new NtpThemeColorFromHexInfo(
                        ntpBackgroundColorLight,
                        ntpBackgroundColorDark,
                        primaryColorLight,
                        primaryColorDark));
    }

    /**
     * @param platformType The type of platform where this NTP background data comes from.
     * @param ntpThemeColorFromHexInfo The corresponding instance of {@link
     *     NtpThemeColorFromHexInfo}.
     */
    public NtpBackgroundDataCustomizedColor(
            @PlatformType int platformType, NtpThemeColorFromHexInfo ntpThemeColorFromHexInfo) {
        super(platformType);
        mNtpThemeColorFromHexInfo = ntpThemeColorFromHexInfo;
    }

    /** Returns the primary color in light mode. */
    public @ColorInt int getPrimaryColorLight() {
        return mNtpThemeColorFromHexInfo.primaryColorLight;
    }

    /** Returns the primary color in dark mode. */
    public @ColorInt int getPrimaryColorDark() {
        return mNtpThemeColorFromHexInfo.primaryColorDark;
    }

    /** Returns the background color in light mode, or null if unset. */
    public @ColorInt @Nullable Integer getNtpBackgroundColorLight() {
        return mNtpThemeColorFromHexInfo.backgroundColorLight;
    }

    /** Returns the background color in dark mode, or null if unset. */
    public @ColorInt @Nullable Integer getNtpBackgroundColorDark() {
        return mNtpThemeColorFromHexInfo.backgroundColorDark;
    }

    /** Returns the instance of {@link NtpThemeColorFromHexInfo}. */
    public NtpThemeColorFromHexInfo getNtpThemeColorFromHexInfo() {
        return mNtpThemeColorFromHexInfo;
    }

    // NtpBackgroundDataBase implementations.
    @Override
    public @NtpBackgroundType int getBackgroundType() {
        return NtpBackgroundType.COLOR_FROM_HEX;
    }

    @Override
    public @Nullable Drawable createImageDrawable(Context context) {
        return mNtpThemeColorFromHexInfo.createIconDrawable(context);
    }

    @Override
    public JSONObject toJson() throws JSONException {
        JSONObject jsonObject = super.toJson();
        jsonObject.put(PRIMARY_COLOR_LIGHT_MODE_KEY, mNtpThemeColorFromHexInfo.primaryColorLight);
        jsonObject.put(PRIMARY_COLOR_DARK_MODE_KEY, mNtpThemeColorFromHexInfo.primaryColorDark);
        jsonObject.put(
                NTP_BACKGROUND_COLOR_LIGHT_MODE_KEY,
                mNtpThemeColorFromHexInfo.backgroundColorLight);
        jsonObject.put(
                NTP_BACKGROUND_COLOR_DARK_MODE_KEY, mNtpThemeColorFromHexInfo.backgroundColorDark);
        return jsonObject;
    }

    @Override
    public boolean equals(@Nullable Object obj) {
        if (obj instanceof NtpBackgroundDataCustomizedColor other) {
            return super.equals(obj)
                    && mNtpThemeColorFromHexInfo.equals(other.getNtpThemeColorFromHexInfo());
        }
        return false;
    }

    @Override
    public int hashCode() {
        return Objects.hash(super.hashCode(), mNtpThemeColorFromHexInfo);
    }

    /** Returns the NtpBackgroundDataCustomizedColor object from the given JSON. */
    public static NtpBackgroundDataCustomizedColor fromJson(JSONObject json) throws JSONException {
        @ColorInt
        Integer backgroundColorLight =
                !json.isNull(NTP_BACKGROUND_COLOR_LIGHT_MODE_KEY)
                        ? json.getInt(NTP_BACKGROUND_COLOR_LIGHT_MODE_KEY)
                        : null;
        @ColorInt
        Integer backgroundColorDark =
                !json.isNull(NTP_BACKGROUND_COLOR_DARK_MODE_KEY)
                        ? json.getInt(NTP_BACKGROUND_COLOR_DARK_MODE_KEY)
                        : null;
        return new NtpBackgroundDataCustomizedColor(
                json.getInt(PLATFORM_TYPE_KEY),
                json.getInt(PRIMARY_COLOR_LIGHT_MODE_KEY),
                json.getInt(PRIMARY_COLOR_DARK_MODE_KEY),
                backgroundColorLight,
                backgroundColorDark);
    }
}
