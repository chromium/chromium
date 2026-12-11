// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.price_change;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate;
import org.chromium.chrome.browser.magic_stack.ModuleProvider;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.price_tracking.PriceTrackingUtilities;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.components.commerce.core.CommerceFeatureUtils;
import org.chromium.components.commerce.core.CommerceFeatureUtilsJni;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.shadows.ShadowAppCompatResources;

/** Test relating to {@link PriceChangeModuleBuilder} */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowAppCompatResources.class})
public class PriceChangeModuleBuilderUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private ShoppingService mShoppingService;
    @Mock private ModuleDelegate mModuleDelegate;
    @Mock private Callback<ModuleProvider> mBuildCallback;
    @Mock private FaviconHelper.Natives mFaviconHelperJniMock;
    @Mock private CommerceFeatureUtils.Natives mCommerceFeatureUtilsJniMock;

    private PriceChangeModuleBuilder mModuleBuilder;

    @Before
    public void setUp() {
        when(mFaviconHelperJniMock.init()).thenReturn(1L);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJniMock);
        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mModuleDelegate.getProfile()).thenReturn(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        UserPrefs.setPrefServiceForTesting(
                mProfile, PriceTrackingUtilities.createPrefServiceForTesting());
        CommerceFeatureUtilsJni.setInstanceForTesting(mCommerceFeatureUtilsJniMock);
        doReturn(true).when(mCommerceFeatureUtilsJniMock).isPriceAnnotationsEnabled(anyLong());

        mModuleBuilder =
                new PriceChangeModuleBuilder(
                        RuntimeEnvironment.getApplication(), mTabModelSelector);
        ShoppingServiceFactory.setShoppingServiceForTesting(mShoppingService);
    }

    @Test
    public void testBuildModule_NotEligible() {
        doReturn(false).when(mCommerceFeatureUtilsJniMock).isPriceAnnotationsEnabled(anyLong());
        assertFalse(PriceTrackingUtilities.isTrackPricesOnTabsEnabled(mProfile));

        assertFalse(mModuleBuilder.isEligible(mProfile));
        assertFalse(mModuleBuilder.build(mModuleDelegate, mBuildCallback));
        verify(mBuildCallback, never()).onResult(any(ModuleProvider.class));
    }

    @Test
    public void testBuildModule_Eligible() {
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(true);
        assertTrue(PriceTrackingUtilities.isTrackPricesOnTabsEnabled(mProfile));

        assertTrue(mModuleBuilder.isEligible(mProfile));
        assertTrue(mModuleBuilder.build(mModuleDelegate, mBuildCallback));
        verify(mBuildCallback, times(1)).onResult(any(ModuleProvider.class));
    }

    @Test
    public void testTrackPricesOnTabs_PerProfile() {
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(true);
        Profile otherProfile = mock(Profile.class);
        when(otherProfile.getOriginalProfile()).thenReturn(otherProfile);
        UserPrefs.setPrefServiceForTesting(
                otherProfile, PriceTrackingUtilities.createPrefServiceForTesting());
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        when(incognitoProfile.getOriginalProfile()).thenReturn(mProfile);

        PriceTrackingUtilities.setTrackPricesOnTabsEnabled(mProfile, true);
        PriceTrackingUtilities.setTrackPricesOnTabsEnabled(otherProfile, false);

        assertTrue(PriceTrackingUtilities.isTrackPricesOnTabsEnabled(mProfile));
        assertFalse(PriceTrackingUtilities.isTrackPricesOnTabsEnabled(otherProfile));
        // Off-the-record profiles use the setting of their original profile.
        assertTrue(PriceTrackingUtilities.isTrackPricesOnTabsEnabled(incognitoProfile));
        PriceTrackingUtilities.setTrackPricesOnTabsEnabled(incognitoProfile, false);
        assertFalse(PriceTrackingUtilities.isTrackPricesOnTabsEnabled(mProfile));
    }
}
