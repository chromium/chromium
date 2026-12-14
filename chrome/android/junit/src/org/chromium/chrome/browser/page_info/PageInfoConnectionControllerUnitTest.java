// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.page_info;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.content.res.ColorStateList;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.core.widget.ImageViewCompat;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.components.page_info.PageInfoConnectionController;
import org.chromium.components.page_info.PageInfoControllerDelegate;
import org.chromium.components.page_info.PageInfoMainController;
import org.chromium.components.page_info.PageInfoRowView;
import org.chromium.content_public.browser.WebContents;

/** Unit tests for {@link PageInfoConnectionController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PageInfoConnectionControllerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private PageInfoMainController mMainController;
    @Mock private WebContents mWebContents;
    @Mock private PageInfoControllerDelegate mDelegate;

    private Context mContext;
    private PageInfoRowView mRowView;
    private PageInfoConnectionController mController;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
        mContext.setTheme(R.style.Theme_BrowserUI_DayNight);
        mRowView = new PageInfoRowView(mContext, null);

        mController =
                new PageInfoConnectionController(
                        mMainController,
                        mRowView,
                        mWebContents,
                        mDelegate,
                        /* publisher= */ null,
                        /* isInternalPage= */ false);
    }

    @Test
    public void testSetSuspiciousSiteDescription_warnableSuspiciousSite() {
        mController.setSuspiciousSiteDescription(
                "Suspicious site", "Chrome detected unusual activity. <link>Learn more</link>");

        TextView title = mRowView.findViewById(R.id.page_info_row_title);
        TextView subtitle = mRowView.findViewById(R.id.page_info_row_subtitle);
        assertNotNull(title);
        assertNotNull(subtitle);
        assertEquals("Suspicious site", title.getText().toString());
        assertTrue(subtitle.getText().toString().contains("Chrome detected unusual activity."));

        // Verify title error color tint.
        assertEquals(
                mContext.getColor(R.color.default_text_color_error),
                title.getTextColors().getDefaultColor());

        // Verify icon tint is set to error color.
        ImageView icon = mRowView.findViewById(R.id.page_info_row_icon);
        assertNotNull(icon);
        assertEquals(
                ColorStateList.valueOf(mContext.getColor(R.color.default_text_color_error)),
                ImageViewCompat.getImageTintList(icon));
    }
}
