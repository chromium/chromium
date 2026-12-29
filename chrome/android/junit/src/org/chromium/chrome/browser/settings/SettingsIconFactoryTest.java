// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.view.Gravity;

import androidx.annotation.ColorRes;
import androidx.test.core.app.ApplicationProvider;

import com.google.android.material.color.MaterialColors;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.settings.SettingsIconFactory.IconColor;

/** Unit tests for {@link SettingsIconFactory}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SettingsIconFactoryTest {
    private Context mContext;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
        mContext.setTheme(R.style.Theme_Chromium_Settings);
    }

    @Test
    public void testCreate_layersCircleAndCenteredGlyph() {
        Drawable drawable =
                SettingsIconFactory.create(
                        mContext, R.drawable.settings_search_24dp, IconColor.PURPLE);

        assertTrue(drawable instanceof LayerDrawable);
        LayerDrawable icon = (LayerDrawable) drawable;
        assertEquals(2, icon.getNumberOfLayers());
        assertTrue(icon.getDrawable(0) instanceof GradientDrawable);

        int circleSize =
                mContext.getResources().getDimensionPixelSize(R.dimen.settings_row_icon_size);
        int glyphSize =
                mContext.getResources().getDimensionPixelSize(R.dimen.settings_row_icon_glyph_size);
        assertEquals(circleSize, icon.getLayerWidth(0));
        assertEquals(circleSize, icon.getLayerHeight(0));
        assertEquals(glyphSize, icon.getLayerWidth(1));
        assertEquals(glyphSize, icon.getLayerHeight(1));
        assertEquals(Gravity.CENTER, icon.getLayerGravity(1));
        assertEquals(circleSize, icon.getIntrinsicWidth());
    }

    @Test
    public void testCreate_circleUsesContainerColorOfHue() {
        assertCircleColor(IconColor.BLUE, harmonized(R.color.settings_icon_blue_container));
        assertCircleColor(IconColor.PURPLE, harmonized(R.color.settings_icon_purple_container));
        assertCircleColor(IconColor.PINK, harmonized(R.color.settings_icon_pink_container));
        assertCircleColor(IconColor.ORANGE, harmonized(R.color.settings_icon_orange_container));
        assertCircleColor(IconColor.CYAN, harmonized(R.color.settings_icon_cyan_container));
        assertCircleColor(
                IconColor.NEUTRAL, mContext.getColor(R.color.settings_icon_neutral_container));
    }

    /** All icons keep the light 90 tone circles and 30 tone glyphs in the dark theme. */
    @Test
    @Config(qualifiers = "night")
    public void testCreate_darkThemeUsesLightToneColors() {
        assertCircleColor(IconColor.BLUE, harmonized(R.color.baseline_primary_90));
        assertCircleColor(
                IconColor.PURPLE,
                harmonized(R.color.tab_group_card_primary_color_purple_light_gm3));
        assertCircleColor(IconColor.NEUTRAL, mContext.getColor(R.color.baseline_neutral_90));
        assertEquals(
                harmonized(R.color.settings_icon_purple_30),
                SettingsIconFactory.getOnContainerColor(mContext, IconColor.PURPLE));
        assertEquals(
                mContext.getColor(R.color.baseline_neutral_variant_30),
                SettingsIconFactory.getOnContainerColor(mContext, IconColor.NEUTRAL));
    }

    @Test
    public void testGetOnContainerColor() {
        assertEquals(
                harmonized(R.color.settings_icon_on_pink_container),
                SettingsIconFactory.getOnContainerColor(mContext, IconColor.PINK));
        assertEquals(
                mContext.getColor(R.color.settings_icon_on_neutral_container),
                SettingsIconFactory.getOnContainerColor(mContext, IconColor.NEUTRAL));
    }

    @Test
    public void testCreate_glyphIsMutated() {
        LayerDrawable first =
                (LayerDrawable)
                        SettingsIconFactory.create(
                                mContext, R.drawable.settings_search_24dp, IconColor.PURPLE);
        LayerDrawable second =
                (LayerDrawable)
                        SettingsIconFactory.create(
                                mContext, R.drawable.settings_search_24dp, IconColor.CYAN);

        // Tinting one icon's glyph must not change another icon built from the same resource.
        assertNotSame(first.getDrawable(1), second.getDrawable(1));
    }

    @Test
    public void testCreateForKey_mappedRowGetsIcon() {
        assertTrue(
                SettingsIconFactory.createForKey(mContext, MainSettings.PREF_PRIVACY)
                        instanceof LayerDrawable);
    }

    @Test
    public void testCreateForKey_unmappedRowsKeepTheirOwnIcon() {
        assertNull(SettingsIconFactory.createForKey(mContext, MainSettings.PREF_SIGN_IN));
        assertNull(SettingsIconFactory.createForKey(mContext, "unknown_key"));
    }

    /** Google services gets the same 40dp circle as the other rows, not its 48dp padded icon. */
    @Test
    public void testCreateForKey_googleServicesMatchesOtherRowSizes() {
        LayerDrawable googleServices =
                (LayerDrawable)
                        SettingsIconFactory.createForKey(
                                mContext, MainSettings.PREF_GOOGLE_SERVICES);
        LayerDrawable privacy =
                (LayerDrawable)
                        SettingsIconFactory.createForKey(mContext, MainSettings.PREF_PRIVACY);

        assertEquals(privacy.getIntrinsicWidth(), googleServices.getIntrinsicWidth());
        assertEquals(privacy.getIntrinsicHeight(), googleServices.getIntrinsicHeight());
        assertEquals(privacy.getLayerWidth(1), googleServices.getLayerWidth(1));
        assertEquals(privacy.getLayerHeight(1), googleServices.getLayerHeight(1));
        GradientDrawable circle = (GradientDrawable) googleServices.getDrawable(0);
        assertEquals(
                harmonized(R.color.settings_icon_blue_container),
                circle.getColor().getDefaultColor());
    }

    @Test
    public void testCreateForKey_colorOverride() {
        LayerDrawable icon =
                (LayerDrawable)
                        SettingsIconFactory.createForKey(
                                mContext, MainSettings.PREF_PRIVACY, IconColor.PINK);
        GradientDrawable circle = (GradientDrawable) icon.getDrawable(0);
        assertEquals(
                harmonized(R.color.settings_icon_pink_container),
                circle.getColor().getDefaultColor());
        assertNull(
                SettingsIconFactory.createForKey(
                        mContext, MainSettings.PREF_SIGN_IN, IconColor.PINK));
    }

    /** Row colors per the UX spec, which are the same in every SettingsIaReorganization arm. */
    @Test
    public void testCreateForKey_rowColors() {
        assertRowCircleColor(MainSettings.PREF_PRIVACY, R.color.settings_icon_cyan_container);
        assertRowCircleColor(MainSettings.PREF_SAFETY_HUB, R.color.settings_icon_cyan_container);
        assertRowCircleColor(
                MainSettings.PREF_CONTENT_SETTINGS, R.color.settings_icon_cyan_container);
        assertRowCircleColor(
                MainSettings.PREF_AUTOFILL_AND_PASSWORDS, R.color.settings_icon_cyan_container);
        assertRowCircleColor(MainSettings.PREF_APPEARANCE, R.color.settings_icon_orange_container);
        assertRowCircleColor(MainSettings.PREF_GLIC, R.color.settings_icon_blue_container);
        assertRowCircleColor(MainSettings.PREF_TABS, R.color.settings_icon_orange_container);
        assertRowCircleColor(
                MainSettings.PREF_DEFAULT_BROWSER, R.color.settings_icon_purple_container);
        assertRowCircleColor(
                MainSettings.PREF_SEARCH_ENGINE, R.color.settings_icon_purple_container);
        assertRowCircleColor(MainSettings.PREF_NOTIFICATIONS, R.color.settings_icon_pink_container);
    }

    /** The fixed hues are harmonized with the theme's primary color. */
    private int harmonized(@ColorRes int colorRes) {
        return MaterialColors.harmonizeWithPrimary(mContext, mContext.getColor(colorRes));
    }

    private void assertRowCircleColor(String key, @ColorRes int containerColorRes) {
        LayerDrawable icon = (LayerDrawable) SettingsIconFactory.createForKey(mContext, key);
        GradientDrawable circle = (GradientDrawable) icon.getDrawable(0);
        assertEquals(key, harmonized(containerColorRes), circle.getColor().getDefaultColor());
    }

    private void assertCircleColor(@IconColor int iconColor, int expected) {
        LayerDrawable icon =
                (LayerDrawable)
                        SettingsIconFactory.create(
                                mContext, R.drawable.settings_search_24dp, iconColor);
        GradientDrawable circle = (GradientDrawable) icon.getDrawable(0);
        assertEquals(expected, circle.getColor().getDefaultColor());
    }
}
