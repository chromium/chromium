// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.CommandLine;
import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;

import java.util.List;

/** Java interface to the C++ ProfileManager. */
@NullMarked
public class ProfileManager {
    // Must stay in sync with chrome::kInitialProfile / kSystemProfileDir / kGuestProfileDir in
    // chrome/common/chrome_constants.h.
    public static final String DEFAULT_PROFILE_BASE_NAME = "Default";
    private static final String SYSTEM_PROFILE_DIR = "System Profile";
    private static final String GUEST_PROFILE_DIR = "Guest Profile";

    private static @Nullable Profile sLastUsedProfileForTesting;

    private static @Nullable ObserverList<Observer> sObservers;
    private static boolean sInitialized;

    /** Observer for Profile creation. */
    public interface Observer {
        /**
         * Called whenever a profile is created.
         *
         * @param profile The profile that has just been created.
         */
        void onProfileAdded(Profile profile);

        /**
         * Called whenever a profile is destroyed.
         *
         * @param profile The profile that has just been created.
         */
        void onProfileDestroyed(Profile profile);
    }

    /** Add an observer to be notified when profiles get created. */
    public static void addObserver(Observer observer) {
        // Lazily creating the ObserverList to avoid the internal ThreadChecker being assigned to
        // the first thread that accesses any ProfileManager method. Because the ObserverList
        // asserts thread consistency, this does not do additional locking on the ProfileManager
        // side because the internal ObserverList checks will crash if thread misuse happens.
        if (sObservers == null) {
            sObservers = new ObserverList<>();
        }
        sObservers.addObserver(observer);
    }

    /** Remove an observer of profiles changes. */
    public static void removeObserver(Observer observer) {
        if (sObservers == null) return;
        sObservers.removeObserver(observer);
    }

    /**
     * @return True iff any profile has been created.
     */
    public static boolean isInitialized() {
        return sInitialized;
    }

    @CalledByNative
    @VisibleForTesting
    public static void onProfileAdded(Profile profile) {
        // If a profile has been added, we know the ProfileManager has been initialized.
        sInitialized = true;

        if (sObservers == null) return;
        for (Observer observer : sObservers) {
            observer.onProfileAdded(profile);
        }
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public static void onProfileDestroyed(Profile profile) {
        if (sObservers == null) return;
        for (Observer observer : sObservers) {
            observer.onProfileDestroyed(profile);
        }
    }

    /**
     * Returns the regular (i.e., not off-the-record) profile.
     *
     * <p>Note: The function name uses the "last used" terminology for consistency with
     * profile_manager.cc which supports multiple regular profiles.
     *
     * @deprecated There is no single regular profile once Chrome supports multiple profiles. Use
     *     the profile that owns the caller instead: Activities use their {@link ProfileProvider}
     *     ({@code getProfileProviderSupplier()}), per-profile singletons use {@link
     *     ProfileKeyedMap}, JNI bridges take the {@link Profile} as a parameter and background
     *     tasks resolve their profile token with {@link ProfileResolver}.
     */
    @Deprecated
    public static Profile getLastUsedRegularProfile() {
        ThreadUtils.assertOnUiThread();
        if (!sInitialized) {
            throw new IllegalStateException("Browser hasn't finished initialization yet!");
        }
        if (sLastUsedProfileForTesting != null) {
            return sLastUsedProfileForTesting;
        }
        return (Profile) ProfileManagerJni.get().getLastUsedRegularProfile();
    }

    /**
     * Returns the base name of the profile that Chrome is expected to start with, so that it can be
     * used before native is initialized. Before {@link #isInitialized()}, returns the {@code
     * --profile-directory} command-line value when {@code AndroidMultiprofile} is enabled and the
     * value is a valid directory name; otherwise returns the base name last recorded by native (or
     * null if native hasn't recorded one yet).
     *
     * <p>Native records the profile it starts with, and, with AndroidMultiprofile, the profile it
     * will start with whenever the last used profile changes, e.g. when a profile is activated.
     * This is only a hint for the profile that native will start with: until native starts, it may
     * be stale, e.g. after a crash or a flag change. Callers must check it against the profile
     * native starts with.
     */
    public static @Nullable String getLastUsedProfileBaseName() {
        // CommandLine is initialized during SplitCompatApplication#attachBaseContext.
        if (!sInitialized && CommandLine.isInitialized()) {
            String profileDir =
                    CommandLine.getInstance().getSwitchValue(ChromeSwitches.PROFILE_DIRECTORY);
            if (profileDir != null
                    && isValidCommandLineProfileDir(profileDir)
                    && ChromeFeatureList.sAndroidMultiprofile.isEnabled()) {
                return profileDir;
            }
        }
        return ChromeSharedPreferences.getInstance()
                .readString(ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, null);
    }

    // Mirrors the directory-name validation in profiles::GetProfileDirFromCommandLine()
    // (chrome/browser/profiles/profiles_state.cc). Does not check
    // --ignore-profile-directory-if-not-exists to avoid pre-native disk I/O.
    private static boolean isValidCommandLineProfileDir(String profileDir) {
        return !profileDir.isEmpty()
                && profileDir.indexOf('/') == -1
                && profileDir.indexOf('\0') == -1
                && !profileDir.equals(".")
                && !profileDir.equals("..")
                && !profileDir.equals(SYSTEM_PROFILE_DIR)
                && !profileDir.equals(GUEST_PROFILE_DIR);
    }

    /** Return the fully loaded and initialized Profiles (excluding off the record Profiles). */
    public static List<Profile> getLoadedProfiles() {
        return ProfileManagerJni.get().getLoadedProfiles();
    }

    /**
     * If a profile with the given path is currently managed by {@code ProfileManager} and fully
     * initialized, returns the corresponding {@link Profile} object; otherwise returns null. Must
     * be called on the UI thread after native is initialized.
     *
     * @param path The full path to the profile directory (not the base name).
     */
    public static @Nullable Profile getProfileByPath(String path) {
        ThreadUtils.assertOnUiThread();
        return ProfileManagerJni.get().getProfileByPath(path);
    }

    /**
     * If the default profile is loaded then returns it; otherwise returns null. Must be called on
     * the UI thread after {@link #isInitialized()} is true.
     */
    public static @Nullable Profile getDefaultProfile() {
        ThreadUtils.assertOnUiThread();
        if (!sInitialized) {
            throw new IllegalStateException("Browser hasn't finished initialization yet!");
        }
        return ProfileManagerJni.get().getDefaultProfile();
    }

    /**
     * Asynchronously loads the default profile if it's not already loaded. Must be called on the UI
     * thread after {@link #isInitialized()} is true.
     *
     * @param initializedCallback Called when profile loading is done, with the default {@link
     *     Profile}. If the default profile has already been fully loaded this callback is called
     *     immediately.
     */
    public static void loadDefaultProfile(Callback<@Nullable Profile> initializedCallback) {
        ThreadUtils.assertOnUiThread();
        if (!sInitialized) {
            throw new IllegalStateException("Browser hasn't finished initialization yet!");
        }
        ProfileManagerJni.get().loadDefaultProfile(initializedCallback);
    }

    /**
     * Asynchronously creates a new profile in the next available multiprofile directory. Must only
     * be called if {@code kAndroidMultiprofile} is enabled.
     *
     * @param name The name of the new profile. Must not be empty.
     * @param initializedCallback Called when profile initialization is done, with the created
     *     {@link Profile} or null if creation failed.
     */
    public static void createMultiProfileAsync(
            String name, Callback<@Nullable Profile> initializedCallback) {
        ProfileManagerJni.get().createMultiProfileAsync(name, initializedCallback);
    }

    public static void onProfileActivated(Profile profile) {
        ProfileManagerJni.get().onProfileActivated(profile);
    }

    /**
     * Destroys the Profile. Destruction is delayed until all associated renderers have been killed,
     * so the profile might not be destroyed upon returning from this call.
     */
    public static void destroyWhenAppropriate(Profile profile) {
        profile.ensureNativeInitialized();
        ProfileManagerJni.get().destroyWhenAppropriate(profile);
    }

    /** Sets for testing the profile to be returned by {@link #getLastUsedRegularProfile()}. */
    public static void setLastUsedProfileForTesting(Profile profile) {
        boolean wasInitialized = sInitialized;
        sLastUsedProfileForTesting = profile;
        ResettersForTesting.register(
                () -> {
                    sLastUsedProfileForTesting = null;
                    sInitialized = wasInitialized;
                });

        // Tests do not necessarily want to run this callback when switching between profiles.
        if (!wasInitialized) {
            ThreadUtils.runOnUiThreadBlocking(() -> onProfileAdded(profile));
        }
    }

    public static void resetForTesting() {
        sInitialized = false;
        if (sObservers != null) sObservers.clear();
    }

    /**
     * Schedules all non-initial profiles in {@link ProfileAttributesStorage} for deletion and
     * returns true once none remain in storage. Loaded regular profiles stay in memory until the
     * process exits.
     */
    public static boolean deleteSecondaryProfilesForTesting() {
        ThreadUtils.assertOnUiThread();
        return ProfileManagerJni.get().deleteSecondaryProfilesForTesting();
    }

    @NativeMethods
    public interface Natives {
        Profile getLastUsedRegularProfile();

        void onProfileActivated(@JniType("Profile*") Profile profile);

        void destroyWhenAppropriate(@JniType("Profile*") Profile profile);

        @JniType("std::vector<Profile*>")
        List<Profile> getLoadedProfiles();

        @JniType("Profile*")
        @Nullable Profile getProfileByPath(@JniType("std::string") String path);

        @JniType("Profile*")
        @Nullable Profile getDefaultProfile();

        void loadDefaultProfile(
                @JniType("base::OnceCallback<void(Profile*)>")
                        Callback<@Nullable Profile> initializedCallback);

        void createMultiProfileAsync(
                @JniType("std::u16string") String name,
                @JniType("base::OnceCallback<void(Profile*)>")
                        Callback<@Nullable Profile> initializedCallback);

        boolean deleteSecondaryProfilesForTesting();
    }
}
