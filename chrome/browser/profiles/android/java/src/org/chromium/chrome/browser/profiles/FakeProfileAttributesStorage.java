// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import android.graphics.Bitmap;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.google_apis.gaia.GaiaId;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Fake {@link ProfileAttributesStorage} with one signed-in profile per primary account. */
@NullMarked
public class FakeProfileAttributesStorage extends ProfileAttributesStorage {
    private static final class FakeProfileData {
        final String mPath;
        final String mBaseName;
        final String mProfileToken;
        final GaiaId mGaiaId;

        FakeProfileData(String path, String baseName, String profileToken, GaiaId gaiaId) {
            mPath = path;
            mBaseName = baseName;
            mProfileToken = profileToken;
            mGaiaId = gaiaId;
        }
    }

    private List<FakeProfileData> mProfiles = List.of();
    private final Map<String, Bitmap> mAvatars = new HashMap<>();
    private int mNextProfileIndex = 1;

    /** Must be called on the UI thread. */
    public FakeProfileAttributesStorage() {}

    @Override
    public String chooseNameForNewProfile() {
        return "Person " + mNextProfileIndex++;
    }

    @Override
    List<ProfileAttributesEntry> getAllProfilesAttributes() {
        List<ProfileAttributesEntry> entries = new ArrayList<>();
        for (FakeProfileData data : mProfiles) {
            entries.add(
                    new ProfileAttributesEntry(data.mPath) {
                        @Override
                        @Nullable String getBaseName() {
                            return data.mBaseName;
                        }

                        @Override
                        @Nullable String getProfileToken() {
                            return data.mProfileToken;
                        }

                        @Override
                        @Nullable GaiaId getGaiaId() {
                            return data.mGaiaId;
                        }

                        @Override
                        @Nullable String getName() {
                            return data.mBaseName;
                        }

                        @Override
                        @Nullable Bitmap getGaiaPicture() {
                            return mAvatars.get(data.mPath);
                        }

                        @Override
                        boolean isOmitted() {
                            return false;
                        }
                    });
        }
        return entries;
    }

    /** Replaces the profiles with one signed-in profile per account and notifies the observers. */
    public void setPrimaryAccountIds(List<CoreAccountId> accountIds) {
        int profileCount = Math.max(mProfiles.size(), accountIds.size());
        List<FakeProfileData> next = new ArrayList<>();
        for (int i = 0; i < accountIds.size(); i++) {
            String path = getProfilePath(i);
            next.add(
                    new FakeProfileData(
                            path,
                            /* baseName= */ path,
                            /* profileToken= */ ProfileTokenUtils.encodeTokenBytes(
                                    path.getBytes(StandardCharsets.UTF_8)),
                            accountIds.get(i).getId()));
        }
        mProfiles = List.copyOf(next);
        for (int i = 0; i < profileCount; i++) {
            onProfileAuthInfoChanged(getProfilePath(i));
        }
    }

    /** Sets or clears the avatar for {@code profilePath} and notifies the observers. */
    public void setAvatar(String profilePath, @Nullable Bitmap avatar) {
        if (avatar == null) {
            mAvatars.remove(profilePath);
        } else {
            mAvatars.put(profilePath, avatar);
        }
        onProfileAvatarChanged(profilePath);
    }

    /** Mirrors the profile directory names: "Default", then "Profile 1", "Profile 2"... */
    private static String getProfilePath(int index) {
        return index == 0 ? "Default" : "Profile " + index;
    }
}
