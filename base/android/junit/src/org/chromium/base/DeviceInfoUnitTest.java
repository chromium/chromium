// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.FeatureInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.hardware.Sensor;
import android.hardware.SensorManager;
import android.os.Build;
import android.provider.Settings;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.SensorBuilder;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Robolectric unit tests for {@link DeviceInfo}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DeviceInfoUnitTest {
    private static final String GMS_PACKAGE_NAME = "com.google.android.gms";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private DeviceInfo.Natives mNatives;

    @Before
    public void setUp() {
        DeviceInfo.resetGmsInfoForTesting();
        DeviceInfo.resetDeviceNameForTesting();
    }

    @After
    public void tearDown() {
        DeviceInfo.resetGmsInfoForTesting();
        DeviceInfo.resetDeviceNameForTesting();
    }

    @Test
    public void testGetDeviceName() {
        assertNull(DeviceInfo.getDeviceName());

        Settings.Global.putString(
                ContextUtils.getApplicationContext().getContentResolver(),
                Settings.Global.DEVICE_NAME,
                "Pixel Test Device");
        assertEquals("Pixel Test Device", DeviceInfo.getDeviceName());

        assertNull(DeviceInfo.setDeviceNameForTesting("Override Device Name"));
        assertEquals("Override Device Name", DeviceInfo.getDeviceName());

        assertEquals("Override Device Name", DeviceInfo.setDeviceNameForTesting(null));
        assertEquals("Pixel Test Device", DeviceInfo.getDeviceName());

        DeviceInfo.setDeviceNameForTesting("Override Device Name");
        DeviceInfo.resetDeviceNameForTesting();
        assertEquals("Pixel Test Device", DeviceInfo.getDeviceName());
    }

    @Test
    public void testGetDeviceName_runtimeExceptionReturnsNull() {
        Context originalContext = ContextUtils.getApplicationContext();
        Context mockContext = mock(Context.class);
        when(mockContext.getContentResolver()).thenThrow(new SecurityException());
        ContextUtils.initApplicationContextForTests(mockContext);
        try {
            assertNull(DeviceInfo.getDeviceName());
        } finally {
            ContextUtils.initApplicationContextForTests(originalContext);
        }
    }

    @Test
    public void testDeviceInfoInitializationDoesNotInitializeGmsInfo() {
        DeviceInfo.isFoldable();

        assertFalse(DeviceInfo.isGmsInfoInitializedForTesting());
    }

    @Test
    public void testRetailDemoModeOverrideAndReset() {
        assertFalse(DeviceInfo.isRetailDemoMode());

        // Native has not read the value, so the setters must not call into JNI.
        DeviceInfo.setIsRetailDemoModeForTesting(true);
        assertTrue(DeviceInfo.isRetailDemoMode());

        DeviceInfo.resetIsRetailDemoModeForTesting();
        assertFalse(DeviceInfo.isRetailDemoMode());
    }

    @Test
    public void testGmsInfoIsInitializedLazilyAndCached() {
        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = GMS_PACKAGE_NAME;
        packageInfo.versionCode = 12345;
        packageInfo.applicationInfo = new ApplicationInfo();
        packageInfo.applicationInfo.packageName = GMS_PACKAGE_NAME;
        ShadowPackageManager packageManager =
                shadowOf(ContextUtils.getApplicationContext().getPackageManager());
        packageManager.installPackage(packageInfo);

        assertFalse(DeviceInfo.isGmsInfoInitializedForTesting());
        assertEquals("12345", DeviceInfo.getGmsVersionCode());
        ApplicationInfo applicationInfo = DeviceInfo.getGmsAppInfo();
        assertNotNull(applicationInfo);
        assertEquals(GMS_PACKAGE_NAME, applicationInfo.packageName);
        assertTrue(DeviceInfo.isGmsInfoInitializedForTesting());

        packageManager.removePackage(GMS_PACKAGE_NAME);
        assertEquals("12345", DeviceInfo.getGmsVersionCode());
        assertEquals(applicationInfo, DeviceInfo.getGmsAppInfo());
    }

    @Test
    public void testGetAidlInfoInitializesGmsInfo() {
        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = GMS_PACKAGE_NAME;
        packageInfo.versionCode = 12345;
        ShadowPackageManager packageManager =
                shadowOf(ContextUtils.getApplicationContext().getPackageManager());
        packageManager.installPackage(packageInfo);

        assertFalse(DeviceInfo.isGmsInfoInitializedForTesting());

        assertEquals("12345", DeviceInfo.getAidlInfo().gmsVersionCode);
        assertTrue(DeviceInfo.isGmsInfoInitializedForTesting());
    }

    @Test
    public void testGmsVersionOverrideDoesNotInitializeGmsInfo() {
        DeviceInfo.setGmsVersionCodeForTest("67890");

        assertEquals("67890", DeviceInfo.getGmsVersionCode());
        assertFalse(DeviceInfo.isGmsInfoInitializedForTesting());
    }

    @Test
    public void testGetSystemFeatureSnapshot() {
        PackageManager pm = mock(PackageManager.class);
        FeatureInfo unnamedFeature = new FeatureInfo();
        FeatureInfo vulkanFeature = createFeature(PackageManager.FEATURE_VULKAN_DEQP_LEVEL);
        vulkanFeature.version = 0x07E70301;
        when(pm.getSystemAvailableFeatures())
                .thenReturn(
                        new FeatureInfo[] {
                            null,
                            unnamedFeature,
                            createFeature(PackageManager.FEATURE_AUTOMOTIVE),
                            createFeature(PackageManager.FEATURE_PC), // nocheck
                            createFeature(PackageManager.FEATURE_SENSOR_HINGE_ANGLE),
                            createFeature(DeviceInfo.XR_OPENXR_FEATURE_NAME),
                            vulkanFeature
                        });

        DeviceInfo.SystemFeatureSnapshot snapshot = DeviceInfo.getSystemFeatureSnapshot(pm);

        assertTrue(snapshot.mHasAutomotive);
        assertTrue(snapshot.mHasPc);
        assertTrue(snapshot.mHasHingeAngle);
        assertTrue(snapshot.mHasXr);
        assertEquals(0x07E70301, snapshot.mVulkanDeqpLevel);
    }

    @Test
    public void testGetSystemFeatureSnapshot_missingFeatures() {
        PackageManager pm = mock(PackageManager.class);
        when(pm.getSystemAvailableFeatures()).thenReturn(new FeatureInfo[0]);

        DeviceInfo.SystemFeatureSnapshot snapshot = DeviceInfo.getSystemFeatureSnapshot(pm);

        assertFalse(snapshot.mHasAutomotive);
        assertFalse(snapshot.mHasPc);
        assertFalse(snapshot.mHasHingeAngle);
        assertFalse(snapshot.mHasXr);
        assertEquals(0, snapshot.mVulkanDeqpLevel);
    }

    @Test
    public void testGetSystemFeatureSnapshot_nullFeatureList() {
        PackageManager pm = mock(PackageManager.class);
        when(pm.getSystemAvailableFeatures()).thenReturn(null);

        assertNull(DeviceInfo.getSystemFeatureSnapshot(pm));
    }

    @Test
    public void testGetSystemFeatureSnapshot_securityException() {
        PackageManager pm = mock(PackageManager.class);
        when(pm.getSystemAvailableFeatures()).thenThrow(new SecurityException());

        assertNull(DeviceInfo.getSystemFeatureSnapshot(pm));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testIsFoldable_hingeFeatureAndSensor() {
        setHasHingeAngleFeature(true);
        addHingeAngleSensor();

        assertTrue(DeviceInfo.isFoldable());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testIsFoldable_hingeFeatureWithoutSensor() {
        // Emulator system images declare FEATURE_SENSOR_HINGE_ANGLE in
        // /vendor/etc/permissions/handheld_core_hardware.xml even when the AVD has no hinge, so
        // the feature alone must not make a device look foldable. See crbug.com/555859584.
        setHasHingeAngleFeature(true);

        assertFalse(DeviceInfo.isFoldable());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testIsFoldable_noHingeFeature() {
        addHingeAngleSensor();

        assertFalse(DeviceInfo.isFoldable());
    }

    @Test
    public void testInstanceIsCachedAndResetForTesting() {
        ShadowPackageManager pm =
                shadowOf(ContextUtils.getApplicationContext().getPackageManager());
        assertFalse(DeviceInfo.isAutomotive());

        pm.setSystemFeature(PackageManager.FEATURE_AUTOMOTIVE, true);
        // Cached instance should still return false until resetInstanceForTesting() is called.
        assertFalse(DeviceInfo.isAutomotive());

        DeviceInfo.setIsDesktopForTesting(true);
        DeviceInfo.resetInstanceForTesting();
        assertTrue(DeviceInfo.isAutomotive());
        assertFalse(DeviceInfo.isDesktop());
    }

    @Test
    public void testForceDesktopSwitchAddedAfterCachingIsPickedUp() {
        assertFalse(DeviceInfo.isDesktop());

        // Native browser tests add this switch after DeviceInfo may already have been cached.
        // CommandLineFlags.reset() only undoes flags applied via annotations, so remove the switch
        // explicitly to avoid leaking it into later tests in the same JVM.
        CommandLine.getInstance().appendSwitch(BaseSwitches.FORCE_DESKTOP_ANDROID);
        try {
            assertTrue(DeviceInfo.isDesktop());
        } finally {
            CommandLine.getInstance().removeSwitch(BaseSwitches.FORCE_DESKTOP_ANDROID);
        }
    }

    @Test
    public void testFormFactorOverridesDoNotPoisonSiblings() {
        shadowOf(ContextUtils.getApplicationContext().getPackageManager())
                .setSystemFeature(PackageManager.FEATURE_AUTOMOTIVE, true);
        assertTrue(DeviceInfo.isAutomotive());

        DeviceInfo.setIsFoldableForTesting(true);
        DeviceInfo.setGmsVersionCodeForTest("67890");
        DeviceInfo.setIsDesktopForTesting(true);
        assertTrue(DeviceInfo.isDesktop());
        assertFalse(DeviceInfo.isAutomotive());
        assertFalse(DeviceInfo.isFoldable());
        assertEquals("67890", DeviceInfo.getGmsVersionCode());

        DeviceInfo.resetIsDesktopForTesting();
        assertFalse(DeviceInfo.isDesktop());
        assertTrue(DeviceInfo.isAutomotive());
    }

    @Test
    public void testOverridesSyncToNativeWhenCached() {
        DeviceInfoJni.setInstanceForTesting(mNatives);
        try {
            shadowOf(ContextUtils.getApplicationContext().getPackageManager())
                    .setSystemFeature(PackageManager.FEATURE_AUTOMOTIVE, true);
            IDeviceInfo baseInfo = DeviceInfo.getAidlInfo();
            DeviceInfo.sendToNative(baseInfo);

            InOrder order = inOrder(mNatives);
            DeviceInfo.setGmsVersionCodeForTest("67890");
            order.verify(mNatives).setGmsVersionCode("67890");

            DeviceInfo.setIsXrForTesting(true);
            order.verify(mNatives)
                    .fillFields(
                            /* isTV= */ false,
                            /* isAutomotive= */ false,
                            /* isFoldable= */ baseInfo.isFoldable,
                            /* isDesktop= */ false,
                            /* vulkanDeqpLevel= */ baseInfo.vulkanDeqpLevel,
                            /* isXr= */ true,
                            /* wasLaunchedOnLargeDisplay= */ baseInfo.wasLaunchedOnLargeDisplay);
            order.verify(mNatives).setGmsVersionCode("67890");

            DeviceInfo.resetIsXrForTesting();
            order.verify(mNatives)
                    .fillFields(
                            /* isTV= */ false,
                            /* isAutomotive= */ true,
                            /* isFoldable= */ baseInfo.isFoldable,
                            /* isDesktop= */ false,
                            /* vulkanDeqpLevel= */ baseInfo.vulkanDeqpLevel,
                            /* isXr= */ false,
                            /* wasLaunchedOnLargeDisplay= */ baseInfo.wasLaunchedOnLargeDisplay);
            order.verify(mNatives).setGmsVersionCode(baseInfo.gmsVersionCode);
        } finally {
            DeviceInfo.sIsNativeCachedForTesting = false;
        }
    }

    private static void setHasHingeAngleFeature(boolean hasFeature) {
        Shadows.shadowOf(ContextUtils.getApplicationContext().getPackageManager())
                .setSystemFeature(PackageManager.FEATURE_SENSOR_HINGE_ANGLE, hasFeature);
    }

    private static void addHingeAngleSensor() {
        var context = ContextUtils.getApplicationContext();
        var sensorManager = (SensorManager) context.getSystemService(Context.SENSOR_SERVICE);
        Shadows.shadowOf(sensorManager)
                .addSensor(SensorBuilder.newBuilder().setType(Sensor.TYPE_HINGE_ANGLE).build());
    }

    private static FeatureInfo createFeature(String name) {
        FeatureInfo feature = new FeatureInfo();
        feature.name = name;
        return feature;
    }
}
