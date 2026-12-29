// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.incognito.reauth;

import android.os.Build;

import androidx.annotation.VisibleForTesting;
import androidx.fragment.app.FragmentActivity;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.TriState;
import org.chromium.base.TriStateUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.device_reauth.BiometricStatus;
import org.chromium.chrome.browser.device_reauth.DeviceAuthAvailabilityCheckerBridge;
import org.chromium.chrome.browser.device_reauth.DeviceAuthSource;
import org.chromium.chrome.browser.device_reauth.ReauthenticatorBridge;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.user_prefs.UserPrefs;

/** This class is responsible for managing the Incognito re-authentication flow. */
@NullMarked
public class IncognitoReauthManager {
    private static @TriState int sIsIncognitoReauthFeatureAvailableForTesting;
    private final ReauthenticatorBridge mReauthenticatorBridge;

    /**
     * A callback interface which is used for re-authentication in {@link
     * IncognitoReauthManager#startReauthenticationFlow(IncognitoReauthCallback)}.
     */
    public interface IncognitoReauthCallback {
        // This is invoked when either the Incognito re-authentication feature is not available or
        // the device screen lock is not setup or there's an authentication already in progress.
        void onIncognitoReauthNotPossible();

        // This is invoked when the Incognito re-authentication resulted in success.
        void onIncognitoReauthSuccess();

        // This is invoked when the Incognito re-authentication resulted in failure.
        void onIncognitoReauthFailure();
    }

    public IncognitoReauthManager(FragmentActivity activity, Profile profile) {
        // TODO(crbug.com/574398039): Instantiate the reauthenticator bridge only if biometric
        // authentication is available/required.
        this(ReauthenticatorBridge.create(activity, profile, DeviceAuthSource.INCOGNITO));
    }

    @VisibleForTesting
    public IncognitoReauthManager(ReauthenticatorBridge reauthenticatorBridge) {
        mReauthenticatorBridge = reauthenticatorBridge;
    }

    /**
     * Starts the authentication flow. This is an asynchronous method call which would invoke the
     * passed {@link IncognitoReauthCallback} parameter once executed.
     *
     * @param incognitoReauthCallback A {@link IncognitoReauthCallback} callback that would be run
     *     once the authentication is executed.
     */
    public void startReauthenticationFlow(IncognitoReauthCallback incognitoReauthCallback) {
        boolean isBiometricUnavailable =
                ChromeFeatureList.isEnabled(ChromeFeatureList.DEVICE_REAUTH_REFACTOR)
                        ? DeviceAuthAvailabilityCheckerBridge.getBiometricAvailabilityStatus()
                                == BiometricStatus.UNAVAILABLE
                        : mReauthenticatorBridge.getBiometricAvailabilityStatus()
                                == BiometricStatus.UNAVAILABLE;
        if (isBiometricUnavailable || !isIncognitoReauthFeatureAvailable()) {
            incognitoReauthCallback.onIncognitoReauthNotPossible();
            return;
        }

        mReauthenticatorBridge.reauthenticate(
                success -> {
                    if (success) {
                        incognitoReauthCallback.onIncognitoReauthSuccess();
                    } else {
                        incognitoReauthCallback.onIncognitoReauthFailure();
                    }
                });
    }

    /**
     * Cleans up C++ objects owned by this class. Typically, called when the Activity is being
     * destroyed.
     */
    public void destroy() {
        mReauthenticatorBridge.destroy();
    }

    /**
     * @return A boolean indicating whether the platform version supports reauth and the
     *     corresponding Chrome feature flag is on;
     *     <p>For a more complete check, rely on the method {@link
     *     IncognitoReauthManager#isIncognitoReauthEnabled(Profile)} instead.
     */
    public static boolean isIncognitoReauthFeatureAvailable() {
        if (sIsIncognitoReauthFeatureAvailableForTesting != TriState.NOT_SET) {
            return sIsIncognitoReauthFeatureAvailableForTesting == TriState.TRUE;
        }
        // The implementation relies on {@link BiometricManager} which was introduced in API
        // level 29. Android Q is not supported due to a potential bug in BiometricPrompt.
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.R;
    }

    /**
     * @param profile The {@link Profile} which is used to query the preference value of the
     *     Incognito lock setting.
     * @return A boolean indicating if Incognito re-authentication is possible or not.
     */
    public static boolean isIncognitoReauthEnabled(Profile profile) {
        return isIncognitoReauthFeatureAvailable()
                && IncognitoReauthSettingUtils.isDeviceScreenLockEnabled()
                && isIncognitoReauthSettingEnabled(profile);
    }

    public static void setIsIncognitoReauthFeatureAvailableForTesting(boolean isAvailable) {
        sIsIncognitoReauthFeatureAvailableForTesting = TriStateUtils.from(isAvailable);
        ResettersForTesting.register(
                () -> sIsIncognitoReauthFeatureAvailableForTesting = TriState.NOT_SET);
    }

    private static boolean isIncognitoReauthSettingEnabled(Profile profile) {
        return UserPrefs.get(profile).getBoolean(Pref.INCOGNITO_REAUTHENTICATION_FOR_ANDROID);
    }
}
