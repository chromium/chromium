// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.AUTOFILL_THIRD_PARTY_MODE_STATE;

import android.content.ComponentName;
import android.text.TextUtils;
import android.view.autofill.AutofillManager;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.autofill.AutofillManagerWrapper;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Helper functions for using Android Autofill in Chrome. */
@NullMarked
@JNINamespace("autofill")
public class AutofillClientProviderUtils {
    private static final String TAG = "AutofillClientProviderUtils";

    private static final String AWG_PACKAGE_NAME = "com.google.android.gms";
    private static volatile @Nullable Integer sAndroidAutofillFrameworkAvailabilityForTesting;
    private static volatile @Nullable String sAndroidAutofillServicePackageNameForTesting;

    /**
     * Overrides the return value of {@link getAndroidAutofillFrameworkAvailability} to the given
     * {@code availability} value until the tearDown calls the resetter. No manual teardown
     * required.
     *
     * @param availability The return value for tests.
     */
    public static void setAutofillAvailabilityToUseForTesting(
            @Nullable @AndroidAutofillAvailabilityStatus Integer availability) {
        sAndroidAutofillFrameworkAvailabilityForTesting = availability;
        ResettersForTesting.register(() -> sAndroidAutofillFrameworkAvailabilityForTesting = null);
    }

    /**
     * Overrides the return value of {@link getAutofillServicePackage} to the given {@code
     * packageName} value until the tearDown calls the resetter. No manual teardown required.
     *
     * @param packageName The return value for tests.
     */
    public static void setAutofillServicePackageToUseForTesting(@Nullable String packageName) {
        sAndroidAutofillServicePackageNameForTesting = packageName;
        ResettersForTesting.register(() -> sAndroidAutofillServicePackageNameForTesting = null);
    }

    /**
     * Checks whether Android platform Autofill (third-party Autofill mode) is available and enabled
     * for the given profile.
     *
     * @param profile A {@link Profile} which keeps the pref enabling this feature.
     * @return true if platform Autofill is enabled for the profile.
     */
    public static boolean isPlatformAutofillEnabledForProfile(Profile profile) {
        return getAndroidAutofillFrameworkAvailability(UserPrefs.get(profile))
                == AndroidAutofillAvailabilityStatus.AVAILABLE;
    }

    /**
     * Returns whether all conditions are met for using the Android Autofill framework in Chrome on
     * Android: The AutofillManager exists, is enabled, and its provider is not Autofill with
     * Google.
     *
     * @param prefs A {@link PrefService} which keeps the pref enabling this feature.
     * @return {@link AndroidAutofillAvailabilityStatus.AVAILABLE} if Android Autofill can be used
     *     or a reason why it can't.
     */
    @CalledByNative
    public static int getAndroidAutofillFrameworkAvailability(
            @JniType("PrefService*") PrefService prefs) {
        @Nullable Integer availabilityForTesting = sAndroidAutofillFrameworkAvailabilityForTesting;
        if (availabilityForTesting != null) {
            return availabilityForTesting;
        }
        // LINT.IfChange(AndroidAutofillFastPathPrefs)
        if (!prefs.getBoolean(Pref.AUTOFILL_THIRD_PARTY_PASSWORD_MANAGERS_ALLOWED)) {
            return AndroidAutofillAvailabilityStatus.NOT_ALLOWED_BY_POLICY;
        }
        SystemAutofillAvailability systemAvailability = querySystemAutofillAvailability();
        if (systemAvailability.mStatus != null) {
            return systemAvailability.mStatus;
        }
        final String autofillServicePackage = assumeNonNull(systemAvailability.mServicePackage);
        // If the user explicitly chose the current Autofill Service before, use it again. The
        // browser may default to built-in Autofill while the preferred provider is unavailable.
        String storedPackage =
                prefs.getString(Pref.AUTOFILL_THIRD_PARTY_PACKAGE_USED_FOR_PLATFORM_AUTOFILL);
        // The check for "/" here is to migrate old clients that used to use the component name to
        // the new convention of using the package name.
        if (storedPackage != null && storedPackage.contains("/")) {
            ComponentName component = ComponentName.unflattenFromString(storedPackage);
            storedPackage = component != null ? component.getPackageName() : "";
            prefs.setString(
                    Pref.AUTOFILL_THIRD_PARTY_PACKAGE_USED_FOR_PLATFORM_AUTOFILL, storedPackage);
        }
        if (!TextUtils.isEmpty(storedPackage) && autofillServicePackage.equals(storedPackage)) {
            return AndroidAutofillAvailabilityStatus.AVAILABLE;
        }
        // If the user used platform autofill before, keep using it — even with a new service.
        return prefs.getBoolean(Pref.AUTOFILL_USING_PLATFORM_AUTOFILL)
                ? AndroidAutofillAvailabilityStatus.AVAILABLE
                : AndroidAutofillAvailabilityStatus.SETTING_TURNED_OFF;
        // LINT.ThenChange(//chrome/browser/ui/autofill/autofill_client_provider.cc:AndroidAutofillFastPathPrefs)
    }

    /**
     * Queries system {@link AutofillManager} availability for UMA. Precondition: callers must have
     * verified that policy allows third-party managers and that both {@link
     * Pref#AUTOFILL_USING_PLATFORM_AUTOFILL} and {@link
     * Pref#AUTOFILL_THIRD_PARTY_PACKAGE_USED_FOR_PLATFORM_AUTOFILL} are off, so an active
     * non-Google service maps to {@link AndroidAutofillAvailabilityStatus#SETTING_TURNED_OFF}.
     */
    @CalledByNative
    @VisibleForTesting
    static @JniType("AndroidAutofillAvailabilityStatus") @AndroidAutofillAvailabilityStatus int
            getSystemAutofillAvailabilityForUma() {
        @Nullable Integer availabilityForTesting = sAndroidAutofillFrameworkAvailabilityForTesting;
        if (availabilityForTesting != null) {
            return availabilityForTesting;
        }
        @Nullable Integer status = querySystemAutofillAvailability().mStatus;
        return status != null ? status : AndroidAutofillAvailabilityStatus.SETTING_TURNED_OFF;
    }

    private static final class SystemAutofillAvailability {
        // Null when a non-Google third-party autofill service is ready and prefs must be checked.
        final @Nullable @AndroidAutofillAvailabilityStatus Integer mStatus;
        final @Nullable String mServicePackage;

        SystemAutofillAvailability(
                @Nullable @AndroidAutofillAvailabilityStatus Integer status,
                @Nullable String servicePackage) {
            mStatus = status;
            mServicePackage = servicePackage;
        }
    }

    private static SystemAutofillAvailability querySystemAutofillAvailability() {
        AutofillManager manager =
                ContextUtils.getApplicationContext().getSystemService(AutofillManager.class);
        if (manager == null) {
            return new SystemAutofillAvailability(
                    AndroidAutofillAvailabilityStatus.ANDROID_AUTOFILL_MANAGER_NOT_AVAILABLE, null);
        }
        if (!AutofillManagerWrapper.isAutofillSupported(manager)) {
            return new SystemAutofillAvailability(
                    AndroidAutofillAvailabilityStatus.ANDROID_AUTOFILL_NOT_SUPPORTED, null);
        }
        final @Nullable String autofillServicePackage = getAutofillServicePackage(manager);
        if (autofillServicePackage == null) {
            return new SystemAutofillAvailability(
                    AndroidAutofillAvailabilityStatus.UNKNOWN_ANDROID_AUTOFILL_SERVICE, null);
        }
        if (AWG_PACKAGE_NAME.equals(autofillServicePackage)) {
            return new SystemAutofillAvailability(
                    AndroidAutofillAvailabilityStatus.ANDROID_AUTOFILL_SERVICE_IS_GOOGLE, null);
        }
        return new SystemAutofillAvailability(/* status= */ null, autofillServicePackage);
    }

    @CalledByNative
    public static void setThirdPartyModePref(boolean usesPlatformAutofill) {
        SharedPreferencesManager prefManager = ChromeSharedPreferences.getInstance();
        prefManager.writeBoolean(AUTOFILL_THIRD_PARTY_MODE_STATE, usesPlatformAutofill);
    }

    @CalledByNative
    public static void updatePackageUsedForAutofill(
            @JniType("PrefService*") PrefService prefs, boolean currentlyUsesPlatformAutofill) {
        if (currentlyUsesPlatformAutofill) {
            saveThirdPartyPackageUsedForAutofill(prefs, currentlyUsesPlatformAutofill);
        } else {
            prefs.setString(Pref.AUTOFILL_THIRD_PARTY_PACKAGE_USED_FOR_PLATFORM_AUTOFILL, "");
        }
    }

    private static void saveThirdPartyPackageUsedForAutofill(
            PrefService prefs, boolean currentlyUsesPlatformAutofill) {
        final boolean hasUsedPlatformAutofillBefore =
                !TextUtils.isEmpty(
                        prefs.getString(
                                Pref.AUTOFILL_THIRD_PARTY_PACKAGE_USED_FOR_PLATFORM_AUTOFILL));
        assert currentlyUsesPlatformAutofill || hasUsedPlatformAutofillBefore
                : "With Chrome as Autofill provider, saving the Autofill service makes no sense!";
        final @Nullable String autofillServicePackage =
                getAutofillServicePackage(
                        ContextUtils.getApplicationContext()
                                .getSystemService(AutofillManager.class));
        if (autofillServicePackage == null) {
            return; // No update possible.
        }
        if (AWG_PACKAGE_NAME.equals(autofillServicePackage)) {
            return; // AWG can never be the preferred Autofill service.
        }
        prefs.setString(
                Pref.AUTOFILL_THIRD_PARTY_PACKAGE_USED_FOR_PLATFORM_AUTOFILL,
                autofillServicePackage);
    }

    private static @Nullable String getAutofillServicePackage(@Nullable AutofillManager manager) {
        @Nullable String packageNameForTesting = sAndroidAutofillServicePackageNameForTesting;
        if (packageNameForTesting != null) {
            return packageNameForTesting;
        }
        if (manager == null) {
            return null;
        }
        final @Nullable ComponentName componentName =
                AutofillManagerWrapper.getAutofillServiceComponentName(manager);
        if (componentName == null) {
            return null; // No update possible. Should never happen.
        }
        return componentName.getPackageName();
    }

    private AutofillClientProviderUtils() {}
}
