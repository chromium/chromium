// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import android.graphics.Bitmap;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.google_apis.gaia.GaiaId;

import java.util.ArrayList;
import java.util.List;
import java.util.Objects;

/**
 * Java counterpart of the C++ {@code ProfileAttributesStorage}, which includes the profiles that
 * aren't loaded. Created by native before Java is notified of the first profile.
 */
@NullMarked
public class ProfileAttributesStorage {
    /** Summary of a profile in {@link ProfileAttributesStorage}. */
    public static final class ProfileSummary {
        private final String mBaseName;
        private final String mProfileToken;
        private final String mName;
        private final @Nullable Bitmap mAvatar;

        public ProfileSummary(
                String baseName, String profileToken, String name, @Nullable Bitmap avatar) {
            mBaseName = baseName;
            mProfileToken = profileToken;
            mName = name;
            mAvatar = avatar;
        }

        /** Returns the base name of the profile directory (e.g. "Default", "Profile 1"). */
        public String getBaseName() {
            return mBaseName;
        }

        /**
         * Returns a string uniquely identifying the regular {@link Profile} that can be later used
         * to retrieve the Profile.
         */
        public String getProfileToken() {
            return mProfileToken;
        }

        /** Returns the name to display for the profile (e.g. "<given name>", "Person 1", etc.). */
        public String getName() {
            return mName;
        }

        /**
         * Returns the Google account avatar image for the profile, or null if no GAIA picture is
         * currently loaded for it.
         */
        public @Nullable Bitmap getAvatar() {
            return mAvatar;
        }

        @Override
        public boolean equals(@Nullable Object other) {
            if (this == other) return true;
            if (!(other instanceof ProfileSummary that)) return false;
            // Compare avatar pixels with sameAs() because each JNI lookup allocates a new Bitmap,
            // short-circuiting on the cheaper fields first.
            return mBaseName.equals(that.mBaseName)
                    && mProfileToken.equals(that.mProfileToken)
                    && mName.equals(that.mName)
                    && (mAvatar == that.mAvatar
                            || (mAvatar != null
                                    && that.mAvatar != null
                                    && mAvatar.sameAs(that.mAvatar)));
        }

        @Override
        public int hashCode() {
            return Objects.hash(mBaseName, mProfileToken, mName);
        }
    }

    /** Observer of the profiles, mirroring C++ {@code ProfileAttributesStorageObserver}. */
    public interface Observer {
        default void onProfileAdded(String profilePath) {}

        default void onProfileWasRemoved(String profilePath) {}

        default void onProfileAuthInfoChanged(String profilePath) {}

        /** Called when the name returned by {@code ProfileAttributesEntry#getName()} changes. */
        default void onProfileNameChanged(String profilePath) {}

        /**
         * Called when the avatar returned by {@code ProfileAttributesEntry#getGaiaPicture()}
         * changes or finishes loading from disk.
         */
        default void onProfileAvatarChanged(String profilePath) {}

        default void onProfileIsOmittedChanged(String profilePath) {}
    }

    private static @Nullable ProfileAttributesStorage sInstance;
    private static @Nullable ProfileAttributesStorage sInstanceForTesting;

    private final ObserverList<Observer> mObservers = new ObserverList<>();

    ProfileAttributesStorage() {}

    /** Returns the storage. Must only be called after native has created it. */
    public static ProfileAttributesStorage get() {
        ThreadUtils.assertOnUiThread();
        if (sInstanceForTesting != null) return sInstanceForTesting;
        assert sInstance != null : "Native hasn't created the ProfileAttributesStorage yet.";
        return sInstance;
    }

    public static void setInstanceForTesting(ProfileAttributesStorage storage) {
        sInstanceForTesting = storage;
        ResettersForTesting.register(() -> sInstanceForTesting = null);
    }

    /** Returns one entry per known profile, in no particular order. */
    List<ProfileAttributesEntry> getAllProfilesAttributes() {
        return ProfileAttributesStorageJni.get().getAllProfilesAttributes();
    }

    /** Returns a unique name that can be assigned to a newly created profile. */
    public String chooseNameForNewProfile() {
        return ProfileAttributesStorageJni.get().chooseNameForNewProfile();
    }

    /**
     * Returns a list of {@link ProfileSummary}, skipping omitted profiles. Each entry corresponds
     * to a known profile.
     */
    public List<ProfileSummary> getSummariesForAllProfiles() {
        List<ProfileSummary> summaries = new ArrayList<>();
        for (ProfileAttributesEntry entry : getAllProfilesAttributes()) {
            if (entry.isOmitted()) continue;
            String baseName = entry.getBaseName();
            String profileToken = entry.getProfileToken();
            String name = entry.getName();
            if (baseName != null && profileToken != null && name != null) {
                summaries.add(
                        new ProfileSummary(baseName, profileToken, name, entry.getGaiaPicture()));
            }
        }
        return summaries;
    }

    /**
     * Returns the account IDs of the primary accounts of all the profiles, skipping signed-out and
     * omitted profiles.
     */
    public List<CoreAccountId> getPrimaryAccountIdsForAllProfiles() {
        List<CoreAccountId> accountIds = new ArrayList<>();
        for (ProfileAttributesEntry entry : getAllProfilesAttributes()) {
            if (entry.isOmitted()) continue;
            GaiaId gaiaId = entry.getGaiaId();
            if (gaiaId != null) accountIds.add(new CoreAccountId(gaiaId));
        }
        return accountIds;
    }

    /** Returns whether the account is the primary account of a profile that isn't omitted. */
    public boolean isPrimaryAccountForAnyProfile(CoreAccountId accountId) {
        return getPrimaryAccountIdsForAllProfiles().contains(accountId);
    }

    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    @CalledByNative
    private static ProfileAttributesStorage create() {
        sInstance = new ProfileAttributesStorage();
        return sInstance;
    }

    @CalledByNative
    private void destroy() {
        sInstance = null;
    }

    @CalledByNative
    void onProfileAdded(@JniType("std::string") String profilePath) {
        for (Observer observer : mObservers) observer.onProfileAdded(profilePath);
    }

    @CalledByNative
    void onProfileWasRemoved(@JniType("std::string") String profilePath) {
        for (Observer observer : mObservers) observer.onProfileWasRemoved(profilePath);
    }

    @CalledByNative
    void onProfileAuthInfoChanged(@JniType("std::string") String profilePath) {
        for (Observer observer : mObservers) observer.onProfileAuthInfoChanged(profilePath);
    }

    @CalledByNative
    void onProfileNameChanged(@JniType("std::string") String profilePath) {
        for (Observer observer : mObservers) observer.onProfileNameChanged(profilePath);
    }

    @CalledByNative
    void onProfileAvatarChanged(@JniType("std::string") String profilePath) {
        for (Observer observer : mObservers) observer.onProfileAvatarChanged(profilePath);
    }

    @CalledByNative
    void onProfileIsOmittedChanged(@JniType("std::string") String profilePath) {
        for (Observer observer : mObservers) observer.onProfileIsOmittedChanged(profilePath);
    }

    @NativeMethods
    interface Natives {
        @JniType("std::vector<jni_zero::ScopedJavaLocalRef<jobject>>")
        List<ProfileAttributesEntry> getAllProfilesAttributes();

        @JniType("std::u16string")
        String chooseNameForNewProfile();
    }
}
