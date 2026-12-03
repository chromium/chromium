// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme.chrome_colors;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;

import static org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorUtils.INVALID_ID;

import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.LayerDrawable;
import android.os.Build;

import androidx.annotation.ColorInt;
import androidx.annotation.ColorRes;
import androidx.core.content.ContextCompat;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.R;
import org.chromium.chrome.browser.ntp_customization.policy.NtpCustomizationPolicyManager;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataCustomizedColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.theme.ChromeSemanticColorUtils;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.ui.util.ColorUtils;

import java.util.ArrayList;
import java.util.List;

/** Tests for {@link NtpThemeColorUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpThemeColorUtilsUnitTest {
    private static final int COLOR_LIST_SIZE = NtpThemeColorId.NUM_ENTRIES - 1;
    private Context mContext;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
        mContext.setTheme(R.style.Theme_BrowserUI_DayNight);
    }

    @After
    public void tearDown() {
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        ColorUtils.setInNightModeForTesting(false);
    }

    @Test
    public void testCreateNtpThemeColorInfo() {
        NtpThemeColorInfo lightBlueInfo =
                NtpThemeColorUtils.createNtpThemeColorInfo(
                        mContext, NtpThemeColorId.NTP_COLORS_AQUA);
        assertNotNull(lightBlueInfo);
        assertEquals(NtpThemeColorId.NTP_COLORS_AQUA, lightBlueInfo.id);

        NtpThemeColorInfo blueInfo =
                NtpThemeColorUtils.createNtpThemeColorInfo(
                        mContext, NtpThemeColorId.NTP_COLORS_BLUE);
        assertNotNull(blueInfo);
        assertEquals(NtpThemeColorId.NTP_COLORS_BLUE, blueInfo.id);

        NtpThemeColorInfo invalidInfo = NtpThemeColorUtils.createNtpThemeColorInfo(mContext, -1);
        assertNull(invalidInfo);
    }

    @Test
    public void testInitColorsListAndFindPrimaryColorIndex_primaryColorNull() {
        verifyInitColorsListAndFindPrimaryColorIndexReturnCorrectIndex(
                /* primaryColorInfo= */ null,
                RecyclerView.NO_POSITION,
                /* expectedSize= */ COLOR_LIST_SIZE);
    }

    @Test
    public void testInitColorsListAndFindPrimaryColorIndex_primaryColorExist() {
        verifyInitColorsListAndFindPrimaryColorIndexReturnCorrectIndex(
                NtpThemeColorUtils.createNtpThemeColorInfo(
                        mContext, NtpThemeColorId.NTP_COLORS_AQUA),
                /* expectedIndex= */ 1,
                /* expectedSize= */ COLOR_LIST_SIZE);
    }

    @Test
    public void testInitColorsListAndFindPrimaryColorIndex_customPrimaryColorWithBackgroundColor() {
        @ColorInt int primaryColor = ContextCompat.getColor(mContext, R.color.default_red);
        @ColorInt int backgroundColor = Color.GREEN;
        NtpCustomizationUtils.setBackgroundColorToSharedPreference(backgroundColor);

        verifyInitColorsListAndFindPrimaryColorIndexReturnCorrectIndex(
                new NtpThemeColorFromHexInfo(mContext, backgroundColor, primaryColor),
                /* expectedIndex= */ COLOR_LIST_SIZE,
                /* expectedSize= */ COLOR_LIST_SIZE + 1);
    }

    @Test
    public void testInitColorsListAndFindPrimaryColorIndex_customColorWithWhiteBackgroundColor() {
        @ColorInt int primaryColor = ContextCompat.getColor(mContext, R.color.default_red);
        verifyInitColorsListAndFindPrimaryColorIndexReturnCorrectIndex(
                new NtpThemeColorFromHexInfo(mContext, Color.WHITE, primaryColor),
                /* expectedIndex= */ COLOR_LIST_SIZE,
                /* expectedSize= */ COLOR_LIST_SIZE + 1);
    }

    @Test
    public void testInitColorsListAndFindPrimaryColorIndex_colorListNotEmpty() {
        List<NtpThemeColorInfo> colorList =
                NtpThemeColorUtils.createThemeColorListForTesting(mContext);
        int originalSize = NtpThemeColorId.NUM_ENTRIES - 1;
        assertEquals(originalSize, colorList.size());
        NtpThemeColorInfo primaryColor =
                NtpThemeColorUtils.createNtpThemeColorInfo(
                        mContext, NtpThemeColorId.NTP_COLORS_AQUA);

        // Verifies the colorList remains unchanged, and the index of the matched info is returned.
        int index =
                NtpThemeColorUtils.initColorsListAndFindPrimaryColorIndex(
                        mContext, colorList, primaryColor);
        assertEquals(originalSize, colorList.size());
        assertEquals(NtpThemeColorId.NTP_COLORS_AQUA - 1, index);

        // Tests the case when the given color info is null.
        index =
                NtpThemeColorUtils.initColorsListAndFindPrimaryColorIndex(
                        mContext, colorList, null);
        assertEquals(originalSize, colorList.size());
        assertEquals(RecyclerView.NO_POSITION, index);
    }

    @Test
    public void testCreateColoredCircle() {
        int topColor = mContext.getColor(R.color.default_red);
        int bottomLeftColor = mContext.getColor(R.color.default_green);
        int bottomRightColor = mContext.getColor(R.color.default_bg_color_blue);

        LayerDrawable drawable =
                NtpThemeColorUtils.createColoredCircle(
                        mContext, topColor, bottomLeftColor, bottomRightColor);
        assertNotNull(drawable);
        assertEquals(3, drawable.getNumberOfLayers());
    }

    @Test
    public void testCreateColoredCircle_default() {
        LayerDrawable drawable =
                NtpThemeColorUtils.createColoredCircle(
                        mContext,
                        /* topColor= */ null,
                        /* bottomLeftColor= */ null,
                        /* bottomRightColor= */ null);
        assertNotNull(drawable);
        assertEquals(3, drawable.getNumberOfLayers());
    }

    @Test
    public void testGetNtpThemePrimaryColorFromPreBuiltColors() {
        @ColorRes
        int aquaPrimaryColorResId =
                NtpThemeColorUtils.getNtpThemePrimaryColorResId(NtpThemeColorId.NTP_COLORS_AQUA);
        assertEquals(R.color.ntp_color_aqua_primary, aquaPrimaryColorResId);
    }

    @Test
    public void testIsPrimaryColorMatched_primaryColorFromHex() {
        @ColorInt
        int primaryColor = ContextCompat.getColor(mContext, R.color.ntp_color_aqua_primary);
        @ColorInt int backgroundColor = ContextCompat.getColor(mContext, R.color.default_red);
        NtpThemeColorFromHexInfo primaryColorInfo =
                new NtpThemeColorFromHexInfo(mContext, backgroundColor, primaryColor);

        NtpThemeColorInfo lightBlueInfo =
                NtpThemeColorUtils.createNtpThemeColorInfo(
                        mContext, NtpThemeColorId.NTP_COLORS_AQUA);

        assertEquals(
                false, NtpThemeColorUtils.isPrimaryColorMatched(mContext, primaryColorInfo, null));
        assertEquals(
                true,
                NtpThemeColorUtils.isPrimaryColorMatched(
                        mContext, primaryColorInfo, lightBlueInfo));
        assertEquals(
                true,
                NtpThemeColorUtils.isPrimaryColorMatched(
                        mContext, primaryColorInfo, primaryColorInfo));

        // Test with another hex info with the same primary color.
        @ColorInt
        int anotherBackgroundColor =
                ContextCompat.getColor(mContext, R.color.default_bg_color_blue);
        NtpThemeColorFromHexInfo samePrimaryHexInfo =
                new NtpThemeColorFromHexInfo(mContext, anotherBackgroundColor, primaryColor);
        assertEquals(
                true,
                NtpThemeColorUtils.isPrimaryColorMatched(
                        mContext, primaryColorInfo, samePrimaryHexInfo));

        // Test with another hex info with a different primary color.
        @ColorInt int anotherPrimaryColor = ContextCompat.getColor(mContext, R.color.default_green);
        NtpThemeColorFromHexInfo differentPrimaryHexInfo =
                new NtpThemeColorFromHexInfo(mContext, backgroundColor, anotherPrimaryColor);
        assertEquals(
                false,
                NtpThemeColorUtils.isPrimaryColorMatched(
                        mContext, primaryColorInfo, differentPrimaryHexInfo));
    }

    @Test
    public void testIsPrimaryColorMatched_primaryColorFromPreBuildColors() {
        NtpThemeColorInfo primaryColorInfo =
                NtpThemeColorUtils.createNtpThemeColorInfo(
                        mContext, NtpThemeColorId.NTP_COLORS_AQUA);
        NtpThemeColorInfo lightBlueInfo =
                NtpThemeColorUtils.createNtpThemeColorInfo(
                        mContext, NtpThemeColorId.NTP_COLORS_AQUA);
        NtpThemeColorInfo blueInfo =
                NtpThemeColorUtils.createNtpThemeColorInfo(
                        mContext, NtpThemeColorId.NTP_COLORS_BLUE);

        assertEquals(
                false, NtpThemeColorUtils.isPrimaryColorMatched(mContext, primaryColorInfo, null));
        assertEquals(
                false,
                NtpThemeColorUtils.isPrimaryColorMatched(mContext, primaryColorInfo, blueInfo));
        assertEquals(
                true,
                NtpThemeColorUtils.isPrimaryColorMatched(
                        mContext, primaryColorInfo, lightBlueInfo));

        @ColorInt
        int primaryColor = ContextCompat.getColor(mContext, R.color.ntp_color_aqua_primary);
        @ColorInt int backgroundColor = Color.GREEN;
        NtpThemeColorFromHexInfo anotherHexColorInfo =
                new NtpThemeColorFromHexInfo(mContext, backgroundColor, primaryColor);
        assertEquals(
                true,
                NtpThemeColorUtils.isPrimaryColorMatched(
                        mContext, primaryColorInfo, anotherHexColorInfo));
        assertEquals(
                true,
                NtpThemeColorUtils.isPrimaryColorMatched(
                        mContext, primaryColorInfo, primaryColorInfo));
    }

    @Test
    public void testGetBackgroundColorFromColorInfo() {
        assertEquals(
                NtpThemeColorUtils.getDefaultBackgroundColor(mContext),
                NtpThemeColorUtils.getBackgroundColorFromNtpBackgroundData(mContext, null));

        NtpThemeColorInfo blueInfo =
                NtpThemeColorUtils.createNtpThemeColorInfo(
                        mContext, NtpThemeColorId.NTP_COLORS_BLUE);
        NtpBackgroundDataColor dataColor =
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        /* isChromeColorDailyRefreshEnabled= */ false,
                        blueInfo);
        int expectedColor =
                BottomBarConfigUtils.isBottomBarEnabled(mContext)
                        ? (ColorUtils.inNightMode(mContext)
                                ? SemanticColorUtils.getColorSurface(mContext)
                                : SemanticColorUtils.getColorSurfaceContainer(mContext))
                        : SemanticColorUtils.getColorSurfaceContainerHigh(mContext);

        assertEquals(
                expectedColor,
                NtpThemeColorUtils.getBackgroundColorFromNtpBackgroundData(mContext, dataColor));

        @ColorInt int backgroundColor = Color.GREEN;
        NtpThemeColorFromHexInfo customInfo =
                new NtpThemeColorFromHexInfo(mContext, backgroundColor, Color.TRANSPARENT);
        NtpBackgroundDataCustomizedColor dataCustomizedColor =
                new NtpBackgroundDataCustomizedColor(PlatformType.ANDROID, customInfo);
        assertEquals(
                backgroundColor,
                NtpThemeColorUtils.getBackgroundColorFromNtpBackgroundData(
                        mContext, dataCustomizedColor));
    }

    @Test
    public void testGetBackgroundColorFromNtpBackgroundData_customizedColorLightAndDark() {
        @ColorInt int backgroundColorLight = Color.WHITE;
        @ColorInt int backgroundColorDark = Color.BLACK;
        NtpThemeColorFromHexInfo customInfo =
                new NtpThemeColorFromHexInfo(
                        mContext,
                        backgroundColorLight,
                        backgroundColorDark,
                        /* primaryColorLight= */ Color.BLUE,
                        /* primaryColorDark= */ Color.CYAN);
        NtpBackgroundDataCustomizedColor dataCustomizedColor =
                new NtpBackgroundDataCustomizedColor(PlatformType.ANDROID, customInfo);

        ColorUtils.setInNightModeForTesting(false);
        assertEquals(
                backgroundColorLight,
                NtpThemeColorUtils.getBackgroundColorFromNtpBackgroundData(
                        mContext, dataCustomizedColor));

        ColorUtils.setInNightModeForTesting(true);
        assertEquals(
                backgroundColorDark,
                NtpThemeColorUtils.getBackgroundColorFromNtpBackgroundData(
                        mContext, dataCustomizedColor));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testGetBackgroundColorFromNtpBackgroundData_policyThemeColor() {
        testGetBackgroundColorFromNtpBackgroundData_policyThemeColorImpl(
                /* expectDefaultBackground= */ true);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testGetBackgroundColorFromNtpBackgroundData_policyThemeColorWithoutDynamicColors() {
        testGetBackgroundColorFromNtpBackgroundData_policyThemeColorImpl(
                /* expectDefaultBackground= */ false);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_ANDROID)
    @DisableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_3P_DSE)
    public void testGetBackgroundColorFromNtpBackgroundData_policyThemeColor_webUiNtpEnabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.IS_DSE_GOOGLE, true);
        testGetBackgroundColorFromNtpBackgroundData_policyThemeColorImpl(
                /* expectDefaultBackground= */ false);
    }

    @Test
    public void testGetPrimaryColorFromColorInfo_HexInfoLightAndDark() {
        NtpThemeColorFromHexInfo customInfo =
                new NtpThemeColorFromHexInfo(
                        mContext,
                        /* backgroundColorLight= */ Color.WHITE,
                        /* backgroundColorDark= */ Color.BLACK,
                        /* primaryColorLight= */ Color.BLUE,
                        /* primaryColorDark= */ Color.CYAN);

        ColorUtils.setInNightModeForTesting(false);
        assertEquals(
                Color.BLUE, NtpThemeColorUtils.getPrimaryColorFromColorInfo(mContext, customInfo));

        ColorUtils.setInNightModeForTesting(true);
        assertEquals(
                Color.CYAN, NtpThemeColorUtils.getPrimaryColorFromColorInfo(mContext, customInfo));
    }

    @Test
    public void testGetDefaultBackgroundColor() {
        assertEquals(
                ChromeSemanticColorUtils.getHomeSurfaceBackgroundColor(mContext),
                NtpThemeColorUtils.getDefaultBackgroundColor(mContext));
    }

    @Test
    public void testGetNtpColorThemeStringResId() {
        assertEquals(
                R.string.accessibility_ntp_blue_color_theme,
                NtpThemeColorUtils.getNtpColorThemeStringResId(NtpThemeColorId.NTP_COLORS_BLUE));
        assertEquals(
                R.string.accessibility_ntp_aqua_color_theme,
                NtpThemeColorUtils.getNtpColorThemeStringResId(NtpThemeColorId.NTP_COLORS_AQUA));
        assertEquals(
                R.string.accessibility_ntp_green_color_theme,
                NtpThemeColorUtils.getNtpColorThemeStringResId(NtpThemeColorId.NTP_COLORS_GREEN));
        assertEquals(
                R.string.accessibility_ntp_viridian_color_theme,
                NtpThemeColorUtils.getNtpColorThemeStringResId(
                        NtpThemeColorId.NTP_COLORS_VIRIDIAN));
        assertEquals(
                R.string.accessibility_ntp_citron_color_theme,
                NtpThemeColorUtils.getNtpColorThemeStringResId(NtpThemeColorId.NTP_COLORS_CITRON));
        assertEquals(
                R.string.accessibility_ntp_orange_color_theme,
                NtpThemeColorUtils.getNtpColorThemeStringResId(NtpThemeColorId.NTP_COLORS_ORANGE));
        assertEquals(
                R.string.accessibility_ntp_rose_color_theme,
                NtpThemeColorUtils.getNtpColorThemeStringResId(NtpThemeColorId.NTP_COLORS_ROSE));
        assertEquals(
                R.string.accessibility_ntp_fuchsia_color_theme,
                NtpThemeColorUtils.getNtpColorThemeStringResId(NtpThemeColorId.NTP_COLORS_FUCHSIA));
        assertEquals(
                R.string.accessibility_ntp_violet_color_theme,
                NtpThemeColorUtils.getNtpColorThemeStringResId(NtpThemeColorId.NTP_COLORS_VIOLET));
        assertEquals(INVALID_ID, NtpThemeColorUtils.getNtpColorThemeStringResId(-1));
    }

    private void verifyInitColorsListAndFindPrimaryColorIndexReturnCorrectIndex(
            @Nullable NtpThemeColorInfo primaryColorInfo, int expectedIndex, int expectedSize) {
        List<NtpThemeColorInfo> colorList = new ArrayList<>();

        int index =
                NtpThemeColorUtils.initColorsListAndFindPrimaryColorIndex(
                        mContext, colorList, primaryColorInfo);
        assertEquals(expectedSize, colorList.size());
        assertEquals(expectedIndex, index);
    }

    private void testGetBackgroundColorFromNtpBackgroundData_policyThemeColorImpl(
            boolean expectDefaultBackground) {
        int seedColor = Color.RED;
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, seedColor);
        NtpCustomizationPolicyManager.createInstanceForTesting();

        NtpBackgroundDataCustomizedColor policyData =
                new NtpBackgroundDataCustomizedColor(
                        PlatformType.ANDROID,
                        NtpCustomizationPolicyManager.createPolicyThemeColorInfo(
                                mContext, seedColor));

        ColorUtils.setInNightModeForTesting(false);
        assertEquals(
                expectDefaultBackground
                        ? NtpThemeColorUtils.getDefaultBackgroundColor(mContext)
                        : policyData.getNtpBackgroundColorLight(),
                NtpThemeColorUtils.getBackgroundColorFromNtpBackgroundData(mContext, policyData));

        ColorUtils.setInNightModeForTesting(true);
        assertEquals(
                expectDefaultBackground
                        ? NtpThemeColorUtils.getDefaultBackgroundColor(mContext)
                        : policyData.getNtpBackgroundColorDark(),
                NtpThemeColorUtils.getBackgroundColorFromNtpBackgroundData(mContext, policyData));
    }
}
