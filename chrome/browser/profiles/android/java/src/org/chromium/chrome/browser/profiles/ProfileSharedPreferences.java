// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import org.chromium.base.ContextUtils;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;

/**
 * Provides profile-scoped {@link SharedPreferencesManager} instances: each regular profile's main
 * preference file, and per-profile side-store files.
 *
 * <p>The initial ("Default") profile keeps its per-profile keys in the legacy default file so
 * single-profile users pay zero migration cost and rollback is lossless. Secondary profiles
 * ("Profile 1", "Profile 2", ...) store their keys in {@code <default file name>_<profileDir>}.
 */
@NullMarked
public final class ProfileSharedPreferences {
    private static final String DEFAULT_PROFILE_DIR = "Default";

    /**
     * Returns the {@link SharedPreferencesManager} for a regular (non-OTR) {@link Profile}'s main
     * preference file.
     *
     * <p>Callers with an off-the-record profile must explicitly decide whether to read/write the
     * parent profile ({@code profile.getOriginalProfile()}) or skip persistence.
     */
    public static SharedPreferencesManager get(Profile profile) {
        checkRegularProfile(profile);
        return forProfileDir(profile.getBaseName());
    }

    // Private until a pre-native caller needs it, so callers don't depend on raw directory-name
    // strings before choosing between a String and a typed profile token.
    private static SharedPreferencesManager forProfileDir(String profileDirName) {
        checkProfileDirName(profileDirName);
        // Fast path for the 99% Default-profile case (and when multiprofile is disabled):
        // getInstanceForRegistry() returns the default-file singleton directly without string
        // concatenation.
        // TODO(crbug.com/565218038): This is temporary. Migrate the Default profile's keys from
        // the legacy file to its own "<default file name>_Default" file, like other profiles.
        if (usesLegacyFile(profileDirName)) {
            return SharedPreferencesManager.getInstanceForRegistry(ProfilePreferenceKeys.REGISTRY);
        }
        return SharedPreferencesManager.getInstanceForRegistry(
                ContextUtils.getDefaultSharedPreferencesName() + "_" + profileDirName,
                ProfilePreferenceKeys.REGISTRY);
    }

    /**
     * Returns the {@link SharedPreferencesManager} for a regular (non-OTR) {@link Profile}'s copy
     * of the per-profile side store whose legacy (unsuffixed) file name is {@code baseFileName}.
     * Side stores are dedicated files owned by a single feature (see {@link
     * SharedPreferencesManager#getSideStore(String)}).
     *
     * <p>Resolves to {@code baseFileName} for the Default profile (or when {@link
     * ChromeFeatureList#sAndroidMultiprofile} is disabled), and {@code baseFileName + "_" +
     * profileDir} for secondary profiles.
     *
     * <p>A profile's main preference file is only available through {@link #get(Profile)}.
     */
    public static SharedPreferencesManager getSideStore(Profile profile, String baseFileName) {
        checkRegularProfile(profile);
        return getSideStoreForProfileDir(profile.getBaseName(), baseFileName);
    }

    // Private for the same reason as forProfileDir().
    private static SharedPreferencesManager getSideStoreForProfileDir(
            String profileDirName, String baseFileName) {
        checkProfileDirName(profileDirName);
        if (baseFileName.isEmpty()) {
            throw new IllegalArgumentException("baseFileName must not be empty.");
        }
        if (baseFileName.equals(ContextUtils.getDefaultSharedPreferencesName())) {
            throw new IllegalArgumentException(
                    "Use ProfileSharedPreferences.get() for a profile's main preference file.");
        }
        String resolvedFileName =
                usesLegacyFile(profileDirName) ? baseFileName : baseFileName + "_" + profileDirName;
        return SharedPreferencesManager.getSideStore(resolvedFileName);
    }

    private static void checkRegularProfile(Profile profile) {
        if (profile.isOffTheRecord()) {
            throw new IllegalArgumentException(
                    "ProfileSharedPreferences requires a regular profile; use"
                            + " profile.getOriginalProfile() if parent-profile persistence is"
                            + " intended.");
        }
    }

    private static void checkProfileDirName(String profileDirName) {
        if (profileDirName.isEmpty()
                || profileDirName.equals(".")
                || profileDirName.equals("..")
                || profileDirName.indexOf('/') >= 0) {
            throw new IllegalArgumentException(
                    "\"" + profileDirName + "\" is not a profile directory name.");
        }
    }

    private static boolean usesLegacyFile(String profileDirName) {
        return DEFAULT_PROFILE_DIR.equals(profileDirName)
                || !ChromeFeatureList.sAndroidMultiprofile.isEnabled();
    }

    private ProfileSharedPreferences() {}
}
