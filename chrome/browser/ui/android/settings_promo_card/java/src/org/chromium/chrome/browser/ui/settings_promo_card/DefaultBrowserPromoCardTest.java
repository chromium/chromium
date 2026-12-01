// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.settings_promo_card;

import static org.mockito.Mockito.any;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.Button;
import android.widget.ImageButton;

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
import org.robolectric.Shadows;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoMetrics.DefaultBrowserPromoSourceType;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.base.TestActivity;

/** Test for {@link DefaultBrowserPromoCard}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DefaultBrowserPromoCardTest {
    @Mock private Tracker mTestTracker;
    @Mock private DefaultBrowserPromoUtils mMockDefaultBrowserPromoUtils;
    @Mock private Runnable mOnDisplayChangedCallback;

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

    private DefaultBrowserPromoCard initializePromoCard() {
        DefaultBrowserPromoCard card =
                new DefaultBrowserPromoCard(
                        mActivity,
                        mMockDefaultBrowserPromoUtils,
                        mTestTracker,
                        mOnDisplayChangedCallback);
        View view = LayoutInflater.from(mActivity).inflate(R.layout.promo_card_view_large, null);
        card.setUpPromoCardView(view);
        return card;
    }

    @Test
    public void testShowPromo() {
        when(mTestTracker.shouldTriggerHelpUi(any())).thenReturn(true).thenReturn(false);
        when(mMockDefaultBrowserPromoUtils.shouldShowNonRoleManagerPromo(any())).thenReturn(true);
        DefaultBrowserPromoCard card = initializePromoCard();
        Assert.assertTrue(card.isPromoShowing());
        Assert.assertNotNull(card.getView());
        verify(mTestTracker, never()).dismissed(any());

        when(mMockDefaultBrowserPromoUtils.shouldShowNonRoleManagerPromo(any())).thenReturn(false);
        card.updatePromoCard();
        Assert.assertFalse(card.isPromoShowing());
        verify(mTestTracker).dismissed(FeatureConstants.DEFAULT_BROWSER_PROMO_SETTING_CARD);

        clearInvocations(mTestTracker);
        card.onDetached();
        verify(mTestTracker, never()).dismissed(any());
    }

    @Test
    public void testPromoNotShown() {
        when(mTestTracker.shouldTriggerHelpUi(any())).thenReturn(false);
        when(mMockDefaultBrowserPromoUtils.shouldShowNonRoleManagerPromo(any())).thenReturn(true);

        DefaultBrowserPromoCard card =
                new DefaultBrowserPromoCard(
                        mActivity, mMockDefaultBrowserPromoUtils, mTestTracker, () -> {});
        Assert.assertFalse(card.isPromoShowing());

        card.onDetached();
        verify(mTestTracker, never()).dismissed(any());
    }

    @Test
    public void testClickingDismissButton() {
        when(mTestTracker.shouldTriggerHelpUi(any())).thenReturn(true);
        when(mMockDefaultBrowserPromoUtils.shouldShowNonRoleManagerPromo(any())).thenReturn(true);

        DefaultBrowserPromoCard card = initializePromoCard();

        ((ImageButton) card.getView().findViewById(R.id.promo_close_button)).performClick();

        Assert.assertFalse(card.isPromoShowing());
        verify(mOnDisplayChangedCallback).run();
        verify(mTestTracker).notifyEvent("default_browser_promo_setting_card_dismissed");
        verify(mTestTracker).dismissed(FeatureConstants.DEFAULT_BROWSER_PROMO_SETTING_CARD);
    }

    @Test
    public void testOnDetached_dismissesIphOnce() {
        when(mTestTracker.shouldTriggerHelpUi(any())).thenReturn(true);
        when(mMockDefaultBrowserPromoUtils.shouldShowNonRoleManagerPromo(any())).thenReturn(true);

        DefaultBrowserPromoCard card = initializePromoCard();
        verify(mTestTracker, never()).dismissed(any());

        card.onDetached();
        verify(mTestTracker).dismissed(FeatureConstants.DEFAULT_BROWSER_PROMO_SETTING_CARD);
        verify(mTestTracker, never()).notifyEvent("default_browser_promo_setting_card_dismissed");

        clearInvocations(mTestTracker);
        card.onDetached();
        verify(mTestTracker, never()).dismissed(any());
    }

    @Test
    public void testClickingPrimaryButton() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.DefaultBrowserPromo.Click",
                                DefaultBrowserPromoSourceType.SETTING_CARD_PROMO)
                        .build();
        when(mTestTracker.shouldTriggerHelpUi(any())).thenReturn(true);
        when(mMockDefaultBrowserPromoUtils.shouldShowNonRoleManagerPromo(any())).thenReturn(true);

        DefaultBrowserPromoCard card = initializePromoCard();

        ((Button) card.getView().findViewById(R.id.promo_primary_button)).performClick();
        Assert.assertNotNull(Shadows.shadowOf(mActivity).getNextStartedActivity());
        verify(mTestTracker).notifyEvent("default_browser_promo_setting_card_used");
        histogramWatcher.assertExpected();
    }
}
