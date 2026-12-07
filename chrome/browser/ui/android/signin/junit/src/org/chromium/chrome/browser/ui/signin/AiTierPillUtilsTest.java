// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.mockito.Mockito.verifyNoInteractions;

import android.app.Activity;
import android.graphics.drawable.Drawable;
import android.view.View;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.signin.services.SubscriptionTierBrandingDelegate;

/** Unit tests for {@link AiTierPillUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AiTierPillUtilsTest {
    private static final String TIER_NAME = "Tier name";
    private static final String OTHER_TIER_NAME = "Other tier name";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private SubscriptionTierBrandingDelegate mBrandingDelegate;

    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
    }

    @Test
    public void testSetTierName_empty_staysHiddenWithoutBackground() {
        ServiceLoaderUtil.setInstanceForTesting(
                SubscriptionTierBrandingDelegate.class, mBrandingDelegate);
        final TextView pill = createPill();

        // E.g. a tier without a name: the pill stays hidden and doesn't need a background.
        AiTierPillUtils.setTierName(pill, "");

        assertEquals(View.GONE, pill.getVisibility());
        assertNull(pill.getBackground());
        verifyNoInteractions(mBrandingDelegate);
    }

    @Test
    public void testSetTierName_showsPillWithBackground() {
        final TextView pill = createPill();

        AiTierPillUtils.setTierName(pill, TIER_NAME);

        assertEquals(View.VISIBLE, pill.getVisibility());
        assertEquals(TIER_NAME, pill.getText().toString());
        assertNotNull(pill.getBackground());
    }

    @Test
    public void testSetTierName_keepsBackground() {
        final TextView pill = createPill();
        AiTierPillUtils.setTierName(pill, TIER_NAME);
        final Drawable background = pill.getBackground();

        AiTierPillUtils.setTierName(pill, "");

        assertEquals(View.GONE, pill.getVisibility());
        assertSame(background, pill.getBackground());

        AiTierPillUtils.setTierName(pill, OTHER_TIER_NAME);

        assertEquals(View.VISIBLE, pill.getVisibility());
        assertEquals(OTHER_TIER_NAME, pill.getText().toString());
        assertSame(background, pill.getBackground());
    }

    /** Returns a TextView with the pill's style, like in the layouts. */
    private TextView createPill() {
        return new TextView(
                mActivity, /* attrs= */ null, /* defStyleAttr= */ 0, R.style.AiTierPill);
    }
}
