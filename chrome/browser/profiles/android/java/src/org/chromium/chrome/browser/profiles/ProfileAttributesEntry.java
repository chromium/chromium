// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import android.graphics.Bitmap;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.google_apis.gaia.GaiaId;

/**
 * Java counterpart of a C++ {@code ProfileAttributesEntry}, identified by its profile path. The
 * attributes are read from native on each call.
 */
@NullMarked
class ProfileAttributesEntry {
    private final String mProfilePath;

    @CalledByNative
    ProfileAttributesEntry(@JniType("std::string") String profilePath) {
        mProfilePath = profilePath;
    }

    String getPath() {
        return mProfilePath;
    }

    /**
     * Returns the base name of the profile directory (e.g. "Default", "Profile 1"), or null if
     * removed.
     */
    @Nullable String getBaseName() {
        return ProfileAttributesEntryJni.get().getBaseName(mProfilePath);
    }

    /**
     * Returns a string uniquely identifying the regular {@link Profile} at {@code mProfilePath}
     * that can be later used to retrieve the Profile, or null if removed.
     */
    @Nullable String getProfileToken() {
        byte[] tokenBytes = ProfileAttributesEntryJni.get().getProfileTokenBytes(mProfilePath);
        if (tokenBytes.length == 0) return null;
        return ProfileTokenUtils.encodeTokenBytes(tokenBytes);
    }

    /** Returns the Gaia ID of the primary account, or null if signed out or removed. */
    @Nullable GaiaId getGaiaId() {
        return ProfileAttributesEntryJni.get().getGaiaId(mProfilePath);
    }

    /** Returns the name to display for the profile. */
    @Nullable String getName() {
        return ProfileAttributesEntryJni.get().getName(mProfilePath);
    }

    /**
     * Returns the Google account picture for the profile if it is using one and it is loaded in
     * memory, or null otherwise (triggering an asynchronous load from disk if one is persisted).
     */
    @Nullable Bitmap getGaiaPicture() {
        return ProfileAttributesEntryJni.get().getGaiaPicture(mProfilePath);
    }

    /** Returns whether the profile is omitted, false if removed. */
    boolean isOmitted() {
        return ProfileAttributesEntryJni.get().isOmitted(mProfilePath);
    }

    @NativeMethods
    interface Natives {
        @JniType("std::optional<std::string>")
        @Nullable String getBaseName(@JniType("std::string") String profilePath);

        @JniType("std::vector<uint8_t>")
        byte[] getProfileTokenBytes(@JniType("std::string") String profilePath);

        @JniType("std::optional<GaiaId>")
        @Nullable GaiaId getGaiaId(@JniType("std::string") String profilePath);

        @JniType("std::optional<std::u16string>")
        @Nullable String getName(@JniType("std::string") String profilePath);

        @JniType("SkBitmap")
        @Nullable Bitmap getGaiaPicture(@JniType("std::string") String profilePath);

        boolean isOmitted(@JniType("std::string") String profilePath);
    }
}
