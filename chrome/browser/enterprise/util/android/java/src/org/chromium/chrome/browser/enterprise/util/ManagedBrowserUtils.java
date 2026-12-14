// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.enterprise.util;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.google_apis.gaia.GaiaId;

/** Util methods for interacting with managed browser (enterprise) state. */
@JNINamespace("enterprise_util")
@NullMarked
public class ManagedBrowserUtils {
    /** Wrapper around native call to determine if the browser is managed. */
    public static boolean isBrowserManaged(Profile profile) {
        return ManagedBrowserUtilsJni.get().isBrowserManaged(profile);
    }

    /** Wrapper around native call to determine if the profile is managed. */
    public static boolean isProfileManaged(Profile profile) {
        return ManagedBrowserUtilsJni.get().isProfileManaged(profile);
    }

    /** Wrapper around native call to get profile manager's representation string. */
    public static String getTitle(Profile profile) {
        return (profile != null) ? ManagedBrowserUtilsJni.get().getTitle(profile) : "";
    }

    /** Wrapper around native call to get if cloud browser reporting is enabled. */
    public static boolean isBrowserReportingEnabled() {
        return LocalStatePrefs.get().getBoolean(Pref.CLOUD_REPORTING_ENABLED);
    }

    /** Wrapper around native call to get if cloud profile reporting is enabled. */
    public static boolean isProfileReportingEnabled(Profile profile) {
        return ManagedBrowserUtilsJni.get().isProfileReportingEnabled(profile);
    }

    /** Wrapper around native call to check if "OnSecurityEventEnterpriseConnector" is enabled. */
    public static boolean isOnSecurityEventEnterpriseConnectorEnabled(Profile profile) {
        return ManagedBrowserUtilsJni.get().isOnSecurityEventEnterpriseConnectorEnabled(profile);
    }

    /** Wrapper around native call to check if "EnterpriseRealTimeUrlCheckMode" is enabled. */
    public static boolean isEnterpriseRealTimeUrlCheckModeEnabled(Profile profile) {
        return ManagedBrowserUtilsJni.get().isEnterpriseRealTimeUrlCheckModeEnabled(profile);
    }

    /** Wrapper around native call to check if "OnFileDownloadedEnterpriseConnector" is enabled. */
    public static boolean isOnFileDownloadedEnterpriseConnectorEnabled(Profile profile) {
        return ManagedBrowserUtilsJni.get().isOnFileDownloadedEnterpriseConnectorEnabled(profile);
    }

    /** Wrapper around native call to check if "OnBulkDataEntryEnterpriseConnector" is enabled. */
    public static boolean isOnBulkDataEntryEnterpriseConnectorEnabled(Profile profile) {
        return ManagedBrowserUtilsJni.get().isOnBulkDataEntryEnterpriseConnectorEnabled(profile);
    }

    /**
     * Records whether the user has accepted management for the account identified by {@code gaiaId}
     * in {@code profile}. The acceptance is stored per account. {@code profile} must not be
     * off-the-record.
     */
    public static void setUserAcceptedAccountManagement(
            Profile profile, GaiaId gaiaId, boolean accepted) {
        ManagedBrowserUtilsJni.get().setUserAcceptedAccountManagement(profile, gaiaId, accepted);
    }

    /**
     * Returns whether the user has accepted management for the account identified by {@code gaiaId}
     * in {@code profile}. {@code profile} must not be off-the-record.
     */
    public static boolean hasUserAcceptedAccountManagement(Profile profile, GaiaId gaiaId) {
        return ManagedBrowserUtilsJni.get().hasUserAcceptedAccountManagement(profile, gaiaId);
    }

    @NativeMethods
    public interface Natives {
        boolean isBrowserManaged(@JniType("Profile*") Profile profile);

        boolean isProfileManaged(@JniType("Profile*") Profile profile);

        @JniType("std::u16string")
        String getTitle(@JniType("Profile*") Profile profile);

        boolean isProfileReportingEnabled(@JniType("Profile*") Profile profile);

        boolean isOnSecurityEventEnterpriseConnectorEnabled(@JniType("Profile*") Profile profile);

        boolean isEnterpriseRealTimeUrlCheckModeEnabled(@JniType("Profile*") Profile profile);

        boolean isOnFileDownloadedEnterpriseConnectorEnabled(@JniType("Profile*") Profile profile);

        boolean isOnBulkDataEntryEnterpriseConnectorEnabled(@JniType("Profile*") Profile profile);

        void setUserAcceptedAccountManagement(
                @JniType("Profile*") Profile profile,
                @JniType("GaiaId") GaiaId gaiaId,
                boolean accepted);

        boolean hasUserAcceptedAccountManagement(
                @JniType("Profile*") Profile profile, @JniType("GaiaId") GaiaId gaiaId);
    }
}
