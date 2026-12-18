// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme_sync.data;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;

import android.content.Context;
import android.graphics.Color;
import android.view.ContextThemeWrapper;

import androidx.annotation.ColorInt;
import androidx.test.core.app.ApplicationProvider;

import org.json.JSONException;
import org.json.JSONObject;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.R;

/** Tests for {@link NtpBackgroundDataCustomizedColor}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpBackgroundDataCustomizedColorUnitTest {
    private Context mContext;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
    }

    @Test
    public void testEquals() {
        @PlatformType int platformType = PlatformType.ANDROID;
        @ColorInt int lightModeColor = Color.RED;
        @ColorInt int darkModeColor = Color.BLUE;
        @ColorInt int lightModeBackgroundColor = Color.YELLOW;
        @ColorInt int darkModeBackgroundColor = Color.BLACK;

        NtpBackgroundDataCustomizedColor data1 =
                new NtpBackgroundDataCustomizedColor(
                        platformType,
                        lightModeColor,
                        darkModeColor,
                        lightModeBackgroundColor,
                        darkModeBackgroundColor);
        assertNotNull(data1.createImageDrawable(mContext));

        NtpBackgroundDataCustomizedColor data2 =
                new NtpBackgroundDataCustomizedColor(
                        platformType,
                        lightModeColor,
                        darkModeColor,
                        lightModeBackgroundColor,
                        darkModeBackgroundColor);
        NtpBackgroundDataCustomizedColor data3 =
                new NtpBackgroundDataCustomizedColor(
                        platformType,
                        Color.GREEN,
                        darkModeColor,
                        lightModeBackgroundColor,
                        darkModeBackgroundColor);

        assertEquals(data1, data2);
        assertNotEquals(data1, data3);
        assertEquals(data1.hashCode(), data2.hashCode());
    }

    @Test
    public void testToJsonAndFromJson() throws JSONException {
        @PlatformType int platformType = PlatformType.ANDROID;
        @ColorInt int lightModeColor = Color.RED;
        @ColorInt int darkModeColor = Color.BLUE;
        @ColorInt int lightModeBackgroundColor = Color.YELLOW;
        @ColorInt int darkModeBackgroundColor = Color.BLACK;

        NtpBackgroundDataCustomizedColor data =
                new NtpBackgroundDataCustomizedColor(
                        platformType,
                        lightModeColor,
                        darkModeColor,
                        lightModeBackgroundColor,
                        darkModeBackgroundColor);

        JSONObject json = data.toJson();
        NtpBackgroundDataCustomizedColor restored = NtpBackgroundDataCustomizedColor.fromJson(json);

        assertEquals(platformType, restored.getPlatformType());
        assertEquals(NtpBackgroundType.COLOR_FROM_HEX, restored.getBackgroundType());
        assertEquals(lightModeColor, restored.getPrimaryColorLight());
        assertEquals(darkModeColor, restored.getPrimaryColorDark());
        assertEquals(
                Integer.valueOf(lightModeBackgroundColor), restored.getNtpBackgroundColorLight());
        assertEquals(
                Integer.valueOf(darkModeBackgroundColor), restored.getNtpBackgroundColorDark());
    }

    @Test
    public void testToJsonAndFromJson_nullBackgroundColors() throws JSONException {
        NtpBackgroundDataCustomizedColor data =
                new NtpBackgroundDataCustomizedColor(
                        PlatformType.ANDROID,
                        Color.RED,
                        Color.BLUE,
                        /* ntpBackgroundColorLight= */ null,
                        /* ntpBackgroundColorDark= */ null);

        NtpBackgroundDataCustomizedColor restored =
                NtpBackgroundDataCustomizedColor.fromJson(data.toJson());

        assertEquals(data, restored);
        assertNull(restored.getNtpBackgroundColorLight());
        assertNull(restored.getNtpBackgroundColorDark());
    }
}
