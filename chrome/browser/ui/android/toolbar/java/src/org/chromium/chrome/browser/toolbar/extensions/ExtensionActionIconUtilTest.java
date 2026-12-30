// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.extensions;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertSame;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.when;

import android.graphics.Bitmap;
import android.util.DisplayMetrics;

import androidx.appcompat.app.AppCompatActivity;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ui.extensions.ExtensionsToolbarBridge;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.listmenu.ListMenuButton;

/** Unit tests for {@link ExtensionActionIconUtil}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ExtensionActionIconUtilTest {
    private static final String ACTION_ID = "test_action_id";
    private static final int EXPECTED_ICON_CANVAS_DP = 30;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ExtensionsToolbarBridge mExtensionsToolbarBridge;
    @Mock private WebContents mWebContents;

    private ActivityController<AppCompatActivity> mActivityController;
    private AppCompatActivity mActivity;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(AppCompatActivity.class).setup();
        mActivity = mActivityController.get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
    }

    @After
    public void tearDown() {
        mActivityController.destroy();
    }

    @Test
    public void testGetIcon_SetsBitmapDensityToContextDensity() {
        DisplayMetrics displayMetrics = mActivity.getResources().getDisplayMetrics();
        int originalDensityDpi = displayMetrics.densityDpi;
        float originalDensity = displayMetrics.density;
        try {
            displayMetrics.densityDpi = 360;
            displayMetrics.density = 2.25f;

            // Simulate a bitmap rasterized at 360 dpi pixels (68x68) whose default density was
            // stamped with a lower-density external display (149 dpi).
            Bitmap icon = Bitmap.createBitmap(68, 68, Bitmap.Config.ARGB_8888);
            icon.setDensity(149);
            when(mExtensionsToolbarBridge.getIcon(
                            eq(ACTION_ID),
                            eq(mWebContents),
                            eq(EXPECTED_ICON_CANVAS_DP),
                            eq(EXPECTED_ICON_CANVAS_DP),
                            eq(2.25f)))
                    .thenReturn(icon);

            Bitmap result =
                    ExtensionActionIconUtil.getIcon(
                            mActivity, mExtensionsToolbarBridge, ACTION_ID, mWebContents);

            assertSame(icon, result);
            assertEquals(360, result.getDensity());

            ListMenuButton button = new ListMenuButton(mActivity, null);
            button.setImageBitmap(result);
            assertEquals(68, button.getDrawable().getIntrinsicWidth());
            assertEquals(68, button.getDrawable().getIntrinsicHeight());
        } finally {
            displayMetrics.densityDpi = originalDensityDpi;
            displayMetrics.density = originalDensity;
        }
    }
}
