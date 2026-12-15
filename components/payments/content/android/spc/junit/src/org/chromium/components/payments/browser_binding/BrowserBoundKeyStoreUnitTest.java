// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.payments.browser_binding;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.content.pm.PackageManager;
import android.os.Build;
import android.security.KeyChain;
import android.security.keystore.KeyProperties;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.components.payments.PaymentFeatureList;

@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {BrowserBoundKeyStoreUnitTest.ShadowKeyChain.class})
@EnableFeatures({
    PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION_BBKS_ALLOW_TEE_STORAGE,
    PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION_BBKS_ALLOW_TEE_STORAGE_PRE_S
})
public class BrowserBoundKeyStoreUnitTest {
    /**
     * Shadows {@link KeyChain#isBoundKeyAlgorithm}, which Robolectric does not shadow and which
     * otherwise requires the keystore system service.
     */
    @Implements(KeyChain.class)
    public static class ShadowKeyChain {
        private static boolean sIsBoundKeyAlgorithm;

        public static void setIsBoundKeyAlgorithm(boolean isBoundKeyAlgorithm) {
            sIsBoundKeyAlgorithm = isBoundKeyAlgorithm;
        }

        @Implementation
        public static boolean isBoundKeyAlgorithm(String algorithm) {
            return sIsBoundKeyAlgorithm;
        }
    }

    @Before
    public void setUp() {
        // Custom shadows are not reset by Robolectric between tests.
        ShadowKeyChain.setIsBoundKeyAlgorithm(false);
    }

    private static void setSystemFeatures(boolean strongBox, boolean hardwareKeyStore) {
        ShadowPackageManager shadowPackageManager =
                Shadows.shadowOf(ContextUtils.getApplicationContext().getPackageManager());
        shadowPackageManager.setSystemFeature(PackageManager.FEATURE_STRONGBOX_KEYSTORE, strongBox);
        shadowPackageManager.setSystemFeature(
                PackageManager.FEATURE_HARDWARE_KEYSTORE, hardwareKeyStore);
    }

    @Test
    public void testDeviceSupportsHardwareKeys_StrongBoxAvailable_ReturnsTrue() {
        ShadowPackageManager shadowPackageManager =
                Shadows.shadowOf(ContextUtils.getApplicationContext().getPackageManager());
        shadowPackageManager.setSystemFeature(PackageManager.FEATURE_STRONGBOX_KEYSTORE, true);
        shadowPackageManager.setSystemFeature(PackageManager.FEATURE_HARDWARE_KEYSTORE, true);

        assertTrue(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testDeviceSupportsHardwareKeys_OnlyTeeAvailable_ReturnsTrue() {
        ShadowPackageManager shadowPackageManager =
                Shadows.shadowOf(ContextUtils.getApplicationContext().getPackageManager());
        shadowPackageManager.setSystemFeature(PackageManager.FEATURE_STRONGBOX_KEYSTORE, false);
        shadowPackageManager.setSystemFeature(PackageManager.FEATURE_HARDWARE_KEYSTORE, true);

        assertTrue(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    public void testDeviceSupportsHardwareKeys_NoHardwareKeyStore_ReturnsFalse() {
        ShadowPackageManager shadowPackageManager =
                Shadows.shadowOf(ContextUtils.getApplicationContext().getPackageManager());
        shadowPackageManager.setSystemFeature(PackageManager.FEATURE_STRONGBOX_KEYSTORE, false);
        shadowPackageManager.setSystemFeature(PackageManager.FEATURE_HARDWARE_KEYSTORE, false);

        assertFalse(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testDeviceSupportsHardwareKeys_OnlyTeeAvailableBelowAndroidS_ReturnsTrue() {
        setSystemFeatures(/* strongBox= */ false, /* hardwareKeyStore= */ false);
        ShadowKeyChain.setIsBoundKeyAlgorithm(true);

        assertTrue(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void
            testDeviceSupportsHardwareKeys_KeyStoreNotHardwareBackedBelowAndroidS_ReturnsFalse() {
        // FEATURE_HARDWARE_KEYSTORE is ignored below Android S, since it was only added in S.
        setSystemFeatures(/* strongBox= */ false, /* hardwareKeyStore= */ true);
        ShadowKeyChain.setIsBoundKeyAlgorithm(false);

        assertFalse(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testDeviceSupportsHardwareKeys_BelowAndroidS_CachesKeyStoreResult() {
        setSystemFeatures(/* strongBox= */ false, /* hardwareKeyStore= */ false);
        ShadowKeyChain.setIsBoundKeyAlgorithm(true);
        assertTrue(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());

        ShadowKeyChain.setIsBoundKeyAlgorithm(false);

        assertTrue(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @DisableFeatures(PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION_BBKS_ALLOW_TEE_STORAGE_PRE_S)
    public void
            testDeviceSupportsHardwareKeys_OnlyTeeAvailableBelowAndroidSWithPreSDisabled_ReturnsFalse() {
        setSystemFeatures(/* strongBox= */ false, /* hardwareKeyStore= */ false);
        ShadowKeyChain.setIsBoundKeyAlgorithm(true);

        assertFalse(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @DisableFeatures(PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION_BBKS_ALLOW_TEE_STORAGE)
    public void
            testDeviceSupportsHardwareKeys_OnlyTeeAvailableBelowAndroidSWithTeeStorageDisabled_ReturnsFalse() {
        setSystemFeatures(/* strongBox= */ false, /* hardwareKeyStore= */ false);
        ShadowKeyChain.setIsBoundKeyAlgorithm(true);

        assertFalse(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @DisableFeatures({
        PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION_BBKS_ALLOW_TEE_STORAGE,
        PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION_BBKS_ALLOW_TEE_STORAGE_PRE_S
    })
    public void testDeviceSupportsHardwareKeys_StrongBoxAvailableBelowAndroidS_ReturnsTrue() {
        setSystemFeatures(/* strongBox= */ true, /* hardwareKeyStore= */ false);
        ShadowKeyChain.setIsBoundKeyAlgorithm(false);

        assertTrue(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @DisableFeatures(PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION_BBKS_ALLOW_TEE_STORAGE_PRE_S)
    public void testDeviceSupportsHardwareKeys_OnlyTeeAvailableWithPreSDisabled_ReturnsTrue() {
        setSystemFeatures(/* strongBox= */ false, /* hardwareKeyStore= */ true);

        assertTrue(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    @DisableFeatures(PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION_BBKS_ALLOW_TEE_STORAGE)
    public void
            testDeviceSupportsHardwareKeys_StrongBoxAvailableWithTeeStorageDisabled_ReturnsTrue() {
        ShadowPackageManager shadowPackageManager =
                Shadows.shadowOf(ContextUtils.getApplicationContext().getPackageManager());
        shadowPackageManager.setSystemFeature(PackageManager.FEATURE_STRONGBOX_KEYSTORE, true);
        shadowPackageManager.setSystemFeature(PackageManager.FEATURE_HARDWARE_KEYSTORE, true);

        assertTrue(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @DisableFeatures(PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION_BBKS_ALLOW_TEE_STORAGE)
    public void
            testDeviceSupportsHardwareKeys_OnlyTeeAvailableWithTeeStorageDisabled_ReturnsFalse() {
        ShadowPackageManager shadowPackageManager =
                Shadows.shadowOf(ContextUtils.getApplicationContext().getPackageManager());
        shadowPackageManager.setSystemFeature(PackageManager.FEATURE_STRONGBOX_KEYSTORE, false);
        shadowPackageManager.setSystemFeature(PackageManager.FEATURE_HARDWARE_KEYSTORE, true);

        assertFalse(BrowserBoundKeyStore.getDeviceSupportsHardwareKeys());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testToCreateKeyResult_TrustedEnvironment() {
        assertEquals(
                BrowserBoundKeyStore.CreateKeyResult.TRUSTED_ENVIRONMENT,
                BrowserBoundKeyStore.toCreateKeyResult(
                        KeyProperties.SECURITY_LEVEL_TRUSTED_ENVIRONMENT));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testToCreateKeyResult_UnknownSecure() {
        assertEquals(
                BrowserBoundKeyStore.CreateKeyResult.UNKNOWN_SECURE,
                BrowserBoundKeyStore.toCreateKeyResult(
                        KeyProperties.SECURITY_LEVEL_UNKNOWN_SECURE));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testToCreateKeyResult_Software() {
        assertEquals(
                BrowserBoundKeyStore.CreateKeyResult.SOFTWARE,
                BrowserBoundKeyStore.toCreateKeyResult(KeyProperties.SECURITY_LEVEL_SOFTWARE));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testToCreateKeyResult_StrongBox() {
        assertEquals(
                BrowserBoundKeyStore.CreateKeyResult.STRONG_BOX,
                BrowserBoundKeyStore.toCreateKeyResult(KeyProperties.SECURITY_LEVEL_STRONGBOX));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testToCreateKeyResult_UnknownIsUnexpected() {
        assertEquals(
                BrowserBoundKeyStore.CreateKeyResult.UNEXPECTED_SECURITY_LEVEL,
                BrowserBoundKeyStore.toCreateKeyResult(KeyProperties.SECURITY_LEVEL_UNKNOWN));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testToCreateKeyResult_UndefinedValueIsUnexpected() {
        assertEquals(
                BrowserBoundKeyStore.CreateKeyResult.UNEXPECTED_SECURITY_LEVEL,
                BrowserBoundKeyStore.toCreateKeyResult(12345));
    }
}
