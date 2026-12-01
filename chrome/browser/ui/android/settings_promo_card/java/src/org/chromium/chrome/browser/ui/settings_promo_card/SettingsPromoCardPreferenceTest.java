// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.settings_promo_card;

import static org.mockito.Mockito.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.LayoutInflater;
import android.view.View;

import androidx.preference.PreferenceViewHolder;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.base.TestActivity;

/** Test for {@link SettingsPromoCardPreference}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SettingsPromoCardPreferenceTest {
    @Mock private Tracker mTestTracker;
    @Mock private DefaultBrowserPromoUtils mMockDefaultBrowserPromoUtils;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private Activity mActivity;

    @Before
    public void setup() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        DefaultBrowserPromoUtils.setInstanceForTesting(mMockDefaultBrowserPromoUtils);
    }

    @After
    public void tearDown() {
        mActivity.finish();
    }

    @Test
    public void testDefaultBrowserPromoNotShown() {
        when(mMockDefaultBrowserPromoUtils.shouldShowNonRoleManagerPromo(any())).thenReturn(true);
        when(mTestTracker.shouldTriggerHelpUi(any())).thenReturn(false);

        SettingsPromoCardPreference preference = new SettingsPromoCardPreference(mActivity, null);
        preference.initialize(mTestTracker);
        Assert.assertFalse(
                "Preference should be hidden immediately after initialize()",
                preference.isVisible());

        View itemView = LayoutInflater.from(mActivity).inflate(R.layout.settings_promo_card, null);
        PreferenceViewHolder viewHolder = PreferenceViewHolder.createInstanceForTests(itemView);
        preference.onBindViewHolder(viewHolder);
        Assert.assertFalse(
                "Preference should remain hidden after onBindViewHolder()", preference.isVisible());
    }

    @Test
    public void testDefaultBrowserPromoShown() {
        when(mTestTracker.shouldTriggerHelpUi(any())).thenReturn(true);
        when(mMockDefaultBrowserPromoUtils.shouldShowNonRoleManagerPromo(any())).thenReturn(true);

        SettingsPromoCardPreference preference = new SettingsPromoCardPreference(mActivity, null);
        preference.initialize(mTestTracker);
        Assert.assertTrue(
                "Preference should be visible immediately after initialize()",
                preference.isVisible());

        View itemView = LayoutInflater.from(mActivity).inflate(R.layout.settings_promo_card, null);
        PreferenceViewHolder viewHolder = PreferenceViewHolder.createInstanceForTests(itemView);
        preference.onBindViewHolder(viewHolder);
        Assert.assertTrue(
                "Preference should remain visible after onBindViewHolder()",
                preference.isVisible());

        when(mMockDefaultBrowserPromoUtils.shouldShowNonRoleManagerPromo(any())).thenReturn(false);
        ThreadUtils.runOnUiThreadBlocking(() -> preference.updatePreferences());
        Assert.assertFalse(
                "Preference should be hidden after updatePreferences() when no longer eligible",
                preference.isVisible());
    }

    @Test
    public void testOnDetached_dismissesDefaultBrowserPromoIph() {
        when(mTestTracker.shouldTriggerHelpUi(any())).thenReturn(true);
        when(mMockDefaultBrowserPromoUtils.shouldShowNonRoleManagerPromo(any())).thenReturn(true);

        SettingsPromoCardPreference preference =
                new SettingsPromoCardPreference(mActivity, /* attrs= */ null);
        preference.onDetached();
        preference.initialize(mTestTracker);
        verify(mTestTracker, never()).dismissed(any());

        preference.onDetached();
        verify(mTestTracker).dismissed(FeatureConstants.DEFAULT_BROWSER_PROMO_SETTING_CARD);
    }
}
