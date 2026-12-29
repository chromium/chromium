// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.auxiliary_search;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.content.res.Resources;
import android.os.Build.VERSION_CODES;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;

import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.auxiliary_search.AuxiliarySearchController.AuxiliarySearchHostType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;

/** Unit tests for {@link AuxiliarySearchControllerFactory}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AuxiliarySearchControllerFactoryUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Context mContext;
    @Mock private Resources mResources;
    @Mock private Profile mProfile;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private AuxiliarySearchBridge.Natives mMockAuxiliarySearchBridgeJni;

    @Mock
    private AuxiliarySearchTopSiteProviderBridge.Natives
            mMockAuxiliarySearchTopSiteProviderBridgeJni;

    @Mock private FaviconHelper.Natives mMockFaviconHelperJni;
    @Mock private AuxiliarySearchHooks mHooks;

    private AuxiliarySearchControllerFactory mFactory;

    @Before
    public void setUp() {
        ProfileManager.setLastUsedProfileForTesting(mProfile);

        AuxiliarySearchBridgeJni.setInstanceForTesting(mMockAuxiliarySearchBridgeJni);
        AuxiliarySearchTopSiteProviderBridgeJni.setInstanceForTesting(
                mMockAuxiliarySearchTopSiteProviderBridgeJni);
        FaviconHelperJni.setInstanceForTesting(mMockFaviconHelperJni);
        AuxiliarySearchDonor.setSkipInitializationForTesting(true);

        mFactory = AuxiliarySearchControllerFactory.getInstance();
        ServiceLoaderUtil.setInstanceForTesting(AuxiliarySearchHooks.class, mHooks);
    }

    @Test
    public void testIsEnabled() {
        ServiceLoaderUtil.setInstanceForTesting(AuxiliarySearchHooks.class, null);
        assertFalse(mFactory.isEnabled());

        when(mHooks.isEnabled()).thenReturn(false);
        ServiceLoaderUtil.setInstanceForTesting(AuxiliarySearchHooks.class, mHooks);
        assertFalse(mFactory.isEnabled());

        when(mHooks.isEnabled()).thenReturn(true);
        assertTrue(mFactory.isEnabled());
    }

    @Test
    @Config(sdk = VERSION_CODES.R)
    public void testCreateAuxiliarySearchController_belowS() {
        when(mHooks.isEnabled()).thenReturn(true);
        assertNull(
                mFactory.createAuxiliarySearchController(
                        mContext, mProfile, mTabModelSelector, AuxiliarySearchHostType.CTA));
    }

    @Test
    @Config(sdk = VERSION_CODES.S)
    public void testCreateAuxiliarySearchController() {
        when(mContext.getApplicationContext()).thenReturn(mContext);
        when(mContext.getResources()).thenReturn(mResources);
        when(mMockFaviconHelperJni.init()).thenReturn(1L);
        when(mHooks.isEnabled()).thenReturn(false);
        assertFalse(mFactory.isEnabled());
        assertNull(
                mFactory.createAuxiliarySearchController(
                        mContext, mProfile, mTabModelSelector, AuxiliarySearchHostType.CTA));

        when(mHooks.isEnabled()).thenReturn(true);
        assertTrue(mFactory.isEnabled());
        when(mProfile.isOffTheRecord()).thenReturn(false);

        AuxiliarySearchController controller =
                mFactory.createAuxiliarySearchController(
                        mContext, mProfile, mTabModelSelector, AuxiliarySearchHostType.CTA);
        assertTrue(controller instanceof AuxiliarySearchControllerImpl);

        // Enables donating multiple data sources.
        mFactory.setSupportMultiDataSourceForTesting(true);
        controller =
                mFactory.createAuxiliarySearchController(
                        mContext, mProfile, mTabModelSelector, AuxiliarySearchHostType.CTA);
        assertTrue(controller instanceof AuxiliarySearchMultiDataControllerImpl);

        // Verifies CustomTab controller is not created for OffTheRecord profiles and is cached
        // across calls for regular profiles.
        when(mProfile.isOffTheRecord()).thenReturn(true);
        assertNull(
                mFactory.createAuxiliarySearchController(
                        mContext,
                        mProfile,
                        /* tabModelSelector= */ null,
                        AuxiliarySearchHostType.CUSTOM_TAB));

        when(mProfile.isOffTheRecord()).thenReturn(false);
        AuxiliarySearchController customTabController1 =
                mFactory.createAuxiliarySearchController(
                        mContext,
                        mProfile,
                        /* tabModelSelector= */ null,
                        AuxiliarySearchHostType.CUSTOM_TAB);
        assertTrue(customTabController1 instanceof AuxiliarySearchControllerImpl);
        AuxiliarySearchController customTabController2 =
                mFactory.createAuxiliarySearchController(
                        mContext,
                        mProfile,
                        /* tabModelSelector= */ null,
                        AuxiliarySearchHostType.CUSTOM_TAB);
        assertEquals(customTabController1, customTabController2);
    }

    @Test
    public void testIsMultiDataTypeEnabledOnDevice() {
        when(mHooks.isMultiDataTypeEnabledOnDevice()).thenReturn(false);
        assertFalse(mFactory.isMultiDataTypeEnabledOnDevice());

        when(mHooks.isMultiDataTypeEnabledOnDevice()).thenReturn(true);
        assertTrue(mFactory.isMultiDataTypeEnabledOnDevice());
    }

    @Test
    public void testIsSettingDefaultEnabledByOs() {
        when(mHooks.isSettingDefaultEnabledByOs()).thenReturn(true);

        assertTrue(mFactory.isSettingDefaultEnabledByOs());

        when(mHooks.isSettingDefaultEnabledByOs()).thenReturn(false);
        assertFalse(mFactory.isSettingDefaultEnabledByOs());
    }

    @Test
    public void testSetIsTablet() {
        mFactory.resetIsTabletForTesting();
        mFactory.setIsTablet(false);
        assertFalse(mFactory.isTablet());

        mFactory.setIsTablet(true);
        assertTrue(mFactory.isTablet());

        // Verifies the isTablet() never goes from true to false.
        mFactory.setIsTablet(false);
        assertTrue(mFactory.isTablet());
    }

    @Test
    public void testGetSupportedPackageName() {
        String packageName = "name";
        when(mHooks.getSupportedPackageName()).thenReturn(packageName);

        assertEquals(packageName, mFactory.getSupportedPackageName());

        ServiceLoaderUtil.setInstanceForTesting(AuxiliarySearchHooks.class, null);
        assertNull(mFactory.getSupportedPackageName());
    }
}
