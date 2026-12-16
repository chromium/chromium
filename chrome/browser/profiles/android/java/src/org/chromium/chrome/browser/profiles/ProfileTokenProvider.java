// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import android.app.Activity;
import android.content.Context;

import org.chromium.base.ContextUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;

/**
 * Implemented by Activities that know the {@link ProfileToken} of the profile they belong to, so
 * callers holding only an Activity {@link android.content.Context} (for example during layout
 * inflation, before native initialization) can open profile-scoped state via {@link
 * ProfileSharedPreferences#getForProfileToken}.
 */
@NullMarked
public interface ProfileTokenProvider {
    ProfileToken DEFAULT_PROFILE_TOKEN =
            ProfileToken.newBuilder()
                    .setRelativePath(ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                    .build();

    /**
     * Returns the {@link ProfileToken} of the regular profile this Activity belongs to, or null if
     * it is not available.
     */
    @Nullable ProfileToken getProfileToken();

    /** Returns a {@link ProfileToken} for {@code profile}'s original regular profile. */
    static ProfileToken fromProfile(Profile profile) {
        return ProfileToken.newBuilder()
                .setRelativePath(profile.getOriginalProfile().getBaseName())
                .build();
    }

    /**
     * Returns the {@link ProfileToken} of the Activity owning {@code context} if it implements
     * {@link ProfileTokenProvider}, or the Default profile token otherwise.
     */
    static ProfileToken fromContextOrDefault(Context context) {
        Activity activity = ContextUtils.activityFromContext(context);
        if (activity instanceof ProfileTokenProvider provider) {
            ProfileToken token = provider.getProfileToken();
            if (token != null) {
                return token;
            }
        }
        return DEFAULT_PROFILE_TOKEN;
    }
}
