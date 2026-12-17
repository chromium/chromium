// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.favicon;

import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;

import androidx.core.graphics.drawable.RoundedBitmapDrawable;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper.DefaultFaviconHelper;
import org.chromium.components.browser_ui.widget.RoundedIconGenerator;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

/** Unit tests for {@link FaviconUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FaviconUtilsTest {
    private static final int ICON_SIZE = 16;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private RoundedIconGenerator mIconGenerator;

    private Activity mActivity;
    private DefaultFaviconHelper mDefaultFaviconHelper;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mDefaultFaviconHelper = new DefaultFaviconHelper();
    }

    @Test
    public void testGetIconDrawableWithFilter_nonNullIcon() {
        Bitmap icon = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);
        for (GURL url : new GURL[] {null, JUnitTestGURLs.EXAMPLE_URL}) {
            Drawable drawable =
                    FaviconUtils.getIconDrawableWithFilter(
                            icon, url, mIconGenerator, mDefaultFaviconHelper, mActivity, ICON_SIZE);
            assertTrue(drawable instanceof RoundedBitmapDrawable);
        }
        verifyNoInteractions(mIconGenerator);
    }

    @Test
    public void testGetIconDrawableWithFilter_nullIconAndEmptyOrInvalidUrl() {
        RoundedIconGenerator iconGenerator = FaviconUtils.createCircularIconGenerator(mActivity);
        for (GURL url : new GURL[] {GURL.emptyGURL(), JUnitTestGURLs.INVALID_URL, null}) {
            Drawable drawable =
                    FaviconUtils.getIconDrawableWithFilter(
                            null, url, iconGenerator, mDefaultFaviconHelper, mActivity, ICON_SIZE);
            assertDefaultFaviconDrawable(GURL.emptyGURL(), drawable);
        }
    }

    @Test
    public void testGetIconDrawableWithFilter_nullGeneratedIcon() {
        doReturn(null).when(mIconGenerator).generateIconForUrl(any(GURL.class));
        Drawable drawable =
                FaviconUtils.getIconDrawableWithFilter(
                        null,
                        JUnitTestGURLs.EXAMPLE_URL,
                        mIconGenerator,
                        mDefaultFaviconHelper,
                        mActivity,
                        ICON_SIZE);
        verify(mIconGenerator).generateIconForUrl(JUnitTestGURLs.EXAMPLE_URL);
        assertDefaultFaviconDrawable(JUnitTestGURLs.EXAMPLE_URL, drawable);
    }

    private void assertDefaultFaviconDrawable(GURL expectedUrl, Drawable drawable) {
        assertTrue(drawable instanceof BitmapDrawable);
        assertSame(
                mDefaultFaviconHelper.getDefaultFaviconBitmap(
                        mActivity,
                        expectedUrl,
                        /* useDarkIcon= */ true,
                        /* useIncognitoNtpIcon= */ false),
                ((BitmapDrawable) drawable).getBitmap());
    }
}
