// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.features.minimizedcustomtab;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.flags.ActivityType.CUSTOM_TAB;
import static org.chromium.chrome.browser.flags.ActivityType.DEV_TOOLS;
import static org.chromium.chrome.browser.flags.ActivityType.WEBAPP;

import android.app.AppOpsManager;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.SysUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.util.BrowserUiUtils;

/** Unit tests for {@link MinimizedFeatureUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class MinimizedFeatureUtilsUnitTest {
    private static final String NAME = "Chrome";
    private static final int UID = 101;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Context mContext;
    @Mock private PackageManager mPackageManager;
    @Mock private AppOpsManager mAppOpsManager;
    @Mock private BrowserServicesIntentDataProvider mIntentDataProvider;

    private final ApplicationInfo mApplicationInfo = new ApplicationInfo();

    @Before
    public void setUp() {
        SysUtils.setIsLowEndDeviceForTesting(false);
        mApplicationInfo.uid = UID;
        lenient().when(mContext.getApplicationInfo()).thenReturn(mApplicationInfo);
        lenient().when(mContext.getPackageName()).thenReturn(NAME);
        lenient()
                .when(
                        mPackageManager.hasSystemFeature(
                                eq(PackageManager.FEATURE_PICTURE_IN_PICTURE)))
                .thenReturn(true);
        lenient().when(mContext.getPackageManager()).thenReturn(mPackageManager);
        lenient()
                .when(mContext.getSystemService(eq(Context.APP_OPS_SERVICE)))
                .thenReturn(mAppOpsManager);
    }

    @After
    public void tearDown() {
        SysUtils.setIsLowEndDeviceForTesting(false);
    }

    @Test
    public void testAndroidAutoProjected() {
        BrowserUiUtils.setIsAndroidAutoProjectedForTesting(true);
        assertFalse(MinimizedFeatureUtils.isMinimizedCustomTabAvailable(mContext));
    }

    @Test
    public void testSdkLevel_OAndAbove() {
        when(mAppOpsManager.checkOpNoThrow(
                        eq(AppOpsManager.OPSTR_PICTURE_IN_PICTURE), eq(UID), eq(NAME)))
                .thenReturn(AppOpsManager.MODE_ALLOWED);
        assertTrue(MinimizedFeatureUtils.isMinimizedCustomTabAvailable(mContext));
    }

    @Test
    public void testLowEndDevice() {
        SysUtils.setIsLowEndDeviceForTesting(true);
        assertFalse(MinimizedFeatureUtils.isMinimizedCustomTabAvailable(mContext));
    }

    @Test
    public void testHasSystemFeatureFalse() {
        when(mPackageManager.hasSystemFeature(eq(PackageManager.FEATURE_PICTURE_IN_PICTURE)))
                .thenReturn(false);
        assertFalse(MinimizedFeatureUtils.isMinimizedCustomTabAvailable(mContext));
    }

    @Test
    public void testPipAllowedFalse() {
        when(mAppOpsManager.checkOpNoThrow(
                        eq(AppOpsManager.OPSTR_PICTURE_IN_PICTURE), eq(UID), eq(NAME)))
                .thenReturn(AppOpsManager.MODE_IGNORED);
        assertFalse(MinimizedFeatureUtils.isMinimizedCustomTabAvailable(mContext));
    }

    @Test
    public void testShouldEnableMinimizedCustomTabs() {
        // True for regular Custom Tabs
        when(mIntentDataProvider.getFedCmId()).thenReturn(null);
        when(mIntentDataProvider.getActivityType()).thenReturn(CUSTOM_TAB);
        assertTrue(MinimizedFeatureUtils.shouldEnableMinimizedCustomTabs(mIntentDataProvider));
        when(mIntentDataProvider.isTrustedIntent()).thenReturn(true);
        assertTrue(MinimizedFeatureUtils.shouldEnableMinimizedCustomTabs(mIntentDataProvider));
        when(mIntentDataProvider.isTrustedIntent()).thenReturn(false);

        // False if has target network
        when(mIntentDataProvider.hasTargetNetwork()).thenReturn(true);
        assertFalse(MinimizedFeatureUtils.shouldEnableMinimizedCustomTabs(mIntentDataProvider));
        when(mIntentDataProvider.hasTargetNetwork()).thenReturn(false);

        // False for DevTools
        when(mIntentDataProvider.getActivityType()).thenReturn(DEV_TOOLS);
        assertFalse(MinimizedFeatureUtils.shouldEnableMinimizedCustomTabs(mIntentDataProvider));

        // False for Webapps
        when(mIntentDataProvider.getActivityType()).thenReturn(WEBAPP);
        assertFalse(MinimizedFeatureUtils.shouldEnableMinimizedCustomTabs(mIntentDataProvider));

        // False for FedCM
        when(mIntentDataProvider.getActivityType()).thenReturn(CUSTOM_TAB);
        when(mIntentDataProvider.isTrustedIntent()).thenReturn(true);
        when(mIntentDataProvider.getFedCmId()).thenReturn(100);
        assertFalse(MinimizedFeatureUtils.shouldEnableMinimizedCustomTabs(mIntentDataProvider));
        when(mIntentDataProvider.getFedCmId()).thenReturn(-1);
        assertTrue(MinimizedFeatureUtils.shouldEnableMinimizedCustomTabs(mIntentDataProvider));
        when(mIntentDataProvider.getFedCmId()).thenReturn(null);
        assertTrue(MinimizedFeatureUtils.shouldEnableMinimizedCustomTabs(mIntentDataProvider));

        // False for AuthTab
        when(mIntentDataProvider.isTrustedIntent()).thenReturn(false);
        when(mIntentDataProvider.isAuthTab()).thenReturn(true);
        assertFalse(MinimizedFeatureUtils.shouldEnableMinimizedCustomTabs(mIntentDataProvider));
    }

    @Test
    public void testShouldEnableMinimizedCustomTabs_Popup() {
        when(mIntentDataProvider.getActivityType()).thenReturn(CUSTOM_TAB);
        when(mIntentDataProvider.getUiType()).thenReturn(CustomTabsUiType.POPUP);
        assertFalse(MinimizedFeatureUtils.shouldEnableMinimizedCustomTabs(mIntentDataProvider));
    }
}
