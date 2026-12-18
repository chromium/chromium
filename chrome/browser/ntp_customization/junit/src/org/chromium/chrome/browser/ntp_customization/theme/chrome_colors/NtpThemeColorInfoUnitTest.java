// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme.chrome_colors;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;

import android.content.Context;
import android.graphics.Color;

import androidx.annotation.ColorInt;
import androidx.core.content.ContextCompat;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ntp_customization.R;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.ui.util.ColorUtils;

/** Tests for {@link NtpThemeColorInfo}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpThemeColorInfoUnitTest {
    private Context mContext;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
        mContext.setTheme(R.style.Theme_BrowserUI_DayNight);
    }

    @Test
    public void testNtpThemeColorInfo() {
        NtpThemeColorInfo info = new NtpThemeColorInfo(NtpThemeColorId.NTP_COLORS_AQUA);

        assertEquals(NtpThemeColorId.NTP_COLORS_AQUA, info.id);
        assertEquals(R.color.ntp_color_aqua_primary, info.primaryColorResId);
        assertEquals(R.string.accessibility_ntp_aqua_color_theme, info.colorStringResId);
        assertEquals(
                mContext.getString(R.string.accessibility_ntp_aqua_color_theme),
                info.getColorName(mContext));
        assertNotNull(info.createIconDrawable(mContext));
    }

    @Test
    public void testNtpThemeColorInfo_default() {
        NtpThemeColorInfo info = new NtpThemeColorInfo(NtpThemeColorId.DEFAULT);

        assertEquals(NtpThemeColorId.DEFAULT, info.id);
        assertNull(info.getColorName(mContext));
        assertNotNull(info.createIconDrawable(mContext));
    }

    @Test
    public void testNtpThemeColorFromHexInfo() {
        @ColorInt int backgroundColor = ContextCompat.getColor(mContext, R.color.default_red);
        @ColorInt int primaryColor = ContextCompat.getColor(mContext, R.color.default_green);
        NtpThemeColorFromHexInfo info = new NtpThemeColorFromHexInfo(backgroundColor, primaryColor);

        assertEquals(Integer.valueOf(backgroundColor), info.backgroundColorLight);
        assertEquals(primaryColor, info.primaryColorLight);
        assertNull(info.getColorName(mContext));
        assertNotNull(info.createIconDrawable(mContext));
    }

    @Test
    public void testNtpThemeColorFromHexInfo_nullBackgroundColor() {
        NtpThemeColorFromHexInfo info =
                new NtpThemeColorFromHexInfo(/* backgroundColor= */ null, Color.GREEN);

        assertNull(info.backgroundColorLight);
        assertNull(info.backgroundColorDark);
        assertNotNull(info.createIconDrawable(mContext));
    }

    @Test
    public void testNtpThemeColorFromHexInfo_withLightDarkColors() {
        @ColorInt int backgroundColorLight = Color.RED;
        @ColorInt int backgroundColorDark = Color.BLUE;
        @ColorInt int primaryColorLight = Color.GREEN;
        @ColorInt int primaryColorDark = Color.YELLOW;
        NtpThemeColorFromHexInfo info =
                new NtpThemeColorFromHexInfo(
                        backgroundColorLight,
                        backgroundColorDark,
                        primaryColorLight,
                        primaryColorDark);

        assertEquals(Integer.valueOf(backgroundColorLight), info.backgroundColorLight);
        assertEquals(Integer.valueOf(backgroundColorDark), info.backgroundColorDark);
        assertEquals(primaryColorLight, info.primaryColorLight);
        assertEquals(primaryColorDark, info.primaryColorDark);
        assertNotNull(info.createIconDrawable(mContext));
    }

    @Test
    public void testEquals() {
        NtpThemeColorInfo aquaInfo = new NtpThemeColorInfo(NtpThemeColorId.NTP_COLORS_AQUA);

        NtpThemeColorInfo aquaInfo2 = new NtpThemeColorInfo(NtpThemeColorId.NTP_COLORS_AQUA);

        NtpThemeColorInfo blueInfo = new NtpThemeColorInfo(NtpThemeColorId.NTP_COLORS_BLUE);

        assertEquals(aquaInfo, aquaInfo2);
        assertNotEquals(aquaInfo, blueInfo);
        assertNotEquals(aquaInfo, null);

        int backgroundColor = ContextCompat.getColor(mContext, R.color.default_red);
        int primaryColor = ContextCompat.getColor(mContext, R.color.default_green);
        NtpThemeColorFromHexInfo hexInfo =
                new NtpThemeColorFromHexInfo(backgroundColor, primaryColor);
        NtpThemeColorFromHexInfo hexInfo1 =
                new NtpThemeColorFromHexInfo(backgroundColor, primaryColor);
        assertNotEquals(aquaInfo, hexInfo);
        assertNotEquals(new NtpThemeColorInfo(NtpThemeColorId.DEFAULT), hexInfo);
        assertEquals(hexInfo, hexInfo1);
    }

    @Test
    public void testCalculateHighlightColor() {
        @ColorInt int primaryColor = ContextCompat.getColor(mContext, R.color.default_green);
        @ColorInt
        int expectedHighlightColor = ColorUtils.setAlphaComponentWithFloat(primaryColor, 0.3f);

        assertEquals(
                expectedHighlightColor,
                NtpThemeColorInfo.calculateHighlightColorForColorPalette(primaryColor));
    }

    @Test
    public void testCalculateBackgroundColor() {
        @ColorInt int primaryColor = ContextCompat.getColor(mContext, R.color.default_green);
        @ColorInt
        int expectedBackgroundColor = ColorUtils.setAlphaComponentWithFloat(primaryColor, 0.15f);

        assertEquals(
                expectedBackgroundColor,
                NtpThemeColorInfo.calculateBackgroundColorForColorPalette(primaryColor));
    }
}
