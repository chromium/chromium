// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base;

import android.app.ActivityManager;
import android.content.ContentResolver;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.FeatureInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.hardware.Sensor;
import android.hardware.SensorManager;
import android.os.Build;
import android.os.Build.VERSION_CODES;
import android.os.Process;
import android.provider.Settings;
import android.util.DisplayMetrics;

import androidx.annotation.GuardedBy;
import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.BuildConfig;
import org.chromium.build.NativeLibraries;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * Caches device info for the lifetime of the process. Most fields are initialized during app
 * start-up, while GMS info is initialized on first use. For values that might change during the
 * lifetime of the app, refer to @see org.chromium.ui.base.DeviceFormFactor.java
 */
@JNINamespace("base::android::device_info")
@NullMarked
public final class DeviceInfo {
    private static final String TAG = "DeviceInfo";

    @VisibleForTesting
    static final String XR_OPENXR_FEATURE_NAME = "android.software.xr.api.openxr";

    private static boolean sInitialized;
    // Test override for Settings.Global.DEVICE_NAME used by native and Robolectric unit tests.
    private static @Nullable String sDeviceNameForTesting;
    // Volatile because overrides are written on the test or UI thread and read without a lock from
    // any thread (also safely publishing snapshot fields). Never written in production so R8 can
    // strip it and all override checks.
    private static volatile @Nullable DeviceInfo sInstanceForTesting;
    private final IDeviceInfo mIDeviceInfo;
    // Test builds only: value of --force-desktop-android when this instance was created, used
    // to detect switches added after creation (see getInstance()). Always false otherwise.
    private final boolean mForceDesktopSwitchForTesting;
    private @Nullable Boolean mIsRetailDemoMode;

    // This is the minimum width in DP that defines a large display device
    public static final int LARGE_DISPLAY_MIN_SCREEN_WIDTH_600_DP = 600;

    @GuardedBy("CREATION_LOCK")
    private static @Nullable DeviceInfo sInstance;

    private static final Object CREATION_LOCK = new Object();

    private static final Object GMS_INFO_LOCK = new Object();

    @GuardedBy("GMS_INFO_LOCK")
    private static @Nullable GmsInfo sGmsInfo;

    @IntDef({FormFactor.TV, FormFactor.AUTOMOTIVE, FormFactor.DESKTOP, FormFactor.XR})
    @Retention(RetentionPolicy.SOURCE)
    private @interface FormFactor {
        int TV = 0;
        int AUTOMOTIVE = 1;
        int DESKTOP = 2;
        int XR = 3;
    }

    // Set once native has cached any DeviceInfo field. Volatile because native can populate its
    // cache on any thread while test overrides read this on the test or UI thread. Only read by
    // test override helpers so R8 strips it in production.
    static volatile boolean sIsNativeCachedForTesting;

    private static final class GmsInfo {
        final String mVersionCode;
        final @Nullable ApplicationInfo mApplicationInfo;

        GmsInfo(String versionCode, @Nullable ApplicationInfo applicationInfo) {
            mVersionCode = versionCode;
            mApplicationInfo = applicationInfo;
        }
    }

    @VisibleForTesting
    static final class SystemFeatureSnapshot {
        final boolean mHasAutomotive;
        final boolean mHasPc;
        final boolean mHasHingeAngle;
        final boolean mHasXr;
        final int mVulkanDeqpLevel;

        SystemFeatureSnapshot(FeatureInfo[] features) {
            boolean hasAutomotive = false;
            boolean hasPc = false;
            boolean hasHingeAngle = false;
            boolean hasXr = false;
            boolean hasVulkanDeqpLevel = false;
            int vulkanDeqpLevel = 0;

            for (FeatureInfo feature : features) {
                if (feature == null || feature.name == null) {
                    continue;
                }
                String name = feature.name;
                if (PackageManager.FEATURE_AUTOMOTIVE.equals(name)) {
                    hasAutomotive = true;
                } else if (PackageManager.FEATURE_PC.equals(name)) { // nocheck
                    hasPc = true;
                } else if (PackageManager.FEATURE_SENSOR_HINGE_ANGLE.equals(name)) {
                    hasHingeAngle = true;
                } else if (XR_OPENXR_FEATURE_NAME.equals(name)) {
                    hasXr = true;
                } else if (!hasVulkanDeqpLevel
                        && PackageManager.FEATURE_VULKAN_DEQP_LEVEL.equals(name)) {
                    vulkanDeqpLevel = feature.version;
                    hasVulkanDeqpLevel = true;
                }
            }

            mHasAutomotive = hasAutomotive;
            mHasPc = hasPc;
            mHasHingeAngle = hasHingeAngle;
            mHasXr = hasXr;
            mVulkanDeqpLevel = vulkanDeqpLevel;
        }
    }

    // Called by the native code to retrieve field values. There is no easy way to
    // return several fields from Java to native, so instead this calls back into
    // native, passing the fields as parameters to a native function.
    // The native code expects native `fillFields()` to be called inline from this
    // function.
    @CalledByNative
    private static void nativeReadyForFields() {
        sendToNative(getInstance().mIDeviceInfo);
    }

    public static void sendToNative(IDeviceInfo info) {
        DeviceInfoJni.get()
                .fillFields(
                        /* isTV= */ info.isTv,
                        /* isAutomotive= */ info.isAutomotive,
                        /* isFoldable= */ info.isFoldable,
                        /* isDesktop= */ info.isDesktop,
                        /* vulkanDeqpLevel= */ info.vulkanDeqpLevel,
                        /* isXr= */ info.isXr,
                        /* wasLaunchedOnLargeDisplay= */ info.wasLaunchedOnLargeDisplay);
        // Child processes receive GMS through AIDL. The browser's early capability snapshot leaves
        // this null so that initializing the other fields does not trigger the package query.
        if (info.gmsVersionCode != null) {
            DeviceInfoJni.get().setGmsVersionCode(info.gmsVersionCode);
        }
        sIsNativeCachedForTesting = true;
    }

    public static IDeviceInfo getAidlInfo() {
        IDeviceInfo info = getInstance().mIDeviceInfo;
        // Native-only child processes cannot query Java, so materialize the lazy value before
        // parceling this snapshot.
        info.gmsVersionCode = getGmsVersionCode();
        return info;
    }

    public static String getGmsVersionCode() {
        DeviceInfo override = sInstanceForTesting;
        if (override != null && override.mIDeviceInfo.gmsVersionCode != null) {
            return override.mIDeviceInfo.gmsVersionCode;
        }
        synchronized (GMS_INFO_LOCK) {
            return getGmsInfoLocked().mVersionCode;
        }
    }

    @CalledByNative
    private static @JniType("std::string") String getGmsVersionCodeForNative() {
        sIsNativeCachedForTesting = true;
        return getGmsVersionCode();
    }

    public static @Nullable ApplicationInfo getGmsAppInfo() {
        synchronized (GMS_INFO_LOCK) {
            return getGmsInfoLocked().mApplicationInfo;
        }
    }

    @CalledByNativeForTesting
    public static void setGmsVersionCodeForTest(@JniType("std::string") String gmsVersionCode) {
        DeviceInfo next = new DeviceInfo(getInstance());
        next.mIDeviceInfo.gmsVersionCode = gmsVersionCode;
        DeviceInfo prev = swapInstance(next);
        ResettersForTesting.register(() -> swapInstance(prev));
    }

    @CalledByNativeForTesting
    public static void setIsAutomotiveForTesting(boolean isAutomotive) {
        setFormFactor(FormFactor.AUTOMOTIVE, isAutomotive);
    }

    @CalledByNativeForTesting
    public static void resetIsAutomotiveForTesting() {
        swapInstance(null);
    }

    public static void setIsTVForTesting(boolean isTV) {
        setFormFactor(FormFactor.TV, isTV);
    }

    public static boolean isTV() {
        return getInstance().mIDeviceInfo.isTv;
    }

    public static boolean isAutomotive() {
        return getInstance().mIDeviceInfo.isAutomotive;
    }

    /**
     * Checks whether the current device is a foldable device.
     *
     * <p>A device is considered foldable if it both declares the {@code
     * PackageManager.FEATURE_SENSOR_HINGE_ANGLE} system feature and exposes a real {@code
     * Sensor.TYPE_HINGE_ANGLE} sensor. The sensor is required because some system images (notably
     * emulators) declare the feature statically even when no hinge exists.
     *
     * <p><b>Limitation:</b> The hinge angle sensor was officially introduced in Android 11 (API
     * level 30), so early foldable devices that launched on Android 9 or 10 (such as the original
     * Samsung Galaxy Fold, Z Fold2, and Z Flip) use proprietary implementations instead of the
     * standard AOSP hinge sensor. Consequently, this method will incorrectly return {@code false}
     * for those specific legacy devices.
     *
     * @return {@code true} if the device is recognized by the OS as having a hinge angle sensor,
     *     {@code false} otherwise (including on legacy Samsung foldables).
     */
    public static boolean isFoldable() {
        return getInstance().mIDeviceInfo.isFoldable;
    }

    public static boolean isDesktop() {
        return getInstance().mIDeviceInfo.isDesktop;
    }

    public static int getVulkanDeqpLevel() {
        return getInstance().mIDeviceInfo.vulkanDeqpLevel;
    }

    public static boolean isXr() {
        return getInstance().mIDeviceInfo.isXr;
    }

    public static boolean isRetailDemoMode() {
        DeviceInfo instance = getInstance();
        if (instance.mIsRetailDemoMode != null) {
            return instance.mIsRetailDemoMode;
        }
        // Always assume false for tests, unless specifically overridden by a test.
        if (BuildConfig.IS_FOR_TEST) {
            return false;
        }
        ContentResolver resolver = ContextUtils.getApplicationContext().getContentResolver();
        // Android demo mode (Settings.Global.DEVICE_DEMO_MODE is @hide).
        instance.mIsRetailDemoMode = Settings.Global.getInt(resolver, "device_demo_mode", 0) != 0;
        return instance.mIsRetailDemoMode;
    }

    @CalledByNative
    private static boolean isRetailDemoModeForNative() {
        sIsNativeCachedForTesting = true;
        return isRetailDemoMode();
    }

    /**
     * Returns whether the device is running in a user test harness (always {@code false} in
     * test-only builds).
     */
    public static boolean isRunningInUserTestHarness() {
        // Always assume false for tests; some lab devices leave persist.sys.test_harness enabled.
        if (BuildConfig.IS_FOR_TEST) {
            return false;
        }
        return Build.VERSION.SDK_INT >= VERSION_CODES.Q
                && ActivityManager.isRunningInUserTestHarness();
    }

    @CalledByNative
    public static @JniType("std::string") @Nullable String getDeviceName() {
        if (sDeviceNameForTesting != null) {
            return sDeviceNameForTesting;
        }
        try {
            return Settings.Global.getString(
                    ContextUtils.getApplicationContext().getContentResolver(),
                    Settings.Global.DEVICE_NAME);
        } catch (Exception e) {
            return null;
        }
    }

    /**
     * Overrides the value returned by {@link #getDeviceName()} in unit tests so tests can simulate
     * custom or unset device names without modifying global system settings.
     *
     * @param deviceName The test device name override to return from {@link #getDeviceName()}, or
     *     {@code null} to clear the override.
     * @return The previous test override value, or {@code null} if none was set.
     */
    @CalledByNativeForTesting
    public static @JniType("std::optional<std::string>") @Nullable String setDeviceNameForTesting(
            @JniType("std::optional<std::string>") @Nullable String deviceName) {
        String prev = sDeviceNameForTesting;
        sDeviceNameForTesting = deviceName;
        ResettersForTesting.register(() -> sDeviceNameForTesting = prev);
        return prev;
    }

    /** Clears the test override set by {@link #setDeviceNameForTesting(String)}. */
    public static void resetDeviceNameForTesting() {
        sDeviceNameForTesting = null;
    }

    public static boolean isInitializedForTesting() {
        return sInitialized;
    }

    static boolean isGmsInfoInitializedForTesting() {
        synchronized (GMS_INFO_LOCK) {
            return sGmsInfo != null;
        }
    }

    static void resetGmsInfoForTesting() {
        synchronized (GMS_INFO_LOCK) {
            sGmsInfo = null;
        }
        resetInstanceForTesting(); // IN-TEST
    }

    @CalledByNativeForTesting
    public static void setIsXrForTesting(boolean value) {
        setFormFactor(FormFactor.XR, value);
    }

    @CalledByNativeForTesting
    public static void resetIsXrForTesting() {
        swapInstance(null);
    }

    @CalledByNativeForTesting
    public static void setIsRetailDemoModeForTesting(boolean value) {
        DeviceInfo next = new DeviceInfo(getInstance());
        next.mIsRetailDemoMode = value;
        DeviceInfo prev = swapInstance(next);
        ResettersForTesting.register(() -> swapInstance(prev));
    }

    @CalledByNativeForTesting
    static void resetIsRetailDemoModeForTesting() {
        swapInstance(null);
    }

    @CalledByNativeForTesting
    public static void setIsDesktopForTesting(boolean isDesktop) {
        setFormFactor(FormFactor.DESKTOP, isDesktop);
    }

    @CalledByNativeForTesting
    public static void resetIsDesktopForTesting() {
        swapInstance(null);
    }

    @CalledByNativeForTesting
    public static void setIsFoldableForTesting(boolean value) {
        DeviceInfo next = new DeviceInfo(getInstance());
        next.mIDeviceInfo.isFoldable = value;
        DeviceInfo prev = swapInstance(next);
        ResettersForTesting.register(() -> swapInstance(prev));
    }

    @CalledByNativeForTesting
    public static void resetIsFoldableForTesting() {
        swapInstance(null);
    }

    public static void resetInstanceForTesting() {
        resetInstance();
        sInstanceForTesting = null;
        if (sIsNativeCachedForTesting) {
            sendToNative(getInstance().mIDeviceInfo);
        }
    }

    // Does not register a ResettersForTesting callback so it is safe to call while resetting.
    private static @Nullable DeviceInfo swapInstance(@Nullable DeviceInfo next) {
        DeviceInfo prev = sInstanceForTesting;
        if (prev == next) {
            return prev;
        }
        sInstanceForTesting = next;
        if (sIsNativeCachedForTesting) {
            sendToNative(getInstance().mIDeviceInfo);
        }
        return prev;
    }

    private static void setFormFactor(@FormFactor int formFactor, boolean value) {
        DeviceInfo next = new DeviceInfo(getInstance());
        IDeviceInfo info = next.mIDeviceInfo;
        info.isTv = formFactor == FormFactor.TV ? value : (!value && info.isTv);
        info.isAutomotive =
                formFactor == FormFactor.AUTOMOTIVE ? value : (!value && info.isAutomotive);
        info.isDesktop = formFactor == FormFactor.DESKTOP ? value : (!value && info.isDesktop);
        info.isXr = formFactor == FormFactor.XR ? value : (!value && info.isXr);
        if (info.isDesktop) {
            info.isFoldable = false;
        }
        DeviceInfo prev = swapInstance(next);
        ResettersForTesting.register(() -> swapInstance(prev));
    }

    private static void resetInstance() {
        synchronized (CREATION_LOCK) {
            sInstance = null;
        }
    }

    private static boolean hasForceDesktopSwitch() {
        return CommandLine.getInstance().hasSwitch(BaseSwitches.FORCE_DESKTOP_ANDROID);
    }

    private static DeviceInfo getInstance() {
        DeviceInfo override = sInstanceForTesting;
        if (override != null) {
            return override;
        }
        // Tests that mock out things DeviceInfo is based on must call resetInstanceForTesting()
        // so that cached values are invalidated.
        synchronized (CREATION_LOCK) {
            // In test builds, --force-desktop-android can be added after the instance was created
            // (e.g. native browser tests read flags from a command-line file after the Java
            // CommandLine was initialized, and ResettersForTesting does not run there). Rebuild
            // the instance if the switch changed so that isDesktop() reflects it.
            if (BuildConfig.IS_FOR_TEST
                    && sInstance != null
                    && sInstance.mForceDesktopSwitchForTesting != hasForceDesktopSwitch()) {
                sInstance = null;
            }
            if (sInstance == null) {
                sInstance = new DeviceInfo();
                // Robolectric resets shadow state (e.g. ShadowPackageManager system features)
                // between tests, so the cached instance must be dropped too. On devices the
                // underlying values do not change between tests, and the *ForTesting setters
                // register their own resetters.
                if (BuildConfig.IS_ROBOLECTRIC) {
                    ResettersForTesting.register(DeviceInfo::resetInstance);
                }
            }
            return sInstance;
        }
    }

    @GuardedBy("GMS_INFO_LOCK")
    private static GmsInfo getGmsInfoLocked() {
        if (sGmsInfo == null) {
            PackageInfo packageInfo = PackageUtils.getPackageInfo("com.google.android.gms", 0);
            String versionCode = "gms versionCode not available.";
            ApplicationInfo applicationInfo = null;
            if (packageInfo != null) {
                versionCode = String.valueOf(packageVersionCode(packageInfo));
                applicationInfo = packageInfo.applicationInfo;
            }
            sGmsInfo = new GmsInfo(versionCode, applicationInfo);
        }
        return sGmsInfo;
    }

    /**
     * Return the "long" version code of the given PackageInfo. Does the right thing for
     * before/after Android P when this got wider.
     */
    public static long packageVersionCode(PackageInfo pi) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            return pi.getLongVersionCode();
        } else {
            return pi.versionCode;
        }
    }

    /**
     * Returns CPU architecture name, see "arch:" in:
     * https://chromium.googlesource.com/chromium/src.git/+/master/docs/updater/protocol_3_1.md
     */
    public static String getArch() {
        boolean is64Bit = Process.is64Bit();
        if (NativeLibraries.sCpuFamily == NativeLibraries.CPU_FAMILY_ARM) {
            return is64Bit ? "arm64" : "arm";
        } else if (NativeLibraries.sCpuFamily == NativeLibraries.CPU_FAMILY_X86) {
            return is64Bit ? "x86_64" : "x86";
        }
        return "";
    }

    /** Returns the device's screen width in density-independent pixels (dp). */
    private static int getDeviceWidthInDp() {
        DisplayMetrics displayMetrics =
                ContextUtils.getApplicationContext().getResources().getDisplayMetrics();
        return (int) (displayMetrics.widthPixels / displayMetrics.density);
    }

    @VisibleForTesting
    static @Nullable SystemFeatureSnapshot getSystemFeatureSnapshot(PackageManager pm) {
        try {
            FeatureInfo[] features = pm.getSystemAvailableFeatures();
            return features == null ? null : new SystemFeatureSnapshot(features);
        } catch (SecurityException e) {
            Log.e(TAG, "Unable to query available system features", e);
            return null;
        }
    }

    /**
     * Returns whether the device actually has a hinge angle sensor. Devices with a real hinge are
     * required to expose a {@link Sensor#TYPE_HINGE_ANGLE} sensor, but some system images (notably
     * emulators) declare {@code PackageManager.FEATURE_SENSOR_HINGE_ANGLE} without having one.
     */
    private static boolean hasHingeAngleSensor(Context context) {
        // TYPE_HINGE_ANGLE was added in Android 11 (API 30).
        if (Build.VERSION.SDK_INT < VERSION_CODES.R) return false;

        var sensorManager = (SensorManager) context.getSystemService(Context.SENSOR_SERVICE);
        return sensorManager != null
                && sensorManager.getDefaultSensor(Sensor.TYPE_HINGE_ANGLE) != null;
    }

    private DeviceInfo(DeviceInfo other) {
        mIDeviceInfo = new IDeviceInfo();
        mIDeviceInfo.gmsVersionCode = other.mIDeviceInfo.gmsVersionCode;
        mIDeviceInfo.isAutomotive = other.mIDeviceInfo.isAutomotive;
        mIDeviceInfo.isDesktop = other.mIDeviceInfo.isDesktop;
        mIDeviceInfo.isFoldable = other.mIDeviceInfo.isFoldable;
        mIDeviceInfo.isTv = other.mIDeviceInfo.isTv;
        mIDeviceInfo.vulkanDeqpLevel = other.mIDeviceInfo.vulkanDeqpLevel;
        mIDeviceInfo.isXr = other.mIDeviceInfo.isXr;
        mIDeviceInfo.wasLaunchedOnLargeDisplay = other.mIDeviceInfo.wasLaunchedOnLargeDisplay;
        mForceDesktopSwitchForTesting = other.mForceDesktopSwitchForTesting;
        mIsRetailDemoMode = other.mIsRetailDemoMode;
    }

    private DeviceInfo() {
        mIDeviceInfo = new IDeviceInfo();
        sInitialized = true;
        Context appContext = ContextUtils.getApplicationContext();
        PackageManager pm = appContext.getPackageManager();
        // See https://developer.android.com/training/tv/start/hardware.html#runtime-check.
        int uiMode = appContext.getResources().getConfiguration().uiMode;
        mIDeviceInfo.isTv =
                (uiMode & Configuration.UI_MODE_TYPE_MASK) == Configuration.UI_MODE_TYPE_TELEVISION;

        // On Android T+, reuse the feature list that is already needed for the Vulkan deQP level
        // rather than making separate PackageManager calls for each form-factor feature.
        SystemFeatureSnapshot systemFeatures =
                Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU
                        ? getSystemFeatureSnapshot(pm)
                        : null;

        boolean isAutomotive;
        if (systemFeatures != null) {
            isAutomotive = systemFeatures.mHasAutomotive;
        } else {
            try {
                isAutomotive = pm.hasSystemFeature(PackageManager.FEATURE_AUTOMOTIVE);
            } catch (SecurityException e) {
                Log.e(TAG, "Unable to query for Automotive system feature", e);

                // `hasSystemFeature` can possibly throw an exception on modified instances of
                // Android. In this case, assume the device is not a car since automotive vehicles
                // should not have such a modification.
                isAutomotive = false;
            }
        }
        mIDeviceInfo.isAutomotive = isAutomotive;

        mForceDesktopSwitchForTesting = BuildConfig.IS_FOR_TEST && hasForceDesktopSwitch();
        mIDeviceInfo.isDesktop =
                (BuildConfig.IS_DESKTOP_ANDROID
                                && (systemFeatures != null
                                        ? systemFeatures.mHasPc
                                        : pm.hasSystemFeature(
                                                PackageManager.FEATURE_PC))) // nocheck
                        || CommandLine.getInstance().hasSwitch(BaseSwitches.FORCE_DESKTOP_ANDROID);

        if (Process.isIsolated()) {
            // TODO(crbug.com/583357788): All java DeviceInfo in child process should be populated
            // from browser-provided DeviceInfo bundle.
            mIDeviceInfo.isFoldable = DeviceInfoJni.get().isFoldable();
        } else {
            // Detect whether device is foldable. The system feature alone is not sufficient:
            // emulator system images declare FEATURE_SENSOR_HINGE_ANGLE in
            // /vendor/etc/permissions/handheld_core_hardware.xml even for AVDs configured without a
            // hinge (hw.sensor.hinge = no), so phone-sized emulators look like foldables. Devices
            // with a real hinge must also expose a TYPE_HINGE_ANGLE sensor (CDD 7.3.12), so require
            // the sensor itself. The sensor lookup is short-circuited by the feature check, so it
            // is only performed on the few devices that declare the feature. See
            // crbug.com/555859584.
            mIDeviceInfo.isFoldable =
                    !mIDeviceInfo.isDesktop
                            && Build.VERSION.SDK_INT >= VERSION_CODES.R
                            && (systemFeatures != null
                                    ? systemFeatures.mHasHingeAngle
                                    : pm.hasSystemFeature(
                                            PackageManager.FEATURE_SENSOR_HINGE_ANGLE))
                            && hasHingeAngleSensor(appContext);
        }

        mIDeviceInfo.vulkanDeqpLevel = systemFeatures == null ? 0 : systemFeatures.mVulkanDeqpLevel;

        mIDeviceInfo.wasLaunchedOnLargeDisplay =
                getDeviceWidthInDp() >= LARGE_DISPLAY_MIN_SCREEN_WIDTH_600_DP;

        mIDeviceInfo.isXr =
                systemFeatures != null
                        ? systemFeatures.mHasXr
                        : pm.hasSystemFeature(XR_OPENXR_FEATURE_NAME);
    }

    @NativeMethods
    interface Natives {
        void fillFields(
                boolean isTV,
                boolean isAutomotive,
                boolean isFoldable,
                boolean isDesktop,
                int vulkanDeqpLevel,
                boolean isXr,
                boolean wasLaunchedOnLargeDisplay);

        void setGmsVersionCode(@JniType("std::string") String gmsVersionCode);

        boolean isFoldable();
    }
}
