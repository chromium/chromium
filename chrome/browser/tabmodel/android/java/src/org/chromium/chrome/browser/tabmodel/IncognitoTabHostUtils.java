// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;

/** Utilities concerning all incognito tabs in all {@link IncognitoTabHost}s. */
@NullMarked
public class IncognitoTabHostUtils {
    /**
     * Returns whether {@code profileProvider}'s original profile matches {@code originalProfile}.
     */
    public static boolean matchesOriginalProfile(
            @Nullable ProfileProvider profileProvider, Profile originalProfile) {
        assert !originalProfile.isOffTheRecord();
        return profileProvider != null
                && originalProfile.equals(profileProvider.getOriginalProfile());
    }

    /**
     * Returns whether {@code profileProvider}'s off-the-record profile matches {@code otrProfile}.
     */
    public static boolean matchesProfile(
            @Nullable ProfileProvider profileProvider, Profile otrProfile) {
        assert otrProfile.isOffTheRecord();
        return profileProvider != null
                && otrProfile.equals(profileProvider.getOffTheRecordProfile());
    }

    /** Determines whether there are any incognito tabs across all profiles. */
    public static boolean doIncognitoTabsExist() {
        return doIncognitoTabsExistInternal(/* otrProfile= */ null);
    }

    /**
     * Determines whether there are any incognito tabs for the given off-the-record {@link Profile}.
     */
    public static boolean doIncognitoTabsExistForProfile(Profile otrProfile) {
        assert otrProfile.isOffTheRecord();
        return doIncognitoTabsExistInternal(otrProfile);
    }

    private static boolean doIncognitoTabsExistInternal(@Nullable Profile otrProfile) {
        for (IncognitoTabHost host : IncognitoTabHostRegistry.getInstance().getHosts()) {
            if (host.hasIncognitoTabs(otrProfile)) {
                return true;
            }
        }
        return false;
    }

    /**
     * Determines whether an incognito tab model is active for the given off-the-record {@link
     * Profile}.
     */
    public static boolean isIncognitoTabModelActive(Profile otrProfile) {
        assert otrProfile.isOffTheRecord();
        for (IncognitoTabHost host : IncognitoTabHostRegistry.getInstance().getHosts()) {
            if (host.isActiveModel(otrProfile)) {
                return true;
            }
        }
        return false;
    }

    /**
     * Returns the number of active incognito tab hosts for the given {@link Profile}. If {@code
     * profile} is a regular profile, counts hosts for its primary off-the-record profile if one
     * exists; returns {@code 0} if {@code profile} is {@code null} or has no primary off-the-record
     * profile.
     */
    public static int getActiveIncognitoHostCount(@Nullable Profile profile) {
        if (profile == null) {
            return 0;
        }
        Profile otrProfile =
                profile.isOffTheRecord()
                        ? profile
                        : profile.getPrimaryOtrProfile(/* createIfNeeded= */ false);
        if (otrProfile == null) {
            return 0;
        }
        int count = 0;
        for (IncognitoTabHost host : IncognitoTabHostRegistry.getInstance().getHosts()) {
            if (host.isActiveModel(otrProfile)) {
                count++;
            }
        }
        return count;
    }

    /** Closes all incognito tabs across all profiles. */
    public static void closeAllIncognitoTabs() {
        for (IncognitoTabHost host : IncognitoTabHostRegistry.getInstance().getHosts()) {
            host.closeAllIncognitoTabs(/* originalProfile= */ null, /* otrProfileId= */ null);
        }
    }

    /**
     * Closes all incognito tabs for the given {@link Profile}. Resolves the original profile and
     * OTR profile ID synchronously before iterating hosts so earlier hosts destroying an ephemeral
     * OTR profile cannot drop closes on later or deferred hosts.
     */
    public static void closeAllIncognitoTabsForProfile(Profile profile) {
        closeAllIncognitoTabsForProfileInternal(profile, /* onInit= */ false);
    }

    /**
     * Closes all incognito tabs for the given {@link Profile} once each host finishes
     * initialization.
     */
    public static void closeAllIncognitoTabsOnInitForProfile(Profile profile) {
        closeAllIncognitoTabsForProfileInternal(profile, /* onInit= */ true);
    }

    private static void closeAllIncognitoTabsForProfileInternal(Profile profile, boolean onInit) {
        Profile originalProfile =
                profile.isOffTheRecord() ? profile.getOriginalProfile() : profile;
        OtrProfileId otrProfileId = profile.getOtrProfileId();
        for (IncognitoTabHost host : IncognitoTabHostRegistry.getInstance().getHosts()) {
            if (onInit) {
                host.closeAllIncognitoTabsOnInit(originalProfile, otrProfileId);
            } else {
                host.closeAllIncognitoTabs(originalProfile, otrProfileId);
            }
        }
    }
}
