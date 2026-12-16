// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.util.DisplayMetrics;
import android.util.Size;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab_ui.TabThumbnailView;
import org.chromium.chrome.test.OverrideContextWrapperTestRule;
import org.chromium.ui.display.DisplayUtil;

/** Unit tests for {@link TabGridCardUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabGridCardUtilsUnitTest {
    @Rule
    public OverrideContextWrapperTestRule mAutomotiveContextWrapperTestRule =
            new OverrideContextWrapperTestRule();

    @Test
    public void testUpdateThumbnailMatrix_notOnAutomotiveDevice_thumbnailImageHasOriginalDensity() {
        mAutomotiveContextWrapperTestRule.setIsAutomotive(false);
        Bitmap bitmap = updateThumbnailMatrixAndReturnBitmap();

        assertNotEquals("The bitmap image density should not be zero.", 0, bitmap.getDensity());
        assertEquals(
                "The bitmap image's density should not be scaled up on non-automotive devices.",
                DisplayMetrics.DENSITY_DEFAULT,
                bitmap.getDensity());
    }

    @Test
    public void testUpdateThumbnailMatrix_onAutomotiveDevice_thumbnailImageHasScaledUpDensity() {
        mAutomotiveContextWrapperTestRule.setIsAutomotive(true);
        Bitmap bitmap = updateThumbnailMatrixAndReturnBitmap();

        assertNotEquals("The bitmap image density should not be zero.", 0, bitmap.getDensity());
        assertEquals(
                "The bitmap image's density should be scaled up on automotive.",
                DisplayUtil.getUiDensityForAutomotive(
                        ContextUtils.getApplicationContext(), DisplayMetrics.DENSITY_DEFAULT),
                bitmap.getDensity());
    }

    private Bitmap updateThumbnailMatrixAndReturnBitmap() {
        Context context = ContextUtils.getApplicationContext();
        TabThumbnailView thumbnailView = new TabThumbnailView(context, null);
        Bitmap bitmap = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
        bitmap.setDensity(DisplayMetrics.DENSITY_DEFAULT);
        TabGridCardUtils.setDrawableAndUpdateImageMatrix(
                thumbnailView, new BitmapDrawable(bitmap), new Size(50, 50));
        return bitmap;
    }
}
