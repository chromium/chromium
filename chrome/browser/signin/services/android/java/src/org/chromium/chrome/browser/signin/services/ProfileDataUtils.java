// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import org.chromium.base.Promise;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.signin.AccountUtils;
import org.chromium.google_apis.gaia.GaiaId;

import java.util.Collections;
import java.util.List;

/** ProfileDataUtils groups some static util methods for DisplayableProfileData. */
@NullMarked
public class ProfileDataUtils {
    private ProfileDataUtils() {}

    /**
     * Gets the cached list of {@link DisplayableProfileData} from the given {@link Promise}. If the
     * cache is not yet populated, return an empty list.
     */
    public static List<DisplayableProfileData> getProfileDataIfFulfilledOrEmpty(
            Promise<List<DisplayableProfileData>> promise) {
        return promise.isFulfilled() ? promise.getResult() : Collections.emptyList();
    }

    /**
     * Gets the preferred {@link DisplayableProfileData} (matching the preferred Gaia ID if present)
     * or the first cached profile data from the given {@link Promise}. If the cache is not yet
     * populated or no accounts exist, return null.
     *
     * @param promise The promise containing the list of profile data.
     * @param preferredGaiaId The preferred Gaia ID to look for, or null.
     * @return The preferred or first {@link DisplayableProfileData} if available, otherwise null.
     */
    public static @Nullable DisplayableProfileData getPreferredOrFirstIfFulfilledAndNotEmpty(
            Promise<List<DisplayableProfileData>> promise, @Nullable GaiaId preferredGaiaId) {
        List<DisplayableProfileData> profileDataList = getProfileDataIfFulfilledOrEmpty(promise);
        if (profileDataList.isEmpty()) {
            return null;
        }
        if (preferredGaiaId != null) {
            for (DisplayableProfileData profileData : profileDataList) {
                if (preferredGaiaId.equals(profileData.getAccountId().getId())) {
                    return profileData;
                }
            }
        }
        return profileDataList.get(0);
    }

    /**
     * Gets the cached default {@link DisplayableProfileData} from the given {@link Promise}. If the
     * cache is not yet populated or no accounts exist, return null.
     *
     * @param promise The promise containing the list of profile data.
     * @return The first {@link DisplayableProfileData} if the promise is fulfilled and not empty,
     *     otherwise null.
     */
    public static @Nullable DisplayableProfileData getFirstIfFulfilledAndNotEmpty(
            Promise<List<DisplayableProfileData>> promise) {
        return getPreferredOrFirstIfFulfilledAndNotEmpty(promise, /* preferredGaiaId= */ null);
    }

    /**
     * Finds the first {@link DisplayableProfileData} among `profileDataList` whose canonical email
     * is equal to the canonical form of `accountEmail`; `null` if there is no match.
     */
    public static @Nullable DisplayableProfileData findProfileDataByEmail(
            List<DisplayableProfileData> profileDataList, String accountEmail) {
        final String canonicalEmail = AccountUtils.canonicalizeEmail(accountEmail);
        for (DisplayableProfileData profileData : profileDataList) {
            if (AccountUtils.canonicalizeEmail(profileData.getAccountEmail())
                    .equals(canonicalEmail)) {
                return profileData;
            }
        }
        return null;
    }
}
